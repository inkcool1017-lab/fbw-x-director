# BYOK 配置

[中文](BYOK.md) | [English](BYOK.en.md)

BYOK = Bring Your Own Key。FBW-X Director 不保存中心密钥、不代理供应商请求，每条线路由用户自己创建。

## 线路类型

| 协议 | 用途 | 是否需要 key | 典型地址 |
|---|---|---|---|
| `json-media` | H3 / 自定义 JSON 图片接口 | 需要 | `https://www.zizidonghua.com` |
| `comfyui` | 本机 ComfyUI | 不需要 | `http://127.0.0.1:8188` |
| `openai-images` | OpenAI 兼容图片 | 需要 | `https://api.openai.com/v1` |
| `openai-chat` | OpenAI 兼容导演 LLM | 需要 | `https://api.deepseek.com/v1` |
| `anthropic-messages` | Claude 兼容导演 LLM | 需要 | `https://api.anthropic.com/v1` |
| `ollama` | 本机 Ollama | 不需要 | `http://127.0.0.1:11434` |
| `lmstudio` | LM Studio | 不需要 | `http://127.0.0.1:1234` |
| `local-http` | 其他本机 HTTP 线路 | 不需要 | 自定义 |

## 密钥

- 保存时使用 Windows DPAPI 加密；
- 密文与当前 Windows 用户绑定；
- UI 不显示已保存的 key；
- 日志、项目包、导出包不包含 key；
- 删除线路会同时清除对应密钥。

## H3 示例

```
协议          json-media
名称          我的 H3
接口地址      https://www.zizidonghua.com
模型          minimax-h3-image
输出          image
画幅          1:1, 16:9, 9:16, 4:3, 3:4, 3:2
规格          1k, 2k, 4k
prompt 上限   900
参考图上限    3
API key       自己的 key
```

H3 执行路径：

```
POST {base}/v8/images/generations
{
  "model": "minimax-h3-image",
  "prompt": "...",
  "n": 1,
  "resolution": "2k",
  "aspect_ratio": "9:16"
}
```

响应读取 `data[0].url` 或 `data[0].b64_json`，下载后写入本地媒体库。

## ComfyUI 示例

```
协议          comfyui
接口地址      http://127.0.0.1:8188
workflow     粘贴 API 格式 workflow JSON
字段绑定      {"prompt":"6.inputs.text","width":"5.inputs.width"}
```

执行路径：

1. 绑定 prompt / width / height / seed；
2. `POST /prompt`；
3. 轮询 `GET /history/{prompt_id}`；
4. 解析 `outputs.*.images`；
5. `GET /view?filename=...` 下载；
6. 写入本地媒体库。

## 本地 LLM

Ollama：

```
协议    ollama
地址    http://127.0.0.1:11434
模型    qwen2.5:32b
```

LM Studio：

```
协议    lmstudio
地址    http://127.0.0.1:1234
模型    本地模型 ID
```

设置页 **测试连接** 会调用：

- Ollama：`GET /api/tags`
- LM Studio / OpenAI：`GET /v1/models`

导演 harness 会选择第一条已配置的 chat 线路作为用户 LLM profile。

