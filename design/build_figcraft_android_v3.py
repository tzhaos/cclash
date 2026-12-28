#!/usr/bin/env python3
"""Build cclash Android v3 (Simplified & Motion-First UI Specification, 9 Artboards)
native editable .figcraft document and export @2x PNGs via figcraft-cli.exe.

Design Philosophy:
- Calm, spacious, mobile-first information density (3-Tab Bottom Nav: 首页 / 节点 / 设置)
- Hero Connection Card with tactile concentric pulse Power button, Mode capsule, and 1-line speed footer
- On-demand Filter Bottom Sheet for Nodes (zero permanent filter walls or stacked bottom docks)
- Grouped 3-section Settings list (zero tile walls, zero decorative OS preview cards)
- Comprehensive 60-120fps cgui Motion Choreography Specification
- Zero Unicode emojis, zero forbidden jargon, verified Light & Dark Fluent contrast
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
DOCUMENT = DESIGN_DIR / "cclash_android_v3.figcraft"
EXPORTS = DESIGN_DIR / "exports-android-v3"
ARTIFACT_EXPORTS = Path(
    r"C:\Users\Tian\.gemini\antigravity\brain\8e5d9aad-3d32-4080-98f2-373054a4ed12\android-v3-design"
)

FONT_UI = "Segoe UI Variable"
FONT_CJK = "Microsoft YaHei UI"
FONT_MONO = "Consolas"

PW, PH = 360, 760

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
        Path(r"F:\Workspace\.codex-runs\tools\figcraft\figcraft-0.19.0-windows-x64-portable\figcraft-cli.exe"),
        Path(r"C:\Program Files\ArtCraft\FigCraft\figcraft-cli.exe"),
    ]
    tools_root = Path(r"F:\Workspace\.codex-runs\tools\figcraft")
    if tools_root.exists():
        for p in tools_root.rglob("figcraft-cli.exe"):
            if p not in candidates:
                candidates.append(p)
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
    "ok_solid": "#16A34A",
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
    "ok_solid": "#16A34A",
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


def circle(name, x, y, d, fill="none", stroke=None, sw=1, opacity=None, effects=None):
    props = {"fill": fill}
    if stroke:
        props["stroke"] = stroke
        props["strokeWeight"] = sw
        props["strokeAlign"] = "inside"
    if opacity is not None:
        props["opacity"] = opacity
    if effects:
        props["effects"] = effects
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


def status_pill(name, label, x, y, bg, fg, border=None, size=10.5, px=8, h=22, r=11,
                family=FONT_UI, weight=600, dot_color=None):
    tw = visual_width(label, size, mono=(family == FONT_MONO))
    extra = 12 if dot_color else 0
    bw = tw + px * 2 + extra
    ty = round((h - size * 1.32) / 2, 1)
    kids = []
    if dot_color:
        kids.append(circle("dot", px, round((h - 6.5) / 2, 1), 6.5, fill=dot_color))
        kids.append(txt("lbl", label, px + 11, ty, size=size, color=fg, weight=weight, family=family))
    else:
        kids.append(txt("lbl", label, 0, ty, size=size, color=fg, weight=weight, family=family, w=bw, align="center"))
    return rect(name, x, y, bw, h, fill=bg, stroke=border, r=r, children=kids), bw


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


def flag_filter_pill(name, code, label, x, y, active, t, h=30):
    bg = t["accent_soft"] if active else t["card"]
    fg = t["accent"] if active else t["sec"]
    bd = t["accent"] if active else t["card_b"]
    sw = 1.25 if active else 1.0
    wt = 600 if active else 500
    ty = round((h - 14.5) / 2.0, 1)
    if not code:
        tw = visual_width(label, 11)
        bw = tw + 22
        return rect(name, x, y, bw, h, fill=bg, stroke=bd, sw=sw, r=h / 2, children=[
            txt("t", label, 0, ty, size=11, color=fg, weight=wt, w=bw, align="center")
        ]), bw
    tw = visual_width(label, 11)
    bw = 26 + tw + 11
    return rect(name, x, y, bw, h, fill=bg, stroke=bd, sw=sw, r=h / 2, children=[
        flag_badge("fl", code, 9, round((h - 10) / 2.0, 1), t, w=14, h=10),
        txt("t", label, 27, ty, size=11, color=fg, weight=wt),
    ]), bw


def toggle_switch(name, x, y, on, t, active_color=None, w=36, h=20):
    track_col = (active_color or t["accent"]) if on else t["switch_off"]
    d = h - 4
    kx = w - d - 2 if on else 2
    return rect(name, x, y, w, h, fill=track_col, r=h / 2, children=[
        circle("knob", kx, 2, d, fill=t["knob"], effects=shadow("rgba(15,23,42,0.14)", dy=1, blur=3))
    ])


def segmented_capsule(name, x, y, w, h, labels, active_idx, t, size=11.5, pill_radius=None):
    pad = 3
    inner_w = w - pad * 2
    slot_w = inner_w / len(labels)
    outer_r = pill_radius if pill_radius is not None else h / 2
    inner_r = max(6, outer_r - 2.5)
    ty = round((h - pad * 2 - size * 1.32) / 2.0, 1)
    kids = []
    for i, lbl in enumerate(labels):
        is_act = (i == active_idx)
        sx = round(pad + i * slot_w, 1)
        sw_box = round(slot_w, 1)
        if is_act:
            bg = t["card"] if t["name"] == "light" else "#283142"
            fg = t["accent"]
            eff = shadow("rgba(15, 23, 42, 0.10)" if t["name"] == "light" else "rgba(0,0,0,0.35)", dy=2, blur=6)
            bd = t["div"] if t["name"] == "light" else "#364154"
        else:
            bg, fg, eff, bd = "none", t["sec"], None, None
        kids.append(rect(f"seg_{i}", sx, pad, sw_box, h - pad * 2, fill=bg, stroke=bd,
                         r=inner_r, effects=eff, children=[
            txt("t", lbl, 0, ty, size=size, color=fg, weight=600 if is_act else 500,
                w=sw_box, align="center")
        ]))
    return rect(name, x, y, w, h, fill=t["subtle"], stroke=t["div"], r=outer_r, children=kids)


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
            bg, bd, fg, wt = t["ok_solid"], None, t["on_accent"], 600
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


def ic_home(x, y, c):
    return ic_box("ic_home", x, y, [
        vec("roof", 0, 0, "M2.5 7.6 L8 2.8 L13.5 7.6", stroke=c, sw=1.45),
        vec("wall", 0, 0, "M4 6.6 V13.2 H12 V6.6", stroke=c, sw=1.35),
        vec("door", 0, 0, "M6.8 13.2 V9.8 H9.2 V13.2", stroke=c, sw=1.25),
    ])


def ic_nodes(x, y, c):
    return ic_box("ic_nodes", x, y, [
        circle("ring", 2, 2, 12, stroke=c, sw=1.35),
        vec("lat", 0, 0, "M2.3 8 H13.7", stroke=c, sw=1.15),
        vec("lon", 0, 0, "M8 2.2 C6 4.5 6 11.5 8 13.8 M8 2.2 C10 4.5 10 11.5 8 13.8", stroke=c, sw=1.15),
    ])


def ic_rules(x, y, c):
    return ic_box("ic_rules", x, y, [
        vec("funnel", 0, 0, "M2.5 3.5 H13.5 L9.5 8.2 V12.5 L6.5 13.8 V8.2 Z", stroke=c, sw=1.25)
    ])


def ic_settings(x, y, c):
    return ic_box("ic_settings", x, y, [
        circle("outer", 2.5, 2.5, 11, stroke=c, sw=1.35),
        circle("inner", 6, 6, 4, stroke=c, sw=1.3),
    ])


def ic_layers(x, y, c):
    return ic_box("ic_layers", x, y, [
        vec("top", 0, 0, "M8 2.6 L13.4 5.6 L8 8.6 L2.6 5.6 Z", stroke=c, sw=1.3),
        vec("mid", 0, 0, "M2.8 8.8 L8 11.6 L13.2 8.8", stroke=c, sw=1.25),
        vec("bot", 0, 0, "M2.8 11.4 L8 14.0 L13.2 11.4", stroke=c, sw=1.2),
    ])


def ic_apps(x, y, c):
    return ic_box("ic_apps", x, y, [
        rect("a1", 2.4, 2.4, 4.6, 4.6, fill="none", stroke=c, sw=1.3, r=1.2),
        rect("a2", 9.0, 2.4, 4.6, 4.6, fill="none", stroke=c, sw=1.3, r=1.2),
        rect("a3", 2.4, 9.0, 4.6, 4.6, fill="none", stroke=c, sw=1.3, r=1.2),
        rect("a4", 9.0, 9.0, 4.6, 4.6, fill="none", stroke=c, sw=1.3, r=1.2),
    ])


def ic_palette(x, y, c):
    return ic_box("ic_palette", x, y, [
        circle("ring", 2.2, 2.2, 11.6, stroke=c, sw=1.3),
        circle("d1", 5.2, 5.4, 1.8, fill=c),
        circle("d2", 8.8, 4.8, 1.8, fill=c),
        circle("d3", 10.2, 8.2, 1.8, fill=c),
        circle("d4", 6.2, 9.8, 2.2, fill="none", stroke=c, sw=1.1),
    ])


def ic_filter(x, y, c):
    return ic_box("ic_filter", x, y, [
        vec("l1", 0, 0, "M2.4 4.8 H13.6 M2.4 11.2 H13.6", stroke=c, sw=1.35),
        circle("k1", 4.6, 3.0, 3.6, fill=c),
        circle("k2", 8.8, 9.4, 3.6, fill=c),
    ])


def ic_bolt(x, y, c, size=16):
    s = size / 16.0
    p = _scale_svg_path("M9 2 L3.8 8.8 H8 L7 14 L12.2 7.2 H8 Z", s)
    return ic_box("ic_bolt", x, y, [vec("z", 0, 0, p, stroke=c, sw=1.4 * s)], size=size)


def ic_power(x, y, c, size=34, sw=2.8):
    s = size / 16.0
    arc = (
        f"M{4.8*s:.2f} {4.2*s:.2f} "
        f"A{5.4*s:.2f} {5.4*s:.2f} 0 1 0 {11.2*s:.2f} {4.2*s:.2f}"
    )
    stem = f"M{8.0*s:.2f} {2.0*s:.2f} V{7.8*s:.2f}"
    return ic_box("ic_power", x, y, [
        vec("arc", 0, 0, arc, stroke=c, sw=sw),
        vec("stem", 0, 0, stem, stroke=c, sw=sw),
    ], size=size)


def ic_arrow_left(x, y, c):
    return ic_box("ic_arrow_l", x, y, [
        vec("shaft", 0, 0, "M12.5 8 H3.8", stroke=c, sw=1.55),
        vec("head", 0, 0, "M7.6 4.0 L3.6 8 L7.6 12.0", stroke=c, sw=1.55),
    ])


def ic_chevron_right(x, y, c):
    return ic_box("ic_chev_r", x, y, [
        vec("v", 0, 0, "M6.2 4.5 L9.8 8 L6.2 11.5", stroke=c, sw=1.35)
    ])


def ic_check(x, y, c):
    return ic_box("ic_check", x, y, [
        vec("ck", 0, 0, "M3.5 8.2 L6.7 11.4 L12.8 4.8", stroke=c, sw=1.75)
    ])


def ic_close(x, y, c):
    return ic_box("ic_close", x, y, [
        vec("x", 0, 0, "M4.5 4.5 L11.5 11.5 M11.5 4.5 L4.5 11.5", stroke=c, sw=1.5)
    ])


def ic_plus(x, y, c):
    return ic_box("ic_plus", x, y, [
        vec("p", 0, 0, "M8 3.2 V12.8 M3.2 8 H12.8", stroke=c, sw=1.7)
    ])


def ic_search(x, y, c):
    return ic_box("ic_search", x, y, [
        circle("lens", 2.5, 2.5, 8.6, stroke=c, sw=1.35),
        vec("hdl", 0, 0, "M10.2 10.2 L13.6 13.6", stroke=c, sw=1.45),
    ])


def ic_warn_tri(x, y, c):
    return ic_box("ic_warn", x, y, [
        vec("tri", 0, 0, "M8 2.4 L14 13.2 H2 Z", stroke=c, sw=1.4),
        vec("bar", 0, 0, "M8 6.4 V9.4", stroke=c, sw=1.5),
        circle("dot", 7.25, 10.8, 1.5, fill=c),
    ])


def ic_stats(x, y, c):
    return ic_box("ic_stats", x, y, [
        vec("bars", 0, 0, "M2.4 13.2 H13.6 M4.6 13.2 V8.4 M8 13.2 V3.2 M11.4 13.2 V5.8", stroke=c, sw=1.35)
    ])


def ic_activity(x, y, c):
    return ic_box("ic_act", x, y, [
        vec("p", 0, 0, "M2.2 8.2 H5.0 L6.8 4.0 L9.2 12.2 L11.0 8.2 H13.8", stroke=c, sw=1.35)
    ])


def ic_sliders(x, y, c):
    return ic_filter(x, y, c)


def ic_qr(x, y, c):
    return ic_box("ic_qr", x, y, [
        rect("q1", 2, 2, 4.5, 4.5, fill="none", stroke=c, sw=1.3, r=1),
        rect("q2", 9.5, 2, 4.5, 4.5, fill="none", stroke=c, sw=1.3, r=1),
        rect("q3", 2, 9.5, 4.5, 4.5, fill="none", stroke=c, sw=1.3, r=1),
        rect("d1", 9.5, 9.5, 2, 2, fill=c, r=0.4),
        rect("d2", 12, 12, 2, 2, fill=c, r=0.4),
    ])


def ic_link(x, y, c):
    return ic_box("ic_link", x, y, [
        vec("l1", 0, 0, "M6.5 9.5 L9.5 6.5", stroke=c, sw=1.35),
        vec("l2", 0, 0, "M5.5 11.5 L4.2 12.8 A2.6 2.6 0 0 1 3.2 8.2 L5.0 6.4 A2.6 2.6 0 0 1 8.8 6.4", stroke=c, sw=1.35),
        vec("l3", 0, 0, "M10.5 4.5 L11.8 3.2 A2.6 2.6 0 0 1 12.8 7.8 L11.0 9.6 A2.6 2.6 0 0 1 7.2 9.6", stroke=c, sw=1.35),
    ])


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


def ic_shield(x, y, c):
    return ic_box("ic_shield", x, y, [
        vec("sh", 0, 0, "M8 2.2 L13 4.2 V8.0 C13 11.0 10.8 13.1 8 14.0 C5.2 13.1 3 11.0 3 8.0 V4.2 Z",
            stroke=c, sw=1.3)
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


def site_badge(name, site_id, x, y, t, size=28):
    dk = (t["name"] == "dark")
    s = size / 24.0
    r = 7.5
    sid = site_id.lower()
    if sid == "chatgpt":
        bg = "#112D26" if dk else "#ECFDF5"
        fg = "#34D399" if dk else "#059669"
        kids = [
            circle("r1", 5.5 * s, 5.5 * s, 13 * s, fill="none", stroke=fg, sw=1.45),
            vec("k", 0, 0, _scale_svg_path("M12 5.8 L16.8 8.8 V15.2 L12 18.2 L7.2 15.2 V8.8 Z", s), stroke=fg, sw=1.2),
            circle("c", 9.8 * s, 9.8 * s, 4.4 * s, fill="none", stroke=fg, sw=1.2),
        ]
    elif sid == "claude":
        bg = "#351D14" if dk else "#FFF7ED"
        fg = "#FB923C" if dk else "#C2410C"
        kids = [
            vec("rays", 0, 0, _scale_svg_path("M12 4.8 V19.2 M4.8 12 H19.2 M6.9 6.9 L17.1 17.1 M17.1 6.9 L6.9 17.1", s), stroke=fg, sw=1.75),
            circle("ctr", 10.2 * s, 10.2 * s, 3.6 * s, fill=fg),
        ]
    elif sid == "github":
        bg = "#232938" if dk else "#F1F5F9"
        fg = "#E2E8F0" if dk else "#334155"
        kids = [
            circle("b1", 6.2 * s, 5.6 * s, 3.4 * s, fill="none", stroke=fg, sw=1.45),
            circle("b2", 14.4 * s, 5.6 * s, 3.4 * s, fill="none", stroke=fg, sw=1.45),
            circle("b3", 6.2 * s, 15.0 * s, 3.4 * s, fill="none", stroke=fg, sw=1.45),
            vec("stem", 0, 0, _scale_svg_path("M7.9 9.0 V15.0 M16.1 9.0 C16.1 12.2 7.9 11.8 7.9 15.0", s), stroke=fg, sw=1.45),
        ]
    elif sid == "youtube":
        bg = "#35171A" if dk else "#FEF2F2"
        fg = "#F87171" if dk else "#DC2626"
        kids = [
            rect("box", 4.2 * s, 6.4 * s, 15.6 * s, 11.2 * s, fill="none", stroke=fg, sw=1.5, r=3.2 * s),
            vec("tri", 0, 0, _scale_svg_path("M10.2 9.2 L15.2 12.0 L10.2 14.8 Z", s), fill=fg),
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
    else:
        bg = "#35171A" if dk else "#FEF2F2"
        fg = "#F87171" if dk else "#B91C1C"
        kids = [
            vec("x1", 0, 0, _scale_svg_path("M6.8 6.4 L17.2 17.6", s), stroke=fg, sw=2.0),
            vec("x2", 0, 0, _scale_svg_path("M17.2 6.4 L6.8 17.6", s), stroke=fg, sw=1.45),
            circle("dot", 10.6 * s, 10.6 * s, 2.8 * s, fill=bg, stroke=fg, sw=1.1),
        ]
    return rect(name, x, y, size, size, fill=bg, r=r, clip=True, children=kids)


def icon_tile(name, x, y, icon_fn, fg, bg, size=32, r=9):
    off = (size - 16) // 2
    return rect(name, x, y, size, size, fill=bg, r=r, children=[icon_fn(off, off, fg)])


# ---------------------------------------------------------------------------
# Unified Android v3 Shells (3-Tab Primary Shell + Subpage Shell)
# ---------------------------------------------------------------------------

def _build_status_bar(t, vpn_active=True):
    kids = [
        txt("clock", "09:41", 22, 7.5, size=11, color=t["text"], weight=600, family=FONT_UI),
        circle("camera_dot", 176, 10, 8, fill=t["text"], opacity=0.16 if t["name"] == "light" else 0.34),
        ic_status_wifi(294, 8, t["sec"]),
        ic_status_battery(316, 9, t["sec"]),
    ]
    if vpn_active:
        kids.insert(2, ic_status_vpn_key(274, 8, t["ok"]))
    return rect("Status_Bar_28px", 0, 0, PW, 28, fill=t["titlebar"], children=kids)


def _build_bottom_nav_3tab(t, active_tab):
    tabs = [
        ("首页", ic_home),
        ("节点", ic_nodes),
        ("设置", ic_settings),
    ]
    nav_kids = [hline("nav_div", 0, 0, PW, t["div"])]
    tab_w = 112
    for i, (lbl, fn) in enumerate(tabs):
        tx = 12 + i * tab_w
        is_act = (lbl == active_tab)
        tkids = []
        if is_act:
            tkids.append(rect("active_pill", (tab_w - 58) // 2, 6, 58, 26, fill=t["accent_soft"], r=13))
        tkids.append(fn((tab_w - 16) // 2, 11, t["accent"] if is_act else t["muted"]))
        tkids.append(txt("lbl", lbl, 0, 35, size=10.5,
                         color=t["accent"] if is_act else t["sec"],
                         weight=700 if is_act else 500, w=tab_w, align="center"))
        nav_kids.append(rect(f"tab_{lbl}", tx, 0, tab_w, 56, fill="none", children=tkids))
    nav_kids.append(rect("gesture_pill", 126, 61, 108, 4, fill=t["muted"], r=2, opacity=0.42))
    return rect("Bottom_Nav_3Tab_72px", 0, PH - 72, PW, 72, fill=t["sidebar"], children=nav_kids)


def build_v3_main_screen(name, ox, oy, t, active_tab, top_bar_children, body_children,
                         with_shadow=False, vpn_active=True, overlay_children=None):
    status_bar = _build_status_bar(t, vpn_active=vpn_active)
    top_bar = rect("Top_Bar_50px", 0, 28, PW, 50, fill=t["titlebar"], children=[
        hline("tb_div", 0, 49, PW, t["div"]),
        *top_bar_children,
    ])
    body = rect("Body_Canvas", 0, 78, PW, PH - 78 - 72, fill=t["canvas"], children=body_children)
    bottom_nav = _build_bottom_nav_3tab(t, active_tab)
    children = [status_bar, top_bar, body, bottom_nav]
    if overlay_children:
        children.extend(overlay_children)
    eff = shadow(t["shadow_lg"], dy=14, blur=36) if with_shadow else None
    return rect(name, ox, oy, PW, PH, fill=t["canvas"], stroke=t["bezel"], sw=1.5, r=32,
                effects=eff, children=children)


def build_v3_subpage_screen(name, ox, oy, t, title, right_pill_txt, body_children,
                            bottom_bar_children=None, bottom_h=0, with_shadow=False,
                            vpn_active=True, pill_bg=None, pill_fg=None, pill_bd=None):
    status_bar = _build_status_bar(t, vpn_active=vpn_active)
    rp, rw = status_pill("top_pill", right_pill_txt, 0, 13,
                         pill_bg or t["subtle"], pill_fg or t["sec"], pill_bd or t["card_b"],
                         size=10.5, px=9, h=24, r=12, weight=600)
    rp["x"] = PW - 16 - rw
    top_bar = rect("Subpage_Top_Bar_50px", 0, 28, PW, 50, fill=t["titlebar"], children=[
        hline("tb_div", 0, 49, PW, t["div"]),
        rect("btn_back", 10, 9, 32, 32, fill="none", r=10, children=[ic_arrow_left(8, 8, t["text"])]),
        txt("page_title", title, 46, 14, size=16, color=t["text"], weight=700),
        rp,
    ])
    dock_h = bottom_h + 16
    body_h = PH - 78 - dock_h
    body = rect("Body_Canvas", 0, 78, PW, body_h, fill=t["canvas"], children=body_children)

    dock_kids = []
    if bottom_bar_children:
        dock_kids.append(hline("dock_div", 0, 0, PW, t["div"]))
        dock_kids.extend(bottom_bar_children)
    dock_kids.append(rect("gesture_pill", 126, bottom_h + 5, 108, 4, fill=t["muted"], r=2, opacity=0.42))
    bottom_dock = rect("Bottom_Dock", 0, PH - dock_h, PW, dock_h,
                       fill=t["sidebar"] if bottom_bar_children else t["canvas"], children=dock_kids)

    eff = shadow(t["shadow_lg"], dy=14, blur=36) if with_shadow else None
    return rect(name, ox, oy, PW, PH, fill=t["canvas"], stroke=t["bezel"], sw=1.5, r=32,
                effects=eff, children=[status_bar, top_bar, body, bottom_dock])


# ---------------------------------------------------------------------------
# Artboard 01 & 02: Home Connected (Light & Dark)
# ---------------------------------------------------------------------------

def build_home_connected(name, ox, oy, t, with_shadow=False):
    dk = (t["name"] == "dark")

    # Top bar: brand badge + "cclash" + green "运行中" status pill
    run_pill, rw = status_pill("status_running", "运行中", 0, 13,
                               t["ok_bg"], t["ok"], t["ok_b"],
                               size=11, px=9, h=24, r=12, weight=600, dot_color=t["ok"])
    run_pill["x"] = PW - 16 - rw
    top_kids = [
        ic_brand_cclash(16, 11, t, box_size=28),
        txt("brand", "cclash", 52, 13.5, size=16.5, color=t["text"], weight=700),
        run_pill,
    ]

    # Hero Connection Card (x=16, y=14, w=328, h=336, r=22)
    hero_w = 328
    cx, cy = hero_w // 2, 92
    ring_outer_fill = "#22C55E" if dk else "#16A34A"
    ring_outer_op = 0.11 if dk else 0.08
    ring_mid_op = 0.20 if dk else 0.14
    btn_fill = "#16A34A" if not dk else "#22C55E"
    btn_shadow = shadow("rgba(34, 197, 94, 0.34)" if dk else "rgba(22, 163, 74, 0.30)", dy=8, blur=24)

    # Compact Exit Node Pill
    exit_w = 204
    exit_pill = rect("Exit_Node_Pill", (hero_w - exit_w) // 2, 198, exit_w, 32,
                     fill=t["subtle"], stroke=t["div"], r=16, children=[
        flag_badge("jp", "JP", 12, 9.5, t, w=18, h=13),
        txt("node_nm", "日本东京 01", 37, 8, size=12, color=t["text"], weight=600),
        txt("lat", "38 ms", 132, 8.5, size=11.5, color=t["ok"], weight=600, family=FONT_UI, w=44, align="right"),
        ic_chevron_right(180, 8, t["muted"]),
    ])

    mode_seg = segmented_capsule("Mode_Segment", 18, 244, hero_w - 36, 36,
                                 ["规则", "全局", "直连"], 0, t, size=11.5)

    hero_card = rect("Hero_Connection_Card", 16, 14, hero_w, 336,
                     fill=t["card"], stroke=t["card_b"], r=22,
                     effects=shadow(t["shadow"], dy=4, blur=16), children=[
        # Dual concentric pulse rings (motion affordance)
        circle("pulse_outer", cx - 72, cy - 72, 144, fill=ring_outer_fill,
               stroke=t["ok"], sw=1, opacity=ring_outer_op),
        circle("pulse_mid", cx - 59, cy - 59, 118, fill=ring_outer_fill,
               stroke=t["ok"], sw=1, opacity=ring_mid_op),
        # Core 92dp tactile Power button
        circle("power_core", cx - 46, cy - 46, 92, fill=btn_fill, effects=btn_shadow),
        ic_power(cx - 17, cy - 17, "#FFFFFF", size=34, sw=2.8),
        # Connected status line
        txt("conn_status", "已连接 · 01:24:18", 0, 170, size=14, color=t["text"],
            weight=700, w=hero_w, align="center"),
        exit_pill,
        mode_seg,
        hline("hero_div", 18, 294, hero_w - 36, t["div"]),
        # Single-line telemetry footer (tap to open Stats/Connections)
        txt("speed_dl", "↓ 4.8 MB/s", 18, 306, size=11.5, color=t["accent"], weight=600, family=FONT_UI),
        txt("speed_ul", "↑ 312 KB/s", 104, 306, size=11.5, color=t["sec"], weight=500, family=FONT_UI),
        txt("conn_cnt", "14 连接", hero_w - 18 - 18 - 62, 306, size=11.5, color=t["sec"],
            weight=500, w=60, align="right"),
        ic_chevron_right(hero_w - 32, 306, t["muted"]),
    ])

    # Slim Active Subscription Card (x=16, y=364, w=328, h=64, r=16)
    sub_card = rect("Active_Sub_Card", 16, 364, hero_w, 64,
                    fill=t["card"], stroke=t["card_b"], r=16, clip=True, children=[
        icon_tile("sub_ic", 14, 15, ic_layers, t["accent"], t["accent_soft"], size=32, r=9),
        txt("sub_name", "Nebula Pro", 56, 13, size=13.5, color=t["text"], weight=600),
        txt("sub_meta", "36.2 / 100 GB · 42 节点", 56, 33, size=11, color=t["sec"]),
        ic_chevron_right(hero_w - 28, 23, t["muted"]),
        # Thin 3px bottom progress bar
        rect("quota_track", 0, 61, hero_w, 3, fill=t["subtle"]),
        rect("quota_fill", 0, 61, 119, 3, fill=t["accent"]),
    ])

    # Primary Strategy Groups (y=444..592)
    def group_card(gname, y, title, node_lbl, lat_txt):
        return rect(gname, 16, y, hero_w, 58, fill=t["card"], stroke=t["card_b"], r=16, children=[
            txt("g_title", title, 16, 10, size=13.5, color=t["text"], weight=600),
            flag_badge("g_fl", "JP", 16, 34, t, w=15, h=11),
            txt("g_node", node_lbl, 37, 32, size=11.5, color=t["sec"]),
            txt("g_lat", lat_txt, hero_w - 32 - 54, 21, size=11.5, color=t["ok"],
                weight=600, w=50, align="right"),
            ic_chevron_right(hero_w - 28, 21, t["muted"]),
        ])

    body_kids = [
        hero_card,
        sub_card,
        txt("sec_groups", "策略组", 20, 444, size=12.5, color=t["sec"], weight=600),
        group_card("Group_Select", 468, "节点选择", "日本东京 01", "38 ms"),
        group_card("Group_Auto", 536, "自动最快", "日本东京 01", "38 ms"),
    ]
    return build_v3_main_screen(name, ox, oy, t, "首页", top_kids, body_kids,
                                with_shadow=with_shadow, vpn_active=True)


# ---------------------------------------------------------------------------
# Artboard 03: Home States Compare (1180x840)
# ---------------------------------------------------------------------------

def _phone_home_empty(name, ox, oy, with_shadow=True):
    t = LIGHT
    pill, rw = status_pill("st_empty", "未配置", 0, 13, t["subtle"], t["muted"], t["card_b"],
                           size=10.5, px=9, h=24, r=12, weight=600)
    pill["x"] = PW - 16 - rw
    top_kids = [
        ic_brand_cclash(16, 11, t, box_size=28),
        txt("brand", "cclash", 52, 13.5, size=16.5, color=t["text"], weight=700),
        pill,
    ]
    hero_w = 328
    empty_hero = rect("Empty_Hero", 16, 34, hero_w, 344, fill=t["card"], stroke=t["card_b"], r=22,
                      effects=shadow(t["shadow"], dy=4, blur=16), children=[
        circle("brand_halo", (hero_w - 94) // 2, 34, 94, fill=t["accent_soft"]),
        ic_brand_cclash((hero_w - 50) // 2, 56, t, box_size=50),
        txt("h_title", "开始使用 cclash", 0, 146, size=17.5, color=t["text"], weight=700, w=hero_w, align="center"),
        txt("h_desc", "导入订阅链接或本地配置文件，自动优选低延迟节点并建立加密通道",
            32, 176, size=12, color=t["sec"], w=hero_w - 64, align="center"),
        rect("btn_import", (hero_w - 172) // 2, 232, 172, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(37, 99, 235, 0.30)", dy=6, blur=16), children=[
            ic_plus(28, 14, "#FFFFFF"),
            txt("t", "导入订阅", 50, 12.5, size=13.5, color="#FFFFFF", weight=700),
        ]),
        txt("h_hint", "支持扫码 · 链接 · 本地 YAML 配置", 0, 294, size=11, color=t["muted"],
            w=hero_w, align="center"),
    ])

    tips_card = rect("Quick_Guide", 16, 396, hero_w, 112, fill=t["card"], stroke=t["card_b"], r=16, children=[
        icon_tile("t1_ic", 14, 14, ic_link, t["accent"], t["accent_soft"], size=30, r=8),
        txt("t1_h", "剪贴板一键识别", 54, 13, size=12.5, color=t["text"], weight=600),
        txt("t1_s", "复制订阅地址后打开即可快速导入", 54, 31, size=11, color=t["sec"]),
        hline("td", 14, 56, hero_w - 28, t["div"]),
        icon_tile("t2_ic", 14, 68, ic_shield, t["ok"], t["ok_bg"], size=30, r=8),
        txt("t2_h", "首次启动自动请求系统 VPN 授权", 54, 67, size=12.5, color=t["text"], weight=600),
        txt("t2_s", "所有配置仅保存在本机安全目录", 54, 85, size=11, color=t["sec"]),
    ])

    return build_v3_main_screen(name, ox, oy, t, "首页", top_kids, [empty_hero, tips_card],
                                with_shadow=with_shadow, vpn_active=False)


def _phone_home_ready_idle(name, ox, oy, with_shadow=True):
    t = LIGHT
    pill, rw = status_pill("st_idle", "待机", 0, 13, t["subtle"], t["sec"], t["card_b"],
                           size=10.5, px=9, h=24, r=12, weight=600, dot_color=t["muted"])
    pill["x"] = PW - 16 - rw
    top_kids = [
        ic_brand_cclash(16, 11, t, box_size=28),
        txt("brand", "cclash", 52, 13.5, size=16.5, color=t["text"], weight=700),
        pill,
    ]
    hero_w = 328
    cx, cy = hero_w // 2, 90
    exit_w = 196
    exit_pill = rect("Exit_Idle_Pill", (hero_w - exit_w) // 2, 194, exit_w, 32,
                     fill=t["subtle"], stroke=t["div"], r=16, children=[
        flag_badge("jp", "JP", 12, 9.5, t, w=18, h=13),
        txt("node_nm", "日本东京 01", 37, 8, size=12, color=t["text"], weight=600),
        txt("lat", "待测速", 122, 8.5, size=11, color=t["muted"], weight=500, w=44, align="right"),
        ic_chevron_right(172, 8, t["muted"]),
    ])
    hero_card = rect("Hero_Ready_Card", 16, 14, hero_w, 330, fill=t["card"], stroke=t["card_b"], r=22,
                     effects=shadow(t["shadow"], dy=4, blur=16), children=[
        circle("idle_halo", cx - 61, cy - 61, 122, fill=t["accent_soft"], stroke=t["accent_b"], sw=1),
        circle("power_idle", cx - 46, cy - 46, 92, fill=t["accent"],
               effects=shadow("rgba(37, 99, 235, 0.30)", dy=8, blur=22)),
        ic_power(cx - 17, cy - 17, "#FFFFFF", size=34, sw=2.8),
        txt("idle_lbl", "点击启动", 0, 166, size=14.5, color=t["text"], weight=700, w=hero_w, align="center"),
        exit_pill,
        segmented_capsule("Mode_Seg", 18, 240, hero_w - 36, 36, ["规则", "全局", "直连"], 0, t, size=11.5),
        hline("d", 18, 290, hero_w - 36, t["div"]),
        txt("sp_l", "↓ 0 B/s   ↑ 0 B/s", 18, 302, size=11.5, color=t["muted"], family=FONT_UI),
        txt("sp_r", "0 连接", hero_w - 36 - 52, 302, size=11.5, color=t["muted"], w=50, align="right"),
        ic_chevron_right(hero_w - 32, 302, t["muted"]),
    ])

    ready_tag, rtw = status_pill("ready_tag", "已就绪", 0, 21, t["ok_bg"], t["ok"], t["ok_b"],
                                 size=10, px=7, h=20, r=10, weight=600)
    ready_tag["x"] = hero_w - 32 - rtw
    sub_card = rect("Sub_Ready_Card", 16, 358, hero_w, 64, fill=t["card"], stroke=t["card_b"], r=16, clip=True, children=[
        icon_tile("sub_ic", 14, 15, ic_layers, t["accent"], t["accent_soft"], size=32, r=9),
        txt("sub_name", "Nebula Pro", 56, 13, size=13.5, color=t["text"], weight=600),
        txt("sub_meta", "36.2 / 100 GB · 42 节点", 56, 33, size=11, color=t["sec"]),
        ready_tag,
        ic_chevron_right(hero_w - 28, 23, t["muted"]),
        rect("qt", 0, 61, hero_w, 3, fill=t["subtle"]),
        rect("qf", 0, 61, 119, 3, fill=t["accent"]),
    ])

    g1 = rect("G1", 16, 464, hero_w, 56, fill=t["card"], stroke=t["card_b"], r=16, children=[
        txt("t", "节点选择", 16, 10, size=13.5, color=t["text"], weight=600),
        flag_badge("fl", "JP", 16, 33, t, w=15, h=11),
        txt("n", "日本东京 01", 37, 31, size=11.5, color=t["sec"]),
        ic_chevron_right(hero_w - 28, 20, t["muted"]),
    ])
    g2 = rect("G2", 16, 530, hero_w, 56, fill=t["card"], stroke=t["card_b"], r=16, children=[
        txt("t", "自动最快", 16, 10, size=13.5, color=t["text"], weight=600),
        txt("n", "启动后自动优选低延迟节点", 16, 31, size=11.5, color=t["muted"]),
        ic_chevron_right(hero_w - 28, 20, t["muted"]),
    ])
    body_kids = [
        hero_card,
        sub_card,
        txt("sec", "策略组", 20, 440, size=12.5, color=t["sec"], weight=600),
        g1,
        g2,
    ]
    return build_v3_main_screen(name, ox, oy, t, "首页", top_kids, body_kids,
                                with_shadow=with_shadow, vpn_active=False)


def _phone_home_connecting_error(name, ox, oy, with_shadow=True):
    t = LIGHT
    pill, rw = status_pill("st_conn", "启动中", 0, 13, t["warn_bg"], t["warn"], t["warn_b"],
                           size=10.5, px=9, h=24, r=12, weight=600, dot_color=t["warn"])
    pill["x"] = PW - 16 - rw
    top_kids = [
        ic_brand_cclash(16, 11, t, box_size=28),
        txt("brand", "cclash", 52, 13.5, size=16.5, color=t["text"], weight=700),
        pill,
    ]
    hero_w = 328
    cx, cy = hero_w // 2, 88
    hero_card = rect("Hero_Connecting", 16, 14, hero_w, 316, fill=t["card"], stroke=t["accent_b"], r=22,
                     effects=shadow(t["shadow"], dy=4, blur=16), children=[
        # Active dual concentric ripple waves
        circle("wave_3", cx - 76, cy - 76, 152, fill=t["accent"], stroke=t["accent"], sw=1.2, opacity=0.08),
        circle("wave_2", cx - 60, cy - 60, 120, fill=t["accent"], stroke=t["accent"], sw=1.4, opacity=0.16),
        circle("power_btn", cx - 46, cy - 46, 92, fill=t["accent"],
               effects=shadow("rgba(37, 99, 235, 0.34)", dy=8, blur=24)),
        # Rotating progress arc hint around core button
        vec("arc_spin", cx - 50, cy - 50, "M 50 0 A 50 50 0 0 1 100 50", stroke=t["accent"], sw=2.6),
        ic_power(cx - 17, cy - 17, "#FFFFFF", size=34, sw=2.8),
        txt("conn_txt", "正在启动隧道...", 0, 168, size=14, color=t["accent"], weight=700, w=hero_w, align="center"),
        rect("exit_p", (hero_w - 186) // 2, 196, 186, 30, fill=t["accent_soft"], stroke=t["accent_b"], r=15, children=[
            flag_badge("jp", "JP", 12, 8.5, t, w=18, h=13),
            txt("n", "日本东京 01", 37, 7, size=11.5, color=t["text"], weight=600),
            txt("s", "握手", 126, 7.5, size=11, color=t["accent"], weight=600, w=44, align="right"),
        ]),
        segmented_capsule("Mode_Seg", 18, 238, hero_w - 36, 34, ["规则", "全局", "直连"], 0, t, size=11.5),
        hline("d", 18, 282, hero_w - 36, t["div"]),
        txt("f", "正在初始化 TUN 网卡与本地 DNS 映射", 18, 293, size=11, color=t["sec"], w=hero_w - 36, align="center"),
    ])

    # Concise inline danger error banner preview (errors are never silently swallowed)
    err_banner = rect("Error_Toast_Banner", 16, 342, hero_w, 82,
                      fill=t["danger_bg"], stroke=t["danger_b"], sw=1.2, r=16, children=[
        rect("err_ic_bg", 14, 14, 30, 30, fill="#FEE2E2", r=9, children=[ic_warn_tri(7, 7, t["danger"])]),
        txt("err_h", "订阅解析提示 / 权限未授予", 52, 13, size=12.5, color=t["danger"], weight=700),
        txt("err_d", "VPN 授权取消或订阅字段异常，错误详情直出不静默吞没",
            52, 33, size=10.8, color=t["text"], w=206),
        rect("btn_retry", hero_w - 14 - 48, 27, 48, 28, fill=t["danger"], r=14, children=[
            txt("t", "重试", 0, 6.5, size=11, color="#FFFFFF", weight=600, w=48, align="center")
        ]),
    ])

    sub_card = rect("Sub_Card", 16, 436, hero_w, 64, fill=t["card"], stroke=t["card_b"], r=16, clip=True, children=[
        icon_tile("sub_ic", 14, 15, ic_layers, t["accent"], t["accent_soft"], size=32, r=9),
        txt("sub_name", "Nebula Pro", 56, 13, size=13.5, color=t["text"], weight=600),
        txt("sub_meta", "36.2 / 100 GB · 42 节点", 56, 33, size=11, color=t["sec"]),
        ic_chevron_right(hero_w - 28, 23, t["muted"]),
        rect("qt", 0, 61, hero_w, 3, fill=t["subtle"]),
        rect("qf", 0, 61, 119, 3, fill=t["accent"]),
    ])

    g1 = rect("G1", 16, 512, hero_w, 56, fill=t["card"], stroke=t["card_b"], r=16, children=[
        txt("t", "节点选择", 16, 10, size=13.5, color=t["text"], weight=600),
        flag_badge("fl", "JP", 16, 33, t, w=15, h=11),
        txt("n", "日本东京 01", 37, 31, size=11.5, color=t["sec"]),
        ic_chevron_right(hero_w - 28, 20, t["muted"]),
    ])

    return build_v3_main_screen(name, ox, oy, t, "首页", top_kids,
                                [hero_card, err_banner, sub_card, g1],
                                with_shadow=with_shadow, vpn_active=False)


def build_03_home_states_compare(name, ox, oy):
    W, H = 1180, 840
    xs = (26, 410, 794)
    labels = [
        ("01 · 未添加订阅", "空态引导", LIGHT["subtle"], LIGHT["sec"]),
        ("02 · 订阅已就绪 · 待机", "可立即启动", LIGHT["accent_soft"], LIGHT["accent"]),
        ("03 · 启动中脉冲与报错直出", "动效 + 异常直出", LIGHT["danger_bg"], LIGHT["danger"]),
    ]
    kids = [
        txt("studio_title", "首页状态机：空态 · 就绪 · 启动中与报错", 26, 14, size=17.5, color=LIGHT["text"], weight=700),
    ]
    for i, (lbl, tag, tbg, tfg) in enumerate(labels):
        lx = xs[i]
        kids.append(txt(f"col_lbl_{i}", lbl, lx + 4, 44, size=12.5, color=LIGHT["text"], weight=700))
        p, pw = status_pill(f"col_tag_{i}", tag, 0, 42, tbg, tfg, size=10, px=8, h=20, r=10, weight=600)
        p["x"] = lx + PW - pw - 4
        kids.append(p)

    kids.extend([
        _phone_home_empty("State_Empty", xs[0], 68, with_shadow=True),
        _phone_home_ready_idle("State_Ready", xs[1], 68, with_shadow=True),
        _phone_home_connecting_error("State_Connecting_Error", xs[2], 68, with_shadow=True),
    ])
    return rect(name, ox, oy, W, H, fill="#EEF2F7", children=kids)


# ---------------------------------------------------------------------------
# Artboard 04 & 05: Nodes Clean Light + Nodes Filter Sheet
# ---------------------------------------------------------------------------

def _nodes_content_parts(t):
    cnt_pill, _ = status_pill("cnt_pill", "42", 58, 15, t["subtle"], t["sec"], t["card_b"],
                              size=10.5, px=8, h=20, r=10, weight=600)
    filter_btn = rect("btn_filter", PW - 16 - 34, 8, 34, 34, fill=t["card"], stroke=t["card_b"], r=17,
                      clip=False, children=[
        ic_filter(9, 9, t["text"]),
        circle("active_dot", 24, 2, 7.5, fill=t["accent"], stroke=t["titlebar"], sw=1.5),
    ])
    top_kids = [
        txt("title", "节点", 18, 13.5, size=17, color=t["text"], weight=700),
        cnt_pill,
        filter_btn,
    ]

    # Single clean horizontal Group chip row
    groups = [("节点选择", True), ("自动最快", False), ("流媒体", False), ("AI 服务", False)]
    gx = 16
    group_chips = []
    for i, (glbl, act) in enumerate(groups):
        tw = visual_width(glbl, 11.5)
        bw = tw + 24
        group_chips.append(rect(f"grp_{i}", gx, 10, bw, 30,
                                fill=t["accent"] if act else t["card"],
                                stroke=None if act else t["card_b"], r=15, children=[
            txt("t", glbl, 0, 7, size=11.5, color="#FFFFFF" if act else t["sec"],
                weight=600 if act else 500, w=bw, align="center")
        ]))
        gx += bw + 8

    # 7 clean airy Node Cards (h=62, gap=9 -> y=50..538, zero overlap with FAB at y=552)
    nodes = [
        ("HK", "香港 01", "VLESS", "24 ms", t["ok"], False),
        ("JP", "日本东京 01", "Trojan", "38 ms", t["ok"], True),
        ("JP", "日本大阪 02", "Hysteria2", "46 ms", t["ok"], False),
        ("SG", "新加坡 01", "VLESS", "52 ms", t["ok"], False),
        ("TW", "台湾台北 01", "SS", "61 ms", t["ok"], False),
        ("US", "美国洛杉矶 01", "Trojan", "142 ms", t["warn"], False),
        ("GB", "英国伦敦 01", "VLESS", "188 ms", t["warn"], False),
    ]
    cw = 328
    cards = []
    cy = 50
    for idx, (code, label, proto, lat, lcol, selected) in enumerate(nodes):
        proto_p, _ = status_pill(f"pr_{idx}", proto, 44, 34,
                                 t["card"] if selected else t["subtle"],
                                 t["accent"] if selected else t["sec"],
                                 t["accent_b"] if selected else None,
                                 size=9.5, px=6, h=18, r=5, family=FONT_MONO, weight=600)
        rkids = [
            flag_badge(f"fl_{idx}", code, 14, 15, t, w=20, h=14),
            txt("nm", label, 44, 11, size=13.5, color=t["accent"] if selected else t["text"],
                weight=700 if selected else 600),
            proto_p,
        ]
        if selected:
            rkids.append(txt("lat", lat, cw - 14 - 24 - 58, 22, size=12, color=lcol,
                             weight=700, w=54, align="right"))
            rkids.append(rect("sel_chk", cw - 14 - 22, 20, 22, 22, fill=t["accent"], r=11, children=[
                ic_check(3, 3, "#FFFFFF")
            ]))
        else:
            rkids.append(txt("lat", lat, cw - 14 - 58, 22, size=12, color=lcol,
                             weight=600, w=58, align="right"))

        cards.append(rect(f"Node_{idx+1}", 16, cy, cw, 62,
                          fill=t["accent_soft"] if selected else t["card"],
                          stroke=t["accent"] if selected else t["card_b"],
                          sw=1.4 if selected else 1.0, r=14, children=rkids))
        cy += 70  # 62 height + 8 gap -> 50 + 7*70 - 8 = 532

    # Single compact floating "测速" pill FAB (bottom-right above 3-tab nav)
    fab = rect("Speedtest_FAB", PW - 16 - 94, 550, 94, 42, fill=t["accent"], r=21,
               effects=shadow("rgba(37, 99, 235, 0.34)", dy=6, blur=18), children=[
        ic_bolt(17, 13, "#FFFFFF", size=16),
        txt("t", "测速", 39, 12, size=13, color="#FFFFFF", weight=700),
    ])

    return top_kids, [*group_chips, *cards, fab]


def build_04_nodes_clean_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    top_kids, body_kids = _nodes_content_parts(t)
    return build_v3_main_screen(name, ox, oy, t, "节点", top_kids, body_kids,
                                with_shadow=with_shadow, vpn_active=True)


def build_05_nodes_filter_sheet(name, ox, oy, with_shadow=False):
    t = LIGHT
    top_kids, body_kids = _nodes_content_parts(t)

    # Scrim overlay + rounded-top Bottom Sheet
    scrim = rect("Sheet_Scrim", 0, 0, PW, PH, fill="#0F172A", opacity=0.44)

    # Region chips (2 clean rows)
    r1_specs = [(None, "全部", False), ("HK", "香港", False), ("JP", "日本", True), ("SG", "新加坡", False)]
    r2_specs = [("TW", "台湾", False), ("US", "美国", False)]
    reg_kids = []
    rx = 20
    for i, (code, lbl, act) in enumerate(r1_specs):
        p, bw = flag_filter_pill(f"reg1_{i}", code, lbl, rx, 140, act, t, h=30)
        reg_kids.append(p)
        rx += bw + 8
    rx = 20
    for i, (code, lbl, act) in enumerate(r2_specs):
        p, bw = flag_filter_pill(f"reg2_{i}", code, lbl, rx, 178, act, t, h=30)
        reg_kids.append(p)
        rx += bw + 8

    sheet_h = 492
    sheet = rect("Filter_Bottom_Sheet", 0, PH - sheet_h, PW, sheet_h, fill=t["card"],
                 stroke=t["card_b"], r=24,
                 effects=shadow("rgba(15, 23, 42, 0.24)", dy=-8, blur=28), children=[
        rect("grabber", (PW - 40) // 2, 10, 40, 4, fill=t["muted"], r=2, opacity=0.45),
        txt("sh_title", "筛选与排序", 20, 26, size=16, color=t["text"], weight=700),
        rect("btn_close", PW - 20 - 28, 22, 28, 28, fill=t["subtle"], r=14, children=[
            ic_close(6, 6, t["sec"])
        ]),
        # Search box
        rect("search_box", 20, 62, 320, 40, fill=t["canvas"], stroke=t["card_b"], r=12, children=[
            ic_search(12, 12, t["muted"]),
            txt("ph", "搜索节点或地区...", 36, 11.5, size=12, color=t["muted"]),
        ]),
        txt("lbl_reg", "地区筛选", 20, 116, size=12, color=t["sec"], weight=600),
        *reg_kids,
        txt("lbl_sort", "排序方式", 20, 222, size=12, color=t["sec"], weight=600),
        segmented_capsule("sort_seg", 20, 244, 320, 36, ["延迟", "名称", "默认"], 0, t, size=11.5, pill_radius=10),
        # Grouped toggles/rows
        rect("Sheet_Options", 20, 296, 320, 96, fill=t["canvas"], stroke=t["div"], r=14, children=[
            txt("opt1", "隐藏超时节点", 14, 15, size=13, color=t["text"], weight=500),
            toggle_switch("sw_timeout", 320 - 14 - 36, 14, True, t),
            hline("od", 14, 48, 292, t["div"]),
            txt("opt2", "固定出口地区", 14, 63, size=13, color=t["text"], weight=500),
            flag_badge("lk_jp", "JP", 232, 65.5, t, w=16, h=11.5),
            txt("lk_val", "日本", 254, 63.5, size=12.5, color=t["accent"], weight=600),
            ic_chevron_right(290, 64, t["muted"]),
        ]),
        # Bottom action buttons
        rect("btn_reset", 20, 412, 112, 44, fill=t["subtle"], stroke=t["card_b"], r=22, children=[
            txt("t", "重置", 0, 13, size=13, color=t["text"], weight=600, w=112, align="center")
        ]),
        rect("btn_apply", 144, 412, 196, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(37, 99, 235, 0.28)", dy=6, blur=16), children=[
            txt("t", "应用", 0, 13, size=13.5, color="#FFFFFF", weight=700, w=196, align="center")
        ]),
        rect("gesture_pill", 126, sheet_h - 12, 108, 4, fill=t["muted"], r=2, opacity=0.42),
    ])

    return build_v3_main_screen(name, ox, oy, t, "节点", top_kids, body_kids,
                                with_shadow=with_shadow, vpn_active=True,
                                overlay_children=[scrim, sheet])


# ---------------------------------------------------------------------------
# Artboard 06: Settings Grouped Light (360x760)
# ---------------------------------------------------------------------------

def build_06_settings_grouped_light(name, ox, oy, with_shadow=False):
    t = LIGHT
    ver_pill, vw = status_pill("cproxy_ver", "cproxy 1.0.0", 0, 13,
                               t["subtle"], t["sec"], t["card_b"],
                               size=10.5, px=9, h=24, r=12, weight=600)
    ver_pill["x"] = PW - 16 - vw
    top_kids = [
        txt("title", "设置", 18, 13.5, size=17, color=t["text"], weight=700),
        ver_pill,
    ]

    cw = 328

    def row_std(rname, y, icon_fn, ic_fg, ic_bg, title, right_val, show_div=True, h=52, right_dot=None):
        rkids = []
        if show_div:
            rkids.append(hline("d", 56, 0, cw - 70, t["div"]))
        rkids.append(icon_tile("ic", 14, (h - 30) // 2, icon_fn, ic_fg, ic_bg, size=30, r=8))
        rkids.append(txt("t", title, 54, (h - 17) // 2, size=13, color=t["text"], weight=500))
        val_x = cw - 30 - 150
        if right_dot:
            rkids.append(circle("col_dot", cw - 30 - 10, (h - 10) // 2, 10, fill=right_dot))
            val_x -= 16
        rkids.append(txt("v", right_val, val_x, (h - 15) // 2, size=11.5, color=t["sec"],
                         w=146, align="right"))
        rkids.append(ic_chevron_right(cw - 26, (h - 16) // 2, t["muted"]))
        return rect(rname, 0, y, cw, h, fill="none", children=rkids)

    def row_two_line(rname, y, icon_fn, ic_fg, ic_bg, title, subtitle, show_div=True, h=56):
        rkids = []
        if show_div:
            rkids.append(hline("d", 56, 0, cw - 70, t["div"]))
        rkids.append(icon_tile("ic", 14, (h - 30) // 2, icon_fn, ic_fg, ic_bg, size=30, r=8))
        rkids.append(txt("t", title, 54, 10, size=13, color=t["text"], weight=500))
        rkids.append(txt("s", subtitle, 54, 30, size=11, color=t["sec"]))
        rkids.append(ic_chevron_right(cw - 26, (h - 16) // 2, t["muted"]))
        return rect(rname, 0, y, cw, h, fill="none", children=rkids)

    # Group 1: 核心管理 (y=12..190)
    g1_card = rect("Group_Core", 16, 34, cw, 156, fill=t["card"], stroke=t["card_b"], r=16, children=[
        row_std("r_sub", 0, ic_layers, t["accent"], t["accent_soft"], "订阅管理", "Nebula Pro · 42 节点", show_div=False),
        row_std("r_app", 52, ic_apps, t["accent"], t["accent_soft"], "分应用代理", "全部应用", show_div=True),
        row_std("r_rul", 104, ic_rules, t["ok"], t["ok_bg"], "分流规则", "28 组内置 · 已启用", show_div=True),
    ])

    # Group 2: 外观与语言 (y=204..336)
    app_seg = segmented_capsule("appearance_seg", cw - 14 - 168, 12, 168, 30,
                                ["浅色", "深色", "自动"], 0, t, size=10.5, pill_radius=8)
    row_appear = rect("r_appear", 0, 0, cw, 54, fill="none", children=[
        icon_tile("ic", 14, 12, ic_palette, t["accent"], t["accent_soft"], size=30, r=8),
        txt("t", "外观", 54, 18.5, size=13, color=t["text"], weight=500),
        app_seg,
    ])
    g2_card = rect("Group_Appearance", 16, 226, cw, 106, fill=t["card"], stroke=t["card_b"], r=16, children=[
        row_appear,
        row_std("r_lang", 54, ic_nodes, t["accent"], t["accent_soft"], "语言与强调色",
                "简体中文 · 钴蓝", show_div=True, h=52, right_dot=t["accent"]),
    ])

    # Group 3: 工具与高级 (y=348..538)
    g3_card = rect("Group_Tools", 16, 370, cw, 168, fill=t["card"], stroke=t["card_b"], r=16, children=[
        row_two_line("r_stat", 0, ic_stats, t["accent"], t["accent_soft"],
                     "流量统计与连接", "累计 1.84 GB · 14 连接", show_div=False),
        row_two_line("r_diag", 56, ic_activity, t["ok"], t["ok_bg"],
                     "诊断与日志", "连通性检测与内核日志", show_div=True),
        row_two_line("r_adv", 112, ic_sliders, t["sec"], t["subtle"],
                     "高级设置", "DNS · 同步 · 固定地区 · 内核", show_div=True),
    ])

    body_kids = [
        txt("sec1", "核心管理", 20, 12, size=12, color=t["sec"], weight=600),
        g1_card,
        txt("sec2", "外观与语言", 20, 204, size=12, color=t["sec"], weight=600),
        g2_card,
        txt("sec3", "工具与高级", 20, 348, size=12, color=t["sec"], weight=600),
        g3_card,
        txt("ver_footer", "cclash v0.2.1 · cproxy 1.0.0", 0, 558, size=11, color=t["muted"],
            w=PW, align="center"),
    ]
    return build_v3_main_screen(name, ox, oy, t, "设置", top_kids, body_kids,
                                with_shadow=with_shadow, vpn_active=True)


# ---------------------------------------------------------------------------
# Artboard 07: Subpages Trio (1180x840)
# ---------------------------------------------------------------------------

def _subpage_profiles(name, ox, oy):
    t = LIGHT
    cw = 328
    kids = []

    # Card 1: Active subscription
    p1, _ = status_pill("p1", "使用中", 104, 13, t["ok_bg"], t["ok"], t["ok_b"],
                        size=10, px=7, h=19, r=9, weight=600)
    kids.append(rect("Sub_1", 16, 14, cw, 118, fill=t["card"], stroke=t["accent"], sw=1.4, r=16, children=[
        txt("nm", "Nebula Pro", 16, 13, size=14, color=t["text"], weight=700),
        p1,
        txt("health", "健康", cw - 16 - 44, 15, size=11, color=t["ok"], weight=600, w=44, align="right"),
        txt("quota", "36.2 / 100 GB", 16, 44, size=12.5, color=t["text"], weight=600),
        txt("meta", "42 节点 · 剩余 18 天", 156, 45, size=11, color=t["sec"], w=156, align="right"),
        rect("trk", 16, 70, cw - 32, 6, fill=t["subtle"], r=3, children=[
            rect("fil", 0, 0, 108, 6, fill=t["accent"], r=3)
        ]),
        txt("upd", "更新于 10 分钟前 · 自动刷新已开启", 16, 88, size=11, color=t["muted"]),
    ]))

    # Card 2: Backup subscription
    p2, _ = status_pill("p2", "备用", 118, 13, t["subtle"], t["sec"], t["card_b"],
                        size=10, px=7, h=19, r=9, weight=600)
    kids.append(rect("Sub_2", 16, 144, cw, 118, fill=t["card"], stroke=t["card_b"], r=16, children=[
        txt("nm", "Backup Relay", 16, 13, size=14, color=t["text"], weight=700),
        p2,
        txt("health", "就绪", cw - 16 - 44, 15, size=11, color=t["sec"], weight=500, w=44, align="right"),
        txt("quota", "12.8 / 200 GB", 16, 44, size=12.5, color=t["text"], weight=600),
        txt("meta", "28 节点 · 剩余 45 天", 156, 45, size=11, color=t["sec"], w=156, align="right"),
        rect("trk", 16, 70, cw - 32, 6, fill=t["subtle"], r=3, children=[
            rect("fil", 0, 0, 24, 6, fill=t["ok_solid"], r=3)
        ]),
        txt("upd", "更新于 2 小时前 · 点击设为当前订阅", 16, 88, size=11, color=t["muted"]),
    ]))

    # Card 3: Expired subscription
    p3, _ = status_pill("p3", "已到期", 86, 13, t["danger_bg"], t["danger"], t["danger_b"],
                        size=10, px=7, h=19, r=9, weight=600)
    kids.append(rect("Sub_3", 16, 274, cw, 108, fill=t["card"], stroke=t["danger_b"], r=16, children=[
        txt("nm", "旧版订阅", 16, 13, size=14, color=t["text"], weight=700),
        p3,
        txt("desc", "订阅已于 3 天前到期 · 节点暂不可用", 16, 42, size=11.5, color=t["danger"]),
        rect("act1", 16, 68, 82, 26, fill=t["accent_soft"], stroke=t["accent_b"], r=13, children=[
            txt("t", "更换地址", 0, 5.5, size=11, color=t["accent"], weight=600, w=82, align="center")
        ]),
        rect("act2", 106, 68, 56, 26, fill=t["danger_bg"], stroke=t["danger_b"], r=13, children=[
            txt("t", "删除", 0, 5.5, size=11, color=t["danger"], weight=600, w=56, align="center")
        ]),
    ]))

    # Schedule card
    kids.append(rect("Sub_Sched", 16, 396, cw, 54, fill=t["card"], stroke=t["card_b"], r=16, children=[
        txt("l", "定时后台刷新订阅", 16, 11, size=13, color=t["text"], weight=500),
        txt("s", "每 12 小时在 Wi-Fi 下自动同步", 16, 30, size=11, color=t["sec"]),
        toggle_switch("sw", cw - 16 - 36, 17, True, t),
    ]))

    # Bottom [扫码 | 链接 | 文件 | 刷新] bar
    bw = 76
    bar_items = [
        ("扫码", ic_qr, False),
        ("链接", ic_link, False),
        ("文件", ic_file, False),
        ("刷新", ic_refresh, True),
    ]
    bar = []
    for i, (lbl, fn, prim) in enumerate(bar_items):
        bx = 16 + i * (bw + 8)
        bar.append(rect(f"bar_{i}", bx, 10, bw, 40,
                        fill=t["accent"] if prim else t["card"],
                        stroke=None if prim else t["card_b"], r=12, children=[
            fn(11, 12, "#FFFFFF" if prim else t["text"]),
            txt("t", lbl, 31, 11.5, size=12, color="#FFFFFF" if prim else t["text"], weight=600),
        ]))

    return build_v3_subpage_screen(name, ox, oy, t, "订阅管理", "3 个配置", kids,
                                   bottom_bar_children=bar, bottom_h=60, with_shadow=True)


def _subpage_rules(name, ox, oy):
    t = LIGHT
    cw = 328
    kids = [
        segmented_capsule("Rule_Mode_Seg", 16, 12, cw, 36, ["常用场景", "自定义", "订阅"], 0, t, size=11.5, pill_radius=10),
    ]

    # Single-row scrollable category pills (NO 3-row wrapped chip wall!)
    cats = [("全部", True), ("AI", False), ("学术", False), ("流媒体", False), ("游戏", False)]
    cx = 16
    for i, (clbl, act) in enumerate(cats):
        bw = visual_width(clbl, 11) + 22
        kids.append(rect(f"cat_{i}", cx, 58, bw, 28,
                         fill=t["accent_soft"] if act else t["card"],
                         stroke=t["accent"] if act else t["card_b"], r=14, children=[
            txt("t", clbl, 0, 6.5, size=11, color=t["accent"] if act else t["sec"],
                weight=600 if act else 500, w=bw, align="center")
        ]))
        cx += bw + 8

    packs = [
        ("chatgpt", "ChatGPT / OpenAI", "AI 对话与开发接口", "proxy"),
        ("claude", "Claude / Anthropic", "AI 推理与编程服务", "proxy"),
        ("github", "GitHub & 开发源", "代码托管与软件包源", "proxy"),
        ("arxiv", "arXiv & 学术文献", "国际期刊与论文检索", "proxy"),
        ("youtube", "YouTube & 流媒体", "海外高清视频与音频", "proxy"),
        ("bilibili", "Bilibili & 国内站", "国内视频与常规直连", "direct"),
    ]
    py = 98
    for idx, (sid, title, desc, st) in enumerate(packs):
        kids.append(rect(f"Pack_{idx}", 16, py, cw, 64, fill=t["card"], stroke=t["card_b"], r=14, children=[
            site_badge(f"sb_{idx}", sid, 12, 18, t, size=28),
            txt("t", title, 48, 13, size=12.5, color=t["text"], weight=600),
            txt("d", desc, 48, 33, size=10.8, color=t["sec"]),
            three_state_pill(f"st_{idx}", cw - 12 - 96, 20, st, t),
        ]))
        py += 72

    return build_v3_subpage_screen(name, ox, oy, t, "分流规则", "28 组内置", kids,
                                   bottom_bar_children=None, bottom_h=0, with_shadow=True)


def _subpage_advanced(name, ox, oy):
    t = LIGHT
    cw = 328

    def adv_nav_row(rname, y, title, sub, val="", show_div=True, h=56):
        rkids = []
        if show_div:
            rkids.append(hline("d", 16, 0, cw - 32, t["div"]))
        rkids.append(txt("t", title, 16, 10, size=13, color=t["text"], weight=500))
        rkids.append(txt("s", sub, 16, 30, size=11, color=t["sec"]))
        if val:
            rkids.append(txt("v", val, cw - 30 - 94, 19, size=11.5, color=t["accent"],
                             weight=600, w=90, align="right"))
        rkids.append(ic_chevron_right(cw - 26, 20, t["muted"]))
        return rect(rname, 0, y, cw, h, fill="none", children=rkids)

    def adv_sw_row(rname, y, title, sub, on, show_div=True, h=56):
        rkids = []
        if show_div:
            rkids.append(hline("d", 16, 0, cw - 32, t["div"]))
        rkids.append(txt("t", title, 16, 10, size=13, color=t["text"], weight=500))
        rkids.append(txt("s", sub, 16, 30, size=11, color=t["sec"]))
        rkids.append(toggle_switch(f"sw_{rname}", cw - 16 - 36, 18, on, t))
        return rect(rname, 0, y, cw, h, fill="none", children=rkids)

    kids = [
        txt("s1", "解析与同步", 20, 12, size=12, color=t["sec"], weight=600),
        rect("Adv_G1", 16, 34, cw, 168, fill=t["card"], stroke=t["card_b"], r=16, children=[
            adv_nav_row("dns", 0, "智能 DNS", "Fake-IP · DoH 加密解析", "已启用", show_div=False),
            adv_nav_row("sync", 56, "WebDAV 同步", "跨设备配置备份与还原", "未配置", show_div=True),
            adv_nav_row("reg", 112, "固定出口地区", "锁定地区并支持异常自动切换", "日本", show_div=True),
        ]),
        txt("s2", "连接保护", 20, 218, size=12, color=t["sec"], weight=600),
        rect("Adv_G2", 16, 240, cw, 112, fill=t["card"], stroke=t["card_b"], r=16, children=[
            adv_sw_row("fail", 0, "防断网保护", "隧道异常时自动维持基础连通", True, show_div=False),
            adv_sw_row("snif", 56, "域名嗅探", "识别 TLS 与 HTTP 目标域名", True, show_div=True),
        ]),
        txt("s3", "内核与系统", 20, 368, size=12, color=t["sec"], weight=600),
        rect("Adv_G3", 16, 390, cw, 112, fill=t["card"], stroke=t["card_b"], r=16, children=[
            adv_nav_row("port", 0, "端口与网络参数", "混合端口 7897 · IPv6 关 · Mixed", "", show_div=False),
            adv_nav_row("keep", 56, "后台保活与更新", "电池优化白名单 · 自动检查版本", "", show_div=True),
        ]),
        txt("note", "仅保留核心工程配置项，无装饰性预览卡片", 0, 524, size=11, color=t["muted"], w=PW, align="center"),
    ]
    return build_v3_subpage_screen(name, ox, oy, t, "高级设置", "cproxy 1.0.0", kids,
                                   bottom_bar_children=None, bottom_h=0, with_shadow=True)


def build_07_subpages_trio(name, ox, oy):
    W, H = 1180, 840
    xs = (26, 410, 794)
    labels = [
        ("01 · 订阅管理", "配额进度 + 底部导入栏"),
        ("02 · 分流规则", "3 分段 + 单行分类 + 三态开关"),
        ("03 · 高级设置", "分组精简列表 · 零冗余预览卡"),
    ]
    kids = [
        txt("studio_title", "二级功能页：按需展开，不挤占首屏", 26, 14, size=17.5, color=LIGHT["text"], weight=700),
    ]
    for i, (lbl, sub) in enumerate(labels):
        lx = xs[i]
        kids.append(txt(f"lbl_{i}", lbl, lx + 4, 44, size=12.5, color=LIGHT["text"], weight=700))
        kids.append(txt(f"sub_{i}", sub, lx + 126, 45, size=11, color=LIGHT["sec"], w=230, align="right"))
    kids.extend([
        _subpage_profiles("Sub_Profiles", xs[0], 68),
        _subpage_rules("Sub_Rules", xs[1], 68),
        _subpage_advanced("Sub_Advanced", xs[2], 68),
    ])
    return rect(name, ox, oy, W, H, fill="#EEF2F7", children=kids)


# ---------------------------------------------------------------------------
# Artboard 08: Before vs After Density Comparison (1280x860)
# ---------------------------------------------------------------------------

def build_08_before_after_density(name, ox, oy):
    W, H = 1280, 860
    t = LIGHT

    # Header KPI badges
    p_kpi1, k1w = status_pill("k1", "-45% 首屏元素", 0, 20, t["ok_bg"], t["ok"], t["ok_b"],
                              size=12, px=12, h=28, r=14, weight=700)
    p_kpi2, k2w = status_pill("k2", "+60% 节点列表视口", 0, 20, t["accent_soft"], t["accent"], t["accent_b"],
                              size=12, px=12, h=28, r=14, weight=700)
    p_kpi3, k3w = status_pill("k3", "3 Tab 统一底栏", 0, 20, t["card"], t["text"], t["card_b"],
                              size=12, px=12, h=28, r=14, weight=600)
    p_kpi3["x"] = W - 36 - k3w
    p_kpi2["x"] = p_kpi3["x"] - 10 - k2w
    p_kpi1["x"] = p_kpi2["x"] - 10 - k1w

    # ---- Left Panel: Before v0.2.0 ----
    def mini_before_home(x, y):
        mw, mh = 250, 418
        return rect("Mini_Old_Home", x, y, mw, mh, fill=t["canvas"], stroke=t["bezel"], sw=1.4, r=20, children=[
            # Top bar
            rect("tb", 0, 0, mw, 36, fill=t["titlebar"], children=[
                ic_brand_cclash(10, 8, t, box_size=20),
                txt("b", "cclash", 36, 10, size=11, color=t["text"], weight=700),
                rect("st", mw - 56, 9, 46, 18, fill=t["ok_bg"], stroke=t["ok_b"], r=9, children=[
                    txt("t", "运行中", 0, 2.5, size=9, color=t["ok"], weight=600, w=46, align="center")
                ]),
            ]),
            # Giant 72dp empty sparkline card (highlighted in danger)
            rect("old_chart", 12, 46, mw - 24, 96, fill=t["card"], stroke=t["danger"], sw=1.3, r=12, children=[
                txt("sp", "↓ 0 B/s  ↑ 0 B/s", 10, 8, size=10, color=t["accent"], weight=700),
                hline("g1", 10, 34, mw - 44, t["div"]),
                hline("g2", 10, 56, mw - 44, t["div"]),
                rect("flat", 10, 74, mw - 44, 2, fill=t["accent"]),
                rect("tag", mw - 24 - 92, 34, 84, 20, fill=t["danger_bg"], stroke=t["danger_b"], r=6, children=[
                    txt("t", "空折线图占屏", 0, 3.5, size=9.5, color=t["danger"], weight=700, w=84, align="center")
                ]),
            ]),
            # Subscription + empty placeholder
            rect("old_sub", 12, 150, mw - 24, 42, fill=t["card"], stroke=t["card_b"], r=10, children=[
                txt("t", "尚未添加订阅", 10, 13, size=10.5, color=t["sec"], weight=600),
            ]),
            rect("old_empty", 12, 200, mw - 24, 92, fill=t["card"], stroke=t["card_b"], r=10, children=[
                circle("c", 100, 16, 26, fill=t["subtle"]),
                txt("t", "重复空状态卡片", 0, 52, size=10, color=t["muted"], w=mw - 24, align="center"),
            ]),
            # Double-stacked bottom bar (highlighted in danger)
            rect("double_bar_wrap", 4, 312, mw - 8, 100, fill=t["danger_bg"], stroke=t["danger"], sw=1.4, r=12, children=[
                rect("bar1", 6, 5, mw - 20, 32, fill=t["card"], stroke=t["card_b"], r=10, children=[
                    txt("m", "规则 | 全局 | 直连", 8, 9, size=9.5, color=t["sec"]),
                    rect("btn", mw - 20 - 66, 4, 60, 24, fill=t["ok_solid"], r=12, children=[
                        txt("t", "运行中", 0, 5, size=9.5, color="#FFFFFF", weight=700, w=60, align="center")
                    ]),
                ]),
                rect("bar2", 6, 42, mw - 20, 36, fill=t["sidebar"], stroke=t["div"], r=8, children=[
                    txt("t1", "概览", 0, 11, size=9.5, color=t["accent"], weight=700, w=56, align="center"),
                    txt("t2", "节点", 56, 11, size=9.5, color=t["sec"], w=56, align="center"),
                    txt("t3", "规则", 112, 11, size=9.5, color=t["sec"], w=56, align="center"),
                    txt("t4", "设置", 168, 11, size=9.5, color=t["sec"], w=56, align="center"),
                ]),
                txt("warn_lbl", "双层底栏 + 4 Tab 拥挤堆叠", 0, 82, size=9, color=t["danger"],
                    weight=700, w=mw - 8, align="center"),
            ]),
        ])

    def mini_before_settings(x, y):
        mw, mh = 250, 418
        # 2x2 tiles + 4 quick ops + 1 wide + appearance + 3 switches = 13 blocks
        kids = [
            rect("tb", 0, 0, mw, 36, fill=t["titlebar"], children=[
                txt("b", "设置 · 13 块磁贴墙", 12, 10, size=11, color=t["text"], weight=700),
            ]),
        ]
        # 2x2 tiles
        tile_names = ["订阅配置", "智能 DNS", "WebDAV", "分应用"]
        for i, tn in enumerate(tile_names):
            tx = 12 + (i % 2) * 116
            ty = 44 + (i // 2) * 58
            kids.append(rect(f"t22_{i}", tx, ty, 110, 50, fill=t["card"], stroke=t["card_b"], r=10, children=[
                rect("ic", 8, 8, 16, 16, fill=t["accent_soft"], r=4),
                txt("l", tn, 8, 28, size=10, color=t["text"], weight=600),
            ]))
        # 4 quick ops
        qops = ["统计", "连接", "日志", "系统"]
        for i, qn in enumerate(qops):
            qx = 12 + i * 58
            kids.append(rect(f"qo_{i}", qx, 164, 52, 34, fill=t["card"], stroke=t["card_b"], r=8, children=[
                txt("l", qn, 0, 10, size=9.5, color=t["sec"], weight=600, w=52, align="center")
            ]))
        # 1 wide tile
        kids.append(rect("wide", 12, 206, mw - 24, 34, fill=t["card"], stroke=t["card_b"], r=10, children=[
            txt("l", "高级网络与内核参数", 10, 10, size=10, color=t["text"], weight=600),
        ]))
        # 4 extra blocks (Appearance + 3 switches)
        kids.append(rect("extra", 12, 248, mw - 24, 114, fill=t["card"], stroke=t["danger"], sw=1.2, r=10, children=[
            txt("l0", "外观 + 防断网 + 嗅探 + 锁区 + 预览卡", 8, 8, size=9.5, color=t["sec"]),
            rect("b1", 8, 28, mw - 40, 16, fill=t["subtle"], r=5),
            rect("b2", 8, 50, mw - 40, 16, fill=t["subtle"], r=5),
            rect("b3", 8, 72, mw - 40, 16, fill=t["subtle"], r=5),
            rect("tag", 66, 90, 104, 18, fill=t["danger_bg"], stroke=t["danger_b"], r=5, children=[
                txt("t", "入口重复 · 视觉碎片", 0, 2.5, size=9, color=t["danger"], weight=700, w=104, align="center")
            ]),
        ]))
        # 4-Tab Nav
        kids.append(rect("nav4", 0, 376, mw, 42, fill=t["sidebar"], stroke=t["div"], children=[
            txt("t1", "概览", 6, 13, size=9.5, color=t["sec"], w=58, align="center"),
            txt("t2", "节点", 64, 13, size=9.5, color=t["sec"], w=58, align="center"),
            txt("t3", "规则", 122, 13, size=9.5, color=t["sec"], w=58, align="center"),
            txt("t4", "设置", 180, 13, size=9.5, color=t["accent"], weight=700, w=58, align="center"),
        ]))
        return rect("Mini_Old_Settings", x, y, mw, mh, fill=t["canvas"], stroke=t["bezel"], sw=1.4, r=20, children=kids)

    # ---- Right Panel: After v3 ----
    def mini_after_home(x, y):
        mw, mh = 250, 418
        return rect("Mini_New_Home", x, y, mw, mh, fill=t["canvas"], stroke=t["accent_b"], sw=1.6, r=20, children=[
            rect("tb", 0, 0, mw, 36, fill=t["titlebar"], children=[
                ic_brand_cclash(10, 8, t, box_size=20),
                txt("b", "cclash", 36, 10, size=11, color=t["text"], weight=700),
                rect("st", mw - 56, 9, 46, 18, fill=t["ok_bg"], stroke=t["ok_b"], r=9, children=[
                    txt("t", "运行中", 0, 2.5, size=9, color=t["ok"], weight=600, w=46, align="center")
                ]),
            ]),
            # Hero Card
            rect("hero", 12, 44, mw - 24, 198, fill=t["card"], stroke=t["ok_b"], sw=1.3, r=16, children=[
                circle("r1", 73, 10, 80, fill=t["ok_solid"], opacity=0.09),
                circle("r2", 83, 20, 60, fill=t["ok_solid"], opacity=0.16),
                circle("core", 90, 27, 46, fill=t["ok_solid"]),
                ic_power(103, 40, "#FFFFFF", size=20, sw=2.0),
                txt("st", "已连接 · 01:24:18", 0, 96, size=10.5, color=t["text"], weight=700, w=mw - 24, align="center"),
                rect("nd", 42, 114, 142, 20, fill=t["subtle"], r=10, children=[
                    txt("t", "日本东京 01 · 38 ms", 0, 3.5, size=9.5, color=t["text"], weight=600, w=142, align="center")
                ]),
                rect("md", 12, 142, mw - 48, 24, fill=t["subtle"], r=12, children=[
                    rect("act", 2, 2, 64, 20, fill=t["card"], r=10, children=[
                        txt("t", "规则", 0, 3.5, size=9.5, color=t["accent"], weight=700, w=64, align="center")
                    ]),
                    txt("t2", "全局", 68, 5.5, size=9.5, color=t["sec"], w=64, align="center"),
                    txt("t3", "直连", 132, 5.5, size=9.5, color=t["sec"], w=64, align="center"),
                ]),
                txt("sp", "↓ 4.8 MB/s  ↑ 312 KB/s · 14 连接", 0, 174, size=9, color=t["accent"],
                    weight=600, w=mw - 24, align="center"),
            ]),
            # Slim sub + 2 groups
            rect("sub", 12, 250, mw - 24, 36, fill=t["card"], stroke=t["card_b"], r=10, children=[
                txt("t", "Nebula Pro · 42 节点", 10, 10, size=10, color=t["text"], weight=600),
                rect("pb", 0, 33, 96, 3, fill=t["accent"]),
            ]),
            rect("g1", 12, 294, mw - 24, 32, fill=t["card"], stroke=t["card_b"], r=10, children=[
                txt("t", "节点选择 · 日本东京 01", 10, 9, size=9.5, color=t["sec"]),
            ]),
            rect("g2", 12, 332, mw - 24, 32, fill=t["card"], stroke=t["card_b"], r=10, children=[
                txt("t", "自动最快 · 38 ms", 10, 9, size=9.5, color=t["sec"]),
            ]),
            # Single 3-Tab Nav
            rect("nav3", 0, 374, mw, 44, fill=t["sidebar"], stroke=t["ok"], sw=1.3, children=[
                rect("p", 16, 8, 52, 26, fill=t["accent_soft"], r=13, children=[
                    txt("t", "首页", 0, 6.5, size=9.5, color=t["accent"], weight=700, w=52, align="center")
                ]),
                txt("t2", "节点", 84, 14, size=9.5, color=t["sec"], w=82, align="center"),
                txt("t3", "设置", 166, 14, size=9.5, color=t["sec"], w=76, align="center"),
            ]),
        ])

    def mini_after_nodes_settings(x, y):
        mw, mh = 250, 418
        kids = [
            rect("tb", 0, 0, mw, 36, fill=t["titlebar"], children=[
                txt("b", "节点 · 单层干净列表", 12, 10, size=11, color=t["text"], weight=700),
                rect("fb", mw - 30, 8, 20, 20, fill=t["accent_soft"], stroke=t["accent_b"], r=10, children=[
                    circle("d", 7, 7, 6, fill=t["accent"])
                ]),
            ]),
            # Clean chips
            rect("c1", 12, 42, 56, 18, fill=t["accent"], r=9, children=[
                txt("t", "节点选择", 0, 3, size=8.5, color="#FFFFFF", weight=600, w=56, align="center")
            ]),
            rect("c2", 74, 42, 52, 18, fill=t["card"], stroke=t["card_b"], r=9, children=[
                txt("t", "自动最快", 0, 3, size=8.5, color=t["sec"], w=52, align="center")
            ]),
            rect("c3", 132, 42, 44, 18, fill=t["card"], stroke=t["card_b"], r=9, children=[
                txt("t", "流媒体", 0, 3, size=8.5, color=t["sec"], w=44, align="center")
            ]),
        ]
        # 6 airy node rows
        rows = [("香港 01", "24 ms", False), ("日本东京 01", "38 ms", True),
                ("日本大阪 02", "46 ms", False), ("新加坡 01", "52 ms", False),
                ("台湾台北 01", "61 ms", False), ("美国洛杉矶", "142 ms", False)]
        ry = 68
        for idx, (rn, rl, act) in enumerate(rows):
            kids.append(rect(f"nr_{idx}", 12, ry, mw - 24, 34,
                             fill=t["accent_soft"] if act else t["card"],
                             stroke=t["accent"] if act else t["card_b"], r=9, children=[
                txt("n", rn, 10, 9.5, size=10, color=t["accent"] if act else t["text"], weight=600),
                txt("l", rl, mw - 24 - 52, 9.5, size=9.5, color=t["ok"] if idx < 5 else t["warn"],
                    weight=600, w=42, align="right"),
            ]))
            ry += 40
        # Floating speedtest FAB + viewport badge
        kids.append(rect("vp_tag", 12, 316, 138, 22, fill=t["ok_bg"], stroke=t["ok_b"], r=11, children=[
            txt("t", "列表视口 +60% · 零筛选墙", 0, 4.5, size=9, color=t["ok"], weight=700, w=138, align="center")
        ]))
        kids.append(rect("fab", mw - 12 - 64, 312, 64, 28, fill=t["accent"], r=14, children=[
            txt("t", "测速", 0, 7, size=10, color="#FFFFFF", weight=700, w=64, align="center")
        ]))
        kids.append(rect("set_note", 12, 346, mw - 24, 20, fill=t["subtle"], r=6, children=[
            txt("t", "设置同步收敛为 3 组清晰列表", 0, 3.5, size=9, color=t["sec"], weight=600, w=mw - 24, align="center")
        ]))
        kids.append(rect("nav3", 0, 374, mw, 44, fill=t["sidebar"], stroke=t["div"], children=[
            txt("t1", "首页", 8, 14, size=9.5, color=t["sec"], w=76, align="center"),
            rect("p", 98, 8, 54, 26, fill=t["accent_soft"], r=13, children=[
                txt("t", "节点", 0, 6.5, size=9.5, color=t["accent"], weight=700, w=54, align="center")
            ]),
            txt("t3", "设置", 166, 14, size=9.5, color=t["sec"], w=76, align="center"),
        ]))
        return rect("Mini_New_Nodes", x, y, mw, mh, fill=t["canvas"], stroke=t["accent_b"], sw=1.6, r=20, children=kids)

    def metric_list(prefix, x, y, items, badge_bg, badge_fg, badge_bd):
        out = []
        cy = y
        for idx, (k, v) in enumerate(items):
            p, pw = status_pill(f"{prefix}_p{idx}", k, x, cy, badge_bg, badge_fg, badge_bd,
                                size=10.5, px=9, h=24, r=8, weight=700)
            out.append(p)
            out.append(txt(f"{prefix}_v{idx}", v, x + pw + 10, cy + 4.5, size=11.5, color=t["text"],
                           w=532 - pw - 10))
            cy += 38
        return out

    before_items = [
        ("4 底部 Tab", "规则强占主导航位，低频配置与高频日常切换平级"),
        ("双层底栏", "控制条叠加在底栏上方，底部操作区拥挤且易误触"),
        ("72dp 空图", "空流量折线图常驻首屏顶部，浪费核心视觉焦点"),
        ("13 块磁贴", "设置页 2×2 磁贴 + 4 快捷块 + 5 附加区，入口分散重复"),
        ("常驻筛选墙", "节点与规则页堆叠多行筛选条和装饰卡，压缩列表视口"),
    ]
    after_items = [
        ("3 底部 Tab", "仅保留首页 / 节点 / 设置，分流规则归入设置核心管理"),
        ("单层导航栏", "启动钮与模式收归 Hero 卡，底部只留单一清爽 3-Tab 栏"),
        ("Hero 启动卡", "92dp 同心脉冲启动钮 + 单行速率尾栏，首屏元素 -45%"),
        ("3 分组列表", "核心管理 / 外观与语言 / 工具与高级，零重复与装饰卡"),
        ("按需弹层", "筛选排序收进单按钮底部弹层，节点列表视口面积 +60%"),
    ]

    before_panel = rect("Panel_Before", 36, 70, 592, 756, fill=t["card"], stroke=t["danger_b"], sw=1.4, r=20,
                        effects=shadow(t["shadow"], dy=6, blur=20), children=[
        rect("hdr", 0, 0, 592, 56, fill=t["danger_bg"], children=[
            hline("d", 0, 55, 592, t["danger_b"]),
            rect("badge", 20, 15, 92, 26, fill=t["danger"], r=13, children=[
                txt("t", "旧版 v0.2.0", 0, 5.5, size=11, color="#FFFFFF", weight=700, w=92, align="center")
            ]),
            txt("ht", "PC 控制台思维直接移植 · 高密度挤压", 124, 18.5, size=14, color=t["text"], weight=700),
        ]),
        mini_before_home(34, 76),
        mini_before_settings(308, 76),
        hline("mid_d", 24, 514, 544, t["div"]),
        *metric_list("bef", 28, 532, before_items, t["danger_bg"], t["danger"], t["danger_b"]),
    ])

    after_panel = rect("Panel_After", 652, 70, 592, 756, fill=t["card"], stroke=t["accent_b"], sw=1.4, r=20,
                       effects=shadow(t["shadow"], dy=6, blur=20), children=[
        rect("hdr", 0, 0, 592, 56, fill=t["accent_soft"], children=[
            hline("d", 0, 55, 592, t["accent_b"]),
            rect("badge", 20, 15, 82, 26, fill=t["accent"], r=13, children=[
                txt("t", "新版 v3", 0, 5.5, size=11, color="#FFFFFF", weight=700, w=82, align="center")
            ]),
            txt("ht", "移动优先低密度架构 · 留白克制 + 物理动效", 114, 18.5, size=14, color=t["text"], weight=700),
        ]),
        mini_after_home(34, 76),
        mini_after_nodes_settings(308, 76),
        hline("mid_d", 24, 514, 544, t["div"]),
        *metric_list("aft", 28, 532, after_items, t["ok_bg"], t["ok"], t["ok_b"]),
    ])

    return rect(name, ox, oy, W, H, fill="#EEF2F7", children=[
        txt("title", "信息密度对比：旧版 v0.2.0 vs 新版 v3", 36, 20, size=20, color=t["text"], weight=700),
        p_kpi1, p_kpi2, p_kpi3,
        before_panel,
        after_panel,
    ])


# ---------------------------------------------------------------------------
# Artboard 09: Motion Choreography Spec (1600x940)
# ---------------------------------------------------------------------------

def build_09_motion_choreography_spec(name, ox, oy):
    W, H = 1600, 940
    t = LIGHT

    # Header badges
    b1, w1 = status_pill("hb1", "60-120 FPS", 0, 26, t["ok_bg"], t["ok"], t["ok_b"],
                         size=11.5, px=11, h=26, r=13, family=FONT_MONO, weight=700)
    b2, w2 = status_pill("hb2", "cgui Native Motion", 0, 26, t["accent_soft"], t["accent"], t["accent_b"],
                         size=11.5, px=11, h=26, r=13, family=FONT_MONO, weight=700)
    b3, w3 = status_pill("hb3", "Spring & FLIP", 0, 26, t["card"], t["text"], t["card_b"],
                         size=11.5, px=11, h=26, r=13, family=FONT_MONO, weight=600)
    b3["x"] = W - 36 - w3
    b2["x"] = b3["x"] - 10 - w2
    b1["x"] = b2["x"] - 10 - w1

    def api_chips(apis, x, y):
        out = [txt("api_lbl", "cgui API", x, y + 4.5, size=10, color=t["muted"], weight=600, family=FONT_MONO)]
        cx = x + 58
        for i, api in enumerate(apis):
            p, pw = status_pill(f"api_{i}", api, cx, y, t["accent_soft"], t["accent"], t["accent_b"],
                                size=10, px=8, h=22, r=6, family=FONT_MONO, weight=600)
            out.append(p)
            cx += pw + 6
        return out

    def motion_card(idx_str, title, timing_txt, timing_bg, timing_fg, timing_bd,
                    diagram_kids, trigger_txt, behavior_txt, apis, cx, cy):
        cw, ch = 367, 392
        tp, _ = status_pill("tm_pill", timing_txt, 16, 50, timing_bg, timing_fg, timing_bd,
                            size=10.5, px=9, h=22, r=11, family=FONT_MONO, weight=600)
        return rect(f"Motion_{idx_str}", cx, cy, cw, ch, fill=t["card"], stroke=t["card_b"], r=18,
                    effects=shadow(t["shadow"], dy=4, blur=14), children=[
            rect("idx_box", 16, 16, 26, 26, fill=t["accent_soft"], r=8, children=[
                txt("n", idx_str, 0, 5.5, size=11.5, color=t["accent"], weight=700, family=FONT_MONO, w=26, align="center")
            ]),
            txt("title", title, 50, 18.5, size=15, color=t["text"], weight=700),
            tp,
            # Diagram viewport (335x164)
            rect("Diagram_Box", 16, 82, 335, 164, fill="#F8FAFC", stroke=t["div"], r=12, children=diagram_kids),
            # Trigger + Behavior
            txt("trg_k", "触发", 16, 258, size=11, color=t["muted"], weight=700),
            txt("trg_v", trigger_txt, 50, 258, size=11.5, color=t["text"], weight=600, w=300),
            txt("beh_k", "编排", 16, 282, size=11, color=t["muted"], weight=700),
            txt("beh_v", behavior_txt, 50, 282, size=11.5, color=t["sec"], w=300),
            hline("fd", 16, 344, 335, t["div"]),
            *api_chips(apis, 16, 355),
        ])

    # ---- Diagram 1: Bottom Nav & Tab Switch ----
    d1 = [
        # Mini easing curve on right
        txt("c_lbl", "ease_out_quart", 216, 12, size=9.5, color=t["muted"], family=FONT_MONO),
        rect("curve_box", 216, 28, 102, 56, fill=t["card"], stroke=t["div"], r=8, children=[
            vec("grid", 0, 0, "M10 46 H92 M10 46 V10", stroke=t["div"], sw=1),
            vec("crv", 0, 0, "M10 46 C 18 14, 46 10, 92 10", stroke=t["accent"], sw=2.2),
            circle("pt", 88, 6, 8, fill=t["accent"]),
        ]),
        # Directional slide preview
        txt("s_lbl", "14dp 水平淡入位移", 16, 12, size=10, color=t["sec"], weight=600),
        rect("pg_old", 16, 32, 82, 52, fill=t["subtle"], stroke=t["card_b"], r=8, opacity=0.55, children=[
            txt("t", "原页 -14dp", 0, 19, size=9.5, color=t["muted"], w=82, align="center")
        ]),
        vec("arr", 0, 0, "M104 58 H118 M113 53 L118 58 L113 63", stroke=t["accent"], sw=1.8),
        rect("pg_new", 122, 32, 82, 52, fill=t["accent_soft"], stroke=t["accent"], sw=1.3, r=8, children=[
            txt("t", "新页 0dp", 0, 19, size=9.5, color=t["accent"], weight=700, w=82, align="center")
        ]),
        # Sliding bottom nav pill
        rect("nav_sim", 16, 102, 303, 46, fill=t["card"], stroke=t["card_b"], r=12, children=[
            rect("trail", 28, 10, 148, 26, fill=t["accent"], opacity=0.10, r=13),
            rect("pill_dest", 120, 10, 62, 26, fill=t["accent_soft"], stroke=t["accent"], sw=1.3, r=13, children=[
                txt("t", "节点", 0, 5.5, size=10.5, color=t["accent"], weight=700, w=62, align="center")
            ]),
            txt("t1", "首页", 26, 16, size=10.5, color=t["muted"], w=56, align="center"),
            txt("t3", "设置", 220, 16, size=10.5, color=t["muted"], w=56, align="center"),
            vec("slide_arr", 0, 0, "M86 23 H114 M109 19 L114 23 L109 27", stroke=t["accent"], sw=1.5),
        ]),
    ]

    # ---- Diagram 2: Subpage Push & Back ----
    d2 = [
        txt("lbl", "Push 100% -> 0% · 底层视差 -24dp", 16, 12, size=10, color=t["sec"], weight=600),
        # Underlying screen shifted -24dp with scrim
        rect("bg_scr", 22, 36, 118, 112, fill=t["subtle"], stroke=t["card_b"], r=12, children=[
            rect("scrim", 0, 0, 118, 112, fill="#0F172A", opacity=0.14),
            txt("t", "底层主页面", 12, 38, size=10.5, color=t["sec"], weight=600, w=78, align="left"),
            txt("s", "offset -24dp", 12, 58, size=9.5, color=t["muted"], family=FONT_MONO, w=80, align="left"),
        ]),
        vec("par_arr", 0, 0, "M16 92 H4 M9 87 L4 92 L9 97", stroke=t["muted"], sw=1.5),
        # Foreground pushed screen
        rect("fg_scr", 116, 36, 134, 112, fill=t["card"], stroke=t["accent"], sw=1.5, r=12,
             effects=shadow("rgba(15,23,42,0.16)", dy=4, blur=14), children=[
            rect("tb", 0, 0, 134, 24, fill=t["accent_soft"], children=[
                ic_arrow_left(6, 4, t["accent"]),
                txt("t", "二级子页面", 26, 5, size=10, color=t["accent"], weight=700),
            ]),
            txt("s1", "推入 100% -> 0%", 0, 48, size=10, color=t["text"], weight=600, w=134, align="center"),
            txt("s2", "ease_out_expo", 0, 68, size=9.5, color=t["accent"], family=FONT_MONO, w=134, align="center"),
        ]),
        vec("push_arr", 0, 0, "M298 92 H258 M265 86 L258 92 L265 98", stroke=t["accent"], sw=2.0),
        txt("rt", "返回逆向", 260, 106, size=9.5, color=t["sec"]),
    ]

    # ---- Diagram 3: Bottom Sheet Spring ----
    d3 = [
        # Mini phone on left
        rect("ph", 20, 16, 122, 134, fill="#CBD5E1", stroke=t["bezel"], r=14, children=[
            rect("scrim", 0, 0, 122, 134, fill="#0F172A", opacity=0.38),
            txt("sc_t", "scrim 0 -> 0.45", 0, 18, size=9, color="#FFFFFF", family=FONT_MONO, w=122, align="center"),
            rect("sh", 0, 48, 122, 86, fill=t["card"], r=14, children=[
                rect("gb", 45, 7, 32, 3.5, fill=t["muted"], r=2),
                txt("t", "筛选与排序", 0, 20, size=10, color=t["text"], weight=700, w=122, align="center"),
                rect("b1", 12, 42, 98, 14, fill=t["subtle"], r=5),
                rect("b2", 12, 62, 98, 14, fill=t["accent"], r=7),
            ]),
        ]),
        # Critically damped spring plot on right
        txt("sp_lbl", "临界阻尼弹簧 · 跟手下拉关闭", 156, 16, size=10, color=t["sec"], weight=600),
        rect("plot", 156, 38, 162, 110, fill=t["card"], stroke=t["div"], r=10, children=[
            vec("ax", 0, 0, "M14 92 H148 M14 92 V16", stroke=t["div"], sw=1),
            vec("tgt", 0, 0, "M14 26 H148", stroke=t["accent_b"], sw=1),
            vec("spr", 0, 0, "M14 92 C 30 22, 54 18, 84 25 C 108 27, 130 26, 148 26", stroke=t["accent"], sw=2.2),
            circle("ep", 144, 22, 8, fill=t["accent"]),
            txt("z", "damping = 1.0", 72, 74, size=9.5, color=t["muted"], family=FONT_MONO),
        ]),
    ]

    # ---- Diagram 4: Core Power Button Choreography ----
    d4 = [
        # 3-frame strip: Press -> Connecting Pulse -> Connected Green
        rect("f1", 14, 18, 94, 128, fill=t["card"], stroke=t["div"], r=10, children=[
            txt("t", "1. 按下 90ms", 0, 8, size=9.5, color=t["sec"], weight=600, w=94, align="center"),
            circle("p1", 25, 36, 44, fill=t["accent"]),
            ic_power(38, 49, "#FFFFFF", size=18, sw=1.8),
            txt("s", "scale 0.94x", 0, 96, size=9.5, color=t["accent"], family=FONT_MONO, w=94, align="center"),
        ]),
        rect("f2", 120, 18, 95, 128, fill=t["card"], stroke=t["accent_b"], r=10, children=[
            txt("t", "2. 脉冲 1400ms", 0, 8, size=9.5, color=t["accent"], weight=700, w=95, align="center"),
            circle("w2", 14, 26, 67, fill=t["accent"], opacity=0.10),
            circle("w1", 21, 33, 53, fill=t["accent"], opacity=0.18),
            circle("p2", 28, 40, 39, fill=t["accent"]),
            ic_power(39, 51, "#FFFFFF", size=17, sw=1.8),
            txt("s", "双环扩散", 0, 98, size=9.5, color=t["sec"], w=95, align="center"),
        ]),
        rect("f3", 227, 18, 94, 128, fill=t["card"], stroke=t["ok_b"], r=10, children=[
            txt("t", "3. 变色 260ms", 0, 8, size=9.5, color=t["ok"], weight=700, w=94, align="center"),
            circle("w3", 18, 30, 58, fill=t["ok_solid"], opacity=0.14),
            circle("p3", 26, 38, 42, fill=t["ok_solid"]),
            ic_power(38, 50, "#FFFFFF", size=18, sw=1.8),
            txt("s", "蓝 -> 绿", 0, 98, size=9.5, color=t["ok"], weight=600, w=94, align="center"),
        ]),
    ]

    # ---- Diagram 5: Segment & Switch Slide ----
    d5 = [
        txt("l1", "模式分段器滑块弹簧平推", 16, 12, size=10, color=t["sec"], weight=600),
        rect("seg_box", 16, 32, 303, 38, fill=t["subtle"], stroke=t["div"], r=19, children=[
            rect("ghost", 5, 4, 96, 30, fill=t["card"], opacity=0.45, r=15),
            rect("thumb", 104, 4, 96, 30, fill=t["card"], stroke=t["accent_b"], r=15,
                 effects=shadow("rgba(15,23,42,0.10)", dy=2, blur=6), children=[
                txt("t", "全局", 0, 7, size=11, color=t["accent"], weight=700, w=96, align="center")
            ]),
            txt("t1", "规则", 5, 11, size=11, color=t["muted"], w=96, align="center"),
            txt("t3", "直连", 204, 11, size=11, color=t["sec"], w=96, align="center"),
        ]),
        vec("slide_ind", 0, 0, "M69 78 H162 M156 74 L162 78 L156 82", stroke=t["accent"], sw=1.6),
        txt("l2", "开关圆钮滑动 + 轨道颜色过渡", 16, 98, size=10, color=t["sec"], weight=600),
        toggle_switch("sw_off", 28, 122, False, t, w=46, h=26),
        vec("sw_arr", 0, 0, "M86 135 H140 M134 130 L140 135 L134 140", stroke=t["accent"], sw=1.8),
        toggle_switch("sw_on", 152, 122, True, t, w=46, h=26),
        txt("sw_note", "200ms spring", 214, 128, size=10.5, color=t["accent"], family=FONT_MONO, weight=600),
    ]

    # ---- Diagram 6: List Stagger & FLIP Reorder ----
    d6 = [
        txt("l1", "错峰入场 · +24ms", 16, 12, size=10, color=t["sec"], weight=600),
        rect("c1", 16, 34, 142, 28, fill=t["card"], stroke=t["card_b"], r=8, children=[
            txt("t", "香港 01", 10, 7, size=10, color=t["text"], weight=600),
            txt("d", "+0ms", 92, 7.5, size=9.5, color=t["accent"], family=FONT_MONO, w=42, align="right"),
        ]),
        rect("c2", 16, 70, 142, 28, fill=t["card"], stroke=t["card_b"], r=8, opacity=0.84, children=[
            txt("t", "日本东京 01", 10, 7, size=10, color=t["text"], weight=600),
            txt("d", "+24ms", 92, 7.5, size=9.5, color=t["accent"], family=FONT_MONO, w=42, align="right"),
        ]),
        rect("c3", 16, 106, 142, 28, fill=t["card"], stroke=t["card_b"], r=8, opacity=0.64, children=[
            txt("t", "新加坡 01", 10, 7, size=10, color=t["text"], weight=600),
            txt("d", "+48ms", 92, 7.5, size=9.5, color=t["accent"], family=FONT_MONO, w=42, align="right"),
        ]),
        txt("l2", "FLIP 自动重排 · 按压 0.975", 174, 12, size=10, color=t["sec"], weight=600),
        rect("f_top", 184, 38, 134, 32, fill=t["accent_soft"], stroke=t["accent"], r=8, children=[
            txt("t", "24 ms · 升至第 1", 10, 9, size=10, color=t["accent"], weight=700),
        ]),
        rect("f_bot", 184, 96, 134, 32, fill=t["card"], stroke=t["card_b"], r=8, children=[
            txt("t", "142 ms · 平滑下移", 10, 9, size=10, color=t["sec"]),
        ]),
        vec("flip_arc", 0, 0, "M178 112 C 165 92, 165 66, 178 52 M173 54 L178 52 L178 58", stroke=t["ok"], sw=1.8),
        txt("sc", "press 0.975x", 184, 138, size=9.5, color=t["muted"], family=FONT_MONO),
    ]

    # ---- Diagram 7: Speedtest Ripple & Latency Fade ----
    d7 = [
        # Rotating ring around Speedtest FAB
        txt("l1", "测速 FAB 1000ms 循环旋转", 16, 12, size=10, color=t["sec"], weight=600),
        circle("rot_ring", 28, 44, 72, fill="none", stroke=t["accent_b"], sw=2),
        vec("rot_arc", 28, 44, "M 36 0 A 36 36 0 0 1 72 36", stroke=t["accent"], sw=3.0),
        circle("fab_c", 40, 56, 48, fill=t["accent"]),
        ic_bolt(54, 70, "#FFFFFF", size=20),
        txt("lp", "1000ms loop", 32, 126, size=9.5, color=t["accent"], family=FONT_MONO, weight=600),
        # Latency color transition strip
        txt("l2", "测速结果延迟色平滑渐变", 142, 38, size=10, color=t["sec"], weight=600),
        rect("p_wait", 142, 66, 48, 26, fill=t["subtle"], stroke=t["card_b"], r=13, children=[
            txt("t", "--", 0, 6, size=11, color=t["muted"], family=FONT_MONO, w=48, align="center")
        ]),
        vec("la", 0, 0, "M196 79 H214 M209 75 L214 79 L209 83", stroke=t["ok"], sw=1.6),
        rect("p_ok", 220, 66, 52, 26, fill=t["ok_bg"], stroke=t["ok_b"], r=13, children=[
            txt("t", "38 ms", 0, 6, size=10.5, color=t["ok"], weight=700, w=52, align="center")
        ]),
        rect("p_warn", 220, 102, 58, 26, fill=t["warn_bg"], stroke=t["warn_b"], r=13, children=[
            txt("t", "142 ms", 0, 6, size=10.5, color=t["warn"], weight=700, w=58, align="center")
        ]),
        txt("fd_t", "200ms fade", 142, 110, size=9.5, color=t["muted"], family=FONT_MONO),
    ]

    # ---- Diagram 8: Floating Toast & Rubber-Band Overscroll ----
    d8 = [
        txt("l1", "悬浮提示弹性滑入", 16, 12, size=10, color=t["sec"], weight=600),
        rect("toast_card", 16, 44, 166, 40, fill="#1E293B", r=20,
             effects=shadow("rgba(15,23,42,0.22)", dy=6, blur=14), children=[
            circle("td", 14, 16, 8, fill="#4ADE80"),
            txt("t", "已切换至 日本东京 01", 28, 12.5, size=10.5, color="#FFFFFF", weight=600),
        ]),
        vec("up_arr", 0, 0, "M98 124 V92 M92 98 L98 92 L104 98", stroke=t["accent"], sw=1.8),
        txt("ty", "y +24dp -> 0", 64, 130, size=9.5, color=t["muted"], family=FONT_MONO),
        # Rubber-band edge stretch
        txt("l2", "边缘阻尼回弹", 206, 12, size=10, color=t["sec"], weight=600),
        rect("edge_box", 206, 36, 112, 112, fill=t["card"], stroke=t["div"], r=12, children=[
            vec("stretch", 0, 0, "M0 0 Q56 26 112 0", fill=t["accent"], opacity=0.16),
            vec("stretch_l", 0, 0, "M4 2 Q56 26 108 2", stroke=t["accent"], sw=1.8),
            rect("r1", 12, 34, 88, 22, fill=t["subtle"], r=6),
            rect("r2", 12, 64, 88, 22, fill=t["subtle"], r=6),
            txt("fl", "FlingScroller", 0, 92, size=9, color=t["muted"], family=FONT_MONO, w=112, align="center"),
        ]),
    ]

    specs = [
        ("01", "底栏与 Tab 切换", "180ms ease_out_quart", t["accent_soft"], t["accent"], t["accent_b"],
         d1, "点击底部 3-Tab 导航栏",
         "激活胶囊平滑滑移并伴随图标微弹，内容区沿切换方向执行 14dp 水平淡入位移。",
         ["animate_float", "paint_offset", "opacity"]),
        ("02", "二级页推入与返回", "240ms ease_out_expo", t["accent_soft"], t["accent"], t["accent_b"],
         d2, "进入设置子页 / 侧滑返回",
         "前景页由右侧 100% 推入至 0%，底层同步偏移 -24dp 并叠轻遮罩，返回平滑逆向还原。",
         ["paint_offset", "opacity"]),
        ("03", "底部弹层物理弹簧", "260ms spring", t["ok_bg"], t["ok"], t["ok_b"],
         d3, "打开节点筛选或导入弹层",
         "弹层按临界阻尼弹簧上浮，背景遮罩由 0 渐显至 0.45，支持顶部把手下拉跟手关闭。",
         ["animate_float", "opacity"]),
        ("04", "核心启动钮编排", "90ms · 1400ms · 260ms", t["ok_bg"], t["ok"], t["ok_b"],
         d4, "点击首页中央启动钮",
         "按压缩放至 0.94，启动中扩散双层同心呼吸波纹，连接成功后平滑由钴蓝渐变至翡翠绿。",
         ["with_animation", "animate_color"]),
        ("05", "分段器与开关滑动", "200ms spring", t["accent_soft"], t["accent"], t["accent_b"],
         d5, "切换代理模式 / 外观 / 开关",
         "规则 / 全局 / 直连滑块以弹簧平滑推至目标位，开关圆钮滑动并同步过渡轨道底色。",
         ["animate_float", "animate_color"]),
        ("06", "列表入场与 FLIP 重排", "180ms · stagger 24ms", t["warn_bg"], t["warn"], t["warn_b"],
         d6, "进入节点页 / 排序筛选重排",
         "卡片以 24ms 错峰位移 12dp 渐显，按压缩放 0.975，排序变更时自动执行 FLIP 弹簧重排。",
         ["animate_presence", "animate_bounds"]),
        ("07", "测速波纹与延迟渐显", "1000ms loop · 200ms fade", t["warn_bg"], t["warn"], t["warn_b"],
         d7, "点击右下角悬浮测速钮",
         "测速钮外环 1000ms 持续旋转，节点显示实时脉冲态，延迟出炉后按档位平滑渐变色彩。",
         ["with_animation", "animate_color"]),
        ("08", "悬浮提示与边缘弹性", "220ms spring", t["subtle"], t["text"], t["card_b"],
         d8, "切换节点成功 / 列表滚至边界",
         "悬浮提示自底部弹性滑入并自动淡出，列表滚至顶底边界时提供阻尼橡皮筋回弹反馈。",
         ["animate_float", "FlingScroller"]),
    ]

    cards = []
    for i, sp in enumerate(specs):
        col = i % 4
        row = i // 4
        cx = 36 + col * (367 + 20)
        cy = 94 + row * (392 + 20)
        cards.append(motion_card(*sp, cx, cy))

    return rect(name, ox, oy, W, H, fill="#EEF2F7", children=[
        ic_brand_cclash(36, 20, t, box_size=36),
        txt("h_title", "Android cgui 60–120fps 动效规范与编排蓝图", 84, 18, size=22, color=t["text"], weight=700),
        txt("h_sub", "8 套物理弹簧、状态 morph 与 FLIP 过渡编排 · 贴合移动端自然手势反馈",
            84, 48, size=12.5, color=t["sec"]),
        b1, b2, b3,
        *cards,
    ])


# ---------------------------------------------------------------------------
# Automated Quality Gates (Emoji, Forbidden Jargon, Bounds Overflow)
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

        if parent_w is not None and not parent_clip:
            props = node.get("props", {})
            x = node.get("x", 0)
            w = node.get("width")
            if w is not None:
                if x + w > parent_w + 2:
                    errors.append(f"[{artboard_name}] Fixed text overflow at {cur_path}: x={x}+w={w} > {parent_w}")
            else:
                est_w = visual_width(text, props.get("fontSize", 12), mono=(props.get("fontFamily") == FONT_MONO))
                if x + est_w > parent_w + 8:
                    errors.append(
                        f"[{artboard_name}] Text overflow at {cur_path}: {text!r} x={x}+est={est_w} > {parent_w}"
                    )

    if ntype in ("frame", "rectangle"):
        nw = node.get("width", 0)
        nx = node.get("x", 0)
        if parent_w is not None and not parent_clip and nx + nw > parent_w + 2:
            errors.append(f"[{artboard_name}] Box overflow at {cur_path}: x={nx}+w={nw} > {parent_w}")
        if "children" in node:
            for ch in node["children"]:
                errors.extend(audit_tree(ch, artboard_name, parent_w=nw, parent_clip=False, path=cur_path))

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
        ("01 · 核心主屏 (Light & Dark)", (
            (build_home_connected("01_Home_Connected_Light", 0, 0, LIGHT), PW * 2, PH * 2),
            (build_home_connected("02_Home_Connected_Dark", 420, 0, DARK), PW * 2, PH * 2),
            (build_04_nodes_clean_light("04_Nodes_Clean_Light", 840, 0), PW * 2, PH * 2),
            (build_05_nodes_filter_sheet("05_Nodes_Filter_Sheet", 1260, 0), PW * 2, PH * 2),
            (build_06_settings_grouped_light("06_Settings_Grouped_Light", 1680, 0), PW * 2, PH * 2),
        )),
        ("02 · 状态机与二级页面", (
            (build_03_home_states_compare("03_Home_States_Compare", 0, 0), 1180 * 2, 840 * 2),
            (build_07_subpages_trio("07_Subpages_Trio", 0, 900), 1180 * 2, 840 * 2),
        )),
        ("03 · 密度对比与动效蓝图", (
            (build_08_before_after_density("08_Before_After_Density", 0, 0), 1280 * 2, 860 * 2),
            (build_09_motion_choreography_spec("09_Motion_Choreography_Spec", 0, 920), 1600 * 2, 940 * 2),
        )),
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
    print("Quality Gate Audit PASSED (0 emojis, 0 forbidden jargon, 0 bounds overflows).")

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

    work = DESIGN_DIR / f".cclash-android-v3-{uuid4().hex}"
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
        ARTIFACT_EXPORTS.mkdir(parents=True, exist_ok=True)

        exported = []
        for page_name, items in pages:
            for frame, ew, eh in items:
                png_path = work / f"{frame['name']}.png"
                run_cli(cli_path, "export", draft, "--page", page_name, "--node", frame["name"],
                        "--scale", 2, "--format", "png", "--out", png_path)
                verify_png(png_path, ew, eh)
                exported.append((png_path, ew, eh))

        draft.replace(DOCUMENT)
        expected_names = {p.name for p, _, _ in exported}
        for old_png in EXPORTS.glob("*.png"):
            if old_png.name not in expected_names:
                old_png.unlink()
        for old_png in ARTIFACT_EXPORTS.glob("*.png"):
            if old_png.name not in expected_names:
                old_png.unlink()

        for p, ew, eh in exported:
            dst = EXPORTS / p.name
            art_dst = ARTIFACT_EXPORTS / p.name
            p.replace(dst)
            shutil.copy2(dst, art_dst)
            print(f"Exported: {dst} ({ew}x{eh}) -> copied to artifact dir")
    finally:
        rmtree(work, ignore_errors=True)

    print("\n=== figcraft-cli info ===")
    print(run_cli(cli_path, "info", DOCUMENT).strip())


if __name__ == "__main__":
    main()
