# Changelog

[中文](CHANGELOG.md) | English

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