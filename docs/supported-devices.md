# Supported devices — 支持机型

The server itself is SoC-agnostic C++; what pins you to a chipset is the **Hexagon NPU
generation** (QNN stub/skel) and a **model compiled for that target**. 服务本身与 SoC 无关，
决定成败的是 Hexagon 代数（QNN stub/skel）与对应目标编译的模型。

## ✅ Fully supported — verified — 完全支持（已实测）

| SoC | Hexagon | devices 机型 |
|---|---|---|
| **Snapdragon 8 Gen 3** (SM8650, incl. “for Galaxy”) | **v75** | Galaxy Z Flip 6 / Z Fold 6, Galaxy S24 (all SKUs with 8G3), Xiaomi 14, OnePlus 12, iQOO 12, Redmi K70 Pro … |

This is the build this project was developed and benchmarked on (Z Flip 6, Android 16).
One SM8650-compiled `.litertlm` is binary-compatible across **all** 8 Gen 3 devices — the
SoC (and its Hexagon v75) is identical, the board differs.

## ⚠️ Supported with swapped assets — 换配套可用

QNN auto-selects the right `libQnnHtpV<xx>Stub.so` for the SoC at load time; you supply
matching libs + a model compiled for that target:

| SoC | Hexagon | what to swap 需要换什么 |
|---|---|---|
| Snapdragon 8 Elite (SM8750) | v79 | `libQnnHtpV79Stub/Skel.so` + model compiled for SM8750 (recompile via [AI Hub](https://aihub.qualcomm.com) or a Gallery build that ships v79 models) |
| Snapdragon 8 Gen 2 (SM8550) | v73 | `libQnnHtpV73Stub/Skel.so` + SM8550-compiled model |
| Snapdragon 7 Gen 3 / 8s Gen 2-class (SM7550/…) | v73 | same as 8 Gen 2 |

No code change needed — drop the matching `.so`s into `lib/`, point `HTP_EMBED_DIR` at them,
and pass the target-matched `.litertlm` path. The md5 pins in `scripts/extract-libs.sh`
are for the v75 build; other SoCs will (correctly) warn on hash mismatch.

## ❌ Not applicable — 不适用

| family | reason |
|---|---|
| Exynos 2400 (some S24 SKUs) | no Hexagon unit — different NPU vendor, fastRPC stack absent |
| MediaTek Dimensity (天玑全系) | no QNN/HTP — MediaTek APU has its own (NeuronQ/DDK) stack |
| Google Tensor (Pixel) | EdgeTPU path, no fastRPC; `libcdsprpc.so` not present |
| Snapdragon 8 Gen 1 / 8+ Gen 1 (v69) | QNN ships V69 stubs, but Gallery/AI Hub `.litertlm` builds for v69 are scarce — treat as experimental (bring your own compiled model) |

## Language support — 语言支持

Language capability comes from the **model**, not the server. EmbeddingGemma-2 is
multilingual (100+ languages, strong zh/en); the KB benchmark in
[benchmarks.md](benchmarks.md) was run entirely on Chinese text, and mixed zh↔en retrieval
works through the same index. 服务端对文本语言零假设——UTF-8 原样进引擎，中/英/混排、
中英互检索都由 EmbeddingGemma-2 的多语种向量空间直接支持。

## OS

Android 12+ expected (unsigned-PD fastRPC behavior); verified on **Android 16**. A vendor
OTA may change SELinux policy — re-verify with `docs/unsigned-pd.md` after major upgrades.
