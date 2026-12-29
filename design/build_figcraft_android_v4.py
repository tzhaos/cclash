#!/usr/bin/env python3
"""Generate four editable cclash Android v4 artboards and their 2x previews."""

import json
import math
import re
import shutil
import struct
import subprocess
import zipfile
from pathlib import Path

DESIGN_DIR = Path(__file__).resolve().parent
DOCUMENT = DESIGN_DIR / "cclash_android_v4.figcraft"
EXPORTS = DESIGN_DIR / "exports-android-v4"

FONT_UI = "Segoe UI Variable"
FONT_CJK = "Microsoft YaHei UI"
FONT_MONO = "Consolas"

PW, PH = 360, 760

FORBIDDEN_COPY = (
    "为什么走这里",
    "立刻修复",
    "AES-256-GCM",
    "阅后即焚",
    "ΔY",
    "0 px",
    "零位移",
    "布局锁定",
    "待机保留",
    "按需单节点",
    "零后台",
    "同构",
    "场景",
    "AI 办公",
    "排查应用",
    "兜底代理",
    "命中原因",
    "绿色开启",
    "纯净度",
    "缓存 30m",
    "OVL-",
    "固定地区",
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
    "\u20E3\uFE0F\u2B50\u2B55\u231A\u231B\u23E9-\u23FA"
    "\U0000200D"
    "]"
)


def resolve_figcraft_cli() -> str:
    tools_root = Path(r"F:\Workspace\.codex-runs\tools\figcraft")
    for cli in sorted(tools_root.rglob("figcraft-cli.exe"), reverse=True):
        if cli.is_file():
            return str(cli)
    found = shutil.which("figcraft-cli") or shutil.which("figcraft-cli.exe")
    if found:
        return found
    raise FileNotFoundError("figcraft-cli.exe not found")


# ---------------------------------------------------------------------------
# Color Palettes (Exact Serene Android v3 Light & Dark Tokens)
# ---------------------------------------------------------------------------

LIGHT = {
    "name": "light",
    "studio": "#EBF0F6",
    "sidebar": "#F5F6F8",
    "titlebar": "#F5F6F8",
    "canvas": "#FAFBFD",
    "card": "#FFFFFF",
    "card_b": "#E4E7EC",
    "bezel": "#CBD5E1",
    "div": "#ECEEF2",
    "subtle": "#EEF0F4",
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
    "danger": "#DC2626",
    "switch_off": "#CBD5E1",
    "knob": "#FFFFFF",
    "shadow": "rgba(15, 23, 42, 0.08)",
    "shadow_lg": "rgba(15, 23, 42, 0.14)",
}

DARK = {
    "name": "dark",
    "studio": "#0C0F15",
    "sidebar": "#111318",
    "titlebar": "#111318",
    "canvas": "#14171E",
    "card": "#1A1E27",
    "card_b": "#282E3B",
    "bezel": "#2D3545",
    "div": "#222733",
    "subtle": "#232834",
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
    "danger": "#F87171",
    "switch_off": "#3A4252",
    "knob": "#F8FAFC",
    "shadow": "rgba(0, 0, 0, 0.34)",
    "shadow_lg": "rgba(0, 0, 0, 0.54)",
}


def latency_color(ms: int | None, t: dict) -> str:
    if ms is None or ms < 0:
        return t["danger"]
    if ms <= 200:
        return t["ok"]
    if ms <= 500:
        return t["warn"]
    return t["danger"]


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
        elif ch in " ·.,:|!ilI\\/\"'-()":
            w += size * 0.38
        elif ch.isupper():
            w += size * 0.68
        else:
            w += size * 0.56
    return round(w)


def rect(name, x, y, w, h, fill="none", stroke=None, sw=1, r=0, opacity=None,
         effects=None, children=None, clip=True):
    props = {"fill": fill}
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


# ---------------------------------------------------------------------------
# Native flag artwork, drawn on an 18 x 12 grid.
# ---------------------------------------------------------------------------

def flag_badge(name, code, x, y, t, w=18, h=12):
    white, gold, navy = "#FFFFFF", "#FFDE00", "#012169"
    scale = min(w / 18, h / 12)
    kids = []

    def path(tag, data, color, line=0):
        kids.append(vec(tag, (w - 18 * scale) / 2, (h - 12 * scale) / 2,
                        _scale_svg_path(data, scale), fill="none" if line else color,
                        stroke=color if line else None, sw=line * scale))

    def disk(tag, cx, cy, r, color):
        kids.append(circle(tag, w / 2 + (cx - 9 - r) * scale, h / 2 + (cy - 6 - r) * scale,
                           2 * r * scale, fill=color))

    def star(tag, cx, cy, r, color, points=5, angle=0):
        coords = []
        for i in range(points * 2):
            a = angle + math.pi * i / points
            radius = r if i % 2 == 0 else r * (0.39 if points == 5 else 0.52)
            coords.append(f"{cx + radius * math.sin(a):.3f} {cy - radius * math.cos(a):.3f}")
        path(tag, "M" + " L".join(coords) + " Z", color)

    def union_jack(width, height):
        red = "#C8102E"
        diag = f"M0 0 L{width} {height} M0 {height} L{width} 0"
        cross = f"M0 {height/2} H{width} M{width/2} 0 V{height}"
        for suffix, shape, color, weight in (
            ("saltire", diag, white, .19), ("diagonal", diag, red, .075),
            ("cross edge", cross, white, .34), ("cross", cross, red, .20),
        ):
            kids.append(vec(suffix, 0, 0, shape, stroke=color, sw=height * weight))

    if code == "CN":
        bg = "#DE2910"
        star("large star", 3, 3, 1.85, gold)
        for i, (a, b) in enumerate(((6, 1.2), (7.2, 2.4), (7.2, 4.2), (6, 5.4))):
            star(f"star {i}", a, b, .65, gold, angle=math.atan2(3-a, b-3))
    elif code == "HK":
        bg = "#DE2910"
        for i in range(5):
            a = math.tau * i / 5

            def pt(dx, dy):
                return f"{9+dx*math.cos(a)-dy*math.sin(a):.3f} {6+dx*math.sin(a)+dy*math.cos(a):.3f}"

            path(f"bauhinia {i}", f"M9 6 C{pt(-1.8,-1.4)} {pt(-.9,-4.5)} {pt(1.1,-4.1)} "
                 f"C{pt(.1,-3.35)} {pt(2.1,-1.85)} 9 6 Z", white)
    elif code == "TW":
        bg = "#FE0000"
        kids.append(rect("canton", 0, 0, w/2, h/2, fill="#000095"))
        star("rays", 4.5, 3, 2.25, white, 12)
        disk("sun", 4.5, 3, 1.15, white)
    elif code == "MO":
        bg = "#00785E"
        for i in range(5):
            a = (i - 2) * .61
            star(f"star {i}", 9 + 5*math.sin(a), 6.5 - 5*math.cos(a), 1 if i == 2 else .65, gold)
        path("lotus", "M9 7 Q6.5 5.4 9 3 Q11.5 5.4 9 7 Z "
             "M8.5 7 Q5 7 4.8 4.9 Q7.2 4.9 8.5 7 Z M9.5 7 Q13 7 13.2 4.9 Q10.8 4.9 9.5 7 Z", white)
        path("bridge", "M4.8 7.8 H13.2 M5.6 8.8 H12.4 M6.6 9.8 H11.4 M8 10.8 H10", white, .55)
    elif code == "EU":
        bg = "#003399"
        for i in range(12):
            a = math.tau * i / 12
            star(f"star {i+1}", 9 + 4*math.sin(a), 6 - 4*math.cos(a), .91, "#FFCC00")
    elif code == "US":
        bg = white
        for i in range(0, 13, 2):
            kids.append(rect(f"stripe {i}", 0, i*h/13, w, h/13, fill="#B22234"))
        kids.append(rect("canton", 0, 0, .42*w, 7*h/13, fill="#3C3B6E"))
        for row in range(9):
            for col in range(6 - row % 2):
                star(f"star {row}-{col}", .65 + 1.24*col + .62*(row%2), .54 + .67*row, .36, white)
    elif code == "JP":
        bg = white
        disk("sun", 9, 6, 3.6, "#BC002D")
    elif code == "SG":
        bg = white
        kids.append(rect("top", 0, 0, w, h/2, fill="#EF3340"))
        disk("moon", 4, 3, 2.2, white)
        disk("cutout", 5, 3, 2.12, "#EF3340")
        for i in range(5):
            a = math.tau * i / 5
            star(f"star {i}", 6 + 1.43*math.sin(a), 3 - 1.43*math.cos(a), .56, white)
    elif code == "KR":
        bg = white
        disk("red", 9, 6, 3, "#CD2E3A")
        path("blue", "M6.5 4.34 C5.4 6 8 7.7 9 6 C10 4.3 12.6 6 11.5 7.66 "
             "C9.3 11 4.3 7.66 6.5 4.34 Z", "#0047A0")
        for i, (cx, cy, sign, broken) in enumerate(((4, 2.8, -1, ()), (14, 2.8, 1, (0, 2)),
                                                   (4, 9.2, 1, (1,)), (14, 9.2, -1, (0, 1, 2)))):
            for j in range(3):
                a, b = cx + (j-1)*.9, cy - sign*(j-1)*.6
                bar = f"M{a-1} {b-sign*1.5} L{a+1} {b+sign*1.5}"
                if j in broken:
                    bar = f"M{a-1} {b-sign*1.5} L{a-.2} {b-sign*.3} M{a+.2} {b+sign*.3} L{a+1} {b+sign*1.5}"
                path(f"trigram {i}-{j}", bar, "#111111", .57)
    elif code in ("GB", "AU"):
        bg = navy
        if code == "GB":
            union_jack(w, h)
        else:
            union_jack(w/2, h/2)
            star("Commonwealth", 4.5, 9, 1.8, white, 7)
            for i, (a, b) in enumerate(((13.5, 2), (11, 5.2), (16, 4.5), (14.8, 6.8), (13.5, 9.6))):
                star(f"Southern Cross {i}", a, b, .6 if i == 3 else 1, white, 5 if i == 3 else 7)
    elif code == "CA":
        bg = white
        for edge in (0, .75):
            kids.append(rect("bar", edge*w, 0, w/4, h, fill="#D80621"))
        path("maple leaf", "M9 1 L10 3 L11 2.4 L10.6 5 L12 4.1 L12.3 5.3 L13.4 5.1 L12.8 6.4 "
             "L13.3 6.8 L11 8.4 L11.4 9.2 L9.3 8.9 L9.3 11 L8.7 11 L8.7 8.9 L6.6 9.2 "
             "L7 8.4 L4.7 6.8 L5.2 6.4 L4.6 5.1 L5.7 5.3 L6 4.1 L7.4 5 L7 2.4 L8 3 Z", "#D80621")
    elif code in ("DE", "NL", "FR"):
        bg, end = {"DE": ("#DD0000", ("#111111", "#FFCE00")),
                   "NL": (white, ("#AE1C28", "#21468B")),
                   "FR": (white, ("#002654", "#ED2939"))}[code]
        for i, color in enumerate(end):
            band = (i*2*w/3, 0, w/3, h) if code == "FR" else (0, i*2*h/3, w, h/3)
            kids.append(rect(f"band {i}", *band, fill=color))
    else:
        raise ValueError(f"Unknown flag: {code}")

    border = "rgba(255,255,255,0.20)" if t is DARK else "rgba(15,23,42,0.14)"
    kids.append(rect("edge", 0, 0, w, h, fill="none", stroke=border, sw=.65, r=2))
    return rect(f"{name}_{code}", x, y, w, h, fill=bg, r=2, children=kids)


def flag_filter_pill(name, code, label, x, y, active, t, h=30):
    bg = t["accent_soft"] if active else t["card"]
    fg = t["accent"] if active else t["sec"]
    bd = t["accent"] if active else t["card_b"]
    sw = 1.25 if active else 1.0
    wt = 600 if active else 500
    ty = round((h - 16) / 2.0, 1)
    if not code:
        tw = visual_width(label, 12)
        bw = tw + 22
        return rect(name, x, y, bw, h, fill=bg, stroke=bd, sw=sw, r=h / 2, children=[
            txt("t", label, 0, ty, size=12, color=fg, weight=wt, w=bw, align="center")
        ]), bw
    tw = visual_width(label, 12)
    bw = 31 + tw + 12
    return rect(name, x, y, bw, h, fill=bg, stroke=bd, sw=sw, r=h / 2, children=[
        flag_badge("fl", code, 10, (h - 12) / 2, t),
        txt("t", label, 33, ty, size=12, color=fg, weight=wt),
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


# ---------------------------------------------------------------------------
# Crisp Vector Icons (Zero Emojis)
# ---------------------------------------------------------------------------

def ic_brand_cclash(x, y, t, box_size=28, bg_override=None, fg_override=None):
    s = box_size / 20.0
    r = round(box_size * 0.28, 1)
    bg = bg_override or t["accent"]
    fg = fg_override or t["on_accent"]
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
    return rect("ic_brand", x, y, box_size, box_size, fill=bg, r=r, children=[
        vec("cat_body", 0, 0, body_p, fill=fg),
        vec("cat_tail", 0, 0, tail_p, fill="none", stroke=fg, sw=round(1.5 * s, 2)),
        circle("eye_l", round(7.6 * s, 2), round(7.6 * s, 2), round(2.0 * s, 2), fill=bg),
        circle("eye_r", round(12.4 * s, 2), round(7.6 * s, 2), round(2.0 * s, 2), fill=bg),
        vec("cat_mouth", 0, 0, mouth_p, fill="none", stroke=bg, sw=round(0.85 * s, 2)),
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


GROUP_PATHS = {
    "自动最快": "M9.2 1.8 L3.2 9 H7.4 L6.8 14.2 L12.8 7 H8.6 Z",
    "家宽住宅": "M1.7 7.2 L8 2 L14.3 7.2 M3.4 6 V13.5 H12.6 V6 M5.6 8.7 Q8 6.9 10.4 8.7 M7.4 10.6 H8.6",
    "流媒体": "M3 3 H13 Q14.5 3 14.5 4.5 V11.5 Q14.5 13 13 13 H3 Q1.5 13 1.5 11.5 V4.5 Q1.5 3 3 3 Z M6.8 5.9 L10.3 8 L6.8 10.1 Z",
    "游戏专线": "M5 4 H11 Q13 4 13.6 6.5 L14.6 11 Q14.8 14.4 11 10.5 H5 Q1.2 14.4 1.4 11 L2.4 6.5 Q3 4 5 4 Z M4 7.4 H6.6 M5.3 6.1 V8.7 M10 8 H10.1 M11.6 6.6 H11.7",
    "国际大模型": "M7 2 Q7.8 7.3 13 8 Q7.8 8.7 7 14 Q6.2 8.7 1 8 Q6.2 7.3 7 2 Z M12.4 1.8 V5.2 M10.7 3.5 H14.1",
    "IPLC 专线": "M6.6 5.1 L8.7 3 A3.1 3.1 0 0 1 13 7.3 L11 9.3 M9.4 10.9 L7.3 13 A3.1 3.1 0 0 1 3 8.7 L5 6.7 M5.9 10.1 L10.1 5.9",
    "故障转移": "M2 5 H14 L11 2 M14 11 H2 L5 14",
    "直连": "M2 8 H14 M9 3 L14 8 L9 13",
}


def group_icon(label, x, y, color):
    return ic_box(f"group_{label}", x, y, [vec("symbol", 0, 0, GROUP_PATHS[label], stroke=color, sw=1.35)])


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


def ic_search(x, y, c):
    return ic_box("ic_search", x, y, [
        circle("lens", 2.5, 2.5, 8.6, stroke=c, sw=1.35),
        vec("hdl", 0, 0, "M10.2 10.2 L13.6 13.6", stroke=c, sw=1.45),
    ])


def ic_stats(x, y, c):
    return ic_box("ic_stats", x, y, [
        vec("bars", 0, 0, "M2.4 13.2 H13.6 M4.6 13.2 V8.4 M8 13.2 V3.2 M11.4 13.2 V5.8", stroke=c, sw=1.35)
    ])


def ic_activity(x, y, c):
    return ic_box("ic_act", x, y, [
        vec("p", 0, 0, "M2.2 8.2 H5.0 L6.8 4.0 L9.2 12.2 L11.0 8.2 H13.8", stroke=c, sw=1.35)
    ])


def ic_dns(x, y, c):
    return ic_box("ic_dns", x, y, [
        rect("r1", 2.4, 3.0, 11.2, 4.2, fill="none", stroke=c, sw=1.25, r=1.4),
        rect("r2", 2.4, 8.8, 11.2, 4.2, fill="none", stroke=c, sw=1.25, r=1.4),
        circle("d1", 4.6, 4.5, 1.4, fill=c),
        circle("d2", 4.6, 10.3, 1.4, fill=c),
    ])


def ic_sliders(x, y, c):
    return ic_filter(x, y, c)


def ic_bt(x, y, c):
    return ic_box("ic_bt", x, y, [
        vec("b", 0, 0, "M5.2 5.2 L10.8 10.8 L8 13.4 V2.6 L10.8 5.2 L5.2 10.8", stroke=c, sw=1.3)
    ])


def ic_moon(x, y, c):
    return ic_box("ic_moon", x, y, [
        vec("m", 0, 0, "M11.6 10.2 A4.8 4.8 0 1 1 6.8 3.2 A3.9 3.9 0 0 0 11.6 10.2 Z", stroke=c, sw=1.3)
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


def icon_tile(name, x, y, icon_fn, fg, bg, size=32, r=9):
    off = (size - 16) // 2
    return rect(name, x, y, size, size, fill=bg, r=r, children=[icon_fn(off, off, fg)])


# ---------------------------------------------------------------------------
# Unified Serene Android v3 Shells
# ---------------------------------------------------------------------------

def _build_status_bar(t, vpn_active=True, bg_override=None, fg_override=None):
    fg = fg_override or t["text"]
    sec = fg_override or t["sec"]
    kids = [
        txt("clock", "09:41", 22, 7.5, size=11, color=fg, weight=600, family=FONT_UI),
        circle("camera_dot", 176, 10, 8, fill=fg, opacity=0.16 if t["name"] == "light" else 0.34),
        ic_status_wifi(294, 8, sec),
        ic_status_battery(316, 9, sec),
    ]
    if vpn_active:
        kids.insert(2, ic_status_vpn_key(274, 8, t["ok"]))
    return rect("Status_Bar_28px", 0, 0, PW, 28, fill=bg_override or t["titlebar"], children=kids)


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


def build_main_screen(name, ox, oy, t, active_tab, top_bar_children, body_children,
                      with_shadow=True, vpn_active=True, overlay_children=None):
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


def build_subpage_screen(name, ox, oy, t, title, right_txt, body_children,
                         with_shadow=True, vpn_active=True, overlay_children=None):
    status_bar = _build_status_bar(t, vpn_active=vpn_active)
    tb_kids = [
        hline("tb_div", 0, 49, PW, t["div"]),
        rect("btn_back", 10, 9, 32, 32, fill="none", r=10, children=[ic_arrow_left(8, 8, t["text"])]),
        txt("page_title", title, 46, 14, size=16, color=t["text"], weight=700),
    ]
    if right_txt:
        tb_kids.append(txt("top_right", right_txt, PW - 18 - 80, 17, size=11.5, color=t["muted"],
                           weight=500, w=80, align="right"))
    top_bar = rect("Subpage_Top_Bar_50px", 0, 28, PW, 50, fill=t["titlebar"], children=tb_kids)
    body = rect("Body_Canvas", 0, 78, PW, PH - 78 - 16, fill=t["canvas"], children=body_children)
    bottom_dock = rect("Bottom_Gesture", 0, PH - 16, PW, 16, fill=t["canvas"], children=[
        rect("gesture_pill", 126, 5, 108, 4, fill=t["muted"], r=2, opacity=0.42),
    ])
    children = [status_bar, top_bar, body, bottom_dock]
    if overlay_children:
        children.extend(overlay_children)
    eff = shadow(t["shadow_lg"], dy=14, blur=36) if with_shadow else None
    return rect(name, ox, oy, PW, PH, fill=t["canvas"], stroke=t["bezel"], sw=1.5, r=32,
                effects=eff, children=children)


# ---------------------------------------------------------------------------
# ART-AND-01: Home Light, Idle & Dark (1320x880 — Exact Android v3 Calm Layout)
# ---------------------------------------------------------------------------

def _build_home_phone(name, ox, oy, t, connected=True):
    dk = (t["name"] == "dark")

    if connected:
        st_pill, rw = status_pill("status_running", "运行中", 0, 13,
                                  t["ok_bg"], t["ok"], t["ok_b"],
                                  size=11, px=9, h=24, r=12, weight=600, dot_color=t["ok"])
    else:
        st_pill, rw = status_pill("status_idle", "待机", 0, 13,
                                  t["subtle"], t["sec"], t["card_b"],
                                  size=11, px=9, h=24, r=12, weight=600, dot_color=t["muted"])
    st_pill["x"] = PW - 16 - rw
    top_kids = [
        ic_brand_cclash(16, 11, t, box_size=28),
        txt("brand", "cclash", 52, 13.5, size=16.5, color=t["text"], weight=700),
        st_pill,
    ]

    # Hero Connection Card (exact Android v3 geometry: x=16, y=14, w=328, h=336, r=22)
    hero_w = 328
    cx, cy = hero_w // 2, 92

    if connected:
        ring_fill = "#22C55E" if dk else "#16A34A"
        ring_out_op = 0.11 if dk else 0.08
        ring_mid_op = 0.20 if dk else 0.14
        btn_fill = "#22C55E" if dk else "#16A34A"
        btn_shadow = shadow("rgba(34, 197, 94, 0.34)" if dk else "rgba(22, 163, 74, 0.30)", dy=8, blur=24)
        hero_rings = [
            circle("pulse_outer", cx - 72, cy - 72, 144, fill=ring_fill, stroke=t["ok"], sw=1, opacity=ring_out_op),
            circle("pulse_mid", cx - 59, cy - 59, 118, fill=ring_fill, stroke=t["ok"], sw=1, opacity=ring_mid_op),
        ]
        status_line = "已连接 · 01:24:18"
        exit_lat = "38 ms"
        exit_lat_col = latency_color(38, t)
        dl_txt, ul_txt, cnt_txt = "↓ 4.8 MB/s", "↑ 312 KB/s", "14 连接"
        dl_col, ul_col, cnt_col = t["accent"], t["sec"], t["sec"]
    else:
        btn_fill = t["accent"]
        btn_shadow = shadow("rgba(37, 99, 235, 0.28)", dy=8, blur=22)
        hero_rings = [
            circle("idle_halo", cx - 62, cy - 62, 124, fill=t["accent_soft"], stroke=t["accent_b"], sw=1),
        ]
        status_line = "点击启动"
        exit_lat = "待测速"
        exit_lat_col = t["muted"]
        dl_txt, ul_txt, cnt_txt = "↓ 0 B/s", "↑ 0 B/s", "0 连接"
        dl_col, ul_col, cnt_col = t["muted"], t["muted"], t["muted"]

    exit_w = 190
    exit_pill = rect("Exit_Node_Pill", (hero_w - exit_w) // 2, 198, exit_w, 32,
                     fill=t["subtle"], stroke=t["div"], r=16, children=[
        flag_badge("exit", "HK", 12, 10, t),
        txt("node_nm", "中国香港 01", 37, 7.5, size=12.5, color=t["text"], weight=600),
        txt("separator", "·", 112, 7, size=13, color=t["sec"], weight=600),
        txt("lat", exit_lat, 122, 8, size=12, color=exit_lat_col, weight=600 if connected else 500),
        ic_chevron_right(164, 8, t["muted"]),
    ])

    mode_seg = segmented_capsule("Mode_Segment", 18, 244, hero_w - 36, 36,
                                 ["规则", "全局", "直连"], 0, t, size=11.5)

    hero_card = rect("Hero_Connection_Card", 16, 14, hero_w, 336,
                     fill=t["card"], stroke=t["card_b"], r=22,
                     effects=shadow(t["shadow"], dy=4, blur=16), children=[
        *hero_rings,
        circle("power_core", cx - 46, cy - 46, 92, fill=btn_fill, effects=btn_shadow),
        ic_power(cx - 17, cy - 17, "#FFFFFF", size=34, sw=2.8),
        txt("conn_status", status_line, 0, 170, size=14, color=t["text"], weight=700, w=hero_w, align="center"),
        exit_pill,
        mode_seg,
        hline("hero_div", 18, 294, hero_w - 36, t["div"]),
        txt("speed_dl", dl_txt, 18, 306, size=11.5, color=dl_col, weight=600 if connected else 500, family=FONT_UI),
        txt("speed_ul", ul_txt, 104, 306, size=11.5, color=ul_col, weight=500, family=FONT_UI),
        txt("conn_cnt", cnt_txt, hero_w - 18 - 18 - 62, 306, size=11.5, color=cnt_col,
            weight=500, w=60, align="right"),
        ic_chevron_right(hero_w - 32, 306, t["muted"]),
    ])

    sub_card = rect("Active_Sub_Card", 16, 364, hero_w, 64,
                    fill=t["card"], stroke=t["card_b"], r=16, clip=True, children=[
        icon_tile("sub_ic", 14, 15, ic_layers, t["accent"], t["accent_soft"], size=32, r=9),
        txt("sub_name", "Nebula Pro", 56, 13, size=13.5, color=t["text"], weight=600),
        txt("sub_meta", "36.2 / 100 GB · 42 节点", 56, 33, size=11, color=t["sec"]),
        ic_chevron_right(hero_w - 28, 23, t["muted"]),
        rect("quota_track", 0, 61, hero_w, 3, fill=t["subtle"]),
        rect("quota_fill", 0, 61, 119, 3, fill=t["accent"]),
    ])

    groups = [
        ("自动最快", "HK", "中国香港 01", 38),
        ("家宽住宅", "TW", "中国台湾 02", 62),
        ("流媒体", "JP", "日本东京 01", 83),
    ]
    rows = []
    for i, (label, code, node, ms) in enumerate(groups):
        parts = [
            group_icon(label, 14, 14, t["sec"]),
            txt("title", label, 39, 13, size=12.5, color=t["text"], weight=600),
            flag_badge("exit", code, 114, 16, t),
            txt("node", node, 139, 14, size=11.5, color=t["sec"]),
            ic_chevron_right(300, 14, t["muted"]),
        ]
        if connected:
            parts.append(txt("lat", f"{ms} ms", 228, 14, size=11.5, color=latency_color(ms, t),
                             weight=600, w=64, align="right"))
        if i:
            parts.append(hline("divider", 39, 0, 275, t["div"]))
        rows.append(rect(label, 0, i*44, hero_w, 44, children=parts))

    body_kids = [
        hero_card, sub_card,
        txt("sec_groups", "策略组", 20, 440, size=12.5, color=t["sec"], weight=600),
        rect("Policy_Groups", 16, 464, hero_w, 132, fill=t["card"], stroke=t["card_b"], r=16, children=rows),
    ]
    return build_main_screen(name, ox, oy, t, "首页", top_kids, body_kids,
                             with_shadow=True, vpn_active=connected)


def build_art_and_01(name, ox, oy):
    W, H = 1320, 880
    xs = (60, 480, 900)
    py = 76
    caps = ("已连接 · 浅色", "待机 · 浅色", "已连接 · 深色")
    kids = []
    for i, c in enumerate(caps):
        kids.append(txt(f"cap_{i}", c, xs[i], 38, size=13, color=LIGHT["sec"], weight=600, w=PW, align="center"))
    kids.extend([
        _build_home_phone("Home_Connected_Light", xs[0], py, LIGHT, connected=True),
        _build_home_phone("Home_Idle_Light", xs[1], py, LIGHT, connected=False),
        _build_home_phone("Home_Connected_Dark", xs[2], py, DARK, connected=True),
    ])
    return rect(name, ox, oy, W, H, fill=LIGHT["studio"], children=kids)


# ---------------------------------------------------------------------------
# ART-AND-02: Nodes Clean Light + Filter & Region Pin Sheet (900x880)
# ---------------------------------------------------------------------------

def _nodes_content_parts(t):
    top_kids = [
        txt("title", "节点", 18, 13.5, size=17, color=t["text"], weight=700),
        rect("btn_filter", 310, 8, 34, 34, fill=t["card"], stroke=t["card_b"], r=17,
             children=[ic_filter(9, 9, t["text"])]),
    ]
    # Keep complete editable rows in the two scrollable viewports, with whole items at each edge.
    chips = []
    gx = 0
    for label in ("自动最快", "国际大模型", "游戏专线", "家宽住宅", "流媒体", "IPLC 专线", "故障转移", "直连"):
        selected = gx == 0
        fg = t["on_accent"] if selected else t["sec"]
        bw = 50 + visual_width(label, 12)
        chips.append(rect(label, gx, 0, bw, 34, fill=t["accent"] if selected else t["card"],
                          stroke=None if selected else t["card_b"], r=17, children=[
            group_icon(label, 14, 9, fg),
            txt("label", label, 36, 8.5, size=12, color=fg, weight=600 if selected else 500),
        ]))
        gx += bw + 8
    tabs = rect("Group_Viewport", 16, 12, chips[3]["x"] - 8, 34, children=[
        rect("Group_Strip", 0, 0, gx-8, 34, children=chips)
    ])

    nodes = [
        ("HK", "中国香港 01", "VLESS", 38),
        ("TW", "中国台湾 02", "Trojan", 62),
        ("JP", "日本东京 01", "Hysteria2", 83),
        ("SG", "新加坡 01", "VLESS", 96),
        ("US", "美国西雅图 01", "Trojan", 186),
        ("EU", "欧盟 法兰克福", "VLESS", 238),
        ("GB", "英国伦敦 01", "SS", None),
        ("CN", "中国大陆 01", "VLESS", 42),
        ("MO", "中国澳门 01", "Trojan", 54),
        ("KR", "韩国首尔 01", "SS", 89),
        ("CA", "加拿大温哥华", "Trojan", 190),
        ("AU", "澳大利亚悉尼", "VLESS", 217),
        ("DE", "德国柏林", "SS", 248),
        ("FR", "法国巴黎", "Trojan", 264),
        ("NL", "荷兰阿姆斯特丹", "VLESS", 518),
    ]
    cards = []
    for i, (code, label, proto, ms) in enumerate(nodes):
        selected = i == 0
        parts = [
            flag_badge("flag", code, 15, 22, t, w=24, h=16),
            txt("node", label, 52, 10, size=13.5, color=t["accent"] if selected else t["text"], weight=600),
            txt("protocol", proto, 52, 33, size=11, color=t["sec"], family=FONT_MONO),
            txt("lat", "超时" if ms is None else f"{ms} ms", 248, 21.5, size=12,
                color=latency_color(ms, t), weight=600, w=64, align="right"),
        ]
        if selected:
            parts.append(ic_check(223, 22, t["accent"]))
        cards.append(rect(f"Node_{code}", 0, i*69, 328, 60,
                          fill=t["accent_soft"] if selected else t["card"],
                          stroke=t["accent"] if selected else t["card_b"], r=14, children=parts))
    viewport = rect("Nodes_Viewport", 16, 58, 328, 474, children=[
        rect("Nodes_List", 0, 0, 328, 69*len(cards)-9, children=cards)
    ])
    fab = rect("Speedtest_FAB", 250, 550, 94, 42, fill=t["accent"], r=21,
               effects=shadow("rgba(37,99,235,0.26)", dy=6, blur=16), children=[
        ic_bolt(17, 13, "#FFFFFF"),
        txt("t", "测速", 39, 12, size=13, color="#FFFFFF", weight=700),
    ])
    return top_kids, [tabs, viewport, fab]


def _build_nodes_filter_sheet(name, ox, oy, t):
    top_kids, body_kids = _nodes_content_parts(t)
    scrim = rect("Sheet_Scrim", 0, 0, PW, PH, fill="#0F172A", opacity=0.42)

    regions = [
        [(None, "全部"), ("HK", "中国香港"), ("TW", "中国台湾")],
        [("JP", "日本"), ("SG", "新加坡"), ("US", "美国"), ("EU", "欧盟")],
    ]
    reg_kids = []
    for row, items in enumerate(regions):
        rx = 20
        for code, label in items:
            pill, bw = flag_filter_pill(f"region_{label}", code, label, rx, 176 + row*44, code == "HK", t, h=34)
            reg_kids.append(pill)
            rx += bw + 9

    sheet_h, sw = 490, 320
    opts_card = rect("Sheet_Options", 20, 276, sw, 104, fill=t["canvas"], stroke=t["div"], r=14, children=[
        txt("opt_pin", "锁定地区", 14, 17, size=13, color=t["text"], weight=500),
        flag_badge("pin", "HK", 180, 20, t),
        txt("locked_region", "中国香港", 205, 18, size=11.5, color=t["sec"]),
        toggle_switch("sw_pin", 270, 16, True, t),
        hline("od", 14, 52, sw - 28, t["div"]),
        txt("opt_strict", "严格阻断", 14, 69, size=13, color=t["text"], weight=500),
        toggle_switch("sw_strict", 270, 68, False, t),
    ])

    sheet = rect("Filter_Bottom_Sheet", 0, PH - sheet_h, PW, sheet_h, fill=t["card"],
                 stroke=t["card_b"], r=24,
                 effects=shadow("rgba(15, 23, 42, 0.22)", dy=-8, blur=28), children=[
        rect("grabber", (PW - 40) // 2, 10, 40, 4, fill=t["muted"], r=2, opacity=0.45),
        txt("sh_title", "节点筛选", 20, 26, size=16, color=t["text"], weight=700),
        rect("btn_close", PW - 20 - 28, 22, 28, 28, fill=t["subtle"], r=14, children=[
            ic_close(6, 6, t["sec"])
        ]),
        txt("lbl_sort", "排序", 20, 72, size=12, color=t["sec"], weight=600),
        segmented_capsule("sort_seg", 20, 96, sw, 38, ["延迟", "名称"], 0, t, size=11.5, pill_radius=10),
        txt("lbl_reg", "地区", 20, 152, size=12, color=t["sec"], weight=600),
        *reg_kids,
        opts_card,
        rect("btn_done", 20, 404, sw, 44, fill=t["accent"], r=22,
             effects=shadow("rgba(37, 99, 235, 0.26)", dy=6, blur=16), children=[
            txt("t", "完成", 0, 13, size=13.5, color="#FFFFFF", weight=700, w=sw, align="center")
        ]),
        rect("gesture_pill", 126, sheet_h - 12, 108, 4, fill=t["muted"], r=2, opacity=0.42),
    ])

    return build_main_screen(name, ox, oy, t, "节点", top_kids, body_kids,
                             with_shadow=True, vpn_active=True, overlay_children=[scrim, sheet])


def build_art_and_02(name, ox, oy):
    W, H = 900, 880
    xs = (60, 480)
    py = 76
    t = LIGHT
    top_kids, body_kids = _nodes_content_parts(t)
    kids = [
        txt("cap_0", "节点", xs[0], 38, size=13, color=t["sec"], weight=600, w=PW, align="center"),
        txt("cap_1", "节点筛选", xs[1], 38, size=13, color=t["sec"], weight=600, w=PW, align="center"),
        build_main_screen("Nodes_Clean_Light", xs[0], py, t, "节点", top_kids, body_kids,
                          with_shadow=True, vpn_active=True),
        _build_nodes_filter_sheet("Nodes_Filter_Sheet_Light", xs[1], py, t),
    ]
    return rect(name, ox, oy, W, H, fill=t["studio"], children=kids)


# ---------------------------------------------------------------------------
# ART-AND-03: Settings Grouped Dark + Connections Action Sheet Dark (900x880)
# ---------------------------------------------------------------------------

def _build_settings_dark(name, ox, oy):
    t = DARK
    top_kids = [
        txt("title", "设置", 18, 13.5, size=17, color=t["text"], weight=700),
    ]
    cw = 328

    def row_std(rname, y, icon_fn, ic_fg, ic_bg, title, right_val, show_div=True, h=46):
        rkids = []
        if show_div:
            rkids.append(hline("d", 54, 0, cw - 68, t["div"]))
        rkids.append(icon_tile("ic", 14, (h - 28) // 2, icon_fn, ic_fg, ic_bg, size=28, r=8))
        rkids.append(txt("t", title, 52, (h - 17) // 2, size=13, color=t["text"], weight=500))
        if right_val:
            rkids.append(txt("v", right_val, 148, (h - 15) // 2, size=11.5, color=t["sec"],
                             w=146, align="right"))
        rkids.append(ic_chevron_right(cw - 26, (h - 16) // 2, t["muted"]))
        return rect(rname, 0, y, cw, h, fill="none", children=rkids)

    g1 = rect("Group_Core", 16, 30, cw, 138, fill=t["card"], stroke=t["card_b"], r=16, children=[
        row_std("r_sub", 0, ic_layers, t["accent"], t["accent_soft"], "订阅管理", "Nebula Pro · 42 节点", show_div=False),
        row_std("r_app", 46, ic_apps, t["accent"], t["accent_soft"], "分应用代理", "3 个直连", show_div=True),
        row_std("r_rul", 92, ic_rules, t["ok"], t["ok_bg"], "分流规则", "28 组内置", show_div=True),
    ])

    app_seg = segmented_capsule("appearance_seg", cw - 14 - 166, 9, 166, 30,
                                ["浅色", "深色", "自动"], 1, t, size=10.5, pill_radius=8)
    row_appear = rect("r_appear", 0, 0, cw, 48, fill="none", children=[
        icon_tile("ic", 14, 10, ic_palette, t["accent"], t["accent_soft"], size=28, r=8),
        txt("t", "外观", 52, 15.5, size=13, color=t["text"], weight=500),
        app_seg,
    ])
    g2 = rect("Group_Appearance", 16, 202, cw, 94, fill=t["card"], stroke=t["card_b"], r=16, children=[
        row_appear,
        row_std("r_lang", 48, ic_nodes, t["accent"], t["accent_soft"], "语言", "简体中文", show_div=True, h=46),
    ])

    g3 = rect("Group_Tools", 16, 330, cw, 184, fill=t["card"], stroke=t["card_b"], r=16, children=[
        row_std("r_conn", 0, ic_stats, t["accent"], t["accent_soft"], "实时连接", "14 个", show_div=False),
        row_std("r_diag", 46, ic_activity, t["ok"], t["ok_bg"], "网络诊断", "", show_div=True),
        row_std("r_net", 92, ic_dns, t["sec"], t["subtle"], "配置同步", "WebDAV", show_div=True),
        row_std("r_adv", 138, ic_sliders, t["sec"], t["subtle"], "高级设置", "", show_div=True),
    ])

    body_kids = [
        txt("sec1", "核心管理", 20, 10, size=12, color=t["sec"], weight=600),
        g1,
        txt("sec2", "个性化", 20, 182, size=12, color=t["sec"], weight=600),
        g2,
        txt("sec3", "工具", 20, 310, size=12, color=t["sec"], weight=600),
        g3,
        txt("ver_footer", "cclash v0.2.4 · Mihomo v1.19.36", 0, 548, size=11.5, color=t["sec"],
            w=PW, align="center"),
    ]
    return build_main_screen(name, ox, oy, t, "设置", top_kids, body_kids,
                             with_shadow=True, vpn_active=True)


def _build_connections_sheet_dark(name, ox, oy):
    t = DARK
    cw = 328

    rows_data = [
        ("GameViewer", "remote.gameviewer.cn:443", "游戏专线", 38),
        ("Claude", "api.anthropic.com:443", "国际大模型", 142),
        ("Chrome", "github.com:443", "IPLC 专线", 72),
        ("Outlook", "outlook.office.com:443", "故障转移", 247),
        ("微信", "szshort.weixin.qq.com:443", "直连", 18),
    ]
    conn_cards = []
    cy = 14
    for idx, (app_nm, host, out_lbl, ms) in enumerate(rows_data):
        sel = idx == 0
        conn_cards.append(rect(f"Conn_{idx}", 16, cy, cw, 64,
                               fill=t["accent_soft"] if sel else t["card"],
                               stroke=t["accent"] if sel else t["card_b"],
                               sw=1.2 if sel else 1.0, r=14, children=[
            txt("app", app_nm, 16, 12, size=13.5, color=t["text"], weight=600),
            txt("host", host, 16, 34, size=11, color=t["sec"], family=FONT_MONO),
            group_icon(out_lbl, 291 - visual_width(out_lbl, 11.5), 13, t["sec"]),
            txt("out", out_lbl, cw - 16 - 104, 13, size=11.5, color=t["sec"], w=104, align="right"),
            txt("ms", f"{ms} ms", cw - 16 - 64, 34, size=11, color=latency_color(ms, t),
                weight=600, w=64, align="right"),
        ]))
        cy += 74

    scrim = rect("Sheet_Scrim", 0, 0, PW, PH, fill="#000000", opacity=0.27)

    # Only the destructive action uses a warning color.
    sheet_h = 286

    def ic_copy(x, y, c):
        return ic_box("ic_copy", x, y, [
            rect("front", 5.5, 5.5, 8, 8, stroke=c, sw=1.3, r=1.7),
            vec("back", 0, 0, "M3 10 H2 V3 Q2 2 3 2 H10 V3", stroke=c, sw=1.3),
        ])

    actions = [
        ("直连应用", ic_apps),
        ("直连域名", ic_nodes),
        ("复制目标", ic_copy),
        ("关闭连接", ic_power),
    ]
    act_rows = []
    for i, (label, icon) in enumerate(actions):
        color = t["danger"] if icon == ic_power else t["text"]
        symbol = icon(22, 16, color, size=16, sw=1.5) if icon == ic_power else icon(22, 16, t["sec"])
        act_rows.append(rect(label, 0, 76 + 48*i, PW, 48, children=[
            hline("divider", 20, 0, PW - 40, t["div"]),
            symbol,
            txt("label", label, 52, 14, size=14, color=color, weight=500),
        ]))

    sheet = rect("Conn_Action_Sheet", 0, PH - sheet_h, PW, sheet_h, fill=t["card"], stroke=t["card_b"], r=24,
                 effects=shadow("rgba(0, 0, 0, 0.50)", dy=-8, blur=28), children=[
        rect("grabber", (PW - 40) // 2, 10, 40, 4, fill=t["muted"], r=2, opacity=0.45),
        txt("sh_app", "GameViewer", 22, 26, size=15.5, color=t["text"], weight=700),
        txt("sh_host", "remote.gameviewer.cn:443", 22, 48, size=11, color=t["sec"], family=FONT_MONO),
        rect("btn_close", PW - 20 - 28, 24, 28, 28, fill=t["subtle"], r=14, children=[
            ic_close(6, 6, t["sec"])
        ]),
        *act_rows,
        rect("gesture_pill", 126, sheet_h - 12, 108, 4, fill=t["muted"], r=2, opacity=0.42),
    ])

    return build_subpage_screen(name, ox, oy, t, "连接", None, conn_cards,
                                with_shadow=True, vpn_active=True, overlay_children=[scrim, sheet])


def build_art_and_03(name, ox, oy):
    W, H = 900, 880
    xs = (60, 480)
    py = 76
    t = DARK
    kids = [
        txt("cap_0", "设置", xs[0], 38, size=13, color=t["sec"], weight=600, w=PW, align="center"),
        txt("cap_1", "连接", xs[1], 38, size=13, color=t["sec"], weight=600, w=PW, align="center"),
        _build_settings_dark("Settings_Grouped_Dark", xs[0], py),
        _build_connections_sheet_dark("Connections_Sheet_Dark", xs[1], py),
    ]
    return rect(name, ox, oy, W, H, fill=t["studio"], children=kids)


# ---------------------------------------------------------------------------
# ART-AND-04: QR Scan + Per-App Proxy + 2x1 Widget & QS Tile (1320x880)
# ---------------------------------------------------------------------------

def _vector_qr_target(x, y, size=154):
    cell = size / 21.0
    kids = [rect("qr_bg", 0, 0, size, size, fill="#FFFFFF", r=10)]

    def finder(fx, fy, tag):
        px, py_ = fx * cell, fy * cell
        return [
            rect(f"{tag}_o", px, py_, 7 * cell, 7 * cell, fill="#181A1F", r=2.5),
            rect(f"{tag}_m", px + cell, py_ + cell, 5 * cell, 5 * cell, fill="#FFFFFF", r=1.5),
            rect(f"{tag}_i", px + 2 * cell, py_ + 2 * cell, 3 * cell, 3 * cell, fill="#181A1F", r=1.0),
        ]

    kids.extend(finder(1, 1, "tl"))
    kids.extend(finder(13, 1, "tr"))
    kids.extend(finder(1, 13, "bl"))

    dots = [
        (9, 2), (10, 2), (9, 4), (11, 4), (9, 6), (10, 6),
        (2, 9), (4, 9), (6, 9), (8, 9), (10, 9), (12, 9), (14, 9), (16, 9), (18, 9),
        (3, 10), (7, 10), (11, 10), (15, 10), (17, 10),
        (2, 11), (5, 11), (9, 11), (13, 11), (18, 11),
        (9, 13), (11, 13), (13, 13), (15, 13), (18, 13),
        (10, 14), (14, 14), (16, 14),
        (9, 15), (12, 15), (15, 15), (17, 15), (18, 15),
        (10, 16), (13, 16), (16, 16),
        (9, 17), (11, 17), (14, 17), (18, 17),
        (10, 18), (12, 18), (15, 18), (17, 18),
        (13, 19), (16, 19), (18, 19),
    ]
    for idx, (gx, gy) in enumerate(dots):
        kids.append(rect(f"m_{idx}", round(gx * cell, 1), round(gy * cell, 1),
                         round(cell * 0.92, 1), round(cell * 0.92, 1), fill="#181A1F", r=1.0))

    kids.append(rect("ctr_pad", round(size / 2 - 14, 1), round(size / 2 - 14, 1), 28, 28, fill="#FFFFFF", r=7))
    kids.append(ic_brand_cclash(round(size / 2 - 11, 1), round(size / 2 - 11, 1), LIGHT, box_size=22))
    return rect("Vector_QR_Target", x, y, size, size, fill="none", clip=False, children=kids)


def _build_qr_scan_phone(name, ox, oy):
    t = LIGHT
    status_bar = _build_status_bar(t)
    top_bar = rect("Cam_Top_Bar", 0, 28, PW, 50, fill=t["titlebar"], children=[
        ic_arrow_left(18, 17, t["text"]),
        txt("title", "扫码导入", 46, 14, size=16, color=t["text"], weight=700),
        hline("divider", 0, 49, PW, t["div"]),
    ])
    modes = segmented_capsule("QR_Source", 16, 94, 328, 38, ["订阅二维码", "电脑局域网传输码"], 0, t,
                              size=12, pill_radius=12)
    vf_x, vf_y, vf_s = 68, 242, 224
    br_len = 26
    brackets = [
        vec("b_tl", vf_x, vf_y, f"M0 {br_len} V6 Q0 0 6 0 H{br_len}", stroke="#3B82F6", sw=3.2),
        vec("b_tr", vf_x + vf_s - br_len, vf_y, f"M0 0 H{br_len-6} Q{br_len} 0 {br_len} 6 V{br_len}", stroke="#3B82F6", sw=3.2),
        vec("b_bl", vf_x, vf_y + vf_s - br_len, f"M0 0 V{br_len-6} Q0 {br_len} 6 {br_len} H{br_len}", stroke="#3B82F6", sw=3.2),
        vec("b_br", vf_x + vf_s - br_len, vf_y + vf_s - br_len,
            f"M{br_len} 0 V{br_len-6} Q{br_len} {br_len} {br_len-6} {br_len} H0", stroke="#3B82F6", sw=3.2),
    ]

    laser = rect("laser_line", vf_x + 14, vf_y + 83, vf_s - 28, 2, fill="#60A5FA", opacity=0.85, r=1)

    album_btn = rect("btn_album", 109, 642, 142, 42, fill=t["card"], stroke=t["card_b"], r=21, children=[
        rect("photo", 20, 14, 16, 14, stroke=t["accent"], sw=1.4, r=3),
        circle("sun", 23, 17, 3, fill=t["accent"]),
        vec("hill", 21, 19, "M0 7 L4 4 L7 6 L10 2 L14 6", stroke=t["accent"], sw=1.2),
        txt("t", "从相册选择", 47, 12, size=13, color=t["accent"], weight=600),
    ])
    return rect(name, ox, oy, PW, PH, fill=t["canvas"], stroke=t["bezel"], sw=1.5, r=32,
                effects=shadow(t["shadow_lg"], dy=14, blur=36), children=[
        status_bar, top_bar, modes,
        rect("Camera_Preview", 16, 150, 328, 408, fill="#222B3C", r=22),
        rect("vf_box", vf_x, vf_y, vf_s, vf_s, fill="#303C50", r=16),
        _vector_qr_target(vf_x + 35, vf_y + 35, size=154),
        *brackets, laser, album_btn,
        rect("gesture_pill", 126, PH - 12, 108, 4, fill=t["muted"], r=2, opacity=0.45),
    ])


def _app_vector_icon(name, kind, x, y, size=34):
    if kind == "uu":
        return rect(name, x, y, size, size, fill="#EFF5FF", stroke="#DBEAFE", r=9, children=[
            rect("scr", 6.5, 7.5, 21, 14, fill="none", stroke="#2563EB", sw=1.5, r=3),
            vec("stand", 0, 0, "M13 25.5 H21 M17 21.5 V25.5", stroke="#2563EB", sw=1.5),
            txt("u", "UU", 0, 9.5, size=8, color="#2563EB", weight=700, family=FONT_MONO, w=size, align="center"),
        ])
    if kind == "cmb":
        return rect(name, x, y, size, size, fill="#FEF2F2", stroke="#FEE2E2", r=9, children=[
            vec("roof", 0, 0, "M8.5 14 L17 9 L25.5 14", stroke="#DC2626", sw=1.5),
            vec("cols", 0, 0, "M11.5 15 V22.5 M17 15 V22.5 M22.5 15 V22.5 M9 24 H25", stroke="#DC2626", sw=1.4),
        ])
    if kind == "wechat":
        return rect(name, x, y, size, size, fill="#ECFDF3", stroke="#DCFCE7", r=9, children=[
            circle("b1", 7.5, 8.5, 13, fill="#16A34A"),
            circle("b2", 15, 14, 11, fill="#22C55E", stroke="#ECFDF3", sw=1.3),
            circle("e1", 11.5, 13, 1.8, fill="#FFFFFF"),
            circle("e2", 15.5, 13, 1.8, fill="#FFFFFF"),
        ])
    return rect(name, x, y, size, size, fill="#FFFBEB", stroke="#FEF3C7", r=9, children=[
        circle("ring", 7.5, 7.5, 19, fill="none", stroke="#F59E0B", sw=2.4),
        vec("arc1", 7.5, 7.5, "M9.5 0 A9.5 9.5 0 0 1 18 5.8", stroke="#EF4444", sw=2.4),
        vec("arc2", 7.5, 7.5, "M1.8 14.2 A9.5 9.5 0 0 1 1 4.8", stroke="#16A34A", sw=2.4),
        circle("core", 12.8, 12.8, 8.4, fill="#2563EB", stroke="#FFFFFF", sw=1.6),
    ])


def _build_perapp_phone(name, ox, oy):
    t = LIGHT
    cw = 328

    mode_seg = segmented_capsule("Mode_Seg", 16, 14, cw, 36, ["所选应用直连", "仅代理所选应用"], 0, t, size=11.5, pill_radius=10)

    preset_row = rect("Preset_Switch", 16, 62, cw, 52, fill=t["card"], stroke=t["card_b"], r=14, children=[
        txt("t", "银行、远控应用直连", 16, 17, size=13, color=t["text"], weight=600),
        toggle_switch("sw_preset", cw - 16 - 36, 16, True, t),
    ])

    search_box = rect("Search_App", 16, 126, cw, 40, fill=t["card"], stroke=t["card_b"], r=12, children=[
        ic_search(12, 12, t["muted"]),
        txt("ph", "搜索应用", 36, 11.5, size=12, color=t["muted"]),
    ])

    apps = [
        ("uu", "UU 远程", "com.netease.uu.remote", True),
        ("cmb", "招商银行", "com.cmbchina.pb", True),
        ("wechat", "微信", "com.tencent.mm", True),
        ("chrome", "Chrome", "com.android.chrome", False),
    ]
    app_rows = []
    for idx, (kind, nm, pkg, on) in enumerate(apps):
        ry = idx * 66
        rkids = []
        if idx > 0:
            rkids.append(hline("d", 60, 0, cw - 74, t["div"]))
        rkids.append(_app_vector_icon(f"ic_{kind}", kind, 14, 16, size=34))
        rkids.append(txt("nm", nm, 58, 14, size=13.5, color=t["text"], weight=600))
        rkids.append(txt("pkg", pkg, 58, 36, size=11, color=t["sec"], family=FONT_MONO))
        rkids.append(toggle_switch(f"sw_{idx}", cw - 16 - 36, 23, on, t))
        app_rows.append(rect(f"App_{kind}", 0, ry, cw, 66, fill="none", children=rkids))

    app_card = rect("App_List_Card", 16, 178, cw, 264, fill=t["card"], stroke=t["card_b"], r=16, children=app_rows)

    return build_subpage_screen(name, ox, oy, t, "分应用代理", None,
                                [mode_seg, preset_row, search_box, app_card],
                                with_shadow=True, vpn_active=True)


def _build_widget_qstile_phone(name, ox, oy):
    t = LIGHT
    wall_bg = "#E2EAF5"
    status_bar = _build_status_bar(t, vpn_active=True, bg_override=wall_bg, fg_override="#181A1F")

    wall_decor = [
        circle("w_orb1", -60, 280, 260, fill="#D2E0F5", opacity=0.55),
        circle("w_orb2", 180, 420, 240, fill="#F1F6FD", opacity=0.75),
    ]

    # Quiet Quick Settings Tile Shade
    qs_w = 328
    def qs_tile(tname, x, y, icon_node, title, sub, active=False, accent_solid=False):
        if accent_solid:
            bg, bd, fg, sfg = t["accent"], t["accent"], "#FFFFFF", "#DBEAFE"
        elif active:
            bg, bd, fg, sfg = "#E6EEFC", "#D0E0FA", "#1E3A8A", "#4A6FB5"
        else:
            bg, bd, fg, sfg = "#F1F3F7", "#E4E7EC", "#334155", "#64748B"
        return rect(tname, x, y, 146, 58, fill=bg, stroke=bd, r=16, children=[
            icon_node,
            txt("t", title, 44, 12, size=12, color=fg, weight=700),
            *([flag_badge("qs_flag", "HK", 44, 33, t, w=15, h=10)] if accent_solid else []),
            txt("s", sub, 64 if accent_solid else 44, 30.5, size=10.5, color=sfg),
        ])

    qs_shade = rect("QS_Shade", 16, 44, qs_w, 194, fill="#FAFBFD", stroke="#D5DFEC", r=22,
                    effects=shadow("rgba(15, 23, 42, 0.12)", dy=8, blur=24), children=[
        txt("qs_dt", "12 月 28 日", 16, 14, size=11.5, color=t["sec"], weight=600),
        qs_tile("qs_cclash", 14, 40,
                ic_brand_cclash(10, 16, t, box_size=26, bg_override="#FFFFFF", fg_override=t["accent"]),
                "cclash", "中国香港 01", accent_solid=True),
        qs_tile("qs_wifi", 168, 40,
                rect("wi_ic", 10, 16, 26, 26, fill="#FFFFFF", r=13, children=[ic_status_wifi(6, 6, "#2563EB")]),
                "WLAN", "Studio-5G", active=True),
        qs_tile("qs_bt", 14, 108,
                rect("bt_ic", 10, 16, 26, 26, fill="#FFFFFF", r=13, children=[ic_bt(5, 5, "#475569")]),
                "蓝牙", "已开启"),
        qs_tile("qs_dnd", 168, 108,
                rect("dn_ic", 10, 16, 26, 26, fill="#FFFFFF", r=13, children=[ic_moon(5, 5, "#475569")]),
                "勿扰模式", "关闭"),
        rect("qs_handle", (qs_w - 36) // 2, 180, 36, 3.5, fill="#CBD5E1", r=2),
    ])

    # Sleek 2x1 cclash Desktop Widget (x=16, y=276, w=328, h=104, r=22)
    w_cw = 328
    widget_2x1 = rect("Widget_2x1_cclash", 16, 276, w_cw, 104, fill="#FFFFFF", stroke="#DCE4F0", sw=1, r=22,
                      effects=shadow("rgba(15, 23, 42, 0.12)", dy=8, blur=22), children=[
        ic_brand_cclash(18, 18, t, box_size=30),
        txt("w_brand", "cclash", 56, 22, size=14.5, color=t["text"], weight=700),
        flag_badge("w_flag", "HK", 18, 63, t, w=18, h=13),
        txt("w_node", "中国香港 01", 43, 61, size=12.5, color=t["sec"], weight=500),
        txt("separator", "·", 116, 60.5, size=13, color=t["sec"]),
        txt("w_ms", "38 ms", 127, 61.5, size=12, color=latency_color(38, t), weight=600),
        circle("w_ring", w_cw - 18 - 64, 20, 64, fill=t["ok_solid"], opacity=0.14),
        circle("w_btn", w_cw - 18 - 56, 28, 48, fill=t["ok_solid"],
               effects=shadow("rgba(22, 163, 74, 0.28)", dy=5, blur=14)),
        ic_power(w_cw - 18 - 43, 41, "#FFFFFF", size=22, sw=2.2),
    ])

    # Minimal Android home icons + search + dock
    def os_app(aname, x, y, bg, icon_kids, label):
        return rect(aname, x, y, 64, 72, fill="none", clip=False, children=[
            rect("sq", 8, 0, 48, 48, fill=bg, r=14, effects=shadow("rgba(15,23,42,0.08)", dy=4, blur=10), children=icon_kids),
            txt("l", label, 0, 54, size=10.5, color="#334155", weight=500, w=64, align="center"),
        ])

    app_row = [
        os_app("a_cal", 26, 444, "#FFFFFF", [
            rect("t", 12, 12, 24, 24, fill="none", stroke="#2563EB", sw=1.8, r=5),
            hline("h", 12, 19, 24, "#2563EB"),
            txt("d", "28", 0, 21, size=10, color="#2563EB", weight=700, family=FONT_MONO, w=48, align="center"),
        ], "日历"),
        os_app("a_note", 106, 444, "#FFFBEB", [
            rect("n", 14, 11, 20, 26, fill="none", stroke="#D97706", sw=1.8, r=4),
            vec("ls", 0, 0, "M18 19 H30 M18 24 H27 M18 29 H25", stroke="#D97706", sw=1.5),
        ], "备忘录"),
        os_app("a_mail", 186, 444, "#EFF5FF", [
            rect("e", 11, 15, 26, 18, fill="none", stroke="#2563EB", sw=1.8, r=4),
            vec("v", 0, 0, "M12 17 L24 25 L36 17", stroke="#2563EB", sw=1.6),
        ], "邮件"),
        rect("a_cclash", 266, 444, 64, 72, fill="none", clip=False, children=[
            ic_brand_cclash(8, 0, t, box_size=48),
            txt("l", "cclash", 0, 54, size=10.5, color="#181A1F", weight=600, w=64, align="center"),
        ]),
    ]

    search_pill = rect("OS_Search", 24, 578, PW - 48, 42, fill="#FFFFFF", stroke="#DCE4F0", r=21, opacity=0.92, children=[
        ic_search(16, 13, "#64748B"),
        txt("t", "搜索", 42, 12, size=12, color="#64748B"),
    ])

    dock = rect("OS_Dock", 20, 654, PW - 40, 66, fill="rgba(255,255,255,0.74)", r=24, children=[
        rect("phone", 18, 11, 44, 44, fill="#ECFDF3", r=13, children=[
            vec("receiver", 0, 0, "M14 12 H18 L20 18 L17 21 Q19 25 23 27 L26 24 L32 26 V30 "
                "Q32 33 27 32 Q14 29 12 16 Q11 12 14 12 Z", stroke="#16A34A", sw=1.8)
        ]),
        rect("messages", 98, 11, 44, 44, fill="#EFF5FF", r=13, children=[
            vec("bubble", 0, 0, "M15 13 H29 Q33 13 33 17 V25 Q33 29 29 29 H21 L15 33 V29 "
                "Q11 29 11 25 V17 Q11 13 15 13 Z M17 19 H27 M17 23 H24", stroke="#2563EB", sw=1.7),
        ]),
        rect("browser", 178, 11, 44, 44, fill="#FFF7ED", r=13, children=[
            circle("rim", 11, 11, 22, stroke="#EA580C", sw=1.8),
            vec("compass", 0, 0, "M27.5 16.5 L24 24 L16.5 27.5 L20 20 Z", fill="#EA580C"),
        ]),
        rect("camera", 258, 11, 44, 44, fill="#F1F5F9", r=13, children=[
            vec("body", 0, 0, "M13 15 H17 L19 12 H25 L27 15 H31 Q34 15 34 18 V28 Q34 31 31 31 "
                "H13 Q10 31 10 28 V18 Q10 15 13 15 Z", stroke="#475569", sw=1.7),
            circle("lens", 17, 18, 10, stroke="#475569", sw=1.8),
        ]),
    ])

    return rect(name, ox, oy, PW, PH, fill=wall_bg, stroke=t["bezel"], sw=1.5, r=32,
                effects=shadow(t["shadow_lg"], dy=14, blur=36), children=[
        *wall_decor,
        status_bar,
        qs_shade,
        widget_2x1,
        *app_row,
        search_pill,
        dock,
        rect("gesture_pill", 126, PH - 12, 108, 4, fill="#475569", r=2, opacity=0.45),
    ])


def build_art_and_04(name, ox, oy):
    W, H = 1320, 880
    xs = (60, 480, 900)
    py = 76
    t = LIGHT
    caps = ("扫码导入", "分应用代理", "桌面小组件 · 快捷设置")
    kids = []
    for i, c in enumerate(caps):
        kids.append(txt(f"cap_{i}", c, xs[i], 38, size=13, color=t["sec"], weight=600, w=PW, align="center"))
    kids.extend([
        _build_qr_scan_phone("QR_Scan_Import", xs[0], py),
        _build_perapp_phone("PerApp_Proxy_Light", xs[1], py),
        _build_widget_qstile_phone("Widget_And_QSTile", xs[2], py),
    ])
    return rect(name, ox, oy, W, H, fill=t["studio"], children=kids)


# ---------------------------------------------------------------------------
# Automated Quality Gates (Clean Copy, Zero Emoji, Zero Bounds Overflow)
# ---------------------------------------------------------------------------

def text_nodes(node):
    if node["type"] == "text":
        yield node
    for child in node.get("children", []):
        yield from text_nodes(child)


def assert_no_emojis(node):
    for item in text_nodes(node):
        if EMOJI_RE.search(item["text"]):
            raise ValueError(f"Emoji in {item['name']}: {item['text']!r}")


def assert_china_prefix(node):
    bare = re.compile(r"(?<!中国)(?:香港|台湾|澳门|大陆)")
    for item in text_nodes(node):
        if bare.search(item["text"]):
            raise ValueError(f"Missing prefix in {item['name']}: {item['text']!r}")


def assert_clean_copy(node):
    for item in text_nodes(node):
        value = item["text"]
        if (not value.strip() or len(value) > 36 or "\n" in value or
                any(term.casefold() in value.casefold() for term in FORBIDDEN_COPY)):
            raise ValueError(f"Unexpected copy in {item['name']}: {value!r}")


def check_layout():
    """Check FigCraft's measured glyph boxes after font resolution and layout."""
    with zipfile.ZipFile(DOCUMENT) as archive:
        nodes = json.loads(archive.read("document.json"))["nodes"]
    labels = {}
    for node in nodes.values():
        if node["type"] != "text":
            continue
        frame = nodes[str(node["parent"])]
        label = node["characters"]
        left, top = node.get("transform", [0, 0])[-2:]
        right, bottom = left + node["width"], top + node["height"]
        if (left < 0 or top < 0 or right > frame["width"] + .1 or bottom > frame["height"] + .1
                or node["height"] > 1.7 * node["style"]["font_size"]):
            raise ValueError(f"Text overflow or wrap in {frame['name']}: {label!r}")
        siblings = labels.setdefault(frame["id"], [])
        for x1, y1, x2, y2, other in siblings:
            if left < x2 and right > x1 and top < y2 and bottom > y1:
                raise ValueError(f"Overlapping labels in {frame['name']}: {other!r}, {label!r}")
        siblings.append((left, top, right, bottom, label))
    print(f"check_layout() PASS ({sum(map(len, labels.values()))} text nodes)")


def save_document(cli, commands):
    """Send one atomic batch over stdio so the build needs no temporary script files."""
    args = [cli, "mcp", "--headless", "--automation-read-root", DESIGN_DIR,
            "--automation-write-root", DESIGN_DIR]
    with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8") as proc:
        def request(seq, method, params):
            msg = {"jsonrpc": "2.0", "method": method, "params": params}
            if seq is not None:
                msg["id"] = seq
            proc.stdin.write(json.dumps(msg, ensure_ascii=False) + "\n")
            proc.stdin.flush()
            if seq is None:
                return
            for line in proc.stdout:
                reply = json.loads(line)
                if reply.get("id") != seq:
                    continue
                if "error" in reply or reply["result"].get("isError"):
                    raise RuntimeError(f"FigCraft {method} failed: {reply}")
                return
            raise RuntimeError("FigCraft exited before replying")

        request(1, "initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                  "clientInfo": {"name": DOCUMENT.stem, "version": "4"}})
        request(None, "notifications/initialized", {})
        request(2, "tools/call", {"name": "batch", "arguments": {"commands": commands}})
        request(3, "tools/call", {"name": "save_file", "arguments": {"path": str(DOCUMENT)}})
    if proc.returncode:
        raise RuntimeError(f"FigCraft exited with {proc.returncode}")
    print(f"Saved {DOCUMENT.name} ({len(commands)} commands)")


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
        ("01 · 首页、节点", (
            (build_art_and_01("ART-AND-01_Home_Light_And_Dark", 0, 0), 1320 * 2, 880 * 2),
            (build_art_and_02("ART-AND-02_Nodes_And_Filter_Light", 1400, 0), 900 * 2, 880 * 2),
        )),
        ("02 · 设置、连接、系统", (
            (build_art_and_03("ART-AND-03_Settings_And_Connections_Dark", 0, 0), 900 * 2, 880 * 2),
            (build_art_and_04("ART-AND-04_QRScan_PerApp_Widget_Light", 980, 0), 1320 * 2, 880 * 2),
        )),
    )

    for gate in (assert_no_emojis, assert_clean_copy, assert_china_prefix):
        for _, items in pages:
            for frame, _, _ in items:
                gate(frame)
        print(f"{gate.__name__}() PASS")

    commands = [{"command": "file.rename", "params": {"name": DOCUMENT.stem}}]
    for idx, (page_name, items) in enumerate(pages):
        commands.extend([
            {"command": "page.add" if idx else "page.rename", "params": {"name": page_name}},
            {"command": "page.select", "params": {"index": idx}},
            {"command": "page.setBackground", "params": {"color": "#DCE3EE"}},
        ])
        for frame, _, _ in items:
            commands.append({"command": "node.create", "params": frame})
    commands.append({"command": "page.select", "params": {"index": 0}})

    save_document(cli_path, commands)
    check_layout()
    EXPORTS.mkdir(exist_ok=True)
    for page_name, items in pages:
        for frame, ew, eh in items:
            dst = EXPORTS / f"{frame['name']}.png"
            run_cli(cli_path, "export", DOCUMENT, "--page", page_name, "--node", frame["name"],
                    "--scale", 2, "--format", "png", "--out", dst)
            verify_png(dst, ew, eh)
            print(f"Exported: {dst.name} ({ew}x{eh}, {dst.stat().st_size} bytes)")

    print("\n=== figcraft-cli info ===")
    print(run_cli(cli_path, "info", DOCUMENT).strip())


if __name__ == "__main__":
    main()
