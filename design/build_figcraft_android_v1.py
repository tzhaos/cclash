#!/usr/bin/env python3
"""Build cclash Android v1 (v3.8 Ergonomic One-Handed Thumb-Zone Redesign)
native editable .figcraft UI specification and export @2x PNGs via figcraft-cli.exe.

- Top zone = Read-only brand & glanceable telemetry (zero thumb stretching!)
- Bottom zone = All primary VPN toggles, mode capsules, region/category filters, and speedtest FABs!
- Zero Unicode emojis, zero parenthetical UI explanations, zero all-green status text.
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
    for ch in s:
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
    node = {"type": "text", "name": name, "x": x, "y": y, "text": s, "props": props}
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
    ty = round((h - size * 1.32) / 2)
    return rect(name, x, y, bw, h, fill=bg, stroke=border, r=r, children=[
        txt("lbl", label, 0, ty, size=size, color=fg, weight=weight, family=family, w=bw, align="center")
    ]), bw


def flag_badge(name, code, x, y, t, w=18, h=13):
    """Crisp rounded native FigCraft vector mini-flag (18x13 default, scalable to 13x9.5)."""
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
    """Compact thumb-zone region filter pill with 13x9.5 vector mini-flag."""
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


def compact_seg(name, sx, sy, items, active_idx, t, h=26, size=10.5):
    pad = 2
    kids = []
    cx = pad
    ty = round((h - pad * 2 - size * 1.32) / 2.0, 1)
    for i, (opt, iw) in enumerate(items):
        is_act = (i == active_idx)
        kids.append(rect(f"s_{i}", cx, pad, iw, h - pad * 2,
                         fill=t["card"] if is_act else "none",
                         stroke=t["card_b"] if is_act else None,
                         r=5, children=[
            txt("t", opt, 0, ty, size=size,
                color=t["text"] if is_act else t["sec"],
                weight=600 if is_act else 400, w=iw, align="center")
        ]))
        cx += iw
    tw = cx + pad
    return rect(name, sx, sy, tw, h, fill=t["subtle"], stroke=t["card_b"], r=7, children=kids), tw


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


def ic_chevron_right(x, y, c):
    return ic_box("ic_chev_r", x, y, [
        vec("v", 0, 0, "M6.2 4.5 L9.8 8 L6.2 11.5", stroke=c, sw=1.35)
    ])


def ic_chevron_down(x, y, c):
    return ic_box("ic_chev_d", x, y, [
        vec("v", 0, 0, "M4.5 6.2 L8 9.8 L11.5 6.2", stroke=c, sw=1.35)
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


# ---------------------------------------------------------------------------
# Ergonomic Phone Shell (Top = Read-Only Brand/Telemetry; Bottom = Thumb Dock)
# ---------------------------------------------------------------------------

def build_phone_screen(name, ox, oy, t, active_tab, header_badge_txt, body_children, with_shadow=False):
    # Status bar (28px)
    status_bar = rect("Status_Bar_28px", 0, 0, PW, 28, fill=t["titlebar"], children=[
        txt("clock", "09:41", 22, 7.5, size=11, color=t["text"], weight=600, family=FONT_UI),
        circle("camera_dot", 176, 10, 8, fill=t["text"], opacity=0.18 if t["name"] == "light" else 0.35),
        ic_status_vpn_key(274, 8, t["ok"]),
        ic_status_wifi(294, 8, t["sec"]),
        ic_status_battery(316, 9, t["sec"]),
    ])

    # Minimal Read-Only Top Header (48px: 28x28 Cat + cclash + v0.1.1 + passive status pill)
    bw = visual_width(header_badge_txt, 10.2, mono=False) + 28
    top_bar = rect("Top_Telemetry_Bar_48px", 0, 28, PW, 48, fill=t["titlebar"], children=[
        hline("tb_div", 0, 47, PW, t["div"]),
        ic_brand_cclash(16, 10, t, box_size=28),
        txt("brand", "cclash", 52, 8, size=15.5, color=t["text"], weight=700),
        txt("ver", "v0.1.1", 53, 28, size=10, color=t["muted"], family=FONT_UI),
        rect("passive_badge", PW - 16 - bw, 12, bw, 24, fill=t["subtle"], stroke=t["card_b"], r=12, children=[
            circle("dot", 9, 8.5, 7, fill=t["ok"]),
            txt("val", header_badge_txt, 20, 5, size=10.2, color=t["sec"], family=FONT_UI),
        ]),
    ])

    # Middle body canvas (360 x 608)
    body = rect("Body_Canvas", 0, 76, PW, 608, fill=t["canvas"], children=body_children)

    # Bottom 4-tab navigation bar (60px) + gesture pill (16px) = 76px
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


# ---------------------------------------------------------------------------
# Phone 1: 概览 (Light — Top Read-Only Telemetry + Bottom Thumb Action Dock!)
# ---------------------------------------------------------------------------

def phone_01_overview_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    kids = []

    # Upper Viewing Zone (Read-Only for Eyes): Live Traffic Sparkline Card (y=10, h=132)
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

    # Upper Viewing Zone: Active Subscription Status Card (y=152, h=62)
    ok_tag, _ = status_pill("sub_tag", "使用中", 104, 11, t["ok_bg"], t["ok"], t["ok_b"], size=10, px=6, h=18, r=5, weight=600)
    sub_card = rect("Active_Sub_Card", 16, 152, 328, 62, fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("sname", "Nebula Pro", 16, 11, size=13, color=t["text"], weight=600),
        ok_tag,
        txt("quota", "36.2 / 100 GB", 200, 12.5, size=11, color=t["sec"], family=FONT_UI, w=112, align="right"),
        rect("qtrack", 16, 42, 296, 6.5, fill=t["subtle"], r=3.25, children=[
            rect("qfill", 0, 0, 107, 6.5, fill=t["accent"], r=3.25)
        ]),
    ])
    kids.append(sub_card)

    # Lower-Middle Natural Thumb Sweep: 3x2 Tactile Policy Group Cards (y=252..470)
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

    # Primary Bottom Thumb Action Bar (y=546..594, directly above Bottom Nav!)
    # Bottom-Left: Mode capsule [规则 | 全局 | 直连] (166x48, r=24)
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

    # Bottom-Right: Prominent Primary VPN Toggle FAB Pill (152x48, r=24)
    kids.append(rect("Thumb_VPN_FAB", 192, 546, 152, 48, fill=t["ok"], r=24,
                     effects=shadow("rgba(22, 163, 74, 0.34)", dy=6, blur=18), children=[
        ic_power(34, 16, "#FFFFFF"),
        txt("lbl", "运行中", 58, 14.5, size=14, color="#FFFFFF", weight=700),
    ]))

    return build_phone_screen(name, ox, oy, t, active_tab="概览",
                              header_badge_txt="103.152.220.48",
                              body_children=kids, with_shadow=with_shadow)


# ---------------------------------------------------------------------------
# Phone 2: 节点 (Light — Scrollable Nodes on Top + Bottom Thumb Control Sheet!)
# ---------------------------------------------------------------------------

def phone_02_nodes_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    kids = []

    # 7 crisp 58px node cards starting right from top (y=10..464)
    nodes = [
        ("HK", "香港 IEPL 01", "Trojan · UDP", "22 ms", t["ok"], False, False),
        ("HK", "香港 IEPL 02", "VLESS · UDP", "24 ms", t["ok"], False, True),   # Single-node testing!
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

    # Bottom Thumb Control Sheet (y=486..608)
    sheet_kids = [hline("sdiv", 0, 0, PW, t["div"])]

    # Row 1 (y=12): Vector-flag region filter pills directly under thumb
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

    # Row 2 (y=52): Bottom-Left Group Selector Pills + Bottom-Right [⚡ 测速] Accent FAB!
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

    return build_phone_screen(name, ox, oy, t, active_tab="节点",
                              header_badge_txt="36.2 / 100 GB",
                              body_children=kids, with_shadow=with_shadow)


# ---------------------------------------------------------------------------
# Phone 3: 规则 (Dark — Scrollable Rule Packs + Bottom Thumb Pipeline Dock!)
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

    # Bottom Thumb Control Sheet (y=490..608)
    sheet_kids = [hline("sdiv", 0, 0, PW, t["div"])]

    # Row 1 (y=12): Category pills at thumb height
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

    # Row 2 (y=52): Symmetrical 3-Stage Pipeline Capsule anchored in thumb zone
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
# Phone 4: 设置 (Dark — Bottom-Weighted Reachability + Dedicated Module Entries)
# ---------------------------------------------------------------------------

def phone_04_settings_dark(name, ox, oy, with_shadow=False):
    t = DARK
    kids = []
    cw = 328
    hdr_block = 22

    # Upper subtle read-only kernel summary (pushes interactive cards into thumb zone!)
    kids.extend([
        txt("k_title", "Mihomo 1.19.36", 18, 12, size=15, color=t["text"], weight=700, family=FONT_UI),
        txt("k_sub", "端口 7897", 18, 35, size=11.5, color=t["muted"], family=FONT_UI),
    ])

    def m_row(rname, y, rh, label, right_nodes, show_div=True):
        rkids = [
            txt("lbl", label, 14, round((rh - 17) / 2.0, 1), size=12.5, color=t["text"], weight=400),
            *right_nodes,
        ]
        if show_div:
            rkids.insert(0, hline("div", 14, 0, cw - 28, t["div"]))
        return rect(rname, 0, y, cw, rh, fill="none", children=rkids)

    def m_section(sid, cy, title, rh, rows):
        hdr = txt(f"Sec_{sid}", title, 18, cy, size=13.5, color=t["text"], weight=700)
        card = rect(f"Card_{sid}", 16, cy + hdr_block, cw, len(rows) * rh,
                    fill=t["card"], stroke=t["card_b"], r=12, children=[
            m_row(rn, i * rh, rh, lb, rn_list, show_div=(i > 0))
            for i, (rn, lb, rn_list) in enumerate(rows)
        ])
        return [hdr, card], hdr_block + len(rows) * rh

    # Card 1: 独立模块 (y=64, rh=40 -> 86..206) — unified ● green dot + normal t["text"]!
    cy = 64
    s1, h1 = m_section("Modules", cy, "独立模块", 40, [
        ("r_dns", "DNS", [
            circle("d_dns", cw - 14 - 16 - 132 - 10, 16.5, 7, fill=t["ok"]),
            txt("v_dns", "阿里 DoH · Cloudflare", cw - 14 - 16 - 130, 12, size=11, color=t["text"], weight=500, w=126, align="right"),
            ic_chevron_right(cw - 14 - 14, 12, t["muted"]),
        ]),
        ("r_wd", "同步", [
            circle("d_wd", cw - 14 - 16 - 46 - 10, 16.5, 7, fill=t["ok"]),
            txt("v_wd", "已连接", cw - 14 - 16 - 44, 12, size=11.5, color=t["text"], weight=500, w=40, align="right"),
            ic_chevron_right(cw - 14 - 14, 12, t["muted"]),
        ]),
        ("r_app", "分应用", [
            txt("v_app", "黑名单 · 6", cw - 14 - 16 - 80, 12, size=11.5, color=t["sec"], w=76, align="right"),
            ic_chevron_right(cw - 14 - 14, 12, t["muted"]),
        ]),
    ])
    kids.extend(s1)
    cy += h1 + 14

    # Card 2: 路由 (y=220, rh=40 -> 242..402) — unified 156px right-aligned segmented controls!
    sticky_seg, _ = compact_seg("m_sticky", cw - 14 - 156, 7, [("关闭", 44), ("当前订阅", 58), ("跨订阅", 50)], 2, t, h=26, size=10)
    switch_seg, _ = compact_seg("m_switch", cw - 14 - 156, 7, [("故障才切", 76), ("择优自动", 76)], 0, t, h=26, size=10)
    s2, h2 = m_section("Routing", cy, "路由", 40, [
        ("r_canary", "防断网保护", [toggle_switch("sw_canary", cw - 14 - 32, 11, True, t)]),
        ("r_sticky", "固定地区", [sticky_seg]),
        ("r_switch", "地区内切换", [switch_seg]),
        ("r_sniff", "域名嗅探", [toggle_switch("sw_sniff", cw - 14 - 32, 11, True, t)]),
    ])
    kids.extend(s2)
    cy += h2 + 14

    # Card 3: 外观偏好 (y=416, rh=42 -> 438..564 <= 608) — right at bottom thumb zone!
    theme_seg, _ = compact_seg("m_theme", cw - 14 - 156, 8, [("系统", 50), ("浅色", 51), ("深色", 51)], 2, t, h=26)
    s3, _ = m_section("Prefs", cy, "外观偏好", 42, [
        ("r_theme", "深浅外观", [theme_seg]),
        ("r_sub", "定时刷新", [
            txt("val", "每 24 小时", cw - 14 - 32 - 10 - 70, 13, size=11.5, color=t["muted"], w=70, align="right"),
            toggle_switch("sw_sub", cw - 14 - 32, 12, False, t),
        ]),
        ("r_sync", "定时同步", [
            txt("val", "每 6 小时", cw - 14 - 32 - 10 - 70, 13, size=11.5, color=t["sec"], w=70, align="right"),
            toggle_switch("sw_sync", cw - 14 - 32, 12, True, t),
        ]),
    ])
    kids.extend(s3)

    return build_phone_screen(name, ox, oy, t, active_tab="设置",
                              header_badge_txt="已同步",
                              body_children=kids, with_shadow=with_shadow)


# ---------------------------------------------------------------------------
# Showcase Composition & CLI Export
# ---------------------------------------------------------------------------

def build_android_showcase():
    return rect("ANDR-00_Android_Suite_Showcase", 0, 0, SW, SH, fill="#EEF2F7", children=[
        phone_01_overview_light("Phone_Overview_Light", 36, 40, with_shadow=True),
        phone_02_nodes_light("Phone_Nodes_Light", 424, 40, with_shadow=True),
        phone_03_rules_dark("Phone_Rules_Dark", 812, 40, with_shadow=True),
        phone_04_settings_dark("Phone_Settings_Dark", 1200, 40, with_shadow=True),
    ])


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
            (build_android_showcase(), SW * 2, SH * 2),
        )),
        ("02 · Android 单屏画板", (
            (phone_01_overview_light("ANDR-01_Overview_Light", 0, 0, with_shadow=False), PW * 2, PH * 2),
            (phone_02_nodes_light("ANDR-02_Nodes_Light", 420, 0, with_shadow=False), PW * 2, PH * 2),
            (phone_03_rules_dark("ANDR-03_Rules_Dark", 840, 0, with_shadow=False), PW * 2, PH * 2),
            (phone_04_settings_dark("ANDR-04_Settings_Dark", 1260, 0, with_shadow=False), PW * 2, PH * 2),
        )),
    )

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
