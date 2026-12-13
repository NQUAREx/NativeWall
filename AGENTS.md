# AGENTS.md — NativeWall

Instructions for AI coding agents (Codex, Claude Code, others). Human docs are in `README.md` (Russian).
`CLAUDE.md` imports this file, so keep the shared rules here.

## What this is

NativeWall: a native live-wallpaper engine for Windows 10/11. A plain Win32 + Direct3D 11 + Direct2D
C++17 program, no frameworks and no package manager. It always renders on the most power-efficient GPU
(the integrated one) and pauses whenever the desktop is not visible. Wallpapers live outside the program
in `wallpapers\<id>\` and are hot-reloaded.

## Layout

| Path | What |
|---|---|
| `src/main.cpp` | Engine: settings/INI, desktop embedding (WorkerW), wallpaper loading (HLSL shader or DLL plugin), GPU, render loop, occlusion detection, tray, power/lock handling. Sections are marked `// ==== name`. |
| `src/gui.cpp` | Settings window (pure Win32 controls), built from each wallpaper's `[Params]`. |
| `src/app.h` | Shared types (`Param`, `WallpaperInfo`, `General`) and cross-file functions. |
| `sdk/nativewall.h` | Public C ABI for DLL wallpapers (`NwCreate` / `NwRender` / `NwDestroy`). `NW_API_VERSION` = 1. |
| `wallpapers/matrix/` | DLL wallpaper example (Matrix rain, Direct2D). |
| `wallpapers/aurora/` | Shader wallpaper example (`main.hlsl`, Shadertoy-style `mainImage`). |
| `res/` | Icon (`make-icon.ps1` generates `app.ico`) and version resource `app.rc`. |
| `build.bat` | Builds `bin\NativeWall.exe` and `wallpapers\matrix\matrix.dll`. |
| `build-wallpaper.bat <dir>` | Builds one DLL wallpaper. |
| `find-msvc.bat` | Locates MSVC via vswhere; used by both build scripts. |
| `install.ps1` | Per-user install to `%LOCALAPPDATA%\Programs\NativeWall` (Start menu, uninstall entry, autostart). |
| `docs/HANDOFF.md` | **Running work log: current state, open tasks, decisions.** |

## Build and check

Windows only; needs Visual Studio 2017+ or Build Tools with the C++ workload.

```bat
build.bat
```

There are no automated tests. "Done" means: `build.bat` ends with `OK` and no new warnings at `/W3`, and
CI (`.github/workflows/build.yml`) is green. Visual behaviour can only be checked by running the exe on a
real Windows desktop; say so if you could not.

Runtime log: `%APPDATA%\NativeWall\nativewall.log`. Settings: `%APPDATA%\NativeWall\settings.ini`.
`NativeWall.exe /exit` stops a running copy.

## Rules

- Power efficiency is the product. Do not add busy loops, high-resolution timers, discrete-GPU selection,
  or work while paused. Keep the coalescable frame timer and the EcoQoS/efficiency mode.
- Keep it dependency-free: Win32, D3D11, D2D, DirectWrite, DXGI, d3dcompiler only. Static CRT (`/MT`).
- Do not break the plugin ABI in `sdk/nativewall.h`. If a change is unavoidable, bump `NW_API_VERSION`
  and keep loading older plugins, or reject them with a clear log message.
- Source files are UTF-8; user-facing strings are in Russian. `wallpaper.ini` is UTF-8 (BOM optional).
- `.bat`/`.ps1` files use CRLF (enforced by `.gitattributes`).
- Build outputs (`bin/`, `obj/`, `wallpapers/*/*.dll`) are not committed; CI builds them.
- Commit messages: short imperative summary line, English or Russian.

## Continuing work from anywhere

1. Read `docs/HANDOFF.md` first: it says what is done, what is in progress and what is next.
2. Work on a branch, open a PR; CI builds it and attaches the binaries as an artifact.
3. Before you stop, update `docs/HANDOFF.md` (state, next steps, anything you learned the hard way)
   and commit it with your change.

Releases: pushing a tag `v*` (e.g. `v1.1.0`) makes CI publish a GitHub Release with a ready-to-install zip.
Bump the version in `res/app.rc` in the same commit.
