// ps5-retro-trophies - Standalone configuration and trophies.json storage.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rt
{

inline constexpr const char *kDataDir = "/data/ps5-retro-trophies";
inline constexpr const char *kSettingsPath = "/data/ps5-retro-trophies/settings.ini";
inline constexpr const char *kTrophiesJsonPath = "/data/ps5-retro-trophies/trophies.json";
inline constexpr const char *kLogPath = "/data/ps5-retro-trophies/ps5-retro-trophies.log";
inline constexpr const char *kPidPath = "/data/ps5-retro-trophies/watcher.pid";
inline constexpr const char *kBackupsDir = "/data/ps5-retro-trophies/backups";
inline constexpr const char *kCacheDir = "/data/ps5-retro-trophies/ra-cache";

// Legacy Forwarder Manager paths (read as fallback, mirrored if dir exists for ps5-badge-loader).
inline constexpr const char *kLegacyFmDir = "/data/forwarder-manager";
inline constexpr const char *kLegacyCardsJsonPath = "/data/forwarder-manager/trophy-cards.json";
inline constexpr const char *kLegacySettingsPath = "/data/forwarder-manager/settings.txt";

struct Config
{
    bool sync_on_exit = true;
    bool native_trophy_popups = true;
    bool hardcore_only = false;
    bool startup_toast = true;
    int web_port = 9095; // 0 = disable web dashboard
    std::string forwarders_root = "/data/homebrew";
    std::string ra_username;
    std::string ra_api_key;
};

struct TrophyMapping
{
    std::string title_id;   // e.g. "PPSA99320"
    std::string np_comm_id; // e.g. "NPWR80924_00"
    std::uint32_t ra_game_id = 0;
    std::string title;
};

// Ensure /data/ps5-retro-trophies/ and default settings.ini exist.
void ensure_storage_layout(const std::string &root_prefix = {});

// Load /data/ps5-retro-trophies/settings.ini (auto-creating defaults if missing).
Config load_config(const std::string &root_prefix = {});

// Write /data/ps5-retro-trophies/settings.ini atomically.
bool save_config(const Config &cfg, const std::string &root_prefix = {});

// Load merged trophy mappings: trophies.json takes precedence over legacy trophy-cards.json.
std::vector<TrophyMapping> load_trophy_mappings(const std::string &root_prefix = {});

// Insert or update a mapping in trophies.json (and mirror into legacy trophy-cards.json if
// /data/forwarder-manager exists so ps5-badge-loader stays in sync).
bool upsert_trophy_mapping(const TrophyMapping &entry, const std::string &root_prefix = {});

// Reassign an existing np_comm_id to `new_title_id` (removing any previous title_id pointing to
// the same np_comm_id) in both trophies.json and legacy trophy-cards.json.
bool reassign_trophy_mapping(const std::string &np_comm_id, const std::string &new_title_id,
                             std::uint32_t ra_game_id, const std::string &title,
                             const std::string &root_prefix = {});

// Remove a mapping by title_id OR np_comm_id from trophies.json (and legacy trophy-cards.json).
bool remove_trophy_mapping(const std::string &title_or_npwr, const std::string &root_prefix = {});

// Combined mtime+size fingerprint across trophies.json and legacy trophy-cards.json.
std::int64_t mappings_fingerprint(const std::string &root_prefix = {});

} // namespace rt
