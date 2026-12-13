@AGENTS.md

## Claude Code specifics

- Shared project rules are in `AGENTS.md` (imported above); state of the work is in `docs/HANDOFF.md`.
- Shell on the dev machine is Windows; run the build with `cmd /c build.bat` from the repo root.
- In GitHub issues and PRs, mention `@claude` to have the Claude GitHub Action work on it
  (`.github/workflows/claude.yml`; needs the `CLAUDE_CODE_OAUTH_TOKEN` or `ANTHROPIC_API_KEY` repo secret).
