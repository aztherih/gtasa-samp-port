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

## CI result

- Run URL: https://github.com/aztherih/gtasa-samp-port/actions/runs/52864124478
- Result: success (push event, branch `samp-port`).
- Artifact: `samp-port-release-apk` (5,857,016 bytes).
- Signed APK verified with apksigner; certificate CN=SA-MP Android Port.

## Session 2 — SA-MP code map

- Read `~/b/SampSourceClone` (430 files, ~133,800 lines).
- Documented modules, sizes and roles.
- Counted PC game dependencies: 3,617 address literals (941 distinct outside model tables), 18 hooks, 1,360 asm lines, 36 VirtualProtect, 77 D3D/DXUT files, BASS, registry, Winsock and Win32 calls.
- Mapped each dependency to the ported GTA source in `src/Game` and the platform layer in `port/`.
- Summarized the 0.3.DL-R1 network protocol: connect, auth, class/spawn, sync and chat.
- Wrote `docs/samp-map.md` with reuse/rewrite lists and top 5 risks.

## Next

- See `docs/PLAN.md`.
