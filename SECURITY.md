# 安全策略

[中文](SECURITY.md) | [English](SECURITY.en.md)

## 报告问题

请通过 GitHub Security Advisory 私下报告，不要在公开 Issue 中粘贴：

- API key、token、cookie
- 私有服务地址或内部 IP
- 用户项目内容
- 完整日志中的本地路径

## 密钥处理

- 客户端使用 Windows DPAPI 加密本地凭据。
- 密钥不会上传到 FBW-X 服务器。
- 日志与导出包不包含密钥。
- 删除线路时会删除对应密钥。

## 更新

- `fbwx-update/2` 清单不含签名，依赖 HTTPS 与 SHA-256 校验。
- 旧登录版仍使用独立 ECDSA 签名通道，两条通道互不影响。
- 不信任来源不明的更新源；如自建镜像，请固定 HTTPS 并核对 SHA-256。

## 支持范围

安全修复优先覆盖当前 0.13.x 主线和仍在服务的旧登录版。第三方 Provider 自身的漏洞由对应供应商处理。

