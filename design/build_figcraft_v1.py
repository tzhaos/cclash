#!/usr/bin/env python3
"""Build cclash v1 native editable .figcraft UI specification (FluentLight & FluentDark,
cgui-kit SurfaceStyle::Flat aligned) and export all 11 artboards at @2x (2080x1360) via figcraft-cli.exe.

Zero Unicode emojis anywhere: all UI icons are crisp native FigCraft vector paths,
and all region markers use 2-letter Segoe UI Variable badges (HK, JP, SG, US, TW, DE).
"""

import json
import os
import re
import shutil
import struct
import subprocess
from pathlib import Path
from shutil import rmtree
from uuid import uuid4

DESIGN_DIR = Path(__file__).resolve().parent
DOCUMENT = DESIGN_DIR / "cclash_v1.figcraft"
EXPORTS = DESIGN_DIR / "exports"

FONT_UI = "Segoe UI Variable"
FONT_CJK = "Microsoft YaHei UI"
FONT_MONO = "Consolas"

W, H = 1040, 680
SB_W = 172
SB_W_COMPACT = 56
TITLE_H = 36
PAGE_HDR_H = 40
CONTENT_W = W - SB_W          # 868
CONTENT_H = H - TITLE_H       # 644
BODY_H = CONTENT_H - PAGE_HDR_H  # 604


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
    raise FileNotFoundError("figcraft-cli.exe not found in workspace tools or Program Files")


# ---------------------------------------------------------------------------
# Color Palettes (cgui-kit FluentLight & FluentDark, SurfaceStyle::Flat)
# ---------------------------------------------------------------------------

LIGHT = {
    "name": "light",
    "sidebar": "#F5F6F8",
    "titlebar": "#F5F6F8",
    "canvas": "#FAFBFD",
    "card": "#FFFFFF",
    "card_b": "#E4E7EC",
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
    "shadow_lg": "rgba(15, 23, 42, 0.16)",
    "backdrop": "rgba(15, 23, 42, 0.28)",
}

DARK = {
    "name": "dark",
    "sidebar": "#111318",
    "titlebar": "#111318",
    "canvas": "#14171E",
    "card": "#1A1E27",
    "card_b": "#282E3B",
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
    "backdrop": "rgba(0, 0, 0, 0.52)",
}


# ---------------------------------------------------------------------------
# FigCraft Node Primitives
# ---------------------------------------------------------------------------

def visual_width(s: str, size: float = 12.5, mono: bool = False) -> int:
    w = 0.0
    for ch in s:
        if ord(ch) > 0x2E7F:
            w += size * 1.04
        elif mono:
            w += size * 0.62
        elif ch in " ·.,:|!ilI()[]{}\\/\"'-":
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


def txt(name, s, x, y, size=12.5, color="#181A1F", weight=400, family=None, w=None, align="left"):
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
    node = {
        "type": "text",
        "name": name,
        "x": x,
        "y": y,
        "text": s,
        "props": props,
    }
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


def shadow(color, dy=4, blur=14):
    return [{"type": "dropShadow", "color": color, "offset": [0, dy], "radius": blur}]


def flag_badge(name, code, x, y, t, w=18, h=13):
    """Crisp rounded native FigCraft vector mini-flag (18x13 default, scalable to 15x11)."""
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
        import math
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


def region_badge(name, code, x, y, t, active=False):
    return flag_badge(name, code, x, y + 2.5, t, w=18, h=13)


def flag_filter_pill(name, code, label, x, y, active, t):
    """Region filter pill with optional 15x11 vector mini-flag (zero emoji)."""
    bg = t["accent_soft"] if active else t["card"]
    fg = t["accent"] if active else t["sec"]
    bd = t["accent"] if active else t["card_b"]
    sw = 1.25 if active else 1.0
    wt = 600 if active else 400
    if not code:
        tw = visual_width(label, 11.5)
        bw = tw + 18
        return rect(name, x, y, bw, 26, fill=bg, stroke=bd, sw=sw, r=13, children=[
            txt("lbl", label, 0, 5, size=11.5, color=fg, weight=wt, w=bw, align="center"),
        ]), bw
    tw = visual_width(label, 11.5)
    bw = 27 + tw + 9
    return rect(name, x, y, bw, 26, fill=bg, stroke=bd, sw=sw, r=13, children=[
        flag_badge("fl", code, 8, 7.5, t, w=15, h=11),
        txt("lbl", label, 27, 5, size=11.5, color=fg, weight=wt),
    ]), bw


def status_pill(name, label, x, y, bg, fg, border=None, size=11, px=8, h=22, r=6, family=FONT_UI, weight=500):
    tw = visual_width(label, size, mono=(family == FONT_MONO))
    bw = tw + px * 2
    ty = round((h - size * 1.32) / 2)
    return rect(name, x, y, bw, h, fill=bg, stroke=border, r=r, children=[
        txt("lbl", label, 0, ty, size=size, color=fg, weight=weight, family=family, w=bw, align="center")
    ]), bw


def toggle_switch(name, x, y, on, t, active_color=None):
    track_col = (active_color or t["accent"]) if on else t["switch_off"]
    kx = 15 if on else 3
    return rect(name, x, y, 30, 16, fill=track_col, r=8, children=[
        circle("knob", kx, 2, 12, fill=t["knob"])
    ])


def segmented_control(name, x, y, options, active_idx, t, h=28, item_w=52):
    pad = 3
    total_w = item_w * len(options) + pad * 2
    kids = []
    for i, opt in enumerate(options):
        ox = pad + i * item_w
        is_act = (i == active_idx)
        ty = round((h - 6 - 11.5 * 1.32) / 2)
        kids.append(rect(f"seg_{i}", ox, pad, item_w, h - pad * 2,
                         fill=t["card"] if is_act else "none",
                         stroke=t["card_b"] if is_act else None,
                         r=max(4, h // 4 - 2), children=[
            txt("t", opt, 0, ty, size=11.5, color=t["text"] if is_act else t["sec"],
                weight=600 if is_act else 400, w=item_w, align="center")
        ]))
    return rect(name, x, y, total_w, h, fill=t["subtle"], stroke=t["card_b"], r=max(6, h // 4), children=kids), total_w


# ---------------------------------------------------------------------------
# Crisp 16x16 Vector Icons (Zero Emojis!)
# ---------------------------------------------------------------------------

def ic_box(name, x, y, children, size=16):
    return rect(name, x, y, size, size, fill="none", clip=False, children=children)


def _scale_svg_path(path: str, scale: float) -> str:
    return re.sub(
        r"-?\d+(?:\.\d+)?",
        lambda m: f"{float(m.group(0)) * scale:.2f}".rstrip("0").rstrip("."),
        path,
    )


def ic_brand_cclash(x, y, t, box_size=20):
    """Scalable Clash cat brand badge (20px for OOBE bar, 32px compact rail, 36px main sidebar)."""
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


def ic_sidebar_toggle(x, y, c):
    return ic_box("ic_sidebar", x, y, [
        rect("box", 1.5, 2.5, 13, 11, fill="none", stroke=c, sw=1.3, r=2.5),
        vline("split", 5.5, 3, 10, c),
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


def ic_profiles(x, y, c):
    return ic_box("ic_profiles", x, y, [
        vec("layers", 0, 0, "M8 2.5 L14 5.5 L8 8.5 L2 5.5 Z M2 8.8 L8 11.8 L14 8.8 M2 11.8 L8 14.5 L14 11.8", stroke=c, sw=1.25)
    ])


def ic_connections(x, y, c):
    return ic_box("ic_connections", x, y, [
        vec("arrows", 0, 0, "M3 5.5 H13 M10.2 2.8 L13 5.5 L10.2 8.2 M13 10.5 H3 M5.8 7.8 L3 10.5 L5.8 13.2", stroke=c, sw=1.3)
    ])


def ic_stats(x, y, c):
    return ic_box("ic_stats", x, y, [
        vec("bars", 0, 0, "M2.4 13.2 H13.6 M4.6 13.2 V8.4 M8 13.2 V3.2 M11.4 13.2 V5.8", stroke=c, sw=1.35)
    ])


def ic_rules(x, y, c):
    return ic_box("ic_rules", x, y, [
        vec("funnel", 0, 0, "M2.5 3.5 H13.5 L9.5 8.2 V12.5 L6.5 13.8 V8.2 Z", stroke=c, sw=1.25)
    ])


def ic_logs(x, y, c):
    return ic_box("ic_logs", x, y, [
        rect("box", 2, 2.5, 12, 11, fill="none", stroke=c, sw=1.25, r=2),
        vec("lines", 0, 0, "M4.5 6 L6.8 8 L4.5 10 M8 10 H11.5", stroke=c, sw=1.25),
    ])


def ic_diagnostics(x, y, c):
    return ic_box("ic_diagnostics", x, y, [
        vec("pulse", 0, 0, "M2 8.5 H4.8 L6.6 4 L9.4 12.2 L11.2 8.5 H14", stroke=c, sw=1.35)
    ])


def ic_settings(x, y, c):
    return ic_box("ic_settings", x, y, [
        circle("outer", 2.5, 2.5, 11, stroke=c, sw=1.3),
        circle("inner", 6, 6, 4, stroke=c, sw=1.25),
    ])


def ic_dns(x, y, c):
    return ic_box("ic_dns", x, y, [
        rect("top", 2.2, 2.5, 11.6, 4.6, fill="none", stroke=c, sw=1.25, r=1.5),
        rect("bot", 2.2, 8.9, 11.6, 4.6, fill="none", stroke=c, sw=1.25, r=1.5),
        circle("d1", 4.3, 4.1, 1.5, fill=c),
        circle("d2", 4.3, 10.5, 1.5, fill=c),
        vec("l", 0, 0, "M7.5 4.8 H11.5 M7.5 11.2 H11.5", stroke=c, sw=1.15),
    ])


def ic_sync(x, y, c):
    return ic_box("ic_sync", x, y, [
        vec("a1", 0, 0, "M12.6 6.8 A4.8 4.8 0 0 0 4.4 4.8 M4.4 2.4 V5.0 H7.0", stroke=c, sw=1.25),
        vec("a2", 0, 0, "M3.4 9.2 A4.8 4.8 0 0 0 11.6 11.2 M11.6 13.6 V11.0 H9.0", stroke=c, sw=1.25),
    ])


def ic_sun_moon(t, x, y):
    c = t["sec"]
    if t["name"] == "dark":
        return ic_box("ic_sun", x, y, [
            circle("core_fill", 4.6, 4.6, 6.8, fill=c, opacity=0.14),
            circle("core_stroke", 4.6, 4.6, 6.8, fill="none", stroke=c, sw=1.35),
            vec("rays", 0, 0,
                "M8 1.55 V2.85 M8 13.15 V14.45 M1.55 8 H2.85 M13.15 8 H14.45 "
                "M3.44 3.44 L4.36 4.36 M11.64 11.64 L12.56 12.56 "
                "M12.56 3.44 L11.64 4.36 M4.36 11.64 L3.44 12.56",
                stroke=c, sw=1.35),
        ])
    return ic_box("ic_moon", x, y, [
        vec("m_fill", 0, 0, "M8.4 2.2 A3.95 3.95 0 0 0 13.8 7.6 A5.6 5.6 0 1 1 8.4 2.2 Z",
            fill=c, opacity=0.14),
        vec("m", 0, 0, "M8.4 2.2 A3.95 3.95 0 0 0 13.8 7.6 A5.6 5.6 0 1 1 8.4 2.2 Z",
            stroke=c, sw=1.35),
    ])


def ic_globe_lang(x, y, c):
    """Clean Earth / Globe language icon inside 16x16 box."""
    return ic_box("ic_globe_lang", x, y, [
        circle("ring", 2, 2, 12, stroke=c, sw=1.28),
        vec("axis", 0, 0, "M8 2.2 V13.8", stroke=c, sw=1.05),
        vec("mer", 0, 0, "M8 2.2 C5.4 4.6 5.4 11.4 8 13.8 M8 2.2 C10.6 4.6 10.6 11.4 8 13.8", stroke=c, sw=1.1),
        vec("lat", 0, 0, "M2.8 5.6 Q8 6.5 13.2 5.6 M2.8 10.4 Q8 9.5 13.2 10.4", stroke=c, sw=1.05),
    ])


def ic_bolt(x, y, c):
    return ic_box("ic_bolt", x, y, [
        vec("z", 0, 0, "M9 2 L3.8 8.8 H8 L7 14 L12.2 7.2 H8 Z", stroke=c, sw=1.3)
    ])


def ic_refresh(x, y, c):
    return ic_box("ic_refresh", x, y, [
        vec("arc", 0, 0, "M12.8 8 A4.8 4.8 0 1 1 11.4 4.6", stroke=c, sw=1.3),
        vec("arr", 0, 0, "M11.6 2.5 V5.2 H8.9", stroke=c, sw=1.3),
    ])


def ic_chevron_right(x, y, c):
    return ic_box("ic_chev_r", x, y, [
        vec("v", 0, 0, "M6.2 4.5 L9.8 8 L6.2 11.5", stroke=c, sw=1.35)
    ])


def ic_chevron_sm(x, y, c):
    return ic_box("ic_chev_sm", x, y, [
        vec("v", 0, 0, "M4.5 3.1 L7.6 6 L4.5 8.9", stroke=c, sw=1.3)
    ], size=12)


def ic_update_arrow(x, y, c):
    return ic_box("ic_upd_arr", x, y, [
        circle("ring", 1, 1, 11, fill="none", stroke=c, sw=1.25),
        vec("arr", 0, 0, "M6.5 9.2 V3.9 M4.3 6.0 L6.5 3.8 L8.7 6.0", stroke=c, sw=1.25),
    ], size=13)


def ic_restart_sm(x, y, c):
    return ic_box("ic_restart_sm", x, y, [
        vec("arc", 0, 0, "M10.4 6.5 A3.9 3.9 0 1 1 9.2 3.7", stroke=c, sw=1.25),
        vec("arr", 0, 0, "M9.4 2.1 V4.4 H7.1", stroke=c, sw=1.25),
    ], size=13)


def ic_chevron_down(x, y, c):
    return ic_box("ic_chev_d", x, y, [
        vec("v", 0, 0, "M4.5 6.2 L8 9.8 L11.5 6.2", stroke=c, sw=1.35)
    ])


def ic_search(x, y, c):
    return ic_box("ic_search", x, y, [
        circle("lens", 2.5, 2.5, 8.2, stroke=c, sw=1.3),
        vec("handle", 0, 0, "M10 10 L13.4 13.4", stroke=c, sw=1.4),
    ])


def ic_sort_up(x, y, c):
    return ic_box("ic_sort_up", x, y, [
        vec("s", 0, 0, "M5 12.5 V3.5 M2.8 5.8 L5 3.5 L7.2 5.8 M9.5 5 H13.5 M9.5 8 H12.5 M9.5 11 H11.5", stroke=c, sw=1.25)
    ])


def ic_eye_off(x, y, c):
    return ic_box("ic_hide", x, y, [
        circle("c", 2.5, 2.5, 11, stroke=c, sw=1.25),
        vec("slash", 0, 0, "M4.2 11.8 L11.8 4.2", stroke=c, sw=1.25),
    ])


def ic_plus(x, y, c):
    return ic_box("ic_plus", x, y, [
        vec("p", 0, 0, "M8 3.2 V12.8 M3.2 8 H12.8", stroke=c, sw=1.5)
    ])


def ic_more_h(x, y, c):
    return ic_box("ic_more", x, y, [
        circle("d1", 3.2, 7, 2, fill=c),
        circle("d2", 7, 7, 2, fill=c),
        circle("d3", 10.8, 7, 2, fill=c),
    ])


def ic_grip(x, y, c):
    return ic_box("ic_grip", x, y, [
        circle("g1", 5, 3.5, 1.8, fill=c),
        circle("g2", 9.2, 3.5, 1.8, fill=c),
        circle("g3", 5, 7.1, 1.8, fill=c),
        circle("g4", 9.2, 7.1, 1.8, fill=c),
        circle("g5", 5, 10.7, 1.8, fill=c),
        circle("g6", 9.2, 10.7, 1.8, fill=c),
    ])


def ic_list_view(x, y, c):
    return ic_box("ic_list", x, y, [
        vec("l", 0, 0, "M3 4.5 H13 M3 8 H13 M3 11.5 H13", stroke=c, sw=1.35)
    ])


def ic_grid_view(x, y, c):
    return ic_box("ic_grid", x, y, [
        rect("a", 2.5, 2.5, 4.5, 4.5, fill="none", stroke=c, sw=1.25, r=1),
        rect("b", 9, 2.5, 4.5, 4.5, fill="none", stroke=c, sw=1.25, r=1),
        rect("c", 2.5, 9, 4.5, 4.5, fill="none", stroke=c, sw=1.25, r=1),
        rect("d", 9, 9, 4.5, 4.5, fill="none", stroke=c, sw=1.25, r=1),
    ])


def ic_folder(x, y, c):
    return ic_box("ic_folder", x, y, [
        vec("f", 0, 0, "M2.2 4.5 C2.2 3.7 2.8 3.1 3.6 3.1 H6.4 L7.7 4.6 H12.4 C13.2 4.6 13.8 5.2 13.8 6 V11.8 C13.8 12.6 13.2 13.2 12.4 13.2 H3.6 C2.8 13.2 2.2 12.6 2.2 11.8 Z", stroke=c, sw=1.25)
    ])


def ic_close(x, y, c):
    return ic_box("ic_close", x, y, [
        vec("x", 0, 0, "M4.5 4.5 L11.5 11.5 M11.5 4.5 L4.5 11.5", stroke=c, sw=1.35)
    ])


def ic_pause(x, y, c):
    return ic_box("ic_pause", x, y, [
        vec("p", 0, 0, "M5.8 3.8 V12.2 M10.2 3.8 V12.2", stroke=c, sw=1.6)
    ])


def ic_check_circle(x, y, c):
    return ic_box("ic_check_c", x, y, [
        circle("o", 2, 2, 12, stroke=c, sw=1.35),
        vec("v", 0, 0, "M5.2 8.2 L7.2 10.2 L10.8 6", stroke=c, sw=1.45),
    ])


def ic_alert_circle(x, y, c):
    return ic_box("ic_alert_c", x, y, [
        circle("o", 2, 2, 12, stroke=c, sw=1.35),
        vec("b", 0, 0, "M8 5 V8.6 M8 10.8 V11.2", stroke=c, sw=1.5),
    ])


def ic_copy(x, y, c):
    return ic_box("ic_copy", x, y, [
        rect("f", 5.5, 5.5, 7.5, 7.8, fill="none", stroke=c, sw=1.2, r=1.5),
        vec("b", 0, 0, "M5.5 10.2 H4 C3.2 10.2 2.5 9.5 2.5 8.7 V3.8 C2.5 3 3.2 2.3 4 2.3 H9 C9.8 2.3 10.5 3 10.5 3.8 V5.5", stroke=c, sw=1.2),
    ])


def ic_shield_block(x, y, c):
    return ic_box("ic_block", x, y, [
        vec("s", 0, 0, "M8 2.2 L12.8 4.2 V7.8 C12.8 10.8 10.7 13 8 13.8 C5.3 13 3.2 10.8 3.2 7.8 V4.2 Z", stroke=c, sw=1.25),
        vec("x", 0, 0, "M6 6.2 L10 10.2 M10 6.2 L6 10.2", stroke=c, sw=1.2),
    ])


def ic_rule_packs(x, y, c):
    return ic_box("ic_rule_packs", x, y, [
        vec("cube_outer", 0, 0, "M8 2 L13.5 5 V11 L8 14 L2.5 11 V5 Z", stroke=c, sw=1.25),
        vec("cube_inner", 0, 0, "M2.5 5 L8 8 L13.5 5 M8 8 V14", stroke=c, sw=1.2),
    ])


def ic_direct(x, y, c):
    return ic_box("ic_direct", x, y, [
        vec("a", 0, 0, "M3 8 H13 M9.5 4.5 L13 8 L9.5 11.5", stroke=c, sw=1.35)
    ])


def ic_check_sm(x, y, c):
    return ic_box("ic_chk_sm", x, y, [
        vec("v", 0, 0, "M2.2 6.2 L4.8 8.8 L9.8 3.4", stroke=c, sw=1.5)
    ], size=12)


def ic_plus_sm(x, y, c):
    return ic_box("ic_pls_sm", x, y, [
        vec("p", 0, 0, "M6 2.5 V9.5 M2.5 6 H9.5", stroke=c, sw=1.4)
    ], size=12)


def ic_arrow_sm(x, y, c):
    return ic_box("ic_arr_sm", x, y, [
        vec("a", 0, 0, "M2 6 H9.5 M6.8 3.3 L9.5 6 L6.8 8.7", stroke=c, sw=1.25)
    ], size=12)


def ic_close_sm(x, y, c):
    return ic_box("ic_x_sm", x, y, [
        vec("x", 0, 0, "M3.2 3.2 L8.8 8.8 M8.8 3.2 L3.2 8.8", stroke=c, sw=1.35)
    ], size=12)


def three_state_pill(name, x, y, state, t):
    """Compact 3-state segmented control: [关 | 直连 | 代理] (96x24)."""
    opts = [
        ("关", "off", 24),
        ("直连", "direct", 34),
        ("代理", "proxy", 34),
    ]
    pad = 2
    h = 24
    inner_h = h - pad * 2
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
        kids.append(rect(f"st_{key}", cx, pad, iw, inner_h, fill=bg, stroke=bd, r=5, children=[
            txt("t", label, 0, 3, size=10.5, color=fg, weight=wt, w=iw, align="center")
        ]))
        cx += iw
    total_w = cx + pad
    return rect(name, x, y, total_w, h, fill=t["subtle"], stroke=t["card_b"], r=7, children=kids), total_w


# ---------------------------------------------------------------------------
# Shared Desktop Window Chrome (2-Mode Sidebar + 36px Back/Forward Titlebar
#                               + 40px Dedicated Top Page Heading Band)
# ---------------------------------------------------------------------------

def build_bottom_update_capsule(t, update_state, collapsed=False, sep_y=None):
    """Bottom-anchored progressive sidebar update capsule directly above bottom_sep (zero layout shift)."""
    if update_state not in ("available", "downloading", "ready"):
        return None
    sy = (H - 88) if sep_y is None else sep_y
    if collapsed:
        if update_state == "available":
            return rect("Update_Rail_Available", 8, sy - 10 - 28, 40, 28,
                        fill=t["accent_soft"], stroke=t["accent_b"], r=7, children=[
                ic_update_arrow(13.5, 7.5, t["accent"]),
            ])
        if update_state == "downloading":
            return rect("Update_Rail_Downloading", 8, sy - 10 - 36, 40, 36,
                        fill=t["accent_soft"], stroke=t["accent_b"], r=8, children=[
                txt("pct", "64%", 0, 5.5, size=10, color=t["accent"], weight=600, w=40, align="center"),
                rect("prog_track", 7, 24.5, 26, 4, fill=t["accent_b"], opacity=0.45, r=2),
                rect("prog_fill", 7, 24.5, 17, 4, fill=t["accent"], r=2),
            ])
        return rect("Update_Rail_Ready", 8, sy - 10 - 28, 40, 28,
                    fill=t["ok_bg"], stroke=t["ok_b"], r=7, children=[
            ic_restart_sm(13.5, 7.5, t["ok"]),
        ])

    if update_state == "available":
        return rect("Update_Capsule_Available", 10, sy - 10 - 28, 152, 28,
                    fill=t["accent_soft"], stroke=t["accent_b"], r=7, children=[
            ic_update_arrow(10, 7.5, t["accent"]),
            txt("lbl", "新版本 v0.1.3", 28, 6, size=11.5, color=t["accent"], weight=600),
            ic_chevron_sm(132, 8, t["accent"]),
        ])
    if update_state == "downloading":
        return rect("Update_Capsule_Downloading", 10, sy - 10 - 36, 152, 36,
                    fill=t["accent_soft"], stroke=t["accent_b"], r=8, children=[
            txt("lbl", "下载中", 10, 5.5, size=11, color=t["accent"], weight=600),
            txt("pct", "64%", 92, 5.5, size=11, color=t["accent"], weight=600, w=50, align="right"),
            rect("prog_track", 10, 24.5, 132, 4, fill=t["accent_b"], opacity=0.45, r=2),
            rect("prog_fill", 10, 24.5, 85, 4, fill=t["accent"], r=2),
        ])
    return rect("Update_Capsule_Ready", 10, sy - 10 - 28, 152, 28,
                fill=t["ok_bg"], stroke=t["ok_b"], r=7, children=[
        ic_restart_sm(10, 7.5, t["ok"]),
        txt("lbl", "重启以更新", 28, 6, size=11.5, color=t["ok"], weight=600),
        ic_chevron_sm(132, 8, t["ok"]),
    ])


def build_sidebar(t, active_nav="概览", status_state="ok", collapsed=False, update_state="idle"):
    sb_w = SB_W_COMPACT if collapsed else SB_W
    group1 = [
        ("概览", ic_overview),
        ("节点", ic_nodes),
        ("订阅", ic_profiles),
    ]
    group2 = [
        ("规则", ic_rules),
        ("DNS", ic_dns),
        ("连接", ic_connections),
        ("统计", ic_stats),
    ]
    group3 = [
        ("诊断", ic_diagnostics),
        ("日志", ic_logs),
        ("同步", ic_sync),
    ]

    dot_col = t["ok"] if status_state == "ok" else (t["warn"] if status_state == "warn" else t["danger"])

    if collapsed:
        kids = [
            vline("sidebar_div", sb_w - 1, 0, H, t["div"]),
            ic_brand_cclash(14, 14, t, box_size=28),
        ]

        def compact_nav_row(label, icon_fn, y):
            is_act = (label == active_nav)
            row_kids = []
            if is_act:
                row_kids.append(rect("indicator", 0, 8, 3, 16, fill=t["accent"], r=1.5))
            ic_col = t["accent"] if is_act else t["muted"]
            row_kids.append(icon_fn(12, 8, ic_col))
            return rect(f"nav_{label}", 8, y, 40, 32,
                        fill=t["nav_active"] if is_act else "none", r=8, children=row_kids)

        y = 58
        for label, fn in group1:
            kids.append(compact_nav_row(label, fn, y))
            y += 34
        kids.append(hline("nav_sep_1", 12, y + 4, sb_w - 24, t["div"]))
        y += 14
        for label, fn in group2:
            kids.append(compact_nav_row(label, fn, y))
            y += 34
        kids.append(hline("nav_sep_2", 12, y + 4, sb_w - 24, t["div"]))
        y += 14
        for label, fn in group3:
            kids.append(compact_nav_row(label, fn, y))
            y += 34

        cap_node = build_bottom_update_capsule(t, update_state, collapsed=True)
        if cap_node is not None:
            kids.append(cap_node)

        kids.append(hline("bottom_sep", 12, H - 88, sb_w - 24, t["div"]))
        kids.append(compact_nav_row("设置", ic_settings, H - 79))
        kids.append(rect("endpoint_pill", 8, H - 38, 40, 28, fill=t["subtle"], r=7, children=[
            circle("halo", 14, 8, 12, fill=dot_col, opacity=0.22),
            circle("dot", 16.5, 10.5, 7, fill=dot_col),
        ]))
        return rect("Sidebar_56px", 0, 0, sb_w, H, fill=t["sidebar"], children=kids)

    # Expanded 172px Sidebar — Clean Single-Row Horizontal Brand Lockup ([26x26 Cat] cclash v0.1.2)
    kids = [
        vline("sidebar_div", sb_w - 1, 0, H, t["div"]),
        ic_brand_cclash(12, 14, t, box_size=26),
        txt("brand_title", "cclash", 46, 15.5, size=15.5, color=t["text"], weight=700),
        txt("brand_ver", "v0.1.2", 98, 20.5, size=11, color=t["muted"], family=FONT_UI, weight=500),
    ]

    def nav_row(label, icon_fn, y):
        is_act = (label == active_nav)
        row_kids = []
        if is_act:
            row_kids.append(rect("indicator", 0, 8, 3, 16, fill=t["accent"], r=1.5))
        ic_col = t["accent"] if is_act else t["muted"]
        txt_col = t["text"] if is_act else t["sec"]
        row_kids.extend([
            icon_fn(12, 8, ic_col),
            txt("lbl", label, 36, 7, size=13, color=txt_col, weight=600 if is_act else 400),
        ])
        return rect(f"nav_{label}", 10, y, sb_w - 20, 32,
                    fill=t["nav_active"] if is_act else "none", r=8, children=row_kids)

    # Invariant upper nav coordinates (y=58..435 — ZERO vertical shift across all update states!)
    y = 58
    for label, fn in group1:
        kids.append(nav_row(label, fn, y))
        y += 35

    kids.append(hline("nav_sep_1", 12, 168, sb_w - 24, t["div"]))
    y = 178
    for label, fn in group2:
        kids.append(nav_row(label, fn, y))
        y += 35

    kids.append(hline("nav_sep_2", 12, 323, sb_w - 24, t["div"]))
    y = 333
    for label, fn in group3:
        kids.append(nav_row(label, fn, y))
        y += 35

    # Bottom-anchored progressive update capsule directly above bottom_sep (zero layout shift!)
    cap_node = build_bottom_update_capsule(t, update_state, collapsed=False)
    if cap_node is not None:
        kids.append(cap_node)

    # Invariant bottom pinned Settings + compact :7897 endpoint status
    kids.append(hline("bottom_sep", 12, H - 88, sb_w - 24, t["div"]))
    kids.append(nav_row("设置", ic_settings, H - 79))

    kids.append(rect("endpoint_pill", 10, H - 38, sb_w - 20, 28, fill=t["subtle"], r=7, children=[
        circle("halo", 14, 8, 12, fill=dot_col, opacity=0.22),
        circle("dot", 16.5, 10.5, 7, fill=dot_col),
        txt("port", ":7897", 36, 6, size=11.5, color=t["sec"], weight=500, family=FONT_UI),
    ]))

    return rect("Sidebar_172px", 0, 0, sb_w, H, fill=t["sidebar"], children=kids)


def build_titlebar(t, cw=CONTENT_W, sb_w=SB_W, right_extra=None):
    kids = [
        hline("title_div", 0, TITLE_H - 1, cw, t["div"]),
        # Left: Back / Forward history navigation buttons aligned on x=24 glyph plumb line
        rect("btn_nav_back", 19, 6, 26, 24, fill="none", r=6, children=[
            vec("arr_l", 0, 0, "M16.5 12 H9.5 M12.8 8.7 L9.5 12 L12.8 15.3", stroke=t["sec"], sw=1.35)
        ]),
        rect("btn_nav_fwd", 49, 6, 26, 24, fill="none", r=6, opacity=0.38, children=[
            vec("arr_r", 0, 0, "M9.5 12 H16.5 M13.2 8.7 L16.5 12 L13.2 15.3", stroke=t["sec"], sw=1.35)
        ]),
    ]
    if right_extra:
        kids.extend(right_extra)

    # Theme toggle button left of Win11 caption buttons (138px wide)
    cap_x = cw - 138
    kids.append(rect("btn_theme", cap_x - 36, 5, 28, 26, fill="none", r=6, children=[
        ic_sun_moon(t, 6, 5)
    ]))

    # Win11 caption buttons: 46x36 each (Minimize, Maximize, Close — unified 10dp optical box, sw=1.25)
    kids.extend([
        rect("win_min", cap_x, 0, 46, TITLE_H, fill="none", children=[
            vec("m", 18, 18, "M0 0 H10", stroke=t["sec"], sw=1.25)
        ]),
        rect("win_max", cap_x + 46, 0, 46, TITLE_H, fill="none", children=[
            rect("sq", 18, 13, 10, 10, fill="none", stroke=t["sec"], sw=1.25, r=1.6)
        ]),
        rect("win_close", cap_x + 92, 0, 46, TITLE_H, fill="none", children=[
            vec("x", 18.5, 13.5, "M0 0 L9 9 M9 0 L0 9", stroke=t["sec"], sw=1.25)
        ]),
    ])

    return rect("Titlebar_36px", sb_w, 0, cw, TITLE_H, fill=t["titlebar"], children=kids)


def build_window(name, x, t, active_nav, title, content_children, status_state="ok",
                 overlay_children=None, sidebar_collapsed=False, show_edge_toggle=False,
                 update_state="idle"):
    sb_w = SB_W_COMPACT if sidebar_collapsed else SB_W
    cw = W - sb_w

    page_header = rect("Page_Header_40px", 0, 0, cw, PAGE_HDR_H, fill=t["canvas"], children=[
        txt("page_heading", title, 24, 8, size=18.5, color=t["text"], weight=700),
    ])
    body_canvas = rect("Body_Canvas", 0, PAGE_HDR_H, cw, BODY_H, fill=t["canvas"], children=content_children)

    kids = [
        build_sidebar(t, active_nav=active_nav, status_state=status_state,
                      collapsed=sidebar_collapsed, update_state=update_state),
        build_titlebar(t, cw=cw, sb_w=sb_w),
        rect("Content_Canvas", sb_w, TITLE_H, cw, CONTENT_H, fill=t["canvas"],
             children=[page_header, body_canvas]),
    ]
    if show_edge_toggle:
        chev_path = "M6.5 11.5 L10.2 16 L6.5 20.5" if sidebar_collapsed else "M9.5 11.5 L5.8 16 L9.5 20.5"
        edge_toggle = rect("Sidebar_Edge_Toggle", sb_w - 8, 326, 16, 32,
                           fill=t["card"], stroke=t["accent_b"], r=8,
                           effects=shadow(t["shadow"], dy=2, blur=8), children=[
            vec("chev", 0, 0, chev_path, stroke=t["accent"], sw=1.4)
        ])
        kids.append(edge_toggle)
    if overlay_children:
        kids.extend(overlay_children)
    return rect(name, x, 0, W, H, fill=t["canvas"], stroke=t["card_b"], sw=1, r=10, children=kids)


# ---------------------------------------------------------------------------
# Shared Overview Builder (Artboards 1 & 2)
# ---------------------------------------------------------------------------

def build_overview_content(t, tun_on=False, active_group="节点选择",
                           dl_speed="4.82 MB/s", ul_speed="312 KB/s",
                           conn_cnt="14", total_traffic="1.84 GB",
                           exit_code="JP", exit_name="日本东京 01", exit_ms="38 ms", exit_ms_col=None,
                           exit_ip="103.152.220.48 · Tokyo",
                           toast_msg=None):
    if exit_ms_col is None:
        exit_ms_col = t["ok"]

    kids = []

    # 1) Top Takeover Bar Card (64px h, 820px w inside 24px padding)
    seg_node, seg_w = segmented_control("mode_seg", 820 - 16 - 162, 16, ["规则", "全局", "直连"], 0, t, h=32, item_w=52)

    tun_pill_bg = t["accent_soft"] if tun_on else t["subtle"]
    tun_pill_b = t["accent_b"] if tun_on else t["card_b"]
    tun_pill_fg = t["accent"] if tun_on else t["sec"]
    tun_x = 820 - 16 - seg_w - 12 - 86
    sys_x = tun_x - 10 - 114

    takeover_card = rect("Takeover_Bar_Card", 24, 8, 820, 64, fill=t["card"], stroke=t["card_b"], r=12, children=[
        circle("glow", 18, 22, 20, fill=t["ok"], opacity=0.18),
        circle("dot", 23.5, 27.5, 9, fill=t["ok"]),
        txt("status_title", "运行中", 46, 21, size=15, color=t["text"], weight=700),

        rect("pill_sysproxy", sys_x, 16, 114, 32, fill=t["ok_bg"], stroke=t["ok_b"], r=16, children=[
            txt("lbl", "系统代理", 12, 8, size=12, color=t["ok"], weight=600),
            toggle_switch("sw_sys", 74, 8, True, t, active_color=t["ok"]),
        ]),
        rect("pill_tun", tun_x, 16, 86, 32, fill=tun_pill_bg, stroke=tun_pill_b, r=16, children=[
            txt("lbl", "TUN", 12, 8, size=12, color=tun_pill_fg, weight=600, family=FONT_UI),
            toggle_switch("sw_tun", 46, 8, tun_on, t, active_color=t["accent"]),
        ]),
        seg_node,
    ])
    kids.append(takeover_card)

    # 2) Middle 2-Column Band (y=84, h=144, gap=14, col w=403)
    band_y = 84
    band_h = 144
    col_w = 403

    # Left Card: Live Traffic + Dual-Curve Vector Sparkline (12px extra vertical headroom)
    dl_path = "M 64 106 C 90 98, 110 82, 136 86 C 162 91, 180 62, 208 69 C 236 76, 256 94, 284 77 C 312 60, 336 66, 360 58 C 370 55, 378 56, 385 55"
    dl_fill_path = dl_path + " L 385 128 L 64 128 Z"
    ul_path = "M 64 120 C 94 119, 120 114, 152 117 C 184 119, 212 109, 246 113 C 280 116, 308 112, 342 108 C 362 106, 374 109, 385 108"

    traffic_card = rect("Live_Traffic_Card", 24, band_y, col_w, band_h, fill=t["card"], stroke=t["card_b"], r=12, children=[
        txt("dl_val", f"↓ {dl_speed}", 16, 13, size=15, color=t["accent"], weight=700, family=FONT_UI),
        txt("ul_val", f"↑ {ul_speed}", 138, 16, size=12.5, color=t["sec"], weight=500, family=FONT_UI),
        # Right metadata
        txt("conn_link", f"{conn_cnt} 连接", 322, 14, size=11.5, color=t["accent"], weight=500, w=50, align="right"),
        ic_chevron_right(373, 13, t["accent"]),
        txt("cumul", f"累计 {total_traffic}", 262, 31, size=11, color=t["muted"], family=FONT_UI, w=124, align="right"),
        # Sparkline grid & left-gutter axis ticks (zero curve overlap)
        hline("axis_top", 64, 50, 321, t["div"]),
        hline("axis_mid", 64, 89, 321, t["div"]),
        hline("axis_bot", 64, 128, 321, t["div"]),
        txt("tick_top", "15 MB/s" if tun_on else "5 MB/s", 14, 44, size=9.5, color=t["muted"], family=FONT_UI, w=44, align="right"),
        txt("tick_bot", "0", 14, 122, size=9.5, color=t["muted"], family=FONT_UI, w=44, align="right"),
        # Dual curves
        vec("dl_area", 0, 0, dl_fill_path, fill=t["accent"], opacity=0.12),
        vec("ul_line", 0, 0, ul_path, stroke=t["upload"], sw=1.35),
        vec("dl_line", 0, 0, dl_path, stroke=t["accent"], sw=1.85),
        circle("dl_tip", 381.5, 51.5, 7, fill=t["accent"], stroke=t["card"], sw=1.5),
    ])
    kids.append(traffic_card)

    # Right Card: Current Chain (2 spacious 72px rows)
    ip_w = visual_width(exit_ip, 12, mono=False)

    chain_card = rect("Current_Chain_Card", 24 + col_w + 14, band_y, col_w, band_h,
                      fill=t["card"], stroke=t["card_b"], r=12, children=[
        # Row 1 (y=0..72): Exit IP
        txt("k1", "出口地址", 16, 27, size=12.5, color=t["sec"], weight=500),
        txt("ip_val", exit_ip, col_w - 48 - ip_w, 28, size=12, color=t["text"], family=FONT_UI),
        rect("btn_ref_ip", col_w - 40, 23, 26, 26, fill=t["subtle"], r=6, children=[
            ic_refresh(5, 5, t["sec"])
        ]),

        hline("d1", 16, 72, col_w - 32, t["div"]),

        # Row 2 (y=72..144): Active Subscription
        txt("k2", "当前订阅", 16, 89, size=12.5, color=t["sec"], weight=500),
        txt("sub_name", "Nebula Pro", 114, 89, size=12.5, color=t["text"], weight=600),
        txt("sub_exp", "24 天后于 2027-01-20 到期", col_w - 48 - 156, 90, size=11, color=t["muted"], w=156, align="right"),
        rect("quota_track", 114, 117, 116, 6, fill=t["subtle"], r=3, children=[
            rect("quota_fill", 0, 0, 42, 6, fill=t["accent"], r=3)
        ]),
        txt("quota_txt", "36.2 / 100 GB", 238, 111, size=11, color=t["sec"], family=FONT_UI),
        rect("btn_ref_sub", col_w - 40, 95, 26, 26, fill=t["subtle"], r=6, children=[
            ic_refresh(5, 5, t["sec"])
        ]),
    ])
    kids.append(chain_card)

    # 3) Bottom Section: Policy Groups (3x2 grid, y=246..436 inside BODY_H=604)
    sec_y = band_y + band_h + 18
    kids.extend([
        txt("pg_title", "策略组", 24, sec_y + 4, size=13.5, color=t["text"], weight=700),
        rect("btn_test_all", 24 + 820 - 68 - 8 - 76, sec_y, 76, 28, fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_bolt(10, 6, t["accent"]),
            txt("lbl", "测速", 30, 5, size=12, color=t["text"], weight=500),
        ]),
        rect("btn_all_nodes", 24 + 820 - 68, sec_y, 68, 28, fill=t["subtle"], r=7, children=[
            txt("lbl", "全部", 14, 5, size=12, color=t["sec"], weight=500),
            ic_chevron_right(44, 6, t["muted"]),
        ]),
    ])

    groups = [
        ("节点选择", "JP", "日本东京 01", "38 ms", t["ok"], None, False),
        ("自动选择", "HK", "香港 IEPL 02", "24 ms", t["ok"], "自动", False),
        ("固定地区", "US", "美国圣何塞 01", "142 ms", t["warn"], "托管", False),
        ("AI 服务", "US", "固定地区", "142 ms", t["warn"], None, True),
        ("流媒体", "SG", "新加坡 BGP 03", "56 ms", t["ok"], None, False),
        ("GitHub", "JP", "日本大阪 02", "45 ms", t["ok"], None, False),
    ]

    grid_y = sec_y + 40
    card_w = 264
    card_h = 68
    gap_x = 14
    gap_y = 14

    for idx, (gname, code, nname, ms, mcol, tag, inline_flag) in enumerate(groups):
        row = idx // 3
        col = idx % 3
        cx = 24 + col * (card_w + gap_x)
        cy = grid_y + row * (card_h + gap_y)
        is_act = (gname == active_group)

        ckids = [
            txt("gname", gname, 14, 12, size=13, color=t["text"], weight=600),
            txt("ms", ms, card_w - 68, 13, size=11.5, color=mcol, weight=600, family=FONT_UI, w=54, align="right"),
            ic_chevron_right(card_w - 26, 40, t["accent"] if is_act else t["muted"]),
        ]
        if inline_flag:
            ref_txt = f"{nname} ·"
            ref_w = visual_width(ref_txt, 12)
            ckids.append(txt("nname", ref_txt, 14, 40, size=12, color=t["sec"], weight=400))
            ckids.append(flag_badge("reg", code, 14 + ref_w + 6, 41.5, t, w=18, h=13))
        else:
            ckids.append(flag_badge("reg", code, 14, 41.5, t, w=18, h=13))
            ckids.append(txt("nname", nname, 39, 40, size=12, color=t["sec"], weight=500 if is_act else 400))
        if tag:
            tw = visual_width(gname, 13)
            is_managed = (tag == "托管")
            ckids.append(rect("auto_tag", 14 + tw + 8, 13, 34, 18,
                              fill=t["accent_soft"] if is_managed else t["subtle"],
                              stroke=t["accent_b"] if is_managed else None,
                              r=4, children=[
                txt("t", tag, 0, 2, size=10,
                    color=t["accent"] if is_managed else t["sec"],
                    weight=600 if is_managed else 500, w=34, align="center")
            ]))

        kids.append(rect(f"pg_{idx}", cx, cy, card_w, card_h,
                         fill=t["accent_soft"] if is_act else t["card"],
                         stroke=t["accent"] if is_act else t["card_b"],
                         sw=1.4 if is_act else 1, r=11, children=ckids))

    # Optional non-intrusive bottom pill toast (Artboard 2)
    if toast_msg:
        tw = visual_width(toast_msg, 12) + 52
        tx = round((CONTENT_W - tw) / 2)
        kids.append(rect("Bottom_Toast_Pill", tx, BODY_H - 56, tw, 36,
                         fill=t["card"], stroke=t["card_b"], r=18,
                         effects=shadow(t["shadow_lg"], dy=6, blur=20), children=[
            ic_check_circle(12, 10, t["ok"]),
            txt("msg", toast_msg, 34, 9, size=12, color=t["text"], weight=500),
        ]))

    return kids


# ---------------------------------------------------------------------------
# Artboard 1 & 2
# ---------------------------------------------------------------------------

def artboard_01_overview_light(x):
    return build_window(
        "CCL-01_Overview_Light", x, LIGHT,
        active_nav="概览", title="概览",
        content_children=build_overview_content(LIGHT, tun_on=False, active_group="节点选择"),
    )


def artboard_02_overview_dark(x):
    return build_window(
        "CCL-02_Overview_Dark_Onboarding", x, DARK,
        active_nav="概览", title="概览",
        content_children=build_overview_content(
            DARK, tun_on=True, active_group="AI 服务",
            dl_speed="12.6 MB/s", ul_speed="842 KB/s",
            conn_cnt="23", total_traffic="4.18 GB",
            exit_code="US", exit_name="美国圣何塞 01", exit_ms="142 ms", exit_ms_col=DARK["warn"],
            exit_ip="45.77.182.91 · San Jose",
            toast_msg="已切换至 US 美国圣何塞 01 · 142 ms",
        ),
    )


# ---------------------------------------------------------------------------
# Artboards 3 & 20: Nodes (Expanded 3-Col vs Collapsed-Rail 4-Col + Granular Speedtest)
# ---------------------------------------------------------------------------

def build_nodes_page(frame_name, x, t, sidebar_collapsed=False):
    cw = W - (SB_W_COMPACT if sidebar_collapsed else SB_W)  # 868 or 984

    # 40px sub-toolbar with ONE single canonical [⚡ 测速] button on master 24px plumb lines
    mode_seg, _ = segmented_control("nodes_mode", 24, 6, ["规则", "全局", "直连"], 0, t, h=28, item_w=48)
    rx_test = cw - 24 - 74
    rx_hide = rx_test - 8 - 28
    rx_sort = rx_hide - 8 - 70
    search_w = 220 if sidebar_collapsed else 176
    rx_search = rx_sort - 8 - search_w

    toolbar = rect("Nodes_Toolbar_40px", 0, 0, cw, 40, fill=t["canvas"], children=[
        hline("tb_div", 0, 39, cw, t["div"]),
        mode_seg,
        rect("search_box", rx_search, 6, search_w, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_search(8, 6, t["muted"]),
            txt("ph", "搜索节点...", 28, 6, size=11.5, color=t["muted"]),
        ]),
        rect("sort_pill", rx_sort, 6, 70, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_sort_up(8, 6, t["sec"]),
            txt("lbl", "延迟", 28, 6, size=11.5, color=t["text"], weight=500),
        ]),
        rect("hide_btn", rx_hide, 6, 28, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_eye_off(6, 6, t["sec"])
        ]),
        rect("test_btn", rx_test, 6, 74, 28,
             fill=t["accent_soft"], stroke=t["accent_b"], r=7, children=[
            ic_bolt(9, 6, t["accent"]),
            txt("lbl", "测速", 29, 6, size=11.5, color=t["accent"], weight=600),
        ]),
    ])

    # Left 184px Policy Group Rail (pure group selector — zero redundant lightning icons!)
    rail_h = BODY_H - 40
    rail_groups = [
        ("节点选择", "日本东京 01", "38 ms", t["ok"], True, None),
        ("自动选择", "香港 IEPL 02", "24 ms", t["ok"], False, None),
        ("固定地区", "美国圣何塞 01", "142 ms", t["warn"], False, "托管"),
        ("AI 服务", "固定地区 · 美国", "142 ms", t["warn"], False, None),
        ("流媒体", "新加坡 BGP 03", "56 ms", t["ok"], False, None),
        ("GitHub", "日本大阪 02", "45 ms", t["ok"], False, None),
        ("电报消息", "新加坡 BGP 01", "52 ms", t["ok"], False, None),
    ]
    rail_kids = [vline("rail_div", 183, 0, rail_h, t["div"])]
    ry = 12
    for gname, node_name, ms, mcol, sel, badge_lbl in rail_groups:
        rkids = [
            txt("gn", gname, 12, 9, size=12.5, color=t["text"] if sel else t["sec"], weight=600 if sel else 500),
            txt("ms", ms, 108, 10, size=11, color=mcol, weight=600, family=FONT_UI, w=44, align="right"),
            txt("nn", node_name, 12, 29, size=11, color=t["accent"] if sel else t["muted"]),
        ]
        if badge_lbl:
            gw = visual_width(gname, 12.5)
            rkids.append(rect("mtag", 12 + gw + 5, 9, 30, 16,
                              fill=t["accent_soft"], stroke=t["accent_b"], r=4, children=[
                txt("t", badge_lbl, 0, 1.5, size=9.5, color=t["accent"], weight=600, w=30, align="center")
            ]))
        if sel:
            rkids.insert(0, rect("ind", 0, 11, 3, 28, fill=t["accent"], r=1.5))
        rail_kids.append(rect(f"rail_{gname}", 12, ry, 162, 50,
                              fill=t["nav_active"] if sel else "none", r=8, children=rkids))
        ry += 56

    rail = rect("Policy_Group_Rail_184px", 0, 40, 184, rail_h, fill=t["sidebar"], children=rail_kids)

    # Right Node Canvas (684px wide for 3-col, 800px wide for 4-col!)
    rc_w = cw - 184
    rc_kids = []
    filters = [
        (None, "全部 38", True), ("HK", "香港 10", False), ("JP", "日本 8", False),
        ("SG", "新加坡 6", False), ("TW", "台湾 2", False), ("US", "美国 8", False), ("DE", "德国 4", False),
    ]
    fx = 16
    for fcode, label, active in filters:
        pill, pw = flag_filter_pill(f"flt_{fcode or 'ALL'}", fcode, label, fx, 12, active, t)
        rc_kids.append(pill)
        fx += pw + 6

    nodes = [
        ("HK", "香港 IEPL 01", "Trojan · UDP", "22 ms", t["ok"], False),
        ("HK", "香港 IEPL 02", "VLESS · UDP", "24 ms", t["ok"], False),
        ("HK", "香港 BGP 03", "Hysteria2 · UDP", "29 ms", t["ok"], False),
        ("JP", "日本东京 01", "VLESS · UDP", "38 ms", t["ok"], True),
        ("JP", "日本东京 02", "Trojan · UDP", "41 ms", t["ok"], False),
        ("JP", "日本大阪 02", "Hysteria2 · UDP", "45 ms", t["ok"], False),
        ("SG", "新加坡 BGP 01", "VLESS · UDP", "52 ms", t["ok"], False),
        ("SG", "新加坡 BGP 03", "Trojan · UDP", "56 ms", t["ok"], False),
        ("TW", "台湾台北 01", "VLESS · UDP", "48 ms", t["ok"], False),
        ("HK", "香港家宽 04", "Trojan · UDP", "35 ms", t["ok"], False),
        ("JP", "日本东京 03", "SS · UDP", "62 ms", t["ok"], False),
        ("SG", "新加坡 IEPL 02", "Hysteria2 · UDP", "58 ms", t["ok"], False),
        ("US", "美国圣何塞 01", "VLESS · UDP", "142 ms", t["warn"], False),
        ("US", "美国西雅图 02", "Trojan · UDP", "156 ms", t["warn"], False),
        ("US", "美国洛杉矶 01", "Hysteria2 · UDP", "168 ms", t["warn"], False),
        ("DE", "德国法兰克福 01", "VLESS · UDP", "184 ms", t["warn"], False),
        ("DE", "德国法兰克福 02", "Trojan · UDP", "192 ms", t["warn"], False),
        ("US", "美国芝加哥 04", "VLESS · UDP", "215 ms", t["warn"], False),
        ("JP", "日本东京 04", "Trojan · UDP", "超时", t["danger"], False),
        ("HK", "香港备用 09", "SS · UDP", "44 ms", t["ok"], False),
        ("SG", "新加坡原生 04", "VLESS · UDP", "61 ms", t["ok"], False),
    ]
    if sidebar_collapsed:
        nodes.extend([
            ("JP", "日本大阪 03", "VLESS · UDP", "49 ms", t["ok"], False),
            ("TW", "台湾台北 02", "Trojan · UDP", "53 ms", t["ok"], False),
            ("US", "美国纽约 01", "Hysteria2 · UDP", "198 ms", t["warn"], False),
        ])

    cols = 4 if sidebar_collapsed else 3
    nw = 184 if sidebar_collapsed else 208
    ngap_x = 8 if sidebar_collapsed else 10
    nh = 52
    ngap_y = 9
    start_y = 48

    for idx, (code, nname, proto, ms, mcol, sel) in enumerate(nodes):
        row = idx // cols
        col = idx % cols
        nx = 16 + col * (nw + ngap_x)
        ny = start_y + row * (nh + ngap_y)
        is_to = (ms == "超时")
        is_testing = (sidebar_collapsed and idx == 1)  # 香港 IEPL 02 single-node testing state!

        nkids = [
            flag_badge("reg", code, 10, 11.5, t, w=18, h=13),
            txt("nm", nname, 34, 10, size=11.8 if sidebar_collapsed else 12,
                color=t["muted"] if is_to else t["text"], weight=600 if sel else 500),
            txt("pr", proto, 10, 32, size=9.8 if sidebar_collapsed else 10, color=t["muted"], family=FONT_UI),
        ]
        if is_testing:
            nkids.append(rect("btn_ping_testing", nw - 60, 27, 52, 20,
                              fill=t["accent_soft"], stroke=t["accent_b"], r=5, children=[
                txt("st", "测速中", 0, 3, size=10, color=t["accent"], weight=600, w=52, align="center"),
            ]))
        else:
            pill_w = 52 if sidebar_collapsed else 56
            nkids.append(rect("btn_ping_node", nw - pill_w - 8, 27, pill_w, 20,
                              fill=t["subtle"], r=5, children=[
                txt("ms", ms, 0, 2.5, size=10.5, color=mcol, weight=600,
                    family=FONT_UI, w=pill_w, align="center")
            ]))
        if sel:
            nkids.append(circle("sel_dot", nw - 16, 13, 6, fill=t["accent"]))

        c_fill = t["accent_soft"] if sel else t["card"]
        c_stroke = t["accent"] if sel else (t["accent_b"] if is_testing else t["card_b"])
        c_sw = 1.4 if sel else (1.2 if is_testing else 1)
        rc_kids.append(rect(f"node_{idx}", nx, ny, nw, nh,
                            fill=c_fill, stroke=c_stroke, sw=c_sw, r=9, children=nkids))

    right_canvas = rect("Node_Grid_Canvas", 184, 40, rc_w, rail_h, fill=t["canvas"], children=rc_kids)
    return build_window(frame_name, x, t, active_nav="节点", title="节点",
                        content_children=[toolbar, rail, right_canvas],
                        sidebar_collapsed=sidebar_collapsed, show_edge_toggle=True)


def artboard_03_nodes_light(x):
    return build_nodes_page("CCL-03_Nodes_Light", x, LIGHT, sidebar_collapsed=False)


def artboard_20_nodes_collapsed_light(x):
    return build_nodes_page("CCL-20_Nodes_CollapsedRail_Light", x, LIGHT, sidebar_collapsed=True)


# ---------------------------------------------------------------------------
# Artboard 26: Nodes — Dual-Entry Sticky Region Lock & Cross-Sub Pool (Dark)
# ---------------------------------------------------------------------------

def artboard_26_nodes_region_lock_dark(x):
    t = DARK
    cw = CONTENT_W

    mode_seg, _ = segmented_control("nodes_mode", 24, 6, ["规则", "全局", "直连"], 0, t, h=28, item_w=48)
    rx_test = cw - 24 - 74
    rx_hide = rx_test - 8 - 28
    rx_sort = rx_hide - 8 - 70
    search_w = 176
    rx_search = rx_sort - 8 - search_w

    toolbar = rect("Nodes_Toolbar_40px", 0, 0, cw, 40, fill=t["canvas"], children=[
        hline("tb_div", 0, 39, cw, t["div"]),
        mode_seg,
        rect("search_box", rx_search, 6, search_w, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_search(8, 6, t["muted"]),
            txt("ph", "搜索节点...", 28, 6, size=11.5, color=t["muted"]),
        ]),
        rect("sort_pill", rx_sort, 6, 70, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_sort_up(8, 6, t["sec"]),
            txt("lbl", "延迟", 28, 6, size=11.5, color=t["text"], weight=500),
        ]),
        rect("hide_btn", rx_hide, 6, 28, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_eye_off(6, 6, t["sec"])
        ]),
        rect("test_btn", rx_test, 6, 74, 28,
             fill=t["accent_soft"], stroke=t["accent_b"], r=7, children=[
            ic_bolt(9, 6, t["accent"]),
            txt("lbl", "测速", 29, 6, size=11.5, color=t["accent"], weight=600),
        ]),
    ])

    rail_h = BODY_H - 40
    rail_groups = [
        ("节点选择", "JP", "已锁日本 · 东京 01", "38 ms", t["ok"], False, None),
        ("自动选择", None, "香港 IEPL 02", "24 ms", t["ok"], False, None),
        ("固定地区", "US", "美国 · 跨订阅", "142 ms", t["warn"], True, "托管"),
        ("AI 服务", None, "固定地区 · 美国", "142 ms", t["warn"], False, None),
        ("流媒体", None, "新加坡 BGP 03", "56 ms", t["ok"], False, None),
        ("GitHub", None, "日本大阪 02", "45 ms", t["ok"], False, None),
        ("电报消息", None, "新加坡 BGP 01", "52 ms", t["ok"], False, None),
    ]
    rail_kids = [vline("rail_div", 183, 0, rail_h, t["div"])]
    ry = 12
    for gname, fcode, sub_txt, ms, mcol, sel, badge_lbl in rail_groups:
        rkids = [
            txt("gn", gname, 12, 9, size=12.5, color=t["text"] if sel else t["sec"], weight=600 if sel else 500),
            txt("ms", ms, 108, 10, size=11, color=mcol, weight=600, family=FONT_UI, w=44, align="right"),
        ]
        if fcode:
            rkids.append(flag_badge("rf", fcode, 12, 31, t, w=14, h=10))
            rkids.append(txt("nn", sub_txt, 30, 29, size=10.5, color=t["accent"] if sel else t["sec"]))
        else:
            rkids.append(txt("nn", sub_txt, 12, 29, size=11, color=t["accent"] if sel else t["muted"]))
        if badge_lbl:
            gw = visual_width(gname, 12.5)
            rkids.append(rect("mtag", 12 + gw + 5, 9, 30, 16,
                              fill=t["accent_soft"], stroke=t["accent_b"], r=4, children=[
                txt("t", badge_lbl, 0, 1.5, size=9.5, color=t["accent"], weight=600, w=30, align="center")
            ]))
        if sel:
            rkids.insert(0, rect("ind", 0, 11, 3, 28, fill=t["accent"], r=1.5))
        rail_kids.append(rect(f"rail_{gname}", 12, ry, 162, 50,
                              fill=t["nav_active"] if sel else "none", r=8, children=rkids))
        ry += 56

    rail = rect("Policy_Group_Rail_184px", 0, 40, 184, rail_h, fill=t["sidebar"], children=rail_kids)

    # Right Canvas: Region Lock Bar + 6 Pooled US Nodes (4 primary + 2 backup sub)
    rc_w = cw - 184  # 684
    rc_kids = [
        txt("lock_lbl", "锁定地区", 16, 17, size=11.5, color=t["sec"], weight=600),
    ]
    lock_regions = [
        ("US", "美国 6", True),
        ("JP", "日本 8", False),
        ("SG", "新加坡 6", False),
        ("TW", "台湾 2", False),
        ("DE", "德国 4", False),
        ("HK", "香港 10", False),
    ]
    fx = 70
    for fcode, flbl, is_act in lock_regions:
        pill, pw = flag_filter_pill(f"lock_{fcode}", fcode, flbl, fx, 12, is_act, t)
        rc_kids.append(pill)
        fx += pw + 5

    guard_txt = "跨订阅守护 · 2 订阅"
    gw_p = visual_width(guard_txt, 10.5) + 14
    rc_kids.append(rect("guard_status", rc_w - 16 - gw_p, 14, gw_p, 22,
                        fill=t["ok_bg"], stroke=t["ok_b"], r=6, children=[
        txt("lbl", guard_txt, 0, 4, size=10.5, color=t["ok"], weight=600, w=gw_p, align="center")
    ]))

    us_nodes = [
        ("US", "美国圣何塞 01", "VLESS · UDP", "142 ms", t["warn"], True, None),
        ("US", "美国西雅图 02", "Trojan · UDP", "156 ms", t["warn"], False, None),
        ("US", "美国洛杉矶 01", "Hysteria2 · UDP", "168 ms", t["warn"], False, None),
        ("US", "美国芝加哥 04", "VLESS · UDP", "215 ms", t["warn"], False, None),
        ("US", "美国达拉斯 01", "VLESS · UDP", "174 ms", t["warn"], False, "备用订阅"),
        ("US", "美国硅谷 02", "Hysteria2 · UDP", "149 ms", t["warn"], False, "备用订阅"),
    ]
    cols = 3
    nw, nh = 208, 56
    ngap_x, ngap_y = 10, 10
    start_y = 52

    for idx, (code, nname, proto, ms, mcol, sel, sub_tag) in enumerate(us_nodes):
        row = idx // cols
        col = idx % cols
        nx = 16 + col * (nw + ngap_x)
        ny = start_y + row * (nh + ngap_y)
        nkids = [
            flag_badge("reg", code, 10, 12, t, w=18, h=13),
            txt("nm", nname, 34, 10.5, size=12, color=t["text"], weight=600 if sel else 500),
            txt("pr", proto, 10, 34, size=10, color=t["muted"], family=FONT_UI),
            rect("btn_ping_node", nw - 54 - 8, 29, 54, 20, fill=t["subtle"], r=5, children=[
                txt("ms", ms, 0, 2.5, size=10.5, color=mcol, weight=600, family=FONT_UI, w=54, align="center")
            ]),
        ]
        if sub_tag:
            pw_t = visual_width(proto, 10)
            nkids.append(rect("sub_badge", 10 + pw_t + 6, 32, 46, 16,
                              fill=t["accent_soft"], stroke=t["accent_b"], r=4, children=[
                txt("t", sub_tag, 0, 1.5, size=9.5, color=t["accent"], weight=600, w=46, align="center")
            ]))
        if sel:
            nkids.append(circle("sel_dot", nw - 16, 13.5, 6, fill=t["accent"]))

        rc_kids.append(rect(f"us_node_{idx}", nx, ny, nw, nh,
                            fill=t["accent_soft"] if sel else t["card"],
                            stroke=t["accent"] if sel else t["card_b"],
                            sw=1.4 if sel else 1.0, r=9, children=nkids))

    right_canvas = rect("Node_Lock_Canvas", 184, 40, rc_w, rail_h, fill=t["canvas"], children=rc_kids)
    return build_window("CCL-26_Nodes_RegionLock_Dark", x, t, active_nav="节点", title="节点",
                        content_children=[toolbar, rail, right_canvas],
                        sidebar_collapsed=False, show_edge_toggle=True)


# ---------------------------------------------------------------------------
# Artboard 4: Profiles & Import Modal (Light)
# ---------------------------------------------------------------------------

def artboard_04_profiles_light(x):
    t = LIGHT
    mode_seg, _ = segmented_control("prof_fusion_mode", 24, 6, ["单订阅", "多订阅"], 1, t, h=28, item_w=66)
    toolbar = rect("Profiles_Toolbar_40px", 0, 0, CONTENT_W, 40, fill=t["canvas"], children=[
        hline("tb_div", 0, 39, CONTENT_W, t["div"]),
        mode_seg,
        # Right actions: [更新全部] [+ 导入] [List | Grid]
        rect("btn_update_all", CONTENT_W - 24 - 64 - 8 - 76 - 8 - 88, 6, 88, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_refresh(10, 6, t["sec"]),
            txt("lbl", "更新全部", 30, 5, size=12, color=t["text"], weight=500),
        ]),
        rect("btn_import", CONTENT_W - 24 - 64 - 8 - 76, 6, 76, 28, fill=t["accent"], r=7, children=[
            ic_plus(9, 6, "#FFFFFF"),
            txt("lbl", "导入", 29, 5, size=12, color="#FFFFFF", weight=600),
        ]),
        rect("view_toggle", CONTENT_W - 24 - 64, 6, 64, 28, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            rect("v_list", 3, 3, 28, 22, fill=t["card"], stroke=t["card_b"], r=5, children=[
                ic_list_view(6, 3, t["text"])
            ]),
            ic_grid_view(39, 6, t["muted"]),
        ]),
    ])

    def profile_role_seg(name, rx, ry, role):
        opts = [("主力", "primary"), ("备用", "backup"), ("停用", "off")]
        pad = 2
        iw = 36
        h = 24
        kids = []
        cx = pad
        for lbl, key in opts:
            is_act = (key == role)
            if is_act and key == "primary":
                bg, bd, fg, wt = t["accent"], None, t["on_accent"], 600
            elif is_act and key == "backup":
                bg, bd, fg, wt = t["warn_bg"], t["warn_b"], t["warn"], 600
            elif is_act and key == "off":
                bg, bd, fg, wt = t["card"], t["card_b"], t["sec"], 600
            else:
                bg, bd, fg, wt = "none", None, t["muted"], 400
            kids.append(rect(f"r_{key}", cx, pad, iw, h - pad * 2, fill=bg, stroke=bd, r=4.5, children=[
                txt("t", lbl, 0, 3, size=10.5, color=fg, weight=wt, w=iw, align="center")
            ]))
            cx += iw
        return rect(name, rx, ry, cx + pad, h, fill=t["subtle"], stroke=t["card_b"], r=6, children=kids)

    profiles = [
        # (name, active, health, role, meta, pct, quota)
        # health: "ok" | "low" | "invalid"
        ("Nebula Pro", True, "ok", "primary", "36 节点 · 12 分钟前更新 · 24 天后于 2027-01-20 到期", 0.36, "36.2 / 100 GB"),
        ("Sakura Edge", False, "low", "backup", "22 节点 · 45 分钟前更新 · 11 天后于 2027-01-07 到期", 0.968, "96.8 / 100 GB"),
        ("Legacy Airport", False, "invalid", "off", "无法连接，请更换地址", None, None),
        ("Academic Relay", False, "ok", "primary", "28 节点 · 2 小时前更新 · 89 天后于 2027-03-26 到期", 0.14, "28.0 / 200 GB"),
    ]

    list_kids = [toolbar]
    py = 52
    card_h = 68
    for idx, (pname, active, health, role, meta, pct, quota) in enumerate(profiles):
        is_inv = (health == "invalid")
        is_low = (health == "low")
        pkids = [
            ic_grip(12, 26, t["muted"]),
            txt("pname", pname, 36, 12, size=14, color=t["text"], weight=600),
            txt("meta", meta, 36, 37, size=11.5, color=t["danger"] if is_inv else t["muted"]),
        ]
        tag_x = 36 + visual_width(pname, 14) + 10
        if active:
            pkids.insert(0, rect("act_bar", 0, 12, 3, 44, fill=t["accent"], r=1.5))
            tag_node, _ = status_pill("act_tag", "使用中", tag_x, 12,
                                      t["ok_bg"], t["ok"], t["ok_b"], size=10.5, px=7, h=20, r=5, weight=600)
            pkids.append(tag_node)
        elif is_low:
            tag_node, _ = status_pill("low_tag", "余 3.2 GB", tag_x, 12,
                                      t["warn_bg"], t["warn"], t["warn_b"], size=10.5, px=7, h=20, r=5, weight=600)
            pkids.append(tag_node)
        elif is_inv:
            pkids.insert(0, rect("err_bar", 0, 12, 3, 44, fill=t["danger"], r=1.5))
            tag_node, _ = status_pill("inv_tag", "地址失效", tag_x, 12,
                                      t["danger_bg"], t["danger"], t["danger_b"], size=10.5, px=7, h=20, r=5, weight=600)
            pkids.append(tag_node)

        # Structured 3-way fusion role column aligned at x=384 across all cards (zero overlap with expiry meta)
        pkids.append(profile_role_seg(f"role_seg_{idx}", 384, 22, role))

        if pct is not None:
            bar_col = t["warn"] if is_low else t["accent"]
            q_col = t["warn"] if is_low else t["sec"]
            pkids.extend([
                rect("qtrack", 512, 31, 108, 6, fill=t["subtle"], r=3, children=[
                    rect("qfill", 0, 0, round(108 * pct), 6, fill=bar_col, r=3)
                ]),
                txt("qval", quota, 632, 26, size=11.5, color=q_col, weight=600 if is_low else 400, family=FONT_UI),
            ])
        elif is_inv:
            # 1-click rescue action for rotated/invalid airport subscription URL
            pkids.append(rect("btn_change_url", 820 - 76 - 8 - 72, 20, 72, 28,
                              fill=t["accent_soft"], stroke=t["accent_b"], r=7, children=[
                txt("t", "更换地址", 0, 6, size=11.5, color=t["accent"], weight=600, w=72, align="center")
            ]))

        pkids.append(rect("btn_ref", 820 - 76, 20, 28, 28, fill=t["subtle"], r=7, children=[
            ic_refresh(6, 6, t["sec"])
        ]))
        pkids.append(rect("btn_more", 820 - 40, 20, 28, 28, fill=t["subtle"], r=7, children=[
            ic_more_h(6, 6, t["sec"])
        ]))

        card_stroke = t["accent"] if active else (t["danger_b"] if is_inv else t["card_b"])
        card_sw = 1.3 if (active or is_inv) else 1
        list_kids.append(rect(f"profile_{idx}", 24, py, 820, card_h,
                              fill=t["card"],
                              stroke=card_stroke,
                              sw=card_sw, r=12, children=pkids))
        py += card_h + 10

    # Centered draggable floating window over main content pane (zero backdrop dimming)
    # Post-Consent Authorized Result State for External Clash Import
    mw = 436
    mh = 344
    mx = SB_W + round((CONTENT_W - mw) / 2)
    my = round((H - mh) / 2)

    ext_rows = [
        ("GeekCloud", "Clash Nyanpasu", "28 节点", True, False),
        ("FlClash Transit", "FlClash", "16 节点", True, False),
        ("Nebula Pro", "Clash Verge Rev", "已存在", False, True),
    ]
    ext_kids = []
    for idx, (ename, esrc, emeta, checked, exists) in enumerate(ext_rows):
        ry = idx * 52
        rkids = []
        if idx > 0:
            rkids.append(hline("div", 12, 0, 372, t["div"]))
        if checked:
            rkids.append(rect("chk", 12, 17, 18, 18, fill=t["accent"], r=4.5, children=[
                vec("v", 0, 0, "M4.5 9.2 L7.6 12.2 L13.6 6", stroke="#FFFFFF", sw=1.7)
            ]))
        else:
            rkids.append(rect("chk", 12, 17, 18, 18, fill=t["card"], stroke=t["card_b"], r=4.5))
        rkids.append(txt("name", ename, 40, 8, size=12.5, color=t["text"], weight=600))
        sp_bg = t["subtle"] if exists else t["accent_soft"]
        sp_fg = t["muted"] if exists else t["accent"]
        sp_bd = t["card_b"] if exists else t["accent_b"]
        sp_node, _ = status_pill("src_pill", esrc, 40, 28, sp_bg, sp_fg, sp_bd,
                                 size=10, px=6, h=17, r=4.5, weight=500)
        rkids.append(sp_node)
        rkids.append(txt("meta", emeta, 396 - 14 - 72, 18, size=11,
                         color=t["muted"] if exists else t["sec"], w=72, align="right"))
        ext_kids.append(rect(f"ext_row_{idx}", 0, ry, 396, 52, fill="none",
                             opacity=0.65 if exists else None, children=rkids))

    modal_overlay = [
        rect("Import_Subscription_Float", mx, my, mw, mh, fill=t["card"], stroke=t["accent_b"],
             sw=1.25, r=12, effects=shadow(t["shadow_lg"], dy=12, blur=30), children=[
            # Distinct draggable title header bar (38px)
            rect("float_hdr", 0, 0, mw, 38, fill=t["sidebar"], children=[
                hline("hdr_div", 0, 37, mw, t["div"]),
                ic_grip(18, 11, t["muted"]),
                txt("m_title", "导入订阅", 38, 9, size=13.5, color=t["text"], weight=700),
                rect("m_close", mw - 38, 6, 26, 26, fill="none", r=6, children=[
                    ic_close(5, 5, t["muted"])
                ]),
            ]),
            # Mode segmented bar: [链接与本地 | 其他 Clash 软件] (tab 1 active)
            rect("import_mode_seg", 20, 50, 396, 30, fill=t["subtle"], stroke=t["card_b"], r=7.5, children=[
                rect("tab_0", 3, 3, 195, 24, fill="none", r=5.5, children=[
                    txt("t", "链接与本地", 0, 4, size=11.5, color=t["sec"], weight=400, w=195, align="center")
                ]),
                rect("tab_1", 198, 3, 195, 24, fill=t["card"], stroke=t["card_b"], r=5.5, children=[
                    txt("t", "其他 Clash 软件", 0, 4, size=11.5, color=t["text"], weight=600, w=195, align="center")
                ]),
            ]),
            # Concise status row (y=86, 18px)
            txt("auth_status", "本机配置", 22, 87, size=11, color=t["muted"]),
            txt("btn_rescan", "重新查找", mw - 22 - 64, 87, size=11, color=t["accent"], weight=600, w=64, align="right"),
            # Detected External Clash List (396x156, y=108..264)
            rect("ext_clash_list", 20, 108, 396, 156, fill=t["canvas"], stroke=t["card_b"], r=9, children=ext_kids),
            hline("m_div", 0, 280, mw, t["div"]),
            # Footer
            rect("btn_pick_clash_dir", 20, 294, 114, 32, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
                ic_folder(10, 8, t["sec"]),
                txt("lbl", "选择目录...", 30, 7.5, size=11.5, color=t["text"], weight=500),
            ]),
            rect("btn_cancel", mw - 20 - 72 - 8 - 68, 294, 68, 32, fill=t["card"], stroke=t["card_b"], r=7, children=[
                txt("lbl", "取消", 0, 7, size=12, color=t["sec"], weight=500, w=68, align="center")
            ]),
            rect("btn_confirm", mw - 20 - 72, 294, 72, 32, fill=t["accent"], r=7, children=[
                txt("lbl", "导入", 0, 7, size=12, color="#FFFFFF", weight=700, w=72, align="center")
            ]),
        ]),
    ]

    return build_window("CCL-04_Profiles_And_Import_Light", x, t, active_nav="订阅", title="订阅",
                        content_children=list_kids, overlay_children=modal_overlay)


# ---------------------------------------------------------------------------
# Artboard 5: Connections & Context Menu (Dark)
# ---------------------------------------------------------------------------

def artboard_05_connections_dark(x):
    t = DARK
    toolbar = rect("Connections_Toolbar_40px", 0, 0, CONTENT_W, 40, fill=t["canvas"], children=[
        hline("tb_div", 0, 39, CONTENT_W, t["div"]),
        rect("search_box", 24, 6, 240, 28, fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_search(8, 6, t["muted"]),
            txt("ph", "搜索进程 / 域名 / IP / 规则...", 28, 6, size=11.5, color=t["muted"]),
        ]),
        txt("summary_cnt", "14 活动 ·", 278, 12, size=11.5, color=t["sec"], family=FONT_UI),
        txt("summary_dl", "↓ 4.82 MB/s", 344, 12, size=11.5, color=t["accent"], weight=600, family=FONT_UI),
        txt("summary_ul", "↑ 312 KB/s", 432, 12, size=11.5, color=t["sec"], family=FONT_UI),

        rect("btn_pause", CONTENT_W - 24 - 86 - 8 - 68, 6, 68, 28, fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_pause(9, 6, t["sec"]),
            txt("lbl", "暂停", 29, 6, size=11.5, color=t["text"], weight=500),
        ]),
        rect("btn_close_all", CONTENT_W - 24 - 86, 6, 86, 28, fill=t["danger_bg"], stroke=t["danger_b"], r=7, children=[
            txt("lbl", "全部断开", 0, 6, size=11.5, color=t["danger"], weight=600, w=86, align="center")
        ]),
    ])

    # Table Header (y=40, h=30) aligned on 24px master plumb lines
    col_x = [24, 142, 414, 624, 752]
    header = rect("Table_Header", 0, 40, CONTENT_W, 30, fill=t["sidebar"], children=[
        hline("hd_div", 0, 29, CONTENT_W, t["div"]),
        txt("h0", "进程", col_x[0], 7, size=11, color=t["muted"], weight=600),
        txt("h1", "目标地址", col_x[1], 7, size=11, color=t["muted"], weight=600),
        txt("h2", "命中规则", col_x[2], 7, size=11, color=t["muted"], weight=600),
        txt("h3", "出口节点", col_x[3], 7, size=11, color=t["muted"], weight=600),
        txt("h4", "流量", col_x[4], 7, size=11, color=t["muted"], weight=600, w=92, align="right"),
    ])

    rows = [
        ("claude.exe", "api.anthropic.com:443", "域名后缀 · anthropic.com", "US", "美国圣何塞 01", "4.72 MB", True),
        ("chrome.exe", "github.com:443", "域名后缀 · github.com", "JP", "日本大阪 02", "1.28 MB", False),
        ("code.exe", "copilot-proxy.githubuser...", "域名关键词 · github", "JP", "日本大阪 02", "846 KB", False),
        ("wechat.exe", "szshort.weixin.qq.com:80", "站点分类 · 中国大陆", None, "直连", "192 KB", False),
        ("chrome.exe", "generativelanguage.googl...", "站点分类 · google", "US", "美国圣何塞 01", "2.14 MB", False),
        ("cargo.exe", "static.crates.io:443", "域名后缀 · crates.io", "JP", "日本东京 01", "18.4 MB", False),
        ("telegram.exe", "149.154.167.91:443", "IP 归属地 · telegram", "SG", "新加坡 BGP 01", "640 KB", False),
        ("chrome.exe", "r3---sn-ogueln7s.google...", "站点分类 · youtube", "SG", "新加坡 BGP 03", "42.8 MB", False),
        ("pwsh.exe", "objects.githubusercontent...", "域名后缀 · github.com", "JP", "日本大阪 02", "9.62 MB", False),
        ("spotify.exe", "ap-gew4.spotify.com:443", "站点分类 · spotify", "SG", "新加坡 BGP 03", "3.15 MB", False),
        ("feishu.exe", "internal-api-lark.feishu.cn:443", "站点分类 · 中国大陆", None, "直连", "412 KB", False),
        ("chrome.exe", "api.openai.com:443", "域名后缀 · openai.com", "US", "美国圣何塞 01", "1.54 MB", False),
        ("git.exe", "ssh.github.com:443", "域名后缀 · github.com", "JP", "日本大阪 02", "518 KB", False),
        ("dns-resolver", "1.1.1.1:853", "默认兜底", "JP", "日本东京 01", "18 KB", False),
    ]

    table_kids = [toolbar, header]
    ry = 70
    row_h = 38
    for idx, (proc, host, rule, code, node, traf, sel) in enumerate(rows):
        if ry + row_h > BODY_H - 36:
            break
        rkids = [
            hline("rd", 0, row_h - 1, CONTENT_W, t["div"]),
            txt("proc", proc, col_x[0], 11, size=11.5, color=t["text"] if sel else t["sec"],
                weight=600 if sel else 500, family=FONT_UI),
            txt("host", host, col_x[1], 11, size=11.5, color=t["text"], family=FONT_UI),
            txt("rule", rule, col_x[2], 11, size=11, color=t["muted"], family=FONT_UI),
            txt("traf", traf, col_x[4], 11, size=11.5, color=t["text"] if sel else t["sec"],
                family=FONT_UI, w=92, align="right"),
        ]
        if sel:
            rkids.insert(0, rect("sel_bar", 0, 0, 3, row_h, fill=t["accent"]))
        if code:
            rkids.append(flag_badge("rg", code, col_x[3], 12.5, t, w=18, h=13))
            rkids.append(txt("nd", node, col_x[3] + 24, 11, size=11.5, color=t["text"] if sel else t["sec"]))
        else:
            dpill, _ = status_pill("dir", "直连", col_x[3], 9, t["ok_bg"], t["ok"], t["ok_b"],
                                   size=10.5, px=8, h=20, r=5, family=FONT_UI, weight=600)
            rkids.append(dpill)

        table_kids.append(rect(f"conn_row_{idx}", 0, ry, CONTENT_W, row_h,
                               fill=t["accent_soft"] if sel else "none", children=rkids))
        ry += row_h

    # Bottom 36px Inspector Bar
    inspector = rect("Bottom_Inspector_36px", 0, BODY_H - 36, CONTENT_W, 36, fill=t["sidebar"], children=[
        hline("ins_div", 0, 0, CONTENT_W, t["div"]),
        txt("ins_proc", "claude.exe", 24, 10, size=11.5, color=t["text"], weight=600, family=FONT_UI),
        txt("ins_meta", " · 160.79.104.10:443 · TCP · ↑ 128 KB ↓ 4.6 MB", 93, 10, size=11.5, color=t["sec"], family=FONT_UI),
        rect("btn_add_rule", CONTENT_W - 24 - 58 - 8 - 84, 5, 84, 26,
             fill=t["accent_soft"], stroke=t["accent_b"], r=6, children=[
            txt("lbl", "加规则", 12, 5, size=11.5, color=t["accent"], weight=600),
            ic_chevron_down(60, 5, t["accent"]),
        ]),
        rect("btn_disc", CONTENT_W - 24 - 58, 5, 58, 26, fill=t["danger_bg"], stroke=t["danger_b"], r=6, children=[
            txt("lbl", "断开", 0, 5, size=11.5, color=t["danger"], weight=600, w=58, align="center")
        ]),
    ])
    table_kids.append(inspector)

    # Open Right-Click Context Menu anchored cleanly over row 1 (zero mid-char cutoff on left)
    ctx_menu = rect("Context_Menu", 354, 102, 174, 176, fill=t["card"], stroke=t["card_b"],
                    r=10, effects=shadow(t["shadow_lg"], dy=10, blur=26), children=[
        rect("m1", 6, 6, 162, 30, fill=t["nav_active"], r=6, children=[
            ic_nodes(10, 7, t["accent"]),
            txt("t", "代理此域名", 34, 7, size=12, color=t["text"], weight=500),
        ]),
        rect("m2", 6, 38, 162, 30, fill="none", r=6, children=[
            ic_direct(10, 7, t["ok"]),
            txt("t", "直连此域名", 34, 7, size=12, color=t["sec"]),
        ]),
        rect("m3", 6, 70, 162, 30, fill="none", r=6, children=[
            ic_shield_block(10, 7, t["warn"]),
            txt("t", "拦截此进程", 34, 7, size=12, color=t["sec"]),
        ]),
        hline("m_sep", 10, 105, 154, t["div"]),
        rect("m4", 6, 111, 162, 28, fill="none", r=6, children=[
            ic_copy(10, 6, t["sec"]),
            txt("t", "复制目标地址", 34, 6, size=12, color=t["sec"]),
        ]),
        rect("m5", 6, 141, 162, 28, fill="none", r=6, children=[
            ic_close(10, 6, t["danger"]),
            txt("t", "断开连接", 34, 6, size=12, color=t["danger"], weight=500),
        ]),
    ])
    table_kids.append(ctx_menu)

    return build_window("CCL-05_Connections_And_Rules_Dark", x, t, active_nav="连接", title="连接",
                        content_children=table_kids)


# ---------------------------------------------------------------------------
# Artboards 6, 33 & 34: Diagnostics Split into 2 Independent Tabs
#                       (Tab 1: 链路诊断 | Tab 2: 网站测速)
# ---------------------------------------------------------------------------

def _transform_svg_path(d: str, scale: float, ox: float, oy: float) -> str:
    """Convert any 24x24 SVG path (including relative m/l/h/v/c/s/q/a/z) into clean absolute scaled/offset commands."""
    tokens = re.findall(r"[MmLlHhVvCcSsQqTtAaZz]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?", d)
    i = 0
    n = len(tokens)
    out = []
    cx = cy = 0.0
    sx = sy = 0.0
    prev_cmd = ""
    prev_c2x = prev_c2y = 0.0
    cmd = ""

    def fmt(v: float) -> str:
        s = f"{v:.2f}".rstrip("0").rstrip(".")
        return "0" if s in ("", "-0") else s

    def tx(x: float) -> str:
        return fmt(ox + x * scale)

    def ty(y: float) -> str:
        return fmt(oy + y * scale)

    def read_f() -> float:
        nonlocal i
        v = float(tokens[i])
        i += 1
        return v

    while i < n:
        if tokens[i].isalpha():
            cmd = tokens[i]
            i += 1
        elif cmd == "M":
            cmd = "L"
        elif cmd == "m":
            cmd = "l"

        if cmd in ("M", "m"):
            x, y = read_f(), read_f()
            if cmd == "m":
                x += cx
                y += cy
            cx, cy = x, y
            sx, sy = x, y
            out.append(f"M{tx(cx)} {ty(cy)}")
            prev_c2x, prev_c2y = cx, cy
            prev_cmd = cmd
        elif cmd in ("L", "l"):
            x, y = read_f(), read_f()
            if cmd == "l":
                x += cx
                y += cy
            cx, cy = x, y
            out.append(f"L{tx(cx)} {ty(cy)}")
            prev_c2x, prev_c2y = cx, cy
            prev_cmd = cmd
        elif cmd in ("H", "h"):
            x = read_f()
            if cmd == "h":
                x += cx
            cx = x
            out.append(f"L{tx(cx)} {ty(cy)}")
            prev_c2x, prev_c2y = cx, cy
            prev_cmd = cmd
        elif cmd in ("V", "v"):
            y = read_f()
            if cmd == "v":
                y += cy
            cy = y
            out.append(f"L{tx(cx)} {ty(cy)}")
            prev_c2x, prev_c2y = cx, cy
            prev_cmd = cmd
        elif cmd in ("C", "c"):
            x1, y1, x2, y2, x, y = read_f(), read_f(), read_f(), read_f(), read_f(), read_f()
            if cmd == "c":
                x1 += cx; y1 += cy; x2 += cx; y2 += cy; x += cx; y += cy
            out.append(f"C{tx(x1)} {ty(y1)} {tx(x2)} {ty(y2)} {tx(x)} {ty(y)}")
            prev_c2x, prev_c2y = x2, y2
            cx, cy = x, y
            prev_cmd = cmd
        elif cmd in ("S", "s"):
            x2, y2, x, y = read_f(), read_f(), read_f(), read_f()
            if cmd == "s":
                x2 += cx; y2 += cy; x += cx; y += cy
            if prev_cmd in ("C", "c", "S", "s"):
                x1 = 2 * cx - prev_c2x
                y1 = 2 * cy - prev_c2y
            else:
                x1, y1 = cx, cy
            out.append(f"C{tx(x1)} {ty(y1)} {tx(x2)} {ty(y2)} {tx(x)} {ty(y)}")
            prev_c2x, prev_c2y = x2, y2
            cx, cy = x, y
            prev_cmd = cmd
        elif cmd in ("Q", "q"):
            x1, y1, x, y = read_f(), read_f(), read_f(), read_f()
            if cmd == "q":
                x1 += cx; y1 += cy; x += cx; y += cy
            out.append(f"Q{tx(x1)} {ty(y1)} {tx(x)} {ty(y)}")
            prev_c2x, prev_c2y = x1, y1
            cx, cy = x, y
            prev_cmd = cmd
        elif cmd in ("A", "a"):
            rx, ry, rot = read_f(), read_f(), read_f()
            large, sweep = int(read_f()), int(read_f())
            x, y = read_f(), read_f()
            if cmd == "a":
                x += cx; y += cy
            out.append(f"A{fmt(rx * scale)} {fmt(ry * scale)} {fmt(rot)} {large} {sweep} {tx(x)} {ty(y)}")
            cx, cy = x, y
            prev_c2x, prev_c2y = cx, cy
            prev_cmd = cmd
        elif cmd in ("Z", "z"):
            out.append("Z")
            cx, cy = sx, sy
            prev_c2x, prev_c2y = cx, cy
            prev_cmd = cmd
        else:
            break
    return " ".join(out)


def _rotated_ellipse_path(cx: float, cy: float, rx: float, ry: float, deg: float,
                          scale: float, ox: float, oy: float) -> str:
    """Exact 4-cubic rotated ellipse path in target badge coordinates."""
    import math
    rad = math.radians(deg)
    ca, sa = math.cos(rad), math.sin(rad)
    k = 0.55228475

    def pt(lx: float, ly: float):
        gx = cx + lx * ca - ly * sa
        gy = cy + lx * sa + ly * ca
        return f"{ox + gx * scale:.2f} {oy + gy * scale:.2f}"

    return (
        f"M{pt(rx, 0)} "
        f"C{pt(rx, ry * k)} {pt(rx * k, ry)} {pt(0, ry)} "
        f"C{pt(-rx * k, ry)} {pt(-rx, ry * k)} {pt(-rx, 0)} "
        f"C{pt(-rx, -ry * k)} {pt(-rx * k, -ry)} {pt(0, -ry)} "
        f"C{pt(rx * k, -ry)} {pt(rx, -ry * k)} {pt(rx, 0)} Z"
    )


def site_brand_badge(name, key, x, y, t, size=24):
    """1:1 sync with Carbon's finalized official viewBox='0 0 24 24' brand SVGs (ZERO text monograms, ZERO emoji)."""
    is_dark = (t["name"] == "dark")
    palettes = {
        "baidu":      ("#EFF6FF", "#2563EB") if not is_dark else ("#172554", "#60A5FA"),
        "bilibili":   ("#FDF2F8", "#EC4899") if not is_dark else ("#3B1528", "#F472B6"),
        "weixin":     ("#ECFDF3", "#16A34A") if not is_dark else ("#132A1E", "#4ADE80"),
        "wechat":     ("#ECFDF3", "#16A34A") if not is_dark else ("#132A1E", "#4ADE80"),
        "taobao":     ("#FFF7ED", "#EA580C") if not is_dark else ("#361B0D", "#FB923C"),
        "zhihu":      ("#EFF6FF", "#2563EB") if not is_dark else ("#172554", "#60A5FA"),
        "google":     ("#EFF6FF", "#2563EB") if not is_dark else ("#172554", "#60A5FA"),
        "github":     ("#F1F5F9", "#334155") if not is_dark else ("#232938", "#E2E8F0"),
        "cloudflare": ("#FFFBEB", "#D97706") if not is_dark else ("#33230F", "#FBBF24"),
        "docker":     ("#F0F9FF", "#0284C7") if not is_dark else ("#102A43", "#38BDF8"),
        "apple":      ("#F1F5F9", "#334155") if not is_dark else ("#232938", "#CBD5E1"),
        "chatgpt":    ("#ECFDF5", "#059669") if not is_dark else ("#112D26", "#34D399"),
        "claude":     ("#FFF7ED", "#C2410C") if not is_dark else ("#351D14", "#FB923C"),
        "gemini":     ("#EEF2FF", "#4F46E5") if not is_dark else ("#1E1B4B", "#A5B4FC"),
        "youtube":    ("#FEF2F2", "#DC2626") if not is_dark else ("#35171A", "#F87171"),
        "netflix":    ("#FEF2F2", "#DC2626") if not is_dark else ("#35171A", "#F87171"),
        "x":          ("#F1F5F9", "#0F172A") if not is_dark else ("#232938", "#F1F5F9"),
        "steam":      ("#EEF2FF", "#4338CA") if not is_dark else ("#1D2245", "#818CF8"),
        "scholar":    ("#EFF6FF", "#1D4ED8") if not is_dark else ("#172554", "#60A5FA"),
        "arxiv":      ("#FEF2F2", "#B91C1C") if not is_dark else ("#35171A", "#F87171"),
    }
    bg, fg = palettes.get(key, (t["subtle"], t["sec"]))
    inner = size * 0.75          # 18x18 at size=24, 16.5x16.5 at size=22
    pad = (size - inner) / 2.0   # 3.0 at size=24, 2.75 at size=22
    sc = inner / 24.0
    r = 6.5 if size >= 24 else 5.5

    def vp(vname, d_str, fill_col=fg, opacity=None):
        return vec(vname, 0, 0, _transform_svg_path(d_str, sc, pad, pad), fill=fill_col, opacity=opacity)

    def vr(rname, rx, ry, rw, rh, rad=0.0, fill_col=fg):
        return rect(rname, round(pad + rx * sc, 2), round(pad + ry * sc, 2),
                    round(rw * sc, 2), round(rh * sc, 2), fill=fill_col, r=round(rad * sc, 2))

    def vc(cname, cx, cy, rad, fill_col=fg):
        d = rad * 2.0 * sc
        return circle(cname, round(pad + (cx - rad) * sc, 2), round(pad + (cy - rad) * sc, 2),
                      round(d, 2), fill=fill_col)

    kids = []

    if key == "baidu":
        # 4 angled oval toe pads + wide rounded heart-paw palm (exact Carbon SVG)
        kids = [
            vec("t1", 0, 0, _rotated_ellipse_path(5.2, 10.4, 2.0, 2.7, -18, sc, pad, pad), fill=fg),
            vec("t2", 0, 0, _rotated_ellipse_path(9.3, 6.2, 2.05, 2.85, -6, sc, pad, pad), fill=fg),
            vec("t3", 0, 0, _rotated_ellipse_path(14.7, 6.2, 2.05, 2.85, 6, sc, pad, pad), fill=fg),
            vec("t4", 0, 0, _rotated_ellipse_path(18.8, 10.4, 2.0, 2.7, 18, sc, pad, pad), fill=fg),
            vp("palm", "M12 10.8c-2.6 0-4.3 1.7-5.5 3.6-1.1 1.7-.9 4.4 1.1 5.4 1.4.7 2.9.2 4.4.2s3 .5 4.4-.2c2-1 2.2-3.7 1.1-5.4-1.2-1.9-2.9-3.6-5.5-3.6z"),
        ]
    elif key == "bilibili":
        # Solid bold TV frame + V-antennas + inner cutout screen + 2 pill eyes (exact Carbon SVG)
        kids = [
            vp("outer", "M7.17 3.3a1 1 0 0 1 1.41.05L10.8 5.8h2.4l2.22-2.45a1 1 0 1 1 1.48 1.34L15.9 5.8h2.6A3.5 3.5 0 0 1 22 9.3v7.9a3.5 3.5 0 0 1-3.5 3.5h-13A3.5 3.5 0 0 1 2 17.2V9.3a3.5 3.5 0 0 1 3.5-3.5h2.6L7.1 4.69a1 1 0 0 1 .07-1.39z"),
            vp("inner", "M5.5 8.2a1.2 1.2 0 0 0-1.2 1.2v7.7a1.2 1.2 0 0 0 1.2 1.2h13a1.2 1.2 0 0 0 1.2-1.2V9.4a1.2 1.2 0 0 0-1.2-1.2h-13z", fill_col=bg),
            vr("e1", 7.4, 11.2, 2.2, 3.8, rad=1.1),
            vr("e2", 14.4, 11.2, 2.2, 3.8, rad=1.1),
        ]
    elif key == "zhihu":
        # Solid bold geometric 知 vector silhouette directly inside badge (exact Carbon SVG)
        kids = [
            vp("left", "M5.7 3.8c-.35 2.2-1.15 4.4-2.3 6.1l1.75 1.1c.6-.9 1.1-1.95 1.5-3.05h1.95v3.4H3.4v2.15h4.9c-.4 2.45-1.75 4.65-4.3 6.1l1.55 1.75c2.25-1.35 3.65-3.25 4.35-5.35l2.1 2.75 1.45-1.75-2.75-3.15c.08-.45.14-.92.18-1.4H13V11.35h-2.15v-3.4h2.1V5.8H7.3c.2-.65.36-1.3.48-1.95L5.7 3.8z"),
            vp("r_out", "M14.2 5.4v14.8h2.2v-1.4h4.2v-13.4h-6.4z"),
            vp("r_in", "M16.4 7.6h2v9h-2v-9z", fill_col=bg),
        ]
    elif key in ("weixin", "wechat"):
        # Overlapping solid dual bubbles + cutout eyes (exact Carbon SVG)
        kids = [
            vp("b1", "M9.1 3.5C4.95 3.5 1.6 6.32 1.6 9.8c0 1.98 1.09 3.74 2.79 4.9l-.7 2.13 2.45-1.23c.91.28 1.91.44 2.96.44.27 0 .54-.01.8-.04a5.7 5.7 0 0 1-.27-1.72c0-3.42 3.17-6.18 7.08-6.18.14 0 .28.01.41.02C16.43 5.45 13.09 3.5 9.1 3.5z"),
            vc("e1", 6.65, 7.35, 1.05, fill_col=bg),
            vc("e2", 11.55, 7.35, 1.05, fill_col=bg),
            vp("b2", "M16.7 9.6c-3.15 0-5.7 2.15-5.7 4.8s2.55 4.8 5.7 4.8c.77 0 1.5-.13 2.17-.36l1.93.97-.52-1.69c1.3-.9 2.12-2.22 2.12-3.72 0-2.65-2.55-4.8-5.7-4.8z"),
            vc("e3", 14.75, 12.6, 0.85, fill_col=bg),
            vc("e4", 18.65, 12.6, 0.85, fill_col=bg),
        ]
    elif key == "taobao":
        # Solid shopping bag + cutout handle & smile (exact Carbon SVG)
        kids = [
            vp("bag", "M8.5 7V6a3.5 3.5 0 0 1 7 0v1H19a1.8 1.8 0 0 1 1.79 1.63l1 10.6A2.5 2.5 0 0 1 19.3 22H4.7a2.5 2.5 0 0 1-2.49-2.77l1-10.6A1.8 1.8 0 0 1 5 7h3.5z"),
            vp("hdl", "M10.5 7h3V6a1.5 1.5 0 0 0-3 0v1z", fill_col=bg),
            vp("smile", "M8.3 12.1a1 1 0 0 0-1.56 1.25c1.19 1.49 3.06 2.45 5.26 2.45s4.07-.96 5.26-2.45a1 1 0 0 0-1.56-1.25c-.84 1.05-2.16 1.7-3.7 1.7s-2.86-.65-3.7-1.7z", fill_col=bg),
        ]
    elif key == "chatgpt":
        # Exact official 6-petal OpenAI interlocking hexagonal blossom (split outer + 7 cutouts for renderer safety)
        kids = [
            vp("outer", "M22.28 9.82a5.98 5.98 0 0 0-.52-4.91 6.05 6.05 0 0 0-6.51-2.9A6.07 6.07 0 0 0 4.98 4.18a5.98 5.98 0 0 0-4 2.9 6.05 6.05 0 0 0 .74 7.1 5.98 5.98 0 0 0 .51 4.91 6.05 6.05 0 0 0 6.52 2.9 5.98 5.98 0 0 0 4.5 2.01 6.06 6.06 0 0 0 5.77-4.21 5.99 5.99 0 0 0 4-2.9 6.06 6.06 0 0 0-.74-7.07z"),
            vp("h1", "M13.26 22.43a4.48 4.48 0 0 1-2.88-1.04l.14-.08 4.78-2.76a.8.8 0 0 0 .39-.68v-6.74l2.02 1.17a.07.07 0 0 1 .04.05v5.58a4.5 4.5 0 0 1-4.49 4.5z", fill_col=bg),
            vp("h2", "M3.6 18.3a4.47 4.47 0 0 1-.54-3.01l.14.08 4.78 2.76a.77.77 0 0 0 .78 0l5.84-3.37v2.33a.08.08 0 0 1-.03.06l-4.84 2.79a4.5 4.5 0 0 1-6.13-1.64z", fill_col=bg),
            vp("h3", "M2.34 7.9a4.49 4.49 0 0 1 2.37-1.97V11.6a.77.77 0 0 0 .39.68l5.81 3.35-2.02 1.17a.08.08 0 0 1-.07 0l-4.83-2.79A4.5 4.5 0 0 1 2.34 7.9z", fill_col=bg),
            vp("h4", "M18.94 11.76l-5.84-3.37 2.02-1.16a.08.08 0 0 1 .07 0l4.83 2.79a4.49 4.49 0 0 1-.68 8.1v-5.68a.79.79 0 0 0-.4-.68z", fill_col=bg),
            vp("h5", "M20.95 8.74l-.14-.09-4.77-2.78a.78.78 0 0 0-.79 0L9.41 9.23V6.9a.07.07 0 0 1 .03-.06l4.83-2.79a4.5 4.5 0 0 1 6.68 4.66z", fill_col=bg),
            vp("h6", "M8.31 12.86l-2.02-1.16a.08.08 0 0 1-.04-.06V6.07a4.5 4.5 0 0 1 7.38-3.45l-.14.08-4.78 2.76a.8.8 0 0 0-.4.68z", fill_col=bg),
            vp("h7", "M9.41 10.49l2.6-1.5 2.6 1.5v3l-2.6 1.5-2.6-1.5z", fill_col=bg),
        ]
    elif key == "claude":
        # Sculptural 12-petal solid starburst (exact Carbon SVG)
        kids = [
            vp("star", "M12.7 2.1l.8 7.1 4.2-5.7 1.3 1-4.3 5.7 6.8-2.3.5 1.6-6.9 2.2 6.8 2.4-.5 1.5-6.8-2.3 4.3 5.7-1.3 1-4.2-5.7-.8 7.1h-1.6l-.8-7.1-4.2 5.7-1.3-1 4.3-5.7-6.8 2.3-.5-1.5 6.8-2.4-6.9-2.2.5-1.6 6.8 2.3-4.3-5.7 1.3-1 4.2 5.7.8-7.1z"),
        ]
    elif key == "gemini":
        # Smooth 4-point concave sparkle star (exact Carbon SVG)
        kids = [
            vp("sp", "M12 1.8c.2 5.6 4.6 10 10.2 10.2-5.6.2-10 4.6-10.2 10.2-.2-5.6-4.6-10-10.2-10.2 5.6-.2 10-4.6 10.2-10.2z"),
        ]
    elif key == "github":
        # Exact official GitHub Octocat (exact Carbon SVG)
        kids = [
            vp("cat", "M12 1.27a11 11 0 0 0-3.48 21.46c.55.1.73-.24.73-.53v-1.85c-3.03.66-3.67-1.45-3.67-1.45-.5-1.26-1.21-1.6-1.21-1.6-.99-.68.07-.66.07-.66 1.1.08 1.67 1.13 1.67 1.13.97 1.66 2.55 1.18 3.17.9.1-.7.38-1.18.69-1.45-2.42-.28-4.96-1.21-4.96-5.38 0-1.19.42-2.16 1.12-2.92-.11-.28-.49-1.39.11-2.89 0 0 .92-.29 3 1.12a10.4 10.4 0 0 1 5.46 0c2.08-1.41 3-1.12 3-1.12.6 1.5.22 2.61.11 2.89.7.76 1.12 1.73 1.12 2.92 0 4.18-2.55 5.1-4.98 5.37.39.34.74 1 .74 2.02v3c0 .29.19.63.74.53A11 11 0 0 0 12 1.27z"),
        ]
    elif key == "cloudflare":
        # Solid sleek Cloudflare cloud + 58% translucent right accent puff (exact Carbon SVG)
        kids = [
            vp("puff", "M19.1 11.4a3.35 3.35 0 0 1 .45 6.67h-1.85a4.6 4.6 0 0 0 .82-6.55c.19-.08.38-.12.58-.12z", opacity=0.58),
            vp("cl", "M16.9 18.2H5.6a4.1 4.1 0 0 1-.42-8.18A5.95 5.95 0 0 1 16.5 8.75a3.7 3.7 0 0 1 .4 9.45z"),
        ]
    elif key == "docker":
        # Solid Docker whale + 7 stacked container squares + cutout eye (exact Carbon SVG)
        kids = [
            vr("c1", 4.6, 9.1, 2.5, 2.3, rad=0.35),
            vr("c2", 7.7, 9.1, 2.5, 2.3, rad=0.35),
            vr("c3", 10.8, 9.1, 2.5, 2.3, rad=0.35),
            vr("c4", 13.9, 9.1, 2.5, 2.3, rad=0.35),
            vr("c5", 7.7, 6.2, 2.5, 2.3, rad=0.35),
            vr("c6", 10.8, 6.2, 2.5, 2.3, rad=0.35),
            vr("c7", 10.8, 3.3, 2.5, 2.3, rad=0.35),
            vp("whale", "M22.2 11.4c-.6-.4-1.9-.6-2.9-.3-.1-1-.7-1.9-1.5-2.5l-.3-.2-.2.3c-.4.7-.5 1.8-.2 2.7-.3.3-1 .6-1.9.6H2.1l-.1.4c-.2 1.7.1 3.5.9 4.8 1.2 1.9 3.2 2.8 5.9 2.8 5 0 8.8-2.3 10.6-6.5.8 0 2.4 0 3.2-1.6l.1-.3-.5-.2z"),
            vc("eye", 7.6, 14.85, 0.95, fill_col=bg),
        ]
    elif key == "youtube":
        # Solid rounded YouTube play rectangle + centered cutout play triangle (exact Carbon SVG)
        kids = [
            vp("scr", "M22.54 6.42a2.78 2.78 0 0 0-1.94-2C18.88 4 12 4 12 4s-6.88 0-8.6.46a2.78 2.78 0 0 0-1.94 2A29 29 0 0 0 1 12a29 29 0 0 0 .46 5.58 2.78 2.78 0 0 0 1.94 2C5.12 20 12 20 12 20s6.88 0 8.6-.46a2.78 2.78 0 0 0 1.94-2A29 29 0 0 0 23 12a29 29 0 0 0-.46-5.58z"),
            vp("play", "M9.75 15.02V8.98L15.45 12l-5.7 3.02z", fill_col=bg),
        ]
    elif key == "netflix":
        # Folded N ribbon: 65% side pillars + 100% diagonal ribbon (exact Carbon SVG)
        kids = [
            vp("sides", "M5.2 2.4h3.9v19.2c-1.3-.15-2.6-.25-3.9-.3V2.4zm9.7 0h3.9v18.9c-1.3.05-2.6.15-3.9.3V2.4z", opacity=0.65),
            vp("diag", "M5.2 2.4h4.1l9.5 19.1c-1.35-.15-2.75-.25-4.15-.3L5.2 2.4z"),
        ]
    elif key == "x":
        # Official double-bar ribbon X (outer solid + inner ribbon cutout, exact Carbon SVG)
        kids = [
            vp("outer", "M18.24 2.25h3.31l-7.23 8.26 8.5 11.24h-6.65l-5.21-6.82-5.97 6.82H1.68l7.73-8.84L1.25 2.25h6.83l4.71 6.23 5.45-6.23z"),
            vp("inner", "M17.08 19.77h1.83L7.08 4.13H5.12l11.96 15.64z", fill_col=bg),
        ]
    elif key == "steam":
        # Official solid Steam circular emblem with cutout crank arm & twin hubs (exact Carbon SVG)
        kids = [
            vp("emblem", "M12 1.8a10.2 10.2 0 0 0-10.15 9.24l5.48 2.27a2.88 2.88 0 0 1 1.63-.5l2.44-3.53v-.05a3.85 3.85 0 1 1 3.85 3.85h-.09l-3.47 2.48a2.88 2.88 0 0 1-5.65.58l-3.93-1.63A10.2 10.2 0 1 0 12 1.8z"),
            vp("hub1", "M8.1 17.57l-1.26-.52a2.18 2.18 0 1 0 3.72-1.89 2.18 2.18 0 0 0-2.92-.86l1.31.54a1.6 1.6 0 1 1-1.22 2.96l.37-.23z", fill_col=bg),
            vc("hub2_o", 15.25, 9.23, 2.56, fill_col=bg),
            vc("hub2_i", 15.25, 9.23, 1.92, fill_col=fg),
        ]
    elif key == "scholar":
        # Layered solid mortarboard graduation cap (exact Carbon SVG)
        kids = [
            vp("base", "M5.6 13.1v4.4c0 1.9 2.86 3.5 6.4 3.5s6.4-1.6 6.4-3.5v-4.4L12 16.9l-6.4-3.8z", opacity=0.72),
            vp("top", "M12 3L1.5 9.2 12 15.4l8.4-4.95V17h1.9V9.2L12 3z"),
        ]
    elif key == "arxiv":
        # Dual-tone crossed rounded bookmark ribbons: 65% back + 100% front (exact Carbon SVG)
        kids = [
            vp("back", "M17.8 2.4c.7-.6 1.8-.5 2.3.2.5.7.4 1.7-.3 2.3L6.2 19.6c-.7.6-1.8.5-2.3-.2-.5-.7-.4-1.7.3-2.3L17.8 2.4z", opacity=0.65),
            vp("front", "M4.2 4.9c-.7-.6-.8-1.6-.3-2.3.5-.7 1.6-.8 2.3-.2l13.6 14.7c.7.6.8 1.6.3 2.3-.5.7-1.6.8-2.3.2L4.2 4.9z"),
        ]
    elif key == "google":
        # Bold solid geometric Google G (exact Carbon SVG)
        kids = [
            vp("g", "M21.48 10.68h-9.15v3.67h5.27c-.24 1.26-.98 2.33-2.08 3.04-.99.65-2.27 1.02-3.72 1.02-2.86 0-5.28-1.92-6.14-4.51-.22-.67-.35-1.38-.35-2.13s.13-1.46.35-2.13c.86-2.59 3.28-4.51 6.14-4.51 1.53 0 2.91.53 3.99 1.56l2.83-2.83C16.92 2.25 14.74 1.32 11.8 1.32 7.21 1.32 3.26 3.95 1.35 7.77a10.05 10.05 0 0 0 0 9.01c1.91 3.82 5.86 6.45 10.45 6.45 3.05 0 5.61-1.01 7.48-2.74 2.13-1.96 3.27-4.86 3.27-8.24 0-.59-.04-1.06-.07-1.57z"),
        ]
    else:  # apple — exact Carbon SVG
        kids = [
            vp("body", "M18.71 19.5c-.83 1.24-1.71 2.45-3.05 2.47-1.34.03-1.77-.79-3.29-.79-1.53 0-2 .77-3.27.82-1.31.05-2.3-1.32-3.14-2.53C4.25 17 2.94 12.45 4.7 9.39c.87-1.52 2.43-2.48 4.12-2.51 1.28-.02 2.5.87 3.29.87.78 0 2.26-1.07 3.81-.91.65.03 2.47.26 3.64 1.98-.09.06-2.17 1.28-2.15 3.81.03 3.02 2.65 4.03 2.68 4.04-.03.07-.42 1.44-1.38 2.83z"),
            vp("leaf", "M15.97 6.33c.67-.81 1.12-1.94 1-3.08-.96.04-2.13.64-2.82 1.45-.61.71-1.15 1.86-1.01 2.97 1.08.08 2.16-.54 2.83-1.34z"),
        ]

    return rect(name, x, y, size, size, fill=bg, r=r, children=kids)


def build_diagnostics_link_content(t):
    """Tab 1: 链路诊断 — Dedicated layered fault diagnosis (ZERO website tiles)."""
    kids = []

    # 1) Top Control Bar (y=8, h=32, w=820)
    tab_seg, _ = segmented_control("diag_tab_seg", 24, 9, ["链路诊断", "网站测速"], 0, t, h=30, item_w=82)
    kids.extend([
        tab_seg,
        rect("btn_repair", 844 - 96 - 8 - 148, 9, 148, 30, fill=t["accent"], r=8, children=[
            txt("lbl", "切换至香港 IEPL 02", 0, 6.5, size=12, color="#FFFFFF", weight=600, w=148, align="center")
        ]),
        rect("btn_recheck", 844 - 96, 9, 96, 30, fill=t["card"], stroke=t["card_b"], r=8, children=[
            ic_refresh(12, 7, t["sec"]),
            txt("lbl", "重新诊断", 34, 6.5, size=12, color=t["text"], weight=500),
        ]),
    ])

    # 2) Clean Neutral Summary Strip Card (y=52, h=58, w=820, stroke=card_b)
    sum_items = [
        ("本机配置 3/3", t["ok"], t["sec"], 500),
        ("当前网络 3/3", t["ok"], t["sec"], 500),
        ("代理节点 1 异常", t["danger"], t["danger"], 600),
    ]
    inline_nodes = []
    cur_right = 820 - 16
    for idx in range(len(sum_items) - 1, -1, -1):
        slbl, dcol, tcol, twt = sum_items[idx]
        sw = visual_width(slbl, 12) + 4
        tx = cur_right - sw
        dx = tx - 10
        inline_nodes.append(circle(f"sd_{idx}", round(dx, 1), 26, 6.5, fill=dcol))
        inline_nodes.append(txt(f"st_{idx}", slbl, round(tx, 1), 21, size=12, color=tcol,
                                weight=twt, family=FONT_UI, w=sw, align="right"))
        cur_right = dx - 18

    summary_strip = rect("Diag_Summary_Strip", 24, 52, 820, 58,
                         fill=t["card"], stroke=t["card_b"], r=12, children=[
        circle("halo", 16, 19, 20, fill=t["warn"], opacity=0.18),
        circle("dot", 21.5, 24.5, 9, fill=t["warn"]),
        txt("headline", "当前节点连接超时", 44, 18.5, size=14.5, color=t["text"], weight=700),
        txt("elapsed", "380 ms", 176, 20.5, size=12, color=t["muted"], family=FONT_UI),
        *inline_nodes,
    ])
    kids.append(summary_strip)

    # 3) 3 Spacious Modern Layer Cards (y=124..566, full 820px width, h=138 each, gap=14)
    def layer_card(cid, cy, title, summary, is_err, rows):
        sum_col = t["danger"] if is_err else t["sec"]
        dot_col = t["danger"] if is_err else t["ok"]
        sum_w = visual_width(summary, 12)
        ckids = [
            txt("lt", title, 16, 11, size=13, color=t["text"], weight=700),
            circle("ld", 820 - 16 - sum_w - 13, 16, 6.5, fill=dot_col),
            txt("ls", summary, 820 - 16 - 100, 11.5, size=12, color=sum_col,
                weight=600 if is_err else 500, family=FONT_UI, w=100, align="right"),
        ]
        for idx, rspec in enumerate(rows):
            ry = 39 + idx * 33
            rkids = [
                hline("d", 16, 0, 788, t["div"]),
                txt("k", rspec["label"], 16, 8.5, size=12, color=t["sec"], weight=500),
            ]
            if rspec.get("flag"):
                rkids.append(flag_badge("fl", rspec["flag"], 164, 10, t, w=18, h=13))
                rkids.append(txt("v", rspec["detail"], 188, 8.5, size=12, color=t["text"], weight=600))
            else:
                rkids.append(txt("v", rspec["detail"], 164, 8.5, size=12, color=t["text"], family=FONT_UI))

            rkind = rspec["rkind"]
            if rkind == "ok_dot":
                ok_w = visual_width("正常", 12)
                rkids.append(circle("od", 820 - 16 - ok_w - 13, 13.5, 6.5, fill=t["ok"]))
                rkids.append(txt("ov", "正常", 820 - 16 - 56, 8.5, size=12, color=t["sec"],
                                 weight=500, w=56, align="right"))
            elif rkind == "ms_ok":
                rkids.append(txt("mv", rspec["rval"], 820 - 16 - 80, 8.5, size=12, color=t["ok"],
                                 weight=600, family=FONT_UI, w=80, align="right"))
            elif rkind == "err_txt":
                rkids.append(txt("ev", rspec["rval"], 820 - 16 - 80, 8.5, size=12, color=t["danger"],
                                 weight=600, w=80, align="right"))

            ckids.append(rect(f"row_{idx}", 0, ry, 820, 33,
                              fill=t["danger_bg"] if rspec.get("highlight") else "none",
                              children=rkids))

        return rect(cid, 24, cy, 820, 138, fill=t["card"],
                    stroke=t["danger_b"] if is_err else t["card_b"], r=12, children=ckids)

    kids.append(layer_card("Layer_Local", 124, "本机配置", "3/3 正常", False, [
        {"label": "内核端口", "detail": "127.0.0.1:7897", "rkind": "ok_dot"},
        {"label": "系统代理", "detail": "规则 · 已开启", "rkind": "ok_dot"},
        {"label": "系统时钟", "detail": "偏差 +0.2s", "rkind": "ok_dot"},
    ]))

    kids.append(layer_card("Layer_Network", 276, "当前网络", "3/3 正常", False, [
        {"label": "DNS 解析", "detail": "223.5.5.5", "rkind": "ms_ok", "rval": "18 ms"},
        {"label": "门户认证", "detail": "无劫持", "rkind": "ok_dot"},
        {"label": "直连外网", "detail": "connect.rom.miui.com", "rkind": "ms_ok", "rval": "31 ms"},
    ]))

    kids.append(layer_card("Layer_Proxy", 428, "代理节点", "1 异常", True, [
        {"label": "当前订阅", "detail": "Nebula Pro · 余 63.8 GB", "rkind": "ok_dot"},
        {"label": "当前节点", "detail": "日本东京 04", "flag": "JP", "rkind": "err_txt", "rval": "超时", "highlight": True},
        {"label": "备选抽样", "detail": "5/5 可达 · 最快香港 IEPL 02", "rkind": "ms_ok", "rval": "24 ms"},
    ]))

    return kids


def build_diagnostics_websites_content(t, view_mode="cards", issue_mode=False):
    """Tab 2: 网站测速 — Builtin-Rules layout grammar: Left Category Rail + Search + Cards/List View."""
    kids = []
    is_cards = (view_mode == "cards")

    # 1) Top Toolbar Row (y=8, h=32, w=820)
    tab_seg, _ = segmented_control("diag_tab_seg", 24, 9, ["链路诊断", "网站测速"], 1, t, h=30, item_w=82)
    rx_btn = 844 - 76
    rx_view = rx_btn - 8 - 58
    rx_search = rx_view - 8 - 156
    summary_txt = "29/32 可达 · 2 地区受限 · 1 超时" if issue_mode else "32/32 可达 · 平均 66 ms"

    view_sw = rect("sites_view_toggle", rx_view, 9, 58, 30, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
        rect("v_cards", 3, 3, 25, 24, fill=t["card"] if is_cards else "none",
             stroke=t["card_b"] if is_cards else None, r=5, children=[
            ic_grid_view(4.5, 4, t["text"] if is_cards else t["muted"])
        ]),
        rect("v_list", 30, 3, 25, 24, fill=t["card"] if not is_cards else "none",
             stroke=t["card_b"] if not is_cards else None, r=5, children=[
            ic_list_view(4.5, 4, t["text"] if not is_cards else t["muted"])
        ]),
    ])

    kids.extend([
        tab_seg,
        txt("sites_summary", summary_txt, 208, 16, size=11.5, color=t["muted"],
            w=rx_search - 10 - 208, align="right"),
        rect("sites_search", rx_search, 9, 156, 30, fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_search(8, 7, t["muted"]),
            txt("ph", "搜索网站或域名...", 28, 7, size=11.5, color=t["muted"]),
        ]),
        view_sw,
        rect("btn_test_all_sites", rx_btn, 9, 76, 30, fill=t["accent"], r=8, children=[
            ic_bolt(12, 7, "#FFFFFF"),
            txt("lbl", "测速", 32, 6.5, size=12, color="#FFFFFF", weight=600),
        ]),
    ])

    # 2) Left Category Rail (x=24, y=52, w=108, 8 clean category rows)
    categories = ["全部", "国内", "AI", "开发", "影音", "社媒", "游戏", "学术"]
    rail_kids = []
    cy = 0
    for i, cname in enumerate(categories):
        sel = (i == 0)
        rkids = [
            txt("cn", cname, 14, 7.5, size=12.5, color=t["text"] if sel else t["sec"],
                weight=600 if sel else 400),
        ]
        if sel:
            rkids.insert(0, rect("ind", 0, 8, 3, 16, fill=t["accent"], r=1.5))
        rail_kids.append(rect(f"cat_{i}", 0, cy, 108, 32,
                              fill=t["nav_active"] if sel else "none", r=7, children=rkids))
        cy += 36

    kids.append(rect("Websites_Category_Rail", 24, 52, 108, 290, fill="none", clip=False, children=rail_kids))
    kids.append(vline("rail_div", 140, 52, 524, t["div"]))

    # 3) Right Main Content Area (x=148, y=52, w=696)
    if is_cards:
        # 3x5 Cards View (tile 224x96, gap 12x10 -> x=148..844, y=52..572)
        cards_sites = [
            # Row 1 (国内)
            ("baidu", "百度", "baidu.com", "直连", "HTTP 200", 24, "ok"),
            ("bilibili", "哔哩哔哩", "bilibili.com", "直连", "HTTP 200", 31, "ok"),
            ("zhihu", "知乎", "zhihu.com", "直连", "HTTP 200", 29, "ok"),
            # Row 2 (AI)
            ("chatgpt", "ChatGPT", "chatgpt.com", "代理", "HTTP 200", 118, "ok"),
            ("claude", "Claude", "claude.ai", "代理", "HTTP 200", 126, "ok"),
            ("gemini", "Gemini", "gemini.google.com", "代理", "HTTP 200", 94, "ok"),
            # Row 3 (开发)
            ("github", "GitHub", "github.com", "代理", "HTTP 200", 74, "ok"),
            ("cloudflare", "Cloudflare", "cloudflare.com", "代理", "HTTP 200", 48, "ok"),
            ("docker", "Docker Hub", "hub.docker.com", "代理", "HTTP 200", 88, "ok"),
            # Row 4 (影音/社媒)
            ("youtube", "YouTube", "youtube.com", "代理", "HTTP 200", 84, "ok"),
            ("netflix", "Netflix", "netflix.com", "代理", "HTTP 200", 104, "ok"),
            ("x", "X", "x.com", "代理", "HTTP 200", 78, "ok"),
            # Row 5 (游戏/学术)
            ("steam", "Steam", "steampowered.com", "代理", "HTTP 200", 96, "ok"),
            ("scholar", "Google 学术", "scholar.google.com", "代理", "HTTP 200", 82, "ok"),
            ("arxiv", "arXiv", "arxiv.org", "代理", "HTTP 200", 112, "ok"),
        ]
        tw, th = 224, 96
        gx, gy = 12, 10
        for idx, (skey, sname, shost, sroute, http_code, ms, st) in enumerate(cards_sites):
            row = idx // 3
            col = idx % 3
            tx = 148 + col * (tw + gx)
            ty = 52 + row * (th + gy)

            is_dir = (sroute == "直连")
            r_bg = t["ok_bg"] if is_dir else t["accent_soft"]
            r_fg = t["ok"] if is_dir else t["accent"]
            r_bd = t["ok_b"] if is_dir else t["accent_b"]
            rpill, rpw = status_pill("rtag", sroute, 0, 15, r_bg, r_fg, r_bd,
                                     size=10, px=6, h=18, r=5, weight=500)
            rpill["x"] = tw - 12 - rpw

            bar_w = max(38, min(98, round(108 * (1.0 - ms / 260.0))))
            tkids = [
                site_brand_badge("ico", skey, 12, 12, t, size=24),
                txt("nm", sname, 43, 14.5, size=12.5, color=t["text"], weight=700),
                rpill,
                txt("host", shost, 12, 43, size=11, color=t["muted"], family=FONT_UI),
                txt("http", http_code, tw - 12 - 64, 44, size=10, color=t["muted"],
                    family=FONT_UI, w=64, align="right"),
                rect("spd_track", 12, 76, 108, 4.5, fill=t["subtle"], r=2.25, children=[
                    rect("spd_fill", 0, 0, bar_w, 4.5, fill=t["ok"], r=2.25),
                ]),
                txt("val", f"{ms} ms", tw - 12 - 82, 68.5, size=13, color=t["ok"], weight=700,
                    family=FONT_UI, w=82, align="right"),
            ]
            kids.append(rect(f"site_{skey}", tx, ty, tw, th, fill=t["card"],
                             stroke=t["card_b"], r=11, children=tkids))

        # Subtle right scroll indicator (showing 15 of 32 curated sites)
        kids.append(rect("vscroll_track", 852, 54, 3.5, 516, fill=t["subtle"], r=2, opacity=0.45))
        kids.append(rect("vscroll_thumb", 852, 58, 3.5, 232, fill=t["muted"], r=2, opacity=0.65))
    else:
        # List View (single 696x526 table card, 36px header + 10x49px rows)
        list_sites = [
            ("baidu", "百度", "国内", "baidu.com", "直连", "HTTP 200", 26, "ok"),
            ("bilibili", "哔哩哔哩", "国内", "bilibili.com", "直连", "HTTP 200", 33, "ok"),
            ("google", "Google", "社媒", "google.com", "代理", "HTTP 204", 68, "ok"),
            ("github", "GitHub", "开发", "github.com", "代理", "HTTP 200", 79, "ok"),
            ("youtube", "YouTube", "影音", "youtube.com", "代理", "HTTP 200", 91, "ok"),
            ("netflix", "Netflix", "影音", "netflix.com", "代理", "HTTP 403", None, "restricted"),
            ("steam", "Steam", "游戏", "steampowered.com", "代理", "HTTP 200", 284, "slow"),
            ("chatgpt", "ChatGPT", "AI", "chatgpt.com", "代理", "HTTP 403", None, "restricted"),
            ("claude", "Claude", "AI", "claude.ai", "代理", "无响应", None, "timeout"),
            ("arxiv", "arXiv", "学术", "arxiv.org", "代理", "HTTP 200", 114, "ok"),
        ]
        tbl_w = 696
        hdr_h = 36
        row_h = 49
        tbl_h = hdr_h + len(list_sites) * row_h  # 526

        tkids = [
            rect("table_hdr", 0, 0, tbl_w, hdr_h, fill=t["sidebar"], children=[
                txt("c0", "网站", 16, 10, size=11, color=t["muted"], weight=600),
                txt("c1", "域名", 196, 10, size=11, color=t["muted"], weight=600),
                txt("c2", "路径", 384, 10, size=11, color=t["muted"], weight=600),
                txt("c3", "状态", 454, 10, size=11, color=t["muted"], weight=600),
                txt("c4", "延迟", 530, 10, size=11, color=t["muted"], weight=600, w=116, align="right"),
            ]),
        ]

        for idx, (skey, sname, scat, shost, sroute, http_code, ms, st) in enumerate(list_sites):
            ry = hdr_h + idx * row_h
            is_dir = (sroute == "直连")
            r_bg = t["ok_bg"] if is_dir else t["accent_soft"]
            r_fg = t["ok"] if is_dir else t["accent"]
            r_bd = t["ok_b"] if is_dir else t["accent_b"]
            rpill, _ = status_pill("rtag", sroute, 384, 15, r_bg, r_fg, r_bd,
                                   size=10, px=7, h=19, r=5, weight=500)

            row_bg = "none"
            left_bar = None
            if st == "timeout":
                row_bg = t["danger_bg"]
                left_bar = t["danger"]
                http_col = t["danger"]
                val_txt, val_col = "超时", t["danger"]
                bar_w, bar_col = 8, t["danger"]
            elif st == "restricted":
                row_bg = t["warn_bg"]
                left_bar = t["warn"]
                http_col = t["warn"]
                val_txt, val_col = "地区受限", t["warn"]
                bar_w, bar_col = 14, t["warn"]
            elif st == "slow":
                http_col = t["muted"]
                val_txt, val_col = f"{ms} ms", t["warn"]
                bar_w, bar_col = 22, t["warn"]
            else:
                http_col = t["muted"]
                val_txt, val_col = f"{ms} ms", t["ok"]
                bar_w, bar_col = max(20, min(50, round(54 * (1.0 - ms / 260.0)))), t["ok"]

            rkids = [
                hline("div", 0, 0, tbl_w, t["div"]),
                site_brand_badge("ico", skey, 16, 13.5, t, size=22),
                txt("nm", sname, 46, 8.5, size=12.5, color=t["text"], weight=600),
                txt("cat", scat, 46, 27.5, size=10.5, color=t["muted"]),
                txt("host", shost, 196, 16, size=12, color=t["sec"], family=FONT_UI),
                rpill,
                txt("http", http_code, 454, 16.5, size=11, color=http_col, family=FONT_UI),
                rect("spd_track", 526, 22.5, 54, 4, fill=t["subtle"], r=2, children=[
                    rect("spd_fill", 0, 0, bar_w, 4, fill=bar_col, r=2),
                ]),
                txt("val", val_txt, 584, 15.5, size=12.5, color=val_col, weight=700,
                    family=FONT_UI, w=62, align="right"),
                rect("btn_retest", 658, 12.5, 24, 24, fill="none", r=6, children=[
                    ic_restart_sm(5.5, 5.5, t["muted"])
                ]),
            ]
            if left_bar:
                rkids.insert(1, rect("st_bar", 0, 10, 3, row_h - 20, fill=left_bar, r=1.5))

            tkids.append(rect(f"site_row_{idx}", 0, ry, tbl_w, row_h, fill=row_bg, children=rkids))

        tkids.append(rect("vscroll_track", tbl_w - 6, hdr_h + 8, 3.5, tbl_h - hdr_h - 16,
                          fill=t["subtle"], r=2, opacity=0.45))
        tkids.append(rect("vscroll_thumb", tbl_w - 6, hdr_h + 12, 3.5, 148,
                          fill=t["muted"], r=2, opacity=0.65))

        kids.append(rect("Websites_List_Table", 148, 52, tbl_w, tbl_h,
                         fill=t["card"], stroke=t["card_b"], r=12, children=tkids))

    return kids


def artboard_06_diagnostics_light(x):
    return build_window("CCL-06_Diagnostics_Light", x, LIGHT, active_nav="诊断", title="诊断",
                        content_children=build_diagnostics_link_content(LIGHT),
                        status_state="warn")


def artboard_33_diagnostics_websites_light(x):
    return build_window("CCL-33_Diagnostics_Websites_Light", x, LIGHT, active_nav="诊断", title="诊断",
                        content_children=build_diagnostics_websites_content(LIGHT, view_mode="cards", issue_mode=False),
                        status_state="ok")


def artboard_34_diagnostics_websites_dark(x):
    return build_window("CCL-34_Diagnostics_Websites_Dark", x, DARK, active_nav="诊断", title="诊断",
                        content_children=build_diagnostics_websites_content(DARK, view_mode="list", issue_mode=True),
                        status_state="warn")


# ---------------------------------------------------------------------------
# Distinct Fluent Recessed Inline Inputs (NumberBox / TextBox)
# ---------------------------------------------------------------------------

def fluent_input_well_fill(t):
    return "#F1F5F9" if t["name"] == "light" else "#0A0E14"


def fluent_number_box(name, x, y, value, t, w=92, h=24, focused=False, opacity=None):
    """Fluent recessed NumberBox: left-aligned UI value + right up/down stepper + bottom rail."""
    cy = h / 2.0
    rail_col = t["accent"] if focused else t["sec"]
    ty = round((h - 16) / 2.0, 1)
    return rect(name, x, y, w, h, fill=fluent_input_well_fill(t), stroke=t["card_b"], sw=1, r=4.5,
                opacity=opacity, children=[
        txt("val", value, 10, ty, size=11.5, color=t["text"], weight=500, family=FONT_UI),
        vline("step_div", w - 22, 3, h - 6, t["div"]),
        vec("chev_up", 0, 0, f"M{w - 15} {cy - 2.5} L{w - 11.5} {cy - 5.5} L{w - 8} {cy - 2.5}",
            stroke=t["muted"], sw=1.15),
        vec("chev_dn", 0, 0, f"M{w - 15} {cy + 2.5} L{w - 11.5} {cy + 5.5} L{w - 8} {cy + 2.5}",
            stroke=t["muted"], sw=1.15),
        rect("input_rail", 1, h - 1.8, w - 2, 1.8, fill=rail_col, r=1, opacity=0.75),
    ])


def fluent_text_box(name, x, y, value, t, w=248, h=24, focused=False, placeholder=False):
    """Fluent recessed TextBox: left-aligned UI text + bottom baseline rail."""
    rail_col = t["accent"] if focused else t["sec"]
    ty = round((h - 15) / 2.0, 1)
    fg = t["muted"] if placeholder else t["text"]
    sz = 10.8 if h >= 28 else 10.2
    return rect(name, x, y, w, h, fill=fluent_input_well_fill(t), stroke=t["card_b"], sw=1, r=4.5, children=[
        txt("val", value, 9, ty, size=sz, color=fg, family=FONT_UI),
        rect("input_rail", 1, h - 1.8, w - 2, 1.8, fill=rail_col, r=1, opacity=0.75),
    ])


def hourly_schedule_ctrl(prefix, col_w, hours_str, enabled, t, row_h=34, right_pad=16):
    """Right-aligned user-defined hourly schedule: 每 [ N ▴▾ ] 小时 + toggle_switch."""
    lbl_col = t["sec"] if enabled else t["muted"]
    sw_x = col_w - right_pad - 30
    hr_lbl_x = sw_x - 10 - 24
    nb_x = hr_lbl_x - 6 - 68
    mei_x = nb_x - 6 - 13
    lbl_y = round((row_h - 15) / 2.0, 1)
    nb_y = round((row_h - 24) / 2.0, 1)
    sw_y = round((row_h - 16) / 2.0, 1)
    return [
        txt(f"{prefix}_mei", "每", mei_x, lbl_y, size=11.5, color=lbl_col, w=13, align="right"),
        fluent_number_box(f"{prefix}_hrs", nb_x, nb_y, hours_str, t, w=68, h=24,
                          opacity=1.0 if enabled else 0.58),
        txt(f"{prefix}_hr", "小时", hr_lbl_x, lbl_y, size=11.5, color=lbl_col, w=24, align="left"),
        toggle_switch(f"{prefix}_sw", sw_x, sw_y, enabled, t),
    ]


# ---------------------------------------------------------------------------
# Artboards 7, 18 & 15: Lean 11-Section Switch-Focused Settings Architecture
#                       + Dedicated Artboards 19 (DNS) & 21/25 (Sync)
# ---------------------------------------------------------------------------

def build_settings_page(frame_name, x, t, scroll_view="top", overlay_children=None,
                        update_state="idle", downloading_row=False):
    col_x = 152          # centered inside CONTENT_W=868: 152..692 (38px clear of expanded outline at x=730)
    col_w = 540          # clamp(avail_w, 460px, 560px)
    row_h = 34 if scroll_view == "mid" else (36 if scroll_view in ("bottom", "routing") else 33)
    hdr_block = 24 if scroll_view in ("bottom", "routing") else 22
    sec_gap = 14

    def setting_row(name, y, label, right_nodes, show_div=True):
        rkids = [
            txt("lbl", label, 16, round((row_h - 17) / 2.0, 1), size=12.5, color=t["text"], weight=400),
            *right_nodes,
        ]
        if show_div:
            rkids.insert(0, hline("div", 16, 0, col_w - 32, t["div"]))
        return rect(name, 0, y, col_w, row_h, fill="none", children=rkids)

    def compact_seg(name, sx, sy, items, active_idx, h=24, opacity=None, pad=3):
        kids = []
        cx = pad
        ty = round((h - pad * 2 - 14) / 2.0, 1)
        for i, (opt, iw) in enumerate(items):
            is_act = (i == active_idx)
            kids.append(rect(f"s_{i}", cx, pad, iw, h - pad * 2,
                             fill=t["card"] if is_act else "none",
                             stroke=t["card_b"] if is_act else None,
                             r=4.5, children=[
                txt("t", opt, 0, ty, size=10.5, color=t["text"] if is_act else t["sec"],
                    weight=600 if is_act else 400, w=iw, align="center")
            ]))
            cx += iw
        tw = cx + pad
        return rect(name, sx, sy, tw, h, fill=t["subtle"], stroke=t["card_b"], r=6, opacity=opacity, children=kids), tw

    def btn_sm(name, bx, label, w=54, accent=False):
        bg = t["accent_soft"] if accent else t["subtle"]
        bd = t["accent_b"] if accent else t["card_b"]
        fg = t["accent"] if accent else t["text"]
        wt = 600 if accent else 500
        by = round((row_h - 24) / 2.0, 1)
        return rect(name, bx, by, w, 24, fill=bg, stroke=bd, r=6, children=[
            txt("t", label, 0, 4, size=11, color=fg, weight=wt, w=w, align="center")
        ])

    def build_section_group(sec_id, cy, title, rows):
        heading = txt(f"SecHdr_{sec_id}", title, col_x, cy, size=15, color=t["text"], weight=700)
        card_y = cy + hdr_block
        card_h = len(rows) * row_h
        ckids = [
            setting_row(rname, i * row_h, label, rnodes, show_div=(i > 0))
            for i, (rname, label, rnodes) in enumerate(rows)
        ]
        card = rect(f"Card_{sec_id}", col_x, card_y, col_w, card_h,
                    fill=t["card"], stroke=t["card_b"], r=10, children=ckids)
        return [heading, card], hdr_block + card_h

    def build_ports_rows():
        nb_y = round((row_h - 24) / 2.0, 1)
        sw_y = round((row_h - 16) / 2.0, 1)
        return [
            ("row_port", "混合端口", [
                fluent_number_box("in_port", col_w - 16 - 92, nb_y, "7897", t, w=92, h=24),
            ]),
            ("row_socks", "SOCKS5 端口", [
                fluent_number_box("in_socks", col_w - 16 - 30 - 10 - 92, nb_y, "7898", t, w=92, h=24, opacity=0.58),
                toggle_switch("sw_socks", col_w - 16 - 30, sw_y, False, t),
            ]),
            ("row_http", "HTTP 端口", [
                fluent_number_box("in_http", col_w - 16 - 30 - 10 - 92, nb_y, "7899", t, w=92, h=24, opacity=0.58),
                toggle_switch("sw_http", col_w - 16 - 30, sw_y, False, t),
            ]),
            ("row_lan", "局域网共享", [toggle_switch("sw_lan", col_w - 16 - 30, sw_y, False, t)]),
        ]

    def build_collapsed_piano_11(active_idx, visible_indices):
        widths = [16, 15, 16, 14, 15, 16, 13, 15, 14, 13, 15]
        pkids = []
        for i in range(11):
            if i == active_idx:
                bw, bh, br, bcol = 24, 3.0, 1.5, t["accent"]
            elif i in visible_indices:
                bw, bh, br, bcol = widths[i], 2.2, 1.1, t["sec"]
            else:
                bw, bh, br, bcol = widths[i], 2.0, 1.0, t["muted"]
            pkids.append(rect(f"pkey_{i}", 34 - bw, 15 + i * 11, bw, bh, fill=bcol, r=br))
        return rect("Piano_Outline_Collapsed", 808, 24, 44, 142,
                    fill=t["card"], stroke=t["card_b"], r=11,
                    effects=shadow(t["shadow"], dy=3, blur=10), children=pkids)

    kids = []

    if scroll_view == "top":
        cy = 12
        ctl_y = round((row_h - 24) / 2.0, 1)
        sw_y = round((row_h - 16) / 2.0, 1)

        # 1) 外观 (4 rows — uniform 186px right-control column: 3x60px + 2x3px pad)
        mode_seg, _ = compact_seg("app_mode", col_w - 16 - 186, ctl_y, [("跟随系统", 60), ("浅色", 60), ("深色", 60)], 1)
        g1, h1 = build_section_group("Appearance", cy, "外观", [
            ("row_mode", "外观模式", [mode_seg]),
            ("row_preset", "主题配色", [
                rect("dd_preset", col_w - 16 - 186, ctl_y, 186, 24, fill=t["canvas"], stroke=t["card_b"], r=5.5, children=[
                    txt("val", "Fluent Light", 10, 4, size=11, color=t["text"], weight=500),
                    ic_chevron_down(164, 4, t["muted"]),
                ])
            ]),
            ("row_lang", "界面语言", [
                rect("dd_lang", col_w - 16 - 186, ctl_y, 186, 24, fill=t["canvas"], stroke=t["card_b"], r=5.5, children=[
                    txt("val", "简体中文", 10, 4, size=11, color=t["text"]),
                    ic_chevron_down(164, 4, t["muted"]),
                ])
            ]),
            ("row_term_zh", "中文术语", [toggle_switch("sw_term_zh", col_w - 16 - 30, sw_y, True, t)]),
        ])
        kids.extend(g1)
        cy += h1 + sec_gap

        # 2) 常规 (5 rows)
        g2, h2 = build_section_group("General", cy, "常规", [
            ("row_autostart", "开机自启", [toggle_switch("sw_auto", col_w - 16 - 30, sw_y, True, t)]),
            ("row_silent", "静默启动", [toggle_switch("sw_silent", col_w - 16 - 30, sw_y, False, t)]),
            ("row_tray", "关闭到托盘", [toggle_switch("sw_tray", col_w - 16 - 30, sw_y, True, t)]),
            ("row_scheme", "订阅链接关联", [
                txt("proto", "clash://", col_w - 16 - 30 - 10 - 58, 9, size=11, color=t["muted"], family=FONT_UI, w=58, align="right"),
                toggle_switch("sw_scheme", col_w - 16 - 30, sw_y, True, t),
            ]),
            ("row_wizard", "初始化引导", [
                btn_sm("btn_reopen_wiz", col_w - 16 - 68, "重新打开", w=68),
            ]),
        ])
        kids.extend(g2)
        cy += h2 + sec_gap

        # 3) 系统代理 (3 rows)
        g3, h3 = build_section_group("SysProxy", cy, "系统代理", [
            ("row_guard", "代理守卫", [toggle_switch("sw_guard", col_w - 16 - 30, sw_y, True, t)]),
            ("row_bypass", "绕过地址", [
                txt("bypass_val", "127.* · 10.* · 192.168.*", col_w - 16 - 68 - 10 - 190, 9.5,
                    size=10.5, color=t["muted"], family=FONT_UI, w=190, align="right"),
                btn_sm("btn_bypass_edit", col_w - 16 - 68, "编辑", w=68),
            ]),
            ("row_uwp", "UWP 回环豁免", [
                btn_sm("btn_uwp_exempt", col_w - 16 - 68, "解除隔离", w=68),
            ]),
        ])
        kids.extend(g3)
        cy += h3 + sec_gap

        # 4) 端口 (clean 2-row peek ending right at y=604)
        g4, _ = build_section_group("Port", cy, "端口", build_ports_rows())
        kids.extend(g4)

        kids.append(rect("Scroll_Track", CONTENT_W - 8, 12, 3.5, BODY_H - 24, fill=t["subtle"], r=2, opacity=0.5))
        kids.append(rect("Scroll_Thumb", CONTENT_W - 8, 12, 3.5, 196, fill=t["muted"], r=2, opacity=0.65))
        kids.append(build_collapsed_piano_11(active_idx=0, visible_indices={0, 1, 2, 3}))

    elif scroll_view == "mid":
        # 4) 端口 (4) + 5) 传输 (5) + 6) TUN (5) = 14 rows -> ends cleanly at 576 <= 604!
        cy = 6
        ctl_y = round((row_h - 24) / 2.0, 1)
        sw_y = round((row_h - 16) / 2.0, 1)
        dot_y = round((row_h - 7) / 2.0, 1)

        g4, h4 = build_section_group("Port", cy, "端口", build_ports_rows())
        kids.extend(g4)
        cy += h4 + sec_gap

        proc_seg, _ = compact_seg("proc_match_seg", col_w - 16 - 186, ctl_y, [("智能", 60), ("始终", 60), ("关闭", 60)], 0)
        g5, h5 = build_section_group("Transport", cy, "传输", [
            ("row_ipv6", "IPv6", [toggle_switch("sw_ipv6", col_w - 16 - 30, sw_y, False, t)]),
            ("row_tcp_conc", "TCP 并发", [toggle_switch("sw_tcp_conc", col_w - 16 - 30, sw_y, True, t)]),
            ("row_sniffer", "域名嗅探", [toggle_switch("sw_sniffer", col_w - 16 - 30, sw_y, True, t)]),
            ("row_proc", "进程匹配", [proc_seg]),
            ("row_fp", "TLS 指纹", [
                rect("dd_fp", col_w - 16 - 186, ctl_y, 186, 24, fill=t["canvas"], stroke=t["card_b"], r=5.5, children=[
                    txt("val", "Chrome", 10, 4, size=11, color=t["text"], weight=500),
                    ic_chevron_down(164, 4, t["muted"]),
                ])
            ]),
        ])
        kids.extend(g5)
        cy += h5 + sec_gap

        tun_seg, _ = compact_seg("tun_stack", col_w - 16 - 186, ctl_y, [("Mixed", 60), ("System", 60), ("gVisor", 60)], 0)
        scope_seg, _ = compact_seg("tun_scope_seg", col_w - 16 - 68 - 8 - 186, ctl_y, [("全部", 60), ("白名单", 60), ("黑名单", 60)], 1)
        g6, _ = build_section_group("TUN", cy, "TUN", [
            ("row_stack", "网络栈", [tun_seg]),
            ("row_scope", "作用范围", [
                scope_seg,
                btn_sm("btn_tun_list", col_w - 16 - 68, "管理", w=68, accent=True),
            ]),
            ("row_strict", "严格路由", [toggle_switch("sw_strict", col_w - 16 - 30, sw_y, True, t)]),
            ("row_mtu", "网卡 MTU", [
                fluent_number_box("in_mtu", col_w - 16 - 92, ctl_y, "9000", t, w=92, h=24),
            ]),
            ("row_svc", "后台服务", [
                circle("okd", col_w - 16 - 68 - 10 - 50, dot_y, 7, fill=t["ok"]),
                txt("st", "已安装", col_w - 16 - 68 - 10 - 38, 9, size=11.5, color=t["text"], weight=500),
                btn_sm("btn_uninst", col_w - 16 - 68, "卸载", w=68),
            ]),
        ])
        kids.extend(g6)

        kids.append(rect("Scroll_Track", CONTENT_W - 8, 12, 3.5, BODY_H - 24, fill=t["subtle"], r=2, opacity=0.5))
        kids.append(rect("Scroll_Thumb", CONTENT_W - 8, 200, 3.5, 196, fill=t["muted"], r=2, opacity=0.65))
        kids.append(build_collapsed_piano_11(active_idx=4, visible_indices={3, 4, 5}))

    elif scroll_view == "routing":
        # 7) 订阅 (2) + 8) 路由 (6) + 9) 同步 (3) = 11 rows -> 12..508 <= 604!
        cy = 12
        ctl_y = round((row_h - 24) / 2.0, 1)
        sw_y = round((row_h - 16) / 2.0, 1)

        g7_sub, h7_sub = build_section_group("Subscription", cy, "订阅", [
            ("row_sub_auto", "定时刷新", hourly_schedule_ctrl("sub_ref", col_w, "24", False, t, row_h=row_h)),
            ("row_sub_fail", "用尽自动切备用", [toggle_switch("sw_sub_fail", col_w - 16 - 30, sw_y, True, t)]),
        ])
        kids.extend(g7_sub)
        cy += h7_sub + sec_gap

        sticky_scope, _ = compact_seg("sticky_scope", col_w - 16 - 186, ctl_y,
                                      [("关闭", 60), ("当前订阅", 60), ("跨订阅", 60)], 2)
        sticky_sw, _ = compact_seg("sticky_switch", col_w - 16 - 186, ctl_y,
                                   [("故障才切", 90), ("择优自动", 90)], 0)
        sticky_empty, _ = compact_seg("sticky_empty", col_w - 16 - 186, ctl_y,
                                      [("严格阻断", 90), ("回退他区", 90)], 0)
        g8_rt, h8_rt = build_section_group("Routing", cy, "路由", [
            ("row_canary", "防断网保护", [toggle_switch("sw_canary", col_w - 16 - 30, sw_y, True, t)]),
            ("row_sticky_scope", "固定地区", [sticky_scope]),
            ("row_sticky_sw", "地区内切换", [sticky_sw]),
            ("row_sticky_empty", "同区无可用时", [sticky_empty]),
            ("row_disc", "切换时断开旧连接", [toggle_switch("sw_disc", col_w - 16 - 30, sw_y, True, t)]),
            ("row_hide_to", "隐藏超时节点", [toggle_switch("sw_hide_to", col_w - 16 - 30, sw_y, False, t)]),
        ])
        kids.extend(g8_rt)
        cy += h8_rt + sec_gap

        def sync_scope_chip_r(cname, sx, label, selected):
            tw = visual_width(label, 11)
            cw_c = 22 + tw + 8
            bg = t["accent_soft"] if selected else t["subtle"]
            bd = t["accent_b"] if selected else t["card_b"]
            fg = t["accent"] if selected else t["sec"]
            ic = ic_check_sm(6, 6, t["accent"]) if selected else ic_plus_sm(6, 6, t["muted"])
            return rect(cname, sx, ctl_y, cw_c, 24, fill=bg, stroke=bd, r=6, children=[
                ic,
                txt("lbl", label, 20, 4.5, size=11, color=fg, weight=600 if selected else 400),
            ]), cw_c

        scope_defs_r = [("订阅", True), ("规则", True), ("DNS", True), ("本机设置", False)]
        scope_ws_r = [22 + visual_width(lbl, 11) + 8 for lbl, _ in scope_defs_r]
        scx_r = col_w - 16 - (sum(scope_ws_r) + 6 * (len(scope_defs_r) - 1))
        sync_chips_r = []
        for idx, (lbl, sel) in enumerate(scope_defs_r):
            cnode, cw_c = sync_scope_chip_r(f"rt_scope_{idx}", scx_r, lbl, sel)
            sync_chips_r.append(cnode)
            scx_r += cw_c + 6

        g9_sync_r, _ = build_section_group("Sync", cy, "同步", [
            ("row_sync_scope", "同步内容", sync_chips_r),
            ("row_sync_chg", "变更同步", [toggle_switch("sw_sync_chg", col_w - 16 - 30, sw_y, False, t)]),
            ("row_sync_sched", "定时同步", hourly_schedule_ctrl("sync_sched", col_w, "6", False, t, row_h=row_h)),
        ])
        kids.extend(g9_sync_r)

        kids.append(rect("Scroll_Track", CONTENT_W - 8, 12, 3.5, BODY_H - 24, fill=t["subtle"], r=2, opacity=0.5))
        kids.append(rect("Scroll_Thumb", CONTENT_W - 8, 290, 3.5, 196, fill=t["muted"], r=2, opacity=0.65))
        kids.append(build_collapsed_piano_11(active_idx=7, visible_indices={6, 7, 8}))

    else:
        # 9) 同步 (3) + 10) 更新 (4) + 11) 内核 (6) = 13 rows -> 10..578 <= 604!
        cy = 10
        ctl_y = round((row_h - 24) / 2.0, 1)
        sw_y = round((row_h - 16) / 2.0, 1)

        def sync_scope_chip(cname, sx, label, selected):
            tw = visual_width(label, 11)
            cw = 22 + tw + 8
            bg = t["accent_soft"] if selected else t["subtle"]
            bd = t["accent_b"] if selected else t["card_b"]
            fg = t["accent"] if selected else t["sec"]
            ic = ic_check_sm(6, 6, t["accent"]) if selected else ic_plus_sm(6, 6, t["muted"])
            return rect(cname, sx, ctl_y, cw, 24, fill=bg, stroke=bd, r=6, children=[
                ic,
                txt("lbl", label, 20, 4.5, size=11, color=fg, weight=600 if selected else 400),
            ]), cw

        scope_defs = [("订阅", True), ("规则", True), ("DNS", True), ("本机设置", False)]
        scope_widths = [22 + visual_width(lbl, 11) + 8 for lbl, _ in scope_defs]
        total_sw = sum(scope_widths) + 6 * (len(scope_defs) - 1)
        scx = col_w - 16 - total_sw
        sync_chips = []
        for idx, (lbl, sel) in enumerate(scope_defs):
            cnode, cw = sync_scope_chip(f"set_scope_{idx}", scx, lbl, sel)
            sync_chips.append(cnode)
            scx += cw + 6

        g9_sync, h9_sync = build_section_group("Sync", cy, "同步", [
            ("row_sync_scope", "同步内容", sync_chips),
            ("row_sync_chg", "变更同步", [toggle_switch("sw_sync_chg", col_w - 16 - 30, sw_y, False, t)]),
            ("row_sync_sched", "定时同步", hourly_schedule_ctrl("sync_sched", col_w, "6", False, t, row_h=row_h)),
        ])
        kids.extend(g9_sync)
        cy += h9_sync + sec_gap

        if downloading_row:
            app_ver_right = [
                rect("row_dl_track", col_w - 16 - 54 - 10 - 34 - 8 - 88, round((row_h - 5) / 2.0, 1), 88, 5,
                     fill=t["subtle"], r=2.5, children=[
                    rect("row_dl_fill", 0, 0, 56, 5, fill=t["accent"], r=2.5),
                ]),
                txt("row_dl_pct", "64%", col_w - 16 - 54 - 10 - 34, 10.5, size=11, color=t["accent"],
                    weight=600, family=FONT_UI, w=34, align="right"),
                btn_sm("btn_view_upd", col_w - 16 - 54, "查看", w=54, accent=True),
            ]
        else:
            app_ver_right = [
                txt("ver", "cclash v0.1.2", col_w - 16 - 68 - 10 - 96, 10.5, size=11, color=t["sec"], family=FONT_UI, w=96, align="right"),
                btn_sm("btn_chk", col_w - 16 - 68, "检查更新", w=68, accent=True),
            ]

        g10_upd, h10_upd = build_section_group("Update", cy, "更新", [
            ("row_app_ver", "软件版本", app_ver_right),
            ("row_app_auto", "自动检查更新", hourly_schedule_ctrl("app_upd", col_w, "24", True, t, row_h=row_h)),
            ("row_geo", "分流数据库", [
                txt("ver", "2026-12", col_w - 16 - 54 - 10 - 54, 10.5, size=11, color=t["muted"], family=FONT_UI, w=54, align="right"),
                btn_sm("btn_upd", col_w - 16 - 54, "更新"),
            ]),
            ("row_geo_auto", "自动更新数据库", hourly_schedule_ctrl("geo_upd", col_w, "72", False, t, row_h=row_h)),
        ])
        kids.extend(g10_upd)
        cy += h10_upd + sec_gap

        g11_kern, _ = build_section_group("Kernel", cy, "内核", [
            ("row_kernel_ver", "内核版本", [
                txt("kver", "Mihomo 1.19.36", col_w - 16 - 130, 10.5, size=11, color=t["muted"], family=FONT_UI, w=130, align="right"),
            ]),
            ("row_log_lvl", "日志级别", [
                rect("dd_log_lvl", col_w - 16 - 88, ctl_y, 88, 24, fill=t["canvas"], stroke=t["card_b"], r=5.5, children=[
                    txt("val", "信息", 10, 4, size=11, color=t["text"]),
                    ic_chevron_down(66, 4, t["muted"]),
                ])
            ]),
            ("row_unified", "真实延迟测速", [toggle_switch("sw_uni", col_w - 16 - 30, sw_y, True, t)]),
            ("row_url", "测速地址", [
                fluent_text_box("in_url", col_w - 16 - 248, ctl_y, "https://www.gstatic.com/generate_204", t, w=248, h=24),
            ]),
            ("row_yaml", "配置覆写", [btn_sm("btn_edit_yaml", col_w - 16 - 54, "编辑")]),
            ("row_cfg_dir", "配置目录", [btn_sm("btn_open_dir", col_w - 16 - 54, "打开")]),
        ])
        kids.extend(g11_kern)

        kids.append(rect("Scroll_Track", CONTENT_W - 8, 12, 3.5, BODY_H - 24, fill=t["subtle"], r=2, opacity=0.5))
        kids.append(rect("Scroll_Thumb", CONTENT_W - 8, BODY_H - 12 - 196, 3.5, 196, fill=t["muted"], r=2, opacity=0.65))

        if downloading_row:
            kids.append(build_collapsed_piano_11(active_idx=9, visible_indices={8, 9, 10}))
        else:
            # Top-Right Hover-Expanded 11-Item Piano-Key Outline Card (120x278, x=730 -> 38px gap to 692)
            exp_items = [
                ("外观", "idle"),
                ("常规", "idle"),
                ("系统代理", "idle"),
                ("端口", "idle"),
                ("传输", "idle"),
                ("TUN", "idle"),
                ("订阅", "idle"),
                ("路由", "idle"),
                ("同步", "active"),
                ("更新", "hover"),
                ("内核", "idle"),
            ]
            ekids = []
            for idx, (lbl, st) in enumerate(exp_items):
                ey = 9 + idx * 23.5
                if st == "active":
                    rfill, bw, bh, bcol, tcol, twt = t["accent_soft"], 16, 3.0, t["accent"], t["accent"], 700
                elif st == "hover":
                    rfill, bw, bh, bcol, tcol, twt = t["nav_active"], 14, 2.5, t["text"], t["text"], 500
                else:
                    rfill, bw, bh, bcol, tcol, twt = "none", 11, 2.0, t["muted"], t["sec"], 400
                ekids.append(rect(f"exp_row_{idx}", 6, ey, 108, 22.5, fill=rfill, r=6, children=[
                    rect("tick", 10, round((22.5 - bh) / 2, 1), bw, bh, fill=bcol, r=bh / 2),
                    txt("lbl", lbl, 34, 3.5, size=11.5, color=tcol, weight=twt),
                ]))
            kids.append(rect("Piano_Outline_Expanded", 730, 24, 120, 278,
                             fill=t["card"], stroke=t["accent_b"], sw=1.2, r=12,
                             effects=shadow(t["shadow_lg"], dy=10, blur=26), children=ekids))

    return build_window(frame_name, x, t, active_nav="设置", title="设置",
                        content_children=kids, overlay_children=overlay_children,
                        update_state=update_state)


def artboard_07_settings_light(x):
    return build_settings_page("CCL-07_Settings_And_Theme_Matrix_Light", x, LIGHT, scroll_view="top")


def artboard_18_settings_network_light(x):
    return build_settings_page("CCL-18_Settings_Network_Light", x, LIGHT, scroll_view="mid")


def artboard_15_settings_piano_dark(x):
    return build_settings_page("CCL-15_Settings_PianoNav_Dark", x, DARK, scroll_view="bottom")


def artboard_27_settings_routing_light(x):
    return build_settings_page("CCL-27_Settings_Routing_Light", x, LIGHT, scroll_view="routing")


# ---------------------------------------------------------------------------
# Artboard 19: Dedicated DNS Page (Dark)
# ---------------------------------------------------------------------------

def artboard_19_dns_page_dark(x):
    t = DARK

    def d_seg(name, sx, sy, items, active_idx, h=26):
        pad = 2
        kids = []
        cx = pad
        for i, (opt, iw) in enumerate(items):
            is_act = (i == active_idx)
            kids.append(rect(f"s_{i}", cx, pad, iw, h - pad * 2,
                             fill=t["card"] if is_act else "none",
                             stroke=t["card_b"] if is_act else None,
                             r=5, children=[
                txt("t", opt, 0, 3.5, size=10.5, color=t["text"] if is_act else t["sec"],
                    weight=600 if is_act else 400, w=iw, align="center")
            ]))
            cx += iw
        return rect(name, sx, sy, cx + pad, h, fill=t["subtle"], stroke=t["card_b"], r=6.5, children=kids)

    # 1) Top Control Strip Card (24, 6, 820, 52) — ultra-concise single-word controls
    top_strip = rect("DNS_Control_Strip", 24, 6, 820, 52, fill=t["card"], stroke=t["card_b"], r=11, children=[
        txt("lbl_en", "接管", 16, 17, size=12.5, color=t["text"], weight=600),
        toggle_switch("sw_dns_en", 54, 18, True, t),
        vline("v1", 98, 14, 24, t["div"]),
        d_seg("dns_mode", 112, 13, [("Fake-IP", 58), ("Redir-Host", 68)], 0),
        txt("lbl_rule", "遵循规则", 258, 17, size=12, color=t["sec"], weight=500),
        toggle_switch("sw_rule", 316, 18, True, t),
        d_seg("dns_strat", 820 - 14 - 74 - 12 - 142, 13, [("智能", 46), ("最快", 46), ("手动", 46)], 0),
        rect("btn_dns_bench", 820 - 14 - 74, 12, 74, 28, fill=t["accent"], r=7, children=[
            ic_bolt(10, 6, "#FFFFFF"),
            txt("lbl", "测速", 30, 5.5, size=11.5, color="#FFFFFF", weight=600),
        ]),
    ])

    # 2) Two Side-by-Side Upstream Pool Cards (y=70, col_w=403, gap=14, h=342)
    def build_pool_card(cid, cx, title, rows, placeholder):
        pw = 403
        ckids = [
            txt("title", title, 16, 10, size=13.5, color=t["text"], weight=700),
            hline("hdiv", 0, 36, pw, t["div"]),
        ]
        ry = 36
        for idx, (uname, proto, host, lat, lstate, checked) in enumerate(rows):
            rkids = []
            if idx > 0:
                rkids.append(hline("div", 14, 0, pw - 28, t["div"]))
            if checked:
                rkids.append(rect("chk", 14, 15, 18, 18, fill=t["accent"], r=4.5, children=[
                    vec("v", 0, 0, "M4.5 9.2 L7.6 12.2 L13.6 6", stroke="#FFFFFF", sw=1.7)
                ]))
                p_bg, p_fg, p_bd = t["accent_soft"], t["accent"], t["accent_b"]
            else:
                rkids.append(rect("chk", 14, 15, 18, 18, fill=t["canvas"], stroke=t["card_b"], r=4.5))
                p_bg, p_fg, p_bd = t["subtle"], t["sec"], t["card_b"]

            rkids.append(txt("name", uname, 42, 7, size=12.5, color=t["text"], weight=600))
            px = 42 + visual_width(uname, 12.5) + 8
            ppill, _ = status_pill("proto", proto, px, 7, p_bg, p_fg, p_bd,
                                   size=9.5, px=5.5, h=17, r=4.5, family=FONT_UI, weight=600)
            rkids.append(ppill)
            rkids.append(txt("host", host, 42, 27, size=10.5, color=t["muted"], family=FONT_UI))
            lcol = t["danger"] if lstate == "err" else t["ok"]
            lfam = FONT_UI if lstate == "err" else FONT_UI
            rkids.append(txt("lat", lat, pw - 16 - 58, 16, size=11.5, color=lcol,
                             weight=600 if (checked or lstate == "err") else 500,
                             family=lfam, w=58, align="right"))
            ckids.append(rect(f"r_{idx}", 0, ry, pw, 48, fill="none", children=rkids))
            ry += 48

        ckids.extend([
            hline("bdiv", 0, 280, pw, t["div"]),
            fluent_text_box(f"in_{cid}", 14, 294, placeholder, t, w=311, h=30, placeholder=True),
            rect(f"btn_add_{cid}", 333, 294, 56, 30, fill=t["accent_soft"], stroke=t["accent_b"], r=7, children=[
                txt("lbl", "添加", 0, 6.5, size=11.5, color=t["accent"], weight=600, w=56, align="center")
            ]),
        ])
        return rect(f"Pool_{cid}", cx, 70, pw, 342, fill=t["card"], stroke=t["card_b"], r=11, children=ckids)

    cn_card = build_pool_card("CN", 24, "国内上游", [
        ("阿里 DNS", "DoH", "dns.alidns.com", "11 ms", "ok", True),
        ("腾讯 DNSPod", "DoH", "doh.pub", "15 ms", "ok", True),
        ("火山引擎", "DoH", "dns.volcengine.com", "22 ms", "ok", False),
        ("阿里公共", "UDP", "223.5.5.5", "9 ms", "ok", False),
        ("114 公共", "UDP", "114.114.114.114", "超时", "err", False),
    ], "https://... · tls://... · IP")

    intl_card = build_pool_card("INTL", 441, "海外上游", [
        ("Cloudflare", "DoH", "cloudflare-dns.com", "24 ms", "ok", True),
        ("Google", "DoH", "dns.google", "31 ms", "ok", True),
        ("AdGuard", "DoH", "dns.adguard-dns.com", "39 ms", "ok", False),
        ("Quad9", "DoH", "dns.quad9.net", "48 ms", "ok", False),
        ("OpenDNS", "DoH", "doh.opendns.com", "受污染", "err", False),
    ], "https://... · tls://...")

    # 3) Bottom Fake-IP Exempt Card (24, 424, 820, 160)
    exempt_row1 = ["+.lan", "+.local", "+.corp", "+.home.arpa", "+.ts.net", "+.msftconnecttest.com"]
    exempt_row2 = ["time.windows.com", "+.stun.*.*"]
    fkids = [
        txt("title", "Fake-IP 豁免", 16, 13, size=13, color=t["text"], weight=700),
        rect("btn_reset_fk", 820 - 16 - 52, 10, 52, 24, fill=t["subtle"], stroke=t["card_b"], r=6, children=[
            txt("t", "重置", 0, 4, size=11, color=t["sec"], weight=500, w=52, align="center")
        ]),
    ]

    def build_chip_row(tags, y_pos, prefix):
        cx = 16
        out = []
        for idx, tg in enumerate(tags):
            tw = visual_width(tg, 11, mono=False)
            cw = tw + 28
            out.append(rect(f"{prefix}_{idx}", cx, y_pos, cw, 24, fill=t["subtle"], stroke=t["card_b"], r=6, children=[
                txt("t", tg, 9, 4.5, size=11, color=t["text"], family=FONT_UI),
                ic_close_sm(cw - 16, 6, t["muted"]),
            ]))
            cx += cw + 8
        return out

    fkids.extend(build_chip_row(exempt_row1, 46, "fk1"))
    fkids.extend(build_chip_row(exempt_row2, 78, "fk2"))
    fkids.extend([
        fluent_text_box("in_fakeip", 16, 116, "+.example.internal", t, w=240, h=28, placeholder=True),
        rect("btn_add_fk", 264, 116, 56, 28, fill=t["accent_soft"], stroke=t["accent_b"], r=7, children=[
            txt("lbl", "添加", 0, 5.5, size=11.5, color=t["accent"], weight=600, w=56, align="center")
        ]),
    ])
    fakeip_card = rect("FakeIP_Exempt_Card", 24, 424, 820, 160, fill=t["card"], stroke=t["card_b"], r=11, children=fkids)

    return build_window("CCL-19_DNS_Page_Dark", x, t, active_nav="DNS", title="DNS",
                        content_children=[top_strip, cn_card, intl_card, fakeip_card])


# ---------------------------------------------------------------------------
# Artboard 21: Dedicated Sync & Snapshot Page (Light)
# ---------------------------------------------------------------------------

def artboard_21_sync_page_light(x):
    return build_sync_workspace("CCL-21_Sync_Page_Light", x, LIGHT,
                                show_float=False, show_pull_tooltip=True)


def artboard_25_sync_webdav_float_dark(x):
    return build_sync_workspace("CCL-25_Sync_WebDAV_Float_Dark", x, DARK,
                                show_float=True, show_pull_tooltip=False)


def build_sync_workspace(name, x, t, show_float=False, show_pull_tooltip=False):
    # Crisp vector icon helpers for Sync action toolbar & snapshot rows
    def ic_pencil_sm(ix, iy, c):
        return rect("ic_pencil", ix, iy, 13, 13, fill="none", clip=False, children=[
            vec("body", 0, 0, "M9.4 2.0 L11.0 3.6 L4.8 9.8 L2.2 10.6 L3.0 8.0 Z", stroke=c, sw=1.25),
            vec("collar", 0, 0, "M7.9 3.5 L9.5 5.1", stroke=c, sw=1.15),
        ])

    def ic_export_out(ix, iy, c):
        return ic_box("ic_export", ix, iy, [
            vec("box", 0, 0,
                "M12.5 9.2 V11.8 C12.5 12.6 11.9 13.2 11.1 13.2 H4.2 "
                "C3.4 13.2 2.8 12.6 2.8 11.8 V4.9 C2.8 4.1 3.4 3.5 4.2 3.5 H6.8",
                stroke=c, sw=1.35),
            vec("arr", 0, 0, "M9.3 2.8 H13.2 V6.7 M13.0 3.0 L7.6 8.4", stroke=c, sw=1.35),
        ])

    def ic_folder_open(ix, iy, c):
        return ic_box("ic_folder_res", ix, iy, [
            vec("f", 0, 0,
                "M2.2 4.6 C2.2 3.8 2.8 3.2 3.6 3.2 H6.3 L7.6 4.7 H12.4 "
                "C13.2 4.7 13.8 5.3 13.8 6.1 V11.7 C13.8 12.5 13.2 13.1 12.4 13.1 H3.6 "
                "C2.8 13.1 2.2 12.5 2.2 11.7 Z",
                stroke=c, sw=1.3),
            vec("in_arr", 0, 0, "M8 10.8 V7.2 M6.2 9.0 L8 7.2 L9.8 9.0", stroke=c, sw=1.25),
        ])

    def ic_cloud_down(ix, iy, c):
        return ic_box("ic_cloud_pull", ix, iy, [
            vec("cld", 0, 0,
                "M4.5 11.0 H3.8 C2.4 11.0 1.5 10.0 1.5 8.8 C1.5 7.6 2.3 6.7 3.5 6.5 "
                "C3.9 4.4 5.7 2.9 7.9 2.9 C10.0 2.9 11.7 4.3 12.2 6.2 "
                "C13.5 6.4 14.5 7.4 14.5 8.7 C14.5 10.0 13.5 11.0 12.1 11.0 H11.5",
                stroke=c, sw=1.35),
            vec("arr", 0, 0, "M8 7.4 V13.2 M5.8 11.0 L8 13.2 L10.2 11.0", stroke=c, sw=1.35),
        ])

    def ic_cloud_up(ix, iy, c):
        return ic_box("ic_cloud_up", ix, iy, [
            vec("cld", 0, 0,
                "M4.5 11.0 H3.8 C2.4 11.0 1.5 10.0 1.5 8.8 C1.5 7.6 2.3 6.7 3.5 6.5 "
                "C3.9 4.4 5.7 2.9 7.9 2.9 C10.0 2.9 11.7 4.3 12.2 6.2 "
                "C13.5 6.4 14.5 7.4 14.5 8.7 C14.5 10.0 13.5 11.0 12.1 11.0 H11.5",
                stroke=c, sw=1.35),
            vec("arr", 0, 0, "M8 13.2 V7.4 M5.8 9.6 L8 7.4 L10.2 9.6", stroke=c, sw=1.35),
        ])

    def ic_rollback(ix, iy, c):
        return ic_box("ic_rollback", ix, iy, [
            vec("arc", 0, 0, "M3.4 8.2 A4.7 4.7 0 1 0 4.9 4.5 L3.2 6.1", stroke=c, sw=1.35),
            vec("head", 0, 0, "M3.2 3.5 V6.2 H5.9", stroke=c, sw=1.35),
        ])

    # 1) Top WebDAV Bar (820x56, x=24, y=8, r=12)
    #    Left: clickable WebDAV endpoint pill (URL + edit pencil)
    #    Right: symmetrical 2 | 2 pure action icons [导出 恢复 | 拉取 上传]
    ep_url = "https://dav.example.com/cclash"
    ep_url_w = visual_width(ep_url, 11.5, mono=False)
    ep_pill_w = 10 + ep_url_w + 10 + 13 + 10
    header_card = rect("Sync_Header_Card", 24, 8, 820, 56, fill=t["card"], stroke=t["card_b"], r=12, children=[
        circle("wd_dot", 16, 24, 8, fill=t["ok"]),
        txt("wd_title", "WebDAV", 32, 19, size=13.5, color=t["text"], weight=700),
        rect("btn_webdav_endpoint", 104, 14, ep_pill_w, 28,
             fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            txt("wd_url", ep_url, 10, 6.5, size=11.5, color=t["text"], family=FONT_UI),
            ic_pencil_sm(10 + ep_url_w + 10, 7.5, t["sec"]),
        ]),

        # Group 1 (Local): Export & Restore (x=655, 691)
        rect("btn_icon_export", 655, 13, 30, 30, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            ic_export_out(7, 7, t["sec"]),
        ]),
        rect("btn_icon_restore", 691, 13, 30, 30, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            ic_folder_open(7, 7, t["sec"]),
        ]),
        vline("sep_mid", 729, 20, 16, t["div"]),

        # Group 2 (Cloud): Pull & Primary Upload (x=738, 774 -> right=804)
        rect("btn_icon_pull", 738, 13, 30, 30,
             fill=t["nav_active"] if show_pull_tooltip else t["card"],
             stroke=t["accent_b"] if show_pull_tooltip else t["card_b"], r=7, children=[
            ic_cloud_down(7, 7, t["accent"] if show_pull_tooltip else t["sec"]),
        ]),
        rect("btn_icon_upload", 774, 13, 30, 30, fill=t["accent"], r=7, children=[
            ic_cloud_up(7, 7, "#FFFFFF"),
        ]),
    ])

    # 2) Unified Cloud & Local Snapshot Cards (y=80 heading; 5x 820x60 cards at y=108..448)
    snapshots = [
        ("Desktop-Win11", False, "云端", True, "4 订阅 · 28 规则 · DNS  ·  12 分钟前", True),
        ("Android-Phone", False, "云端", False, "4 订阅 · 28 规则 · DNS  ·  昨天 22:15", False),
        ("Laptop-Work", False, "云端", False, "3 订阅 · 25 规则 · DNS  ·  3 天前", False),
        ("Home-MiniPC", False, "云端", False, "4 订阅 · 28 规则 · DNS  ·  5 天前", False),
        ("backup-20261220.cclash", True, "本地", False, "3 订阅 · 22 规则 · DNS · 本机设置  ·  2026-12-20", False),
    ]
    snap_cards = []
    for idx, (title, mono_title, src_tag, is_latest, subline, active) in enumerate(snapshots):
        cy = 108 + idx * 70
        tw = visual_width(title, 13.5, mono=False)
        px = 16 + tw + 14
        if src_tag == "云端":
            src_pill, sw_p = status_pill(f"src_{idx}", src_tag, px, 12,
                                         t["accent_soft"], t["accent"], t["accent_b"],
                                         size=10.5, px=7, h=20, r=5, weight=600)
        else:
            src_pill, sw_p = status_pill(f"src_{idx}", src_tag, px, 12,
                                         t["subtle"], t["sec"], t["card_b"],
                                         size=10.5, px=7, h=20, r=5, weight=500)
        act_icon = ic_export_out(6, 6, t["sec"]) if is_latest else ic_rollback(6, 6, t["sec"])
        ckids = [
            txt("title", title, 16, 12, size=13.5, color=t["text"], weight=600,
                family=FONT_UI),
            src_pill,
            txt("sub", subline, 16, 35, size=11.5, color=t["muted"]),
            rect(f"act_{idx}", 804 - 28 - 6 - 28, 16, 28, 28,
                 fill=t["subtle"], stroke=t["card_b"], r=7, children=[act_icon]),
            rect(f"del_{idx}", 804 - 28, 16, 28, 28,
                 fill=t["subtle"], stroke=t["card_b"], r=7, children=[
                ic_close(6, 6, t["muted"]),
            ]),
        ]
        if is_latest:
            lat_pill, _ = status_pill(f"lat_{idx}", "最新", px + sw_p + 6, 12,
                                      t["ok_bg"], t["ok"], t["ok_b"],
                                      size=10.5, px=7, h=20, r=5, weight=600)
            ckids.insert(2, lat_pill)
        if active:
            ckids.insert(0, rect("bar", 0, 12, 3, 36, fill=t["accent"], r=1.5))

        snap_cards.append(rect(f"Snap_Card_{idx}", 24, cy, 820, 60,
                               fill=t["card"],
                               stroke=t["accent"] if active else t["card_b"],
                               sw=1.3 if active else 1.0, r=12, children=ckids))

    kids = [
        header_card,
        txt("snap_hdr", "快照记录", 24, 80, size=13.5, color=t["text"], weight=700),
        *snap_cards,
    ]
    if show_pull_tooltip:
        kids.append(rect("Pull_Hover_Tooltip", 755, 55, 44, 22, fill=t["text"], r=6,
                         effects=shadow(t["shadow"], dy=3, blur=10), children=[
            txt("t", "拉取", 0, 3.5, size=11, color=t["card"], weight=500, w=44, align="center"),
        ]))

    overlay = None
    if show_float:
        pw, ph = 420, 286
        px_f = SB_W + round((CONTENT_W - pw) / 2)
        py_f = round((H - ph) / 2)
        pop_kids = [
            rect("pop_hdr", 0, 0, pw, 38, fill=t["sidebar"], children=[
                hline("hdr_div", 0, 37, pw, t["div"]),
                ic_grip(18, 11, t["muted"]),
                txt("m_title", "WebDAV 连接", 38, 9, size=13.5, color=t["text"], weight=700),
                rect("m_close", pw - 38, 6, 26, 26, fill="none", r=6, children=[
                    ic_close(5, 5, t["muted"])
                ]),
            ]),
            rect("r_url", 0, 56, pw, 42, fill="none", children=[
                txt("lbl", "地址", 20, 11, size=12, color=t["sec"], weight=500),
                fluent_text_box("pop_url", 82, 7, "https://dav.example.com/cclash", t, w=318, h=28),
            ]),
            rect("r_user", 0, 104, pw, 42, fill="none", children=[
                txt("lbl", "账号", 20, 11, size=12, color=t["sec"], weight=500),
                fluent_text_box("pop_user", 82, 7, "user@example.com", t, w=318, h=28),
            ]),
            rect("r_pass", 0, 152, pw, 42, fill="none", children=[
                txt("lbl", "密码", 20, 11, size=12, color=t["sec"], weight=500),
                fluent_text_box("pop_pass", 82, 7, "••••••••••••", t, w=318, h=28),
            ]),
            hline("pop_div", 0, 218, pw, t["div"]),
            rect("btn_pop_test", 20, 234, 62, 32, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
                txt("t", "测试", 0, 7, size=12, color=t["text"], weight=500, w=62, align="center")
            ]),
            circle("pop_ok_dot", 94, 246.5, 7, fill=t["ok"]),
            txt("pop_ms", "18 ms", 106, 242, size=11.5, color=t["text"], family=FONT_UI),
            rect("btn_pop_cancel", pw - 20 - 72 - 8 - 68, 234, 68, 32,
                 fill=t["card"], stroke=t["card_b"], r=7, children=[
                txt("t", "取消", 0, 7, size=12, color=t["sec"], weight=500, w=68, align="center")
            ]),
            rect("btn_pop_save", pw - 20 - 72, 234, 72, 32, fill=t["accent"], r=7, children=[
                txt("t", "保存", 0, 7, size=12, color="#FFFFFF", weight=600, w=72, align="center")
            ]),
        ]
        overlay = [
            rect("WebDAV_Conn_Float", px_f, py_f, pw, ph, fill=t["card"], stroke=t["accent_b"],
                 sw=1.25, r=12, effects=shadow(t["shadow_lg"], dy=14, blur=36), children=pop_kids),
        ]

    return build_window(name, x, t, active_nav="同步", title="同步",
                        content_children=kids, overlay_children=overlay)


# ---------------------------------------------------------------------------
# Unified Rules Page Helpers: [自定义规则 › 内置规则 › 订阅规则]
# ---------------------------------------------------------------------------

RULE_PACK_CATEGORIES = [
    "全部", "内网", "办公", "系统", "游戏", "学术", "开发", "AI", "通讯", "影音", "下载",
]

RULE_PACKS_ALL_28 = [
    # 1-14 (CCL-08_Rules_Light — Default-ON 术语汉化 shows → 直连)
    ("局域网", "内网 · NAS · 路由器", "direct", "直连", False),
    ("异地组网", "Tailscale · ZeroTier", "direct", "直连", False),
    ("腾讯通讯", "微信 · QQ · 腾讯会议", "direct", "直连", False),
    ("国内协作", "飞书 · 钉钉 · WPS", "direct", "直连", False),
    ("网银支付", "银行 · 证券 · 支付宝", "direct", "直连", False),
    ("Windows 更新", "系统更新 · 商店 · Office", "direct", "直连", False),
    ("微软服务", "账号 · Bing · Copilot", "direct", "直连", False),
    ("OneDrive", "OneDrive 云盘", "direct", "直连", False),
    ("Apple 服务", "iCloud · Apple Music", "direct", "直连", False),
    ("游戏下载", "Steam · Epic · 战网下载", "direct", "直连", False),
    ("Steam 商店", "商店 · 社区 · 创意工坊", "proxy", "游戏专线", False),
    ("WeGame", "WeGame · 英雄联盟", "direct", "直连", False),
    ("网游加速器", "UU · 雷神 · 奇游", "direct", "直连", False),
    ("国内学术", "知网 · 万方 · edu.cn", "direct", "直连", False),
    # 15-28
    ("国际期刊", "IEEE · Elsevier · Nature", "direct", "直连", False),
    ("海外学术", "Google 学术 · arXiv · Overleaf", "proxy", "学术节点", False),
    ("GitHub", "git · gh · GitLab", "proxy", "GitHub", True),
    ("容器镜像", "Docker Hub · GHCR · Quay", "proxy", "节点选择", False),
    ("开发包源", "PyPI · npm · Cargo", "proxy", "节点选择", False),
    ("国际大模型", "Claude · OpenAI · Cursor", "proxy", "固定地区", False),
    ("国产大模型", "DeepSeek · 豆包 · 千问", "direct", "直连", False),
    ("Google 服务", "Google · Gmail · Drive", "proxy", "节点选择", False),
    ("Telegram", "Telegram", "proxy", "电报消息", False),
    ("国际社交", "Discord · X · Reddit", "proxy", "节点选择", False),
    ("国内影音", "B站 · 抖音 · 网易云", "direct", "直连", False),
    ("国际流媒体", "YouTube · Netflix · Spotify", "proxy", "流媒体", False),
    ("国内网盘", "百度网盘 · 阿里云盘 · 夸克", "direct", "直连", False),
    ("PT 种子", "qBittorrent · 迅雷 · PT", "direct", "直连", False),
]


def rules_pipeline_bar(x, y, active_idx, enabled_tuple, t):
    """Symmetrical 3-stage routing pipeline bar: [自定义规则 ●] › [内置规则 ●] › [订阅规则 ●] (h=34)."""
    stages = [
        ("自定义规则", 118),
        ("内置规则", 110),
        ("订阅规则", 110),
    ]
    pad = 3
    chev_w = 12
    h = 34
    inner_h = h - pad * 2  # 28
    kids = []
    cx = pad

    for i, (label, sw) in enumerate(stages):
        is_act = (i == active_idx)
        is_on = enabled_tuple[i]

        if is_act:
            c_fill = t["card"]
            c_stroke = t["accent"]
            c_sw = 1.25
            t_col = t["text"] if is_on else t["sec"]
            t_wt = 600
        else:
            c_fill = "none"
            c_stroke = None
            c_sw = 1.0
            t_col = t["sec"] if is_on else t["muted"]
            t_wt = 500 if is_on else 400

        sw_fill = t["accent"] if is_on else t["switch_off"]
        sw_op = (1.0 if is_act else 0.78) if is_on else 1.0
        kx = 14 if is_on else 2
        mini_sw = rect(f"stage_sw_{i}", sw - 7 - 26, 7, 26, 14, fill=sw_fill, r=7, opacity=sw_op, children=[
            circle("knob", kx, 2, 10, fill=t["knob"])
        ])

        kids.append(rect(f"stage_{i}", cx, pad, sw, inner_h, fill=c_fill, stroke=c_stroke, sw=c_sw, r=6.5, children=[
            txt("lbl", label, 9, 5.5, size=11.5, color=t_col, weight=t_wt),
            mini_sw,
        ]))
        cx += sw

        if i < len(stages) - 1:
            kids.append(rect(f"chev_{i}", cx, pad, chev_w, inner_h, fill="none", clip=False, children=[
                ic_chevron_right(-2, 6, t["muted"])
            ]))
            cx += chev_w

    total_w = cx + pad
    return rect("rules_pipeline_track", x, y, total_w, h, fill=t["subtle"], stroke=t["card_b"], r=9, children=kids), total_w


def build_rules_toolbar(t, active_idx, enabled_tuple, detail_idx=0, view_mode="grid"):
    pipe_bar, _ = rules_pipeline_bar(24, 6, active_idx, enabled_tuple, t)
    kids = [
        hline("tb_div", 0, 45, CONTENT_W, t["div"]),
        pipe_bar,
    ]
    if active_idx == 1:
        # Built-in Rules: [Search 148] [简略 | 详细 86] [⊞ | ☰ 60] [重置 50] on 24px master plumb line
        rx_reset = CONTENT_W - 24 - 50
        rx_view = rx_reset - 8 - 60
        rx_det = rx_view - 8 - 86
        rx_search = rx_det - 8 - 148
        det_seg, _ = segmented_control("detail_seg", rx_det, 9, ["简略", "详细"], detail_idx, t, h=28, item_w=40)
        is_grid = (view_mode == "grid")
        view_sw = rect("rules_view_toggle", rx_view, 9, 60, 28, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            rect("v_grid", 3, 3, 26, 22, fill=t["card"] if is_grid else "none",
                 stroke=t["card_b"] if is_grid else None, r=5, children=[
                ic_grid_view(5, 3, t["text"] if is_grid else t["muted"])
            ]),
            rect("v_list", 31, 3, 26, 22, fill=t["card"] if not is_grid else "none",
                 stroke=t["card_b"] if not is_grid else None, r=5, children=[
                ic_list_view(5, 3, t["text"] if not is_grid else t["muted"])
            ]),
        ])
        kids.extend([
            rect("search_box", rx_search, 9, 148, 28,
                 fill=t["card"], stroke=t["card_b"], r=7, children=[
                ic_search(8, 6, t["muted"]),
                txt("ph", "搜索...", 28, 6, size=11.5, color=t["muted"]),
            ]),
            det_seg,
            view_sw,
            rect("btn_reset", rx_reset, 9, 50, 28,
                 fill=t["subtle"], stroke=t["card_b"], r=7, children=[
                txt("lbl", "重置", 0, 6, size=11.5, color=t["sec"], weight=500, w=50, align="center"),
            ]),
        ])
    elif active_idx == 0:
        # Custom Rules: [Search] [+ 新建]
        kids.extend([
            rect("search_box", CONTENT_W - 24 - 76 - 8 - 180, 9, 180, 28,
                 fill=t["card"], stroke=t["card_b"], r=7, children=[
                ic_search(8, 6, t["muted"]),
                txt("ph", "搜索...", 28, 6, size=11.5, color=t["muted"]),
            ]),
            rect("btn_new_rule", CONTENT_W - 24 - 76, 9, 76, 28, fill=t["accent"], r=7, children=[
                ic_plus(10, 6, "#FFFFFF"),
                txt("lbl", "新建", 29, 5, size=12, color="#FFFFFF", weight=600),
            ]),
        ])
    else:
        # Subscription Rules: [Search]
        kids.append(rect("search_box", CONTENT_W - 24 - 180, 9, 180, 28,
                         fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_search(8, 6, t["muted"]),
            txt("ph", "搜索...", 28, 6, size=11.5, color=t["muted"]),
        ]))
    return rect("Rules_Toolbar_46px", 0, 0, CONTENT_W, 46, fill=t["canvas"], children=kids)


def build_rules_builtin_page(frame_name, x, t, packs_slice, enabled_tuple=(True, True, True), scroll_bottom=False):
    toolbar = build_rules_toolbar(t, active_idx=1, enabled_tuple=enabled_tuple)

    # Left 128px Category Rail (11 pure single-noun rows inside BODY_H)
    rail_w = 128
    rail_h = BODY_H - 46
    rail_kids = [vline("rail_div", rail_w - 1, 0, rail_h, t["div"])]
    ry = 8
    for i, cat_name in enumerate(RULE_PACK_CATEGORIES):
        sel = (i == 0)
        rkids = [
            txt("cn", cat_name, 14, 6.5, size=12, color=t["text"] if sel else t["sec"],
                weight=600 if sel else 500),
        ]
        if sel:
            rkids.insert(0, rect("ind", 0, 6, 3, 18, fill=t["accent"], r=1.5))
        rail_kids.append(rect(f"cat_{i}", 8, ry, rail_w - 16, 30,
                              fill=t["nav_active"] if sel else "none", r=7, children=rkids))
        ry += 32

    rail = rect("Category_Rail_128px", 0, 46, rail_w, rail_h, fill=t["sidebar"], children=rail_kids)

    # Right 740px Card Canvas (2 cols x 7 rows = 14 spacious 348x66 cards -> 518 <= 558)
    rc_w = CONTENT_W - rail_w  # 740
    rc_kids = []
    card_w = 348
    card_h = 66
    gap_x = 12
    gap_y = 8
    start_y = 8

    for idx, (title, subtag, state, target, target_mono) in enumerate(packs_slice):
        row = idx // 2
        col = idx % 2
        cx = 16 + col * (card_w + gap_x)
        cy = start_y + row * (card_h + gap_y)

        if state == "proxy":
            c_fill, c_stroke, c_sw = t["card"], t["accent_b"], 1.25
            t_col, target_col, bar_col = t["text"], t["accent"], t["accent"]
        elif state == "direct":
            c_fill, c_stroke, c_sw = t["card"], t["ok_b"], 1.25
            t_col, target_col, bar_col = t["text"], t["ok"], t["ok"]
        else:
            c_fill, c_stroke, c_sw = t["card"], t["card_b"], 1.0
            t_col, target_col, bar_col = t["sec"], t["muted"], None

        pill_node, _ = three_state_pill(f"pill_{idx}", card_w - 12 - 96, 10, state, t)

        ckids = [
            txt("title", title, 14, 11, size=13, color=t_col, weight=600),
            pill_node,
            txt("sub", subtag, 14, 40, size=11, color=t["muted"]),
        ]
        if bar_col:
            ckids.insert(0, rect("accent_bar", 0, 11, 3, card_h - 22, fill=bar_col, r=1.5))

        if state == "proxy":
            tw = visual_width(target, 10.5, mono=False)
            arr_x = card_w - 12 - tw - 14
            ckids.append(ic_arrow_sm(arr_x, 40.5, target_col))
            ckids.append(txt("tgt", target, card_w - 12 - tw, 40, size=10.5,
                             color=target_col, weight=600,
                             family=FONT_UI))

        rc_kids.append(rect(f"pack_card_{idx}", cx, cy, card_w, card_h,
                            fill=c_fill, stroke=c_stroke, sw=c_sw, r=10, children=ckids))

    track_h = rail_h - 24
    thumb_h = track_h // 2
    thumb_y = 12 + (track_h - thumb_h if scroll_bottom else 0)
    rc_kids.append(rect("Scroll_Track", rc_w - 8, 12, 4, track_h, fill=t["subtle"], r=2, opacity=0.45))
    rc_kids.append(rect("Scroll_Thumb", rc_w - 8, thumb_y, 4, thumb_h, fill=t["muted"], r=2, opacity=0.65))

    right_canvas = rect("RulePacks_Grid_Canvas", rail_w, 46, rc_w, rail_h, fill=t["canvas"], children=rc_kids)
    return build_window(frame_name, x, t, active_nav="规则", title="规则",
                        content_children=[toolbar, rail, right_canvas])


# ---------------------------------------------------------------------------
# Artboard 8: Rules — Built-in Rules Stage (Light, All 3 Stages ON, Cards 1..14)
# ---------------------------------------------------------------------------

def artboard_08_rules_light(x):
    return build_rules_builtin_page(
        "CCL-08_Rules_Light", x, LIGHT, RULE_PACKS_ALL_28[:14],
        enabled_tuple=(True, True, True), scroll_bottom=False,
    )


# ---------------------------------------------------------------------------
# Artboard 9: Logs (Dark)
# ---------------------------------------------------------------------------

def artboard_09_logs_dark(x):
    t = DARK
    lvl_seg, _ = segmented_control("log_levels", 24, 6, ["全部", "信息", "警告", "错误"], 0, t, h=28, item_w=46)
    toolbar = rect("Logs_Toolbar_40px", 0, 0, CONTENT_W, 40, fill=t["canvas"], children=[
        hline("tb_div", 0, 39, CONTENT_W, t["div"]),
        lvl_seg,
        rect("search_box", CONTENT_W - 24 - 60 - 8 - 68 - 8 - 180, 6, 180, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_search(8, 6, t["muted"]),
            txt("ph", "搜索日志...", 28, 6, size=11.5, color=t["muted"]),
        ]),
        rect("btn_pause", CONTENT_W - 24 - 60 - 8 - 68, 6, 68, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_pause(9, 6, t["sec"]),
            txt("lbl", "暂停", 29, 6, size=11.5, color=t["text"], weight=500),
        ]),
        rect("btn_clear", CONTENT_W - 24 - 60, 6, 60, 28,
             fill=t["card"], stroke=t["card_b"], r=7, children=[
            txt("lbl", "清空", 0, 6, size=11.5, color=t["sec"], weight=500, w=60, align="center")
        ]),
    ])

    log_entries = [
        ("15:24:01", "INFO", "[TCP] 127.0.0.1:53912 --> api.anthropic.com:443 match DomainSuffix(anthropic.com) -> AI 服务[US 01]", False),
        ("15:24:02", "INFO", "[DNS] resolve api.anthropic.com A -> 160.79.104.10 (18ms, DoH 223.5.5.5)", False),
        ("15:24:03", "INFO", "[TCP] 127.0.0.1:53918 --> github.com:443 match DomainSuffix(github.com) -> GitHub[日本大阪 02]", False),
        ("15:24:05", "INFO", "[TCP] 127.0.0.1:53924 --> szshort.weixin.qq.com:80 match Geosite(cn) -> DIRECT", False),
        ("15:24:08", "WARN", "[Proxy] dial 日本东京 04 (tls://jp04.nebula.edge:443) timeout after 3000ms", False),
        ("15:24:08", "INFO", "[URLTest] 自动选择 switched active proxy 日本东京 04 -> 香港 IEPL 02 (24ms)", True),
        ("15:24:10", "INFO", "[TCP] 127.0.0.1:53931 --> copilot-proxy.githubusercontent.com:443 match DomainKeyword(github) -> GitHub", False),
        ("15:24:11", "INFO", "[UDP] 198.18.0.1:61402 --> 149.154.167.91:443 match GeoIP(telegram) -> 电报消息[新加坡 BGP 01]", False),
        ("15:24:12", "INFO", "[DNS] resolve static.crates.io AAAA -> 2a04:4e42:400::647 (22ms, FakeIP 198.18.0.42)", False),
        ("15:24:14", "INFO", "[TCP] 127.0.0.1:53940 --> static.crates.io:443 match DomainSuffix(crates.io) -> 节点选择[日本东京 01]", False),
        ("15:24:16", "ERR ", "[TLS] handshake failed for legacy-node.example:8443: x509: certificate has expired", False),
        ("15:24:17", "INFO", "[TCP] 127.0.0.1:53947 --> generativelanguage.googleapis.com:443 match Geosite(google) -> AI 服务[US 01]", False),
        ("15:24:19", "INFO", "[TUN] stack=mixed interface=Mihomo mtu=9000 active sessions=23", False),
        ("15:24:20", "WARN", "[DNS] upstream 8.8.8.8:53 slow response (412ms), fallback to 223.5.5.5", False),
        ("15:24:22", "INFO", "[TCP] 127.0.0.1:53955 --> internal-api-lark.feishu.cn:443 match ProcessName(feishu.exe) -> DIRECT", False),
        ("15:24:24", "INFO", "[TCP] 127.0.0.1:53960 --> objects.githubusercontent.com:443 match DomainSuffix(github.com) -> GitHub", False),
        ("15:24:25", "INFO", "[Rule] hot-reloaded priority rules (9 rules, 1 disabled) in 4.2ms", False),
        ("15:24:27", "INFO", "[TCP] 127.0.0.1:53966 --> api.openai.com:443 match DomainSuffix(openai.com) -> AI 服务[美国圣何塞 01]", False),
        ("15:24:29", "INFO", "[TCP] 127.0.0.1:53971 --> 1.1.1.1:853 match Match() -> 节点选择[日本东京 01]", False),
    ]

    kids = [toolbar]
    ry = 48
    row_h = 30
    for idx, (ts, lvl, msg, sel) in enumerate(log_entries):
        if ry + row_h > BODY_H - 6:
            break
        lv_clean = lvl.strip()
        if lv_clean == "WARN":
            lcol = t["warn"]
        elif lv_clean == "ERR":
            lcol = t["danger"]
        else:
            lcol = t["accent"]

        rkids = [
            txt("ts", ts, 24, 7, size=11, color=t["muted"], family=FONT_MONO),
            txt("lv", lv_clean, 94, 7, size=11, color=lcol, weight=700, family=FONT_MONO),
            txt("mg", msg, 138, 7, size=11, color=t["text"] if sel else t["sec"], family=FONT_MONO),
        ]
        if sel:
            rkids.insert(0, rect("sel_bar", 0, 0, 2.5, row_h, fill=t["accent"]))
        kids.append(rect(f"log_{idx}", 0, ry, CONTENT_W, row_h,
                         fill=t["accent_soft"] if sel else "none", children=rkids))
        ry += row_h

    return build_window("CCL-09_Logs_Dark", x, t, active_nav="日志", title="日志",
                        content_children=kids)


# ---------------------------------------------------------------------------
# Artboard 10: TUN Whitelist / Blacklist Configuration Modal (Dark)
# ---------------------------------------------------------------------------

def artboard_10_tun_scope_modal_dark(x):
    t = DARK

    # Background: Dark Overview with TUN active (clean "运行中" status, zero redundant jargon)
    bg_content = build_overview_content(
        DARK, tun_on=True, active_group="AI 服务",
        dl_speed="12.6 MB/s", ul_speed="842 KB/s",
        conn_cnt="23", total_traffic="4.18 GB",
        exit_code="US", exit_name="美国圣何塞 01", exit_ms="142 ms", exit_ms_col=DARK["warn"],
        exit_ip="45.77.182.91 · San Jose",
        toast_msg=None,
    )

    # Centered draggable floating window over main content pane (zero backdrop dimming)
    mw = 480
    mh = 412
    mx = SB_W + round((CONTENT_W - mw) / 2)
    my = round((H - mh) / 2)

    # Mode segmented bar: [全部 | 白名单 | 黑名单] (440x32)
    mode_opts = ["全部", "白名单", "黑名单"]
    mode_kids = []
    for i, opt in enumerate(mode_opts):
        is_act = (i == 1)
        ox = 4 + i * 144
        mode_kids.append(rect(f"mseg_{i}", ox, 3, 144, 26,
                              fill=t["accent_soft"] if is_act else "none",
                              stroke=t["accent_b"] if is_act else None,
                              r=6, children=[
            txt("t", opt, 0, 5, size=12, color=t["accent"] if is_act else t["sec"],
                weight=600 if is_act else 400, w=144, align="center")
        ]))
    mode_bar = rect("Mode_Segmented_Bar", 20, 54, 440, 32, fill=t["subtle"], stroke=t["card_b"], r=8, children=mode_kids)

    # Quick-pick preset chips
    def preset_chip(name, cx, cy, label, selected):
        tw = visual_width(label, 11.5)
        cw = 26 + tw + 10
        bg = t["accent_soft"] if selected else t["subtle"]
        bd = t["accent_b"] if selected else t["card_b"]
        fg = t["accent"] if selected else t["sec"]
        ic = ic_check_sm(8, 7, t["accent"]) if selected else ic_plus_sm(8, 7, t["muted"])
        return rect(name, cx, cy, cw, 26, fill=bg, stroke=bd, r=13, children=[
            ic,
            txt("lbl", label, 23, 5, size=11.5, color=fg, weight=600 if selected else 400),
        ]), cw

    chips_nodes = []
    row1_chips = [
        ("git / ssh", True),
        ("Claude", True),
        ("Telegram", False),
        ("WeGame", False),
        ("Tailscale", False),
    ]
    cx = 20
    for idx, (lbl, sel) in enumerate(row1_chips):
        cnode, cw = preset_chip(f"chip_r1_{idx}", cx, 118, lbl, sel)
        chips_nodes.append(cnode)
        cx += cw + 8

    # Active list rows (4 items inside 440x136 box)
    list_items = [
        ("进程", "git.exe", None, "proc"),
        ("进程", "ssh.exe", None, "proc"),
        ("进程", "claude.exe", None, "proc"),
        ("网段", "140.82.112.0/20", "GitHub SSH", "cidr"),
    ]
    list_rows = []
    lrow_h = 34
    for idx, (kind, val, note, ktype) in enumerate(list_items):
        ry = idx * lrow_h
        is_proc = (ktype == "proc")
        badge_bg = t["accent_soft"] if is_proc else t["ok_bg"]
        badge_fg = t["accent"] if is_proc else t["ok"]
        badge_bd = t["accent_b"] if is_proc else t["ok_b"]
        badge = rect(f"kind_{idx}", 12, 7, 36, 20, fill=badge_bg, stroke=badge_bd, r=5, children=[
            txt("t", kind, 0, 2, size=10.5, color=badge_fg, weight=600, w=36, align="center")
        ])
        rkids = [
            badge,
            txt("val", val, 58, 9, size=12, color=t["text"], weight=500, family=FONT_UI),
            rect(f"rm_{idx}", 440 - 30, 6, 22, 22, fill="none", r=5, children=[
                ic_close_sm(5, 5, t["muted"])
            ]),
        ]
        if idx > 0:
            rkids.insert(0, hline("d", 0, 0, 440, t["div"]))
        if note:
            vw = visual_width(val, 12, mono=False)
            rkids.append(txt("note", note, 58 + vw + 10, 10, size=11, color=t["muted"]))
        list_rows.append(rect(f"item_{idx}", 0, ry, 440, lrow_h, fill="none", children=rkids))

    # Bottom input row (y=308, w=440, h=32)
    input_row = [
        rect("in_entry", 20, 308, 266, 32, fill=t["canvas"], stroke=t["card_b"], r=7, children=[
            txt("ph", "进程名或 IP/CIDR", 10, 8, size=11, color=t["muted"]),
        ]),
        rect("btn_pick_proc", 294, 308, 104, 32, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            txt("lbl", "运行中进程", 12, 8, size=11.5, color=t["text"], weight=500),
            ic_chevron_down(80, 8, t["muted"]),
        ]),
        rect("btn_add_entry", 406, 308, 54, 32, fill=t["accent_soft"], stroke=t["accent_b"], r=7, children=[
            txt("lbl", "添加", 0, 7, size=12, color=t["accent"], weight=600, w=54, align="center"),
        ]),
    ]

    modal_kids = [
        # Distinct draggable title header bar (38px)
        rect("float_hdr", 0, 0, mw, 38, fill=t["sidebar"], children=[
            hline("hdr_div", 0, 37, mw, t["div"]),
            ic_grip(18, 11, t["muted"]),
            txt("m_title", "TUN 范围", 38, 9, size=13.5, color=t["text"], weight=700),
            rect("m_close", mw - 38, 6, 26, 26, fill="none", r=6, children=[
                ic_close(5, 5, t["muted"])
            ]),
        ]),
        mode_bar,
        txt("preset_lbl", "快捷预设", 20, 98, size=11, color=t["muted"], weight=600),
        *chips_nodes,
        rect("Active_Scope_List", 20, 158, 440, lrow_h * len(list_items),
             fill=t["canvas"], stroke=t["card_b"], r=9, children=list_rows),
        *input_row,
        hline("m_div", 0, 354, mw, t["div"]),
        rect("btn_cancel", mw - 20 - 72 - 8 - 68, 366, 68, 32, fill=t["card"], stroke=t["card_b"], r=7, children=[
            txt("lbl", "取消", 0, 7, size=12, color=t["sec"], weight=500, w=68, align="center")
        ]),
        rect("btn_save", mw - 20 - 72, 366, 72, 32, fill=t["accent"], r=7, children=[
            txt("lbl", "保存", 0, 7, size=12, color="#FFFFFF", weight=600, w=72, align="center")
        ]),
    ]

    overlay = [
        rect("TUN_Scope_Float", mx, my, mw, mh, fill=t["card"], stroke=t["accent_b"],
             sw=1.25, r=12, effects=shadow(t["shadow_lg"], dy=14, blur=36), children=modal_kids),
    ]

    return build_window("CCL-10_TunScope_Modal_Dark", x, t, active_nav="概览", title="概览",
                        content_children=bg_content, overlay_children=overlay)


# ---------------------------------------------------------------------------
# Artboards 11, 12, 13: Unified Rules Pipeline Stages
# ---------------------------------------------------------------------------

def artboard_11_rules_list_detailed_dark(x):
    """Built-in Rules in List (☰) + Detailed (详细) white-box mode (Dark, Stage 3 OFF)."""
    t = DARK
    toolbar = build_rules_toolbar(
        t, active_idx=1, enabled_tuple=(True, True, False),
        detail_idx=1, view_mode="list",
    )

    rail_w = 128
    rail_h = BODY_H - 46
    rail_kids = [vline("rail_div", rail_w - 1, 0, rail_h, t["div"])]
    ry = 8
    for i, cat_name in enumerate(RULE_PACK_CATEGORIES):
        sel = (i == 0)
        rkids = [
            txt("cn", cat_name, 14, 6.5, size=12, color=t["text"] if sel else t["sec"],
                weight=600 if sel else 500),
        ]
        if sel:
            rkids.insert(0, rect("ind", 0, 6, 3, 18, fill=t["accent"], r=1.5))
        rail_kids.append(rect(f"cat_{i}", 8, ry, rail_w - 16, 30,
                              fill=t["nav_active"] if sel else "none", r=7, children=rkids))
        ry += 32
    rail = rect("Category_Rail_128px", 0, 46, rail_w, rail_h, fill=t["sidebar"], children=rail_kids)

    detailed_rows = [
        ("异地组网", "内网",
         "进程 tailscaled.exe  zerotier-one_x64.exe",
         "域名 +.ts.net  ·  网段 100.64.0.0/10",
         "直连", False, "direct"),
        ("游戏下载", "游戏",
         "域名 steamcontent.com  steamusercontent.com  clngaa.com",
         "站点分类 steam@cn  category-game-platforms-download",
         "直连", False, "direct"),
        ("Steam 商店", "游戏",
         "域名 steamcommunity.com  steampowered.com",
         "站点分类 steam  epicgames  ea  blizzard",
         "游戏专线", False, "proxy"),
        ("WeGame", "游戏",
         "进程 wegame.exe  tgp_daemon.exe  TenioDL.exe",
         "域名 wegame.com  ·  站点分类 tencent-games  riot@cn",
         "直连", False, "direct"),
        ("国际期刊", "学术",
         "站点分类 ieee  elsevier  sciencedirect  springer  clarivate",
         "域名 nature.com  science.org  wiley.com  acm.org",
         "直连", False, "direct"),
        ("海外学术", "学术",
         "直连豁免 hf-mirror.com  ·  域名 arxiv.org  overleaf.com",
         "站点分类 google-scholar  zotero  huggingface",
         "学术节点", False, "proxy"),
        ("GitHub", "开发",
         "进程 gh.exe  ·  站点分类 github  gitlab  ·  域名 ghcr.io",
         "网段 140.82.112.0/20  192.30.252.0/22",
         "GitHub", True, "proxy"),
        ("国际大模型", "AI",
         "进程 claude.exe  codex.exe  ·  域名 openrouter.ai",
         "站点分类 anthropic  openai  google-gemini  cursor",
         "固定地区", False, "proxy"),
    ]

    rc_w = CONTENT_W - rail_w  # 740
    tbl_w = 712
    hdr_h = 30
    row_h = 62
    tbl_h = hdr_h + len(detailed_rows) * row_h  # 526 inside 558

    tkids = [
        rect("table_hdr", 0, 0, tbl_w, hdr_h, fill=t["sidebar"], children=[
            txt("c0", "名称", 16, 7, size=11, color=t["muted"], weight=600),
            txt("c1", "规则明细", 118, 7, size=11, color=t["muted"], weight=600),
            txt("c2", "目标策略", 506, 7, size=11, color=t["muted"], weight=600),
            txt("c3", "模式", 602, 7, size=11, color=t["muted"], weight=600),
        ]),
    ]

    dy = hdr_h
    for idx, (name, cat, line1, line2, target, tgt_mono, state) in enumerate(detailed_rows):
        is_proxy = (state == "proxy")
        bar_col = t["accent"] if is_proxy else t["ok"]

        if is_proxy:
            tgt_node, _ = status_pill(
                f"tgt_{idx}", target, 506, 20,
                bg=t["accent_soft"], fg=t["accent"], border=t["accent_b"],
                size=10.5, px=8, h=22, r=6,
                family=FONT_UI, weight=600,
            )
        else:
            tgt_node = txt(f"tgt_{idx}", "—", 506, 21, size=12, color=t["muted"], w=48, align="center")
        mode_pill, _ = three_state_pill(f"mode_{idx}", 602, 19, state, t)

        tkids.append(rect(f"det_row_{idx}", 0, dy, tbl_w, row_h, fill="none", children=[
            hline("div", 0, 0, tbl_w, t["div"]),
            rect("bar", 0, 11, 3, row_h - 22, fill=bar_col, r=1.5),
            txt("nm", name, 16, 13, size=12.5, color=t["text"], weight=600),
            txt("cat", cat, 16, 35, size=10, color=t["muted"]),
            txt("l1", line1, 118, 13, size=10, color=t["sec"], family=FONT_UI),
            txt("l2", line2, 118, 35, size=10, color=t["muted"], family=FONT_UI),
            tgt_node,
            mode_pill,
        ]))
        dy += row_h

    tkids.append(rect("vscroll_track", tbl_w - 6, hdr_h + 8, 3.5, tbl_h - hdr_h - 16,
                      fill=t["subtle"], r=2, opacity=0.45))
    tkids.append(rect("vscroll_thumb", tbl_w - 6, hdr_h + 12, 3.5, 112,
                      fill=t["muted"], r=2, opacity=0.65))

    right_canvas = rect("Rules_Detailed_Canvas", rail_w, 46, rc_w, rail_h, fill=t["canvas"], children=[
        rect("Detailed_Rules_Table", 14, 12, tbl_w, tbl_h,
             fill=t["card"], stroke=t["card_b"], r=12, children=tkids),
    ])

    return build_window("CCL-11_Rules_List_Detailed_Dark", x, t, active_nav="规则", title="规则",
                        content_children=[toolbar, rail, right_canvas])


def artboard_12_rules_custom_light(x):
    t = LIGHT
    toolbar = build_rules_toolbar(t, active_idx=0, enabled_tuple=(True, True, True))

    rules_data = [
        ("域名后缀", "internal.corp.example", "直连", "ok", True),
        ("应用进程", "feishu.exe", "直连", "ok", True),
        ("域名后缀", "cursor.sh", "AI 服务", "accent", True),
        ("域名后缀", "anthropic.com", "AI 服务", "accent", True),
        ("IP 网段", "10.0.0.0/8", "直连", "ok", True),
        ("应用进程", "git.exe", "GitHub", "accent", True),
        ("域名关键词", "doubleclick", "拦截", "danger", True),
        ("IP 网段", "192.168.0.0/16", "直连", "ok", False),
    ]

    tbl_w = 820
    hdr_h = 34
    row_h = 46
    tbl_h = hdr_h + len(rules_data) * row_h

    rkids = [
        rect("table_hdr", 0, 0, tbl_w, hdr_h, fill=t["sidebar"], children=[
            txt("c1", "规则类型", 40, 9, size=11, color=t["muted"], weight=600),
            txt("c2", "匹配内容", 204, 9, size=11, color=t["muted"], weight=600),
            txt("c3", "目标策略", 540, 9, size=11, color=t["muted"], weight=600),
            txt("c4", "启用", 706, 9, size=11, color=t["muted"], weight=600),
        ]),
    ]

    ry = hdr_h
    for idx, (rtype, payload, policy, tone, enabled) in enumerate(rules_data):
        if tone == "ok":
            p_bg, p_fg, p_b = t["ok_bg"], t["ok"], t["ok_b"]
        elif tone == "danger":
            p_bg, p_fg, p_b = t["danger_bg"], t["danger"], t["danger_b"]
        else:
            p_bg, p_fg, p_b = t["accent_soft"], t["accent"], t["accent_b"]

        ppill, _ = status_pill(
            f"pol_{idx}", policy, 540, 13,
            bg=p_bg if enabled else t["subtle"],
            fg=p_fg if enabled else t["muted"],
            border=p_b if enabled else t["card_b"],
            size=11, px=9, h=22, r=6,
            family=FONT_UI, weight=600,
        )

        rkids.append(rect(f"rule_row_{idx}", 0, ry, tbl_w, row_h, fill="none", children=[
            hline("div", 0, 0, tbl_w, t["div"]),
            ic_grip(12, 16, t["muted"]),
            txt("rt", rtype, 40, 16, size=12, color=t["sec"] if enabled else t["muted"],
                weight=600, family=FONT_UI),
            txt("pl", payload, 204, 16, size=12, color=t["text"] if enabled else t["muted"],
                weight=500 if enabled else 400, family=FONT_UI),
            ppill,
            toggle_switch(f"sw_{idx}", 706, 16, enabled, t),
            rect(f"more_{idx}", tbl_w - 42, 10, 28, 28, fill="none", r=7, children=[
                ic_more_h(6, 6, t["muted"])
            ]),
        ]))
        ry += row_h

    rules_card = rect("Custom_Rules_Card", 24, 56, tbl_w, tbl_h,
                      fill=t["card"], stroke=t["card_b"], r=12, children=rkids)

    return build_window("CCL-12_Rules_Custom_Light", x, t, active_nav="规则", title="规则",
                        content_children=[toolbar, rules_card])


def artboard_13_rules_subscription_dark(x):
    t = DARK
    toolbar = build_rules_toolbar(t, active_idx=2, enabled_tuple=(True, True, True))

    sub_rules = [
        ("#1", "域名后缀", "googleapis.com", "节点选择", "accent", False),
        ("#2", "域名后缀", "gstatic.com", "节点选择", "accent", False),
        ("#3", "域名关键词", "openai", "AI 服务", "accent", False),
        ("#4", "域名后缀", "anthropic.com", "AI 服务", "accent", False),
        ("#5", "域名后缀", "github.com", "GitHub", "accent", False),
        ("#6", "IP 网段", "91.108.4.0/22", "电报消息", "accent", False),
        ("#7", "IP 网段", "149.154.160.0/20", "电报消息", "accent", False),
        ("#8", "域名后缀", "googlevideo.com", "流媒体", "accent", False),
        ("#9", "站点分类", "局域私网", "直连", "ok", True),
        ("#10", "站点分类", "中国大陆", "直连", "ok", True),
        ("#11", "IP 归属地", "中国大陆", "直连", "ok", True),
        ("#1248", "默认兜底", "所有剩余流量", "节点选择", "accent", True),
    ]

    tbl_w = 820
    hdr_h = 32
    row_h = 40
    tbl_h = hdr_h + len(sub_rules) * row_h

    rkids = [
        rect("table_hdr", 0, 0, tbl_w, hdr_h, fill=t["sidebar"], children=[
            txt("c0", "#", 18, 9, size=11, color=t["muted"], weight=600, family=FONT_UI),
            txt("c1", "规则类型", 84, 9, size=11, color=t["muted"], weight=600),
            txt("c2", "匹配内容", 232, 9, size=11, color=t["muted"], weight=600),
            txt("c3", "目标策略", 650, 9, size=11, color=t["muted"], weight=600),
        ]),
    ]

    ry = hdr_h
    for idx, (num, rtype, payload, policy, tone, ui_payload) in enumerate(sub_rules):
        if tone == "ok":
            p_bg, p_fg, p_b = t["ok_bg"], t["ok"], t["ok_b"]
        else:
            p_bg, p_fg, p_b = t["accent_soft"], t["accent"], t["accent_b"]

        ppill, _ = status_pill(
            f"pol_{idx}", policy, 650, 10,
            bg=p_bg, fg=p_fg, border=p_b,
            size=11, px=9, h=22, r=6,
            family=FONT_UI, weight=600,
        )

        is_match = (rtype == "默认兜底")
        rkids.append(rect(f"sub_row_{idx}", 0, ry, tbl_w, row_h, fill="none", children=[
            hline("div", 0, 0, tbl_w, t["div"]),
            txt("num", num, 18, 12, size=11, color=t["muted"], family=FONT_UI),
            txt("rt", rtype, 84, 12, size=12, color=t["sec"], weight=600, family=FONT_UI),
            txt("pl", payload, 232, 12, size=12, color=t["muted"] if is_match else t["text"],
                family=FONT_UI),
            ppill,
        ]))
        ry += row_h

    rkids.append(rect("vscroll_track", tbl_w - 8, hdr_h + 8, 4, tbl_h - hdr_h - 16,
                      fill=t["subtle"], r=2, opacity=0.45))
    rkids.append(rect("vscroll_thumb", tbl_w - 8, hdr_h + 12, 4, 88,
                      fill=t["muted"], r=2, opacity=0.65))

    sub_card = rect("Subscription_Rules_Card", 24, 54, tbl_w, tbl_h,
                    fill=t["card"], stroke=t["card_b"], r=12, children=rkids)

    return build_window("CCL-13_Rules_Subscription_Dark", x, t, active_nav="规则", title="规则",
                        content_children=[toolbar, sub_card])


# ---------------------------------------------------------------------------
# Artboard 14: Overview — Authoritative Subscription Quota Exhausted / Invalid Alert (Dark)
# ---------------------------------------------------------------------------

def artboard_14_overview_quota_alert_dark(x):
    t = DARK
    kids = []

    # 1) Top Alert Takeover Card (danger border, 1-click rescue actions: 切换备用 / 更换地址 / 刷新)
    rx_ref = 820 - 16 - 68
    rx_url = rx_ref - 8 - 78
    rx_sw = rx_url - 8 - 84
    takeover_alert = rect("Takeover_Alert_Card", 24, 8, 820, 64,
                          fill=t["card"], stroke=t["danger_b"], sw=1.35, r=12, children=[
        rect("err_strip", 0, 12, 3, 40, fill=t["danger"], r=1.5),
        circle("glow", 18, 22, 20, fill=t["danger"], opacity=0.22),
        circle("dot", 23.5, 27.5, 9, fill=t["danger"]),
        txt("status_title", "流量已用尽 · Nebula Pro", 46, 13, size=15, color=t["text"], weight=700),
        txt("status_sub", "100.0 / 100 GB", 46, 38, size=11.5, color=t["danger"], family=FONT_UI),

        rect("btn_switch_bak", rx_sw, 16, 84, 32, fill=t["accent"], r=8, children=[
            txt("lbl", "切换备用", 0, 7, size=12, color="#FFFFFF", weight=600, w=84, align="center")
        ]),
        rect("btn_change_url", rx_url, 16, 78, 32, fill=t["accent_soft"], stroke=t["accent_b"], r=8, children=[
            txt("lbl", "更换地址", 0, 7, size=12, color=t["accent"], weight=600, w=78, align="center")
        ]),
        rect("btn_refresh_bill", rx_ref, 16, 68, 32, fill=t["subtle"], stroke=t["card_b"], r=8, children=[
            ic_refresh(9, 8, t["sec"]),
            txt("lbl", "刷新", 29, 7, size=12, color=t["text"], weight=500),
        ]),
    ])
    kids.append(takeover_alert)

    # 2) Middle 2-Column Band (flatlined traffic + exhausted subscription billing row)
    band_y = 84
    band_h = 144
    col_w = 403

    traffic_card = rect("Live_Traffic_Card", 24, band_y, col_w, band_h, fill=t["card"], stroke=t["card_b"], r=12, children=[
        txt("dl_val", "↓ 0 B/s", 16, 13, size=15, color=t["muted"], weight=700, family=FONT_UI),
        txt("ul_val", "↑ 0 B/s", 118, 16, size=12.5, color=t["muted"], weight=500, family=FONT_UI),
        txt("conn_link", "0 连接", 322, 14, size=11.5, color=t["muted"], weight=500, w=50, align="right"),
        ic_chevron_right(373, 13, t["muted"]),
        txt("cumul", "累计 1.84 GB", 262, 31, size=11, color=t["muted"], family=FONT_UI, w=124, align="right"),
        hline("axis_top", 64, 50, 321, t["div"]),
        hline("axis_mid", 64, 89, 321, t["div"]),
        hline("axis_bot", 64, 128, 321, t["div"]),
        txt("tick_top", "5 MB/s", 14, 44, size=9.5, color=t["muted"], family=FONT_UI, w=44, align="right"),
        txt("tick_bot", "0", 14, 122, size=9.5, color=t["muted"], family=FONT_UI, w=44, align="right"),
        vec("flat_line", 0, 0, "M 64 127 L 385 127", stroke=t["danger"], sw=1.5, opacity=0.75),
        circle("flat_tip", 381.5, 123.5, 7, fill=t["danger"], stroke=t["card"], sw=1.5),
    ])
    kids.append(traffic_card)

    chain_card = rect("Current_Chain_Card", 24 + col_w + 14, band_y, col_w, band_h,
                      fill=t["card"], stroke=t["danger_b"], r=12, children=[
        # Row 1 (y=0..72): Exit IP
        txt("k1", "出口地址", 16, 27, size=12.5, color=t["sec"], weight=500),
        txt("ip_val", "不可用", col_w - 48 - 88, 28, size=12, color=t["muted"], w=88, align="right"),
        rect("btn_ref_ip", col_w - 40, 23, 26, 26, fill=t["subtle"], r=6, children=[
            ic_refresh(5, 5, t["sec"])
        ]),

        hline("d1", 16, 72, col_w - 32, t["div"]),

        # Row 2 (y=72..144): Active Subscription — 100% full red exhausted bar
        txt("k2", "当前订阅", 16, 89, size=12.5, color=t["sec"], weight=500),
        txt("sub_name", "Nebula Pro", 114, 89, size=12.5, color=t["text"], weight=600),
        txt("sub_exp", "24 天后于 2027-01-20 到期", col_w - 48 - 156, 90, size=11, color=t["muted"], w=156, align="right"),
        rect("quota_track", 114, 117, 116, 6, fill=t["danger_bg"], r=3, children=[
            rect("quota_fill", 0, 0, 116, 6, fill=t["danger"], r=3)
        ]),
        txt("quota_txt", "100.0 / 100 GB", 238, 111, size=11, color=t["danger"], weight=600, family=FONT_UI),
        rect("btn_ref_sub", col_w - 40, 95, 26, 26, fill=t["subtle"], r=6, children=[
            ic_refresh(5, 5, t["sec"])
        ]),
    ])
    kids.append(chain_card)

    # 3) Bottom Policy Groups (reused clean 3x2 grid)
    sec_y = band_y + band_h + 24
    kids.extend([
        txt("pg_title", "策略组", 24, sec_y + 4, size=13.5, color=t["text"], weight=700),
        rect("btn_test_all", 24 + 820 - 68 - 8 - 76, sec_y, 76, 28, fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_bolt(10, 6, t["accent"]),
            txt("lbl", "测速", 30, 5, size=12, color=t["text"], weight=500),
        ]),
        rect("btn_all_nodes", 24 + 820 - 68, sec_y, 68, 28, fill=t["subtle"], r=7, children=[
            txt("lbl", "全部", 14, 5, size=12, color=t["sec"], weight=500),
            ic_chevron_right(44, 6, t["muted"]),
        ]),
    ])

    groups = [
        ("节点选择", "JP", "日本东京 01", "超时", t["danger"], None),
        ("自动选择", "HK", "香港 IEPL 02", "超时", t["danger"], "自动"),
        ("固定地区", "US", "美国圣何塞 01", "超时", t["danger"], "托管"),
        ("AI 服务", "US", "固定地区 · 美国", "超时", t["danger"], None),
        ("流媒体", "SG", "新加坡 BGP 03", "超时", t["danger"], None),
        ("GitHub", "JP", "日本大阪 02", "超时", t["danger"], None),
    ]
    grid_y = sec_y + 40
    card_w = 264
    card_h = 68
    gap_x = 14
    gap_y = 14
    for idx, (gname, code, nname, ms, mcol, tag) in enumerate(groups):
        row = idx // 3
        col = idx % 3
        cx = 24 + col * (card_w + gap_x)
        cy = grid_y + row * (card_h + gap_y)
        ckids = [
            txt("gname", gname, 14, 12, size=13, color=t["text"], weight=600),
            txt("ms", ms, card_w - 68, 13, size=11.5, color=mcol, weight=600, family=FONT_UI, w=54, align="right"),
            flag_badge("reg", code, 14, 41.5, t, w=18, h=13),
            txt("nname", nname, 39, 40, size=12, color=t["muted"]),
            ic_chevron_right(card_w - 26, 40, t["muted"]),
        ]
        if tag:
            tw = visual_width(gname, 13)
            is_managed = (tag == "托管")
            ckids.append(rect("auto_tag", 14 + tw + 8, 13, 34, 18,
                              fill=t["accent_soft"] if is_managed else t["subtle"],
                              stroke=t["accent_b"] if is_managed else None,
                              r=4, children=[
                txt("t", tag, 0, 2, size=10,
                    color=t["accent"] if is_managed else t["sec"],
                    weight=600 if is_managed else 500, w=34, align="center")
            ]))
        kids.append(rect(f"pg_{idx}", cx, cy, card_w, card_h,
                         fill=t["card"], stroke=t["card_b"], r=11, children=ckids))

    return build_window("CCL-14_Overview_Quota_Alert_Dark", x, t, active_nav="概览", title="概览",
                        content_children=kids, status_state="err")


# ---------------------------------------------------------------------------
# Artboards 16 & 17: Authentic Windows 11 OOBE Two-Zone Conversational Flow
#                    (Zero 1-2-3-4 Stepper, Zero Sidebar)
# ---------------------------------------------------------------------------

def build_oobe_titlebar(t, show_back=False):
    cap_x = W - 138
    kids = [hline("title_div", 0, TITLE_H - 1, W, t["div"])]
    if show_back:
        kids.extend([
            rect("btn_oobe_back", 10, 5, 28, 26, fill=t["subtle"], r=6, children=[
                vec("arr", 0, 0, "M18 13 H10 M13.5 9.5 L10 13 L13.5 16.5", stroke=t["sec"], sw=1.4)
            ]),
            ic_brand_cclash(46, 8, t),
            txt("brand", "cclash", 74, 8, size=13.5, color=t["text"], weight=700),
        ])
    else:
        kids.extend([
            ic_brand_cclash(14, 8, t),
            txt("brand", "cclash", 42, 8, size=13.5, color=t["text"], weight=700),
        ])

    kids.extend([
        rect("btn_theme", cap_x - 36, 5, 28, 26, fill="none", r=6, children=[
            ic_sun_moon(t, 6, 5)
        ]),
        rect("win_min", cap_x, 0, 46, TITLE_H, fill="none", children=[
            vec("m", 18, 18, "M0 0 H10", stroke=t["sec"], sw=1.25)
        ]),
        rect("win_max", cap_x + 46, 0, 46, TITLE_H, fill="none", children=[
            rect("sq", 18, 13, 10, 10, fill="none", stroke=t["sec"], sw=1.25, r=1.6)
        ]),
        rect("win_close", cap_x + 92, 0, 46, TITLE_H, fill="none", children=[
            vec("x", 18.5, 13.5, "M0 0 L9 9 M9 0 L0 9", stroke=t["sec"], sw=1.25)
        ]),
    ])
    return rect("OOBE_Titlebar_36px", 0, 0, W, TITLE_H, fill=t["titlebar"], children=kids)


def oobe_hero_lang_artwork(t):
    """Layered wireframe globe & 文/A language cards flowing into elevated 48x48 Clash Cat emblem."""
    return rect("Hero_Lang_Art", 84, 96, 180, 136, fill="none", clip=False, children=[
        # Back language card: wireframe globe + 'A'
        rect("lang_card_back", 0, 10, 76, 56, fill=t["accent_soft"], stroke=t["accent_b"], r=12, children=[
            circle("gl_ring", 12, 16, 24, fill="none", stroke=t["accent"], sw=1.4),
            vec("gl_mer", 0, 0, "M24 16 C28.5 20.5 28.5 35.5 24 40 M24 16 C19.5 20.5 19.5 35.5 24 40 M12.5 28 H35.5",
                stroke=t["accent"], sw=1.2, opacity=0.75),
            txt("glyph_a", "A", 46, 16, size=18, color=t["accent"], weight=700),
        ]),
        # Front language card: elevated '文' card with active check dot
        rect("lang_card_front", 16, 50, 80, 62, fill=t["card"], stroke=t["accent_b"], r=12,
             effects=shadow(t["shadow"], dy=6, blur=16), children=[
            circle("d_ok", 12, 13, 7, fill=t["ok"]),
            rect("l_top", 24, 14.5, 40, 3.5, fill=t["muted"], opacity=0.35, r=1.75),
            txt("glyph_zh", "文", 14, 26, size=22, color=t["accent"], weight=700),
            rect("l1", 44, 33, 24, 3.5, fill=t["text"], opacity=0.65, r=1.75),
            rect("l2", 44, 43, 18, 3.5, fill=t["muted"], opacity=0.4, r=1.75),
        ]),
        # Accent flow curve + arrow into cclash emblem
        vec("flow_curve", 0, 0, "M84 42 C106 42, 108 64, 122 64", stroke=t["accent"], sw=1.8),
        vec("flow_arr", 0, 0, "M116 59.5 L122.5 64 L116 68.5", stroke=t["accent"], sw=1.8),
        # Elevated 56x56 card housing 48x48 Clash Cat rounded emblem badge
        rect("cat_plate", 124, 34, 56, 56, fill=t["card"], stroke=t["accent_b"], sw=1.2, r=15,
             effects=shadow(t["shadow_lg"], dy=10, blur=24), children=[
            rect("cat_emblem", 4, 4, 48, 48, fill=t["accent"], r=12, children=[
                vec("cat_body", 0, 0,
                    "M13.9 37.4 C14.2 27.8 15.8 16.3 18.2 8.2 C18.6 7.4 19.2 7.3 19.8 8.0 "
                    "C20.9 9.5 21.8 11.2 22.6 13.1 C25.1 12.1 27.7 12.1 30.2 13.1 "
                    "C31.0 11.2 31.9 9.5 33.0 8.0 C33.6 7.3 34.2 7.4 34.6 8.2 "
                    "C37.0 16.3 38.6 27.8 38.9 37.4 C38.9 39.0 38.0 39.8 36.2 39.8 "
                    "L16.6 39.8 C14.8 39.8 13.9 39.0 13.9 37.4 Z",
                    fill=t["on_accent"]),
                vec("cat_tail", 0, 0,
                    "M14.9 37.4 C8.2 37.4 6.2 32.4 8.2 28.6 C9.1 26.6 11.0 26.2 12.0 26.6",
                    fill="none", stroke=t["on_accent"], sw=3.2),
                circle("eye_l", 18.2, 18.2, 4.8, fill=t["accent"]),
                circle("eye_r", 29.8, 18.2, 4.8, fill=t["accent"]),
                vec("cat_mouth", 0, 0,
                    "M22.8 26.9 C23.9 28.9 25.4 28.8 26.4 26.3 "
                    "C27.4 28.8 28.9 28.9 30.0 26.9",
                    fill="none", stroke=t["accent"], sw=1.8),
            ]),
        ]),
    ])


def artboard_22_oobe_language_light(x):
    t = LIGHT
    oobe_titlebar = build_oobe_titlebar(t, show_back=False)

    sys_pill, sys_pw = status_pill("sys_lang_pill", "系统语言", 0, 21,
                                   t["accent_soft"], t["accent"], t["accent_b"],
                                   size=10.5, px=8, h=20, r=6, weight=600)
    sys_pill["x"] = 520 - 18 - sys_pw

    lang_card = rect("OOBE_Lang_Card", 436, 108, 520, 124, fill=t["card"], stroke=t["card_b"], r=12, children=[
        rect("row_zh", 0, 0, 520, 62, fill="none", children=[
            rect("sel_bar", 0, 16, 3, 30, fill=t["accent"], r=1.5),
            rect("chk_circle", 18, 22, 18, 18, fill=t["accent"], r=9, children=[
                vec("chk", 0, 0, "M5 9.2 L7.8 12 L13.2 6.4", stroke="#FFFFFF", sw=1.7)
            ]),
            txt("l_zh", "简体中文", 48, 20, size=14, color=t["text"], weight=600),
            sys_pill,
        ]),
        hline("div", 18, 62, 520 - 36, t["div"]),
        rect("row_en", 0, 62, 520, 62, fill="none", children=[
            rect("rad_en", 18, 22, 18, 18, fill="none", stroke=t["card_b"], sw=1.5, r=9),
            txt("l_en", "English", 48, 20, size=14, color=t["text"], weight=500),
        ]),
    ])

    term_card = rect("OOBE_Term_Card", 436, 248, 520, 52, fill=t["card"], stroke=t["card_b"], r=12, children=[
        txt("t_term", "中文术语", 18, 16.5, size=13, color=t["text"], weight=500),
        toggle_switch("sw_zh_term", 520 - 18 - 30, 18, True, t),
    ])

    footer = rect("OOBE_Footer", 84, 556, 872, 40, fill="none", children=[
        rect("btn_enter_direct", 0, 2, 84, 36, fill="none", r=8, children=[
            txt("lbl", "全部跳过", 0, 9.5, size=12.5, color=t["sec"], weight=500)
        ]),
        rect("btn_next", 872 - 104, 2, 104, 36, fill=t["accent"], r=8, children=[
            txt("lbl", "继续", 0, 9, size=12.5, color="#FFFFFF", weight=600, w=104, align="center")
        ]),
    ])

    oobe_canvas = rect("OOBE_Canvas", 0, TITLE_H, W, CONTENT_H, fill=t["canvas"], children=[
        circle("bloom_1", 16, 36, 260, fill=t["accent"], opacity=0.05),
        circle("bloom_2", 148, 172, 200, fill=t["ok"], opacity=0.035),
        oobe_hero_lang_artwork(t),
        txt("oobe_h1", "选择语言", 84, 256, size=24, color=t["text"], weight=700),
        txt("oobe_sub1", "已自动匹配当前系统语言", 84, 298, size=13, color=t["sec"]),
        lang_card,
        term_card,
        footer,
    ])

    return rect("CCL-22_OOBE_Language_Light", x, 0, W, H,
                fill=t["canvas"], stroke=t["card_b"], sw=1, r=10,
                children=[oobe_titlebar, oobe_canvas])


def oobe_hero_import_artwork(t):
    """Layered source config cards flowing into elevated 48x48 Clash Cat emblem."""
    return rect("Hero_Import_Art", 84, 96, 180, 136, fill="none", clip=False, children=[
        # Back stacked config card
        rect("src_card_back", 0, 14, 78, 56, fill=t["accent_soft"], stroke=t["accent_b"], r=12, children=[
            rect("l1", 12, 16, 36, 4, fill=t["accent"], opacity=0.45, r=2),
            rect("l2", 12, 26, 52, 3.5, fill=t["accent"], opacity=0.25, r=1.75),
            rect("l3", 12, 35, 42, 3.5, fill=t["accent"], opacity=0.25, r=1.75),
        ]),
        # Front stacked config card
        rect("src_card_front", 14, 52, 82, 60, fill=t["card"], stroke=t["accent_b"], r=12,
             effects=shadow(t["shadow"], dy=6, blur=16), children=[
            circle("d_ok", 12, 13, 7, fill=t["ok"]),
            rect("l1", 24, 14.5, 42, 4, fill=t["text"], opacity=0.75, r=2),
            rect("l2", 12, 28, 56, 3.5, fill=t["muted"], opacity=0.45, r=1.75),
            rect("l3", 12, 38, 40, 3.5, fill=t["muted"], opacity=0.35, r=1.75),
        ]),
        # Accent flow curve + arrow into cclash emblem
        vec("flow_curve", 0, 0, "M84 42 C106 42, 108 64, 122 64", stroke=t["accent"], sw=1.8),
        vec("flow_arr", 0, 0, "M116 59.5 L122.5 64 L116 68.5", stroke=t["accent"], sw=1.8),
        # Elevated 56x56 card housing 48x48 Clash Cat rounded emblem badge
        rect("cat_plate", 124, 34, 56, 56, fill=t["card"], stroke=t["accent_b"], sw=1.2, r=15,
             effects=shadow(t["shadow_lg"], dy=10, blur=24), children=[
            rect("cat_emblem", 4, 4, 48, 48, fill=t["accent"], r=12, children=[
                vec("cat_body", 0, 0,
                    "M13.9 37.4 C14.2 27.8 15.8 16.3 18.2 8.2 C18.6 7.4 19.2 7.3 19.8 8.0 "
                    "C20.9 9.5 21.8 11.2 22.6 13.1 C25.1 12.1 27.7 12.1 30.2 13.1 "
                    "C31.0 11.2 31.9 9.5 33.0 8.0 C33.6 7.3 34.2 7.4 34.6 8.2 "
                    "C37.0 16.3 38.6 27.8 38.9 37.4 C38.9 39.0 38.0 39.8 36.2 39.8 "
                    "L16.6 39.8 C14.8 39.8 13.9 39.0 13.9 37.4 Z",
                    fill=t["on_accent"]),
                vec("cat_tail", 0, 0,
                    "M14.9 37.4 C8.2 37.4 6.2 32.4 8.2 28.6 C9.1 26.6 11.0 26.2 12.0 26.6",
                    fill="none", stroke=t["on_accent"], sw=3.2),
                circle("eye_l", 18.2, 18.2, 4.8, fill=t["accent"]),
                circle("eye_r", 29.8, 18.2, 4.8, fill=t["accent"]),
                vec("cat_mouth", 0, 0,
                    "M22.8 26.9 C23.9 28.9 25.4 28.8 26.4 26.3 "
                    "C27.4 28.8 28.9 28.9 30.0 26.9",
                    fill="none", stroke=t["accent"], sw=1.8),
            ]),
        ]),
    ])


def oobe_hero_prefs_artwork(t):
    """Dark-glass layered cards with vector shield & 3 precision horizontal sliders."""
    return rect("Hero_Prefs_Art", 84, 96, 180, 136, fill="none", clip=False, children=[
        # Back accent glass card
        rect("glass_back", 24, 6, 136, 92, fill=t["accent_soft"], stroke=t["accent_b"], r=14, opacity=0.85),
        # Main tuning sliders glass card
        rect("glass_main", 0, 30, 148, 92, fill=t["card"], stroke=t["accent_b"], sw=1.1, r=14,
             effects=shadow(t["shadow_lg"], dy=10, blur=24), children=[
            # Slider 1 (blue active)
            rect("tr1", 18, 22, 112, 4, fill=t["subtle"], r=2),
            rect("fl1", 18, 22, 74, 4, fill=t["accent"], r=2),
            circle("kn1", 86, 18, 12, fill=t["accent"], stroke=t["card"], sw=2),
            # Slider 2 (green active)
            rect("tr2", 18, 46, 112, 4, fill=t["subtle"], r=2),
            rect("fl2", 18, 46, 92, 4, fill=t["ok"], r=2),
            circle("kn2", 104, 42, 12, fill=t["ok"], stroke=t["card"], sw=2),
            # Slider 3 (calm muted)
            rect("tr3", 18, 70, 112, 4, fill=t["subtle"], r=2),
            rect("fl3", 18, 70, 38, 4, fill=t["sec"], r=2),
            circle("kn3", 50, 66, 12, fill=t["card"], stroke=t["sec"], sw=2),
        ]),
        # Floating green shield badge on upper-right
        rect("shield_badge", 122, 12, 48, 48, fill=t["ok_bg"], stroke=t["ok_b"], sw=1.2, r=14,
             effects=shadow(t["shadow_lg"], dy=8, blur=18), children=[
            vec("sh_outer", 0, 0,
                "M24 10 L35 14.5 V23.5 C35 30.8 30.3 36.2 24 38.2 C17.7 36.2 13 30.8 13 23.5 V14.5 Z",
                fill=t["ok"], opacity=0.18, stroke=t["ok"], sw=1.7),
            vec("sh_chk", 0, 0, "M19.2 24.4 L22.5 27.7 L29.2 20.6", stroke=t["ok"], sw=2.0),
        ]),
    ])


def artboard_16_oobe_import_light(x):
    t = LIGHT
    oobe_titlebar = build_oobe_titlebar(t, show_back=True)

    # Pre-Consent Gate Card (x=436, y=104, w=520, h=112) — zero fine print, zero parentheses!
    consent_card = rect("OOBE_Consent_Card", 436, 104, 520, 112, fill=t["card"], stroke=t["card_b"], r=12, children=[
        rect("consent_badge", 18, 18, 32, 32, fill=t["accent_soft"], stroke=t["accent_b"], r=8, children=[
            ic_box("ic_shield_ok", 8, 8, [
                vec("sh", 0, 0,
                    "M8 1.8 L13.2 4 V8.2 C13.2 11.4 10.9 13.7 8 14.5 C5.1 13.7 2.8 11.4 2.8 8.2 V4 Z",
                    fill=t["accent"], opacity=0.14, stroke=t["accent"], sw=1.3),
                vec("chk", 0, 0, "M5.6 8.2 L7.3 9.9 L10.6 6.4", stroke=t["accent"], sw=1.45),
            ]),
        ]),
        txt("c_title", "查找本机 Clash 配置", 60, 17, size=13.5, color=t["text"], weight=600),
        txt("c_line1", "点击后只读查找默认目录", 60, 40, size=12, color=t["sec"]),
        rect("btn_consent_scan", 60, 68, 118, 30, fill=t["accent"], r=7, children=[
            txt("lbl", "允许并查找", 0, 6.5, size=12, color="#FFFFFF", weight=600, w=118, align="center")
        ]),
        rect("btn_pick_portable", 188, 68, 114, 30, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            ic_folder(11, 7, t["sec"]),
            txt("lbl", "指定目录...", 32, 6.5, size=11.5, color=t["text"], weight=500),
        ]),
    ])

    # Manual Add Card (x=436, y=268, w=520, h=112)
    manual_card = rect("OOBE_Manual_Card", 436, 268, 520, 112, fill=t["card"], stroke=t["card_b"], r=12, children=[
        rect("oobe_url_box", 16, 16, 488, 36, fill=fluent_input_well_fill(t), stroke=t["card_b"], sw=1, r=5, children=[
            txt("ph", "https://... · clash:// · Base64", 12, 10, size=11.5, color=t["muted"], family=FONT_UI),
            rect("input_rail", 1, 34.2, 486, 1.8, fill=t["sec"], r=1, opacity=0.75),
        ]),
        rect("btn_oobe_file", 16, 66, 114, 30, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            ic_folder(11, 7, t["sec"]),
            txt("lbl", "本地文件...", 32, 6.5, size=11.5, color=t["text"], weight=500),
        ]),
    ])

    # Bottom Action Footer (84, 556, 872, 40)
    footer = rect("OOBE_Footer", 84, 556, 872, 40, fill="none", children=[
        rect("btn_enter_direct", 0, 2, 84, 36, fill="none", r=8, children=[
            txt("lbl", "全部跳过", 0, 9.5, size=12.5, color=t["sec"], weight=500)
        ]),
        rect("btn_skip", 872 - 104 - 10 - 82, 2, 82, 36, fill=t["card"], stroke=t["card_b"], r=8, children=[
            txt("lbl", "跳过", 0, 9, size=12.5, color=t["text"], weight=500, w=82, align="center")
        ]),
        rect("btn_next", 872 - 104, 2, 104, 36, fill=t["accent"], r=8, children=[
            txt("lbl", "继续", 0, 9, size=12.5, color="#FFFFFF", weight=600, w=104, align="center")
        ]),
    ])

    oobe_canvas = rect("OOBE_Canvas", 0, TITLE_H, W, CONTENT_H, fill=t["canvas"], children=[
        # Calm Win11 Ambient Bloom behind left hero zone
        circle("bloom_1", 16, 36, 260, fill=t["accent"], opacity=0.05),
        circle("bloom_2", 148, 172, 200, fill=t["ok"], opacity=0.035),
        # Left conversational & artwork column
        oobe_hero_import_artwork(t),
        txt("oobe_h1", "导入订阅", 84, 256, size=24, color=t["text"], weight=700),
        txt("oobe_sub1", "迁移已有配置或添加订阅链接", 84, 298, size=13, color=t["sec"]),
        # Right interactive surface column
        txt("det_hdr", "已有客户端", 438, 76, size=13.5, color=t["text"], weight=700),
        consent_card,
        txt("man_hdr", "添加订阅", 438, 240, size=13.5, color=t["text"], weight=700),
        manual_card,
        footer,
    ])

    return rect("CCL-16_OOBE_Import_Light", x, 0, W, H,
                fill=t["canvas"], stroke=t["card_b"], sw=1, r=10,
                children=[oobe_titlebar, oobe_canvas])


def artboard_17_oobe_preferences_dark(x):
    t = DARK
    oobe_titlebar = build_oobe_titlebar(t, show_back=True)

    def pref_row(name, y, title, right_nodes, show_div=True):
        rkids = [
            txt("t", title, 18, 15, size=13, color=t["text"], weight=500),
            *right_nodes,
        ]
        if show_div:
            rkids.insert(0, hline("div", 18, 0, 520 - 36, t["div"]))
        return rect(name, 0, y, 520, 48, fill="none", children=rkids)

    card1 = rect("OOBE_Prefs_Card_1", 436, 108, 520, 96, fill=t["card"], stroke=t["card_b"], r=12, children=[
        pref_row("p_rules", 0, "内置分流规则", [
            toggle_switch("sw_rules", 520 - 18 - 30, 16, True, t)
        ], show_div=False),
        pref_row("p_canary", 48, "防断网保护", [
            toggle_switch("sw_canary", 520 - 18 - 30, 16, True, t)
        ]),
    ])

    card2 = rect("OOBE_Prefs_Card_2", 436, 220, 520, 144, fill=t["card"], stroke=t["card_b"], r=12, children=[
        pref_row("p_auto", 0, "定时刷新订阅",
                 hourly_schedule_ctrl("oobe_sub", 520, "24", False, t, row_h=48, right_pad=18),
                 show_div=False),
        pref_row("p_failover", 48, "用尽自动切备用", [
            toggle_switch("sw_failover", 520 - 18 - 30, 16, False, t)
        ]),
        pref_row("p_port", 96, "混合端口", [
            fluent_number_box("oobe_in_port", 520 - 18 - 92, 11.5, "7897", t, w=92, h=25)
        ]),
    ])

    footer = rect("OOBE_Footer", 84, 556, 872, 40, fill="none", children=[
        rect("btn_skip", 872 - 110 - 10 - 82, 2, 82, 36, fill=t["card"], stroke=t["card_b"], r=8, children=[
            txt("lbl", "跳过", 0, 9, size=12.5, color=t["text"], weight=500, w=82, align="center")
        ]),
        rect("btn_finish", 872 - 110, 2, 110, 36, fill=t["accent"], r=8, children=[
            txt("lbl", "开始使用", 0, 9, size=12.5, color="#FFFFFF", weight=600, w=110, align="center")
        ]),
    ])

    oobe_canvas = rect("OOBE_Canvas", 0, TITLE_H, W, CONTENT_H, fill=t["canvas"], children=[
        # Calm Win11 Ambient Bloom behind left hero zone (Dark)
        circle("bloom_1", 16, 36, 260, fill=t["accent"], opacity=0.07),
        circle("bloom_2", 148, 172, 200, fill=t["ok"], opacity=0.05),
        # Left conversational & artwork column
        oobe_hero_prefs_artwork(t),
        txt("oobe_h1", "运行偏好", 84, 256, size=24, color=t["text"], weight=700),
        txt("oobe_sub1", "进入后可随时在设置中更改", 84, 298, size=13, color=t["sec"]),
        # Right interactive surface column
        card1,
        card2,
        footer,
    ])

    return rect("CCL-17_OOBE_Preferences_Dark", x, 0, W, H,
                fill=t["canvas"], stroke=t["card_b"], sw=1, r=10,
                children=[oobe_titlebar, oobe_canvas])


# ---------------------------------------------------------------------------
# CLI Runner, Export & Verification
# ---------------------------------------------------------------------------

# ---------------------------------------------------------------------------
# Artboard 24: First-Principles Empty-Subscription Overview (Light)
# ---------------------------------------------------------------------------

def artboard_24_overview_empty_light(x):
    t = LIGHT
    # Visual midpoint at window y=324px -> Body_Canvas starts at y=76 -> body_y midpoint = 248px.
    # Group height = 168px (52px badge + 14 + 22 title + 6 + 20 sub + 18 + 36 btn) -> gy = 164px.
    gy = 164
    kids = [
        # 52x52 soft accent icon badge with crisp vector layers icon
        rect("empty_icon_badge", round((CONTENT_W - 52) / 2), gy, 52, 52,
             fill=t["accent_soft"], stroke=t["accent_b"], r=15, children=[
            rect("layers_ic", 14, 14, 24, 24, fill="none", clip=False, children=[
                vec("l_top", 0, 0, "M12 3.5 L21 8 L12 12.5 L3 8 Z", stroke=t["accent"], sw=1.7),
                vec("l_mid", 0, 0, "M3 12.5 L12 17 L21 12.5", stroke=t["accent"], sw=1.7),
                vec("l_bot", 0, 0, "M3 17 L12 21.5 L21 17", stroke=t["accent"], sw=1.7),
            ]),
        ]),
        txt("empty_title", "尚未添加订阅", round((CONTENT_W - 320) / 2), gy + 66,
            size=15, color=t["text"], weight=700, w=320, align="center"),
        txt("empty_sub", "导入订阅链接、本地文件或已有 Clash 配置", round((CONTENT_W - 420) / 2), gy + 94,
            size=12.5, color=t["sec"], weight=400, w=420, align="center"),
        rect("btn_empty_import", round((CONTENT_W - 124) / 2), gy + 132, 124, 36,
             fill=t["accent"], r=8, effects=shadow(t["shadow"], dy=3, blur=10), children=[
            ic_plus(27, 10, "#FFFFFF"),
            txt("lbl", "导入订阅", 47, 9.5, size=12.5, color="#FFFFFF", weight=600),
        ]),
    ]
    return build_window("CCL-24_Overview_Empty_Light", x, t, active_nav="概览", title="概览",
                        content_children=kids, status_state="warn")


# ---------------------------------------------------------------------------
# Artboard 23: Native cgui Interactive Setup Installer (Light — 2 Non-Overlapping States)
# ---------------------------------------------------------------------------

def artboard_23_setup_installer_light(x):
    t = LIGHT

    def build_setup_titlebar(ww):
        cap_x = ww - 92
        return rect("Setup_Titlebar_36px", 0, 0, ww, 36, fill=t["titlebar"], children=[
            hline("tb_div", 0, 35, ww, t["div"]),
            ic_brand_cclash(14, 8, t, box_size=20),
            txt("tb_title", "cclash 安装", 42, 9, size=13, color=t["text"], weight=700),
            rect("tb_theme", cap_x - 34, 5, 28, 26, fill="none", r=6, children=[
                ic_sun_moon(t, 6, 5)
            ]),
            rect("win_min", cap_x, 0, 46, 36, fill="none", children=[
                vec("m", 18, 18, "M0 0 H10", stroke=t["sec"], sw=1.25)
            ]),
            rect("win_close", cap_x + 46, 0, 46, 36, fill="none", children=[
                vec("x", 18.5, 13.5, "M0 0 L9 9 M9 0 L0 9", stroke=t["sec"], sw=1.25)
            ]),
        ])

    def setup_checkbox(name, cx, cy, label, checked=True):
        chk = rect("box", 0, 0, 18, 18, fill=t["accent"] if checked else t["card"],
                   stroke=None if checked else t["card_b"], r=4.5, children=[
            vec("v", 0, 0, "M4.5 9.2 L7.6 12.2 L13.6 6", stroke="#FFFFFF", sw=1.7)
        ] if checked else [])
        tw = visual_width(label, 12.5)
        return rect(name, cx, cy, 26 + tw + 4, 20, fill="none", children=[
            chk,
            txt("lbl", label, 26, 0.5, size=12.5, color=t["text"], weight=400),
        ])

    # Window 1 — Interactive Setup (520x336 at x=36, y=18 -> y=18..354, zero overlap with Window 2!)
    w1_w, w1_h = 520, 336
    win1 = rect("Setup_State1_Configure", 36, 18, w1_w, w1_h,
                fill=t["card"], stroke=t["card_b"], sw=1, r=12,
                effects=shadow(t["shadow_lg"], dy=12, blur=32), children=[
        build_setup_titlebar(w1_w),
        # Hero header row (y=56, px=28)
        ic_brand_cclash(28, 56, t, box_size=44),
        txt("hero_name", "cclash", 86, 56, size=18, color=t["text"], weight=700),
        txt("hero_sub", "v0.1.2 · 包含内置 Mihomo 内核", 86, 82, size=12, color=t["sec"]),
        # Install directory section (y=120, inner width 464px at x=28..492)
        txt("lbl_dir", "安装位置", 28, 120, size=12, color=t["sec"], weight=600),
        txt("lbl_space", "所需空间 84 MB", 28 + 464 - 140, 120, size=11.5, color=t["muted"],
            family=FONT_UI, w=140, align="right"),
        fluent_text_box("in_install_dir", 28, 142, r"C:\Users\Tian\AppData\Local\Programs\cclash",
                        t, w=380, h=34),
        rect("btn_browse", 28 + 380 + 8, 142, 76, 34, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            txt("lbl", "浏览...", 0, 8, size=12, color=t["text"], weight=500, w=76, align="center")
        ]),
        # Options checkboxes (y=196, x=28, gap=24)
        setup_checkbox("chk_desktop", 28, 196, "桌面快捷方式", checked=True),
        setup_checkbox("chk_startmenu", 172, 196, "开始菜单快捷方式", checked=True),
        # Bottom footer (divider y=260, buttons y=278, right-aligned at x=492)
        hline("f1_div", 0, 260, w1_w, t["div"]),
        rect("btn_cancel", w1_w - 28 - 108 - 10 - 76, 278, 76, 34,
             fill=t["card"], stroke=t["card_b"], r=8, children=[
            txt("lbl", "取消", 0, 8, size=12.5, color=t["sec"], weight=500, w=76, align="center")
        ]),
        rect("btn_install", w1_w - 28 - 108, 278, 108, 34, fill=t["accent"], r=8, children=[
            txt("lbl", "立即安装", 0, 8, size=12.5, color="#FFFFFF", weight=600, w=108, align="center")
        ]),
    ])

    # Window 2 — Install Complete (520x300 at x=484, y=366 -> y=366..666, 12px clean gap below Window 1!)
    w2_w, w2_h = 520, 300
    win2 = rect("Setup_State2_Complete", 484, 366, w2_w, w2_h,
                fill=t["card"], stroke=t["card_b"], sw=1, r=12,
                effects=shadow(t["shadow_lg"], dy=12, blur=32), children=[
        build_setup_titlebar(w2_w),
        # Completed hero row (y=60, px=28)
        rect("ok_badge", 28, 60, 44, 44, fill=t["ok_bg"], stroke=t["ok_b"], r=12, children=[
            vec("ok_chk", 0, 0, "M14 22.5 L19.5 28 L30.5 16.5", stroke=t["ok"], sw=2.4)
        ]),
        txt("done_title", "安装完成", 86, 61, size=17, color=t["text"], weight=700),
        txt("done_path", r"C:\Users\Tian\AppData\Local\Programs\cclash", 86, 86,
            size=11.5, color=t["muted"], family=FONT_UI),
        # Completed progress bar (y=128, w=464)
        rect("done_bar", 28, 128, 464, 6, fill=t["ok"], r=3),
        txt("done_sub", "已部署 cclash、cclash-cli 与 Mihomo 内核", 28, 144, size=12, color=t["sec"]),
        # Launch checkbox (y=180)
        setup_checkbox("chk_launch", 28, 180, "立即启动 cclash", checked=True),
        # Bottom footer (divider y=224, button y=242)
        hline("f2_div", 0, 224, w2_w, t["div"]),
        rect("btn_finish", w2_w - 28 - 108, 242, 108, 34, fill=t["accent"], r=8, children=[
            txt("lbl", "完成", 0, 8, size=12.5, color="#FFFFFF", weight=600, w=108, align="center")
        ]),
    ])

    return rect("CCL-23_Setup_Installer_Light", x, 0, W, H,
                fill="#E9EEF5", stroke=t["card_b"], sw=1, r=10,
                children=[win1, win2])


# ---------------------------------------------------------------------------
# Artboards 28, 29 & 30: End-to-End Auto-Update Lifecycle (Available, Downloading, Live Updater & States)
# ---------------------------------------------------------------------------

def build_update_float_panel(t, mode, w=460, x=None, y=None):
    """Non-modal centered draggable update floating panel (zero backdrop dim)."""
    h_map = {"available": 318, "downloading": 334, "ready": 336}
    ph = h_map[mode]
    px = round((W - w) / 2) if x is None else x
    py = round((H - ph) / 2) if y is None else y

    title_map = {
        "available": "发现新版本",
        "downloading": "正在下载更新",
        "ready": "更新已就绪",
    }
    meta_map = {
        "available": "36.1 MB · SHA-256",
        "downloading": "36.1 MB · SHA-256",
        "ready": "36.1 MB · 已校验",
    }

    v_pill, _ = status_pill("v_new", "v0.1.3", 78, 61,
                            t["accent_soft"], t["accent"], t["accent_b"],
                            size=11.5, px=8, h=22, r=6, weight=600)

    kids = [
        rect("upd_hdr", 0, 0, w, 48, fill=t["sidebar"], children=[
            hline("hdr_div", 0, 47, w, t["div"]),
            ic_brand_cclash(20, 13, t, box_size=22),
            txt("m_title", title_map[mode], 50, 14, size=14.5, color=t["text"], weight=700),
            rect("m_close", w - 40, 11, 26, 26, fill="none", r=6, children=[
                ic_close(5, 5, t["muted"])
            ]),
        ]),
        txt("v_old", "v0.1.2", 20, 64, size=12, color=t["muted"], weight=500),
        ic_arrow_sm(60, 66, t["muted"]),
        v_pill,
        txt("v_meta", meta_map[mode], w - 20 - 150, 64, size=11.5, color=t["muted"], w=150, align="right"),
    ]

    notes_4 = [
        "•  横排品牌栏与侧栏底部零位移更新提醒",
        "•  完整下载进度条与后台下载支持",
        "•  使用中安全替换文件与自动重启恢复代理",
        "•  升级失败自动回滚保护",
    ]
    if mode == "available":
        notes_kids = [
            txt(f"n_{i}", line, 14, 14 + i * 28, size=12, color=t["sec"])
            for i, line in enumerate(notes_4)
        ]
        kids.extend([
            rect("Notes_Box", 20, 96, w - 40, 130, fill=t["canvas"], stroke=t["card_b"], r=9, children=notes_kids),
            hline("f_div", 0, 262, w, t["div"]),
            rect("btn_ignore", 20, 274, 76, 32, fill="none", r=7, children=[
                txt("lbl", "忽略此版本", 0, 7.5, size=12, color=t["muted"], weight=500, w=76, align="left")
            ]),
            rect("btn_later", w - 20 - 92 - 8 - 78, 274, 78, 32,
                 fill=t["card"], stroke=t["card_b"], r=7, children=[
                txt("lbl", "稍后提醒", 0, 7.5, size=12, color=t["sec"], weight=500, w=78, align="center")
            ]),
            rect("btn_download", w - 20 - 92, 274, 92, 32, fill=t["accent"], r=7, children=[
                txt("lbl", "下载更新", 0, 7.5, size=12, color="#FFFFFF", weight=600, w=92, align="center")
            ]),
        ])
    elif mode == "downloading":
        notes_kids = [
            txt(f"n_{i}", line, 14, 13 + i * 27, size=11.5, color=t["sec"])
            for i, line in enumerate(notes_4[:3])
        ]
        track_w = w - 40
        kids.extend([
            rect("Notes_Box", 20, 94, track_w, 102, fill=t["canvas"], stroke=t["card_b"], r=9, children=notes_kids),
            rect("DL_Track", 20, 214, track_w, 6, fill=t["subtle"], r=3, children=[
                rect("DL_Fill", 0, 0, round(track_w * 0.64), 6, fill=t["accent"], r=3),
            ]),
            txt("dl_stat", "23.1 / 36.1 MB · 4.8 MB/s", 20, 230, size=11.5, color=t["sec"]),
            txt("dl_eta", "64% · 约 3 秒", w - 20 - 120, 230, size=11.5, color=t["accent"], weight=600, w=120, align="right"),
            hline("f_div", 0, 278, w, t["div"]),
            rect("btn_bg_dl", 20, 290, 82, 32, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
                txt("lbl", "后台下载", 0, 7.5, size=12, color=t["text"], weight=500, w=82, align="center")
            ]),
            rect("btn_cancel_dl", w - 20 - 82, 290, 82, 32,
                 fill=t["danger_bg"], stroke=t["danger_b"], r=7, children=[
                txt("lbl", "取消下载", 0, 7.5, size=12, color=t["danger"], weight=500, w=82, align="center")
            ]),
        ])
    else:
        notes_kids = [
            txt(f"n_{i}", line, 14, 11 + i * 26, size=11.5, color=t["sec"])
            for i, line in enumerate(notes_4[:3])
        ]
        inner_w = w - 40
        kids.extend([
            rect("Notes_Box", 20, 94, inner_w, 96, fill=t["canvas"], stroke=t["card_b"], r=9, children=notes_kids),
            rect("Verified_Banner", 20, 204, inner_w, 34, fill=t["ok_bg"], stroke=t["ok_b"], r=8, children=[
                ic_check_circle(11, 9, t["ok"]),
                txt("v_msg", "安装包校验通过，重启后自动恢复代理与配置", 33, 9, size=11.5, color=t["ok"], weight=500),
            ]),
            hline("f_div", 0, 280, w, t["div"]),
            rect("btn_on_exit", 20, 292, 88, 32, fill=t["card"], stroke=t["card_b"], r=7, children=[
                txt("lbl", "退出时更新", 0, 7.5, size=12, color=t["sec"], weight=500, w=88, align="center")
            ]),
            rect("btn_restart_now", w - 20 - 124, 292, 124, 32, fill=t["accent"], r=7, children=[
                txt("lbl", "立即更新并重启", 0, 7.5, size=12, color="#FFFFFF", weight=600, w=124, align="center")
            ]),
        ])

    return rect(f"Update_Float_{mode}", px, py, w, ph, fill=t["card"], stroke=t["accent_b"],
                sw=1.25, r=12, effects=shadow(t["shadow_lg"], dy=14, blur=36), children=kids)


def artboard_28_update_available_light(x):
    t = LIGHT
    bg = build_overview_content(t, tun_on=False, active_group="节点选择")
    overlay = [build_update_float_panel(t, "available", w=460)]
    return build_window("CCL-28_Update_Available_Light", x, t, active_nav="概览", title="概览",
                        content_children=bg, overlay_children=overlay, update_state="available")


def artboard_29_update_downloading_dark(x):
    t = DARK
    overlay = [build_update_float_panel(t, "downloading", w=460)]
    return build_settings_page("CCL-29_Update_Downloading_Dark", x, t, scroll_view="bottom",
                               overlay_children=overlay, update_state="downloading",
                               downloading_row=True)


def artboard_30_live_updater_and_states_light(x):
    t = LIGHT

    def build_updater_titlebar(ww, disable_close=False):
        cap_x = ww - 92
        return rect("Updater_Titlebar_36px", 0, 0, ww, 36, fill=t["titlebar"], children=[
            hline("tb_div", 0, 35, ww, t["div"]),
            ic_brand_cclash(14, 8, t, box_size=20),
            txt("tb_title", "cclash 更新", 42, 9, size=13, color=t["text"], weight=700),
            rect("win_min", cap_x, 0, 46, 36, fill="none", children=[
                vec("m", 18, 18, "M0 0 H10", stroke=t["sec"], sw=1.25)
            ]),
            rect("win_close", cap_x + 46, 0, 46, 36, fill="none",
                 opacity=0.28 if disable_close else 1.0, children=[
                vec("x", 18.5, 13.5, "M0 0 L9 9 M9 0 L0 9", stroke=t["sec"], sw=1.25)
            ]),
        ])

    # 1) Top-Left (36, 28, 466x220): Live Updater Installing (72%)
    w_u = 466
    steps_data = [
        ("安全退出", "done"),
        ("校验签名", "done"),
        ("替换文件", "active"),
        ("重启恢复", "todo"),
    ]
    step_nodes = []
    step_xs = [24, 134, 244, 354]
    for i, (slbl, sst) in enumerate(steps_data):
        sx = step_xs[i]
        if sst == "done":
            step_nodes.append(rect(f"st_ic_{i}", sx, 134, 16, 16, fill=t["ok_bg"], stroke=t["ok_b"], r=8, children=[
                vec("c", 0, 0, "M4.5 8.2 L7.0 10.6 L11.5 5.6", stroke=t["ok"], sw=1.5)
            ]))
            scol, swt = t["sec"], 500
        elif sst == "active":
            step_nodes.append(rect(f"st_ic_{i}", sx, 134, 16, 16, fill=t["accent_soft"], stroke=t["accent_b"], r=8, children=[
                circle("d", 5, 5, 6, fill=t["accent"])
            ]))
            scol, swt = t["accent"], 600
        else:
            step_nodes.append(rect(f"st_ic_{i}", sx, 134, 16, 16, fill="none", stroke=t["card_b"], sw=1.25, r=8))
            scol, swt = t["muted"], 400
        step_nodes.append(txt(f"st_t_{i}", slbl, sx + 22, 134.5, size=11.5, color=scol, weight=swt))
        if i < 3:
            conn_col = t["ok_b"] if sst == "done" else t["div"]
            step_nodes.append(hline(f"st_l_{i}", sx + 78, 142, 24, conn_col))

    win_install = rect("Updater_Installing_72", 36, 28, w_u, 220,
                       fill=t["card"], stroke=t["card_b"], sw=1, r=12,
                       effects=shadow(t["shadow_lg"], dy=10, blur=28), children=[
        build_updater_titlebar(w_u, disable_close=True),
        ic_brand_cclash(24, 52, t, box_size=36),
        txt("u_title", "正在更新至 v0.1.3", 72, 52, size=15.5, color=t["text"], weight=700),
        txt("u_pct", "72%", w_u - 24 - 56, 54, size=14, color=t["accent"], weight=700, w=56, align="right"),
        txt("u_sub", "v0.1.2 → v0.1.3 · 完成后将自动重启", 72, 76, size=11.5, color=t["sec"]),
        rect("u_track", 24, 108, w_u - 48, 6, fill=t["subtle"], r=3, children=[
            rect("u_fill", 0, 0, round((w_u - 48) * 0.72), 6, fill=t["accent"], r=3)
        ]),
        *step_nodes,
        txt("u_detail", "正在部署 cclash.exe 与 Mihomo 内核...", 24, 178, size=11.5, color=t["sec"]),
    ])

    # 2) Top-Right (538, 28, 466x220): Live Updater Complete & Auto-Restart (100%)
    win_done = rect("Updater_Complete_100", 538, 28, w_u, 220,
                    fill=t["card"], stroke=t["card_b"], sw=1, r=12,
                    effects=shadow(t["shadow_lg"], dy=10, blur=28), children=[
        build_updater_titlebar(w_u, disable_close=False),
        rect("ok_badge", 24, 52, 36, 36, fill=t["ok_bg"], stroke=t["ok_b"], r=10, children=[
            vec("ok_chk", 0, 0, "M11.5 18.5 L16 23 L25 13.5", stroke=t["ok"], sw=2.2)
        ]),
        txt("d_title", "更新完成", 72, 52, size=15.5, color=t["text"], weight=700),
        txt("d_pct", "100%", w_u - 24 - 56, 54, size=14, color=t["ok"], weight=700, w=56, align="right"),
        txt("d_sub", "已成功更新至 v0.1.3", 72, 76, size=11.5, color=t["sec"]),
        rect("d_bar", 24, 108, w_u - 48, 6, fill=t["ok"], r=3),
        txt("d_msg", "正在重新启动 cclash 并自动恢复代理连接...", 24, 146, size=12, color=t["sec"]),
        rect("btn_relaunch", w_u - 24 - 76, 140, 76, 28, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            txt("lbl", "立即启动", 0, 6, size=11.5, color=t["text"], weight=500, w=76, align="center")
        ]),
    ])

    # 3) Bottom-Left (36, 274, 466x378): Bottom-Anchored Sidebar & Rail Update States Matrix
    def expanded_bottom_slice(sname, sx, sy, caption, state):
        skids = [
            hline("bottom_sep", 12, 52, 148, t["div"]),
            rect("nav_set", 10, 61, 152, 32, fill="none", r=8, children=[
                ic_settings(12, 8, t["muted"]),
                txt("lbl", "设置", 36, 7, size=13, color=t["sec"], weight=400),
            ]),
            rect("endpoint_pill", 10, 102, 152, 28, fill=t["subtle"], r=7, children=[
                circle("halo", 14, 8, 12, fill=t["ok"], opacity=0.22),
                circle("dot", 16.5, 10.5, 7, fill=t["ok"]),
                txt("port", ":7897", 36, 6, size=11.5, color=t["sec"], weight=500, family=FONT_UI),
            ]),
        ]
        cap_node = build_bottom_update_capsule(t, state, collapsed=False, sep_y=52)
        if cap_node is not None:
            skids.insert(0, cap_node)
        return rect(sname, sx, sy, 172, 156, fill="none", children=[
            txt("cap", caption, 0, 0, size=10.5, color=t["sec"], weight=500),
            rect("box", 0, 16, 172, 140, fill=t["sidebar"], stroke=t["card_b"], r=9, children=skids),
        ])

    def compact_bottom_slice(sname, sx, sy, caption, state):
        ckids = [
            hline("bottom_sep", 12, 46, 32, t["div"]),
            rect("nav_set", 8, 52, 40, 30, fill="none", r=8, children=[
                ic_settings(12, 7, t["muted"]),
            ]),
        ]
        cap_node = build_bottom_update_capsule(t, state, collapsed=True, sep_y=46)
        if cap_node is not None:
            cap_node["y"] = 4 if state == "downloading" else 10
            ckids.insert(0, cap_node)
        return rect(sname, sx, sy, 56, 102, fill="none", children=[
            txt("cap", caption, 0, 0, size=10.5, color=t["sec"], weight=500, w=56, align="center"),
            rect("box", 0, 16, 56, 86, fill=t["sidebar"], stroke=t["card_b"], r=9, children=ckids),
        ])

    states_card = rect("Sidebar_Update_States_Matrix", 36, 274, w_u, 378,
                       fill=t["card"], stroke=t["card_b"], sw=1, r=12,
                       effects=shadow(t["shadow"], dy=6, blur=18), children=[
        txt("m_hdr", "侧栏底部更新状态 · 零挤压位移", 20, 14, size=13.5, color=t["text"], weight=700),
        expanded_bottom_slice("sl_idle", 20, 42, "常态 · 底部留白", "idle"),
        expanded_bottom_slice("sl_avail", 202, 42, "发现新版本", "available"),
        expanded_bottom_slice("sl_dl", 20, 208, "下载中 · 64%", "downloading"),
        expanded_bottom_slice("sl_ready", 202, 208, "已就绪 · 待重启", "ready"),
        compact_bottom_slice("sl_rail_avail", 390, 42, "新版本", "available"),
        compact_bottom_slice("sl_rail_dl", 390, 152, "下载中", "downloading"),
        compact_bottom_slice("sl_rail_ready", 390, 262, "待重启", "ready"),
    ])

    # 4) Bottom-Right (538, 295, 466x336): Ready-to-Install Floating Panel
    ready_panel = build_update_float_panel(t, "ready", w=w_u, x=538, y=295)

    return rect("CCL-30_Live_Updater_And_States_Light", x, 0, W, H,
                fill="#E9EEF5", stroke=t["card_b"], sw=1, r=10,
                children=[win_install, win_done, states_card, ready_panel])


# ---------------------------------------------------------------------------
# Artboards 31 & 32: Traffic Analytics & Leaderboard (Light & Dark)
# ---------------------------------------------------------------------------

def build_stats_content(t, range_idx, scope_idx, dim_idx,
                        total_vol, dl_ul_txt, proxy_ratio, proxy_val_txt, direct_val_txt, conn_cnt_txt,
                        peak_txt, bar_heights, x_labels, rows,
                        open_menu_row=None):
    kids = []

    # 1) Top Control Bar (y=8, h=32, w=820)
    range_seg, range_w = segmented_control(
        "stats_range_seg", 24, 9, ["本次运行", "今日", "近 7 天", "近 30 天"],
        range_idx, t, h=30, item_w=62,
    )
    scope_seg, _ = segmented_control(
        "stats_scope_seg", 24 + range_w + 10, 9, ["全部", "仅代理", "仅直连"],
        scope_idx, t, h=30, item_w=52,
    )
    btn_clear = rect("btn_clear_stats", 24 + 820 - 78, 9, 78, 30,
                     fill=t["card"], stroke=t["card_b"], r=7, children=[
        txt("lbl", "清空统计", 0, 7, size=12, color=t["sec"], weight=500, w=78, align="center")
    ])
    kids.extend([range_seg, scope_seg, btn_clear])

    # 2) Band 1: Two-Column Summary Band (y=52, h=136, gap=14, col_w=403)
    band_y = 52
    band_h = 136
    col_w = 403

    # Left Card: Traffic Overview & Split Ratio
    bar_w = 371
    seam = 2
    p_w = max(8, round(bar_w * proxy_ratio) - seam // 2)
    d_x = p_w + seam
    d_w = max(8, bar_w - d_x)

    summary_card = rect("Stats_Summary_Card", 24, band_y, col_w, band_h,
                        fill=t["card"], stroke=t["card_b"], r=12, children=[
        txt("total_vol", total_vol, 16, 14, size=22, color=t["text"], weight=700, family=FONT_UI),
        txt("dl_ul", dl_ul_txt, 160, 21, size=12, color=t["sec"], weight=500, family=FONT_UI,
            w=227, align="right"),
        rect("ratio_bar", 16, 56, bar_w, 8, fill="none", r=4, clip=True, children=[
            rect("seg_proxy", 0, 0, p_w, 8, fill=t["accent"], r=3),
            rect("seg_direct", d_x, 0, d_w, 8, fill=t["ok"], r=3),
        ]),
        # Legend row (y=80)
        circle("dot_proxy", 16, 85, 7, fill=t["accent"]),
        txt("lbl_proxy", "代理", 29, 80, size=12, color=t["sec"], weight=500),
        txt("val_proxy", proxy_val_txt, 16, 101, size=12.5, color=t["text"], weight=600, family=FONT_UI),
        circle("dot_direct", 148, 85, 7, fill=t["ok"]),
        txt("lbl_direct", "直连", 161, 80, size=12, color=t["sec"], weight=500),
        txt("val_direct", direct_val_txt, 148, 101, size=12.5, color=t["text"], weight=600, family=FONT_UI),
        txt("conn_cnt", conn_cnt_txt, 275, 102, size=11.5, color=t["muted"], w=112, align="right"),
    ])
    kids.append(summary_card)

    # Right Card: Hourly / Period Stacked Trend Bars
    trend_kids = [
        txt("trend_title", "时段趋势", 16, 14, size=12.5, color=t["text"], weight=600),
        txt("trend_peak", peak_txt, 216, 15, size=11, color=t["muted"], family=FONT_UI, w=171, align="right"),
        hline("trend_mid", 16, 75, 371, t["div"]),
        hline("trend_base", 16, 108, 371, t["div"]),
    ]
    n_bars = len(bar_heights)
    bw = 18
    for i, (hp, hd) in enumerate(bar_heights):
        bx = 16 + round(i * (371 - bw) / max(1, n_bars - 1))
        if hp > 0:
            trend_kids.append(rect(f"bar_p_{i}", bx, 108 - hp, bw, hp, fill=t["accent"], r=2.5))
        if hd > 0:
            dy = 108 - hp - 1.5 - hd if hp > 0 else 108 - hd
            trend_kids.append(rect(f"bar_d_{i}", bx, round(dy, 1), bw, hd, fill=t["ok"], r=2.5))

    x_slots = [
        (16, 48, "left"),
        (100, 50, "center"),
        (176, 50, "center"),
        (252, 50, "center"),
        (339, 48, "right"),
    ]
    for i, lbl in enumerate(x_labels[:5]):
        lx, lw, lalign = x_slots[i]
        trend_kids.append(txt(f"xl_{i}", lbl, lx, 114, size=10, color=t["muted"],
                              family=FONT_UI, w=lw, align=lalign))

    trend_card = rect("Stats_Trend_Card", 24 + col_w + 14, band_y, col_w, band_h,
                      fill=t["card"], stroke=t["card_b"], r=12, children=trend_kids)
    kids.append(trend_card)

    # 3) Band 2: Full-Width Top Traffic Leaderboard Card (x=24, y=202, w=820, h=388)
    dim_seg, _ = segmented_control(
        "stats_dim_seg", 14, 9, ["应用", "域名", "目标 IP", "策略节点"],
        dim_idx, t, h=30, item_w=68,
    )
    lb_kids = [
        rect("Leaderboard_Toolbar", 0, 0, 820, 48, fill="none", children=[
            dim_seg,
            rect("stats_search", 820 - 14 - 76 - 8 - 190, 10, 190, 28,
                 fill=t["canvas"], stroke=t["card_b"], r=7, children=[
                ic_search(8, 6, t["muted"]),
                txt("ph", "搜索应用、域名或 IP", 29, 6.5, size=11.5, color=t["muted"]),
            ]),
            rect("stats_sort_pill", 820 - 14 - 76, 10, 76, 28,
                 fill=t["subtle"], stroke=t["card_b"], r=7, children=[
                txt("lbl", "总流量 ↓", 0, 6.5, size=11.5, color=t["sec"], weight=500, w=76, align="center")
            ]),
            hline("lb_hdr_div", 0, 47, 820, t["div"]),
        ]),
    ]

    mix_bg = "#F5F3FF" if t["name"] == "light" else "#271D42"
    mix_fg = "#7C3AED" if t["name"] == "light" else "#A78BFA"
    mix_bd = "#DDD6FE" if t["name"] == "light" else "#4C3680"

    max_pct = max((r[2] for r in rows), default=40.0)
    bar_scale_max = max(max_pct * 1.12, 40.0)

    row_h = 56
    for idx, (rname, rtag, pct_val, vol_txt, dl_ul_row, sub_txt, p_share) in enumerate(rows):
        ry = 48 + idx * row_h
        is_sel = (open_menu_row == idx)
        rkids = []
        if idx > 0:
            rkids.append(hline("rdiv", 16, 0, 788, t["div"]))
        if is_sel:
            rkids.append(rect("sel_bar", 0, 8, 3, row_h - 16, fill=t["accent"], r=1.5))

        # Col 1: Rank badge + primary name + routing pill + subline
        is_top3 = (idx < 3)
        rkids.append(rect("rank_badge", 16, 18, 20, 20,
                          fill=t["accent_soft"] if is_top3 else t["subtle"],
                          stroke=t["accent_b"] if is_top3 else None, r=6, children=[
            txt("n", str(idx + 1), 0, 2.5, size=10.5,
                color=t["accent"] if is_top3 else t["muted"],
                weight=700 if is_top3 else 600, family=FONT_UI, w=20, align="center")
        ]))
        rkids.append(txt("rname", rname, 46, 9.5, size=13, color=t["text"], weight=600, family=FONT_UI))
        tag_x = 46 + visual_width(rname, 13) + 8
        if rtag == "代理":
            p_bg, p_fg, p_bd = t["accent_soft"], t["accent"], t["accent_b"]
        elif rtag == "直连":
            p_bg, p_fg, p_bd = t["ok_bg"], t["ok"], t["ok_b"]
        else:
            p_bg, p_fg, p_bd = mix_bg, mix_fg, mix_bd
        rpill, _ = status_pill("rtag", rtag, tag_x, 10, p_bg, p_fg, p_bd,
                               size=10, px=6, h=18, r=5, weight=600)
        rkids.append(rpill)
        rkids.append(txt("rsub", sub_txt, 46, 32, size=11, color=t["muted"]))

        # Col 2: Proportional horizontal usage bar (w=180, h=6) + percentage
        fill_total = max(10, round(180 * pct_val / bar_scale_max))
        bar_kids = []
        if p_share >= 0.99:
            bar_kids.append(rect("fp", 0, 0, fill_total, 6, fill=t["accent"], r=3))
        elif p_share <= 0.01:
            bar_kids.append(rect("fd", 0, 0, fill_total, 6, fill=t["ok"], r=3))
        else:
            pw_seg = max(4, round(fill_total * p_share) - 1)
            dw_seg = max(4, fill_total - pw_seg - 1.5)
            bar_kids.append(rect("fp", 0, 0, pw_seg, 6, fill=t["accent"], r=2.5))
            bar_kids.append(rect("fd", pw_seg + 1.5, 0, dw_seg, 6, fill=t["ok"], r=2.5))

        rkids.append(rect("usage_track", 380, 25, 180, 6, fill=t["subtle"], r=3, children=bar_kids))
        rkids.append(txt("pct_txt", f"{pct_val:.1f}%", 570, 20, size=11.5, color=t["sec"],
                         weight=500, family=FONT_UI, w=42, align="right"))

        # Col 3: Exact volume + ↓/↑ subline
        rkids.append(txt("vol_txt", vol_txt, 624, 9.5, size=13, color=t["text"],
                         weight=600, family=FONT_UI, w=134, align="right"))
        rkids.append(txt("dlul_txt", dl_ul_row, 624, 32, size=10.5, color=t["muted"],
                         family=FONT_UI, w=134, align="right"))

        # Col 4: Subtle 28x26 quick-action button
        rkids.append(rect("btn_more", 772, 15, 28, 26,
                          fill=t["nav_active"] if is_sel else t["subtle"],
                          stroke=t["accent_b"] if is_sel else None, r=6, children=[
            ic_more_h(6, 5, t["accent"] if is_sel else t["sec"])
        ]))

        lb_kids.append(rect(f"lb_row_{idx}", 0, ry, 820, row_h,
                            fill=t["accent_soft"] if is_sel else "none", children=rkids))

    leaderboard_card = rect("Stats_Leaderboard_Card", 24, 202, 820, 388,
                            fill=t["card"], stroke=t["card_b"], r=12, children=lb_kids)
    kids.append(leaderboard_card)

    # Optional anchored quick-action context menu (CCL-32) — right-aligned directly below trigger button
    if open_menu_row is not None:
        menu_y = 202 + 48 + open_menu_row * row_h + 44
        menu_x = 24 + 800 - 156
        ctx_menu = rect("Stats_Row_Context_Menu", menu_x, menu_y, 156, 146,
                        fill=t["card"], stroke=t["accent_b"], sw=1.1, r=10,
                        effects=shadow(t["shadow_lg"], dy=10, blur=26), children=[
            rect("cm_direct", 6, 6, 144, 30, fill=t["nav_active"], r=6, children=[
                ic_direct(10, 7, t["ok"]),
                txt("t", "直连此域名", 34, 7, size=12, color=t["text"], weight=500),
            ]),
            rect("cm_proxy", 6, 38, 144, 30, fill="none", r=6, children=[
                ic_nodes(10, 7, t["accent"]),
                txt("t", "代理此域名", 34, 7, size=12, color=t["sec"]),
            ]),
            rect("cm_reject", 6, 70, 144, 30, fill="none", r=6, children=[
                ic_shield_block(10, 7, t["warn"]),
                txt("t", "拦截此域名", 34, 7, size=12, color=t["sec"]),
            ]),
            hline("cm_sep", 10, 105, 136, t["div"]),
            rect("cm_copy", 6, 110, 144, 30, fill="none", r=6, children=[
                ic_copy(10, 7, t["sec"]),
                txt("t", "复制域名", 34, 7, size=12, color=t["sec"]),
            ]),
        ])
        kids.append(ctx_menu)

    return kids


def artboard_31_stats_analytics_light(x):
    t = LIGHT
    rows = [
        ("chrome.exe", "代理", 34.2, "1.58 GB", "↓ 1.49 GB  ↑ 92 MB", "184 连接 · 主要经 日本东京 01", 1.0),
        ("steam.exe", "直连", 24.6, "1.14 GB", "↓ 1.10 GB  ↑ 41 MB", "42 连接 · 直连规则包", 0.0),
        ("cursor.exe", "代理", 16.8, "794 MB", "↓ 682 MB  ↑ 112 MB", "312 连接 · 主要经 美国圣何塞 01", 1.0),
        ("telegram.exe", "代理", 11.2, "530 MB", "↓ 448 MB  ↑ 82 MB", "68 连接 · 主要经 新加坡 BGP 03", 1.0),
        ("onedrive.exe", "混合", 7.4, "350 MB", "↓ 240 MB  ↑ 110 MB", "95 连接 · 代理 62% / 直连 38%", 0.62),
        ("git.exe", "代理", 5.8, "274 MB", "↓ 218 MB  ↑ 56 MB", "29 连接 · GitHub 规则包", 1.0),
    ]
    bars = [
        (10, 6), (8, 5), (6, 4), (16, 9), (26, 14), (36, 16),
        (30, 14), (42, 18), (46, 16), (38, 15), (34, 14), (28, 12),
    ]
    content = build_stats_content(
        t, range_idx=1, scope_idx=0, dim_idx=0,
        total_vol="4.62 GB",
        dl_ul_txt="↓ 4.18 GB   ↑ 440 MB",
        proxy_ratio=0.68,
        proxy_val_txt="3.14 GB · 68%",
        direct_val_txt="1.48 GB · 32%",
        conn_cnt_txt="1,284 次连接",
        peak_txt="峰值 680 MB/h",
        bar_heights=bars,
        x_labels=["00:00", "06:00", "12:00", "18:00", "现在"],
        rows=rows,
        open_menu_row=None,
    )
    return build_window("CCL-31_Stats_Analytics_Light", x, t, active_nav="统计", title="统计",
                        content_children=content)


def artboard_32_stats_analytics_dark(x):
    t = DARK
    rows = [
        ("googlevideo.com", "代理", 38.4, "7.06 GB", "↓ 6.84 GB  ↑ 220 MB", "412 连接 · 日本东京 01", 1.0),
        ("github.com", "代理", 21.0, "3.86 GB", "↓ 3.22 GB  ↑ 640 MB", "628 连接 · 日本大阪 02", 1.0),
        ("api.anthropic.com", "代理", 14.5, "2.67 GB", "↓ 2.15 GB  ↑ 520 MB", "1,042 连接 · 美国圣何塞 01", 1.0),
        ("cloudfront.net", "代理", 10.8, "1.99 GB", "↓ 1.84 GB  ↑ 150 MB", "276 连接 · 新加坡 BGP 03", 1.0),
        ("registry-1.docker.io", "代理", 8.9, "1.64 GB", "↓ 1.46 GB  ↑ 180 MB", "154 连接 · 日本东京 01", 1.0),
        ("discord.com", "代理", 6.4, "1.18 GB", "↓ 990 MB  ↑ 190 MB", "388 连接 · 香港 IEPL 02", 1.0),
    ]
    bars = [
        (22, 8), (28, 10), (34, 11), (30, 9), (44, 14), (48, 13),
        (38, 12), (42, 13), (50, 12), (36, 11), (40, 12), (34, 10),
    ]
    content = build_stats_content(
        t, range_idx=2, scope_idx=1, dim_idx=1,
        total_vol="18.4 GB",
        dl_ul_txt="↓ 16.5 GB   ↑ 1.90 GB",
        proxy_ratio=0.76,
        proxy_val_txt="18.4 GB · 76%",
        direct_val_txt="5.80 GB · 24%",
        conn_cnt_txt="4,820 次连接",
        peak_txt="峰值 920 MB/h",
        bar_heights=bars,
        x_labels=["12-21", "12-22", "12-24", "12-26", "今日"],
        rows=rows,
        open_menu_row=1,
    )
    return build_window("CCL-32_Stats_Analytics_Dark", x, t, active_nav="统计", title="统计",
                        content_children=content)


def run_cli(cli_path: str, *args) -> str:
    res = subprocess.run([cli_path, *map(str, args)], check=False, capture_output=True,
                         encoding="utf-8", errors="replace")
    if res.returncode != 0:
        raise SystemExit(f"figcraft-cli failed ({res.returncode}):\n{res.stderr}\n{res.stdout}")
    return res.stdout


def verify_png(path: Path):
    with path.open("rb") as f:
        header = f.read(24)
    sig = b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR"
    if len(header) != 24 or header[:16] != sig:
        raise ValueError(f"Not a valid PNG: {path}")
    pw, ph = struct.unpack(">II", header[16:24])
    if (pw, ph) != (W * 2, H * 2):
        raise ValueError(f"Unexpected @2x dimensions for {path}: got {pw}x{ph}, want {W*2}x{H*2}")


def main():
    cli_path = resolve_figcraft_cli()
    print(f"Using figcraft-cli: {cli_path}")

    pages = (
        ("01 · 核心工作台（概览 · 节点 · 订阅）", (
            artboard_01_overview_light(0),
            artboard_24_overview_empty_light(1120),
            artboard_02_overview_dark(2240),
            artboard_22_oobe_language_light(3360),
            artboard_16_oobe_import_light(4480),
            artboard_17_oobe_preferences_dark(5600),
            artboard_14_overview_quota_alert_dark(6720),
            artboard_03_nodes_light(7840),
            artboard_20_nodes_collapsed_light(8960),
            artboard_26_nodes_region_lock_dark(10080),
            artboard_04_profiles_light(11200),
            artboard_23_setup_installer_light(12320),
        )),
        ("02 · 运维管理（连接 · 统计 · 诊断 · DNS · 同步 · 设置 · 日志 · TUN）", (
            artboard_05_connections_dark(0),
            artboard_06_diagnostics_light(1120),
            artboard_19_dns_page_dark(2240),
            artboard_21_sync_page_light(3360),
            artboard_07_settings_light(4480),
            artboard_18_settings_network_light(5600),
            artboard_27_settings_routing_light(6720),
            artboard_15_settings_piano_dark(7840),
            artboard_09_logs_dark(8960),
            artboard_10_tun_scope_modal_dark(10080),
            artboard_25_sync_webdav_float_dark(11200),
            artboard_28_update_available_light(12320),
            artboard_29_update_downloading_dark(13440),
            artboard_30_live_updater_and_states_light(14560),
            artboard_31_stats_analytics_light(15680),
            artboard_32_stats_analytics_dark(16800),
            artboard_33_diagnostics_websites_light(17920),
            artboard_34_diagnostics_websites_dark(19040),
        )),
        ("03 · 规则系统（自定义规则 · 内置规则 · 订阅规则）", (
            artboard_08_rules_light(0),
            artboard_11_rules_list_detailed_dark(1120),
            artboard_12_rules_custom_light(2240),
            artboard_13_rules_subscription_dark(3360),
        )),
    )

    commands = [{"command": "file.rename", "params": {"name": DOCUMENT.stem}}]
    for idx, (page_name, frames) in enumerate(pages):
        commands.extend([
            {"command": "page.add" if idx else "page.rename", "params": {"name": page_name}},
            {"command": "page.select", "params": {"index": idx}},
            {"command": "page.setBackground", "params": {"color": "#DDE3EC"}},
        ])
        for frame in frames:
            commands.append({"command": "node.create", "params": frame})
    commands.append({"command": "page.select", "params": {"index": 0}})

    work = DESIGN_DIR / f".cclash-v1-{uuid4().hex}"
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
        for page_name, frames in pages:
            for frame in frames:
                png_path = work / f"{frame['name']}.png"
                run_cli(cli_path, "export", draft, "--page", page_name, "--node", frame["name"],
                        "--scale", 2, "--format", "png", "--out", png_path)
                verify_png(png_path)
                exported.append(png_path)

        draft.replace(DOCUMENT)
        expected_names = {p.name for p in exported}
        for old_png in EXPORTS.glob("*.png"):
            if old_png.name not in expected_names:
                old_png.unlink()
        for p in exported:
            dst = EXPORTS / p.name
            p.replace(dst)
            print(f"Exported: {dst} ({W * 2}x{H * 2})")
    finally:
        rmtree(work, ignore_errors=True)

    print("\n=== figcraft-cli info ===")
    print(run_cli(cli_path, "info", DOCUMENT).strip())


if __name__ == "__main__":
    main()
