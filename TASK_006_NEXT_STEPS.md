# TASK_006_NEXT_STEPS

## Safe local preparation completed
- Workflow audited and minimally fixed (paths + ninja + ANDROID_NDK_HOME export).
- Upload allowlist/exclude list/git readiness/workflow validation/app-gap reports created.
- No git init/commit/remote/push performed.

## User approval required before any remote action
I can proceed only after explicit approval. If approved, I will:
1. Create a **clean publish copy** (not in-place) containing only allowlisted files.
2. Show exact file count/size/tree to be uploaded.
3. Initialize git only in that clean copy.
4. Configure remote only with user-provided URL (no secrets printed).
5. Push only after final confirmation.

## Technical next steps after approval + CI run
1. Run `.github/workflows/android-arm64.yml` via GitHub Actions (manual dispatch).
2. Confirm artifact `libOpen-rFactor.so` is built by official NDK and passes readelf checks.
3. Implement minimal Android app integration (SDLActivity/NativeActivity + Gradle + manifest + JNI entrypoint).
4. Extend workflow to build debug APK and upload artifact.
5. Install/test on device and capture logcat (only with real evidence).

## Current blockers
- Repo not a git repo / no approved remote upload.
- Workflow not executed on GitHub Actions.
- Android app integration missing (manifest/gradle/activity/entrypoint/lifecycle/storage).
- APK not built.
