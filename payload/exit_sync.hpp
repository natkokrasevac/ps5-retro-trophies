// ps5fwdgen - Automatic RetroAchievements trophy sync on forwarder exit.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace exit_sync
{

struct UnlockEntry
{
    std::uint32_t trophy_id = 0; // 1..127 (0 = platinum auto-unlocked)
    std::int64_t unix_time = 0;  // UTC unix seconds (0 = current time)
};

struct SyncOutcome
{
    bool ok = false;
    int newly_unlocked = 0;
    int total_unlocked = 0;
    bool native_toasts_sent = false;
    std::string game_title;
    std::string np_comm_id;
    std::string error;
};

using LogFn = std::function<void(const char *msg)>;
using NotifyFn = std::function<void(const char *msg)>;
using HttpGetFn = std::function<bool(const std::string &url, std::string &out_body,
                                     int &out_status, std::string &out_err)>;

// Low-level TRPTITLE.DAT unlock helper (shared by PS5 runtime and host unit tests).
bool apply_unlocks_to_trptitle_file(const std::string &trptitle_path,
                                    const std::vector<UnlockEntry> &unlocks,
                                    std::vector<std::uint32_t> &out_newly_unlocked_ids,
                                    int &out_total_unlocked, int &out_progress_percent,
                                    int out_unlocked_by_grade[5], std::string &error);

// End-to-end exit sync for one forwarder Title ID (e.g. "PPSA99320").
// `root_prefix` is "" on PS5 or a temp directory in host unit tests.
SyncOutcome sync_title_on_exit(const std::string &title_id, const HttpGetFn &http_get,
                               const LogFn &log_fn, const std::string &root_prefix = {},
                               const std::string &user_hex_override = {});

// PS5 HTTPS GET helper using libSceHttp2 + libSceSsl + libSceNet.
bool ps5_https_get(const std::string &url, std::string &out_body, int &out_status,
                   std::string &out_err);

// Stateful watcher called from loader_main.cpp every ~2 seconds.
class ExitWatcher
{
  public:
    ExitWatcher(LogFn log_fn, NotifyFn notify_fn);
    void poll_tick();

  private:
    void refresh_tracked_titles();
    bool is_tracked(const std::string &tid) const;

    LogFn log_fn_;
    NotifyFn notify_fn_;
    std::int64_t cards_fp_ = -1;
    std::vector<std::string> tracked_titles_;
    std::string active_title_;
#if !defined(EXIT_SYNC_HOST_TEST)
    int miss_ticks_ = 0;
    std::int64_t last_live_poll_ = 0;
#endif
};

} // namespace exit_sync
