# 贡献指南

[中文](CONTRIBUTING.md) | [English](CONTRIBUTING.en.md)

## 开始之前

- 使用 Windows 10/11 + Visual Studio 2022 + Qt 6.8。
- 先读 `docs/ARCHITECTURE.md` 与 `docs/BYOK.md`。
- 不要提交任何真实 API key、token、账号、私有端点或安装包。

## 开发流程

1. Fork 仓库，从 `main` 建分支。
2. 改动保持局部，避免把无关格式化混进提交。
3. 运行构建与测试：

```powershell
cmake -S src -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=<Qt>
cmake --build build --config Release
"build/FBW-X Director.exe" --self-test --data <临时目录> --report self-test.json
"build/FBW-X Director.exe" --updater-test --data <临时目录> --report updater.json
```

4. 用真实流程验证：

- 无登录启动
- 新建项目、切换、删除
- 配置一条本地线路并生成
- 更新器检查

5. PR 描述包含：变更点、影响模块、测试结果、截图（如 UI 变更）。

## 代码约定

- Qt/C++20，遵循现有文件结构。
- 错误信息中文、可操作。
- 不解密或打印用户密钥。
- 新增 Provider 协议需要同时提供：
  - 协议常量
  - 请求/响应映射
  - 错误映射
  - 至少一个离线模拟测试

## Issue

请提供：

- 版本号（窗口标题可见）
- Windows 版本
- 线路类型（不要贴 key）
- 任务号或错误回执
- 可复现步骤

