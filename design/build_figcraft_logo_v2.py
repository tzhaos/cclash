#!/usr/bin/env python3
"""Build cclash Logo V2 — 16 Genuinely Distinct Styles (S01-S16 across 4 Contrasting Worlds)
native editable .figcraft brand specification and export @2x PNGs via figcraft-cli.exe.

4 Contrasting Worlds x 4 Distinct Styles:
- World 1 (S01-S04): Minimal Geometric & Monogram (Zero Animals)
- World 2 (S05-S08): Tunnel, Optical Split & Precision Tech
- World 3 (S09-S12): Modern Cat Quartet (4 Totally Different Cat Aesthetics)
- World 4 (S13-S16): Material, Glass, Tactile & Dot-Matrix

Master Grid: Normalized 0..100 precision vector geometry scaled cleanly to all preview sizes.
Zero Unicode emojis, zero tofu blocks, zero placeholder blobs.
"""

import json
import math
import re
import shutil
import struct
import subprocess
from pathlib import Path
from shutil import rmtree
from uuid import uuid4

DESIGN_DIR = Path(__file__).resolve().parent
DOCUMENT = DESIGN_DIR / "cclash_logo_v2.figcraft"
EXPORTS = DESIGN_DIR / "exports-logo-v2"
PREVIEW_DIR = Path(
    r"C:\Users\Tian\.gemini\antigravity\brain\8e5d9aad-3d32-4080-98f2-373054a4ed12\logo-v2-preview"
)
RUN_DIR = Path(r"F:\Workspace\.codex-runs\20261228-0414-logo-16styles-figcraft")
MANIFEST_PATH = RUN_DIR / "logo_16styles_manifest.json"

FONT_UI = "Segoe UI Variable"
FONT_CJK = "Microsoft YaHei UI"
FONT_MONO = "Consolas"

PURE_WHITE = "#FFFFFF"

EMOJI_RE = re.compile(
    "["
    "\U0001F000-\U0001FFFF"
    "\U00002600-\U000027BF"
    "\U0000FE0F"
    "\U0000200D"
    "]"
)


def resolve_figcraft_cli() -> str:
    candidates = [
        Path(r"C:\Program Files\ArtCraft\FigCraft\figcraft-cli.exe"),
        Path(r"F:\Workspace\.codex-runs\tools\figcraft\figcraft-cli.exe"),
    ]
    tools_root = Path(r"F:\Workspace\.codex-runs\tools\figcraft")
    if tools_root.exists():
        for p in tools_root.rglob("figcraft-cli.exe"):
            candidates.insert(0, p)
    for c in candidates:
        if c.is_file():
            return str(c)
    found = shutil.which("figcraft-cli") or shutil.which("figcraft-cli.exe")
    if found:
        return found
    raise FileNotFoundError("figcraft-cli.exe not found")


# ---------------------------------------------------------------------------
# Pure Math & Vector Geometry Primitives (Normalized 0..100 Grid)
# ---------------------------------------------------------------------------

def _fmt(v: float) -> str:
    s = f"{v:.2f}".rstrip("0").rstrip(".")
    return "0" if s == "-0" else s


def signed_area(pts) -> float:
    """Positive = CW in screen Y-down coords; Negative = CCW."""
    n = len(pts)
    a = 0.0
    for i in range(n):
        x1, y1 = pts[i]
        x2, y2 = pts[(i + 1) % n]
        a += x1 * y2 - x2 * y1
    return 0.5 * a


def ensure_cw(pts):
    pts = list(pts)
    return pts if signed_area(pts) >= 0 else list(reversed(pts))


def ensure_ccw(pts):
    pts = list(pts)
    return pts if signed_area(pts) <= 0 else list(reversed(pts))


def poly(pts, cw=True) -> str:
    ordered = ensure_cw(pts) if cw else ensure_ccw(pts)
    parts = [f"M {_fmt(ordered[0][0])} {_fmt(ordered[0][1])}"]
    for x, y in ordered[1:]:
        parts.append(f"L {_fmt(x)} {_fmt(y)}")
    parts.append("Z")
    return " ".join(parts)


def mirror_x(pts, axis=50.0):
    return [(2.0 * axis - x, y) for x, y in pts]


def sym_poly(left_pts, axis=50.0, cw=True) -> str:
    full = list(left_pts)
    for x, y in reversed(left_pts):
        mx = 2.0 * axis - x
        if abs(mx - full[-1][0]) > 1e-4 or abs(y - full[-1][1]) > 1e-4:
            if abs(mx - full[0][0]) > 1e-4 or abs(y - full[0][1]) > 1e-4:
                full.append((mx, y))
    return poly(full, cw=cw)


def rounded_poly(pts, radius=2.0, cw=True) -> str:
    """Closed polygon with smooth quadratic-bezier rounded corners."""
    ordered = ensure_cw(pts) if cw else ensure_ccw(pts)
    n = len(ordered)
    radii = radius if isinstance(radius, (list, tuple)) else [radius] * n
    cmds = []
    starts, corners, ends = [], [], []
    for i in range(n):
        p_prev = ordered[(i - 1) % n]
        p_curr = ordered[i]
        p_next = ordered[(i + 1) % n]
        r = radii[i]
        v1 = (p_prev[0] - p_curr[0], p_prev[1] - p_curr[1])
        v2 = (p_next[0] - p_curr[0], p_next[1] - p_curr[1])
        l1 = math.hypot(*v1)
        l2 = math.hypot(*v2)
        if r <= 0 or l1 < 1e-4 or l2 < 1e-4:
            starts.append(p_curr)
            corners.append(None)
            ends.append(p_curr)
        else:
            d = min(r, l1 * 0.44, l2 * 0.44)
            p1 = (p_curr[0] + v1[0] / l1 * d, p_curr[1] + v1[1] / l1 * d)
            p2 = (p_curr[0] + v2[0] / l2 * d, p_curr[1] + v2[1] / l2 * d)
            starts.append(p1)
            corners.append(p_curr)
            ends.append(p2)
    cmds.append(f"M {_fmt(starts[0][0])} {_fmt(starts[0][1])}")
    for i in range(n):
        if i > 0:
            cmds.append(f"L {_fmt(starts[i][0])} {_fmt(starts[i][1])}")
        if corners[i] is not None:
            cx, cy = corners[i]
            ex, ey = ends[i]
            cmds.append(f"Q {_fmt(cx)} {_fmt(cy)} {_fmt(ex)} {_fmt(ey)}")
    cmds.append("Z")
    return " ".join(cmds)


def rounded_rect_path(x, y, w, h, r, cw=True) -> str:
    r = min(r, w * 0.5, h * 0.5)
    k = 0.55228475 * r
    x0, y0, x1, y1 = x, y, x + w, y + h
    if cw:
        return (
            f"M {_fmt(x0 + r)} {_fmt(y0)} "
            f"L {_fmt(x1 - r)} {_fmt(y0)} "
            f"C {_fmt(x1 - r + k)} {_fmt(y0)} {_fmt(x1)} {_fmt(y0 + r - k)} {_fmt(x1)} {_fmt(y0 + r)} "
            f"L {_fmt(x1)} {_fmt(y1 - r)} "
            f"C {_fmt(x1)} {_fmt(y1 - r + k)} {_fmt(x1 - r + k)} {_fmt(y1)} {_fmt(x1 - r)} {_fmt(y1)} "
            f"L {_fmt(x0 + r)} {_fmt(y1)} "
            f"C {_fmt(x0 + r - k)} {_fmt(y1)} {_fmt(x0)} {_fmt(y1 - r + k)} {_fmt(x0)} {_fmt(y1 - r)} "
            f"L {_fmt(x0)} {_fmt(y0 + r)} "
            f"C {_fmt(x0)} {_fmt(y0 + r - k)} {_fmt(x0 + r - k)} {_fmt(y0)} {_fmt(x0 + r)} {_fmt(y0)} Z"
        )
    return (
        f"M {_fmt(x0 + r)} {_fmt(y0)} "
        f"C {_fmt(x0 + r - k)} {_fmt(y0)} {_fmt(x0)} {_fmt(y0 + r - k)} {_fmt(x0)} {_fmt(y0 + r)} "
        f"L {_fmt(x0)} {_fmt(y1 - r)} "
        f"C {_fmt(x0)} {_fmt(y1 - r + k)} {_fmt(x0 + r - k)} {_fmt(y1)} {_fmt(x0 + r)} {_fmt(y1)} "
        f"L {_fmt(x1 - r)} {_fmt(y1)} "
        f"C {_fmt(x1 - r + k)} {_fmt(y1)} {_fmt(x1)} {_fmt(y1 - r + k)} {_fmt(x1)} {_fmt(y1 - r)} "
        f"L {_fmt(x1)} {_fmt(y0 + r)} "
        f"C {_fmt(x1)} {_fmt(y0 + r - k)} {_fmt(x1 - r + k)} {_fmt(y0)} {_fmt(x1 - r)} {_fmt(y0)} Z"
    )


def circle_path(cx, cy, r, cw=True) -> str:
    k = 0.55228475 * r
    if cw:
        return (
            f"M {_fmt(cx)} {_fmt(cy - r)} "
            f"C {_fmt(cx + k)} {_fmt(cy - r)} {_fmt(cx + r)} {_fmt(cy - k)} {_fmt(cx + r)} {_fmt(cy)} "
            f"C {_fmt(cx + r)} {_fmt(cy + k)} {_fmt(cx + k)} {_fmt(cy + r)} {_fmt(cx)} {_fmt(cy + r)} "
            f"C {_fmt(cx - k)} {_fmt(cy + r)} {_fmt(cx - r)} {_fmt(cy + k)} {_fmt(cx - r)} {_fmt(cy)} "
            f"C {_fmt(cx - r)} {_fmt(cy - k)} {_fmt(cx - k)} {_fmt(cy - r)} {_fmt(cx)} {_fmt(cy - r)} Z"
        )
    return (
        f"M {_fmt(cx)} {_fmt(cy - r)} "
        f"C {_fmt(cx - k)} {_fmt(cy - r)} {_fmt(cx - r)} {_fmt(cy - k)} {_fmt(cx - r)} {_fmt(cy)} "
        f"C {_fmt(cx - r)} {_fmt(cy + k)} {_fmt(cx - k)} {_fmt(cy + r)} {_fmt(cx)} {_fmt(cy + r)} "
        f"C {_fmt(cx + k)} {_fmt(cy + r)} {_fmt(cx + r)} {_fmt(cy + k)} {_fmt(cx + r)} {_fmt(cy)} "
        f"C {_fmt(cx + r)} {_fmt(cy - k)} {_fmt(cx + k)} {_fmt(cy - r)} {_fmt(cx)} {_fmt(cy - r)} Z"
    )


def ellipse_path(cx, cy, rx, ry, cw=True) -> str:
    kx, ky = 0.55228475 * rx, 0.55228475 * ry
    if cw:
        return (
            f"M {_fmt(cx)} {_fmt(cy - ry)} "
            f"C {_fmt(cx + kx)} {_fmt(cy - ry)} {_fmt(cx + rx)} {_fmt(cy - ky)} {_fmt(cx + rx)} {_fmt(cy)} "
            f"C {_fmt(cx + rx)} {_fmt(cy + ky)} {_fmt(cx + kx)} {_fmt(cy + ry)} {_fmt(cx)} {_fmt(cy + ry)} "
            f"C {_fmt(cx - kx)} {_fmt(cy + ry)} {_fmt(cx - rx)} {_fmt(cy + ky)} {_fmt(cx - rx)} {_fmt(cy)} "
            f"C {_fmt(cx - rx)} {_fmt(cy - ky)} {_fmt(cx - kx)} {_fmt(cy - ry)} {_fmt(cx)} {_fmt(cy - ry)} Z"
        )
    return (
        f"M {_fmt(cx)} {_fmt(cy - ry)} "
        f"C {_fmt(cx - kx)} {_fmt(cy - ry)} {_fmt(cx - rx)} {_fmt(cy - ky)} {_fmt(cx - rx)} {_fmt(cy)} "
        f"C {_fmt(cx - rx)} {_fmt(cy + ky)} {_fmt(cx - kx)} {_fmt(cy + ry)} {_fmt(cx)} {_fmt(cy + ry)} "
        f"C {_fmt(cx + kx)} {_fmt(cy + ry)} {_fmt(cx + rx)} {_fmt(cy + ky)} {_fmt(cx + rx)} {_fmt(cy)} "
        f"C {_fmt(cx + rx)} {_fmt(cy - ky)} {_fmt(cx + kx)} {_fmt(cy - ry)} {_fmt(cx)} {_fmt(cy - ry)} Z"
    )


def arc_pts(cx, cy, rx, ry, start_deg, end_deg, steps=36, rot_deg=0.0):
    rad_rot = math.radians(rot_deg)
    cr, sr = math.cos(rad_rot), math.sin(rad_rot)
    out = []
    for i in range(steps + 1):
        t = i / steps
        a = math.radians(start_deg + (end_deg - start_deg) * t)
        lx = rx * math.cos(a)
        ly = ry * math.sin(a)
        out.append((cx + lx * cr - ly * sr, cy + lx * sr + ly * cr))
    return out


def ring_arc_poly(cx, cy, r_out, r_in, start_deg, end_deg,
                  steps=40, round_caps=False, cw=True) -> str:
    """Closed annular arc polygon, optionally with smooth semicircular rounded end caps."""
    outer = arc_pts(cx, cy, r_out, r_out, start_deg, end_deg, steps=steps)
    inner = arc_pts(cx, cy, r_in, r_in, end_deg, start_deg, steps=steps)
    if not round_caps:
        return poly(outer + inner, cw=cw)
    r_mid = 0.5 * (r_out + r_in)
    cap_r = 0.5 * (r_out - r_in)
    # End cap at end_deg
    a_end = math.radians(end_deg)
    ecx, ecy = cx + r_mid * math.cos(a_end), cy + r_mid * math.sin(a_end)
    sign = 1.0 if end_deg >= start_deg else -1.0
    cap_end = arc_pts(ecx, ecy, cap_r, cap_r, end_deg, end_deg + sign * 180.0, steps=12)[1:-1]
    # Start cap at start_deg
    a_st = math.radians(start_deg)
    scx, scy = cx + r_mid * math.cos(a_st), cy + r_mid * math.sin(a_st)
    cap_start = arc_pts(scx, scy, cap_r, cap_r, start_deg + sign * 180.0, start_deg, steps=12)[1:-1]
    return poly(outer + cap_end + inner + cap_start, cw=cw)


def rotate_pts(pts, deg, cx=50.0, cy=50.0):
    rad = math.radians(deg)
    c, s = math.cos(rad), math.sin(rad)
    return [(cx + (x - cx) * c - (y - cy) * s, cy + (x - cx) * s + (y - cy) * c) for x, y in pts]


def shear_pts(pts, angle_deg, cx=50.0, cy=50.0):
    """Italic horizontal shear: top moves right, bottom moves left for positive angle_deg."""
    k = math.tan(math.radians(angle_deg))
    return [(x - (y - cy) * k, y) for x, y in pts]


def open_path(pts) -> str:
    parts = [f"M {_fmt(pts[0][0])} {_fmt(pts[0][1])}"]
    for x, y in pts[1:]:
        parts.append(f"L {_fmt(x)} {_fmt(y)}")
    return " ".join(parts)


def transform_path(path: str, scale: float, ox: float = 0.0, oy: float = 0.0) -> str:
    """Scale and translate an SVG path containing M, L, C, Q, Z commands."""
    tokens = re.findall(r"[MLCQZ]|-?\d+(?:\.\d+)?", path)
    out = []
    i = 0
    while i < len(tokens):
        tok = tokens[i]
        if tok in ("M", "L", "C", "Q", "Z"):
            out.append(tok)
            i += 1
        else:
            x = float(tokens[i]) * scale + ox
            y = float(tokens[i + 1]) * scale + oy
            out.append(_fmt(x))
            out.append(_fmt(y))
            i += 2
    return " ".join(out)


def grad(stops, x0=0.0, y0=0.0, x1=1.0, y1=1.0):
    return {"type": "linearGradient", "from": [x0, y0], "to": [x1, y1], "stops": list(stops)}


def radial(stops, x0=0.5, y0=0.2, x1=0.5, y1=1.0):
    return {"type": "radialGradient", "from": [x0, y0], "to": [x1, y1], "stops": list(stops)}


def layer(name, path, fill=PURE_WHITE, stroke=None, sw=0.0, opacity=None,
          cap="round", join="round", effects=None):
    d = {"name": name, "path": path, "fill": fill}
    if stroke:
        d["stroke"] = stroke
        d["sw"] = sw
        d["cap"] = cap
        d["join"] = join
    if opacity is not None:
        d["opacity"] = opacity
    if effects:
        d["effects"] = effects
    return d


def vshadow(color, dy=2.5, blur=6.0, dx=0.0):
    return [{"type": "dropShadow", "color": color, "offset": [dx, dy], "radius": blur}]


# ---------------------------------------------------------------------------
# WORLD 1 — Minimal Geometric & Monogram (Zero Animals) : S01 - S04
# ---------------------------------------------------------------------------

def build_s01():
    """S01 · Interlock CC (极简黑白双 C 环) — Linear / Vercel obsidian & pure white weave."""
    # Left C centered at (37.5, 50), opens right (-40..+40 deg -> solid 40..320 deg)
    # Right C centered at (62.5, 50), opens left (140..220 deg -> solid -140..140 deg)
    # Crossing angles for R_mid=20.75, dx=12.5: cos(theta)=12.5/20.75 -> theta ~= 52.95 deg!
    # At top crossing (x=50, y~33.4): Left-C passes OVER (Right-C splits cleanly around -127 deg)
    # At bottom crossing (x=50, y~66.6): Right-C passes OVER (Left-C splits cleanly around +53 deg)
    r_out, r_in = 26.0, 15.5
    lcx, rcx, cy = 37.5, 62.5, 50.0

    # Left C split at bottom crossing (~53 deg) with crisp weave gap (38..68 deg -> Wait:
    # Left C starts at 40 deg! Wait: 53 deg is near the 40 deg opening, so let's open at 36 deg
    # OR let's center at (39, 50) & (61, 50) where dx=11, R_mid=21 -> cos=11/21 -> theta=58.4 deg!
    # Even better: offset slightly diagonally! Left C at (38, 46), Right C at (62, 54)!
    # Let's compute exact clean symmetrical crossings with lcx=39, rcx=61, cy=50, r_out=26.5, r_in=16.0:
    # r_mid = 21.25, dx = 11.0 -> cos(theta) = 0.5176 -> theta = 58.8 deg!
    # Left C solid from 30..330 deg -> crossings at +58.8 deg (bottom) and +301.2 deg (top).
    # Right C solid from -150..+150 deg -> crossings at -121.2 deg (top) and +121.2 deg (bottom).
    # Now both crossings are well inside the solid arcs (~29 deg from every terminal)!
    r_out, r_in = 26.5, 16.2
    lcx, rcx, cy = 39.0, 61.0, 50.0
    gap = 11.5  # razor-crisp weave clearance degrees

    # Left C: passes OVER at top (301.2 deg), UNDER at bottom (58.8 deg)
    left_main = ring_arc_poly(lcx, cy, r_out, r_in, 58.8 + gap, 334.0, steps=44)
    left_tip = ring_arc_poly(lcx, cy, r_out, r_in, 26.0, 58.8 - gap, steps=12)

    # Right C: passes OVER at bottom (121.2 deg), UNDER at top (-121.2 deg)
    right_main = ring_arc_poly(rcx, cy, r_out, r_in, -121.2 + gap, 154.0, steps=44)
    right_tip = ring_arc_poly(rcx, cy, r_out, r_in, -154.0, -121.2 - gap, steps=12)

    return {
        "id": "S01",
        "world": 1,
        "tag": "MONOGRAM",
        "name_cn": "极简黑白双 C 环",
        "name_en": "Interlock CC",
        "brief_cn": "曜石黑底与极纯白双 C 穿插环，Linear 级极简",
        "desc_cn": "曜石黑圆角方块内嵌精密穿插的纯白双 C 几何环，上下压叠留白清晰表达分流与回环路由。",
        "accent": "#0F172A",
        "swatches": ["#0B0F17", "#FFFFFF", "#CBD5E1"],
        "bg": grad(["#171D29", "#0B0F17", "#05070B"], 0.1, 0.0, 0.9, 1.0),
        "glow": radial(["rgba(255, 255, 255, 0.09)", "rgba(255, 255, 255, 0.0)"], 0.5, 0.0, 0.5, 0.9),
        "rim": "rgba(255, 255, 255, 0.18)",
        "shadow": "rgba(11, 15, 23, 0.30)",
        "light_bg": False,
        "qs_bg": grad(["#1E293B", "#0B0F17"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("left_tip", left_tip, grad(["#CBD5E1", "#F8FAFC"], 0.0, 0.0, 1.0, 1.0)),
            layer("right_tip", right_tip, grad(["#F8FAFC", "#CBD5E1"], 0.0, 0.0, 1.0, 1.0)),
            layer("left_main", left_main, grad(["#FFFFFF", "#E2E8F0"], 0.1, 0.0, 0.9, 1.0)),
            layer("right_main", right_main, grad(["#FFFFFF", "#E2E8F0"], 0.9, 1.0, 0.1, 0.0)),
        ],
        "mono_layers": [
            layer("m_lt", left_tip, PURE_WHITE),
            layer("m_rt", right_tip, PURE_WHITE),
            layer("m_lm", left_main, PURE_WHITE),
            layer("m_rm", right_main, PURE_WHITE),
        ],
    }


def build_s02():
    """S02 · Kinetic Slash (瑞士斜切极速 C) — 22-deg slanted Swiss geometric C + ice-cyan speed cut."""
    # Build upright geometric stadium-C first, then shear by +20 deg for razor aerodynamic lean!
    # Outer C skeleton in upright coordinates before shear:
    # Left spine at x=22..38, top bar y=18..34, bottom bar y=66..82, right terminals x=78
    # Use clean octo-chamfered Swiss racing C profile!
    c_upright = [
        (78, 19), (35, 19), (20, 34), (20, 66), (35, 81), (78, 81),
        (78, 65), (41, 65), (36, 60), (36, 40), (41, 35), (78, 35),
    ]
    # Split the upper-right arm slightly to insert an aerodynamic ice-cyan speed-cut blade!
    c_main_pts = shear_pts([
        (60, 19), (34, 19), (19, 34), (19, 66), (34, 81), (75, 81),
        (75, 65), (41, 65), (36, 60), (36, 40), (41, 35), (60, 35),
    ], 18.0, cx=50.0, cy=50.0)
    # Upper-right detached speed tip (ice-cyan kinetic arrow block!)
    cyan_top = shear_pts([
        (67, 19), (83, 19), (83, 35), (67, 35),
    ], 18.0, cx=50.0, cy=50.0)
    # Mid-channel speed streak dart slicing into the C mouth
    cyan_mid = shear_pts([
        (51, 45), (85, 45), (80, 55), (46, 55),
    ], 18.0, cx=50.0, cy=50.0)

    c_main_p = rounded_poly(c_main_pts, radius=[1.5, 4.5, 4.5, 4.5, 4.5, 1.5, 1.5, 3.0, 3.0, 3.0, 3.0, 1.5])
    cyan_top_p = rounded_poly(cyan_top, radius=1.6)
    cyan_mid_p = rounded_poly(cyan_mid, radius=1.4)

    return {
        "id": "S02",
        "world": 1,
        "tag": "SWISS",
        "name_cn": "瑞士斜切极速 C",
        "name_en": "Kinetic Slash",
        "brief_cn": "钴蓝底 22° 斜切瑞士几何 C，冰青极速断口",
        "desc_cn": "源自瑞士国际主义排版的斜切空气动力 C 字标，冰青断口与高速脉冲条强化纯 C++23 极速感。",
        "accent": "#2563EB",
        "swatches": ["#2563EB", "#1D4ED8", "#38BDF8", "#FFFFFF"],
        "bg": grad(["#3B82F6", "#2563EB", "#1D4ED8"], 0.1, 0.0, 0.9, 1.0),
        "glow": radial(["rgba(125, 211, 252, 0.30)", "rgba(56, 189, 248, 0.0)"], 0.3, 0.0, 0.5, 0.8),
        "rim": "rgba(255, 255, 255, 0.22)",
        "shadow": "rgba(29, 78, 216, 0.28)",
        "light_bg": False,
        "qs_bg": grad(["#3B82F6", "#1D4ED8"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("c_main", c_main_p, grad(["#FFFFFF", "#EFF6FF"], 0.0, 0.0, 0.8, 1.0)),
            layer("cyan_top", cyan_top_p, grad(["#7DD3FC", "#38BDF8"], 0.0, 0.0, 1.0, 1.0)),
            layer("cyan_mid", cyan_mid_p, grad(["#38BDF8", "#BAE6FD"], 0.0, 0.5, 1.0, 0.5)),
        ],
        "mono_layers": [
            layer("m_main", c_main_p, PURE_WHITE),
            layer("m_top", cyan_top_p, PURE_WHITE),
            layer("m_mid", cyan_mid_p, PURE_WHITE),
        ],
    }


def build_s03():
    """S03 · Quantum Knot (霓虹紫青拓扑环) — Tri-petal Mobius routing loops + bright core."""
    # 3 identical sleek elliptical petal loops rotated at -90, 30, 150 deg around (50, 50)
    # Each petal extends outward to r~40 and loops cleanly around center r~13 with weave gap!
    def petal_ring(angle_deg):
        # Construct an open C-like stadium loop in local coordinates centered at (50, 33)
        # Outer loop width 27, height 41; inner hole width 13, height 27; open gap on left flank for weave!
        cx, cy = 50.0, 34.5
        rx_o, ry_o = 15.6, 22.8
        rx_i, ry_i = 8.4, 15.4
        # Smooth continuous topological weave arc with balanced tight clearance
        outer = arc_pts(cx, cy, rx_o, ry_o, -214, 108, steps=40)
        inner = arc_pts(cx, cy, rx_i, ry_i, 108, -214, steps=40)
        pts = rotate_pts(outer + inner, angle_deg, 50.0, 50.0)
        return poly(pts, cw=True)

    p0 = petal_ring(0)
    p1 = petal_ring(120)
    p2 = petal_ring(240)
    core_halo = circle_path(50, 50, 10.5)
    core_dot = circle_path(50, 50, 6.2)

    return {
        "id": "S03",
        "world": 1,
        "tag": "TOPOLOGY",
        "name_cn": "霓虹紫青拓扑环",
        "name_en": "Quantum Knot",
        "brief_cn": "暮夜靛紫底，三叶莫比乌斯路由环汇聚核心节点",
        "desc_cn": "三叶 120° 对称拓扑环在紫靛与电光青渐变间首尾交织，中心纯白核心隐喻多链路智能汇聚。",
        "accent": "#6366F1",
        "swatches": ["#1E1B4B", "#818CF8", "#22D3EE", "#FFFFFF"],
        "bg": grad(["#2B256B", "#1E1B4B", "#110E2E"], 0.15, 0.0, 0.85, 1.0),
        "glow": radial(["rgba(129, 140, 248, 0.34)", "rgba(34, 211, 238, 0.0)"], 0.5, 0.25, 0.5, 0.95),
        "rim": "rgba(165, 180, 252, 0.24)",
        "shadow": "rgba(30, 27, 75, 0.34)",
        "light_bg": False,
        "qs_bg": grad(["#6366F1", "#312E81"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("petal_0", p0, grad(["#C4B5FD", "#818CF8", "#6366F1"], 0.5, 0.0, 0.5, 1.0)),
            layer("petal_1", p1, grad(["#818CF8", "#38BDF8", "#22D3EE"], 0.0, 0.2, 1.0, 0.8)),
            layer("petal_2", p2, grad(["#22D3EE", "#67E8F9", "#818CF8"], 1.0, 0.2, 0.0, 0.8)),
            layer("core_halo", core_halo, "#22D3EE", opacity=0.28),
            layer("core_dot", core_dot, PURE_WHITE),
        ],
        "mono_layers": [
            layer("m_p0", p0, PURE_WHITE),
            layer("m_p1", p1, PURE_WHITE),
            layer("m_p2", p2, PURE_WHITE),
            layer("m_core", core_dot, PURE_WHITE),
        ],
    }


def build_s04():
    """S04 · Bauhaus Modular (包豪斯红黑几何) — Swiss gallery white + charcoal C + vermilion circle."""
    # Pure Euclidean Bauhaus C: outer radius 33, inner radius 14.5, centered at (47, 50),
    # crisp horizontal flat cut on top/bottom right at x=60 (or clean 45-deg/90-deg open mouth)
    # Outer semicircle on left + crisp horizontal top/bottom architectural bars!
    cx, cy = 48.0, 50.0
    r_out, r_in = 33.5, 15.0
    # Left 180-deg semicircular spine from 90 deg (bottom) to 270 deg (top)
    outer_arc = arc_pts(cx, cy, r_out, r_out, 90, 270, steps=40)
    inner_arc = arc_pts(cx, cy, r_in, r_in, 270, 90, steps=32)
    # Extend straight right to x=72 for iconic Braun / Bauhaus modular block proportion
    c_block = poly(
        [(70.0, cy + r_out)] + outer_arc + [(70.0, cy - r_out), (70.0, cy - r_in)] + inner_arc + [(70.0, cy + r_in)],
        cw=True,
    )
    # Single vivid Swiss vermilion signal circle resting cleanly inside/at mouth of C
    red_dot = circle_path(72.0, 50.0, 12.2)

    return {
        "id": "S04",
        "world": 1,
        "tag": "BAUHAUS",
        "name_cn": "包豪斯红黑几何",
        "name_en": "Bauhaus Modular",
        "brief_cn": "美术馆白底配哑黑几何 C 块，单颗瑞士朱红信号圆",
        "desc_cn": "致敬包豪斯与博朗工业设计的纯欧几里得形态，哑光炭黑模块 C 块搭配高饱和朱红信号圆点。",
        "accent": "#DC2626",
        "swatches": ["#FAFAFA", "#111827", "#EF4444"],
        "bg": grad(["#FFFFFF", "#FAFAFA", "#F4F4F5"], 0.0, 0.0, 0.0, 1.0),
        "glow": None,
        "rim": "#D4D4D8",
        "shadow": "rgba(15, 23, 42, 0.14)",
        "light_bg": True,
        "qs_bg": grad(["#18181B", "#111827"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("c_block", c_block, "#111827"),
            layer("vermilion_dot", red_dot, grad(["#F87171", "#EF4444", "#DC2626"], 0.2, 0.1, 0.8, 0.9)),
        ],
        "mono_layers": [
            layer("m_c", c_block, PURE_WHITE),
            layer("m_dot", red_dot, PURE_WHITE),
        ],
    }


# ---------------------------------------------------------------------------
# WORLD 2 — Tunnel, Optical Split & Precision Tech : S05 - S08
# ---------------------------------------------------------------------------

def build_s05():
    """S05 · Warp Tunnel (深空跃迁隧道) — 3 concentric luminous perspective tunnel portals + core beam."""
    def portal_ring(cx, cy, size, thick, rad):
        outer = rounded_rect_path(cx - size / 2, cy - size / 2, size, size, rad, cw=True)
        inner = rounded_rect_path(cx - (size - 2 * thick) / 2, cy - (size - 2 * thick) / 2,
                                  size - 2 * thick, size - 2 * thick, max(2.0, rad - thick * 0.7), cw=False)
        return outer + " " + inner

    # Dynamic slight perspective shift toward upper-right vanishing point (54, 46)
    p1 = portal_ring(48.5, 51.5, 76.0, 5.2, 18.0)
    p2 = portal_ring(51.5, 48.5, 53.0, 4.6, 13.0)
    p3 = portal_ring(54.0, 46.0, 32.0, 4.0, 8.2)
    core_glow = circle_path(55.5, 44.5, 11.5)
    core_beam = circle_path(55.5, 44.5, 6.2)

    # 4 subtle perspective warp rails drawing the eye into the core
    rails = (
        "M 18 21 L 47 38 "
        "M 80 21 L 63 38 "
        "M 18 82 L 47 52 "
        "M 80 82 L 63 52"
    )

    return {
        "id": "S05",
        "world": 2,
        "tag": "TUNNEL",
        "name_cn": "深空跃迁隧道",
        "name_en": "Warp Tunnel",
        "brief_cn": "深空午夜底，三重递进光环门户直指跃迁光核",
        "desc_cn": "三层透视偏移的发光圆角隧道门户由外向内层层提亮，将视觉强力牵引至高速加密跃迁光核。",
        "accent": "#0284C7",
        "swatches": ["#071024", "#0EA5E9", "#38BDF8", "#E0F2FE"],
        "bg": grad(["#0D1F42", "#071024", "#030712"], 0.5, 0.0, 0.5, 1.0),
        "glow": radial(["rgba(56, 189, 248, 0.36)", "rgba(14, 165, 233, 0.0)"], 0.56, 0.45, 0.5, 1.0),
        "rim": "rgba(56, 189, 248, 0.24)",
        "shadow": "rgba(7, 16, 36, 0.34)",
        "light_bg": False,
        "qs_bg": grad(["#0284C7", "#0C4A6E"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("warp_rails", rails, fill="none", stroke="#0EA5E9", sw=1.4, opacity=0.45),
            layer("portal_1", p1, grad(["#0284C7", "#0EA5E9"], 0.0, 1.0, 1.0, 0.0), opacity=0.82),
            layer("portal_2", p2, grad(["#0EA5E9", "#38BDF8"], 0.0, 1.0, 1.0, 0.0)),
            layer("portal_3", p3, grad(["#7DD3FC", "#E0F2FE"], 0.0, 1.0, 1.0, 0.0)),
            layer("core_glow", core_glow, "#38BDF8", opacity=0.35),
            layer("core_beam", core_beam, PURE_WHITE),
        ],
        "mono_layers": [
            layer("m_p1", p1, PURE_WHITE),
            layer("m_p2", p2, PURE_WHITE),
            layer("m_p3", p3, PURE_WHITE),
            layer("m_core", core_beam, PURE_WHITE),
        ],
    }


def build_s06():
    """S06 · Prism Split (牛顿光谱分流棱镜) — Minimalist glass prism splitting white beam into 3 routing rays."""
    # Equilateral glass prism centered slightly left-center so outgoing 3 rays shine dramatically right!
    top = (47.0, 18.0)
    bl = (21.0, 74.0)
    br = (73.0, 74.0)
    prism_fill = poly([top, br, bl], cw=True)
    # Inner bevel facet on left face for crisp optical glass feel
    glass_sheen = poly([top, (47.0, 74.0), bl], cw=True)
    # Outer white crisp prism frame (hollow triangle built via outer/inner for lossless mono!)
    prism_inner = poly([(47.0, 29.0), (65.0, 68.5), (29.0, 68.5)], cw=False)
    prism_frame = prism_fill + " " + prism_inner

    # Incoming white beam from lower-left hitting left face at (35, 44)
    in_beam = poly([(7.0, 56.5), (34.5, 46.5), (36.5, 51.5), (8.5, 62.0)])
    # Internal refracted white dispersion triangle inside prism
    inner_fan = poly([(35.5, 49.0), (59.5, 45.0), (65.5, 58.0)])

    # 3 vivid diverging outgoing routing rays: Direct Emerald, Ice Cyan, Proxy Cobalt!
    ray_emerald = poly([(59.0, 44.0), (93.0, 30.0), (93.0, 38.5), (61.2, 48.8)])
    ray_cyan = poly([(61.4, 49.4), (93.0, 46.5), (93.0, 55.0), (63.4, 54.0)])
    ray_cobalt = poly([(63.6, 54.6), (93.0, 62.5), (93.0, 71.0), (65.8, 59.5)])

    return {
        "id": "S06",
        "world": 2,
        "tag": "OPTICAL",
        "name_cn": "牛顿光谱分流棱镜",
        "name_en": "Prism Split",
        "brief_cn": "深炭黑底，白光经极简玻璃棱镜折射三色路由光线",
        "desc_cn": "纯白光束穿透等边玻璃棱镜，折射为直连翡翠绿、冰青与代理钴蓝三束光谱，精准具象规则分流。",
        "accent": "#0D9488",
        "swatches": ["#111318", "#FFFFFF", "#34D399", "#38BDF8", "#3B82F6"],
        "bg": grad(["#1B1F27", "#111318", "#090B0E"], 0.15, 0.0, 0.85, 1.0),
        "glow": radial(["rgba(56, 189, 248, 0.14)", "rgba(17, 19, 24, 0.0)"], 0.72, 0.50, 0.5, 1.0),
        "rim": "rgba(255, 255, 255, 0.16)",
        "shadow": "rgba(9, 11, 14, 0.34)",
        "light_bg": False,
        "qs_bg": grad(["#1E293B", "#0F172A"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("in_beam", in_beam, grad(["rgba(255,255,255,0.45)", "#FFFFFF"], 0.0, 0.5, 1.0, 0.5)),
            layer("ray_emerald", ray_emerald, grad(["#34D399", "#10B981"], 0.0, 0.5, 1.0, 0.5)),
            layer("ray_cyan", ray_cyan, grad(["#7DD3FC", "#38BDF8"], 0.0, 0.5, 1.0, 0.5)),
            layer("ray_cobalt", ray_cobalt, grad(["#60A5FA", "#3B82F6"], 0.0, 0.5, 1.0, 0.5)),
            layer("prism_glass", prism_fill, "#FFFFFF", opacity=0.08),
            layer("glass_sheen", glass_sheen, "#FFFFFF", opacity=0.09),
            layer("inner_fan", inner_fan, grad(["#FFFFFF", "rgba(255,255,255,0.25)"], 0.0, 0.5, 1.0, 0.5), opacity=0.55),
            layer("prism_frame", prism_frame, PURE_WHITE),
        ],
        "mono_layers": [
            layer("m_in", in_beam, PURE_WHITE),
            layer("m_r1", ray_emerald, PURE_WHITE),
            layer("m_r2", ray_cyan, PURE_WHITE),
            layer("m_r3", ray_cobalt, PURE_WHITE),
            layer("m_prism", prism_frame, PURE_WHITE),
        ],
    }


def build_s07():
    """S07 · Emerald Gateway (翡翠脉冲网关) — Forest-to-emerald gradient + twin symmetrical signal arcs."""
    # Outer & inner symmetrical left/right bridge signal arcs forming an open high-speed gate
    l_outer = ring_arc_poly(46.0, 50.0, 35.5, 27.5, 126, 234, steps=32, round_caps=True)
    r_outer = ring_arc_poly(54.0, 50.0, 35.5, 27.5, -54, 54, steps=32, round_caps=True)
    l_inner = ring_arc_poly(46.5, 50.0, 22.0, 14.8, 128, 232, steps=28, round_caps=True)
    r_inner = ring_arc_poly(53.5, 50.0, 22.0, 14.8, -52, 52, steps=28, round_caps=True)
    # Central high-speed vertical gateway pulse pill
    gate_core = rounded_rect_path(45.5, 36.0, 9.0, 28.0, 4.5, cw=True)

    return {
        "id": "S07",
        "world": 2,
        "tag": "GATEWAY",
        "name_cn": "翡翠脉冲网关",
        "name_en": "Emerald Gateway",
        "brief_cn": "森林翡翠绿渐变，对称双信号波弧构筑极速网关",
        "desc_cn": "深林至翡翠绿渐变底色搭配对称双层纯白信号弧，居中脉冲门柱诠释低延迟稳定直通体验。",
        "accent": "#059669",
        "swatches": ["#064E3B", "#10B981", "#A7F3D0", "#FFFFFF"],
        "bg": grad(["#10B981", "#059669", "#064E3B"], 0.15, 0.0, 0.85, 1.0),
        "glow": radial(["rgba(167, 243, 208, 0.30)", "rgba(16, 185, 129, 0.0)"], 0.5, 0.0, 0.5, 0.85),
        "rim": "rgba(167, 243, 208, 0.28)",
        "shadow": "rgba(6, 78, 59, 0.28)",
        "light_bg": False,
        "qs_bg": grad(["#10B981", "#047857"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("l_outer", l_outer, grad(["#FFFFFF", "#D1FAE5"], 0.0, 0.0, 0.0, 1.0)),
            layer("r_outer", r_outer, grad(["#FFFFFF", "#D1FAE5"], 0.0, 0.0, 0.0, 1.0)),
            layer("l_inner", l_inner, "#A7F3D0"),
            layer("r_inner", r_inner, "#A7F3D0"),
            layer("gate_core", gate_core, PURE_WHITE),
        ],
        "mono_layers": [
            layer("m_lo", l_outer, PURE_WHITE),
            layer("m_ro", r_outer, PURE_WHITE),
            layer("m_li", l_inner, PURE_WHITE),
            layer("m_ri", r_inner, PURE_WHITE),
            layer("m_core", gate_core, PURE_WHITE),
        ],
    }


def build_s08():
    """S08 · Chrono Compass (黑金星盘路由) — Matte obsidian + champagne-amber gold compass dial."""
    # Outer precision bezel ring
    bezel = circle_path(50, 50, 38.5, cw=True) + " " + circle_path(50, 50, 34.5, cw=False)
    inner_track = circle_path(50, 50, 29.0, cw=True) + " " + circle_path(50, 50, 27.6, cw=False)

    # 4 cardinal tick marks (N, E, S, W)
    ticks = []
    for deg in (0, 90, 180, 270):
        t = rotate_pts([(48.8, 15.5), (51.2, 15.5), (51.2, 23.0), (48.8, 23.0)], deg, 50, 50)
        ticks.append(poly(t))
    # 4 diagonal minor ticks
    minor_ticks = []
    for deg in (45, 135, 225, 315):
        t = rotate_pts([(49.2, 16.5), (50.8, 16.5), (50.8, 21.0), (49.2, 21.0)], deg, 50, 50)
        minor_ticks.append(poly(t))

    # Razor-sharp tilted NE/SW primary compass needle (38 deg clockwise from North!)
    # Split vertically into sunlit champagne-gold left facet and rich amber-gold right facet!
    needle_n_l = poly(rotate_pts([(50.0, 17.5), (50.0, 50.0), (42.8, 50.0)], 38, 50, 50))
    needle_n_r = poly(rotate_pts([(50.0, 17.5), (57.2, 50.0), (50.0, 50.0)], 38, 50, 50))
    needle_s_l = poly(rotate_pts([(50.0, 82.5), (42.8, 50.0), (50.0, 50.0)], 38, 50, 50))
    needle_s_r = poly(rotate_pts([(50.0, 82.5), (50.0, 50.0), (57.2, 50.0)], 38, 50, 50))

    # Full unified diamond needle for crisp mono silhouette
    needle_mono = poly(rotate_pts([(50.0, 17.5), (57.2, 50.0), (50.0, 82.5), (42.8, 50.0)], 38, 50, 50))
    hub_outer = circle_path(50, 50, 5.8)
    hub_inner = circle_path(50, 50, 2.7)

    return {
        "id": "S08",
        "world": 2,
        "tag": "HOROLOGY",
        "name_cn": "黑金星盘路由",
        "name_en": "Chrono Compass",
        "brief_cn": "哑光曜黑配香槟金精密罗盘刻度，锐利全域指针",
        "desc_cn": "高级腕表星盘美学融合全球路由罗盘，香槟琥珀金刻度圈与斜指北针凸显精准调度与克制奢华。",
        "accent": "#D97706",
        "swatches": ["#121215", "#F59E0B", "#FDE68A", "#92400E"],
        "bg": grad(["#1D1C22", "#121215", "#09090B"], 0.15, 0.0, 0.85, 1.0),
        "glow": radial(["rgba(251, 191, 36, 0.16)", "rgba(245, 158, 11, 0.0)"], 0.5, 0.15, 0.5, 0.85),
        "rim": "rgba(253, 230, 138, 0.24)",
        "shadow": "rgba(18, 18, 21, 0.34)",
        "light_bg": False,
        "qs_bg": grad(["#D97706", "#92400E"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("bezel", bezel, grad(["#FEF3C7", "#F59E0B", "#B45309"], 0.15, 0.0, 0.85, 1.0)),
            layer("inner_track", inner_track, "#F59E0B", opacity=0.45),
            *[layer(f"tick_{i}", t, "#FDE68A") for i, t in enumerate(ticks)],
            *[layer(f"mtick_{i}", t, "#D97706", opacity=0.7) for i, t in enumerate(minor_ticks)],
            layer("needle_s_l", needle_s_l, "#92400E"),
            layer("needle_s_r", needle_s_r, "#B45309"),
            layer("needle_n_l", needle_n_l, "#FEF3C7"),
            layer("needle_n_r", needle_n_r, grad(["#FDE68A", "#F59E0B"], 0.5, 0.0, 0.5, 1.0)),
            layer("hub_outer", hub_outer, "#FDE68A"),
            layer("hub_inner", hub_inner, "#121215"),
        ],
        "mono_layers": [
            layer("m_bezel", bezel, PURE_WHITE),
            *[layer(f"m_t{i}", t, PURE_WHITE) for i, t in enumerate(ticks)],
            layer("m_needle", needle_mono + " " + circle_path(50, 50, 3.2, cw=False), PURE_WHITE),
        ],
    }


# ---------------------------------------------------------------------------
# WORLD 3 — Modern Cat Quartet (4 Totally Different Cat Aesthetics) : S09 - S12
# ---------------------------------------------------------------------------

def build_s09():
    """S09 · Prism Lynx (钴蓝折光棱镜猫) — Symmetrical low-poly crystal cat head."""
    eye_l = [(28, 49), (43, 53), (40, 58), (27, 54)]
    eye_r = mirror_x(eye_l)
    eye_l_ccw = poly(eye_l, cw=False)
    eye_r_ccw = poly(eye_r, cw=False)

    outline_pts = [(50, 31), (38, 31), (21, 14), (15, 51), (28, 70), (50, 86)]
    mono_full = sym_poly(outline_pts) + " " + eye_l_ccw + " " + eye_r_ccw

    left_upper = poly([(50, 31), (38, 31), (21, 14), (15, 51), (45, 51)]) + " " + eye_l_ccw
    right_upper = poly([(50, 31), (62, 31), (79, 14), (85, 51), (55, 51)]) + " " + eye_r_ccw
    left_lower = poly([(15, 51), (45, 51), (50, 86), (28, 70)]) + " " + eye_l_ccw
    right_lower = poly([(85, 51), (55, 51), (50, 86), (72, 70)]) + " " + eye_r_ccw
    ear_glint_l = poly([(24, 21), (36, 33), (22, 43)])
    ear_glint_r = poly([(76, 21), (78, 43), (64, 33)])
    bridge_l = poly([(50, 31), (44, 53), (50, 86)])
    bridge_r = poly([(50, 31), (56, 53), (50, 86)])
    nose = poly([(50, 62), (55, 67), (50, 72), (45, 67)])

    return {
        "id": "S09",
        "world": 3,
        "tag": "LOW-POLY",
        "name_cn": "钴蓝折光棱镜猫",
        "name_en": "Prism Lynx",
        "brief_cn": "钴蓝晶体对称切面猫，左纯白右冰青锐利斜目",
        "desc_cn": "经典低多边形钻石棱镜猫头，左侧纯白受光面与右侧冰青折光面形成强辨识度立体晶体轮廓。",
        "accent": "#2563EB",
        "swatches": ["#1D4ED8", "#2563EB", "#FFFFFF", "#BAE6FD"],
        "bg": grad(["#3B82F6", "#2563EB", "#1D4ED8"], 0.1, 0.0, 0.9, 1.0),
        "glow": radial(["rgba(56, 189, 248, 0.34)", "rgba(56, 189, 248, 0.0)"], 0.5, 0.0, 0.5, 0.9),
        "rim": "rgba(255, 255, 255, 0.22)",
        "shadow": "rgba(29, 78, 216, 0.28)",
        "light_bg": False,
        "qs_bg": grad(["#3B82F6", "#1D4ED8"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("left_upper", left_upper, grad(["#FFFFFF", "#EFF6FF"], 0.1, 0.0, 0.9, 1.0)),
            layer("right_upper", right_upper, grad(["#E0F2FE", "#BAE6FD"], 0.0, 0.0, 1.0, 1.0)),
            layer("left_lower", left_lower, grad(["#F0F9FF", "#DBEAFE"], 0.0, 0.0, 1.0, 1.0)),
            layer("right_lower", right_lower, grad(["#7DD3FC", "#38BDF8"], 0.1, 0.0, 0.9, 1.0)),
            layer("ear_glint_l", ear_glint_l, "#DBEAFE", opacity=0.65),
            layer("ear_glint_r", ear_glint_r, "#38BDF8", opacity=0.45),
            layer("bridge_l", bridge_l, PURE_WHITE),
            layer("bridge_r", bridge_r, grad(["#BAE6FD", "#38BDF8"], 0.0, 0.0, 0.5, 1.0)),
            layer("nose_facet", nose, "#1D4ED8"),
        ],
        "mono_layers": [
            layer("m_body", mono_full, PURE_WHITE),
        ],
    }


def build_s10():
    """S10 · Cyber Neko (赛博霓虹线条猫) — Synthwave night + glowing magenta wireframe cat + cyan visor."""
    # Ultra-crisp open-tech wireframe contour of cat ears + angular jaw
    head_wire = (
        "M 17 44 L 23 15 L 40 31 L 60 31 L 77 15 L 83 44 "
        "M 21 60 L 32 76 L 50 85 L 68 76 L 79 60"
    )
    # Inner ear neon triangles
    ear_in_l = "M 24 34 L 26.5 23 L 35 32"
    ear_in_r = "M 76 34 L 73.5 23 L 65 32"
    # Futuristic neon cyan cyber-visor bar slicing cleanly across the eyes
    visor_outer = rounded_poly([(15, 47), (85, 47), (80, 58), (56, 58), (50, 54), (44, 58), (20, 58)], radius=2.2)
    # Twin razor-white scanline eyes inside the visor
    scan_l = rounded_rect_path(25, 50.8, 16, 3.2, 1.6)
    scan_r = rounded_rect_path(59, 50.8, 16, 3.2, 1.6)
    # Minimal cyber chevron nose
    nose_v = "M 45.5 67 L 50 71.5 L 54.5 67"

    # For clean 1-bit monochrome, render filled strokes/silhouette
    mono_wire = (
        poly([(14.5, 45), (21.5, 12.5), (41, 29), (59, 29), (78.5, 12.5), (85.5, 45),
              (80, 45), (74.5, 20), (60.5, 34), (39.5, 34), (25.5, 20), (20, 45)])
    )
    mono_jaw = poly([(19, 60), (31, 78), (50, 87.5), (69, 78), (81, 60),
                     (75.5, 60), (66, 73.5), (50, 81.5), (34, 73.5), (24.5, 60)])

    return {
        "id": "S10",
        "world": 3,
        "tag": "CYBERPUNK",
        "name_cn": "赛博霓虹线条猫",
        "name_en": "Cyber Neko",
        "brief_cn": "合成波深夜底，电光洋红极细猫耳线框配青色护目镜",
        "desc_cn": "摒弃实心色块，以赛博电光洋红霓虹线框勾勒锐耳下颌，叠加青色发光未来护目镜极具极客张力。",
        "accent": "#DB2777",
        "swatches": ["#0F0A1E", "#EC4899", "#06B6D4", "#67E8F9"],
        "bg": grad(["#1D1138", "#0F0A1E", "#070412"], 0.15, 0.0, 0.85, 1.0),
        "glow": radial(["rgba(236, 72, 153, 0.24)", "rgba(6, 182, 212, 0.0)"], 0.5, 0.25, 0.5, 0.95),
        "rim": "rgba(236, 72, 153, 0.30)",
        "shadow": "rgba(15, 10, 30, 0.36)",
        "light_bg": False,
        "qs_bg": grad(["#DB2777", "#6B21A8"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            # Soft neon bloom behind wireframe
            layer("head_glow", head_wire, fill="none", stroke="#EC4899", sw=7.2, opacity=0.26),
            layer("head_wire", head_wire, fill="none", stroke="#F472B6", sw=3.2),
            layer("head_core", head_wire, fill="none", stroke="#FCE7F3", sw=1.1, opacity=0.85),
            layer("ear_l", ear_in_l, fill="none", stroke="#EC4899", sw=2.0, opacity=0.75),
            layer("ear_r", ear_in_r, fill="none", stroke="#EC4899", sw=2.0, opacity=0.75),
            layer("visor_glow", visor_outer, "#06B6D4", stroke="#22D3EE", sw=5.5, opacity=0.25),
            layer("visor_fill", visor_outer, grad(["#06B6D4", "#22D3EE", "#0891B2"], 0.0, 0.5, 1.0, 0.5),
                  stroke="#A5F3FC", sw=1.4),
            layer("scan_l", scan_l, PURE_WHITE),
            layer("scan_r", scan_r, PURE_WHITE),
            layer("nose_v", nose_v, fill="none", stroke="#22D3EE", sw=2.6),
        ],
        "mono_layers": [
            layer("m_top", mono_wire, PURE_WHITE),
            layer("m_visor", visor_outer, PURE_WHITE),
            layer("m_jaw", mono_jaw, PURE_WHITE),
        ],
    }


def build_s11():
    """S11 · Friendly Coral Cat (暖橙扁平亲和猫) — Warm sunrise coral-peach + smooth rounded white cat."""
    # Smooth, approachable organic rounded cat silhouette (pure smooth cubic Beziers, zero sharp spikes!)
    cat_sil = (
        "M 50 28 "
        "C 42 28 38 25 31 18 "
        "C 26 13 20 16 20 24 "
        "C 20 33 17 42 17 52 "
        "C 17 72 31 84 50 84 "
        "C 69 84 83 72 83 52 "
        "C 83 42 80 33 80 24 "
        "C 80 16 74 13 69 18 "
        "C 62 25 58 28 50 28 Z"
    )
    # Soft warm inner ear blush teardrops
    ear_blush_l = (
        "M 25.5 23.5 C 25.5 21 28 20.5 30.5 22.5 C 33 24.5 34.5 27.5 33.5 30 "
        "C 31.5 32 26.5 32 25.5 28.5 Z"
    )
    ear_blush_r = (
        "M 74.5 23.5 C 74.5 21 72 20.5 69.5 22.5 C 67 24.5 65.5 27.5 66.5 30 "
        "C 68.5 32 73.5 32 74.5 28.5 Z"
    )
    # Friendly rounded pill eyes (cutout in mono, warm deep coral in color!)
    eye_l = rounded_rect_path(33.0, 47.0, 8.2, 11.4, 4.1, cw=True)
    eye_r = rounded_rect_path(58.8, 47.0, 8.2, 11.4, 4.1, cw=True)
    eye_l_ccw = rounded_rect_path(33.0, 47.0, 8.2, 11.4, 4.1, cw=False)
    eye_r_ccw = rounded_rect_path(58.8, 47.0, 8.2, 11.4, 4.1, cw=False)
    # Playful white catchlight glints inside eyes
    glint_l = circle_path(35.8, 50.4, 1.9)
    glint_r = circle_path(61.6, 50.4, 1.9)
    # Cute rounded coral nose + gentle happy w-smile
    nose = rounded_poly([(46.5, 61.5), (53.5, 61.5), (50.0, 66.2)], radius=1.5)
    smile = "M 43.2 68.5 Q 46.6 72.5 50.0 68.5 Q 53.4 72.5 56.8 68.5"
    # Soft rosy cheek pills
    cheek_l = ellipse_path(27.5, 61.5, 4.6, 2.8)
    cheek_r = ellipse_path(72.5, 61.5, 4.6, 2.8)

    return {
        "id": "S11",
        "world": 3,
        "tag": "FRIENDLY",
        "name_cn": "暖橙扁平亲和猫",
        "name_en": "Friendly Coral Cat",
        "brief_cn": "日出珊瑚暖橙渐变，圆润柔和白猫亲和消费级质感",
        "desc_cn": "温暖日出珊瑚至蜜桃渐变承载饱满圆润的纯白猫形剪影，亲切轻盈，呈现消费级工具的友好温度。",
        "accent": "#EA580C",
        "swatches": ["#F97316", "#FB7185", "#FED7AA", "#FFFFFF"],
        "bg": grad(["#FB923C", "#F97316", "#FB7185"], 0.1, 0.0, 0.9, 1.0),
        "glow": radial(["rgba(255, 237, 213, 0.36)", "rgba(249, 115, 22, 0.0)"], 0.35, 0.0, 0.5, 0.85),
        "rim": "rgba(255, 255, 255, 0.28)",
        "shadow": "rgba(234, 88, 12, 0.26)",
        "light_bg": False,
        "qs_bg": grad(["#F97316", "#FB7185"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("cat_body", cat_sil, PURE_WHITE),
            layer("ear_blush_l", ear_blush_l, "#FDBA74"),
            layer("ear_blush_r", ear_blush_r, "#FDBA74"),
            layer("cheek_l", cheek_l, "#FECDD3", opacity=0.85),
            layer("cheek_r", cheek_r, "#FECDD3", opacity=0.85),
            layer("eye_l", eye_l, "#C2410C"),
            layer("eye_r", eye_r, "#C2410C"),
            layer("glint_l", glint_l, PURE_WHITE),
            layer("glint_r", glint_r, PURE_WHITE),
            layer("nose", nose, "#FB7185"),
            layer("smile", smile, fill="none", stroke="#EA580C", sw=2.3),
        ],
        "mono_layers": [
            layer("m_cat", cat_sil + " " + eye_l_ccw + " " + eye_r_ccw, PURE_WHITE),
        ],
    }


def build_s12():
    """S12 · Zen Ink Cat (东方极简水墨印章猫) — Rice-paper ivory + sumi-ink calligraphic cat stroke + vermilion seal."""
    # Single sweeping variable-width sumi-ink calligraphic brush stroke:
    # Starts tapering at lower-right curve -> sweeps boldly around the left cheek (C-form!) ->
    # rises to a sharp ink-brush left cat ear -> dips fluidly across brow -> rises to right cat ear ->
    # flicks outward with an authentic tapered Eastern calligraphy brush tail!
    ink_stroke = (
        # Outer edge (CW) — graceful tapered brush modulation with crisp Eastern ear peaks
        "M 62 81.5 "
        "C 42 86.5 20.5 76.5 17.5 55 "
        "C 15.2 39 19.5 24 25.8 12.8 "
        "C 27.3 10.2 30.8 10.6 33.0 13.6 "
        "C 38.5 21.5 43.2 26.5 50.0 26.5 "
        "C 56.8 26.5 61.5 21.5 67.0 13.6 "
        "C 69.2 10.6 72.7 10.2 74.2 12.8 "
        "C 78.8 21.8 82.0 34.0 82.8 47.5 "
        "C 83.0 50.2 80.5 51.0 78.6 47.8 "
        # Inner edge returning — tapers to a fine shodo flick on the right!
        "C 76.2 43.5 74.2 36.5 70.4 26.8 "
        "C 65.8 33.2 59.0 37.0 50.0 37.0 "
        "C 41.0 37.0 34.2 33.2 29.6 26.8 "
        "C 26.4 37.5 26.2 47.2 28.4 55.8 "
        "C 31.8 69.8 46.8 76.4 61.8 74.6 "
        "C 65.2 74.2 66.2 80.2 62.0 81.5 Z"
    )
    # Delicate calligraphic crescent sleeping/zen eyes (two effortless ink flicks)
    zen_eye_l = (
        "M 34.5 51.5 Q 40.5 46.5 46.5 51.5 Q 40.5 49.4 34.5 51.5 Z"
    )
    zen_eye_r = (
        "M 53.5 51.5 Q 59.5 46.5 65.5 51.5 Q 59.5 49.4 53.5 51.5 Z"
    )
    # Single vivid vermilion hanko ink-seal dot positioned with Eastern asymmetrical balance
    seal_dot = circle_path(75.5, 67.5, 6.2)

    return {
        "id": "S12",
        "world": 3,
        "tag": "ZEN INK",
        "name_cn": "东方极简水墨印章猫",
        "name_en": "Zen Ink Cat",
        "brief_cn": "宣纸象牙底，一笔写意墨韵猫首兼 C 势配朱砂印点",
        "desc_cn": "温润宣纸底色上一笔粗细流转的墨韵勾勒猫耳与 C 形曲线，右下角一点朱砂印章收束东方留白意境。",
        "accent": "#DC2626",
        "swatches": ["#FAF7F2", "#18181B", "#DC2626"],
        "bg": grad(["#FDFBF7", "#FAF7F2", "#F2ECE1"], 0.0, 0.0, 0.2, 1.0),
        "glow": None,
        "rim": "#E2D9C8",
        "shadow": "rgba(24, 24, 27, 0.14)",
        "light_bg": True,
        "qs_bg": grad(["#27272A", "#18181B"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("ink_stroke", ink_stroke, "#18181B"),
            layer("zen_eye_l", zen_eye_l, "#18181B"),
            layer("zen_eye_r", zen_eye_r, "#18181B"),
            layer("vermilion_seal", seal_dot, grad(["#EF4444", "#DC2626", "#B91C1C"], 0.2, 0.1, 0.8, 0.9)),
        ],
        "mono_layers": [
            layer("m_ink", ink_stroke, PURE_WHITE),
            layer("m_el", zen_eye_l, PURE_WHITE),
            layer("m_er", zen_eye_r, PURE_WHITE),
            layer("m_seal", seal_dot, PURE_WHITE),
        ],
    }


# ---------------------------------------------------------------------------
# WORLD 4 — Material, Glass, Tactile & Dot-Matrix : S13 - S16
# ---------------------------------------------------------------------------

def build_s13():
    """S13 · Liquid Glass (液态琉璃叠层) — Luminous sky-cobalt + translucent frosted glass wing chevrons."""
    def glass_chevron(dx, dy, scale=1.0):
        # Smooth sculpted forward-pointing rounded wing/chevron tile
        base = [
            (22, 20), (49, 20), (74, 50), (49, 80), (22, 80), (46, 50),
        ]
        pts = [(50 + (x - 50) * scale + dx, 50 + (y - 50) * scale + dy) for x, y in base]
        return rounded_poly(pts, radius=5.5)

    # 3 cascading frosted glass tiles from back-left to front-right!
    tile_back = glass_chevron(-13.5, 0.0, 0.88)
    tile_mid = glass_chevron(-1.0, 0.0, 0.94)
    tile_front = glass_chevron(12.5, 0.0, 1.0)
    # Crisp top-left specular glass refraction highlight hugging the front tile bevel!
    spec_rim = "M 39.5 20.5 L 60.0 20.5 L 82.5 47.2"

    # Dedicated slim separated twin chevrons (>>) for razor-sharp 1-bit monochrome tray/QS!
    def slim_chevron(dx):
        pts = [
            (22 + dx, 20), (38 + dx, 20), (62 + dx, 50), (38 + dx, 80), (22 + dx, 80), (46 + dx, 50),
        ]
        return rounded_poly(pts, radius=3.5)

    mono_c1 = slim_chevron(-8.0)
    mono_c2 = slim_chevron(20.0)

    return {
        "id": "S13",
        "world": 4,
        "tag": "LIQUID GLASS",
        "name_cn": "液态琉璃叠层",
        "name_en": "Liquid Glass",
        "brief_cn": "晴空钴蓝底，三层半透明磨砂白翼片带镜面高光边",
        "desc_cn": "呼应现代液态玻璃视觉语言，三片渐变通透的磨砂琉璃折翼层叠跃进，左上镜面高光勾勒通透纵深。",
        "accent": "#0284C7",
        "swatches": ["#38BDF8", "#2563EB", "#E0F2FE", "#FFFFFF"],
        "bg": grad(["#38BDF8", "#2563EB", "#1E40AF"], 0.1, 0.0, 0.9, 1.0),
        "glow": radial(["rgba(224, 242, 254, 0.45)", "rgba(56, 189, 248, 0.0)"], 0.25, 0.15, 0.65, 0.9),
        "rim": "rgba(255, 255, 255, 0.48)",
        "shadow": "rgba(37, 99, 235, 0.30)",
        "light_bg": False,
        "qs_bg": grad(["#38BDF8", "#2563EB"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("tile_back", tile_back,
                  grad(["rgba(255,255,255,0.44)", "rgba(186,230,253,0.18)"], 0.0, 0.0, 1.0, 1.0),
                  stroke="rgba(255,255,255,0.48)", sw=1.1),
            layer("tile_mid", tile_mid,
                  grad(["rgba(255,255,255,0.68)", "rgba(224,242,254,0.34)"], 0.0, 0.0, 1.0, 1.0),
                  stroke="rgba(255,255,255,0.72)", sw=1.3,
                  effects=vshadow("rgba(15, 23, 42, 0.18)", dy=2.2, blur=5.0, dx=-1.5)),
            layer("tile_front", tile_front,
                  grad(["rgba(255,255,255,0.96)", "rgba(224,242,254,0.70)"], 0.0, 0.0, 1.0, 1.0),
                  stroke="#FFFFFF", sw=1.6,
                  effects=vshadow("rgba(15, 23, 42, 0.22)", dy=2.8, blur=6.5, dx=-2.0)),
            layer("spec_rim", spec_rim, fill="none", stroke="#FFFFFF", sw=2.1, opacity=0.92),
        ],
        "mono_layers": [
            layer("m_t1", mono_c1, PURE_WHITE),
            layer("m_t2", mono_c2, PURE_WHITE),
        ],
    }


def build_s14():
    """S14 · Tactile Keycap (机械键帽微拟物) — Titanium-silver sculpted 3D keycap + engraved C + blue LED."""
    # Sculpted 3D keycap skirt (base) + shifted-up concave keycap top face
    skirt_shadow = rounded_rect_path(10.0, 13.0, 80.0, 79.0, 16.0)
    skirt_body = rounded_rect_path(10.0, 10.0, 80.0, 79.0, 16.0)
    # Recessed top sculpted face (shifted slightly up for authentic mechanical keycap perspective)
    cap_bevel = rounded_rect_path(17.5, 13.5, 65.0, 63.0, 11.5)
    cap_dish = rounded_rect_path(19.5, 15.5, 61.0, 59.0, 10.0)
    # Top specular highlight lip
    cap_spec = "M 29 16.2 L 71 16.2"

    # Precision dark engraved geometric C legend on upper-left of keycap (clean Swiss vector!)
    legend_c = ring_arc_poly(43.5, 42.0, 15.5, 8.8, 38, 322, steps=36, round_caps=False)
    # Glowing electric-blue hardware status LED pill on bottom-right of keycap!
    led_glow = rounded_rect_path(54.5, 60.5, 19.0, 7.6, 3.8)
    led_pill = rounded_rect_path(56.5, 62.0, 15.0, 4.6, 2.3)

    # Clean mono silhouette: keycap outline + engraved C + LED pill
    mono_cap = rounded_rect_path(12.0, 12.0, 76.0, 76.0, 14.0, cw=True) + " " + rounded_rect_path(19.0, 19.0, 62.0, 62.0, 9.5, cw=False)

    return {
        "id": "S14",
        "world": 4,
        "tag": "TACTILE",
        "name_cn": "机械键帽微拟物",
        "name_en": "Tactile Keycap",
        "brief_cn": "钛银微拟物立体键帽，深雕 C 字符配电光蓝 LED 灯条",
        "desc_cn": "精雕钛银 3D 机械键帽斜面与凹面微拟物质感，深色精雕 C 字标识与电光蓝状态灯条直击极客手感。",
        "accent": "#2563EB",
        "swatches": ["#E2E8F0", "#CBD5E1", "#0F172A", "#2563EB"],
        "bg": grad(["#E2E8F0", "#CBD5E1", "#94A3B8"], 0.2, 0.0, 0.8, 1.0),
        "glow": None,
        "rim": "#F8FAFC",
        "shadow": "rgba(15, 23, 42, 0.18)",
        "light_bg": True,
        "qs_bg": grad(["#334155", "#0F172A"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("skirt_shadow", skirt_shadow, "#64748B", opacity=0.35),
            layer("skirt_body", skirt_body, grad(["#F1F5F9", "#CBD5E1", "#94A3B8"], 0.5, 0.0, 0.5, 1.0),
                  stroke="#FFFFFF", sw=1.1),
            layer("cap_bevel", cap_bevel, grad(["#FFFFFF", "#E2E8F0"], 0.5, 0.0, 0.5, 1.0),
                  stroke="#CBD5E1", sw=1.0),
            layer("cap_dish", cap_dish, grad(["#F8FAFC", "#FFFFFF", "#F1F5F9"], 0.2, 0.0, 0.8, 1.0)),
            layer("cap_spec", cap_spec, fill="none", stroke="#FFFFFF", sw=1.8),
            layer("legend_c", legend_c, "#0F172A"),
            layer("led_glow", led_glow, "#3B82F6", opacity=0.32),
            layer("led_pill", led_pill, grad(["#3B82F6", "#2563EB"], 0.0, 0.5, 1.0, 0.5)),
        ],
        "mono_layers": [
            layer("m_frame", mono_cap, PURE_WHITE),
            layer("m_c", legend_c, PURE_WHITE),
            layer("m_led", led_pill, PURE_WHITE),
        ],
    }


def build_s15():
    """S15 · Aero Shield (航空金属安全盾) — Royal indigo + split-facet silver shield + cyan lightning cut."""
    # Aerodynamic faceted shield silhouette
    sh_l_pts = [(50, 11), (18, 22), (21, 56), (34, 75), (50, 89)]
    sh_r_pts = [(50, 11), (82, 22), (79, 56), (66, 75), (50, 89)]
    # Full shield for mono + cutout
    sh_full = sym_poly(sh_l_pts)
    # Crisp bright cyan lightning-route bolt slicing vertically through shield center!
    bolt_pts = [(56, 23), (36, 53), (49, 53), (43, 77), (65, 46), (52, 46)]
    bolt_ccw = poly(bolt_pts, cw=False)
    bolt_cw = poly(bolt_pts, cw=True)
    # Tight machined recessed border around bolt for razor separation on metallic facets
    bolt_cut = poly([(58.4, 20.6), (33.5, 54.8), (46.8, 54.8), (40.8, 79.4), (67.2, 44.2), (54.2, 44.2)], cw=True)

    # Inner machined metallic rim line
    inner_l = [(50, 17), (24, 26), (26.5, 54), (37.5, 71), (50, 82.5)]
    inner_r = mirror_x(inner_l)

    return {
        "id": "S15",
        "world": 4,
        "tag": "AEROSPACE",
        "name_cn": "航空金属安全盾",
        "name_en": "Aero Shield",
        "brief_cn": "皇家靛蓝底，双折面航空银盾中置电光青闪电通道",
        "desc_cn": "左右双折面航空钛银盾牌展现加密安全与精密加工质感，居中电光青闪电切口象征全速直达。",
        "accent": "#1D4ED8",
        "swatches": ["#1E1B4B", "#2563EB", "#E2E8F0", "#38BDF8"],
        "bg": grad(["#2563EB", "#1E3A8A", "#1E1B4B"], 0.15, 0.0, 0.85, 1.0),
        "glow": radial(["rgba(56, 189, 248, 0.28)", "rgba(30, 27, 75, 0.0)"], 0.5, 0.0, 0.5, 0.9),
        "rim": "rgba(191, 219, 254, 0.26)",
        "shadow": "rgba(30, 27, 75, 0.34)",
        "light_bg": False,
        "qs_bg": grad(["#2563EB", "#1E1B4B"], 0.0, 0.0, 1.0, 1.0),
        "layers": [
            layer("shield_l", poly(sh_l_pts), grad(["#FFFFFF", "#E2E8F0"], 0.0, 0.0, 1.0, 1.0)),
            layer("shield_r", poly(sh_r_pts), grad(["#CBD5E1", "#94A3B8"], 0.0, 0.0, 1.0, 1.0)),
            layer("inner_l", poly(inner_l), "#FFFFFF", opacity=0.45),
            layer("inner_r", poly(inner_r), "#64748B", opacity=0.22),
            layer("bolt_cut", bolt_cut, "#1E2952"),
            layer("bolt", bolt_cw, grad(["#7DD3FC", "#38BDF8", "#22D3EE"], 0.5, 0.0, 0.5, 1.0)),
        ],
        "mono_layers": [
            layer("m_shield", sh_full + " " + bolt_ccw, PURE_WHITE),
        ],
    }


def build_s16():
    """S16 · Nothing Matrix (黑客点阵矩阵) — Terminal black + 5x5 matrix-green circular dot C + white accent."""
    coords = [18.0, 34.0, 50.0, 66.0, 82.0]
    # Iconic 5x5 geometric C with top corner dots subtly echoing cat ears & pulsing white accent at (0,4)!
    # Layout (row, col):
    # Row 0: (0,0) green ear-corner, (0,1)(0,2)(0,3) green C-top, (0,4) PULSING BRIGHT WHITE DOT!
    # Row 1: (1,0) green spine, (1,4) green right-top lip
    # Row 2: (2,0) green spine
    # Row 3: (3,0) green spine, (3,4) green right-bottom lip
    # Row 4: (4,1)(4,2)(4,3) green C-bottom
    green_main = {
        (0, 1), (0, 2), (0, 3),
        (1, 0), (1, 4),
        (2, 0),
        (3, 0), (3, 4),
        (4, 1), (4, 2), (4, 3),
    }
    ear_left = (0, 0)
    white_accent = (0, 4)

    layers = []
    mono_layers = []

    # 1. Dim terminal matrix sockets for inactive cells
    for r in range(5):
        for c in range(5):
            if (r, c) not in green_main and (r, c) not in (ear_left, white_accent):
                layers.append(layer(
                    f"off_{r}_{c}",
                    circle_path(coords[c], coords[r], 4.6),
                    "#15261C",
                    opacity=0.85,
                ))

    # 2. Subtle left top-corner cat-ear echo dot (0,0)
    cx0, cy0 = coords[ear_left[1]], coords[ear_left[0]]
    layers.append(layer("ear_l_glow", circle_path(cx0, cy0, 7.2), "#22C55E", opacity=0.22))
    layers.append(layer("ear_l_dot", circle_path(cx0, cy0, 4.4), "#16A34A"))

    # 3. Main glowing Matrix-Green geometric C dots
    for (r, c) in sorted(green_main):
        cx, cy = coords[c], coords[r]
        layers.append(layer(f"g_halo_{r}_{c}", circle_path(cx, cy, 8.2), "#22C55E", opacity=0.20))
        layers.append(layer(f"g_dot_{r}_{c}", circle_path(cx, cy, 5.7),
                            grad(["#4ADE80", "#22C55E"], 0.2, 0.1, 0.8, 0.9)))
        mono_layers.append(layer(f"m_{r}_{c}", circle_path(cx, cy, 5.8), PURE_WHITE))

    # 4. Pulsing bright white accent dot at top-right (0,4)
    wx, wy = coords[white_accent[1]], coords[white_accent[0]]
    layers.append(layer("w_halo_out", circle_path(wx, wy, 10.5), "#4ADE80", opacity=0.26))
    layers.append(layer("w_halo_in", circle_path(wx, wy, 7.8), "#FFFFFF", opacity=0.35))
    layers.append(layer("w_dot", circle_path(wx, wy, 5.7), PURE_WHITE))
    mono_layers.append(layer("m_w", circle_path(wx, wy, 5.6), PURE_WHITE))
    mono_layers.append(layer("m_ear", circle_path(cx0, cy0, 4.2), PURE_WHITE))

    return {
        "id": "S16",
        "world": 4,
        "tag": "DOT-MATRIX",
        "name_cn": "黑客点阵矩阵",
        "name_en": "Nothing Matrix",
        "brief_cn": "纯黑终端底 5×5 矩阵绿圆点排布 C 形，白点脉冲闪烁",
        "desc_cn": "致敬 Nothing OS 与纯 C++23 终端美学，5×5 发光矩阵圆点构成极客 C 字标，顶角隐现双耳与白光脉冲点。",
        "accent": "#16A34A",
        "swatches": ["#090D0B", "#22C55E", "#4ADE80", "#FFFFFF"],
        "bg": grad(["#101914", "#090D0B", "#040705"], 0.2, 0.0, 0.8, 1.0),
        "glow": radial(["rgba(34, 197, 94, 0.16)", "rgba(9, 13, 11, 0.0)"], 0.5, 0.45, 0.5, 0.95),
        "rim": "rgba(34, 197, 94, 0.28)",
        "shadow": "rgba(9, 13, 11, 0.36)",
        "light_bg": False,
        "qs_bg": grad(["#15803D", "#052E16"], 0.0, 0.0, 1.0, 1.0),
        "layers": layers,
        "mono_layers": mono_layers,
    }


CONCEPTS = [
    build_s01(), build_s02(), build_s03(), build_s04(),
    build_s05(), build_s06(), build_s07(), build_s08(),
    build_s09(), build_s10(), build_s11(), build_s12(),
    build_s13(), build_s14(), build_s15(), build_s16(),
]

WORLD_META = {
    1: {
        "code": "WORLD 1",
        "board": "LOGO-01_World1_Minimal_Monogram",
        "title_cn": "极简几何与字母标",
        "title_en": "Minimal Geometric & Monogram",
        "subtitle": "零动物元素 · 纯粹几何字母标与拓扑结构（Linear / Swiss / Raycast / Bauhaus 四种极简语言）",
        "badge_bg": "#0F172A",
        "badge_fg": "#FFFFFF",
        "bar_grad": ["#0F172A", "#2563EB", "#EF4444"],
    },
    2: {
        "code": "WORLD 2",
        "board": "LOGO-02_World2_Tunnel_Routing",
        "title_cn": "隧道、光学与精密路由",
        "title_en": "Tunnel, Optical Split & Precision Tech",
        "subtitle": "直击核心代理能力隐喻 · 跃迁隧道、牛顿光谱分流、翡翠脉冲网关、黑金星盘罗盘",
        "badge_bg": "#0F766E",
        "badge_fg": "#FFFFFF",
        "bar_grad": ["#0EA5E9", "#10B981", "#F59E0B"],
    },
    3: {
        "code": "WORLD 3",
        "board": "LOGO-03_World3_Cat_Quartet",
        "title_cn": "现代猫系四重奏",
        "title_en": "Modern Cat Quartet",
        "subtitle": "仅占 4 席且风格彻底分化 · 钴蓝折光棱镜、赛博霓虹线框、暖橙扁平亲和、东方水墨印章",
        "badge_bg": "#BE123C",
        "badge_fg": "#FFFFFF",
        "bar_grad": ["#2563EB", "#EC4899", "#F97316"],
    },
    4: {
        "code": "WORLD 4",
        "board": "LOGO-04_World4_Material_Futurist",
        "title_cn": "材质、玻璃态、拟物与点阵破圈",
        "title_en": "Material, Glass, Tactile & Dot-Matrix",
        "subtitle": "突破扁平套路 · 液态琉璃叠层、钛银机械键帽、航空金属安全盾、Nothing 5×5 黑客点阵",
        "badge_bg": "#4338CA",
        "badge_fg": "#FFFFFF",
        "bar_grad": ["#38BDF8", "#6366F1", "#22C55E"],
    },
}


# ---------------------------------------------------------------------------
# Native FigCraft Node Builders
# ---------------------------------------------------------------------------

def visual_width(s: str, size: float = 12.0, mono: bool = False) -> int:
    w = 0.0
    for ch in str(s):
        if ord(ch) > 0x2E7F:
            w += size * 1.04
        elif mono:
            w += size * 0.62
        elif ch in " ·.,:|!ilI\\/\"'-":
            w += size * 0.38
        elif ch.isupper():
            w += size * 0.68
        else:
            w += size * 0.56
    return round(w)


def rect(name, x, y, w, h, fill=None, fills=None, stroke=None, sw=1.0, r=0,
         smoothing=None, opacity=None, effects=None, children=None, clip=True):
    props = {}
    if fills is not None:
        props["fills"] = fills
    elif fill is not None:
        props["fill"] = fill
    if stroke is not None:
        props["stroke"] = stroke
        props["strokeWeight"] = sw
        props["strokeAlign"] = "inside"
    if r:
        props["cornerRadius"] = r
    if smoothing is not None:
        props["cornerSmoothing"] = smoothing
    if opacity is not None:
        props["opacity"] = opacity
    if effects:
        props["effects"] = effects
    node = {
        "type": "frame" if children is not None else "rectangle",
        "name": name,
        "x": round(x, 2),
        "y": round(y, 2),
        "width": round(w, 2),
        "height": round(h, 2),
        "props": props,
    }
    if children is not None:
        props["clip"] = clip
        node["children"] = children
    return node


def circle(name, x, y, d, fill="none", fills=None, stroke=None, sw=1.0, opacity=None):
    props = {}
    if fills is not None:
        props["fills"] = fills
    else:
        props["fill"] = fill
    if stroke:
        props["stroke"] = stroke
        props["strokeWeight"] = sw
        props["strokeAlign"] = "inside"
    if opacity is not None:
        props["opacity"] = opacity
    return {
        "type": "ellipse",
        "name": name,
        "x": round(x, 2),
        "y": round(y, 2),
        "width": round(d, 2),
        "height": round(d, 2),
        "props": props,
    }


def txt(name, s, x, y, size=12, color="#0F172A", weight=400, family=None,
        w=None, align="left", ls=None):
    if family is None or family == FONT_UI:
        resolved = FONT_CJK if any(ord(ch) > 0x2E7F for ch in str(s)) else FONT_UI
    else:
        resolved = family
    props = {
        "fontFamily": resolved,
        "fontSize": size,
        "fontWeight": weight,
        "fill": color,
        "textAlign": align,
    }
    if ls is not None:
        props["letterSpacing"] = ls
    node = {
        "type": "text",
        "name": name,
        "x": round(x, 2),
        "y": round(y, 2),
        "text": str(s),
        "props": props,
    }
    if w is not None:
        node["width"] = round(w, 2)
        props["textAutoResize"] = "height"
    else:
        props["textAutoResize"] = "widthAndHeight"
    return node


def vec_node(name, path, fill="none", fills=None, stroke=None, sw=1.2,
             opacity=None, cap="round", join="round", effects=None):
    props = {}
    if fills is not None:
        props["fills"] = fills
    else:
        props["fill"] = fill
    if stroke:
        props["stroke"] = stroke
        props["strokeWeight"] = round(sw, 2)
        props["strokeAlign"] = "center"
        props["strokeCap"] = cap
        props["strokeJoin"] = join
    if opacity is not None:
        props["opacity"] = opacity
    if effects:
        props["effects"] = effects
    return {
        "type": "vector",
        "name": name,
        "x": 0,
        "y": 0,
        "path": path,
        "props": props,
    }


def shadow(color, dy=10, blur=24):
    return [{"type": "dropShadow", "color": color, "offset": [0, dy], "radius": blur}]


def pill(name, label, x, y, bg, fg, border=None, size=10.5, px=8, h=22, r=6,
         family=FONT_UI, weight=600):
    tw = visual_width(label, size, mono=(family == FONT_MONO))
    bw = tw + px * 2
    ty = round((h - size * 1.32) / 2.0, 1)
    return rect(name, x, y, bw, h, fill=bg, stroke=border, sw=1, r=r, children=[
        txt("lbl", label, 0, ty, size=size, color=fg, weight=weight, family=family, w=bw, align="center")
    ]), bw


# ---------------------------------------------------------------------------
# Logo Rendering Helpers (Squircle, Android Circle, Dark Surface, 1-Bit Mono)
# ---------------------------------------------------------------------------

def render_logo_vectors(concept, size: float, pad_ratio: float = 0.085,
                        mono_color: str = None):
    pad = size * pad_ratio
    inner = size - 2.0 * pad
    scale = inner / 100.0
    src_layers = concept["mono_layers"] if mono_color else concept["layers"]
    nodes = []
    for lyr in src_layers:
        p = transform_path(lyr["path"], scale, ox=pad, oy=pad)
        if mono_color:
            nodes.append(vec_node(lyr["name"], p, fill=mono_color))
        else:
            f = lyr["fill"]
            stroke = lyr.get("stroke")
            sw = max(0.6, lyr.get("sw", 0.0) * scale) if stroke else 0.0
            op = lyr.get("opacity")
            cap = lyr.get("cap", "round")
            join = lyr.get("join", "round")
            eff = None
            if lyr.get("effects") and size >= 64:
                eff = [
                    {
                        "type": e["type"],
                        "color": e["color"],
                        "offset": [round(e["offset"][0] * scale, 2), round(e["offset"][1] * scale, 2)],
                        "radius": round(e["radius"] * scale, 2),
                    }
                    for e in lyr["effects"]
                ]
            if isinstance(f, dict):
                nodes.append(vec_node(lyr["name"], p, fills=[f], stroke=stroke, sw=sw,
                                      opacity=op, cap=cap, join=join, effects=eff))
            else:
                nodes.append(vec_node(lyr["name"], p, fill=f, stroke=stroke, sw=sw,
                                      opacity=op, cap=cap, join=join, effects=eff))
    return nodes


def app_squircle_icon(name, concept, x, y, size, elevated=True, dark_surface=False):
    r = round(size * 0.225, 2)
    eff = None
    if elevated:
        sc = concept["shadow"]
        eff = shadow(sc, dy=round(size * 0.065), blur=round(size * 0.165))

    rim = concept["rim"]
    if dark_surface and not concept["light_bg"]:
        rim = "rgba(255, 255, 255, 0.24)"

    kids = []
    if concept.get("glow"):
        kids.append(circle(
            "ambient_glow",
            size * 0.08,
            -size * 0.18,
            size * 0.84,
            fills=[concept["glow"]],
        ))
    kids.extend(render_logo_vectors(concept, size, pad_ratio=0.075))
    kids.append(rect(
        "rim", 0, 0, size, size, fill="none", stroke=rim,
        sw=max(0.85, round(size * 0.009, 2)), r=r, smoothing=0.6
    ))
    return rect(
        name, x, y, size, size,
        fills=[concept["bg"]],
        r=r,
        smoothing=0.6,
        effects=eff,
        clip=True,
        children=kids,
    )


def android_circle_icon(name, concept, x, y, size):
    r = round(size / 2.0, 2)
    safe_d = round(size * 0.72, 2)
    safe_off = round((size - safe_d) / 2.0, 2)
    safe_stroke = "rgba(15, 23, 42, 0.10)" if concept["light_bg"] else "rgba(255, 255, 255, 0.14)"

    kids = []
    if concept.get("glow"):
        kids.append(circle(
            "ambient_glow",
            size * 0.08,
            -size * 0.18,
            size * 0.84,
            fills=[concept["glow"]],
        ))
    kids.append(circle("safe_guide", safe_off, safe_off, safe_d, fill="none", stroke=safe_stroke, sw=0.8))
    circle_pad = 0.165 if concept["id"] == "S14" else 0.14
    kids.extend(render_logo_vectors(concept, size, pad_ratio=circle_pad))
    kids.append(rect("rim", 0, 0, size, size, fill="none", stroke=concept["rim"], sw=1.1, r=r))
    return rect(
        name, x, y, size, size,
        fills=[concept["bg"]],
        r=r,
        effects=shadow(concept["shadow"], dy=7, blur=18),
        clip=True,
        children=kids,
    )


def mono_icon_box(name, concept, x, y, size, color):
    return rect(
        name, x, y, size, size,
        fill="none",
        clip=False,
        children=render_logo_vectors(concept, size, pad_ratio=0.06, mono_color=color),
    )


# ---------------------------------------------------------------------------
# ARTBOARD 0: LOGO-00_16_Styles_Gallery (1720 x 2020)
# ---------------------------------------------------------------------------

def build_gallery_board():
    W, H = 1720, 2020
    kids = []

    # Multi-spectrum studio accent bar at top
    kids.append(rect(
        "top_bar", 0, 0, W, 5,
        fills=[grad(["#0F172A", "#2563EB", "#10B981", "#F97316", "#EC4899"], 0.0, 0.5, 1.0, 0.5)]
    ))

    # Header section (y = 22..142)
    b_pill, _ = pill("brand_tag", "CCLASH · 16 DISTINCT LOGO STYLES", 48, 24, "#0F172A", "#FFFFFF",
                     size=10.5, px=10, h=24, r=6, family=FONT_MONO, weight=700)
    kids.append(b_pill)
    kids.append(txt(
        "title",
        "cclash · 16 款全光谱 Logo 风格提案（4 大世界观 × 4 种独立美学）",
        48, 56, size=27, color="#0F172A", weight=700
    ))
    kids.append(txt(
        "subtitle",
        "16 套完全独立的视觉流派、轮廓隐喻与色彩性格 · 全原生 FigCraft 0–100 精确矢量，覆盖 App 圆角 / 深色底 / 1-bit 托盘验证",
        48, 98, size=13, color="#475569", weight=400
    ))

    # Right 4-World Legend Card
    w_legend_w = 520
    w_legend_x = W - 48 - w_legend_w
    wl_kids = [
        txt("wl_hdr", "FOUR CONTRASTING DESIGN WORLDS", 16, 11, size=9.5, color="#64748B", weight=700, family=FONT_MONO),
    ]
    world_pills = [
        ("W1 · 极简字母", "#0F172A", "S01–04"),
        ("W2 · 隧道路由", "#0F766E", "S05–08"),
        ("W3 · 现代猫系", "#BE123C", "S09–12"),
        ("W4 · 材质点阵", "#4338CA", "S13–16"),
    ]
    lx = 16
    for idx_w, (w_lbl, w_col, w_rng) in enumerate(world_pills):
        wl_kids.append(rect(f"wd_{idx_w}", lx, 33, 10, 26, fill=w_col, r=4))
        wl_kids.append(txt(f"wt_{idx_w}", w_lbl, lx + 15, 31, size=10.5, color="#0F172A", weight=700))
        wl_kids.append(txt(f"wr_{idx_w}", w_rng, lx + 15, 46, size=9, color="#64748B", family=FONT_MONO))
        lx += 124
    kids.append(rect(
        "worlds_card", w_legend_x, 38, w_legend_w, 72,
        fill="#FFFFFF", stroke="#E2E8F0", sw=1, r=14,
        effects=shadow("rgba(15, 23, 42, 0.05)", dy=4, blur=12),
        children=wl_kids,
    ))

    kids.append(rect("hdr_div", 48, 136, W - 96, 1, fill="#DCE3EC"))

    # 4 Worlds x 4 Cards Grid
    margin_x = 48
    gap_x = 20
    card_w = (W - 2 * margin_x - 3 * gap_x) / 4.0  # 391.0
    card_h = 410.0
    band_h = 462.0
    y_start = 152.0

    for w_idx in range(1, 5):
        w_meta = WORLD_META[w_idx]
        by = y_start + (w_idx - 1) * band_h

        # World Band Header
        wp, wp_w = pill(
            f"w{w_idx}_code", w_meta["code"], margin_x, by + 4,
            w_meta["badge_bg"], w_meta["badge_fg"],
            size=9.5, px=9, h=22, r=5, family=FONT_MONO, weight=700
        )
        kids.append(wp)
        kids.append(txt(
            f"w{w_idx}_title",
            f"{w_meta['title_cn']}  ·  {w_meta['title_en']}",
            margin_x + wp_w + 12, by + 4, size=14.5, color="#0F172A", weight=700
        ))

        row_concepts = [c for c in CONCEPTS if c["world"] == w_idx]
        cy = by + 35.0
        for col_idx, c in enumerate(row_concepts):
            cx = margin_x + col_idx * (card_w + gap_x)
            ckids = []

            # Top row: ID pill + Style Tag pill
            idp, _ = pill("id_pill", c["id"], 16, 15, w_meta["badge_bg"], "#FFFFFF",
                          size=11, px=9, h=23, r=7, family=FONT_MONO, weight=700)
            ckids.append(idp)
            tag_w = visual_width(c["tag"], 9.5, mono=True) + 14
            tagp, _ = pill("tag_pill", c["tag"], card_w - 16 - tag_w, 16, "#F8FAFC", "#475569",
                           border="#E2E8F0", size=9.5, px=7, h=21, r=6, family=FONT_MONO, weight=600)
            ckids.append(tagp)

            # Large 184x184 Hero App Icon Squircle
            icon_sz = 184
            ckids.append(app_squircle_icon(
                f"{c['id']}_hero", c, (card_w - icon_sz) / 2.0, 48, icon_sz, elevated=True
            ))

            # Title Block
            ckids.append(txt("name_cn", c["name_cn"], 16, 246, size=16.5, color="#0F172A",
                             weight=700, w=card_w - 32, align="center"))
            ckids.append(txt("name_en", c["name_en"], 16, 272, size=12.5, color=c["accent"],
                             weight=600, w=card_w - 32, align="center"))
            ckids.append(txt("brief", c["brief_cn"], 16, 294, size=11, color="#64748B",
                             weight=400, w=card_w - 32, align="center"))

            # Divider
            ckids.append(rect("div", 16, 326, card_w - 32, 1, fill="#F1F5F9"))

            # Bottom Preview Row: 28px Dark-BG + 24px 1-bit Monochrome Tray
            chip_w = (card_w - 32 - 12) / 2.0  # 173.5
            chip_y = 339
            chip_h = 52

            ckids.append(rect(
                "dark_chip", 16, chip_y, chip_w, chip_h,
                fill="#0B1220", stroke="#1E293B", sw=1, r=12,
                children=[
                    app_squircle_icon("dk_ico", c, 12, 12, 28, elevated=False, dark_surface=True),
                    txt("dk_t1", "Dark UI", 50, 11, size=10.5, color="#F8FAFC", weight=600),
                    txt("dk_t2", "28px App", 50, 27, size=9, color="#94A3B8", family=FONT_MONO),
                ],
            ))
            ckids.append(rect(
                "mono_chip", 16 + chip_w + 12, chip_y, chip_w, chip_h,
                fill="#F8FAFC", stroke="#E2E8F0", sw=1, r=12,
                children=[
                    mono_icon_box("mn_ico", c, 14, 14, 24, "#0F172A"),
                    txt("mn_t1", "1-bit Tray", 48, 11, size=10.5, color="#0F172A", weight=600),
                    txt("mn_t2", "24px Mono", 48, 27, size=9, color="#64748B", family=FONT_MONO),
                ],
            ))

            kids.append(rect(
                f"Card_{c['id']}", cx, cy, card_w, card_h,
                fill="#FFFFFF", stroke="#E2E8F0", sw=1, r=20,
                effects=shadow("rgba(15, 23, 42, 0.06)", dy=8, blur=20),
                children=ckids,
            ))

    return rect("LOGO-00_16_Styles_Gallery", 0, 0, W, H, fill="#F3F6FA", clip=True, children=kids), W * 2, H * 2


# ---------------------------------------------------------------------------
# ARTBOARDS 1-4: WORLD DEEP-DIVE BOARDS (1520 x 1040)
# ---------------------------------------------------------------------------

def build_world_board(world_idx: int, board_x: int = 0, board_y: int = 0):
    W, H = 1520, 1040
    meta = WORLD_META[world_idx]
    items = [c for c in CONCEPTS if c["world"] == world_idx]
    id_range = f"{items[0]['id']} – {items[-1]['id']}"

    kids = []
    kids.append(rect("top_bar", 0, 0, W, 5, fills=[grad(meta["bar_grad"], 0, 0.5, 1, 0.5)]))

    # Header
    wp, wp_w = pill("w_pill", f"{meta['code']} · {id_range}", 48, 24, meta["badge_bg"], meta["badge_fg"],
                    size=10.5, px=10, h=24, r=6, family=FONT_MONO, weight=700)
    kids.append(wp)
    kids.append(txt(
        "title",
        f"{meta['title_cn']}  ·  {meta['title_en']}",
        48 + wp_w + 14, 23, size=20, color="#0F172A", weight=700
    ))
    kids.append(txt("subtitle", meta["subtitle"], 48, 60, size=13, color="#475569", weight=400))

    # Context Legend Pills on right
    ctx_labels = ("128px Squircle", "Android Circle", "Light & Dark Lockup", "16px 1-bit Tray / QS")
    rx = W - 48
    for lbl in reversed(ctx_labels):
        tw = visual_width(lbl, 9.5, mono=True) + 14
        rx -= tw
        cp, _ = pill(f"ctx_{lbl}", lbl, rx, 26, "#FFFFFF", "#475569", border="#E2E8F0",
                     size=9.5, px=7, h=23, r=7, family=FONT_MONO, weight=500)
        kids.append(cp)
        rx -= 7

    kids.append(rect("hdr_div", 48, 96, W - 96, 1, fill="#DCE3EC"))

    # 4 Deep-Dive Showcase Rows
    margin_x = 48
    row_w = W - 2 * margin_x  # 1424
    row_h = 212
    row_gap = 14
    y0 = 114

    for idx, c in enumerate(items):
        ry = y0 + idx * (row_h + row_gap)
        rkids = []

        # --- COL 1: Identity, Rationale & Palette Swatches (x=24..268) ---
        idp, id_w = pill("id_badge", c["id"], 24, 22, meta["badge_bg"], "#FFFFFF",
                         size=12, px=10, h=26, r=7, family=FONT_MONO, weight=700)
        rkids.append(idp)
        tp, _ = pill("tag_badge", c["tag"], 24 + id_w + 8, 24, "#F8FAFC", "#475569", border="#E2E8F0",
                     size=9.5, px=7, h=22, r=6, family=FONT_MONO, weight=600)
        rkids.append(tp)
        rkids.append(txt("name_cn", c["name_cn"], 24, 58, size=19, color="#0F172A", weight=700))
        rkids.append(txt("name_en", c["name_en"], 24, 86, size=13, color=c["accent"], weight=600))
        rkids.append(txt("desc", c["desc_cn"], 24, 112, size=11, color="#475569", weight=400, w=234))

        # Mini Palette Swatches at bottom of Col 1
        sx = 24
        for s_i, sw_hex in enumerate(c["swatches"]):
            bd = "#CBD5E1" if sw_hex.upper() in ("#FFFFFF", "#FAFAFA", "#FAF7F2", "#E2E8F0") else None
            rkids.append(rect(f"sw_{s_i}", sx, 174, 16, 16, fill=sw_hex, stroke=bd, sw=1, r=5))
            sx += 22

        rkids.append(rect("v1", 274, 22, 1, row_h - 44, fill="#F1F5F9"))

        # --- COL 2: 128px App Squircle ---
        rkids.append(txt("lbl_sq", "APP SQUIRCLE · 128px", 294, 20, size=9.5, color="#94A3B8",
                         weight=700, family=FONT_MONO, w=144, align="center"))
        rkids.append(app_squircle_icon(f"{c['id']}_sq128", c, 302, 46, 128, elevated=True))

        rkids.append(rect("v2", 456, 22, 1, row_h - 44, fill="#F1F5F9"))

        # --- COL 3: Android Adaptive Circle ---
        rkids.append(txt("lbl_ac", "ANDROID CIRCLE", 476, 20, size=9.5, color="#94A3B8",
                         weight=700, family=FONT_MONO, w=132, align="center"))
        rkids.append(android_circle_icon(f"{c['id']}_and116", c, 484, 52, 116))

        rkids.append(rect("v3", 626, 22, 1, row_h - 44, fill="#F1F5F9"))

        # --- COL 4: Light & Dark Lockups ---
        rkids.append(txt("lbl_lk", "HORIZONTAL LOCKUPS · LIGHT & DARK UI", 648, 16, size=9.5,
                         color="#94A3B8", weight=700, family=FONT_MONO))

        rkids.append(rect("lockup_light", 648, 38, 500, 70, fill="#F8FAFC", stroke="#E2E8F0", sw=1, r=14, children=[
            app_squircle_icon("lk_l_ico", c, 16, 13, 44, elevated=False),
            txt("lk_l_name", "cclash", 74, 16, size=24, color="#0F172A", weight=700, family=FONT_UI, ls=-0.4),
            rect("lk_l_pill", 168, 22, 96, 24, fill="#FFFFFF", stroke="#CBD5E1", sw=1, r=6, children=[
                txt("t", "cckernel 1.0", 0, 5, size=10.5, color=c["accent"], weight=700,
                    family=FONT_MONO, w=96, align="center")
            ]),
            txt("lk_l_meta", "Pure C++23 · Native", 342, 26, size=11, color="#64748B",
                weight=500, family=FONT_MONO, w=142, align="right"),
        ]))

        rkids.append(rect("lockup_dark", 648, 120, 500, 70, fill="#0B1220", stroke="#1E293B", sw=1, r=14, children=[
            app_squircle_icon("lk_d_ico", c, 16, 13, 44, elevated=False, dark_surface=True),
            txt("lk_d_name", "cclash", 74, 16, size=24, color="#F8FAFC", weight=700, family=FONT_UI, ls=-0.4),
            rect("lk_d_pill", 168, 22, 96, 24, fill="#1E293B", stroke="#334155", sw=1, r=6, children=[
                txt("t", "cckernel 1.0", 0, 5, size=10.5, color="#E2E8F0", weight=700,
                    family=FONT_MONO, w=96, align="center")
            ]),
            txt("lk_d_meta", "Pure C++23 · Native", 342, 26, size=11, color="#64748B",
                weight=500, family=FONT_MONO, w=142, align="right"),
        ]))

        rkids.append(rect("v4", 1168, 22, 1, row_h - 44, fill="#F1F5F9"))

        # --- COL 5: 16px Monochrome Tray & Android QS ---
        rkids.append(txt("lbl_tr", "TRAY & QS · 1-BIT MONO", 1188, 16, size=9.5,
                         color="#94A3B8", weight=700, family=FONT_MONO))

        rkids.append(rect("tray_dark", 1188, 38, 212, 42, fill="#111827", stroke="#1F2937", sw=1, r=10, children=[
            mono_icon_box("tr_d16", c, 16, 13, 16, "#FFFFFF"),
            rect("sep", 46, 11, 1, 20, fill="#334155"),
            mono_icon_box("tr_d24", c, 60, 9, 24, "#FFFFFF"),
            txt("tr_dl", "Win Dark\n16 / 24px", 98, 8, size=9.5, color="#94A3B8", family=FONT_MONO, w=102),
        ]))

        rkids.append(rect("tray_light", 1188, 88, 212, 42, fill="#F1F5F9", stroke="#E2E8F0", sw=1, r=10, children=[
            mono_icon_box("tr_l16", c, 16, 13, 16, "#0F172A"),
            rect("sep", 46, 11, 1, 20, fill="#CBD5E1"),
            mono_icon_box("tr_l24", c, 60, 9, 24, "#0F172A"),
            txt("tr_ll", "Win Light\n16 / 24px", 98, 8, size=9.5, color="#475569", family=FONT_MONO, w=102),
        ]))

        rkids.append(rect("qs_tile", 1188, 140, 212, 50, fills=[c["qs_bg"]], r=25, children=[
            mono_icon_box("qs_ico", c, 18, 15, 20, "#FFFFFF"),
            txt("qs_t1", "cclash", 48, 9, size=12, color="#FFFFFF", weight=600),
            txt("qs_t2", "Android QS · Rule", 48, 26, size=9.5, color="#E2E8F0", family=FONT_MONO),
        ]))

        kids.append(rect(
            f"Row_{c['id']}", margin_x, ry, row_w, row_h,
            fill="#FFFFFF", stroke="#E2E8F0", sw=1, r=18,
            effects=shadow("rgba(15, 23, 42, 0.05)", dy=6, blur=16),
            children=rkids,
        ))

    return rect(meta["board"], board_x, board_y, W, H, fill="#F3F6FA", clip=True, children=kids), W * 2, H * 2


# ---------------------------------------------------------------------------
# Automated Quality Gate Audit
# ---------------------------------------------------------------------------

def audit_tree(node, artboard_name, parent_w=None, parent_clip=False, path=""):
    errors = []
    ntype = node.get("type", "")
    nname = node.get("name", "")
    cur = f"{path}/{nname}" if path else nname

    if ntype == "text":
        s = str(node.get("text", ""))
        if EMOJI_RE.search(s):
            errors.append(f"[{artboard_name}] Emoji detected at {cur}: {s!r}")
        if parent_w is not None and not parent_clip:
            tx = node.get("x", 0)
            tw = node.get("width")
            if tw is not None and tx + tw > parent_w + 4:
                errors.append(f"[{artboard_name}] Text box overflow at {cur}: x={tx}+w={tw} > {parent_w}")
    elif ntype in ("frame", "rectangle"):
        nw = node.get("width", 0)
        nx = node.get("x", 0)
        if parent_w is not None and not parent_clip and nx + nw > parent_w + 4:
            errors.append(f"[{artboard_name}] Box overflow at {cur}: x={nx}+w={nw} > {parent_w}")
        if "children" in node:
            is_clipped = bool(node.get("props", {}).get("clip", False))
            for ch in node["children"]:
                errors.extend(audit_tree(ch, artboard_name, parent_w=nw, parent_clip=is_clipped, path=cur))
    return errors


# ---------------------------------------------------------------------------
# CLI Execution, PNG Verification & Manifest Output
# ---------------------------------------------------------------------------

def run_cli(cli_path: str, *args) -> str:
    res = subprocess.run(
        [cli_path, *map(str, args)],
        check=False,
        capture_output=True,
        encoding="utf-8",
        errors="replace",
    )
    if res.returncode != 0:
        raise SystemExit(f"figcraft-cli failed ({res.returncode}):\n{res.stderr}\n{res.stdout}")
    return res.stdout


def verify_png(path: Path, expected_w: int, expected_h: int):
    with path.open("rb") as f:
        header = f.read(24)
    sig = b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR"
    if len(header) != 24 or header[:16] != sig:
        raise ValueError(f"Not a valid PNG: {path}")
    pw, ph = struct.unpack(">II", header[16:24])
    if (pw, ph) != (expected_w, expected_h):
        raise ValueError(f"Unexpected PNG size for {path}: got {pw}x{ph}, want {expected_w}x{expected_h}")


def main():
    cli_path = resolve_figcraft_cli()
    print(f"Using figcraft-cli: {cli_path}")

    gallery_frame, gw, gh = build_gallery_board()
    world_boards = [
        build_world_board(1, 0, 0),
        build_world_board(2, 1600, 0),
        build_world_board(3, 0, 1120),
        build_world_board(4, 1600, 1120),
    ]

    pages = (
        ("01 · 16 款全光谱风格总览", ((gallery_frame, gw, gh),)),
        ("02 · 四大世界观多场景详评", tuple(world_boards)),
    )

    all_errors = []
    for _, items in pages:
        for frame, _, _ in items:
            all_errors.extend(audit_tree(frame, frame["name"]))
    if all_errors:
        print("QUALITY GATE AUDIT FAILED:")
        for e in all_errors[:30]:
            print("  -", e)
        raise SystemExit(f"Aborted due to {len(all_errors)} quality gate violation(s).")
    print("Quality Gate Audit PASSED (0 emojis, 0 bounds overflows).")

    commands = [{"command": "file.rename", "params": {"name": DOCUMENT.stem}}]
    for idx, (page_name, items) in enumerate(pages):
        commands.extend([
            {"command": "page.add" if idx else "page.rename", "params": {"name": page_name}},
            {"command": "page.select", "params": {"index": idx}},
            {"command": "page.setBackground", "params": {"color": "#E2E8F0"}},
        ])
        for frame, _, _ in items:
            commands.append({"command": "node.create", "params": frame})
    commands.append({"command": "page.select", "params": {"index": 0}})

    work = DESIGN_DIR / f".cclash-logo-16styles-{uuid4().hex}"
    work.mkdir(parents=True, exist_ok=True)
    exported_records = []
    try:
        script_path = work / "commands.json"
        script_path.write_text(json.dumps(commands, ensure_ascii=False), encoding="utf-8")
        draft = work / DOCUMENT.name
        out = run_cli(cli_path, "run", script_path, "--out", draft)
        steps = [json.loads(line) for line in out.splitlines() if line.strip()]
        failed = [s for s in steps if not s.get("ok")]
        if failed:
            raise RuntimeError(f"FigCraft steps failed: {failed[:3]}")
        print(f"Created {DOCUMENT.name} ({len(steps)} FigCraft steps ok).")

        EXPORTS.mkdir(parents=True, exist_ok=True)
        PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
        exported = []
        for page_name, items in pages:
            for frame, ew, eh in items:
                png_path = work / f"{frame['name']}.png"
                run_cli(
                    cli_path, "export", draft,
                    "--page", page_name,
                    "--node", frame["name"],
                    "--scale", 2,
                    "--format", "png",
                    "--out", png_path,
                )
                verify_png(png_path, ew, eh)
                exported.append((png_path, frame["name"], ew, eh))

        draft.replace(DOCUMENT)
        expected_names = {p.name for p, _, _, _ in exported}
        for folder in (EXPORTS, PREVIEW_DIR):
            for old_png in folder.glob("*.png"):
                if old_png.name not in expected_names:
                    old_png.unlink()

        for p, name, ew, eh in exported:
            dst = EXPORTS / p.name
            p.replace(dst)
            preview_dst = PREVIEW_DIR / p.name
            shutil.copy2(dst, preview_dst)
            exported_records.append({
                "artboard": name,
                "width_2x": ew,
                "height_2x": eh,
                "export_path": str(dst),
                "preview_path": str(preview_dst),
                "bytes": dst.stat().st_size,
            })
            print(f"Exported: {dst} ({ew}x{eh}, {dst.stat().st_size} bytes)")
    finally:
        rmtree(work, ignore_errors=True)

    RUN_DIR.mkdir(parents=True, exist_ok=True)
    manifest = {
        "document": str(DOCUMENT),
        "generator": str(Path(__file__).resolve()),
        "exports_dir": str(EXPORTS),
        "preview_dir": str(PREVIEW_DIR),
        "grid": "0..100",
        "worlds": {str(k): v for k, v in WORLD_META.items()},
        "artboards": exported_records,
        "concepts": [
            {
                "id": c["id"],
                "world": c["world"],
                "world_title": WORLD_META[c["world"]]["title_cn"],
                "tag": c["tag"],
                "name_cn": c["name_cn"],
                "name_en": c["name_en"],
                "brief_cn": c["brief_cn"],
                "desc_cn": c["desc_cn"],
                "accent": c["accent"],
                "swatches": c["swatches"],
                "bg": c["bg"],
                "layers": c["layers"],
                "mono_layers": c["mono_layers"],
            }
            for c in CONCEPTS
        ],
    }
    MANIFEST_PATH.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Manifest written: {MANIFEST_PATH}")

    print("\n=== figcraft-cli info ===")
    print(run_cli(cli_path, "info", DOCUMENT).strip())


if __name__ == "__main__":
    main()
