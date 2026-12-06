# TASK_009_GAME_DATA_ACCESS

## Status: INCOMPLETE (picker stub only)

## Current state
- `MFactorActivity.requestGameDataFolder()` launches `ACTION_OPEN_DOCUMENT_TREE` and requests persistable read permission.
- Selected URI is logged only; no native bridge passes URI/path to engine.

## Engine expectation (known)
- Engine currently uses filesystem paths (`RF_GAME_ROOT` env / run dir / POSIX paths in platform layer). It does not consume SAF content URIs.

## Gap
- Need a bridge: selected SAF tree -> accessible filesystem path strategy (or custom VFS/FD bridge).
- Android scoped storage constraints mean arbitrary direct path access is unreliable.
- Must not copy/modify original user assets automatically.

## Safe next step
- Add a documented "Import/Select folder" flow that resolves a user-accessible path (e.g. app-specific copy only with explicit consent) or implement SAF-backed file IO layer.
- For now, do not claim game data load.

## No upload
No game data uploaded; CHTProject-2025 untouched.
