# Changelog

## 1.6.2 — Scrap Mechanic 1.1

- **Works with Scrap Mechanic 1.1** (1.1.0.917).
- **Fixed: Steam achievements** stopped counting with mods on 1.1, because the
  game's code around that switch changed.
- **The network fix and fast physics step aside on 1.1 and later.** The game now
  has both itself: a player who falls behind the host catches up on their own,
  and Options → Gameplay → Physics Quality has "Fast" settings. Replacing the
  solver would have overridden that choice. On older game versions both fixes
  work as before.
- No API changes (still version 5): existing mods keep working unchanged.

## 1.6.1 — co-op fix

- **Fixed: joining a friend's world could fail with "Invalid checksum for
  .../Data/Particles/particles.json"** when both players use mods that change
  game files (WeaponsX, for example). The game checksums some data files right
  at start-up. On a fast PC it read them before SMLoader had applied the mods'
  changes, so that player's game kept the checksums of the unmodded files and
  the host refused them.
- SMLoader now holds the game's file reads at start-up until every mod and its
  content are ready. That usually takes less than a second, and the game goes
  on after 20 seconds whatever happens. `loader.log` shows a line
  `start-up gate: open ...` when it is done.
- The overlay hook (WokyMenu, SMJobsSystem and other overlays) now waits for that
  as well, so it still goes in after the Steam overlay's.
- Nothing changes for mods: the API is the same (version 5).
- Every player in a co-op game should update.

## Installer for 1.6.0

- **SMLoader-Setup-v1.6.0.exe**: one file that installs the same loader as the
  zip. It finds Scrap Mechanic through Steam, tells which SMLoader version is
  installed and updates it, keeps a `winmm.dll` from another tool as a backup
  (put back on uninstall), and can add the example mods.
- SMLoader now shows up in Windows' *Apps & features*. Uninstalling removes
  `winmm.dll` and keeps your mods unless you choose to recycle the `SMLoader`
  folder.
- Silent mode for scripts (`/S`, `/uninstall`, `/examples`, `/purge`, `/D=`).
- The loader itself is unchanged: the installer carries the published 1.6.0
  `winmm.dll`, byte for byte.

## 1.6.0 — SMModsMenu

- **A MODS button in the pause menu**, under UNSTUCK (in Challenge mode under
  RESTART). It opens a page in the style of the game's Options where every mod
  can have its own settings.
- **SMModsMenu SDK** for mod makers: on/off, sliders, choices, texts, keys,
  colours, buttons, headings and paragraphs, from Lua (`SMModsMenu`) or C++
  (`MenuAddPage`, `MenuAddOption`, ..., API version 5). Values are saved in
  `SMLoader\config\`. Options can depend on each other, follow the host in co-op,
  or ask for a restart. See [docs/MODSMENU.md](docs/MODSMENU.md) and the MenuDemo
  example.
- **SMLoader's own page:** the switches from `loader.ini`, and one for every
  installed mod to turn it on or off.
- The button needs no changed game files: a loader without mods still counts as
  an unmodified game.
- Existing mods keep working unchanged.

## 1.5.1 — DevCommands fix

- **DevCommands no longer turns off the main quests.** It left the game's
  developer flag on, so the first quest (and every quest after it) never
  started, new worlds skipped the intro, and new players got the developer spawn
  point and items. The flag is now only on while the chat commands are
  registered. In worlds where the quest never started, it starts the next time
  you load them.
- Only the host gets the developer commands now, as documented. Before, players
  who joined got them too.
- The loader itself is unchanged apart from its version number. You only need
  this update if you use DevCommands.

## 1.5.0 — SMContent and SMAudio

- **SMContent:** mods can add or edit the game's data files in memory (parts,
  tools, projectiles, effects, recipes, texts, icons) with `ContentAdd`,
  `ContentEdit` and `ContentAddIcon` (API version 4). Several mods can edit the
  same file. Works alongside SMWaystones 1.0, which has its own copy of this.
  - Meshes and textures too. The game converts them once; the result is kept
    in `SMLoader\content\cache`, never in the game's own cache.
  - An edit that would leave a file with invalid JSON is skipped and logged.
- **SMAudio:** mods can play their own sound files (`.ogg`, `.wav`, `.mp3`)
  through the game's sound engine, in 3D and under the player's volume sliders:
  `AudioAdd` (C++) and the `SMAudio` table (Lua).
- Fixed a rare crash at startup when a mod hooks a game import: the hook could
  run before its "original" pointer was set.
- The loader now only starts inside `ScrapMechanic.exe`. The game's other
  programs (such as the crash reporter) also loaded it, which overwrote
  `loader.log` and could crash them.
- Existing mods keep working unchanged.

## 1.4.0 — Game fixes

- **Network fix:** when you join someone's world, network packets are handled
  as they arrive instead of being postponed, so you don't fall behind the host.
  The idea comes from Scrap-Mods' networking-fix; the patch was written for
  SMLoader. Not yet tested in co-op on 1.0.7a. Off with `NetworkFix=0`.
- **Fast physics:** FastPhysics' constraint solver is built in: the same
  algorithm as the game's, about 3 times faster on big creations with many
  joints, results within 0.1% of the game's. Off with `FastPhysics=0`.
  - FastPhysics' reflection-probe and navmesh patches are not included: the
    game fixed both itself in 1.0.7.
- Each fix checks the game's code first and leaves it alone if it doesn't
  recognise it. Settings are in the new `[fixes]` section of `loader.ini`.
- No API changes (still version 3): existing mods keep working unchanged.

## 1.3.0 — Steam achievements

- **Steam achievements stay on** when a mod changes the game's data files, for
  example by adding a part. The game normally stops counting them in that case.
  - Only that one switch is affected: the multiplayer file checks and the
    game's own achievement rules (such as which game modes count) are unchanged.
  - Turn it off with `Achievements=0` in `loader.ini`.
- No API changes (still version 3): existing mods keep working unchanged.

## 1.2.0 — SMPlayerData, SMEvents and SMExtensions

- **SMPlayerData:** persistent player statistics and progression, built into
  the loader and saved in the world. Every world gets a global `SMData` table
  (Lua), and native mods get `DataGet` / `DataSet` / `DataAdd` / `DataAddXP` /
  `DataUnlock` (API version 3).
  - Automatic stats: playtime, sessions, distance walked and driven. In
    Survival also deaths, damage taken, robot kills (per type), robot damage,
    crops harvested and food eaten.
  - Per-player mod data (private or published), XP with level curves,
    level-up events and unlocks.
  - Leaderboards, including offline players on the host.
  - Each player's own record is synced to them; everyone's stats and published
    keys are synced to all players.
  - Guide: `docs/PLAYERDATA.md`.
- **SMEvents:** one event bus shared by Lua mods (`SMEvents`), native mods
  (`EventOn` / `EventOff` / `EventEmit` / `EventEmitTo`) and the SDK.
  - Priorities, `once`, and `*` patterns.
  - Lua tables reach C++ as JSON and C++ JSON reaches Lua as tables.
  - Networked events over SMNetworking.
  - Built-in events: `world.loaded`, `world.closed`, `net.connected`,
    `player.joined`, `player.left`, `player.death`, `player.damaged`,
    `robot.killed`, `crop.harvested`, `food.eaten`, `data.levelUp`,
    `data.unlock`.
  - Guide: `docs/EVENTS.md`.
- **SMExtensions:** more functionality for Lua (`SMX`).
  - Native functions callable from Lua (`ExtRegister` / `ExtRegisterRaw` →
    `SMX.fn.<mod>.<name>`).
  - Timers (client or host).
  - Hotkeys (only while the game is focused).
  - A private, token-protected folder per mod (`SMLoader\data\<mod>\`) with
    JSON and config helpers.
  - `setmetatable` / `rawget` / `compile`.
  - Table, string and math utilities, `pretty`, `crc32`, `base64`, a
    high-resolution clock, `date`, `profile` and `log`.
  - `WorldState()` gives native mods the world's Lua state.
  - Guide: `docs/EXTENSIONS.md`.
- **SMNetworking:** `SMNet.onServerTick` / `SMNet.onClientTick` (per-tick
  listeners without wrapping) and `SMNet.addCallbackHook` for Lua.
- New examples: **DataDemo** (native SMPlayerData), **EventDemo** (native
  SMEvents) and **ExtDemo** (SMExtensions).
- API version 3. Mods built for 1.0.0 and 1.1.0 keep working unchanged.

## 1.1.0 — SMNetworking

- **SMNetworking:** tools for multiplayer mods that stay in sync, built into
  the loader. Every world gets a global `SMNet` table (Lua) and native mods get
  `NetRegister` / `NetOn` / `NetSend` / `NetGetStatus` (API version 2).
  - Messages: client → host, host → player, host → everyone, and player →
    everyone (relayed by the host).
  - Requests with replies and timeouts.
  - Host-owned shared state, mirrored to every player, including late
    joiners.
  - A roster of players and their mods, plus `SMNet.isReady(mod)` /
    `SMNet.missing(mod)`.
  - A handshake, so players without SMLoader are never sent mod traffic.
  - `SMNet.json` encoder and decoder.
  - Guide: `docs/NETWORKING.md`.
- **Callback hooks** (`AddCallbackHook`): run a Lua function before any game
  callback without wrapping it, so several mods can hook the same callback
  safely.
- New example: **NetDemo** (native networking).
- Release builds no longer embed local build paths.
- API version 2. Mods built for 1.0.0 keep working unchanged.

## 1.0.0 — first release

- `winmm.dll` proxy loader for Scrap Mechanic 1.0.7a (Steam, x64).
- Loads native mods from `SMLoader\mods\*.dll` (`SMMod_Init` entry point).
- Lua access: tracks the game's LuaJIT states. Mods can run Lua at safe points
  (`QueueLua`/`QueueJob`) or inside a named game callback, so `sm.*` calls are
  allowed (`QueueLuaIn`).
- `OnScriptLoad`: read or rewrite any game script as it compiles. File
  overrides go in `SMLoader\overrides\`.
- `PatchImport`: redirect the game's imports. When several mods hook the same
  import, the hooks chain.
- `AddPresentCallback`: one shared D3D11 `Present` hook for overlay mods. It is
  safe alongside the Steam overlay.
- Crash reporter: `loader.log` records the faulting module and a stack trace.
- Examples: HelloMod (template), LuaConsole (developer console + named pipe),
  DevCommands (script-patching example).
