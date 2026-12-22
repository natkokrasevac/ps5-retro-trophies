// ps5-retro-trophies - Standalone RetroAchievements client & trophy set manager.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ra_client
{

struct DetectedCreds
{
    std::string username;
    std::string token;
    std::string api_key;
    std::string source; // "settings.ini", "PS5SX2", "RetroArch", etc.

    bool usable() const
    {
        return !username.empty() && (!api_key.empty() || !token.empty());
    }
};

struct ForwarderInfo
{
    std::string title_id;
    std::string title;
    std::string target;
    std::string rom_path;
    int console_id = 0;
    bool ra_supported = false;
    bool has_trophies = false;
    std::string np_comm_id;
    std::uint32_t ra_game_id = 0;
};

struct GameCandidate
{
    std::uint32_t ra_game_id = 0;
    std::string title;
    int num_achievements = 0;
};

struct CreateResult
{
    bool ok = false;
    std::uint32_t ra_game_id = 0;
    std::string np_comm_id;
    std::string game_title;
    int trophy_count = 0;
    int unlocked_count = 0;
    int newly_unlocked = 0;
    std::string error;
};

struct BatchSyncResult
{
    bool ok = false;
    int synced_games = 0;
    int failed_games = 0;
    int newly_unlocked = 0;
    std::string error;
};

using LogFn = std::function<void(const char *)>;

// Detect credentials from emulator configs on /data/ (without overlaying settings.ini).
DetectedCreds detect_emulator_creds(const std::string &root_prefix = {});

// Resolve effective credentials (settings.ini overrides emulator configs).
DetectedCreds resolve_creds(const rt::Config &cfg, const std::string &root_prefix = {});

// True only for the 12 RA-capable emulators.
bool is_ra_emulator(const std::string &target_title_id);

// Infer RA Console ID from target emulator + ROM extension (0 if unknown).
int console_id_for_target(const std::string &target_title_id, const std::string &rom_path);

// Scan forwarders_root for installed forwarders and annotate with current trophy mappings.
std::vector<ForwarderInfo> list_forwarders(const rt::Config &cfg,
                                           const std::string &root_prefix = {});

// Search RetroAchievements games for `console_id` matching `query` (uses Web API key + local cache).
bool search_games(const rt::Config &cfg, int console_id, const std::string &query,
                  std::vector<GameCandidate> &out_candidates, std::string &error,
                  const std::string &root_prefix = {});

// Create (or regenerate + sync) a native PS5 trophy set for `title_id` from `ra_game_id`.
CreateResult create_trophy_set(const rt::Config &cfg, const std::string &title_id,
                               std::uint32_t ra_game_id, const std::string &title_override,
                               const LogFn &log_fn = {}, const std::string &root_prefix = {});

// Sync all installed retro trophy sets from RetroAchievements.
BatchSyncResult sync_all_sets(const rt::Config &cfg, const LogFn &log_fn = {},
                              const std::string &root_prefix = {});

// Delete a retro trophy set (accepts either PPSA title_id or NPWR8xxxx_00).
bool delete_trophy_set(const rt::Config &cfg, const std::string &id_or_npwr,
                       std::string &out_removed_npwr, std::string &error,
                       const std::string &root_prefix = {});

} // namespace ra_client
