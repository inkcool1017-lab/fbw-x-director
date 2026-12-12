# FBW-X

[中文](README.md) | [English](README.en.md)

**本地优先的全能 Agent 操作系统 · Local-first General Agent OS**

<p align="center">
  <img src="docs/assets/cover.svg" alt="FBW-X" width="820" />
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3da639" alt="AGPL-3.0" /></a>
  <img src="https://img.shields.io/badge/Agent-OS-7c5cff" alt="Agent OS" />
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6-41CD52" alt="Qt 6" />
  <img src="https://img.shields.io/badge/Windows-10%2F11-0078D6" alt="Windows" />
  <img src="https://img.shields.io/badge/model-BYOK-ff6b9d" alt="BYOK" />
  <img src="https://img.shields.io/badge/cloud-zero-444" alt="Zero cloud" />
</p>

FBW-X 不是聊天机器人，也不是一个只服务影视的垂直工具。

它是一套**本地优先、模型无关、可审计、可扩展**的 Agent 底座。同一个 Agent Core，通过不同行业 Pack，服务影视、设计、工业、金融、办公、研究等专业场景。

**Director 导演台是第一个跑通全链路的旗舰垂直，不是产品边界。**

---

## 一个底座，多个专业工作台

```
FBW-X Agent Core
├─ 模型路由      API / 本地 LLM / 私有模型 / 多模型回退
├─ 工具运行时    文件 / 终端 / 浏览器 / MCP / 行业连接器
├─ 工作区        项目 / 资产 / 任务 / 版本 / 审批 / 审计
├─ 技能与流程    skill / SOP / 模板 / 工作流包
├─ 记忆与恢复    会话 / 回执 / 断点 / 失败重试
├─ 权限与沙箱    只读 / 写入 / 外部请求 / 设备控制
└─ 多 Agent      规划 / 分工 / 验收 / 回滚

Vertical Packs
├─ Director 影视      ✅ 旗舰，已发布 0.14.0
├─ Design 设计        🚧
├─ Industrial 工业    📋
├─ Finance 金融       📋
├─ Office 办公        📋
└─ Research 研究      📋

Distribution
├─ 本地安装 / 私有化
├─ BYOK / 本地模型
├─ Pack 市场
└─ 企业版
```

---

## 为什么现在需要它

模型每个月都在换。今天最强的模型，三个月后可能被替代。

但专业工作真正依赖的不是“某个模型”，而是：

- 项目上下文
- 资产与版本
- 工具链
- 权限与审批
- 失败恢复
- 证据链
- 数据主权

FBW-X 把模型放在可替换的一层，把专业工作留在可积累的一层。

---

## Director 旗舰垂直

0.14.0 已发布，是第一个完整跑通“项目 → 资产 → 分镜 → 镜头 → 图片/视频 → 媒体库”的行业 Pack。

- 无登录启动
- 本地项目、资产、分镜、镜头、任务、媒体库
- H3 图片直连
- ComfyUI 工作流
- Ollama / LM Studio 本地 LLM
- Wan3 / Seedance / json-media 视频 BYOK
- 视频提交、轮询、下载、任务恢复
- 项目删除清理
- 零云端更新：GitHub + jsDelivr

视频、音频、剪辑、成片导出的完整闭环仍在推进；0.14.0 的重点是把 BYOK 视频任务链接入正式版本。

---

## 为什么不是又一个 AI 工具

| 常见方案 | 问题 | FBW-X 的做法 |
|---|---|---|
| 云端通用 Agent | 数据在云、按量计费、无行业深度、不能私有化 | 本地优先、BYOK、可离线、行业 Pack |
| AI 视频工具 | 只会生成，没有项目、资产、分镜、审片体系 | 影视实体建模 + 模型无关生成 |
| ComfyUI 裸工作流 | 灵活但门槛高，没有导演层和项目管理 | 保留自由度，增加工作区、任务恢复、行业模板 |
| Agent 框架 | 面向开发者，没有成品 UI 和交付闭环 | Core + Workbench + Pack，直接可用 |
| 本地 AI 客户端 | 偏聊天，缺专业工具、审计、流程 | 专业工作区 + 工具链 + 证据链 |
| 企业 Agent 平台 | 云锁定、价格高、创意/媒体弱 | 轻部署、模型自由、媒体与专业工具并重 |

---

## 核心差异

### 1. 本地优先，数据主权

- 启动不登录
- 项目、资产、媒体、任务、历史在本机
- API key 使用 Windows DPAPI 加密
- 生成请求直连用户线路，不经过 FBW-X 网关
- 无遥测

这是金融、工业、政企、医疗场景的准入条件，不只是“隐私功能”。

### 2. 模型无关，不绑定供应商

同一个项目可以切换：

- 云端 API：H3、OpenAI 兼容、Anthropic
- 本地工作流：ComfyUI
- 本地 LLM：Ollama、LM Studio、本地 OpenAI 兼容
- 视频：Wan3、Seedance、json-media

换模型不重建项目、不丢资产、不丢分镜。

### 3. 行业 Pack，不是单点工具

竞品做一个垂直就要重写一个产品。FBW-X 用一套 Agent Core + 多个 Pack：

- Director：影视
- Design：设计
- Industrial：工业
- Finance：金融
- Office：办公

Pack 只写行业工具、流程、模板、评估集，不重写模型层、工作区、权限、审计、恢复。

### 4. 证据链与可恢复性

每个任务保留：

- 发起人
- 模型与线路
- 工具调用
- 输入输出哈希
- 审批记录
- 失败与回滚
- 原任务编号

通用 Agent 大多只有聊天记录；FBW-X 有可审计的生产记录。

### 5. 媒体与专业工具深度

- ComfyUI workflow
- 镜头/资产/分镜实体
- 图片与视频 BYOK
- 本地媒体库
- 任务回执与断点恢复

通用 Agent 不做这些；单点视频工具没有工作区、审计和行业扩展。

### 6. 开源 + 零云端

- 客户端开源，AGPL-3.0
- 更新走 GitHub + jsDelivr
- 不卖模型额度
- 不靠云端账号
- 旧登录版独立冻结保留

---

## 能力矩阵

| 能力 | 状态 | 说明 |
|---|---|---|
| 无登录本地启动 | ✅ | 本地身份，直接进入工作台 |
| 项目管理 | ✅ | 新建、切换、删除；媒体/任务/历史清理 |
| 本地模型线路 | ✅ | Provider Registry、DPAPI、默认线路 |
| H3 图片直连 | ✅ | `/v8/images/generations` |
| ComfyUI | ✅ | workflow、提交、轮询、下载、系统状态 |
| 本地 LLM | ✅ | Ollama / LM Studio / OpenAI 兼容 |
| 导演运行时 | ✅ | 用户 LLM profile 注入本地 harness |
| 资产 / 分镜 / 镜头 | ✅ | 结构化实体与项目内引用 |
| 制作队列 / 媒体库 | ✅ | 任务回执、媒体落库、预览 |
| 视频 BYOK | ✅ | Wan3 / Seedance / json-media，提交/轮询/下载/恢复 |
| 项目删除 | ✅ | 数据库与媒体文件同步清理 |
| 静态更新 | ✅ | GitHub + jsDelivr，分块 SHA-256 |
| 旧登录版兼容 | ✅ | 0.12.x 独立服务与签名通道 |
| 通用 Agent Core 抽取 | 📋 | 0.15 主线 |
| 音频 / 剪辑 / 成片导出 | 🚧 | 0.14.x 推进 |
| Design / Industrial / Finance Pack | 📋 | 行业 SDK 之后 |
| 多 Agent / 自动化 | 📋 | 1.0 方向 |

> 这张表按真实实现维护。未完成能力不写成“已支持”。

---

## 服务哪些行业

| 行业 | 核心工作 | 需要的底座能力 | 状态 |
|---|---|---|---|
| 影视 | 剧本、资产、分镜、镜头、视频、审片 | GPU 工作流、任务恢复、媒体库 | ✅ Director |
| 设计 | 素材、风格、参考图、版本、批量出图 | 视觉一致性、设计软件连接 | 🚧 Pack |
| 工业 | 图纸、BOM、设备数据、质检 | 只读沙箱、OT 隔离、审批 | 📋 Pack |
| 金融 | 报表、研究、风控、合规 | 权限分级、审计、人工复核、数据不出域 | 📋 Pack |
| 办公 | 文档、表格、邮件、会议 | Office 连接器、模板、权限 | 📋 Pack |
| 研究 | 文献、数据、实验、报告 | 引用溯源、长上下文、可复现 | 📋 Pack |

---

## 架构

<p align="center">
  <img src="docs/assets/architecture.svg" alt="Architecture" width="860" />
</p>

```
Qt 6 / C++20 Desktop
├─ 项目 / 资产 / 分镜 / 镜头 / 队列 / 媒体库
├─ 本地导演 harness（用户 LLM profile）
├─ Provider Adapters
│  ├─ H3 JSON media
│  ├─ ComfyUI
│  ├─ OpenAI 兼容图片
│  ├─ Wan3 / Seedance 视频
│  ├─ Ollama / LM Studio
│  └─ 自定义线路
├─ 本地存储
│  ├─ SQLite：项目/历史/媒体/任务/画布/设置
│  ├─ 媒体文件 / 导出
│  └─ Windows DPAPI 凭据
└─ 静态分发
   ├─ 完整安装包 / 精简更新包
   └─ GitHub + jsDelivr + 分块 SHA-256
```

更多：

- [架构设计](docs/ARCHITECTURE.md)
- [BYOK 配置](docs/BYOK.md)
- [构建指南](docs/BUILDING.md)
- [路线图](docs/ROADMAP.md)

---

## 适合谁

- 独立导演 / 编剧 / 分镜师：把 AI 纳入工作流，不把项目交给 SaaS
- 小型工作室：共用资产与分镜规范，模型可随时换
- ComfyUI 用户：想要工作流之上的导演层与任务管理
- 本地模型玩家：Ollama / LM Studio / 本地视频模型优先
- 设计与工业团队：需要本地、可审计、可接私有工具
- 金融/政企：数据不出域、审批留痕、模型自由
- 开源贡献者：扩展 Provider、工作流、技能和行业 Pack

---

## 快速开始

从 [Releases](https://github.com/inkcool1017-lab/fbw-x-director/releases) 下载：

| 包 | 大小 | 用途 |
|---|---|---|
| `FBW-X-Director-0.14.0-Setup.exe` | 约 257 MB | 完整安装 |
| `FBW-X-Director-0.14.0-Online-Update.exe` | 约 31 MB | 已有 0.13.x/0.14.x 更新 |

当前版本：**0.14.0**。

### 配置 H3

1. 打开导演台 → 档案页或工作区顶栏 **模型线路**
2. 新增线路，协议 `json-media`
3. 填写自己的 ZZDH 地址与 API key，模型 `minimax-h3-image`
4. 保存后在媒体目录选择 `local:<线路ID>`

### 配置 ComfyUI

1. 启动本机 ComfyUI（默认 `http://127.0.0.1:8188`）
2. 模型线路 → 新增 → 协议 `comfyui`
3. 粘贴 workflow JSON，填写字段绑定：

```json
{
  "prompt": "6.inputs.text",
  "width": "5.inputs.width",
  "height": "5.inputs.height",
  "seed": "3.inputs.seed"
}
```

4. 点击 **测试连接**
5. 保存并生成

### 配置本地 LLM

- Ollama：`ollama serve`，协议 `ollama`，地址 `http://127.0.0.1:11434`
- LM Studio：协议 `lmstudio`，地址通常是 `http://127.0.0.1:1234`
- 不需要 API key；本地 harness 优先使用该线路
- 点击 **测试连接** 读取模型列表

### 配置视频 BYOK

1. 模型线路 → 新增
2. 输出选 `video`
3. 协议选：
   - `wan3`
   - `seedance`
   - `json-media`
4. 填写自己的 base URL、模型、API key
5. 保存后在镜头任务里选择该视频线路

---

## 源码构建

依赖：

- Windows 10 / 11 x64
- Visual Studio 2022（MSVC C++20）
- Qt 6.8（Core / Gui / Widgets / Network / OpenGL / Sql / Multimedia）
- CMake 3.21+、Ninja
- ffmpeg / ffprobe（发布包内自带）

```powershell
cmake -S src -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.0/msvc2022_64"

cmake --build build --config Release
```

完整步骤见 [docs/BUILDING.md](docs/BUILDING.md)。

---

## 质量与验证

当前 0.14.0：

- 原生自测：**635 项通过，0 失败**
- updater 测试：**55 项通过，0 失败**
- BYOK 视频 mock：提交、轮询、下载、失败、恢复
- 完整安装包与在线更新包已发布
- 旧登录版签名通道仍正常
- 干净安装、卸载、离线启动验收通过

---

## 项目状态

- 版本：**0.14.0**
- 主线：本地优先全能 Agent + Director 旗舰垂直
- 旧登录版：0.12.x，继续独立服务
- 下一阶段：0.15 通用 Agent Core、音频/剪辑闭环、行业 Pack

详细计划：[docs/ROADMAP.md](docs/ROADMAP.md)

---

## 旧登录版

0.12.x 需要登录，仍在服务：

- 安装包、在线包、服务端、License、云函数、签名私钥全部保留
- 旧客户端继续走 `/api/desktop/updates/windows-x64` 签名通道
- 新版走 jsDelivr 静态通道
- 两条通道独立，互不覆盖

详见 [docs/LEGACY-CHANNEL.md](docs/LEGACY-CHANNEL.md)。

---

## 安全与隐私

- API key 只存本地，Windows DPAPI 加密
- 不写日志，不进项目包，不进导出包
- 默认无遥测
- 生成请求直连用户线路，不经过 FBW-X 网关
- 更新使用 HTTPS + SHA-256
- 提交 Issue 不要粘贴 key、token、私有端点

安全策略：[SECURITY.md](SECURITY.md)

---

## License

[AGPL-3.0](LICENSE)。

网络分发修改版时，需要按 AGPL-3.0 提供对应源码。

---

## 参与

- 贡献指南：[CONTRIBUTING.md](CONTRIBUTING.md)
- 变更记录：[CHANGELOG.md](CHANGELOG.md)
- 安全策略：[SECURITY.md](SECURITY.md)
- 文档索引：[docs/](docs/)
- 发布页：https://github.com/inkcool1017-lab/fbw-x-director/releases
