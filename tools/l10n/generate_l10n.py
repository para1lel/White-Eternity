#!/usr/bin/env python3
"""Reproducible Simplified Chinese UI bitmap localization pipeline for White Eternity FHD.

Reads original NVSG UI assets from `/home/dwchen/下载/White-Eternity/本体/graph.bin` (READ-ONLY),
renders localized Simplified Chinese replacements using LXGW WenKai (Medium & Regular) while
preserving exact (width, height, nvsg_type, offset_x, offset_y, entry_count) and visual style,
and outputs:
  1. Localized PNGs + `l10n_manifest.json` -> `/home/dwchen/文档/White-Eternity/build_assets/l10n_overrides/`
  2. Before-vs-after contact sheets -> `PREVIEW_DIR` for visual QA.
"""

import argparse
import json
import os
import struct
import zlib
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter, ImageFont

REPO_ROOT = Path(__file__).resolve().parents[2]
TOOLS_L10N_DIR = Path(__file__).resolve().parent
PREVIEW_DIR = Path("/home/dwchen/.gemini/antigravity/brain/89ae121a-d0f0-480e-b013-2f1e0b6e59ed")

EDITION_CONFIG = {
    "base": {
        "game_dir": Path("/home/dwchen/下载/White-Eternity/本体"),
        "out_dir": REPO_ROOT / "build_assets/l10n_overrides",
        "strings_file": TOOLS_L10N_DIR / "l10n_strings.json",
        "preview_prefix": "preview_",
    },
    "fd": {
        "game_dir": Path("/home/dwchen/下载/White-Eternity/FD"),
        "out_dir": REPO_ROOT / "build_assets_fd/l10n_overrides",
        "strings_file": TOOLS_L10N_DIR / "l10n_fd_strings.json",
        "preview_prefix": "preview_fd_",
    },
}

FONT_DIR = Path(
    os.environ.get(
        "LXGW_WENKAI_FONT_DIR",
        "/nix/store/ysmykjal4gir22nqfyw6qc8xxzs9nvf6-lxgw-wenkai-1.530/share/fonts/truetype",
    )
)
FONT_REG_PATH = str(FONT_DIR / "LXGWWenKai-Regular.ttf")
FONT_MED_PATH = str(FONT_DIR / "LXGWWenKai-Medium.ttf")

_FONT_CACHE: dict[tuple[str, int], ImageFont.FreeTypeFont] = {}


def get_font(size: int, medium: bool = True) -> ImageFont.FreeTypeFont:
    path = FONT_MED_PATH if medium else FONT_REG_PATH
    key = (path, size)
    if key not in _FONT_CACHE:
        _FONT_CACHE[key] = ImageFont.truetype(path, size)
    return _FONT_CACHE[key]


def fit_font(text: str, max_w: int, start_size: int, min_size: int = 10, medium: bool = True) -> ImageFont.FreeTypeFont:
    dummy = ImageDraw.Draw(Image.new("RGBA", (4, 4)))
    for sz in range(start_size, min_size - 1, -1):
        f = get_font(sz, medium=medium)
        bbox = dummy.textbbox((0, 0), text, font=f)
        if (bbox[2] - bbox[0]) <= max_w:
            return f
    return get_font(min_size, medium=medium)


def draw_text_centered(
    img: Image.Image,
    box: tuple[int, int, int, int],
    text: str,
    fill: tuple[int, ...],
    start_size: int,
    medium: bool = True,
    stroke_width: int = 0,
    stroke_fill: tuple[int, ...] | None = None,
    shadow: tuple[int, int, tuple[int, int, int, int], int] | None = None,
    glow: tuple[tuple[int, int, int, int], int] | None = None,
    y_nudge: int = 0,
) -> None:
    x0, y0, x1, y1 = box
    bw, bh = x1 - x0, y1 - y0
    font = fit_font(text, max(10, bw - 4), start_size, medium=medium)
    dummy = ImageDraw.Draw(Image.new("RGBA", (4, 4)))
    bb = dummy.textbbox((0, 0), text, font=font, stroke_width=stroke_width)
    tw, th = bb[2] - bb[0], bb[3] - bb[1]
    tx = x0 + (bw - tw) // 2 - bb[0]
    ty = y0 + (bh - th) // 2 - bb[1] + y_nudge

    if glow is not None:
        gcol, grad = glow
        gl = Image.new("RGBA", img.size, (0, 0, 0, 0))
        gd = ImageDraw.Draw(gl)
        gd.text((tx, ty), text, font=font, fill=gcol, stroke_width=max(2, stroke_width + 2), stroke_fill=gcol)
        gl = gl.filter(ImageFilter.GaussianBlur(radius=grad))
        img.alpha_composite(gl)

    if shadow is not None:
        dx, dy, scol, srad = shadow
        sl = Image.new("RGBA", img.size, (0, 0, 0, 0))
        sd = ImageDraw.Draw(sl)
        sd.text((tx + dx, ty + dy), text, font=font, fill=scol, stroke_width=stroke_width, stroke_fill=scol)
        if srad > 0:
            sl = sl.filter(ImageFilter.GaussianBlur(radius=srad))
        img.alpha_composite(sl)

    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.text((tx, ty), text, font=font, fill=fill, stroke_width=stroke_width, stroke_fill=stroke_fill)
    img.alpha_composite(layer)


def draw_text_left(
    img: Image.Image,
    x: int,
    y: int,
    text: str,
    fill: tuple[int, ...],
    size: int,
    max_w: int | None = None,
    medium: bool = True,
    stroke_width: int = 0,
    stroke_fill: tuple[int, ...] | None = None,
    shadow: tuple[int, int, tuple[int, int, int, int], int] | None = None,
) -> None:
    font = fit_font(text, max_w, size, medium=medium) if max_w else get_font(size, medium=medium)
    if shadow is not None:
        dx, dy, scol, srad = shadow
        sl = Image.new("RGBA", img.size, (0, 0, 0, 0))
        sd = ImageDraw.Draw(sl)
        sd.text((x + dx, y + dy), text, font=font, fill=scol, stroke_width=stroke_width, stroke_fill=scol)
        if srad > 0:
            sl = sl.filter(ImageFilter.GaussianBlur(radius=srad))
        img.alpha_composite(sl)
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.text((x, y), text, font=font, fill=fill, stroke_width=stroke_width, stroke_fill=stroke_fill)
    img.alpha_composite(layer)


def inpaint_vertical_gradient(img: Image.Image, box: tuple[int, int, int, int], blur: float = 2.0) -> None:
    """Smoothly erase text over a soft gradient/frosted background by vertical interpolation from box top/bottom edges."""
    x0, y0, x1, y1 = box
    w, h = img.size
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    if x1 <= x0 or y1 <= y0:
        return
    px = img.load()
    y_top = max(0, y0 - 2)
    y_bot = min(h - 1, y1 + 1)
    patch = Image.new("RGBA", (x1 - x0, y1 - y0))
    ppx = patch.load()
    denom = max(1, (y1 - y0 - 1))
    for dy in range(y1 - y0):
        t = dy / denom
        for dx in range(x1 - x0):
            c0 = px[x0 + dx, y_top]
            c1 = px[x0 + dx, y_bot]
            ppx[dx, dy] = tuple(int(c0[k] * (1.0 - t) + c1[k] * t + 0.5) for k in range(4))
    if blur > 0:
        patch = patch.filter(ImageFilter.GaussianBlur(radius=blur))
    img.paste(patch, (x0, y0))


def fill_solid_preserve_alpha(img: Image.Image, box: tuple[int, int, int, int], rgb: tuple[int, int, int]) -> None:
    """Fill RGB inside box while preserving original pixel alpha (keeps rounded pill silhouettes exact!)."""
    x0, y0, x1, y1 = box
    px = img.load()
    for y in range(max(0, y0), min(img.height, y1)):
        for x in range(max(0, x0), min(img.width, x1)):
            a = px[x, y][3]
            if a > 0:
                px[x, y] = (rgb[0], rgb[1], rgb[2], a)


class GraphBinReader:
    def __init__(self, path: Path):
        self.f = open(path, "rb")
        c, ns = struct.unpack("<II", self.f.read(8))
        raw = self.f.read(c * 12)
        nt = self.f.read(ns)
        self.index: dict[str, tuple[int, int]] = {}
        for i in range(c):
            no, off, sz = struct.unpack_from("<III", raw, i * 12)
            name = nt[no : nt.find(b"\x00", no)].decode("cp932")
            self.index[name] = (off, sz)

    def read(self, name: str) -> tuple[Image.Image, dict]:
        off, sz = self.index[name]
        self.f.seek(off)
        blob = self.f.read(sz)
        uncomp, hlen = struct.unpack_from("<II", blob, 4)
        ver, itype, w, h, ox, oy, u1, ecnt, u3, u4 = struct.unpack_from("<HHHHHHIIII", blob, 16)
        px = zlib.decompress(blob[12 + hlen :])
        if itype == 0:
            img = Image.frombytes("RGB", (w, h), px, "raw", "BGR").convert("RGBA")
        elif itype == 1:
            img = Image.frombytes("RGBA", (w, h), px, "raw", "BGRA")
        else:
            raise ValueError(f"Unsupported type {itype} for {name}")
        meta = {
            "name": name,
            "nvsg_type": itype,
            "width": w,
            "height": h,
            "offset_x": ox,
            "offset_y": oy,
            "entry_count": ecnt,
        }
        return img, meta


# ==============================================================================
# 1. SETTINGS / CONFIG TOOLTIPS (opt_001 .. opt_037)
# ==============================================================================
# Format: (title, [(left_label, right_desc), ...])
OPT_TOOLTIPS: dict[str, tuple[str, list[tuple[str, str]]]] = {
    "opt_001": ("画面模式", [
        ("·窗口模式", "：将画面切换为窗口模式。"),
        ("·全屏模式", "：将画面切换为全屏模式。失去焦点时将自动解除全屏。"),
        ("·固定全屏", "：将画面固定为全屏模式。（失去焦点时仍保持全屏状态）"),
    ]),
    "opt_002": ("右键操作", [
        ("·隐藏对话框", "：点击鼠标右键时暂时隐藏对话窗口。"),
        ("·打开菜单", "：点击鼠标右键时打开系统菜单。"),
    ]),
    "opt_003": ("鼠标指针自动移动", [
        ("·关闭", "：出现选项或确认对话框时，不自动移动鼠标指针。"),
        ("·开启", "：出现选项或确认对话框时，自动将鼠标指针移至按钮处。"),
    ]),
    "opt_004": ("鼠标指针自动隐藏", [
        ("·不隐藏", "：始终显示鼠标指针。"),
        ("·5秒", "：鼠标静止5秒后自动隐藏指针。"),
        ("·10秒", "：鼠标静止10秒后自动隐藏指针。"),
        ("·20秒", "：鼠标静止20秒后自动隐藏指针。"),
    ]),
    "opt_005": ("鼠标指针样式", [
        ("·系统默认", "：使用系统标准鼠标指针样式。"),
        ("·样式1", "：将鼠标指针切换为样式1。"),
        ("·样式2", "：将鼠标指针切换为样式2。"),
    ]),
    "opt_006": ("后台运行设置", [
        ("·暂停运行", "：游戏窗口处于非活动状态时暂停运行。"),
        ("·继续运行", "：游戏窗口处于非活动状态时仍继续运行。"),
    ]),
    "opt_007": ("确认对话框显示", [
        ("·勾选", "：执行对应操作时弹出二次确认对话框。"),
        ("·未勾选", "：执行对应操作时不弹出确认框，直接执行。"),
    ]),
    "opt_008": ("对话框显示动画", [
        ("·正常", "：以正常速度播放对话框的淡入淡出动画。"),
        ("·高速", "：以较快速度播放对话框的淡入淡出动画。"),
        ("·省略", "：省略对话框的显示过渡动画。"),
    ]),
    "opt_009": ("立绘显示动画", [
        ("·正常", "：以正常速度播放角色立绘的切换与过渡效果。"),
        ("·高速", "：以较快速度播放角色立绘的切换与过渡效果。"),
        ("·省略", "：省略角色立绘的过渡效果。"),
    ]),
    "opt_010": ("事件CG/背景显示动画", [
        ("·正常", "：以正常速度播放事件CG与背景的切换效果。"),
        ("·高速", "：以较快速度播放事件CG与背景的切换效果。"),
        ("·省略", "：省略事件CG与背景的切换效果。"),
    ]),
    "opt_011": ("画面镜头演出", [
        ("·正常", "：以正常速度播放ADV画面的镜头移动与缩放演出。"),
        ("·高速", "：以较快速度播放ADV画面的镜头移动与缩放演出。"),
        ("·省略", "：省略ADV画面的镜头演出。"),
    ]),
    "opt_012": ("FVP缩放演出", [
        ("·全部", "：在所有事件CG中均启用FVP缩放演出。"),
        ("·普通事件", "：仅在普通事件CG中启用FVP缩放演出。"),
        ("·H事件", "：仅在H事件CG中启用FVP缩放演出。"),
        ("·不使用", "：不启用FVP缩放演出。"),
    ]),
    "opt_013": ("推进文本时省略演出", [
        ("·仅空格键", "：仅在按空格键推进文本时跳过当前演出。"),
        ("·全部", "：任何推进文本的操作均跳过当前演出。"),
        ("·不省略", "：推进文本时不跳过演出。"),
    ]),
    "opt_014": ("已读文本时的演出", [
        ("·不省略", "：即使为已读文本也正常播放画面演出。"),
        ("·省略", "：阅读已读文本时省略画面演出。"),
    ]),
    "opt_015": ("背景自动景深虚化", [
        ("·开启", "：启用背景自动对焦与景深虚化效果。"),
        ("·关闭", "：关闭背景自动景深虚化效果。"),
    ]),
    "opt_016": ("时段色调滤镜效果", [
        ("·开启", "：在黄昏与夜晚场景中启用氛围色调滤镜。"),
        ("·关闭", "：不使用时段色调滤镜效果。"),
    ]),
    "opt_017": ("主音量", [("·0～100%", "：调整游戏整体的主音量大小。")]),
    "opt_018": ("BGM音量", [("·0～100%", "：调整背景音乐（BGM）的音量大小。")]),
    "opt_019": ("语音音量", [("·0～100%", "：调整角色语音的整体音量大小。")]),
    "opt_020": ("音效音量", [("·0～100%", "：调整场景音效（SE）的音量大小。")]),
    "opt_021": ("环境音音量", [("·0～100%", "：调整环境背景音效的音量大小。")]),
    "opt_022": ("系统音效音量", [("·0～100%", "：调整菜单与按键系统音效的音量大小。")]),
    "opt_023": ("推进文本时中断语音", [
        ("·不停止", "：推进至下一句文本时继续播放当前语音。"),
        ("·停止", "：推进至下一句文本时立即停止当前语音。"),
    ]),
    "opt_024": ("播放语音时BGM音量", [
        ("·降低音量", "：播放角色语音时适当降低BGM音量。"),
        ("·不降低", "：播放角色语音时保持BGM音量不变。"),
    ]),
    "opt_025": ("BGM音源版本", [
        ("·HD重制版", "：使用重制编曲版的高清BGM音源（BGM2）。"),
        ("·原版BGM", "：使用原版游戏的经典BGM音源（BGM）。"),
    ]),
    "opt_026": ("文字显示速度", [("·1～10 spd", "：调整对话文字逐字显示的速度。")]),
    "opt_027": ("旁白自动播放速度", [("·1～10 spd", "：调整无语音旁白文本的自动推进速度。")]),
    "opt_028": ("台词自动播放速度", [("·1～10 spd", "：调整有语音台词的自动推进等待速度。")]),
    "opt_029": ("文本快进模式", [
        ("·仅已读", "：快进时仅跳过已阅读过的文本。"),
        ("·全部跳过", "：快进时跳过所有文本（含未读内容）。"),
    ]),
    "opt_030": ("Ctrl键快进模式", [
        ("·仅已读", "：按住Ctrl快进时仅跳过已阅读过的文本。"),
        ("·全部跳过", "：按住Ctrl快进时跳过所有文本。"),
    ]),
    "opt_031": ("选项处解除快进/自动", [
        ("·不解除", "：到达分支选项时不解除快进或自动播放状态。"),
        ("·解除", "：到达分支选项时自动解除快进与自动播放状态。"),
    ]),
    "opt_032": ("对话文字字体", [("·更换字体", "：更改游戏对话文本所使用的显示字体。")]),
    "opt_033": ("对话框不透明度", [("·0～255", "：调整对话窗口背景的不透明度。")]),
    "opt_034": ("选中角色的文字颜色", [
        ("·R (0～255)", "：调整所选角色台词文字的红色（R）分量。"),
        ("·G (0～255)", "：调整所选角色台词文字的绿色（G）分量。"),
        ("·B (0～255)", "：调整所选角色台词文字的蓝色（B）分量。"),
    ]),
    "opt_035": ("选中角色的语音音量", [("·0～100%", "：单独调整所选角色的语音音量大小。")]),
    "opt_036": ("选中角色的语音预设", [
        ("·Original ver.", "：若角色有预设，使用原版（Original）语音。"),
        ("·Finale ver.", "：若角色有预设，使用终章（Finale）语音。"),
        ("·主声道", "：若角色有预设，使用主语音轨。"),
        ("·副声道", "：若角色有预设，使用副语音轨（Special Voice）。"),
    ]),
    "opt_037": ("选中角色的语音与文字色", [
        ("·0～100%", "：调整所选角色的语音音量。"),
        ("·R (0～255)", "：调整所选角色文字的红色（R）分量。"),
        ("·G (0～255)", "：调整所选角色文字的绿色（G）分量。"),
        ("·B (0～255)", "：调整所选角色文字的蓝色（B）分量。"),
    ]),
}


FD_OPT_036: tuple[str, list[tuple[str, str]]] = (
    "选中角色的语音预设",
    [
        ("·主声道", "：若所选角色有预设，使用主声道语音。"),
        ("·副声道", "：若所选角色有预设，使用副声道语音（Special Voice）。"),
    ],
)


def render_opt_tooltip(name: str, w: int, h: int, edition: str = "base") -> Image.Image:
    title, items = FD_OPT_036 if (edition == "fd" and name == "opt_036") else OPT_TOOLTIPS[name]
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    n_lines = 1 + len(items)
    # Match original compact vertical spacing (approx 27-28px/line)
    line_h = min(28, max(20, (h - 4) // n_lines))
    f_size = min(22, max(16, line_h - 4))
    shadow = (1, 1, (15, 22, 35, 220), 1)
    y = 2
    draw_text_left(img, 2, y, title, (255, 255, 255, 255), f_size, max_w=w - 6, medium=True, shadow=shadow)
    y += line_h
    # Compute consistent colon x-offset across rows
    dummy = ImageDraw.Draw(Image.new("RGBA", (4, 4)))
    font_item = get_font(f_size, medium=False)
    max_lbl_w = max((dummy.textbbox((0, 0), lbl, font=font_item)[2] for lbl, _ in items), default=120)
    col2_x = min(int(w * 0.36), max(130, max_lbl_w + 18))
    for lbl, desc in items:
        draw_text_left(img, 4, y, lbl, (245, 250, 255, 255), f_size, max_w=col2_x - 8, medium=False, shadow=shadow)
        draw_text_left(img, col2_x, y, desc, (245, 250, 255, 255), f_size, max_w=w - col2_x - 4, medium=False, shadow=shadow)
        y += line_h
    return img


# ==============================================================================
# 2. SETTINGS SHEETS (opt_sheet1, opt_sheet2) & SPRITE SHEET (opt_parts)
# ==============================================================================
def render_opt_sheet1(orig_s1: Image.Image, orig_s2: Image.Image, edition: str = "base") -> Image.Image:
    img = orig_s1.copy()

    # 1) Top white header bar (y=70..109) & bottom white help bar (y=843..889)
    # Keep left snowflake icon intact (first ~30px of each header span), wipe text only!
    d = ImageDraw.Draw(img)
    hdr_col = (165, 206, 224, 255) if edition == "fd" else (182, 174, 196, 255)
    headers = [
        ((161, 74, 440, 105), "系统设置 / SYSTEM"),
        ((601, 74, 880, 105), "演出设置 / DIRECTION"),
        ((1041, 74, 1320, 105), "音频设置 / SOUND"),
        ((1481, 74, 1800, 105), "文本设置 / MESSAGE"),
    ]
    for (x0, y0, x1, y1), txt in headers:
        d.rectangle([x0, y0, x1, y1], fill=(255, 255, 255, 255))
        draw_text_left(img, x0 + 4, y0 + 3, txt, hdr_col, 23, max_w=x1 - x0 - 6, medium=True)

    # Bottom white HELP bar: pure-white interior is y=860..889; snowflake ends before x=174
    d.rectangle([176, 860, 420, 888], fill=(255, 255, 255, 255))
    draw_text_left(img, 180, 861, "设置说明 / HELP", hdr_col, 22, max_w=230, medium=True)

    # 2) Restore clean background from opt_sheet2 (0.000 diff!) under all label slots!
    # Label definitions: (x0, y0, erase_w, erase_h, text, font_size, use_s2_copy)
    labels: list[tuple[int, int, int, int, str, int, bool]] = [
        # Column 0 (x=140)
        (138, 127, 400, 32, "画面模式", 24, True),
        (138, 207, 400, 32, "右键操作", 24, True),
        (138, 287, 400, 32, "鼠标指针自动移动", 24, True),
        (138, 367, 400, 32, "鼠标指针自动隐藏", 24, True),
        (138, 447, 400, 32, "鼠标指针样式", 24, True),
        (138, 527, 400, 32, "后台运行设置", 24, True),
        (138, 607, 400, 32, "确认对话框显示", 24, True),
        # Col 0 confirm sub-items (x=188, y=644..824 every 30px)
        (184, 641, 320, 28, "快速读档", 21, True),
        (184, 671, 320, 28, "覆盖存档", 21, True),
        (184, 701, 320, 28, "删除存档", 21, False),      # overlaps opt_sheet2 label slightly
        (184, 731, 320, 28, "返回上一个选项", 21, False),
        (184, 761, 320, 28, "初始化设置", 21, True),
        (184, 791, 320, 28, "返回标题画面", 21, True),
        (184, 821, 320, 24, "退出游戏", 21, True),
        # Column 1 (x=580)
        (578, 127, 410, 32, "对话框显示动画", 24, True),
        (578, 207, 410, 32, "立绘显示动画", 24, True),
        (578, 287, 410, 32, "事件CG / 背景显示动画", 24, True),
        (578, 367, 410, 32, "画面镜头演出", 24, True),
        (578, 447, 410, 32, "FVP缩放演出", 24, True),
        (578, 527, 410, 32, "推进文本时省略演出", 24, True),
        (578, 607, 410, 32, "已读文本时的演出", 24, True),
        (578, 687, 410, 32, "背景自动景深虚化", 24, True),
        (578, 767, 410, 32, "时段色调滤镜效果", 24, False),  # opt_sheet2 has preview box around x=580..990, y=750..830
        # Column 2 (x=1020)
        (1018, 127, 360, 32, "主音量", 24, True),
        (1018, 207, 360, 32, "BGM 音量", 24, True),
        (1018, 287, 360, 32, "角色语音", 24, True),
        (1018, 367, 360, 32, "场景音效", 24, True),
        (1018, 447, 360, 32, "环境音效", 24, True),
        (1018, 527, 360, 32, "系统音效", 24, True),
        (1018, 607, 360, 32, "推进时中断语音", 24, True),
        (1018, 687, 380, 32, "播放语音时BGM音量", 24, True),
        (1018, 767, 360, 32, "BGM 音源版本", 24, False),     # opt_sheet2 has voice slider around y=750..810
        # Column 3 (x=1460)
        (1458, 127, 400, 32, "文字显示速度", 24, True),
        (1458, 207, 400, 32, "旁白自动播放速度", 24, True),
        (1458, 287, 400, 32, "台词自动播放速度", 24, True),
        (1458, 367, 400, 32, "文本快进模式", 24, True),
        (1458, 447, 400, 32, "Ctrl键快进模式", 24, True),
        (1458, 527, 400, 32, "选项处解除快进 / 自动", 24, True),
        (1458, 607, 400, 32, "对话文字字体", 24, True),
        (1458, 687, 400, 32, "对话框不透明度", 24, True),
    ]

    shadow = (1, 1, (38, 45, 65, 210), 1)
    stroke_col = (55, 64, 86, 220)
    for x0, y0, ew, eh, txt, fsz, use_s2 in labels:
        box = (x0, y0, x0 + ew, y0 + eh)
        if use_s2:
            patch = orig_s2.crop(box)
            img.paste(patch, (x0, y0))
        else:
            inpaint_vertical_gradient(img, box, blur=2.2)
        draw_text_left(
            img,
            x0 + 2,
            y0 + 1,
            txt,
            (255, 255, 255, 255),
            fsz,
            max_w=ew - 4,
            medium=True,
            stroke_width=1,
            stroke_fill=stroke_col,
            shadow=shadow,
        )
    return img


def render_opt_sheet2(orig_s2: Image.Image, orig_s1: Image.Image, edition: str = "base") -> Image.Image:
    img = orig_s2.copy()
    d = ImageDraw.Draw(img)
    hdr_col = (165, 206, 224, 255) if edition == "fd" else (182, 174, 196, 255)
    # Top white header bar (snowflake ends before x=161)
    d.rectangle([161, 74, 720, 105], fill=(255, 255, 255, 255))
    draw_text_left(img, 165, 77, "角色个别设置 / CHARACTER SETTING", hdr_col, 23, max_w=545, medium=True)
    # Bottom white HELP bar (y=860..888)
    d.rectangle([176, 860, 420, 888], fill=(255, 255, 255, 255))
    draw_text_left(img, 180, 861, "设置说明 / HELP", hdr_col, 22, max_w=230, medium=True)

    # 3 bottom labels at y=718..748
    shadow = (1, 1, (38, 45, 65, 210), 1)
    stroke_col = (55, 64, 86, 220)
    s2_labels = [
        (138, 718, 360, 32, "选中角色的文字颜色", False),
        (1018, 718, 360, 32, "选中角色的语音音量", True),   # clean on opt_sheet1!
        (1458, 718, 430, 32, "选中角色的语音预设", True),   # clean on opt_sheet1!
    ]
    for x0, y0, ew, eh, txt, use_s1 in s2_labels:
        box = (x0, y0, x0 + ew, y0 + eh)
        if use_s1:
            img.paste(orig_s1.crop(box), (x0, y0))
        else:
            inpaint_vertical_gradient(img, box, blur=2.2)
        draw_text_left(
            img,
            x0 + 2,
            y0 + 1,
            txt,
            (255, 255, 255, 255),
            24,
            max_w=ew - 4,
            medium=True,
            stroke_width=1,
            stroke_fill=stroke_col,
            shadow=shadow,
        )
    return img


def render_opt_parts(orig: Image.Image, edition: str = "base") -> Image.Image:
    img = orig.copy()
    WHITE_BG = (255, 255, 255)
    if edition == "fd":
        PILL_BG = (93, 192, 245)
        STATE_COLORS = [
            (PILL_BG, (255, 255, 255, 255)),       # state 0: sky-blue pill, white text
            (WHITE_BG, (72, 178, 240, 255)),       # state 1: white pill, sky-blue text (hover)
            (WHITE_BG, (245, 185, 20, 255)),       # state 2: white pill, golden text (selected)
        ]
        hdr_col = (165, 206, 224, 255)
    else:
        PILL_BG = (121, 201, 224)
        STATE_COLORS = [
            (PILL_BG, (255, 255, 255, 255)),       # state 0: cyan pill, white text
            (WHITE_BG, (92, 184, 212, 255)),       # state 1: white pill, cyan text (hover)
            (WHITE_BG, (242, 142, 178, 255)),      # state 2: white pill, pink text (selected)
        ]
        hdr_col = (182, 174, 196, 255)

    # 1) Row 0 tabs (y=0..40): slanted parallelogram tabs with snowflakes on right!
    # Keep left diagonal edge (x0..x0+36) and right snowflake area untouched; fill middle & draw text.
    tabs = [
        (0, 170, "基本设置"),
        (510, 290, "角色个别设置"),
        (1380, 170, "初始化设置"),
    ]
    for base_x, w_tab, label in tabs:
        for st in range(3):
            x0 = base_x + st * w_tab
            bg_rgb, txt_col = STATE_COLORS[st]
            px = orig.load()
            actual_bg = px[x0 + 42, 6][:3] if st == 0 else WHITE_BG
            # Slanted parallelogram left edge: safe interior starts at x0 + max(18, 35 - y)
            img_px = img.load()
            for y in range(6, 35):
                xl = x0 + max(18, 36 - y)
                xr = x0 + w_tab - 24
                for x in range(xl, xr):
                    a = img_px[x, y][3]
                    if a > 0:
                        img_px[x, y] = (actual_bg[0], actual_bg[1], actual_bg[2], a)
            draw_text_centered(
                img,
                (x0 + 24, 2, x0 + w_tab - 22, 38),
                label,
                txt_col,
                start_size=20,
                medium=True,
                y_nudge=-1,
            )

    # 2) Rows y=80..560 (16 rows × 30px height, exact stride 90 / 130 / 200!)
    # Each entry: (row_idx, stride, [option_labels...]) — each option has 3 states!
    PILL_ROWS: list[tuple[int, int, list[str]]] = [
        (0, 130, ["窗口", "全屏", "固定全屏"]),
        (1, 200, ["隐藏对话框", "打开菜单"]),
        (2, 200, ["开启", "关闭"]),
        (3, 90, ["不隐藏", "5秒", "10秒", "20秒"]),
        (4, 130, ["系统默认", "样式1", "样式2"]),
        (5, 200, ["暂停运行", "继续运行"]),
        (6, 130, ["正常", "高速", "省略"]),
        (7, 90, ["全部", "普通", "H事件", "不使用"]),
        (8, 130, ["仅空格键", "全部", "不省略"]),
        (9, 200, ["不省略", "省略"]),
        (10, 200, ["降低音量", "不降低"]),
        (11, 200, ["HD重制版", "原版BGM"]),
        (12, 200, ["仅已读", "全部跳过"]),
        (13, 200, ["不解除", "解除"]),
        (14, 200, ["原版语音", "终章语音"]),
        (15, 200, ["主声道", "副声道"]),
    ]

    for row_idx, stride, labels in PILL_ROWS:
        if edition == "fd" and row_idx == 14:
            # FD opt_parts leaves row 14 transparent/unused (no Original/Finale voice toggle).
            continue
        y0 = 80 + row_idx * 30
        y1 = y0 + 30
        for opt_i, lbl in enumerate(labels):
            for st in range(3):
                cell_x0 = (opt_i * 3 + st) * stride
                cell_x1 = cell_x0 + stride
                bg_rgb, txt_col = STATE_COLORS[st]
                # Keep left snowflake icon intact (x0..x0+22); wipe text area cleanly!
                icon_end = cell_x0 + (24 if stride == 90 else (26 if stride == 130 else 29))
                fill_solid_preserve_alpha(img, (icon_end, y0 + 2, cell_x1 - 4, y1 - 2), bg_rgb)
                f_start = 17 if stride == 90 else (18 if stride == 130 else 19)
                draw_text_centered(
                    img,
                    (icon_end, y0 + 1, cell_x1 - 4, y1 - 1),
                    lbl,
                    txt_col,
                    start_size=f_start,
                    medium=True,
                    y_nudge=-1,
                )

    # 3) "フォント変更" buttons (y=632..662): 3 states at x=280..410, 690..820, 820..950!
    font_btns = [
        (280, 410, 0),
        (690, 820, 1),
        (820, 950, 2),
    ]
    for bx0, bx1, st in font_btns:
        bg_rgb, txt_col = STATE_COLORS[st]
        fill_solid_preserve_alpha(img, (bx0 + 29, 634, bx1 - 4, 660), bg_rgb)
        draw_text_centered(img, (bx0 + 27, 633, bx1 - 4, 661), "更换字体", txt_col, start_size=18, medium=True, y_nudge=-1)

    # 4) "フォント選択/FONT SELECT" popup header (x=0..270, y=670..700): white bar with snowflake at x=4..28
    fill_solid_preserve_alpha(img, (29, 673, 266, 698), WHITE_BG)
    draw_text_centered(img, (27, 672, 266, 699), "字体选择 / FONT", hdr_col, start_size=18, medium=True, y_nudge=-1)

    return img


# ==============================================================================
# 3. SYSTEM MENU (sys_*_M, sys_window_front) & CONFIRM DIALOGS (menu_*)
# ==============================================================================
SYS_CAPTIONS = {
    "sys_config_M": "- 更改游戏设置 -",
    "sys_exit_M": "- 退出游戏 -",
    "sys_hidewin_M": "- 暂时隐藏对话框 -",
    "sys_load_M": "- 读取游戏进度 -",
    "sys_return_M": "- 关闭菜单，继续游戏 -",
    "sys_save_M": "- 保存游戏进度 -",
    "sys_title_M": "- 返回标题画面 -",
    "sys_undo_M": "- 返回上一个选项 -",
}


def render_sys_caption(name: str, w: int, h: int) -> Image.Image:
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    txt = SYS_CAPTIONS[name]
    draw_text_centered(
        img,
        (4, 2, w - 4, h - 2),
        txt,
        (255, 255, 255, 255),
        start_size=38,
        medium=True,
        stroke_width=1,
        stroke_fill=(95, 190, 220, 230),
        glow=((70, 175, 215, 235), 5),
        y_nudge=-2,
    )
    return img


def render_sys_window_front(orig: Image.Image, edition: str = "base") -> Image.Image:
    img = orig.copy()
    # Top line is y=9..24; full title spans x=260..1660 (FD) or x=350..1570 (Base), y=25..78;
    # English subtitle is y=79..89; geometric arcs sit outside or y>=90.
    x_lo, x_hi = (250, 1670) if edition == "fd" else (350, 1570)
    title_txt = (
        "星辰恋曲的白色永恒 FHD Finale -白星之梦-"
        if edition == "fd"
        else "星辰恋曲的白色永恒 FHD Re:Eternity"
    )
    px = img.load()
    for y in range(25, 79):
        for x in range(x_lo, x_hi):
            px[x, y] = (0, 0, 0, 0)
    draw_text_centered(
        img,
        (x_lo + 10, 20, x_hi - 10, 80),
        title_txt,
        (255, 255, 255, 255),
        start_size=50,
        medium=True,
        stroke_width=1,
        stroke_fill=(95, 165, 200, 200),
        glow=((80, 170, 210, 190), 3),
        y_nudge=-1,
    )
    return img


MENU_MESSAGES = {
    "menu_del_mes": "确定要删除存档吗？",
    "menu_exit_mes": "确定要退出游戏吗？",
    "menu_init_mes": "确定要恢复默认设置吗？",
    "menu_ow_mes": "确定要覆盖此存档吗？",
    "menu_qload_mes": "确定要快速读档吗？",
    "menu_title_mes": "确定要返回标题画面吗？",
    "menu_undo_mes": "确定要返回上一个选项吗？",
}


def render_menu_message(name: str, w: int, h: int) -> Image.Image:
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw_text_centered(
        img,
        (2, 0, w - 2, h),
        MENU_MESSAGES[name],
        (255, 255, 255, 255),
        start_size=28,
        medium=True,
        shadow=(1, 1, (30, 35, 55, 200), 1),
        y_nudge=-1,
    )
    return img


def render_menu_yes_no(name: str, w: int, h: int) -> Image.Image:
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    txt = "是" if "yes" in name else "否"
    is_hover = name.endswith("_2")
    draw_text_centered(
        img,
        (4, 2, w - 4, h - 2),
        txt,
        (255, 255, 255, 255),
        start_size=34 if is_hover else 28,
        medium=True,
        glow=((120, 205, 240, 220), 4) if is_hover else None,
        shadow=(1, 1, (30, 35, 55, 210), 1),
        y_nudge=-1,
    )
    return img


def render_menu_bg(orig: Image.Image, edition: str = "base") -> Image.Image:
    img = orig.copy()
    # 1) Top white header bar (500x200): snowflakes at x=142..164 and x=336..358; wipe text x=165..335, y=4..28
    fill_solid_preserve_alpha(img, (165, 4, 335, 28), (255, 255, 255))
    hdr_col = (165, 206, 224, 255) if edition == "fd" else (214, 198, 224, 255)
    draw_text_centered(
        img,
        (165, 2, 335, 29),
        "确认 / Confirm",
        hdr_col,
        start_size=21,
        medium=True,
        y_nudge=-1,
    )
    # 2) Bottom checkbox label ("確認ダイアログを表示する"): checkbox square is at x=138..156, text at x=160..362, y=168..193
    inpaint_vertical_gradient(img, (160, 168, 368, 194), blur=2.0)
    draw_text_left(
        img,
        164,
        171,
        "显示确认对话框",
        (255, 255, 255, 255),
        19,
        max_w=200,
        medium=True,
        stroke_width=1,
        stroke_fill=(70, 82, 108, 220),
        shadow=(1, 1, (35, 45, 70, 180), 1),
    )
    return img


# ==============================================================================
# 4. QUICK-BAR TOOLTIPS (fc_*_help), sidewindow, x禁止, help_sys
# ==============================================================================
FC_HELP = {
    "fc_back_help": "对话记录",
    "fc_load_help": "读取存档",
    "fc_lock_help": "固定功能栏",
    "fc_play_help": "自动播放",
    "fc_qload_help": "快速读档",
    "fc_qsave_help": "快速存档",
    "fc_save_help": "保存进度",
    "fc_skip_help": "快进跳过",
    "fc_system_help": "打开菜单",
    "fc_voice_help": "重播语音",
    "fc_wincls_help": "隐藏对话框",
}


def render_fc_help(orig: Image.Image, name: str) -> Image.Image:
    img = orig.copy()
    w, h = img.size
    # Exact original white pill frame; keep 1px border, wipe interior cleanly
    fill_solid_preserve_alpha(img, (4, 2, w - 4, h - 2), (255, 255, 255))
    draw_text_centered(
        img,
        (4, 0, w - 4, h),
        FC_HELP[name],
        (82, 126, 152, 255),
        start_size=15,
        medium=True,
        y_nudge=-1,
    )
    return img


def render_sidewindow(orig: Image.Image) -> Image.Image:
    img = orig.copy()
    # 440x60 banner: keep outer border (2px) & reconstruct smooth lavender-cyan snowflake gradient inside
    inpaint_vertical_gradient(img, (18, 10, 422, 50), blur=3.0)
    draw_text_centered(
        img,
        (16, 6, 424, 54),
        "已快速存档",
        (255, 255, 255, 255),
        start_size=32,
        medium=True,
        stroke_width=2,
        stroke_fill=(110, 128, 165, 225),
        shadow=(1, 2, (50, 62, 92, 180), 2),
        y_nudge=-1,
    )
    return img


def render_x_kinshi(w: int, h: int) -> Image.Image:
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw_text_centered(
        img,
        (2, 2, w - 2, h - 2),
        "无法放大",
        (255, 255, 255, 255),
        start_size=38,
        medium=True,
        shadow=(1, 1, (20, 25, 40, 200), 1),
        y_nudge=-1,
    )
    return img


def render_help_sys(orig: Image.Image, edition: str = "base") -> Image.Image:
    img = orig.copy()
    # 1280x830 panel:
    # 1) Top white title bar (snowflakes at x=508..536 and x=744..772; text x=538..742, y=6..36)
    fill_solid_preserve_alpha(img, (538, 4, 742, 38), (255, 255, 255))
    hdr_col = (165, 206, 224, 255) if edition == "fd" else (206, 194, 218, 255)
    draw_text_centered(
        img,
        (536, 4, 744, 38),
        "操作说明 / Help",
        hdr_col,
        start_size=26,
        medium=True,
        y_nudge=-1,
    )

    # 2) Clean frosted gradient interior (preserves outer border & top title bar,
    #    zero vertical streaking, soft blended snowflake edges!)
    w, h = img.size
    grad = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gpx = grad.load()
    if edition == "fd":
        # FD Finale warm sage-gold -> soft aqua-blue gradient
        c_top, c_mid, c_bot = (204, 214, 196), (176, 208, 212), (146, 198, 222)
    else:
        # Base lavender -> sky-blue gradient
        c_top, c_mid, c_bot = (205, 186, 225), (184, 187, 223), (164, 199, 228)
    for y in range(44, h - 8):
        t = (y - 44) / max(1, (h - 52))
        if t < 0.5:
            u = t * 2.0
            c = (int(c_top[0]*(1-u)+c_mid[0]*u), int(c_top[1]*(1-u)+c_mid[1]*u), int(c_top[2]*(1-u)+c_mid[2]*u), 240)
        else:
            u = (t - 0.5) * 2.0
            c = (int(c_mid[0]*(1-u)+c_bot[0]*u), int(c_mid[1]*(1-u)+c_bot[1]*u), int(c_mid[2]*(1-u)+c_bot[2]*u), 240)
        for x in range(14, w - 14):
            gpx[x, y] = c
    # Feather edges gently so outer frame border stays crisp while ZERO old text ghosts through!
    mask = Image.new("L", (w, h), 0)
    md = ImageDraw.Draw(mask)
    md.rectangle([38, 48, w - 38, h - 14], fill=255)
    mask = mask.filter(ImageFilter.GaussianBlur(radius=8))
    img = Image.composite(grad, img, mask)

    stroke = (60, 68, 92, 230)
    shadow = (1, 1, (30, 38, 60, 180), 1)
    # Section headings
    draw_text_left(img, 68, 64, "触控 / 鼠标操作", (255, 255, 255, 255), 28, max_w=240, medium=True, stroke_width=1, stroke_fill=stroke, shadow=shadow)
    mouse_rows = [
        ("移动 / 拖动", "：移动指针 / 拖动浏览事件CG"),
        ("单击 / 左键", "：推进对话 / 确认选择 / 放大画面（FVP时）"),
        ("双指轻触 / 右键", "：显示或隐藏对话框 / 取消 / 缩小画面（FVP时）"),
        ("向上滑动 / 滚轮上", "：打开对话记录 / 放大画面（FVP时）"),
        ("向下滑动 / 滚轮下", "：推进对话 / 缩小画面（FVP时）"),
    ]
    y = 66
    for k, v in mouse_rows:
        draw_text_left(img, 322, y, k, (255, 255, 255, 255), 22, max_w=250, medium=True, stroke_width=1, stroke_fill=stroke, shadow=shadow)
        draw_text_left(img, 582, y, v, (255, 255, 255, 255), 22, max_w=640, medium=False, stroke_width=1, stroke_fill=stroke, shadow=shadow)
        y += 28

    draw_text_left(img, 68, 250, "快捷键 / 键盘操作", (255, 255, 255, 255), 28, max_w=245, medium=True, stroke_width=1, stroke_fill=stroke, shadow=shadow)
    key_rows = [
        ("Enter / Space", "：推进对话 / 确认选择"),
        ("Ctrl", "：按住快进文本 / 切换选项"),
        ("Shift", "：显示或隐藏对话框"),
        ("Alt + Enter", "：切换窗口与全屏模式"),
        ("方向键（↑）", "：打开对话记录 / 移动选项 / 放大画面"),
        ("方向键（→）", "：开启或关闭文本快进"),
        ("方向键（↓）", "：推进对话 / 移动选项 / 缩小画面"),
        ("方向键（←）", "：开启或关闭自动播放"),
        ("Esc / 返回键", "：打开系统菜单 / 取消返回"),
        ("F1", "：显示或隐藏对话框"),
        ("F2", "：返回上一个场景"),
        ("F4", "：切换窗口与全屏模式"),
        ("F5", "：快速读档（存在快速存档时）"),
        ("F6", "：快速存档"),
        ("F7", "：打开读档界面"),
        ("F8", "：打开存档界面"),
        ("F9", "：打开游戏设置"),
        ("F12", "：显示操作说明"),
    ]
    y = 252
    for k, v in key_rows:
        draw_text_left(img, 322, y, k, (255, 255, 255, 255), 22, max_w=250, medium=True, stroke_width=1, stroke_fill=stroke, shadow=shadow)
        draw_text_left(img, 582, y, v, (255, 255, 255, 255), 22, max_w=640, medium=False, stroke_width=1, stroke_fill=stroke, shadow=shadow)
        y += 30

    return img


# ==============================================================================
# 5. ALBUM / GALLERY (a_mas_p1, a_cg_p3, a_bu_cp1, a_sndt_*)
# ==============================================================================
def render_a_mas_p1(orig: Image.Image, edition: str = "base") -> Image.Image:
    img = orig.copy()
    WHITE_BG = (255, 255, 255)
    if edition == "fd":
        STATES = [
            ((93, 192, 245), (255, 255, 255, 255)),
            (WHITE_BG, (72, 178, 240, 255)),
            (WHITE_BG, (245, 185, 20, 255)),
        ]
    else:
        STATES = [
            ((121, 201, 224), (255, 255, 255, 255)),
            (WHITE_BG, (92, 184, 212, 255)),
            (WHITE_BG, (242, 142, 178, 255)),
        ]
    # Bottom 2 rows: y=390..420 ("HDエディション"), y=420..450 ("ORエディション"), 3 states × 200px wide
    for row_y, label in [(390, "HD重制版"), (420, "原版BGM")]:
        for st in range(3):
            x0 = st * 200
            x1 = x0 + 200
            bg_rgb, txt_col = STATES[st]
            fill_solid_preserve_alpha(img, (x0 + 30, row_y + 2, x1 - 4, row_y + 28), bg_rgb)
            draw_text_centered(img, (x0 + 28, row_y + 1, x1 - 4, row_y + 29), label, txt_col, start_size=19, medium=True, y_nudge=-1)
    return img


def render_a_cg_p3(w: int, h: int) -> Image.Image:
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    shadow = (1, 1, (15, 22, 35, 220), 1)
    # Right-aligned 2-line CG viewer hint matching original size & boldness
    line1 = "ESC / 返回：退出浏览"
    line2 = "轻触画面・Enter键・Ctrl键：切换下一张差分"
    f = get_font(30, medium=True)
    dummy = ImageDraw.Draw(Image.new("RGBA", (4, 4)))
    w1 = dummy.textbbox((0, 0), line1, font=f)[2]
    w2 = dummy.textbbox((0, 0), line2, font=f)[2]
    draw_text_left(img, w - w1 - 12, 4, line1, (255, 255, 255, 255), 30, medium=True, shadow=shadow)
    draw_text_left(img, w - w2 - 12, 42, line2, (255, 255, 255, 255), 30, medium=True, shadow=shadow)
    return img


def render_a_bu_cp1(orig: Image.Image, edition: str = "base") -> Image.Image:
    img = orig.copy()
    # Base (1500x720): 2 rows x 60px at y=240..360; FD (1500x780): 3 rows x 60px at y=240..420.
    px = orig.load()
    btn_bg = px[10, 252][:3]  # exact pill RGB sampled from original!
    d = ImageDraw.Draw(img)
    if edition == "fd":
        costume_rows = [
            ["制服", "制服+", "私服", "私服+", "私服++", "私服+++", "睡衣", "睡衣+", "泳装", "泳装+"],
            ["幼年", "振袖", "夏装", "围裙", "围裙+", "白大褂", "巫女装束", "宇航服", "女仆装", "女仆装+"],
            ["魔法少女", "魔法少女+", "白", "黑", "——"],
        ]
    else:
        costume_rows = [
            ["制服", "制服+", "私服", "私服+", "睡衣", "睡衣+", "泳装", "振袖", "体操服", "围裙"],
            ["围裙+", "白大褂", "巫女服", "宇航服", "女仆装", "女仆装+", "——"],
        ]
    for row_i, row_labels in enumerate(costume_rows):
        y0 = 240 + row_i * 60
        y1 = y0 + 60
        for col_i, lbl in enumerate(row_labels):
            x0 = col_i * 150
            x1 = x0 + 150
            d.rectangle([x0 + 8, y0 + 8, x1 - 8, y1 - 8], fill=(btn_bg[0], btn_bg[1], btn_bg[2], 255))
            draw_text_centered(
                img,
                (x0 + 4, y0 + 2, x1 - 4, y1 - 2),
                lbl,
                (255, 255, 255, 255),
                start_size=26,
                medium=True,
                y_nudge=-1,
            )
    return img


# Japanese BGM track title overlays (a_sndt_01..60; skip pure-English tracks!)
BGM_TITLES_CHS = {
    "a_sndt_02": "永久起舞的雪之诗",
    "a_sndt_03": "崭新的开始",
    "a_sndt_05": "无论何时，与大家一起",
    "a_sndt_07": "黄昏的练习曲",
    "a_sndt_08": "缘之夜",
    "a_sndt_09": "能力者的假日",
    "a_sndt_10": "在雪空歌唱的少女们",
    "a_sndt_11": "童话物语",
    "a_sndt_12": "在星天宫的庭院 -Astralair arrange-",
    "a_sndt_13": "少女的亢奋时刻！",
    "a_sndt_14": "梦色☆雪色",
    "a_sndt_15": "惩罚时间！",
    "a_sndt_16": "能力者们",
    "a_sndt_18": "雪幻的灵药",
    "a_sndt_19": "指尖共鸣",
    "a_sndt_20": "在飞舞的雪中闪耀",
    "a_sndt_21": "感质的思念",
    "a_sndt_22": "粉雪的妖精 -everyday arrange-",
    "a_sndt_23": "躁动不安的心跳",
    "a_sndt_24": "预知",
    "a_sndt_26": "雪空的挽歌",
    "a_sndt_28": "纯白世界的因果律",
    "a_sndt_29": "苍穹飞舞的光辉碎片",
    "a_sndt_30": "悠久的旋律",
    "a_sndt_31": "超能力效应",
    "a_sndt_33": "女武神的咆哮",
    "a_sndt_35": "内心深处的孩童",
    "a_sndt_36": "纯白的天空",
    "a_sndt_38": "纯白的境界线 ～欢迎回来～",
    "a_sndt_39": "遥远群星的记忆",
    "a_sndt_40": "粉雪的妖精",
    "a_sndt_41": "永久起舞的雪之诗 II",
    "a_sndt_42": "温柔的结晶",
    "a_sndt_44": "直到冬日终结之时",
    "a_sndt_45": "将一切染上白雪 ～never ending snow～",
    "a_sndt_46": "永远",
    "a_sndt_47": "那份思念，直至无限",
    "a_sndt_48": "比白雪更加温柔",
    "a_sndt_49": "深雪",
    "a_sndt_51": "拥抱季节 -arrange-",
    "a_sndt_53": "雪之妖精之歌 -arrange-",
    "a_sndt_54": "星辰咏叹调 -arrange-",
    "a_sndt_56": "雪之妖精之歌 ～Never ending love song～ -inst-",
    "a_sndt_57": "雪之妖精之歌",
    "a_sndt_58": "拥抱季节 ～blooming white love～",
    "a_sndt_59": "雪之妖精之歌 ～Never ending love song～",
    "a_sndt_60": "After snow -白色永恒-",
}


# FD Finale Japanese BGM track titles (a_sndt_01..76; 61 JP tracks, 15 pure-English skipped!)
FD_BGM_TITLES_CHS = {
    "a_sndt_01": "欢欣之境",
    "a_sndt_02": "悠久的小夜曲",
    "a_sndt_03": "崭新世界的开端",
    "a_sndt_04": "淡雪的风景",
    "a_sndt_05": "寻找幸福的碎片",
    "a_sndt_06": "梦中憧憬的日常",
    "a_sndt_07": "白星之梦",
    "a_sndt_09": "虚幻之雪",
    "a_sndt_11": "Pathetic. ～邂逅～",
    "a_sndt_12": "Pathetic. ～思念～",
    "a_sndt_13": "雪声",
    "a_sndt_14": "樱花抄",
    "a_sndt_15": "粉雪的妖精 -Grand Finale arrange-",
    "a_sndt_16": "以魔法少女月叶之名！",
    "a_sndt_17": "欢欣之境 -arrange-",
    "a_sndt_18": "白色樱花绽放 -arrange-",
    "a_sndt_19": "Dreams come true -繁花盛开的地球之下- -arrange-",
    "a_sndt_20": "欢欣之境 -fortune arrange-",
    "a_sndt_21": "雪之妖精之歌 -inst-",
    "a_sndt_23": "雪之妖精之歌 ～elfin'Lied of snowy lullaby.～",
    "a_sndt_24": "白色樱花绽放",
    "a_sndt_25": "Dream come true -繁花盛开的地球之下-",
    "a_sndt_28": "崭新的开始",
    "a_sndt_30": "黄昏的练习曲",
    "a_sndt_31": "缘之夜",
    "a_sndt_32": "能力者的假日",
    "a_sndt_33": "在雪空歌唱的少女们",
    "a_sndt_34": "童话物语",
    "a_sndt_35": "在星天宫的庭院 -Astralair arrange-",
    "a_sndt_36": "少女的亢奋时刻！",
    "a_sndt_37": "梦色☆雪色",
    "a_sndt_38": "惩罚时间！",
    "a_sndt_39": "能力者们",
    "a_sndt_41": "雪幻的灵药",
    "a_sndt_42": "指尖共鸣",
    "a_sndt_43": "在飞舞的雪中闪耀",
    "a_sndt_44": "感质的思念",
    "a_sndt_45": "粉雪的妖精 -everyday arrange-",
    "a_sndt_46": "躁动不安的心跳",
    "a_sndt_47": "预知",
    "a_sndt_49": "雪空的挽歌",
    "a_sndt_51": "纯白世界的因果律",
    "a_sndt_52": "苍穹飞舞的光辉碎片",
    "a_sndt_53": "悠久的旋律",
    "a_sndt_54": "超能力效应",
    "a_sndt_56": "女武神的咆哮",
    "a_sndt_58": "内心深处的孩童",
    "a_sndt_59": "纯白的天空",
    "a_sndt_61": "纯白的境界线 ～欢迎回来～",
    "a_sndt_62": "遥远群星的记忆",
    "a_sndt_63": "粉雪的妖精",
    "a_sndt_64": "永久起舞的雪之诗 II",
    "a_sndt_65": "温柔的结晶",
    "a_sndt_67": "直到冬日终结之时",
    "a_sndt_68": "将一切染上白雪 ～never ending snow～",
    "a_sndt_69": "那份思念，直至无限",
    "a_sndt_70": "永远",
    "a_sndt_71": "比白雪更加温柔",
    "a_sndt_74": "雪之妖精之歌 ～Never ending love song～ -inst-",
    "a_sndt_75": "雪之妖精之歌",
    "a_sndt_76": "雪之妖精之歌 ～Never ending love song～",
}


def render_bgm_title(name: str, w: int, h: int, title_map: dict[str, str]) -> Image.Image:
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw_text_left(
        img,
        4,
        4,
        title_map[name],
        (255, 255, 255, 255),
        24,
        max_w=w - 10,
        medium=True,
        shadow=(1, 1, (20, 28, 45, 210), 1),
    )
    return img


# ==============================================================================
# CONTACT SHEET GENERATOR (Before vs After)
# ==============================================================================
def make_ba_sheet(
    pairs: list[tuple[str, Image.Image, Image.Image]],
    out_path: Path,
    cols: int = 2,
    cell_w: int = 920,
    cell_h: int = 220,
) -> None:
    rows = (len(pairs) + cols - 1) // cols
    sheet = Image.new("RGBA", (cols * cell_w, max(1, rows) * cell_h), (24, 28, 38, 255))
    draw = ImageDraw.Draw(sheet)
    f_lbl = get_font(16, medium=True)
    half_w = (cell_w - 24) // 2
    max_h = cell_h - 34

    for idx, (name, before, after) in enumerate(pairs):
        r, c = divmod(idx, cols)
        x0, y0 = c * cell_w, r * cell_h
        draw.rectangle([x0 + 3, y0 + 3, x0 + cell_w - 4, y0 + cell_h - 4], fill=(38, 44, 58, 255), outline=(88, 98, 120, 255))
        draw.text((x0 + 10, y0 + 6), f"{name} ({before.width}x{before.height})  [BEFORE -> AFTER]", fill=(255, 232, 130, 255), font=f_lbl)
        scale = min(1.0, half_w / max(before.width, 1), max_h / max(before.height, 1))
        nw, nh = max(1, int(before.width * scale)), max(1, int(before.height * scale))
        tb = before.resize((nw, nh), Image.Resampling.LANCZOS) if scale < 1.0 else before
        ta = after.resize((nw, nh), Image.Resampling.LANCZOS) if scale < 1.0 else after
        sheet.alpha_composite(tb, (x0 + 8, y0 + 28))
        draw.line([(x0 + half_w + 12, y0 + 26), (x0 + half_w + 12, y0 + cell_h - 6)], fill=(110, 125, 150, 255), width=2)
        sheet.alpha_composite(ta, (x0 + half_w + 16, y0 + 28))

    sheet.convert("RGB").save(out_path, optimize=True)
    print(f"Saved preview sheet: {out_path} ({len(pairs)} pairs, {sheet.size})")


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate Simplified Chinese UI bitmap overrides.")
    parser.add_argument("--edition", choices=["base", "fd"], default="base")
    parser.add_argument("--source", type=Path, default=None)
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args()

    edition = args.edition
    cfg = EDITION_CONFIG[edition]
    game_dir: Path = args.source or cfg["game_dir"]
    out_dir: Path = args.out or cfg["out_dir"]
    strings_src: Path = cfg["strings_file"]
    preview_prefix: str = cfg["preview_prefix"]

    out_dir.mkdir(parents=True, exist_ok=True)
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)

    reader = GraphBinReader(game_dir / "graph.bin")
    manifest_entries: list[dict] = []
    originals: dict[str, Image.Image] = {}
    localized: dict[str, Image.Image] = {}

    def record(name: str, orig_img: Image.Image, new_img: Image.Image, meta: dict, category: str) -> None:
        assert new_img.size == (meta["width"], meta["height"]), f"Dim mismatch for {name}: {new_img.size} vs {(meta['width'], meta['height'])}"
        out_png = out_dir / f"{name}.png"
        if meta["nvsg_type"] == 0:
            new_img.convert("RGB").save(out_png, optimize=True)
        else:
            new_img.save(out_png, optimize=True)
        entry = dict(meta)
        entry["category"] = category
        entry["file"] = f"{name}.png"
        entry["pak_key"] = f"graph/{name}"
        manifest_entries.append(entry)
        originals[name] = orig_img
        localized[name] = new_img

    # 1. Config sheets & parts
    s1_orig, s1_meta = reader.read("opt_sheet1")
    s2_orig, s2_meta = reader.read("opt_sheet2")
    record("opt_sheet1", s1_orig, render_opt_sheet1(s1_orig, s2_orig, edition), s1_meta, "config")
    record("opt_sheet2", s2_orig, render_opt_sheet2(s2_orig, s1_orig, edition), s2_meta, "config")

    op_orig, op_meta = reader.read("opt_parts")
    record("opt_parts", op_orig, render_opt_parts(op_orig, edition), op_meta, "config")

    # 2. Config tooltips opt_001..opt_037
    for name in sorted(OPT_TOOLTIPS.keys()):
        o, m = reader.read(name)
        record(name, o, render_opt_tooltip(name, m["width"], m["height"], edition), m, "config_tooltip")

    # 3. System menu captions & header
    for name in sorted(SYS_CAPTIONS.keys()):
        o, m = reader.read(name)
        record(name, o, render_sys_caption(name, m["width"], m["height"]), m, "system_menu")
    swf_o, swf_m = reader.read("sys_window_front")
    record("sys_window_front", swf_o, render_sys_window_front(swf_o, edition), swf_m, "system_menu")

    # 4. Confirm dialogs
    mb_o, mb_m = reader.read("menu_bg")
    record("menu_bg", mb_o, render_menu_bg(mb_o, edition), mb_m, "confirm_dialog")
    for name in sorted(MENU_MESSAGES.keys()):
        o, m = reader.read(name)
        record(name, o, render_menu_message(name, m["width"], m["height"]), m, "confirm_dialog")
    for name in ["menu_yes_1", "menu_yes_2", "menu_no_1", "menu_no_2"]:
        o, m = reader.read(name)
        record(name, o, render_menu_yes_no(name, m["width"], m["height"]), m, "confirm_dialog")

    # 5. Quick-bar help tooltips & notifications / help
    for name in sorted(FC_HELP.keys()):
        o, m = reader.read(name)
        record(name, o, render_fc_help(o, name), m, "quick_bar")
    sw_o, sw_m = reader.read("sidewindow")
    record("sidewindow", sw_o, render_sidewindow(sw_o), sw_m, "notification")
    xk_o, xk_m = reader.read("x禁止")
    record("x禁止", xk_o, render_x_kinshi(xk_m["width"], xk_m["height"]), xk_m, "misc")
    hs_o, hs_m = reader.read("help_sys")
    record("help_sys", hs_o, render_help_sys(hs_o, edition), hs_m, "help")

    # 6. Album / Gallery & BGM titles
    am_o, am_m = reader.read("a_mas_p1")
    record("a_mas_p1", am_o, render_a_mas_p1(am_o, edition), am_m, "album")
    ac_o, ac_m = reader.read("a_cg_p3")
    record("a_cg_p3", ac_o, render_a_cg_p3(ac_m["width"], ac_m["height"]), ac_m, "album")
    ab_o, ab_m = reader.read("a_bu_cp1")
    record("a_bu_cp1", ab_o, render_a_bu_cp1(ab_o, edition), ab_m, "album")
    bgm_titles = FD_BGM_TITLES_CHS if edition == "fd" else BGM_TITLES_CHS
    for name in sorted(bgm_titles.keys()):
        o, m = reader.read(name)
        record(name, o, render_bgm_title(name, m["width"], m["height"], bgm_titles), m, "album_bgm")

    # Write manifest for patch.pak packer
    manifest = {
        "version": 1,
        "edition": edition,
        "font": "LXGW WenKai (Regular / Medium)",
        "total_overrides": len(manifest_entries),
        "entries": manifest_entries,
    }
    manifest_path = out_dir / "l10n_manifest.json"
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=2)
    # Also copy edition strings JSON alongside manifest for patch.pak!
    if strings_src.exists():
        (out_dir / strings_src.name).write_bytes(strings_src.read_bytes())

    print(f"[{edition}] Generated {len(manifest_entries)} localized UI PNGs + {manifest_path}")

    # Generate high-res Before-vs-After preview contact sheets for visual inspection!
    make_ba_sheet(
        [
            ("opt_sheet1 (Settings Main)", originals["opt_sheet1"], localized["opt_sheet1"]),
            ("opt_sheet2 (Character Settings)", originals["opt_sheet2"], localized["opt_sheet2"]),
            ("opt_parts (Buttons & Tabs)", originals["opt_parts"].crop((0, 0, 1890, 700)), localized["opt_parts"].crop((0, 0, 1890, 700))),
        ],
        PREVIEW_DIR / f"{preview_prefix}config_sheets.png",
        cols=1,
        cell_w=1920,
        cell_h=560,
    )
    localized["opt_sheet1"].convert("RGB").save(PREVIEW_DIR / f"{preview_prefix}opt_sheet1_full.png", optimize=True)
    localized["opt_parts"].crop((0, 0, 1890, 705)).save(PREVIEW_DIR / f"{preview_prefix}opt_parts_full.png", optimize=True)

    tip_keys = ["opt_001", "opt_002", "opt_004", "opt_007", "opt_012", "opt_017", "opt_023", "opt_025", "opt_029", "opt_031", "opt_033", "opt_034", "opt_036", "opt_037"]
    make_ba_sheet([(k, originals[k], localized[k]) for k in tip_keys], PREVIEW_DIR / f"{preview_prefix}config_tooltips.png", cols=2, cell_w=1100, cell_h=170)

    sm_keys = [
        "menu_bg", "menu_exit_mes", "menu_ow_mes", "menu_del_mes", "menu_init_mes", "menu_title_mes", "menu_yes_1", "menu_yes_2", "menu_no_1", "menu_no_2",
        "sys_config_M", "sys_save_M", "sys_load_M", "sys_exit_M", "sys_return_M", "sys_window_front",
    ]
    make_ba_sheet([(k, originals[k], localized[k]) for k in sm_keys], PREVIEW_DIR / f"{preview_prefix}sys_menu_dialogs.png", cols=2, cell_w=1040, cell_h=170)

    bgm_sample = ["a_sndt_01", "a_sndt_07", "a_sndt_16", "a_sndt_61"] if edition == "fd" else ["a_sndt_02", "a_sndt_12", "a_sndt_45"]
    fh_keys = [
        "fc_save_help", "fc_load_help", "fc_qsave_help", "fc_back_help", "fc_play_help", "fc_skip_help",
        "fc_system_help", "fc_wincls_help", "sidewindow", "x禁止",
        "a_cg_p3",
    ] + bgm_sample
    make_ba_sheet([(k, originals[k], localized[k]) for k in fh_keys], PREVIEW_DIR / f"{preview_prefix}fc_and_misc.png", cols=2, cell_w=1040, cell_h=130)

    costume_crop_h = 425 if edition == "fd" else 365
    make_ba_sheet(
        [
            ("help_sys (Controls Guide)", originals["help_sys"], localized["help_sys"]),
            ("a_mas_p1 (Album BGM Switch)", originals["a_mas_p1"].crop((0, 380, 620, 450)), localized["a_mas_p1"].crop((0, 380, 620, 450))),
            ("a_bu_cp1 (Bustshot Costumes)", originals["a_bu_cp1"].crop((0, 235, 1500, costume_crop_h)), localized["a_bu_cp1"].crop((0, 235, 1500, costume_crop_h))),
        ],
        PREVIEW_DIR / f"{preview_prefix}help_and_album.png",
        cols=1,
        cell_w=1800,
        cell_h=480,
    )


if __name__ == "__main__":
    main()
