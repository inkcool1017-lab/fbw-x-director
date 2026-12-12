# 架构

[中文](ARCHITECTURE.md) | [English](ARCHITECTURE.en.md)

FBW-X Director 由五个边界清晰的部分组成：

## 1. Desktop

Qt 6 / C++20 应用，负责：

- 项目、资产、分镜、镜头画布、制作队列、媒体库
- 模型线路设置与凭据管理
- 本地导演对话与任务状态
- 静态更新检查与安装

关键源码：

- `src/window.cpp`、`src/window-startup.cpp`：主窗口、启动路径
- `src/store.cpp`：SQLite 项目、历史、媒体、任务、画布
- `src/native-protected-media.cpp`：媒体任务执行与线路分流
- `src/local-provider.cpp`：本地线路、DPAPI 密钥、模型目录
- `src/provider-settings-dialog.cpp`：模型线路 UI
- `src/local-media-adapter.cpp`：H3 直连、ComfyUI 适配
- `src/updater.cpp`：`fbwx-update/2` 静态更新

## 2. Director Runtime

本地 harness 负责一轮导演任务：

- 读取用户 LLM profile
- 组装项目上下文
- 调用工具
- 把工具回执写回本地任务
- 失败后重试或恢复

用户 LLM 未配置时回退到内置线路；配置后直接使用用户端点。

## 3. Provider Adapters

一条线路是一个独立配置对象：

```json
{
  "id": "local-h3",
  "name": "我的 H3",
  "protocol": "json-media",
  "base_url": "https://provider.example",
  "model": "minimax-h3-image",
  "output": "image",
  "modes": ["text"],
  "ratios": ["16:9", "9:16"],
  "sizes": ["1k", "2k"],
  "prompt_max": 900,
  "max_references": 3
}
```

已实现协议：

- `json-media`：提交/同步返回图片，H3 使用
- `comfyui`：workflow + `/prompt` / `/history` / `/view`
- `openai-images`：OpenAI 兼容图片
- `openai-chat` / `anthropic-messages`：导演 LLM
- `ollama` / `lmstudio`：本地 LLM

## 4. Storage

- SQLite：`production.sqlite3`
- 媒体文件：`media/`
- 导出：`exports/`
- 凭据：Windows DPAPI 加密后写入 `settings`

项目删除会清理项目、历史、媒体、任务、画布与对应媒体文件。

## 5. Distribution

- 完整安装包：新用户
- 精简在线包：已有用户更新
- `fbwx-update/2`：无签名静态 JSON，分块 SHA-256
- 旧登录版：独立签名接口，不随 BYOK 版变更

## 数据流

```
用户描述
  → 导演对话 / 项目上下文
  → 本地 harness（用户 LLM）
  → Provider Adapter
  → 供应商或本机 ComfyUI
  → 结果下载
  → 本地媒体库
  → 项目资产 / 分镜 / 制作队列
```

全程不经过 FBW-X 云网关。更新检查是唯一默认访问 `frivolous.top` 的静态请求。

