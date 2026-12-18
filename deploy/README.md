# FBW-X OS 云端与私有服务器算力节点部署指南

FBW-X OS 原生采用**三模混合算力架构（在线 API + 本机引擎 + 云端/内网私有服务器）**。本目录提供标准部署脚本，帮助个人创作者、工作室或公司团队在 **10 分钟内**把一台或多台 GPU 主机变成全员可共享的算力节点池。

---

## 方案 A：Linux / 云端 GPU 服务器（Docker Compose）

适用场景：公司内网机房服务器、云厂商 GPU 实例（RTX 4090 / A100 / L40S）。

```bash
cd deploy
cp .env.example .env   # 可选：自定义 FBWX_NODE_TOKEN 鉴权令牌
docker compose -f docker-compose.gpu.yml up -d
```

启动后默认暴露三个标准算力端点：
- **私有 LLM 服务（Ollama）**：`http://<服务器IP>:11434`
- **私有视觉工作流（ComfyUI）**：`http://<服务器IP>:8188`
- **统一健康探针与反向代理网关**：`http://<服务器IP>:18080`

在任意成员的 **FBW-X OS** 客户端中：
1. 打开顶栏 **快速向导** 或 **模型线路** → 输入服务器地址点击 **一键扫描本机 & 服务器**；
2. 点击 **一键纳管全部绿灯引擎**，即可自动配置好远程算力线路，并可设为在线 API 的低成本主线路或高可靠备用回退线路；
3. 主管在 **团队与包 → 工作室团队配置同步** 中导出 `.fbwx-team.json`（强制零私钥脱敏），发给全员一键导入对齐。

---

## 方案 B：Windows 工作室高配显卡机（一键共享 Tela H3 + ComfyUI + Ollama）

适用场景：工作室有一台 4090 / 5090 Windows 主机，其他 5–20 台轻薄本/剪辑机通过局域网共用它的显存跑 Tela H3 视频渲染、ComfyUI 生图与本地大模型。

在显卡主机上以管理员权限执行：

```powershell
powershell -ExecutionPolicy Bypass -File .\deploy\windows-node\start-studio-node.ps1
```

脚本会：
1. 检测本机 GPU 显存与 Tela / ComfyUI / Ollama 安装状态；
2. 监听局域网网卡（`0.0.0.0`），启动 Tela H3 Studio（`:17860`）与 Ollama（`:11434`）；
3. 输出可直接复制到 FBW-X OS「快速向导」的局域网接入地址列表。

---

## 安全建议

- 仅在内网或 WireGuard / Tailscale / HTTPS 反向代理后暴露无鉴权端口；
- 公网云端部署请务必通过反向代理配置 HTTPS + Bearer Token，并在 FBW-X 客户端通过 Windows DPAPI 加密保存访问 Token。
