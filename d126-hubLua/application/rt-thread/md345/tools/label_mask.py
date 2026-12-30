"""A4 masks for the SD game launcher, from the SDK's Noto Sans SC."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

SDK = Path(__file__).resolve().parents[4]
DEFAULT_FONT = (SDK / "packages/artinchip/lvgl-ui/lvgl_v9/lvgl/tests/src/"
                "test_files/fonts/noto/NotoSansSC-Regular.ttf")


def face_at(size):
    return ImageFont.truetype(str(DEFAULT_FONT), 3*size, layout_engine=ImageFont.Layout.BASIC)


def cjk_faces():
    # Match the 3x cells, baselines and strokes in md_font.c.
    return ((face_at(18), 1, (18, 20), (0, 50)),
            (face_at(31), 2, (32, 34), (1, 85)))


def pack_mask(mask, w, h):
    raw = mask.resize((w, h), Image.Resampling.LANCZOS).tobytes()
    packed = bytes((a//17 << 4) | (b//17) for a, b in zip(raw[::2], raw[1::2]))
    return w, h, packed


def label_mask(face, text, stroke, cell=None, origin=None):
    # Render the complete outline first so wide ASCII and accents never clip.
    left, top, right, bottom = face.getbbox(text, anchor="ls", stroke_width=stroke)
    ink = Image.new("L", (right-left, max(1, bottom-top)))
    ImageDraw.Draw(ink).text((-left, -top), text, font=face, anchor="ls",
                             stroke_width=stroke, fill=255)
    if not cell:
        w, h = ((ink.width+5)//6)*2, (ink.height+2)//3
        if w > 560 or h >= 40:
            raise ValueError("Launcher label too large: "+text)
        return pack_mask(ink, w, h)

    w, h = cell
    mask = Image.new("L", (3*w, 3*h))
    bounds = ink.getbbox()
    if not bounds:
        if not text.isspace():
            raise ValueError(f"Empty glyph U+{ord(text):04X}")
        return pack_mask(mask, w, h)

    ink = ink.crop(bounds)
    x = origin[0] + left + bounds[0]
    y = origin[1] + top + bounds[1]
    latin = text.isascii() or 0xc0 <= ord(text) <= 0x024f
    advance = (12 if w <= 18 else 20)*3 if latin else mask.width
    limit = advance-3 if latin else advance
    if ink.width > limit or ink.height > mask.height:
        ink = ink.resize((min(ink.width, limit), min(ink.height, mask.height)),
                         Image.Resampling.LANCZOS)
    if latin:
        x = (advance-ink.width)//2
    mask.paste(ink, (max(0, min(x, mask.width-ink.width)),
                     max(0, min(y, mask.height-ink.height))))
    return pack_mask(mask, w, h)
