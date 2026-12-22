import csv
import re
import struct
from pathlib import Path

from .audio_conv import decode_audio_44100_mono_i16
from .constants import DLG_MAGIC, DLG_VERSION, ENCORE_ROOT, OUT_DIR, VOICE_NAME_TO_ID

# Control tokens embedded in compiled text strings (must match src/ui/dialogue.c)
TOK_WAIT       = "\x01"
TOK_COL_ON     = "\x02"
TOK_COL_OFF    = "\x03"
TOK_BULLET     = "\x04"
TOK_SLOWER     = "\x05"
TOK_FASTER     = "\x06"
TOK_NORMAL     = "\x07"
TOK_PARTY_LEAD = "\x08"
TOK_ITEM_RCV   = "\x09"
TOK_ITEM_ART3  = "\x0A"
TOK_ITEM_NAME  = "\x0B"

CHAR_NAMES = {
    "ninten": "Ninten",
    "playername": "Ninten",
    "ana": "Ana",
    "lloyd": "Lloyd",
    "pippi": "Pippi",
    "teddy": "Teddy",
    "favfood": "Steak",
    "ui_accept": "CIRCLE",
    "ui_cancel": "CROSS",
    "ui_toggle": "TRIANGLE",
    "ui_menu": "SQUARE",
    "ui_map": "SELECT",
}


def load_english_csv_table() -> dict:
    tr = {}
    csv_dir = ENCORE_ROOT / "Translations" / "TranslatedText"
    for cp in sorted(csv_dir.glob("*.csv")):
        with open(cp, encoding="utf-8", errors="ignore", newline="") as f:
            reader = csv.DictReader(f)
            for row in reader:
                k = row.get("key", "")
                if k:
                    tr[k] = row.get("en", "")
    return tr


def clean_ascii_punctuation(s: str) -> str:
    s = s.replace("\r\n", "\n").replace("\r", "\n")
    s = s.replace("’", "'").replace("‘", "'")
    s = s.replace("“", '"').replace("”", '"')
    s = s.replace("—", "-").replace("–", "-")
    s = s.replace("…", "...")
    s = s.replace("\u00a0", " ").replace("\u202f", " ")
    s = s.replace("\\n", "\n")
    return s


def resolve_text_tags(raw: str, tr: dict) -> str:
    s = tr.get(raw, raw)
    s = clean_ascii_punctuation(s)

    if_pat = re.compile(
        r"\[if\s+(\w+)(?::(\w+))?\]((?:(?!\[/?if\b).)*?)(?:\[else\]((?:(?!\[/?if\b).)*?))?\[/if\]",
        re.DOTALL,
    )
    for _ in range(4):
        m = if_pat.search(s)
        if not m:
            break
        cond, param, yes_txt, no_txt = m.group(1), m.group(2) or "", m.group(3), m.group(4) or ""
        if cond == "input":
            rep = yes_txt if param == "gamepad" else no_txt
        elif cond in ("leader", "haspartymembers"):
            rep = yes_txt if "ninten" in param.lower() else no_txt
        else:
            rep = yes_txt
        s = s[: m.start()] + rep + s[m.end() :]

    def repl_tag(m):
        tag = m.group(1).lower()
        param = (m.group(2) or "").lstrip(":")
        if tag in CHAR_NAMES:
            return CHAR_NAMES[tag]
        if tag == "tr":
            return tr.get(param, param)
        if tag in ("color", "c"):
            return TOK_COL_ON
        if tag == "/color" or tag == "/c":
            return TOK_COL_OFF
        if tag == "br":
            return "\n"
        if tag in ("wait", "w"):
            return TOK_WAIT
        if tag in ("@", "br@"):
            return "\n" + TOK_BULLET
        if tag in ("wait@", "w@"):
            return TOK_WAIT + "\n" + TOK_BULLET
        if tag in ("waitbr", "wbr"):
            return TOK_WAIT + "\n"
        if tag in ("slower", "sl"):
            return TOK_SLOWER
        if tag in ("faster", "f", "sudden", "s"):
            return TOK_FASTER
        if tag in ("/sudden", "/s", "/faster", "/f", "/slower", "/sl"):
            return TOK_NORMAL
        if tag in ("delay", "d"):
            return ""
        if tag == "partylead":
            return TOK_PARTY_LEAD
        if tag == "itemreceiver":
            return TOK_ITEM_RCV
        if tag == "itemart" and param == "3":
            return TOK_ITEM_ART3
        if tag == "itemname":
            return TOK_ITEM_NAME
        return ""

    s = re.sub(r"\[([A-Za-z_@/]+)(:[^\]]+|\d+)?\]", repl_tag, s)
    s = re.sub(r"\[/?(?:tornado|rainbow|b|i|font|img|right)[^\]]*\]", "", s)
    if s.startswith("\n" + TOK_BULLET):
        s = s[1:]
    out_chars = []
    for ch in s:
        oc = ord(ch)
        if ch in ("\n", TOK_WAIT, TOK_COL_ON, TOK_COL_OFF, TOK_BULLET, TOK_SLOWER, TOK_FASTER, TOK_NORMAL, TOK_PARTY_LEAD, TOK_ITEM_RCV, TOK_ITEM_ART3, TOK_ITEM_NAME) or (32 <= oc <= 126) or oc in (0xA9, 0xE9):
            out_chars.append(ch)
        else:
            out_chars.append("?")
    return "".join(out_chars)


def parse_dialogue_yaml(yaml_path: Path):
    """Parser for Data/Dialogue/**/*.yaml supporting multi-flag if_flags & setflags."""
    lines = yaml_path.read_text(encoding="utf-8", errors="ignore").splitlines()
    phrases = {}
    cur_id = None
    cur = None
    sub_section = None  # "options", "if", "if_flags", "setflags"
    sub_indent = 0
    if_flags_indent = 0

    def unquote(v: str) -> str:
        v = v.strip()
        if len(v) >= 2 and ((v[0] == '"' and v[-1] == '"') or (v[0] == "'" and v[-1] == "'")):
            return v[1:-1]
        return v

    for raw in lines:
        s = raw.strip()
        if not s or s.startswith("#"):
            continue
        indent = len(raw) - len(raw.lstrip(" "))

        if indent == 0 and s.endswith(":"):
            cur_id = unquote(s[:-1])
            cur = {"options": [], "if_flags": [], "if_goto": None, "setflags": []}
            phrases[cur_id] = cur
            sub_section = None
            continue

        if cur is None:
            continue

        if indent == 2 and ":" in s:
            k, v = s.split(":", 1)
            k = unquote(k)
            v = v.strip()
            sub_section = None
            sub_indent = indent
            if k == "name":
                cur["name"] = unquote(v)
            elif k == "text":
                cur["text"] = unquote(v)
            elif k == "sound":
                cur["sound"] = unquote(v)
            elif k == "soundeffect":
                cur["soundeffect"] = unquote(v)
            elif k == "goto":
                cur["goto"] = unquote(v)
            elif k == "setflags":
                if v:
                    if v.startswith("[") and v.endswith("]"):
                        for part in v[1:-1].split(","):
                            p = unquote(part)
                            if p:
                                cur["setflags"].append((p, True))
                    else:
                        cur["setflags"].append((unquote(v), True))
                else:
                    sub_section = "setflags"
            elif k == "options":
                sub_section = "options"
            elif k == "if":
                sub_section = "if"
            continue

        if sub_section == "options" and indent > sub_indent and ":" in s:
            ok, ov = s.split(":", 1)
            cur["options"].append((unquote(ok), unquote(ov)))
        elif sub_section == "setflags" and indent > sub_indent:
            if s.startswith("- "):
                fl = unquote(s[2:])
                if fl:
                    cur["setflags"].append((fl, True))
            elif ":" in s:
                fk, fv = s.split(":", 1)
                cur["setflags"].append((unquote(fk), fv.strip().lower() != "false"))
        elif sub_section == "if_flags":
            if indent > if_flags_indent:
                if s.startswith("- "):
                    fl = unquote(s[2:])
                    if fl:
                        cur["if_flags"].append((fl, True))
                elif ":" in s:
                    fk, fv = s.split(":", 1)
                    if fk.strip() == "goto":
                        cur["if_goto"] = unquote(fv)
                        sub_section = "if"
                    else:
                        cur["if_flags"].append((unquote(fk), fv.strip().lower() == "true"))
                continue
            else:
                sub_section = "if"

        if sub_section == "if":
            if s == "flags:" or s.endswith("flags:"):
                sub_section = "if_flags"
                if_flags_indent = indent
            elif s.startswith("goto:") and cur["if_goto"] is None:
                cur["if_goto"] = unquote(s.split(":", 1)[1])

    return phrases


def _build_sfx_index() -> dict:
    sfx_root = ENCORE_ROOT / "Audio" / "Sound effects"
    rel_map = {}
    name_map = {}
    if not sfx_root.exists():
        return {}
    for p in sorted(sfx_root.rglob("*")):
        if not p.is_file() or p.suffix.lower() not in (".wav", ".mp3", ".ogg", ".m4a"):
            continue
        rel_p = p.relative_to(sfx_root).as_posix().lower()
        rel_no_ext = rel_p.rsplit(".", 1)[0]
        rel_map.setdefault(rel_p, p)
        rel_map.setdefault(rel_no_ext, p)
        name_map.setdefault(p.name.lower(), p)
        name_map.setdefault(p.stem.lower(), p)
    merged = dict(name_map)
    merged.update(rel_map)
    return merged


class DialogRegistry:
    def __init__(self):
        self.tr = load_english_csv_table()
        self.sfx_index = _build_sfx_index()
        self.flag_to_id = {}
        self.dlg_to_id = {}
        self.dialogs = []
        self.nodes = []
        self.options = []
        self.conds = []
        self.sets = []
        self.sfx_path_to_id = {}
        self.sfx_pcms = []
        self.str_pool = bytearray(b"\x00")
        self.str_cache = {"": 0}

    def intern_str(self, s: str) -> int:
        if s in self.str_cache:
            return self.str_cache[s]
        off = len(self.str_pool)
        self.str_pool.extend(s.encode("latin-1", errors="replace") + b"\x00")
        self.str_cache[s] = off
        return off

    def intern_flag(self, flag_name: str) -> int:
        if not flag_name:
            return -1
        if flag_name not in self.flag_to_id:
            if len(self.flag_to_id) >= 1024:
                print(f"  [WARN] Flag table reached MAX_FLAGS (512); skipping '{flag_name}'")
                return -1
            self.flag_to_id[flag_name] = len(self.flag_to_id)
        return self.flag_to_id[flag_name]

    def intern_soundeffect(self, raw_sfx: str) -> int:
        if not raw_sfx:
            return 0
        q = raw_sfx.strip().replace("\\", "/")
        if q.lower() in ("", "none", "null"):
            return 0
        if q.lower().startswith("res://audio/sound effects/"):
            q = q[len("res://audio/sound effects/") :]
        ql = q.lower().lstrip("/")
        path = self.sfx_index.get(ql) or self.sfx_index.get(ql.rsplit(".", 1)[0])
        if path is None:
            print(f"  [WARN] Unresolved dialogue soundeffect: '{raw_sfx}'")
            return 0
        if path in self.sfx_path_to_id:
            return self.sfx_path_to_id[path]
        if len(self.sfx_pcms) >= 255:
            print(f"  [WARN] Dialogue SFX cap (255) reached; skipping '{raw_sfx}'")
            return 0
        pcm = decode_audio_44100_mono_i16(path, trim_silence=True)
        if not pcm:
            return 0
        self.sfx_pcms.append(pcm)
        sid = len(self.sfx_pcms)  # 1-based (0 = none)
        self.sfx_path_to_id[path] = sid
        return sid

    def register_dialog(self, dlg_id: str) -> int:
        if not dlg_id:
            return -1
        if dlg_id in self.dlg_to_id:
            return self.dlg_to_id[dlg_id]

        yaml_p = ENCORE_ROOT / "Data" / "Dialogue" / (dlg_id + ".yaml")
        if not yaml_p.exists():
            yaml_p = ENCORE_ROOT / "Data" / "Dialogue" / "Reusable" / "error.yaml"

        phrases = parse_dialogue_yaml(yaml_p) if yaml_p.exists() else {}
        if not phrases:
            phrases = {"0": {"text": f"(Missing: {dlg_id})"}}

        keys = sorted(phrases.keys(), key=lambda x: (0 if x == "0" else 1, int(x) if x.isdigit() else 999999, x))
        base_node = len(self.nodes)
        local_idx = {k: base_node + idx for idx, k in enumerate(keys)}

        for k in keys:
            ph = phrases[k]
            sp_raw = ph.get("name", "")
            sp = resolve_text_tags(sp_raw, self.tr) if sp_raw else ""
            tx_raw = ph.get("text", "")
            tx = resolve_text_tags(tx_raw, self.tr) if tx_raw else ""

            sp_off = self.intern_str(sp)
            tx_off = self.intern_str(tx)

            nxt = local_idx[ph["goto"]] if ph.get("goto") in local_idx else 0xFFFF
            cnxt = local_idx[ph["if_goto"]] if ph.get("if_goto") in local_idx else 0xFFFF

            cond_start = len(self.conds)
            cond_count = 0
            if cnxt != 0xFFFF and ph.get("if_flags"):
                for fname, fval in ph["if_flags"]:
                    fid = self.intern_flag(fname)
                    if fid >= 0 and cond_count < 255:
                        self.conds.append((fid, 1 if fval else 0))
                        cond_count += 1
            if cond_count == 0:
                cnxt = 0xFFFF

            set_start = len(self.sets)
            set_count = 0
            for fname, sval in ph.get("setflags", []):
                fid = self.intern_flag(fname)
                if fid >= 0 and set_count < 255:
                    self.sets.append((fid, 1 if sval else 0))
                    set_count += 1

            opt_start = len(self.options)
            opt_count = 0
            for ok, ov in ph.get("options", []):
                if opt_count >= 6:
                    break
                is_cancel = 1 if ok.lower() == "cancel" else 0
                if is_cancel and len(ph["options"]) > 1 and any(o[0].lower() != "cancel" for o in ph["options"]):
                    lbl_off = 0
                else:
                    lbl_off = self.intern_str(resolve_text_tags(ok, self.tr))
                tgt = local_idx[ov] if ov in local_idx else 0xFFFF
                self.options.append((lbl_off, tgt, is_cancel))
                opt_count += 1

            voice_id = VOICE_NAME_TO_ID.get(ph.get("sound", "").lower(), 0)
            sfx_id = self.intern_soundeffect(ph.get("soundeffect", ""))
            self.nodes.append((
                sp_off, tx_off, nxt, cnxt,
                cond_start, set_start, opt_start,
                cond_count, set_count, opt_count, voice_id, sfx_id,
            ))

        did = len(self.dialogs)
        self.dlg_to_id[dlg_id] = did
        self.dialogs.append((self.intern_str(dlg_id), base_node, len(keys)))
        return did

    def write_pak(self):
        out_path = OUT_DIR / "dialog.pak"
        out_path.parent.mkdir(parents=True, exist_ok=True)
        with open(out_path, "wb") as f:
            f.write(
                struct.pack(
                    "<II8HI",
                    DLG_MAGIC,
                    DLG_VERSION,
                    len(self.dialogs),
                    len(self.nodes),
                    len(self.options),
                    len(self.flag_to_id),
                    len(self.conds),
                    len(self.sets),
                    len(self.sfx_pcms),
                    0,
                    len(self.str_pool),
                )
            )
            for name_off, start_node, node_num in self.dialogs:
                f.write(struct.pack("<IHH", name_off, start_node, node_num))
            for n in self.nodes:
                f.write(struct.pack("<IIHHHHHBBBBB1x", *n))
            for lbl_off, tgt, is_cancel in self.options:
                f.write(struct.pack("<IHB1x", lbl_off, tgt, is_cancel))
            for fid, val in self.conds:
                f.write(struct.pack("<hBB", fid, val, 0))
            for fid, val in self.sets:
                f.write(struct.pack("<hBB", fid, val, 0))
            f.write(bytes(self.str_pool))
            if self.sfx_pcms:
                f.write(struct.pack(f"<{len(self.sfx_pcms)}I", *[len(s) for s in self.sfx_pcms]))
                for s in self.sfx_pcms:
                    f.write(struct.pack(f"<{len(s)}h", *s))

        sfx_kb = sum(len(s) * 2 for s in self.sfx_pcms) / 1024.0
        print(
            f"Wrote {out_path} ({out_path.stat().st_size / 1024:.1f} KB, "
            f"dialogs={len(self.dialogs)}, nodes={len(self.nodes)}, flags={len(self.flag_to_id)}, "
            f"conds={len(self.conds)}, sets={len(self.sets)}, sfx={len(self.sfx_pcms)} [{sfx_kb:.1f} KB])"
        )