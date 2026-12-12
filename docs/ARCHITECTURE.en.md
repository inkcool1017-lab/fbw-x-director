# Architecture

FBW-X Director consists of five clearly delineated parts:

## 1. Desktop

Qt 6 / C++20 application responsible for:

- Projects, assets, storyboards, shot canvas, production queue, media library
- Model provider configuration and credential management
- Local director conversation and task status
- Static update checking and installation

Key source files:

- `src/window.cpp`, `src/window-startup.cpp`: main window, startup path
- `src/store.cpp`: SQLite projects, history, media, tasks, canvas
- `src/native-protected-media.cpp`: media task execution and provider routing
- `src/local-provider.cpp`: local providers, DPAPI keys, model catalog
- `src/provider-settings-dialog.cpp`: model provider UI
- `src/local-media-adapter.cpp`: H3 direct connection, ComfyUI adapter
- `src/updater.cpp`: `fbwx-update/2` static updates

## 2. Director Runtime

Local harness responsible for one director task turn:

- Reads user LLM profile
- Assembles project context
- Invokes tools
- Writes tool receipts back to the local task
- Retries or recovers on failure

Falls back to the built-in provider when no user LLM is configured; uses the user endpoint directly once configured.

## 3. Provider Adapters

A provider is a standalone configuration object:

```json
{
  "id": "local-h3",
  "name": "My H3",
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

Implemented protocols:

- `json-media`: submit / synchronous image return, used by H3
- `comfyui`: workflow + `/prompt` / `/history` / `/view`
- `openai-images`: OpenAI-compatible images
- `openai-chat` / `anthropic-messages`: director LLM
- `ollama` / `lmstudio`: local LLM

## 4. Storage

- SQLite: `production.sqlite3`
- Media files: `media/`
- Exports: `exports/`
- Credentials: encrypted with Windows DPAPI and written to `settings`

Project deletion cleans up the project, history, media, tasks, canvas, and corresponding media files.

## 5. Distribution

- Full installer package: for new users
- Slim online package: for existing user updates
- `fbwx-update/2`: unsigned static JSON with chunked SHA-256
- Legacy login edition: separate signed interface, not updated alongside the BYOK edition

## Data Flow

```
User description
  → Director conversation / project context
  → Local harness (user LLM)
  → Provider Adapter
  → Upstream provider or local ComfyUI
  → Result download
  → Local media library
  → Project assets / storyboard / production queue
```

The entire flow does not pass through the FBW-X cloud gateway. Update checking is the only default static request to `frivolous.top`.