# Business scenarios — 业务场景

htp-embed is not a demo of "NPU can do embeddings". It is the last missing piece of a
fully-local personal knowledge-base stack. 本项目不是"NPU 能做 embedding"的演示，
而是端侧个人知识库全链路里缺失的最后一环。

## Scenario 1 — on-device knowledge base RAG（数据不出手机）

A phone you already carry becomes the retrieval backend for everything you dump into it —
chat exports, notes, PDFs, web clippings:

```
文档/聊天记录/笔记 ──切块──▶ htp-embed（NPU, 10.2ms/块, 100块=1秒）
        │
        ▼
同机向量库（LanceDB / pgvector / pg_duckdb —— 构建资产已在设备上）
        │
        ▼
本地 AI 助手提问 ──▶ 20ms 向量检索 ──▶ 引用片段 ──▶ 端到端不出内网
```

- **Private by physics**: chat logs, medical records, financial notes never leave the
  device. There is no upload path at all — embedding, storage, retrieval, and (optionally)
  generation all happen on one phone. 聊天记录/病历/财务笔记这类不敢上云的资料，
  物理上出不了设备。
- **Always-on by design**: the service runs under runit with a wake-lock; Hexagon NPU
  inference draws a fraction of the power the GPU route would — this is what makes a
  7×24 phone-resident retrieval service practical on battery.
- 10.2 ms per chunk ingestion means a 10,000-chunk KB rebuild is ~2 minutes of NPU time,
  not an evening of GPU time.

## Scenario 2 — the knowledge node of a small fleet（局域网知识节点）

One spare/backup phone on the home LAN is a retrieval node for every assistant in the
household fleet: desktop agents, another phone, a laptop toolchain — all speak plain HTTP
to `http://<phone>:8819/v1/embeddings` with a bearer key. The phone becomes an appliance:
crash auto-restart (runit), boot persistence, zero login, one key file.

同一部闲置手机 = 全家 AI 助手的检索节点。桌面 agent、另一台手机、笔记本工具链都打
同一个 HTTP 接口；runit 崩溃自愈 + 开机自启让它 behave 像个家电，而不是个测试进程。

## Scenario 3 — offline/edge assistant retrieval（无网/弱网助手）

Travel, plane mode, censored networks: the assistant that answers "我上次存的那段配置"
needs an index, not the internet. With the NPU route the index lives on the phone and
queries cost ~20 ms — no connectivity dependency anywhere in the retrieval path.
无网环境下的"我记得我存过…"——索引在手机上，检索 20ms，整条链路不依赖任何连接。

## Scenario 4 — the open-source distribution story（开源外溢）

Everything above composes from public parts: LiteRT-LM (Apache-2.0) + a Gallery-extracted
bionic QNN stack + one pre-compiled model. Any Snapdragon 8 Gen 3 device owner can
replicate the whole stack in an evening with two setup scripts — which is exactly why the
repo exists: the bypass knowledge (unsigned PD, linker-namespace workaround, overflow
semantics) used to live in one person's shell history; now it lives in a repo with a
support matrix.

## What this repo deliberately is NOT

- Not a general inference engine: one embedding model family, one DSP session, HTTP in /
  vectors out. This is a load-bearing component, not a framework.
- Not a vector store: point it at LanceDB/pgvector/pg_duckdb/whatever — separation is
  deliberate so the vector store can live beside it on the same device.
- Not a cloud product: the value proposition is the opposite — nothing leaves the device.

---

htp-embed 不是一个通用推理框架（单模型、单 DSP 会话、HTTP 进向量出——它是承重件不是平台），
也不做向量库（同机并置 LanceDB/pgvector 任选，解耦是有意的），更不做云服务——
它的价值恰恰是"什么都不出设备"。
