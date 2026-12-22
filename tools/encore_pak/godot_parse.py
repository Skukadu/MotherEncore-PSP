import math
import os
import re
from pathlib import Path
from PIL import Image

from .constants import ENCORE_ROOT
from .geo_collision import segments_to_polygons


def parse_vec2(s: str):
    m = re.search(r"Vector2\(\s*([-0-9.eE]+)\s*,\s*([-0-9.eE]+)\s*\)", s)
    return (float(m.group(1)), float(m.group(2))) if m else (0.0, 0.0)


def parse_rect2(s: str):
    m = re.search(
        r"Rect2\(\s*([-0-9.eE]+)\s*,\s*([-0-9.eE]+)\s*,\s*([-0-9.eE]+)\s*,\s*([-0-9.eE]+)\s*\)",
        s,
    )
    return tuple(int(round(float(m.group(i)))) for i in range(1, 5)) if m else (0, 0, 16, 16)


def parse_transform2d(s: str):
    m = re.search(
        r"Transform2D\(\s*([-0-9.eE]+)\s*,\s*([-0-9.eE]+)\s*,\s*([-0-9.eE]+)\s*,\s*([-0-9.eE]+)\s*,\s*([-0-9.eE]+)\s*,\s*([-0-9.eE]+)\s*\)",
        s,
    )
    return tuple(float(m.group(i)) for i in range(1, 7)) if m else (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)


def parse_pool_vec2(s: str):
    m = re.search(r"PoolVector2Array\((.*)\)", s, re.DOTALL)
    if not m:
        return []
    nums = [float(x) for x in re.findall(r"-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?", m.group(1))]
    return [(nums[i], nums[i + 1]) for i in range(0, len(nums) - 1, 2)]


def parse_pool_ints(s: str):
    m = re.search(r"PoolIntArray\((.*)\)", s, re.DOTALL)
    return [int(x) for x in re.findall(r"-?\d+", m.group(1))] if m else []


def res_to_path(res_path: str) -> Path:
    return ENCORE_ROOT / res_path.replace("res://", "").replace("/", os.sep)


def load_animated_texture_frames(tres_path: Path):
    text = tres_path.read_text(encoding="utf-8", errors="ignore")
    ext = {}
    for m in re.finditer(r'\[ext_resource\s+path="([^"]+)"[^\]]*id=(\d+)\]', text):
        ext[int(m.group(2))] = res_to_path(m.group(1))
    frames = []
    for m in re.finditer(r"frame_(\d+)/texture\s*=\s*ExtResource\(\s*(\d+)\s*\)", text):
        eid = int(m.group(2))
        if eid in ext:
            frames.append((int(m.group(1)), ext[eid]))
    frames.sort(key=lambda x: x[0])
    return [p for _, p in frames]


def parse_tileset_lines(lines, ext_imgs, ext_anim_imgs, base_shapes=None):
    sub_shapes = dict(base_shapes) if base_shapes else {}
    tiles = {}
    i = 0
    while i < len(lines):
        line = lines[i].strip()
        m_sub = re.match(r'^\[sub_resource\s+type="(ConvexPolygonShape2D|ConcavePolygonShape2D|RectangleShape2D|CircleShape2D)"\s+id=(\d+)\]', line)
        if m_sub:
            stype, sid = m_sub.group(1), int(m_sub.group(2))
            i += 1
            while i < len(lines) and not lines[i].startswith("[") and not re.match(r"^\d+/", lines[i]):
                ln = lines[i].strip()
                while (ln.count("(") > ln.count(")") or ln.count("[") > ln.count("]")) and i + 1 < len(lines):
                    i += 1
                    ln += "\n" + lines[i]
                if stype == "ConvexPolygonShape2D" and ln.startswith("points ="):
                    sub_shapes[sid] = [parse_pool_vec2(ln)]
                elif stype == "ConcavePolygonShape2D" and ln.startswith("segments ="):
                    sub_shapes[sid] = segments_to_polygons(parse_pool_vec2(ln))
                elif stype == "RectangleShape2D" and ln.startswith("extents ="):
                    ex, ey = parse_vec2(ln)
                    sub_shapes[sid] = [[(-ex, -ey), (ex, -ey), (ex, ey), (-ex, ey)]]
                elif stype == "CircleShape2D" and ln.startswith("radius ="):
                    r = float(ln.split("=")[1].strip())
                    sub_shapes[sid] = [[(r * math.cos(k * math.pi / 4), r * math.sin(k * math.pi / 4)) for k in range(8)]]
                i += 1
            continue

        m_tile = re.match(r"^(\d+)/([a-zA-Z0-9_/]+)\s*=\s*(.*)$", line)
        if m_tile:
            tid = int(m_tile.group(1))
            prop = m_tile.group(2)
            val = m_tile.group(3)
            bal = val.count("[") - val.count("]")
            while bal > 0 and i + 1 < len(lines):
                i += 1
                val += "\n" + lines[i]
                bal += lines[i].count("[") - lines[i].count("]")

            t = tiles.setdefault(
                tid,
                {
                    "name": "",
                    "tex_id": None,
                    "tex_offset": (0, 0),
                    "shape_offset": (0, 0),
                    "region": (0, 0, 16, 16),
                    "tile_mode": 0,
                    "tile_size": (16, 16),
                    "spacing": 0,
                    "z_index": 0,
                    "shapes": [],
                    "single_shape": None,
                    "single_xform": (1.0, 0.0, 0.0, 1.0, 0.0, 0.0),
                },
            )
            if prop == "name":
                t["name"] = val.strip().strip('"')
            elif prop == "texture":
                m_e = re.search(r"ExtResource\(\s*(\d+)\s*\)", val)
                if m_e:
                    t["tex_id"] = int(m_e.group(1))
            elif prop == "tex_offset":
                ox, oy = parse_vec2(val)
                t["tex_offset"] = (int(round(ox)), int(round(oy)))
            elif prop == "shape_offset":
                sx, sy = parse_vec2(val)
                t["shape_offset"] = (int(round(sx)), int(round(sy)))
            elif prop == "region":
                t["region"] = parse_rect2(val)
            elif prop == "tile_mode":
                t["tile_mode"] = int(val.strip())
            elif prop == "autotile/tile_size":
                tw, th = parse_vec2(val)
                t["tile_size"] = (int(round(tw)), int(round(th)))
            elif prop == "autotile/spacing":
                t["spacing"] = int(val.strip())
            elif prop == "z_index":
                t["z_index"] = int(val.strip())
            elif prop == "shape":
                m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", val)
                if m_s:
                    t["single_shape"] = int(m_s.group(1))
            elif prop == "shape_transform":
                t["single_xform"] = parse_transform2d(val)
            elif prop == "shapes":
                for block in re.finditer(r"\{([^}]*)\}", val, re.DOTALL):
                    b = block.group(1)
                    ac = (0, 0)
                    m_ac = re.search(r'"autotile_coord"\s*:\s*(Vector2\([^)]+\))', b)
                    if m_ac:
                        ax, ay = parse_vec2(m_ac.group(1))
                        ac = (int(round(ax)), int(round(ay)))
                    m_one = re.search(r'"one_way"\s*:\s*(true|false)', b)
                    if m_one and m_one.group(1) == "true":
                        continue
                    m_sh = re.search(r'"shape"\s*:\s*SubResource\(\s*(\d+)\s*\)', b)
                    m_xf = re.search(r'"shape_transform"\s*:\s*(Transform2D\([^)]+\))', b)
                    if m_sh:
                        xf = parse_transform2d(m_xf.group(1)) if m_xf else (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
                        t["shapes"].append({"coord": ac, "shape_id": int(m_sh.group(1)), "xform": xf})
        i += 1
    return ext_imgs, ext_anim_imgs, sub_shapes, tiles


def parse_external_tileset(tres_path: Path, img_cache: dict):
    lines = tres_path.read_text(encoding="utf-8", errors="ignore").splitlines()
    ext_imgs = {}
    ext_anim_imgs = {}
    for line in lines:
        m = re.match(r'^\[ext_resource\s+path="([^"]+)"\s+type="([^"]+)"\s+id=(\d+)\]', line)
        if m:
            p = res_to_path(m.group(1))
            eid = int(m.group(3))
            if p.suffix.lower() == ".png" and p.exists():
                if p not in img_cache:
                    img_cache[p] = Image.open(p).convert("RGBA")
                ext_imgs[eid] = img_cache[p]
            elif p.suffix.lower() == ".tres" and p.exists():
                frames = []
                for fp in load_animated_texture_frames(p):
                    if fp not in img_cache:
                        img_cache[fp] = Image.open(fp).convert("RGBA")
                    frames.append(img_cache[fp])
                ext_anim_imgs[eid] = frames
    return parse_tileset_lines(lines, ext_imgs, ext_anim_imgs)


def parse_anim_yaml(yaml_path: Path):
    lines = yaml_path.read_text(encoding="utf-8", errors="ignore").splitlines()
    anims = {}
    offset = [0, 0]
    size = [1, 1]
    cur_anim = None
    in_dirs = False
    dir_indent = None
    cur_frames = None
    section = None

    for raw in lines:
        s = raw.strip()
        if not s or s.startswith("#"):
            continue
        indent = len(raw) - len(raw.lstrip(" "))

        if section == "offset" and s.startswith("- "):
            offset.append(int(float(s[2:].strip())))
            continue
        if section == "size" and s.startswith("- "):
            size.append(int(float(s[2:].strip())))
            continue

        if indent == 0:
            cur_anim = None
            in_dirs = False
            if s == "animations:":
                section = "animations"
            elif s == "offset:":
                section = "offset"
                offset = []
            elif s == "size:":
                section = "size"
                size = []
            else:
                section = None
            continue

        if section != "animations":
            continue

        if indent == 2 and s.endswith(":"):
            cur_anim = s[:-1].strip("'\"")
            anims[cur_anim] = {"dirs": [], "delays": [], "loop": 1}
            in_dirs = False
            dir_indent = None
        elif in_dirs and cur_anim and s.startswith("- "):
            if s.startswith("- - "):
                if dir_indent is None or indent <= dir_indent:
                    dir_indent = indent
                    cur_frames = []
                    anims[cur_anim]["dirs"].append(cur_frames)
                    anims[cur_anim]["delays"].append(float(s[4:].strip()))
                else:
                    val_s = s[4:].strip()
                    cur_frames.append([int(float(val_s)), 0.15])
            elif cur_frames and dir_indent is not None and indent > dir_indent + 2:
                cur_frames[-1][1] = float(s[2:].strip())
        elif indent == 4 and cur_anim:
            if s == "directions:":
                in_dirs = True
                dir_indent = None
            elif s.startswith("type:"):
                in_dirs = False
                anims[cur_anim]["loop"] = 1 if s.split(":", 1)[1].strip() == "0" else 0

    for a in anims.values():
        for d_i, seq in enumerate(a["dirs"]):
            d0 = a["delays"][d_i] if d_i < len(a["delays"]) else 0.0
            if d0 > 0.005 and len(seq) >= 1 and len(seq) < 8:
                seq.insert(0, [seq[-1][0], d0])

    if len(offset) < 2:
        offset = [0, 0]
    if len(size) < 2:
        size = [1, 1]
    return {"animations": anims, "offset": offset, "size": size}


def parse_party_yaml(yaml_path: Path):
    return parse_anim_yaml(yaml_path)["animations"]


def parse_tscn_scene(tscn_path: Path, tileset_cache: dict, img_cache: dict):
    lines = tscn_path.read_text(encoding="utf-8", errors="ignore").splitlines()
    ext_res = {}
    ext_imgs = {}
    ext_anim_imgs = {}

    for line in lines:
        m = re.match(r'^\[ext_resource\s+path="([^"]+)"\s+type="([^"]+)"\s+id=(\d+)\]', line)
        if m:
            rpath, etype, eid = m.group(1), m.group(2), int(m.group(3))
            p = res_to_path(rpath)
            ext_res[eid] = (etype, rpath, p)
            if etype == "Texture":
                if p.suffix.lower() == ".png" and p.exists():
                    if p not in img_cache:
                        img_cache[p] = Image.open(p).convert("RGBA")
                    ext_imgs[eid] = img_cache[p]
                elif p.suffix.lower() == ".tres" and p.exists():
                    frames = []
                    for fp in load_animated_texture_frames(p):
                        if fp not in img_cache:
                            img_cache[fp] = Image.open(fp).convert("RGBA")
                        frames.append(img_cache[fp])
                    ext_anim_imgs[eid] = frames

    inline_shapes = {}
    inline_shape_polys = {}
    raw_tilesets = []
    raw_sprite_frames = []
    atlas_textures = {}
    nodes = []

    i = 0
    while i < len(lines):
        line = lines[i].strip()
        m_sub = re.match(r'^\[sub_resource\s+type="([^"]+)"\s+id=(\d+)\]', line)
        if m_sub:
            stype, sid = m_sub.group(1), int(m_sub.group(2))
            blk = []
            i += 1
            while i < len(lines) and not lines[i].startswith("["):
                blk.append(lines[i])
                i += 1
            btxt = "\n".join(blk)
            if stype == "TileSet":
                raw_tilesets.append((sid, blk))
            elif stype == "SpriteFrames":
                raw_sprite_frames.append((sid, btxt))
            elif stype == "RectangleShape2D":
                m_e = re.search(r"extents\s*=\s*(Vector2\([^)]+\))", btxt)
                if m_e:
                    ex, ey = parse_vec2(m_e.group(1))
                    inline_shapes[sid] = ("rect", ex, ey)
                    inline_shape_polys[sid] = [[(-ex, -ey), (ex, -ey), (ex, ey), (-ex, ey)]]
            elif stype == "CircleShape2D":
                m_r = re.search(r"radius\s*=\s*([-0-9.eE]+)", btxt)
                if m_r:
                    r = float(m_r.group(1))
                    inline_shapes[sid] = ("circle", r)
                    inline_shape_polys[sid] = [[(r * math.cos(k * math.pi / 4), r * math.sin(k * math.pi / 4)) for k in range(8)]]
            elif stype == "ConvexPolygonShape2D":
                m_p = re.search(r"points\s*=\s*(PoolVector2Array\([^)]*\))", btxt, re.S)
                if m_p:
                    pts = parse_pool_vec2(m_p.group(1))
                    inline_shapes[sid] = ("poly", pts)
                    inline_shape_polys[sid] = [pts]
            elif stype == "ConcavePolygonShape2D":
                m_s = re.search(r"segments\s*=\s*(PoolVector2Array\([^)]*\))", btxt, re.S)
                if m_s:
                    polys = segments_to_polygons(parse_pool_vec2(m_s.group(1)))
                    inline_shapes[sid] = ("concave", polys)
                    inline_shape_polys[sid] = polys
            elif stype == "AtlasTexture":
                m_at = re.search(r"atlas\s*=\s*ExtResource\(\s*(\d+)\s*\)", btxt)
                m_rg = re.search(r"region\s*=\s*(Rect2\([^)]+\))", btxt)
                if m_at and m_rg:
                    atlas_textures[sid] = (int(m_at.group(1)), parse_rect2(m_rg.group(1)))
            continue

        m_n = re.match(r"^\[node\s+(.*)\]$", line)
        if m_n:
            attrs = m_n.group(1)
            m1 = re.search(r'name="([^"]*)"', attrs)
            m2 = re.search(r'type="([^"]*)"', attrs)
            m3 = re.search(r'parent="([^"]*)"', attrs)
            m_idx = re.search(r'index="([^"]*)"', attrs)
            m_inst = re.search(r'instance=ExtResource\(\s*(\d+)\s*\)', attrs)
            props = {}
            i += 1
            while i < len(lines) and not lines[i].startswith("["):
                ln = lines[i]
                if "=" in ln and not ln.strip().startswith("__"):
                    k, v = ln.split("=", 1)
                    k, v = k.strip(), v.strip()
                    while (v.count("(") > v.count(")") or v.count("[") > v.count("]")) and i + 1 < len(lines):
                        i += 1
                        v += "\n" + lines[i]
                    props[k] = v
                i += 1

            nodes.append({
                "name": m1.group(1) if m1 else "",
                "type": m2.group(1) if m2 else "",
                "parent": m3.group(1) if m3 else None,
                "has_index": m_idx is not None,
                "instance_ext": int(m_inst.group(1)) if m_inst else None,
                "props": props,
            })
            continue
        i += 1

    inline_tilesets = {
        sid: parse_tileset_lines(blk, ext_imgs, ext_anim_imgs, base_shapes=inline_shape_polys)
        for sid, blk in raw_tilesets
    }
    sprite_frames_res = {}
    for sid, btxt in raw_sprite_frames:
        m_fr = re.search(r'"frames"\s*:\s*\[([^\]]*)\]', btxt, re.S)
        m_sp = re.search(r'"speed"\s*:\s*([-0-9.eE]+)', btxt)
        spd = float(m_sp.group(1)) if m_sp else 5.0
        if m_fr:
            flist = [(fm.group(1), int(fm.group(2))) for fm in re.finditer(r"(SubResource|ExtResource)\(\s*(\d+)\s*\)", m_fr.group(1))]
            if flist:
                sprite_frames_res[sid] = (flist, spd)

    by_path = {}
    for n in nodes:
        if n["parent"] is None:
            path = "."
        elif n["parent"] == ".":
            path = n["name"]
        else:
            path = n["parent"] + "/" + n["name"]
        n["path"] = path
        by_path[path] = n

    def get_local_pos(node):
        if "position" in node["props"]:
            return parse_vec2(node["props"]["position"])
        if node["type"] == "ReferenceRect" or "margin_left" in node["props"] or "margin_top" in node["props"]:
            ml = float(node["props"].get("margin_left", "0"))
            mt = float(node["props"].get("margin_top", "0"))
            return (ml, mt)
        return (0.0, 0.0)

    def get_world_transform(n):
        chain = [n]
        p = n["parent"]
        while p is not None:
            pn = by_path.get(p)
            if pn is None:
                break
            chain.append(pn)
            p = pn["parent"]
        wx, wy = 0.0, 0.0
        sx, sy = 1.0, 1.0
        rot = 0.0
        for node in reversed(chain):
            lx, ly = get_local_pos(node)
            c, s = math.cos(rot), math.sin(rot)
            wx += (lx * sx) * c - (ly * sy) * s
            wy += (lx * sx) * s + (ly * sy) * c
            if "scale" in node["props"]:
                nsx, nsy = parse_vec2(node["props"]["scale"])
                sx *= nsx
                sy *= nsy
            if "rotation" in node["props"]:
                rot += float(node["props"]["rotation"])
            elif "rotation_degrees" in node["props"]:
                rot += math.radians(float(node["props"]["rotation_degrees"]))
        return wx, wy, sx, sy, rot

    def get_world_pos_and_scale(n):
        wx, wy, sx, sy, _ = get_world_transform(n)
        return wx, wy, sx, sy

    def get_world_pos(n):
        wx, wy, _, _, _ = get_world_transform(n)
        return (wx, wy)

    def get_tileset(eid_or_sid_str):
        m_ext = re.search(r"ExtResource\(\s*(\d+)\s*\)", eid_or_sid_str)
        if m_ext:
            eid = int(m_ext.group(1))
            if eid in ext_res and ext_res[eid][0] == "TileSet":
                tp = ext_res[eid][2]
                if tp not in tileset_cache:
                    tileset_cache[tp] = parse_external_tileset(tp, img_cache)
                return tileset_cache[tp]
        m_sub = re.search(r"SubResource\(\s*(\d+)\s*\)", eid_or_sid_str)
        if m_sub:
            return inline_tilesets.get(int(m_sub.group(1)))
        return None

    return (ext_res, ext_imgs, inline_shapes, atlas_textures, sprite_frames_res,
            nodes, by_path, get_world_pos, get_world_pos_and_scale, get_world_transform, get_tileset)


def get_scene_player_offset(tscn_path: Path):
    text = tscn_path.read_text(encoding="utf-8", errors="ignore")
    root_pos = (0.0, 0.0)
    ysort_pos = None
    objects_pos = None
    for m in re.finditer(r'(\[node [^\]]+\]\n(?:(?!\[node ).*\n)*)', text):
        lines = m.group(1).splitlines()
        hdr = lines[0]
        pos = (0.0, 0.0)
        for ln in lines[1:]:
            if ln.startswith("position ="):
                pos = parse_vec2(ln)
                break
        if 'parent="' not in hdr:
            root_pos = pos
        elif 'parent="."' in hdr:
            if 'name="YSort"' in hdr:
                ysort_pos = pos
            elif 'name="Objects"' in hdr:
                objects_pos = pos
    child = ysort_pos if ysort_pos is not None else (objects_pos if objects_pos is not None else (0.0, 0.0))
    return (root_pos[0] + child[0], root_pos[1] + child[1])