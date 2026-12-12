# 路线图

## 已完成

- 本地启动，不登录
- Provider Registry、DPAPI 密钥、默认线路
- H3 本地直连
- ComfyUI workflow 绑定、提交、轮询、下载、连接测试
- Ollama / LM Studio 本地 LLM 与模型发现
- 用户 LLM profile 注入本地 harness
- 本地媒体任务分流与落库
- 项目创建、切换、删除
- `fbwx-update/2` 无签名静态更新
- 旧登录版独立签名通道兼容
- 632 项原生自测 + 55 项 updater 测试

## 进行中

- 从新版源码中彻底剥离登录、License、云计费与中心密钥调用
- ComfyUI workflow 字段自动识别
- 本地模型默认选路与模型下拉
- 0.13.1 完整包、精简包、静态发布

## 待完成

- 干净 Windows 10/11 全新安装验收
- 开源仓库拆分：公共客户端 / 私有服务端
- 发布流水线：可复现构建、SHA-256、Release 说明
- 项目导入/导出 UI 完善
- 更多 Provider 协议：Seedance、Wan3、fal 等
- 多语言界面

## 非目标

- 不重新引入中心 API key 池
- 不把生成请求代理到 FBW-X 服务器
- 不删除或停用旧登录版及其服务端

## 版本

- 0.13.0：BYOK 首个构建
- 0.13.1：项目删除、ComfyUI/本地 LLM 基础链路
- 0.14.x：云依赖清零、完整离线验收
