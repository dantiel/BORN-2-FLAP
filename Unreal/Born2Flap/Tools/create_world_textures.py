"""Procedural high-resolution seamless PBR surface textures for Born2Flap.

Generates 2048x2048 tileable texture sets (Diffuse / DirectX normal / Roughness)
for the shared world surfaces the maps currently render as flat procedural noise:

    asphalt       -- airport/road asphalt: crushed aggregate, weathering stains,
                     hairline cracks, subtle tire-wear sheen variation
    concrete      -- architectural concrete: fine sand/aggregate grain, formwork
                     blotches, efflorescence and water stains (NO baked joints --
                     joints stay procedural so panels never repeat visibly)
    rocky_meadow  -- rocky grassland ground: patchy grass tufts, exposed gravel,
                     pebbles and small boulders over a dry earthy base

All fields are periodic (seamless) so triplanar / world-space tiling never shows
a hard seam. Fine/mid detail lives in the texture; the large-scale world-space
macro variation and panel joints remain in the materials (see create_murex_map.py
paved() and rebuild_raven_workshop.py), exactly like the Shiomori pipeline.

Runs under the system Python (numpy + Pillow), independent of the editor.
Output: Unreal/Born2Flap/Saved/WorldTextureSource/<material>/{Diffuse,nor_dx,Rough}.png
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'Saved/WorldTextureSource'

SIZE = 2048
CELLS = 64          # lattice cells per tile -> rich fine detail


# --------------------------------------------------------------------------
# Periodic value noise / fBm
# --------------------------------------------------------------------------
def _lattice(grid, seed):
    rng = np.random.default_rng(seed)
    return rng.uniform(-1.0, 1.0, size=(grid, grid)).astype(np.float32)


def _noise(lattice, size, freq):
    """Sample a periodic value-noise lattice `freq` times across the image."""
    grid = lattice.shape[0]
    lin = np.linspace(0.0, float(freq), size, endpoint=False) * grid
    gx, gy = np.meshgrid(lin, lin)
    ix = gx.astype(np.int32)
    iy = gy.astype(np.int32)
    tx = (gx - ix).astype(np.float32)
    ty = (gy - iy).astype(np.float32)
    tx = tx * tx * (3.0 - 2.0 * tx)
    ty = ty * ty * (3.0 - 2.0 * ty)
    x0 = ix % grid
    y0 = iy % grid
    x1 = (ix + 1) % grid
    y1 = (iy + 1) % grid
    a = lattice[y0, x0]
    b = lattice[y0, x1]
    c = lattice[y1, x0]
    d = lattice[y1, x1]
    top = a * (1.0 - tx) + b * tx
    bot = c * (1.0 - tx) + d * tx
    return (top * (1.0 - ty) + bot * ty).astype(np.float32)


def fbm(seed, size, base_freq, octaves, gain=0.5, cells=CELLS):
    out = np.zeros((size, size), dtype=np.float32)
    amp = 1.0
    total = 0.0
    freq = base_freq
    for o in range(octaves):
        out += amp * _noise(_lattice(cells, seed + o * 7919), size, freq)
        total += amp
        amp *= gain
        freq *= 2.0
    return out / total


def ridged(seed, size, base_freq, octaves, gain=0.5):
    """1-|fbm| -> branching crest lines (used for cracks / rock edges)."""
    out = np.zeros((size, size), dtype=np.float32)
    amp = 1.0
    total = 0.0
    freq = base_freq
    for o in range(octaves):
        n = _noise(_lattice(CELLS, seed + o * 7919), size, freq)
        out += amp * (1.0 - np.abs(n))
        total += amp
        amp *= gain
        freq *= 2.0
    return out / total


# --------------------------------------------------------------------------
# Normal-map encoding (DirectX: -dH/dx, -dH/dy, +1) -- matches Shiomori builder
# --------------------------------------------------------------------------
def normal_from_height(h, strength):
    dx = (np.roll(h, -1, axis=1) - np.roll(h, 1, axis=1)) * 0.5 * strength
    dy = (np.roll(h, -1, axis=0) - np.roll(h, 1, axis=0)) * 0.5 * strength
    inv = 1.0 / np.sqrt(1.0 + dx * dx + dy * dy)
    r = 127.5 * (1.0 - dx * inv)
    g = 127.5 * (1.0 - dy * inv)
    b = 127.5 * (1.0 + inv)
    return np.stack([r, g, b], axis=-1).astype(np.uint8)


def _save(arr, path):
    img = Image.fromarray(arr, 'RGB') if arr.ndim == 3 else Image.fromarray(arr, 'L')
    img.save(path, 'PNG')


def _gray(arr):
    arr = np.clip(arr, 0.0, 1.0)
    return (arr * 255.0).astype(np.uint8)


def _rgb(arr):
    arr = np.clip(arr, 0.0, 1.0)
    return (arr * 255.0).astype(np.uint8)


# --------------------------------------------------------------------------
# Asphalt
# --------------------------------------------------------------------------
def make_asphalt():
    rng = np.random.default_rng(20241224)
    # Height: fine aggregate grain + coarser chips + gentle macro undulation.
    grain = fbm(101, SIZE, 8, 5, gain=0.55)
    chips = fbm(202, SIZE, 3, 4, gain=0.5)
    macro = fbm(303, SIZE, 1, 3, gain=0.5, cells=16)
    cracks = ridged(404, SIZE, 6, 4, gain=0.55)
    h = 0.55 * grain + 0.30 * chips + 0.15 * macro
    # Crack crests carve thin grooves.
    crack_mask = np.clip((cracks - 0.82) / 0.08, 0.0, 1.0)
    h -= crack_mask * 0.10

    # Diffuse: dark aggregate base with per-stone value scatter + warm/cool tint.
    # Exposed crushed stone flecks give the close-range aggregate read.
    fleck = np.clip((chips - 0.6) / 0.4, 0.0, 1.0)
    base = 0.15 + 0.075 * grain + 0.05 * fleck
    # Weathering: broad sun-bleach / water-stain patches.
    stain = fbm(505, SIZE, 1, 3, gain=0.5, cells=12)
    base += 0.045 * stain
    # Subtle green/brown cast from rain and tyre rubber.
    tint_r = 0.15 + 0.075 * grain + 0.05 * fleck + 0.012 * stain
    tint_g = 0.153 + 0.075 * grain + 0.05 * fleck + 0.020 * stain
    tint_b = 0.16 + 0.075 * grain + 0.05 * fleck + 0.008 * stain
    # Cracks read darker and slightly cooler.
    darken = 1.0 - 0.45 * crack_mask
    diffuse = np.stack([tint_r, tint_g, tint_b], axis=-1) * darken[..., None]

    # Roughness: rough where aggregate is coarse, smoother where worn.
    rough = np.clip(0.88 + 0.10 * grain + 0.05 * (chips - 0.5) - 0.12 * stain, 0.35, 0.98)

    return diffuse, normal_from_height(h, 3.0), rough


# --------------------------------------------------------------------------
# Concrete
# --------------------------------------------------------------------------
def make_concrete():
    # Height: fine sand grain + small aggregate + formwork/water blotches.
    grain = fbm(111, SIZE, 8, 5, gain=0.5)
    agg = fbm(222, SIZE, 3, 4, gain=0.5)
    blotch = fbm(333, SIZE, 1, 3, gain=0.5, cells=14)
    h = 0.6 * grain + 0.25 * agg + 0.15 * blotch

    # Diffuse: light cement base, speckled aggregate, damp blotches + efflorescence.
    base = 0.68 + 0.06 * grain
    # Aggregate stones poke through as darker/lighter flecks.
    fleck = np.clip((agg - 0.55) / 0.45, 0.0, 1.0)
    base += 0.08 * (fleck - 0.5)
    # Water stains: darker damp patches, lighter chalky efflorescence at crests.
    base += 0.035 * blotch
    # Slight warm/cool tint variation per batch pour.
    tint_r = base + 0.008 * (grain - 0.5)
    tint_g = base + 0.006 * (grain - 0.5)
    tint_b = base - 0.010 * (grain - 0.5)
    diffuse = np.stack([tint_r, tint_g, tint_b], axis=-1)

    rough = np.clip(0.72 + 0.16 * grain + 0.06 * (fleck - 0.5) - 0.05 * blotch, 0.45, 0.95)

    return diffuse, normal_from_height(h, 2.2), rough


# --------------------------------------------------------------------------
# Rocky meadow ground
# --------------------------------------------------------------------------
def make_rocky_meadow():
    rng = np.random.default_rng(20241224)
    # Three-way cover partition from a coarse region field.
    region = fbm(777, SIZE, 1, 3, gain=0.55, cells=20)   # [-1,1]
    r = (region * 0.5 + 0.5)                              # [0,1]
    # Grass where r high, dirt where r mid, rock where r low.
    rock_w = np.clip((0.34 - r) / 0.34, 0.0, 1.0)
    dirt_w = np.clip(1.0 - np.abs(r - 0.55) / 0.35, 0.0, 1.0)
    grass_w = 1.0 - rock_w - dirt_w

    grass_detail = fbm(888, SIZE, 7, 5, gain=0.5)
    dirt_detail = fbm(999, SIZE, 6, 4, gain=0.5)
    rock_detail = fbm(110, SIZE, 5, 4, gain=0.5)
    macro = fbm(210, SIZE, 1, 3, gain=0.5, cells=12)

    # Base colours.
    grass_c = np.stack([
        0.42 + 0.10 * grass_detail + 0.05 * macro,
        0.52 + 0.12 * grass_detail + 0.05 * macro,
        0.22 + 0.06 * grass_detail,
    ], axis=-1)
    dirt_c = np.stack([
        0.48 + 0.06 * dirt_detail + 0.03 * macro,
        0.40 + 0.05 * dirt_detail + 0.02 * macro,
        0.30 + 0.04 * dirt_detail,
    ], axis=-1)
    rock_c = np.stack([
        0.40 + 0.07 * rock_detail,
        0.40 + 0.07 * rock_detail,
        0.40 + 0.07 * rock_detail,
    ], axis=-1)

    diffuse = (grass_c * grass_w[..., None]
               + dirt_c * dirt_w[..., None]
               + rock_c * rock_w[..., None])

    # Height: grass has fine blades, dirt is soft, rocks are raised plates.
    h_grass = 0.05 * grass_detail
    h_dirt = 0.02 * dirt_detail
    h_rock = 0.14 * np.clip((rock_detail - 0.35) / 0.65, 0.0, 1.0)
    h = h_grass * grass_w + h_dirt * dirt_w + h_rock * rock_w

    # Roughness: grass rough, dirt medium, rock smoother.
    rough = (0.92 * grass_w + 0.74 * dirt_w + 0.42 * rock_w
             + 0.06 * macro + 0.04 * (grass_detail - 0.5))

    return diffuse, normal_from_height(h, 4.0), rough


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for name, fn in [('asphalt', make_asphalt),
                     ('concrete', make_concrete),
                     ('rocky_meadow', make_rocky_meadow)]:
        diffuse, normal, rough = fn()
        folder = OUT / name
        folder.mkdir(parents=True, exist_ok=True)
        _save(_rgb(diffuse), folder / 'Diffuse.png')
        _save(normal, folder / 'nor_dx.png')
        _save(_gray(rough), folder / 'Rough.png')
        print(f'{name}: Diffuse {diffuse.shape} normal {normal.shape} rough {rough.shape} -> {folder}')
    print('WORLD_TEXTURES_READY', OUT)


if __name__ == '__main__':
    main()