# 变更记录

[中文](CHANGELOG.md) | [English](CHANGELOG.en.md)

## 0.13.1

- 新增项目删除：清理项目、历史、媒体、任务、画布与媒体文件。
- 项目下拉菜单加入“删除当前项目”，带确认。
- 补充删除项目的本地测试。
- 原生自测 632 项通过，更新器 55 项通过。

## 0.13.0

- 首个本地优先 BYOK 构建。
- 启动跳过登录，本地身份直接进入工作台。
- 本地 Provider Registry、DPAPI 密钥、默认线路、设置界面。
- H3 图片直连：提交、下载、本地媒体库。
- ComfyUI workflow 绑定、`/prompt`、`/history`、`/view`、`/system_stats`。
- Ollama / LM Studio 本地 LLM 与模型发现。
- 用户 LLM profile 注入本地 harness。
- `fbwx-update/2` 无签名静态清单，保留旧签名更新兼容。
- 系统层执行 skill。
- 旧登录版保持独立服务，不替换、不删除。

## 0.12.21

- 修复 H3 长 prompt 被供应商拒绝的问题。
- 本机运行器瞬时中断自动重连。
- 本地媒体目录回退。
- 旧登录版最终稳定版本。

