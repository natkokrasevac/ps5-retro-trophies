# ps5-retro-trophies

Standalone PlayStation 5 payload that brings **RetroAchievements** directly into
the PS5's native Trophy system for retro game forwarders — complete with Home
Screen Trophy Cards, full PS5 Trophy Lists, automatic sync when you exit a game,
native PS5 trophy popups + chime, and a built-in Web Dashboard.

![Native PS5 Trophy List for a retro game](screenshots/trophies.png)

| | |
| --- | --- |
| ![PS5 Home Screen Trophy Card](screenshots/ps5_home.png) | ![PS5 Retro Trophies Web Dashboard (port 9095)](screenshots/web_ui.png) |

## Features

- **Native PS5 Trophy Cards & Trophy Lists**: View unlocked/locked achievements,
  icons, descriptions, and progress percentages directly on the PS5 Home Screen
  and in the native PS5 Trophies menu.
- **Automatic Sync-on-Exit & Native Popups**: Unlocks earned in your emulator
  appear as real PS5 trophy notifications with the native chime as soon as you
  return to the Home Screen.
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
  all state under `/data/ps5-retro-trophies/` and automatically mirrors
  `trophy-cards.json` so RetroTile and `ps5-badge-loader` work seamlessly out of
  the box.

## How it works

1. **Injects a lightweight ShellUI hook** (`shellui_mod.elf`) into `SceShellUI`
   that dynamically hooks `libSceNpTrophy2.sprx :: sceNpTrophy2SystemListTitlesByNpTitleId`
   — zero hardcoded firmware offsets and zero JS/React/Mono hooks, so it stays
   compatible with `ps5-badge-loader` and `ZhiThemes` in any load order.
2. **Generates native PS5 Trophy packs (`NPWR8xxxx_00`)** from RetroAchievements
   game sets (`trophy2.ucp` / `TRPTITLE.DAT`), mapping each retro forwarder tile
   to its own native PS5 Trophy Card and Trophy List.
3. **Syncs automatically on game exit** — watches for any linked forwarder
   (Direct Launch or legacy handoff) to close, fetches newly unlocked
   RetroAchievements, updates `TRPTITLE.DAT`, and fires Sony's native
   `InteractiveToastTrophy` popup banner and chime on the PS5.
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
web_port = 9095
forwarders_root = /data/homebrew

# Optional (leave blank to auto-detect from PCSX2 / SwanStation / RetroArch)
ra_username =
ra_api_key =
```

## Build
Requires Docker (with `PS5_DEV_IMAGE` set to your PS5 toolchain image) and `ps5-payload-sdk` (`PS5_PAYLOAD_SDK`):
```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```
Output: `dist/ps5-retro-trophies.elf`

## Usage
Send `dist/ps5-retro-trophies.elf` to your PS5 via your payload loader (`elfldr` / Payload Manager). A notification will confirm when it is active and display the Web Dashboard URL (`http://<ps5-ip>:9095`).

## License
GPL-3.0-or-later. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
