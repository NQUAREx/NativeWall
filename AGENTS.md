# AGENTS.md — NativeWall

Instructions for AI coding agents (Codex, Claude Code, others). Human docs are in `README.md` (Russian).
`CLAUDE.md` imports this file, so keep the shared rules here.

## What this is

NativeWall: a native live-wallpaper engine for Windows 10/11. Two programs:

- **Engine** `NativeWall.exe`: plain Win32 + Direct3D 11 + Direct2D C++17, no frameworks. Tray icon,
  rendering, power handling. It always renders on the most power-efficient GPU (the integrated one) and
  pauses whenever the desktop is not visible. Wallpapers live in `wallpapers\<id>\` and are hot-reloaded.
- **Settings window** `settings\NativeWall.Settings.exe`: C# / .NET 10 / WinUI 3 (Windows App SDK,
  self-contained, unpackaged). The owner asked for the most native Windows 11 UI, so all UI is WinUI 3.
  The engine starts it on demand (tray click, Start menu) and it exits when closed, so the ~130 MB WinUI
  process never sits in the background.

They talk via `WM_COPYDATA` to the engine's hidden window (class `NativeWallCtl`); the protocol is the
`kCmd*` / `kUiState` enum in `src/app.h`, mirrored in `settings/Core/Engine.cs`. Both read/write the
same `%APPDATA%\NativeWall\settings.ini` (UTF-16, Get/WritePrivateProfileString); after writing, the
settings window sends a command (`kCmdReload`, `kCmdGeneral`, `kCmdActivate`) and the engine pushes its
state back.

## Where project knowledge lives (mandatory)

All rules, decisions, preferences and state for this project are stored **only in this repository**:
shared rules in `AGENTS.md`, Claude-only notes in `CLAUDE.md`, current state in `docs/HANDOFF.md`.
Never put anything about this project into an agent's global/user memory or global settings
(e.g. `~/.claude/...` memory or settings, `~/.codex/...`, ChatGPT/Claude account memory). The owner works
with different agents and accounts, and only the repository travels between them. When the owner gives a
new rule or preference for this project, write it here and commit it.

## GitHub

- Repository: https://github.com/NQUAREx/NativeWall (public, default branch `main`).
- `gh` CLI is used for GitHub (runs, releases). On the owner's Windows machine it may not be on PATH in
  older shells: `%LOCALAPPDATA%\Microsoft\WinGet\Links\gh.exe`.

## Layout

| Path | What |
|---|---|
| `src/main.cpp` | Engine: settings/INI, desktop embedding (WorkerW), wallpaper loading (HLSL shader or DLL plugin), GPU, render loop, occlusion detection, tray, power/lock handling, IPC with the settings window. Sections are marked `// ==== name`. |
| `src/app.h` | Engine types (`Param`, `WallpaperInfo`, `General`) and the settings-window IPC protocol. |
| `settings/` | Settings window, C# WinUI 3 (`NativeWall.Settings.csproj`). `Core/` — IPC (`Engine.cs`), INI + `wallpaper.ini` parsing (`Store.cs`), shared state; `Pages/` — Wallpapers, Params (one card per `[Params]` entry, editors in `ParamEditor.cs`), General. |
| `find-dotnet.bat` | Locates a .NET 10+ SDK (`NW_DOTNET`, PATH, standard folders, `%PUBLIC%\QuietFix\dotnet` on the owner's PC). |
| `sdk/nativewall.h` | Public C ABI for DLL wallpapers (`NwCreate` / `NwRender` / `NwDestroy`). `NW_API_VERSION` = 1. |
| `wallpapers/matrix/` | DLL wallpaper example (Matrix rain, Direct2D). |
| `wallpapers/aurora/` | Shader wallpaper example (`main.hlsl`, Shadertoy-style `mainImage`). |
| `res/` | Icon (`make-icon.ps1` generates `app.ico`) and version resource `app.rc`. |
| `build.bat` | Builds `bin\NativeWall.exe`, `bin\settings\` (`dotnet publish`) and `wallpapers\matrix\matrix.dll`. |
| `build-wallpaper.bat <dir>` | Builds one DLL wallpaper. |
| `find-msvc.bat` | Locates MSVC via vswhere; used by both build scripts. |
| `release.ps1` | Publishes a new version: bumps `res/app.rc`, commits, tags `v*`, pushes. |
| `install.ps1` | Per-user install to `%LOCALAPPDATA%\Programs\NativeWall` (Start menu, uninstall entry, autostart). |
| `docs/HANDOFF.md` | **Running work log: current state, open tasks, decisions.** |

## Build and check

Windows only; needs Visual Studio 2017+ or Build Tools with the C++ workload, and a .NET 10 SDK for the
settings window (the owner's PC has a portable one in `C:\Users\Public\QuietFix\dotnet`, found by
`find-dotnet.bat`). NuGet packages (Windows App SDK) are restored from nuget.org on first build.
For a dev run, copy `wallpapers\` into `bin\` (the engine looks for `wallpapers\` next to the exe).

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
- Keep the engine dependency-free: Win32, D3D11, D2D, DirectWrite, DXGI, d3dcompiler only. Static CRT (`/MT`).
  Frameworks belong only in the settings window (`settings/`, WinUI 3), never in the engine.
- Settings UI: use native WinUI 3 controls and theme resources (cards via `CardStyle`, `ToggleSwitch`,
  `ColorPicker`, `NumberBox`, `InfoBar`, `ContentDialog`), Russian strings. Reference only the Windows
  App SDK component packages (`WinUI`, `Foundation`, `Runtime`): the `Microsoft.WindowsAppSDK`
  metapackage pulls ~60 MB of AI/ML DLLs.
- Do not break the plugin ABI in `sdk/nativewall.h`. If a change is unavoidable, bump `NW_API_VERSION`
  and keep loading older plugins, or reject them with a clear log message.
- Source files are UTF-8; user-facing strings are in Russian. `wallpaper.ini` is UTF-8 (BOM optional).
- `.bat`/`.ps1` files use CRLF (enforced by `.gitattributes`).
- Build outputs (`bin/`, `obj/`, `settings/bin/`, `settings/obj/`, `wallpapers/*/*.dll`) are not committed; CI builds them.
- Commit messages: short imperative summary line, English or Russian.
- Commit and push after every finished change; see the workflow below.

## Workflow: commit, push and release right away (mandatory)

The owner wants every finished change on GitHub immediately. Do not wait to be asked, do not leave work
uncommitted or unpushed, and do not ask "should I commit/push?".

1. **Start:** `git pull --rebase` on `main`, then read `docs/HANDOFF.md` (what is done, what is next).
2. **Each finished change** (one logical step that builds):
   - `build.bat` must end with `OK`. Never commit or push a broken build.
   - Update `docs/HANDOFF.md` if state, next steps or decisions changed.
   - Commit to `main` with a clear message and `git push` immediately. No feature branches or PRs
     unless the owner asks for them.
3. **New version:** if the change touches what users get (`src/`, `sdk/`, `wallpapers/`, `res/`,
   `install.ps1`, build scripts), publish a release right after pushing:
   ```powershell
   .\release.ps1          # patch: fixes and small improvements (1.0.0 -> 1.0.1)
   .\release.ps1 -Minor   # new features, new wallpapers, new settings (1.0.1 -> 1.1.0)
   .\release.ps1 -Major   # breaking plugin ABI / settings format (1.1.0 -> 2.0.0)
   ```
   It bumps the version in `res/app.rc`, commits, tags `v<version>` and pushes. CI then builds and
   publishes the GitHub Release with `NativeWall.zip`. Changes only to docs, agent files or CI do not
   need a release.
   **Then install it on the owner's PC right away** (standing request, do not ask): rebuild so `bin\`
   carries the bumped version (`build.bat` after `release.ps1`), then run `install.ps1` from the repo root.
   It stops the running engine, copies the new files to `%LOCALAPPDATA%\Programs\NativeWall`, keeps
   `%APPDATA%\NativeWall` settings and starts the engine again. Check the installed `NativeWall.exe`
   version afterwards. From a sandboxed/virtualized agent shell, run it in the owner's real terminal so
   the files and HKCU keys land in the real profile.
4. **Check CI:** `gh run list -L 3` (or `gh run watch`). If the build or release fails, fix it and push
   again before doing anything else.
5. **Before you stop:** working tree clean, everything pushed, `docs/HANDOFF.md` current. Tell the
   owner what was pushed, which version was released (with the release link) and that it is installed.

If a push is rejected because `main` moved, `git pull --rebase`, rebuild, then push. Never force-push
`main` and never delete or move published tags.
