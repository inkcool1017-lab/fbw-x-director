# 路线图

## 已完成（v0.13 – v0.15 开发主线）

- **本地优先底座**：无登录启动、DPAPI 密钥密封、SQLite WAL 工程库、项目清理、`fbwx-update/2` 静态更新、旧登录版独立兼容
- **三模混合算力底座 (`Compute Fabric`)**：
  - 统一支持 **在线模型 API (`online`) + 本机免费引擎 (`local`) + 云端/内网私有服务器 (`remote_server`)**
  - 自适应 EWMA 延迟遥测、连续失败熔断器、循环安全主备回退链 (`routeChain`)
  - 一键本机/远程引擎自动发现（Ollama / LM Studio / Strata / ComfyUI / Tela H3 / GPU / FFmpeg）
  - 60 秒首次上手向导、15 套开箱预设、基础/专家双模式线路配置、3 套开箱行业示例工程
- **声明式工作流与质检自愈引擎 (`fbwx-workflow/1`)**：
  - DAG 拓扑调度、内容寻址增量缓存（0ms 命中与局部单点重跑）
  - 质量门禁自动打分、批评反馈注入与算力自动升级自愈
  - 人工审批门禁 (`human_gate`)、独立分支故障隔离、可视化 `WorkflowStudio` 编排台与 4 套内置 SOP 模板
- **FBW-X OS 行业 Pack 体系 (`fbwx-pack/1`)**：
  - 能力白名单沙箱、官方 `director` / `design` / `research-office` 三大 Pack、目录安装与启停隔离
  - 原生 **Tela H3** 本地/远程视频适配器与 `H3Workbench` 本机/服务器双模接入
- **影视全链路提质**：
  - 音频 BYOK（`openai-tts` / `json-audio` / `ace-music`）接入与自动落库
  - 跨镜资产一致性锚点自动解析（参考图 + Seed 锁定 + StyleDNA 指纹）
  - 规范 SRT 字幕生成与对白优先 BGM 闪避 (`sidechaincompress`) + `-14 LUFS` 混音滤镜
- **工作室与公司团队套件**：
  - 零私钥强制脱敏 `.fbwx-team.json` 团队配置包一键导出/导入
  - 审片状态机（`draft` → `in_review` → `changes_requested` → `approved`）与效能质量看板
  - `deploy/` 云端 GPU Docker Compose 与 Windows 工作室局域网算力共享部署脚本

## 下一阶段（v0.16 – v1.0）

- 可视化节点拖拽编辑器与实时工作流并发进度条动画
- 跨机分布式任务队列与多 GPU 节点负载均衡调度器
- 团队端到端加密云同步（可选私有对象存储 S3/MinIO）
- 多语言界面与完整发布流水线（可复现构建、SHA-256、Release 自动化）

## 非目标

- 不重新引入中心 API key 池
- 不把生成请求代理到 FBW-X 官方服务器
- 不删除或停用旧登录版及其独立更新通道
