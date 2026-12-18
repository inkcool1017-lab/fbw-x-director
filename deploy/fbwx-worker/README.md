# FBW-X Studio GPU Worker Agent (v0.20)

轻量级零依赖（仅需 Python 3.10+ 标准库）的工作室 GPU 集群代理节点，把机房或云端单台/多台 4090 / 5090 上的 **Ollama + ComfyUI + Tela H3** 聚合为一个带显存遥测与队列负载汇报的统一入口。

## 60 秒启动

```powershell
.\start-worker.ps1 -Port 18900 -NodeName "Studio-4090-01" -Token "your-studio-secret"
```

启动后，工作室每位成员在 **FBW-X OS -> 算力与模型线路 / 60 秒快速向导** 中填入 `http://<服务器IP>:18900`，即可自动探测 GPU 型号、剩余显存与可用引擎并一键纳管。
