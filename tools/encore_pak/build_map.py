import hashlib
import math
import re
import struct
from pathlib import Path
from PIL import Image

from .constants import (
    ENCORE_ROOT,
    MAP_BGM_DEFAULT,
    MAP_DEFAULT_SURFACE,
    MAX_ANIM_FRAMES,
    OUT_DIR,
    PLAYER_COLLISION_MASK,
    SKIP_ANCESTORS,
    SURFACE_IDS,
    WRLD_MAGIC,
    WRLD_VERSION,
    slugify_map,
)
from .godot_parse import parse_anim_yaml, parse_pool_ints, parse_pool_vec2, parse_rect2, parse_tscn_scene, parse_vec2, res_to_path
from .geo_collision import polygon_to_convex_parts
from .tex_atlas import AtlasPage, img_has_translucent_alpha, quantize_page_to_t8_clut

PROP_PREFABS = {
    "res://Nodes/Overworld/Objects/Barrel.tscn",
    "res://Nodes/Overworld/Objects/Coffin.tscn",
    "res://Nodes/Overworld/Objects/Dead Bush.tscn",
    "res://Nodes/Overworld/Objects/DroppedItem.tscn",
    "res://Nodes/Overworld/Objects/Lock.tscn",
    "res://Nodes/Overworld/Objects/Locked Door Catacombs.tscn",
    "res://Nodes/Overworld/Objects/Present.tscn",
    "res://Nodes/Overworld/Objects/Rat Hole.tscn",
    "res://Nodes/Overworld/Objects/Small Key.tscn",
    "res://Nodes/Overworld/Objects/Zoo Gate.tscn",
    "res://Nodes/Overworld/poison geyser hole.tscn",
    "res://Nodes/Overworld/switches/Gate.tscn",
    "res://Nodes/Overworld/switches/Lever.tscn",
    "res://Nodes/Overworld/switches/plate.tscn",
    "res://Nodes/Overworld/switches/Wall Door.tscn",
    "res://Nodes/Reusables/atm.tscn",
    "res://Nodes/Reusables/atm exterior.tscn",
    "res://Nodes/Reusables/exterior payphone.tscn",
    "res://Nodes/Reusables/payphone.tscn",
    "res://Nodes/Reusables/phone.tscn",
    "res://Nodes/Reusables/tea kettle.tscn",
    "res://Nodes/Reusables/VendingMachine.tscn",
    "res://Nodes/Reusables/VendingMachineExterior.tscn",
}


def classify_layer(n, inst_path=""):
    if (
        n["path"] == "NoCollisions"
        or n["path"].startswith(("Above", "NoCollisions/"))
        or n["name"] in ("Top", "Above")
        or n["name"].endswith(("Above", "InteriorTop"))
    ):
        return 2
    if n["path"].startswith("Objects") or inst_path in PROP_PREFABS:
        return 1
    if n["type"] == "Sprite" and n["name"].endswith(("Desk", "Rails")):
        return 1
    return 0


def build_map_pak(tscn_path: Path, map_slug: str, tileset_cache: dict, img_cache: dict,
                  player_offsets: dict, dlg_reg, prefab_cache: dict = None, npc_anim_cache: dict = None):
    if prefab_cache is None:
        prefab_cache = {}
    if npc_anim_cache is None:
        npc_anim_cache = {}

    (ext_res, ext_imgs, inline_shapes, atlas_textures, sprite_frames_res,
     nodes, by_path, get_world_pos, get_world_pos_and_scale, get_world_transform, get_tileset) = parse_tscn_scene(
        tscn_path, tileset_cache, img_cache
    )

    def is_flag_skipped(n):
        cur = n
        while cur is not None:
            for pref in SKIP_ANCESTORS:
                if pref in cur["path"]:
                    return True
            if "appear_flag" in cur["props"]:
                return True
            p = cur["parent"]
            cur = by_path.get(p) if (p is not None and p != ".") else None
        return False

    def is_visual_skipped(n):
        if is_flag_skipped(n):
            return True
        cur = n
        while cur is not None:
            if cur["props"].get("visible") == "false":
                return True
            p = cur["parent"]
            cur = by_path.get(p) if (p is not None and p != ".") else None
        return False

    def is_instanced_child_sprite(n):
        if n["has_index"] or n["instance_ext"] is not None:
            return True
        p = n["parent"]
        while p is not None and p != ".":
            pn = by_path.get(p)
            if pn is None:
                break
            if pn["instance_ext"] is not None:
                inst_p = ext_res.get(pn["instance_ext"], ("", "", ""))[1]
                if "flag landmarks" not in inst_p:
                    return True
            p = pn["parent"]
        return False

    def get_objects_ysort_y(n, fallback_y):
        cur = n
        top = n
        while cur is not None:
            par = cur["parent"]
            if par == "Objects":
                inst_p = ext_res.get(cur["instance_ext"], ("", "", ""))[1] if cur["instance_ext"] is not None else ""
                if cur["type"] == "YSort" or "flag landmarks" in inst_p:
                    _, wy = get_world_pos(top)
                    return int(round(wy))
                _, wy = get_world_pos(cur)
                return int(round(wy))
            if cur["type"] == "YSort":
                _, wy = get_world_pos(top)
                return int(round(wy))
            top = cur
            cur = by_path.get(par) if (par is not None and par != ".") else None
        return int(round(fallback_y))

    spawn_x, spawn_y = 0, 0
    if "DebugStartPos" in by_path:
        sx, sy = get_world_pos(by_path["DebugStartPos"])
        spawn_x, spawn_y = int(round(sx)), int(round(sy))

    pages = [AtlasPage(512, 512)]
    tile_cache = {}
    img_hash_cache = {}
    water_cache = {}
    water_anims = []

    def pack_tile_sprite(img: Image.Image):
        for p_idx, pg in enumerate(pages):
            rect = pg.try_alloc(img)
            if rect is not None:
                return (p_idx, rect[0], rect[1], rect[2], rect[3])
        new_p = AtlasPage(512, 512)
        p_idx = len(pages)
        pages.append(new_p)
        rect = new_p.try_alloc(img)
        if rect is None:
            raise RuntimeError(f"Tile > 512x512: {img.size}")
        return (p_idx, rect[0], rect[1], rect[2], rect[3])

    def pack_dedup_image(crop: Image.Image):
        h = hashlib.md5(crop.tobytes()).digest() + crop.size[0].to_bytes(2, "little") + crop.size[1].to_bytes(2, "little")
        if h in img_hash_cache:
            return img_hash_cache[h]
        ha = img_has_translucent_alpha(crop)
        p, u0, v0, u1, v1 = pack_tile_sprite(crop)
        res = (p, u0, v0, u1, v1, ha)
        img_hash_cache[h] = res
        return res

    def apply_xform_img(img: Image.Image, tr: bool, fx: bool, fy: bool):
        if tr:
            img = img.transpose(Image.Transpose.TRANSPOSE)
        if fx:
            img = img.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        if fy:
            img = img.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        return img

    def shape_aabb(shape_id, shape_map, wx, wy, sx, sy, rot=0.0):
        sh = shape_map.get(shape_id) if shape_id is not None else None
        if not sh:
            ex, ey = 4.0 * abs(sx), 4.0 * abs(sy)
            return wx - ex, wy - ey, wx + ex, wy + ey
        if sh[0] == "rect":
            ex, ey = sh[1] * abs(sx), sh[2] * abs(sy)
            if abs(rot) < 1e-4:
                return wx - ex, wy - ey, wx + ex, wy + ey
            rc, rs = abs(math.cos(rot)), abs(math.sin(rot))
            rx, ry = ex * rc + ey * rs, ex * rs + ey * rc
            return wx - rx, wy - ry, wx + rx, wy + ry
        if sh[0] == "circle":
            r = sh[1] * max(abs(sx), abs(sy))
            return wx - r, wy - r, wx + r, wy + r
        if sh[0] == "poly" and sh[1]:
            rc, rs = math.cos(rot), math.sin(rot)
            pts = [
                (wx + (px * sx) * rc - (py * sy) * rs, wy + (px * sx) * rs + (py * sy) * rc)
                for px, py in sh[1]
            ]
            return min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts)
        ex, ey = 4.0 * abs(sx), 4.0 * abs(sy)
        return wx - ex, wy - ey, wx + ex, wy + ey

    def emit_interact_entry(props, default_dlg, box_aabb, prompt_xy, kind=0, sfx_id=0):
        dlg_name = props.get("dialog", "").strip('"') or default_dlg
        dlg_id = dlg_reg.register_dialog(dlg_name) if dlg_name else -1
        if dlg_id < 0:
            return
        app_f = dlg_reg.intern_flag(props.get("appear_flag", "").strip('"'))
        dis_f = dlg_reg.intern_flag(props.get("disappear_flag", "").strip('"'))
        alt_f = [-1] * 4
        alt_d = [-1] * 4
        if "_all_dialog" in props:
            pairs = re.findall(r'PoolStringArray\(\s*"([^"]*)"\s*,\s*"([^"]*)"\s*\)', props["_all_dialog"])
            for pi, (fl_s, dl_s) in enumerate(pairs[:4]):
                alt_f[pi] = dlg_reg.intern_flag(fl_s)
                alt_d[pi] = dlg_reg.register_dialog(dl_s)
        pt = props.get("player_turn", "")
        tx = 0 if ('"x": false' in pt) else 1
        ty = 0 if ('"y": false' in pt) else 1
        x0, y0, x1, y1 = box_aabb
        if x1 < x0: x0, x1 = x1, x0
        if y1 < y0: y0, y1 = y1, y0
        px, py = prompt_xy
        out_interacts.append((
            int(round(x0)), int(round(y0)), int(round(x1)), int(round(y1)),
            int(round(px)), int(round(py)),
            dlg_id, app_f, dis_f, *alt_f, *alt_d,
            kind, tx, ty, sfx_id
        ))

    out_tiles = []
    out_polys = []
    out_doors = []
    out_openables = []
    out_camareas = []
    out_stepzones = []
    out_threadmills = []
    out_presents = []
    out_npcs = []
    out_interacts = []
    out_npc_sprites = []
    out_npc_anims = []
    npc_cell_cache = {}
    npc_yaml_anim_cache = {}
    below_desk_aabbs = []

    ground_sublayer = 0
    order_counter = 0

    def emit_sprite_img(img: Image.Image, props: dict, wx: float, wy: float, sx: float, sy: float,
                        base_layer: int, base_sort_y: int, sort_bottom_pad: int = -1):
        nonlocal ground_sublayer, order_counter
        if props.get("region_enabled") == "true" and "region_rect" in props:
            rx, ry, rw, rh = parse_rect2(props["region_rect"])
            img = img.crop((rx, ry, rx + rw, ry + rh))

        hf = max(1, int(props.get("hframes", "1")))
        vf = max(1, int(props.get("vframes", "1")))
        if hf > 1 or vf > 1:
            fr = int(props.get("frame", "0"))
            fw = max(1, img.width // hf)
            fh = max(1, img.height // vf)
            fc = fr % hf
            fr_r = (fr // hf) % vf
            img = img.crop((fc * fw, fr_r * fh, (fc + 1) * fw, (fr_r + 1) * fh))

        if props.get("flip_h") == "true":
            img = img.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        if props.get("flip_v") == "true":
            img = img.transpose(Image.Transpose.FLIP_TOP_BOTTOM)

        if abs(abs(sx) - 1.0) > 0.05 or abs(abs(sy) - 1.0) > 0.05:
            nw = max(1, int(round(img.width * abs(sx))))
            nh = max(1, int(round(img.height * abs(sy))))
            img = img.resize((nw, nh), Image.Resampling.NEAREST)
            if sx < 0:
                img = img.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
            if sy < 0:
                img = img.transpose(Image.Transpose.FLIP_TOP_BOTTOM)

        ox, oy = parse_vec2(props.get("offset", ""))
        centered = props.get("centered", "true") != "false"
        tl_x = int(round(wx + ox * sx - (img.width / 2.0 if centered else 0.0)))
        tl_y = int(round(wy + oy * sy - (img.height / 2.0 if centered else 0.0)))

        z_idx = int(props.get("z_index", "0"))
        if z_idx > 0:
            layer_id = 2
            cur_sub = min(255, z_idx)
        elif z_idx < 0:
            layer_id = 0
            cur_sub = ground_sublayer
            ground_sublayer += 1
        else:
            layer_id = base_layer
            cur_sub = ground_sublayer if layer_id == 0 else 0
            if layer_id == 0:
                ground_sublayer += 1

        if layer_id == 1 and sort_bottom_pad >= 0:
            bb = img.getbbox()
            vis_bot = tl_y + (bb[3] if bb is not None else img.height)
            sort_y = vis_bot - sort_bottom_pad
        else:
            sort_y = base_sort_y if layer_id == 1 else tl_y

        if img.width <= 256 and img.height <= 256:
            p_i, u0, v0, u1, v1, ha = pack_dedup_image(img)
            out_tiles.append((
                tl_x, tl_y, sort_y, img.width, img.height,
                u0, v0, u1, v1, 0, order_counter, p_i, layer_id, cur_sub, ha & 1
            ))
            order_counter += 1
        else:
            for ty in range(0, img.height, 16):
                th = min(16, img.height - ty)
                for tx in range(0, img.width, 16):
                    tw = min(16, img.width - tx)
                    sub_crop = img.crop((tx, ty, tx + tw, ty + th))
                    if sub_crop.getbbox() is None:
                        continue
                    p_i, u0, v0, u1, v1, ha = pack_dedup_image(sub_crop)
                    out_tiles.append((
                        tl_x + tx, tl_y + ty, sort_y, tw, th,
                        u0, v0, u1, v1, 0, order_counter, p_i, layer_id, cur_sub, ha & 1
                    ))
                    order_counter += 1

    def emit_physics_body(body_node, all_nodes, xform_fn, shape_map):
        col_layer = int(body_node["props"].get("collision_layer", "1"))
        if (col_layer & PLAYER_COLLISION_MASK) == 0:
            return
        sb_path = body_node["path"]
        for cn in all_nodes:
            if cn["parent"] != sb_path or cn["props"].get("disabled") == "true":
                continue
            wx, wy, sx, sy, rot = xform_fn(cn)
            rc, rs = math.cos(rot), math.sin(rot)
            ow_dir = 0
            if cn["props"].get("one_way_collision") == "true":
                deg = math.degrees(rot) % 360.0
                if deg < 45.0 or deg >= 315.0:
                    ow_dir = 1
                elif 45.0 <= deg < 135.0:
                    ow_dir = 4
                elif 135.0 <= deg < 225.0:
                    ow_dir = 2
                else:
                    ow_dir = 3

            def xform_local_pt(px, py):
                lx, ly = px * sx, py * sy
                return (wx + lx * rc - ly * rs, wy + lx * rs + ly * rc)

            pts = []
            if cn["type"] == "CollisionPolygon2D" and "polygon" in cn["props"]:
                pts = [xform_local_pt(px, py) for px, py in parse_pool_vec2(cn["props"]["polygon"])]
            elif cn["type"] == "CollisionShape2D" and "shape" in cn["props"]:
                m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", cn["props"]["shape"])
                if m_s and int(m_s.group(1)) in shape_map:
                    sh = shape_map[int(m_s.group(1))]
                    if sh[0] == "rect":
                        ex, ey = sh[1], sh[2]
                        pts = [xform_local_pt(px, py) for px, py in ((-ex, -ey), (ex, -ey), (ex, ey), (-ex, ey))]
                    elif sh[0] == "circle":
                        r = sh[1]
                        pts = [xform_local_pt(r * math.cos(k * math.pi / 4), r * math.sin(k * math.pi / 4)) for k in range(8)]
                    elif sh[0] == "poly":
                        pts = [xform_local_pt(px, py) for px, py in sh[1]]

            for conv_pts in polygon_to_convex_parts(pts, verify_area=True):
                xs = [p[0] for p in conv_pts]
                ys = [p[1] for p in conv_pts]
                out_polys.append((min(xs), min(ys), max(xs), max(ys), conv_pts, 0, ow_dir))

    def expand_prop_prefab(inst_res_path: str, inst_props: dict, child_overrides: dict,
                           base_wx: float, base_wy: float, base_sx: float, base_sy: float, base_rot: float,
                           vis_ok: bool, base_layer: int, base_sort_y: int):
        if inst_res_path not in prefab_cache:
            prefab_cache[inst_res_path] = parse_tscn_scene(res_to_path(inst_res_path), tileset_cache, img_cache)
        (p_ext_res, p_ext_imgs, p_shapes, _, _, p_nodes, p_by_path, _, _, _, _) = prefab_cache[inst_res_path]

        root_node = p_by_path.get(".")
        if root_node is not None and "position" not in inst_props and "position" in root_node["props"]:
            lx, ly = parse_vec2(root_node["props"]["position"])
            c, s = math.cos(base_rot), math.sin(base_rot)
            base_wx += (lx * base_sx) * c - (ly * base_sy) * s
            base_wy += (lx * base_sx) * s + (ly * base_sy) * c

        def get_merged_props(pn):
            merged = dict(pn["props"])
            if pn["path"] == ".":
                for k, v in inst_props.items():
                    if k not in ("position", "scale", "rotation", "rotation_degrees", "_override_img"):
                        merged[k] = v
                ov_img = inst_props.get("_override_img")
            else:
                ov = child_overrides.get(pn["path"])
                ov_img = None
                if ov:
                    merged.update(ov["props"])
                    ov_img = ov.get("override_img")
            return merged, ov_img

        def get_prefab_xform(pn):
            chain = []
            cur = pn
            while cur is not None and cur["parent"] is not None:
                chain.append(cur)
                cur = p_by_path.get(cur["parent"])
            wx, wy, sx, sy, rot = base_wx, base_wy, base_sx, base_sy, base_rot
            for node in reversed(chain):
                mprops, _ = get_merged_props(node)
                lx, ly = parse_vec2(mprops["position"]) if "position" in mprops else (0.0, 0.0)
                c, s = math.cos(rot), math.sin(rot)
                wx += (lx * sx) * c - (ly * sy) * s
                wy += (lx * sx) * s + (ly * sy) * c
                if "scale" in mprops:
                    nsx, nsy = parse_vec2(mprops["scale"])
                    sx *= nsx
                    sy *= nsy
                if "rotation" in mprops:
                    rot += float(mprops["rotation"])
                elif "rotation_degrees" in mprops:
                    rot += math.radians(float(mprops["rotation_degrees"]))
            return wx, wy, sx, sy, rot

        def is_prefab_node_hidden(pn):
            cur = pn
            while cur is not None:
                mprops, _ = get_merged_props(cur)
                if mprops.get("visible") == "false":
                    return True
                p = cur["parent"]
                cur = p_by_path.get(p) if (p is not None and p != ".") else None
            return False

        def extract_area_interact(area_node, area_props, default_dlg):
            awx, awy, asx, asy, arot = get_prefab_xform(area_node)
            box = shape_aabb(None, {}, awx, awy, asx, asy, arot)
            bx, by = parse_vec2(area_props["button_offset"]) if "button_offset" in area_props else (None, None)

            for cn in p_nodes:
                if cn["parent"] != area_node["path"]:
                    continue
                cmprops, _ = get_merged_props(cn)
                if cn["name"] == "CollisionShape2D" or cn["type"] == "CollisionShape2D":
                    if cmprops.get("disabled") == "true":
                        continue
                    cwx, cwy, csx, csy, crot = get_prefab_xform(cn)
                    sid = None
                    s_map = p_shapes
                    ov = child_overrides.get(cn["path"])
                    if ov and "shape" in ov["props"]:
                        m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", ov["props"]["shape"])
                        if m_s and int(m_s.group(1)) in inline_shapes:
                            sid = int(m_s.group(1))
                            s_map = inline_shapes
                    elif "shape" in cmprops:
                        m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", cmprops["shape"])
                        if m_s:
                            sid = int(m_s.group(1))
                    box = shape_aabb(sid, s_map, cwx, cwy, csx, csy, crot)
                elif cn["name"] == "ButtonPrompt" and bx is None:
                    if "offset" in cmprops:
                        bx, by = parse_vec2(cmprops["offset"])
                    elif "position" in cmprops:
                        bx, by = parse_vec2(cmprops["position"])

            if bx is None:
                bx, by = 0.0, 0.0
            if not inst_res_path.endswith("Present.tscn"):
                emit_interact_entry(area_props, default_dlg, box, (awx + bx, awy + by))

        default_root_dlg = (
            "Reusable/vendingmachine"
            if inst_res_path.endswith(("VendingMachine.tscn", "VendingMachineExterior.tscn"))
            else ""
        )

        for pn in p_nodes:
            mprops, ov_img = get_merged_props(pn)
            if pn["type"] == "Sprite" and vis_ok and not is_prefab_node_hidden(pn):
                img = ov_img
                if img is None and "texture" in mprops:
                    m_ext = re.search(r"ExtResource\(\s*(\d+)\s*\)", mprops["texture"])
                    if m_ext:
                        img = p_ext_imgs.get(int(m_ext.group(1)))
                if img is not None:
                    wx, wy, sx, sy, _ = get_prefab_xform(pn)
                    emit_sprite_img(img, mprops, wx, wy, sx, sy, base_layer, base_sort_y)
            elif pn["type"] in ("StaticBody2D", "KinematicBody2D"):
                emit_physics_body(pn, p_nodes, get_prefab_xform, p_shapes)
            elif pn["type"] == "Area2D" and pn["name"] == "interact":
                root_mprops, _ = get_merged_props(root_node) if root_node is not None else (inst_props, None)
                if root_mprops.get("dialog", "").strip('"') or "_all_dialog" in root_mprops:
                    extract_area_interact(pn, root_mprops, "")
            elif pn["instance_ext"] is not None:
                sub_path = p_ext_res.get(pn["instance_ext"], ("", "", ""))[1]
                if sub_path == "res://Nodes/Reusables/interact_dialog.tscn":
                    extract_area_interact(pn, mprops, default_root_dlg)
                elif sub_path in PROP_PREFABS:
                    wx, wy, sx, sy, rot = get_prefab_xform(pn)
                    sub_ov_img = ov_img
                    if sub_ov_img is None and "texture" in mprops:
                        m_ext = re.search(r"ExtResource\(\s*(\d+)\s*\)", mprops["texture"])
                        if m_ext:
                            sub_ov_img = p_ext_imgs.get(int(m_ext.group(1)))
                    sub_inst_props = dict(mprops)
                    if sub_ov_img is not None:
                        sub_inst_props["_override_img"] = sub_ov_img
                    expand_prop_prefab(
                        sub_path, sub_inst_props, {},
                        wx, wy, sx, sy, rot,
                        vis_ok and not is_prefab_node_hidden(pn),
                        base_layer, base_sort_y,
                    )

    # Unified scene-tree traversal preserves exact draw order across mixed Sprites, Prefabs & TileMaps
    for idx_n, n in enumerate(nodes):
        if n["instance_ext"] is not None and not is_flag_skipped(n):
            inst_path = ext_res.get(n["instance_ext"], ("", "", ""))[1]
            if inst_path in PROP_PREFABS:
                wx, wy, sx, sy, rot = get_world_transform(n)
                inst_prefix = n["path"] + "/"
                child_overrides = {}
                for cn in nodes:
                    if cn["path"].startswith(inst_prefix):
                        rel = cn["path"][len(inst_prefix):]
                        ov_img = None
                        if "texture" in cn["props"]:
                            m_e = re.search(r"ExtResource\(\s*(\d+)\s*\)", cn["props"]["texture"])
                            if m_e:
                                ov_img = ext_imgs.get(int(m_e.group(1)))
                        child_overrides[rel] = {"props": cn["props"], "override_img": ov_img}

                inst_props = dict(n["props"])
                if "texture" in n["props"]:
                    m_e = re.search(r"ExtResource\(\s*(\d+)\s*\)", n["props"]["texture"])
                    if m_e:
                        inst_props["_override_img"] = ext_imgs.get(int(m_e.group(1)))

                layer_id = classify_layer(n, inst_path)
                sort_y = get_objects_ysort_y(n, wy) if layer_id == 1 else int(round(wy))
                
                # Calculate vis_ok to exclude Present.tscn from sprite baking
                vis_ok = (not is_visual_skipped(n) and not inst_path.endswith("Present.tscn"))
                
                expand_prop_prefab(
                    inst_path, inst_props, child_overrides,
                    wx, wy, sx, sy, rot,
                    vis_ok,  # Pass vis_ok instead of `not is_visual_skipped(n)`
                    layer_id, sort_y,
                )

        elif n["type"] == "Sprite":
            if is_visual_skipped(n) or is_instanced_child_sprite(n) or "Parallax" in n["path"]:
                continue
            tex_prop = n["props"].get("texture", "")
            m_ext = re.search(r"ExtResource\(\s*(\d+)\s*\)", tex_prop)
            if not m_ext:
                continue
            img = ext_imgs.get(int(m_ext.group(1)))
            if img is None:
                continue
            wx, wy, sx, sy = get_world_pos_and_scale(n)
            layer_id = classify_layer(n)
            sort_y = get_objects_ysort_y(n, wy) if layer_id == 1 else int(round(wy))
            s_pad = -1
            if layer_id == 1 and n["parent"] == ".":
                if n["name"].endswith("Desk"):
                    s_pad = 12
                elif n["name"].endswith("Rails"):
                    s_pad = 8
            emit_sprite_img(img, n["props"], wx, wy, sx, sy, layer_id, sort_y, sort_bottom_pad=s_pad)

        elif n["type"] == "AnimatedSprite":
            if is_visual_skipped(n) or is_instanced_child_sprite(n) or "Parallax" in n["path"]:
                continue
            m_fr = re.search(r"SubResource\(\s*(\d+)\s*\)", n["props"].get("frames", ""))
            if not m_fr:
                continue
            sf_entry = sprite_frames_res.get(int(m_fr.group(1)))
            if not sf_entry:
                continue
            flist, sf_fps = sf_entry
            frame_imgs = []
            for rtype, rid in flist:
                if rtype == "SubResource" and rid in atlas_textures:
                    eid, rect = atlas_textures[rid]
                    src = ext_imgs.get(eid)
                    if src is not None:
                        frame_imgs.append(src.crop((rect[0], rect[1], rect[0] + rect[2], rect[1] + rect[3])))
                elif rtype == "ExtResource" and rid in ext_imgs:
                    frame_imgs.append(ext_imgs[rid])
            if not frame_imgs:
                continue

            if len(frame_imgs) <= MAX_ANIM_FRAMES:
                sampled = frame_imgs
            else:
                sampled = [frame_imgs[(idx * len(frame_imgs)) // MAX_ANIM_FRAMES] for idx in range(MAX_ANIM_FRAMES)]
                sf_fps = sf_fps * (float(MAX_ANIM_FRAMES) / float(len(frame_imgs)))

            f0_img = sampled[0]
            if f0_img.width > 512 or f0_img.height > 512:
                continue

            wx, wy, sx, sy = get_world_pos_and_scale(n)
            ox, oy = parse_vec2(n["props"].get("offset", ""))
            centered = n["props"].get("centered", "true") != "false"
            tl_x = int(round(wx + ox - (f0_img.width / 2.0 if centered else 0.0)))
            tl_y = int(round(wy + oy - (f0_img.height / 2.0 if centered else 0.0)))

            frames_list = []
            ha = 0
            for fimg in sampled:
                if img_has_translucent_alpha(fimg):
                    ha = 1
                p_i, u0, v0, u1, v1, _ = pack_dedup_image(fimg)
                frames_list.append((p_i, u0, v0, u1, v1))
            water_anims.append((len(frames_list), max(10, int(round(sf_fps * 10.0))), frames_list))
            wid = len(water_anims)
            f0 = frames_list[0]

            layer_id = classify_layer(n)
            cur_sub = ground_sublayer if layer_id == 0 else 0
            if layer_id == 0:
                ground_sublayer += 1
            sort_y = get_objects_ysort_y(n, wy) if layer_id == 1 else tl_y

            out_tiles.append((
                tl_x, tl_y, sort_y, f0_img.width, f0_img.height,
                f0[1], f0[2], f0[3], f0[4], wid, order_counter, f0[0], layer_id, cur_sub, ha & 1
            ))
            order_counter += 1

        elif n["type"] == "TileMap":
            if is_flag_skipped(n) or "tile_data" not in n["props"] or "tile_set" not in n["props"]:
                continue
            td = parse_pool_ints(n["props"]["tile_data"])
            if not td:
                continue
            ts = get_tileset(n["props"]["tile_set"])
            if ts is None:
                continue
            t_ext_imgs, t_ext_anim_imgs, sub_shapes, tileset = ts

            ox_f, oy_f = get_world_pos(n)
            ox, oy = int(round(ox_f)), int(round(oy_f))
            cw_f, ch_f = parse_vec2(n["props"].get("cell_size", "Vector2( 16, 16 )"))
            cw, ch = (int(round(cw_f)), int(round(ch_f))) if cw_f > 0 else (16, 16)
            tile_origin = int(n["props"].get("cell_tile_origin", "0"))
            cell_y_sort = n["props"].get("cell_y_sort") == "true"
            col_layer = int(n["props"].get("collision_layer", "1"))
            vis_ok = not is_visual_skipped(n)

            layer_id = classify_layer(n)
            if map_slug == "podunk":
                if n["path"] in ("Ground2/Bridge1", "BelowPlayer1/Bridge2", "Objects/Bridge3"):
                    group_id = 1
                elif n["path"] == "NoCollisionsUnder/UnderBridge":
                    group_id = 2
                elif n["path"] in ("Ground/CliffsBridge1", "Ground/CliffsBridge2"):
                    group_id = 3
                else:
                    group_id = 0
            else:
                group_id = 0

            is_group_tilemap = (layer_id == 1 and not cell_y_sort)
            cur_sub = ground_sublayer if (vis_ok and layer_id == 0) else 0
            if vis_ok and layer_id == 0:
                ground_sublayer += 1
            collides_with_player = ((col_layer & PLAYER_COLLISION_MASK) != 0) or (group_id == 2)

            def get_tm_atlas(tex_id: int, sx: int, sy: int, sw: int, sh: int, tr: bool, fx: bool, fy: bool):
                if tex_id in t_ext_anim_imgs:
                    wkey = (id(ts), sx, sy, sw, sh, tr, fx, fy)
                    if wkey in water_cache:
                        wid, ha = water_cache[wkey]
                        f0 = water_anims[wid - 1][2][0]
                        return f0[0], f0[1], f0[2], f0[3], f0[4], wid, ha
                    frames_list = []
                    ha = 0
                    for fimg in t_ext_anim_imgs[tex_id][:MAX_ANIM_FRAMES]:
                        crop = apply_xform_img(fimg.crop((sx, sy, sx + sw, sy + sh)), tr, fx, fy)
                        if img_has_translucent_alpha(crop):
                            ha = 1
                        frames_list.append(pack_tile_sprite(crop))
                    water_anims.append((len(frames_list), 50, frames_list))
                    wid = len(water_anims)
                    water_cache[wkey] = (wid, ha)
                    f0 = frames_list[0]
                    return f0[0], f0[1], f0[2], f0[3], f0[4], wid, ha

                key = (id(ts), tex_id, sx, sy, sw, sh, tr, fx, fy)
                if key in tile_cache:
                    p, u0, v0, u1, v1, ha = tile_cache[key]
                    return p, u0, v0, u1, v1, 0, ha
                src_img = t_ext_imgs.get(tex_id)
                if src_img is None:
                    return None
                crop = apply_xform_img(src_img.crop((sx, sy, sx + sw, sy + sh)), tr, fx, fy)
                p, u0, v0, u1, v1, ha = pack_dedup_image(crop)
                tile_cache[key] = (p, u0, v0, u1, v1, ha)
                return p, u0, v0, u1, v1, 0, ha

            z_ground_subs = {}
            for k in range(0, len(td) - 2, 3):
                pos_key = td[k]
                raw_id = td[k + 1] & 0xFFFFFFFF
                sub_val = td[k + 2] & 0xFFFFFFFF

                cx = struct.unpack("<h", struct.pack("<H", pos_key & 0xFFFF))[0]
                cy = struct.unpack("<h", struct.pack("<H", (pos_key >> 16) & 0xFFFF))[0]
                tid = raw_id & 0x1FFFFFFF
                flip_x = (raw_id & (1 << 29)) != 0
                flip_y = (raw_id & (1 << 30)) != 0
                transpose = (raw_id & (1 << 31)) != 0
                sub_x = sub_val & 0xFFFF
                sub_y = (sub_val >> 16) & 0xFFFF

                tdef = tileset.get(tid)
                if tdef is None or tdef["tex_id"] is None:
                    continue

                rx, ry, rw, rh = tdef["region"]
                if tdef["tile_mode"] == 0:
                    sx, sy, sw, sh = rx, ry, rw, rh
                else:
                    tw, th = tdef["tile_size"]
                    sp = tdef["spacing"]
                    sx = rx + sub_x * (tw + sp)
                    sy = ry + sub_y * (th + sp)
                    sw, sh = tw, th

                base_x = ox + cx * cw
                base_y = oy + cy * ch
                tx_off, ty_off = tdef["tex_offset"]

                if vis_ok:
                    atlas = get_tm_atlas(tdef["tex_id"], sx, sy, sw, sh, transpose, flip_x, flip_y)
                    if atlas is not None:
                        page_i, u0, v0, u1, v1, wid, ha = atlas
                        draw_w = sh if transpose else sw
                        draw_h = sw if transpose else sh
                        draw_x = base_x + tx_off
                        draw_y = base_y + ty_off
                        tz = tdef.get("z_index", 0)
                        if tz > 0:
                            tile_layer = 2
                            tile_sub = min(255, tz)
                        elif tz < 0:
                            tile_layer = 0
                            if tz not in z_ground_subs:
                                z_ground_subs[tz] = ground_sublayer
                                ground_sublayer += 1
                            tile_sub = z_ground_subs[tz]
                        else:
                            tile_layer = layer_id
                            tile_sub = cur_sub

                        if is_group_tilemap:
                            sort_y = oy
                        elif tile_origin == 2:
                            sort_y = base_y + ch
                        else:
                            sort_y = base_y

                        is_below = 1 if (tile_layer == 0 and n["name"].startswith("Below")) else 0
                        if is_below and "Desk" in tdef.get("name", ""):
                            below_desk_aabbs.append((idx_n, draw_x, draw_y, draw_x + draw_w, draw_y + draw_h))
                        flags = (ha & 1) | ((group_id & 3) << 1) | ((is_below & 1) << 3)
                        out_tiles.append((
                            draw_x, draw_y, sort_y, draw_w, draw_h,
                            u0, v0, u1, v1, wid, order_counter, page_i, tile_layer, tile_sub, flags
                        ))
                        order_counter += 1

                if collides_with_player:
                    matched_shapes = []
                    if tdef["tile_mode"] == 0:
                        if tdef["shapes"]:
                            for sh_entry in tdef["shapes"]:
                                matched_shapes.append((sh_entry["shape_id"], sh_entry["xform"]))
                        elif tdef["single_shape"] is not None:
                            matched_shapes.append((tdef["single_shape"], tdef["single_xform"]))
                    else:
                        for sh_entry in tdef["shapes"]:
                            if sh_entry["coord"] == (sub_x, sub_y):
                                matched_shapes.append((sh_entry["shape_id"], sh_entry["xform"]))

                    for shape_id, xf in matched_shapes:
                        poly_list = sub_shapes.get(shape_id)
                        if not poly_list:
                            continue
                        for pts in poly_list:
                            if len(pts) < 2:
                                continue
                            a, b, c, d, tx, ty = xf
                            sh_ox, sh_oy = tdef["shape_offset"]
                            if sh_ox == 0 and sh_oy == 0 and tx == 0.0 and ty == 0.0 and (tx_off != 0 or ty_off != 0):
                                needs_tex_off = (sh > ch or sw > cw) if tdef["tile_mode"] != 0 else (max(p[1] for p in pts) > ch or max(p[0] for p in pts) > cw)
                                if needs_tex_off:
                                    sh_ox, sh_oy = tx_off, ty_off

                            wpts = []
                            ref_w = cw if tdef["tile_mode"] != 0 else sw
                            ref_h = ch if tdef["tile_mode"] != 0 else sh
                            for px, py in pts:
                                lx = a * px + c * py + tx
                                ly = b * px + d * py + ty
                                if transpose:
                                    lx, ly = ly, lx
                                    rw_cur, rh_cur = ref_h, ref_w
                                else:
                                    rw_cur, rh_cur = ref_w, ref_h
                                if flip_x:
                                    lx = rw_cur - lx
                                if flip_y:
                                    ly = rh_cur - ly
                                wpts.append((base_x + sh_ox + lx, base_y + sh_oy + ly))

                            for conv_pts in polygon_to_convex_parts(wpts):
                                xs = [p[0] for p in conv_pts]
                                ys = [p[1] for p in conv_pts]
                                out_polys.append((min(xs), min(ys), max(xs), max(ys), conv_pts, group_id, 0))

    for n in nodes:
        if n["type"] in ("StaticBody2D", "KinematicBody2D") and not is_flag_skipped(n):
            emit_physics_body(n, nodes, get_world_transform, inline_shapes)

    for idx_n, n in enumerate(nodes):
        if n["instance_ext"] is None or is_flag_skipped(n):
            continue
        inst_path = ext_res.get(n["instance_ext"], ("", "", ""))[1]
        wx, wy, sx, sy = get_world_pos_and_scale(n)

        if inst_path == "res://Nodes/Overworld/Door.tscn":
            if sx == 0.0: sx = 1.0
            if sy == 0.0: sy = 1.0
            col_pos = (4.0, 4.0)
            col_ext = (4.0, 4.0)
            pos2d = (4.0, 4.0)
            for cn in nodes:
                if cn["parent"] != n["path"]:
                    continue
                if cn["name"] == "CollisionShape2D":
                    if "position" in cn["props"]:
                        col_pos = parse_vec2(cn["props"]["position"])
                    if "shape" in cn["props"]:
                        m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", cn["props"]["shape"])
                        if m_s and int(m_s.group(1)) in inline_shapes and inline_shapes[int(m_s.group(1))][0] == "rect":
                            col_ext = inline_shapes[int(m_s.group(1))][1:]
                elif cn["name"] == "Position2D" and "position" in cn["props"]:
                    pos2d = parse_vec2(cn["props"]["position"])

            x0 = int(round(wx + (col_pos[0] - col_ext[0]) * sx))
            y0 = int(round(wy + (col_pos[1] - col_ext[1]) * sy))
            x1 = int(round(wx + (col_pos[0] + col_ext[0]) * sx))
            y1 = int(round(wy + (col_pos[1] + col_ext[1]) * sy))
            if x1 < x0: x0, x1 = x1, x0
            if y1 < y0: y0, y1 = y1, y0

            tscene = n["props"].get("targetScene", "").strip('"')
            if tscene:
                target_slug = slugify_map(tscene)
                dst_ox, dst_oy = player_offsets.get(target_slug, (0.0, 0.0))
                tx = int(round(float(n["props"].get("targetX", "0")) + dst_ox))
                ty = int(round(float(n["props"].get("targetY", "0")) - 7.0 + dst_oy))
                is_same = 0
            else:
                tx = int(round(wx + pos2d[0] * sx))
                ty = int(round(wy + pos2d[1] * sy)) - 7
                is_same = 1
                target_slug = ""

            dx, dy = parse_vec2(n["props"].get("dir", "Vector2( 0, 0 )"))
            if abs(dy) >= abs(dx) and abs(dy) > 0.5:
                ddir = 0 if dy > 0 else 3
            elif abs(dx) > 0.5:
                ddir = 1 if dx < 0 else 2
            else:
                ddir = -1

            snd_raw = n["props"].get("sound", "").strip('"')
            if snd_raw == "Stairs_Up.mp3":
                sfx_in = 2
            elif snd_raw == "Stairs_Down.mp3":
                sfx_in = 3
            elif snd_raw and snd_raw != "None":
                sfx_in = 1
            else:
                sfx_in = 0
            end_raw = n["props"].get("end_sound", "").strip('"')
            sfx_out = 1 if (end_raw and end_raw != "None") else 0
            out_doors.append((x0, y0, x1, y1, tx, ty, ddir, is_same, sfx_in, sfx_out, target_slug))

        elif inst_path == "res://Nodes/Overworld/Objects/Openable Door.tscn":
            sp_prop = n["props"].get("sprite", "")
            m_ext = re.search(r"ExtResource\(\s*(\d+)\s*\)", sp_prop)
            if not m_ext:
                continue
            dimg = ext_imgs.get(int(m_ext.group(1)))
            if dimg is None:
                continue
            d_ox, d_oy = parse_vec2(n["props"].get("door_offset", "Vector2( 0, -16 )"))
            p_i, u0, v0, u1, v1, ha = pack_dedup_image(dimg)
            dsx = int(round(wx + d_ox - (dimg.width / 2.0)))
            dsy = int(round(wy + d_oy + 8.0 - (dimg.height / 2.0)))
            sort_y = int(round(wy))
            ty_c = wy + d_oy + 17.5
            is_locked = 1 if (
                n["props"].get("key", '""').strip('"') != ""
                or n["props"].get("blocked") == "true"
                or n["props"].get("locked") == "true"
                or n["props"].get("one_way") == "true"
            ) else 0
            out_openables.append((
                int(round(wx - 16)), int(round(ty_c - 19.5)),
                int(round(wx + 16)), int(round(ty_c + 19.5)),
                dsx, dsy, sort_y, dimg.width, dimg.height, u0, v0, u1, v1, p_i, is_locked, ha & 1
            ))
            if is_locked:
                bx0 = int(round(wx - 16.0))
                bx1 = int(round(wx + 16.0))
                by0 = int(round(wy + d_oy + 24.0))
                by1 = int(round(wy + d_oy + 32.0))
                bpts = [(bx0, by0), (bx1, by0), (bx1, by1), (bx0, by1)]
                out_polys.append((bx0, by0, bx1, by1, bpts, 0, 0))

        elif inst_path == "res://Nodes/Overworld/camarea.tscn":
            col_pos = (0.0, 0.0)
            col_ext = None
            for cn in nodes:
                if cn["parent"] == n["path"] and cn["name"] == "CollisionShape2D":
                    if "position" in cn["props"]:
                        col_pos = parse_vec2(cn["props"]["position"])
                    if "shape" in cn["props"]:
                        m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", cn["props"]["shape"])
                        if m_s and int(m_s.group(1)) in inline_shapes and inline_shapes[int(m_s.group(1))][0] == "rect":
                            col_ext = inline_shapes[int(m_s.group(1))][1:]
            if col_ext is None:
                continue
            cx_w = wx + col_pos[0] * sx
            cy_w = wy + col_pos[1] * sy
            ex, ey = col_ext[0] * abs(sx), col_ext[1] * abs(sy)
            if cy_w > 1500 and map_slug == "nintens_house":
                continue
            tx0, ty0 = int(round(cx_w - ex)), int(round(cy_w - ey))
            tx1, ty1 = int(round(cx_w + ex)), int(round(cy_w + ey))

            ll, lt, lr, lb = tx0, ty0, tx1, ty1
            cr_path = n["props"].get("cam_rect_path", "")
            if cr_path and ".." in cr_path:
                parent_node = by_path.get(n["parent"])
                if parent_node and parent_node["type"] == "ReferenceRect":
                    pwx, pwy = get_world_pos(parent_node)
                    ml = float(parent_node["props"].get("margin_left", "0"))
                    mt = float(parent_node["props"].get("margin_top", "0"))
                    mr = float(parent_node["props"].get("margin_right", str(ml + 320)))
                    mb = float(parent_node["props"].get("margin_bottom", str(mt + 180)))
                    ll = int(round(pwx))
                    lt = int(round(pwy))
                    lr = int(round(pwx + (mr - ml)))
                    lb = int(round(pwy + (mb - mt)))

            off_x, off_y = parse_vec2(n["props"].get("camera_offset", "Vector2( 0, 0 )"))
            out_camareas.append((tx0, ty0, tx1, ty1, ll, lt, lr, lb, int(round(off_x)), int(round(off_y))))

        elif inst_path == "res://Nodes/Reusables/stepping sounds.tscn":
            snd_name = n["props"].get("entering_sound", '"grass"').strip('"').lower()
            surf_id = SURFACE_IDS.get(snd_name, 0)
            area_path = n["path"]
            for cn in nodes:
                if cn["parent"] != area_path or cn["props"].get("disabled") == "true":
                    continue
                cwx, cwy, csx, csy = get_world_pos_and_scale(cn)
                gid = 1 if (map_slug == "podunk" and cn["name"] in ("CollisionPolygon2D28", "CollisionPolygon2D29")) else 0
                pts = []
                if cn["type"] == "CollisionPolygon2D" and "polygon" in cn["props"]:
                    pts = [(cwx + px * csx, cwy + py * csy) for px, py in parse_pool_vec2(cn["props"]["polygon"])]
                elif cn["type"] == "CollisionShape2D" and "shape" in cn["props"]:
                    m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", cn["props"]["shape"])
                    if m_s and int(m_s.group(1)) in inline_shapes:
                        sh = inline_shapes[int(m_s.group(1))]
                        if sh[0] == "rect":
                            ex, ey = sh[1] * abs(csx), sh[2] * abs(csy)
                            pts = [(cwx - ex, cwy - ey), (cwx + ex, cwy - ey), (cwx + ex, cwy + ey), (cwx - ex, cwy + ey)]
                        elif sh[0] == "circle":
                            r = sh[1] * max(abs(csx), abs(csy))
                            pts = [(cwx + r * math.cos(k * math.pi / 4), cwy + r * math.sin(k * math.pi / 4)) for k in range(8)]
                        elif sh[0] == "poly":
                            pts = [(cwx + px * csx, cwy + py * csy) for px, py in sh[1]]
                for conv_pts in polygon_to_convex_parts(pts, verify_area=True):
                    xs = [p[0] for p in conv_pts]
                    ys = [p[1] for p in conv_pts]
                    out_stepzones.append((min(xs), min(ys), max(xs), max(ys), conv_pts, surf_id, gid))

        elif inst_path == "res://Nodes/Reusables/threadmill.tscn":
            col_pos = (4.0, 4.0)
            col_ext = (4.0, 4.0)
            for cn in nodes:
                if cn["parent"] != n["path"]:
                    continue
                if cn["name"] == "CollisionShape2D":
                    if "position" in cn["props"]:
                        col_pos = parse_vec2(cn["props"]["position"])
                    if "shape" in cn["props"]:
                        m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", cn["props"]["shape"])
                        if m_s and int(m_s.group(1)) in inline_shapes and inline_shapes[int(m_s.group(1))][0] == "rect":
                            col_ext = inline_shapes[int(m_s.group(1))][1:]

            if sx == 0.0: sx = 1.0
            if sy == 0.0: sy = 1.0
            x0 = int(round(wx + (col_pos[0] - col_ext[0]) * sx))
            y0 = int(round(wy + (col_pos[1] - col_ext[1]) * sy))
            x1 = int(round(wx + (col_pos[0] + col_ext[0]) * sx))
            y1 = int(round(wy + (col_pos[1] + col_ext[1]) * sy))
            if x1 < x0: x0, x1 = x1, x0
            if y1 < y0: y0, y1 = y1, y0

            mv_x, mv_y = parse_vec2(n["props"].get("movement_direction", "Vector2( 0, 0 )"))
            vx_100 = int(round(mv_x * 60.0 * 100.0))
            vy_100 = int(round(mv_y * 60.0 * 100.0))
            if abs(mv_y) >= abs(mv_x) and abs(mv_y) > 0.01:
                tdir = 0 if mv_y > 0 else 3
            elif abs(mv_x) > 0.01:
                tdir = 1 if mv_x < 0 else 2
            else:
                tdir = -1
            out_threadmills.append((x0, y0, x1, y1, vx_100, vy_100, tdir))

        elif inst_path == "res://Nodes/Reusables/npc.tscn":
            sp_raw = n["props"].get("sprite", "").strip('"')
            if not sp_raw or n["props"].get("debug_npc") == "true":
                continue
            if sp_raw.startswith("res://"):
                sp_path = res_to_path(sp_raw)
            else:
                sp_path = ENCORE_ROOT / "Graphics" / "Character Sprites" / f"{sp_raw}.png"
            if not sp_path.exists():
                continue

            if sp_path not in img_cache:
                img_cache[sp_path] = Image.open(sp_path).convert("RGBA")
            sp_img = img_cache[sp_path]

            yml_raw = n["props"].get("yaml", "").strip('"')
            if yml_raw:
                yml_path = res_to_path(yml_raw)
            elif "Npcs" not in sp_raw and "Enemies" not in sp_raw:
                yml_path = ENCORE_ROOT / "Data" / "Animations" / "PartyMember.yaml"
            else:
                yml_path = ENCORE_ROOT / "Data" / "Animations" / "4dir.yaml"
            if yml_path not in npc_anim_cache:
                npc_anim_cache[yml_path] = parse_anim_yaml(yml_path)
            anim_def = npc_anim_cache[yml_path]

            cols = max(1, anim_def["size"][0])
            rows = max(1, anim_def["size"][1])
            cw = max(1, sp_img.width // cols)
            ch = max(1, sp_img.height // rows)
            one_based = True  # character_sprite.gd always subtracts 1

            # Offset matches character_sprite.gd: -frame_h/2 + yaml.offset + sprite_offset + (0, 9) in npc.tscn
            sox, soy = parse_vec2(n["props"].get("sprite_offset", "Vector2( 0, 0 )"))
            yox, yoy = anim_def["offset"][0], anim_def["offset"][1]
            def_off_y = -int(sp_img.height / float(rows * 2))

            def pack_even_npc_sprite(cropped: Image.Image, fx: int, fy: int) -> int:
                pad_l = fx & 1
                pad_t = fy & 1
                fx -= pad_l
                fy -= pad_t
                sw = (cropped.width + pad_l + 1) & ~1
                sh = (cropped.height + pad_t + 1) & ~1
                padded = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
                padded.paste(cropped, (pad_l, pad_t))
                p_i, u0, v0, u1, v1, _ = pack_dedup_image(padded)
                sid = len(out_npc_sprites)
                out_npc_sprites.append((u0, v0, u1, v1, fx, fy, sw, sh, p_i))
                return sid

            def get_npc_sprite_frame(cell_idx: int) -> int:
                ck = (sp_path, cell_idx, int(round(sox)), int(round(soy)), yox, yoy)
                if ck in npc_cell_cache:
                    return npc_cell_cache[ck]
                if cell_idx < 0 or cell_idx >= cols * rows:
                    cell_idx = 0
                r, c = divmod(cell_idx, cols)
                sub = sp_img.crop((c * cw, r * ch, (c + 1) * cw, (r + 1) * ch))
                bb = sub.getbbox()
                if bb is None:
                    p_i, u0, v0, u1, v1, _ = pack_dedup_image(Image.new("RGBA", (2, 2), (0, 0, 0, 0)))
                    sid = len(out_npc_sprites)
                    out_npc_sprites.append((u0, v0, u1, v1, 0, 0, 0, 0, p_i))
                    npc_cell_cache[ck] = sid
                    return sid
                cropped = sub.crop(bb)
                fx = (bb[0] - ((cw + 1) // 2)) + yox + int(round(sox))
                fy = (bb[1] - (ch // 2)) + def_off_y + yoy + int(round(soy)) + 9
                sid = pack_even_npc_sprite(cropped, fx, fy)
                npc_cell_cache[ck] = sid
                return sid

            def get_npc_anim_id(anim_key: str) -> int:
                if anim_key not in anim_def["animations"]:
                    return 0xFFFF
                ak = (sp_path, yml_path, anim_key, int(round(sox)), int(round(soy)))
                if ak in npc_yaml_anim_cache:
                    return npc_yaml_anim_cache[ak]
                ya = anim_def["animations"][anim_key]
                dirs_f = [[0] * 8 for _ in range(8)]
                dirs_d = [[200] * 8 for _ in range(8)]
                dlen = [0] * 8
                for d_i in range(min(8, len(ya["dirs"]))):
                    seq = ya["dirs"][d_i]
                    dlen[d_i] = min(8, len(seq))
                    for f_i in range(dlen[d_i]):
                        raw_fid, dur = seq[f_i]
                        cidx = (raw_fid - 1) if one_based else raw_fid
                        dirs_f[d_i][f_i] = get_npc_sprite_frame(cidx)
                        dirs_d[d_i][f_i] = max(16, int(round(dur * 1000.0)))
                aid = len(out_npc_anims)
                out_npc_anims.append((anim_key, dirs_f, dirs_d, dlen, ya["loop"]))
                npc_yaml_anim_cache[ak] = aid
                return aid

            idle_key = n["props"].get("idle_animation", '"Idle"').strip('"')
            if idle_key not in anim_def["animations"]:
                idle_key = "Idle" if "Idle" in anim_def["animations"] else next(iter(anim_def["animations"]), "Idle")
            idle_aid = get_npc_anim_id(idle_key)
            walk_aid = get_npc_anim_id("Walk")
            talk_aid = get_npc_anim_id("Talk")
            dir_cnt = len(anim_def["animations"].get(idle_key, {}).get("dirs", [[]]))

            # Shadow sprite frame
            sh_img = Image.open(ENCORE_ROOT / "Graphics" / "Character Sprites" / "Shadow.png").convert("RGBA")
            sh_sid = pack_even_npc_sprite(sh_img, -((sh_img.width + 1) // 2), 7 - (sh_img.height // 2))

            # Direction
            idx_v = parse_vec2(n["props"].get("initial_dir", "Vector2( 0, 1 )"))
            if idx_v == (0.0, 0.0):
                idx_v = (0.0, 1.0)
            if dir_cnt == 2:
                ndir = 0 if idx_v[0] < 0 else 1
            elif abs(idx_v[1]) >= abs(idx_v[0]):
                ndir = 0 if idx_v[1] > 0 else 3
            else:
                ndir = 1 if idx_v[0] < 0 else 2

            # Dialog & flags
            dlg_name = n["props"].get("dialog", "").strip('"')
            dlg_id = dlg_reg.register_dialog(dlg_name) if dlg_name else -1
            app_f = dlg_reg.intern_flag(n["props"].get("appear_flag", "").strip('"'))
            dis_f = dlg_reg.intern_flag(n["props"].get("disappear_flag", "").strip('"'))
            alt_f = [-1] * 4
            alt_d = [-1] * 4
            if "_all_dialog" in n["props"]:
                pairs = re.findall(r'PoolStringArray\(\s*"([^"]*)"\s*,\s*"([^"]*)"\s*\)', n["props"]["_all_dialog"])
                for pi, (fl_s, dl_s) in enumerate(pairs[:4]):
                    alt_f[pi] = dlg_reg.intern_flag(fl_s)
                    alt_d[pi] = dlg_reg.register_dialog(dl_s)

            # Interact box & ButtonPrompt from npc.tscn, honoring child overrides (e.g. Mayor's desk)
            col_ov = None
            bp_ov = None
            int_path = n["path"] + "/interact"
            for cn in nodes:
                if cn["parent"] == int_path:
                    if cn["name"] == "CollisionShape2D" or cn["type"] == "CollisionShape2D":
                        col_ov = cn
                    elif cn["name"] == "ButtonPrompt":
                        bp_ov = cn

            if col_ov is not None:
                c_pos = parse_vec2(col_ov["props"]["position"]) if "position" in col_ov["props"] else (-0.5, 15.0)
                c_scl = parse_vec2(col_ov["props"]["scale"]) if "scale" in col_ov["props"] else (1.0, 1.0)
                ix_c = wx + c_pos[0] * sx
                iy_c = wy + (-10.0 + c_pos[1]) * sy
                iw, ih = 12.3 * abs(sx * c_scl[0]), 14.0 * abs(sy * c_scl[1])
                if "shape" in col_ov["props"]:
                    m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", col_ov["props"]["shape"])
                    if m_s and int(m_s.group(1)) in inline_shapes:
                        b0, b1, b2, b3 = shape_aabb(
                            int(m_s.group(1)), inline_shapes, ix_c, iy_c, sx * c_scl[0], sy * c_scl[1], 0.0
                        )
                        iw = (b2 - b0) * 0.5
                        ih = (b3 - b1) * 0.5
            else:
                ix_c, iy_c = wx - 0.5, wy + 5.0
                iw, ih = 12.3, 14.0

            ext_int = int(n["props"].get("extended_interact", "0"))
            if ext_int > 0:
                if idx_v[1] != 0:
                    nh = ih * (1.0 + 0.2 * ext_int)
                    iy_c += (nh - ih) * (1.0 if idx_v[1] > 0 else -1.0)
                    ih = nh
                elif idx_v[0] != 0:
                    nw = iw * (1.0 + 0.7 * ext_int)
                    ix_c += (nw - iw) * (1.0 if idx_v[0] > 0 else -1.0)
                    iw = nw

            if bp_ov is not None and "offset" in bp_ov["props"]:
                bx, by = parse_vec2(bp_ov["props"]["offset"])
                pr_x = int(round(wx + bx))
                pr_y = int(round(wy - 10.0 + by))
            else:
                pr_x = int(round(wx))
                pr_y = int(round(wy - 21.0))

            pt = n["props"].get("player_turn", '"x": true, "y": true')
            turn_p = 1 if ("true" in pt) else 0
            turn_n = 0 if n["props"].get("turn_to_player_on_interact") == "false" else 1
            staring = 1 if n["props"].get("staring") == "true" else 0
            wander = 1 if n["props"].get("wander") == "true" else 0
            no_sh = 1 if n["props"].get("no_shadow") == "true" else 0
            pre_below = 0
            if n["parent"] == ".":
                for b_idx, bx0, by0, bx1, by1 in below_desk_aabbs:
                    if b_idx > idx_n and not (bx1 < wx - 16 or bx0 > wx + 16 or by1 < wy - 24 or by0 > wy + 16):
                        pre_below = 1
                        break
            no_sh_flags = (no_sh & 1) | ((pre_below & 1) << 1)
            no_col = 1 if n["props"].get("no_collision") == "true" else 0
            npc_speed = max(1, min(255, int(round(float(n["props"].get("speed", "64"))))))
            walk_freq_x10 = max(2, min(255, int(round(float(n["props"].get("walk_frequency", "2")) * 10.0))))

            iwx, iwy = int(round(wx)), int(round(wy))
            out_npcs.append((
                iwx, iwy,
                iwx - 8, iwy + 3, iwx + 7, iwy + 9,
                int(round(ix_c - iw)), int(round(iy_c - ih)), int(round(ix_c + iw)), int(round(iy_c + ih)),
                pr_x, pr_y,
                idle_aid, walk_aid, talk_aid, sh_sid,
                dlg_id, app_f, dis_f,
                *alt_f, *alt_d,
                ndir, dir_cnt, staring, wander, no_sh_flags, no_col, turn_p, turn_n,
                npc_speed, walk_freq_x10
            ))

        elif inst_path == "res://Nodes/Overworld/Objects/Present.tscn":
            off_x, off_y = parse_vec2(n["props"].get("offset", "Vector2( 0, 0 )"))
            box_c = (wx, wy + 4.768e-7)
            col_n = None
            bp_n = None
            for cn in nodes:
                if cn["parent"] != n["path"]:
                    continue
                if cn["name"] == "CollisionShape2D" or cn["type"] == "CollisionShape2D":
                    col_n = cn
                elif cn["name"] == "ButtonPrompt":
                    bp_n = cn
            if col_n is not None:
                cwx, cwy, csx, csy, crot = get_world_transform(col_n)
                sid = None
                if "shape" in col_n["props"]:
                    m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", col_n["props"]["shape"])
                    if m_s:
                        sid = int(m_s.group(1))
                box = shape_aabb(sid, inline_shapes, cwx, cwy, csx, csy, crot)
            else:
                box = (wx - 16.0, wy - 16.0, wx + 16.0, wy + 16.0)

            if bp_n is not None and "offset" in bp_n["props"]:
                bx, by = parse_vec2(bp_n["props"]["offset"])
                pr_xy = (wx + bx, wy + by)
            else:
                pr_xy = (wx, wy - 8.0)

            p_type = n["props"].get("type", '"item"').strip('"').lower()
            kind = 1 if p_type == "map" else (2 if p_type == "briefcase" else 0)
            item_name = n["props"].get("item", "").strip('"')
            fl_raw = n["props"].get("flag", "").strip('"')
            if not fl_raw:
                fl_raw = f"__obj_{map_slug}_{n['path']}"
            flag_id = dlg_reg.intern_flag(fl_raw)
            app_f = dlg_reg.intern_flag(n["props"].get("appear_flag", "").strip('"'))
            dis_f = dlg_reg.intern_flag(n["props"].get("disappear_flag", "").strip('"'))
            d_chk = dlg_reg.register_dialog(n["props"].get("dialog", "").strip('"') or "ItemDialogue/presentcheck")
            d_ful = dlg_reg.register_dialog(n["props"].get("dialog_full", "").strip('"') or "ItemDialogue/presentfull")
            d_emp = dlg_reg.register_dialog(n["props"].get("dialog_empty", "").strip('"') or "ItemDialogue/presentempty")

            out_presents.append((
                int(round(wx)), int(round(wy)),
                int(round(off_x)), int(round(off_y)),
                int(round(box[0])), int(round(box[1])), int(round(box[2])), int(round(box[3])),
                int(round(pr_xy[0])), int(round(pr_xy[1])),
                flag_id, app_f, dis_f, d_chk, d_ful, d_emp,
                kind, item_name,
            ))

        elif inst_path in (
            "res://Nodes/Reusables/interact_dialog.tscn",
            "res://Nodes/Reusables/door_npc.tscn",
            "res://Nodes/Overworld/door_npc.tscn",
        ):
            is_door_npc = inst_path.endswith("door_npc.tscn")
            _, _, _, _, rot = get_world_transform(n)
            col_n = None
            bp_n = None
            for cn in nodes:
                if cn["parent"] != n["path"]:
                    continue
                if cn["name"] == "CollisionShape2D" or cn["type"] == "CollisionShape2D":
                    col_n = cn
                elif cn["name"] == "ButtonPrompt":
                    bp_n = cn

            if col_n is not None:
                cwx, cwy, csx, csy, crot = get_world_transform(col_n)
                if "position" not in col_n["props"] and is_door_npc:
                    rc, rs = math.cos(rot), math.sin(rot)
                    cwx += (4.0 * sx) * rc - (4.0 * sy) * rs
                    cwy += (4.0 * sx) * rs + (4.0 * sy) * rc
                sid = None
                if "shape" in col_n["props"]:
                    m_s = re.search(r"SubResource\(\s*(\d+)\s*\)", col_n["props"]["shape"])
                    if m_s:
                        sid = int(m_s.group(1))
                box = shape_aabb(sid, inline_shapes, cwx, cwy, csx, csy, crot)
            else:
                off = 4.0 if is_door_npc else 0.0
                rc, rs = math.cos(rot), math.sin(rot)
                cwx = wx + (off * sx) * rc - (off * sy) * rs
                cwy = wy + (off * sx) * rs + (off * sy) * rc
                box = shape_aabb(None, {}, cwx, cwy, sx, sy, rot)

            if is_door_npc:
                prompt_xy = ((box[0] + box[2]) * 0.5, wy - 8.0)
            else:
                if "button_offset" in n["props"]:
                    bx, by = parse_vec2(n["props"]["button_offset"])
                elif bp_n is not None and "offset" in bp_n["props"]:
                    bx, by = parse_vec2(bp_n["props"]["offset"])
                else:
                    bx, by = 0.0, 0.0
                prompt_xy = (wx + bx, wy + by)

            emit_interact_entry(
                n["props"], "", box, prompt_xy,
                kind=(1 if is_door_npc else 0),
                sfx_id=(1 if is_door_npc else 0),
            )

    quantized_pages = []
    for pg in pages:
        clut, raw_bytes = quantize_page_to_t8_clut(pg.img)
        quantized_pages.append((pg.w, pg.h, clut, raw_bytes))

    def_surf_name = MAP_DEFAULT_SURFACE.get(map_slug, "wood")
    def_surf_id = SURFACE_IDS.get(def_surf_name, 1)
    bgm = MAP_BGM_DEFAULT.get(map_slug, "bgm.mp3")
    out_path = OUT_DIR / f"{map_slug}.pak"
    with open(out_path, "wb") as f:
        mname_b = map_slug.encode("ascii")[:31].ljust(32, b"\x00")
        bgm_b = bgm.encode("ascii")[:31].ljust(32, b"\x00")
        f.write(
            struct.pack(
                "<IIiiHHHHHHHHHHHHIIB3x32s32s",
                WRLD_MAGIC, WRLD_VERSION, spawn_x, spawn_y,
                len(quantized_pages), len(water_anims), len(out_doors), len(out_openables),
                len(out_camareas), len(out_stepzones), len(out_threadmills), len(out_presents),
                len(out_npcs), len(out_interacts), len(out_npc_sprites), len(out_npc_anims),
                len(out_tiles), len(out_polys), def_surf_id, mname_b, bgm_b,
            )
        )
        for pw, ph, clut, raw_bytes in quantized_pages:
            f.write(struct.pack("<HH", pw, ph))
            f.write(struct.pack("<256I", *clut))
            f.write(raw_bytes)
        for fcnt, fps_x10, frames_list in water_anims:
            f.write(struct.pack("<HH", fcnt, fps_x10))
            padded = list(frames_list[:MAX_ANIM_FRAMES])
            while len(padded) < MAX_ANIM_FRAMES:
                padded.append(padded[-1])
            for p_i, u0, v0, u1, v1 in padded:
                f.write(struct.pack("<HHHHB3x", u0, v0, u1, v1, p_i))
        for t in out_tiles:
            f.write(struct.pack("<hhhHHHHHHHIBBBB", *t))
        for min_x, min_y, max_x, max_y, wpts, gid, ow_dir in out_polys:
            vx = [0] * 8
            vy = [0] * 8
            for i, (px, py) in enumerate(wpts):
                vx[i] = px
                vy[i] = py
            f.write(struct.pack("<hhhh8h8hBBBx", min_x, min_y, max_x, max_y, *vx, *vy, len(wpts), gid, ow_dir))
        for d in out_doors:
            t_b = d[10].encode("ascii")[:31].ljust(32, b"\x00")
            f.write(struct.pack("<hhhhhhbBBB32s", d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8], d[9], t_b))
        for o in out_openables:
            f.write(struct.pack("<hhhhhhhHHHHHHBBBx", *o))
        for c in out_camareas:
            f.write(struct.pack("<hhhhhhhhhhB3x", c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], 1))
        for min_x, min_y, max_x, max_y, wpts, surf_id, gid in out_stepzones:
            vx = [0] * 8
            vy = [0] * 8
            for i, (px, py) in enumerate(wpts):
                vx[i] = px
                vy[i] = py
            f.write(struct.pack("<hhhh8h8hBBBx", min_x, min_y, max_x, max_y, *vx, *vy, len(wpts), surf_id, gid))
        for tm in out_threadmills:
            f.write(struct.pack("<hhhhhhb3x", *tm))
        for npc in out_npcs:
            f.write(struct.pack("<12h4H11h10B", *npc))
        for it in out_interacts:
            f.write(struct.pack("<6h11h4B2x", *it))
        for sf in out_npc_sprites:
            f.write(struct.pack("<HHHHhhhhB3x", *sf))
        for name, dirs_f, dirs_d, dlen, loop in out_npc_anims:
            nb = name.encode("ascii")[:15].ljust(16, b"\x00")
            flat_f = [v for row in dirs_f for v in row]
            flat_d = [v for row in dirs_d for v in row]
            f.write(struct.pack("<16s64H64H8BB3x", nb, *flat_f, *flat_d, *dlen, loop))

        for pr in out_presents:
            ib = pr[17].encode("ascii")[:31].ljust(32, b"\x00")
            f.write(struct.pack("<16hBB32s", *pr[:17], 0, ib))

    print(
        f"[{map_slug}] {len(quantized_pages)}p tiles={len(out_tiles)} polys={len(out_polys)} "
        f"doors={len(out_doors)} open={len(out_openables)} cam={len(out_camareas)} "
        f"step={len(out_stepzones)} tm={len(out_threadmills)} -> {out_path.stat().st_size / 1024:.1f} KB"
    )