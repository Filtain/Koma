#!/usr/bin/env python3
"""
Generate the Koma ("一格") macOS App Icon (Koma.icns) and layered
Apple Icon Composer bundle (Koma.icon) for macOS Tahoe Liquid Glass.

Design concept: "A Single Frame on a Light Table" (灯箱上的一格底片 — 方案 A 精密版)
- Precision Apple macOS HIG continuous-corner squircle (straight edges + G2 corners)
- Deep obsidian-graphite darkroom film base with crisp 5000K 135 sprocket cutouts
- Subtle Kodak-style darkroom latent film-edge markings (KOMA 400 / 36A / 81-BAND)
- Razor-clean micro-chamfered 3:2 film gate window ("外圆内锐") with OKLCH-blended
  Fuji PRO 400H sapphire-cyan, Kodak Gold 200 golden-hour amber, and CineStill 800T
  crimson halation over crisp twilight silhouettes
- macOS Tahoe Liquid Glass optical edge refraction & directional Fresnel rim highlights
"""
from __future__ import annotations

import argparse
import json
import subprocess
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont


def safe_sigmoid(z: np.ndarray) -> np.ndarray:
    return 1.0 / (1.0 + np.exp(-np.clip(z, -60.0, 60.0)))


def oklch_to_linear_srgb(
    L: np.ndarray, C: np.ndarray, H_deg: np.ndarray
) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Convert perceptual OKLCH to Linear sRGB to keep cyan-to-amber transitions luminous."""
    h = np.deg2rad(H_deg)
    a = C * np.cos(h)
    b = C * np.sin(h)

    l_ = L + 0.3963377774 * a + 0.2158037573 * b
    m_ = L - 0.1055613458 * a - 0.0638541728 * b
    s_ = L - 0.0894841775 * a - 1.2914855480 * b

    l3 = l_ ** 3
    m3 = m_ ** 3
    s3 = s_ ** 3

    r = +4.0767416621 * l3 - 3.3077115913 * m3 + 0.2309699292 * s3
    g = -1.2684380046 * l3 + 2.6097574011 * m3 - 0.3413193965 * s3
    bl = -0.0041960863 * l3 - 0.7034186147 * m3 + 1.7076147010 * s3
    return r, g, bl


def linear_to_srgb(rgb: np.ndarray) -> np.ndarray:
    rgb = np.clip(rgb, 0.0, 1.0)
    return np.where(
        rgb <= 0.0031308,
        12.92 * rgb,
        1.055 * np.power(np.maximum(rgb, 1e-8), 1.0 / 2.4) - 0.055,
    )


def filmic_tonemap(rgb: np.ndarray, exposure: float = 1.0) -> np.ndarray:
    """Crisp filmic shoulder roll-off preserving pure obsidian shadows and rich midtones."""
    x = np.maximum(rgb * exposure, 0.0)
    shoulder = 0.68 + (x - 0.68) / (1.0 + 0.90 * np.maximum(x - 0.68, 0.0))
    return np.where(x <= 0.68, x, shoulder)


def sd_rounded_box(
    x: np.ndarray,
    y: np.ndarray,
    cx: float,
    cy: float,
    hx: float,
    hy: float,
    r: float,
) -> np.ndarray:
    """Exact signed distance field for an axis-aligned rounded rectangle."""
    qx = np.abs(x - cx) - (hx - r)
    qy = np.abs(y - cy) - (hy - r)
    outside = np.sqrt(np.maximum(qx, 0.0) ** 2 + np.maximum(qy, 0.0) ** 2)
    inside = np.minimum(np.maximum(qx, qy), 0.0)
    return outside + inside - r


def sd_apple_squircle(
    x: np.ndarray,
    y: np.ndarray,
    half: float = 0.8047,
    corner_span: float = 0.372,
    q: float = 2.48,
) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """
    Precision Apple macOS HIG continuous-corner squircle SDF (824x824 in 1024 canvas,
    straight flat sides + G2-continuous corners) with Eikonal-normalized distance & normal.
    """
    flat = half - corner_span
    ax = np.abs(x)
    ay = np.abs(y)
    qx = ax - flat
    qy = ay - flat

    px = np.maximum(qx, 0.0)
    py = np.maximum(qy, 0.0)
    eps = 1e-7
    sn = (np.power(px + eps, q) + np.power(py + eps, q)) ** (1.0 / q)

    gx_c = np.power(np.maximum(px, 0.0) / np.maximum(sn, eps), q - 1.0)
    gy_c = np.power(np.maximum(py, 0.0) / np.maximum(sn, eps), q - 1.0)
    gnorm_c = np.sqrt(gx_c * gx_c + gy_c * gy_c)
    gnorm_c = np.where(gnorm_c < 1e-5, 1.0, gnorm_c)

    in_corner = (qx > 0.0) & (qy > 0.0)
    sd_corner = (sn - corner_span) / gnorm_c
    sd_edge = np.maximum(ax - half, ay - half)
    sd = np.where(in_corner, sd_corner, sd_edge)

    sx = np.where(x >= 0.0, 1.0, -1.0)
    sy = np.where(y >= 0.0, 1.0, -1.0)
    nx_edge = np.where(ax - half >= ay - half, sx, 0.0)
    ny_edge = np.where(ax - half < ay - half, sy, 0.0)

    nx = np.where(in_corner, sx * gx_c / gnorm_c, nx_edge)
    ny = np.where(in_corner, sy * gy_c / gnorm_c, ny_edge)
    return sd.astype(np.float32), nx.astype(np.float32), ny.astype(np.float32)


def sample_bilinear(img: np.ndarray, gx: np.ndarray, gy: np.ndarray) -> np.ndarray:
    h, w, _ = img.shape
    u = np.clip((gx + 1.0) * 0.5 * (w - 1), 0.0, w - 1.001)
    v = np.clip((gy + 1.0) * 0.5 * (h - 1), 0.0, h - 1.001)

    x0 = np.floor(u).astype(np.int32)
    y0 = np.floor(v).astype(np.int32)
    x1 = np.minimum(x0 + 1, w - 1)
    y1 = np.minimum(y0 + 1, h - 1)

    wx = (u - x0)[..., None]
    wy = (v - y0)[..., None]

    return (
        img[y0, x0] * (1.0 - wx) * (1.0 - wy)
        + img[y0, x1] * wx * (1.0 - wy)
        + img[y1, x0] * (1.0 - wx) * wy
        + img[y1, x1] * wx * wy
    )


def render_micro_text_layer(
    size: int,
    items: list[tuple[str, float, float, float, tuple[int, int, int, int]]],
    triangles: list[tuple[float, float, float, tuple[int, int, int, int]]] | None = None,
) -> np.ndarray:
    """Render crisp ASCII film-edge markings + vector exposure triangle markers."""
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    font_candidates = [
        "/System/Library/Fonts/SFCamera.ttf",
        "/System/Library/Fonts/SFNSMono.ttf",
        "/System/Library/Fonts/Menlo.ttc",
    ]
    font_path = next((p for p in font_candidates if Path(p).exists()), None)

    for text, xn, yn, fpx, color in items:
        px = max(8, int(round(fpx * size / 1024.0)))
        font = ImageFont.truetype(font_path, px) if font_path else ImageFont.load_default()
        cx = (xn + 1.0) * 0.5 * size
        cy = (yn + 1.0) * 0.5 * size
        draw.text((cx, cy), text, font=font, fill=color, anchor="mm")

    if triangles:
        for xn, yn, r_px, color in triangles:
            cx = (xn + 1.0) * 0.5 * size
            cy = (yn + 1.0) * 0.5 * size
            r = r_px * size / 1024.0
            pts = [
                (cx - r * 0.65, cy - r * 0.72),
                (cx - r * 0.65, cy + r * 0.72),
                (cx + r * 0.82, cy),
            ]
            draw.polygon(pts, fill=color)

    return np.asarray(img, dtype=np.float32) / 255.0


def render_emulsion_field(
    u: np.ndarray,
    v: np.ndarray,
    seed: int = 135400,
    horizon_sharpness: float = 88.0,
    grain_amp: float = 0.0046,
    sun_pos: tuple[float, float] = (0.33, -0.14),
    vivid: float = 1.10,
) -> np.ndarray:
    """Jewel-like backlit 135 transparency emulsion field in Linear sRGB via OKLCH."""
    L_cool = 0.52 + 0.16 * np.clip((v + 1.0) * 0.5, 0.0, 1.0) - 0.10 * np.clip(-u, 0.0, 1.0)
    C_cool = (0.145 + 0.035 * np.clip(1.0 - np.abs(v), 0.0, 1.0)) * vivid
    H_cool = 228.0 - 26.0 * np.clip((v + 0.85) * 0.65, 0.0, 1.0) - 12.0 * np.clip((u + 0.8) * 0.5, 0.0, 1.0)
    cr, cg, cb = oklch_to_linear_srgb(L_cool, C_cool, H_cool)

    L_warm = 0.66 - 0.14 * np.clip(-v, 0.0, 1.0) - 0.06 * np.clip(u - 0.45, 0.0, 1.0)
    C_warm = (0.182 + 0.032 * np.clip(u + 0.3, 0.0, 1.0)) * vivid
    H_warm = 74.0 - 36.0 * np.clip((u - 0.12) * 0.9 + (v + 0.2) * 0.25, 0.0, 1.0)
    wr, wg, wb = oklch_to_linear_srgb(L_warm, C_warm, H_warm)

    w_mix = np.clip((u * 0.72 + v * 0.16 + 0.24), 0.0, 1.0)
    w_mix = w_mix * w_mix * (3.0 - 2.0 * w_mix)
    bridge = np.exp(-((w_mix - 0.50) / 0.24) ** 2)

    em_r = cr * (1.0 - w_mix) + wr * w_mix + 0.075 * bridge * vivid
    em_g = cg * (1.0 - w_mix) + wg * w_mix + 0.062 * bridge * vivid
    em_b = cb * (1.0 - w_mix) + wb * w_mix + 0.040 * bridge * vivid

    su, sv = sun_pos
    du = (u - su) * 1.48
    dv = v - sv
    r_sun = np.sqrt(du * du + dv * dv)

    sun_core = np.exp(-(r_sun / 0.14) ** 2)
    sun_glow = np.exp(-(r_sun / 0.36) ** 2)
    halation = np.exp(-((r_sun - 0.25) / 0.18) ** 2) * 0.42 * vivid

    em_r += 0.92 * sun_core + 0.42 * sun_glow + 0.88 * halation
    em_g += 0.72 * sun_core + 0.20 * sun_glow + 0.08 * halation
    em_b += 0.28 * sun_core + 0.02 * sun_glow + 0.04 * halation

    ridge_far = 0.20 - 0.11 * np.sin((u + 0.45) * 2.2) - 0.04 * u
    below_far = safe_sigmoid((v - ridge_far) * (horizon_sharpness * 0.65))

    ridge_near = 0.30 - 0.13 * np.sin((u - 0.18) * 2.55) + 0.045 * np.cos(u * 3.8)
    below_near = safe_sigmoid((v - ridge_near) * horizon_sharpness)

    far_r = 0.020 + 0.085 * w_mix
    far_g = 0.044 + 0.026 * w_mix
    far_b = 0.092 - 0.042 * w_mix

    em_r = em_r * (1.0 - 0.74 * below_far) + far_r * (0.74 * below_far)
    em_g = em_g * (1.0 - 0.76 * below_far) + far_g * (0.76 * below_far)
    em_b = em_b * (1.0 - 0.70 * below_far) + far_b * (0.70 * below_far)

    near_r = 0.007 + 0.036 * (w_mix ** 1.5)
    near_g = 0.012 + 0.010 * w_mix
    near_b = 0.025 - 0.012 * w_mix

    em_r = em_r * (1.0 - 0.93 * below_near) + near_r * (0.93 * below_near)
    em_g = em_g * (1.0 - 0.94 * below_near) + near_g * (0.94 * below_near)
    em_b = em_b * (1.0 - 0.91 * below_near) + near_b * (0.91 * below_near)

    crest_dist = np.abs(v - ridge_near)
    crest_sun_prox = np.exp(-((u - su) / 0.68) ** 2)
    crest_rim = np.exp(-(crest_dist / 0.025) ** 2) * (0.16 + 0.84 * crest_sun_prox) * vivid
    crest_hal = np.exp(-(crest_dist / 0.070) ** 2) * crest_sun_prox * 0.24 * vivid

    em_r += 0.66 * crest_rim + 0.78 * crest_hal
    em_g += 0.20 * crest_rim + 0.07 * crest_hal
    em_b += 0.03 * crest_rim + 0.03 * crest_hal

    vig = np.clip(1.0 - 0.22 * (0.55 * u * u + 0.55 * v * v), 0.56, 1.0)
    em_r *= vig
    em_g *= vig
    em_b *= vig

    if grain_amp > 0:
        rng = np.random.default_rng(seed)
        g = rng.normal(0.0, grain_amp, size=u.shape).astype(np.float32)
        em_r += g
        em_g += g * 0.94
        em_b += g * 1.04

    return np.stack([np.maximum(em_r, 0.0), np.maximum(em_g, 0.0), np.maximum(em_b, 0.0)], axis=-1)


def apply_tahoe_liquid_glass(
    rgb_linear: np.ndarray,
    xx: np.ndarray,
    yy: np.ndarray,
    half: float = 0.8047,
    rim_boost: float = 1.08,
) -> tuple[np.ndarray, np.ndarray]:
    """
    Apply macOS Tahoe Liquid Glass optical edge refraction, crisp corner-weighted
    Fresnel specular rim, subtle top-dome grazing sheen, and grounded dual-stage shadow.
    Returns (composite_rgba_u8, standalone_glass_overlay_rgba_u8).
    """
    size = xx.shape[0]
    aa = 2.0 / size
    sd_sq, nx, ny = sd_apple_squircle(xx, yy, half=half)
    mask_sq = np.clip(0.5 - sd_sq / (aa * 1.35), 0.0, 1.0)
    d_in = np.maximum(-sd_sq, 0.0)

    # 1. Refractive curved glass lip with subtle chromatic dispersion
    bevel_w = 0.052
    bevel_t = np.clip(1.0 - d_in / bevel_w, 0.0, 1.0) ** 2.35
    refract_mag = 0.032 * bevel_t

    refr = np.stack([
        sample_bilinear(rgb_linear[..., 0:1], xx - nx * refract_mag * 1.10, yy - ny * refract_mag * 1.10)[..., 0],
        sample_bilinear(rgb_linear[..., 1:2], xx - nx * refract_mag * 1.00, yy - ny * refract_mag * 1.00)[..., 0],
        sample_bilinear(rgb_linear[..., 2:3], xx - nx * refract_mag * 0.90, yy - ny * refract_mag * 0.90)[..., 0],
    ], axis=-1)

    out = rgb_linear * (1.0 - 0.72 * bevel_t[..., None]) + (refr * 1.12) * (0.72 * bevel_t[..., None])

    # 2. Corner-weighted Liquid Glass directional specular rim
    dot_tl = np.clip(nx * (-0.64) + ny * (-0.77), 0.0, 1.0)
    dot_br = np.clip(nx * 0.60 + ny * 0.80, 0.0, 1.0)
    corner_weight = np.clip(np.abs(nx * ny) * 2.2 + 0.32, 0.0, 1.0)

    rim_outer = np.exp(-((d_in - 0.0036) / 0.0040) ** 2) * mask_sq
    rim_glow = np.exp(-(d_in / 0.024) ** 1.6) * mask_sq
    local_tint = 0.72 + 0.65 * np.clip(refr, 0.0, 1.0)

    spec_outer = (
        0.022 + (0.52 * (dot_tl ** 2.4) + 0.34 * (dot_br ** 2.8)) * (0.55 + 0.65 * corner_weight)
    ) * rim_boost
    spec_glow = (
        0.045 * (dot_tl ** 2.2) + 0.032 * (dot_br ** 2.6)
    ) * (0.45 + 0.70 * corner_weight) * rim_boost

    glass_add = (
        rim_outer[..., None] * spec_outer[..., None] * local_tint * np.array([0.96, 0.98, 1.04], dtype=np.float32)
        + rim_glow[..., None] * spec_glow[..., None] * local_tint * np.array([0.90, 0.95, 1.06], dtype=np.float32)
    )

    # 3. Subtle top dome grazing highlight
    top_dome = np.exp(-((yy + half * 0.92) / 0.20) ** 2) * np.clip(1.0 - (xx / half) ** 2 * 0.75, 0.0, 1.0)
    glass_add += (top_dome * 0.014 * mask_sq)[..., None] * np.array([0.92, 0.96, 1.05], dtype=np.float32)

    out = out + glass_add
    srgb = linear_to_srgb(filmic_tonemap(out))

    # 4. Dual-stage contact + ambient drop shadow
    sd_contact, _, _ = sd_apple_squircle(xx, yy - 0.011, half=half * 0.996)
    sd_ambient, _, _ = sd_apple_squircle(xx, yy - 0.036, half=half * 0.984)
    sh_contact = np.exp(-np.maximum(sd_contact, 0.0) * 40.0) * 0.30
    sh_ambient = np.exp(-np.maximum(sd_ambient, 0.0) * 12.0) * 0.22
    shadow = np.clip(sh_contact + sh_ambient, 0.0, 0.46) * (1.0 - mask_sq)

    alpha = np.clip(mask_sq + shadow, 0.0, 1.0)
    fg_w = np.where(alpha > 1e-5, mask_sq / np.maximum(alpha, 1e-5), 0.0)
    out_rgb = srgb * fg_w[..., None]
    rgba_u8 = np.round(np.clip(np.concatenate([out_rgb, alpha[..., None]], axis=-1), 0.0, 1.0) * 255.0).astype(np.uint8)

    glass_srgb = linear_to_srgb(np.clip(glass_add * 1.45, 0.0, 1.0))
    glass_alpha = np.clip(np.max(glass_srgb, axis=-1) * 1.15 * mask_sq, 0.0, 1.0)
    glass_u8 = np.round(np.clip(np.concatenate([glass_srgb, glass_alpha[..., None]], axis=-1), 0.0, 1.0) * 255.0).astype(np.uint8)
    return rgba_u8, glass_u8


def render_master_icon_and_layers(
    out_size: int = 1024, render_size: int = 1536
) -> tuple[Image.Image, dict[str, Image.Image]]:
    """Render supersampled Concept A master icon and Apple Icon Composer layers."""
    lin = np.linspace(-1.0, 1.0, render_size, dtype=np.float32)
    xx, yy = np.meshgrid(lin, lin)
    aa = 2.0 / render_size
    half = 0.8047

    # 1. Pure deep obsidian darkroom film base (#0B0B0F)
    base_grad = np.exp(-((xx + 0.36) ** 2 + (yy + 0.50) ** 2) * 1.1)
    base_warm = np.exp(-((xx - 0.45) ** 2 + (yy - 0.42) ** 2) * 1.3)
    col_r = 0.0036 + 0.0040 * base_grad + 0.0024 * base_warm
    col_g = 0.0037 + 0.0042 * base_grad + 0.0018 * base_warm
    col_b = 0.0046 + 0.0054 * base_grad + 0.0016 * base_warm

    rng_b = np.random.default_rng(101)
    micro_tex = rng_b.normal(0.0, 0.0005, size=(render_size, render_size)).astype(np.float32)
    col_r += micro_tex
    col_g += micro_tex
    col_b += micro_tex

    # 2. Razor-sharp 135 Sprocket Holes (clean 5000K backlit cutouts, no muddy halo)
    sprocket_xs = (-0.504, -0.168, 0.168, 0.504)
    sprocket_ys = (-0.618, 0.618)
    sp_hx, sp_hy, sp_r = 0.070, 0.045, 0.012

    for sy in sprocket_ys:
        for sx in sprocket_xs:
            sd_sp = sd_rounded_box(xx, yy, sx, sy, sp_hx, sp_hy, sp_r)
            sp_mask = np.clip(0.5 - sd_sp / (aa * 1.25), 0.0, 1.0)

            tight_edge = np.exp(-((sd_sp - 0.0024) / 0.0026) ** 2) * (1.0 - sp_mask)
            bottom_catch = np.clip((yy - sy) / sp_hy, 0.0, 1.0)
            col_r += tight_edge * (0.03 + 0.16 * bottom_catch) * 1.04
            col_g += tight_edge * (0.03 + 0.16 * bottom_catch) * 0.96
            col_b += tight_edge * (0.03 + 0.16 * bottom_catch) * 0.86

            inner_v = np.clip((yy - (sy - sp_hy)) / (2.0 * sp_hy), 0.0, 1.0)
            lip_shadow = 0.64 + 0.36 * np.clip(inner_v * 5.5, 0.0, 1.0)
            inner_depth = 1.0 - 0.22 * np.exp(-np.maximum(-sd_sp, 0.0) * 115.0)
            lb = 0.96 * lip_shadow * inner_depth

            col_r = col_r * (1.0 - sp_mask) + (lb * 0.98) * sp_mask
            col_g = col_g * (1.0 - sp_mask) + (lb * 0.92) * sp_mask
            col_b = col_b * (1.0 - sp_mask) + (lb * 0.83) * sp_mask

    # 3. Clean Kodak-style darkroom latent film-edge markings
    markings = render_micro_text_layer(
        render_size,
        items=[
            ("KOMA 400", -0.46, -0.506, 20, (220, 152, 74, 132)),
            ("36A", 0.525, -0.506, 20, (220, 152, 74, 136)),
            ("36", -0.485, 0.506, 19, (198, 136, 70, 112)),
            ("81-BAND", 0.445, 0.506, 18, (198, 136, 70, 102)),
        ],
        triangles=[
            (-0.542, 0.507, 6.2, (205, 142, 72, 128)),
        ],
    )
    m_a = markings[..., 3]
    col_r = col_r * (1.0 - m_a) + (markings[..., 0] ** 2.2) * 0.40 * m_a
    col_g = col_g * (1.0 - m_a) + (markings[..., 1] ** 2.2) * 0.40 * m_a
    col_b = col_b * (1.0 - m_a) + (markings[..., 2] ** 2.2) * 0.40 * m_a

    # Keep the un-windowed film-strip base for layered .icon export
    film_base_linear = np.stack([col_r, col_g, col_b], axis=-1)

    # 4. Crisp 3:2 Film Gate Window ("外圆内锐")
    fr_hx, fr_hy, fr_r = 0.648, 0.432, 0.020
    sd_fr = sd_rounded_box(xx, yy, 0.0, 0.0, fr_hx, fr_hy, fr_r)
    fr_mask = np.clip(0.5 - sd_fr / (aa * 1.25), 0.0, 1.0)

    fr_bleed = np.exp(-np.maximum(sd_fr, 0.0) * 42.0) * (1.0 - fr_mask) * 0.028
    bleed_t = np.clip(0.5 + 0.65 * xx, 0.0, 1.0)
    col_r = col_r + fr_bleed * (0.08 + 0.90 * bleed_t)
    col_g = col_g + fr_bleed * (0.45 + 0.05 * bleed_t)
    col_b = col_b + fr_bleed * (0.72 - 0.60 * bleed_t)

    u = xx / fr_hx
    v = yy / fr_hy
    em = render_emulsion_field(
        u, v, seed=135400, horizon_sharpness=88.0, grain_amp=0.0046, sun_pos=(0.33, -0.14), vivid=1.10
    )

    gloss_band = np.exp(-(((u * 0.55 + v * 0.84) + 0.44) / 0.25) ** 2) * 0.042
    em[..., 0] += gloss_band * 0.95
    em[..., 1] += gloss_band * 0.98
    em[..., 2] += gloss_band * 1.04

    rabbet_in = np.exp(-np.maximum(-sd_fr, 0.0) * 100.0) * fr_mask
    top_rabbet = np.clip(-yy / fr_hy, 0.0, 1.0)
    em *= (1.0 - (0.34 + 0.24 * top_rabbet) * rabbet_in)[..., None]

    col = np.stack([col_r, col_g, col_b], axis=-1)
    col = col * (1.0 - fr_mask[..., None]) + em * fr_mask[..., None]

    # Razor-thin 1.5px precision bevel catch-light on the film gate lip
    fr_rim = np.exp(-((sd_fr - 0.0020) / 0.0025) ** 2)
    bottom_lip = np.clip(yy / fr_hy, 0.0, 1.0)
    top_lip = np.clip(-yy / fr_hy, 0.0, 1.0)
    lip_spec = 0.04 + 0.22 * (bottom_lip ** 1.4) + 0.07 * (top_lip ** 1.6)
    col[..., 0] += fr_rim * lip_spec * 0.98
    col[..., 1] += fr_rim * lip_spec * 0.94
    col[..., 2] += fr_rim * lip_spec * 0.90

    rgba_u8, glass_u8 = apply_tahoe_liquid_glass(col, xx, yy, half=half, rim_boost=1.08)

    # Full-bleed layers for macOS Tahoe / Apple Icon Composer (.icon)
    base_srgb = linear_to_srgb(filmic_tonemap(film_base_linear))
    em_srgb = linear_to_srgb(filmic_tonemap(em))
    em_layer = np.concatenate([em_srgb, fr_mask[..., None]], axis=-1)

    master = Image.fromarray(rgba_u8, mode="RGBA")
    if out_size != render_size:
        master = master.resize((out_size, out_size), Image.Resampling.LANCZOS)

    layers = {
        "layer_film_base.png": Image.fromarray(
            np.round(np.clip(base_srgb, 0.0, 1.0) * 255.0).astype(np.uint8), mode="RGB"
        ).resize((out_size, out_size), Image.Resampling.LANCZOS),
        "layer_emulsion.png": Image.fromarray(
            np.round(np.clip(em_layer, 0.0, 1.0) * 255.0).astype(np.uint8), mode="RGBA"
        ).resize((out_size, out_size), Image.Resampling.LANCZOS),
        "layer_glass.png": Image.fromarray(glass_u8, mode="RGBA").resize(
            (out_size, out_size), Image.Resampling.LANCZOS
        ),
    }
    return master, layers


def render_master_icon(size: int = 1024) -> Image.Image:
    master, _ = render_master_icon_and_layers(out_size=size, render_size=max(1536, size))
    return master


def export_icon_bundle(bundle_path: Path, layers: dict[str, Image.Image]) -> None:
    """Export an Apple Icon Composer (.icon) layered bundle for macOS Tahoe Liquid Glass."""
    assets_dir = bundle_path / "Assets"
    assets_dir.mkdir(parents=True, exist_ok=True)

    layer_defs = []
    for fname, img in layers.items():
        img.save(assets_dir / fname, format="PNG")
        is_glass = "glass" in fname or "emulsion" in fname
        layer_defs.append({
            "image-name": fname,
            "name": Path(fname).stem,
            "glass": is_glass,
            "specular": True,
        })

    icon_json = {
        "color-space-for-untagged-svg-colors": "display-p3",
        "fill": {
            "automatic-gradient": "extended-srgb:0.04500,0.04700,0.06000,1.00000"
        },
        "groups": [
            {
                "layers": layer_defs,
                "shadow": {"kind": "neutral", "opacity": 0.45},
                "translucency": {"enabled": True, "value": 0.35},
                "specular": True,
            }
        ],
        "supported-platforms": {"squares": "shared"},
    }
    (bundle_path / "icon.json").write_text(json.dumps(icon_json, indent=2) + "\n", encoding="utf-8")


def build_icns(
    output_icns: Path,
    preview_png: Path | None = None,
    icon_bundle: Path | None = None,
) -> None:
    master, layers = render_master_icon_and_layers(out_size=1024, render_size=1536)
    output_icns.parent.mkdir(parents=True, exist_ok=True)
    if preview_png is not None:
        preview_png.parent.mkdir(parents=True, exist_ok=True)
        master.save(preview_png, format="PNG")
    if icon_bundle is not None:
        export_icon_bundle(icon_bundle, layers)

    with tempfile.TemporaryDirectory() as tmpdir:
        iconset_dir = Path(tmpdir) / "Koma.iconset"
        iconset_dir.mkdir(parents=True, exist_ok=True)

        specs = [
            ("icon_16x16.png", 16),
            ("icon_16x16@2x.png", 32),
            ("icon_32x32.png", 32),
            ("icon_32x32@2x.png", 64),
            ("icon_128x128.png", 128),
            ("icon_128x128@2x.png", 256),
            ("icon_256x256.png", 256),
            ("icon_256x256@2x.png", 512),
            ("icon_512x512.png", 512),
            ("icon_512x512@2x.png", 1024),
        ]
        for name, px in specs:
            resized = master if px == 1024 else master.resize((px, px), Image.Resampling.LANCZOS)
            resized.save(iconset_dir / name, format="PNG")

        subprocess.run(
            ["iconutil", "-c", "icns", str(iconset_dir), "-o", str(output_icns)],
            check=True,
        )
    print(f"Generated {output_icns} ({output_icns.stat().st_size:,} bytes)")
    if icon_bundle is not None:
        print(f"Generated {icon_bundle} (Tahoe Liquid Glass layered .icon bundle)")


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate Koma macOS App Icon (.icns + .icon).")
    parser.add_argument("output_icns", type=Path, help="Output .icns path")
    parser.add_argument("preview_png", nargs="?", type=Path, default=None, help="Optional 1024px preview PNG")
    parser.add_argument("--icon-bundle", type=Path, default=None, help="Optional macOS Tahoe .icon bundle path")
    args = parser.parse_args()
    build_icns(args.output_icns, args.preview_png, args.icon_bundle)


if __name__ == "__main__":
    main()
