# FBW-X OS Architecture (v0.25.0)

FBW-X OS is a local-first, native C++20 / Qt 6.8 general multimodal Agent OS. **Director** (film & short-drama workbench) is its flagship vertical pack, while its 2D DAG engine, native MCP bus, and pluggable Pack architecture extend to commercial design, research, and office workflows.

## Six Core Layers

1. **Tri-Topology Hybrid Compute Fabric & LAN GPU Discovery** — `src/local-provider.*`, `src/engine-discovery.*`, `src/local-media-adapter.*`, `deploy/fbwx-worker/`
   - Unifies **Online BYOK APIs (`online`)**, **Local Free Engines (`local`: Ollama / LM Studio / Strata / ComfyUI / Tela H3)**, and **Studio LAN GPU Cluster Workers (`remote_server`)**.
   - **Zero-Config UDP `:18901` Discovery Beacon**: running `deploy/fbwx-worker/worker_server.py` on any LAN GPU machine advertises live node address, free NVIDIA VRAM, and queue depth.
   - EWMA latency telemetry, 3-strike circuit breaker, cycle-safe fallback routing, Windows DPAPI credential storage, and zero-secret team bundles.

2. **Text-to-DAG Compiler, Wave-Parallel Execution & Timecode Lineage** — `src/workflow-engine.*`, `src/workflow-studio.*`
   - `compileNaturalLanguageWorkflow`: dual-engine (live LLM + `<2ms` deterministic rule engine) compiler turning natural-language briefs into executable `fbwx-workflow/1` DAGs.
   - Kahn topological validation, `std::async` multi-threaded wave parallelism, cooperative cancellation, and dual-tier (`draft` / `final`) SHA-256 caching.
   - `patchNodeByTimecode`: reverse-maps any problem rough-cut timecode through `timeline_lineage` to rerun only the responsible upstream node while preserving upstream caches.

3. **Pixel-Level Hard QC + Live VLM Audit + FFmpeg Playable MP4** — `src/production-quality.*`
   - `analyzeImagePixels` detects black frames, corrupt images, and low-contrast collapses; `invokeLiveVlmQc` runs live Vision consistency checks and produces `repair_prompt_hint` for automatic fallback escalation.
   - `assemblePlayableMp4` invokes bundled `tools/ffmpeg.exe` to assemble real playable rough-cut MP4 files with `timeline_lineage`.

4. **Preference Self-Evolution Memory Bank & Native MCP Tool Bus** — `src/memory-bank.*`, `src/mcp-bridge.*`, `src/pack-registry.*`, `src/team-bundle.*`, `src/team-center-dialog.*`
   - Auto-captures high-QC (`>= 0.85`) winning recipes as Style DNA; one-click **Chosen / Rejected** buttons record positive and negative constraints automatically injected via `compilePromptWithPreferences`.
   - Native JSON-RPC 2.0 MCP Client (`stdio` + `http`) exposed as first-class `mcp_tool` DAG nodes under Pack capability sandboxes.

5. **Budget Guardrails & Usage Analytics** — `src/usage-analytics.*`, `src/billing.*`
   - Reconciles online micro-unit billing receipts, local/LAN execution counts, and cache savings; enforces project/daily spending guardrails by automatically downgrading to non-online providers.

6. **Obsidian Studio Native UI** — `src/theme.*`, `src/frame.*`, `src/dialog-frame.*`, `src/archive.*`, `src/window.*`
   - Signature 3D OpenGL purple-column Archive home, unified 56px frameless chrome with `WM_NCHITTEST` interactive bypass, verified across **660/660** native self-tests and **121/121** multi-resolution UI smoke checks.
