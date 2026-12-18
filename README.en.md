# FBW-X OS

[中文](README.md) | **English**

**Local-First Frontier General Multimodal Agent OS**

<p align="center">
  <img src="docs/assets/showcase/workflow-dag-complete.png" alt="FBW-X OS v0.25.0 — 2D Visual DAG Workflow & Dual-Layer QC Studio" width="920" />
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3da639" alt="AGPL-3.0" /></a>
  <img src="https://img.shields.io/badge/version-v0.25.0-7c5cff" alt="v0.25.0" />
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6.8-41CD52" alt="Qt 6.8" />
  <img src="https://img.shields.io/badge/Windows-10%2F11%20x64-0078D6" alt="Windows" />
  <img src="https://img.shields.io/badge/tests-660%20native%20%2B%20121%20UI%20PASS-2fb886" alt="Tests Pass" />
  <img src="https://img.shields.io/badge/compute-Online%20%2B%20Local%20%2B%20LAN%20GPU-ff6b9d" alt="Hybrid Compute" />
  <img src="https://img.shields.io/badge/cloud-zero--lock--in-333" alt="Zero Cloud Lock-in" />
</p>

FBW-X OS is not another chat wrapper or single-purpose cloud generator.

Built in **native C++20 / Qt 6.8**, it is a **local-first, tri-topology hybrid compute, auditable, self-evolving company-wide multimodal Agent OS**. We intentionally stress-tested the core OS on the hardest multimodal pipeline — **Director (end-to-end AIGC video production)** — so the exact same **DAG engine, dual-layer QC, preference DNA, native MCP bus, and budget guardrails** seamlessly power **Product, AIGC Design, Video, Marketing/PR, and Operations** across an entire organization.

---

## Beyond a Director Workbench: One OS Across 5 Company Roles

| Department / Role | Repetitive Bottleneck | Shared FBW-X OS v0.25.0 Capabilities |
|---|---|---|
| **Product** | Turning PRDs & competitor briefs into consistent positioning specs | `llm_step` + Research Pack: structured selling-point extraction as single source of truth |
| **AIGC Design** | Batch key-visuals, multi-ratio adaptation, manual bad-frame filtering | Design Pack + local ComfyUI/H3 drafts + Pixel/VLM QC + Studio Style DNA |
| **Video (Flagship)** | Copy-pasting across 5+ tools, burning cloud budget on drafts, full reruns for 2s fixes | Director Pack + Tri-Mode Compute + Wave Parallelism + FFmpeg Rough-Cut + **Timecode Surgical Patch** |
| **Marketing / PR** | Manually rewriting one launch into multi-platform posts, scripts & A/B ad variants | **Text-to-DAG parallel branches** deriving multi-channel assets from one brief + Preference Loop |
| **Operations** | Manual spreadsheet updates, opaque API spend, risky API-key sharing | **Native MCP Bus (stdio/http)** syncing internal trackers + Hard Budget Guardrails + Zero-Secret Team Bundles |

---

## Real Software Showcase (v0.25.0)

> Every screenshot below is captured live from the native Windows **FBW-X OS v0.25.0** binary (`1440×940`, Obsidian Studio theme) — zero mockups.

### 1. Signature 3D OpenGL Archive Home (Zero-Login Launch)
<p align="center">
  <img src="docs/assets/showcase/home-3d-archive.png" alt="FBW-X OS v0.25.0 3D Archive Home" width="880" />
</p>

### 2. Obsidian Studio Director Workbench & Tri-Topology Compute Rail
<p align="center">
  <img src="docs/assets/showcase/workspace-director.png" alt="FBW-X OS v0.25.0 Director Workspace" width="880" />
</p>

### 3. ✨ Text-to-DAG Natural Language Workflow Compiler & 2D Canvas
Type one plain-language brief — FBW-X compiles it into an executable **8-node parallel diamond-branch 2D DAG** with local draft branches, human approval gates, parallel video/audio synthesis, and FFmpeg rough-cut assembly.
<p align="center">
  <img src="docs/assets/showcase/workflow-ai-dag.png" alt="FBW-X OS v0.25.0 Text-to-DAG Compiler" width="880" />
</p>

### 4. Wave-Parallel Execution, Dual-Layer QC & 👍/👎 Preference Loop
Independent DAG branches execute concurrently (`wave x2`); each node displays live **Hard Technical QC + Semantic VLM QC** telemetry and one-click **Chosen / Rejected** feedback that continuously improves future runs.
<p align="center">
  <img src="docs/assets/showcase/workflow-dag-complete.png" alt="FBW-X OS v0.25.0 Concurrent DAG Run & QC HUD" width="880" />
</p>

### 5. Usage & Cost Analytics + Budget Guardrails
Real-time aggregation across Online BYOK micro-billing receipts, free local GPU engines, private LAN workers, and SHA-256 cache savings, with automatic **project/daily budget circuit-breakers** that downgrade to non-online local/LAN compute and export UTF-8 BOM CSV reports.
<p align="center">
  <img src="docs/assets/showcase/usage-budget-guardrail.png" alt="FBW-X OS v0.25.0 Usage Analytics & Budget Guardrail" width="880" />
</p>

---

## Six Core Frontier Subsystems

1. **Tri-Topology Hybrid Compute + Zero-Config LAN GPU Discovery** ([`src/local-provider.h`](src/local-provider.h), [`src/engine-discovery.h`](src/engine-discovery.h), [`deploy/fbwx-worker/`](deploy/fbwx-worker/))
   - Unifies **Online BYOK APIs** (OpenAI-compatible, Anthropic, DeepSeek, H3, Wan3, Seedance, audio), **Local Free Engines** (Ollama, LM Studio, Strata, ComfyUI, Tela H3, bundled FFmpeg), and **Studio LAN GPU Workers** (`worker_server.py` with UDP `:18901` zero-config discovery beacon + `nvidia-smi` VRAM/queue telemetry).
   - Built-in EWMA latency telemetry, 3-strike circuit breaker, and cycle-safe fallback routing.

2. **Text-to-DAG Compiler + Wave-Parallel DAG & Timecode Lineage** ([`src/workflow-engine.h`](src/workflow-engine.h), [`src/workflow-studio.h`](src/workflow-studio.h))
   - Dual-engine natural language compiler (live LLM + `<2ms` deterministic rule compiler), Kahn topological validation, `std::async` wave parallelism, cooperative cancellation, dual-tier (`draft` / `final`) SHA-256 caching, and visual node editing.
   - **Timecode-to-Node Surgical Rerun (`patchNodeByTimecode`)**: pass any rough-cut timecode (e.g. `00:02.0`) and director note to reverse-locate the exact upstream node via `timeline_lineage` and re-render only that branch while keeping all other upstream caches intact.

3. **Pixel-Level Hard QC + Live VLM Visual Audit + FFmpeg Playable MP4** ([`src/production-quality.h`](src/production-quality.h))
   - Real `QImage` pixel analysis catches black frames, corrupt images, and low-contrast collapses; live OpenAI-compatible Vision QC audits consistency and generates actionable `repair_prompt_hint` for automatic fallback escalation.
   - `edit_assemble` invokes bundled `ffmpeg.exe` to render real playable `.mp4` rough cuts with embedded `timeline_lineage`.

4. **Chosen / Rejected Preference Self-Evolution Memory Bank** ([`src/memory-bank.h`](src/memory-bank.h))
   - Auto-captures high-scoring (`QC ≥ 0.85`) recipes as studio Style DNA; one-click **👍 Accept / 👎 Avoid** buttons record positive and negative constraints automatically compiled into subsequent workflow briefs.

5. **Native JSON-RPC 2.0 MCP Tool Bus & Industry Pack Sandbox** ([`src/mcp-bridge.h`](src/mcp-bridge.h), [`src/pack-registry.h`](src/pack-registry.h), [`src/team-bundle.h`](src/team-bundle.h))
   - Native C++ MCP client supporting `stdio` subprocesses and `http` servers as first-class `mcp_tool` DAG nodes, governed by Pack permissions.
   - Zero-secret `.fbwx-team.json` bundles align an entire studio's compute topology, packs, and SOP templates in minutes without ever exporting API keys.

6. **Budget Guardrails & Usage Analytics** ([`src/usage-analytics.h`](src/usage-analytics.h), [`src/billing.h`](src/billing.h))
   - Micro-unit online billing ledger reconciliation + local/cache savings tracking + automatic hard downgrade to non-online providers on budget breach.

---

## Real Workstation & Studio Quick Start

### Solo Workstation (Windows 10/11 + NVIDIA GPU)
1. Launch `FBW-X Director.exe` (no login required).
2. Click **Quick Onboarding (快速向导)** to auto-detect local NVIDIA VRAM, bundled `ffmpeg.exe`, Ollama, LM Studio, ComfyUI, and Tela H3.
3. Optionally add online BYOK keys (encrypted locally with Windows DPAPI).
4. Open **Workflow Studio**, type a natural-language brief into the glowing **AI Text-to-DAG** bar, and click **Run** (start in `Draft / Local-First` tier, then switch to `Final` after human gate approval).

### Studio LAN GPU Cluster
On any workstation with an NVIDIA GPU (Python 3.10+, zero third-party pip packages required):

```powershell
cd deploy/fbwx-worker
.\start-worker.ps1 -Name "studio-rtx4090-01" -Port 18900 -Token "your-lan-token"
```

Clients on the same LAN automatically discover the GPU worker via UDP `:18901` with live free VRAM and queue depth.

---

## Build & Verified Test Suite

Requirements: Windows 10/11 x64, Visual Studio 2022 (MSVC C++20), Qt 6.8, CMake 3.24+, Ninja, WebView2 SDK `1.0.2903.40`.

```powershell
cmake -S src -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/msvc2022_64" `
  -DFBWX_WEBVIEW2_DIR="C:/path/to/webview2-1.0.2903.40"

cmake --build build --target FBWDirector
```

Verified on **v0.25.0**:
- **Native Engine & Integration Self-Tests (`--self-test`)**: **660 / 660 PASS** (0 external network leaks).
- **Native QWidget Multi-Resolution UI Smoke Tests (`--smoke-test`)**: **121 / 121 PASS** across `1024×700`, `1440×940`, and `1920×1080`.

---

## Documentation & License

- [Architecture (v0.25.0)](docs/ARCHITECTURE.md) · [Roadmap](docs/ROADMAP.md) · [BYOK Guide](docs/BYOK.en.md) · [Build Guide](docs/BUILDING.en.md) · [Changelog](CHANGELOG.en.md) · [Security](SECURITY.en.md) · [Legacy Channel](docs/LEGACY-CHANNEL.md)
- Licensed under **[AGPL-3.0](LICENSE)**.
