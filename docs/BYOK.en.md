`[中文](BYOK.md) | English`

# BYOK Configuration

BYOK = Bring Your Own Key. FBW-X Director stores no central key and proxies no vendor requests — every route is created by the user themselves.

## Route Types

| Protocol | Purpose | Key required? | Typical address |
|---|---|---|---|
| `json-media` | H3 / custom JSON image API | Yes | `https://www.zizidonghua.com` |
| `comfyui` | Local ComfyUI | No | `http://127.0.0.1:8188` |
| `openai-images` | OpenAI-compatible images | Yes | `https://api.openai.com/v1` |
| `openai-chat` | OpenAI-compatible director LLM | Yes | `https://api.deepseek.com/v1` |
| `anthropic-messages` | Claude-compatible director LLM | Yes | `https://api.anthropic.com/v1` |
| `ollama` | Local Ollama | No | `http://127.0.0.1:11434` |
| `lmstudio` | LM Studio | No | `http://127.0.0.1:1234` |
| `local-http` | Other local HTTP routes | No | Custom |

## Keys

- Encrypted with Windows DPAPI on save;
- Ciphertext is bound to the current Windows user;
- The UI never displays saved keys;
- Logs, project packages, and export packages contain no keys;
- Deleting a route also clears its associated key.

## H3 Example

```
Protocol          json-media
Name              My H3
Endpoint          https://www.zizidonghua.com
Model             minimax-h3-image
Output            image
Aspect ratios     1:1, 16:9, 9:16, 4:3, 3:4, 3:2
Resolutions       1k, 2k, 4k
Prompt limit      900
Reference image limit   3
API key           your own key
```

H3 execution path:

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

The response is read from `data[0].url` or `data[0].b64_json`, then downloaded and written to the local media library.

## ComfyUI Example

```
Protocol          comfyui
Endpoint          http://127.0.0.1:8188
Workflow          paste API-format workflow JSON
Field bindings    {"prompt":"6.inputs.text","width":"5.inputs.width"}
```

Execution path:

1. Bind prompt / width / height / seed;
2. `POST /prompt`;
3. Poll `GET /history/{prompt_id}`;
4. Parse `outputs.*.images`;
5. Download via `GET /view?filename=...`;
6. Write to the local media library.

## Local LLMs

Ollama:

```
Protocol    ollama
Address     http://127.0.0.1:11434
Model       qwen2.5:32b
```

LM Studio:

```
Protocol    lmstudio
Address     http://127.0.0.1:1234
Model       local model ID
```

The **Test Connection** button on the Settings page calls:

- Ollama: `GET /api/tags`
- LM Studio / OpenAI: `GET /v1/models`

The director harness selects the first configured chat route as the user's LLM profile.