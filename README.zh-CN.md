# htp-embed

[English](README.md) | [简体中文](README.zh-CN.md)

**跑在高通 Hexagon NPU（HTP）上的 OpenAI 兼容 embedding 服务——非 root、Termux 原生、单查 ~10ms。**

EmbeddingGemma-2 模型本身多语种（100+ 语言），中文/英文/中英混排在同一索引下直接检索——
服务端对语言零假设，UTF-8 原样进引擎。

**这一切的落点**——端侧个人知识库全栈：文档 → NPU embedding（10ms/块）→ 同机向量库
→ 本地 AI 助手 20ms 检索，数据物理上不出手机。详述：
[docs/business-scenarios.md](docs/business-scenarios.md)。

`htp-embed` 把 LiteRT-LM 的 `.litertlm` 模型（EmbeddingGemma，SM8650/HTP-v75 预编译）
挂成 Android 设备上的常驻 HTTP 服务：讲 OpenAI `/v1/embeddings` 方言（input 支持字符串或
数组、`encoding_format: float|base64`），HTTP keep-alive，单请求最多 1024 条批量，超长输入
**显式拒绝而不是悄悄返回坏向量**。

在 Galaxy Z Flip 6（骁龙 8 Gen 3 / Adreno 750 + Hexagon v75、Android 16、**无 root**、
Termux 内）开发并实测：同机对比 llama.cpp Vulkan GPU embedding 服务，**吞吐约 4-5×，
检索质量完全一致**（28 块/28 查询知识库基准：两边 recall@1 都是 0.964，
详见 [docs/benchmarks.md](docs/benchmarks.md)）。

```
$ curl -s localhost:8819/health
{"ok":true,"backend":"npu-htp-v75","model":"embeddinggemma-2-text-270m","dim":768,...}

$ curl -s localhost:8819/v1/embeddings -H "Authorization: Bearer $KEY" \
    -d '{"input": ["块一", "块二"], "encoding_format": "base64"}'
{"object":"list","model":"eg2-npu-270m","data":[...],"x_npu_ms":[8.0,9.0],...}
```

## 为什么做这个

骁龙手机的 Hexagon NPU 是板上最强的 ML 算力，但在 stock 设备上，应用要过 vendor 的
signed-PD 关卡，Termux（`untrusted_app` SELinux 域）被挡在 `/dev/adsprpc-smd` 外面。
本项目打通并完整记录了绕行路径：

1. **unsigned PD 会话**——`dlopen("libcdsprpc.so")` → `remote_session_control(2, {domain:CDSP, enable:1})`
   在引擎加载前开一个*无签名*保护域（原理与坑全录：[docs/unsigned-pd.md](docs/unsigned-pd.md)）；
2. **bionic QNN/LiteRT 派发库**——10 个 Android `.so`（QNN HTP v75 stub+skel、LiteRT
   Qualcomm dispatch 等）从 Google AI Edge Gallery APK 提取到 Termux 可读目录，
   经 `LD_LIBRARY_PATH` / `ADSP_LIBRARY_PATH` 接线；
3. **单进程常驻**——207MB 模型与 DSP 会话只付一次启动成本，之后每条请求都是个位数毫秒。

## 实测性能（Z Flip 6 凉态，Mac 经 Wi-Fi 局域网）

| 负载 | htp-embed（NPU） | llama.cpp Vulkan（GPU, v1.3.0, f16acc） |
|---|---|---|
| 短查询 | **8-15ms**（局域网 ~20ms） | 56-63ms |
| 900 字长文 | **~200ms**（~4.8k tok/s） | ~1.0s（~1.2k tok/s） |
| 100 块单请求 | **引擎 845ms / 含网络 1.02s**（10.2ms/块） | ~4s |
| 1500 字 `chunk_avg` | 237ms | ~2.4s（单发 8k ctx） |
| 知识库检索质量 | recall@1 0.964 / MRR 0.982 | recall@1 0.964 / MRR 0.982 |

NPU 与 GPU 两套实现产出的向量**不可互换**（量化漂移，跨栈 cos 0.76-0.96）——
一个索引用一个后端，换后端必须全量重建。

## 依赖与支持机型

- Android 12+（Android 16 实测），arm64
- 模型文件 + 10 个 Android 库：见 [scripts/](scripts/)，全部 md5 锚定；本仓库不分发任何专有文件

| SoC | Hexagon | 状态 |
|---|---|---|
| **骁龙 8 Gen 3**（SM8650，含 for Galaxy） | v75 | ✅ **实测**——Z Flip 6 上开发跑分；同一份模型文件通吃所有 8 Gen 3 机型（S24、小米 14、一加 12、iQOO 12…） |
| 骁龙 8 Elite（SM8750） | v79 | ⚠️ 换 V79 stub/skel + 对应编译模型，零代码改动 |
| 骁龙 8 Gen 2（SM8550） | v73 | ⚠️ 同上，换 V73 配套 |
| Exynos 2400 / 联发科天玑 / Google Tensor / 骁龙 8 Gen 1（v69） | — | ❌ 无 Hexagon fastRPC 栈（或模型编译产物稀缺） |

明细与"到底换哪些文件"：[docs/supported-devices.md](docs/supported-devices.md)。

## 快速开始（Termux）

```bash
pkg install clang make git python
git clone https://github.com/walker83/htp-embed && cd htp-embed

# 1. 运行时资产（模型 + Android 库）-> ./runtime
./scripts/setup-model.sh          # 下载 + md5 校验（附手动兜底说明）
./scripts/extract-libs.sh         # 从 Gallery APK 提取 10 个 bionic 库 + md5 校验

# 2. 编译
make                              # -> build/npu-embedd

# 3. 起服务
./packaging/npu-embed.sh start    # 自动配环境变量；status/stop/restart 同理
#   端口 8819，鉴权 key 在 ./runtime/api.key（不存在会自动生成）

# 4. 试一发
./scripts/client_example.py "你好世界"
```

服务端支持 HTTP/1.1 keep-alive：客户端持一条连接流式打请求，每条 ~10ms。入库用数组
批量（单请求 ≤1024 条）最划算。

## API

`POST /v1/embeddings`（Bearer 鉴权，可复用你 GPU 服务的 key 文件）

| 字段 | 类型 | 说明 |
|---|---|---|
| `input` | string \| string[] | 1..1024 条 |
| `encoding_format` | `float`（默认）\| `base64` | base64 = 小端 float32，payload 小 2.2× |
| `overflow` | `error`（默认）\| `chunk_avg` \| `truncate` | 见下 |

响应附 `x_npu_ms`（逐条）、`x_npu_ms_total`、`x_npu_overflow`。

**超长语义**——NPU 签名上限 1024 token：`error` 超过字符护栏直接 HTTP 422（绝不给垃圾
向量）；`chunk_avg` 由 LiteRT 引擎内切块再平均（实测 1500 字 → 237ms，向量正常）；`truncate`
是旧行为，仅供 A/B 对照，别用于生产。

`GET /health` 免鉴权，返回模型/维度/限额。

## 常驻服务

`packaging/npu-embed.sh start` 会安装 **runit** 服务（`$PREFIX/var/service/npu-embed`，
与 Termux 的 sshd/postgres 同一套监督机制）：崩溃 ~7 秒自动拉起（已实测），启用
`termux-services` 后开机自启，运行期持有 wake-lock。

## 仓库结构

```
src/npu_embedd.cc        服务端（单文件 ~600 行 C++17）
include/litert-lm/c/     LiteRT-LM C API 头文件（Apache-2.0，来自 google-ai-edge/litert-lm）
scripts/                 资产准备（md5 锚定）、示例客户端、密钥审计
packaging/               服务管理脚本 + runit run 模板
bench/                   时延/一致性基准（上面数字的出处）
docs/                    unsigned-PD 原理、基准对比、支持机型、业务场景
```

## 安全

仓库内不含任何凭据、内网地址、部署细节——`scripts/audit-secrets.sh` 扫全部受控文件
（凭据模式、未锚定的 hex 哈希、内网 IP），可直接进 CI：

```bash
./scripts/audit-secrets.sh   # -> "audit OK"
```

## 路线图

- [ ] 自动探测 Hexagon 代数 → 拉对应 V73/V75/V79 stub+skel（8 Gen 2 / 8 Elite）
- [ ] 改用 `litert_lm_embedding_engine_compute_embedding_batch` 做真正的 HTP 批提交
- [ ] DSP 会话打不开时的 CPU 兜底诊断模式
- [ ] 多模型支持（一个 NPU 会话一个模型；LiteRT 同期只载一份 context binary）

## 许可

本项目与 vendored 的 LiteRT-LM 头文件均为 Apache-2.0。
Qualcomm/Gallery 的库与模型文件**不在仓库内**——各 setup 脚本给出 md5 锚点与权威来源。
