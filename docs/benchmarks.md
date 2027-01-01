# Benchmarks — Hexagon NPU vs Vulkan GPU vs CPU (same device)

All numbers measured on one Galaxy Z Flip 6 (8 Gen 3 / SM8650-class, Android 16, stock):
NPU = this server (HTP v75, `litertlm` int8 build), GPU = llama.cpp v1.3.0 Vulkan (Adreno 750,
Adreno-tuned tiles + packed-f16 matmul patches, EmbeddingGemma-2 UD-Q4_K_XL GGUF), CPU = the
same GGUF on the Cortex-X4. LAN = Mac mini → phone over Wi-Fi.

## Latency

| workload | NPU (htp-embed) | GPU (llama.cpp) | CPU |
|---|---|---|---|
| short query (~6 tok) | **8-15 ms** (LAN 17-20 ms) | 56-63 ms | 17-22 ms |
| ~900 char doc (~930 tok) | **~200 ms** | ~1.0 s | ~3.5 s |
| 100 docs, one batched request | **845 ms engine** (10.2 ms/doc incl. LAN) | ~4 s | — |
| 1500 chars via `chunk_avg` | 237 ms | ~2.4 s | — |

Throughput in the linear region: **~4.8k tok/s NPU vs ~1.15k tok/s GPU → ~4-5×**.

## Retrieval quality (the reason speed is worth having)

28 real-Chinese knowledge-base chunks (8 topics × 4, deliberately similar within a topic)
and 28 paraphrased queries; each backend ranked against its own index:

| metric | NPU | GPU |
|---|---|---|
| recall@1 | 0.964 | 0.964 |
| recall@3 | 1.000 | 1.000 |
| MRR | 0.982 | 0.982 |
| misses | identical single query | identical single query |
| top1-top2 margin (median) | **0.153** | 0.081 |

The NPU build is an int8 quantization of the same weights, so per-query agreement with the
GPU build is only cos 0.76 (short) to 0.96 (long docs) — **vectors from the two backends must
not be mixed in one index**. Ranking structure, however, matched on all 28 queries, and the
int8 build's score margins were 2× wider (more headroom for top-k cutoffs).

## Operational notes

- GPU llama.cpp holds one Adreno instance per process; running two Vulkan servers on one
  device causes UVM thrash (130 s stalls). The NPU service (Hexagon) and the GPU service
  (Adreno) coexist cleanly — they were verified side by side before the GPU one was retired.
- Keep-alive removes one Wi-Fi RTT per request: 20 queries on one connection = 20 ms/query,
  vs 27 ms/query with a fresh connection per request.
- `encoding_format: "base64"` shrinks each vector from ~8.9 KB (text floats) to 4.1 KB.

Reproduce: `bench/bench.py` (latency + base64-vs-float consistency + 100-doc batch), and the
KB harness described above lives in the author's deployment notes — the numbers above are the
honest record of that machine.
