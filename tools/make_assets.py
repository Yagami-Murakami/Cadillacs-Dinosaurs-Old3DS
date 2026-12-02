#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Generate original studio-grade V0.8 homebrew icon (48x48), HOME banner (256x128), and chime (WAV)."""

from __future__ import annotations

import math
import os
import struct
import wave
from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter, ImageFont

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ART_PATH = os.path.join(REPO_ROOT, "3ds", "banner_art.jpg")


FONT_TITLE_CANDIDATES = [
    "/usr/share/fonts/opentype/urw-base35/NimbusSans-BoldItalic.otf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-BoldItalic.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
]

FONT_SUB_CANDIDATES = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/opentype/urw-base35/NimbusSans-Bold.otf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
]


def load_font(candidates: list[str], size: int) -> ImageFont.FreeTypeFont | ImageFont.ImageFont:
    for path in candidates:
        if os.path.exists(path):
            return ImageFont.truetype(path, size=size)
    return ImageFont.load_default()


def vertical_gradient_rgba(size: tuple[int, int], stops: list[tuple[float, tuple[int, int, int, int]]]) -> Image.Image:
    w, h = size
    strip = Image.new("RGBA", (1, h))
    px = strip.load()
    for y in range(h):
        t = y / max(1, h - 1)
        idx = 0
        while idx + 1 < len(stops) - 1 and t > stops[idx + 1][0]:
            idx += 1
        t0, c0 = stops[idx]
        t1, c1 = stops[idx + 1]
        u = 0.0 if t1 <= t0 else max(0.0, min(1.0, (t - t0) / (t1 - t0)))
        px[0, y] = tuple(int(c0[k] + (c1[k] - c0[k]) * u) for k in range(4))
    return strip.resize((w, h), Image.Resampling.BILINEAR)


def draw_beveled_frame(img: Image.Image, radius: int, thickness: int) -> None:
    w, h = img.size
    overlay = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(overlay)
    # Outer dark rim
    d.rounded_rectangle([0, 0, w - 1, h - 1], radius=radius, outline=(22, 16, 10, 255), width=max(2, thickness // 3))
    # Brushed gold bezel
    pad = max(2, thickness // 4)
    d.rounded_rectangle(
        [pad, pad, w - 1 - pad, h - 1 - pad],
        radius=max(2, radius - pad),
        outline=(236, 178, 52, 255),
        width=thickness,
    )
    # Top-left bright specular highlight
    inset = pad + max(1, thickness // 4)
    d.rounded_rectangle(
        [inset, inset, w - 1 - inset, h - 1 - inset],
        radius=max(2, radius - inset),
        outline=(255, 232, 148, 170),
        width=max(1, thickness // 4),
    )
    # Inner dark recess shadow
    in2 = pad + thickness
    d.rounded_rectangle(
        [in2, in2, w - 1 - in2, h - 1 - in2],
        radius=max(2, radius - in2),
        outline=(18, 22, 28, 235),
        width=max(2, thickness // 3),
    )
    img.alpha_composite(overlay)


def draw_trex_silhouette(draw: ImageDraw.ImageDraw, ox: float, oy: float, scale: float, fill, rim=None) -> None:
    def pts(coords: list[tuple[float, float]]) -> list[tuple[float, float]]:
        return [(ox + x * scale, oy + y * scale) for x, y in coords]

    # Fierce roaring T-Rex bust polygon (100% original stylized vector art)
    body = pts([
        (0.08, 0.96), (0.18, 0.68), (0.28, 0.50), (0.34, 0.31),
        (0.41, 0.17), (0.53, 0.11), (0.69, 0.10), (0.86, 0.14),
        (0.95, 0.22), (0.94, 0.29), (0.82, 0.30), (0.71, 0.28),
        (0.61, 0.31), (0.63, 0.38), (0.76, 0.41), (0.87, 0.44),
        (0.84, 0.50), (0.68, 0.50), (0.55, 0.47), (0.51, 0.57),
        (0.57, 0.65), (0.51, 0.72), (0.45, 0.69), (0.47, 0.80),
        (0.53, 0.96),
    ])
    if rim is not None:
        rim_pts = [(x + 2.5 * scale / 100.0, y - 1.5 * scale / 100.0) for x, y in body]
        draw.polygon(rim_pts, fill=rim)
    draw.polygon(body, fill=fill)

    # Upper & lower crisp teeth highlights inside open jaw
    upper_teeth = [
        [(0.70, 0.28), (0.725, 0.335), (0.75, 0.285)],
        [(0.77, 0.29), (0.795, 0.345), (0.82, 0.295)],
        [(0.84, 0.295), (0.865, 0.345), (0.89, 0.295)],
    ]
    lower_teeth = [
        [(0.69, 0.47), (0.71, 0.42), (0.73, 0.475)],
        [(0.76, 0.48), (0.78, 0.43), (0.80, 0.485)],
        [(0.82, 0.49), (0.835, 0.445), (0.855, 0.485)],
    ]
    for tri in upper_teeth + lower_teeth:
        draw.polygon(pts(tri), fill=(248, 240, 210, 255))

    # Fierce brow eye + golden pupil glint
    eye = pts([(0.56, 0.18), (0.63, 0.165), (0.65, 0.205), (0.585, 0.215)])
    draw.polygon(eye, fill=(255, 206, 56, 255))
    ex, ey = ox + 0.61 * scale, oy + 0.19 * scale
    er = max(1.5, 0.014 * scale)
    draw.ellipse([ex - er, ey - er, ex + er, ey + er], fill=(255, 252, 232, 255))


def draw_convertible_silhouette(draw: ImageDraw.ImageDraw, ox: float, oy: float, w: float, h: float) -> None:
    def pt(x: float, y: float) -> tuple[float, float]:
        return (ox + x * w, oy + y * h)

    # Classic retro convertible profile facing right
    chassis = [
        pt(0.03, 0.72), pt(0.05, 0.46), pt(0.16, 0.40), pt(0.32, 0.42),
        pt(0.38, 0.30), pt(0.45, 0.30), pt(0.43, 0.43), pt(0.59, 0.43),
        pt(0.67, 0.26), pt(0.71, 0.26), pt(0.65, 0.43), pt(0.92, 0.47),
        pt(0.97, 0.56), pt(0.95, 0.74), pt(0.84, 0.76), pt(0.10, 0.76),
    ]
    draw.polygon(chassis, fill=(184, 34, 38, 255))

    # Hood highlight & chrome trim line
    draw.line([pt(0.07, 0.52), pt(0.93, 0.53)], fill=(255, 206, 98, 255), width=max(2, int(h * 0.05)))
    draw.line([pt(0.66, 0.28), pt(0.70, 0.28)], fill=(210, 245, 255, 255), width=max(2, int(h * 0.04)))

    # Chrome bumpers & headlight
    draw.rounded_rectangle([pt(0.91, 0.58), pt(0.99, 0.72)], radius=max(2, int(h * 0.05)), fill=(230, 238, 246, 255))
    draw.rounded_rectangle([pt(0.01, 0.58), pt(0.08, 0.72)], radius=max(2, int(h * 0.05)), fill=(220, 228, 236, 255))
    draw.ellipse([pt(0.91, 0.47), pt(0.97, 0.56)], fill=(255, 246, 176, 255))

    # Wheels + chrome rims
    for wx in (0.24, 0.78):
        r_out = h * 0.22
        r_in = h * 0.11
        cx, cy = ox + wx * w, oy + 0.76 * h
        draw.ellipse([cx - r_out, cy - r_out, cx + r_out, cy + r_out], fill=(16, 18, 22, 255), outline=(64, 72, 82, 255), width=max(1, int(h * 0.03)))
        draw.ellipse([cx - r_in, cy - r_in, cx + r_in, cy + r_in], fill=(220, 228, 238, 255))


def draw_gradient_text(
    canvas: Image.Image,
    pos: tuple[int, int],
    text: str,
    font: ImageFont.FreeTypeFont | ImageFont.ImageFont,
    stops: list[tuple[float, tuple[int, int, int, int]]],
    outline_px: int = 6,
    shadow_offset: tuple[int, int] = (8, 10),
) -> tuple[int, int, int, int]:
    tmp_draw = ImageDraw.Draw(canvas)
    bbox = tmp_draw.textbbox((0, 0), text, font=font, stroke_width=outline_px)
    pad = outline_px * 2 + max(abs(shadow_offset[0]), abs(shadow_offset[1])) + 16
    tw = (bbox[2] - bbox[0]) + pad * 2
    th = (bbox[3] - bbox[1]) + pad * 2
    ox = pad - bbox[0]
    oy = pad - bbox[1]

    # Shadow layer
    shadow_layer = Image.new("RGBA", (tw, th), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shadow_layer)
    sd.text(
        (ox + shadow_offset[0], oy + shadow_offset[1]),
        text,
        font=font,
        fill=(10, 6, 16, 220),
        stroke_width=outline_px,
        stroke_fill=(10, 6, 16, 220),
    )
    shadow_layer = shadow_layer.filter(ImageFilter.GaussianBlur(radius=max(1, outline_px // 2)))

    # Crisp dark outline
    outline_layer = Image.new("RGBA", (tw, th), (0, 0, 0, 0))
    od = ImageDraw.Draw(outline_layer)
    od.text((ox, oy), text, font=font, fill=(24, 14, 18, 255), stroke_width=outline_px, stroke_fill=(24, 14, 18, 255))

    # Gradient fill masked by glyph alpha
    mask = Image.new("L", (tw, th), 0)
    md = ImageDraw.Draw(mask)
    md.text((ox, oy), text, font=font, fill=255)
    grad = vertical_gradient_rgba((tw, th), stops)
    fill_layer = Image.new("RGBA", (tw, th), (0, 0, 0, 0))
    fill_layer.paste(grad, (0, 0), mask)

    px, py = pos[0] - ox, pos[1] - oy
    canvas.alpha_composite(shadow_layer, (px, py))
    canvas.alpha_composite(outline_layer, (px, py))
    canvas.alpha_composite(fill_layer, (px, py))
    return (pos[0], pos[1], pos[0] + (bbox[2] - bbox[0]), pos[1] + (bbox[3] - bbox[1]))


def load_hero_artwork() -> Image.Image | None:
    if os.path.exists(ART_PATH):
        return Image.open(ART_PATH).convert("RGBA")
    return None


def make_icon(path: str) -> None:
    # 8x supersampling (384x384 -> 48x48) for razor-sharp edges on 3DS HOME Menu.
    # Use opaque dark corners so 16-bit RGB565 SMDH icons never suffer hard black edge aliasing.
    s = 384
    art = load_hero_artwork()
    if art is not None:
        # Tight 1:1 crop containing both the roaring T-Rex bust + fiery sunset (top-left)
        # and the crimson 1953 Cadillac convertible racing through canyon dust (bottom-right).
        aw, ah = art.size
        crop_size = ah
        cx0 = max(0, min(aw - crop_size, int(aw * 0.245)))
        cropped = art.crop((cx0, 0, cx0 + crop_size, crop_size))
        canvas = cropped.resize((s, s), Image.Resampling.LANCZOS)
        canvas = ImageEnhance.Contrast(canvas).enhance(1.08)
        canvas = ImageEnhance.Color(canvas).enhance(1.12)
        # Subtle bottom-left darkening only behind V0.8 chip so the T-Rex & Cadillac pop cleanly
        vignette = Image.new("RGBA", (s, s), (0, 0, 0, 0))
        vd = ImageDraw.Draw(vignette)
        vd.pieslice([-80, s - 210, 240, s + 110], start=0, end=360, fill=(8, 12, 18, 145))
        vignette = vignette.filter(ImageFilter.GaussianBlur(radius=28))
        canvas.alpha_composite(vignette)
        draw = ImageDraw.Draw(canvas)
    else:
        canvas = vertical_gradient_rgba(
            (s, s),
            [
                (0.00, (14, 24, 44, 255)),
                (0.55, (18, 52, 58, 255)),
                (0.75, (14, 72, 62, 255)),
                (1.00, (10, 28, 36, 255)),
            ],
        )
        glow = Image.new("RGBA", (s, s), (0, 0, 0, 0))
        gd = ImageDraw.Draw(glow)
        gd.ellipse([48, 36, 336, 324], fill=(255, 132, 32, 120))
        glow = glow.filter(ImageFilter.GaussianBlur(radius=26))
        canvas.alpha_composite(glow)
        draw = ImageDraw.Draw(canvas)
        draw_trex_silhouette(draw, ox=34, oy=52, scale=288.0, fill=(16, 26, 30, 255), rim=(255, 186, 62, 230))

    # Solid dark outer corners so RGB565 SMDH shows crisp gold bezel
    corner_bg = Image.new("RGBA", (s, s), (14, 16, 22, 255))
    mask = Image.new("L", (s, s), 0)
    ImageDraw.Draw(mask).rounded_rectangle([6, 6, s - 7, s - 7], radius=34, fill=255)
    framed = Image.composite(canvas, corner_bg, mask)
    draw_beveled_frame(framed, radius=34, thickness=18)

    out = framed.resize((48, 48), Image.Resampling.LANCZOS)
    out = out.filter(ImageFilter.UnsharpMask(radius=0.7, percent=55, threshold=3))

    # Draw pixel-exact bottom-left "V0.8" micro-badge directly at 48x48 so digits never blur
    od = ImageDraw.Draw(out)
    od.rectangle([3, 34, 24, 44], fill=(12, 16, 26, 255), outline=(248, 194, 58, 255))
    glyphs_4x5 = {
        "V": ["X..X", "X..X", "X..X", ".XX.", ".XX."],
        "0": [".XX.", "X..X", "X..X", "X..X", ".XX."],
        ".": ["...", "...", "...", "...", ".X."],
        "8": [".XX.", "X..X", ".XX.", "X..X", ".XX."],
    }
    gx = 5
    gy = 37
    px = out.load()
    for ch in "V0.8":
        pat = glyphs_4x5[ch]
        for row_i, row in enumerate(pat):
            for col_i, bit in enumerate(row):
                if bit == "X":
                    px[gx + col_i, gy + row_i] = (255, 240, 140, 255)
        gx += len(pat[0]) + 1

    out.convert("RGB").save(path, format="PNG", optimize=True)


def make_banner(path: str) -> None:
    # 4x supersampling (1024x512 -> 256x128) for studio-grade 3DS HOME Menu banner
    w, h = 1024, 512
    art = load_hero_artwork()
    if art is not None:
        aw, ah = art.size
        target_h = int(round(aw / 2.0))
        top_y = max(0, min(ah - target_h, int((ah - target_h) * 0.55)))
        cropped = art.crop((0, top_y, aw, top_y + target_h))
        canvas = cropped.resize((w, h), Image.Resampling.LANCZOS)
        canvas = ImageEnhance.Contrast(canvas).enhance(1.06)
        canvas = ImageEnhance.Color(canvas).enhance(1.10)

        # Focused upper-right twilight contrast scrim behind marquee lettering
        scrim = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        sd = ImageDraw.Draw(scrim)
        sd.pieslice([390, -140, 1140, 290], start=0, end=360, fill=(8, 12, 28, 175))
        scrim = scrim.filter(ImageFilter.GaussianBlur(radius=48))
        canvas.alpha_composite(scrim)
    else:
        canvas = vertical_gradient_rgba(
            (w, h),
            [
                (0.00, (14, 18, 42, 255)),
                (0.36, (44, 24, 62, 255)),
                (0.64, (132, 46, 52, 255)),
                (0.68, (24, 48, 44, 255)),
                (1.00, (8, 18, 26, 255)),
            ],
        )
        draw = ImageDraw.Draw(canvas)
        draw_trex_silhouette(draw, ox=66, oy=78, scale=272.0, fill=(15, 22, 28, 255), rim=(255, 178, 56, 235))
        draw_convertible_silhouette(draw, ox=136, oy=352, w=262.0, h=112.0)

    # Classic arcade marquee logo cleanly bounded inside [470..988] on upper-right twilight sky
    title_font = load_font(FONT_TITLE_CANDIDATES, 82)
    din_font = load_font(FONT_TITLE_CANDIDATES, 72)
    v_font = load_font(FONT_SUB_CANDIDATES, 28)
    tag_font = load_font(FONT_SUB_CANDIDATES, 24)

    measure = ImageDraw.Draw(canvas)
    center_x = 724

    cad_txt = "CADILLACS"
    cb = measure.textbbox((0, 0), cad_txt, font=title_font)
    cad_x = min(980 - (cb[2] - cb[0]) - cb[0], center_x - (cb[2] - cb[0]) // 2 - cb[0])
    draw_gradient_text(
        canvas,
        (cad_x, 26),
        cad_txt,
        title_font,
        stops=[
            (0.00, (255, 252, 212, 255)),
            (0.45, (255, 206, 52, 255)),
            (0.75, (238, 114, 24, 255)),
            (1.00, (186, 36, 24, 255)),
        ],
        outline_px=8,
        shadow_offset=(7, 8),
    )

    dino_txt = "& DINOSAURS"
    db = measure.textbbox((0, 0), dino_txt, font=din_font)
    dino_x = min(984 - (db[2] - db[0]) - db[0], center_x - (db[2] - db[0]) // 2 - db[0])
    draw_gradient_text(
        canvas,
        (dino_x, 108),
        dino_txt,
        din_font,
        stops=[
            (0.00, (255, 244, 156, 255)),
            (0.38, (255, 168, 34, 255)),
            (0.82, (224, 46, 30, 255)),
            (1.00, (148, 18, 22, 255)),
        ],
        outline_px=8,
        shadow_offset=(7, 8),
    )

    # Compact crisp V0.8 badge pill dynamically sized so text never collides
    draw = ImageDraw.Draw(canvas)
    vb = draw.textbbox((0, 0), "V0.8", font=v_font)
    vw, vh = vb[2] - vb[0], vb[3] - vb[1]
    tag_text = "OLD 3DS • RECOMP"
    tb = draw.textbbox((0, 0), tag_text, font=tag_font)
    tw = tb[2] - tb[0]

    pill_h = 52
    vchip_w = vw + 28
    pill_w = 10 + vchip_w + 16 + tw + 18
    pill_x0 = center_x - pill_w // 2
    pill_y0 = 196
    pill = [pill_x0, pill_y0, pill_x0 + pill_w, pill_y0 + pill_h]
    draw.rounded_rectangle([pill[0] + 5, pill[1] + 5, pill[2] + 5, pill[3] + 5], radius=16, fill=(6, 8, 14, 210))
    draw.rounded_rectangle(pill, radius=16, fill=(14, 20, 34, 240), outline=(244, 188, 56, 255), width=5)

    vchip = [pill_x0 + 8, pill_y0 + 7, pill_x0 + 8 + vchip_w, pill_y0 + pill_h - 7]
    draw.rounded_rectangle(vchip, radius=11, fill=(244, 182, 42, 255))
    draw.text(
        ((vchip[0] + vchip[2] - vw) // 2 - vb[0], (vchip[1] + vchip[3] - vh) // 2 - vb[1]),
        "V0.8",
        font=v_font,
        fill=(18, 18, 24, 255),
    )

    tx = vchip[2] + 14 - tb[0]
    ty = (pill[1] + pill[3] - (tb[3] - tb[1])) // 2 - tb[1]
    draw.text((tx, ty), tag_text, font=tag_font, fill=(240, 248, 246, 255))

    # Subtle arcade CRT scanlines + gold bezel frame
    scan = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    scd = ImageDraw.Draw(scan)
    for y in range(0, h, 8):
        scd.line([(0, y), (w, y)], fill=(0, 0, 0, 18), width=2)
    canvas.alpha_composite(scan)

    draw_beveled_frame(canvas, radius=22, thickness=12)

    out = canvas.resize((256, 128), Image.Resampling.LANCZOS)
    out = out.filter(ImageFilter.UnsharpMask(radius=0.7, percent=55, threshold=3))
    out.save(path, format="PNG", optimize=True)


def make_jingle(path: str) -> None:
    rate = 22050
    dur = 1.35
    total = int(rate * dur)
    # Crisp 90s arcade FM brass rising chord jingle (E4 -> G4 -> B4 -> E5 + fifth warmth)
    notes = [
        (0.00, 0.14, 329.63, 0.34),
        (0.11, 0.25, 392.00, 0.36),
        (0.22, 0.38, 493.88, 0.38),
        (0.34, 1.25, 659.25, 0.44),
        (0.34, 1.25, 493.88, 0.24),
        (0.34, 1.25, 329.63, 0.20),
    ]
    pcm = bytearray()
    for i in range(total):
        t = i / rate
        val_l = 0.0
        val_r = 0.0
        for idx, (t0, t1, freq, amp) in enumerate(notes):
            if t0 <= t < t1:
                dt = t - t0
                att = min(1.0, dt / 0.008)
                dec = math.exp(-3.1 * dt) if (t1 - t0) > 0.4 else math.exp(-5.0 * dt)
                fade = min(1.0, (t1 - t) / 0.04)
                s = (
                    0.65 * math.sin(2.0 * math.pi * freq * t)
                    + 0.25 * math.sin(4.0 * math.pi * freq * t)
                    + 0.10 * math.sin(6.0 * math.pi * freq * t)
                )
                pan = 0.5 + 0.12 * math.sin(idx * 1.7)
                val_l += att * dec * fade * amp * s * (1.0 - pan * 0.25)
                val_r += att * dec * fade * amp * s * (0.75 + pan * 0.25)
        sl = max(-32767, min(32767, int(val_l * 24000)))
        sr = max(-32767, min(32767, int(val_r * 24000)))
        pcm.extend(struct.pack("<hh", sl, sr))

    with wave.open(path, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(bytes(pcm))


def main() -> None:
    os.makedirs("assets", exist_ok=True)
    make_icon("assets/icon.png")
    make_banner("assets/banner.png")
    make_jingle("assets/banner.wav")
    print("Generated V0.8 assets/icon.png, assets/banner.png, assets/banner.wav")


if __name__ == "__main__":
    main()
