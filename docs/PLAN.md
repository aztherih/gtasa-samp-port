# SA-MP Android Port Plan

Package: `com.alyn.sampport`
Display name: `SA-MP Android Port`

## P1 — Baseline build

- Rename package and display name. Done.
- Add release keystore and signing config from environment variables.
- Build a signed release APK on GitHub Actions.
- Push the artifact and record the run URL in PROGRESS.md.

## P2 — Fix build and startup issues

- Read CI logs and fix any build or link errors.
- Confirm the APK contains `libmain.so`, `libSDL2.so`, `classes.dex` and the manifest.
- Confirm the launcher starts and reads game files from the chosen folder.

## P3 — SA-MP connection layer

- Add the SA-MP client code and server list.
- Connect to a server, show the server browser and basic chat.
- Keep the game code untouched until this layer is stable.

## P4 — Multiplayer sync

- Sync players, vehicles, chat and server state.
- Test against a local SA-MP server.
- Record known limits and failure cases.

## P5 — Sync fixes, UI and audio

- Fix sync edge cases found in testing.
- Add SA-MP UI screens and touch controls.
- Add server and player audio hooks.
- Run a final signed release build on GitHub Actions.
