```markdown
[中文](README.md) | English

# FBW-X Director

**Local-first AI Film Production OS · 本地优先的 AI 影视制作操作系统**

<p align="center">
  <img src="docs/assets/cover.svg" alt="FBW-X Director" width="820" />
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3da639" alt="AGPL-3.0" /></a>
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6-41CD52" alt="Qt 6" />
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011-0078D6" alt="Windows" />
  <img src="https://img.shields.io/badge/model-BYOK-7c5cff" alt="BYOK" />
  <img src="https://img.shields.io/badge/cloud-not%20required-444" alt="No cloud required" />
</p>

FBW-X Director is not "yet another AI video generator."

It breaks film production into manageable entities: projects, scripts, characters, scenes, props, storyboards, shots, tasks, media, and versions. Models are just one layer — use H3 today, switch to ComfyUI tomorrow, swap in a local Wan next week. Your project structure, asset identity, and storyboard relationships all stay intact.

**In one sentence: Turn models into your crew, instead of locking your project inside a single model.**

---

## At a Glance

```
Story / Script
   ↓
World · Characters · Scenes · Props
   ↓
Asset Masters · Reference Images · Style Locks
   ↓
Storyboard · Shot List · Visual Design
   ↓
Images / Video / Voiceover / Sound Effects
   ↓
Review · Edit · Export · Delivery
```

These steps used to be scattered across chat windows, ComfyUI, cloud drives, spreadsheets, and editing software. FBW-X Director brings them into a single local project — model routing is entirely user-provided.

---

## Why Not Just Another AI Video Tool

| Common Approach | Problem | FBW-X Director's Solution |
|---|---|---|
| Cloud SaaS all-in-one | Assets, projects, and billing all live on someone else's servers; switching models means switching platforms | Projects stay local, model routes are user-configured — switch models without migrating your project |
| General-purpose AI chat | No concept of projects, assets, storyboards, or versions — context falls apart as conversations grow | Film-specific entity modeling, recoverable tasks, traceable versions |
| Single-point model tools | Can only produce one image or one video clip; upstream and downstream steps are disconnected | A complete pipeline from script to assets, storyboards, shots, media, and delivery |
| Writing ComfyUI workflows directly | Flexible but steep learning curve — no director layer or project management | Keeps ComfyUI's freedom while adding directing, asset management, queues, and rollback |
| Model vendor official client | Tied to a single model; content and keys are controlled by the platform | BYOK + local-first: model-agnostic, keys encrypted locally |

---

## Core Differentiators

### 1. Model-Agnostic, Not a Model Wrapper

Switch within the same project:

- Cloud APIs: ZZDH H3, OpenAI-compatible image models, Anthropic / OpenAI director models
- Local workflows: ComfyUI
- Local LLMs: Ollama, LM Studio, local OpenAI-compatible endpoints

Switching models requires no project rebuild — assets and storyboards are preserved.

### 2. Local-First, Not "Local Cache + Cloud Master"

- No login required to start
- Projects, assets, media, tasks, and history all live in local SQLite and on-disk storage
- API keys encrypted with Windows DPAPI
- Generation requests go directly to user-configured routes — no FBW-X gateway in between
- No telemetry

### 3. Film Entities, Not Chat Logs

| Entity | Purpose |
|---|---|
| Project | Complete context for a single production |
| Script / Source Text | Source of truth and creative reference |
| Characters / Scenes / Props | Identity, materials, space, and dependency relationships |
| Asset Versions | Character masters, reference images, candidates, selections |
| Storyboards / Shots | Viewing order, camera positions, action, sound |
| Production Tasks | Queuing, execution, receipts, failure recovery |
| Media Library | Images, video, audio, documents, and selection records |
| Version History | Every save is traceable; mistakes are recoverable |

### 4. Recoverable Failures, Not "Regenerate Once More"

- Tasks have stable IDs
- Submission / receipt / download are decoupled
- After interruption, resume along the original task
- Already-paid results are never re-submitted
- Project deletion cleans up projects, media, tasks, canvases, and history

### 5. Open Source & Extensible, Not a Closed Black Box

- AGPL-3.0
- Model routes are configuration, not hardcoded
- Workflows, skills, and prompt packs are replaceable
- Server-side billing, signing, and private keys never enter the client

---

## Capability Matrix

| Capability | Status | Notes |
|---|---|---|
| Login-free local startup | ✅ | Local identity; jump straight into the workspace |
| Project management | ✅ | Create, switch, delete; media/task/history cleanup |
| Local model routes | ✅ | Provider Registry, DPAPI keys, default route |
| H3 direct image generation | ✅ | `/v8/images/generations`, URL/base64 results |
| ComfyUI | ✅ | Workflow binding, submission, polling, download, system status |
| Local LLMs | ✅ | Ollama / LM Studio / OpenAI-compatible, model discovery |
| Director runtime | ✅ | User LLM profile injected into local harness |
| Assets / Storyboards / Shots | ✅ | Structured entities with in-project references |
| Production queue / Media library | ✅ | Task receipts, media ingestion, preview |
| Project deletion | ✅ | Database and media files cleaned up in sync |
| Static updates | ✅ | `fbwx-update/2`, chunked SHA-256 |
| Legacy login version compatibility | ✅ | 0.12.x standalone service and signing channel |
| Video BYOK full pipeline | 🚧 | Wan3 / Seedance adapters in progress |
| Audio / Editing / Final export | 🚧 | On the roadmap |
| Asset consistency locks | 🚧 | Character/scene masters, LoRA, seed |
| Batch automation | 📋 | Batch storyboarding, automated QA, queue recovery |
| Plugin / Workflow marketplace | 📋 | SDK and package specification |

> This table is maintained against actual implementation. Unfinished capabilities are not listed as "supported."

---

## Architecture

<p align="center">
  <img src="docs/assets/architecture.svg" alt="Architecture" width="860" />
</p>

```
Qt 6 / C++20 Desktop
├─ Projects / Assets / Storyboards / Shots / Queue / Media Library
├─ Local Director Harness (User LLM Profile)
├─ Provider Adapters
│  ├─ H3 JSON Media
│  ├─ ComfyUI
│  ├─ OpenAI-compatible Image
│  ├─ Ollama / LM Studio
│  └─ Other Custom Routes
├─ Local Storage
│  ├─ SQLite: Projects / History / Media / Tasks / Canvas / Settings
│  ├─ Media Files / Exports
│  └─ Windows DPAPI Credentials
└─ Static Distribution
   ├─ Full Installer / Slim Update Package
   └─ fbwx-update/2 + Chunked SHA-256
```

Further reading:

- [Architecture Design](docs/ARCHITECTURE.md)
- [BYOK Configuration](docs/BYOK.md)
- [Build Guide](docs/BUILDING.md)
- [Roadmap](docs/ROADMAP.md)

---

## Who It's For

- **Independent directors / screenwriters / storyboard artists**: Want to integrate AI into their workflow without handing projects over to a SaaS platform
- **Small studios**: Need multiple people sharing asset and storyboard standards, with the freedom to swap models at any time
- **ComfyUI users**: Want a director layer, project management, and task recovery on top of workflows
- **Local model enthusiasts**: Prefer Ollama / LM Studio / local video models
- **Open-source contributors**: Want to extend providers, workflows, skills, and templates

---

## Quick Start

### Installation

Download from [Releases](https://github.com/inkcool1017-lab/fbw-x-director/releases):

| Package | Size | Purpose |
|---|---|---|
| `FBW-X-Director-0.13.x-Setup.exe` | ~257 MB | Full installation |
| `FBW-X-Director-0.13.x-Online-Update.exe` | ~31 MB | Update from an existing 0.13.x install |

Current version: **0.13.2**.

### Configure H3

1. Open the Director workspace → **Model Routes** in the top bar of the Profile page
2. Add a new route with protocol `json-media`
3. Enter your ZZDH endpoint and API key, model `minimax-h3-image`
4. After saving, select `local:<route ID>` from the media directory

### Configure ComfyUI

1. Start local ComfyUI (default `http://127.0.0.1:8188`)
2. Model Routes → Add New → Protocol `comfyui`
3. Paste your workflow JSON and configure field bindings:

```json
{
  "prompt": "6.inputs.text",
  "width": "5.inputs.width",
  "height": "5.inputs.height",
  "seed": "3.inputs.seed"
}
```

4. Click **Test Connection**
5. Save and generate

### Configure Local LLMs

- Ollama: `ollama serve`, protocol `ollama`, endpoint `http://127.0.0.1:11434`
- LM Studio: Protocol `lmstudio`, endpoint typically `http://127.0.0.1:1234`
- No API key required; after saving, the local harness prioritizes this route
- Click **Test Connection** to fetch the model list

---

## Building from Source

Dependencies:

- Windows 10 / 11 x64
- Visual Studio 2022 (MSVC C++20)
- Qt 6.8 (Core / Gui / Widgets / Network / OpenGL / Sql / Multimedia)
- CMake 3.21+, Ninja
- ffmpeg / ffprobe (bundled in release packages)

```powershell
cmake -S src -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.0/msvc2022_64"

cmake --build build --config Release
```

Full instructions: [docs/BUILDING.md](docs/BUILDING.md).

---

## Quality & Verification

Current release — 0.13.2:

- Native self-tests: **635 passed, 0 failed**
- Updater tests: **55 passed, 0 failed**
- Full installer and online update package published
- Legacy login version signing channel remains operational
- P1 clean-install acceptance passed: no-login startup, real H3 image generation, project deletion cleanup, update check, uninstall

Acceptance report:

- Installation acceptance conclusions are recorded in the release notes; detailed logs are retained in the release process

---

## Project Status

- Version: **0.13.2**
- Mainline: Local-first BYOK
- Legacy login version: 0.12.x, continuing standalone service
- Next phase: 0.13.3 — local-mode agent routing, video BYOK, audio and editing loop closure

Detailed plan: [docs/ROADMAP.md](docs/ROADMAP.md)

---

## Legacy Login Version

0.12.x requires login and is still in service:

- Installer packages, online update packages, server-side components, licenses, cloud functions, and signing private keys are all retained
- Legacy clients continue using the `/api/desktop/updates/windows-x64` signed channel
- New versions use the `/updates/v2/windows-x64.json` unsigned static channel
- Both channels operate independently without overwriting each other

See [docs/LEGACY-CHANNEL.md](docs/LEGACY-CHANNEL.md) for details.

---

## Security & Privacy

- API keys are stored locally only, encrypted with Windows DPAPI
- Not written to logs, not included in project packages, not included in export packages
- No telemetry by default
- Generation requests go directly to user-configured routes — no FBW-X gateway
- Updates use HTTPS + SHA-256
- When filing an Issue, don't paste keys, tokens, or private endpoints

Security policy: [SECURITY.md](SECURITY.md)

---

## License

[AGPL-3.0](LICENSE).

When distributing modified versions over a network, corresponding source code must be provided under AGPL-3.0.

---

## Contributing

- Contributing guide: [CONTRIBUTING.md](CONTRIBUTING.md)
- Changelog: [CHANGELOG.md](CHANGELOG.md)
- Security policy: [SECURITY.md](SECURITY.md)
- Documentation index: [docs/](docs/)
- Releases page: https://github.com/inkcool1017-lab/fbw-x-director/releases
```