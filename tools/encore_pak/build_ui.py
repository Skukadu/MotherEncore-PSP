import csv
import json
import re
import struct
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

from .audio_conv import decode_audio_44100_mono_i16
from .constants import ENCORE_ROOT, OUT_DIR, UI_MAGIC, UI_VERSION
from .tex_atlas import AtlasPage, quantize_ui_page_to_t8_clut

PROMPT_CHAR = "\u25CB"
UI_SPR_COUNT = 70
UI_SFX_COUNT = 21

SKILLS_ORDER = [
    "courage", "pepTalk", "strike", "curveball", "battingAThousand", "homerun", "bunt", "return",
    "splitShot", "ricochet", "ballFlame", "ballPoison", "ballWeb", "ballMeteor",
    "spy", "copyCamera", "stickyMachine", "flameThrower", "hpSucker", "bellGun",
    "psiCounterUnit", "defenseShower", "shieldKiller", "heavyBazooka",
    "pray", "meditate",
    "revenge", "powerSmash", "deadlyBlow", "flex", "toughen", "swearWords", "wordsOfLove", "smoke",
    "telepathy", "teleportA", "teleportO",
    "pkFireA", "pkFireB", "pkFireG", "pkFireO", "pkFreezeA", "pkFreezeB", "pkFreezeG", "pkFreezeO",
    "pkThunderA", "pkThunderB", "pkThunderG", "pkThunderO", "pkBeamA", "pkBeamB", "pkBeamG", "pkBeamO",
    "pkFlashA", "pkFlashO",
    "lifeUpA", "lifeUpB", "lifeUpG", "lifeUpO", "healingA", "healingB", "healingG", "healingO",
    "psiMagnetA", "psiMagnetO",
    "shieldA", "shieldO", "counterA", "counterO", "psiShieldA", "psiShieldO",
    "psiCounterA", "psiCounterO", "offenseUpA", "offenseUpO", "offenseDownA", "offenseDownO",
    "defenseUpA", "defenseUpO", "defenseDownA", "defenseDownO", "speedUpA", "speedUpO",
    "speedDownA", "speedDownO", "hypnosisA", "hypnosisO", "darknessA", "darknessO",
    "brainshockA", "brainshockO", "paralysisA", "paralysisO", "shieldOff", "psiBlock", "4thDSlip",
]

PARTY_COLS = ("ninten", "ana", "lloyd", "teddy", "pippi")
SLOT_MAP = {"weapon": 0, "body": 1, "arms": 2, "other": 3}
WEAPON_REQ_MAP = {"bat": 1, "slingshot": 2}
SKILL_TYPE_MAP = {"skill": 1, "psi": 2}
VALUE_TYPE_MAP = {"normal": 0, "fixed": 1, "percentage": 2, "reach_full_percent": 3, "guts_based": 4}
STATUS_ORDER = (
    "asthma", "blinded", "burned", "cold", "confused", "forgetful",
    "mushroomized", "nausea", "numb", "poisoned", "sleeping", "sunstroked",
    "stone", "unconscious",
)
STATUS_IDX = {s: i for i, s in enumerate(STATUS_ORDER)}
ACT_FN_MAP = {"equip": 1, "consume": 2, "use": 3, "transform": 4}

UI_TAG_NAMES = {
    "ninten": "Ninten",
    "ana": "Ana",
    "lloyd": "Lloyd",
    "teddy": "Teddy",
    "pippi": "Pippi",
    "favfood": "Steak",
    "ui_accept": "CIRCLE",
    "ui_cancel": "CROSS",
    "ui_toggle": "TRIANGLE",
    "ui_menu": "SQUARE",
    "ui_map": "SELECT",
}


def load_json_dict(path: Path) -> dict:
    if not path.exists():
        return {}
    try:
        data = json.loads(path.read_text(encoding="utf-8", errors="ignore"))
        return data if isinstance(data, dict) else {}
    except Exception:
        return {}


def load_english_csv() -> dict:
    tr = {}
    csv_dir = ENCORE_ROOT / "Translations" / "TranslatedText"
    if not csv_dir.exists():
        return tr
    for cp in sorted(csv_dir.glob("*.csv")):
        with open(cp, encoding="utf-8", errors="ignore", newline="") as f:
            reader = csv.DictReader(f)
            for row in reader:
                k = row.get("key", "")
                if k:
                    tr[k] = row.get("en", "")
    return tr


def clean_ui_text(raw: str, tr: dict) -> str:
    s = tr.get(raw, raw)
    s = s.replace("\r\n", "\n").replace("\r", "\n").replace("\\n", "\n")
    s = s.replace("’", "'").replace("‘", "'").replace("“", '"').replace("”", '"')
    s = s.replace("—", "-").replace("–", "-").replace("…", "...")
    s = s.replace("\u00a0", " ").replace("\u202f", " ")

    if_pat = re.compile(
        r"\[if\s+(\w+)(?::(\w+))?\]((?:(?!\[/?if\b).)*?)(?:\[else\]((?:(?!\[/?if\b).)*?))?\[/if\]",
        re.DOTALL,
    )
    for _ in range(4):
        m = if_pat.search(s)
        if not m:
            break
        cond, param, yes_txt, no_txt = m.group(1), m.group(2) or "", m.group(3), m.group(4) or ""
        rep = (yes_txt if param == "gamepad" else no_txt) if cond == "input" else yes_txt
        s = s[: m.start()] + rep + s[m.end() :]

    def repl_tag(m):
        tag = m.group(1).lower()
        param = (m.group(2) or "").lstrip(":")
        if tag in UI_TAG_NAMES:
            val = UI_TAG_NAMES[tag]
            return ("\x02" + val + "\x03") if tag.startswith("ui_") else val
        if tag == "itemvalue":
            return "%d"
        if tag == "tr":
            return tr.get(param, param)
        return ""

    s = re.sub(r"\[([A-Za-z_@/]+)(:[^\]]+|\d+)?\]", repl_tag, s)
    s = re.sub(r"\[/?[^\]]+\]", "", s)
    return s.strip()


def parse_inline_list(v: str):
    if v.startswith("[") and v.endswith("]"):
        return [x.strip().strip("'\"") for x in v[1:-1].split(",") if x.strip()]
    return None


def parse_yaml_doc(path: Path) -> dict:
    """YAML parser supporting Item actions (list of dicts), nested dicts, and lists."""
    out = {}
    cur_sec = None
    cur_list_dict = None
    for raw in path.read_text(encoding="utf-8", errors="ignore").splitlines():
        no_cmt = raw.split("#", 1)[0].rstrip()
        s = no_cmt.strip()
        if not s:
            continue
        indent = len(no_cmt) - len(no_cmt.lstrip(" "))
        if indent == 0 and ":" in s:
            k, v = s.split(":", 1)
            k = k.strip().strip("'\"")
            v = v.strip()
            inl = parse_inline_list(v)
            if inl is not None:
                out[k] = inl
                cur_sec = None
            elif v == "":
                out[k] = {}
                cur_sec = k
            else:
                out[k] = v.strip("'\"")
                cur_sec = None
            cur_list_dict = None
        elif cur_sec is not None and indent > 0:
            if s.startswith("- "):
                if not isinstance(out[cur_sec], list):
                    out[cur_sec] = []
                item_s = s[2:].strip()
                if ":" in item_s:
                    sk, sv = item_s.split(":", 1)
                    d = {sk.strip().strip("'\""): sv.strip().strip("'\"")}
                    out[cur_sec].append(d)
                    cur_list_dict = d
                else:
                    out[cur_sec].append(item_s.strip("'\""))
                    cur_list_dict = None
            elif ":" in s:
                sk, sv = s.split(":", 1)
                sk = sk.strip().strip("'\"")
                sv = sv.strip()
                inl = parse_inline_list(sv)
                val = inl if inl is not None else sv.strip("'\"")
                if cur_list_dict is not None and indent >= 4:
                    cur_list_dict[sk] = val
                elif isinstance(out[cur_sec], dict):
                    out[cur_sec][sk] = val
    return out


def render_prompt_icon() -> Image.Image:
    custom_png = Path(__file__).resolve().parent.parent / "prompt_icon.png"
    if custom_png.exists():
        return Image.open(custom_png).convert("RGBA")

    br_path = ENCORE_ROOT / "Fonts" / "BottleRocket.ttf"
    ja_path = ENCORE_ROOT / "Fonts" / "BottleRocket_ja.ttf"
    br_font = ImageFont.truetype(str(br_path), 16)

    use_font = br_font
    ch = PROMPT_CHAR
    if list(br_font.getmask(ch)) == list(br_font.getmask("\uFFFF")):
        if ja_path.exists():
            ja_font = ImageFont.truetype(str(ja_path), 16)
            jb = ja_font.getbbox(ch)
            if list(ja_font.getmask(ch)) != list(ja_font.getmask("\uFFFF")) and jb and (jb[2] - jb[0]) <= 9 and (jb[3] - jb[1]) <= 9:
                use_font = ja_font
            else:
                ch = "O"
        else:
            ch = "O"

    tmp = Image.new("RGBA", (24, 24), (0, 0, 0, 0))
    d = ImageDraw.Draw(tmp)
    d.fontmode = "1"
    d.text((4, 4), ch, font=use_font, fill=(255, 255, 255, 255))
    bb = tmp.getbbox()
    if bb is None:
        return Image.new("RGBA", (7, 7), (255, 255, 255, 255))
    src = tmp.crop(bb)
    gw, gh = src.size
    out = Image.new("RGBA", (gw + 2, gh + 2), (0, 0, 0, 0))
    tpx, opx = src.load(), out.load()
    for y in range(gh):
        for x in range(gw):
            if tpx[x, y][3] > 0:
                for oy in range(-1, 2):
                    for ox in range(-1, 2):
                        opx[x + 1 + ox, y + 1 + oy] = (0, 0, 0, 255)
    for y in range(gh):
        for x in range(gw):
            if tpx[x, y][3] > 0:
                opx[x + 1, y + 1] = (255, 255, 255, 255)
    return out


def bake_font_glyphs(page: AtlasPage, font_id: int, glyphs_out: list, codepoints: list,
                     bitmaps_list: list, widths_dict: dict, ttf_fonts: list,
                     char_spacing: int, space_extra: int):
    cal_img = Image.new("RGBA", (24, 24), (0, 0, 0, 0))
    cal_draw = ImageDraw.Draw(cal_img)
    cal_draw.fontmode = "1"
    cal_draw.text((2, 0), "A", font=ttf_fonts[0], fill=(255, 255, 255, 255))
    cal_bb = cal_img.getbbox()
    ttf_dy = (2 - cal_bb[1]) if cal_bb else 0

    for cp in codepoints:
        ch = chr(cp)
        jw = widths_dict.get(ch, widths_dict.get(str(cp)))
        raw_adv = int(round(jw)) if isinstance(jw, (int, float)) and jw > 0 else int(round(ttf_fonts[0].getlength(ch)))
        if cp == 32:
            adv_v = max(1, raw_adv + space_extra + char_spacing)
            glyphs_out.append((cp, 0, 0, 0, 0, 0, 0, 0, 0, adv_v, font_id))
            continue

        adv_v = max(1, raw_adv + char_spacing)
        rows = None
        for bm in bitmaps_list:
            if isinstance(bm.get(ch), list) and len(bm[ch]) > 0:
                rows = bm[ch]
                break

        if rows is not None:
            pts = {(c, r) for r, val in enumerate(rows) for c in range(16) if (int(val) >> c) & 1}
            if not pts:
                glyphs_out.append((cp, 0, 0, 0, 0, 0, 0, 0, 0, adv_v, font_id))
                continue
            min_c, max_c = min(c for c, _ in pts), max(c for c, _ in pts)
            min_r, max_r = min(r for _, r in pts), max(r for _, r in pts)
            crop = Image.new("RGBA", (max_c - min_c + 1, max_r - min_r + 1), (0, 0, 0, 0))
            cpx = crop.load()
            for c, r in pts:
                cpx[c - min_c, r - min_r] = (255, 255, 255, 255)
            xoff, yoff = min_c - 2, min_r - 1
        else:
            chosen = ttf_fonts[0]
            for tf in ttf_fonts:
                if list(tf.getmask(ch)) != list(tf.getmask("\uFFFF")):
                    chosen = tf
                    break
            tmp = Image.new("RGBA", (24, 24), (0, 0, 0, 0))
            draw = ImageDraw.Draw(tmp)
            draw.fontmode = "1"
            draw.text((2, 0), ch, font=chosen, fill=(255, 255, 255, 255))
            bb = tmp.getbbox()
            if bb is None:
                glyphs_out.append((cp, 0, 0, 0, 0, 0, 0, 0, 0, adv_v, font_id))
                continue
            crop = tmp.crop(bb)
            xoff, yoff = bb[0] - 2, (bb[1] + ttf_dy) - 1

        rect = page.try_alloc(crop)
        if rect is None:
            raise RuntimeError(f"UI {page.w}x{page.h} overflowed baking font {font_id} at '{ch}'!")
        glyphs_out.append((cp, rect[0], rect[1], rect[2], rect[3], xoff, yoff, crop.width, crop.height, adv_v, font_id))


def build_ui_pak():
    page = AtlasPage(512, 512)
    fs_dir = ENCORE_ROOT / "Fonts" / "fontsource"
    fnt_dir = ENCORE_ROOT / "Fonts"

    eb_bm = load_json_dict(fs_dir / "EBMain-d.txt")
    eb_fw9_bm = load_json_dict(fs_dir / "EBMain_fw9-d.txt")
    eb_w = load_json_dict(fs_dir / "widths" / "EBMain_widths.json")
    eb_ttf = ImageFont.truetype(str(fnt_dir / "EBMain.ttf"), 16)
    eb_fw9_ttf = ImageFont.truetype(str(fnt_dir / "EBMain_fw9.ttf"), 16) if (fnt_dir / "EBMain_fw9.ttf").exists() else eb_ttf

    br_bm = load_json_dict(fs_dir / "BottleRocket-d.txt")
    br_w = load_json_dict(fs_dir / "widths" / "BottleRocket_widths.json")
    br_ttf = ImageFont.truetype(str(fnt_dir / "BottleRocket.ttf"), 16)

    glyphs = []
    eb_cps = list(range(32, 127)) + [0xA9, 0xD7, 0xE9, 0x03B1, 0x03B2, 0x03B3, 0x03A9]
    br_cps = list(range(32, 127))
    bake_font_glyphs(page, 0, glyphs, eb_cps, [eb_bm, eb_fw9_bm], eb_w, [eb_ttf, eb_fw9_ttf], 0, 0)
    bake_font_glyphs(page, 1, glyphs, br_cps, [br_bm], br_w, [br_ttf], -1, 3)

    ui_dir = ENCORE_ROOT / "Graphics" / "UI"
    flav_dir = ui_dir / "Overworld" / "flavours"
    bat_dir = ui_dir / "Battle"
    inv_dir = ui_dir / "Inventory"
    eq_dir = ui_dir / "EquipMenu"
    ail_dir = ui_dir / "Ailments"
    obj_dir = ENCORE_ROOT / "Graphics" / "Objects" / "Common"

    def load_img(path: Path) -> Image.Image:
        return Image.open(path).convert("RGBA")

    cur_img = load_img(inv_dir / "cursor.png")
    cur_down_img = Image.new("RGBA", (24, 8), (0, 0, 0, 0))
    for fi in range(3):
        fr = cur_img.crop((fi * 8, 0, (fi + 1) * 8, 8)).transpose(Image.Transpose.ROTATE_270)
        cur_down_img.paste(fr, (fi * 8, 0))
    ind_arr_img = load_img(ui_dir / "select_arrow.png")
    prompt_arr_img = ind_arr_img.transpose(Image.Transpose.ROTATE_270)

    mod1 = load_img(inv_dir / "modifiers.png")
    mod2 = load_img(inv_dir / "modifiers2.png")
    pres_red_img = load_img(obj_dir / "Present Box.png")
    pres_blue_img = load_img(obj_dir / "Present Box Blue.png")
    pres_case_img = load_img(obj_dir / "Briefcase.png")
    woman_full = load_img(ENCORE_ROOT / "Graphics" / "Character Sprites" / "Npcs" / "4dir" / "woman.png")
    wcw, wch = woman_full.width // 5, woman_full.height // 4
    woman_img = woman_full.crop((wcw, 0, wcw * 2, wch))

    sprite_rects = [(0, 0, 0, 0)] * UI_SPR_COUNT
    flavor_rects = []

    def alloc_sprite(idx: int, img: Image.Image, flavor_swap: bool):
        r = page.try_alloc(img)
        if r is None:
            raise RuntimeError(f"UI 512x512 overflowed on sprite {idx} ({img.size})!")
        sprite_rects[idx] = r
        if flavor_swap:
            flavor_rects.append(r)

    alloc_sprite(0, load_img(flav_dir / "defaultbox.png"), True)
    alloc_sprite(1, load_img(flav_dir / "defaulttag.png"), True)
    alloc_sprite(2, load_img(flav_dir / "defaultempty.png"), True)
    alloc_sprite(3, load_img(flav_dir / "defaultbox_inside.png"), True)
    alloc_sprite(4, load_img(flav_dir / "defaultlabel.png"), True)
    alloc_sprite(5, cur_img, True)
    alloc_sprite(6, cur_down_img, True)
    alloc_sprite(7, prompt_arr_img, False)
    alloc_sprite(8, render_prompt_icon(), False)
    alloc_sprite(9, ind_arr_img, False)
    alloc_sprite(10, load_img(ui_dir / "Overworld" / "cents.png"), True)
    alloc_sprite(11, load_img(bat_dir / "info_plate_frame.png"), True)
    alloc_sprite(12, load_img(bat_dir / "info_plate_bg_menus.png"), True)
    alloc_sprite(13, load_img(bat_dir / "label_hp.png"), True)
    alloc_sprite(14, load_img(bat_dir / "label_pp.png"), True)
    alloc_sprite(15, load_img(inv_dir / "character-bar.png"), True)
    alloc_sprite(16, load_img(ui_dir / "Overworld" / "note.png"), False)
    alloc_sprite(17, load_img(ui_dir / "Options" / "volume_slider.png"), False)
    alloc_sprite(18, mod1.crop((2, 19, 10, 26)), True)
    alloc_sprite(19, pres_red_img.crop((0, 0, 18, 16)), False)
    alloc_sprite(20, woman_img, False)

    port_names = ("ninten", "ana", "lloyd", "teddy", "pippi", "flyingman", "eve", "canarychick")
    for i, pname in enumerate(port_names):
        alloc_sprite(21 + i, load_img(inv_dir / "characters" / f"{pname}.png"), True)
        alloc_sprite(29 + i, load_img(inv_dir / "characters" / f"{pname}_hl.png"), True)

    ail_files = (
        "Asthma_monospace.png", "Blinded_monospace.png", "Burned.png", "Cold.png",
        "Confused_monospace.png", "Forgetful_monospace.png", "Mushroomized.png", "Nausea_monospace.png",
        "Numb_monospace.png", "Poisoned_monospace.png", "Sleeping_monospace.png", "Sunstroked_monospace.png",
    )
    for i, afn in enumerate(ail_files):
        alloc_sprite(37 + i, load_img(ail_dir / afn), False)

    alloc_sprite(49, load_img(inv_dir / "stats_menu.png"), True)
    alloc_sprite(50, load_img(flav_dir / "defaultbox_title.png"), True)
    alloc_sprite(51, load_img(inv_dir / "item_icon.png"), True)
    alloc_sprite(52, load_img(flav_dir / "defaultbox_inside_scrollbar.png"), True)
    alloc_sprite(53, load_img(flav_dir / "defaultscroll.png"), True)
    alloc_sprite(54, load_img(eq_dir / "red_arrow.png"), False)
    alloc_sprite(55, load_img(eq_dir / "blue_arrow.png"), False)
    alloc_sprite(56, load_img(eq_dir / "empty.png"), False)
    alloc_sprite(57, mod1.crop((0, 10, 13, 17)), True)
    alloc_sprite(58, mod1.crop((15, 10, 24, 17)), True)
    alloc_sprite(59, mod1.crop((15, 19, 24, 26)), True)
    alloc_sprite(60, mod2.crop((0, 0, 11, 7)), True)
    alloc_sprite(61, mod2.crop((0, 7, 11, 14)), True)
    alloc_sprite(62, mod1.crop((3, 0, 10, 9)), False)
    alloc_sprite(63, mod1.crop((16, 0, 23, 9)), False)
    alloc_sprite(64, load_img(inv_dir / "characters" / "key.png"), True)
    alloc_sprite(65, load_img(inv_dir / "characters" / "key_hl.png"), True)
    alloc_sprite(66, load_img(bat_dir / "info_plate_highlight.png"), True)
    alloc_sprite(67, pres_red_img, False)
    alloc_sprite(68, pres_blue_img, False)
    alloc_sprite(69, pres_case_img, False)

    # Pack all item icons onto the UI atlas before quantizing CLUT
    item_icon_rects = {}
    for p in sorted((ENCORE_ROOT / "Graphics" / "Objects" / "Items").glob("*.png")):
        im = load_img(p)
        r = page.try_alloc(im)
        if r is None:
            raise RuntimeError(f"UI 512x512 overflowed on item icon {p.name}!")
        item_icon_rects[p.stem] = r

    clut, raw_bytes = quantize_ui_page_to_t8_clut(page.img, flavor_rects)

    tr = load_english_csv()
    str_pool = bytearray(b"\x00")
    str_cache = {"": 0}

    def intern_str(s: str) -> int:
        if s in str_cache:
            return str_cache[s]
        off = len(str_pool)
        str_pool.extend(s.encode("utf-8", errors="replace") + b"\x00")
        str_cache[s] = off
        return off

    battle_files = {p.stem: p for p in sorted((ENCORE_ROOT / "Data" / "BattleSkills").glob("*.yaml"))}
    ordered_ids = [sid for sid in SKILLS_ORDER if sid in battle_files]
    for sid in sorted(battle_files):
        if sid not in ordered_ids:
            ordered_ids.append(sid)

    battle_id_to_idx = {}
    battle_recs = []
    for sid in ordered_ids:
        yd = parse_yaml_doc(battle_files[sid])
        stype = SKILL_TYPE_MAP.get(str(yd.get("skill_type", "")).lower(), 0)
        if stype == 0:
            continue
        name = clean_ui_text(str(yd.get("name", sid)), tr)
        desc = clean_ui_text(str(yd.get("description", "")), tr)
        desc_ext = clean_ui_text(str(yd.get("description_ext", "")), tr)
        lvl = int(float(yd.get("level", 0))) if str(yd.get("level", "")).lstrip("-").isdigit() else 0
        pp_c = max(0, int(float(yd.get("pp_cost", 0))))
        sp_c = max(0, int(float(yd.get("sp_cost", 0))))
        uc_raw = int(float(yd.get("use_cases", 0)))
        uc = 255 if uc_raw < 0 else (uc_raw & 0xFF)
        req_w = WEAPON_REQ_MAP.get(str(yd.get("required_weapon", "")).lower(), 0)
        ttype = int(float(yd.get("target_type", 0))) & 0xFF
        vtype = VALUE_TYPE_MAP.get(str(yd.get("value_type", "normal")).lower(), 0)
        dmg = int(float(yd.get("damage_or_heal", 0)))
        var = max(0, int(float(yd.get("variance", 0))))
        st_mask = 0
        sh_list = yd.get("status_heals", [])
        if isinstance(sh_list, list):
            if "all" in sh_list:
                st_mask = 0x3FFF
            else:
                for st_s in sh_list:
                    if st_s in STATUS_IDX:
                        st_mask |= (1 << STATUS_IDX[st_s])
        st_amt_raw = int(float(yd.get("status_amount_healed", 0)))
        st_amt = 255 if st_amt_raw < 0 else (st_amt_raw & 0xFF)
        tr_list = yd.get("traits", []) if isinstance(yd.get("traits", []), list) else []
        tmask = (1 if "target_unconscious" in tr_list else 0) | \
                (2 if "target_incapacitated" in tr_list else 0) | \
                (4 if "heal_on_revive" in tr_list else 0)
        battle_id_to_idx[sid] = len(battle_recs)
        battle_recs.append((
            intern_str(sid), intern_str(name), intern_str(desc), intern_str(desc_ext),
            dmg, var, pp_c, sp_c, st_mask,
            stype, lvl & 3, uc, req_w, ttype, vtype, st_amt, tmask,
        ))

    field_recs = []
    for p in sorted((ENCORE_ROOT / "Data" / "FieldSkills").glob("*.yaml")):
        yd = parse_yaml_doc(p)
        name = clean_ui_text(str(yd.get("name", p.stem)), tr)
        desc = clean_ui_text(str(yd.get("description", "")), tr)
        flag_s = str(yd.get("flag", ""))
        bs_idx = battle_id_to_idx.get(str(yd.get("battle_skill", "")), -1)
        usable = yd.get("usable", {}) if isinstance(yd.get("usable"), dict) else {}
        umask = sum((1 << ci) for ci, cname in enumerate(PARTY_COLS) if str(usable.get(cname, "false")).lower() == "true")
        is_btn = 1 if str(yd.get("is_skill_button", "false")).lower() == "true" else 0
        field_recs.append((intern_str(name), intern_str(desc), intern_str(flag_s), bs_idx, umask, is_btn))

    item_files = sorted((ENCORE_ROOT / "Data" / "Items").glob("*.yaml"))
    item_id_to_idx = {p.stem: idx for idx, p in enumerate(item_files)}
    stat_keys = ("maxhp", "maxpp", "offense", "defense", "speed", "iq", "guts")
    item_recs = []

    def mask_from_party_field(val) -> int:
        if val is None or val == "":
            return 0x1F
        if isinstance(val, list):
            return sum((1 << PARTY_COLS.index(x.lower())) for x in val if x.lower() in PARTY_COLS)
        return 0x1F

    for p in item_files:
        yd = parse_yaml_doc(p)
        name = clean_ui_text(str(yd.get("name", p.stem)), tr)
        sort_name = clean_ui_text(str(yd.get("sorting_name", name)), tr)
        desc = clean_ui_text(str(yd.get("description", "")), tr)
        art_raw = clean_ui_text(str(yd.get("article", "")), tr)
        arts = art_raw.split(",") if art_raw else []
        art3 = arts[3] if len(arts) > 3 else ""

        boost_d = yd.get("boost", {}) if isinstance(yd.get("boost"), dict) else {}
        boosts = [int(float(boost_d.get(sk, 0))) for sk in stat_keys]
        hp_rec = int(float(yd.get("HPrecover", 0)))
        pp_rec = int(float(yd.get("PPrecover", 0)))
        cost = max(0, int(float(yd.get("cost", 0))))
        value = max(0, int(float(yd.get("value", 0))))
        slot = SLOT_MAP.get(str(yd.get("slot", "")).lower(), 255)
        keyitem = 1 if str(yd.get("keyitem", "false")).lower() == "true" else 0
        doses = max(1, int(float(yd.get("doses", 1))))
        is_food = 1 if str(yd.get("is_food", "false")).lower() == "true" else 0
        target_all = 1 if str(yd.get("target_all", "false")).lower() == "true" else 0
        reusable = 1 if str(yd.get("reusable", "false")).lower() == "true" else 0
        ba = yd.get("battle_action", {})
        has_ba = 1 if (isinstance(ba, dict) and ba.get("skill")) else 0

        can_use_m = mask_from_party_field(yd.get("can_use"))
        can_con_m = mask_from_party_field(yd.get("can_consume"))

        st_mask = 0
        sh_list = yd.get("status_heals", [])
        if isinstance(sh_list, list):
            if "all" in sh_list:
                st_mask = 0x3FFF
            else:
                for st_s in sh_list:
                    if st_s in STATUS_IDX:
                        st_mask |= (1 << STATUS_IDX[st_s])

        tr_name = str(yd.get("transform", ""))
        tr_id = item_id_to_idx.get(tr_name, -1)
        map_for = str(yd.get("map_for", ""))
        dlg = str(yd.get("dialog", ""))
        ic = item_icon_rects.get(p.stem, (0, 0, 0, 0))

        acts = yd.get("actions", []) if isinstance(yd.get("actions"), list) else []
        a_fn = [0, 0]
        a_nm = ["", ""]
        a_fl = ["ACTION_RESULT_FAIL_ANY", "ACTION_RESULT_FAIL_ANY"]
        a_self = [0, 0]
        a_uncon = [0, 0]
        for ai, act in enumerate(acts[:2]):
            if not isinstance(act, dict):
                continue
            fn_s = str(act.get("function", "")).lower()
            a_fn[ai] = ACT_FN_MAP.get(fn_s, 0)
            a_nm[ai] = clean_ui_text(str(act.get("name", "")), tr)
            if act.get("textfail"):
                a_fl[ai] = str(act["textfail"])
            if str(act.get("target_type", "")) == "5":
                a_self[ai] = 1
            if str(act.get("target_unconscious", "false")).lower() == "true":
                a_uncon[ai] = 1

        # Patch %d in Bread/Hamburger/CapsuleHP description
        rel_val = 0
        for bv in boosts:
            if bv > 0:
                rel_val = bv
                break
        if rel_val == 0:
            rel_val = pp_rec if pp_rec > 0 else hp_rec
        if "%d" in desc:
            try:
                desc = desc % rel_val
            except Exception:
                pass

        item_recs.append((
            intern_str(p.stem), intern_str(name), intern_str(sort_name), intern_str(desc), intern_str(art3),
            intern_str(a_nm[0]), intern_str(a_nm[1]),
            intern_str(clean_ui_text(a_fl[0], tr)), intern_str(clean_ui_text(a_fl[1], tr)),
            intern_str(map_for), intern_str(dlg),
            tr_id, *boosts, hp_rec, pp_rec,
            ic[0], ic[1], ic[2], ic[3], cost, value, st_mask,
            can_use_m, can_con_m, slot, keyitem, doses, is_food, target_all, reusable, has_ba,
            a_fn[0], a_fn[1], a_self[0], a_self[1], a_uncon[0], a_uncon[1],
        ))

    # Status ailment overworld heal/fail result strings
    status_recs = []
    ail_dir_yaml = ENCORE_ROOT / "Data" / "StatusAilments"
    for st_name in STATUS_ORDER:
        sp = ail_dir_yaml / f"{st_name}.yaml"
        yd = parse_yaml_doc(sp) if sp.exists() else {}
        msgs = yd.get("messages", {}) if isinstance(yd.get("messages"), dict) else {}
        ok_s = clean_ui_text(str(msgs.get("heal_overworld", f"ACTION_RESULT_HEAL_{st_name.upper()}")), tr)
        fl_s = clean_ui_text(str(msgs.get("heal_overworld_fail", f"ACTION_RESULT_HEAL_{st_name.upper()}_FAIL")), tr)
        status_recs.append((intern_str(ok_s), intern_str(fl_s)))

    sfx_dir = ENCORE_ROOT / "Audio" / "Sound effects"
    sfx_sources = [
        sfx_dir / "M3" / "menu_open.wav",
        sfx_dir / "M3" / "menu_close.wav",
        sfx_dir / "Cursor 2.mp3",
        sfx_dir / "EB" / "knock.wav",
        sfx_dir / "text" / "Kid.mp3",
        sfx_dir / "text" / "Female.mp3",
        sfx_dir / "text" / "Adult.mp3",
        sfx_dir / "text" / "Robot.mp3",
        sfx_dir / "text" / "Shy.mp3",
        sfx_dir / "text" / "Strange.mp3",
        sfx_dir / "M3" / "menu_open2.wav",
        sfx_dir / "M3" / "menu_close2.wav",
        sfx_dir / "M3" / "curshoriz.wav",
        sfx_dir / "M3" / "equip.wav",
        sfx_dir / "EB" / "close.wav",
        sfx_dir / "M3" / "bump.wav",
        sfx_dir / "EB" / "eat.wav",
        sfx_dir / "EB" / "heal 1.wav",
        sfx_dir / "EB" / "heal.wav",
        sfx_dir / "Gift Box.mp3",
        sfx_dir / "Save.mp3",
    ]
    sfx_pcms = [decode_audio_44100_mono_i16(p, trim_silence=True) for p in sfx_sources]

    out_path = OUT_DIR / "ui.pak"
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, "wb") as f:
        flat_rects = [v for r in sprite_rects for v in r]
        f.write(
            struct.pack(
                "<II10HI" + "4H" * UI_SPR_COUNT + f"{UI_SFX_COUNT}I",
                UI_MAGIC,
                UI_VERSION,
                page.w,
                page.h,
                len(glyphs),
                15,
                12,
                len(field_recs),
                len(battle_recs),
                len(item_recs),
                len(status_recs),
                0,
                len(str_pool),
                *flat_rects,
                *[len(s) for s in sfx_pcms],
            )
        )
        f.write(struct.pack("<256I", *clut))
        f.write(raw_bytes)
        for cp, u0, v0, u1, v1, xo, yo, gw, gh, adv, fid in glyphs:
            f.write(struct.pack("<HHHHHbbBBBB", cp, u0, v0, u1, v1, xo, yo, gw, gh, adv, fid))
        for fs in field_recs:
            f.write(struct.pack("<IIIhBB", *fs))
        for bs in battle_recs:
            f.write(struct.pack("<IIIIhHHHH8B2x", *bs))
        for it in item_recs:
            f.write(struct.pack("<11Ih7hhh4H2HH15B3x", *it))
        for st in status_recs:
            f.write(struct.pack("<II", *st))
        f.write(bytes(str_pool))
        for s in sfx_pcms:
            if s:
                f.write(struct.pack(f"<{len(s)}h", *s))

    print(
        f"Wrote {out_path} ({out_path.stat().st_size / 1024:.1f} KB, "
        f"glyphs={len(glyphs)}, fskills={len(field_recs)}, bskills={len(battle_recs)}, items={len(item_recs)})"
    )