# TASK_006_GIT_READINESS

## Checks (VERIFIED)
- `git --version`: `git version 2.56.1` (available)
- Repo git status: **NOT A GIT REPOSITORY** (`fatal: not a git repository...`)
- Global git user.name: not set
- Global git user.email: not set
- Remote configured: N/A (no repo)

## Safety constraints
- No `git init`, no `git add`, no commit, no remote add, no push performed.
- No credentials requested or stored.
- No upload performed.

## Proposed .gitignore (prepared, not applied)
Created local proposal: `.gitignore.proposed` (includes build/dist caches, local IDE files, Android/Gradle outputs, backup noise, and explicit excludes for private game data/secrets/keystores).

## Proposed safe git layout (for later, user-approved)
1. Create a **separate clean clone/copy** for publishing (do not convert this working dir in-place without approval).
2. Copy only allowlisted source paths from `TASK_006_UPLOAD_INVENTORY.md`.
3. Exclude everything in `TASK_006_EXCLUDED_FILES.md` (especially game data, build/dist caches, backups, secrets).
4. `git init` only in that clean copy (after approval).
5. Set local user.name/email (user-provided, not assumed).
6. Add remote only after user provides URL privately (no token/password in logs).
7. Push only after user confirms inventory.

## Risks if done incorrectly
- Accidentally committing private game data (`CHTProject-2025`) or binaries.
- Uploading large build caches (`build/`, `dist/`, `packs/`).
- Leaking credentials/tokens in remotes or logs.

## Status
- Git readiness: **PREPARED (local only)**
- Git initialized: **NO**
- Remote configured: **NO**
