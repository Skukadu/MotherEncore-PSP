from PIL import Image


def get_rgba_pixels(img: Image.Image):
    if hasattr(img, "get_flattened_data"):
        return list(img.get_flattened_data())
    return list(img.getdata())


class AtlasPage:
    def __init__(self, w: int, h: int):
        self.w = w
        self.h = h
        self.img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        self.x = 0
        self.y = 0
        self.row_h = 0

    def try_alloc(self, sprite: Image.Image):
        sw, sh = sprite.size
        pad = 1
        if sw > self.w or sh > self.h:
            return None
        if self.x + sw > self.w:
            self.x = 0
            self.y += self.row_h + pad
            self.row_h = 0
        if self.y + sh > self.h:
            return None
        px, py = self.x, self.y
        self.img.paste(sprite, (px, py))
        self.x += sw + pad
        if sh > self.row_h:
            self.row_h = sh
        return (px, py, px + sw, py + sh)


def quantize_page_to_t8_clut(img: Image.Image):
    w, h = img.size
    pixels = get_rgba_pixels(img)
    unique_vis = set()
    translucent = set()

    for r, g, b, a in pixels:
        if a == 0:
            continue
        unique_vis.add((r, g, b, a))
        if a < 250:
            translucent.add((r, g, b, a))

    clut = [0] * 256
    color_map = {}

    if len(unique_vis) <= 255:
        for i, rgba in enumerate(sorted(unique_vis), start=1):
            r, g, b, a = rgba
            clut[i] = (a << 24) | (b << 16) | (g << 8) | r
            color_map[rgba] = i
        out = bytearray(w * h)
        for i, rgba in enumerate(pixels):
            out[i] = 0 if rgba[3] == 0 else color_map[rgba]
        return clut, bytes(out)

    trans_list = sorted(translucent, key=lambda c: (c[0] + c[1] + c[2], c[3]))[:31]
    trans_start = 256 - len(trans_list)
    for idx, (r, g, b, a) in enumerate(trans_list):
        slot = trans_start + idx
        clut[slot] = (a << 24) | (b << 16) | (g << 8) | r
        color_map[(r, g, b, a)] = slot

    opaque_slots = trans_start - 1
    q_rgb = img.convert("RGB").quantize(colors=opaque_slots, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = q_rgb.getpalette() or []
    for k in range(opaque_slots):
        r = pal[k * 3 + 0] if k * 3 + 0 < len(pal) else 0
        g = pal[k * 3 + 1] if k * 3 + 1 < len(pal) else 0
        b = pal[k * 3 + 2] if k * 3 + 2 < len(pal) else 0
        clut[1 + k] = 0xFF000000 | (b << 16) | (g << 8) | r

    q_data = get_rgba_pixels(q_rgb)
    out = bytearray(w * h)
    for i, (r, g, b, a) in enumerate(pixels):
        if a == 0:
            out[i] = 0
        elif a < 250 and (r, g, b, a) in color_map:
            out[i] = color_map[(r, g, b, a)]
        else:
            out[i] = 1 + (q_data[i] % opaque_slots)
    return clut, bytes(out)


def img_has_translucent_alpha(img: Image.Image) -> int:
    for _, _, _, a in get_rgba_pixels(img):
        if 0 < a < 250:
            return 1
    return 0

FLAVOR_OLD_COLORS = [
    (243, 242, 244),  # 1: Border
    (191, 180, 205),  # 2: DarkerBorder
    (122, 108, 134),  # 3: InnerBorder
    ( 20,  17,  23),  # 4: Interior
    (186,  83, 228),  # 5: Highlight
    (214, 206, 223),  # 6: InteriorSecondary
    ( 51,  41,  67),  # 7: InvalidHighlight
    (180,  45,  45),  # 8: Accent8
]

def quantize_ui_page_to_t8_clut(img: Image.Image, flavor_rects: list):
    """Packs UI page T8 CLUT with slots 1..8 fixed to Plain MenuFlavor colors for flavor_rects."""
    w, h = img.size
    pixels = get_rgba_pixels(img)

    flavor_mask = bytearray(w * h)
    for x0, y0, x1, y1 in flavor_rects:
        for py in range(max(0, y0), min(h, y1)):
            row_off = py * w
            for px in range(max(0, x0), min(w, x1)):
                flavor_mask[row_off + px] = 1

    def match_flavor_slot(r, g, b):
        for idx, (fr, fg, fb) in enumerate(FLAVOR_OLD_COLORS, start=1):
            if (r - fr) * (r - fr) + (g - fg) * (g - fg) + (b - fb) * (b - fb) <= 27:
                return idx
        return 0

    clut = [0] * 256
    for idx, (fr, fg, fb) in enumerate(FLAVOR_OLD_COLORS, start=1):
        clut[idx] = 0xFF000000 | (fb << 16) | (fg << 8) | fr

    out = bytearray(w * h)
    other_colors = set()
    for i, (r, g, b, a) in enumerate(pixels):
        if a == 0:
            continue
        if flavor_mask[i]:
            slot = match_flavor_slot(r, g, b)
            if slot != 0 and a >= 250:
                out[i] = slot
                continue
        other_colors.add((r, g, b, a))

    color_map = {}
    max_other = 256 - 9  # 247 slots (9..255)
    if len(other_colors) <= max_other:
        for idx, rgba in enumerate(sorted(other_colors), start=9):
            r, g, b, a = rgba
            clut[idx] = (a << 24) | (b << 16) | (g << 8) | r
            color_map[rgba] = idx
        for i, rgba in enumerate(pixels):
            if rgba[3] == 0 or out[i] != 0:
                continue
            out[i] = color_map[rgba]
        return clut, bytes(out)

    # Quantize remaining non-flavor colors if > 247
    q_rgb = img.convert("RGB").quantize(colors=max_other, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = q_rgb.getpalette() or []
    for k in range(max_other):
        r = pal[k * 3 + 0] if k * 3 + 0 < len(pal) else 0
        g = pal[k * 3 + 1] if k * 3 + 1 < len(pal) else 0
        b = pal[k * 3 + 2] if k * 3 + 2 < len(pal) else 0
        clut[9 + k] = 0xFF000000 | (b << 16) | (g << 8) | r
    q_data = get_rgba_pixels(q_rgb)
    for i, (r, g, b, a) in enumerate(pixels):
        if a == 0 or out[i] != 0:
            continue
        out[i] = 9 + (q_data[i] % max_other)
    return clut, bytes(out)