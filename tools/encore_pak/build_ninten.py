import struct
from PIL import Image

from .audio_conv import decode_audio_44100_mono_i16
from .constants import ENCORE_ROOT, NINT_MAGIC, NINT_VERSION, OUT_DIR
from .godot_parse import parse_party_yaml
from .tex_atlas import AtlasPage, quantize_page_to_t8_clut


def build_ninten_pak():
    ninten_img = Image.open(ENCORE_ROOT / "Graphics" / "Character Sprites" / "Ninten" / "main.png").convert("RGBA")
    cols, rows = 10, 20
    cw, ch = ninten_img.width // cols, ninten_img.height // rows
    one_based = (
        ninten_img.crop((0, 0, cw, ch)).getbbox() is not None
        and ninten_img.crop((9 * cw, 0, 10 * cw, ch)).getbbox() is not None
    )

    yaml_anims = parse_party_yaml(ENCORE_ROOT / "Data" / "Animations" / "PartyMember.yaml")
    ninten_page = AtlasPage(256, 256)
    sprite_frames = []
    cell_to_sprite = {}

    def pack_even_sprite(cropped: Image.Image, off_x: int, off_y: int) -> int:
        pad_l = off_x & 1
        pad_t = off_y & 1
        off_x -= pad_l
        off_y -= pad_t
        sw = (cropped.width + pad_l + 1) & ~1
        sh = (cropped.height + pad_t + 1) & ~1
        padded = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
        padded.paste(cropped, (pad_l, pad_t))
        rect = ninten_page.try_alloc(padded)
        if rect is None:
            raise RuntimeError("Ninten page 256x256 overflowed!")
        sid = len(sprite_frames)
        sprite_frames.append((rect[0], rect[1], rect[2], rect[3], off_x, off_y, sw, sh, 0))
        return sid

    def get_or_pack_cell(cell_idx: int) -> int:
        if cell_idx in cell_to_sprite:
            return cell_to_sprite[cell_idx]
        if cell_idx < 0 or cell_idx >= cols * rows:
            cell_idx = 0
        r, c = divmod(cell_idx, cols)
        sub = ninten_img.crop((c * cw, r * ch, (c + 1) * cw, (r + 1) * ch))
        bb = sub.getbbox()
        if bb is None:
            rect = ninten_page.try_alloc(Image.new("RGBA", (2, 2), (0, 0, 0, 0)))
            sid = len(sprite_frames)
            sprite_frames.append((rect[0], rect[1], rect[2], rect[3], 0, 0, 0, 0, 0))
            cell_to_sprite[cell_idx] = sid
            return sid
        cropped = sub.crop(bb)
        off_x = bb[0] - ((cw + 1) // 2)
        off_y = bb[1] - (ch // 2) - 4
        sid = pack_even_sprite(cropped, off_x, off_y)
        cell_to_sprite[cell_idx] = sid
        return sid

    anim_out = []
    for anim_name in ("Idle", "Walk", "Run"):
        ya = yaml_anims[anim_name]
        dirs_frames = [[0] * 8 for _ in range(8)]
        dirs_dur = [[150] * 8 for _ in range(8)]
        dir_len = [0] * 8
        for d_idx in range(min(8, len(ya["dirs"]))):
            seq = ya["dirs"][d_idx]
            dir_len[d_idx] = min(8, len(seq))
            for f_i in range(dir_len[d_idx]):
                raw_fid, dur = seq[f_i]
                cell_idx = (raw_fid - 1) if one_based else raw_fid
                dirs_frames[d_idx][f_i] = get_or_pack_cell(cell_idx)
                dirs_dur[d_idx][f_i] = max(16, int(round(dur * 1000.0)))
        anim_out.append((anim_name, dirs_frames, dirs_dur, dir_len, ya["loop"]))

    shadow_img = Image.open(ENCORE_ROOT / "Graphics" / "Character Sprites" / "Shadow.png").convert("RGBA")
    shadow_sid = pack_even_sprite(shadow_img, -((shadow_img.width + 1) // 2), 7 - (shadow_img.height // 2))
    anim_out.append(("Shadow", [[shadow_sid] * 8 for _ in range(8)], [[1000] * 8 for _ in range(8)], [1] * 8, 1))

    clut, raw_bytes = quantize_page_to_t8_clut(ninten_page.img)

    sfx_dir = ENCORE_ROOT / "Audio" / "Sound effects"
    sfx_list = [
        decode_audio_44100_mono_i16(sfx_dir / "M3" / "door_open.wav"),
        decode_audio_44100_mono_i16(sfx_dir / "Door_Short.mp3", trim_silence=True),
        decode_audio_44100_mono_i16(sfx_dir / "Stairs_Up.mp3", trim_silence=True),
        decode_audio_44100_mono_i16(sfx_dir / "Stairs_Down.mp3", trim_silence=True),
    ]
    step_names = ("grass", "wood", "stone", "soil", "sand", "metal", "water", "cave")
    step_list = [
        decode_audio_44100_mono_i16(sfx_dir / "Footsteps" / f"{sn}.mp3", trim_silence=False)
        for sn in step_names
    ]

    out_path = OUT_DIR / "ninten.pak"
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(
            struct.pack(
                "<IIIIHH4I8I",
                NINT_MAGIC,
                NINT_VERSION,
                ninten_page.w,
                ninten_page.h,
                len(sprite_frames),
                len(anim_out),
                *[len(s) for s in sfx_list],
                *[len(s) for s in step_list],
            )
        )
        f.write(struct.pack("<256I", *clut))
        f.write(raw_bytes)
        for sf in sprite_frames:
            f.write(struct.pack("<HHHHhhhhB3x", *sf))
        for name, dirs_frames, dirs_dur, dir_len, loop in anim_out:
            nb = name.encode("ascii")[:15].ljust(16, b"\x00")
            flat_f = [v for row in dirs_frames for v in row]
            flat_d = [v for row in dirs_dur for v in row]
            f.write(struct.pack("<16s64H64H8BB3x", nb, *flat_f, *flat_d, *dir_len, loop))
        for s in sfx_list + step_list:
            if s:
                f.write(struct.pack(f"<{len(s)}h", *s))
    total_step_kb = sum(len(s) * 2 for s in step_list) / 1024.0
    print(f"Wrote {out_path} ({out_path.stat().st_size / 1024:.1f} KB, steps={total_step_kb:.1f} KB)")