# FBW-X Director

[中文](README.md) | [English](README.en.md)

**Local-first AI film director workbench for Windows.**

<p align="center">
  <img src="docs/assets/cover.svg" alt="FBW-X Director" width="760" />
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3da639" alt="AGPL-3.0" /></a>
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6-41CD52" alt="Qt 6" />
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011-0078D6" alt="Windows" />
  <img src="https://img.shields.io/badge/model-BYOK-7c5cff" alt="BYOK" />
  <img src="https://img.shields.io/badge/cloud-not%20required-444" alt="No cloud required" />
</p>

FBW-X Director 是一个本地优先的 AI 影视导演工作台。它把项目、资产、分镜、制作队列和媒体库放在同一张桌面上，模型线路由用户自己提供：本地 ComfyUI、Ollama、LM Studio，或任意 OpenAI 兼容 API。

没有账号，没有云端额度，没有中间密钥池。安装完成后直接进入工作台。

---

## 为什么是它

大多数 AI 视频工具在两端摇摆：云端 SaaS 把数据和账单都放在别人服务器上；通用聊天界面缺少影视制作需要的实体结构。FBW-X Director 选择第三条路：

- **本地优先**：启动不登录，项目、资产、分镜和媒体留在本机。
- **BYOK**：模型线路自己配，密钥自己保管，软件不代理请求。
- **制作结构化**：项目 → 资产 → 分镜 → 制作队列 → 媒体库，不是聊天记录。
- **本地工作流优先**：ComfyUI、Ollama、LM Studio 是一等公民，API 只是可选备份。
- **旧版隔离**：需要登录的 0.12.x 版本继续独立运行，服务端与签名通道不受影响。

---

## 功能

| 模块 | 当前能力 |
|---|---|
| 启动 | 无登录、无注册，直接进入导演台 |
| 模型线路 | 本地 Provider Registry，增删改线路，按输出类型分类 |
| 密钥 | Windows DPAPI 加密，仅当前 Windows 用户可解密 |
| H3 图片 | ZZDH `/v8/images/generations` 直连，提交、下载、落库 |
| ComfyUI | workflow 字段绑定、`/prompt`、`/history`、`/view`、`/system_stats` |
| 本地 LLM | Ollama、LM Studio、OpenAI 兼容端点，模型列表发现 |
| 导演运行时 | 用户 LLM profile 注入本地 harness |
| 项目 | 新建、切换、删除；项目级资产、任务、历史与画布 |
| 资产 | 图片、视频、文档本地管理与引用 |
| 分镜 / 镜头 | 结构化镜表、画布、镜头画面 |
| 制作队列 | 排队、执行、任务回执、失败恢复 |
| 媒体库 | 生成结果统一浏览、预览、采用 |
| 更新 | `fbwx-update/2` 无签名静态清单；旧登录版独立签名通道 |
| 扩展 | 系统层执行 skill；不修改用户原始描述 |

---

## 架构

<p align="center">
  <img src="docs/assets/architecture.svg" alt="Architecture" width="820" />
</p>

```
┌──────────────────────────────────────────────────────────────┐
│ Qt 6 / C++20 桌面应用                                        │
│  项目 · 资产 · 分镜 · 制作队列 · 媒体库 · 模型线路设置       │
├──────────────────────────────────────────────────────────────┤
│ 本地导演运行时（harness）                                    │
│  用户 LLM profile · 工具调用 · 任务恢复                      │
├───────────────────┬───────────────────┬──────────────────────┤
│ H3 / JSON media   │ ComfyUI adapter   │ OpenAI 兼容图像      │
│ 直连 API          │ workflow + 轮询    │ 直连 API             │
├───────────────────┴───────────────────┴──────────────────────┤
│ 本地存储                                                     │
│  SQLite（项目/任务/媒体/设置） · 媒体文件 · DPAPI 凭据       │
├──────────────────────────────────────────────────────────────┤
│ 静态分发                                                     │
│  安装包 · fbwx-update/2 清单 · 分块 SHA-256                  │
└──────────────────────────────────────────────────────────────┘
```

更完整的设计说明见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) 与 [docs/BYOK.md](docs/BYOK.md)。

---

## 快速开始

### 安装

从 [Releases](https://github.com/inkcool1017-lab/fbw-x-director/releases) 下载：

| 包 | 大小 | 用途 |
|---|---|---|
| `FBW-X-Director-0.13.x-Setup.exe` | 约 257 MB | 完整安装，包含运行库与运行时 |
| `FBW-X-Director-0.13.x-在线更新包.exe` | 约 31 MB | 已有 0.13.x 用户增量更新 |

当前源码版本：**0.13.2**。安装路径默认在 `%LOCALAPPDATA%\Programs\FBW-X Director`。

### 配置 H3 图片

1. 打开导演台，在**档案 / 作品库**页右侧工具栏点击 **模型线路**（与"检查更新""问题报告"同排）。
2. 新增线路，协议选 `json-media`。
3. 填写自己的 ZZDH 地址与 API key，模型填 `minimax-h3-image`。
4. 保存后，媒体目录会出现 `local:<线路ID>`，生成任务会直接走本地直连。

### 配置 ComfyUI

1. 启动本机 ComfyUI（默认 `http://127.0.0.1:8188`）。
2. 模型线路 → 新增 → 协议 `comfyui`，填写地址。
3. 粘贴 workflow JSON，点 **自动绑定字段** 生成 prompt / 尺寸 / seed 绑定（识别 CLIPTextEncode、EmptyLatentImage、KSampler 节点），也可手工微调。
4. 点 **读取模型列表** 从 `/object_info` 拉取 checkpoint / LoRA 名称填入模型下拉。
5. 点击 **测试连接**，看到 GPU 设备即连接成功；保存后在媒体目录选择对应 `local:` 线路生成。

### 配置本地 LLM

1. Ollama：`ollama serve`，模型线路协议选 `ollama`，地址 `http://127.0.0.1:11434`。
2. LM Studio：启动本地服务，协议选 `lmstudio`，地址通常是 `http://127.0.0.1:1234`。
3. 不需要 API key；点 **读取模型列表** 拉取本地模型并填入模型下拉。
4. 点 **设为默认导演** 把这条线路设为导演默认选路；未设默认时取第一条可用线路。
5. 不支持工具调用的线路自动降级为纯文本导演回合。

### 配置视频线路

1. 协议选 `wan3` 或 `seedance`（或 `json-media` 视频），输出选 `video`。
2. 填地址与 API key；提交 → 轮询 → 下载 → 落媒体库全在本机完成。
3. 任务中断后重跑会沿原任务编号续查，不重复扣费；失败回执带供应商消息。

---

## 从源码构建

### 依赖

- Windows 10 / 11 x64
- Visual Studio 2022（MSVC C++20）
- Qt 6.8（Core / Gui / Widgets / Network / OpenGL / Sql / Multimedia）
- CMake 3.21+、Ninja
- ffmpeg / ffprobe（运行媒体处理与导出时使用，发布包内自带）

### 构建

```powershell
cmake -S src -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.0/msvc2022_64"

cmake --build build --config Release
```

产物：

- `build/FBW-X Director.exe`
- `build/bin/tools/FBX-Updater.exe`

运行时依赖、`ffmpeg.exe` 与 harness pack 由发布包提供；源码构建需要自备 Qt 与 ffmpeg。完整步骤见 [docs/BUILDING.md](docs/BUILDING.md)。

---

## 目录

```
fbw-x-director/
├── src/                      Qt/C++ 源码
│   ├── agent-ui/             本地技能与工作台 UI 资源
│   ├── branding/             图标与品牌资源
│   ├── canvas-core/          画布核心
│   ├── director-runtime/     本地导演运行时资源
│   └── *.cpp / *.h           应用、存储、媒体、更新、测试
├── docs/                     架构、BYOK、构建、路线图
│   └── assets/               cover.svg、architecture.svg
├── CMakeLists.txt            → src/CMakeLists.txt
├── LICENSE                   AGPL-3.0
└── README.md
```

---

## 项目状态

- 版本：**0.13.2**（开发线）
- 原生自测：**635 项通过，0 失败**
- 更新器测试：**55 项通过，0 失败**
- 0.13.2 完整安装包（257,619,636 字节）与在线更新包（31,021,922 字节）已发布到 [GitHub Release v0.13.2](https://github.com/inkcool1017-lab/fbw-x-director/releases/tag/v0.13.2)，SHA-256 见 Release 页面与 `docs/`
- 本机验证：无登录启动、默认线路落库、项目删除

尚未完成的部分写在 [docs/ROADMAP.md](docs/ROADMAP.md)：云端依赖代码的最终清除、干净 Windows 全新安装验收、仓库拆分与发布流程固化。

---

## 旧登录版

0.12.x 是需要登录的旧版本，仍在服务：

- 安装包、在线更新包、服务端、License、云函数与签名私钥全部保留；
- 旧客户端继续走 `/api/desktop/updates/windows-x64` 签名通道；
- 新版走 `/updates/v2/windows-x64.json` 无签名静态通道；
- 两套通道互不覆盖，详见 [docs/LEGACY-CHANNEL.md](docs/LEGACY-CHANNEL.md)。

---

## 密钥与隐私

- API key 只存本地，Windows DPAPI 加密；
- 不写日志，不进项目包，不进导出包；
- 默认无遥测；
- 软件不代理供应商请求，用户线路直连；
- 提交 Issue 时不要粘贴任何 API key、token 或私有端点。

安全策略见 [SECURITY.md](SECURITY.md)。

---

## License

[AGPL-3.0](LICENSE)。

网络分发修改版时，需要按 AGPL-3.0 提供对应源码。

---

## 参与

- 贡献指南：[CONTRIBUTING.md](CONTRIBUTING.md)
- 变更记录：[CHANGELOG.md](CHANGELOG.md)
- 安全问题：[SECURITY.md](SECURITY.md)
- 文档索引：[docs/](docs/)


