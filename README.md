# FBW-X OS

[中文](README.md) | [English](README.en.md)

**本地优先的前沿通用多模态 Agent 操作系统 · Local-First Frontier General Agent OS**

<p align="center">
  <img src="docs/assets/showcase/workflow-dag-complete.png" alt="FBW-X OS v0.25.0 — 2D Visual DAG Workflow & Dual-Layer QC Studio" width="920" />
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3da639" alt="AGPL-3.0" /></a>
  <img src="https://img.shields.io/badge/version-v0.25.0-7c5cff" alt="v0.25.0" />
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6.8-41CD52" alt="Qt 6.8" />
  <img src="https://img.shields.io/badge/Windows-10%2F11%20x64-0078D6" alt="Windows" />
  <img src="https://img.shields.io/badge/tests-660%20native%20%2B%20121%20UI%20PASS-2fb886" alt="Tests Pass" />
  <img src="https://img.shields.io/badge/compute-Online%20%2B%20Local%20%2B%20LAN%20GPU-ff6b9d" alt="Hybrid Compute" />
  <img src="https://img.shields.io/badge/cloud-zero--lock--in-333" alt="Zero Cloud Lock-in" />
</p>

FBW-X OS 不是又一个套壳聊天框，也不是单一的云端抽卡工具。

它是一套用 **原生 C++20 / Qt 6.8** 构建的**本地优先、三模混合算力、可审计、自进化**的**全公司多岗位通用多模态 Agent 操作系统**——刻意选择多模态生产中最难的 **Director（AIGC 视频全链路）** 作为旗舰攻坚验证场景，把同一套 **DAG 并发调度 + 双层质检自愈 + 偏好 DNA + 原生 MCP 总线 + 预算红线** 底座横向赋能给 **产品、AIGC 视觉、视频、宣发与运营** 全公司跨部门协同。

---

## 不止是导演台：一套 OS 串联全公司 5 大岗位协同

> **架构设计逻辑**：影视视频是多模态 AI 生产最极端的压力测试（长文本 + 图 + 视频 + 音 + 剪辑 + 跨镜一致性 + 高算力成本）。一旦最难的视频链路在本地 OS 底座上跑通闭环，通过不同行业 Pack、SOP 模板与 MCP 连接器向下覆盖产品、AIGC、宣发与运营，即可让全公司共享同一套算力池、品牌 DNA、审批流与预算红线。

| 岗位 / 部门 | 典型重复性工作痛点 | FBW-X OS v0.25.0 复用底座与自动化链路 |
|---|---|---|
| **产品岗（Product）** | 读 PRD / 竞品文档、提炼核心卖点、同步下游部门耗时长且口径易漂移 | `llm_step` + Research Pack：结构化拆解卖点与受众痛点，锁定全公司统一事实源 |
| **AIGC 视觉岗（Design）** | 批量出主图/海报/多比例裂变、肉眼挑坏图、品牌视觉难以跨人统一 | Design Pack + 本机 ComfyUI/H3 草稿并发 + 像素/VLM 质检 + 品牌风格 DNA |
| **视频岗（Video · 旗舰）** | 跨 5+ 工具倒素材、草稿期狂烧云端额度、审片改 2 秒整段重抽重剪 | Director Pack + 三模混算 + 波次并发 + FFmpeg 真粗剪 + **时间码手术刀返修** |
| **宣发增长岗（Marketing / PR）** | 一条成片/卖点需人工改写小红书、抖音口播、公众号与投流 A/B 变体 | **Text-to-DAG 并发分支**「一鱼多吃」派生全平台内容 + 偏好记忆锁定品牌话术 |
| **运营管理岗（Operations）** | 手动填排期表、各部门 API 费用糊涂账、共享配置容易泄密 API Key | **原生 MCP 总线（stdio/http）** 回写飞书/Notion + 预算红线硬熔断 + 零私钥团队包 |

---

## 目录

- [不止是导演台：一套 OS 串联全公司 5 大岗位协同](#不止是导演台一套-os-串联全公司-5-大岗位协同)
- [真实软件界面与全链路实拍](#真实软件界面与全链路实拍)
- [真实工作环境：为什么需要 FBW-X OS](#真实工作环境为什么需要-fbw-x-os)
- [六大核心前沿系统详解](#六大核心前沿系统详解)
- [系统架构与核心源码映射](#系统架构与核心源码映射)
- [真实生产环境部署与 60 秒上手](#真实生产环境部署与-60-秒上手)
- [能力矩阵（按真实代码维护）](#能力矩阵按真实代码维护)
- [源码构建与原生自动化验收](#源码构建与原生自动化验收)
- [安全、数据主权与旧版通道](#安全数据主权与旧版通道)

---

## 真实软件界面与全链路实拍

> 以下所有截图均为 **FBW-X OS v0.25.0** 原生 Windows 客户端（1440×940，Obsidian Studio 深色视觉体系）真实运行渲染捕获，无任何概念图或后期修饰。

### 1. 标志性 3D 档案首页（零登录秒开）

启动即进入原生 OpenGL 3D 紫色柱阵档案台：直接检索剧本、分镜、素材、制作队列与最近工程，顶栏一键直达模型线路、60 秒快速向导、工作流编排台与团队中心。

<p align="center">
  <img src="docs/assets/showcase/home-3d-archive.png" alt="FBW-X OS v0.25.0 3D Archive Home" width="880" />
</p>

### 2. Obsidian Studio 导演工作台与三模混合算力实时面板

左侧按「工作区 / 制作管线 / 专业制作环节 / OS 底座」四层结构组织，右侧实时展示当前工程状态、**在线 / 本机 / 私有服务器三模算力在线数**与队列成果；新手提供一键起步指令，零门槛上手。

<p align="center">
  <img src="docs/assets/showcase/workspace-director.png" alt="FBW-X OS v0.25.0 Director Workspace" width="880" />
</p>

### 3. ✨ AI 一句话编排工作流（Text-to-DAG）与 2D 并发画布

在顶部发光指令栏输入一句自然语言——例如：
> `本机草稿先生成两版A/B对比图，人工审核门禁后合成15秒带配音成片`

系统即刻将其编译为 **8 节点双并发分支 2D 可视化 DAG**（`LLM 拆解 → A/B 双路草图并行 → 导演审核门禁 → 视频与配音并行 → FFmpeg 可播放粗剪 → 成品打包`），支持拖拽平移、Ctrl+滚轮缩放、右侧可视化增删改节点，并可一键另存为团队 SOP 模板。

<p align="center">
  <img src="docs/assets/showcase/workflow-ai-dag.png" alt="FBW-X OS v0.25.0 Text-to-DAG Compiler" width="880" />
</p>

### 4. 波次真并发执行、双层质检与 👍/👎 偏好自进化闭环

启动后，无依赖分支自动进入**多线程波次真并发（`并发x2`）**；命中人工门禁自动高亮暂停等待导演锁版，批准后继续跑完全链路并输出实时 **硬技术 QC + 视觉语义 QC** 双进度条；在右侧一键点击 **「👍 采纳沉淀 / 👎 标记避坑」**，系统自动沉淀正向风格 DNA 与负向避坑约束并在下次运行中自动注入。

<p align="center">
  <img src="docs/assets/showcase/workflow-dag-complete.png" alt="FBW-X OS v0.25.0 Concurrent DAG Run & QC HUD" width="880" />
</p>

### 5. 用量与费用统计中心 + 单项目/单日预算红线熔断

实时汇总 **在线 BYOK 微元回执、本机免费引擎调用、私有 GPU 服务器算力与 SHA-256 缓存节省**；支持配置单项目 / 单日预算红线，超限时**自动强制降级至本机/私有免费算力**或触发人工审批，并可一键导出 UTF-8 BOM CSV 供财务/制片对账。

<p align="center">
  <img src="docs/assets/showcase/usage-budget-guardrail.png" alt="FBW-X OS v0.25.0 Usage Analytics & Budget Guardrail" width="880" />
</p>

---

## 真实工作环境：为什么需要 FBW-X OS

在真实个人创作者、AIGC 工作室与企业内容团队的日常工作流中，通常会遇到四类结构性痛点：

| 真实生产痛点 | 传统工具 / 裸脚本的局限 | FBW-X OS v0.25.0 的工程解法 |
|---|---|---|
| **模型碎片化与高额抽卡费** | 剧本用云端、出图切 ComfyUI、视频换平台、配音再导出，来回拷贝且草稿阶段就烧昂贵在线 API | **三模混合算力底座**：草稿档自动走本机免费 GPU（Ollama/ComfyUI/Tela）或局域网算力机，终稿档与高难度镜头无缝路由在线旗舰 API，超预算自动熔断降级 |
| **一处微调、整条管线重跑** | 审片发现第 2 秒画面不对，只能整段重新生成、重新对齐音频字幕，浪费时间与算力 | **SHA-256 内容寻址增量缓存 + 时间码反查重渲**：输入 `00:02.0` 与返修意见，自动溯源上游责任节点做手术刀级单点重渲，其余上游零重算 |
| **坏帧/崩脸靠肉眼人工筛选** | 批量出图/视频混杂纯黑帧、坏图、畸变或服化道漂移，返工率极高 | **双层质检自愈闭环**：真实图像像素分析拦截黑帧/坏图 + 实时 VLM 视觉一致性审片，不达标自动生成 `repair_prompt_hint` 并沿回退链升级算力重试 |
| **老手经验散落、团队难复制** | 优秀 Prompt、工作流参数、模型路由全靠个人微信/记事本传授，新人上手慢且易泄密 API Key | **偏好自进化 DNA 记忆库 + 零私钥 `.fbwx-team.json` 团队包**：高分节点自动沉淀，一键导入即可 3 分钟对齐全工作室算力拓扑、Pack 与 SOP，严禁导出任何私钥 |

---

## 六大核心前沿系统详解

### 1. 三模混合算力底座 + 局域网 GPU 集群零配置发现
- **源码**：[`src/local-provider.*`](src/local-provider.h) · [`src/engine-discovery.*`](src/engine-discovery.h) · [`src/local-media-adapter.*`](src/local-media-adapter.h) · [`deploy/fbwx-worker/`](deploy/fbwx-worker/)
- **统一纳管三种算力拓扑**：
  - **`online`（在线 BYOK）**：OpenAI 兼容、Anthropic、DeepSeek、H3 / MiniMax、Wan3、Seedance、json-media 及音频 TTS/SFX/BGM 线路。
  - **`local`（本机免费引擎）**：自动探测本机 NVIDIA GPU 显存（`nvidia-smi`）、内置 `ffmpeg.exe`，以及 Ollama（`:11434`）、LM Studio（`:1234`）、Strata（`:8080`）、ComfyUI（`:8188`）、Tela H3（`:17860`）。
  - **`remote_server`（工作室私有/局域网 GPU 集群）**：在工作室任意有空闲显卡（如 RTX 4090 / 4070 Ti / A6000）的机器上运行零依赖 Python 代理 [`deploy/fbwx-worker/worker_server.py`](deploy/fbwx-worker/worker_server.py)，通过 **UDP `:18901` 自动发现信标（`FBWX-DISCOVER-V1`）** 即刻被客户端识别并实时上报显存余量与队列深度。
- **自适应稳定性**：每条线路维护 **EWMA 延迟遥测 + 连续 3 次失败自动熔断 + 防环主备回退链**，一条线路拥堵或超时即自动无感切换备线。

### 2. AI 一句话编排（Text-to-DAG）+ 波次并发与时间码血缘引擎
- **源码**：[`src/workflow-engine.*`](src/workflow-engine.h) · [`src/workflow-studio.*`](src/workflow-studio.h)
- **自然语言编译工作流（`compileNaturalLanguageWorkflow`）**：支持在线导演 LLM 编排与 `<2ms` 极速本地语义规则引擎双模式，自动识别 A/B 对比并发分支、本机草稿降级、人工门禁、横竖屏规格、音画粗剪与 MCP 工具调用，直接生成合法无环的 `fbwx-workflow/1` DAG。
- **波次真并发与协作式取消**：Kahn 拓扑校验后按依赖层级分波次，独立分支通过 `std::async` 多线程并发调度，并支持随时点击「停止」协作取消、断点续跑与人工审核门禁（`human_gate`）。
- **SHA-256 草稿 / 终稿双档增量缓存**：以节点定义、上游输入哈希与质量档位（`draft` / `final`）计算确定性签名，草稿和终稿独立缓存、互不污染。
- **时间码反查手术刀级重渲（`patchNodeByTimecode`）**：基于 `timeline_lineage` 血缘图谱，输入成片问题时间码（如 `00:02.0` 或 `1.5s`）与修改要求，自动定位上游镜头/生图节点注入 `[审片返修@Xs]` 并单点重渲，其余上游节点 100% 命中缓存。

### 3. 像素级硬质检 + 实时 VLM 视觉审片 + FFmpeg 真成片装配
- **源码**：[`src/production-quality.*`](src/production-quality.h)
- **硬技术 QC（`analyzeImagePixels`）**：直接解码真实图像像素，计算暗像素占比与亮度标准差，精准拦截黑帧、白屏、纯色崩图与损坏文件。
- **视觉语义 VLM QC（`invokeLiveVlmQc`）**：在线配置视觉多模态模型时，自动将生成图编码为 JPEG 提交审核人脸/手部畸变及角色服装锚点一致性，并输出 `repair_prompt_hint` 触发自愈重试（离线测试环境严格隔离外网）。
- **FFmpeg 可播放 MP4 粗剪（`assemblePlayableMp4`）**：`edit_assemble` 节点直接调用随包 `tools/ffmpeg.exe` 将分镜图/视频与音轨合成为真实可播放的 `.mp4` 粗剪成片并生成 `timeline_lineage`，工作台右侧一键点击 **「▶ 播放粗剪 MP4」** 即可审片。

### 4. Chosen / Rejected 偏好自进化记忆闭环
- **源码**：[`src/memory-bank.*`](src/memory-bank.h)
- **自动沉淀 + 人工双向反馈**：工作流中高分节点（`QC ≥ 0.85`）自动去重沉淀至工作室 **风格 DNA 记忆库（`fbwx-memory/1`）**；导演可在任意节点右侧一键点击 **「👍 采纳沉淀」**（正向 DNA）或 **「👎 标记避坑」**（负向避坑规则）。
- **自动编译强化**：每次启动工作流前，`compilePromptWithPreferences` 自动将匹配行业 Pack 的正向风格配方与历史避坑规则编译注入简报，实现越用越贴合团队审美标准。

### 5. 原生 JSON-RPC 2.0 MCP 工具总线 & 行业 Pack 沙箱
- **源码**：[`src/mcp-bridge.*`](src/mcp-bridge.h) · [`src/pack-registry.*`](src/pack-registry.h) · [`src/team-bundle.*`](src/team-bundle.h) · [`src/team-center-dialog.*`](src/team-center-dialog.h)
- **原生 MCP Client**：无需 Node/外部胶水，原生支持本地 `stdio` 子进程与远程 `http` JSON-RPC 2.0 MCP Server（`initialize` / `tools/list` / `tools/call`），可直接作为 `mcp_tool` 节点编排进 2D DAG 流水线。
- **行业 Pack 能力沙箱**：内置 **Director（影视短剧）**、**Design（商业视觉）**、**Research & Office（通用调研与办公）** 三套开箱即用 Pack 与 5 套行业 SOP 模板，按 Pack 声明精细管控工具权限边界。
- **零私钥团队协作**：一键导出 `.fbwx-team.json` 同步算力拓扑、Pack、SOP 与 MCP 配置，自动剥离全部 API Key / Token。

### 6. 预算治理与用量统计中心
- **源码**：[`src/usage-analytics.*`](src/usage-analytics.h) · [`src/billing.*`](src/billing.h)
- 实时统计在线微元账单、本机/私有算力占比、高频模型排行与缓存节省估算；配置单项目 / 单日预算红线后，超限自动拒绝昂贵在线 API 并严格过滤降级至非在线（本机 / 私有 GPU）线路。

---

## 系统架构与核心源码映射

```mermaid
flowchart TB
    subgraph UI["Obsidian Studio 原生交互层 (C++20 / Qt 6.8)"]
        Home["3D OpenGL 档案首页<br/>src/archive.*"]
        WS["导演工作台 & 分镜/资产/剪辑<br/>src/window.* · src/stages.*"]
        DAGUI["2D 可视化 DAG 编排台 & Text-to-DAG<br/>src/workflow-studio.*"]
        TeamUI["用量统计 · 预算红线 · 团队/MCP 中心<br/>src/billing.* · src/team-center-dialog.*"]
    end

    subgraph CORE["FBW-X OS 核心引擎层"]
        WFE["DAG 波次并发调度 & 时间码血缘引擎<br/>src/workflow-engine.*"]
        QC["像素级硬质检 + VLM 审片 + FFmpeg 粗剪<br/>src/production-quality.*"]
        MEM["风格 DNA & Chosen/Rejected 偏好记忆库<br/>src/memory-bank.*"]
        MCP["原生 JSON-RPC 2.0 MCP 总线 & Pack 沙箱<br/>src/mcp-bridge.* · src/pack-registry.*"]
        BUD["用量核算 & 预算红线熔断器<br/>src/usage-analytics.*"]
    end

    subgraph FABRIC["三模混合算力底座 (Hybrid Compute Fabric)"]
        Router["EWMA 延迟遥测 · 3次熔断 · 主备回退链<br/>src/local-provider.* · src/engine-discovery.*"]
        Online["在线 BYOK API<br/>OpenAI / Anthropic / DeepSeek / H3 / Wan3 / Seedance"]
        Local["本机免费 GPU 引擎<br/>Ollama / LM Studio / Strata / ComfyUI / Tela H3 / FFmpeg"]
        LAN["局域网 GPU 集群 (UDP :18901 零配置发现)<br/>deploy/fbwx-worker/worker_server.py"]
    end

    UI --> CORE
    WFE --> QC
    WFE --> MEM
    WFE --> MCP
    WFE --> BUD
    WFE --> Router
    Router --> Online
    Router --> Local
    Router --> LAN
```

更多深度设计文档：
- [架构设计详解（v0.25.0）](docs/ARCHITECTURE.md)
- [演进路线图（Roadmap）](docs/ROADMAP.md)
- [BYOK 与三模算力配置指南](docs/BYOK.md)
- [从源码构建指南](docs/BUILDING.md)
- [工作室 GPU 集群 Worker 部署说明](deploy/fbwx-worker/README.md)

---

## 真实生产环境部署与 60 秒上手

### 场景 A：单机创作者（Windows 10/11 + 独立 NVIDIA 显卡，如 RTX 4070 Ti / 4090）

1. **零登录启动**：运行 `FBW-X Director.exe`，无账号墙，直接进入 3D 档案首页。
2. **60 秒快速向导**：点击顶栏 **「快速向导」**，系统自动扫描本机 NVIDIA GPU 显存、`tools/ffmpeg.exe`，以及本机运行的 Ollama / LM Studio / ComfyUI / Tela H3，一键纳管并推荐最佳混合拓扑。
3. **接入在线高阶线路（可选）**：打开 **「算力与模型线路」**，使用一键预设填入 OpenAI / DeepSeek / Anthropic / H3 / Wan3 / Seedance 密钥（本机 Windows DPAPI 加密，绝不上传）。
4. **AI 一句话起跑流水线**：进入 **「工作流编排」**，在顶部指令栏输入需求并点击 **「✨ AI 生成 DAG」** → 选择 **「草稿档（优先本机）」** 快速验证分镜 → 门禁锁定后切 **「终稿档」** 一键输出 FFmpeg 可播放 MP4 粗剪与交付包。

### 场景 B：小型影视/设计工作室（1 台主力显卡机 + 多台轻薄本协同）

在装有高性能 NVIDIA GPU（如 RTX 4090）的工作室主机上，执行零依赖启动脚本（仅需 Python 3.10+）：

```powershell
# 在工作室 GPU 算力机运行（同时启动 HTTP :18900 代理与 UDP :18901 局域网自动发现信标）
cd deploy/fbwx-worker
.\start-worker.ps1 -Name "studio-rtx4090-01" -Port 18900 -Token "your-lan-token"
```

- 同局域网内任意一台同事电脑打开 FBW-X OS → 点击扫描算力，客户端通过 **UDP `:18901`** 自动发现 `studio-rtx4090-01` 的内网地址、实时 GPU 显存余量与任务队列深度。
- 主管在 **「生态、记忆与团队」** 导出零私钥 `.fbwx-team.json` 配置包发给团队成员导入，3 分钟统一全员算力拓扑、风格 DNA、行业 Pack 与 SOP 模板。

### 场景 C：接入外部工具（原生 MCP 工具总线）

在 **「生态、记忆与团队 → MCP 工具」** 添加任意标准 MCP Server（`stdio` 本地脚本或 `http` 远程端点），即可在 DAG 编排台中新增 `mcp_tool` 节点，将文件系统、飞书/Notion 归档、资产库查询或自研 Python 管线无缝串入影视/设计生产流。

---

## 能力矩阵（按真实代码维护）

| 核心能力 | 状态 | 真实实现与验证说明 |
|---|---|---|
| 无登录本地启动 & 3D 档案首页 | ✅ 已落地 | 零账号本地身份，OpenGL 3D 档案检索与项目清理 |
| 三模混合算力（在线 + 本机 + 私有服务器） | ✅ 已落地 | EWMA 延迟遥测、3 次失败自动熔断、防环主备回退链 |
| 局域网 GPU 集群代理 + UDP `:18901` 零配置发现 | ✅ 已落地 | `deploy/fbwx-worker/worker_server.py` + `QUdpSocket` 自动发现 |
| ✨ AI 一句话编排工作流（Text-to-DAG） | ✅ 已落地 | 在线导演 LLM + `<2ms` 本地语义规则引擎双模式 |
| 2D 可视化 DAG 画布 & 节点增删改编辑器 | ✅ 已落地 | 双排折返布局、拖拽缩放、可视化改参并另存团队模板 |
| 波次真并发调度 + 协作取消 + SHA-256 双档缓存 | ✅ 已落地 | `std::async` 独立分支并发、草稿/终稿独立增量缓存 |
| 像素级黑帧/坏图硬质检 + 实时 VLM 视觉审片 | ✅ 已落地 | `QImage` 像素分析 + OpenAI Vision 审核 + 自愈重试升级 |
| FFmpeg 可播放 MP4 粗剪 + ⏱ 时间码反查重渲 | ✅ 已落地 | `ffmpeg.exe` 真实合成 MP4 + `timeline_lineage` 单点返修 |
| 👍/👎 偏好自进化记忆闭环 & 风格 DNA 库 | ✅ 已落地 | 高分节点自动沉淀 + Chosen/Rejected 自动编译注入简报 |
| 原生 JSON-RPC 2.0 MCP 总线 & 行业 Pack 沙箱 | ✅ 已落地 | `stdio` + `http` 双传输、`mcp_tool` DAG 节点、3 套内置 Pack |
| 用量与费用统计中心 + 单项目/单日预算红线熔断 | ✅ 已落地 | 微元精确核算、UTF-8 BOM CSV 导出、超限强制降级非在线算力 |
| 零私钥 `.fbwx-team.json` 团队配置同步 | ✅ 已落地 | 同步拓扑/Pack/SOP，强制剔除全部 API Key / Token |
| 零云端静态更新 & 旧 0.12.x 登录版独立兼容 | ✅ 已落地 | GitHub + jsDelivr 分块 SHA-256；0.12.x 签名通道独立保留 |
| 多机集群显存动态分片与云端多人实时协同审片 | 📋 规划中 | v0.30+ 方向，见 [docs/ROADMAP.md](docs/ROADMAP.md) |

> 本表严格按当前代码库真实实现维护，未落地功能绝不写成“已支持”。

---

## 源码构建与原生自动化验收

### 构建环境（真实开发机验证）

- **操作系统**：Windows 10 / 11 x64（实测 NVIDIA GeForce RTX 4070 Ti 12GB）
- **编译器**：Visual Studio 2022（MSVC C++20）
- **框架与工具**：Qt 6.8（`Widgets / Sql / Network / Multimedia / MultimediaWidgets / Concurrent / OpenGLWidgets / Svg / Pdf`）、CMake 3.24+、Ninja、Microsoft WebView2 SDK `1.0.2903.40`
- **媒体引擎**：`ffmpeg.exe`（发布包随附于 `tools/ffmpeg.exe`）

```powershell
# 1. 初始化 MSVC x64 环境后配置并编译
cmake -S src -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/msvc2022_64" `
  -DFBWX_WEBVIEW2_DIR="C:/path/to/webview2-1.0.2903.40"

cmake --build build --target FBWDirector
```

完整构建步骤见 [docs/BUILDING.md](docs/BUILDING.md)。

### v0.25.0 实测回归结果

每次核心演进均通过本地隔离沙箱与零外网审计运行全量自动化回归：

- **原生功能与引擎自测（`--self-test`）**：**660 / 660 通过（0 失败）**
  - 覆盖三模算力路由与熔断、波次多线程并发 DAG、SHA-256 草稿/终稿双档缓存、预算红线强制降级、像素级黑帧 QC、FFmpeg 粗剪与时间码反查单点重渲、Text-to-DAG 编译、偏好自进化记忆、真实本地 Python MCP Server（stdio）交互以及 Loopback UDP `:18901` 零配置发现。
- **原生 QWidget UI 渲染与多分辨率烟雾验收（`--smoke-test`）**：**121 / 121 通过（0 失败）**
  - 在 `1024×700`、`1440×940`、`1920×1080` 三档窗口尺寸下自动验证无水平溢出、无边框顶栏与窗口按钮零遮挡、AI 一句话编排与 2D DAG 画布渲染、费用统计与预算红线面板及全阶段交互。
- **离线外网隔离审计**：自测期间 `external_factory_starts = 0`、`blocked_external_attempts = 0`。

---

## 安全、数据主权与旧版通道

- **严格本地优先**：项目库（SQLite WAL）、资产、媒体文件、审片证据链与风格 DNA 全部存于本机。
- **凭据安全**：所有 API Key 与私有节点 Token 使用 **Windows DPAPI** 加密存储，绝不写入日志、绝不进入工程导出包或 `.fbwx-team.json` 团队包。
- **直连无中转**：所有模型推理与媒体生成请求直连用户自配线路（在线 API / 本机引擎 / 局域网 Worker），默认无遥测。
- **旧登录版独立保留**：0.12.x 登录版服务端、License 与签名更新通道继续独立冻结运行，与新版静态通道互不覆盖，详见 [docs/LEGACY-CHANNEL.md](docs/LEGACY-CHANNEL.md)。

---

## 开源协议与参与贡献

- **开源协议**：[AGPL-3.0](LICENSE)（网络分发修改版时请遵循 AGPL-3.0 提供对应源码）。
- **变更记录**：[CHANGELOG.md](CHANGELOG.md)
- **贡献指南**：[CONTRIBUTING.md](CONTRIBUTING.md)
- **安全策略**：[SECURITY.md](SECURITY.md)
- **发布下载**：[GitHub Releases](https://github.com/inkcool1017-lab/fbw-x-director/releases)
