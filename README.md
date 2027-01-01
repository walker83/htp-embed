# htp-embed

[English](README.md) | [简体中文](README.zh-CN.md)

**OpenAI-compatible embedding server running on Qualcomm Hexagon NPU (HTP) — non-root, Termux-native, ~10 ms per query.**

Multilingual by model: EmbeddingGemma-2 handles 中文 / English / mixed text in one index —
the server itself is language-agnostic UTF-8 passthrough.

**The point of all this** — a fully-local personal knowledge-base stack: documents → NPU
embedding (10 ms/chunk) → vector store on the same device → 20 ms retrieval for your local
AI assistant. Data physically never leaves the phone. Details:
[docs/business-scenarios.md](docs/business-scenarios.md).

`htp-embed` hosts a LiteRT-LM `.litertlm` embedding model (Google EmbeddingGemma, SM8650/HTP-v75
pre-compiled) as a long-lived HTTP service on an Android device. It speaks the OpenAI
`/v1/embeddings` dialect (string or array input, `encoding_format: float|base64`), keeps
HTTP connections alive, batches up to 1024 inputs, and refuses — instead of silently
corrupting — inputs longer than the NPU signature supports.

Built and battle-tested on a Galaxy Z Flip 6 (Snapdragon 8 Gen 3 / SM8650-class SoC, Adreno 750 +
Hexagon v75), stock Android 16, **no root**, inside Termux. On the same device it replaces a
llama.cpp Vulkan-GPU embedding server with **~4-5× the throughput at identical retrieval quality**
(28-doc/28-query KB benchmark: recall@1 0.964 on both, details in [docs/benchmarks.md](docs/benchmarks.md)).

```
$ curl -s localhost:8819/health
{"ok":true,"backend":"npu-htp-v75","model":"embeddinggemma-2-text-270m","dim":768,...}

$ curl -s localhost:8819/v1/embeddings -H "Authorization: Bearer $KEY" \
    -d '{"input": ["chunk one", "chunk two"], "encoding_format": "base64"}'
{"object":"list","model":"eg2-npu-270m","data":[{"object":"embedding","index":0,...},...],
 "x_npu_ms":[8.0,9.0],"x_npu_ms_total":17.0,...}
```

## Why this exists

Qualcomm's Hexagon NPU (HTP) is the fastest ML compute on a Snapdragon phone — but on a stock
device, apps reach it through the vendor's signed-PD gate, and Termux (an `untrusted_app`
SELinux domain) is locked out of `/dev/adsprpc-smd`. This project is a working, documented path
around that wall:

1. **unsigned PD session** — `dlopen("libcdsprpc.so")` → `remote_session_control(2, {domain:CDSP, enable:1})`
   opens an *unsigned* protected domain for our caller before the engine loads (see
   [docs/unsigned-pd.md](docs/unsigned-pd.md));
2. **bionic QNN/LiteRT dispatch libs** — the 10 Android `.so`s (QNN HTP v75 stub+skel, LiteRT
   Qualcomm dispatch, …) are borrowed from the Google AI Edge Gallery APK into a Termux-readable
   directory, wired through `LD_LIBRARY_PATH` / `ADSP_LIBRARY_PATH`;
3. **one long-lived process** — the 207 MB model and the DSP session pay their startup cost once;
   every request after that is single-digit milliseconds.

## Measured performance (Z Flip 6, cool state, LAN from a Mac)

| workload | htp-embed (NPU) | llama.cpp Vulkan (GPU, v1.3.0, f16acc) |
|---|---|---|
| single short query | **8-15 ms** (LAN ~20 ms) | 56-63 ms |
| 900-char doc | **~200 ms** (~4.8k tok/s) | ~1.0 s (~1.2k tok/s) |
| 100-doc batch, one request | **845 ms engine / 1.02 s incl. LAN** (10.2 ms/doc) | ~4 s |
| 1500-char input via `chunk_avg` | 237 ms | ~2.4 s (single-pass, 8k ctx) |
| KB retrieval quality | recall@1 0.964 / MRR 0.982 | recall@1 0.964 / MRR 0.982 |

Vectors from NPU and GPU builds of the same model are **not interchangeable** (quantization
drift, cross-stack cos 0.76-0.96) — pick one backend per index and rebuild if you switch.

## Requirements & supported devices

- Android 12+ (verified on Android 16), arm64
- The model file + the 10 Android libs — see [scripts/](scripts/), md5-pinned; nothing
  proprietary is redistributed in this repo

| SoC | Hexagon | status |
|---|---|---|
| **Snapdragon 8 Gen 3** (SM8650, incl. "for Galaxy") | v75 | ✅ **verified** — built & benchmarked on Galaxy Z Flip 6; one model file works on every 8 Gen 3 device (S24, Xiaomi 14, OnePlus 12, iQOO 12 …) |
| Snapdragon 8 Elite (SM8750) | v79 | ⚠️ swap in V79 stub/skel + SM8750-compiled model, no code change |
| Snapdragon 8 Gen 2 (SM8550) | v73 | ⚠️ same, with V73 assets |
| Exynos 2400 / MediaTek Dimensity / Google Tensor / SD 8 Gen 1 (v69) | — | ❌ no Hexagon fastRPC stack (or scarce model builds) |

Details and the "what exactly to swap" recipe: [docs/supported-devices.md](docs/supported-devices.md).

## Quickstart (Termux)

```bash
pkg install clang make git python
git clone https://github.com/walker83/htp-embed && cd htp-embed

# 1. runtime assets (model + Android libs) -> ./runtime
./scripts/setup-model.sh          # downloads + md5-verified (manual fallback documented)
./scripts/extract-libs.sh         # pulls the 10 bionic libs out of the Gallery APK + md5 checks

# 2. build
make                              # -> build/npu-embedd

# 3. run
./packaging/npu-embed.sh start    # sets env, starts server; 'status'/'stop'/'restart' too
#   port 8819, bearer key from ./runtime/api.key (create one if absent)

# 4. try it
./scripts/client_example.py "你好世界"
```

Keep-alive is honored (HTTP/1.1), so a client can hold one connection and stream requests at
~10 ms each. For ingestion, send arrays (up to 1024) in one shot.

## API

`POST /v1/embeddings` (Bearer auth, same key as your GPU endpoint if you reuse the key file)

| field | type | notes |
|---|---|---|
| `input` | string \| string[] | 1..1024 items |
| `encoding_format` | `float` (default) \| `base64` | base64 = little-endian float32, 2.2× smaller payload |
| `overflow` | `error` (default) \| `chunk_avg` \| `truncate` | see below |

Response carries `x_npu_ms` (per item), `x_npu_ms_total`, `x_npu_overflow`.

**Overflow semantics** — the NPU signatures cap at 1024 tokens. `error` rejects anything over
the configured char guard (HTTP 422) instead of returning garbage; `chunk_avg` lets the LiteRT
engine chunk internally and average (verified: 1500 chars → 237 ms, sane vector); `truncate`
keeps the legacy (dangerous) behavior for A/B only.

`GET /health` needs no auth and reports model/dim/limits.

## Running as a service

`packaging/npu-embed.sh start` installs a **runit** service (`$PREFIX/var/service/npu-embed`),
the same supervisor Termux uses for sshd/postgres. Crash auto-restart (~7 s) is verified;
on boot it comes back with `termux-services` enabled. A wake-lock is held while running.

## Repo layout

```
src/npu_embedd.cc        the server (single file, ~600 lines C++17)
include/litert-lm/c/     LiteRT-LM C API headers (Apache-2.0, from google-ai-edge/litert-lm)
scripts/                 asset setup with md5 pins, example client, secret audit
packaging/               service manager + runit run script
bench/                   latency/consistency benchmark used for the numbers above
docs/                    unsigned-PD write-up, benchmarks, supported devices, business scenarios
```

## Security

No credentials, endpoints, or deployment specifics live in this repository — `scripts/audit-secrets.sh`
scans every tracked file (credential patterns, unpinned hex hashes, private IPs) and is safe to
run in CI:

```bash
./scripts/audit-secrets.sh   # -> "audit OK"
```

## Roadmap

- [ ] autodetect Hexagon version → fetch matching V73/V75/V79 stub+skel (8 Gen 2 / 8 Elite)
- [ ] use `litert_lm_embedding_engine_compute_embedding_batch` for true batched HTP submission
- [ ] optional CPU fallback when no DSP session can be opened (diagnostic mode)
- [ ] multi-model support (one NPU session per model; LiteRT loads one context binary at a time)

## License

Apache-2.0 for everything authored here and for the vendored LiteRT-LM headers.
The Qualcomm/Gallery libraries and the model file are **not** part of this repository —
each setup script pins their md5 and documents the canonical source.
