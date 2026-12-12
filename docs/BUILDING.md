# 构建

[中文](BUILDING.md) | [English](BUILDING.en.md)

## 目标环境

- Windows 10 / 11 x64
- Visual Studio 2022（MSVC C++20）
- Qt 6.8（Core / Gui / Widgets / Network / OpenGL / OpenGLWidgets / Sql / Multimedia / Svg / Concurrent）
- CMake 3.21+
- Ninja

## 目录约定

源码入口是 `src/CMakeLists.txt`，因此配置时把源目录设为 `src`：

```powershell
cmake -S src -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.0/msvc2022_64" `
  -DFBWX_APP_ICON="C:/path/app-icon.ico"
```

Qt 路径换成自己的安装位置。

## 编译

```powershell
cmake --build build --config Release
```

产物：

```
build/FBW-X Director.exe
build/bin/tools/FBX-Updater.exe
build/FBWX-Install.exe
```

## 运行时依赖

发布包包含：

- Qt 运行库与插件
- `tools/ffmpeg.exe`、`fbx-updater`
- `private/director.pack`
- `runtime/harness`（本地导演运行时）

源码构建不会自动生成这些目录；启动前需要把对应的运行资源放到应用根目录，或使用官方安装包做增量替换。

## 测试

```powershell
"build/FBW-X Director.exe" --self-test --data <临时目录> --report self-test.json --report-dir reports
"build/FBW-X Director.exe" --updater-test --data <临时目录> --report updater.json --report-dir reports
```

当前基线：

- 原生自测 **632** 项
- 更新器测试 **55** 项

## 打包

安装包由 NSIS 生成，需要：

- NSIS 3.13 x64（含 `lzma_solid-amd64-unicode` stub）
- 已验证 payload 与 `acceptance-final-bom.json`
- 应用图标与版本资源

仓库不包含厂商签名证书、更新私钥或发布流水线。

## 常见问题

**启动提示缺少 Qt platform plugin**

把 Qt 的 `platforms/` 目录放在应用根目录同级，或设置正确的 `QT_PLUGIN_PATH`。

**没有 ffmpeg**

媒体导出、抽帧和音轨处理会失败；把 `ffmpeg.exe` 放到 `tools/`。

**ComfyUI 连接失败**

确认 `http://127.0.0.1:8188/system_stats` 可以访问，并允许应用访问 localhost。

**本地 LLM 不出现**

确认线路输出类型为 `chat`，协议为 `ollama` / `lmstudio` / `openai-chat`，然后重新打开设置页。

