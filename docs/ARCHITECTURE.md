# FBW-X OS Architecture (v0.20.0)

FBW-X OS 是一个本地优先（Local-First）、原生 C++20 / Qt 6.8 构建的通用多模态 Agent 操作系统，其中 **Director（影视导演工作台）** 为旗舰垂直行业套件，同时通过插件化 Pack 与原生 MCP 总线面向商业视觉设计、内容研发与企业办公团队开放。

## 核心五层架构

1. **三模混合算力底座（Hybrid Compute Fabric）** — `src/local-provider.*`, `src/engine-discovery.*`, `src/local-media-adapter.*`, `deploy/fbwx-worker/`
   - 统一纳管 **在线 API（online）**、**本机免费引擎（local：Ollama / LM Studio / Strata / ComfyUI / Tela H3）** 与 **工作室私有 GPU 集群节点（remote_server：FBW-X Worker Agent）**。
   - 内置 EWMA 延迟遥测、3 次失败自动熔断、防环主备回退链，以及 Windows DPAPI 本地凭据加密与零私钥脱敏模板同步。

2. **波次并发 DAG 工作流与双层质检自愈引擎** — `src/workflow-engine.*`, `src/production-quality.*`, `src/workflow-studio.*`
   - 声明式 `fbwx-workflow/1` DAG 规范，Kahn 拓扑合法性校验 + 独立分支多线程波次真并发调度 + 协作式取消/断点续跑。
   - SHA-256 内容寻址增量缓存（支持 **草稿档 / 终稿档** 双档位独立缓存）。
   - **双层自动质检（Hard Technical QC + Semantic/VLM Consistency QC）**：不达标时自动生成可执行 `repair_prompt_hint` 并沿回退链升级算力。
   - 内置 **2D 可视化 DAG 节点连线画布 + 可视化节点参数编辑器**（支持拖拽缩放、长链路双排折返布局、直接增删改节点并另存为团队 SOP 模板）。

3. **预算治理与用量统计中心** — `src/usage-analytics.*`, `src/billing.*`
   - 实时聚合在线账单微元回执、本地/私有算力调用与缓存节省估算，支持一键导出 UTF-8 BOM CSV。
   - 支持 **单项目 / 单日预算红线熔断（Budget Guardrail）**：超限时自动降级本机/私有免费算力或触发人工审批门禁。

4. **跨项目风格 DNA 记忆库与原生 MCP 工具总线** — `src/memory-bank.*`, `src/mcp-bridge.*`, `src/pack-registry.*`, `src/team-bundle.*`, `src/team-center-dialog.*`
   - 工作流高分节点（QC ≥ 0.85）自动去重沉淀至工作室 **风格 DNA 记忆库（`fbwx-memory/1`）**，支持语义标签检索与一键插入工作流简报。
   - 原生 JSON-RPC 2.0 **MCP Client**（支持本地 `stdio` 进程与远程 `http` 节点），受行业 Pack 能力沙箱严格管控，并可作为 `mcp_tool` 节点直接编排入 DAG 流水线。
   - 零私钥 `.fbwx-team.json` 团队配置包，3 分钟对齐工作室全员算力拓扑、行业 Pack 与 SOP 标准。

5. **Obsidian Studio 原生交互层** — `src/theme.*`, `src/frame.*`, `src/dialog-frame.*`, `src/archive.*`, `src/window.*`
   - 保留标志性 3D 紫色柱阵首页与高可读性深色 Studio 视觉体系，全站统一 56px 无边框顶栏与 `WM_NCHITTEST` 交互防吞点击机制，并通过 650+ 项原生自动化回归测试守护质量。
