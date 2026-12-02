#!/usr/bin/env python3
"""Generate crisp dark-slate PNG performance charts from real Old 3DS hardware telemetry."""

from __future__ import annotations

import os
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))

FONT_BOLD = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
]
FONT_REG = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
]

BG = (13, 17, 23, 255)        # #0d1117 GitHub dark canvas
CARD = (22, 27, 34, 255)      # #161b22 card fill
BORDER = (48, 54, 61, 255)    # #30363d subtle border
GRID = (38, 45, 56, 255)
TEXT = (240, 246, 252, 255)
MUTED = (139, 148, 158, 255)

RED = (248, 81, 73, 255)
AMBER = (240, 173, 78, 255)
TEAL = (56, 189, 248, 255)
GREEN = (63, 185, 80, 255)
PURPLE = (163, 113, 247, 255)
CYAN = (57, 211, 184, 255)


def load_font(candidates: list[str], size: int) -> ImageFont.FreeTypeFont | ImageFont.ImageFont:
    for p in candidates:
        if os.path.exists(p):
            return ImageFont.truetype(p, size=size)
    return ImageFont.load_default()


def txt(draw: ImageDraw.ImageDraw, pos: tuple[float, float], s: str, font, fill=TEXT, anchor="lt"):
    draw.text(pos, s, font=font, fill=fill, anchor=anchor)


def rounded_card(draw: ImageDraw.ImageDraw, box: tuple[int, int, int, int], r=24):
    draw.rounded_rectangle(box, radius=r, fill=CARD, outline=BORDER, width=3)


def make_fps_chart(out_path: str) -> None:
    # 2x supersampled 3200x1680 -> 1600x840
    W, H = 3200, 1680
    img = Image.new("RGBA", (W, H), BG)
    d = ImageDraw.Draw(img)

    f_title = load_font(FONT_BOLD, 56)
    f_sub = load_font(FONT_REG, 32)
    f_h2 = load_font(FONT_BOLD, 38)
    f_lbl = load_font(FONT_BOLD, 30)
    f_val = load_font(FONT_BOLD, 28)
    f_sm = load_font(FONT_REG, 26)
    f_kpi = load_font(FONT_BOLD, 64)

    txt(d, (88, 64), "Nintendo Old 3DS (Stock) — FPS & Simulation Capacity Evolution", f_title, TEXT)
    txt(d, (88, 134), "Real hardware telemetry logs (V0.4 -> V0.8 Final Optimization Edition) • CPS-1 target: 59.64 Hz • Zero frameskip", f_sub, MUTED)

    # Left Card: Bar chart (x=88..2060, y=210..1580)
    rounded_card(d, (88, 210, 2060, 1580))
    txt(d, (136, 255), "Presented FPS vs Simulation Capacity", f_h2, TEXT)

    # Legend
    d.rounded_rectangle((1220, 260, 1252, 292), radius=6, fill=GREEN)
    txt(d, (1268, 276), "Presented FPS (active)", f_sm, TEXT, anchor="lm")
    d.rounded_rectangle((1640, 260, 1672, 292), radius=6, fill=TEAL)
    txt(d, (1688, 276), "Simulation Capacity (FPS)", f_sm, TEXT, anchor="lm")

    px0, py0, px1, py1 = 230, 360, 1980, 1440
    y_max = 95.0

    # Grid lines
    for tick in (0, 20, 40, 60, 80):
        yy = py1 - (tick / y_max) * (py1 - py0)
        d.line([(px0, yy), (px1, yy)], fill=GRID, width=2)
        txt(d, (px0 - 20, yy), f"{tick}", f_sm, MUTED, anchor="rm")

    # 59.64 Hz target line + label on clear left sky above V0.4 bars
    y_tgt = py1 - (59.64 / y_max) * (py1 - py0)
    for dash_x in range(px0, px1, 34):
        d.line([(dash_x, y_tgt), (min(px1, dash_x + 20), y_tgt)], fill=AMBER, width=4)
    txt(d, (px0 + 18, y_tgt - 18), "CPS-1 Target: 59.64 FPS (16.77 ms)", f_val, AMBER, anchor="lb")

    # Axes
    d.line([(px0, py0), (px0, py1), (px1, py1)], fill=BORDER, width=4)

    series = [
        ("V0.4\n(3,907f)", 19.74, 23.34, RED, "42.84 ms sim"),
        ("V0.6\n(54,168f)", 41.63, 69.34, AMBER, "PICA200 HW"),
        ("V0.7\n(Async)", 58.10, 73.87, CYAN, "0 interp"),
        ("V0.8 FINAL\n(33,382f)", 58.91, 83.13, GREEN, "57.75 wall FPS"),
    ]

    group_w = (px1 - px0) / len(series)
    bar_w = 112
    gap = 22
    for idx, (label, avg_v, sim_v, col, note) in enumerate(series):
        cx = px0 + group_w * (idx + 0.5)
        bx0 = cx - bar_w - gap // 2
        by0 = py1 - (avg_v / y_max) * (py1 - py0)
        d.rounded_rectangle((bx0, by0, bx0 + bar_w, py1), radius=10, fill=col)
        # Background pill for values near the target line so dashed amber line never cuts digits
        lbl_y = by0 + 36 if avg_v >= 55.0 else by0 - 16
        lbl_col = (13, 17, 23, 255) if avg_v >= 55.0 else col
        lbl_anch = "mm" if avg_v >= 55.0 else "mb"
        txt(d, (bx0 + bar_w / 2, lbl_y), f"{avg_v:.2f}", f_val, lbl_col, anchor=lbl_anch)

        sx0 = cx + gap // 2
        sy0 = py1 - (sim_v / y_max) * (py1 - py0)
        d.rounded_rectangle((sx0, sy0, sx0 + bar_w, py1), radius=10, fill=TEAL)
        txt(d, (sx0 + bar_w / 2, sy0 - 16), f"{sim_v:.2f}", f_val, TEAL, anchor="mb")

        # X labels
        lines = label.split("\n")
        txt(d, (cx, py1 + 26), lines[0], f_lbl, TEXT, anchor="mt")
        txt(d, (cx, py1 + 66), f"{lines[1]} • {note}", f_sm, MUTED, anchor="mt")

    # Right Column KPI cards (x=2100..3112)
    # Card 1: Total Speedup
    rounded_card(d, (2100, 210, 3112, 540))
    txt(d, (2148, 252), "OVERALL HARDWARE GAIN (V0.4 -> V0.8)", f_sm, MUTED)
    txt(d, (2148, 306), "2.98x (+198.4%)", f_kpi, GREEN)
    txt(d, (2148, 404), "19.74 FPS -> 58.91 FPS active on stock Old 3DS", f_lbl, TEXT)
    txt(d, (2148, 456), "83.13 FPS sim capacity (12.03 ms vs 42.84 ms)", f_sm, TEAL)

    # Card 2: Hardware Fidelity & Static Coverage
    rounded_card(d, (2100, 574, 3112, 1060))
    txt(d, (2148, 618), "V0.8 HARDWARE EXECUTION AUDIT", f_sm, MUTED)
    rows = [
        ("Frames Sim / Ren / Pres:", "33,382 / 33,382 / 33,382", TEXT),
        ("Frameskip:", "0 (Zero frames skipped)", GREEN),
        ("Interpreted M68K / Z80:", "0 / 0 cycles (100% AOT)", GREEN),
        ("PICA200 Atlas Cache Hit:", "99.6% (11 draws / frame)", CYAN),
        ("Cold ROM Load Time:", "9.305 s (5.180 s Kabuki)", TEXT),
        ("Audio Underruns / VB miss:", "231 / 1,400 (OpenDSP Core 1)", AMBER),
    ]
    ry = 682
    for k, v, c in rows:
        txt(d, (2148, ry), k, f_sm, MUTED)
        txt(d, (3064, ry), v, f_val, c, anchor="rt")
        ry += 58

    # Card 3: Core 0 vs Core 1 Split
    rounded_card(d, (2100, 1094, 3112, 1580))
    txt(d, (2148, 1138), "V0.8 HARDWARE PROFILING (ms / frame)", f_sm, MUTED)
    prof_rows = [
        ("Motorola 68000 (Core 0)", 6.708, 12.0, TEAL),
        ("Video PICA200 (Core 0)", 2.077, 12.0, CYAN),
        ("Z80 Audio CPU (Core 0)", 3.130, 12.0, PURPLE),
        ("QSound HLE (Core 1)", 6.168, 12.0, GREEN),
        ("Swizzle (0.05) + GPU Wait (0.01)", 0.060, 12.0, AMBER),
    ]
    py = 1200
    for name, ms, cap, col in prof_rows:
        txt(d, (2148, py), name, f_sm, TEXT)
        txt(d, (3064, py), f"{ms:.3f} ms" if ms >= 0.1 else "0.05 + 0.01 ms", f_val, col, anchor="rt")
        bar_bg = (2148, py + 36, 3064, py + 52)
        d.rounded_rectangle(bar_bg, radius=8, fill=GRID)
        fw = max(14, int((min(ms, cap) / cap) * (3064 - 2148)))
        d.rounded_rectangle((2148, py + 36, 2148 + fw, py + 52), radius=8, fill=col)
        py += 74

    txt(d, (88, 1618), "Source: Physical Nintendo Old 3DS development logs (benchmarks/port_v0.8_old3ds.log & historical V0.4/V0.6/V0.7 sessions).", f_sm, MUTED)

    out = img.resize((1600, 840), Image.Resampling.LANCZOS)
    out.convert("RGB").save(out_path, format="PNG", optimize=True)


def make_breakdown_chart(out_path: str) -> None:
    W, H = 3200, 1680
    img = Image.new("RGBA", (W, H), BG)
    d = ImageDraw.Draw(img)

    f_title = load_font(FONT_BOLD, 56)
    f_sub = load_font(FONT_REG, 32)
    f_h2 = load_font(FONT_BOLD, 38)
    f_lbl = load_font(FONT_BOLD, 28)
    f_val = load_font(FONT_BOLD, 26)
    f_sm = load_font(FONT_REG, 25)

    txt(d, (88, 64), "Nintendo Old 3DS (Stock) — Frame Time & Subsystem Breakdown", f_title, TEXT)
    txt(d, (88, 134), "Real hardware per-frame cost reduction (milliseconds/frame, lower is better) • Budget: 16.77 ms @ 59.64 Hz", f_sub, MUTED)

    # Left Card: Total Simulation Time vs 16.77 ms Budget (x=88..1340, y=210..1580)
    rounded_card(d, (88, 210, 1340, 1580))
    txt(d, (136, 256), "Total Simulation Time (sim_ms)", f_h2, TEXT)
    txt(d, (136, 308), "-71.9% Core 0 frame time from V0.4 to V0.8", f_sm, GREEN)

    lx0, ly0, lx1, ly1 = 230, 390, 1260, 1440
    ymax_sim = 48.0
    for t in (0, 10, 20, 30, 40):
        yy = ly1 - (t / ymax_sim) * (ly1 - ly0)
        d.line([(lx0, yy), (lx1, yy)], fill=GRID, width=2)
        txt(d, (lx0 - 18, yy), f"{t} ms", f_sm, MUTED, anchor="rm")

    yb = ly1 - (16.768 / ymax_sim) * (ly1 - ly0)
    for dash_x in range(lx0, lx1, 32):
        d.line([(dash_x, yb), (min(lx1, dash_x + 18), yb)], fill=AMBER, width=4)
    txt(d, (lx1 - 8, yb - 16), "16.77 ms arcade budget", f_val, AMBER, anchor="rb")
    d.line([(lx0, ly0), (lx0, ly1), (lx1, ly1)], fill=BORDER, width=4)

    sim_bars = [
        ("V0.4", 42.84, RED, "SW Render"),
        ("V0.6", 14.42, AMBER, "PICA200 HW"),
        ("V0.7*", 13.54, CYAN, "73.87 sim FPS"),
        ("V0.8", 12.03, GREEN, "83.13 sim FPS"),
    ]
    gw = (lx1 - lx0) / len(sim_bars)
    bw = 136
    for i, (lbl, val, col, sub) in enumerate(sim_bars):
        cx = lx0 + gw * (i + 0.5)
        bx0 = cx - bw / 2
        by0 = ly1 - (val / ymax_sim) * (ly1 - ly0)
        d.rounded_rectangle((bx0, by0, bx0 + bw, ly1), radius=10, fill=col)
        txt(d, (cx, by0 - 16), f"{val:.2f} ms", f_val, col, anchor="mb")
        txt(d, (cx, ly1 + 26), lbl, f_lbl, TEXT, anchor="mt")
        txt(d, (cx, ly1 + 66), sub, f_sm, MUTED, anchor="mt")

    # Right Card: Subsystem Horizontal Comparison (x=1380..3112, y=210..1580)
    rounded_card(d, (1380, 210, 3112, 1580))
    txt(d, (1430, 256), "Subsystem Execution Costs (Hardware Logs, ms/frame)", f_h2, TEXT)
    txt(d, (1430, 308), "Comparing measured subsystems across versions (V0.4 -> V0.6/V0.7 -> V0.8 Final)", f_sm, MUTED)

    metrics = [
        ("Render / Video (Core 0)", [("V0.4 SW", 24.099, RED), ("V0.8 PICA200", 2.077, GREEN)], "-91.4% (hardware atlases)"),
        ("Motorola 68000 (Core 0)", [("V0.4*", 17.682, RED), ("V0.7", 7.294, CYAN), ("V0.8", 6.708, GREEN)], "0 interp; 32-bit/inline ARMv6K"),
        ("Z80 Sound CPU (Core 0)", [("V0.4", 6.195, RED), ("V0.7", 4.074, CYAN), ("V0.8", 3.130, GREEN)], "-49.5%; 4 KiB page table + inline"),
        ("QSound DSP16 HLE (Core 1)", [("V0.4", 9.574, RED), ("V0.6", 6.516, AMBER), ("V0.7", 7.978, PURPLE), ("V0.8", 6.168, GREEN)], "Stack 1836B->116B; dual SMLAD"),
        ("Swizzle + GPU Wait (Core 0)", [("V0.4 Swz", 2.280, RED), ("V0.6 Wait", 3.320, AMBER), ("V0.8 Swz+Wait", 0.060, GREEN)], "Swz 0.05 ms + GPU Wait 0.01 ms"),
    ]

    bar_x0 = 1860
    bar_x1 = 2900
    max_ms = 25.0
    cur_y = 390
    for group_name, entries, note in metrics:
        txt(d, (1430, cur_y), group_name, f_lbl, TEXT)
        txt(d, (3064, cur_y), note, f_sm, CYAN, anchor="rt")
        cur_y += 44
        for ver_lbl, ms, col in entries:
            txt(d, (bar_x0 - 20, cur_y + 15), ver_lbl, f_sm, MUTED, anchor="rm")
            d.rounded_rectangle((bar_x0, cur_y + 2, bar_x1, cur_y + 28), radius=7, fill=GRID)
            w = max(12, int((min(ms, max_ms) / max_ms) * (bar_x1 - bar_x0)))
            d.rounded_rectangle((bar_x0, cur_y + 2, bar_x0 + w, cur_y + 28), radius=7, fill=col)
            txt(d, (bar_x0 + w + 16, cur_y + 15), f"{ms:.3f} ms" if ms >= 0.1 else f"{ms:.2f} ms", f_val, col, anchor="lm")
            cur_y += 38
        cur_y += 28

    txt(d, (88, 1618), "*Notes: V0.4 M68K (17.682 ms) included ~5.14 ms mid-frame video overlap fixed in V0.6. V0.7 sim_ms (~13.54 ms) derived from reported 73.87 sim_fps.", f_sm, MUTED)

    out = img.resize((1600, 840), Image.Resampling.LANCZOS)
    out.convert("RGB").save(out_path, format="PNG", optimize=True)


def main() -> None:
    make_fps_chart(os.path.join(HERE, "fps_evolution.png"))
    make_breakdown_chart(os.path.join(HERE, "frame_time_breakdown.png"))
    print("Generated benchmarks/fps_evolution.png and benchmarks/frame_time_breakdown.png")


if __name__ == "__main__":
    main()
