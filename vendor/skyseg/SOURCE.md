# SkySegmentation

The bundled U²-Net sky segmentation weights come from [melmass/skyseg-coreml](https://huggingface.co/melmass/skyseg-coreml/tree/0072739591cf0074bfb5d57a32810e7085b15f4c) (MIT, FP16 Core ML conversion of [JianyuanWang/skyseg](https://huggingface.co/JianyuanWang/skyseg)). The [original project](https://github.com/xiongzhu666/Sky-Segmentation-and-Post-processing) is copyright 2021 xiongzhu666. See LICENSE for the MIT terms. Koma compiles the unmodified package at build time and uses its first score map with local edge refinement.
