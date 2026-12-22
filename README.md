# ps5-retro-trophies

Standalone PlayStation 5 payload that brings **native PS5 Trophy Cards, Trophy Lists, automatic RetroAchievements sync-on-exit, native PS5 trophy popups + chime, and a built-in Web Dashboard** to retro game forwarders.

## Features
- **Native PS5 Trophy Cards & Lists** — hooks `libSceNpTrophy2.sprx :: sceNpTrophy2SystemListTitlesByNpTitleId` dynamically (zero hardcoded offsets, zero JS/React/Mono hooks, fully compatible with `ps5-badge-loader` and `ZhiThemes` in any load order).
- **Embedded Web Dashboard (`http://<ps5-ip>:9095`)** — view installed retro trophy sets & individual trophies, create new trophy sets (browse `/data/homebrew` forwarders, search RetroAchievements by title or ID), sync one/all games, delete sets (`NPWR8xxxx_00` only), backup & restore, edit settings, and view live logs. Automatically falls back to the next free port if `9095` is busy.
- **Automatic Sync-on-Exit + Native PS5 Trophy Popups** — detects when a synced forwarder (Direct Launch or legacy handoff) closes, fetches newly unlocked RetroAchievements, updates `TRPTITLE.DAT`, and triggers Sony's native `InteractiveToastTrophy` banner + chime.
- **100% Standalone** — stores all configuration and state under `/data/ps5-retro-trophies/` (auto-creates `settings.ini` on first launch). Also reads/mirrors `/data/forwarder-manager/trophy-cards.json` when present so Forwarder Manager and `ps5-badge-loader` work seamlessly out of the box.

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
