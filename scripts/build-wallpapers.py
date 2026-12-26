#!/usr/bin/env python3
"""Build VibeOS VWP1 (480x300 RGB565) wallpapers for AppFS (/share/wallpapers).

Binary VWP1 format (288,008 bytes for 480x300):
    bytes 0..3 : ASCII magic "VWP1"
    bytes 4..5 : uint16 little-endian width
    bytes 6..7 : uint16 little-endian height
    bytes 8..  : width * height little-endian uint16 RGB565 pixels

Usage:
    python3 scripts/build-wallpapers.py assets/wallpapers build/appdir/share/wallpapers
"""
import argparse
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys

try:
    import numpy as np
except ImportError:
    np = None

try:
    from PIL import Image
except ImportError:
    Image = None

DEFAULT_W = 480
DEFAULT_H = 300
IMAGE_EXTS = {".png", ".jpg", ".jpeg", ".webp", ".bmp"}

THEME_SLUGS = (
    "glacier",
    "midnight",
    "synthwave",
    "sakura",
    "forest",
    "amber",
    "cyberpunk",
    "nordic",
    "espresso",
    "paper",
)

# 4x4 Bayer ordered dithering matrix normalized to [-0.5, +0.5)
BAYER4 = (
    ( 0,  8,  2, 10),
    (12,  4, 14,  6),
    ( 3, 11,  1,  9),
    (15,  7, 13,  5),
)


# ---------------------------------------------------------------------------
# VWP1 encoding with ordered 4x4 Bayer dithering (eliminates 16-bit banding)
# ---------------------------------------------------------------------------

def encode_vwp1_rgb888(rgb_bytes, width, height):
    """Convert raw RGB888 bytes (width*height*3) into VWP1 bytes with dithering."""
    header = struct.pack("<4sHH", b"VWP1", width, height)
    if np is not None:
        arr = np.frombuffer(rgb_bytes, dtype=np.uint8).reshape((height, width, 3)).astype(np.float32)
        bayer = (np.array(BAYER4, dtype=np.float32) + 0.5) / 16.0 - 0.5
        tile_y = (height + 3) // 4
        tile_x = (width + 3) // 4
        dither = np.tile(bayer, (tile_y, tile_x))[:height, :width]
        # Quantization steps: 5-bit R/B step = 8, 6-bit G step = 4
        r = np.clip(arr[:, :, 0] + dither * 7.5, 0.0, 255.0).astype(np.uint16)
        g = np.clip(arr[:, :, 1] + dither * 3.75, 0.0, 255.0).astype(np.uint16)
        b = np.clip(arr[:, :, 2] + dither * 7.5, 0.0, 255.0).astype(np.uint16)
        rgb565 = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        return header + rgb565.astype("<u2").tobytes()

    out = bytearray(header)
    pack_u16 = struct.Struct("<H").pack_into
    buf = bytearray(width * height * 2)
    idx = 0
    off = 0
    for y in range(height):
        brow = BAYER4[y & 3]
        for x in range(width):
            d = (brow[x & 3] + 0.5) / 16.0 - 0.5
            r = min(255, max(0, int(rgb_bytes[idx] + d * 7.5)))
            g = min(255, max(0, int(rgb_bytes[idx + 1] + d * 3.75)))
            b = min(255, max(0, int(rgb_bytes[idx + 2] + d * 7.5)))
            val = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            pack_u16(buf, off, val)
            idx += 3
            off += 2
    out.extend(buf)
    return bytes(out)


def write_vwp1_atomic(path, payload):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_bytes(payload)
    tmp.replace(path)


# ---------------------------------------------------------------------------
# External image loader (Pillow -> ImageMagick -> FFmpeg)
# ---------------------------------------------------------------------------

def load_and_crop_image(src_path, width, height):
    """Load an image file, center-crop to width:height aspect, resize to RGB888."""
    src_path = Path(src_path)
    expected = width * height * 3

    if Image is not None:
        with Image.open(src_path) as img:
            img = img.convert("RGB")
            sw, sh = img.size
            if sw * height > sh * width:
                new_w = max(1, int(round(sh * width / height)))
                left = (sw - new_w) // 2
                img = img.crop((left, 0, left + new_w, sh))
            else:
                new_h = max(1, int(round(sw * height / width)))
                top = (sh - new_h) // 2
                img = img.crop((0, top, sw, top + new_h))
            resample = getattr(Image, "Resampling", Image).LANCZOS
            img = img.resize((width, height), resample)
            raw = img.tobytes()
            if len(raw) == expected:
                return raw

    magick = shutil.which("magick") or shutil.which("convert")
    if magick:
        cmd = [
            magick,
            str(src_path),
            "-auto-orient",
            "-filter", "Lanczos",
            "-resize", f"{width}x{height}^",
            "-gravity", "center",
            "-extent", f"{width}x{height}",
            "-colorspace", "sRGB",
            "-depth", "8",
            "rgb:-",
        ]
        res = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if len(res.stdout) == expected:
            return res.stdout

    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg:
        cmd = [
            ffmpeg, "-v", "error", "-i", str(src_path),
            "-vf", f"scale={width}:{height}:force_original_aspect_ratio=increase,crop={width}:{height}",
            "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-",
        ]
        res = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if len(res.stdout) == expected:
            return res.stdout

    raise RuntimeError(
        f"Cannot convert {src_path}: install Pillow, ImageMagick ('magick'), or ffmpeg"
    )


# ---------------------------------------------------------------------------
# High-craft procedural artwork generators for all 10 VibeOS themes
# ---------------------------------------------------------------------------

def _hex_rgb(c):
    return ((c >> 16) & 255, (c >> 8) & 255, c & 255)


def _np_smoothstep(edge0, edge1, x):
    t = np.clip((x - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def _np_blend(dst, color, alpha):
    a = np.clip(alpha, 0.0, 1.0)
    if a.ndim == 2:
        a = a[:, :, None]
    col = np.array(color, dtype=np.float32).reshape((1, 1, 3))
    return dst * (1.0 - a) + col * a


def _np_ridge(xn, freqs, amps, phases):
    h = np.zeros_like(xn)
    for f, a, p in zip(freqs, amps, phases):
        h += a * np.sin(xn * f * math.tau + p)
    return h


def _np_stars(canvas, width, height, seed, count, max_y_frac, tint=(240, 248, 255)):
    rng = np.random.default_rng(seed)
    max_y = max(1, int(height * max_y_frac))
    xs = rng.integers(1, max(2, width - 1), size=count)
    ys = rng.integers(1, max(2, max_y - 1), size=count)
    bright = rng.uniform(0.35, 1.0, size=count).astype(np.float32)
    col = np.array(tint, dtype=np.float32)
    for x, y, b in zip(xs, ys, bright):
        canvas[y, x] = np.clip(canvas[y, x] * (1.0 - b) + col * b, 0.0, 255.0)
        if b > 0.78:
            hb = b * 0.35
            for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                canvas[y + dy, x + dx] = np.clip(
                    canvas[y + dy, x + dx] * (1.0 - hb) + col * hb, 0.0, 255.0
                )


def _procedural_numpy(slug, width, height):
    xs = np.linspace(0.0, 1.0, width, dtype=np.float32)
    ys = np.linspace(0.0, 1.0, height, dtype=np.float32)
    X, Y = np.meshgrid(xs, ys)
    aspect = float(width) / float(height)

    def vgrad(top_hex, bot_hex, power=1.0):
        t = (Y ** power)[:, :, None]
        c0 = np.array(_hex_rgb(top_hex), dtype=np.float32).reshape((1, 1, 3))
        c1 = np.array(_hex_rgb(bot_hex), dtype=np.float32).reshape((1, 1, 3))
        return c0 * (1.0 - t) + c1 * t

    if slug == "glacier":
        # Luminous alpine ice peaks & crystalline aurora ribbons
        img = vgrad(0x07122b, 0x1e5ea8, 0.9)
        # Diagonal arctic aurora ribbon
        ribbon1 = np.exp(-((Y - (0.28 + 0.10 * np.sin(X * 5.2 + 0.6) + 0.04 * np.cos(X * 11.0))) / 0.11) ** 2)
        ribbon2 = np.exp(-((Y - (0.36 + 0.08 * np.cos(X * 4.1 - 0.8))) / 0.16) ** 2)
        img = _np_blend(img, (90, 220, 255), ribbon1 * 0.42 * (0.5 + 0.5 * np.sin(X * 3.14)))
        img = _np_blend(img, (165, 210, 255), ribbon2 * 0.28)
        # Soft glacial sun glow
        glow = np.exp(-(((X - 0.72) * aspect) ** 2 + (Y - 0.24) ** 2) / 0.18)
        img = _np_blend(img, (215, 245, 255), glow * 0.45)
        # Layered sharp crystalline mountain peaks
        peaks = [
            (0.60, (1.1, 2.7, 5.4), (0.09, 0.04, 0.015), (0.4, 1.7, 2.3), (38, 92, 160), (145, 212, 250)),
            (0.70, (1.5, 3.2, 6.8), (0.08, 0.035, 0.014), (1.9, 0.3, 4.1), (20, 56, 114), (86, 165, 232)),
            (0.81, (1.8, 4.1, 8.2), (0.065, 0.028, 0.01), (3.1, 2.5, 0.9), (10, 30, 70), (48, 114, 186)),
        ]
        for base, freqs, amps, phases, body_col, rim_col in peaks:
            ridge = base - np.abs(_np_ridge(xs, freqs, amps, phases))
            ridge2d = ridge[None, :]
            mask = _np_smoothstep(ridge2d - 0.004, ridge2d + 0.004, Y)
            rim = np.exp(-((Y - ridge2d) / 0.018) ** 2) * mask
            shade = np.clip((Y - ridge2d) / 0.22, 0.0, 1.0)
            layer = np.array(body_col, dtype=np.float32) * (1.0 - 0.35 * shade[:, :, None])
            img = img * (1.0 - mask[:, :, None]) + layer * mask[:, :, None]
            img = _np_blend(img, rim_col, rim * 0.65)
        # Subtle glass facet sheen
        facet = np.clip(0.5 + 0.5 * np.sin((X * 2.4 - Y * 1.1) * math.pi), 0.0, 1.0) ** 4
        img = _np_blend(img, (200, 242, 255), facet * 0.08)

    elif slug == "midnight":
        # Starfield cosmos, cyan aurora, crescent moon halo & dark water mirror
        img = vgrad(0x030712, 0x0f2544, 1.15)
        nebula = np.exp(-(((X - 0.32) * aspect) ** 2 + ((Y - 0.34) * 1.4) ** 2) / 0.22)
        img = _np_blend(img, (22, 108, 152), nebula * 0.42)
        aurora = np.exp(-((Y - (0.30 + 0.09 * np.sin(X * 6.0 + 0.5) + 0.04 * np.sin(X * 13.0))) / 0.085) ** 2)
        aurora *= (0.45 + 0.55 * np.sin(X * 4.5 + 0.3) ** 2)
        img = _np_blend(img, (34, 211, 238), aurora * 0.48)
        img = _np_blend(img, (96, 165, 250), aurora * 0.20 * (1.0 - X))
        # Crescent moon + soft halo
        mx, my = 0.78, 0.22
        d_moon = np.sqrt(((X - mx) * aspect) ** 2 + (Y - my) ** 2)
        d_cut = np.sqrt(((X - (mx + 0.022)) * aspect) ** 2 + (Y - (my - 0.010)) ** 2)
        halo = np.exp(-(d_moon ** 2) / 0.045)
        img = _np_blend(img, (125, 230, 255), halo * 0.35)
        crescent = (1.0 - _np_smoothstep(0.052, 0.058, d_moon)) * _np_smoothstep(0.044, 0.050, d_cut)
        img = _np_blend(img, (236, 250, 255), crescent * 0.95)
        _np_stars(img, width, height, seed=101, count=190, max_y_frac=0.66, tint=(224, 246, 255))
        # Distant dark islands & reflective horizon water
        horizon = 0.68
        ridge = horizon - 0.05 * np.abs(_np_ridge(xs, (1.6, 3.8, 7.5), (0.6, 0.3, 0.15), (0.8, 2.2, 1.1)))
        land = _np_smoothstep(ridge[None, :] - 0.004, ridge[None, :] + 0.004, Y) * (Y < horizon)
        img = _np_blend(img, (6, 13, 26), land)
        water = _np_smoothstep(horizon - 0.005, horizon + 0.005, Y)
        ripple = 0.5 + 0.5 * np.sin(Y * 140.0 + np.sin(X * 18.0) * 1.4)
        shimmer = np.exp(-((X - mx) / 0.085) ** 2) * ripple * water * (1.0 - (Y - horizon) * 1.6)
        water_col = vgrad(0x091a32, 0x040914, 1.0)
        img = img * (1.0 - water[:, :, None]) + water_col * water[:, :, None]
        img = _np_blend(img, (64, 220, 245), np.clip(shimmer, 0.0, 1.0) * 0.55)

    elif slug == "synthwave":
        # Outrun retro-futuristic striped sunset, mountains & perspective laser grid
        img = vgrad(0x0c0322, 0x561058, 0.85)
        horizon = 0.60
        # Hot magenta horizon bloom
        hglow = np.exp(-((Y - horizon) / 0.14) ** 2)
        img = _np_blend(img, (244, 63, 158), hglow * 0.55)
        _np_stars(img, width, height, seed=202, count=140, max_y_frac=0.48, tint=(255, 224, 250))
        # Iconic striped retro sun
        sx, sy, sr = 0.50, 0.44, 0.19
        dsun = np.sqrt(((X - sx) * aspect) ** 2 + (Y - sy) ** 2)
        sun_mask = (1.0 - _np_smoothstep(sr - 0.006, sr + 0.006, dsun)) * (Y < horizon)
        # Cut horizontal scanline slices in lower half of the sun
        stripe_phase = np.sin((Y - sy) * 145.0)
        stripe_cut = np.where(Y > sy + 0.02, _np_smoothstep(-0.35 + (Y - sy) * 3.0, 0.15 + (Y - sy) * 3.0, stripe_phase), 1.0)
        sun_mask *= stripe_cut
        sun_t = np.clip((Y - (sy - sr)) / (2.0 * sr), 0.0, 1.0)[:, :, None]
        sun_col = np.array([255, 232, 84], dtype=np.float32) * (1.0 - sun_t) + np.array([244, 42, 146], dtype=np.float32) * sun_t
        img = img * (1.0 - sun_mask[:, :, None]) + sun_col * sun_mask[:, :, None]
        # Twin mountain ranges silhouetted against sun
        mtn = horizon - 0.11 * np.abs(_np_ridge(xs, (1.4, 3.1, 6.2), (0.65, 0.35, 0.18), (0.5, 2.0, 0.9)))
        mtn = mtn * (0.85 + 0.15 * np.abs(xs - 0.5) * 2.0)
        mtn_mask = _np_smoothstep(mtn[None, :] - 0.004, mtn[None, :] + 0.004, Y) * (Y < horizon)
        mtn_rim = np.exp(-((Y - mtn[None, :]) / 0.010) ** 2) * mtn_mask
        img = _np_blend(img, (24, 9, 46), mtn_mask)
        img = _np_blend(img, (56, 242, 255), mtn_rim * 0.55)
        # Perspective neon laser grid below horizon
        ground = _np_smoothstep(horizon - 0.003, horizon + 0.003, Y)
        gbg = vgrad(0x1b0736, 0x0b0318, 1.0)
        img = img * (1.0 - ground[:, :, None]) + gbg * ground[:, :, None]
        dy = np.maximum(Y - horizon, 0.006)
        z = 0.24 / dy
        u = (X - 0.5) * z * 2.6
        gx = np.abs(u - np.round(u))
        gz = np.abs(z * 1.4 - np.round(z * 1.4))
        line_x = np.exp(-((gx / (0.045 * np.clip(z * 0.18, 0.35, 1.6))) ** 2))
        line_z = np.exp(-((gz / 0.055) ** 2))
        grid_glow = np.clip(np.maximum(line_x, line_z), 0.0, 1.0) * ground * np.clip(1.3 - dy * 1.4, 0.25, 1.0)
        img = _np_blend(img, (244, 63, 158), grid_glow * 0.85)
        img = _np_blend(img, (56, 242, 255), np.exp(-((Y - horizon) / 0.008) ** 2) * 0.90)

    elif slug == "sakura":
        # Pastel dusk-to-blossom sky, Mount Fuji silhouette, floating petals & bokeh
        img = vgrad(0x5a2344, 0xf7bfd2, 0.82)
        # Warm rosy dawn glow
        glow = np.exp(-(((X - 0.52) * aspect) ** 2 + (Y - 0.56) ** 2) / 0.26)
        img = _np_blend(img, (255, 232, 224), glow * 0.52)
        # Iconic Mount Fuji silhouette + snow cap
        fuji_x = np.abs(xs - 0.52)
        fuji_y = 0.44 + 0.32 * (1.0 - np.exp(-((fuji_x / 0.20) ** 1.45)))
        fuji_y = np.maximum(fuji_y, 0.46)
        fuji_mask = _np_smoothstep(fuji_y[None, :] - 0.005, fuji_y[None, :] + 0.005, Y)
        img = _np_blend(img, (112, 62, 92), fuji_mask * 0.88)
        snow_line = 0.555 + 0.015 * np.sin(xs * 48.0)
        snow_mask = fuji_mask * (1.0 - _np_smoothstep(snow_line[None, :] - 0.006, snow_line[None, :] + 0.006, Y))
        img = _np_blend(img, (255, 242, 247), snow_mask * 0.85)
        # Soft foreground blossom hill + misty valley
        hill = 0.78 - 0.06 * np.sin(X * 4.2 + 0.5) - 0.03 * np.cos(X * 9.5)
        hill_mask = _np_smoothstep(hill - 0.008, hill + 0.008, Y)
        img = _np_blend(img, (86, 36, 62), hill_mask * 0.90)
        # Soft drifting cherry blossom petals & bokeh orbs
        rng = np.random.default_rng(303)
        for _ in range(42):
            px = float(rng.uniform(0.04, 0.96))
            py = float(rng.uniform(0.06, 0.92))
            ang = float(rng.uniform(0.0, math.pi))
            rad = float(rng.uniform(0.008, 0.022))
            dx = (X - px) * aspect
            dy = Y - py
            rx = dx * math.cos(ang) + dy * math.sin(ang)
            ry = -dx * math.sin(ang) + dy * math.cos(ang)
            d = np.sqrt((rx / rad) ** 2 + (ry / (rad * 0.52)) ** 2)
            petal = 1.0 - _np_smoothstep(0.7, 1.05, d)
            col = (255, 214, 230) if rad < 0.016 else (255, 240, 246)
            img = _np_blend(img, col, petal * float(rng.uniform(0.45, 0.85)))

    elif slug == "forest":
        # Misty emerald mountain ridges, northern aurora veil & forest fireflies
        img = vgrad(0x051812, 0x15523d, 0.95)
        aurora = np.exp(-((Y - (0.24 + 0.08 * np.sin(X * 5.0 - 0.4))) / 0.12) ** 2)
        img = _np_blend(img, (16, 185, 129), aurora * 0.40)
        img = _np_blend(img, (110, 245, 198), aurora * 0.16 * np.cos(X * 3.14) ** 2)
        # Five receding misty pine ridges
        layers = [
            (0.47, (1.4, 3.1, 6.0), (0.06, 0.03, 0.012), (0.2, 1.5, 2.8), (20, 74, 58), 0.25),
            (0.57, (1.7, 3.8, 7.2), (0.055, 0.025, 0.01), (1.4, 2.7, 0.4), (15, 58, 44), 0.22),
            (0.67, (2.1, 4.5, 9.0), (0.05, 0.022, 0.009), (2.8, 0.6, 3.9), (11, 44, 33), 0.18),
            (0.77, (2.5, 5.4, 11.0), (0.045, 0.02, 0.008), (0.9, 3.3, 1.7), (8, 30, 22), 0.12),
            (0.87, (3.0, 6.6, 13.0), (0.035, 0.016, 0.007), (2.1, 1.1, 4.4), (5, 20, 14), 0.0),
        ]
        for base, freqs, amps, phases, col, mist_amt in layers:
            # Fine sawtooth pine tree-line texture
            trees = 0.009 * np.abs(np.sin(xs * 115.0 + base * 20.0))
            ridge = base - np.abs(_np_ridge(xs, freqs, amps, phases)) - trees
            r2d = ridge[None, :]
            mask = _np_smoothstep(r2d - 0.004, r2d + 0.004, Y)
            img = _np_blend(img, col, mask)
            if mist_amt > 0.0:
                mist = np.exp(-((Y - (base + 0.05)) / 0.075) ** 2)
                img = _np_blend(img, (98, 205, 168), mist * mist_amt)
        # Warm glowing firefly motes
        rng = np.random.default_rng(404)
        for _ in range(28):
            fx = float(rng.uniform(0.06, 0.94))
            fy = float(rng.uniform(0.50, 0.95))
            d2 = ((X - fx) * aspect) ** 2 + (Y - fy) ** 2
            img = _np_blend(img, (167, 255, 196), np.exp(-d2 / 0.00045) * 0.75)

    elif slug == "amber":
        # Golden-hour desert dunes & warm glowing desert sun
        img = vgrad(0x52280c, 0xf2b56b, 0.78)
        sx, sy = 0.68, 0.34
        dsun = np.sqrt(((X - sx) * aspect) ** 2 + (Y - sy) ** 2)
        img = _np_blend(img, (255, 230, 168), np.exp(-(dsun ** 2) / 0.095) * 0.65)
        img = _np_blend(img, (255, 248, 224), 1.0 - _np_smoothstep(0.072, 0.080, dsun))
        # Sweeping golden desert dunes with warm lit crests & deep umber shadows
        dunes = [
            (0.56, 0.055, 2.3, 0.4, (206, 126, 54), (248, 198, 118)),
            (0.67, 0.065, 1.9, 2.1, (176, 94, 34), (235, 162, 78)),
            (0.78, 0.060, 2.6, 3.8, (134, 66, 22), (206, 124, 52)),
            (0.89, 0.045, 2.1, 1.2, (88, 42, 16), (156, 86, 36)),
        ]
        for base, amp, freq, phase, shadow_col, lit_col in dunes:
            curve = base + amp * np.sin(xs * freq * math.pi + phase) + (amp * 0.35) * np.cos(xs * freq * 1.9 * math.pi)
            c2d = curve[None, :]
            mask = _np_smoothstep(c2d - 0.004, c2d + 0.004, Y)
            depth = np.clip((Y - c2d) / 0.16, 0.0, 1.0)[:, :, None]
            dune_col = np.array(lit_col, dtype=np.float32) * (1.0 - depth) + np.array(shadow_col, dtype=np.float32) * depth
            img = img * (1.0 - mask[:, :, None]) + dune_col * mask[:, :, None]

    elif slug == "cyberpunk":
        # Night City neon skyline, glowing chrome-yellow & electric-cyan shafts
        img = vgrad(0x090a14, 0x261f10, 0.95)
        # Diagonal neon smog beams
        beam1 = np.exp(-(((X - 0.28) + (Y - 0.35) * 0.45) / 0.12) ** 2) * (1.0 - Y * 0.6)
        beam2 = np.exp(-(((X - 0.74) - (Y - 0.30) * 0.35) / 0.14) ** 2) * (1.0 - Y * 0.5)
        img = _np_blend(img, (234, 179, 8), beam1 * 0.36)
        img = _np_blend(img, (6, 214, 240), beam2 * 0.30)
        # Low neon haze glow
        img = _np_blend(img, (234, 179, 8), np.exp(-((Y - 0.72) / 0.16) ** 2) * 0.34)
        # Procedural layered megacity skyline
        rng = np.random.default_rng(606)
        for layer_i, (min_h, max_h, base_col, win_col) in enumerate((
            (0.44, 0.74, (18, 20, 34), (40, 212, 240)),
            (0.56, 0.86, (10, 11, 20), (250, 204, 21)),
        )):
            x_px = 0
            while x_px < width:
                bw = int(rng.integers(14, 38))
                top_y = int(height * float(rng.uniform(min_h, max_h)))
                x_end = min(width, x_px + bw)
                img[top_y:, x_px:x_end] = np.array(base_col, dtype=np.float32)
                # Neon rooftop edge highlight
                if rng.random() > 0.35 and top_y + 2 < height:
                    edge_c = (250, 204, 21) if (layer_i == 1 or rng.random() > 0.5) else (6, 224, 255)
                    img[top_y:top_y + 2, x_px:x_end] = np.array(edge_c, dtype=np.float32) * 0.85
                # Lit window matrix
                for wy in range(top_y + 6, height - 4, 7):
                    for wx in range(x_px + 3, x_end - 3, 5):
                        if rng.random() > 0.52:
                            b = float(rng.uniform(0.45, 1.0))
                            img[wy:wy + 3, wx:wx + 2] = np.array(win_col, dtype=np.float32) * b
                x_px += bw - int(rng.integers(0, 4))
        # Subtle CRT cyber scanlines
        scan = (np.arange(height) % 3 == 0)[:, None, None].astype(np.float32)
        img = img * (1.0 - 0.10 * scan)

    elif slug == "nordic":
        # Scandinavian arctic fjord: frosted sky, snow peaks & mirror lake
        img = vgrad(0x1b354d, 0xb8d9ee, 0.82)
        horizon = 0.62
        # Soft frost clouds
        cloud = np.exp(-((Y - (0.22 + 0.04 * np.sin(X * 6.5))) / 0.065) ** 2) * (0.5 + 0.5 * np.cos(X * 4.0))
        img = _np_blend(img, (238, 247, 252), cloud * 0.38)
        # Clean crisp geometric fjord peaks
        p1 = horizon - 0.22 * np.maximum(0.0, 1.0 - np.abs(xs - 0.26) / 0.24)
        p2 = horizon - 0.28 * np.maximum(0.0, 1.0 - np.abs(xs - 0.62) / 0.28)
        p3 = horizon - 0.17 * np.maximum(0.0, 1.0 - np.abs(xs - 0.86) / 0.20)
        peaks = np.minimum(np.minimum(p1, p2), p3)
        m_mask = _np_smoothstep(peaks[None, :] - 0.004, peaks[None, :] + 0.004, Y) * (Y < horizon)
        # Sunlit left vs cool slate right facets
        lit = ((X < 0.26) | ((X > 0.42) & (X < 0.62)) | ((X > 0.74) & (X < 0.86))).astype(np.float32)
        m_col = lit[:, :, None] * np.array([224, 240, 250], dtype=np.float32) + (1.0 - lit[:, :, None]) * np.array([72, 114, 148], dtype=np.float32)
        img = img * (1.0 - m_mask[:, :, None]) + m_col * m_mask[:, :, None]
        # Mirror fjord water below horizon
        h_idx = int(height * horizon)
        for y in range(h_idx, height):
            src_y = max(0, h_idx - 1 - int((y - h_idx) * 0.92))
            fade = (y - h_idx) / max(1.0, float(height - h_idx))
            ripple = 0.94 + 0.06 * math.sin(y * 0.95)
            ref = img[src_y] * 0.78 * ripple + np.array([22, 58, 88], dtype=np.float32) * (0.22 + 0.35 * fade)
            img[y] = np.clip(ref, 0.0, 255.0)
        img = _np_blend(img, (215, 240, 255), np.exp(-((Y - horizon) / 0.006) ** 2) * 0.55)

    elif slug == "espresso":
        # Rich architectural silk waves in mahogany, roasted walnut & copper cream
        img = vgrad(0x140b07, 0x3b2013, 0.95)
        waves = [
            (0.28, 0.11, 2.2, 0.3, (78, 44, 28), (234, 140, 85), 0.35),
            (0.46, 0.13, 1.8, 1.8, (58, 32, 20), (242, 174, 120), 0.42),
            (0.64, 0.10, 2.5, 3.4, (42, 24, 15), (218, 126, 74), 0.38),
            (0.82, 0.08, 1.9, 5.1, (26, 15, 10), (186, 108, 62), 0.30),
        ]
        for base, amp, freq, phase, body, rim, rim_a in waves:
            curve = base + amp * np.sin(X * freq * math.pi + phase) + (amp * 0.3) * np.cos(X * 4.3 + Y * 2.0)
            mask = _np_smoothstep(curve - 0.015, curve + 0.015, Y)
            rim_line = np.exp(-((Y - curve) / 0.022) ** 2)
            img = _np_blend(img, body, mask * 0.88)
            img = _np_blend(img, rim, rim_line * rim_a)
        # Warm roasted studio vignette highlight
        glow = np.exp(-(((X - 0.28) * aspect) ** 2 + (Y - 0.25) ** 2) / 0.35)
        img = _np_blend(img, (234, 140, 85), glow * 0.18)

    else:  # "paper"
        # Minimalist warm architectural paper, crisp drafting grid & Bauhaus cobalt arcs
        img = vgrad(0xe8edf4, 0xf7f6f1, 0.90)
        # Subtle warm linen paper micro-grain
        rng = np.random.default_rng(909)
        grain = rng.normal(0.0, 2.6, size=(height, width, 1)).astype(np.float32)
        img = np.clip(img + grain, 0.0, 255.0)
        # Crisp drafting blueprint grid
        gx = ((np.arange(width) % 32) == 0)[None, :].astype(np.float32)
        gy = ((np.arange(height) % 32) == 0)[:, None].astype(np.float32)
        grid = np.maximum(gx, gy)
        img = _np_blend(img, (148, 163, 184), grid * 0.24)
        # Refined overlapping Bauhaus geometric forms
        d1 = np.sqrt(((X - 0.72) * aspect) ** 2 + (Y - 0.48) ** 2)
        c1 = 1.0 - _np_smoothstep(0.32, 0.328, d1)
        img = _np_blend(img, (37, 99, 235), c1 * 0.14)
        ring1 = np.exp(-((d1 - 0.324) / 0.006) ** 2)
        img = _np_blend(img, (37, 99, 235), ring1 * 0.55)
        d2 = np.sqrt(((X - 0.58) * aspect) ** 2 + (Y - 0.62) ** 2)
        c2 = 1.0 - _np_smoothstep(0.21, 0.218, d2)
        img = _np_blend(img, (15, 23, 42), c2 * 0.08)
        ring2 = np.exp(-((d2 - 0.214) / 0.005) ** 2)
        img = _np_blend(img, (71, 85, 105), ring2 * 0.38)
        # Diagonal architectural guide line
        diag = np.exp(-(((Y - (0.85 - 0.65 * X)) / 0.004) ** 2))
        img = _np_blend(img, (37, 99, 235), diag * 0.32)

    return np.clip(img, 0.0, 255.0).astype(np.uint8).tobytes()


def _procedural_fallback(slug, width, height):
    """Pure-Python procedural fallback when numpy is unavailable."""
    palettes = {
        "glacier":   (0x0d1b3e, 0x2569b8, 0x7fd8ff),
        "midnight":  (0x040814, 0x112b4a, 0x22d3ee),
        "synthwave": (0x120428, 0x6b145c, 0xf43f9e),
        "sakura":    (0x5c2242, 0xf2b5ca, 0xffdde9),
        "forest":    (0x061b14, 0x135943, 0x10b981),
        "amber":     (0x4a250b, 0xe8a54a, 0xffe4a8),
        "cyberpunk": (0x0a0b14, 0x2b240b, 0xeab308),
        "nordic":    (0x1e3a52, 0x9acae6, 0xeaf6ff),
        "espresso":  (0x140b07, 0x4a2a1a, 0xea8c55),
        "paper":     (0xdbe2ec, 0xf6f6f0, 0x2563eb),
    }
    t_rgb = _hex_rgb(palettes.get(slug, palettes["glacier"])[0])
    b_rgb = _hex_rgb(palettes.get(slug, palettes["glacier"])[1])
    a_rgb = _hex_rgb(palettes.get(slug, palettes["glacier"])[2])
    raw = bytearray(width * height * 3)
    idx = 0
    for y in range(height):
        ty = y / max(1, height - 1)
        for x in range(width):
            tx = x / max(1, width - 1)
            wave = 0.5 + 0.5 * math.sin(tx * 6.28 + ty * 3.14)
            glow = max(0.0, 1.0 - ((tx - 0.65) ** 2 + (ty - 0.35) ** 2) * 2.5) * 0.35
            for c in range(3):
                v = t_rgb[c] * (1.0 - ty) + b_rgb[c] * ty
                v = v * (1.0 - glow) + a_rgb[c] * glow + (wave - 0.5) * 14.0
                raw[idx] = min(255, max(0, int(v)))
                idx += 1
    return bytes(raw)


def generate_procedural(slug, width, height):
    if np is not None:
        return _procedural_numpy(slug, width, height)
    return _procedural_fallback(slug, width, height)


def build_wallpapers(input_dir, output_dir, width=DEFAULT_W, height=DEFAULT_H):
    input_dir = Path(input_dir)
    output_dir = Path(output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)

    built = set()

    # 1. Convert any PNG/JPG/WebP/BMP assets in input_dir
    if input_dir.is_dir():
        for child in sorted(input_dir.iterdir()):
            if not child.is_file() or child.suffix.lower() not in IMAGE_EXTS:
                continue
            slug = child.stem.lower()
            raw = load_and_crop_image(child, width, height)
            payload = encode_vwp1_rgb888(raw, width, height)
            out_path = output_dir / f"{slug}.vwp"
            write_vwp1_atomic(out_path, payload)
            built.add(slug)
            print(f"wallpapers: {child.name} -> {out_path} ({len(payload):,} bytes)")

    # 2. Generate procedural artwork for any missing theme slug
    for slug in THEME_SLUGS:
        if slug in built:
            continue
        raw = generate_procedural(slug, width, height)
        payload = encode_vwp1_rgb888(raw, width, height)
        out_path = output_dir / f"{slug}.vwp"
        write_vwp1_atomic(out_path, payload)
        built.add(slug)
        print(f"wallpapers: [procedural] {slug} -> {out_path} ({len(payload):,} bytes)")

    return sorted(built)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input_dir", type=Path, help="Directory with optional PNG/JPG wallpapers")
    parser.add_argument("output_dir", type=Path, help="Output directory for .vwp files")
    parser.add_argument("--width", type=int, default=DEFAULT_W)
    parser.add_argument("--height", type=int, default=DEFAULT_H)
    args = parser.parse_args()
    if args.width < 16 or args.height < 16 or args.width > 640 or args.height > 640:
        parser.error("Dimensions must be within 16..640")
    build_wallpapers(args.input_dir, args.output_dir, args.width, args.height)


if __name__ == "__main__":
    main()
