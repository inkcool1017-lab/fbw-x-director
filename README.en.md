# FBW-X

[中文](README.md) | English

**Local-first General Agent OS**

<p align="center">
  <img src="docs/assets/cover.svg" alt="FBW-X" width="820" />
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3da639" alt="AGPL-3.0" /></a>
  <img src="https://img.shields.io/badge/Agent-OS-7c5cff" alt="Agent OS" />
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6-41CD52" alt="Qt 6" />
  <img src="https://img.shields.io/badge/Windows-10%2F11-0078D6" alt="Windows" />
  <img src="https://img.shields.io/badge/model-BYOK-ff6b9d" alt="BYOK" />
  <img src="https://img.shields.io/badge/cloud-zero-444" alt="Zero cloud" />
</p>

FBW-X is not a chatbot. It is not a single-vertical film tool.

It is a **local-first, model-agnostic, auditable, extensible agent OS**. One Agent Core serves film, design, industrial, finance, office, and research workflows through different vertical packs.

**Director is the first flagship vertical that runs the full pipeline. It is not the product boundary.**

---

## One core, many professional workbenches

```
FBW-X Agent Core
├─ Model routing      API / local LLM / private models / fallback
├─ Tool runtime       files / terminal / browser / MCP / connectors
├─ Workspace          projects / assets / tasks / versions / approvals / audit
├─ Skills & flows     skill / SOP / templates / workflow packs
├─ Memory & recovery  sessions / receipts / checkpoints / retries
├─ Permissions        read-only / write / external / device control
└─ Multi-agent        planning / division / review / rollback

Vertical Packs
├─ Director film      ✅ flagship, 0.14.0 released
├─ Design             🚧
├─ Industrial         📋
├─ Finance            📋
├─ Office             📋
└─ Research           📋

Distribution
├─ Local install / private deployment
├─ BYOK / local models
├─ Pack marketplace
└─ Enterprise edition
```

---

## Why now

Models change every month. The strongest model today can be obsolete next quarter.

Professional work does not depend on one model. It depends on:

- project context
- assets and versions
- toolchains
- permissions and approvals
- failure recovery
- evidence trails
- data ownership

FBW-X keeps the model replaceable and the professional work accumulative.

---

## Director flagship

0.14.0 is the first complete vertical pack for film production:

- no-login startup
- local projects, assets, storyboards, shots, tasks, media library
- H3 image API
- ComfyUI workflows
- Ollama / LM Studio local LLMs
- Wan3 / Seedance / json-media video BYOK
- video submit, poll, download, resume
- project deletion cleans media and tasks
- zero-cloud updates via GitHub + jsDelivr

Audio, editing, and final delivery are still in progress. 0.14.0 connects BYOK video tasks to the production workspace.

---

## Why not another AI tool

| Common approach | Gap | FBW-X |
|---|---|---|
| Cloud general agents | data in cloud, metered billing, no vertical depth, no private deployment | local-first, BYOK, offline-capable, vertical packs |
| AI video tools | generation only; no project, assets, storyboard, review system | film entities + model-agnostic generation |
| Raw ComfyUI workflows | powerful but developer-only; no director layer or project management | workflow freedom plus workspace, recovery, templates |
| Agent frameworks | developer SDK only; no finished UI or delivery loop | Core + Workbench + Pack |
| Local AI clients | chat-first; no professional tools, audit, or process | professional workspace + tools + evidence |
| Enterprise agent platforms | cloud lock-in, high cost, weak media | light deployment, model freedom, media depth |

---

## Core differences

### 1. Local-first and data ownership

- No login
- Projects, assets, media, tasks, history stay local
- API keys encrypted with Windows DPAPI
- Generation requests go directly to user providers
- No telemetry

### 2. Model-agnostic

- Cloud APIs: H3, OpenAI-compatible, Anthropic
- Local workflows: ComfyUI
- Local LLMs: Ollama, LM Studio, local OpenAI-compatible
- Video: Wan3, Seedance, json-media

Switching models does not rebuild the project or lose assets.

### 3. Vertical packs

One Agent Core, many packs: Director, Design, Industrial, Finance, Office.  
Packs add tools, flows, templates, and evaluation sets without rewriting the core.

### 4. Evidence and recovery

Each task keeps its origin, model/route, tool calls, input/output hashes, approvals, failure and rollback records, and original task id.

### 5. Media and professional tool depth

ComfyUI workflows, shot/asset/storyboard entities, image and video BYOK, local media library, task receipts, checkpoint recovery.

### 6. Open source and zero cloud

- AGPL-3.0 client
- updates via GitHub + jsDelivr
- no model credits sold
- no cloud account required
- legacy login version frozen separately

---

## Capability matrix

| Capability | Status | Notes |
|---|---|---|
| No-login local startup | ✅ | local identity, direct workbench |
| Project management | ✅ | create, switch, delete with cleanup |
| Local providers | ✅ | registry, DPAPI, default route |
| H3 image API | ✅ | `/v8/images/generations` |
| ComfyUI | ✅ | workflow, submit, poll, download |
| Local LLMs | ✅ | Ollama / LM Studio / OpenAI-compatible |
| Director runtime | ✅ | user LLM profile into local harness |
| Assets / storyboards / shots | ✅ | structured entities and references |
| Queue / media library | ✅ | receipts, ingestion, preview |
| Video BYOK | ✅ | Wan3 / Seedance / json-media submit, poll, download, resume |
| Project deletion | ✅ | database and media cleanup |
| Static updates | ✅ | GitHub + jsDelivr, chunked SHA-256 |
| Legacy login client | ✅ | 0.12.x server and signed channel |
| General Agent Core extraction | 📋 | 0.15 |
| Audio / editing / export | 🚧 | 0.14.x |
| Design / Industrial / Finance packs | 📋 | after pack SDK |
| Multi-agent / automation | 📋 | 1.0 direction |

> This table tracks actual implementation. Unfinished work is not marked supported.

---

## Industries

| Industry | Work | Core capabilities | Status |
|---|---|---|---|
| Film | script, assets, storyboard, shots, video, review | GPU workflows, recovery, media | ✅ Director |
| Design | references, style, versions, batch images | visual consistency, design app links | 🚧 Pack |
| Industrial | drawings, BOM, device data, QA | read-only sandbox, OT isolation, approvals | 📋 Pack |
| Finance | reports, research, risk, compliance | permissions, audit, human review, data residency | 📋 Pack |
| Office | docs, sheets, mail, meetings | Office connectors, templates | 📋 Pack |
| Research | papers, data, experiments, reports | citations, long context, reproducibility | 📋 Pack |

---

## Architecture

```
Qt 6 / C++20 Desktop
├─ projects / assets / storyboards / shots / queue / media
├─ local director harness (user LLM profile)
├─ Provider Adapters
│  ├─ H3 JSON media
│  ├─ ComfyUI
│  ├─ OpenAI-compatible images
│  ├─ Wan3 / Seedance video
│  ├─ Ollama / LM Studio
│  └─ custom routes
├─ local storage
│  ├─ SQLite: projects/history/media/jobs/canvases/settings
│  ├─ media files / exports
│  └─ Windows DPAPI credentials
└─ static distribution
   ├─ full installer / compact updater
   └─ GitHub + jsDelivr + chunked SHA-256
```

More:

- [Architecture](docs/ARCHITECTURE.en.md)
- [BYOK](docs/BYOK.en.md)
- [Building](docs/BUILDING.en.md)
- [Roadmap](docs/ROADMAP.md)

---

## Who it is for

- independent directors, writers, storyboard artists
- small studios that need shared assets and flexible models
- ComfyUI users who want a director layer and task management
- local-model users who prefer Ollama / LM Studio
- design and industrial teams that need local, auditable tooling
- finance and public-sector teams that need data residency and approvals
- open-source contributors extending providers, workflows, skills, and packs

---

## Quick start

Download from [Releases](https://github.com/inkcool1017-lab/fbw-x-director/releases):

| Package | Size | Use |
|---|---|---|
| `FBW-X-Director-0.14.0-Setup.exe` | ~257 MB | fresh install |
| `FBW-X-Director-0.14.0-Online-Update.exe` | ~31 MB | update existing 0.13.x/0.14.x |

Current version: **0.14.0**.

### H3 image

1. Director → archive or workspace header **Model routes**
2. Add route, protocol `json-media`
3. Enter your ZZDH URL, API key, model `minimax-h3-image`
4. Select `local:<route-id>` in the media directory

### ComfyUI

1. Start ComfyUI at `http://127.0.0.1:8188`
2. Model routes → add → protocol `comfyui`
3. Paste workflow JSON and bindings:

```json
{
  "prompt": "6.inputs.text",
  "width": "5.inputs.width",
  "height": "5.inputs.height",
  "seed": "3.inputs.seed"
}
```

4. Test connection, save, generate

### Local LLM

- Ollama: `ollama serve`, protocol `ollama`, `http://127.0.0.1:11434`
- LM Studio: protocol `lmstudio`, usually `http://127.0.0.1:1234`
- No API key required

### Video BYOK

1. Model routes → add
2. Output: `video`
3. Protocol: `wan3`, `seedance`, or `json-media`
4. Enter base URL, model, API key
5. Select the video route in a shot task

---

## Build from source

Requirements:

- Windows 10 / 11 x64
- Visual Studio 2022 (MSVC C++20)
- Qt 6.8 (Core / Gui / Widgets / Network / OpenGL / Sql / Multimedia)
- CMake 3.21+, Ninja
- ffmpeg / ffprobe (bundled in release)

```powershell
cmake -S src -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.0/msvc2022_64"

cmake --build build --config Release
```

See [docs/BUILDING.en.md](docs/BUILDING.en.md).

---

## Quality

0.14.0:

- native self-test: **635 passed, 0 failed**
- updater test: **55 passed, 0 failed**
- BYOK video mock: submit, poll, download, failure, resume
- full and compact packages published
- legacy signed channel unchanged
- clean install, uninstall, offline startup verified

---

## Status

- version: **0.14.0**
- direction: local-first general Agent OS + Director flagship
- legacy: 0.12.x login version still independently served
- next: 0.15 Agent Core, audio/editing, industry packs

See [docs/ROADMAP.md](docs/ROADMAP.md).

---

## Legacy channel

The 0.12.x login version remains served:

- installers, online package, server, license, cloud functions, signing key preserved
- old clients keep `/api/desktop/updates/windows-x64`
- new clients use the jsDelivr static channel
- channels are independent

See [docs/LEGACY-CHANNEL.md](docs/LEGACY-CHANNEL.md).

---

## Security

- API keys local only, Windows DPAPI
- not written to logs, project files, or exports
- no telemetry
- provider requests go directly to user routes
- HTTPS + SHA-256 updates

See [SECURITY.en.md](SECURITY.en.md).

---

## License

[AGPL-3.0](LICENSE).

---

## Contributing

- [CONTRIBUTING.en.md](CONTRIBUTING.en.md)
- [CHANGELOG.en.md](CHANGELOG.en.md)
- [SECURITY.en.md](SECURITY.en.md)
- [docs/](docs/)
- [Releases](https://github.com/inkcool1017-lab/fbw-x-director/releases)
