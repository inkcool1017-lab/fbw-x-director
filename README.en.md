[中文](README.md) | English

# FBW-X Director

**Local-first AI film director workbench for Windows.**

<p align="center">
  <img src="docs/assets/cover.svg" alt="FBW-X Director" width="760" />
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3da639" alt="AGPL-3.0" /></a>
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6-41CD52" alt="Qt 6" />
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011-0078D6" alt="Windows" />
  <img src="https://img.shields.io/badge/model-BYOK-7c5cff" alt="BYOK" />
  <img src="https://img.shields.io/badge/cloud-not%20required-444" alt="No cloud required" />
</p>

FBW-X Director is a local-first AI film director workbench. It brings projects, assets, storyboards, production queues, and the media library together on a single desktop surface. Model routes are entirely user-provided: local ComfyUI, Ollama, LM Studio, or any OpenAI-compatible API.

No accounts, no cloud quotas, no intermediary key pools. Install and go straight to the workbench.

---

## Why FBW-X Director

Most AI video tools swing between two extremes: cloud SaaS puts both your data and your bill on someone else's servers, while general-purpose chat interfaces lack the structural scaffolding that film production demands. FBW-X Director takes a third path:

- **Local-first**: Launch without logging in. Projects, assets, storyboards, and media stay on your machine.
- **BYOK**: Configure your own model routes, keep your own keys — the software never proxies requests.
- **Production-oriented structure**: Project → Assets → Storyboards → Production Queue → Media Library, not a chat log.
- **Local workflow first**: ComfyUI, Ollama, and LM Studio are first-class citizens; API routes are optional fallbacks.
- **Legacy isolation**: The login-required 0.12.x line continues to run independently, with its server-side services and signed update channel unaffected.

---

## Features

| Module | Current Capabilities |
|---|---|
| Startup | No sign-in, no registration — straight into the director workbench |
| Model Routes | Local Provider Registry; add, edit, and remove routes; categorized by output type |
| Keys | Encrypted with Windows DPAPI; decryptable only by the current Windows user |
| H3 Image | ZZDH `/v8/images/generations` direct connection; submit, download, and persist to library |
| ComfyUI | Workflow field binding, `/prompt`, `/history`, `/view`, `/system_stats` |
| Local LLM | Ollama, LM Studio, OpenAI-compatible endpoints with model list discovery |
| Director Runtime | User LLM profile injected into the local harness |
| Projects | Create, switch, delete; project-scoped assets, tasks, history, and canvas |
| Assets | Local management and referencing of images, video, and documents |
| Storyboards / Shots | Structured shot lists, canvas, and shot frames |
| Production Queue | Enqueue, execute, task receipts, failure recovery |
| Media Library | Unified browsing, preview, and adoption of generated results |
| Updates | `fbwx-update/2` unsigned static manifest; legacy login version uses an independent signed channel |
| Extensions | System-level skill execution; does not alter user-authored descriptions |

---

## Architecture

<p align="center">
  <img src="docs/assets/architecture.svg" alt="Architecture" width="820" />
</p>

```
┌──────────────────────────────────────────────────────────────┐
│ Qt 6 / C++20 Desktop Application                             │
│  Projects · Assets · Storyboards · Production Queue          │
│  Media Library · Model Route Settings                        │
├──────────────────────────────────────────────────────────────┤
│ Local Director Runtime (Harness)                             │
│  User LLM Profile · Tool Calls · Task Recovery               │
├───────────────────┬───────────────────┬──────────────────────┤
│ H3 / JSON Media   │ ComfyUI Adapter   │ OpenAI-Compatible    │
│ Direct API        │ Workflow + Polling│ Image Direct API     │
├───────────────────┴───────────────────┴──────────────────────┤
│ Local Storage                                                │
│  SQLite (Projects/Tasks/Media/Settings) · Media Files        │
│  DPAPI Credentials                                           │
├──────────────────────────────────────────────────────────────┤
│ Static Distribution                                          │
│  Installer · fbwx-update/2 Manifest · Chunked SHA-256       │
└──────────────────────────────────────────────────────────────┘
```

For the full design document, see [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/BYOK.md](docs/BYOK.md).

---

## Quick Start

### Installation

Download from [Releases](https://github.com/inkcool1017-lab/fbw-x-director/releases):

| Package | Size | Purpose |
|---|---|---|
| `FBW-X-Director-0.13.x-Setup.exe` | ~257 MB | Full install with runtime dependencies and harness |
| `FBW-X-Director-0.13.x-在线更新包.exe` | ~31 MB | Incremental update for existing 0.13.x users |

Current source version: **0.13.2**. Default install path: `%LOCALAPPDATA%\Programs\FBW-X Director`.

### Configure H3 Image

1. Open the director workbench. On the **Profiles / Library** page, click **Model Routes** in the right-side toolbar (alongside "Check for Updates" and "Report an Issue").
2. Add a new route and select `json-media` as the protocol.
3. Enter your ZZDH endpoint URL and API key; set the model to `minimax-h3-image`.
4. After saving, `local:<Route ID>` appears in the media directory — generation tasks will use the direct local connection.

### Configure ComfyUI

1. Start ComfyUI locally (default `http://127.0.0.1:8188`).
2. Model Routes → Add New → protocol `comfyui`, enter the address.
3. Paste a workflow JSON and click **Auto-Bind Fields** to generate prompt / size / seed bindings (recognizes CLIPTextEncode, EmptyLatentImage, and KSampler nodes). Manual fine-tuning is also supported.
4. Click **Load Model List** to pull checkpoint / LoRA names from `/object_info` into the model dropdown.
5. Click **Test Connection** — seeing a GPU device confirms success. After saving, select the corresponding `local:` route in the media directory to generate.

### Configure Local LLM

1. Ollama: Run `ollama serve`, set protocol to `ollama`, address to `http://127.0.0.1:11434`.
2. LM Studio: Start the local server, set protocol to `lmstudio`, address is typically `http://127.0.0.1:1234`.
3. No API key required; click **Load Model List** to pull local models into the model dropdown.
4. Click **Set as Default Director** to designate this route as the default director route; if no default is set, the first available route is used.
5. Routes that don't support tool calls automatically degrade to plain-text director turns.

### Configure Video Routes

1. Select `wan3` or `seedance` (or `json-media` for video) as the protocol; set output type to `video`.
2. Enter the endpoint URL and API key; submit → poll → download → persist to media library — all completed locally.
3. If a task is interrupted, re-running it resumes from the original task ID without duplicate charges; failure receipts include provider messages.

---

## Building from Source

### Dependencies

- Windows 10 / 11 x64
- Visual Studio 2022 (MSVC C++20)
- Qt 6.8 (Core / Gui / Widgets / Network / OpenGL / Sql / Multimedia)
- CMake 3.21+, Ninja
- ffmpeg / ffprobe (used for media processing and export; bundled in release packages)

### Build

```powershell
cmake -S src -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.0/msvc2022_64"

cmake --build build --config Release
```

Output:

- `build/FBW-X Director.exe`
- `build/bin/tools/FBX-Updater.exe`

Runtime dependencies, `ffmpeg.exe`, and the harness pack are provided by release packages; source builds require you to supply Qt and ffmpeg separately. Full instructions: [docs/BUILDING.md](docs/BUILDING.md).

---

## Directory Structure

```
fbw-x-director/
├── src/                      Qt/C++ source code
│   ├── agent-ui/             Local skills and workbench UI resources
│   ├── branding/             Icons and brand assets
│   ├── canvas-core/          Canvas core
│   ├── director-runtime/     Local director runtime resources
│   └── *.cpp / *.h           Application, storage, media, updates, tests
├── docs/                     Architecture, BYOK, building, roadmap
│   └── assets/               cover.svg, architecture.svg
├── CMakeLists.txt            → src/CMakeLists.txt
├── LICENSE                   AGPL-3.0
└── README.md
```

---

## Project Status

- Version: **0.13.2** (development line)
- Native self-tests: **635 passed, 0 failed**
- Updater tests: **55 passed, 0 failed**
- The 0.13.2 full installer (257,619,636 bytes) and online update package (31,021,922 bytes) have been published to [GitHub Release v0.13.2](https://github.com/inkcool1017-lab/fbw-x-director/releases/tag/v0.13.2); SHA-256 checksums are available on the Release page and in `docs/`
- Verified locally: login-free startup, default route persistence, project deletion

Outstanding items are tracked in [docs/ROADMAP.md](docs/ROADMAP.md): final removal of cloud-dependency code, clean Windows fresh-install acceptance testing, repository split, and release process hardening.

---

## Legacy Login Version

0.12.x is the older login-required version, still served:

- Installers, online update packages, server-side services, licenses, cloud functions, and signing keys are all retained.
- The legacy client continues to use the `/api/desktop/updates/windows-x64` signed channel.
- The new version uses the `/updates/v2/windows-x64.json` unsigned static channel.
- The two channels never overwrite each other — see [docs/LEGACY-CHANNEL.md](docs/LEGACY-CHANNEL.md) for details.

---

## Keys & Privacy

- API keys are stored locally only, encrypted with Windows DPAPI.
- Never written to logs, project bundles, or export packages.
- No telemetry by default.
- The software does not proxy provider requests — user routes connect directly.
- When filing an Issue, do not paste any API key, token, or private endpoint URL.

See [SECURITY.md](SECURITY.md) for the security policy.

---

## License

[AGPL-3.0](LICENSE).

When distributing modified versions over a network, corresponding source code must be provided under AGPL-3.0.

---

## Contributing

- Contribution guide: [CONTRIBUTING.md](CONTRIBUTING.md)
- Changelog: [CHANGELOG.md](CHANGELOG.md)
- Security issues: [SECURITY.md](SECURITY.md)
- Documentation index: [docs/](docs/)
