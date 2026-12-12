# Contributing Guide

[中文](CONTRIBUTING.md) | English

## Before You Start

- Use Windows 10/11 + Visual Studio 2022 + Qt 6.8.
- Read `docs/ARCHITECTURE.md` and `docs/BYOK.md` first.
- Do not commit any real API keys, tokens, accounts, private endpoints, or installers.

## Development Workflow

1. Fork the repository and create a branch from `main`.
2. Keep changes local; avoid mixing unrelated formatting into commits.
3. Run build and tests:

```powershell
cmake -S src -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=<Qt>
cmake --build build --config Release
"build/FBW-X Director.exe" --self-test --data <temp-dir> --report self-test.json
"build/FBW-X Director.exe" --updater-test --data <temp-dir> --report updater.json
```

4. Verify with real workflows:

- Launch without login
- Create, switch, and delete projects
- Configure a local route and generate
- Updater check

5. PR description should include: changes made, affected modules, test results, and screenshots (if UI changed).

## Code Conventions

- Qt/C++20; follow the existing file structure.
- Error messages in Chinese and actionable.
- Do not decrypt or print user keys.
- Adding a new Provider protocol requires all of the following:
  - Protocol constants
  - Request/response mapping
  - Error mapping
  - At least one offline mock test

## Issues

Please provide:

- Version number (visible in the window title)
- Windows version
- Route type (do not paste keys)
- Task ID or error receipt
- Steps to reproduce