# Changelog

[中文](CHANGELOG.md) | English

## 0.25.0

- **Text-to-DAG Natural Language Workflow Compiler**: compile plain-language production briefs into executable multi-branch 2D DAGs (live LLM + `<2ms` deterministic rule engine).
- **Pixel-Level Hard QC & Live VLM Visual Audit**: real `QImage` black/corrupt-frame detection + OpenAI-compatible Vision consistency review with automatic `repair_prompt_hint` escalation.
- **Playable FFmpeg Rough-Cut MP4 & Timecode Surgical Rerun**: `edit_assemble` renders real playable MP4s with `timeline_lineage`; `patchNodeByTimecode` reverse-locates and re-renders the exact upstream node for any problem timecode while preserving upstream caches.
- **Chosen / Rejected Preference Self-Evolution Loop**: one-click accept/avoid feedback in Workflow Studio automatically compiled into future workflow briefs.
- **Zero-Config LAN GPU Cluster Discovery**: UDP `:18901` broadcast beacon in `deploy/fbwx-worker/worker_server.py` + `QUdpSocket` scanner in `EngineDiscovery`.
- **Verification**: **660 / 660** native self-tests PASS; **121 / 121** multi-resolution UI smoke checks PASS.

## 0.20.0

- Wave-parallel `std::async` DAG execution with cooperative cancellation and live canvas updates.
- Project/daily Budget Guardrails with automatic downgrade to non-online local/LAN compute.
- Visual DAG Node Editor & custom team SOP template saving.
- Cross-project Style DNA Memory Bank (`MemoryBank`) and native JSON-RPC 2.0 MCP tool bus (`McpBridge`, stdio + http).
- Zero-dependency Python Studio GPU Worker (`deploy/fbwx-worker/`).

## 0.16.0

- Interactive 2D visual DAG canvas with serpentine multi-band layout, dual-layer QC self-healing, real DAG execution bridge, draft/final dual-tier caching, and frameless UI chrome audit fixes.

## 0.15.0

- Tri-topology hybrid compute fabric (online / local / remote server), EWMA latency telemetry & circuit-breaker fallback, hardware/engine auto-discovery, 60-second onboarding, Industry Packs, audio BYOK, zero-secret team bundles, Obsidian Studio UI overhaul, and Usage & Cost Analytics panel.

## 0.14.0

- BYOK video (Wan3 / Seedance / json-media): submit, poll, download, task recovery.
- Workspace top-bar model provider entry, installer uninstall retry, and zero-cloud GitHub + jsDelivr static updates.

## 0.13.1

- Added project deletion: cleans up projects, history, media, tasks, canvases, and media files.
- Added "Delete Current Project" to the project dropdown menu, with confirmation.
- Added local tests for project deletion.
- Native self-tests passed (632 items); updater passed (55 items).

## 0.13.0

- First local-first BYOK build.
- Skips login on launch; local identity goes straight into the workspace.
- Local Provider Registry, DPAPI keys, default routes, and settings UI.
- H3 direct image connection: submit, download, and local media library.
- ComfyUI workflow binding, `/prompt`, `/history`, `/view`, `/system_stats`.
- Ollama / LM Studio local LLM and model discovery.
- User LLM profile injected into the local harness.
- `fbwx-update/2` unsigned static manifest; retains legacy signed update compatibility.
- System-level skill execution.
- Legacy login-based version remains as an independent service — not replaced, not removed.

## 0.12.21

- Fixed issue where H3 long prompts were rejected by the provider.
- Automatic reconnection on transient interruption of the local runner.
- Local media directory fallback.
- Final stable release of the legacy login-based version.