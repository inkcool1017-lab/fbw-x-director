# FBW-X Director

[中文](README.md) | [English](README.en.md)

**本地优先的 AI 影视制作操作系统 · Local-first AI film production OS**

<p align="center">
  <img src="docs/assets/cover.svg" alt="FBW-X Director" width="820" />
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3da639" alt="AGPL-3.0" /></a>
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6-41CD52" alt="Qt 6" />
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011-0078D6" alt="Windows" />
  <img src="https://img.shields.io/badge/model-BYOK-7c5cff" alt="BYOK" />
  <img src="https://img.shields.io/badge/cloud-not%20required-444" alt="No cloud required" />
</p>

FBW-X Director 不是“又一个 AI 视频生成器”。

它把影视制作拆成可管理的实体：项目、剧本、角色、场景、道具、分镜、镜头、任务、媒体、版本。模型只是其中一层，今天用 H3，明天换 ComfyUI，下周换本地 Wan，项目结构、资产身份和分镜关系都保留。

**一句话：把模型变成你的剧组，而不是把你的项目锁进某个模型。**

---

## 一页看懂

```
故事 / 剧本
   ↓
世界观 · 角色 · 场景 · 道具
   ↓
资产母板 · 参考图 · 风格锁定
   ↓
分镜 · 镜头表 · 画面设计
   ↓
图片 / 视频 / 配音 / 音效
   ↓
审片 · 剪辑 · 导出 · 交付
```

这些步骤过去散落在聊天窗口、ComfyUI、网盘、表格和剪辑软件里。FBW-X Director 把它们收进一个本地项目，模型线路由用户自己提供。

---

## 为什么不是又一个 AI 视频工具

| 常见方案 | 问题 | FBW-X Director 的做法 |
|---|---|---|
| 云端 SaaS 一体机 | 素材、项目、账单都在别人服务器；换模型等于换平台 | 项目在本地，模型线路自己配，换模型不搬项目 |
| 通用 AI 聊天 | 没有项目、资产、分镜、版本概念，上下文一长就散 | 影视实体建模，任务可恢复，版本可追溯 |
| 单点模型工具 | 只能做一张图或一段视频，前后环节断开 | 从剧本到资产、分镜、镜头、媒体、交付一条链路 |
| 直接写 ComfyUI workflow | 灵活但门槛高，没有导演层和项目管理 | 保留 ComfyUI 自由，同时提供导演、资产、队列、回退 |
| 模型厂商官方客户端 | 绑定单一模型，内容与密钥受平台控制 | BYOK + 本地优先，模型无关，密钥本地加密 |

---

## 核心差异

### 1. 模型无关，不是模型套壳

同一个项目可以切换：

- 云端 API：ZZDH H3、OpenAI 兼容图片、Anthropic / OpenAI 导演模型
- 本地工作流：ComfyUI
- 本地 LLM：Ollama、LM Studio、本地 OpenAI 兼容端点

切换模型不重建项目、不丢资产、不丢分镜。

### 2. 本地优先，不是“本地缓存 + 云端主库”

- 启动不登录
- 项目、资产、媒体、任务、历史都在本机 SQLite 与磁盘
- API key 使用 Windows DPAPI 加密
- 生成请求直连用户线路，不经过 FBW-X 网关
- 无遥测

### 3. 影视实体，不是聊天记录

| 实体 | 作用 |
|---|---|
| 项目 | 一部片子的完整上下文 |
| 剧本 / 原文 | 事实来源与创作依据 |
| 角色 / 场景 / 道具 | 身份、材质、空间、依赖关系 |
| 资产版本 | 角色母板、参考图、候选、采用 |
| 分镜 / 镜头 | 观看顺序、机位、动作、声音 |
| 制作任务 | 排队、执行、回执、失败恢复 |
| 媒体库 | 图片、视频、音频、文档与采用记录 |
| 版本历史 | 每次保存可回溯，误操作可恢复 |

### 4. 失败可恢复，不是“重新生成一次”

- 任务有稳定编号
- 提交 / 回执 / 下载分离
- 中断后可沿原任务恢复
- 已付费结果不重复提交
- 项目删除会清理项目、媒体、任务、画布、历史

### 5. 开源可扩展，不是封闭黑盒

- AGPL-3.0
- 模型线路是配置，不是硬编码
- 工作流、技能、提示词包可替换
- 服务端、计费、签名与私有密钥不进入客户端

---

## 能力矩阵

| 能力 | 状态 | 说明 |
|---|---|---|
| 无登录本地启动 | ✅ | 本地身份，直接进入工作台 |
| 项目管理 | ✅ | 新建、切换、删除；媒体/任务/历史清理 |
| 本地模型线路 | ✅ | Provider Registry、DPAPI 密钥、默认线路 |
| H3 图片直连 | ✅ | `/v8/images/generations`，URL/base64 结果 |
| ComfyUI | ✅ | workflow 绑定、提交、轮询、下载、系统状态 |
| 本地 LLM | ✅ | Ollama / LM Studio / OpenAI 兼容，模型发现 |
| 导演运行时 | ✅ | 用户 LLM profile 注入本地 harness |
| 资产 / 分镜 / 镜头 | ✅ | 结构化实体与项目内引用 |
| 制作队列 / 媒体库 | ✅ | 任务回执、媒体落库、预览 |
| 项目删除 | ✅ | 数据库与媒体文件同步清理 |
| 静态更新 | ✅ | `fbwx-update/2`，分块 SHA-256 |
| 旧登录版兼容 | ✅ | 0.12.x 独立服务与签名通道 |
| 视频 BYOK | ✅ | Wan3 / Seedance / json-media，提交/轮询/下载/任务恢复；真实 key 验证待做 |
| 音频 / 剪辑 / 成片导出 | 🚧 | 路线图中 |
| 资产一致性锁定 | 🚧 | 角色/场景母板、LoRA、seed |
| 批量自动化 | 📋 | 批量分镜、自动质检、队列恢复 |
| 插件 / 工作流市场 | 📋 | SDK 与包规范 |

> 这张表按真实实现维护。未完成能力不写成“已支持”。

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
│  ├─ Ollama / LM Studio
│  └─ 其他自定义线路
├─ 本地存储
│  ├─ SQLite：项目/历史/媒体/任务/画布/设置
│  ├─ 媒体文件 / 导出
│  └─ Windows DPAPI 凭据
└─ 静态分发
   ├─ 完整安装包 / 精简更新包
   └─ fbwx-update/2 + 分块 SHA-256
```

更多说明：

- [架构设计](docs/ARCHITECTURE.md)
- [BYOK 配置](docs/BYOK.md)
- [构建指南](docs/BUILDING.md)
- [路线图](docs/ROADMAP.md)

---

## 适合谁

- 独立导演 / 编剧 / 分镜师：想把 AI 纳入自己的工作流，但不想把项目交给 SaaS
- 小型工作室：需要多人共用一套资产与分镜规范，模型可以随时换
- ComfyUI 用户：想要工作流之上的导演层、项目管理、任务恢复
- 本地模型玩家：Ollama / LM Studio / 本地视频模型优先
- 开源贡献者：想扩展 Provider、工作流、技能和模板

---

## 快速开始

### 安装

从 [Releases](https://github.com/inkcool1017-lab/fbw-x-director/releases) 下载：

| 包 | 大小 | 用途 |
|---|---|---|
| `FBW-X-Director-0.13.x-Setup.exe` | 约 257 MB | 完整安装 |
| `FBW-X-Director-0.13.x-Online-Update.exe` | 约 31 MB | 已有 0.13.x 更新 |

当前版本：**0.14.0**。

### 配置 H3

1. 打开导演台 → 档案页顶栏 **模型线路**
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
- 不需要 API key；保存后本地 harness 优先使用该线路
- 点击 **测试连接** 读取模型列表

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
- 完整安装包与在线更新包已发布
- 旧登录版签名通道仍正常
- P1 干净安装验收通过：无登录、真实 H3 出图、项目删除清理、更新检查、卸载

验收报告：

- 安装验收结论已写入发布说明；详细日志保留在发布流程中

---

## 项目状态

- 版本：**0.14.0**
- 主线：本地优先 BYOK
- 旧登录版：0.12.x，继续独立服务
- 下一阶段：0.14.0 视频 BYOK、音频与剪辑闭环

详细计划：[docs/ROADMAP.md](docs/ROADMAP.md)

---

## 旧登录版

0.12.x 需要登录，仍在服务：

- 安装包、在线包、服务端、License、云函数、签名私钥全部保留
- 旧客户端继续走 `/api/desktop/updates/windows-x64` 签名通道
- 新版走 `/updates/v2/windows-x64.json` 无签名静态通道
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






