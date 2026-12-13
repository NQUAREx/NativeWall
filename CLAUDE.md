@AGENTS.md

## Claude Code specifics

- Shared project rules are in `AGENTS.md` (imported above); state of the work is in `docs/HANDOFF.md`.
- Shell on the dev machine is Windows; run the build with `cmd /c build.bat` from the repo root.
- The owner has standing approval for the "commit, push and release right away" workflow in `AGENTS.md`:
  commit to `main`, `git push`, and run `.\release.ps1` without asking first. This applies to this
  repository only. The same standing approval covers installing each new release on the owner's PC
  with `install.ps1` (run it via the Terminal panel's `run_in_terminal`, so it isn't virtualized).
- Do not use Claude's auto-memory for anything about this project; write it to `AGENTS.md`, this file or
  `docs/HANDOFF.md` instead (see "Where project knowledge lives" in `AGENTS.md`).
- In GitHub issues and PRs, mention `@claude` to have the Claude GitHub Action work on it
  (`.github/workflows/claude.yml`; needs the `CLAUDE_CODE_OAUTH_TOKEN` or `ANTHROPIC_API_KEY` repo secret).
