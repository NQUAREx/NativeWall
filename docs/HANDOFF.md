# Handoff / work log

Keep this file current. Whoever (human, Claude, Codex) stops working updates it before the last commit.

## Current state (2026-12-13)

- Engine works: shader (HLSL) and DLL wallpapers, hot reload, settings window, tray, pause on
  covered desktop / lock / display off / battery / battery saver, integrated GPU only, EcoQoS.
- Bundled wallpapers: `matrix` (DLL), `aurora` (shader).
- Repository and CI set up: `build.yml` builds on every push/PR, tags `v*` publish a Release.
- Build scripts find MSVC via vswhere (`find-msvc.bat`) instead of a hard-coded Build Tools path.
- Released: v1.0.0. Agents commit + push every finished change to `main` and run `release.ps1` for
  user-facing changes (rules in `AGENTS.md`).

## Next steps / ideas

- (none recorded yet — add here)

## Decisions and gotchas

- Build outputs are not in git; get binaries from the CI artifact or a Release.
- `install.ps1` copies `build-wallpaper.bat` + `find-msvc.bat` so users can build DLL wallpapers
  from the installed folder.
