# FBW-X OS Architecture (v0.25.0)

FBW-X OS 是一个本地优先（Local-First）、原生 C++20 / Qt 6.8 构建的前沿通用多模态 Agent 操作系统，其中 **Director（影视导演工作台）** 为旗舰垂直行业套件，同时通过插件化 Pack 与原生 MCP 总线面向商业视觉设计、内容研发与企业办公团队开放。

## 核心六层架构

1. **三模混合算力底座 + 局域网 GPU 集群零配置发现** — `src/local-provider.*`, `src/engine-discovery.*`, `src/local-media-adapter.*`, `deploy/fbwx-worker/`
   - 统一纳管 **在线 API（online）**、**本机免费引擎（local：Ollama / LM Studio / Strata / ComfyUI / Tela H3）** 与 **工作室私有 GPU 集群节点（remote_server：FBW-X Worker Agent）**。
   - **局域网 GPU 集群 UDP 自动发现（`:18901` Beacon）**：在同局域网算力机启动 `worker_server.py` 即可被客户端自动探测并回报实时 GPU 显存与任务队列深度。
   - 内置 EWMA 延迟遥测、3 次失败自动熔断、防环主备回退链，以及 Windows DPAPI 本地凭据加密与零私钥脱敏模板同步。

2. **AI 一句话编译 DAG + 波次真并发与时间码血缘引擎** — `src/workflow-engine.*`, `src/workflow-studio.*`
   - **Text-to-DAG 自然语言工作流编译器（`compileNaturalLanguageWorkflow`）**：支持在线导演 LLM 编排与 `<2ms` 极速语义规则引擎双模式，一句话自动生成含 A/B 并发分支、本机草稿降级、人工门禁、音画粗剪与 MCP 工具的完整可执行 DAG。
   - 声明式 `fbwx-workflow/1` DAG 规范，Kahn 拓扑校验 + 独立分支多线程波次真并发调度 + 协作式取消/断点续跑 + SHA-256 草稿/终稿双档增量缓存。
   - **时间码反查手术刀级重渲（`patchNodeByTimecode`）**：基于 `timeline_lineage` 时间轴血缘图谱，输入成片问题时间码（如 `00:02.0`）自动反查上游 DAG 节点并单点精修，其余上游缓存零重算。

3. **像素级硬质检 + 实时 VLM 视觉审片 + FFmpeg 真成片装配** — `src/production-quality.*`
   - **真实像素分析（`analyzeImagePixels`）**：自动检测纯黑帧、坏图、低对比度白噪退化。
   - **实时多模态 VLM 视觉审片（`invokeLiveVlmQc`）**：在线配置视觉模型时自动以 JPEG 图像审计光影、构图与主体一致性，并生成可执行 `repair_prompt_hint` 触发自愈升级。
   - **FFmpeg 可播放 MP4 粗剪装配（`assemblePlayableMp4`）**：直接调用随包 `ffmpeg.exe` 合成真实可播放 MP4 粗剪成片并写入 `timeline_lineage`。

4. **偏好自进化记忆闭环与原生 MCP 工具总线** — `src/memory-bank.*`, `src/mcp-bridge.*`, `src/pack-registry.*`, `src/team-bundle.*`, `src/team-center-dialog.*`
   - **Chosen / Rejected 偏好进化闭环**：工作台一键「👍 采纳沉淀 / 👎 标记避坑」，系统自动将正向视觉 DNA 与负向避坑规则编译注入后续任务简报（`compilePromptWithPreferences`）。
   - 原生 JSON-RPC 2.0 **MCP Client**（支持本地 `stdio` 进程与远程 `http` 节点），受行业 Pack 能力沙箱严格管控，并可作为 `mcp_tool` 节点编排入 DAG 流水线。
   - 零私钥 `.fbwx-team.json` 团队配置包，3 分钟对齐工作室全员算力拓扑、行业 Pack 与 SOP 标准。

5. **预算治理与用量统计中心** — `src/usage-analytics.*`, `src/billing.*`
   - 实时聚合在线账单微元回执、本地/私有算力调用与缓存节省估算，支持一键导出 UTF-8 BOM CSV。
   - **单项目 / 单日预算红线熔断（Budget Guardrail）**：超限时强制降级至非在线（本机/私有）算力或暂停人工审批。

6. **Obsidian Studio 原生交互层** — `src/theme.*`, `src/frame.*`, `src/dialog-frame.*`, `src/archive.*`, `src/window.*`
   - 保留标志性 3D 紫色柱阵首页与高可读性深色 Studio 视觉体系，全站统一 56px 无边框顶栏与 `WM_NCHITTEST` 交互防吞点击机制，并通过 660+ 项原生自动化回归测试守护质量。
