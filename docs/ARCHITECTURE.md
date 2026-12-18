# 架构

[中文](ARCHITECTURE.md) | [English](ARCHITECTURE.en.md)

FBW-X OS 采用**本地优先、三模混合算力融合、声明式工作流驱动**的通用 Agent 操作系统架构，由六个边界清晰的核心层次组成：

## 1. Desktop & Studio Workbench（Qt 6 / C++20）

- **项目档案与导演台**：`src/window.cpp`、`src/archive.cpp`、`src/stages.cpp`、`src/canvas.cpp`
- **60 秒快速上手向导**：`src/onboarding-wizard.cpp`（硬件体检 → 自动发现本机/远程引擎 → 预设一键接入 → 行业开箱示例工程）
- **可视化工作流编排台**：`src/workflow-studio.cpp`（SOP 模板库、拓扑选择、增量缓存状态、质检评分与单点重跑）
- **H3 / Tela 创作工作台**：`src/h3-workbench.cpp`（支持本机自动拉起与远程/云端 Tela 服务器接入）
- **行业 Pack 与工作室团队中心**：`src/team-center-dialog.cpp`（Pack 启停/安装、零私钥 `.fbwx-team` 同步、效能质量看板）

## 2. Hybrid Compute Fabric & Adaptive Router（三模混合算力底座）

统一管理 **在线模型 API (`online`) / 本机免费引擎 (`local`) / 云端与内网私有服务器 (`remote_server`)**：

- `src/local-provider.cpp`：线路注册、DPAPI 本地密钥密封、15 套开箱预设、**EWMA 延迟遥测 + 连续失败熔断器 + 循环保护主备回退链 (`routeChain`)**、零私钥模板导入导出
- `src/engine-discovery.cpp`：并行自动探测本机 GPU/FFmpeg/Tela CLI 以及 Ollama (`:11434`)、LM Studio (`:1234`)、Strata (`:8080`)、ComfyUI (`:8188`)、Tela Studio (`:17860`) 与远程服务器节点，给出智能拓扑建议并一键纳管
- `src/local-media-adapter.cpp`：支持图片（`json-media` / `comfyui` / `openai-images`）、视频（`wan3` / `seedance` / `tela` 本地与远程）、音频 BYOK（`openai-tts` / `json-audio` / `ace-music`）与本地 LLM

## 3. Declarative Workflow & Self-Healing QC Engine（工作流与质检自愈引擎）

- `src/workflow-engine.cpp`（`fbwx-workflow/1`）：
  - **DAG 拓扑调度与环路拦截**（Kahn 算法校验）
  - **内容寻址增量缓存**：按节点输入、模型指纹与上游摘要计算 SHA-256，未改动子图 0ms 复用，单点修改只重算受影响下游
  - **质量门禁驱动闭环自愈**：节点产出不满足分辨率/时长/结构/分数阈值时，自动记录降级遥测、注入结构化批评反馈并沿 `routeChain` 升级至高阶线路重试
  - **人工审批门禁 (`human_gate`) 与独立分支故障隔离**

## 4. Industry Pack OS Substrate（行业 Pack 与能力沙箱）

- `src/pack-registry.cpp`（`fbwx-pack/1`）+ `packs/`：
  - 内置官方三大 Pack：`director`（影视旗舰）、`design`（视觉设计批产）、`research-office`（通用研究与办公）
  - 支持声明式能力白名单沙箱校验、目录一键安装、启停隔离与跨 Pack 技能/工作流聚合

## 5. Production Quality & Team Governance（提质闭环与工作室协同）

- `src/production-quality.cpp`：跨镜资产一致性锚点自动解析（角色采用图 + 锁定 Seed + StyleDNA 指纹）、规范 SRT 字幕生成与重叠校验、多轨对白优先 BGM 自动闪避 (`sidechaincompress`) 与 `-14 LUFS` 响度混音滤镜图
- `src/edit-plan.cpp`：基于 `ffmpeg` 的严格音视频 SHA-256 核验与题卡渲染
- `src/team-bundle.cpp`：`.fbwx-team.json` 团队标准配置包（强制递归零私钥脱敏）、审片状态机（`draft` → `in_review` → `changes_requested` → `approved`）与效能质量看板

## 6. Storage & Server Deployment（本地工程库与私有集群部署）

- **本地工程库**：SQLite WAL (`production.sqlite3`) + `media/` + `exports/` + DPAPI 加密凭据
- **私有/云端部署套件**：`deploy/` 提供 Linux GPU Docker Compose 与 Windows 工作室显卡机一键局域网共享脚本
- **静态更新**：`fbwx-update/2` 无签名静态更新，严格保持旧登录版签名通道独立兼容
