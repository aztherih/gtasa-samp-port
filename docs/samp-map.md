# SA-MP Code Map for the Android Port

Reference source: `~/b/SampSourceClone` — a byte-identical rebuild of `samp.dll`
(SA-MP 0.3.DL-R1 client) for Windows x86.
Target: this repository (`com.alyn.sampport`, native arm64 Android port of the
GTA San Andreas 1.0 decompilation).

This document is a map only. No game code was changed in this session.

---

## 1. Modules in SampSourceClone

The reference has 430 C/C++/header files under `src` (~133,800 lines), plus
CMake, tools and third-party libraries.

| Module | Files | Lines | What it does |
|---|---:|---:|---|
| `src/raknet` | 164 | 50,209 | RakNet 3.x fork (24,578 header + 25,631 source lines). UDP sockets, reliability layer, RPC map, bit streams, Rijndael/SHA1, string compression. SA-MP 0.3.DL uses it for all network traffic with custom datagram obfuscation. |
| `src/protocol` | 21 | 2,934 | Portable wire layer: `PacketId`/`RpcId` tables, bit stream exactness, SA-MP encoders, sync packet layouts, S-box, SHA-1, key generator (GPIC), reliability frame codec, auth tables. |
| `src/client/net` | 30 | 12,675 | Network client state and pools: `CNetGame`, local/remote players, RPC handlers (`netrpc.cpp`, `scriptrpc.cpp`), vehicles, objects, pickups, labels, actors, menus, textdraws, gang zones, auth helpers. |
| `src/client/game` | 65 | 33,777 | GTA SA wrappers, hooks and patches: `hooks.cpp`, `patches.cpp`, `util.cpp`, `rwstuff.cpp`, model tables, custom models (DFF/TXD), ped/vehicle/object/audio/textdraw/font/task helpers. |
| `src/client` (root) | 79 | 20,142 | Client shell and UI logic: `main.cpp`, `dllmain.cpp`, chat window, scoreboard, dialog, command window, labels, nametags, gui, font renderer, archive hooks, anticheat/file checks, config, exceptions. |
| `src/client/dxut` | 7 | 14,836 | Modified DirectX 9 DXUT GUI/font/mesh toolkit (texture/font rendering, controls). |
| `src/client/d3dhook` | 6 | 1,747 | Direct3D 9 hooks: `IDirect3DDevice9Hook`, `ID3DXFontHook`, screenshot, font color sprite. Used to draw SA-MP overlays inside GTA's D3D9 frame. |
| `src/client/archive` | 3 | 791 | Read-only signed/encrypted archive (`SignedArchive`), entry table by name hash, decrypted entry data. |
| `src/client/crypto` | 10 | 650 | RSA/cipher/hash/signature helpers for client integrity and archive verification. |
| `src/client/include` | 45 | 3,294 | Headers for client modules (network client, connection, render helpers, etc.). |
| `src/client/parity` | 3 | 488 | Build/parity helper scripts and layout lists for byte-identical `samp.dll`. Not needed on Android. |
| `src/client/compat` | 1 | 66 | VC7 string compatibility shim. |

Reference `third_party`: BASS (audio), curl, Detours, DXUT (base), LZMA, ttMath,
zlib.

---

## 2. Direct dependencies on the PC game (`gta_sa.exe`)

Counts are from `src/client` source files (`.cpp/.h/.hpp/.inc`) unless noted.
Address scan = 32-bit literals in `0x00400000–0x00cfffff` (x86 GTA image and
globals). Counts include duplicates.

### 2.1 Summary counts

| Dependency | Occurrences | Lines | Files | Main files |
|---|---:|---:|---:|---|
| GTA absolute addresses (all) | 3,617 | — | 42 | `game/modeltable.cpp` (1,361), `include/.../model_info_operands.hpp` (679), `game/patches.cpp` (352), `game/hooks.cpp` (323), `game/game.cpp` (162), `game/util.cpp` (158), `game/rwstuff.cpp` (142) |
| GTA absolute addresses excluding the two model tables | 1,577 occ / 941 distinct | — | 40 | hooks, patches, util, game, rwstuff, playerped, entity, font, task, vehicle, main, net/auth |
| `GameInstallHook` hook sites | 18 | — | 1 | `game/hooks.cpp:3476-3576` |
| Inline assembly (`__asm`/`_asm`) | 1,360 | 1,360 | 23 | `hooks.cpp` (707), `util.cpp` (304), `rwstuff.cpp` (77), `playerped.cpp` (55), `entity.cpp` (44), `game.cpp` (39), `font.cpp` (38) |
| `VirtualProtect` | 36 | 36 | 2 | `patches.cpp` (29), `hooks.cpp` (7) |
| D3D9 / D3DX9 / DXUT | 3,225 | 2,335 | 77 | `dxut/*` (14,836 lines), `d3dhook/*` (1,747), chat/scoreboard/dialog/render UI |
| BASS | 36 | 33 | 1 (+ header) | `audiostream.cpp` (36), `audiostream.h` |
| Windows registry | 23 | 13 | 3 | `main.cpp` (8), `dxut/DXUTgui.cpp` (5), `dxut/DXUTmisc.cpp` (10) |
| Winsock (client, non-RakNet) | 9 | 9 | 2 | `http.cpp` (8), `include/.../network_client.hpp` (1) |
| Winsock (RakNet) | 54 | 54 | 7 | `SocketLayer.cpp` (35), `TCPInterface.cpp` (26), `RakPeer.cpp` (24), `RakClient.cpp` (3), `rakserver.cpp` (5) |
| Win32 API calls (client) | 190 | 185 | 32 | `net/localplayer.cpp` (40), `dxut/DXUTgui.cpp` (26), `main.cpp` (15), `custommodels.cpp` (13), `game.cpp` (9), `vehicle.cpp` (9) |
| Win32 API calls (RakNet) | 38 | 38 | 16 | `AsynchronousFileIO.cpp` (9), `SocketLayer.cpp` (9), `RakPeer.cpp` (4), `SimpleMutex.cpp` (3) |

Notes:

- The two model tables are data, not code hooks: `modeltable.cpp:1-1361` and
  `model_info_operands.hpp` hold custom-model model-info addresses/operands.
- The actual code hooks are the 18 `GameInstallHook` calls in
  `game/hooks.cpp:3476` and the byte patch sites in `game/patches.cpp`.
- `hooks.cpp` and `patches.cpp` are the only files that call `VirtualProtect`.
- Inline assembly in `hooks.cpp` is mostly naked hook entry/exit stubs; the
  rest is short x86 helpers (`util.cpp`, `rwstuff.cpp`, `playerped.cpp`).
- D3D/DXUT count includes all 77 files that mention Direct3D/DXUT; the dedicated
  rendering stack is `d3dhook/` and `dxut/`.

### 2.2 The 18 installed hooks (`game/hooks.cpp`)

| Site (GTA VA) | Hook function | Purpose | Matching target code |
|---|---|---|---|
| `0x4d3aa0` | `GameAddAnimationHook` | Animation add interception | `src/Game/Animation/AnimManager.cpp` (`CAnimManager::AddAnimation`) |
| `0x4d4610` | `GameBlendAnimationHook` | Animation blend interception | `src/Game/Animation/AnimManager.cpp` (`BlendAnimation`) |
| `0x6402f0` | `GameEnterCarAsDriverHook` | Player enters car | `src/Game/Control/carai.cpp`, `src/Game/Task/TaskAllocator` (`CTaskComplexEnterCarAsDriver`) |
| `0x63b8c0` | `GameLeaveCarHook` | Player leaves car | `src/Game/Control/carai.cpp`, `CTaskComplexLeaveCar` |
| `0x438576` | `GameCheatHook` | Cheat handling | `src/Game/Control/cheat.cpp` (`CCheat`) |
| `0x584770` | `GameRadarColorHook` | Radar blip colors | `src/Game/FrontEnd/Radar.cpp` (`CRadar`) |
| `0x53c900` | `GameQuitHook` | Quit flow | `src/Game/Core/Game.cpp`, `src/Game/Core/Main.cpp` |
| `0x4b5ac0` | `GamePedDamageHook` | Ped damage/health | `src/Game/Peds/Ped.cpp` (`CPed`) |
| `0x738f3a` | `GameProjectileObjectHook` | Projectile object handling | `src/Game/Objects/Projectile.cpp` |
| `0x738877` | `GameDetonatorProjectilesHook` | Detonate projectiles | `src/Game/Objects/Projectile.cpp` |
| `0x6a0050` | `GameTextGetHook` | GXT text lookup | `src/Game/Text/text.cpp` (`CText`) |
| `0x7fb020` | `GameRasterDestroyHook` | RenderWare raster destroy (v1) | `src/RenderWare/*`, `port/linux/renderer/RWMBR/*` |
| `0x7fb060` | `GameRasterDestroyHook` | RenderWare raster destroy (v2) | `src/RenderWare/*`, `port/linux/renderer/RWMBR/*` |
| `0x538090` | `GameLoadObjectInstanceHook` | Map object instance load | `src/Game/Buildings/Building.cpp`, `src/Game/Core/World.cpp` |
| `0x5534b0` | `GameAddEntityToRenderListHook` | Entity render list addition | `src/Game/Core/Renderer.cpp`, `src/Game/Core/World.cpp` |
| `0x4b35a0` | `GameDamageAffectsPedHook` | Damage event/filter | `src/Game/Peds/Ped.cpp`, `src/Game/Weapons/*` |
| `0x5674e0` | `GameVerticalLineHook` | Vertical line collision test | `src/Game/Collision/Collision.cpp` (`CCollision::ProcessVerticalLine`), `src/Game/Core/World.cpp` |
| `0x4087ea` | `GameRequestModelHook` | Model request/streaming | `src/Game/ModelInfo/ModelInfo.cpp`, `src/Game/Renderer/Streaming.h` |

All 18 have a conceptual match in the ported GTA source. They cannot be
installed as x86 byte hooks on arm64; their behavior must be added directly in
the matching `src/Game` functions or as callbacks in the port layer.

### 2.3 Other dependency groups

| Dependency | Where (file:line, count) | What it does | Target match |
|---|---|---|---|
| Absolute GTA addresses in wrappers | `game/util.cpp` (158 occ), `game/game.cpp` (162), `game/rwstuff.cpp` (142), `game/playerped.cpp` (65), `game/entity.cpp` (26), `game/font.cpp` (17), `game/task.cpp` (16), `game/vehicle.cpp` (13), `game/textdraw.cpp` (13), `game/audio.cpp` (11), `game/object.cpp` (11), `net/localplayer.cpp:128`, `net/netauth.cpp`, `net/netgame.cpp:1011`, `events.cpp` (10), `main.cpp` (13) | Calls GTA functions/globals by fixed x86 virtual address instead of symbols | Ported source in [`src/Game`](../src/Game) already has the classes: `Core/Game.cpp`, `Core/Camera.cpp`, `Peds/Ped.cpp`, `Peds/PlayerPed.cpp`, `Vehicles/Vehicle.cpp`, `Objects/Object.cpp`, `Core/World.cpp`, `Collision/Collision.cpp`, `Animation/AnimManager.cpp`, `ModelInfo/ModelInfo.cpp`, `Text/text.cpp`, `Renderer/font.cpp`, `FrontEnd/Radar.cpp`, `FrontEnd/hud.cpp`, `Control/cheat.cpp`, `Audio/AudioEngine.cpp`. Replace address calls with direct calls. |
| `patches.cpp` byte patches | `game/patches.cpp` (352 occ / 200 distinct; `VirtualProtect` 29; functions `GameInitializeVersionPatches`, `GameApplyManualVehicleControlPatches`, `GameApplyInGamePatches`, `GameIncreasePoolLimits`, etc.) | Neutralizes version checks, pool limits, streaming sizes, manual vehicle control, model lists, opcode/event hooks, debug init | No address needed: edit the corresponding `src/Game` code or port-layer init (see `src/Game/Core/Game.cpp`, `src/Game/Core/Pools.cpp`, `src/Game/ModelInfo/ModelInfo.cpp`, `src/Game/Control/carctrl.cpp`) |
| Inline asm | `game/hooks.cpp:707`, `game/util.cpp:304`, `game/rwstuff.cpp:77`, `game/playerped.cpp:55`, `game/entity.cpp:44`, `game/game.cpp:39`, `game/font.cpp:38`, `main.cpp:17`, `vehicle.cpp:17`, `task.cpp:12`, `crypto/imports.cpp:10`, `anticheat.cpp:8`, etc. (1,360 lines) | Naked hooks, x86 calling conventions, register/stack glue, fastcall thunks, CRT internals | Rewrite as C++ function calls or C++ wrappers. No direct arm64 asm needed. |
| D3D9/D3DX9/DXUT | `d3dhook/IDirect3DDevice9Hook.cpp` (1,178), `ID3DXFontHook.cpp` (290), `screenshot.cpp` (38); `dxut/DXUTgui.cpp` (7,713), `DXUTmisc.cpp` (2,745), `DXUTMesh.cpp` (1,087), `DXUTUniBuffer.cpp` (516); plus 77 client files mentioning D3D/DXUT (2,335 lines, 3,225 refs) | Hooks GTA's D3D9 device for EndScene/font/sprite drawing; DXUT renders chat, dialog, scoreboard, HUD text | Target Android renderer is OpenGL ES 2 via RWMBR ([`port/linux/renderer/glue/rwmbr_gl.cpp`](../port/linux/renderer/glue/rwmbr_gl.cpp), [`port/linux/renderer`](../port/linux/renderer)); `src/Game/Renderer/font.cpp` exists for GTA text. `port/linux/include/d3d9.h` is a 30-line gamma-only stub. **Rewrite** all overlay drawing and UI into GL ES/RWMBR or Android UI. |
| BASS | `audiostream.cpp` (36 refs, `BASS_Init`, `BASS_StreamCreateURL`, `BASS_ChannelPlay/Stop/GetTags/Set3D*`, `BASS_Free`), `audiostream.h` | Plays SA-MP HTTP radio/audio stream URL, extracts ICY metadata, 3D positioning | Target has no BASS. It has OpenAL Soft ([`port/linux/audio/dsound_openal.cpp`](../port/linux/audio/dsound_openal.cpp)), the game audio engine ([`src/Game/Audio/AudioEngine.cpp`](../src/Game/Audio/AudioEngine.cpp), `AEStreamingChannel*`), and minimp3 for Android ([`port/android/audio/usertracks_minimp3.cpp`](../port/android/audio/usertracks_minimp3.cpp)). **Rewrite** stream playback with OpenAL + an HTTP/MP3 stream decoder. |
| Windows registry | `main.cpp:148-170` (`Software\SAMP` `model_cache`, `artwork_proxy`); `dxut/DXUTgui.cpp:4867-4884` (keyboard mapping); `dxut/DXUTmisc.cpp:51-88` (DirectX SDK skip warning) | Client settings and DXUT settings | Target has ini settings: [`port/linux/platform/settings.cpp`](../port/linux/platform/settings.cpp) (`PortSettingsGetString/SetString`), paths in [`port/linux/platform/paths.cpp`](../port/linux/platform/paths.cpp). Replace registry reads with settings file / Android preferences; DXUT reads disappear. |
| Winsock — client HTTP | `http.cpp:28-79,274` (WSAStartup, WSA Cleanup, socket, closesocket); `include/.../network_client.hpp:1` | Server info/HTTP queries and custom asset proxy | Target has no HTTP client. Use POSIX sockets or Android/Java networking; reference vendored curl is Win32-build only. |
| Winsock — RakNet | `src/raknet/Source/SocketLayer.cpp` (35 refs), `TCPInterface.cpp` (26), `RakPeer.cpp` (24), `RakClient.cpp` (3), `rakserver.cpp` (5); 54 WinAPI refs in 7 files | UDP socket setup/connect/send/recv, non-blocking mode, hostname lookup, Winsock lifecycle | Target has no network layer ([`src/Game/Network`](../src/Game/Network) is only Bugstar PC networking). RakNet has partial POSIX `#else` branches but uses `SOCKET`, `WSADATA`, `__declspec`, `select`, `ioctlsocket`, x86 `_asm` macros. **Port/adapt** to Android POSIX sockets and arm64. |
| Win32 API calls — client | 190 occ in 32 files: `net/localplayer.cpp` (40), `dxut/DXUTgui.cpp` (26), `main.cpp` (15), `dxut/DXUTmisc.cpp` (14), `game/custommodels.cpp` (13), `game/game.cpp` (9), `game/vehicle.cpp` (9), `net/remoteplayer.cpp` (7), etc. Calls: `GetTickCount`, `Sleep`, `CreateFileA`, `CreateDirectoryA`, `GetFileAttributesA`, `CreateThread`, `GetCurrentDirectoryA`, `GlobalMemoryStatusEx`, `GetAsyncKeyState/GetKeyState`, `LoadLibrary/GetProcAddress`, `GetModuleHandle`, `VirtualProtect`, `MessageBox`, `GetLocalTime`, etc. | Timing, input, file/cache paths, threads, module base, dialogs | Target port layer [`port/linux/platform/win32.cpp`](../port/linux/platform/win32.cpp) (750 lines) already supplies `CreateFileA/ReadFile/WriteFile/DeleteFileA/GetFileAttributesA/FindFirstFileA/CreateThread/Sleep/GetTickCount/GetLocalTime/CreateSemaphoreA/QueryPerformanceCounter` etc. for Linux/Android. Missing: registry, Winsock, key state/module APIs, Windows dialogs, `VirtualProtect`, `LoadLibrary` of native DLLs. Use port paths/settings/OS abstractions instead. |
| Win32 API calls — RakNet | 38 occ in 16 files: `AsynchronousFileIO.cpp` (9), `SocketLayer.cpp` (9), `RakPeer.cpp` (4), `SimpleMutex.cpp` (3), headers (validation/files) | Threads, mutexes, file IO, time | Use `port/linux/platform/win32.cpp` where signatures match and POSIX (`pthread`, `fd_set`) for the rest; remove unused server/file-transfer RakNet units. |

### 2.4 Client integrity / auth dependencies on the game

These are small in line count but important for server acceptance:

- `net/netgame.cpp:697` `Packet_AuthKey` and `net/netauth.cpp`
  `NetGenerateAuthKey` (`// 0x000571b0`) hash the server challenge, mix in a
  `SignedArchive` record (entry hash `0xbaddea6b`, 100 bytes) and live code
  bytes read from GTA VA `0x4d3aa0` after `UnFuck`.
- `net/netgame.cpp:993` builds the join RPC with a serial generated by
  `NetGenerateGpci` from GTA string at `0xc9236c`, factor `1001`
  (`protocol/samp_key.cpp`, derived from the same algorithm).
- `filechecks.cpp`, `archivesha1.cpp`, `anticheat.cpp` and
  `net/netgame.cpp:1120-1130` (`ClientIntegrityFrame`, `GameIntegrityMismatch`)
  call `exit(0)` / disconnect on mismatches. These are x86/game-memory bound.
- Target has no equivalent integrity layer. Decide whether to drop it or
  reproduce the wire values without x86 memory reads.

---

## 3. Network protocol summary (SA-MP 0.3.DL-R1)

Wire reference: `src/protocol/include/samp/proto/*` and
`src/client/net/*`.

### 3.1 Transport

- RakNet 3.x fork over UDP. Client opens a UDP socket and connects with
  `rakClient->Connect(host, port, 0, 0, 2)` (`net/netgame.cpp:185`).
- Datagram port key: `SocketLayer::SetDatagramPort(port)` sets port XOR
  `0xCCCC` (comment at `net/netgame.cpp:1147`).
- Datagram user-message shapes (`proto/wire.hpp`):
  - RPC: byte `0x14` (`ID_RPC`), RPC id byte, compressed payload length in
    bits, payload. RPC id is 1 byte (`RAKNET_LEGACY=1`, `RPCID_STRING=0`).
  - Game packet: first byte is the packet id (e.g. 207), then payload bits.
- Client RPCs go on ordering channel 0, reliable ordered (9) or reliable (8).
  On-foot/vehicle sync goes on channel 1, unreliable sequenced (7).
- SA-MP S-box: `proto/sbox.hpp` (forward and inverse 256-byte tables, checked
  by `static_assert`); reliability framing in `proto/reliability_frame.cpp`.
- Bit stream: MSB-first, non-byte-aligned RPCs, no auto-align (`proto/bitstream.hpp`).

### 3.2 Connect handshake

1. Client connects; states are `StateWaitingToConnect=1`, `StateConnecting=2`,
   `StateConnected=5`, `StateAwaitingInit=6` (`net/netgame.h:74-78`).
2. RakNet/game packet `12` (`ID_AUTH_KEY`): server sends length + challenge
   string. `Packet_AuthKey` (`net/netgame.cpp:697`) answers with packet `12`:
   length + 20-char hex response from `NetGenerateAuthKey`.
3. RakNet/game packet `34` (`ID_CONNECTION_REQUEST_ACCEPTED` / succeeded):
   `Packet_ConnectionSucceeded` (`net/netgame.cpp:993`) reads address, port,
   player id, challenge; `challenge ^= 0xfde`. It sends **RPC 25
   (`PlayerConnect`)** with:
   - `0xfde`, byte `1`, nickname length + nickname,
   - challenge, GPIC serial length + serial (seed `0xc9236c`, factor `1001`),
   - byte `9` + `"0.3.DL-R1"`, challenge again.
4. Other connection packets handled in `CNetGame::UpdateNetwork`
   (`net/netgame.cpp:1030-1090`):
   `29` attempt failed, `31` no free incoming connections (server full),
   `32` disconnection notification, `33` connection lost,
   `35` RSA public key mismatch, `36` banned, `37` invalid password,
   `ID_MODIFIED_PACKET` modified packet.
5. Server RPCs used for joining (`net/netrpc.cpp`):
   - `RPC 130` `ConnectionRejected` → prints rejection text (`netrpc.cpp:894`).
   - `RPC 32` `WorldPlayerAdd` → adds a player (`netrpc.cpp:992`);
     payload: id (u16), team (u8), model (i32), custom model (i32),
     position (3×f32), rotation (f32), color (u32), style (u8),
     11×weapon skill (u16 each)=22 bytes.
   - `RPC 137` `ServerJoin` → player joins (`netrpc.cpp:727`):
     id (u16), color (u32), npc (u8), name length (u8) + name.
   - `RPC 139` `InitGame` → game settings, host name, local player id,
     vehicle model flags, send rates, gravity/weather/time, etc.
     (`netrpc.cpp:918`).
   - `RPC 138` `ServerQuit`, `RPC 163/166/164/165` player/vehicle remove/add.
6. Class selection and spawn:
   - Client sends **RPC 128 (`PlayerRequestClass`)** with `selection` (i32)
     (`net/localplayer.cpp:1251`). Server replies with RPC 128: outcome byte +
     50-byte `LocalSpawnInfo` (`net/netrpc.cpp:779`).
   - Client sends **RPC 129 (`PlayerRequestSpawn`)** empty
     (`net/localplayer.cpp:540`). Server replies with RPC 129 outcome byte;
     outcome `2` or success while waiting triggers `Spawn()`
     (`net/netrpc.cpp:799`).
   - Client sends **RPC 52 (`PlayerSpawn`)** empty after spawning
     (`net/localplayer.cpp:1243`).
   - `RPC 68` `SetSpawnInfo` and other script RPCs live in
     `net/scriptrpc.cpp`.

### 3.3 Sync packets (game packets, unreliable sequenced)

Sent by `CLocalPlayer` in `net/localplayer.cpp`; received and dispatched in
`CNetGame::UpdateNetwork` → `Packet_*` handlers in `net/netgame.cpp`.

| ID | Name | Size / payload | Sender fn | Handler |
|---:|---|---|---|---|
| 207 | `ID_PLAYER_SYNC` | 0x44 (68) bytes: keys, position, quaternion, health/armour, weapon, special action, velocity, surfing id/offset, animation (`proto/own_sync.hpp`) | `SendOnfootData` (`localplayer.cpp:1078`) | `Packet_OnfootSync` (`netgame.cpp:841`) |
| 200 | `ID_VEHICLE_SYNC` | 63-byte in-car block: vehicle, keys, quaternion, position, velocity, health, armour, weapon, siren/gear/model/trailer | `SendIncarData` (`localplayer.cpp:1796`) | `Packet_IncarSync` (`netgame.cpp:910`) |
| 203 | `ID_AIM_SYNC` | 31-byte aim/shoot block | `SendAimData` (`localplayer.cpp:1135`) | `Packet_AimSync` (`netgame.cpp:601`) |
| 206 | `PlayerBulletSync` | 40-byte bullet block | `SendBullet` (`localplayer.cpp:1616`) | `Packet_BulletSync` (`netgame.cpp:580`) |
| 211 | `ID_PASSENGER_SYNC` | 24-byte passenger block | passenger send (`localplayer.cpp:1210`) | `Packet_PassengerSync` (`netgame.cpp:619`) |
| 210 | `ID_TRAILER_SYNC` | 54-byte trailer block | `SendTrailerData` (`localplayer.cpp:1180`) | `Packet_TrailerSync` (`netgame.cpp:637`) |
| 209 | `ID_UNOCCUPIED_SYNC` | 67-byte unoccupied vehicle block | `localplayer.cpp:1068` | `Packet_UnoccupiedSync` (`netgame.cpp:561`) |
| 208 | `PlayerMarkersSync` | count (u32), per entry: player (u16), active (u8), x/y/z (i16) | server → client | `Packet_MarkersSync` (`netgame.cpp:655`) |
| 204 / 205 | `ID_WEAPONS_UPDATE` / `ID_STATS_UPDATE` | declared in `proto/packet_ids.hpp` | — | — |

On-foot and in-car handlers also accept a leading packet id `40` plus a
timestamp before the sync id (`netgame.cpp:852-855`, `922-925`).

### 3.4 Chat and messages

- Client sends **RPC 101 (`PlayerRequestChatMessage`)** with length byte +
  text (`CLocalPlayer::Chat`, `net/localplayer.cpp:1269`).
- Server sends **RPC 101 `Chat`** (`net/netrpc.cpp:1550`): player id (u16),
  length (u8), text; routes local player to `AddChatMe`, others to
  `AddChat`.
- Server sends **RPC 93 `SendClientMessage`** (`net/netrpc.cpp:476`):
  color (u32), length (u32), text; call `AddMessage`.
- Related RPCs: `RPC 59` chat bubble, `RPC 36` create 3D text label,
  `RPC 58` destroy 3D text label, `RPC 61` show dialog,
  `RPC 62` dialog response, `RPC 55` death message, `RPC 73` game text.
- RPC id table is in `proto/rpc_ids.hpp`; actual client constants come from
  `net/netrpc.cpp`, `net/scriptrpc.cpp`, `net/localplayer.cpp`. Some headers
  mark ids as open.mp names only; use the client constants for wire values.

---

## 4. What can be reused, what must be rewritten

### Reuse as-is (or with small glue)

- `src/protocol` (2,934 lines): bit stream, encoders, packet/RPC ids, S-box,
  SHA-1/GPIC key generator, reliability frame codec, sync packet layouts.
- Pure network state/logic in `src/client/net` pools and handlers: player,
  vehicle, object, pickup, label, actor, menu, textdraw, gangzone pools; RPC
  payload parsing; chat text/color formatting; command handling.
- Pure crypto primitives in `src/client/crypto` and `samp_key.cpp` where they
  do not call GTA memory.
- Target game code in `src/Game` replaces all GTA address calls: the port
  already has full `CPed`, `CPlayerPed`, `CVehicle`, `CCamera`, `CGame`,
  `CAnimManager`, `CWorld`, `CCollision`, `CModelInfo`, `CText`, `CFont`,
  `CAudioEngine`, `CRadar`, `CHud`, `CCheat`, etc.
- Target file/thread/time layer in `port/linux/platform/win32.cpp` covers most
  Win32 file/time/thread calls used by the client and RakNet.
- Target modloader/file redirection in `port/linux/platform/modloader.*` can
  serve custom models/files instead of SA-MP's GTA file hooks.
- Target Android UI (`port/android/app/src/main/java/com/alyn/sampport/`) can
  host chat, dialog, scoreboard and settings views.

### Rewrite

- All D3D9/DXUT/d3dhook rendering and UI (77 files, 2,335 D3D lines, 14,836
  DXUT lines) → OpenGL ES 2/RWMBR or Android views.
- BASS streaming audio (`audiostream.cpp`) → OpenAL + HTTP/MP3 decoder
  (minimp3 already present on Android).
- Registry settings (`main.cpp`, DXUT) → `settings.ini`/`PortSettings*` or
  Android preferences.
- Winsock/HTTP (`http.cpp`) and RakNet socket layer (`SocketLayer.cpp` and
  friends) → Android POSIX sockets; remove unused RakNet server units.
- All 18 hooks, 200 patch addresses, 941 GTA address references and 1,360 asm
  lines → direct calls/edits in `src/Game` and the port layer.
- Client integrity/auth side effects (`netauth.cpp`, `filechecks.cpp`,
  `anticheat.cpp`, `archivesha1.cpp`) → decide and implement Android-safe
  equivalents.
- Any remaining Win32-only calls not in `win32.cpp` (key state, module base,
  Windows dialogs, `VirtualProtect`, `LoadLibrary` of native DLLs).

---

## 5. Top 5 risk points

1. **Server auth and integrity.** Packet 12 auth response mixes SHA-1 with a
   `SignedArchive` record and live x86 code bytes at `0x4d3aa0`; join sends a
   GPIC serial; integrity checks can call `exit(0)`. On arm64 there is no
   `0x4d3aa0` image. The server may reject or ban mismatched clients.
2. **GTA address calls and hooks.** 18 byte hooks, ~200 patch addresses and 941
   GTA address references assume the PC 1.0 x86 layout. Re-expressing all of
   them as source-level changes changes timing and edge behavior (damage,
   projectiles, line of sight, animation, custom models, text).
3. **Renderer and UI rewrite.** SA-MP's overlay is built on D3D9 device hooks
   and DXUT (77 files, ~18.3k lines). The Android port uses GL ES 2/RWMBR and
   Java views; chat, scoreboard, dialog, textdraw, nametag and 3D labels need
   a new draw path and input handling.
4. **RakNet on arm64 Android.** 50,209 lines of old RakNet with Winsock types,
   packing, x86 asm macros and datagram obfuscation/port key. No network layer
   exists in the target yet. It must compile for arm64 and exchange packets
   with real 0.3.DL servers.
5. **Platform/lifecycle integration.** 190 Win32 client calls and 38 RakNet
   calls cover threads, timing, file paths, cache folders, input, HTTP and audio
   streams. Android lifecycle, SDL render thread, OpenAL thread and touch
   input can differ from the Windows client and cause races or hangs.
