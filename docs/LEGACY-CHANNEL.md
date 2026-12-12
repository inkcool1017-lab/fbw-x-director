# 旧登录版与 BYOK 版并行维护说明

## 原则

- 旧登录版继续在线服务，不删除、不替换、不强制迁移。
- BYOK 0.13.0 使用独立版本线和安装包。
- 两套更新通道分开，互不覆盖。
- 服务端现有功能、数据、授权与签名私钥全部保留。

## 旧登录版

- 版本线：0.12.x
- 安装包：`outputs/FBW-X-Director-0.12.21-Setup.exe`
- 完整在线更新包：`outputs/FBW-X-Director-0.12.21-在线更新包.exe`
- 更新接口：
  `https://frivolous.top/api/desktop/updates/windows-x64`
- 清单格式：签名信封，ECDSA `fbwx-update-2026-01`
- 登录、License、账号、云端计费、云端媒体、导演服务全部保留
- 覆盖范围：
  - `/api/desktop/*`
  - `/api/auth/*`
  - EdgeOne 云函数
  - `fbw_desktop_*` 数据表
  - License 绑定
  - 更新签名私钥
  - 安装页 `/updates/install.html`

旧客户端只认旧签名接口，因此旧接口不能改路径、不能改格式、不能停止签发。

## BYOK 版

- 版本线：0.13.x
- 安装包：待构建
- 更新清单：
  `https://frivolous.top/updates/v2/windows-x64.json`
- 清单格式：`fbwx-update/2`，无签名，SHA-256 校验
- 无登录、无云端计费、无中心密钥
- 用户自带 LLM / 图像 / 视频线路，本地 ComfyUI / Ollama / LM Studio 优先

## 并行发布规则

1. 旧接口 `/api/desktop/updates/windows-x64` 继续签发 0.12.x 签名清单。
2. 新接口 `/updates/v2/windows-x64.json` 只服务 0.13.x。
3. 旧安装包与旧在线更新包永久保留。
4. 旧签名私钥保留，只用于旧版本升级。
5. 云函数、数据库、License、登录页、安装页不做删除操作。
6. BYOK 构建不改旧生成物，不覆盖旧清单。

## 已完成核验

- 旧签名更新接口：HTTP 200，含 `payload_base64` 与 `signature_base64`
- License 接口：HTTP 200，绑定信息正常
- 登录态接口：HTTP 200，`authenticated=true`
- 安装页：HTTP 200

## 源码保护

- 建议冻结旧版本提交为 tag：`legacy-login-0.12.21`
- 新版本使用独立分支：`byok-0.13`
- 旧版本源码、安装包、服务端配置、签名私钥单独备份
- 清理工作只针对新版源码，不触碰旧版发布物和服务端
