# Offline selection models for Windows

Koma reads both ONNX files locally. The Windows build checks the SHA-256
digest of each file, including models supplied in `KOMA_MODEL_DIR`. It ships
the original model files without converting the weights.

| File | Source | SHA-256 |
|---|---|---|
| `skyseg.onnx` | [JianyuanWang/skyseg, commit 3ba8c6d](https://huggingface.co/JianyuanWang/skyseg/tree/3ba8c6df1d9ba9ff26f637c7ba9568ac11a9aa7f) | `ab9c34c64c3d821220a2886a4a06da4642ffa14d5b30e8d5339056a089aa1d39` |
| `u2netp.onnx` | [rembg v0.0.0 asset](https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2netp.onnx) | `309c8469258dda742793dce0ebea8e6dd393174f89934733ecc8b14c76f4ddd8` |

Sky segmentation uses the [sky segmentation project](https://github.com/xiongzhu666/Sky-Segmentation-and-Post-processing)
by xiongzhu666. Its MIT notice is distributed as `SkySeg-LICENSE.txt`.
Subject selection uses the small [U²-Net](https://github.com/xuebinqin/U-2-Net)
model by Xuebin Qin and collaborators via [rembg](https://github.com/danielgatis/rembg).
See `U2Net-LICENSE.txt` and `rembg-LICENSE.txt` for the upstream notices.
[ONNX Runtime](https://github.com/microsoft/onnxruntime) and its third-party
notices are distributed separately in `Licenses/ONNXRuntime`.
