# Handoff / work log

Keep this file current. Whoever (human, Claude, Codex) stops working updates it before the last commit.

## Current state (2026-12-13)

- Engine works: shader (HLSL) and DLL wallpapers, hot reload, tray, pause on covered desktop / lock /
  display off / battery / battery saver, integrated GPU only, EcoQoS.
- **Settings window rewritten in WinUI 3** (owner's request: "most native Windows 11 UI"). The old Win32
  `src/gui.cpp` is gone; the UI is now `settings/` (C# .NET 10, Windows App SDK 2.7.2, self-contained,
  unpackaged), published to `bin\settings\`. Pages: Обои / Параметры обоев / Общие, status `InfoBar` with
  pause button, Mica, `TitleBar`. Engine and window talk over `WM_COPYDATA` (protocol in `src/app.h`).
  Tray menu is the Win32 menu with dark mode enabled via uxtheme ordinals 135/136; uninstall prompts are
  `TaskDialog`.
- Checked on the owner's PC: build OK, window opens, IPC (activate, reload, apply params, general flags,
  pause, /exit closes both processes), single instance. Engine ~33 MB, settings window ~130 MB only while open.
- Bundled wallpapers: `matrix` (DLL), `aurora` (shader).
- 2026-12-14: parameter descriptions (`[Help]` section of `wallpaper.ini`, shown as card tooltips), user
  presets on the Params page ("Мои пресеты", `%APPDATA%\NativeWall\presets\<id>.json`, any wallpaper),
  Matrix drop stops (`Stillness`, `StillTime`, `MoveEase`) and a built-in preset «Затишье» (drops mostly
  stand, a few move now and then). Built OK; not yet checked visually on the desktop.
- 2026-12-14: Matrix intro: on the first start of the engine process (e.g. Windows logon) all drops begin
  above the screen and rain in from the top instead of the screen appearing already full. Built OK; not
  yet checked visually.
- CI: `build.yml` installs .NET 10 SDK, builds everything, zips `bin\settings` too; tags `v*` publish a Release.

## Next steps / ideas

- Settings window size: ~106 MB on disk, mostly WinUI + `Microsoft.Windows.SDK.NET.dll`. Trimming /
  Native AOT could shrink it but WinUI + CsWinRT trimming needs care; not done.
- `install.ps1` only warns if .NET 10 Runtime is missing; an option is self-contained .NET (bigger zip).
- Font parameters (`Font=text|...`) could get a system font picker instead of a text box.

## Decisions and gotchas

- 2026-12-14 "parameters are lost after restart": not a code bug. Save/restore path checked (Params page
  writes every value; Matrix `PresetStore` keeps them when the preset is unchanged). The engine had been
  started from the agent's sandboxed shell, so it and its settings window wrote to the Claude app's
  virtualized `%APPDATA%`; the real engine (autostart / `install.ps1` via the real terminal) never saw
  those values. See the rule in `CLAUDE.md`.

- Build outputs are not in git; get binaries from the CI artifact or a Release.
- `install.ps1` copies `build-wallpaper.bat` + `find-msvc.bat` so users can build DLL wallpapers
  from the installed folder.
- Why two processes: WinUI 3 costs ~80–130 MB of RAM; keeping it out of the always-running engine keeps
  the "power efficiency is the product" rule.
- The engine starts the window with `STARTF_USESHOWWINDOW` + `SW_SHOWNORMAL`; without it the window
  inherited the engine's hidden/minimized show state.
- User presets are a settings-window feature (engine/plugins don't know them). Applying one writes all
  values plus `_Explicit=1` to the wallpaper's section (DLL wallpapers only); Matrix's `PresetStore`
  then keeps the values instead of loading its built-in preset's values, and deletes the key.
- Matrix stops: a stream alternates move/rest phases (`Stillness` = share of time resting, `StillTime` =
  mean rest); only streams whose head is on screen rest and the rest timer only runs there, so drops
  don't pile up at the edges; `go` eases speed 0..1 over `MoveEase` seconds.
- Matrix intro runs only once per engine process: the marker is the process env var `NW_MATRIX_STARTED`
  (the DLL is unloaded on every settings apply, so a static would reset). Later recreations (apply,
  resolution change) fill the screen at once, so tweaking settings doesn't blank the rain.
- Params page groups come from `; --- name` comment lines inside `[Params]` (parsed only by the UI).
- Apply is explicit (button / Ctrl+S), not live: each apply recreates the wallpaper (NwDestroy/NwCreate),
  and Matrix presets rewrite values on load; the page re-reads settings.ini after the engine reloads.
- A C++/WinRT variant of the UI was tried first: VS Build Tools lack the XAML C++ targets
  (`Microsoft.Windows.UI.Xaml.Cpp.targets`), so C# + `dotnet publish` was chosen (same way G-Helper was built).
