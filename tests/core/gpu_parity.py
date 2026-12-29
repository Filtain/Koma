"""Run real Koma output kernels against the portable float32 reference.

Build the CMake test targets first. WebGPU additionally needs wgpu and a
working driver (a software adapter such as lavapipe is sufficient).
"""
import argparse
import json
from pathlib import Path
import subprocess

import numpy as np

from color_metrics import delta_e00, lab

ROOT = Path(__file__).resolve().parents[2]
RECORD = np.dtype([("uniform", "u1", 80), ("expected", "<f4", (16, 16, 4))])


def samples():
    rng = np.random.default_rng(20261228)
    data = rng.random((256, 4))
    data[:8, :3] = [[(i >> j) & 1 for j in range(3)] for i in range(8)]
    data[8:16, :3] = np.array([.001, .0031308, .018054, .04045, .18, .5, .98, 1])[:, None]
    data[16:23] = [[1.5, .5, -.3, 1], [2, 2, 2, .25], [-.1, .4, 1.1, 1],
                   [np.nan, .5, 1., np.nan], [1, np.inf, 0, -np.inf],
                   [1, 0, -np.inf, np.inf], [.8, .12, .04, 0]]
    # Freeze the source at half precision so all backends receive identical inputs.
    data = data.astype(np.float16).astype(np.float32).reshape(16, 16, 4)
    z, y, x = np.indices((33, 33, 33)) / 32
    lut = np.stack((x*y, y*z, z*x, np.ones_like(x)), axis=-1).astype(np.float16)
    return data, lut


def run_wgsl(records, pixels, lut, *, full=False):
    import wgpu
    adapter = wgpu.gpu.request_adapter_sync(power_preference="high-performance")
    if not full:
        print("WebGPU adapter", adapter.info["device"])
    dev = adapter.request_device_sync()
    code = (ROOT / "engine/shaders/wgsl/koma_output_transform.wgsl").read_text(encoding="utf-8")
    shader = dev.create_shader_module(code=code)
    name = "cs_output_transform_f32" if full else "cs_output_transform"
    pipeline = dev.create_compute_pipeline(layout="auto", compute={"module": shader, "entry_point": name})
    # Compile the interactive vertex/fragment path too, including its resource layout.
    dev.create_render_pipeline(layout="auto", vertex={"module": shader, "entry_point": "vs_fullscreen"},
                               fragment={"module": shader, "entry_point": "fs_output_transform",
                                         "targets": [{"format": "rgba16float"}]})
    usage = wgpu.TextureUsage
    size = (16, 16, 1)
    dst = dev.create_texture(size=size, format="rgba32float" if full else "rgba16float", usage=usage.STORAGE_BINDING | usage.COPY_SRC)

    def upload(data, shape, dimension):
        tex = dev.create_texture(size=shape, format="rgba16float", dimension=dimension,
                                 usage=usage.TEXTURE_BINDING | usage.COPY_DST)
        dev.queue.write_texture({"texture": tex}, data.tobytes(),
                                {"bytes_per_row": shape[0]*8, "rows_per_image": shape[1]}, shape)
        return tex.create_view()

    src = upload(pixels.astype(np.float16), size, "2d")
    monitor = upload(lut, (33, 33, 33), "3d")
    params = dev.create_buffer(size=80, usage=wgpu.BufferUsage.UNIFORM | wgpu.BufferUsage.COPY_DST)
    entries = [{"binding": 0, "resource": {"buffer": params}},
               {"binding": 1, "resource": src}, {"binding": 4, "resource": monitor},
               {"binding": 7 if full else 6, "resource": dst.create_view()}]
    group = dev.create_bind_group(layout=pipeline.get_bind_group_layout(0), entries=entries)
    frames = []
    for r in records:
        dev.queue.write_buffer(params, 0, r["uniform"].tobytes())
        encoder = dev.create_command_encoder()
        compute = encoder.begin_compute_pass()
        compute.set_pipeline(pipeline)
        compute.set_bind_group(0, group)
        compute.dispatch_workgroups(2, 2, 1)
        compute.end()
        dev.queue.submit([encoder.finish()])
        out = dev.queue.read_texture({"texture": dst}, {"bytes_per_row": 256 if full else 128, "rows_per_image": 16}, size)
        frames.append(np.frombuffer(out, np.float32 if full else np.float16).reshape(16, 16, 4).astype(np.float32))
    return np.array(frames)


def film_lab(frames):
    # Independent float64 decoding in each destination gamut, including
    # signed linear P3. All matrices here reference the same D65 white.
    spec = json.loads((ROOT / "core/color/color_spec.json").read_text(encoding="utf-8"))
    data = []
    for i, row in enumerate(spec["colors"]):
        rgb = frames[6*i:6*i+6, ..., :3].astype(float)
        if i in (0, 1):
            rgb = np.where(rgb <= .04045, rgb/12.92, ((rgb+.055)/1.055)**2.4)
        elif i == 2:
            rgb = rgb**(563/256)
        elif i == 3:
            rgb = np.where(rgb < 1/32, rgb/16, rgb**1.8)
        elif i == 4:
            alpha = 1.09929682680944
            rgb = np.where(rgb < 4.5*.018053968510807, rgb/4.5, ((rgb+alpha-1)/alpha)**(1/.45))
        data.append(lab(rgb, spec["matrices"][row[2]], spec["white_points"]["d65"]))
    return np.concatenate(data)


def check(label, output, records, atol):
    assert np.isfinite(output).all(), f"{label} returned non-finite pixels"
    expected = records["expected"]
    assert output.shape == expected.shape and np.isfinite(expected).all()
    delta = np.abs(output - expected)
    loc = np.unravel_index(delta.argmax(), output.shape)
    distance = delta_e00(film_lab(output), film_lab(expected))
    print(f"{label} {len(output)} transforms, {output.size // 4} pixels, max |error| {delta.max():.7g}, "
          f"film max ΔE00 {distance.max():.6f}, p99 {np.percentile(distance, 99):.6f}")
    if not np.isfinite(distance).all() or distance.max() >= .1:
        raise AssertionError(f"{label} film ΔE00 must be below 0.1")
    if delta.max() >= atol:
        frame, y, x, _ = loc
        raise AssertionError((label, frame, (x, y), records["uniform"][frame].view("u4")[:8],
                              output[frame, y, x], expected[frame, y, x]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("--metal", type=Path)
    parser.add_argument("--wgsl", action="store_true")
    args = parser.parse_args()
    if not args.wgsl and not args.metal:
        parser.error("specify --metal, --wgsl or both")
    pixels, lut = samples()
    stream = pixels.tobytes() + lut[..., :3].astype(np.float32).tobytes()
    records = np.frombuffer(subprocess.check_output([args.reference.resolve()], input=stream), RECORD)
    assert len(records) == 71
    assert records[30]["expected"][0, 1, 0] > 1 and records[30]["expected"][0, 1, 1] < 0
    np.testing.assert_allclose(records[30]["expected"][1, 1, :3], ((2 + .055)/1.055)**2.4, atol=3e-6)
    canvas = records[36:42]["expected"][..., :3]
    assert np.all((canvas >= 0) & (canvas <= 1))
    encoded = np.where(canvas <= .0031308, 12.92 * canvas, 1.055 * canvas ** (1/2.4) - .055)
    np.testing.assert_allclose(encoded, records[6:12]["expected"][..., :3], atol=2e-6)
    if args.metal:
        result = subprocess.check_output([args.metal.resolve(), ROOT / "engine/shaders/metal/chromafilm_kernels.metal"],
                                         input=pixels.tobytes())
        check("Metal", np.frombuffer(result, np.float32).reshape(42, 16, 16, 4), records[:42], .0006)
    if args.wgsl:
        check("WGSL FP32", run_wgsl(records, pixels, lut, full=True), records, .0006)
        check("WGSL FP16", run_wgsl(records, pixels, lut), records, .001)
        rounded = records["expected"].astype(np.float16).astype(np.float32)
        print(f"FP16 quantization alone, max ΔE00 {delta_e00(film_lab(rounded), film_lab(records['expected'])).max():.6f}")


if __name__ == "__main__":
    main()
