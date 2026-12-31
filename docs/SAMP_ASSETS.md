# SA-MP 0.3.DL-R1 Data Files

These files come from the official SA-MP 0.3.DL-R1 Windows installer. The
installer is never executed. The fetch script downloads it, checks the hash,
and extracts it with `7z`.

## Source

Installer: `sa-mp-0.3.DL-R1-install.exe`

- Expected size: `15,656,217` bytes
- Expected SHA-256: `fddbef743914d6a4a8d9b9895f219864bbb238a447bf36b8a8d652e303d78acb`

Mirrors, tried in this order:

1. https://itsneufox.com/archive/SA-MP/0.3DL/sa-mp-0.3.DL-R1-install.exe
2. https://pawnokit.dev/download/sa-mp-0.3.DL-R1-install.exe

`scripts/fetch_samp_assets.sh` checks the size and the SHA-256 after each
download. It stops with an error on a mismatch and tries the next mirror. If
no mirror matches, the script fails.

## How to fetch

```bash
bash scripts/fetch_samp_assets.sh
```

The script needs `curl`, `sha256sum` and `7z` (package `p7zip-full` on
Debian/Ubuntu). It writes the files to `assets/samp/` and prints the files it
found and any files it did not find. The exit code is non-zero when a required
file is missing.

`.github/workflows/samp-assets.yml` runs the script on `ubuntu-latest`, zips
`assets/samp/` into `samp-assets.zip`, and uploads it with the file list and the
script log as the `samp-assets` artifact. The files are not committed:
`assets/samp/` is in `.gitignore`.

## Files

All files are in the game data folder, the folder that holds
`models/gta3.img` and `data/gta.dat`.

| File | Size (bytes) | Where it goes |
|---|---:|---|
| `gtaweap3.ttf` | 103,552 | `<game data folder>/gtaweap3.ttf` |
| `sampaux3.ttf` | 11,544 | `<game data folder>/sampaux3.ttf` |
| `samp.saa` | 2,689,408 | `<game data folder>/samp.saa` |
| `sampgui.png` | 14,091 | `<game data folder>/sampgui.png` |
| `mouse.png` | 784 | `<game data folder>/mouse.png` |
| `SAMP/CUSTOM.ide` | 0 | `<game data folder>/SAMP/CUSTOM.ide` |
| `SAMP/SAMP.ide` | 89,347 | `<game data folder>/SAMP/SAMP.ide` |
| `SAMP/SAMP.img` | 47,261,696 | `<game data folder>/SAMP/SAMP.img` |
| `SAMP/SAMP.ipl` | 2,291 | `<game data folder>/SAMP/SAMP.ipl` |
| `SAMP/SAMPCOL.img` | 3,305,472 | `<game data folder>/SAMP/SAMPCOL.img` |
| `SAMP/blanktex.txd` | 33,320 | `<game data folder>/SAMP/blanktex.txd` |
| `SAMP/custom.img` | 8,192 | `<game data folder>/SAMP/custom.img` |
| `SAMP/samaps.txd` | 656,040 | `<game data folder>/SAMP/samaps.txd` |

In the Android port, the game data folder is the folder set as `GTASA_DATA`
(see `port/android/app/src/main/cpp/main.c`). It is the folder with the game
files chosen in the launcher. On the Linux port, it is `--data <folder>`,
`$GTASA_DATA`, or the working directory (see `port/linux/platform/paths.cpp`).
The user folder (`<game data folder>/user`, or the app's private user folder
when the game folder is not writable) is separate; these SA-MP files go in the
game data folder, not in `user/`.

`sampgui.png` and `mouse.png` are in the root of the installer, next to
`samp.exe`. The other files in `SAMP/` are the 0.3.DL map additions.

## Custom model cache

SA-MP 0.3.DL servers can send custom models. The client writes them to a cache
folder as `0x<hash>.dff` and `0x<hash>.txd` files (for example
`0x0000ABCD.dff`). On the port, choose a cache folder under the app data folder,
for example `<game data folder>/SAMP/cache/`. This folder **must be writable at
runtime**. If the game data folder is on shared storage and the app has no
write access, the cache must move to the app's private folder. Create the cache
folder before connecting to a 0.3.DL server.

## Not included

- `samp.exe`, `samp.dll`, `samp_debug.exe`, `SAMPUninstall.exe`: Windows
  binaries. The port replaces them with its own client code.
- `samp-license.txt`: license text.
- The GTA San Andreas game files: these are not part of SA-MP.
