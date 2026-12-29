#!/usr/bin/env python3
"""Build the editable cclash desktop v2 document and its nine 2× previews."""

import json
import math
import re
import shutil
import struct
import subprocess
from pathlib import Path
from zipfile import ZipFile

DESIGN_DIR = Path(__file__).resolve().parent
DOCUMENT = DESIGN_DIR / "cclash_desktop_v2.figcraft"
EXPORTS = DESIGN_DIR / "exports-desktop-v2"
VERSION = "v0.2.4"
CORE = "Mihomo v1.19.36"

FONT_UI = "Segoe UI Variable"
FONT_CJK = "Microsoft YaHei UI"
FONT_MONO = "Consolas"

W, H = 1280, 820
SB_W = 196
TITLE_H = 38
PAGE_HDR_H = 48
CONTENT_W = W - SB_W             # 1084
CONTENT_H = H - TITLE_H          # 782
BODY_H = CONTENT_H - PAGE_HDR_H  # 734
PAD = 28
INNER_W = CONTENT_W - PAD * 2    # 1028

FORBIDDEN_PHRASES = [
    "为什么走这里", "立刻修复", "已吸收", "AES-256-GCM", "nameserver-policy",
    "默认未扫描", "显式授权", "按需单节点", "零后台", "崩溃网络自救",
    "自动跨备用订阅补位", "场景", "AI 办公", "游戏与远控", "排查应用",
    "兜底代理", "建议直连", "不经过任何第三方", "无需多步向导", "所有一键修复",
    "OVL-", "右键可按需", "固定地区",
    "日常", "阅后即焚", "双重接管", "已接管", "实网预检回滚", "敏感粘性锁区", "多订阅融合",
]


def resolve_figcraft_cli():
    root = Path(r"F:\Workspace\.codex-runs\tools\figcraft")
    cli = next(iter(sorted(root.rglob("figcraft-cli.exe"), reverse=True)), None)
    cli = cli or shutil.which("figcraft-cli.exe") or shutil.which("figcraft-cli")
    if not cli:
        raise FileNotFoundError(f"Cannot find figcraft-cli in {root} or PATH")
    return str(cli)


LIGHT = {
    "name": "light",
    "sidebar": "#F5F6F8",
    "titlebar": "#F5F6F8",
    "canvas": "#F9FAFC",
    "card": "#FFFFFF",
    "card_b": "#E4E7EC",
    "div": "#ECEEF2",
    "subtle": "#EEF0F4",
    "nav_active": "#E6E9EF",
    "text": "#181A1F",
    "sec": "#5A606D",
    "muted": "#747E90",
    "accent": "#2563EB",
    "accent_soft": "#EFF5FF",
    "accent_b": "#BFDBFE",
    "on_accent": "#FFFFFF",
    "ok": "#16A34A",
    "warn": "#D97706",
    "danger": "#DC2626",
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
    "div": "#222733",
    "subtle": "#232834",
    "nav_active": "#252B38",
    "text": "#F1F3F7",
    "sec": "#9AA1B0",
    "muted": "#858FA3",
    "accent": "#3B82F6",
    "accent_soft": "#192742",
    "accent_b": "#28457A",
    "on_accent": "#FFFFFF",
    "ok": "#4ADE80",
    "warn": "#FBBF24",
    "danger": "#F87171",
    "upload": "#818CF8",
    "switch_off": "#3A4252",
    "knob": "#F8FAFC",
    "shadow": "rgba(0, 0, 0, 0.36)",
    "shadow_lg": "rgba(0, 0, 0, 0.56)",
}


def latency(ms, t):
    if ms is None or ms > 500:
        return t["danger"]
    return t["ok"] if ms <= 200 else t["warn"]


def text_nodes(obj):
    if isinstance(obj, dict):
        if obj.get("type") == "text":
            yield obj
        for value in obj.values():
            yield from text_nodes(value)
    elif isinstance(obj, (list, tuple)):
        for item in obj:
            yield from text_nodes(item)


def check_text(obj, pattern, reason):
    for node in text_nodes(obj):
        value = node["text"] if "text" in node else node["characters"]
        if pattern.search(value):
            raise ValueError(f"{reason} in {node.get('name')}: {value!r}")


def assert_no_emojis(obj):
    check_text(obj, re.compile(r"[\U0001F000-\U0001FAFF\u2600-\u27BF\uFE00-\uFE0F"
                               r"\u200D\u20E3\u231A-\u231B\u23E9-\u23FA\u2B50\u2B55]"), "Emoji")


def assert_clean_copy(obj):
    check_text(obj, re.compile("|".join(map(re.escape, FORBIDDEN_PHRASES)), re.I), "Forbidden copy")


def assert_china_prefix(obj):
    check_text(obj, re.compile(r"(?<!中国)(?:香港|台湾|澳门|大陆)"), "Missing 中国 prefix")


# ---------------------------------------------------------------------------
# FigCraft Node Primitives
# ---------------------------------------------------------------------------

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
        "text": str(s),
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


def toggle_switch(name, x, y, on, t, active_color=None):
    track_col = (active_color or t["accent"]) if on else t["switch_off"]
    kx = 16 if on else 3
    return rect(name, x, y, 31, 17, fill=track_col, r=8.5, children=[
        circle("knob", kx, 2.5, 12, fill=t["knob"])
    ])


def segmented_control(name, x, y, options, active_idx, t, h=30, item_widths=None, item_w=54, size=12):
    pad = 3
    if item_widths is None:
        item_widths = [item_w] * len(options)
    total_w = sum(item_widths) + pad * 2
    kids = []
    cx = pad
    for i, (opt, iw) in enumerate(zip(options, item_widths)):
        is_act = (i == active_idx)
        ty = round((h - 6 - size * 1.32) / 2)
        kids.append(rect(f"seg_{i}", cx, pad, iw, h - pad * 2,
                         fill=t["card"] if is_act else "none",
                         stroke=t["card_b"] if is_act else None,
                         r=max(5, h // 4 - 1), children=[
            txt("t", opt, 0, ty, size=size, color=t["text"] if is_act else t["sec"],
                weight=600 if is_act else 400, w=iw, align="center")
        ]))
        cx += iw
    return rect(name, x, y, total_w, h, fill=t["subtle"], stroke=t["card_b"], r=max(7, h // 4 + 1), children=kids), total_w


def ic_box(name, x, y, children, size=16):
    return rect(name, x, y, size, size, fill="none", clip=False, children=children)


def _scale_svg_path(path: str, scale: float) -> str:
    return re.sub(
        r"-?\d+(?:\.\d+)?",
        lambda m: f"{float(m.group(0)) * scale:.2f}".rstrip("0").rstrip("."),
        path,
    )


def ic_brand_cat(x, y, t, box_size=26):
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


def ic_profiles(x, y, c):
    return ic_box("ic_profiles", x, y, [
        vec("layers", 0, 0, "M8 2.5 L14 5.5 L8 8.5 L2 5.5 Z M2 8.8 L8 11.8 L14 8.8 M2 11.8 L8 14.5 L14 11.8", stroke=c, sw=1.25)
    ])


def ic_rules(x, y, c):
    return ic_box("ic_rules", x, y, [
        vec("funnel", 0, 0, "M2.5 3.5 H13.5 L9.5 8.2 V12.5 L6.5 13.8 V8.2 Z", stroke=c, sw=1.25)
    ])


def ic_connections(x, y, c):
    return ic_box("ic_connections", x, y, [
        vec("arrows", 0, 0, "M3 5.5 H13 M10.2 2.8 L13 5.5 L10.2 8.2 M13 10.5 H3 M5.8 7.8 L3 10.5 L5.8 13.2",
            stroke=c, sw=1.35)
    ])


def ic_stats(x, y, c):
    return ic_box("ic_stats", x, y, [
        vec("bars", 0, 0, "M2.5 13 H13.5 M4.5 13 V8.5 M8 13 V4 M11.5 13 V6.5", stroke=c, sw=1.35)
    ])


def ic_diagnostics(x, y, c):
    return ic_box("ic_diagnostics", x, y, [
        vec("pulse", 0, 0, "M2 8.5 H4.8 L6.6 4 L9.4 12.2 L11.2 8.5 H14", stroke=c, sw=1.35)
    ])


def ic_logs(x, y, c):
    return ic_box("ic_logs", x, y, [
        rect("box", 2, 2.5, 12, 11, fill="none", stroke=c, sw=1.25, r=2),
        vec("lines", 0, 0, "M4.5 6 L6.8 8 L4.5 10 M8 10 H11.5", stroke=c, sw=1.25),
    ])


def ic_activity(x, y, c):
    return ic_box("ic_activity", x, y, [
        vec("pulse", 0, 0, "M1.8 8.5 H4.6 L6.6 3.5 L9.4 12.5 L11.4 8.5 H14.2", stroke=c, sw=1.35)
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


def ic_lock(x, y, c):
    return ic_box("ic_lock", x, y, [
        rect("b", 3.2, 7.2, 9.6, 6.4, fill="none", stroke=c, sw=1.25, r=1.8),
        vec("sh", 0, 0, "M5.4 7.2 V5.2 A2.6 2.6 0 0 1 10.6 5.2 V7.2", stroke=c, sw=1.25),
    ])


def ic_phone_qr(x, y, c):
    return ic_box("ic_phone_qr", x, y, [
        rect("ph", 4.2, 1.8, 7.6, 12.4, fill="none", stroke=c, sw=1.25, r=1.8),
        vec("bar", 0, 0, "M6.8 11.8 H9.2", stroke=c, sw=1.25),
        rect("q1", 6.2, 4.2, 1.6, 1.6, fill=c),
        rect("q2", 8.4, 4.2, 1.6, 1.6, fill=c),
        rect("q3", 6.2, 6.4, 1.6, 1.6, fill=c),
    ])


def ic_terminal(x, y, c):
    return ic_box("ic_term", x, y, [
        rect("box", 2, 2.5, 12, 11, fill="none", stroke=c, sw=1.25, r=2),
        vec("lines", 0, 0, "M4.6 6 L6.9 8 L4.6 10 M8.1 10 H11.4", stroke=c, sw=1.25),
    ])


def theme_icon(x, y, c, sun):
    if sun:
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


def ic_bolt(x, y, c):
    return ic_box("ic_bolt", x, y, [
        vec("z", 0, 0, "M9 2 L3.8 8.8 H8 L7 14 L12.2 7.2 H8 Z", stroke=c, sw=1.3)
    ])


def ic_refresh(x, y, c):
    return ic_box("ic_refresh", x, y, [
        vec("arc", 0, 0, "M12.8 8 A4.8 4.8 0 1 1 11.4 4.6", stroke=c, sw=1.3),
        vec("arr", 0, 0, "M11.6 2.5 V5.2 H8.9", stroke=c, sw=1.3),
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


def ic_plus(x, y, c):
    return ic_box("ic_plus", x, y, [
        vec("p", 0, 0, "M8 3.2 V12.8 M3.2 8 H12.8", stroke=c, sw=1.5)
    ])


def ic_folder(x, y, c):
    return ic_box("ic_folder", x, y, [
        vec("f", 0, 0, "M2.2 4.5 C2.2 3.7 2.8 3.1 3.6 3.1 H6.4 L7.7 4.6 H12.4 C13.2 4.6 13.8 5.2 13.8 6 V11.8 C13.8 12.6 13.2 13.2 12.4 13.2 H3.6 C2.8 13.2 2.2 12.6 2.2 11.8 Z", stroke=c, sw=1.25)
    ])


def ic_close(x, y, c):
    return ic_box("ic_close", x, y, [
        vec("x", 0, 0, "M4.5 4.5 L11.5 11.5 M11.5 4.5 L4.5 11.5", stroke=c, sw=1.35)
    ])


def ic_chevron_right(x, y, c):
    return ic_box("ic_chev_r", x, y, [
        vec("v", 0, 0, "M6.2 4.5 L9.8 8 L6.2 11.5", stroke=c, sw=1.35)
    ])


def ic_chevron_down(x, y, c):
    return ic_box("ic_chev_d", x, y, [
        vec("v", 0, 0, "M4.5 6.2 L8 9.8 L11.5 6.2", stroke=c, sw=1.35)
    ])


def ic_more_h(x, y, c):
    return ic_box("ic_more", x, y, [
        circle("d1", 3.2, 7, 2, fill=c),
        circle("d2", 7, 7, 2, fill=c),
        circle("d3", 10.8, 7, 2, fill=c),
    ])


def ic_pause(x, y, c):
    return ic_box("ic_pause", x, y, [
        vec("p", 0, 0, "M5.8 3.8 V12.2 M10.2 3.8 V12.2", stroke=c, sw=1.6)
    ])


def ic_sliders(x, y, c):
    return ic_box("ic_sliders", x, y, [
        vec("l", 0, 0, "M2.5 4.5 H13.5 M2.5 8 H13.5 M2.5 11.5 H13.5", stroke=c, sw=1.2),
        circle("k1", 4.5, 3.1, 2.8, fill=c),
        circle("k2", 9.5, 6.6, 2.8, fill=c),
        circle("k3", 6.0, 10.1, 2.8, fill=c),
    ])


def ic_sync(x, y, c):
    return ic_box("ic_sync", x, y, [
        vec("a1", 0, 0, "M12.6 6.8 A4.8 4.8 0 0 0 4.4 4.8 M4.4 2.4 V5.0 H7.0", stroke=c, sw=1.25),
        vec("a2", 0, 0, "M3.4 9.2 A4.8 4.8 0 0 0 11.6 11.2 M11.6 13.6 V11.0 H9.0", stroke=c, sw=1.25),
    ])


def build_sidebar_9item(t, active_nav):
    groups = [
        [("概览", ic_overview), ("节点", ic_nodes), ("订阅", ic_profiles)],
        [("规则", ic_rules), ("连接", ic_connections), ("统计", ic_stats)],
        [("诊断", ic_diagnostics), ("日志", ic_logs)],
    ]

    kids = [
        vline("sidebar_div", SB_W - 1, 0, H, t["div"]),
        ic_brand_cat(14, 15, t, box_size=26),
        txt("brand_title", "cclash", 48, 17, size=15.5, color=t["text"], weight=700, family=FONT_UI),
        txt("brand_ver", VERSION, 104, 20, size=11, color=t["muted"], weight=500, family=FONT_UI),
    ]

    def nav_row(label, icon_fn, y):
        is_act = (label == active_nav)
        rk = []
        if is_act:
            rk.append(rect("indicator", 0, 8, 3, 18, fill=t["accent"], r=1.5))
        ic_col = t["accent"] if is_act else t["muted"]
        txt_col = t["text"] if is_act else t["sec"]
        rk.extend([
            icon_fn(13, 9, ic_col),
            txt("lbl", label, 38, 8, size=13, color=txt_col, weight=600 if is_act else 400),
        ])
        return rect(f"nav_{label}", 10, y, SB_W - 20, 34,
                    fill=t["nav_active"] if is_act else "none", r=8, children=rk)

    y = 64
    for gi, group in enumerate(groups):
        if gi > 0:
            kids.append(hline(f"nav_sep_{gi}", 14, y + 3, SB_W - 28, t["div"]))
            y += 14
        for label, fn in group:
            kids.append(nav_row(label, fn, y))
            y += 38

    kids.append(hline("bottom_sep", 14, H - 96, SB_W - 28, t["div"]))
    kids.append(nav_row("设置", ic_settings, H - 86))

    kids.append(rect("endpoint_pill", 10, H - 42, SB_W - 20, 30, fill=t["subtle"], r=7, children=[
        circle("halo", 13, 9, 12, fill=t["ok"], opacity=0.22),
        circle("dot", 15.5, 11.5, 7, fill=t["ok"]),
        txt("port", ":7897", 35, 7, size=12, color=t["sec"], weight=500, family=FONT_UI),
    ]))

    return rect("Sidebar_196px", 0, 0, SB_W, H, fill=t["sidebar"], children=kids)


def build_titlebar(t, cw=CONTENT_W, sb_w=SB_W):
    cap_x = cw - 138
    kids = [
        hline("title_div", 0, TITLE_H - 1, cw, t["div"]),
        rect("btn_nav_back", 22, 7, 26, 24, fill="none", r=6, children=[
            vec("arr_l", 0, 0, "M16.5 12 H9.5 M12.8 8.7 L9.5 12 L12.8 15.3", stroke=t["sec"], sw=1.35)
        ]),
        rect("btn_nav_fwd", 52, 7, 26, 24, fill="none", r=6, opacity=0.36, children=[
            vec("arr_r", 0, 0, "M9.5 12 H16.5 M13.2 8.7 L16.5 12 L13.2 15.3", stroke=t["sec"], sw=1.35)
        ]),
        rect("btn_theme", cap_x - 36, 6, 28, 26, fill="none", r=6, children=[
            theme_icon(6, 5, t["sec"], sun=t is DARK)
        ]),
        rect("win_min", cap_x, 0, 46, TITLE_H, fill="none", children=[
            vec("m", 18, 19, "M0 0 H10", stroke=t["sec"], sw=1.25)
        ]),
        rect("win_max", cap_x + 46, 0, 46, TITLE_H, fill="none", children=[
            rect("sq", 18, 14, 10, 10, fill="none", stroke=t["sec"], sw=1.25, r=1.6)
        ]),
        rect("win_close", cap_x + 92, 0, 46, TITLE_H, fill="none", children=[
            vec("x", 18.5, 14.5, "M0 0 L9 9 M9 0 L0 9", stroke=t["sec"], sw=1.25)
        ]),
    ]
    return rect("Titlebar_38px", sb_w, 0, cw, TITLE_H, fill=t["titlebar"], children=kids)


def build_window(name, x, t, title, content_children, overlay_children=None):
    page_header = rect("Page_Header_48px", 0, 0, CONTENT_W, PAGE_HDR_H, fill=t["canvas"], children=[
        txt("page_heading", title, PAD, 11, size=20, color=t["text"], weight=700),
    ])
    body_canvas = rect("Body_Canvas", 0, PAGE_HDR_H, CONTENT_W, BODY_H, fill=t["canvas"], children=content_children)

    kids = [
        build_sidebar_9item(t, title),
        build_titlebar(t, cw=CONTENT_W, sb_w=SB_W),
        rect("Content_Canvas", SB_W, TITLE_H, CONTENT_W, CONTENT_H, fill=t["canvas"],
             children=[page_header, body_canvas]),
    ]
    if overlay_children:
        kids.extend(overlay_children)
    return rect(name, x, 0, W, H, fill=t["canvas"], stroke=t["card_b"], sw=1, r=10, children=kids)


REGIONS = {
    "CN": "中国大陆", "HK": "中国香港", "TW": "中国台湾", "MO": "中国澳门",
    "EU": "欧盟", "US": "美国", "JP": "日本", "SG": "新加坡",
    "KR": "韩国", "GB": "英国", "DE": "德国", "FR": "法国",
    "CA": "加拿大", "AU": "澳大利亚", "NL": "荷兰", "IN": "印度",
    "BR": "巴西", "AR": "阿根廷", "TR": "土耳其", "TH": "泰国",
    "VN": "越南", "MY": "马来西亚", "PH": "菲律宾", "ID": "印度尼西亚",
    "RU": "俄罗斯", "CH": "瑞士", "SE": "瑞典", "PL": "波兰",
    "IT": "意大利", "ES": "西班牙", "AE": "阿联酋",
}


def flag(code, x, y, t, width=24):
    """Rounded, editable flags on a 30 × 20 local grid. No bitmap layers."""
    scale = width / 30
    height = 20 * scale
    white, red, navy, gold = "#FFFFFF", "#DE2910", "#012169", "#FFCE00"
    kids = []

    def box(name, a, b, w, h, color):
        kids.append(rect(name, a*scale, b*scale, w*scale, h*scale, color))

    def disk(name, a, b, r, color):
        kids.append(circle(name, (a-r)*scale, (b-r)*scale, 2*r*scale, color))

    def shape(name, path, color):
        kids.append(vec(name, 0, 0, _scale_svg_path(path, scale), fill=color))

    def star(a, b, r, color=white, count=5, inner=.42):
        points = []
        for i in range(count * 2):
            theta = i * math.pi / count
            radius = r if i % 2 == 0 else r * inner
            points.append(f"{a+radius*math.sin(theta):.3f} {b-radius*math.cos(theta):.3f}")
        shape("Star", "M" + " L".join(points) + " Z", color)

    def bands(colors, vertical=False):
        n = len(colors)
        for i, color in enumerate(colors):
            if vertical:
                box("Band", i*30/n, 0, 30/n+.08, 20, color)
            else:
                box("Band", 0, i*20/n, 30, 20/n+.08, color)

    def union_jack(w, h):
        def cross(size, color):
            box("Cross", (w-size)/2, 0, size, h, color)
            box("Cross", 0, (h-size)/2, w, size, color)
        for d, color in ((h*.17, white), (h*.07, "#C8102E")):
            for start, end in ((0, h), (h, 0)):
                sign = 1 if start == 0 else -1
                shape("Saltire", f"M0 {start} H{d*w/h} L{w} {end-sign*d} V{end} "
                      f"H{w-d*w/h} L0 {start+sign*d} Z", color)
        cross(h*.33, white)
        cross(h*.19, "#C8102E")

    bg = white
    stripes = {
        "DE": ("#121212", "#DD0000", gold), "NL": ("#AE1C28", white, "#21468B"),
        "ID": ("#ED1C24", white), "PL": (white, "#DC143C"),
        "RU": (white, "#0039A6", "#D52B1E"), "TH": ("#A51931", white, "#2D2A4A", "#2D2A4A", white, "#A51931"),
        "AR": ("#75AADB", white, "#75AADB"), "IN": ("#FF9933", white, "#138808"),
        "AE": ("#009639", white, "#101010"),
    }
    if code in stripes:
        bands(stripes[code])
        if code == "AE":
            box("Hoist", 0, 0, 7.5, 20, "#EF3340")
        if code == "AR":
            star(15, 10, 2.9, "#ED9C02", 16, .63)
        if code == "IN":
            disk("Chakra", 15, 10, 2.8, navy)
            disk("Rim", 15, 10, 2.15, white)
            star(15, 10, 2.4, navy, 12, .35)
    elif code in ("FR", "IT"):
        bands(("#002395" if code == "FR" else "#009246", white, "#EF3340"), True)
    elif code == "CN":
        bg = red
        star(5, 5, 3.2, gold)
        for a, b in ((10, 2), (12, 4), (12, 7), (10, 9)):
            star(a, b, 1.48, gold)
    elif code == "HK":
        bg = red
        for i in range(5):
            angle = math.tau*i/5
            def point(a, b):
                return f"{15+a*math.cos(angle)-b*math.sin(angle):.3f} {10+a*math.sin(angle)+b*math.cos(angle):.3f}"
            shape("Bauhinia", f"M15 10 C{point(-3.2,-2)} {point(-2.3,-7)} {point(2,-7)} "
                  f"C{point(-.6,-5.4)} {point(4,-3.8)} 15 10 Z", white)
            disk("Pistil", 15+4*math.sin(angle), 10-4*math.cos(angle), .45, red)
    elif code == "TW":
        bg = "#FE0000"
        box("Canton", 0, 0, 15, 10, "#000095")
        star(7.5, 5, 3.9, white, 12, .55)
        disk("Rim", 7.5, 5, 2.35, "#000095")
        disk("Sun", 7.5, 5, 1.95, white)
    elif code == "MO":
        bg = "#00785E"
        shape("Lotus", "M15 13 Q10 10 15 6 Q20 10 15 13 M14 13 Q9 13 9 8 Q13 9 14 13 "
              "M16 13 Q21 13 21 8 Q17 9 16 13 M12 13 Q8 14 6 10 L9 11 Z M18 13 Q22 14 24 10 L21 11 Z", white)
        shape("Bridge", "M7 14 H23 L21 15 H9 Z M10 16 H20 L18 17 H12 Z", white)
        for a, b in ((8, 6), (11, 4), (15, 3), (19, 4), (22, 6)):
            star(a, b, 1.9 if a == 15 else 1.1, gold)
    elif code == "EU":
        bg = "#003399"
        for i in range(12):
            angle = i * math.tau / 12
            disk("Star", 15+6*math.cos(angle), 10+6*math.sin(angle), .94, "#FFCC00")
    elif code in ("US", "MY"):
        us = code == "US"
        bands((("#B22234" if us else "#CC0001"), white)*6 + (("#B22234",) if us else ("#CC0001", white)))
        box("Canton", 0, 0, 15, 140/13 if us else 11.43, "#3C3B6E" if us else "#010066")
        if us:
            for row in range(9):
                for col in range(6-row%2):
                    disk("Star", 1.25+col*2.5+(row%2)*1.25, 1.05+row*1.08, .46, white)
        else:
            disk("Crescent", 6, 5.7, 4.3, gold)
            disk("Cut", 7.4, 5.7, 3.7, "#010066")
            star(10, 5.7, 3.5, gold, 14, .52)
    elif code == "JP":
        disk("Sun", 15, 10, 6, "#BC002D")
    elif code == "SG":
        box("Top", 0, 0, 30, 10, "#EF3340")
        disk("Crescent", 6, 5, 4, white)
        disk("Cut", 7.6, 5, 3.7, "#EF3340")
        for i in range(5):
            angle = i * math.tau/5
            star(9+2.55*math.sin(angle), 5-2.55*math.cos(angle), .95)
    elif code == "KR":
        disk("Taegeuk", 15, 10, 5, "#CD2E3A")
        shape("Yin", "M10.85 7.2 C9.8 10 13.8 12 15 10 C16.8 7 21.1 10.4 19.15 12.8 "
              "C16 17.5 7.1 14 10.85 7.2 Z", "#0047A0")
        for a, b, sign, breaks in ((6, 4, 1, ()), (24, 4, -1, (0, 2)), (6, 16, -1, (1,)), (24, 16, 1, (0, 1, 2))):
            for j in range(3):
                u, v = a+(j-1)*1.35, b+sign*(j-1)*.9
                for lo, hi in ((-1, -.13), (.13, 1)) if j in breaks else ((-1, 1),):
                    path = f"M{u-1.5*lo:.2f} {v+sign*2.25*lo:.2f} L{u-1.5*hi:.2f} {v+sign*2.25*hi:.2f}"
                    kids.append(vec("Trigram", 0, 0, _scale_svg_path(path, scale), stroke="#111111", sw=scale))
    elif code in ("GB", "AU"):
        bg = navy
        if code == "GB":
            union_jack(30, 20)
        else:
            union_jack(15, 10)
            star(7.5, 15, 3, white, 7)
            for a, b in ((22, 4), (18, 9), (26, 8), (24, 11.5), (22, 16)):
                star(a, b, 1.6 if a != 24 else 1)
    elif code == "CA":
        box("Left", 0, 0, 7, 20, red)
        box("Right", 23, 0, 7, 20, red)
        shape("Maple", "M15 2 L17 6 18.6 5 18 9 21 7.8 20.6 10 22 10.7 18 14 18.6 15.4 "
              "15.5 15 15.5 18 14.5 18 14.5 15 11.4 15.4 12 14 8 10.7 9.4 10 9 7.8 12 9 11.4 5 13 6 Z", red)
    elif code == "BR":
        bg = "#009C3B"
        shape("Diamond", "M2 10 L15 2 28 10 15 18 Z", "#FFDF00")
        disk("Globe", 15, 10, 5, "#002776")
        shape("Band", "M10.2 8 Q15 7.6 19.6 11.7 L19 13 Q15 9 10 9.3 Z", white)
    elif code == "TR":
        bg = "#E30A17"
        disk("Crescent", 12, 10, 6, white)
        disk("Cut", 13.8, 10, 4.9, bg)
        star(19.4, 10, 3.1)
    elif code == "VN":
        bg = "#DA251D"
        star(15, 10, 6.8, "#FFFF00")
    elif code == "PH":
        bands(("#0038A8", "#CE1126"))
        shape("Triangle", "M0 0 L16 10 0 20 Z", white)
        star(5.5, 10, 3.6, "#F6B800", 8, .62)
        for a, b in ((2, 4), (2, 16), (12, 10)):
            star(a, b, 1.15, "#F6B800")
    elif code in ("CH", "SE"):
        if code == "CH":
            bg = "#DA291C"
            box("Cross", 13, 3.5, 4, 13, white)
            box("Cross", 8.5, 8, 13, 4, white)
        else:
            bg = "#006AA7"
            box("Cross", 9, 0, 4, 20, gold)
            box("Cross", 0, 8, 30, 4, gold)
    elif code == "ES":
        bg = "#AA151B"
        box("Stripe", 0, 5, 30, 10, "#F1BF00")
        shape("Arms", "M7 8 H12 V12 Q9.5 15 7 12 Z M7 7 L6.5 5.8 9.5 6.5 12.5 5.8 12 7 Z", bg)
        box("Pale", 9, 8, 1, 5, gold)
        for a in (5, 13):
            box("Pillar", a, 8, 1, 5, white)
    else:
        raise ValueError(f"Unknown flag {code}")

    border = "rgba(255,255,255,0.20)" if t is DARK else "rgba(15,23,42,0.15)"
    radius = round(width * .115, 2)
    kids.append(rect("Edge", 0, 0, width, height, "none", border, .7, radius))
    return rect(f"Flag/{code}", x, y, width, height, bg, r=radius, children=kids)


# All glyphs use the same 20-unit stroke grid in menus, lists and the library.
GLYPHS = {
    "auto": ("自动最快", "M11.5 1.8 L3.8 11 H9 L8.5 18.2 L16.5 8.4 H11 Z"),
    "fallback": ("故障转移", "M10 1.8 L17 4.6 V9 Q17 15 10 18.3 Q3 15 3 9 V4.6 Z "
                 "M6.7 7.6 H13.2 L11.5 5.9 M13.2 11.1 H6.7 L8.4 12.8"),
    "residential": ("家宽住宅", "M2 9 L10 2 18 9 M4 7.6 V17 H8 V12 H12 V17 H16 V7.6"),
    "iplc": ("IPLC 专线", "M2 6 H17 L13 2.5 M18 14 H3 L7 17.5"),
    "streaming": ("流媒体", "M4 3 H16 Q18 3 18 5 V13 Q18 15 16 15 H4 Q2 15 2 13 V5 Q2 3 4 3 Z "
                  "M8.4 6.3 L12.8 9 8.4 11.7 Z M7 18 H13"),
    "gaming": ("游戏专线", "M6 5 H14 C17 5 18 10 18.4 14 Q18.5 18 15.5 15.8 L13 13 H7 L4.5 15.8 "
               "Q1.5 18 1.6 14 C2 10 3 5 6 5 Z M5 9 H8 M6.5 7.5 V10.5 M12 9.8 H12.2 M14.3 8.1 H14.5"),
    "ai": ("国际大模型", "M10 1.8 Q11.2 8.8 18.2 10 Q11.2 11.2 10 18.2 Q8.8 11.2 1.8 10 Q8.8 8.8 10 1.8 Z"),
    "social": ("国际社交", "M6 3 H14 Q18 3 18 7 V11 Q18 15 14 15 H9 L4 18 V14.5 Q2 13.5 2 11 V7 Q2 3 6 3 Z M6 8 H14 M6 11 H11"),
    "dev": ("开发 / GitHub", "M5.5 5.8 L1.5 10 5.5 14.2 M14.5 5.8 L18.5 10 14.5 14.2 M12 3 L8 17"),
    "scholar": ("学术", "M10 5 Q6 2 2 3.5 V15 Q6 13.5 10 16.5 Q14 13.5 18 15 V3.5 Q14 2 10 5 V16.5"),
    "direct": ("直连", "M2.5 10 H17.5 M11.5 4 L17.5 10 11.5 16"),
    "adblock": ("广告拦截", "M10 1.8 L17 4.6 V9 Q17 15 10 18.3 Q3 15 3 9 V4.6 Z M4.8 13.8 L15.8 4.8"),
    "microsoft": ("Microsoft", "M3 3 H8.5 V8.5 H3 Z M11.5 3 H17 V8.5 H11.5 Z M3 11.5 H8.5 V17 H3 Z M11.5 11.5 H17 V17 H11.5 Z"),
    "apple": ("Apple", "M10 6.5 C3 2.7 1.5 10.5 5.8 16.5 Q7 18.4 10 17 Q13 18.4 14.5 16.4 L16.5 13 "
              "Q12 10.5 16 7 Q14 4.4 10 6.5 Z M10.5 4 Q11 1.8 13.5 1.8 Q13 4 10.5 4 Z"),
    "google": ("Google", "M15.4 4.5 A7.7 7.7 0 1 0 17.55 9.2 H10 V12 H14.2 A4.7 4.7 0 1 1 13.3 6.6 Z"),
    "final": ("兜底", "M18 10 A8 8 0 1 1 2 10 A8 8 0 1 1 18 10 Z M13.8 6.2 L11.5 11.5 6.2 13.8 8.5 8.5 Z"),
}


def glyph(key, x, y, color):
    return ic_box(f"Route/{key}", x, y, [vec(key, 0, 0, GLYPHS[key][1], stroke=color, sw=1.55)], 20)


def button(label, x, y, w, t, primary=False, h=34):
    return rect("Action/" + label, x, y, w, h, t["accent" if primary else "card"],
                None if primary else t["card_b"], r=8, children=[
        txt("Label", label, 0, (h-18)/2, 13, t["on_accent" if primary else "text"], 600, w=w, align="center")
    ])


def panel(name, x, y, w, h, t, kids, floating=False):
    return rect(name, x, y, w, h, "#202632" if floating and t is DARK else t["card"],
                "#394354" if floating and t is DARK else t["card_b"], r=12, children=kids,
                effects=shadow(t["shadow_lg"], 10, 28) if floating else None)


def context_menu(name, x, y, actions, selected=0):
    t = DARK
    rows = []
    for i, (label, icon) in enumerate(actions):
        color = t["danger"] if icon == ic_close else t["text"]
        rows.append(rect(label, 6, 6+i*36, 148, 36, "#303949" if i == selected else "none", r=7, children=[
            icon(11, 10, color if icon == ic_close else t["sec"]), txt("Label", label, 39, 9, 13, color)
        ]))
    return panel(name, x, y, 160, 120, t, rows, True)


def specimen(x):
    panels = []
    for i, t in enumerate((LIGHT, DARK)):
        ink, sec = t["text"], t["sec"]
        kids = [
            ic_brand_cat(34, 29, t, 30), txt("Brand", "cclash", 74, 29, 20, ink, 700),
            txt("Version", VERSION, 149, 37, 12, sec),
            theme_icon(537, 36, sec, sun=t is LIGHT), txt("Theme", "深色" if i else "浅色", 564, 34, 14, sec, 500),
            hline("Divider", 34, 84, 572, t["card_b"]),
            txt("Section", "地区", 34, 105, 17, ink, 700),
            hline("Divider", 34, 541, 572, t["card_b"]),
            txt("Section", "策略组", 34, 564, 17, ink, 700),
        ]
        for j, (code, label) in enumerate(REGIONS.items()):
            u, v = 34 + j%4*146, 149 + j//4*48
            kids.append(rect(f"Region/{code}", u, v, 140, 32, "none", children=[
                flag(code, 0, 6, t, 30), txt("Region", label, 42, 6, 14, ink, 500)
            ]))
        for j, (key, (label, _)) in enumerate(GLYPHS.items()):
            u, v = 34 + j%4*146, 604 + j//4*48
            kids.append(rect(f"Group/{key}", u, v, 140, 32, "none", children=[
                glyph(key, 4, 6, sec), txt("Group", label, 36, 6.5, 13.5, ink, 500)
            ]))
        panels.append(rect(t["name"], i*640, 0, 640, H, t["canvas"] if i else t["card"], children=kids))
    return rect("ART-WIN-09_Icons_And_Flags_LightDark", x, 0, W, H, children=panels)


def cold_start(x):
    t = LIGHT
    bar = build_titlebar(t, W, 0)
    bar["children"][1:3] = [
        ic_brand_cat(16, 7, t, 24), txt("Brand", "cclash", 48, 8, 15, t["text"], 700),
        txt("Version", VERSION, 102, 12, 11.5, t["muted"]),
    ]
    # Config cards and the cat share the same vector master as the window badge.
    illustration = rect("Import illustration", 46, 118, 460, 560, "none", children=[
        circle("Halo", 48, 82, 360, t["accent"], opacity=.045),
        circle("Orbit", 84, 118, 288, stroke=t["accent_b"], sw=1),
        circle("Point", 110, 169, 10, t["accent_b"]),
        circle("Point", 333, 343, 8, t["accent"]),
        rect("illus_card_back", 116, 204, 96, 68, fill=t["card"], stroke=t["accent_b"], r=10, children=[
            rect("l1", 14, 18, 44, 5, fill=t["accent_b"], r=2.5),
            rect("l2", 14, 31, 64, 5, fill=t["subtle"], r=2.5),
        ]),
        rect("illus_card_front", 138, 250, 102, 70, fill=t["card"], stroke=t["card_b"], r=10,
             effects=shadow(t["shadow"], dy=6, blur=16), children=[
            circle("d1", 14, 17, 7, fill=t["ok"]),
            rect("l1", 28, 18, 48, 5, fill=t["sec"], r=2.5),
            rect("l2", 14, 34, 68, 5, fill=t["subtle"], r=2.5),
            rect("l3", 14, 46, 48, 5, fill=t["subtle"], r=2.5),
        ]),
        vec("illus_arrow", 0, 0, "M 222 230 C 242 232, 248 250, 268 258 M 260 251 L 268 258 L 259 264",
            stroke=t["accent"], sw=1.8),
        rect("illus_cat_wrap", 276, 228, 64, 64, fill=t["card"], stroke=t["card_b"], r=16,
             effects=shadow(t["shadow"], dy=6, blur=18), children=[
            ic_brand_cat(8, 8, t, box_size=48),
        ]),
    ])
    kids = [
        bar, illustration, txt("Title", "导入订阅", 536, 192, 28, t["text"], 700),
        panel("Import link", 536, 258, 604, 144, t, [
            ic_profiles(24, 26, t["accent"]), txt("Label", "订阅链接", 51, 23, 15, t["text"], 600),
            rect("URL", 24, 70, 444, 42, t["canvas"], t["card_b"], r=7, children=[
                txt("Placeholder", "https://", 13, 12, 14, t["muted"], family=FONT_MONO),
                rect("Focus", 2, 40, 440, 2, t["accent"])
            ]),
            button("导入", 480, 70, 100, t, True, 42),
        ]),
        panel("Local permission", 536, 420, 604, 132, t, [
            ic_folder(24, 27, t["accent"]), txt("Label", "查找本机客户端", 51, 24, 15, t["text"], 600),
            txt("Scope", "仅读取 Clash 客户端默认目录中的配置", 24, 77, 13, t["sec"]),
            button("允许并查找", 462, 65, 118, t, h=40),
        ]),
        txt("Skip", "跳过", 1108, 584, 14, t["sec"]),
    ]
    return rect("ART-WIN-01_ColdStart_Light", x, 0, W, H, t["canvas"], children=kids)


def usage(t, width, fraction, y):
    return rect("Quota", 24, y, width, 6, t["subtle"], r=3, children=[
        rect("Used", 0, 0, round(width*fraction), 6, t["accent"], r=3)
    ])


def overview_body(t):
    ink, sec, blue = t["text"], t["sec"], t["accent"]
    hero = panel("Connection", PAD, 12, INNER_W, 72, t, [
        circle("Status_Halo", 20, 26, 20, fill=t["ok"], opacity=0.18),
        circle("Status_Dot", 25.5, 31.5, 9, fill=t["ok"]),
        flag("HK", 54, 17, t, width=21),
        txt("Exit", "中国香港 01", 83, 14, 15, ink, 600),
        txt("Sep", "·", 171, 14, 14, t["muted"], 500),
        txt("Latency", "38 ms", 183, 14.5, 13.5, latency(38, t), 600),
        ic_chevron_right(226, 16, t["muted"]),
        txt("Status", "系统代理已开启", 54, 40, 12.5, sec, 400),
        txt("Proxy", "系统代理", 608, 27, 13, sec, 500),
        toggle_switch("System", 670, 27.5, True, t),
        txt("TUN", "TUN", 723, 27, 13, sec, 500),
        toggle_switch("Tunnel", 759, 27.5, False, t),
        vline("Divider", 808, 24, 24, t["card_b"]),
        segmented_control("Mode", 826, 19, ["规则", "全局", "直连"], 0, t, 34, item_w=58, size=12.5)[0],
    ])
    curve = ("M24 176 C50 174 62 146 86 148 S119 165 145 148 S185 104 211 124 "
             "S239 163 271 151 S306 91 343 118 S393 151 416 136 S452 103 482 96")
    traffic = panel("Traffic", PAD, 102, 506, 224, t, [
        txt("Down", "下载", 24, 22, 13, sec), txt("Down rate", "4.82 MB/s", 24, 44, 22, blue, 600),
        txt("Up", "上传", 191, 22, 13, sec), txt("Up rate", "312 KB/s", 191, 46, 20, ink, 600),
        txt("Connections", "14 个连接", 398, 27, 13, sec), ic_chevron_right(469, 28, sec),
        *[hline("Grid", 24, h, 458, t["div"]) for h in (98, 146, 194)],
        vec("Download area", 0, 0, curve+" V194 H24 Z", blue, opacity=.09),
        vec("Download", 0, 0, curve, stroke=blue, sw=2),
        vec("Upload", 0, 0, "M24 188 C80 187 89 172 120 177 S167 185 189 179 S240 168 270 178 "
            "S318 186 350 178 S397 158 425 171 S464 177 482 170", stroke=t["upload"], sw=1.5),
        circle("Tip", 478, 92, 8, blue, t["card"], 1.5)
    ])
    profile = panel("Active subscription", 550, 102, 506, 224, t, [
        txt("Title", "当前订阅", 24, 22, 13, sec), ic_refresh(463, 24, sec),
        txt("Name", "Nebula Pro", 24, 48, 22, ink, 600),
        txt("Expiry", "24 天后到期", 361, 56, 13, sec, w=120, align="right"),
        hline("Divider", 24, 104, 458, t["div"]),
        txt("Usage", "已用流量", 24, 130, 13, sec),
        txt("Quota", "36.2 / 100 GB", 289, 127, 16, ink, 600, w=192, align="right"),
        usage(t, 458, .362, 174)
    ])
    kids = [hero, traffic, profile, txt("Routing", "策略组", PAD, 358, 17, ink, 700),
            ic_bolt(963, 362, sec), txt("Test", "全部测速", 988, 360, 13, sec)]
    groups = [
        ("auto", "HK", "中国香港 01", 38), ("residential", "HK", "中国香港 家宽", 52),
        ("ai", "US", "美国 03", 152), ("streaming", "SG", "新加坡 01", 61),
        ("gaming", "JP", "日本 02", 47), ("iplc", "TW", "中国台湾 01", 45),
    ]
    for i, (key, code, label, ms) in enumerate(groups):
        kids.append(panel(GLYPHS[key][0], PAD+i%3*348, 398+i//3*130, 332, 114, t, [
            glyph(key, 20, 20, sec), txt("Group", GLYPHS[key][0], 52, 19, 15, ink, 600),
            ic_chevron_right(295, 22, t["muted"]), flag(code, 20, 72, t),
            txt("Node", label, 54, 70, 14, sec),
            txt("Latency", f"{ms} ms", 220, 70, 14, latency(ms, t), 600, w=90, align="right")
        ]))
    return kids


def overview(x):
    return build_window("ART-WIN-02_Overview_Light", x, LIGHT, "概览", overview_body(LIGHT))


def nodes(x):
    t = DARK
    ink, sec, blue = t["text"], t["sec"], t["accent"]
    kids = [
        segmented_control("Mode", PAD, 10, ["规则", "全局", "直连"], 0, t, 36, item_w=61, size=13)[0],
        rect("Search", 612, 10, 250, 36, t["card"], t["card_b"], r=8, children=[
            ic_search(12, 10, sec), txt("Hint", "搜索节点", 38, 9, 13, sec)
        ]),
        button("测速", 974, 10, 82, t, True, 36),
        rect("Sort", 872, 10, 92, 36, t["card"], t["card_b"], r=8, children=[
            ic_sort_up(13, 10, sec), txt("Label", "延迟", 41, 9, 13, ink)
        ]),
        vline("Divider", 232, 74, 607, t["card_b"]),
    ]
    rail = []
    for i, key in enumerate(("selection", "auto", "residential", "streaming", "gaming", "ai", "iplc", "eu")):
        color = blue if not i else sec
        if key == "selection":
            label, icon = "节点选择", ic_nodes(16, 15, color)
        elif key == "eu":
            label, icon = "欧盟节点", flag("EU", 15, 17, t, 18)
        else:
            label, icon = GLYPHS[key][0], glyph(key, 14, 13, color)
        rail.append(rect(key, 0, i*53, 188, 46, t["nav_active"] if not i else "none", r=8, children=[
            icon, txt("Group", label, 48, 13, 14, ink if not i else sec, 600 if not i else 400)
        ]))
    kids.append(rect("Subscription groups", PAD, 69, 188, 424, "none", children=rail))
    u = 252
    for code in (None, "HK", "TW", "JP", "SG", "US", "EU"):
        label = REGIONS.get(code, "全部")
        width = 14*len(label) + (44 if code else 26)
        chip = [flag(code, 10, 11, t, 18)] if code else []
        chip.append(txt("Region", label, 34 if code else 13, 8, 13, sec if code else ink, 500))
        kids.append(rect("Filter/" + label, u, 75, width, 34,
                         t["card" if code else "accent_soft"], t["card_b" if code else "accent_b"], r=17, children=chip))
        u += width + 7
    kids.append(rect("Region lock", 925, 75, 131, 34, t["accent_soft"], t["accent_b"], r=17, children=[
        ic_lock(11, 9, blue), txt("Lock", "锁区: 日本", 35, 8, 13, ink, 500), ic_chevron_down(103, 9, sec)
    ]))
    entries = [
        ("HK", "01", 38), ("TW", "01", 45), ("JP", "03", 60),
        ("JP", "01", 47), ("SG", "01", 61), ("US", "02", 170),
        ("US", "03", 152), ("GB", "01", 218), ("EU", "01", 201),
        ("DE", "01", 200), ("HK", "家宽", 52), ("JP", "02", 53),
        ("SG", "02", 71), ("FR", "01", 500), ("US", "04", 506),
        ("TW", "02", 58), ("JP", "04", 69), ("DE", "02", None),
    ]
    for i, (code, suffix, ms) in enumerate(entries):
        selected = i == 3
        u, v = 252+i%3*272, 129+i//3*79
        label = REGIONS[code] + " " + suffix
        children = [
            flag(code, 15, 15, t), txt("Name", label, 50, 12, 14, ink, 600 if selected else 500),
            txt("Protocol", ("VLESS", "Trojan", "Hysteria2")[i%3], 15, 40, 12, sec),
            txt("Latency", f"{ms} ms" if ms is not None else "超时", 161, 38, 13, latency(ms, t), 600,
                w=83, align="right")
        ]
        if selected:
            children.append(vec("Selected", 226, 14, "M1 8 L5 12 14 3", stroke=blue, sw=2))
        kids.append(rect("Node/" + label, u, v, 260, 68, t["accent_soft" if selected else "card"],
                         blue if selected else t["card_b"], r=9, children=children))
    kids.extend([
        panel("Lock popover", 796, 119, 260, 159, t, [
            txt("Region", "锁区", 18, 19, 13, sec),
            rect("Selector", 18, 46, 224, 38, t["canvas"], t["card_b"], r=7, children=[
                flag("JP", 12, 11, t), txt("Selected", "日本", 48, 9, 14, ink), ic_chevron_down(196, 11, sec)
            ]),
            hline("Divider", 18, 100, 224, "#343C4B"), txt("Strict", "严格阻断", 18, 119, 13, ink),
            toggle_switch("Strict mode", 210, 119, True, t)
        ], True),
        context_menu("Node_Context_Menu", 612, 583, [("测速", ic_bolt), ("固定该节点", ic_lock), ("恢复自动", ic_refresh)], 1)
    ])
    return build_window("ART-WIN-03_Nodes_RegionLock_Dark", x, t, "节点", kids)


def build_vector_qr(name, x, y, box_size, t):
    """Inert design sample. Never embed a working subscription or pairing token."""
    n = 21
    pad = 16
    cell = (box_size - pad * 2) / n
    grid = [[0] * n for _ in range(n)]

    def put_finder(r0, c0):
        for r in range(7):
            for c in range(7):
                on = (r in (0, 6) or c in (0, 6) or (2 <= r <= 4 and 2 <= c <= 4))
                grid[r0 + r][c0 + c] = 1 if on else 0

    put_finder(0, 0)
    put_finder(0, n - 7)
    put_finder(n - 7, 0)

    for i in range(8, n - 8):
        grid[6][i] = 1 if i % 2 == 0 else 0
        grid[i][6] = 1 if i % 2 == 0 else 0

    def in_finder_zone(r, c):
        if (r < 8 and c < 8) or (r < 8 and c >= n - 8) or (r >= n - 8 and c < 8):
            return True
        if r == 6 or c == 6 or (8 <= r <= 12 and 8 <= c <= 12):
            return True
        return False

    for r in range(n):
        for c in range(n):
            if not in_finder_zone(r, c):
                v = ((r * 37 + c * 17 + (r ^ c) * 13 + r * c * 7) % 11)
                grid[r][c] = 1 if v in (0, 1, 3, 5, 7, 9) else 0

    kids = []
    for r in range(n):
        for c in range(n):
            if grid[r][c]:
                kids.append(rect(f"q_{r}_{c}",
                                 round(pad + c * cell, 2),
                                 round(pad + r * cell, 2),
                                 cell,
                                 cell,
                                 fill="#181A1F"))

    mid_box = 30
    mx = round((box_size - mid_box) / 2, 1)
    kids.append(rect("qr_logo", mx, mx, mid_box, mid_box, fill="#FFFFFF", r=7, children=[
        ic_brand_cat(4, 4, t, box_size=22),
    ]))
    return rect(name, x, y, box_size, box_size, fill="#FFFFFF", stroke=t["card_b"], sw=1, r=10, children=kids)


def profiles(x):
    t = LIGHT
    ink, sec = t["text"], t["sec"]
    kids = [
        rect("Transfer to phone", 824, 9, 36, 36, t["accent_soft"], t["accent_b"], r=8, children=[
            ic_phone_qr(10, 10, t["accent"])]),
        button("更新全部", 870, 9, 96, t, h=36), button("导入", 976, 9, 80, t, True, 36)
    ]
    for i, (name, expiry, quota, fraction) in enumerate((
        ("Nebula Pro", "24 天后到期", "36.2 / 100 GB", .362),
        ("Sakura Edge", "86 天后到期", "28 / 200 GB", .14)
    )):
        kids.append(panel(name, PAD+i*522, 65, 506, 177, t, [
            txt("Profile", name, 24, 22, 18, ink, 600),
            segmented_control("Role", 306, 20, ["主力", "备用"], i, t, 32, item_w=54, size=13)[0],
            ic_refresh(438, 28, sec), ic_more_h(470, 28, sec),
            txt("Expiry", expiry, 24, 76, 13, sec),
            txt("Usage", quota, 292, 74, 15, ink, 500, w=190, align="right"),
            usage(t, 458, fraction, 111),
            txt("Updated", ("12 分钟前更新", "45 分钟前更新")[i], 24, 135, 12, sec)
        ]))
    modal = panel("One-time LAN transfer", 375, 273, 334, 390, t, [
        txt("Title", "传到手机", 24, 21, 18, ink, 700), ic_close(294, 26, sec),
        hline("Separator", 22, 62, 290, t["div"]),
        build_vector_qr("QR · sample", 46, 81, 242, t),
        txt("Scope", "同一局域网 · 仅限一次", 24, 344, 13, sec),
        txt("Remaining", "02:48", 246, 343, 15, t["accent"], 600, FONT_MONO)
    ], True)
    return build_window("ART-WIN-04_Profiles_LanQR_Light", x, t, "订阅", kids+[modal])


def three_state_pack_pill(name, x, y, mode, t):
    """Compact 3-state pill: 关闭 | 直连 | 代理 (width=124, height=26)."""
    specs = [
        ("off", "关闭", 38),
        ("direct", "直连", 40),
        ("proxy", "代理", 40),
    ]
    pad = 3
    cx = pad
    kids = []
    for key, label, sw in specs:
        is_act = (key == mode)
        fill = "none"
        stroke = None
        fg = t["muted"]
        if is_act:
            if key == "off":
                fill, stroke, fg = t["card"], t["card_b"], t["text"]
            elif key == "direct":
                fill, fg = "#15803D", "#FFFFFF"
            else:
                fill, fg = t["accent"], "#FFFFFF"
        kids.append(rect(f"seg_{key}", cx, pad, sw, 20, fill=fill, stroke=stroke, r=4.5, children=[
            txt("lbl", label, 0, 2.5, size=11, color=fg, weight=600 if is_act else 400, w=sw, align="center")
        ]))
        cx += sw
    return rect(name, x, y, cx + pad, 26, fill=t["subtle"], stroke=t["card_b"], r=6.5, children=kids)


def rules(x):
    t = DARK
    ink, sec, muted = t["text"], t["sec"], t["muted"]

    # Toolbar (h=48, full Content width with bottom divider)
    rules_tabs, tabs_w = segmented_control(
        "Rules_Tabs", PAD, 9, ["自定义规则", "内置规则", "订阅规则"], 1, t,
        h=30, item_widths=[84, 76, 76], size=12
    )
    en_x = PAD + tabs_w + 12

    toolbar = rect("Rules_Toolbar_48px", 0, 0, CONTENT_W, 48, fill=t["canvas"], children=[
        rules_tabs,
        txt("Stage_Enable_Lbl", "启用", en_x, 16, size=12, color=sec, weight=500),
        toggle_switch("Stage_Enable_Sw", en_x + 32, 15.5, True, t),
        rect("Search", 598, 9, 172, 30, fill=t["card"], stroke=t["card_b"], r=7, children=[
            ic_search(10, 7, sec),
            txt("Hint", "搜索规则...", 32, 7, size=12, color=sec),
        ]),
        segmented_control("Detail_Level", 780, 9, ["简略", "详细"], 0, t, h=30, item_w=42, size=12)[0],
        segmented_control("View_Mode", 880, 9, ["卡片", "列表"], 0, t, h=30, item_w=42, size=12)[0],
        rect("Reset_Default", 980, 9, 76, 30, fill=t["subtle"], stroke=t["card_b"], r=7, children=[
            txt("lbl", "重置默认", 0, 7, size=12, color=sec, weight=500, w=76, align="center"),
        ]),
        hline("Toolbar_Div", 0, 47, CONTENT_W, t["div"]),
    ])

    # Left 128px 11-category rail
    cats = ["全部", "内网", "办公", "系统", "游戏", "学术", "开发", "AI", "通讯", "影音", "下载"]
    rail_kids = [vline("Rail_Div", 127, 0, BODY_H - 48, t["div"])]
    for ci, cat in enumerate(cats):
        is_act = (ci == 0)
        ck = []
        if is_act:
            ck.append(rect("indicator", 0, 8, 3, 18, fill=t["accent"], r=1.5))
        ck.append(txt("lbl", cat, 14, 8.5, size=12.5, color=ink if is_act else sec,
                      weight=600 if is_act else 500))
        rail_kids.append(rect(f"Cat/{cat}", 10, 14 + ci * 38, 108, 34,
                              fill=t["nav_active"] if is_act else "none", r=7, children=ck))
    cat_rail = rect("Rules_Category_Rail_128px", 0, 48, 128, BODY_H - 48, fill=t["sidebar"], children=rail_kids)

    # Right 2-column grid of built-in rule pack cards
    packs = [
        ("局域网", "私有网段 / NAS / .local", "direct", "直连"),
        ("异地组网", "Tailscale / ZeroTier / 100.64", "direct", "直连"),
        ("腾讯通讯", "微信 / QQ / 腾讯会议", "direct", "直连"),
        ("国内协作", "飞书 / 钉钉 / WPS / 文档", "direct", "直连"),
        ("网游加速器", "UU远程 / 雷神 / 奇游", "direct", "直连"),
        ("Steam 商店", "商店 / 社区 / 工坊 / EA", "proxy", "→ 游戏专线"),
        ("GitHub", "GitHub / GitLab / ghcr / SSH", "proxy", "→ 开发"),
        ("国际大模型", "Claude / OpenAI / Gemini / Cursor", "proxy", "→ 国际大模型"),
        ("国内学术", "知网 / 万方 / CARSI / edu.cn", "direct", "直连"),
        ("海外学术", "arXiv / Overleaf / Zotero / HF", "proxy", "→ 学术"),
        ("国际流媒体", "YouTube / Netflix / Spotify", "proxy", "→ 流媒体"),
        ("容器镜像", "Docker / Quay / GCR / K8s", "off", "未启用"),
    ]

    cards = []
    col_w, card_h, col_gap, row_gap = 446, 84, 16, 14
    start_x, start_y = 148, 66
    for i, (title, summary, mode, pol_label) in enumerate(packs):
        cx = start_x + (i % 2) * (col_w + col_gap)
        cy = start_y + (i // 2) * (card_h + row_gap)
        if mode == "proxy":
            border_col, bar_col, pol_col = t["accent_b"], t["accent"], t["accent"]
        elif mode == "direct":
            border_col, bar_col, pol_col = "#1F5135", t["ok"], t["ok"]
        else:
            border_col, bar_col, pol_col = t["card_b"], None, muted

        ck = []
        if bar_col:
            ck.append(rect("Accent_Bar", 0, 14, 3, card_h - 28, fill=bar_col, r=1.5))
        ck.extend([
            txt("Title", title, 16, 14, size=14, color=ink if mode != "off" else sec, weight=600),
            three_state_pack_pill("Mode_Pill", col_w - 16 - 124, 12, mode, t),
            txt("Summary", summary, 16, 51, size=12, color=sec),
            txt("Policy", pol_label, col_w - 16 - 120, 51, size=11.5, color=pol_col,
                weight=600 if mode == "proxy" else 500, w=120, align="right"),
        ])
        cards.append(rect(f"RulePack/{title}", cx, cy, col_w, card_h, fill=t["card"],
                          stroke=border_col, r=10, children=ck))

    return build_window("ART-WIN-05_Rules_3Stage_Dark", x, t, "规则", [toolbar, cat_rail, *cards])


def process_icon(proc, x, y):
    white = "#FFFFFF"
    if proc == "chrome.exe":
        kids = [
            circle("Red", 0, 0, 20, "#EA4335"),
            vec("Yellow", 0, 0, "M10 6 H19.16 A10 10 0 0 1 9.3 19.97 L13.6 12 Z", "#FBBC04"),
            vec("Green", 0, 0, "M1.35 5 L6.6 13 13.6 12 9.3 19.97 A10 10 0 0 1 1.35 5 Z", "#34A853"),
            circle("Blue", 5.3, 5.3, 9.4, "#4285F4", white, 1.3),
        ]
    elif proc == "Code.exe":
        kids = [
            vec("Ribbon", 0, 0, "M1 6 L4 4 9 8 15 1 19 3 V17 L15 19 9 12 4 16 1 14 6 10 Z", "#1689D4"),
            vec("Cutout", 0, 0, "M11 10 L15 6.5 V13.5 Z", DARK["card"]),
            vec("Fold", 0, 0, "M15 1 L19 3 V17 L15 19 Z", "#36ACF2")
        ]
    elif proc == "git.exe":
        kids = [
            vec("Tile", 0, 0, "M10 0 L20 10 10 20 0 10 Z", "#F05033"),
            vec("Branch", 0, 0, "M6 4 L14 12 M9 7 V14", stroke=white, sw=1.5),
            *[circle("Commit", a-1.55, b-1.55, 3.1, white) for a, b in ((9, 7), (14, 12), (9, 14))]
        ]
    elif proc == "Steam.exe":
        kids = [
            circle("Steam", 0, 0, 20, "#195582"),
            vec("Arm", 0, 0, "M0 10 L7 13 13 7", stroke=white, sw=2.2),
            circle("Hub", 8.5, 2.5, 9, "#123151", white, 1.7), circle("Bearing", 11, 5, 4, white),
            circle("Joint", 3.6, 10, 6.6, stroke=white, sw=1.2)
        ]
    elif proc == "Telegram.exe":
        kids = [circle("Sky", 0, 0, 20, "#28A7E8"),
                vec("Plane", 0, 0, "M3 10 L16 4.7 13.7 15.4 8.2 11.7 13.5 7 6.9 11.2 Z", white)]
    elif proc == "WeChat.exe":
        kids = [circle("Chat", 0, 1, 14, "#26C85A"), circle("Reply", 7, 7, 12.5, white, "#1A1E27", .8),
                vec("Tails", 0, 0, "M2 12 L1 16 6 13", "#26C85A"), vec("Tail", 0, 0, "M14 17 L18 19 17 15", white),
                *[circle("Eye", a, b, 1.8, "#19572C") for a, b in ((3.5, 5), (8.5, 5), (10, 11), (14.5, 11))]]
    else:
        raise ValueError(proc)
    return ic_box("Process/" + proc, x, y, kids, 20)


def connections(x):
    t = DARK
    ink, sec = t["text"], t["sec"]
    kids = [
        txt("Conn_Count", "14 连接", PAD, 20, 13, sec, 500),
        txt("Conn_Down", "↓ 4.82 MB/s", PAD + 66, 20, 13, t["accent"], 600),
        txt("Conn_Up", "↑ 312 KB/s", PAD + 166, 20, 13, sec, 500),
        rect("Filter", 528, 10, 324, 38, t["card"], t["card_b"], r=8, children=[
            ic_search(12, 11, sec), txt("Hint", "搜索进程或域名", 39, 10, 13, sec)
        ]),
        rect("Pause", 864, 10, 82, 38, t["card"], t["card_b"], r=8, children=[
            ic_pause(10, 11, sec), txt("Pause", "暂停", 36, 10, 13, ink)
        ]),
        rect("Close_All", 958, 10, 98, 38, "#2B1C22", "#5C262E", r=8, children=[
            txt("CloseAll", "全部断开", 0, 10, 13, t["danger"], 600, w=98, align="center")
        ]),
    ]
    entries = [
        ("chrome.exe", "claude.ai:443", "国际大模型", "US", "美国 03", "2.14 MB"),
        ("Code.exe", "api.github.com:443", "开发", "JP", "日本 02", "846 KB"),
        ("WeChat.exe", "szshort.weixin.qq.com:80", "中国大陆", None, "直连", "192 KB"),
        ("git.exe", "ssh.github.com:443", "开发", "JP", "日本 02", "518 KB"),
        ("Steam.exe", "cdn.steamstatic.com:443", "游戏专线", "JP", "日本 02", "42.8 MB"),
        ("Telegram.exe", "149.154.167.91:443", "国际社交", "SG", "新加坡 01", "640 KB"),
        ("chrome.exe", "www.youtube.com:443", "流媒体", "SG", "新加坡 01", "18.4 MB"),
        ("Code.exe", "marketplace.visualstudio.com:443", "Microsoft", "HK", "中国香港 01", "1.06 MB"),
        ("chrome.exe", "docs.google.com:443", "Google", "HK", "中国香港 01", "3.28 MB"),
    ]
    table = [txt("Column", label, left, 15, 13, sec, 500)
             for label, left in zip(("进程", "目标地址", "命中规则", "出口节点", "流量"), (20, 213, 539, 731, 974))]
    for i, (proc, host, rule, code, node, volume) in enumerate(entries):
        active = i == len(entries)-1
        children = [
            hline("Separator", 18, 0, 992, t["card_b"]), process_icon(proc, 20, 16),
            txt("Process", proc, 53, 16, 14, ink, 500), txt("Address", host, 213, 16, 14, ink),
            txt("Rule", rule, 539, 16, 14, sec),
            flag(code, 731, 18, t) if code else glyph("direct", 733, 16, sec),
            txt("Exit", node, 767, 16, 14, ink),
            txt("Traffic", volume, 875, 16, 14, ink, w=127, align="right"),
        ]
        table.append(rect("Connection/" + host, 1, 48+i*52, INNER_W-2, 52,
                          t["accent_soft"] if active else "none", children=children))
    kids += [
        panel("Connections", PAD, 70, INNER_W, 517, t, table),
        context_menu("Conn_Context_Menu", 444, 580, [
            ("直连该应用", ic_overview), ("直连该域名", ic_nodes), ("断开连接", ic_close)
        ])
    ]
    return build_window("ART-WIN-06_Connections_Dark", x, t, "连接", kids)


def settings(x):
    t = DARK
    ink, sec = t["text"], t["sec"]
    sections = [("常规", ic_sliders), ("网络与代理", ic_nodes), ("DNS", ic_dns),
                ("同步", ic_sync), ("高级", ic_terminal)]
    kids = [vline("Divider", 238, 12, 678, t["card_b"])]
    for i, (label, icon) in enumerate(sections):
        active = i == 1
        kids.append(rect("Settings/" + label, PAD, 12+i*49, 190, 42, t["nav_active"] if active else "none",
                         r=8, children=[
            icon(15, 13, t["accent"] if active else sec),
            txt("Title", label, 45, 11, 14, ink if active else sec, 600 if active else 400)
        ]))

    width = 560
    left = 238 + (CONTENT_W - 238 - width)//2

    def field(value, w):
        return rect("Input", width-24-w, 13, w, 36, t["canvas"], t["card_b"], r=6, children=[
            txt("Value", value, 12, 9, 14, ink, 400, FONT_MONO),
            hline("Baseline", 3, 34, w-6, t["muted"])
        ])

    groups = [
        ("代理端口", [("混合端口", field("7897", 104)), ("允许局域网连接", False),
                      ("终端代理命令", button("复制", width-98, 14, 74, t))]),
        ("代理模式", [("系统代理", True), ("TUN", False)]),
        ("连接", [("切换节点时断开旧连接", True), ("测速地址", field("https://www.gstatic.com/generate_204", 316))])
    ]
    top = 12
    for title, items in groups:
        kids.append(txt("Section", title, left, top, 16, ink, 600))
        rows = []
        for j, (label, value) in enumerate(items):
            if isinstance(value, bool):
                value = toggle_switch("Switch", width-55, 22.5, value, t)
            row = [txt("Label", label, 24, 21, 14, ink), value]
            if j:
                row.append(hline("Separator", 24, 0, width-48, t["card_b"]))
            rows.append(rect(label, 0, j*62, width, 62, "none", children=row))
        kids.append(panel(title, left, top+36, width, len(rows)*62, t, rows))
        top += 62*len(rows) + 66
    kids.extend([ic_terminal(left, top+4, sec), txt("Core", CORE, left+26, top+2, 14, sec, 500)])
    return build_window("ART-WIN-07_Settings_Grouped_Dark", x, t, "设置", kids)


def shortcuts(x):
    t = DARK
    ink, sec = t["text"], t["sec"]
    commands = [
        ic_search(23, 23, sec), txt("Prompt", "搜索节点或操作", 54, 20, 16, sec),
        rect("Shortcut", 448, 17, 70, 28, t["subtle"], "#3B4252", r=6, children=[
            txt("Keys", "Ctrl+K", 0, 5, 13, sec, 500, FONT_MONO, w=70, align="center")
        ]),
        hline("Divider", 0, 62, 540, "#363E4E")
    ]
    entries = [
        ("中国香港 01", flag("HK", 14, 17, t), 38),
        ("日本 01", flag("JP", 14, 17, t), 47),
        ("切换全局模式", ic_nodes(18, 17, sec), None),
        ("打开连接", ic_connections(18, 17, sec), None),
        ("打开统计", ic_stats(18, 17, sec), None),
        ("复制终端代理", ic_terminal(18, 17, sec), None),
    ]
    for i, (label, icon, ms) in enumerate(entries):
        row = [icon, txt("Action", label, 56, 15, 14, ink, 600 if not i else 400)]
        if ms:
            row.append(txt("Latency", f"{ms} ms", 415, 15, 14, latency(ms, t), 600, w=86, align="right"))
        commands.append(rect(label, 10, 73+i*51, 520, 50, "#303949" if not i else "none", r=8, children=row))
    tray = [
        ic_brand_cat(18, 17, t, 25), txt("Brand", "cclash", 54, 18, 16, ink, 700),
        circle("Status", 195, 26, 7, t["ok"]), txt("State", "运行中", 213, 20, 13, sec),
        hline("Divider", 15, 58, 254, "#363E4E"),
        segmented_control("Mode", 16, 75, ["规则", "全局", "直连"], 0, t, 36, item_w=82, size=13)[0],
        rect("Exit selector", 11, 124, 262, 43, "#303949", r=7, children=[
            flag("HK", 12, 13, t), txt("Current node", "中国香港 01", 49, 11, 14, ink),
            ic_chevron_right(233, 13, sec)
        ]),
        txt("Proxy", "系统代理", 23, 186, 14, ink), toggle_switch("Proxy", 230, 187, True, t),
        txt("TUN", "TUN", 23, 227, 14, ink), toggle_switch("TUN", 230, 228, False, t),
        hline("Divider", 15, 267, 254, "#363E4E"),
        ic_terminal(23, 288, sec), txt("Terminal", "复制终端代理", 54, 286, 14, ink),
        ic_settings(23, 330, sec), txt("Settings", "设置", 54, 328, 14, ink),
        hline("Divider", 15, 366, 254, "#363E4E"),
        ic_close(23, 386, sec), txt("Quit", "退出", 54, 384, 14, ink)
    ]
    overlay = [
        rect("Dim", 0, 0, W, H, "rgba(6,9,15,0.76)"),
        panel("Command palette", 177, 174, 540, 389, t, commands, True),
        panel("Windows_Tray_Menu", 854, 258, 284, 421, t, tray, True),
    ]
    return build_window("ART-WIN-08_CommandPalette_And_Tray_Dark", x, t, "概览",
                        overview_body(t), overlay_children=overlay)


def save_document(cli, commands):
    """Use the CLI's in-memory session so there is no intermediate JSON file."""
    root = str(DESIGN_DIR)
    with subprocess.Popen([cli, "mcp", "--headless", "--automation-read-root", root,
                           "--automation-write-root", root], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, encoding="utf-8") as process:
        def request(seq, method, **params):
            msg = {"jsonrpc": "2.0", "method": method, "params": params}
            if seq is not None:
                msg["id"] = seq
            process.stdin.write(json.dumps(msg, ensure_ascii=False) + "\n")
            process.stdin.flush()
            if seq is None:
                return
            for line in process.stdout:
                response = json.loads(line)
                if response.get("id") != seq:
                    continue
                result = response.get("result", {})
                if "error" in response or result.get("isError"):
                    raise RuntimeError(str(response)[:2000])
                return
            raise RuntimeError("FigCraft closed the session unexpectedly")

        request(1, "initialize", protocolVersion="2025-06-18", capabilities={},
                clientInfo={"name": "cclash", "version": VERSION})
        request(None, "notifications/initialized")
        request(2, "tools/call", name="batch", arguments={"commands": commands})
        request(3, "tools/call", name="save_file", arguments={"path": str(DOCUMENT)})
    if process.returncode:
        raise RuntimeError(f"FigCraft save failed ({process.returncode})")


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
    cli = resolve_figcraft_cli()
    print("Using", cli)
    pages = (
        ("01 · 桌面", (cold_start, overview, nodes, profiles)),
        ("02 · 控制", (rules, connections, settings, shortcuts)),
        ("03 · 图标", (specimen,)),
    )
    commands = [{"command": "file.rename", "params": {"name": DOCUMENT.stem}}]
    exports = []
    for i, (page, builders) in enumerate(pages):
        commands.extend([
            {"command": "page.add" if i else "page.rename", "params": {"name": page}},
            {"command": "page.select", "params": {"index": i}},
            {"command": "page.setBackground", "params": {"color": "#DDE3EC"}},
        ])
        for j, build in enumerate(builders):
            frame = build(j*(W+80))
            commands.append({"command": "node.create", "params": frame})
            exports.append((page, frame["name"]))
    commands.append({"command": "page.select", "params": {"index": 0}})
    gates = (assert_no_emojis, assert_clean_copy, assert_china_prefix)
    for gate in gates:
        gate(commands)
    save_document(cli, commands)
    with ZipFile(DOCUMENT) as archive:
        saved = json.loads(archive.read("document.json"))
    if saved["imageIndex"]:
        raise ValueError("Unexpected raster layer in the native document")
    saved_text = list(text_nodes(saved["nodes"]))
    if len(saved_text) != sum(1 for _ in text_nodes(commands)):
        raise ValueError("Text node count changed during save")
    for gate in gates:
        gate(saved_text)
        print(gate.__name__, "PASS")
    print(len(saved_text), "text nodes")
    print(run_cli(cli, "info", DOCUMENT))
    EXPORTS.mkdir(exist_ok=True)
    for page, name in exports:
        png = EXPORTS / (name + ".png")
        run_cli(cli, "export", DOCUMENT, "--page", page, "--node", name,
                "--scale", 2, "--format", "png", "--out", png)
        verify_png(png)
        print(png.name, "2560x1640", png.stat().st_size, "bytes")


if __name__ == "__main__":
    main()
