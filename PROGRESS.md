# SA-MP Android Port Progress

## Session 1 — Rename, signing, CI

- Renamed applicationId and namespace from `mu.alma.gtasa.port` to `com.alyn.sampport`.
- Renamed display name to `SA-MP Android Port`.
- Renamed Java package dirs and JNI symbols in `main.c`.
- Created release keystore at `~/B/keys/samp-port.jks` (outside git).
- Added release signing config that reads `SIGNING_*` environment variables.
- Added `.github/workflows/android-build.yml` (push + workflow_dispatch).
- Stored keystore base64 and passwords as GitHub repo secrets.
- Created public repo `aztherih/gtasa-samp-port` and pushed branch `samp-port`.

## Next

- See `docs/PLAN.md`.
