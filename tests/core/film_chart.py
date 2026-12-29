"""Backend-independent golden chart. A probe reads and writes contiguous RGBA32F."""
import argparse
import subprocess
from pathlib import Path

import numpy as np

from color_metrics import delta_e00, lab

ROOT = Path(__file__).resolve().parents[2]
STOCKS = ("portra400_documentary", "portra400_documentary_statusm1", "gold200_vintage",
          "pro400h_airy", "cinestill800t_cinema", "velvia50_slide", "trix400_bw")


def chart():
    # 24 synthetic photographic colors, a grayscale wedge and extended linear RGB.
    colors = np.array([
        [115, 82, 68], [194, 150, 130], [98, 122, 157], [87, 108, 67],
        [133, 128, 177], [103, 189, 170], [214, 126, 44], [80, 91, 166],
        [193, 90, 99], [94, 60, 108], [157, 188, 64], [224, 163, 46],
        [56, 61, 150], [70, 148, 73], [175, 54, 60], [231, 199, 31],
        [187, 86, 149], [8, 133, 161], [243]*3, [200]*3, [160]*3, [122]*3, [85]*3, [52]*3,
    ]) / 255
    base = np.where(colors <= .04045, colors / 12.92, ((colors+.055)/1.055)**2.4)
    extended = [[x]*3 for x in [0, .001, .005, .03, .18, .5, 1, 2]]
    extended += [[1.3, -.05, 0], [-.2, 1.05, .01], [-.03, -.01, 1.12], [0, 1.2, 1.3],
                 [1, 0, 1], [1, 1, 0], [4, 2, .5], [.1, .3, 4]]
    image = np.ones((256, 256, 4), dtype=np.float32)
    image[:, :, :3] = np.vstack((base, extended)).reshape(5, 8, 3)[np.arange(256)[:, None]*5//256, np.arange(256)*8//256]
    return image


def patches(images):
    # Compare central 16x16-pixel means in CIE Lab, excluding spatial spill at edges.
    x = np.arange(8)*32 + 16
    y = ((np.arange(5)+.5)*256/5).astype(int)
    rgb = np.stack([images[:, j-8:j+8, i-8:i+8, :3] for j in y for i in x], axis=1).astype(float)
    linear = np.where(rgb <= .04045, rgb/12.92, ((rgb+.055)/1.055)**2.4)
    # Independent D65 reference, intentionally not imported from the implementation.
    return lab(linear.mean(axis=(2, 3)),
               [.4865709486, .2656676932, .1982172852, .2289745641, .6917385218, .0792869141,
                0, .0451133819, 1.0439443689], [.9504559271, 1, 1.0890577508])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("probe", type=Path)
    parser.add_argument("--shader", type=Path, help="Override the backend shader path")
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--version", type=int, required=True)
    parser.add_argument("--record", type=Path, help="write a new baseline (existing files are protected)")
    args = parser.parse_args()
    image = chart()
    cmd = [args.probe.resolve(), args.shader or args.root/"engine/shaders/metal/chromafilm_kernels.metal",
           args.root/"assets/recipes/v1", "256", "256", str(args.version), str(args.version), *STOCKS]
    data = subprocess.check_output(cmd, input=image.tobytes())
    frames = np.frombuffer(data, np.float32).reshape(len(STOCKS)*2, *image.shape)
    if not np.isfinite(frames).all():
        raise ValueError("non-finite film output")
    values = patches(frames)
    if args.record:
        with args.record.open("x") as f:
            for idx, row in enumerate(values):
                f.write(f"# v{args.version} {STOCKS[idx//2]} {'RA4' if idx%2 else 'scan'}\n")
                np.savetxt(f, row, fmt="%.6f")
        return
    baseline = Path(__file__).with_name(f"film_v{args.version}.txt")
    expected = np.loadtxt(baseline).reshape(values.shape)
    diff = delta_e00(expected, values)
    i, patch = np.unravel_index(diff.argmax(), diff.shape)
    print(f"v{args.version} {diff.size} patches, mean ΔE00={diff.mean():.6f}, max={diff.max():.6f} "
          f"at {STOCKS[i//2]} {'RA4' if i%2 else 'scan'} patch {patch}")
    if not diff.max() < .05:
        raise SystemExit("film drift (limit ΔE00 < 0.05)")


if __name__ == "__main__":
    main()
