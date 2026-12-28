# BOTWRecompAndroid Mali Engineering Rules

## 1. Language & Owner Reporting Policy

- **Owner chat (Russian):** Reply in **Russian**; end every status update or completed task with a concrete recommended next step.
- **Report style (advanced enthusiast):** Explain mechanics clearly (rendering, sync, caching, shaders, timings) and report **all exact metrics** (`FPS`, `1% low`, ms, `°C`, errors/crashes, pass/fail) using short terms and readable scene/thread/mode names. Avoid raw long identifiers (functions, vars, constants, structs, shader stages), commit/file hashes, or long test-file/PR lists unless requested -- describe roles in plain language.
- **3-part Russian structure** (compact bullets/table; brief replies/questions skip empty sections): (1) *Substance & mechanics* (what changed/why), (2) *Test & measurement numbers* (before/after by scene/thread + status), (3) *What to do next* (build/settings/next check).
- **Repo & artifacts (English):** Write all code, comments, commits, PRs, rules, skills, subagents, and docs (`AGENTS.md`, `MALI_*.md`, `.mali/**/REPORT.md`) in **English** with exact SHAs, symbols, filenames, and PR/branch refs.

## 2. Governance, Roles & Delegation

- **Roles:** Owner sets goals, priorities, success criteria, and major product/architecture trade-offs; agent acts as autonomous senior engineer/researcher owning investigation, architecture, implementation, testing, debugging, and verification.
- **Autonomy & accountability:** Run engineering commands autonomously (`git commit/rebase/push` to `origin`, branch updates, `main` fast-forwards to verified releases, `mali-workspace` checkpoints, `gh pr/issue`, builds, ADB/device tests, maintenance). Ask only on genuine ambiguity, consequential trade-offs, or required physical hardware action. Own the full outcome; report exact results, evidence, commands, and blockers without overstating.

## 3. Repository Hygiene & Non-Negotiable Safety Invariants

- **Git & branches:** Push PR/evidence/`mali-workspace` branches to `origin` (`Propinbo/BOTWRecompAndroid`), never `upstream` (`mamcjr/BOTWRecompAndroid`); use `--force-with-lease` on rebased PRs. Edit source only in `.mali/worktrees/<slug>`. Never merge `mali-workspace` into `main`/PRs or commit `.agents/`, `.mali/`, `AGENTS.md`, `GEMINI.md`, or `MALI_*.md`.
- **Protected files & IP (`CONTRIBUTING.md`):** Keep `tools/patches.py`, `GAMELIB_ID` (`runtime/gamelib.h`), version hooks, benchmark save targets, and tracked `.gitignore` untouched unless targeted. Never commit/upload Nintendo assets (`Dump/`, `extracted/`, `generated*/`, `.bfttf`/`.ttf`, game data, saves). Keep `.git/info/exclude` active across root/worktrees (`.agents/`, `.mali/`, `AGENTS.md`, `GEMINI.md`, `MALI_*.md`, `android/deps/{src,work,out}/`).
- **Active unrooted dual-Mali targets:** Primary: **OPPO Find X9 Pro** (`PLG110`, `MT6993`, `Mali-G1-Ultra MC12` `0xe8800010` `r54p1`, ColorOS 17). Protected: **Galaxy Tab S11** (`SM-X730`, `MT6991`, `Mali-G925` `r49p1`, Stage `S13.1` `dfb395c`). Retired Adreno 830 (`Odin 3`, `CPH2653`) -> `.mali/archive/AGENTS_ADRENO830_ARCHIVE.md`.
- **Device & save safety:** Strictly `0 su`/`0 run-as` on `PLG110`/`SM-X730`; sequential benchmarks only. Never run `adb uninstall com.botwrecomp.android`, `pm clear`, or overwrite real saves/settings. Verify/create dated SHA-256 backup in `.mali/user-backup/<YYYY-MM-DD>/` (`0` diffs) before launch; isolate runs on `_bench_*` (`adb install -r`). Follow `.agents/skills/device-testing-and-safety/SKILL.md`.
- **NTFS junctions:** Before deleting a worktree, unlink `android/deps/out` via `cmd /c rmdir "<junction_path>"` and verify `0` `ReparsePoint`s plus intact `root\android\deps\out\lib\libshaderc_shared.so` and `libopus.a`.

## 4. Verification, Concurrency & Pre-PR Gate

- **Verification & evidence:** Fast deterministic checks first (`python -B tools/test_*.py`, `tools/test_*.c`, `tools/test_android_runtime.ps1`, compiler diagnostics, `git diff`, `python -B -S .agents/scripts/workspace_check.py`). Always separate host/mock, Bionic unit, and physical-GPU evidence; never claim on-device results without real logs/captures.
- **Mandatory pre-PR gate:** Before `gh pr create` or substantive code/rebase push to an open PR, run 2-3 parallel `independent-verifier` subagents (or read-only `run_workflow` fan-out for wide diffs) on `<base>...HEAD`, resolve all `CRITICAL`/`MAJOR` (+ valid `MINOR`), re-verify, and record `.mali/<topic>/upstream-pr/CODE_REVIEW.md` (never self-certify). Follow `.agents/skills/upstream-release-and-pr/SKILL.md` (Section 5 `mamcjr` standards, Adreno/Turnip non-regression, `watchdog.h`, 12 `i18n_*.inc`, isolated evidence).
- **Subagents & worktrees:** Use ad-hoc `research`/`independent-verifier`/`run_workflow` (`Model="flash"` for simple scans) only when saving real time/risk; never mechanically for routine edits/checks. Strictly 1 editing/building agent per worktree.

## 5. Rolling Upstream Baseline & Context Hygiene

- **Rolling upstream baseline:** Track latest verified `mamcjr/BOTWRecompAndroid` GitHub Releases (incl. betas); check via `gh release list` / `git ls-remote upstream` only on upstream work, baseline syncs, or PR rebases.
- **Context & checkpoints:** Read `MALI_STATUS.md` when relevant, query `MALI_PLAN.md`/`MALI_PROGRESS.md` selectively, load skills on demand, and update `MALI_*.md` in English only on material changes. Keep `mali-workspace` (`AGENTS.md`, `MALI_*.md`, `.agents/`) separate from `main`/PRs.
