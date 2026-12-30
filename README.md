# ps5-retro-trophies

Standalone PlayStation 5 payload that brings **RetroAchievements** directly into
the PS5's native Trophy system for retro game forwarders — complete with Home
Screen Trophy Cards, Control Center Trophy Cards (while online), full PS5 Trophy
Lists, live gameplay & sync-on-exit tracking, native PS5 trophy popups + chime,
and a built-in Web Dashboard.

![Native PS5 Trophy List for a retro game](screenshots/trophies.png)

| | |
| --- | --- |
| ![PS5 Home Screen Trophy Card](screenshots/ps5_home.png) | ![PS5 Retro Trophies Web Dashboard (port 9095)](screenshots/web_ui.png) |

## Features

- **Native PS5 Home Screen & Control Center Trophy Cards**: View unlocked/locked
  achievements, icons, descriptions, and progress percentages on the PS5 Home
  Screen, in the native PS5 Trophies menu, and in the **Control Center** while
  **Connect to the Internet** stays ON (compatible with RetroAchievements and
  Remote Play). Supports opening the full Trophy List and **Pin to Side**
  directly from Control Center. *(Note: Sony natively disables per-trophy
  "Start Tracking" whenever signed out of PSN, for both retail and forwarder
  titles.)*
- **Live Gameplay & Sync-on-Exit with Native Popups**: Polls RetroAchievements
  while you play (every 10 seconds) and again when you exit a game, firing real
  PS5 trophy notifications with the native chime. Manual syncs from the Web
  Dashboard stay silent.
- **Embedded Web Dashboard (`http://<ps5-ip>:9095`)**:
  - Browse installed retro trophy sets and inspect individual trophies.
  - Create new trophy sets by browsing `/data/homebrew` forwarders and searching
    RetroAchievements by game title or RA Game ID.
  - Sync a single game or all linked games on demand.
  - Safely delete retro trophy sets (restricted to `NPWR8xxxx_00` IDs only).
  - Backup and restore your retro trophy data.
  - Edit settings and view live payload logs.
- **Zero-Config Credential Auto-Detection**: Leave `ra_username` and
  `ra_api_key` blank to automatically pick up your RetroAchievements login from
  installed emulators (PS5SX2 / PCSX2, SwanStation, RetroArch).
- **100% Standalone (with RetroTile & `ps5-badge-loader` integration)**: Stores
  all state under `/data/ps5-retro-trophies/` (`trophies.json`), reuses
  RetroTile's RA game-list cache when present, and mirrors changes to
  `/data/forwarder-manager/trophy-cards.json` if that directory exists so
  RetroTile and `ps5-badge-loader` stay in sync out of the box.

## How it works

1. **Injects a lightweight ShellUI module** (`shellui_mod.elf`) into `SceShellUI`
   using 100% native C-API detours — zero hardcoded firmware offsets and zero
   JS/React/Mono hooks, so it stays compatible with RetroTile and
   `ps5-badge-loader` in any load order:
   - `libSceNpTrophy2.sprx :: sceNpTrophy2SystemListTitlesByNpTitleId` — maps
     forwarder `PPSA9xxxx` title IDs to their generated `NPWR8xxxx_00` trophy sets.
   - `libSceNpManager.sprx :: sceNpManagerIntGetSigninState` (strictly scoped to
     VSH/RNPS UI modules) + a one-shot `NpStateManager` signed-out notification
     when PSN sign-in is active — activates Sony's native Control Center offline
     Trophy Card path (`ConsolidatedOfflineTrophyUam`) without touching
     `libSceNetCtl`, RetroAchievements, or Remote Play.
2. **Generates native PS5 Trophy packs (`NPWR8xxxx_00`)** from RetroAchievements
   game sets (`TROPHY.UCP` / `TRPTITLE.DAT`), mapping each retro forwarder tile
   to its own native PS5 Trophy Card and Trophy List.
3. **Syncs automatically during gameplay and on game exit** — watches for any
   linked forwarder (Direct Launch or legacy handoff), polls RetroAchievements
   live while running and once more on exit, updates `TRPTITLE.DAT`, and fires
   Sony's native `InteractiveToastTrophy` popup banner and chime on the PS5.
4. **Runs an embedded Web Dashboard (`http://<ps5-ip>:9095`)** so you can manage
   everything from a PC or phone without touching config files (automatically
   falls back to the next free port if `9095` is busy).

## Configuration (`/data/ps5-retro-trophies/settings.ini`)
Auto-created on first run with defaults:
```ini
sync_on_exit = 1
native_trophy_popups = 1
hardcore_only = 0
startup_toast = 1
web_port = 9095 # 0 = disable web dashboard
forwarders_root = /data/homebrew

# Optional (leave blank to auto-detect from PS5SX2 / PCSX2 / SwanStation / RetroArch)
ra_username =
ra_api_key =
```

## Tested Firmwares

| Firmware | Status |
| --- | --- |
| 13.60 | ✅ |

## Build
Requires Docker (`PS5_DEV_IMAGE`, defaults to `ps5-payload-dev:latest`) and `ps5-payload-sdk` (`PS5_PAYLOAD_SDK`, defaults to `..\ps5-payload-sdk`):
```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```
Output: `dist/ps5-retro-trophies.elf`

## Usage
Send `dist/ps5-retro-trophies.elf` to your PS5 via your payload loader (`elfldr` / Payload Manager). A notification will confirm when it is active and display the Web Dashboard URL (`http://<ps5-ip>:9095`).

## License
GPL-3.0-or-later. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
