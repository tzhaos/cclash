#!/usr/bin/env python3
"""Build cclash Android v2 (20 Single Screens + 5 Panoramas = 25 Artboards)
native editable .figcraft UI specification and export @2x PNGs via figcraft-cli.exe.

Ergonomic & Visual SSOT Rules:
- Top zone = Read-only brand & glanceable telemetry (zero thumb stretching)
- Bottom zone = All primary VPN toggles, mode capsules, filters, sheets, and FABs
- Unified subpage shell (28px status + 48px subpage bar + scroll body + bottom thumb bar + 16px gesture)
- Zero Unicode emojis, zero parenthetical UI explanations, zero forbidden jargon, zero all-green status text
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
DOCUMENT = DESIGN_DIR / "cclash_android_v1.figcraft"
EXPORTS = DESIGN_DIR / "exports-android"

FONT_UI = "Segoe UI Variable"
FONT_CJK = "Microsoft YaHei UI"
FONT_MONO = "Consolas"

PW, PH = 360, 760
SW, SH = 1600, 840

FORBIDDEN_JARGON = (
    "双重接管",
    "已接管",
    "实网预检回滚",
    "敏感粘性锁区",
    "多订阅融合",
)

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
        Path(r"f:\Workspace\.codex-runs\tools\figcraft\figcraft-cli.exe"),
        Path(r"C:\Program Files\ArtCraft\FigCraft\figcraft-cli.exe"),
    ]
    tools_root = Path(r"f:\Workspace\.codex-runs\tools\figcraft")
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
# Color Palettes (Exact cclash FluentLight & FluentDark Tokens)
# ---------------------------------------------------------------------------

LIGHT = {
    "name": "light",
    "sidebar": "#F5F6F8",
    "titlebar": "#F5F6F8",
    "canvas": "#FAFBFD",
    "card": "#FFFFFF",
    "card_b": "#E4E7EC",
    "bezel": "#CBD5E1",
    "div": "#ECEEF2",
    "subtle": "#EEF0F4",
    "nav_active": "#E6E9EF",
    "text": "#181A1F",
    "sec": "#5A606D",
    "muted": "#8C93A0",
    "accent": "#2563EB",
    "accent_soft": "#EFF5FF",
    "accent_b": "#BFDBFE",
    "on_accent": "#FFFFFF",
    "ok": "#16A34A",
    "ok_bg": "#ECFDF3",
    "ok_b": "#BBF7D0",
    "warn": "#D97706",
    "warn_bg": "#FFFBEB",
    "warn_b": "#FDE68A",
    "danger": "#DC2626",
    "danger_bg": "#FEF2F2",
    "danger_b": "#FECACA",
    "upload": "#64748B",
    "switch_off": "#CBD5E1",
    "knob": "#FFFFFF",
    "shadow": "rgba(15, 23, 42, 0.08)",
    "shadow_lg": "rgba(15, 23, 42, 0.18)",
}

DARK = {
    "name": "dark",
    "sidebar": "#111318",
    "titlebar": "#111318",
    "canvas": "#14171E",
    "card": "#1A1E27",
    "card_b": "#282E3B",
    "bezel": "#2D3545",
    "div": "#222733",
    "subtle": "#232834",
    "nav_active": "#252B38",
    "text": "#F1F3F7",
    "sec": "#9AA1B0",
    "muted": "#697080",
    "accent": "#3B82F6",
    "accent_soft": "#192742",
    "accent_b": "#28457A",
    "on_accent": "#FFFFFF",
    "ok": "#4ADE80",
    "ok_bg": "#132A1E",
    "ok_b": "#1F4F35",
    "warn": "#FBBF24",
    "warn_bg": "#2C2312",
    "warn_b": "#5C451A",
    "danger": "#F87171",
    "danger_bg": "#2E171A",
    "danger_b": "#5E282E",
    "upload": "#818CF8",
    "switch_off": "#3A4252",
    "knob": "#F8FAFC",
    "shadow": "rgba(0, 0, 0, 0.36)",
    "shadow_lg": "rgba(0, 0, 0, 0.54)",
}


# ---------------------------------------------------------------------------
# Node Primitives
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


def rect(name, x, y, w, h, fill=None, stroke=None, sw=1, r=0, opacity=None,
         effects=None, children=None, clip=True):
    props = {}
    if fill is not None:
        props["fill"] = fill
    if stroke is not None:
        props["stroke"] = stroke
        props["strokeWeight"] = sw
        props["strokeAlign"] = "inside"
    if r:
        props["cornerRadius"] = r
    if opacity is not None:
        props["opacity"] = opacity
    if effects:
        props["effects"] = effects
    node = {
        "type": "frame" if children is not None else "rectangle",
        "name": name,
        "x": x,
        "y": y,
        "width": w,
        "height": h,
        "props": props,
    }
    if children is not None:
        props["clip"] = clip
        node["children"] = children
    return node


def circle(name, x, y, d, fill="none", stroke=None, sw=1, opacity=None):
    props = {"fill": fill}
    if stroke:
        props["stroke"] = stroke
        props["strokeWeight"] = sw
        props["strokeAlign"] = "inside"
    if opacity is not None:
        props["opacity"] = opacity
    return {"type": "ellipse", "name": name, "x": x, "y": y, "width": d, "height": d, "props": props}


def txt(name, s, x, y, size=12, color="#181A1F", weight=400, family=None, w=None, align="left"):
    if family is None or family == FONT_UI:
        resolved_family = FONT_CJK if any(ord(ch) > 0x2E7F for ch in str(s)) else FONT_UI
    else:
        resolved_family = family
    props = {
        "fontFamily": resolved_family,
        "fontSize": size,
        "fontWeight": weight,
        "fill": color,
        "textAlign": align,
    }
    node = {"type": "text", "name": name, "x": x, "y": y, "text": str(s), "props": props}
    if w is not None:
        node["width"] = w
        props["textAutoResize"] = "height"
    else:
        props["textAutoResize"] = "widthAndHeight"
    return node


def vec(name, x, y, path, fill="none", stroke=None, sw=1.4, opacity=None):
    props = {"fill": fill}
    if stroke:
        props.update(stroke=stroke, strokeWeight=sw, strokeAlign="center",
                     strokeCap="round", strokeJoin="round")
    if opacity is not None:
        props["opacity"] = opacity
    return {"type": "vector", "name": name, "x": x, "y": y, "path": path, "props": props}


def hline(name, x, y, w, color):
    return rect(name, x, y, w, 1, fill=color)


def vline(name, x, y, h, color):
    return rect(name, x, y, 1, h, fill=color)


def shadow(color, dy=12, blur=32):
    return [{"type": "dropShadow", "color": color, "offset": [0, dy], "radius": blur}]


def ic_box(name, x, y, children, size=16):
    return rect(name, x, y, size, size, fill="none", clip=False, children=children)


def _scale_svg_path(path: str, scale: float) -> str:
    return re.sub(
        r"-?\d+(?:\.\d+)?",
        lambda m: f"{float(m.group(0)) * scale:.2f}".rstrip("0").rstrip("."),
        path,
    )


def status_pill(name, label, x, y, bg, fg, border=None, size=10.5, px=7, h=20, r=6, family=FONT_UI, weight=500):
    tw = visual_width(label, size, mono=(family == FONT_MONO))
    bw = tw + px * 2
    ty = round((h - size * 1.32) / 2, 1)
    return rect(name, x, y, bw, h, fill=bg, stroke=border, r=r, children=[
        txt("lbl", label, 0, ty, size=size, color=fg, weight=weight, family=family, w=bw, align="center")
    ]), bw


def flag_badge(name, code, x, y, t, w=18, h=13):
    """Crisp rounded native FigCraft vector mini-flag (18x13 default, scalable)."""
    sx = w / 18.0
    sy = h / 13.0
    r = 2.5 if w >= 17 else 2.0
    border = "rgba(255, 255, 255, 0.18)" if t["name"] == "dark" else "rgba(15, 23, 42, 0.14)"
    c = (code or "").upper()
    kids = []
    bg = "#FFFFFF"

    if c == "JP":
        bg = "#FFFFFF"
        d = round(6.8 * min(sx, sy), 2)
        kids.append(circle("sun", round((w - d) / 2.0, 2), round((h - d) / 2.0, 2), d, fill="#BC002D"))
    elif c == "HK":
        bg = "#DE2910"
        cx, cy = w / 2.0, h / 2.0
        pr = 2.15 * min(sx, sy)
        pd = round(2.35 * min(sx, sy), 2)
        for i in range(5):
            ang = math.radians(-90 + i * 72)
            px = cx + pr * math.cos(ang) - pd / 2.0
            py = cy + pr * math.sin(ang) - pd / 2.0
            kids.append(circle(f"p{i}", round(px, 2), round(py, 2), pd, fill="#FFFFFF"))
        cd = round(1.5 * min(sx, sy), 2)
        kids.append(circle("ctr", round(cx - cd / 2.0, 2), round(cy - cd / 2.0, 2), cd, fill="#DE2910"))
    elif c == "US":
        bg = "#FFFFFF"
        sh = round(h / 13.0, 2)
        for i in range(0, 13, 2):
            kids.append(rect(f"st{i}", 0, round(i * sh, 2), w, round(sh + 0.15, 2), fill="#B22234"))
        cw = round(8.2 * sx, 2)
        ch = round(7.0 * sy, 2)
        kids.append(rect("canton", 0, 0, cw, ch, fill="#3C3B6E"))
        sd = round(0.95 * min(sx, sy), 2)
        for gx in (1.5, 3.6, 5.7):
            for gy in (1.7, 4.3):
                kids.append(circle(f"s_{int(gx*10)}_{int(gy*10)}", round(gx * sx, 2), round(gy * sy, 2), sd, fill="#FFFFFF"))
    elif c == "SG":
        bg = "#FFFFFF"
        kids.append(rect("top", 0, 0, w, round(h / 2.0, 2), fill="#EF3340"))
        cd = round(3.8 * min(sx, sy), 2)
        kids.append(circle("cres_w", round(2.0 * sx, 2), round(1.35 * sy, 2), cd, fill="#FFFFFF"))
        kids.append(circle("cres_r", round(3.05 * sx, 2), round(1.35 * sy, 2), round(cd * 0.94, 2), fill="#EF3340"))
        sd = round(0.85 * min(sx, sy), 2)
        for sx_p, sy_p in ((6.2, 2.0), (7.3, 3.0), (6.2, 4.1)):
            kids.append(circle(f"sg_{int(sx_p*10)}", round(sx_p * sx, 2), round(sy_p * sy, 2), sd, fill="#FFFFFF"))
    elif c == "TW":
        bg = "#FE0000"
        cw = round(9.0 * sx, 2)
        ch = round(6.5 * sy, 2)
        kids.append(rect("canton", 0, 0, cw, ch, fill="#000095"))
        sd = round(3.4 * min(sx, sy), 2)
        kids.append(circle("sun", round((cw - sd) / 2.0, 2), round((ch - sd) / 2.0, 2), sd, fill="#FFFFFF"))
    elif c == "DE":
        bg = "#FFCE00"
        sh = round(h / 3.0, 2)
        kids.append(rect("s0", 0, 0, w, sh, fill="#111111"))
        kids.append(rect("s1", 0, sh, w, round(sh + 0.1, 2), fill="#DD0000"))
    elif c == "KR":
        bg = "#FFFFFF"
        td = round(5.4 * min(sx, sy), 2)
        tx = round((w - td) / 2.0, 2)
        ty = round((h - td) / 2.0, 2)
        kids.append(circle("t_red", tx, ty, td, fill="#CD2E3A"))
        kids.append(rect("t_blue", tx, round(h / 2.0, 2), td, round(td / 2.0, 2), fill="#0047A0", r=round(td / 4.0, 2)))
        kids.append(vec("bars", 0, 0,
                        f"M{2.4*sx:.1f} {3.2*sy:.1f} L{4.6*sx:.1f} {1.8*sy:.1f} "
                        f"M{13.4*sx:.1f} {1.8*sy:.1f} L{15.6*sx:.1f} {3.2*sy:.1f} "
                        f"M{2.4*sx:.1f} {9.8*sy:.1f} L{4.6*sx:.1f} {11.2*sy:.1f} "
                        f"M{13.4*sx:.1f} {11.2*sy:.1f} L{15.6*sx:.1f} {9.8*sy:.1f}",
                        stroke="#111111", sw=1.1))
    elif c in ("GB", "UK"):
        bg = "#012169"
        kids.append(vec("dw", 0, 0, f"M0 0 L{w} {h} M{w} 0 L0 {h}", stroke="#FFFFFF", sw=2.1))
        kids.append(vec("dr", 0, 0, f"M0 0 L{w} {h} M{w} 0 L0 {h}", stroke="#C8102E", sw=0.85))
        kids.append(rect("cw_h", 0, round((h - 3.4 * sy) / 2.0, 2), w, round(3.4 * sy, 2), fill="#FFFFFF"))
        kids.append(rect("cw_v", round((w - 3.4 * sx) / 2.0, 2), 0, round(3.4 * sx, 2), h, fill="#FFFFFF"))
        kids.append(rect("cr_h", 0, round((h - 2.0 * sy) / 2.0, 2), w, round(2.0 * sy, 2), fill="#C8102E"))
        kids.append(rect("cr_v", round((w - 2.0 * sx) / 2.0, 2), 0, round(2.0 * sx, 2), h, fill="#C8102E"))
    else:
        bg = t["subtle"]
        gd = round(8.5 * min(sx, sy), 2)
        gx = round((w - gd) / 2.0, 2)
        gy = round((h - gd) / 2.0, 2)
        kids.append(circle("gl", gx, gy, gd, fill="none", stroke=t["sec"], sw=1.0))
        kids.append(vec("gl_eq", 0, 0, f"M{gx} {h/2:.1f} H{gx+gd:.1f}", stroke=t["sec"], sw=0.85))

    kids.append(rect("border", 0, 0, w, h, fill="none", stroke=border, sw=0.8, r=r))
    return rect(name, x, y, w, h, fill=bg, r=r, clip=True, children=kids)


def flag_filter_pill(name, code, label, x, y, active, t, h=28):
    bg = t["accent_soft"] if active else t["card"]
    fg = t["accent"] if active else t["sec"]
    bd = t["accent"] if active else t["card_b"]
    sw = 1.2 if active else 1.0
    wt = 600 if active else 400
    ty = round((h - 14) / 2.0, 1)
    if not code:
        tw = visual_width(label, 10)
        bw = tw + 14
        return rect(name, x, y, bw, h, fill=bg, stroke=bd, sw=sw, r=h / 2, children=[
            txt("t", label, 0, ty, size=10, color=fg, weight=wt, w=bw, align="center")
        ]), bw
    tw = visual_width(label, 10)
    bw = 23 + tw + 7
    return rect(name, x, y, bw, h, fill=bg, stroke=bd, sw=sw, r=h / 2, children=[
        flag_badge("fl", code, 7, round((h - 9.5) / 2.0, 1), t, w=13, h=9.5),
        txt("t", label, 23, ty, size=10, color=fg, weight=wt),
    ]), bw


def toggle_switch(name, x, y, on, t, active_color=None, w=32, h=18):
    track_col = (active_color or t["accent"]) if on else t["switch_off"]
    d = h - 4
    kx = w - d - 2 if on else 2
    return rect(name, x, y, w, h, fill=track_col, r=h / 2, children=[
        circle("knob", kx, 2, d, fill=t["knob"])
    ])


def checkbox(name, x, y, checked, t, size=18):
    if checked:
        return rect(name, x, y, size, size, fill=t["accent"], r=5, children=[
            vec("ck", 0, 0,
                f"M{size*0.24:.1f} {size*0.52:.1f} L{size*0.44:.1f} {size*0.72:.1f} L{size*0.76:.1f} {size*0.30:.1f}",
                stroke=t["on_accent"], sw=1.7)
        ])
    return rect(name, x, y, size, size, fill="none", stroke=t["card_b"], sw=1.4, r=5)


def compact_seg(name, sx, sy, items, active_idx, t, h=26, size=10.5, accent_active=False):
    pad = 2
    kids = []
    cx = pad
    ty = round((h - pad * 2 - size * 1.32) / 2.0, 1)
    for i, (opt, iw) in enumerate(items):
        is_act = (i == active_idx)
        if is_act and accent_active:
            bg, bd, fg = t["accent_soft"], t["accent_b"], t["accent"]
        elif is_act:
            bg, bd, fg = t["card"], t["card_b"], t["text"]
        else:
            bg, bd, fg = "none", None, t["sec"]
        kids.append(rect(f"s_{i}", cx, pad, iw, h - pad * 2,
                         fill=bg, stroke=bd, r=max(5, (h - pad * 2) // 2 if h >= 36 else 5),
                         children=[
            txt("t", opt, 0, ty, size=size, color=fg,
                weight=700 if (is_act and accent_active) else (600 if is_act else 400),
                w=iw, align="center")
        ]))
        cx += iw
    tw = cx + pad
    return rect(name, sx, sy, tw, h, fill=t["subtle"] if not accent_active else t["card"],
                stroke=t["card_b"], r=h / 2 if h >= 36 else 7, children=kids), tw


def three_state_pill(name, x, y, state, t):
    opts = [("关", "off", 24), ("直连", "direct", 34), ("代理", "proxy", 34)]
    pad = 2
    h = 24
    kids = []
    cx = pad
    for label, key, iw in opts:
        is_act = (key == state)
        if is_act and key == "proxy":
            bg, bd, fg, wt = t["accent"], None, t["on_accent"], 600
        elif is_act and key == "direct":
            bg, bd, fg, wt = t["ok"], None, t["on_accent"], 600
        elif is_act and key == "off":
            bg, bd, fg, wt = t["card"], t["card_b"], t["text"], 600
        else:
            bg, bd, fg, wt = "none", None, t["muted"], 400
        kids.append(rect(f"st_{key}", cx, pad, iw, h - pad * 2, fill=bg, stroke=bd, r=5, children=[
            txt("t", label, 0, 3, size=10.5, color=fg, weight=wt, w=iw, align="center")
        ]))
        cx += iw
    return rect(name, x, y, cx + pad, h, fill=t["subtle"], stroke=t["card_b"], r=7, children=kids)


def input_field(name, x, y, w, h, value, t, mono=False, active=False, placeholder=False, left_icon=None):
    base_col = t["accent"] if active else t["card_b"]
    base_h = 2 if active else 1.5
    tx = 32 if left_icon else 12
    fsize = 11 if mono else 12
    ty = round((h - fsize * 1.35) / 2.0, 1)
    kids = []
    if left_icon:
        kids.append(left_icon)
    kids.append(txt("val", value, tx, ty, size=fsize,
                    color=t["muted"] if placeholder else t["text"],
                    family=FONT_MONO if mono else FONT_UI,
                    w=w - tx - 10, align="left"))
    kids.append(rect("baseline", 0, h - base_h, w, base_h, fill=base_col))
    return rect(name, x, y, w, h, fill=t["canvas"], stroke=t["div"], r=8, children=kids)


# ---------------------------------------------------------------------------
# Crisp Vector Icons (Zero Emojis)
# ---------------------------------------------------------------------------

def ic_brand_cclash(x, y, t, box_size=28):
    s = box_size / 20.0
    r = round(box_size * 0.28, 1)
    body_p = _scale_svg_path(
        "M5.8 15.6 C5.9 11.6 6.6 6.8 7.6 3.4 C7.77 3.07 7.98 3.05 8.25 3.35 "
        "C8.72 3.95 9.10 4.65 9.4 5.45 C10.47 5.05 11.53 5.05 12.6 5.45 "
        "C12.90 4.65 13.28 3.95 13.75 3.35 C14.02 3.05 14.23 3.07 14.4 3.4 "
        "C15.4 6.8 16.1 11.6 16.2 15.6 C16.2 16.27 15.83 16.6 15.1 16.6 "
        "L6.9 16.6 C6.17 16.6 5.8 16.27 5.8 15.6 Z", s
    )
    tail_p = _scale_svg_path(
        "M6.2 15.6 C3.4 15.6 2.6 13.5 3.4 11.9 C3.8 11.1 4.6 10.9 5.0 11.1", s
    )
    mouth_p = _scale_svg_path(
        "M9.5 11.2 C9.95 12.05 10.6 12.0 11.0 10.95 C11.4 12.0 12.05 12.05 12.5 11.2", s
    )
    return rect("ic_brand", x, y, box_size, box_size, fill=t["accent"], r=r, children=[
        vec("cat_body", 0, 0, body_p, fill=t["on_accent"]),
        vec("cat_tail", 0, 0, tail_p, fill="none", stroke=t["on_accent"], sw=round(1.5 * s, 2)),
        circle("eye_l", round(7.6 * s, 2), round(7.6 * s, 2), round(2.0 * s, 2), fill=t["accent"]),
        circle("eye_r", round(12.4 * s, 2), round(7.6 * s, 2), round(2.0 * s, 2), fill=t["accent"]),
        vec("cat_mouth", 0, 0, mouth_p, fill="none", stroke=t["accent"], sw=round(0.85 * s, 2)),
    ])


def ic_brand_glyph(x, y, fg, bg_eye, size=20):
    """Frameless cat silhouette for Android Quick Settings tiles."""
    s = size / 20.0
    body_p = _scale_svg_path(
        "M5.8 15.6 C5.9 11.6 6.6 6.8 7.6 3.4 C7.77 3.07 7.98 3.05 8.25 3.35 "
        "C8.72 3.95 9.10 4.65 9.4 5.45 C10.47 5.05 11.53 5.05 12.6 5.45 "
        "C12.90 4.65 13.28 3.95 13.75 3.35 C14.02 3.05 14.23 3.07 14.4 3.4 "
        "C15.4 6.8 16.1 11.6 16.2 15.6 C16.2 16.27 15.83 16.6 15.1 16.6 "
        "L6.9 16.6 C6.17 16.6 5.8 16.27 5.8 15.6 Z", s
    )
    tail_p = _scale_svg_path(
        "M6.2 15.6 C3.4 15.6 2.6 13.5 3.4 11.9 C3.8 11.1 4.6 10.9 5.0 11.1", s
    )
    return rect("ic_cat_g", x, y, size, size, fill="none", clip=False, children=[
        vec("b", 0, 0, body_p, fill=fg),
        vec("t", 0, 0, tail_p, fill="none", stroke=fg, sw=round(1.5 * s, 2)),
        circle("el", round(7.6 * s, 2), round(7.6 * s, 2), round(2.0 * s, 2), fill=bg_eye),
        circle("er", round(12.4 * s, 2), round(7.6 * s, 2), round(2.0 * s, 2), fill=bg_eye),
    ])


def ic_overview(x, y, c):
    return ic_box("ic_overview", x, y, [
        rect("tl", 2, 2, 5.2, 5.2, fill="none", stroke=c, sw=1.3, r=1.5),
        rect("tr", 8.8, 2, 5.2, 5.2, fill="none", stroke=c, sw=1.3, r=1.5),
        rect("bl", 2, 8.8, 5.2, 5.2, fill="none", stroke=c, sw=1.3, r=1.5),
        rect("br", 8.8, 8.8, 5.2, 5.2, fill="none", stroke=c, sw=1.3, r=1.5),
    ])


def ic_nodes(x, y, c):
    return ic_box("ic_nodes", x, y, [
        circle("ring", 2, 2, 12, stroke=c, sw=1.3),
        vec("lat", 0, 0, "M2.3 8 H13.7", stroke=c, sw=1.15),
        vec("lon", 0, 0, "M8 2.2 C6 4.5 6 11.5 8 13.8 M8 2.2 C10 4.5 10 11.5 8 13.8", stroke=c, sw=1.15),
    ])


def ic_rules(x, y, c):
    return ic_box("ic_rules", x, y, [
        vec("funnel", 0, 0, "M2.5 3.5 H13.5 L9.5 8.2 V12.5 L6.5 13.8 V8.2 Z", stroke=c, sw=1.25)
    ])


def ic_settings(x, y, c):
    return ic_box("ic_settings", x, y, [
        circle("outer", 2.5, 2.5, 11, stroke=c, sw=1.3),
        circle("inner", 6, 6, 4, stroke=c, sw=1.25),
    ])


def ic_bolt(x, y, c):
    return ic_box("ic_bolt", x, y, [
        vec("z", 0, 0, "M9 2 L3.8 8.8 H8 L7 14 L12.2 7.2 H8 Z", stroke=c, sw=1.35)
    ])


def ic_power(x, y, c):
    return ic_box("ic_power", x, y, [
        vec("arc", 0, 0, "M5.2 4.3 A5.2 5.2 0 1 0 10.8 4.3", stroke=c, sw=1.6),
        vec("stem", 0, 0, "M8 2.2 V7.6", stroke=c, sw=1.6),
    ])


def ic_arrow_left(x, y, c):
    return ic_box("ic_arrow_l", x, y, [
        vec("shaft", 0, 0, "M12.5 8 H3.8", stroke=c, sw=1.55),
        vec("head", 0, 0, "M7.6 4.0 L3.6 8 L7.6 12.0", stroke=c, sw=1.55),
    ])


def ic_chevron_right(x, y, c):
    return ic_box("ic_chev_r", x, y, [
        vec("v", 0, 0, "M6.2 4.5 L9.8 8 L6.2 11.5", stroke=c, sw=1.35)
    ])


def ic_chevron_down(x, y, c):
    return ic_box("ic_chev_d", x, y, [
        vec("v", 0, 0, "M4.5 6.2 L8 9.8 L11.5 6.2", stroke=c, sw=1.35)
    ])


def ic_qr(x, y, c, size=16):
    s = size / 16.0
    return ic_box("ic_qr", x, y, [
        rect("q1", 2 * s, 2 * s, 4.5 * s, 4.5 * s, fill="none", stroke=c, sw=1.3, r=1),
        rect("q2", 9.5 * s, 2 * s, 4.5 * s, 4.5 * s, fill="none", stroke=c, sw=1.3, r=1),
        rect("q3", 2 * s, 9.5 * s, 4.5 * s, 4.5 * s, fill="none", stroke=c, sw=1.3, r=1),
        rect("d1", 9.5 * s, 9.5 * s, 2 * s, 2 * s, fill=c, r=0.4),
        rect("d2", 12 * s, 12 * s, 2 * s, 2 * s, fill=c, r=0.4),
        rect("d3", 12 * s, 9.5 * s, 2 * s, 2 * s, fill=c, r=0.4),
    ], size=size)


def ic_link(x, y, c, size=16):
    s = size / 16.0
    p1 = f"M{6.5*s:.2f} {9.5*s:.2f} L{9.5*s:.2f} {6.5*s:.2f}"
    p2 = (f"M{5.5*s:.2f} {11.5*s:.2f} L{4.2*s:.2f} {12.8*s:.2f} "
          f"A{2.6*s:.2f} {2.6*s:.2f} 0 0 1 {3.2*s:.2f} {8.2*s:.2f} "
          f"L{5.0*s:.2f} {6.4*s:.2f} "
          f"A{2.6*s:.2f} {2.6*s:.2f} 0 0 1 {8.8*s:.2f} {6.4*s:.2f}")
    p3 = (f"M{10.5*s:.2f} {4.5*s:.2f} L{11.8*s:.2f} {3.2*s:.2f} "
          f"A{2.6*s:.2f} {2.6*s:.2f} 0 0 1 {12.8*s:.2f} {7.8*s:.2f} "
          f"L{11.0*s:.2f} {9.6*s:.2f} "
          f"A{2.6*s:.2f} {2.6*s:.2f} 0 0 1 {7.2*s:.2f} {9.6*s:.2f}")
    return ic_box("ic_link", x, y, [
        vec("l1", 0, 0, p1, stroke=c, sw=1.35),
        vec("l2", 0, 0, p2, stroke=c, sw=1.35),
        vec("l3", 0, 0, p3, stroke=c, sw=1.35),
    ], size=size)


def ic_file(x, y, c):
    return ic_box("ic_file", x, y, [
        vec("doc", 0, 0, "M4 2.5 H9.5 L12.5 5.5 V13.5 H4 Z", stroke=c, sw=1.3),
        vec("fold", 0, 0, "M9.5 2.5 V5.5 H12.5", stroke=c, sw=1.2),
    ])


def ic_refresh(x, y, c):
    return ic_box("ic_refresh", x, y, [
        vec("arc", 0, 0, "M12.8 8 A4.8 4.8 0 1 1 11.4 4.6", stroke=c, sw=1.4),
        vec("arr", 0, 0, "M11.6 2.4 V5.0 H9.0", stroke=c, sw=1.4),
    ])


def ic_search(x, y, c):
    return ic_box("ic_search", x, y, [
        circle("lens", 2.5, 2.5, 8.6, stroke=c, sw=1.35),
        vec("hdl", 0, 0, "M10.2 10.2 L13.6 13.6", stroke=c, sw=1.45),
    ])


def ic_check(x, y, c):
    return ic_box("ic_check", x, y, [
        vec("ck", 0, 0, "M3.5 8.2 L6.7 11.4 L12.8 4.8", stroke=c, sw=1.6)
    ])


def ic_check_circle(x, y, c, bg):
    return rect("ic_ok_c", x, y, 22, 22, fill=bg, r=11, children=[
        vec("ck", 0, 0, "M6.5 11.2 L9.6 14.3 L15.8 7.8", stroke=c, sw=1.8)
    ])


def ic_warn_tri(x, y, c):
    return ic_box("ic_warn", x, y, [
        vec("tri", 0, 0, "M8 2.4 L14 13.2 H2 Z", stroke=c, sw=1.35),
        vec("bar", 0, 0, "M8 6.4 V9.4", stroke=c, sw=1.45),
        circle("dot", 7.25, 10.8, 1.5, fill=c),
    ])


def ic_edit(x, y, c):
    return ic_box("ic_edit", x, y, [
        vec("pen", 0, 0, "M3.2 12.8 L4.0 9.6 L10.6 3.0 L13.0 5.4 L6.4 12.0 Z", stroke=c, sw=1.25),
    ])


def ic_close(x, y, c):
    return ic_box("ic_close", x, y, [
        vec("x", 0, 0, "M4.5 4.5 L11.5 11.5 M11.5 4.5 L4.5 11.5", stroke=c, sw=1.5)
    ])


def ic_plus(x, y, c):
    return ic_box("ic_plus", x, y, [
        vec("p", 0, 0, "M8 3.5 V12.5 M3.5 8 H12.5", stroke=c, sw=1.6)
    ])


def ic_shield(x, y, c):
    return ic_box("ic_shield", x, y, [
        vec("sh", 0, 0, "M8 2.2 L13 4.2 V8.0 C13 11.0 10.8 13.1 8 14.0 C5.2 13.1 3 11.0 3 8.0 V4.2 Z",
            stroke=c, sw=1.3)
    ])


def ic_upload(x, y, c):
    return ic_box("ic_upload", x, y, [
        vec("arr", 0, 0, "M8 10.5 V3.2 M5.0 6.0 L8 3.0 L11.0 6.0", stroke=c, sw=1.4),
        vec("tray", 0, 0, "M3.2 10.5 V12.8 H12.8 V10.5", stroke=c, sw=1.35),
    ])


def ic_download(x, y, c):
    return ic_box("ic_download", x, y, [
        vec("arr", 0, 0, "M8 3.0 V10.2 M5.0 7.4 L8 10.4 L11.0 7.4", stroke=c, sw=1.4),
        vec("tray", 0, 0, "M3.2 10.5 V12.8 H12.8 V10.5", stroke=c, sw=1.35),
    ])


def ic_export(x, y, c):
    return ic_box("ic_export", x, y, [
        vec("box", 0, 0, "M12.5 9.2 V12.8 H3.5 V3.8 H7.2", stroke=c, sw=1.35),
        vec("arr", 0, 0, "M8.2 7.8 L13.0 3.0 M9.6 3.0 H13.0 V6.4", stroke=c, sw=1.35),
    ])


def ic_restore(x, y, c):
    return ic_box("ic_restore", x, y, [
        vec("arc", 0, 0, "M3.4 8 A4.6 4.6 0 1 0 5.0 4.5", stroke=c, sw=1.35),
        vec("arr", 0, 0, "M3.2 2.8 V5.4 H5.8", stroke=c, sw=1.35),
        vec("hand", 0, 0, "M8 5.6 V8.2 L9.8 9.2", stroke=c, sw=1.25),
    ])


def ic_activity(x, y, c):
    return ic_box("ic_act", x, y, [
        vec("p", 0, 0, "M2.2 8.2 H5.0 L6.8 4.0 L9.2 12.2 L11.0 8.2 H13.8", stroke=c, sw=1.35)
    ])


def ic_stats(x, y, c):
    return ic_box("ic_stats", x, y, [
        vec("bars", 0, 0, "M2.4 13.2 H13.6 M4.6 13.2 V8.4 M8 13.2 V3.2 M11.4 13.2 V5.8", stroke=c, sw=1.35)
    ])


def ic_terminal(x, y, c):
    return ic_box("ic_term", x, y, [
        rect("box", 2, 3, 12, 10, fill="none", stroke=c, sw=1.25, r=2),
        vec("pr", 0, 0, "M4.5 6.4 L6.8 8.0 L4.5 9.6 M8.0 9.6 H11.0", stroke=c, sw=1.25),
    ])


def ic_sliders(x, y, c):
    return ic_box("ic_sliders", x, y, [
        vec("l1", 0, 0, "M2.5 5 H13.5 M2.5 11 H13.5", stroke=c, sw=1.25),
        circle("k1", 5.2, 3.2, 3.6, fill=c),
        circle("k2", 9.0, 9.2, 3.6, fill=c),
    ])


def ic_status_vpn_key(x, y, c):
    return ic_box("ic_vpn_key", x, y, [
        circle("head", 1.5, 4, 5, stroke=c, sw=1.15),
        vec("shaft", 0, 0, "M6.5 6.5 H12.5 M10.5 6.5 V9 M12.2 6.5 V8.5", stroke=c, sw=1.15),
    ], size=14)


def ic_status_wifi(x, y, c):
    return ic_box("ic_wifi", x, y, [
        vec("w1", 0, 0, "M1.5 5.2 Q7 1.2 12.5 5.2", stroke=c, sw=1.15),
        vec("w2", 0, 0, "M3.5 7.8 Q7 5.0 10.5 7.8", stroke=c, sw=1.15),
        circle("dot", 6, 9.8, 2, fill=c),
    ], size=14)


def ic_status_battery(x, y, c):
    return rect("ic_battery", x, y, 22, 11, fill="none", clip=False, children=[
        rect("body", 0, 1, 19, 9, fill="none", stroke=c, sw=1.1, r=2.5),
        rect("fill", 2, 3, 13, 5, fill=c, r=1),
        rect("tip", 20, 3.5, 1.8, 4, fill=c, r=0.8),
    ])


def ic_trash(x, y, c):
    return ic_box("ic_trash", x, y, [
        vec("lid", 0, 0, "M3.2 4.6 H12.8 M6.0 4.6 V3.2 H10.0 V4.6", stroke=c, sw=1.25),
        vec("can", 0, 0, "M4.5 4.6 L5.2 13.0 H10.8 L11.5 4.6", stroke=c, sw=1.25),
        vec("ribs", 0, 0, "M6.8 7.0 V10.8 M9.2 7.0 V10.8", stroke=c, sw=1.15),
    ])


def ic_more_h(x, y, c):
    return ic_box("ic_more_h", x, y, [
        circle("d1", 2.5, 6.8, 2.4, fill=c),
        circle("d2", 6.8, 6.8, 2.4, fill=c),
        circle("d3", 11.1, 6.8, 2.4, fill=c),
    ])


def site_badge(name, site_id, x, y, t, size=24):
    """Crisp native FigCraft vector site brand badge matching palette_and_icons.cpp."""
    dk = (t["name"] == "dark")
    s = size / 24.0
    r = 6.5 if size >= 24 else 5.5
    sid = site_id.lower()

    if sid == "chatgpt":
        bg = "#112D26" if dk else "#ECFDF5"
        fg = "#34D399" if dk else "#059669"
        kids = [
            circle("r1", 5.5 * s, 5.5 * s, 13 * s, fill="none", stroke=fg, sw=1.45),
            vec("k", 0, 0,
                _scale_svg_path("M12 5.8 L16.8 8.8 V15.2 L12 18.2 L7.2 15.2 V8.8 Z", s),
                stroke=fg, sw=1.2),
            circle("c", 9.8 * s, 9.8 * s, 4.4 * s, fill="none", stroke=fg, sw=1.2),
        ]
    elif sid == "claude":
        bg = "#351D14" if dk else "#FFF7ED"
        fg = "#FB923C" if dk else "#C2410C"
        kids = [
            vec("rays", 0, 0,
                _scale_svg_path(
                    "M12 4.8 V19.2 M4.8 12 H19.2 M6.9 6.9 L17.1 17.1 M17.1 6.9 L6.9 17.1", s
                ),
                stroke=fg, sw=1.75),
            circle("ctr", 10.2 * s, 10.2 * s, 3.6 * s, fill=fg),
        ]
    elif sid == "gemini":
        bg = "#1E1B4B" if dk else "#EEF2FF"
        fg = "#A5B4FC" if dk else "#4F46E5"
        kids = [
            vec("star", 0, 0,
                _scale_svg_path(
                    "M12 4.4 Q12.8 11.2 19.6 12 Q12.8 12.8 12 19.6 Q11.2 12.8 4.4 12 Q11.2 11.2 12 4.4 Z", s
                ),
                fill=fg),
        ]
    elif sid == "github":
        bg = "#232938" if dk else "#F1F5F9"
        fg = "#E2E8F0" if dk else "#334155"
        kids = [
            circle("b1", 6.2 * s, 5.6 * s, 3.4 * s, fill="none", stroke=fg, sw=1.45),
            circle("b2", 14.4 * s, 5.6 * s, 3.4 * s, fill="none", stroke=fg, sw=1.45),
            circle("b3", 6.2 * s, 15.0 * s, 3.4 * s, fill="none", stroke=fg, sw=1.45),
            vec("stem", 0, 0, _scale_svg_path("M7.9 9.0 V15.0 M16.1 9.0 C16.1 12.2 7.9 11.8 7.9 15.0", s),
                stroke=fg, sw=1.45),
        ]
    elif sid == "youtube":
        bg = "#35171A" if dk else "#FEF2F2"
        fg = "#F87171" if dk else "#DC2626"
        kids = [
            rect("box", 4.2 * s, 6.4 * s, 15.6 * s, 11.2 * s, fill="none", stroke=fg, sw=1.5, r=3.2 * s),
            vec("tri", 0, 0, _scale_svg_path("M10.2 9.2 L15.2 12.0 L10.2 14.8 Z", s), fill=fg),
        ]
    elif sid == "netflix":
        bg = "#35171A" if dk else "#FEF2F2"
        fg = "#F87171" if dk else "#DC2626"
        kids = [
            vec("n", 0, 0, _scale_svg_path("M7.5 18.2 V5.8 L16.5 18.2 V5.8", s), stroke=fg, sw=2.1),
        ]
    elif sid == "bilibili":
        bg = "#3B1528" if dk else "#FDF2F8"
        fg = "#F472B6" if dk else "#EC4899"
        kids = [
            vec("ant", 0, 0, _scale_svg_path("M8.4 5.8 L10.6 8.2 M15.6 5.8 L13.4 8.2", s), stroke=fg, sw=1.35),
            rect("tv", 5.0 * s, 8.2 * s, 14.0 * s, 9.8 * s, fill="none", stroke=fg, sw=1.45, r=2.6 * s),
            circle("el", 8.6 * s, 12.0 * s, 2.0 * s, fill=fg),
            circle("er", 13.4 * s, 12.0 * s, 2.0 * s, fill=fg),
        ]
    elif sid == "arxiv":
        bg = "#35171A" if dk else "#FEF2F2"
        fg = "#F87171" if dk else "#B91C1C"
        kids = [
            vec("x1", 0, 0, _scale_svg_path("M6.8 6.4 L17.2 17.6", s), stroke=fg, sw=2.0),
            vec("x2", 0, 0, _scale_svg_path("M17.2 6.4 L6.8 17.6", s), stroke=fg, sw=1.45),
            circle("dot", 10.6 * s, 10.6 * s, 2.8 * s, fill=bg, stroke=fg, sw=1.1),
        ]
    else:
        bg = t["subtle"]
        fg = t["sec"]
        kids = [
            circle("gl", 5.5 * s, 5.5 * s, 13 * s, fill="none", stroke=fg, sw=1.35),
            vec("eq", 0, 0, _scale_svg_path("M5.8 12 H18.2", s), stroke=fg, sw=1.1),
        ]
    return rect(name, x, y, size, size, fill=bg, r=r, clip=True, children=kids)


# ---------------------------------------------------------------------------
# Crisp Vector App Icon Tiles (for Per-App Proxy, zero emojis)
# ---------------------------------------------------------------------------

def app_icon_tile(name, kind, x, y, size=34):
    r = 9
    if kind == "wechat":
        return rect(name, x, y, size, size, fill="#07C160", r=r, children=[
            circle("b1", 6, 8, 13, fill="#FFFFFF"),
            circle("b2", 15, 14, 11, fill="#E8FFF2", stroke="#07C160", sw=1.1),
            circle("e1", 9.5, 12.5, 1.8, fill="#07C160"),
            circle("e2", 13.5, 12.5, 1.8, fill="#07C160"),
        ])
    if kind == "alipay":
        return rect(name, x, y, size, size, fill="#1677FF", r=r, children=[
            txt("g", "支", 0, 6.5, size=16, color="#FFFFFF", weight=700, w=size, align="center")
        ])
    if kind == "cmb":
        return rect(name, x, y, size, size, fill="#D92D20", r=r, children=[
            circle("o", 7, 7, 20, fill="none", stroke="#FFFFFF", sw=2.0),
            circle("c", 13, 13, 8, fill="#FFFFFF"),
        ])
    if kind == "amap":
        return rect(name, x, y, size, size, fill="#2563EB", r=r, children=[
            vec("nav", 0, 0, "M17 7 L25 25 L17 20.5 L9 25 Z", fill="#FFFFFF")
        ])
    if kind == "lark":
        return rect(name, x, y, size, size, fill="#00B8A9", r=r, children=[
            vec("w1", 0, 0, "M8 10 L25 14 L15 24 Z", fill="#FFFFFF"),
            vec("w2", 0, 0, "M14 13 L26 9 L21 20 Z", fill="#CCFBF1"),
        ])
    if kind == "bili":
        return rect(name, x, y, size, size, fill="#FB7299", r=r, children=[
            vec("ant", 0, 0, "M12 8 L15 11.5 M22 8 L19 11.5", stroke="#FFFFFF", sw=1.5),
            rect("tv", 7, 11.5, 20, 14, fill="none", stroke="#FFFFFF", sw=1.6, r=3.5),
            circle("el", 12, 16.5, 2.5, fill="#FFFFFF"),
            circle("er", 19.5, 16.5, 2.5, fill="#FFFFFF"),
        ])
    return rect(name, x, y, size, size, fill="#475569", r=r, children=[
        circle("o", 7, 7, 20, fill="none", stroke="#FFFFFF", sw=1.8),
        circle("i", 13, 13, 8, fill="#FFFFFF"),
    ])


# ---------------------------------------------------------------------------
# Unified Shells: Primary 4-Tab Shell + Secondary Subpage Shell
# ---------------------------------------------------------------------------

def _build_status_bar(t, vpn_active=True):
    kids = [
        txt("clock", "09:41", 22, 7.5, size=11, color=t["text"], weight=600, family=FONT_UI),
        circle("camera_dot", 176, 10, 8, fill=t["text"], opacity=0.18 if t["name"] == "light" else 0.35),
        ic_status_wifi(294, 8, t["sec"]),
        ic_status_battery(316, 9, t["sec"]),
    ]
    if vpn_active:
        kids.insert(2, ic_status_vpn_key(274, 8, t["ok"]))
    return rect("Status_Bar_28px", 0, 0, PW, 28, fill=t["titlebar"], children=kids)


def build_phone_screen(name, ox, oy, t, active_tab, header_badge_txt, body_children,
                       with_shadow=False, vpn_active=True, badge_dot_color=None):
    status_bar = _build_status_bar(t, vpn_active=vpn_active)

    dot_col = badge_dot_color if badge_dot_color is not None else t["ok"]
    bw = visual_width(header_badge_txt, 10.2, mono=False) + 28
    top_bar = rect("Top_Telemetry_Bar_48px", 0, 28, PW, 48, fill=t["titlebar"], children=[
        hline("tb_div", 0, 47, PW, t["div"]),
        ic_brand_cclash(16, 11, t, box_size=26),
        txt("brand", "cclash", 50, 13.5, size=15.5, color=t["text"], weight=700),
        txt("ver", "v0.1.2", 101, 18.5, size=11, color=t["muted"], family=FONT_UI, weight=500),
        rect("passive_badge", PW - 16 - bw, 12, bw, 24,
             fill=t["subtle"], stroke=t["card_b"], r=12, children=[
            circle("dot", 9, 8.5, 7, fill=dot_col),
            txt("val", header_badge_txt, 20, 5, size=10.2, color=t["sec"], family=FONT_UI),
        ]),
    ])

    body = rect("Body_Canvas", 0, 76, PW, 608, fill=t["canvas"], children=body_children)

    tabs = [
        ("概览", ic_overview),
        ("节点", ic_nodes),
        ("规则", ic_rules),
        ("设置", ic_settings),
    ]
    nav_kids = [hline("nav_div", 0, 0, PW, t["div"])]
    tab_w = 86
    for i, (lbl, fn) in enumerate(tabs):
        tx = 8 + i * tab_w
        is_act = (lbl == active_tab)
        tkids = []
        if is_act:
            tkids.append(rect("pill", (tab_w - 48) // 2, 6, 48, 24, fill=t["accent_soft"], r=12))
        tkids.append(fn((tab_w - 16) // 2, 10, t["accent"] if is_act else t["muted"]))
        tkids.append(txt("lbl", lbl, 0, 34, size=10.5,
                         color=t["accent"] if is_act else t["sec"],
                         weight=700 if is_act else 400, w=tab_w, align="center"))
        nav_kids.append(rect(f"tab_{lbl}", tx, 0, tab_w, 58, fill="none", children=tkids))

    nav_kids.append(rect("gesture_pill", 126, 64, 108, 4, fill=t["muted"], r=2, opacity=0.45))
    bottom_nav = rect("Bottom_Nav_76px", 0, 684, PW, 76, fill=t["sidebar"], children=nav_kids)

    eff = shadow(t["shadow_lg"], dy=14, blur=36) if with_shadow else None
    return rect(name, ox, oy, PW, PH, fill=t["canvas"], stroke=t["bezel"], sw=1.5, r=32,
                effects=eff, children=[status_bar, top_bar, body, bottom_nav])


def build_subpage_screen(name, ox, oy, t, title, right_badge_txt, body_children,
                         bottom_bar_children, with_shadow=False, bottom_h=68,
                         badge_dot_color=None, vpn_active=True,
                         top_right_extra=None, top_right_extra_w=0,
                         badge_fill=None, badge_stroke=None, badge_fg=None,
                         badge_dot_right=False):
    """Unified Secondary Subpage Shell:
    28px Status + 48px Subpage Top Bar (Back + Title + Passive Badge)
    + Scrollable Body + Fixed Bottom Thumb Action Bar + 16px Gesture Bar.
    """
    status_bar = _build_status_bar(t, vpn_active=vpn_active)

    dot_col = badge_dot_color if badge_dot_color is not None else t["ok"]
    bw = visual_width(right_badge_txt, 10.2, mono=False) + (28 if dot_col else 18)
    bfg = badge_fg if badge_fg is not None else t["sec"]
    badge_kids = []
    if dot_col and badge_dot_right:
        badge_kids.append(txt("val", right_badge_txt, 10, 5, size=10.2, color=bfg,
                              weight=600, family=FONT_UI))
        badge_kids.append(circle("dot", bw - 16, 8.5, 7, fill=dot_col))
    elif dot_col:
        badge_kids.append(circle("dot", 9, 8.5, 7, fill=dot_col))
        badge_kids.append(txt("val", right_badge_txt, 20, 5, size=10.2, color=bfg,
                              weight=600 if badge_fg else 400, family=FONT_UI))
    else:
        badge_kids.append(txt("val", right_badge_txt, 0, 5, size=10.2, color=bfg,
                              family=FONT_UI, w=bw, align="center"))

    badge_x = PW - 16 - bw - (top_right_extra_w + 6 if top_right_extra_w else 0)
    top_kids = [
        hline("tb_div", 0, 47, PW, t["div"]),
        rect("btn_back", 10, 8, 32, 32, fill="none", r=10, children=[
            ic_arrow_left(8, 8, t["text"])
        ]),
        txt("page_title", title, 46, 14, size=15, color=t["text"], weight=700),
        rect("passive_badge", badge_x, 12, bw, 24,
             fill=badge_fill or t["subtle"], stroke=badge_stroke or t["card_b"],
             r=12, children=badge_kids),
    ]
    if top_right_extra:
        top_kids.extend(top_right_extra)
    top_bar = rect("Subpage_Top_Bar_48px", 0, 28, PW, 48, fill=t["titlebar"], children=top_kids)

    dock_h = bottom_h + 16
    body_h = PH - 76 - dock_h
    body = rect("Body_Canvas", 0, 76, PW, body_h, fill=t["canvas"], children=body_children)

    dock_kids = [hline("dock_div", 0, 0, PW, t["div"])]
    dock_kids.extend(bottom_bar_children)
    dock_kids.append(rect("gesture_pill", 126, bottom_h + 4, 108, 4, fill=t["muted"], r=2, opacity=0.45))
    bottom_dock = rect(f"Bottom_Thumb_Dock_{dock_h}px", 0, PH - dock_h, PW, dock_h,
                       fill=t["sidebar"], children=dock_kids)

    eff = shadow(t["shadow_lg"], dy=14, blur=36) if with_shadow else None
    return rect(name, ox, oy, PW, PH, fill=t["canvas"], stroke=t["bezel"], sw=1.5, r=32,
                effects=eff, children=[status_bar, top_bar, body, bottom_dock])


# ---------------------------------------------------------------------------
# ANDR-01: 概览 (Light — Running)
# ---------------------------------------------------------------------------

def phone_01_overview_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    kids = []

    dl_path = "M 16 84 C 46 76, 72 60, 104 64 C 136 69, 162 46, 196 52 C 230 58, 256 42, 286 46 C 298 48, 305 44, 312 42"
    dl_area = dl_path + " L 312 94 L 16 94 Z"
    ul_path = "M 16 90 C 56 89, 98 84, 144 86 C 188 88, 236 80, 278 82 C 296 83, 305 81, 312 80"

    traffic_card = rect("Live_Traffic_Card", 16, 10, 328, 132, fill=t["card"], stroke=t["card_b"], r=16, children=[
        txt("dl", "↓ 6.42 MB/s", 16, 13, size=15, color=t["accent"], weight=700, family=FONT_UI),
        txt("ul", "↑ 418 KB/s", 136, 15.5, size=11.5, color=t["sec"], weight=500, family=FONT_UI),
        hline("ax1", 16, 48, 296, t["div"]),
        hline("ax2", 16, 94, 296, t["div"]),
        vec("dl_fill", 0, 0, dl_area, fill=t["accent"], opacity=0.12),
        vec("ul_line", 0, 0, ul_path, stroke=t["upload"], sw=1.25),
        vec("dl_line", 0, 0, dl_path, stroke=t["accent"], sw=1.85),
        circle("dl_tip", 308.5, 38.5, 7, fill=t["accent"], stroke=t["card"], sw=1.5),
        txt("meta", "累计 1.84 GB · 14 连接", 16, 104, size=11, color=t["muted"], family=FONT_UI),
    ])
    kids.append(traffic_card)

    ok_tag, _ = status_pill("sub_tag", "使用中", 104, 11, t["ok_bg"], t["ok"], t["ok_b"],
                            size=10, px=6, h=18, r=5, weight=600)
    sub_card = rect("Active_Sub_Card", 16, 152, 328, 62, fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("sname", "Nebula Pro", 16, 11, size=13, color=t["text"], weight=600),
        ok_tag,
        txt("quota", "36.2 / 100 GB", 184, 12.5, size=11, color=t["sec"], family=FONT_UI, w=110, align="right"),
        ic_chevron_right(298, 12, t["muted"]),
        rect("qtrack", 16, 42, 296, 6.5, fill=t["subtle"], r=3.25, children=[
            rect("qfill", 0, 0, 107, 6.5, fill=t["accent"], r=3.25)
        ]),
    ])
    kids.append(sub_card)

    kids.append(txt("pg_hdr", "策略组", 18, 226, size=13.5, color=t["text"], weight=700))
    groups = [
        ("节点选择", "JP", "日本东京 01", "32 ms", t["ok"], True, None, False),
        ("自动选择", "HK", "香港 IEPL 02", "21 ms", t["ok"], False, "自动", False),
        ("固定地区", "US", "美国圣何塞 01", "138 ms", t["warn"], False, "托管", False),
        ("AI 服务", "US", "固定地区", "138 ms", t["warn"], False, None, True),
        ("流媒体", "SG", "新加坡 BGP", "56 ms", t["ok"], False, None, False),
        ("GitHub", "JP", "日本大阪 02", "41 ms", t["ok"], False, None, False),
    ]
    cw, ch, gap_x, gap_y = 158, 66, 12, 10
    for idx, (gname, code, nname, ms, mcol, active, tag, inline_flag) in enumerate(groups):
        row, col = idx // 2, idx % 2
        cx = 16 + col * (cw + gap_x)
        cy = 252 + row * (ch + gap_y)
        ckids = [
            txt("gn", gname, 12, 11, size=12.5, color=t["text"], weight=600),
            txt("ms", ms, cw - 52, 12, size=10.5, color=mcol, weight=600, family=FONT_UI, w=42, align="right"),
        ]
        if inline_flag:
            ref_txt = f"{nname} ·"
            ref_w = visual_width(ref_txt, 11.5)
            ckids.append(txt("nn", ref_txt, 12, 38, size=11.5, color=t["sec"]))
            ckids.append(flag_badge("rg", code, 12 + ref_w + 5, 39.5, t, w=18, h=13))
        else:
            ckids.append(flag_badge("rg", code, 12, 39.5, t, w=18, h=13))
            ckids.append(txt("nn", nname, 36, 38, size=11.5, color=t["sec"]))
        if tag:
            gw = visual_width(gname, 12.5)
            is_managed = (tag == "托管")
            ckids.append(rect("gtag", 12 + gw + 4, 11.5, 28, 16,
                              fill=t["accent_soft"] if is_managed else t["subtle"],
                              stroke=t["accent_b"] if is_managed else None, r=4, children=[
                txt("t", tag, 0, 1.5, size=9.5,
                    color=t["accent"] if is_managed else t["sec"],
                    weight=600 if is_managed else 500, w=28, align="center")
            ]))
        kids.append(rect(f"pg_{idx}", cx, cy, cw, ch,
                         fill=t["accent_soft"] if active else t["card"],
                         stroke=t["accent"] if active else t["card_b"],
                         sw=1.35 if active else 1, r=13, children=ckids))

    mode_opts = [("规则", 52), ("全局", 52), ("直连", 52)]
    mkids = []
    mx = 5
    for i, (opt, iw) in enumerate(mode_opts):
        is_act = (i == 0)
        mkids.append(rect(f"m_{i}", mx, 5, iw, 38,
                          fill=t["accent_soft"] if is_act else "none",
                          stroke=t["accent_b"] if is_act else None, r=19, children=[
            txt("t", opt, 0, 10.5, size=11.5, color=t["accent"] if is_act else t["sec"],
                weight=700 if is_act else 500, w=iw, align="center")
        ]))
        mx += iw
    kids.append(rect("Thumb_Mode_Capsule", 16, 546, 166, 48, fill=t["card"], stroke=t["card_b"], r=24,
                     effects=shadow(t["shadow"], dy=6, blur=16), children=mkids))

    kids.append(rect("Thumb_VPN_FAB", 192, 546, 152, 48, fill=t["ok"], r=24,
                     effects=shadow("rgba(22, 163, 74, 0.34)", dy=6, blur=18), children=[
        ic_power(34, 16, "#FFFFFF"),
        txt("lbl", "运行中", 58, 14.5, size=14, color="#FFFFFF", weight=700),
    ]))

    return build_phone_screen(name, ox, oy, t, active_tab="概览",
                              header_badge_txt="103.152.220.48",
                              body_children=kids, with_shadow=with_shadow)


# ---------------------------------------------------------------------------
# ANDR-02: 节点 (Light — List & Speedtest)
# ---------------------------------------------------------------------------

def _build_nodes_body(t):
    kids = []
    nodes = [
        ("HK", "香港 IEPL 01", "Trojan · UDP", "22 ms", t["ok"], False, False),
        ("HK", "香港 IEPL 02", "VLESS · UDP", "24 ms", t["ok"], False, True),
        ("JP", "日本东京 01", "VLESS · UDP", "32 ms", t["ok"], True, False),
        ("JP", "日本大阪 02", "Hysteria2 · UDP", "41 ms", t["ok"], False, False),
        ("SG", "新加坡 BGP 01", "VLESS · UDP", "52 ms", t["ok"], False, False),
        ("TW", "台湾台北 01", "VLESS · UDP", "48 ms", t["ok"], False, False),
        ("US", "美国圣何塞 01", "VLESS · UDP", "138 ms", t["warn"], False, False),
    ]
    ny = 10
    for idx, (code, nname, proto, ms, mcol, sel, testing) in enumerate(nodes):
        nkids = [
            flag_badge("rg", code, 12, 22.5, t, w=18, h=13),
            txt("nn", nname, 40, 11, size=13, color=t["text"], weight=600 if sel else 500),
            txt("pr", proto, 40, 32, size=10.5, color=t["muted"], family=FONT_UI),
        ]
        if testing:
            nkids.append(rect("btn_ping_testing", 328 - 12 - 58, 17, 58, 24,
                              fill=t["accent_soft"], stroke=t["accent_b"], r=7, children=[
                txt("st", "测速中", 0, 5, size=10.5, color=t["accent"], weight=600, w=58, align="center"),
            ]))
        else:
            nkids.append(rect("btn_ping", 328 - 12 - 58, 17, 58, 24, fill=t["subtle"], r=7, children=[
                txt("ms", ms, 0, 5, size=11, color=mcol, weight=600, family=FONT_UI, w=58, align="center")
            ]))
        if sel:
            nkids.append(circle("sel_dot", 328 - 12 - 58 - 12, 25.5, 7, fill=t["accent"]))
        kids.append(rect(f"node_{idx}", 16, ny, 328, 58,
                         fill=t["accent_soft"] if sel else t["card"],
                         stroke=t["accent"] if sel else (t["accent_b"] if testing else t["card_b"]),
                         sw=1.4 if sel else (1.2 if testing else 1), r=12, children=nkids))
        ny += 58 + 8

    sheet_kids = [hline("sdiv", 0, 0, PW, t["div"])]
    regions = [
        (None, "全部 38", True),
        ("HK", "香港 10", False),
        ("JP", "日本 8", False),
        ("SG", "新加坡 6", False),
        ("US", "美国 8", False),
    ]
    rx = 16
    for idx, (fcode, lbl, act) in enumerate(regions):
        rpill, rw = flag_filter_pill(f"rchip_{idx}", fcode, lbl, rx, 12, act, t, h=28)
        sheet_kids.append(rpill)
        rx += rw + 5

    sheet_kids.extend([
        rect("grp_sel", 16, 52, 110, 44, fill=t["card"], stroke=t["accent_b"], r=22, children=[
            txt("t", "节点选择", 16, 13, size=12, color=t["accent"], weight=700),
            ic_chevron_down(82, 14, t["accent"]),
        ]),
        rect("grp_sticky", 133, 52, 114, 44, fill=t["accent_soft"], stroke=t["accent_b"], r=22, children=[
            txt("t", "固定地区", 14, 13.5, size=11.5, color=t["accent"], weight=600),
            rect("mtag", 68, 13.5, 32, 17, fill=t["card"], stroke=t["accent_b"], r=5, children=[
                txt("t", "托管", 0, 2, size=9.5, color=t["accent"], weight=600, w=32, align="center"),
            ]),
        ]),
        rect("fab_test_grp", 360 - 16 - 88, 52, 88, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(37, 99, 235, 0.30)", dy=6, blur=16), children=[
            ic_bolt(15, 14, "#FFFFFF"),
            txt("t", "测速", 37, 13, size=13, color="#FFFFFF", weight=700),
        ]),
    ])
    kids.append(rect("Bottom_Thumb_Sheet", 0, 486, PW, 122, fill=t["sidebar"], children=sheet_kids))
    return kids


def phone_02_nodes_light(name, ox, oy, with_shadow=False):
    return build_phone_screen(name, ox, oy, LIGHT, active_tab="节点",
                              header_badge_txt="36.2 / 100 GB",
                              body_children=_build_nodes_body(LIGHT), with_shadow=with_shadow)


# ---------------------------------------------------------------------------
# ANDR-03: 规则 (Dark — Built-in 28 Rule Packs)
# ---------------------------------------------------------------------------

def phone_03_rules_dark(name, ox, oy, with_shadow=False):
    t = DARK
    kids = []

    packs = [
        ("局域网", "内网 · NAS", "direct", None),
        ("腾讯通讯", "微信 · QQ", "direct", None),
        ("游戏下载", "Steam · Epic 下载", "direct", None),
        ("国际大模型", "Claude · OpenAI", "proxy", "→ 固定地区"),
        ("GitHub", "git · GitLab", "proxy", "→ GitHub"),
        ("海外学术", "Google 学术 · arXiv", "proxy", "→ 学术节点"),
        ("Google 服务", "Google · Gmail", "proxy", "→ 节点选择"),
    ]
    ry = 10
    for idx, (ptitle, psub, state, route_lbl) in enumerate(packs):
        pkids = [
            txt("pt", ptitle, 14, 10, size=13, color=t["text"], weight=600),
            txt("ps", psub, 14, 34, size=11, color=t["muted"]),
            three_state_pill("seg", 328 - 12 - 96, 18, state, t),
        ]
        if route_lbl:
            rx = 14 + visual_width(ptitle, 13) + 8
            rpill, _ = status_pill("rt", route_lbl, rx, 10, t["accent_soft"], t["accent"], t["accent_b"],
                                   size=9.5, px=6, h=18, r=5, weight=600)
            pkids.append(rpill)
        kids.append(rect(f"pack_{idx}", 16, ry, 328, 60, fill=t["card"], stroke=t["card_b"], r=12, children=pkids))
        ry += 60 + 7

    sheet_kids = [hline("sdiv", 0, 0, PW, t["div"])]
    cats = ["全部", "内网", "办公", "游戏", "学术", "AI"]
    cx = 16
    for idx, cat in enumerate(cats):
        cw = 48 if idx < 5 else 42
        act = (idx == 0)
        sheet_kids.append(rect(f"cat_{idx}", cx, 12, cw, 28,
                               fill=t["accent"] if act else t["subtle"],
                               stroke=None if act else t["card_b"], r=14, children=[
            txt("t", cat, 0, 6, size=11, color=t["on_accent"] if act else t["sec"],
                weight=600 if act else 400, w=cw, align="center")
        ]))
        cx += cw + 8

    pipe = rect("Thumb_Rules_Pipeline", 16, 52, 328, 42, fill=t["card"], stroke=t["card_b"], r=14, children=[
        rect("st_0", 5, 5, 92, 32, fill="none", r=10, children=[
            txt("t", "自定义", 16, 8, size=12, color=t["sec"], weight=500),
            circle("d", 70, 12.5, 7, fill=t["ok"]),
        ]),
        ic_chevron_right(98, 13, t["muted"]),
        rect("st_1", 116, 5, 96, 32, fill=t["accent_soft"], stroke=t["accent_b"], r=10, children=[
            txt("t", "内置", 22, 8, size=12, color=t["accent"], weight=700),
            circle("d", 64, 12.5, 7, fill=t["accent"]),
        ]),
        ic_chevron_right(214, 13, t["muted"]),
        rect("st_2", 232, 5, 91, 32, fill="none", r=10, children=[
            txt("t", "订阅", 20, 8, size=12, color=t["sec"], weight=500),
            circle("d", 62, 12.5, 7, fill=t["ok"]),
        ]),
    ])
    sheet_kids.append(pipe)
    kids.append(rect("Bottom_Thumb_Sheet", 0, 490, PW, 118, fill=t["sidebar"], children=sheet_kids))

    return build_phone_screen(name, ox, oy, t, active_tab="规则",
                              header_badge_txt="28 规则包",
                              body_children=kids, with_shadow=with_shadow)


# ---------------------------------------------------------------------------
# ANDR-04: 设置 (Dark — All Dedicated Modules + Tools + Core Preferences)
# ---------------------------------------------------------------------------

def phone_04_settings_dark(name, ox, oy, with_shadow=False):
    t = DARK
    kids = []
    cw = 328
    hdr_block = 18

    # Compact read-only kernel summary header (y=10..32)
    kids.extend([
        txt("k_title", "Mihomo 1.19.36", 18, 10, size=14.5, color=t["text"], weight=700, family=FONT_UI),
        txt("k_sub", "端口 7897", 240, 12, size=11, color=t["muted"], family=FONT_UI, w=102, align="right"),
    ])

    # Section 1: 独立模块 2x2 Quick Module Grid + Traffic Analytics Row (y=38..204)
    kids.append(txt("Sec_Modules", "独立模块", 18, 38, size=13, color=t["text"], weight=700))
    modules = [
        ("订阅管理", "Nebula Pro", t["ok"]),
        ("DNS", "阿里 · Cloudflare", t["ok"]),
        ("同步", "WebDAV 已连", t["ok"]),
        ("分应用", "黑名单 · 6", None),
    ]
    mw, mh = 160, 46
    for idx, (mtitle, msub, mdot) in enumerate(modules):
        row, col = idx // 2, idx % 2
        mx = 16 + col * (mw + 8)
        my = 58 + row * (mh + 6)
        mkids = [
            txt("mt", mtitle, 12, 7, size=12.5, color=t["text"], weight=600),
            ic_chevron_right(mw - 24, 7.5, t["muted"]),
        ]
        if mdot:
            mkids.append(circle("md", 12, 30.5, 6.5, fill=mdot))
            mkids.append(txt("ms", msub, 23, 26, size=10.5, color=t["sec"], w=mw - 32))
        else:
            mkids.append(txt("ms", msub, 12, 26, size=10.5, color=t["sec"], w=mw - 24))
        kids.append(rect(f"mod_{idx}", mx, my, mw, mh, fill=t["card"], stroke=t["card_b"], r=11, children=mkids))

    # Full-width Traffic Analytics row inside 独立模块 (y=162..198)
    kids.append(rect("mod_stats", 16, 162, cw, 36, fill=t["card"], stroke=t["card_b"], r=11, children=[
        ic_stats(12, 10, t["accent"]),
        txt("mt", "流量统计", 34, 9.5, size=12.5, color=t["text"], weight=600),
        txt("ms", "今日 4.62 GB", 182, 10, size=11, color=t["sec"], family=FONT_UI, w=116, align="right"),
        ic_chevron_right(cw - 24, 10, t["muted"]),
    ]))

    # Quick Ops & System Strip (y=204..238): 连接 · 诊断日志 · 系统集成
    tools = [
        ("连接 14", ic_activity),
        ("诊断日志", ic_terminal),
        ("系统集成", ic_sliders),
    ]
    tw = 104
    for idx, (tlbl, tfn) in enumerate(tools):
        tx = 16 + idx * (tw + 8)
        kids.append(rect(f"tool_{idx}", tx, 204, tw, 34, fill=t["card"], stroke=t["card_b"], r=10, children=[
            tfn(12, 9, t["accent"] if idx == 0 else t["sec"]),
            txt("tl", tlbl, 34, 9, size=11.5, color=t["text"], weight=500),
        ]))

    def m_row(rname, y, rh, label, right_nodes, show_div=True):
        rkids = [
            txt("lbl", label, 14, round((rh - 16.5) / 2.0, 1), size=12.5, color=t["text"], weight=400),
            *right_nodes,
        ]
        if show_div:
            rkids.insert(0, hline("div", 14, 0, cw - 28, t["div"]))
        return rect(rname, 0, y, cw, rh, fill="none", children=rkids)

    def m_section(sid, cy, title, rh, rows):
        hdr = txt(f"Sec_{sid}", title, 18, cy, size=13, color=t["text"], weight=700)
        card = rect(f"Card_{sid}", 16, cy + hdr_block, cw, len(rows) * rh,
                    fill=t["card"], stroke=t["card_b"], r=12, children=[
            m_row(rn, i * rh, rh, lb, rn_list, show_div=(i > 0))
            for i, (rn, lb, rn_list) in enumerate(rows)
        ])
        return [hdr, card], hdr_block + len(rows) * rh

    # Section 2: 路由 (y=248..406)
    cy = 248
    sticky_seg, _ = compact_seg("m_sticky", cw - 14 - 156, 5, [("关闭", 44), ("当前订阅", 58), ("跨订阅", 50)], 2, t, h=25, size=10)
    switch_seg, _ = compact_seg("m_switch", cw - 14 - 156, 5, [("故障才切", 76), ("择优自动", 76)], 0, t, h=25, size=10)
    s2, h2 = m_section("Routing", cy, "路由", 35, [
        ("r_canary", "防断网保护", [toggle_switch("sw_canary", cw - 14 - 32, 8.5, True, t)]),
        ("r_sticky", "固定地区", [sticky_seg]),
        ("r_switch", "地区内切换", [switch_seg]),
        ("r_sniff", "域名嗅探", [toggle_switch("sw_sniff", cw - 14 - 32, 8.5, True, t)]),
    ])
    kids.extend(s2)
    cy += h2 + 12

    # Section 3: 外观偏好 (y=418..576 <= 608)
    theme_seg, _ = compact_seg("m_theme", cw - 14 - 156, 5, [("系统", 50), ("浅色", 51), ("深色", 51)], 2, t, h=25)
    s3, _ = m_section("Prefs", cy, "外观偏好", 35, [
        ("r_theme", "深浅外观", [theme_seg]),
        ("r_sub", "定时刷新", [
            txt("val", "每 24 小时", cw - 14 - 32 - 10 - 70, 9.5, size=11.5, color=t["muted"], w=70, align="right"),
            toggle_switch("sw_sub", cw - 14 - 32, 8.5, False, t),
        ]),
        ("r_sync", "定时同步", [
            txt("val", "每 6 小时", cw - 14 - 32 - 10 - 70, 9.5, size=11.5, color=t["sec"], w=70, align="right"),
            toggle_switch("sw_sync", cw - 14 - 32, 8.5, True, t),
        ]),
        ("r_upd", "外观与更新", [
            circle("d_upd", cw - 14 - 16 - 92 - 10, 14, 7, fill=t["accent"]),
            txt("v_upd", "v0.1.2 · 新版本", cw - 14 - 16 - 90, 9.5, size=11, color=t["accent"], weight=600, w=86, align="right"),
            ic_chevron_right(cw - 14 - 14, 9.5, t["muted"]),
        ]),
    ])
    kids.extend(s3)

    return build_phone_screen(name, ox, oy, t, active_tab="设置",
                              header_badge_txt="已同步",
                              body_children=kids, with_shadow=with_shadow)


# ---------------------------------------------------------------------------
# ANDR-05: 首次引导 OOBE (Light — 3-Step Minimalist Wizard)
# ---------------------------------------------------------------------------

def phone_05_oobe_welcome_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    status_bar = _build_status_bar(t, vpn_active=False)

    # Spacious top + step 2 import body + bottom thumb action bar
    body_kids = []

    # Top-right subtle language pill
    body_kids.append(rect("lang_pill", PW - 16 - 94, 14, 94, 28,
                          fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("t", "简体中文", 12, 6, size=11, color=t["sec"], weight=500),
        ic_chevron_down(68, 6, t["muted"]),
    ]))

    # Centered brand cat mark & crisp welcome
    body_kids.extend([
        rect("brand_glow", 154, 62, 52, 52, fill="none",
             effects=shadow("rgba(37, 99, 235, 0.24)", dy=8, blur=20), children=[
            ic_brand_cclash(0, 0, t, box_size=52)
        ]),
        txt("welcome", "欢迎使用 cclash", 0, 128, size=19, color=t["text"], weight=700, w=PW, align="center"),
        txt("sub", "三步完成配置，开箱即用", 0, 157, size=12.5, color=t["sec"], w=PW, align="center"),
    ])

    # Compact 3-Step Progress Bar (1 语言 · 2 导入订阅 · 3 启动准备)
    step_y = 196
    body_kids.extend([
        rect("line_12", 86, step_y + 11, 76, 2, fill=t["accent"], r=1),
        rect("line_23", 198, step_y + 11, 76, 2, fill=t["div"], r=1),
        # Step 1 (done)
        rect("st1_c", 56, step_y, 24, 24, fill=t["ok_bg"], stroke=t["ok_b"], r=12, children=[
            ic_check(4, 4, t["ok"])
        ]),
        txt("st1_l", "1 语言", 32, step_y + 30, size=10.5, color=t["sec"], weight=500, w=72, align="center"),
        # Step 2 (current)
        rect("st2_c", 168, step_y, 24, 24, fill=t["accent"], r=12, children=[
            txt("n", "2", 0, 4.5, size=11, color="#FFFFFF", weight=700, w=24, align="center")
        ]),
        txt("st2_l", "2 导入订阅", 136, step_y + 30, size=10.5, color=t["accent"], weight=700, w=88, align="center"),
        # Step 3 (upcoming)
        rect("st3_c", 280, step_y, 24, 24, fill=t["subtle"], stroke=t["card_b"], r=12, children=[
            txt("n", "3", 0, 4.5, size=11, color=t["muted"], weight=600, w=24, align="center")
        ]),
        txt("st3_l", "3 启动准备", 248, step_y + 30, size=10.5, color=t["muted"], w=88, align="center"),
    ])

    # Step 2 Interactive Large Touch Cards
    body_kids.append(txt("step_hdr", "导入您的第一个订阅", 20, 266, size=13.5, color=t["text"], weight=700))

    # Card 1: Paste URL (highlighted)
    body_kids.append(rect("card_paste", 20, 294, 320, 88,
                          fill=t["accent_soft"], stroke=t["accent"], sw=1.4, r=16, children=[
        rect("ico_bg", 16, 22, 44, 44, fill=t["accent"], r=12, children=[
            ic_link(12, 12, "#FFFFFF", size=20)
        ]),
        txt("t", "粘贴订阅链接", 74, 22, size=14.5, color=t["text"], weight=700),
        txt("s", "支持 Clash / VLESS / Trojan / Hysteria2", 74, 48, size=10.5, color=t["sec"], w=218),
        ic_chevron_right(294, 36, t["accent"]),
    ]))

    # Card 2: Scan QR
    body_kids.append(rect("card_qr", 20, 394, 320, 88,
                          fill=t["card"], stroke=t["card_b"], r=16, children=[
        rect("ico_bg", 16, 22, 44, 44, fill=t["subtle"], r=12, children=[
            ic_qr(12, 12, t["text"], size=20)
        ]),
        txt("t", "扫描二维码", 74, 21, size=14.5, color=t["text"], weight=700),
        txt("s", "支持订阅二维码与单节点分享链接", 74, 46, size=11, color=t["sec"], w=216),
        ic_chevron_right(292, 36, t["muted"]),
    ]))

    # Secondary symmetrical import & WebDAV restore chips
    body_kids.extend([
        rect("chip_file", 20, 500, 154, 34, fill=t["card"], stroke=t["card_b"], r=17, children=[
            ic_file(30, 9, t["sec"]),
            txt("t", "本地文件导入", 52, 9, size=11, color=t["sec"], weight=500),
        ]),
        rect("chip_webdav", 186, 500, 154, 34, fill=t["card"], stroke=t["card_b"], r=17, children=[
            ic_restore(28, 9, t["accent"]),
            txt("t", "WebDAV 恢复", 50, 9, size=11, color=t["text"], weight=500),
        ]),
    ])

    body = rect("OOBE_Canvas", 0, 28, PW, 646, fill=t["canvas"], children=body_kids)

    # Bottom Thumb Action Bar (y=674..760)
    footer = rect("OOBE_Thumb_Footer", 0, 674, PW, 86, fill=t["canvas"], children=[
        hline("fdiv", 0, 0, PW, t["div"]),
        rect("btn_skip", 20, 14, 112, 46, fill=t["card"], stroke=t["card_b"], r=23, children=[
            txt("t", "跳过引导", 0, 14, size=13, color=t["sec"], weight=600, w=112, align="center")
        ]),
        rect("btn_next", 144, 14, 196, 46, fill=t["accent"], r=23,
             effects=shadow("rgba(37, 99, 235, 0.30)", dy=6, blur=16), children=[
            txt("t", "下一步", 0, 14, size=14, color="#FFFFFF", weight=700, w=196, align="center")
        ]),
        rect("gesture_pill", 126, 74, 108, 4, fill=t["muted"], r=2, opacity=0.45),
    ])

    eff = shadow(t["shadow_lg"], dy=14, blur=36) if with_shadow else None
    return rect(name, ox, oy, PW, PH, fill=t["canvas"], stroke=t["bezel"], sw=1.5, r=32,
                effects=eff, children=[status_bar, body, footer])


# ---------------------------------------------------------------------------
# ANDR-06: 概览 · 订阅异常救援与待机态 (Dark)
# ---------------------------------------------------------------------------

def phone_06_overview_alert_idle_dark(name, ox, oy, with_shadow=False):
    t = DARK
    kids = []

    # Amber Rescue Banner (y=10, h=92)
    kids.append(rect("Rescue_Banner", 16, 10, 328, 92,
                     fill=t["warn_bg"], stroke=t["warn_b"], sw=1.25, r=14, children=[
        ic_warn_tri(14, 13, t["warn"]),
        txt("ttl", "主订阅余量不足 · 剩余 1.2 GB", 36, 12, size=12.5, color=t["warn"], weight=700),
        txt("desc", "Nebula Pro 即将耗尽，可一键切至备用订阅", 36, 33, size=11, color=t["sec"], w=278),
        rect("btn_failover", 36, 56, 86, 26, fill=t["warn"], r=13, children=[
            txt("t", "切至备用", 0, 5.5, size=11, color="#111318", weight=700, w=86, align="center")
        ]),
        rect("btn_refresh", 130, 56, 62, 26, fill=t["card"], stroke=t["warn_b"], r=13, children=[
            txt("t", "刷新", 0, 5.5, size=11, color=t["text"], weight=600, w=62, align="center")
        ]),
    ]))

    # Calm Flat Idle Traffic Card (y=112, h=116)
    idle_line = "M 16 74 L 312 74"
    idle_area = "M 16 74 L 312 74 L 312 80 L 16 80 Z"
    idle_tag, _ = status_pill("idle_tag", "待机", 268, 13, t["subtle"], t["sec"], t["card_b"],
                              size=10, px=8, h=20, r=6, weight=600)
    kids.append(rect("Idle_Traffic_Card", 16, 112, 328, 116, fill=t["card"], stroke=t["card_b"], r=16, children=[
        txt("dl", "↓ 0 KB/s", 16, 13, size=15, color=t["sec"], weight=700, family=FONT_UI),
        txt("ul", "↑ 0 KB/s", 112, 15.5, size=11.5, color=t["muted"], family=FONT_UI),
        idle_tag,
        hline("ax1", 16, 46, 296, t["div"]),
        hline("ax2", 16, 80, 296, t["div"]),
        vec("fl", 0, 0, idle_area, fill=t["muted"], opacity=0.10),
        vec("ln", 0, 0, idle_line, stroke=t["muted"], sw=1.5),
        circle("tip", 308.5, 70.5, 7, fill=t["muted"], stroke=t["card"], sw=1.5),
        txt("meta", "上次累计 1.84 GB · 0 连接", 16, 90, size=11, color=t["muted"], family=FONT_UI),
    ]))

    # Warning Quota Subscription Card (y=238, h=62)
    warn_tag, _ = status_pill("sub_tag", "余量告急", 104, 11, t["warn_bg"], t["warn"], t["warn_b"],
                              size=10, px=6, h=18, r=5, weight=600)
    kids.append(rect("Active_Sub_Card", 16, 238, 328, 62, fill=t["card"], stroke=t["warn_b"], r=14, children=[
        txt("sname", "Nebula Pro", 16, 11, size=13, color=t["text"], weight=600),
        warn_tag,
        txt("quota", "98.8 / 100 GB", 184, 12.5, size=11, color=t["warn"], weight=600, family=FONT_UI, w=110, align="right"),
        ic_chevron_right(298, 12, t["muted"]),
        rect("qtrack", 16, 42, 296, 6.5, fill=t["subtle"], r=3.25, children=[
            rect("qfill", 0, 0, 292, 6.5, fill=t["warn"], r=3.25)
        ]),
    ]))

    # 2x2 Ready Policy Groups (y=312..474)
    kids.append(txt("pg_hdr", "策略组", 18, 312, size=13.5, color=t["text"], weight=700))
    kids.append(txt("pg_sub", "启动后生效", 252, 314, size=11, color=t["muted"], w=90, align="right"))
    groups = [
        ("节点选择", "JP", "日本东京 01", "-- ms"),
        ("自动选择", "HK", "香港 IEPL 02", "-- ms"),
        ("固定地区", "US", "美国圣何塞 01", "-- ms"),
        ("备用线路", "SG", "新加坡 BGP", "就绪"),
    ]
    cw, ch, gap_x, gap_y = 158, 66, 12, 10
    for idx, (gname, code, nname, ms) in enumerate(groups):
        row, col = idx // 2, idx % 2
        cx = 16 + col * (cw + gap_x)
        cy = 338 + row * (ch + gap_y)
        kids.append(rect(f"pg_{idx}", cx, cy, cw, ch, fill=t["card"], stroke=t["card_b"], r=13, children=[
            txt("gn", gname, 12, 11, size=12.5, color=t["text"], weight=600),
            txt("ms", ms, cw - 52, 12, size=10.5, color=t["muted"], family=FONT_UI, w=42, align="right"),
            flag_badge("rg", code, 12, 39.5, t, w=18, h=13),
            txt("nn", nname, 36, 38, size=11.5, color=t["sec"]),
        ]))

    # Bottom Thumb Action Bar: Mode Capsule + Gray Idle VPN Switch FAB
    mode_opts = [("规则", 52), ("全局", 52), ("直连", 52)]
    mkids = []
    mx = 5
    for i, (opt, iw) in enumerate(mode_opts):
        is_act = (i == 0)
        mkids.append(rect(f"m_{i}", mx, 5, iw, 38,
                          fill=t["accent_soft"] if is_act else "none",
                          stroke=t["accent_b"] if is_act else None, r=19, children=[
            txt("t", opt, 0, 10.5, size=11.5, color=t["accent"] if is_act else t["sec"],
                weight=700 if is_act else 500, w=iw, align="center")
        ]))
        mx += iw
    kids.append(rect("Thumb_Mode_Capsule", 16, 546, 166, 48, fill=t["card"], stroke=t["card_b"], r=24,
                     effects=shadow(t["shadow"], dy=6, blur=16), children=mkids))

    kids.append(rect("Thumb_VPN_Idle_FAB", 192, 546, 152, 48,
                     fill=t["subtle"], stroke=t["card_b"], sw=1.4, r=24,
                     effects=shadow(t["shadow"], dy=6, blur=16), children=[
        ic_power(42, 16, t["text"]),
        txt("lbl", "待机", 66, 14.5, size=14, color=t["text"], weight=700),
    ]))

    return build_phone_screen(name, ox, oy, t, active_tab="概览",
                              header_badge_txt="待机",
                              body_children=kids, with_shadow=with_shadow,
                              vpn_active=False, badge_dot_color=t["muted"])


# ---------------------------------------------------------------------------
# ANDR-07: 订阅管理二级页 (Light)
# ---------------------------------------------------------------------------

def _build_profiles_body(t):
    kids = []

    # Card 1: Nebula Pro (主力)
    p1_tag, _ = status_pill("tag1", "主力", 104, 13, t["ok_bg"], t["ok"], t["ok_b"],
                            size=10, px=7, h=19, r=5, weight=600)
    kids.append(rect("Sub_Nebula", 16, 12, 328, 124,
                     fill=t["accent_soft"], stroke=t["accent"], sw=1.35, r=14, children=[
        txt("nm", "Nebula Pro", 16, 12, size=14, color=t["text"], weight=700),
        p1_tag,
        txt("cnt", "48 节点", 242, 14, size=11, color=t["accent"], weight=600, w=70, align="right"),
        txt("q", "36.2 / 100 GB", 16, 43, size=12, color=t["text"], weight=600, family=FONT_UI),
        txt("exp", "剩余 18 天", 220, 44, size=11.5, color=t["sec"], w=92, align="right"),
        rect("trk", 16, 67, 296, 7, fill=t["card"], r=3.5, children=[
            rect("fil", 0, 0, 107, 7, fill=t["accent"], r=3.5)
        ]),
        txt("meta", "更新于 2 小时前 · 自动识别", 16, 90, size=11, color=t["sec"]),
        rect("act", 254, 86, 58, 24, fill=t["card"], stroke=t["accent_b"], r=12, children=[
            txt("t", "刷新", 0, 4.5, size=11, color=t["accent"], weight=600, w=58, align="center")
        ]),
    ]))

    # Card 2: CloudRelay (备用)
    p2_tag, _ = status_pill("tag2", "备用", 104, 13, t["accent_soft"], t["accent"], t["accent_b"],
                            size=10, px=7, h=19, r=5, weight=600)
    kids.append(rect("Sub_CloudRelay", 16, 148, 328, 124, fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("nm", "CloudRelay", 16, 12, size=14, color=t["text"], weight=700),
        p2_tag,
        txt("cnt", "32 节点", 242, 14, size=11, color=t["sec"], w=70, align="right"),
        txt("q", "12.0 / 200 GB", 16, 43, size=12, color=t["text"], weight=600, family=FONT_UI),
        txt("exp", "剩余 42 天", 220, 44, size=11.5, color=t["sec"], w=92, align="right"),
        rect("trk", 16, 67, 296, 7, fill=t["subtle"], r=3.5, children=[
            rect("fil", 0, 0, 22, 7, fill=t["accent"], r=3.5)
        ]),
        txt("meta", "更新于 昨天 18:20 · Clash", 16, 90, size=11, color=t["muted"]),
        rect("act", 240, 86, 72, 24, fill=t["subtle"], stroke=t["card_b"], r=12, children=[
            txt("t", "设为主力", 0, 4.5, size=10.5, color=t["text"], weight=500, w=72, align="center")
        ]),
    ]))

    # Card 3: Campus Lab (停用)
    p3_tag, _ = status_pill("tag3", "停用", 106, 13, t["subtle"], t["muted"], t["card_b"],
                            size=10, px=7, h=19, r=5, weight=600)
    kids.append(rect("Sub_Campus", 16, 284, 328, 96, fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("nm", "Campus Lab", 16, 12, size=14, color=t["sec"], weight=600),
        p3_tag,
        txt("cnt", "6 节点", 242, 14, size=11, color=t["muted"], w=70, align="right"),
        txt("desc", "仅校内节点 · 本地静态配置", 16, 43, size=11.5, color=t["muted"]),
        txt("meta", "未计流量", 16, 68, size=11, color=t["muted"]),
        rect("act", 254, 62, 58, 24, fill=t["subtle"], stroke=t["card_b"], r=12, children=[
            txt("t", "启用", 0, 4.5, size=10.5, color=t["sec"], weight=500, w=58, align="center")
        ]),
    ]))

    # Conservative Automation Policy Card (y=394, h=84)
    kids.append(rect("Sub_Policy", 16, 394, 328, 84, fill=t["card"], stroke=t["card_b"], r=12, children=[
        txt("l1", "定时刷新", 14, 13, size=12.5, color=t["text"]),
        txt("v1", "每 24 小时", 200, 14, size=11, color=t["muted"], w=70, align="right"),
        toggle_switch("sw1", 282, 12, False, t),
        hline("d1", 14, 42, 300, t["div"]),
        txt("l2", "用尽自动切备用", 14, 55, size=12.5, color=t["text"]),
        toggle_switch("sw2", 282, 54, False, t),
    ]))
    return kids


def phone_07_profiles_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    bar = [
        rect("btn_qr", 14, 12, 64, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
            ic_qr(8, 14, t["text"]),
            txt("t", "扫码", 28, 14, size=11.5, color=t["text"], weight=600),
        ]),
        rect("btn_url", 84, 12, 64, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
            ic_link(8, 14, t["text"]),
            txt("t", "链接", 28, 14, size=11.5, color=t["text"], weight=600),
        ]),
        rect("btn_file", 154, 12, 64, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
            ic_file(8, 14, t["text"]),
            txt("t", "文件", 28, 14, size=11.5, color=t["text"], weight=600),
        ]),
        rect("fab_refresh", 226, 12, 120, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(37, 99, 235, 0.30)", dy=6, blur=16), children=[
            ic_refresh(18, 14, "#FFFFFF"),
            txt("t", "全部刷新", 40, 13.5, size=12.5, color="#FFFFFF", weight=700),
        ]),
    ]
    return build_subpage_screen(name, ox, oy, t, title="订阅管理",
                                right_badge_txt="3 个订阅",
                                body_children=_build_profiles_body(t),
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=68)


# ---------------------------------------------------------------------------
# ANDR-08: 导入订阅半屏 BottomSheet (Dark)
# ---------------------------------------------------------------------------

def phone_08_profile_import_sheet_dark(name, ox, oy, with_shadow=False):
    t = DARK
    # Background dimmed Profiles page
    bg_page = build_subpage_screen("Bg_Profiles", 0, 0, t, title="订阅管理",
                                   right_badge_txt="3 个订阅",
                                   body_children=_build_profiles_body(t),
                                   bottom_bar_children=[], with_shadow=False, bottom_h=68)
    # Remove outer border/radius on inner copy so it blends seamlessly
    bg_page["props"].pop("stroke", None)
    bg_page["props"]["cornerRadius"] = 0

    scrim = rect("Dim_Scrim", 0, 0, PW, PH, fill="rgba(0, 0, 0, 0.56)")

    role_seg, _ = compact_seg("role_seg", 204, 326, [("主力", 64), ("备用", 64)], 0, t, h=28, size=11)

    sheet = rect("Import_Bottom_Sheet", 0, 286, PW, PH - 286,
                 fill=t["card"], stroke=t["card_b"], sw=1.2, r=24,
                 effects=shadow("rgba(0, 0, 0, 0.55)", dy=-8, blur=28), children=[
        rect("drag_handle", 160, 10, 40, 4, fill=t["muted"], r=2, opacity=0.5),
        txt("sh_title", "导入订阅", 20, 26, size=16, color=t["text"], weight=700),
        rect("btn_close", 312, 22, 28, 28, fill=t["subtle"], r=14, children=[
            ic_close(6, 6, t["sec"])
        ]),
        # Format auto-detection banner
        rect("fmt_banner", 20, 62, 320, 36, fill=t["accent_soft"], stroke=t["accent_b"], r=10, children=[
            ic_check(10, 10, t["accent"]),
            txt("ft", "自动识别 Clash / VLESS / Trojan / Hysteria2 / SS", 30, 10.5,
                size=10, color=t["accent"], weight=600, w=282),
        ]),
        # URL input
        txt("lbl_url", "订阅链接", 20, 112, size=11.5, color=t["sec"], weight=600),
        input_field("inp_url", 20, 134, 320, 42, "https://sub.example.com/api/v1/client...",
                    t, mono=True, active=True),
        # Remark input
        txt("lbl_name", "备注名称", 20, 190, size=11.5, color=t["sec"], weight=600),
        input_field("inp_name", 20, 212, 320, 40, "Nebula 备用节点", t, mono=False, active=False),
        # Auto speedtest after import toggle (orthogonal to role selector below)
        rect("row_speedtest", 20, 266, 320, 44, fill=t["subtle"], r=10, children=[
            txt("l", "导入后测速", 14, 13, size=12.5, color=t["text"], weight=500),
            toggle_switch("sw_p", 274, 13, True, t),
        ]),
        # Role selector
        txt("lbl_role", "订阅角色", 20, 331, size=12, color=t["sec"], weight=500),
        role_seg,
        # Full-width thumb dual buttons
        rect("btn_scan", 20, 388, 114, 46, fill=t["subtle"], stroke=t["card_b"], r=23, children=[
            ic_qr(22, 15, t["text"]),
            txt("t", "扫一扫", 44, 14, size=13, color=t["text"], weight=600),
        ]),
        rect("btn_import", 144, 388, 196, 46, fill=t["accent"], r=23,
             effects=shadow("rgba(59, 130, 246, 0.34)", dy=6, blur=18), children=[
            txt("t", "立即导入", 0, 14, size=14, color="#FFFFFF", weight=700, w=196, align="center")
        ]),
        rect("gesture_pill", 126, 458, 108, 4, fill=t["muted"], r=2, opacity=0.45),
    ])

    eff = shadow(t["shadow_lg"], dy=14, blur=36) if with_shadow else None
    return rect(name, ox, oy, PW, PH, fill=t["canvas"], stroke=t["bezel"], sw=1.5, r=32,
                effects=eff, children=[bg_page, scrim, sheet])


# ---------------------------------------------------------------------------
# ANDR-09: 分应用代理二级页 (Light — Native Escape Hatch SSOT)
# ---------------------------------------------------------------------------

def phone_09_perapp_proxy_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    kids = []

    # Top read-only summary strip
    kids.append(rect("PerApp_Summary", 16, 10, 328, 36, fill=t["accent_soft"], stroke=t["accent_b"], r=10, children=[
        ic_shield(12, 10, t["accent"]),
        txt("t", "已选 6 个应用 · 不走代理", 34, 10, size=12, color=t["accent"], weight=600),
        txt("m", "共 64 应用", 244, 10.5, size=10.5, color=t["sec"], w=72, align="right"),
    ]))

    apps = [
        ("wechat", "微信", "com.tencent.mm", True),
        ("alipay", "支付宝", "com.eg.android.AlipayGphone", True),
        ("cmb", "招商银行", "cmb.pb", True),
        ("amap", "高德地图", "com.autonavi.minimap", True),
        ("lark", "飞书", "com.ss.android.lark", True),
        ("bili", "哔哩哔哩", "tv.danmaku.bili", True),
        ("chrome", "Chrome", "com.android.chrome", False),
    ]
    ay = 56
    for idx, (kind, aname, pkg, checked) in enumerate(apps):
        kids.append(rect(f"app_{idx}", 16, ay, 328, 62,
                         fill=t["card"], stroke=t["accent_b"] if checked else t["card_b"],
                         r=12, children=[
            app_icon_tile(f"ico_{idx}", kind, 12, 14, size=34),
            txt("an", aname, 56, 12, size=13, color=t["text"], weight=600),
            txt("pk", pkg, 56, 34, size=10.5, color=t["muted"], family=FONT_MONO, w=226),
            checkbox(f"cb_{idx}", 296, 22, checked, t, size=18),
        ]))
        ay += 70

    # Bottom Thumb Control Bar (bottom_h=106)
    mode_seg, _ = compact_seg("perapp_mode", 16, 56,
                              [("全部代理", 108), ("黑名单", 108), ("白名单", 108)],
                              1, t, h=38, size=11.5, accent_active=True)
    bar = [
        rect("search_box", 16, 12, 192, 36, fill=t["card"], stroke=t["card_b"], r=10, children=[
            ic_search(10, 10, t["muted"]),
            txt("ph", "搜索应用或包名", 32, 10, size=11.5, color=t["muted"]),
        ]),
        rect("sys_toggle", 216, 12, 128, 36, fill=t["card"], stroke=t["card_b"], r=10, children=[
            txt("l", "显示系统应用", 10, 10.5, size=10.5, color=t["sec"], weight=500),
            toggle_switch("sw_sys", 88, 9, False, t, w=30, h=18),
        ]),
        mode_seg,
    ]
    return build_subpage_screen(name, ox, oy, t, title="分应用代理",
                                right_badge_txt="黑名单 · 6",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=106)


# ---------------------------------------------------------------------------
# ANDR-10: 智能 DNS 二级页 (Dark)
# ---------------------------------------------------------------------------

def phone_10_dns_dark(name, ox, oy, with_shadow=False):
    t = DARK
    kids = []

    # Top Read-Only Status Card
    kids.append(rect("DNS_Status", 16, 10, 328, 50, fill=t["card"], stroke=t["card_b"], r=12, children=[
        circle("d", 14, 21.5, 7, fill=t["ok"]),
        txt("t", "Fake-IP 已开启 · 遵循分流规则", 28, 16.5, size=12.5, color=t["text"], weight=600),
        toggle_switch("sw_fip", 282, 16, True, t),
    ]))

    def dns_card(cid, cy, title, rows):
        hdr = txt(f"Hdr_{cid}", title, 18, cy, size=13, color=t["text"], weight=700)
        rkids = []
        for idx, (dname, url, ms, checked) in enumerate(rows):
            ry = idx * 52
            if idx > 0:
                rkids.append(hline(f"div_{idx}", 14, ry, 300, t["div"]))
            rkids.extend([
                checkbox(f"cb_{idx}", 14, ry + 17, checked, t, size=18),
                txt(f"n_{idx}", dname, 42, ry + 9, size=12.5, color=t["text"], weight=600),
                txt(f"u_{idx}", url, 42, ry + 29, size=10, color=t["muted"], family=FONT_MONO, w=196),
                circle(f"dt_{idx}", 258, ry + 22.5, 6.5, fill=t["ok"]),
                txt(f"ms_{idx}", ms, 268, ry + 18, size=11, color=t["ok"], weight=600,
                    family=FONT_UI, w=46, align="right"),
            ])
        card = rect(f"Card_{cid}", 16, cy + 22, 328, len(rows) * 52,
                    fill=t["card"], stroke=t["card_b"], r=12, children=rkids)
        return [hdr, card]

    kids.extend(dns_card("CN", 72, "国内上游", [
        ("阿里 DoH", "https://dns.alidns.com/dns-query", "14 ms", True),
        ("腾讯 DoH", "https://doh.pub/dns-query", "18 ms", True),
    ]))

    kids.extend(dns_card("Global", 210, "海外上游", [
        ("Cloudflare DoH", "https://1.1.1.1/dns-query", "42 ms", True),
        ("Google DoH", "https://dns.google/dns-query", "48 ms", True),
    ]))

    # Fake-IP Bypass Tag Chips
    kids.append(txt("Hdr_Skip", "Fake-IP 跳过列表", 18, 348, size=13, color=t["text"], weight=700))
    chip_kids = []
    row1 = [("*.lan", False), ("time.android.com", False), ("stun.*", False)]
    cx = 12
    for idx, (lbl, is_add) in enumerate(row1):
        p, pw = status_pill(f"c1_{idx}", lbl, cx, 14, t["subtle"], t["text"], t["card_b"],
                            size=10.5, px=9, h=26, r=8, family=FONT_MONO)
        chip_kids.append(p)
        cx += pw + 8
    row2 = [("localhost.ptlogin2.qq.com", False), ("+ 添加", True)]
    cx = 12
    for idx, (lbl, is_add) in enumerate(row2):
        bg = t["accent_soft"] if is_add else t["subtle"]
        fg = t["accent"] if is_add else t["text"]
        bd = t["accent_b"] if is_add else t["card_b"]
        fam = FONT_UI if is_add else FONT_MONO
        p, pw = status_pill(f"c2_{idx}", lbl, cx, 48, bg, fg, bd,
                            size=10.5, px=9, h=26, r=8, family=fam, weight=600 if is_add else 400)
        chip_kids.append(p)
        cx += pw + 8
    kids.append(rect("Card_Skip", 16, 370, 328, 88, fill=t["card"], stroke=t["card_b"], r=12, children=chip_kids))

    # DNS Leak Protection card
    kids.append(rect("Card_Leak", 16, 470, 328, 46, fill=t["card"], stroke=t["card_b"], r=12, children=[
        txt("l", "防 DNS 泄漏保护", 14, 14, size=12.5, color=t["text"], weight=500),
        toggle_switch("sw_leak", 282, 14, True, t),
    ]))

    # Bottom Thumb Bar: Segmented Strategy + Speedtest FAB
    strat_seg, _ = compact_seg("dns_strat", 16, 12,
                               [("智能并发", 84), ("最快", 68), ("手动", 68)],
                               0, t, h=44, size=11.5, accent_active=True)
    bar = [
        strat_seg,
        rect("fab_dns_test", 252, 12, 92, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(59, 130, 246, 0.34)", dy=6, blur=16), children=[
            ic_bolt(16, 14, "#FFFFFF"),
            txt("t", "测速", 38, 13, size=13, color="#FFFFFF", weight=700),
        ]),
    ]
    return build_subpage_screen(name, ox, oy, t, title="智能 DNS",
                                right_badge_txt="Fake-IP",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=68)


# ---------------------------------------------------------------------------
# ANDR-11: WebDAV 多端同步二级页 (Light)
# ---------------------------------------------------------------------------

def phone_11_sync_webdav_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    kids = []

    # Top WebDAV Endpoint Capsule
    kids.append(rect("WebDAV_Endpoint", 16, 10, 328, 60, fill=t["card"], stroke=t["card_b"], r=14, children=[
        circle("d", 14, 18, 7, fill=t["ok"]),
        txt("url", "dav.example.com/cclash", 28, 13, size=12.5, color=t["text"], weight=600, family=FONT_UI),
        txt("sub", "密钥已加密 · 12 分钟前已同步", 28, 35, size=11, color=t["sec"]),
        rect("btn_edit", 282, 14, 32, 32, fill=t["subtle"], r=9, children=[
            ic_edit(8, 8, t["sec"])
        ]),
    ]))

    # Sync Content Compact Toggles Card (y=82..250)
    kids.append(txt("Hdr_Content", "同步内容", 18, 82, size=13, color=t["text"], weight=700))
    sync_items = [
        ("订阅", "链接与节点组配置", True),
        ("规则", "自定义与内置规则开关", True),
        ("DNS", "上游与跳过列表", True),
        ("本机偏好", "外观与端口等设备项", False),
    ]
    skids = []
    for idx, (stitle, ssub, on) in enumerate(sync_items):
        ry = idx * 38
        if idx > 0:
            skids.append(hline(f"d_{idx}", 14, ry, 300, t["div"]))
        skids.extend([
            txt(f"l_{idx}", stitle, 14, ry + 10.5, size=12.5, color=t["text"], weight=500),
            txt(f"s_{idx}", ssub, 84, ry + 11.5, size=10.5, color=t["muted"]),
            toggle_switch(f"sw_{idx}", 282, ry + 10, on, t),
        ])
    kids.append(rect("Card_Content", 16, 104, 328, 152, fill=t["card"], stroke=t["card_b"], r=12, children=skids))

    # Multi-Device Snapshots Card (y=268..490)
    kids.append(txt("Hdr_Snap", "多端快照", 18, 268, size=13, color=t["text"], weight=700))
    snaps = [
        ("DESKTOP-WIN11", "Windows", "12 分钟前 · 42 KB", False),
        ("Pixel-Android", "Android", "昨天 21:40 · 38 KB", True),
        ("Surface-Pro", "Windows", "3 天前 · 41 KB", False),
    ]
    nkids = []
    for idx, (dev, plat, meta, is_this) in enumerate(snaps):
        ry = idx * 66
        if idx > 0:
            nkids.append(hline(f"sd_{idx}", 14, ry, 300, t["div"]))
        px = 14 + visual_width(dev, 12.5) + 8
        ptag, _ = status_pill(f"pt_{idx}", plat, px, ry + 12,
                              t["accent_soft"] if is_this else t["subtle"],
                              t["accent"] if is_this else t["sec"],
                              t["accent_b"] if is_this else t["card_b"],
                              size=9.5, px=6, h=18, r=5, weight=600)
        nkids.extend([
            txt(f"dn_{idx}", dev, 14, ry + 12, size=12.5, color=t["text"], weight=600, family=FONT_UI),
            ptag,
            txt(f"dm_{idx}", meta, 14, ry + 37, size=11, color=t["muted"]),
            rect(f"rst_{idx}", 260, ry + 19, 54, 28, fill=t["subtle"], stroke=t["card_b"], r=14, children=[
                txt("t", "恢复", 0, 6.5, size=11, color=t["text"], weight=600, w=54, align="center")
            ]),
        ])
    kids.append(rect("Card_Snaps", 16, 290, 328, 198, fill=t["card"], stroke=t["card_b"], r=12, children=nkids))

    # Auto-sync strip (y=500)
    kids.append(rect("Card_AutoSync", 16, 500, 328, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
        txt("l", "定时同步", 14, 13, size=12.5, color=t["text"], weight=500),
        txt("v", "每 6 小时", 204, 14, size=11, color=t["sec"], w=68, align="right"),
        toggle_switch("sw_as", 282, 13, True, t),
    ]))

    # Bottom Thumb Bar: Symmetrical 2 | 2 Vector Toolbar ([导出][恢复] | [拉取][上传])
    bar = [
        rect("btn_export", 16, 12, 74, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
            ic_export(10, 14, t["text"]),
            txt("t", "导出", 32, 14, size=12, color=t["text"], weight=600),
        ]),
        rect("btn_restore", 96, 12, 74, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
            ic_restore(10, 14, t["text"]),
            txt("t", "恢复", 32, 14, size=12, color=t["text"], weight=600),
        ]),
        vline("vdiv", 179, 23, 22, t["bezel"]),
        rect("btn_pull", 188, 12, 74, 44, fill=t["card"], stroke=t["accent_b"], r=12, children=[
            ic_download(10, 14, t["accent"]),
            txt("t", "拉取", 32, 14, size=12, color=t["accent"], weight=600),
        ]),
        rect("btn_push", 268, 12, 76, 44, fill=t["accent"], r=12,
             effects=shadow("rgba(37, 99, 235, 0.28)", dy=5, blur=14), children=[
            ic_upload(11, 14, "#FFFFFF"),
            txt("t", "上传", 33, 14, size=12, color="#FFFFFF", weight=700),
        ]),
    ]
    return build_subpage_screen(name, ox, oy, t, title="多端同步",
                                right_badge_txt="WebDAV 已连",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=68)


# ---------------------------------------------------------------------------
# ANDR-12: 规则 · 自定义规则与快速添加 (Light)
# ---------------------------------------------------------------------------

def phone_12_rules_custom_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    kids = []

    custom_rules = [
        ("DOMAIN-SUFFIX", "claude.ai", "→ 固定地区", True, True),
        ("PROCESS-NAME", "com.tencent.mm", "→ 直连", False, True),
        ("DOMAIN-KEYWORD", "arxiv", "→ 学术节点", True, True),
        ("IP-CIDR", "10.0.0.0/8", "→ 直连", False, True),
        ("DOMAIN-SUFFIX", "openai.com", "→ 固定地区", True, False),
    ]
    ry = 12
    for idx, (rtype, val, target, is_proxy, enabled) in enumerate(custom_rules):
        type_pill, tw = status_pill(f"tp_{idx}", rtype, 12, 12, t["subtle"], t["sec"], t["card_b"],
                                    size=9, px=6, h=18, r=5, family=FONT_MONO, weight=600)
        tbg = t["accent_soft"] if is_proxy else t["ok_bg"]
        tfg = t["accent"] if is_proxy else t["ok"]
        tbd = t["accent_b"] if is_proxy else t["ok_b"]
        tgt_pill, _ = status_pill(f"tg_{idx}", target, 12 + tw + 6, 12, tbg, tfg, tbd,
                                  size=9.5, px=6, h=18, r=5, weight=600)
        kids.append(rect(f"crule_{idx}", 16, ry, 328, 66, fill=t["card"], stroke=t["card_b"], r=12, children=[
            type_pill,
            tgt_pill,
            txt("val", val, 12, 37, size=12, color=t["text"] if enabled else t["muted"],
                weight=600 if enabled else 400, family=FONT_MONO, w=254),
            toggle_switch(f"sw_{idx}", 284, 24, enabled, t),
        ]))
        ry += 74

    # Bottom Thumb Sheet: Quick Add Card + 3-Stage Pipeline (自定义 active!)
    sheet_kids = [hline("sdiv", 0, 0, PW, t["div"])]

    quick_add = rect("Quick_Add_Card", 16, 12, 328, 126, fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("qh", "快速添加规则", 14, 10, size=12, color=t["text"], weight=700),
        # Row 1: Type dropdown + rule input
        rect("dd_type", 14, 34, 96, 34, fill=t["subtle"], stroke=t["card_b"], r=8, children=[
            txt("t", "域名后缀", 10, 9, size=11, color=t["text"], weight=500),
            ic_chevron_down(72, 9, t["muted"]),
        ]),
        input_field("inp_rule", 118, 34, 196, 34, "example.org", t, mono=True, active=True),
        # Row 2: Target dropdown + Add button
        rect("dd_target", 14, 80, 114, 34, fill=t["ok_bg"], stroke=t["ok_b"], r=17, children=[
            txt("t", "→ 直连", 14, 9, size=11.5, color=t["ok"], weight=600),
            ic_chevron_down(86, 9, t["ok"]),
        ]),
        rect("btn_add", 220, 80, 94, 34, fill=t["accent"], r=17,
             effects=shadow("rgba(37, 99, 235, 0.25)", dy=4, blur=12), children=[
            ic_plus(16, 9, "#FFFFFF"),
            txt("t", "添加", 38, 8.5, size=12, color="#FFFFFF", weight=700),
        ]),
    ])
    sheet_kids.append(quick_add)

    pipe = rect("Thumb_Rules_Pipeline", 16, 150, 328, 42, fill=t["card"], stroke=t["card_b"], r=14, children=[
        rect("st_0", 5, 5, 96, 32, fill=t["accent_soft"], stroke=t["accent_b"], r=10, children=[
            txt("t", "自定义", 16, 8, size=12, color=t["accent"], weight=700),
            circle("d", 72, 12.5, 7, fill=t["accent"]),
        ]),
        ic_chevron_right(102, 13, t["muted"]),
        rect("st_1", 120, 5, 92, 32, fill="none", r=10, children=[
            txt("t", "内置", 20, 8, size=12, color=t["sec"], weight=500),
            circle("d", 62, 12.5, 7, fill=t["ok"]),
        ]),
        ic_chevron_right(214, 13, t["muted"]),
        rect("st_2", 232, 5, 91, 32, fill="none", r=10, children=[
            txt("t", "订阅", 20, 8, size=12, color=t["sec"], weight=500),
            circle("d", 62, 12.5, 7, fill=t["ok"]),
        ]),
    ])
    sheet_kids.append(pipe)
    kids.append(rect("Bottom_Thumb_Sheet", 0, 404, PW, 204, fill=t["sidebar"], children=sheet_kids))

    return build_phone_screen(name, ox, oy, t, active_tab="规则",
                              header_badge_txt="5 条自定义",
                              body_children=kids, with_shadow=with_shadow)


# ---------------------------------------------------------------------------
# ANDR-13: 节点 · 固定地区托管抽屉 Sheet (Dark)
# ---------------------------------------------------------------------------

def phone_13_nodes_regionlock_dark(name, ox, oy, with_shadow=False):
    t = DARK
    bg_page = build_phone_screen("Bg_Nodes", 0, 0, t, active_tab="节点",
                                 header_badge_txt="36.2 / 100 GB",
                                 body_children=_build_nodes_body(t), with_shadow=False)
    bg_page["props"].pop("stroke", None)
    bg_page["props"]["cornerRadius"] = 0

    scrim = rect("Dim_Scrim", 0, 0, PW, PH, fill="rgba(0, 0, 0, 0.56)")

    mtag, _ = status_pill("mtag", "托管", 92, 26, t["accent_soft"], t["accent"], t["accent_b"],
                          size=10, px=7, h=19, r=5, weight=600)

    # 2x3 Vector Flag Region Grid
    regions = [
        ("HK", "香港", "21 ms", False),
        ("JP", "日本", "32 ms", True),
        ("SG", "新加坡", "52 ms", False),
        ("US", "美国", "138 ms", False),
        ("TW", "台湾", "48 ms", False),
        ("GB", "英国", "162 ms", False),
    ]
    grid_kids = []
    gw, gh = 101, 58
    for idx, (code, rname, ms, sel) in enumerate(regions):
        row, col = idx // 3, idx % 3
        gx = 20 + col * (gw + 8)
        gy = 82 + row * (gh + 10)
        rkids = [
            flag_badge(f"fl_{code}", code, 10, 12, t, w=20, h=14),
            txt("rn", rname, 36, 10, size=12.5, color=t["accent"] if sel else t["text"],
                weight=700 if sel else 500),
            txt("ms", ms, 10, 35, size=10.5, color=t["accent"] if sel else t["muted"], family=FONT_UI),
        ]
        if sel:
            rkids.append(circle("sd", gw - 16, 38, 7, fill=t["accent"]))
        grid_kids.append(rect(f"reg_{code}", gx, gy, gw, gh,
                              fill=t["accent_soft"] if sel else t["canvas"],
                              stroke=t["accent"] if sel else t["card_b"],
                              sw=1.5 if sel else 1, r=12, children=rkids))

    sw_seg, _ = compact_seg("sw_seg", 150, 8, [("故障才切", 76), ("择优自动", 76)], 0, t, h=26, size=10)

    opts_card = rect("Managed_Opts", 20, 224, 320, 126, fill=t["canvas"], stroke=t["card_b"], r=12, children=[
        txt("l1", "地区内切换", 14, 13, size=12.5, color=t["text"]),
        sw_seg,
        hline("d1", 14, 42, 292, t["div"]),
        txt("l2", "按延迟排序", 14, 55, size=12.5, color=t["text"]),
        toggle_switch("sw_sort", 274, 54, True, t),
        hline("d2", 14, 84, 292, t["div"]),
        txt("l3", "隐藏超时节点", 14, 97, size=12.5, color=t["text"]),
        toggle_switch("sw_hide", 274, 96, True, t),
    ])

    cur_strip = rect("Current_Lock", 20, 364, 320, 38, fill=t["subtle"], r=10, children=[
        txt("l", "当前出口", 14, 11, size=11.5, color=t["sec"]),
        flag_badge("cfl", "JP", 80, 12.5, t, w=18, h=13),
        txt("n", "日本东京 01", 104, 11, size=12, color=t["text"], weight=600),
        txt("ms", "32 ms", 252, 11.5, size=11, color=t["ok"], weight=600, w=54, align="right"),
    ])

    sheet = rect("RegionLock_Sheet", 0, 248, PW, PH - 248,
                 fill=t["card"], stroke=t["card_b"], sw=1.2, r=24,
                 effects=shadow("rgba(0, 0, 0, 0.55)", dy=-8, blur=28), children=[
        rect("drag_handle", 160, 10, 40, 4, fill=t["muted"], r=2, opacity=0.5),
        txt("sh_title", "固定地区", 20, 24, size=16, color=t["text"], weight=700),
        mtag,
        rect("btn_close", 312, 20, 28, 28, fill=t["subtle"], r=14, children=[
            ic_close(6, 6, t["sec"])
        ]),
        txt("desc", "AI 与敏感服务自动锁定单一出口地区", 20, 52, size=11.5, color=t["sec"], w=320),
        *grid_kids,
        opts_card,
        cur_strip,
        rect("btn_save", 20, 426, 320, 48, fill=t["accent"], r=24,
             effects=shadow("rgba(59, 130, 246, 0.34)", dy=6, blur=18), children=[
            txt("t", "保存并应用", 0, 14.5, size=14, color="#FFFFFF", weight=700, w=320, align="center")
        ]),
        rect("gesture_pill", 126, 496, 108, 4, fill=t["muted"], r=2, opacity=0.45),
    ])

    eff = shadow(t["shadow_lg"], dy=14, blur=36) if with_shadow else None
    return rect(name, ox, oy, PW, PH, fill=t["canvas"], stroke=t["bezel"], sw=1.5, r=32,
                effects=eff, children=[bg_page, scrim, sheet])


# ---------------------------------------------------------------------------
# ANDR-14: 实时连接监控二级页 (Dark)
# ---------------------------------------------------------------------------

def phone_14_connections_dark(name, ox, oy, with_shadow=False):
    t = DARK
    kids = []

    # Top Summary Card
    kids.append(rect("Conn_Summary", 16, 10, 328, 56, fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("cnt", "14 个活跃连接", 16, 11, size=13.5, color=t["text"], weight=700),
        txt("proto", "TCP 11 · UDP 3", 16, 33, size=10.5, color=t["muted"], family=FONT_UI),
        txt("dl", "↓ 6.42 MB/s", 190, 11, size=13, color=t["accent"], weight=700, family=FONT_UI, w=122, align="right"),
        txt("ul", "↑ 418 KB/s", 190, 32, size=11, color=t["sec"], family=FONT_UI, w=122, align="right"),
    ]))

    conns = [
        ("api.anthropic.com", "国际大模型 → 固定地区", "com.anthropic.claude · 日本东京 01", "1.42 MB", "TCP", True, True),
        ("github.com", "GitHub → 日本大阪 02", "com.termux · 日本大阪 02", "860 KB", "TCP", True, False),
        ("wx.qq.com", "腾讯通讯 → 直连", "com.tencent.mm · 直连", "124 KB", "TCP", False, False),
        ("scholar.google.com", "海外学术 → 学术节点", "com.android.chrome · 新加坡 BGP", "412 KB", "TCP", True, False),
        ("cdn.steamstatic.com", "游戏下载 → 直连", "com.valvesoftware.android · 直连", "3.18 MB", "UDP", False, False),
    ]
    cy = 76
    for idx, (host, rule_lbl, app_sub, size_txt, proto, is_proxy, sel) in enumerate(conns):
        rbg = t["accent_soft"] if is_proxy else t["ok_bg"]
        rfg = t["accent"] if is_proxy else t["ok"]
        rbd = t["accent_b"] if is_proxy else t["ok_b"]
        rpill, _ = status_pill(f"rp_{idx}", rule_lbl, 12, 34, rbg, rfg, rbd, size=10, px=7, h=19, r=5, weight=600)
        kids.append(rect(f"conn_{idx}", 16, cy, 328, 84,
                         fill=t["accent_soft"] if sel else t["card"],
                         stroke=t["accent"] if sel else t["card_b"],
                         sw=1.4 if sel else 1, r=12, children=[
            txt("host", host, 12, 10, size=12.5, color=t["text"], weight=700 if sel else 600, family=FONT_UI),
            txt("sz", size_txt, 240, 11, size=11.5, color=t["text"] if sel else t["sec"],
                weight=600, family=FONT_UI, w=76, align="right"),
            rpill,
            txt("pr", proto, 272, 36, size=10, color=t["muted"], family=FONT_MONO, w=44, align="right"),
            txt("sub", app_sub, 12, 60, size=10.5, color=t["muted"], family=FONT_UI, w=302),
        ]))
        cy += 92

    # Bottom Thumb Action Bar (bottom_h=104): Quick 3 actions + Search Filter
    bar = [
        rect("btn_direct", 16, 10, 104, 38, fill=t["ok_bg"], stroke=t["ok_b"], r=12, children=[
            txt("t", "加直连", 0, 11, size=12, color=t["ok"], weight=700, w=104, align="center")
        ]),
        rect("btn_proxy", 128, 10, 104, 38, fill=t["accent_soft"], stroke=t["accent_b"], r=12, children=[
            txt("t", "加代理", 0, 11, size=12, color=t["accent"], weight=700, w=104, align="center")
        ]),
        rect("btn_close_c", 240, 10, 104, 38, fill=t["danger_bg"], stroke=t["danger_b"], r=12, children=[
            txt("t", "断开", 0, 11, size=12, color=t["danger"], weight=700, w=104, align="center")
        ]),
        rect("search_conn", 16, 56, 328, 36, fill=t["card"], stroke=t["card_b"], r=10, children=[
            ic_search(10, 10, t["muted"]),
            txt("ph", "过滤域名、应用或规则", 32, 10, size=11.5, color=t["muted"]),
            rect("sort_chip", 252, 6, 68, 24, fill=t["subtle"], r=7, children=[
                txt("t", "按流量", 8, 5, size=10, color=t["sec"], weight=500),
                ic_chevron_down(48, 4, t["muted"]),
            ]),
        ]),
    ]
    return build_subpage_screen(name, ox, oy, t, title="实时连接",
                                right_badge_txt="14 活跃",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=104)


# ---------------------------------------------------------------------------
# ANDR-15: 网络诊断与实时日志二级页 (Light)
# ---------------------------------------------------------------------------

def phone_15_diagnostics_logs_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    kids = []

    # Upper Section: 3-Layer Concurrent Diagnostics
    kids.append(txt("Hdr_Diag", "网络诊断", 18, 10, size=13, color=t["text"], weight=700))
    kids.append(txt("Diag_Ts", "刚刚完成", 260, 12, size=10.5, color=t["muted"], w=82, align="right"))

    kids.append(rect("Diag_Card", 16, 34, 328, 198, fill=t["card"], stroke=t["card_b"], r=14, children=[
        # Layer 1: Local Config
        ic_check_circle(14, 15, t["ok"], t["ok_bg"]),
        txt("d1_t", "本地配置 · 正常", 46, 11, size=12.5, color=t["text"], weight=600),
        txt("d1_s", "配置语法与 28 规则包校验通过", 46, 31, size=10.5, color=t["muted"]),
        hline("div1", 14, 54, 300, t["div"]),
        # Layer 2: Host Network
        ic_check_circle(14, 69, t["ok"], t["ok_bg"]),
        txt("d2_t", "本机网络 · 正常", 46, 65, size=12.5, color=t["text"], weight=600),
        txt("d2_s", "Wi-Fi 连通 · 阿里 DoH 响应正常", 46, 85, size=10.5, color=t["muted"]),
        txt("d2_m", "18 ms", 264, 67, size=11, color=t["ok"], weight=600, w=50, align="right"),
        hline("div2", 14, 108, 300, t["div"]),
        # Layer 3: Subscription & Egress (amber alert with inline CTA)
        rect("d3_bg", 0, 109, 328, 89, fill=t["warn_bg"], children=[
            rect("w_ico", 14, 14, 22, 22, fill=t["card"], stroke=t["warn_b"], r=11, children=[
                ic_warn_tri(3, 3, t["warn"])
            ]),
            txt("d3_t", "订阅与出口 · 日本东京 01 偏慢", 46, 12, size=12.5, color=t["text"], weight=600),
            txt("d3_s", "当前延迟 286 ms · 香港 IEPL 02 仅 21 ms", 46, 32, size=10.5, color=t["sec"], w=268),
            rect("btn_fastest", 46, 54, 96, 26, fill=t["warn"], r=13, children=[
                txt("t", "一键切最快", 0, 5.5, size=11, color="#FFFFFF", weight=700, w=96, align="center")
            ]),
        ]),
    ]))

    # Lower Section: Dark Monospace Kernel Log Console
    kids.append(txt("Hdr_Logs", "实时日志", 18, 246, size=13, color=t["text"], weight=700))
    kids.append(txt("Logs_Meta", "Mihomo 1.19.36", 220, 248, size=10.5, color=t["muted"], family=FONT_MONO, w=122, align="right"))

    log_lines = [
        ("09:40:51", "INFO", "TUN ready 198.18.0.1/30"),
        ("09:40:53", "INFO", "rule AI -> 固定地区"),
        ("09:40:58", "INFO", "dns api.anthropic.com 14ms"),
        ("09:41:02", "WARN", "日本东京 01 RTT 286ms"),
        ("09:41:05", "INFO", "probe 香港 IEPL 02 21ms"),
        ("09:41:09", "INFO", "match wx.qq.com -> DIRECT"),
    ]
    lkids = [
        rect("log_hdr", 0, 0, 328, 28, fill="#171C27", children=[
            circle("live_dot", 12, 10.5, 7, fill="#4ADE80"),
            txt("fn", "mihomo.log", 26, 7.5, size=10, color="#94A3B8", family=FONT_MONO),
            txt("as", "自动滚动", 260, 7.5, size=10, color="#60A5FA", w=56, align="right"),
            hline("ld", 0, 27, 328, "#232A3B"),
        ])
    ]
    ly = 38
    for idx, (ts, lvl, msg) in enumerate(log_lines):
        is_warn = (lvl == "WARN")
        lbg = "#3B290C" if is_warn else "#172554"
        lfg = "#FBBF24" if is_warn else "#60A5FA"
        lkids.extend([
            txt(f"ts_{idx}", ts, 10, ly + 3, size=9.5, color="#64748B", family=FONT_MONO),
            rect(f"lv_{idx}", 64, ly, 40, 18, fill=lbg, r=4, children=[
                txt("t", lvl, 0, 2.5, size=9, color=lfg, weight=700, family=FONT_MONO, w=40, align="center")
            ]),
            txt(f"mg_{idx}", msg, 110, ly + 2.5, size=10,
                color="#FDE68A" if is_warn else "#E2E8F0",
                family=FONT_MONO if all(ord(c) < 128 for c in msg) else FONT_CJK,
                w=210),
        ])
        ly += 44

    kids.append(rect("Log_Terminal", 16, 270, 328, 314, fill="#11151E", stroke="#262E3E", r=14, children=lkids))

    # Bottom Thumb Bar: Level Filter Capsule + Rediagnose FAB
    lvl_seg, _ = compact_seg("log_lvl", 16, 12,
                             [("全部", 66), ("警告", 66), ("错误", 66)],
                             0, t, h=44, size=11.5, accent_active=True)
    bar = [
        lvl_seg,
        rect("fab_diag", 226, 12, 118, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(37, 99, 235, 0.30)", dy=6, blur=16), children=[
            ic_refresh(16, 14, "#FFFFFF"),
            txt("t", "重新诊断", 38, 13.5, size=12.5, color="#FFFFFF", weight=700),
        ]),
    ]
    return build_subpage_screen(name, ox, oy, t, title="诊断与日志",
                                right_badge_txt="1 项提醒",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=68,
                                badge_dot_color=t["warn"])


# ---------------------------------------------------------------------------
# ANDR-16: 安卓系统原生集成与外观更新全景页 (Dark)
# ---------------------------------------------------------------------------

def phone_16_android_system_dark(name, ox, oy, with_shadow=False):
    t = DARK
    kids = []

    # Block 1: System Quick Settings Tiles (y=10..110)
    kids.append(txt("Hdr_QS", "快捷设置磁贴", 18, 10, size=12.5, color=t["text"], weight=700))
    kids.append(txt("Sub_QS", "下拉控制中心", 242, 12, size=10.5, color=t["muted"], w=100, align="right"))
    kids.append(rect("QS_Panel", 16, 32, 328, 78, fill="#0D1017", stroke=t["card_b"], r=18, children=[
        # Active blue pill tile
        rect("qs_active", 12, 11, 148, 56, fill=t["accent"], r=26,
             effects=shadow("rgba(59, 130, 246, 0.28)", dy=4, blur=12), children=[
            ic_brand_glyph(12, 18, "#FFFFFF", t["accent"], size=20),
            txt("t1", "cclash · 运行中", 38, 13, size=11, color="#FFFFFF", weight=700),
            txt("s1", "日本东京 01", 38, 31, size=10.5, color="#DBEAFE"),
        ]),
        # Idle dark pill tile
        rect("qs_idle", 168, 11, 148, 56, fill="#1F2430", stroke="#2E3545", r=26, children=[
            ic_brand_glyph(12, 18, t["sec"], "#1F2430", size=20),
            txt("t2", "cclash", 38, 13, size=11.5, color=t["text"], weight=600),
            txt("s2", "待机", 38, 31, size=10.5, color=t["muted"]),
        ]),
    ]))

    # Block 2: Persistent Foreground Notification Card (y=122..260)
    kids.append(txt("Hdr_Notif", "常驻前台通知", 18, 122, size=12.5, color=t["text"], weight=700))
    kids.append(txt("Sub_Notif", "通知栏实时网速", 232, 124, size=10.5, color=t["muted"], w=110, align="right"))
    kids.append(rect("Notif_Card", 16, 144, 328, 116, fill="#1C212C", stroke="#2D3546", r=18,
                     effects=shadow("rgba(0, 0, 0, 0.35)", dy=6, blur=16), children=[
        ic_brand_cclash(14, 11, t, box_size=18),
        txt("app", "cclash · 规则模式 · 刚刚", 38, 12.5, size=10.5, color=t["sec"]),
        txt("ttl", "cclash 运行中 · 日本东京 01", 14, 35, size=13, color=t["text"], weight=700),
        txt("spd", "↓ 6.42 MB/s  ↑ 418 KB/s · 14 连接", 14, 56, size=11.5, color=t["accent"], weight=600, family=FONT_UI),
        hline("ndiv", 14, 80, 300, "#2A3142"),
        rect("na_pause", 14, 86, 64, 22, fill="none", r=6, children=[
            txt("t", "暂停", 0, 3.5, size=12, color=t["accent"], weight=700, w=64, align="left")
        ]),
        rect("na_switch", 90, 86, 84, 22, fill="none", r=6, children=[
            txt("t", "切换节点", 0, 3.5, size=12, color=t["accent"], weight=700, w=84, align="left")
        ]),
    ]))

    # Block 3: 8-Color Accent Swatches + Update + Battery Whitelist + Replay Onboarding (y=274..580)
    kids.append(txt("Hdr_Theme", "主题色板与更新", 18, 274, size=12.5, color=t["text"], weight=700))

    swatches = [
        ("#3B82F6", True),
        ("#6366F1", False),
        ("#06B6D4", False),
        ("#10B981", False),
        ("#F59E0B", False),
        ("#F43F5E", False),
        ("#8B5CF6", False),
        ("#64748B", False),
    ]
    sw_kids = [
        txt("l", "主题强调色", 14, 10, size=11.5, color=t["sec"], weight=500),
        txt("v", "默认蓝", 252, 10, size=11.5, color=t["accent"], weight=600, w=62, align="right"),
    ]
    for idx, (col, sel) in enumerate(swatches):
        sx = 18 + idx * 38
        if sel:
            sw_kids.append(circle(f"ring_{idx}", sx - 3, 31, 26, fill="none", stroke="#FFFFFF", sw=1.8))
        sw_kids.append(circle(f"sw_{idx}", sx, 34, 20, fill=col))
        if sel:
            sw_kids.append(vec("ck", sx, 34, "M6 10.2 L8.8 13.0 L14.2 7.2", stroke="#FFFFFF", sw=1.7))
    kids.append(rect("Swatch_Card", 16, 296, 328, 66, fill=t["card"], stroke=t["card_b"], r=14, children=sw_kids))

    # Update Card
    sha_pill, _ = status_pill("sha", "已校验", 150, 11, t["ok_bg"], t["ok"], t["ok_b"],
                              size=9.5, px=6, h=18, r=5, weight=600)
    kids.append(rect("Update_Card", 16, 372, 328, 88, fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("u_t", "发现新版本 v0.2.0", 14, 10, size=13, color=t["text"], weight=700),
        sha_pill,
        rect("btn_upd", 236, 9, 78, 26, fill=t["accent_soft"], stroke=t["accent_b"], r=13, children=[
            txt("t", "下载中 68%", 0, 5.5, size=10.5, color=t["accent"], weight=700, w=78, align="center")
        ]),
        txt("u_s", "优化内核内存占用与弱网自动恢复", 14, 39, size=11, color=t["sec"], w=300),
        rect("utrk", 14, 66, 212, 6, fill=t["subtle"], r=3, children=[
            rect("ufil", 0, 0, 144, 6, fill=t["accent"], r=3)
        ]),
        txt("upct", "18.4 / 27 MB", 232, 61, size=10.5, color=t["muted"], family=FONT_UI, w=82, align="right"),
    ]))

    # Battery Whitelist Keep-Alive Card
    kids.append(rect("KeepAlive_Card", 16, 470, 328, 54, fill=t["card"], stroke=t["card_b"], r=14, children=[
        circle("d", 14, 23.5, 7, fill=t["ok"]),
        txt("t", "后台防杀保活 · 已加入电池白名单", 28, 10, size=12, color=t["text"], weight=600),
        txt("s", "锁屏与切换网络时保持前台服务稳定", 28, 30, size=10.5, color=t["sec"]),
        ic_chevron_right(300, 19, t["muted"]),
    ]))

    # Replay Onboarding Entry Row (M4-2 reverse-sync)
    kids.append(rect("Replay_Onboarding_Card", 16, 534, 328, 46, fill=t["card"], stroke=t["card_b"], r=14, children=[
        ic_restore(115, 15, t["text"]),
        txt("t", "重新查看引导", 137, 14.5, size=12.5, color=t["text"], weight=600),
    ]))

    bar = [
        rect("btn_reset", 16, 11, 138, 44, fill=t["card"], stroke=t["card_b"], r=22, children=[
            txt("t", "恢复默认", 0, 13.5, size=12.5, color=t["sec"], weight=600, w=138, align="center")
        ]),
        rect("btn_apply", 164, 11, 180, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(59, 130, 246, 0.34)", dy=6, blur=16), children=[
            txt("t", "保存外观设置", 0, 13.5, size=13, color="#FFFFFF", weight=700, w=180, align="center")
        ]),
    ]
    return build_subpage_screen(name, ox, oy, t, title="系统集成与外观",
                                right_badge_txt="Android 15",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=66,
                                badge_dot_color=t["accent"])


# ---------------------------------------------------------------------------
# ANDR-17: 流量统计二级页 (Light — Phase B/C Parity)
# ---------------------------------------------------------------------------

def phone_17_stats_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    kids = []

    # 1) Time window segmented bar (y=10..40, w=328)
    time_seg, _ = compact_seg("stats_time_seg", 16, 10,
                              [("本次", 81), ("今日", 81), ("7天", 81), ("30天", 81)],
                              1, t, h=30, size=11, accent_active=True)
    kids.append(time_seg)

    # 2) KPI summary card (y=48..146, h=98)
    kpi_card = rect("Stats_KPI_Card", 16, 48, 328, 98, fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("total", "1.84 GB", 14, 10, size=19, color=t["text"], weight=700, family=FONT_UI),
        txt("dn_up", "↓ 1.56 GB · ↑ 284 MB", 162, 15, size=10.5, color=t["sec"],
            family=FONT_UI, w=152, align="right"),
        rect("split_track", 14, 41, 300, 7, fill=t["subtle"], r=3.5, children=[
            rect("seg_proxy", 0, 0, 229, 7, fill=t["accent"], r=3.5),
            rect("seg_direct", 232, 0, 68, 7, fill=t["ok"], r=3.5),
        ]),
        circle("dot_p", 14, 60.5, 7, fill=t["accent"]),
        txt("lbl_p", "代理", 25, 56, size=10.5, color=t["sec"]),
        txt("val_p", "1.42 GB · 77%", 14, 73, size=11.5, color=t["text"], weight=700, family=FONT_UI),
        circle("dot_d", 122, 60.5, 7, fill=t["ok"]),
        txt("lbl_d", "直连", 133, 56, size=10.5, color=t["sec"]),
        txt("val_d", "428 MB · 23%", 122, 73, size=11.5, color=t["text"], weight=700, family=FONT_UI),
        txt("conns", "1,284 连接", 234, 73, size=11, color=t["muted"], family=FONT_UI, w=80, align="right"),
    ])
    kids.append(kpi_card)

    # 3) 12-bar stacked Proxy/Direct vector bar chart card (y=154..272, h=118)
    # Each tuple = (proxy_h, direct_h) in px inside 54px chart height
    bars_data = [
        (10, 4), (7, 3), (5, 2), (14, 6), (22, 8), (34, 10),
        (28, 9), (38, 12), (42, 10), (31, 8), (36, 11), (24, 7),
    ]
    chart_kids = [
        txt("ch_title", "时段趋势", 14, 10, size=12.5, color=t["text"], weight=700),
        txt("ch_peak", "峰值 6.42 MB/s", 198, 11.5, size=10.5, color=t["muted"],
            family=FONT_UI, w=116, align="right"),
        hline("ax_mid", 14, 62, 300, t["div"]),
        hline("ax_base", 14, 92, 300, t["div"]),
    ]
    base_y = 90
    for idx, (ph_bar, dh_bar) in enumerate(bars_data):
        bx = 14 + idx * 25 + 6
        chart_kids.append(rect(f"bp_{idx}", bx, base_y - ph_bar, 13, ph_bar, fill=t["accent"], r=2.5))
        chart_kids.append(rect(f"bd_{idx}", bx, base_y - ph_bar - 2 - dh_bar, 13, dh_bar, fill=t["ok"], r=2.5))
    ticks = [("00:00", 14, "left"), ("06:00", 79, "center"), ("12:00", 146, "center"),
             ("18:00", 213, "center"), ("24:00", 274, "right")]
    for tidx, (tlbl, tx, talign) in enumerate(ticks):
        chart_kids.append(txt(f"tk_{tidx}", tlbl, tx, 97, size=9.5, color=t["muted"],
                              family=FONT_UI, w=40, align=talign))
    kids.append(rect("Stats_Trend_Card", 16, 154, 328, 118, fill=t["card"], stroke=t["card_b"],
                     r=14, children=chart_kids))

    # 4) Scope pills + Dimension segmented bar (y=280..342)
    scope_items = [("全部", True), ("代理", False), ("直连", False)]
    sx = 16
    for idx, (slbl, sact) in enumerate(scope_items):
        sw_p = 46
        kids.append(rect(f"scope_{idx}", sx, 280, sw_p, 24,
                         fill=t["accent_soft"] if sact else t["card"],
                         stroke=t["accent_b"] if sact else t["card_b"],
                         r=12, children=[
            txt("t", slbl, 0, 4.5, size=10.5, color=t["accent"] if sact else t["sec"],
                weight=600 if sact else 400, w=sw_p, align="center")
        ]))
        sx += sw_p + 6
    kids.append(txt("scope_cnt", "共 18 项", 264, 284, size=10.5, color=t["muted"], w=80, align="right"))

    dim_seg, _ = compact_seg("stats_dim_seg", 16, 312,
                             [("应用", 81), ("域名", 81), ("IP", 81), ("节点", 81)],
                             0, t, h=28, size=11, accent_active=True)
    kids.append(dim_seg)

    # 5) Ranked list cards (y=348..598, 4 cards x 58 + 3 x 6 = 250 -> bottom 598 <= 606)
    ranked = [
        (1, "com.anthropic.claude", "612 MB", "33%", True, 178),
        (2, "com.google.android.youtube", "486 MB", "26%", True, 141),
        (3, "com.tencent.mm", "214 MB", "12%", False, 62),
        (4, "com.termux", "118 MB", "6%", True, 34),
    ]
    ry = 348
    for rank, pkg, vol, pct_txt, is_proxy, bar_w in ranked:
        top3 = (rank <= 3)
        rbg = t["accent_soft"] if is_proxy else t["ok_bg"]
        rfg = t["accent"] if is_proxy else t["ok"]
        rbd = t["accent_b"] if is_proxy else t["ok_b"]
        route_pill, _ = status_pill(f"rt_{rank}", "代理" if is_proxy else "直连",
                                    40, 32, rbg, rfg, rbd, size=9.5, px=6, h=17, r=5, weight=600)
        kids.append(rect(f"rank_card_{rank}", 16, ry, 328, 58, fill=t["card"], stroke=t["card_b"],
                         r=12, children=[
            rect("rk_pill", 10, 18, 22, 22,
                 fill=t["accent_soft"] if top3 else t["subtle"],
                 stroke=t["accent_b"] if top3 else None, r=6, children=[
                txt("n", str(rank), 0, 3.5, size=11,
                    color=t["accent"] if top3 else t["muted"],
                    weight=700 if top3 else 500, w=22, align="center")
            ]),
            txt("pkg", pkg, 40, 9, size=11.5, color=t["text"], weight=600, family=FONT_UI, w=210),
            txt("vol", vol, 254, 9, size=12, color=t["text"], weight=700, family=FONT_UI, w=62, align="right"),
            route_pill,
            rect("pbar_trk", 82, 37.5, 178, 6, fill=t["subtle"], r=3, children=[
                rect("pbar_fil", 0, 0, bar_w, 6, fill=t["accent"] if is_proxy else t["ok"], r=3)
            ]),
            txt("pct", pct_txt, 266, 33.5, size=10.5, color=t["muted"], family=FONT_UI, w=50, align="right"),
        ]))
        ry += 64

    # Top bar extra clear icon button next to "● 30天统计"
    top_extra = [
        rect("btn_top_clear", PW - 16 - 28, 10, 28, 28, fill=t["subtle"], stroke=t["card_b"], r=9, children=[
            ic_trash(6, 6, t["sec"])
        ])
    ]

    # Bottom quick bar (bottom_h = 62)
    bar = [
        rect("search_stats", 16, 12, 186, 38, fill=t["card"], stroke=t["card_b"], r=10, children=[
            ic_search(10, 11, t["muted"]),
            txt("ph", "搜索应用或域名", 32, 11, size=11.5, color=t["muted"]),
        ]),
        rect("sort_pill", 208, 12, 78, 38, fill=t["card"], stroke=t["card_b"], r=10, children=[
            txt("t", "按总量", 10, 11, size=11, color=t["text"], weight=600),
            ic_chevron_down(54, 11, t["muted"]),
        ]),
        rect("btn_clear_btm", 292, 12, 52, 38, fill=t["danger_bg"], stroke=t["danger_b"], r=10, children=[
            txt("t", "清空", 0, 11, size=11.5, color=t["danger"], weight=600, w=52, align="center"),
        ]),
    ]

    return build_subpage_screen(name, ox, oy, t, title="流量统计",
                                right_badge_txt="30天统计",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=62,
                                badge_dot_color=t["ok"],
                                top_right_extra=top_extra, top_right_extra_w=28)


# ---------------------------------------------------------------------------
# ANDR-18: 网站测速二级页 (Dark — Inside Diagnostics, Phase B/C Parity)
# ---------------------------------------------------------------------------

def phone_18_website_probe_dark(name, ox, oy, with_shadow=False):
    t = DARK
    kids = []

    # 1) 3-stage top segmented switch (y=10..42, w=328)
    stage_seg, _ = compact_seg("diag_stage_seg", 16, 10,
                               [("链路诊断", 108), ("网站测速", 108), ("实时日志", 108)],
                               1, t, h=32, size=11.5, accent_active=True)
    kids.append(stage_seg)

    # 2) 7-category horizontal chip bar (y=50..76, exact 328px fit)
    cats = [
        ("全部", 44, True),
        ("国内", 44, False),
        ("AI", 34, False),
        ("开发", 44, False),
        ("影音", 44, False),
        ("社媒", 44, False),
        ("学术", 44, False),
    ]
    cx = 16
    for idx, (clbl, cw, cact) in enumerate(cats):
        kids.append(rect(f"cat_{idx}", cx, 50, cw, 26,
                         fill=t["accent"] if cact else t["subtle"],
                         stroke=None if cact else t["card_b"],
                         r=13, children=[
            txt("t", clbl, 0, 5.5, size=10.5,
                color=t["on_accent"] if cact else t["sec"],
                weight=700 if cact else 400, w=cw, align="center")
        ]))
        cx += cw + 5

    # 3) Summary telemetry strip (y=84..112, h=28)
    kids.append(rect("Probe_Summary", 16, 84, 328, 28, fill=t["subtle"], stroke=t["card_b"], r=8, children=[
        txt("s_l", "6/8 可达 · 1 地区受限 · 1 超时", 10, 6.5, size=10.5, color=t["sec"]),
        txt("s_r", "均值 122 ms", 242, 6.5, size=10.5, color=t["ok"], weight=600,
            family=FONT_UI, w=76, align="right"),
    ]))

    # 4) 2-column website probe cards (8 cards = 4 rows x 2 cols, cw=159, ch=108, gap=10 -> bottom 582 <= 600)
    sites = [
        ("chatgpt", "ChatGPT", "chatgpt.com", "代理", False, "HTTP 200", "142 ms", "ok", 46),
        ("claude", "Claude", "claude.ai", "代理", False, "HTTP 200", "168 ms", "ok", 40),
        ("gemini", "Gemini", "gemini.google.com", "代理", False, "HTTP 451", "地区受限", "warn", 18),
        ("github", "GitHub", "github.com", "代理", False, "HTTP 200", "96 ms", "ok", 54),
        ("youtube", "YouTube", "youtube.com", "代理", False, "HTTP 200", "118 ms", "ok", 50),
        ("netflix", "Netflix", "netflix.com", "代理", False, "无响应", "超时", "danger", 10),
        ("bilibili", "Bilibili", "bilibili.com", "直连", True, "HTTP 200", "24 ms · 直连", "ok", 52),
        ("arxiv", "arXiv", "arxiv.org", "代理", False, "HTTP 200", "184 ms", "ok", 36),
    ]
    cw, ch, gx, gy = 159, 108, 10, 10
    for idx, (sid, sname, host, route_lbl, is_dir, http_txt, val_txt, kind, bar_fill) in enumerate(sites):
        row, col = idx // 2, idx % 2
        px_c = 16 + col * (cw + gx)
        py_c = 120 + row * (ch + gy)

        rbg = t["ok_bg"] if is_dir else t["accent_soft"]
        rfg = t["ok"] if is_dir else t["accent"]
        rbd = t["ok_b"] if is_dir else t["accent_b"]
        rpill, rpw = status_pill(f"rp_{sid}", route_lbl, cw - 11 - 34, 12.5,
                                 rbg, rfg, rbd, size=9.5, px=6, h=17, r=5, weight=600)

        if kind == "warn":
            c_border = t["warn_b"]
            val_col = t["warn"]
            http_col = t["warn"]
            bar_col = t["warn"]
        elif kind == "danger":
            c_border = t["danger_b"]
            val_col = t["danger"]
            http_col = t["danger"]
            bar_col = t["danger"]
        else:
            c_border = t["card_b"]
            val_col = t["ok"]
            http_col = t["muted"]
            bar_col = t["ok"]

        is_long_val = (len(val_txt) > 8)
        bar_w = 56 if is_long_val else 64
        val_x = 72 if is_long_val else 80
        val_w = 76 if is_long_val else 68
        val_sz = 10.5 if is_long_val else 12

        kids.append(rect(f"site_{sid}", px_c, py_c, cw, ch, fill=t["card"], stroke=c_border,
                         sw=1.2 if kind != "ok" else 1, r=12, children=[
            site_badge(f"sb_{sid}", sid, 11, 10, t, size=24),
            txt("sn", sname, 41, 13, size=12, color=t["text"], weight=700, w=72),
            rpill,
            txt("host", host, 11, 41, size=10.5, color=t["muted"], family=FONT_UI, w=137),
            txt("http", http_txt, 11, 59, size=9.5, color=http_col, family=FONT_MONO),
            rect("ltrk", 11, 86, bar_w, 4.5, fill=t["subtle"], r=2.25, children=[
                rect("lfil", 0, 0, min(bar_fill, bar_w), 4.5, fill=bar_col, r=2.25)
            ]),
            txt("val", val_txt, val_x, 79.5 if not is_long_val else 80.5,
                size=val_sz, color=val_col, weight=700, family=FONT_UI, w=val_w, align="right"),
        ]))

    # Bottom dock: search bar + blue 全部测速 FAB
    bar = [
        rect("search_sites", 16, 12, 200, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
            ic_search(12, 14, t["muted"]),
            txt("ph", "搜索网站或域名", 34, 14, size=11.5, color=t["muted"]),
        ]),
        rect("fab_probe_all", 224, 12, 120, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(59, 130, 246, 0.34)", dy=6, blur=16), children=[
            ic_bolt(18, 14, "#FFFFFF"),
            txt("t", "全部测速", 40, 13.5, size=12.5, color="#FFFFFF", weight=700),
        ]),
    ]
    return build_subpage_screen(name, ox, oy, t, title="诊断与日志",
                                right_badge_txt="32 站点",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=68,
                                badge_dot_color=t["accent"])


# ---------------------------------------------------------------------------
# ANDR-19: 多订阅模式与健康监测二级页 (Light — Phase B/C Parity)
# ---------------------------------------------------------------------------

def _role_strip_3(name, x, y, active_role, t):
    """3-role subscription strip: [主力 | 备用 | 停用]."""
    opts = [("主力", "primary", 38), ("备用", "backup", 38), ("停用", "disabled", 38)]
    pad = 2
    h = 26
    kids = []
    cx = pad
    for lbl, key, iw in opts:
        is_act = (key == active_role)
        if is_act and key == "primary":
            bg, bd, fg, wt = t["accent"], None, t["on_accent"], 700
        elif is_act and key == "backup":
            bg, bd, fg, wt = t["accent_soft"], t["accent_b"], t["accent"], 700
        elif is_act and key == "disabled":
            bg, bd, fg, wt = t["card"], t["card_b"], t["sec"], 600
        else:
            bg, bd, fg, wt = "none", None, t["muted"], 400
        kids.append(rect(f"rl_{key}", cx, pad, iw, h - pad * 2, fill=bg, stroke=bd, r=5, children=[
            txt("t", lbl, 0, 3.5, size=10.5, color=fg, weight=wt, w=iw, align="center")
        ]))
        cx += iw
    return rect(name, x, y, cx + pad, h, fill=t["subtle"], stroke=t["card_b"], r=7, children=kids)


def phone_19_profiles_fusion_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    kids = []

    # Card 1: 主力机场 · IEPL (amber warning — 余 3.2 GB, 主力 active)
    b1, _ = status_pill("b1", "余 3.2 GB", 128, 12, t["warn_bg"], t["warn"], t["warn_b"],
                        size=10, px=7, h=19, r=5, weight=700)
    kids.append(rect("Sub_Primary_Warn", 16, 12, 328, 146,
                     fill=t["card"], stroke=t["warn_b"], sw=1.35, r=14, children=[
        txt("nm", "主力机场 · IEPL", 14, 12, size=13.5, color=t["text"], weight=700),
        b1,
        rect("btn_more1", 288, 9, 26, 26, fill=t["subtle"], r=7, children=[
            ic_more_h(5, 5, t["sec"])
        ]),
        txt("q", "96.8 / 100 GB", 14, 41, size=12, color=t["warn"], weight=700, family=FONT_UI),
        txt("meta_r", "48 节点 · 剩余 4 天", 174, 42, size=11, color=t["sec"], w=140, align="right"),
        rect("trk", 14, 65, 300, 7, fill=t["subtle"], r=3.5, children=[
            rect("fil", 0, 0, 290, 7, fill=t["warn"], r=3.5)
        ]),
        txt("sub", "更新于 18 分钟前 · 流量即将耗尽", 14, 80, size=10.5, color=t["warn"]),
        hline("d1", 14, 102, 300, t["div"]),
        txt("rl_lbl", "订阅角色", 14, 116, size=11, color=t["sec"], weight=500),
        _role_strip_3("role_1", 196, 111, "primary", t),
    ]))

    # Card 2: 备用线路 · BGP (green healthy — 健康, 备用 active)
    b2, _ = status_pill("b2", "健康", 128, 12, t["ok_bg"], t["ok"], t["ok_b"],
                        size=10, px=7, h=19, r=5, weight=700)
    kids.append(rect("Sub_Backup_Ok", 16, 168, 328, 142,
                     fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("nm", "备用线路 · BGP", 14, 12, size=13.5, color=t["text"], weight=700),
        b2,
        rect("btn_more2", 288, 9, 26, 26, fill=t["subtle"], r=7, children=[
            ic_more_h(5, 5, t["sec"])
        ]),
        txt("q", "18.4 / 200 GB", 14, 41, size=12, color=t["text"], weight=600, family=FONT_UI),
        txt("meta_r", "32 节点 · 剩余 42 天", 174, 42, size=11, color=t["sec"], w=140, align="right"),
        rect("trk", 14, 65, 300, 7, fill=t["subtle"], r=3.5, children=[
            rect("fil", 0, 0, 28, 7, fill=t["ok"], r=3.5)
        ]),
        txt("sub", "更新于 2 小时前 · 待命就绪", 14, 80, size=10.5, color=t["muted"]),
        hline("d2", 14, 100, 300, t["div"]),
        txt("rl_lbl", "订阅角色", 14, 113, size=11, color=t["sec"], weight=500),
        _role_strip_3("role_2", 196, 108, "backup", t),
    ]))

    # Card 3: 旧版订阅 (red expired — 已到期 + action chips 更换地址 / 删除)
    b3, _ = status_pill("b3", "已到期", 82, 12, t["danger_bg"], t["danger"], t["danger_b"],
                        size=10, px=7, h=19, r=5, weight=700)
    kids.append(rect("Sub_Expired", 16, 320, 328, 134,
                     fill=t["card"], stroke=t["danger_b"], sw=1.25, r=14, children=[
        txt("nm", "旧版订阅", 14, 12, size=13.5, color=t["text"], weight=700),
        b3,
        rect("btn_more3", 288, 9, 26, 26, fill=t["subtle"], r=7, children=[
            ic_more_h(5, 5, t["sec"])
        ]),
        txt("desc", "订阅已于 3 天前到期 · 节点不可用", 14, 40, size=11, color=t["danger"]),
        rect("act_url", 14, 62, 74, 26, fill=t["accent_soft"], stroke=t["accent_b"], r=13, children=[
            txt("t", "更换地址", 0, 5.5, size=11, color=t["accent"], weight=600, w=74, align="center")
        ]),
        rect("act_del", 96, 62, 54, 26, fill=t["danger_bg"], stroke=t["danger_b"], r=13, children=[
            txt("t", "删除", 0, 5.5, size=11, color=t["danger"], weight=600, w=54, align="center")
        ]),
        hline("d3", 14, 96, 300, t["div"]),
        txt("rl_lbl", "订阅角色", 14, 108, size=11, color=t["sec"], weight=500),
        _role_strip_3("role_3", 196, 103, "disabled", t),
    ]))

    # Card 4: Auto-failover & background schedule card (y=464..552, h=88)
    kids.append(rect("Auto_Failover_Card", 16, 464, 328, 88, fill=t["card"], stroke=t["card_b"],
                     r=14, children=[
        txt("l1", "主力耗尽自动切换备用", 14, 13.5, size=12, color=t["text"], weight=500),
        toggle_switch("sw_fo", 282, 13, True, t),
        hline("d1", 14, 44, 300, t["div"]),
        txt("l2", "后台定时刷新", 14, 57.5, size=12, color=t["text"], weight=500),
        txt("v2", "每 12 小时 · 已开启", 158, 58.5, size=10.5, color=t["ok"], weight=600, w=116, align="right"),
        toggle_switch("sw_sched", 282, 57, True, t),
    ]))

    # Bottom dock: [扫码][链接][文件] + 全部刷新 FAB
    bar = [
        rect("btn_qr", 14, 12, 64, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
            ic_qr(8, 14, t["text"]),
            txt("t", "扫码", 28, 14, size=11.5, color=t["text"], weight=600),
        ]),
        rect("btn_url", 84, 12, 64, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
            ic_link(8, 14, t["text"]),
            txt("t", "链接", 28, 14, size=11.5, color=t["text"], weight=600),
        ]),
        rect("btn_file", 154, 12, 64, 44, fill=t["card"], stroke=t["card_b"], r=12, children=[
            ic_file(8, 14, t["text"]),
            txt("t", "文件", 28, 14, size=11.5, color=t["text"], weight=600),
        ]),
        rect("fab_refresh", 226, 12, 120, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(37, 99, 235, 0.30)", dy=6, blur=16), children=[
            ic_refresh(18, 14, "#FFFFFF"),
            txt("t", "全部刷新", 40, 13.5, size=12.5, color="#FFFFFF", weight=700),
        ]),
    ]
    return build_subpage_screen(name, ox, oy, t, title="订阅管理",
                                right_badge_txt="多订阅模式",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=68,
                                badge_dot_color=t["ok"],
                                badge_fill=t["accent_soft"],
                                badge_stroke=t["accent_b"],
                                badge_fg=t["accent"],
                                badge_dot_right=True)


# ---------------------------------------------------------------------------
# ANDR-20: 传输、端口与内核高级设置二级页 (Dark — Phase B/C Parity)
# ---------------------------------------------------------------------------

def phone_20_advanced_transport_dark(name, ox, oy, with_shadow=False):
    t = DARK
    kids = []
    cw = 328
    rh = 32

    def adv_row(rname, y, label, right_nodes, show_div=True):
        rkids = [
            txt("lbl", label, 14, 8, size=12, color=t["text"], weight=400),
            *right_nodes,
        ]
        if show_div:
            rkids.insert(0, hline("div", 14, 0, cw - 28, t["div"]))
        return rect(rname, 0, y, cw, rh, fill="none", children=rkids)

    def adv_sec(sid, cy, title, rows):
        hdr = txt(f"Sec_{sid}", title, 18, cy, size=12, color=t["text"], weight=700)
        card = rect(f"Card_{sid}", 16, cy + 17, cw, len(rows) * rh,
                    fill=t["card"], stroke=t["card_b"], r=12, children=[
            adv_row(rn, i * rh, lb, rnodes, show_div=(i > 0))
            for i, (rn, lb, rnodes) in enumerate(rows)
        ])
        return [hdr, card], 17 + len(rows) * rh

    # Group 1: 端口与局域网 (y=8..121)
    cy = 8
    s1, h1 = adv_sec("Port", cy, "端口与局域网", [
        ("r_mport", "混合端口", [
            rect("p_box", cw - 14 - 62, 5, 62, 22, fill=t["subtle"], stroke=t["card_b"], r=6, children=[
                txt("v", "7897", 0, 3.5, size=11, color=t["text"], weight=600,
                    family=FONT_MONO, w=62, align="center")
            ])
        ]),
        ("r_lan", "允许局域网共享", [toggle_switch("sw_lan", cw - 14 - 32, 7, True, t)]),
        ("r_sep", "独立 SOCKS / HTTP", [
            txt("v", "7898 · 7899", cw - 14 - 16 - 86, 8.5, size=11, color=t["sec"],
                family=FONT_UI, w=84, align="right"),
            ic_chevron_right(cw - 14 - 14, 8, t["muted"]),
        ]),
    ])
    kids.extend(s1)
    cy += h1 + 9

    # Group 2: 传输与指纹 (y=130..307)
    s2, h2 = adv_sec("Transport", cy, "传输与指纹", [
        ("r_ipv6", "IPv6 隧道", [toggle_switch("sw_ipv6", cw - 14 - 32, 7, False, t)]),
        ("r_tcp", "TCP 并发", [toggle_switch("sw_tcp", cw - 14 - 32, 7, True, t)]),
        ("r_uni", "真实延迟测试", [toggle_switch("sw_uni", cw - 14 - 32, 7, True, t)]),
        ("r_fp", "uTLS 指纹", [
            rect("fp_box", cw - 14 - 84, 5, 84, 22, fill=t["subtle"], stroke=t["card_b"], r=6, children=[
                txt("v", "chrome", 10, 3.5, size=10.5, color=t["text"], weight=600, family=FONT_MONO),
                ic_chevron_down(62, 3, t["muted"]),
            ])
        ]),
        ("r_url", "测速地址", [
            txt("v", "gstatic.com/generate_204", cw - 14 - 16 - 170, 8.5, size=10.5, color=t["muted"],
                family=FONT_MONO, w=168, align="right"),
            ic_chevron_right(cw - 14 - 14, 8, t["muted"]),
        ]),
    ])
    kids.extend(s2)
    cy += h2 + 9

    # Group 3: TUN 与内核 (y=316..461)
    stack_seg, _ = compact_seg("tun_stack", cw - 14 - 168, 4,
                               [("Mixed", 54), ("System", 56), ("gVisor", 54)],
                               0, t, h=24, size=10, accent_active=True)
    s3, h3 = adv_sec("Kernel", cy, "TUN 与内核", [
        ("r_stack", "网络栈", [stack_seg]),
        ("r_mtu", "TUN MTU", [
            rect("mtu_box", cw - 14 - 62, 5, 62, 22, fill=t["subtle"], stroke=t["card_b"], r=6, children=[
                txt("v", "9000", 0, 3.5, size=11, color=t["text"], weight=600,
                    family=FONT_MONO, w=62, align="center")
            ])
        ]),
        ("r_log", "日志级别", [
            rect("log_box", cw - 14 - 72, 5, 72, 22, fill=t["subtle"], stroke=t["card_b"], r=6, children=[
                txt("v", "Info", 12, 3.5, size=10.5, color=t["text"], weight=600, family=FONT_MONO),
                ic_chevron_down(50, 3, t["muted"]),
            ])
        ]),
        ("r_yaml", "全局 YAML 覆写", [
            txt("v", "已配置 12 行", cw - 14 - 16 - 84, 8.5, size=10.5, color=t["accent"],
                weight=600, w=82, align="right"),
            ic_chevron_right(cw - 14 - 14, 8, t["muted"]),
        ]),
    ])
    kids.extend(s3)
    cy += h3 + 9

    # Group 4: 数据库与语言 (y=470..583 <= 604)
    lang_seg, _ = compact_seg("ui_lang", cw - 14 - 134, 4,
                              [("简体中文", 68), ("English", 62)],
                              0, t, h=24, size=10, accent_active=True)
    s4, _ = adv_sec("DbLang", cy, "数据库与语言", [
        ("r_geo", "分流数据库", [
            txt("v", "2026-12-20", cw - 14 - 52 - 74, 8.5, size=10.5, color=t["muted"],
                family=FONT_UI, w=68, align="right"),
            rect("btn_geo", cw - 14 - 48, 5, 48, 22, fill=t["accent_soft"], stroke=t["accent_b"], r=6, children=[
                txt("t", "更新", 0, 3.5, size=10.5, color=t["accent"], weight=600, w=48, align="center")
            ]),
        ]),
        ("r_lang", "界面语言", [lang_seg]),
        ("r_zh", "中文术语显示", [toggle_switch("sw_zh", cw - 14 - 32, 7, True, t)]),
    ])
    kids.extend(s4)

    bar = [
        rect("btn_reset", 16, 10, 120, 44, fill=t["card"], stroke=t["card_b"], r=22, children=[
            txt("t", "恢复默认", 0, 13.5, size=12.5, color=t["sec"], weight=600, w=120, align="center")
        ]),
        rect("btn_apply", 144, 10, 200, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(59, 130, 246, 0.34)", dy=6, blur=16), children=[
            txt("t", "应用并重启内核", 0, 13.5, size=13, color="#FFFFFF", weight=700, w=200, align="center")
        ]),
    ]
    return build_subpage_screen(name, ox, oy, t, title="高级网络与内核",
                                right_badge_txt="Mihomo 1.19",
                                body_children=kids,
                                bottom_bar_children=bar,
                                with_shadow=with_shadow, bottom_h=64,
                                badge_dot_color=t["ok"])


# ---------------------------------------------------------------------------
# 5 Panoramas (1600x840) Composition
# ---------------------------------------------------------------------------

def build_showcase(name, ox, oy, builders):
    xs = (38, 426, 814, 1202)
    phones = [fn(f"{name}_P{i+1}", xs[i], 40, with_shadow=True) for i, fn in enumerate(builders)]
    return rect(name, ox, oy, SW, SH, fill="#EEF2F7", children=phones)


# ---------------------------------------------------------------------------
# Automated Quality Gates (Emoji, Jargon, Parentheses, Bounds Overflow)
# ---------------------------------------------------------------------------

def audit_tree(node, artboard_name, parent_w=None, parent_clip=False, path=""):
    errors = []
    ntype = node.get("type")
    nname = node.get("name", "?")
    cur_path = f"{path}/{nname}" if path else nname

    if ntype == "text":
        text = str(node.get("text", ""))
        if EMOJI_RE.search(text):
            errors.append(f"[{artboard_name}] Emoji detected at {cur_path}: {text!r}")
        for bad in FORBIDDEN_JARGON:
            if bad in text:
                errors.append(f"[{artboard_name}] Forbidden jargon {bad!r} at {cur_path}: {text!r}")
        if any(ch in text for ch in ("(", ")", "（", "）")):
            errors.append(f"[{artboard_name}] Parenthetical UI text at {cur_path}: {text!r}")

        if parent_w is not None and not parent_clip:
            props = node.get("props", {})
            x = node.get("x", 0)
            w = node.get("width")
            if w is not None:
                if x + w > parent_w + 2:
                    errors.append(f"[{artboard_name}] Fixed text overflow at {cur_path}: x={x}+w={w} > {parent_w}")
            else:
                est_w = visual_width(text, props.get("fontSize", 12), mono=(props.get("fontFamily") == FONT_MONO))
                if x + est_w > parent_w + 6:
                    errors.append(
                        f"[{artboard_name}] Text overflow at {cur_path}: {text!r} x={x}+est={est_w} > {parent_w}"
                    )

    if ntype in ("frame", "rectangle"):
        nw = node.get("width", 0)
        nx = node.get("x", 0)
        if parent_w is not None and not parent_clip and nx + nw > parent_w + 2:
            errors.append(f"[{artboard_name}] Box overflow at {cur_path}: x={nx}+w={nw} > {parent_w}")
        if "children" in node:
            is_clipped = bool(node.get("props", {}).get("clip", False))
            # For text bounds audit, still enforce parent frame width on direct children unless it's a scrim/bg copy
            check_clip = is_clipped and nname in ("Bg_Profiles", "Bg_Nodes")
            for ch in node["children"]:
                errors.extend(audit_tree(ch, artboard_name, parent_w=nw, parent_clip=check_clip, path=cur_path))

    return errors


# ---------------------------------------------------------------------------
# CLI Runner & Main Export Pipeline
# ---------------------------------------------------------------------------

def run_cli(cli_path: str, *args) -> str:
    res = subprocess.run([cli_path, *map(str, args)], check=False, capture_output=True,
                         encoding="utf-8", errors="replace")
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
        raise ValueError(f"Unexpected dimensions for {path}: got {pw}x{ph}, want {expected_w}x{expected_h}")


def main():
    cli_path = resolve_figcraft_cli()
    print(f"Using figcraft-cli: {cli_path}")

    pages = (
        ("01 · Android 移动端全景", (
            (build_showcase("ANDR-00A_Core_Workbench_Showcase", 0, 0, (
                phone_01_overview_light,
                phone_02_nodes_light,
                phone_03_rules_dark,
                phone_04_settings_dark,
            )), SW * 2, SH * 2),
            (build_showcase("ANDR-00B_Onboarding_Profiles_Showcase", 0, 900, (
                phone_05_oobe_welcome_light,
                phone_06_overview_alert_idle_dark,
                phone_07_profiles_light,
                phone_08_profile_import_sheet_dark,
            )), SW * 2, SH * 2),
            (build_showcase("ANDR-00C_Modules_Rules_Showcase", 0, 1800, (
                phone_09_perapp_proxy_light,
                phone_10_dns_dark,
                phone_11_sync_webdav_light,
                phone_12_rules_custom_light,
            )), SW * 2, SH * 2),
            (build_showcase("ANDR-00D_Ops_System_Showcase", 0, 2700, (
                phone_13_nodes_regionlock_dark,
                phone_14_connections_dark,
                phone_15_diagnostics_logs_light,
                phone_16_android_system_dark,
            )), SW * 2, SH * 2),
            (build_showcase("ANDR-00E_Parity_Expansion_Showcase", 0, 3600, (
                phone_17_stats_light,
                phone_18_website_probe_dark,
                phone_19_profiles_fusion_light,
                phone_20_advanced_transport_dark,
            )), SW * 2, SH * 2),
        )),
        ("02 · 核心工作台与引导订阅", (
            (phone_01_overview_light("ANDR-01_Overview_Light", 0, 0), PW * 2, PH * 2),
            (phone_02_nodes_light("ANDR-02_Nodes_Light", 420, 0), PW * 2, PH * 2),
            (phone_03_rules_dark("ANDR-03_Rules_Dark", 840, 0), PW * 2, PH * 2),
            (phone_04_settings_dark("ANDR-04_Settings_Dark", 1260, 0), PW * 2, PH * 2),
            (phone_05_oobe_welcome_light("ANDR-05_OOBE_Welcome_Light", 0, 840), PW * 2, PH * 2),
            (phone_06_overview_alert_idle_dark("ANDR-06_Overview_Alert_And_Idle_Dark", 420, 840), PW * 2, PH * 2),
            (phone_07_profiles_light("ANDR-07_Profiles_Light", 840, 840), PW * 2, PH * 2),
            (phone_08_profile_import_sheet_dark("ANDR-08_Profile_Import_Sheet_Dark", 1260, 840), PW * 2, PH * 2),
        )),
        ("03 · 独立模块与运维系统集成", (
            (phone_09_perapp_proxy_light("ANDR-09_PerApp_Proxy_Light", 0, 0), PW * 2, PH * 2),
            (phone_10_dns_dark("ANDR-10_DNS_Dark", 420, 0), PW * 2, PH * 2),
            (phone_11_sync_webdav_light("ANDR-11_Sync_WebDAV_Light", 840, 0), PW * 2, PH * 2),
            (phone_12_rules_custom_light("ANDR-12_Rules_Custom_Light", 1260, 0), PW * 2, PH * 2),
            (phone_13_nodes_regionlock_dark("ANDR-13_Nodes_RegionLock_Dark", 0, 840), PW * 2, PH * 2),
            (phone_14_connections_dark("ANDR-14_Connections_Dark", 420, 840), PW * 2, PH * 2),
            (phone_15_diagnostics_logs_light("ANDR-15_Diagnostics_Logs_Light", 840, 840), PW * 2, PH * 2),
            (phone_16_android_system_dark("ANDR-16_Android_System_Dark", 1260, 840), PW * 2, PH * 2),
        )),
        ("04 · 统计测速与高级网络", (
            (phone_17_stats_light("ANDR-17_Stats_Light", 0, 0), PW * 2, PH * 2),
            (phone_18_website_probe_dark("ANDR-18_Website_Probe_Dark", 420, 0), PW * 2, PH * 2),
            (phone_19_profiles_fusion_light("ANDR-19_Profiles_Fusion_Light", 840, 0), PW * 2, PH * 2),
            (phone_20_advanced_transport_dark("ANDR-20_Advanced_Transport_Dark", 1260, 0), PW * 2, PH * 2),
        )),
    )

    # Run automated pre-export quality gate audit on all 25 artboards
    all_errors = []
    for _, items in pages:
        for frame, _, _ in items:
            all_errors.extend(audit_tree(frame, frame["name"]))
    if all_errors:
        print("QUALITY GATE AUDIT FAILED:")
        for e in all_errors[:30]:
            print("  -", e)
        raise SystemExit(f"Aborted due to {len(all_errors)} quality gate violation(s).")
    print("Quality Gate Audit PASSED (0 emojis, 0 forbidden jargon, 0 parentheses, 0 bounds overflows).")

    commands = [{"command": "file.rename", "params": {"name": DOCUMENT.stem}}]
    for idx, (page_name, items) in enumerate(pages):
        commands.extend([
            {"command": "page.add" if idx else "page.rename", "params": {"name": page_name}},
            {"command": "page.select", "params": {"index": idx}},
            {"command": "page.setBackground", "params": {"color": "#DDE3EC"}},
        ])
        for frame, _, _ in items:
            commands.append({"command": "node.create", "params": frame})
    commands.append({"command": "page.select", "params": {"index": 0}})

    work = DESIGN_DIR / f".cclash-android-{uuid4().hex}"
    work.mkdir(parents=True, exist_ok=True)
    try:
        script_path = work / "commands.json"
        script_path.write_text(json.dumps(commands, ensure_ascii=False), encoding="utf-8")
        draft = work / DOCUMENT.name
        out = run_cli(cli_path, "run", script_path, "--out", draft)
        steps = [json.loads(line) for line in out.splitlines() if line.strip()]
        failed = [s for s in steps if not s.get("ok")]
        if failed:
            raise RuntimeError(f"FigCraft steps failed: {failed[:3]}")
        print(f"Created {DOCUMENT.name} successfully ({len(steps)} FigCraft steps ok).")

        EXPORTS.mkdir(parents=True, exist_ok=True)
        exported = []
        for page_name, items in pages:
            for frame, ew, eh in items:
                png_path = work / f"{frame['name']}.png"
                run_cli(cli_path, "export", draft, "--page", page_name, "--node", frame["name"],
                        "--scale", 2, "--format", "png", "--out", png_path)
                verify_png(png_path, ew, eh)
                exported.append((png_path, ew, eh))

        draft.replace(DOCUMENT)
        # Clean stale PNG exports so exports-android stays tidy with exact 20 artboards
        expected_names = {p.name for p, _, _ in exported}
        for old_png in EXPORTS.glob("*.png"):
            if old_png.name not in expected_names:
                old_png.unlink()
        for p, ew, eh in exported:
            dst = EXPORTS / p.name
            p.replace(dst)
            print(f"Exported: {dst} ({ew}x{eh})")
    finally:
        rmtree(work, ignore_errors=True)

    print("\n=== figcraft-cli info ===")
    print(run_cli(cli_path, "info", DOCUMENT).strip())


if __name__ == "__main__":
    main()
