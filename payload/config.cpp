// ps5-retro-trophies - Standalone configuration and trophies.json storage.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later

#include "config.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>

namespace rt
{

namespace
{

std::string prefixed(const std::string &root_prefix, const char *abs_path)
{
    return root_prefix.empty() ? std::string(abs_path) : (root_prefix + abs_path);
}

std::string trim(const std::string &s)
{
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])) != 0)
        ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])) != 0)
        --b;
    return s.substr(a, b - a);
}

bool parse_bool(const std::string &v, bool fallback)
{
    std::string low;
    low.reserve(v.size());
    for (char c : v)
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (low == "1" || low == "true" || low == "yes" || low == "on")
        return true;
    if (low == "0" || low == "false" || low == "no" || low == "off")
        return false;
    return fallback;
}

bool read_text(const std::string &path, std::string &out)
{
    out.clear();
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    char buf[4096];
    ssize_t n = 0;
    while ((n = ::read(fd, buf, sizeof(buf))) > 0)
        out.append(buf, static_cast<std::size_t>(n));
    ::close(fd);
    return true;
}

bool write_text_atomic(const std::string &path, const std::string &content)
{
    const std::string tmp = path + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    std::size_t off = 0;
    while (off < content.size())
    {
        const ssize_t w = ::write(fd, content.data() + off, content.size() - off);
        if (w <= 0)
        {
            ::close(fd);
            (void)::unlink(tmp.c_str());
            return false;
        }
        off += static_cast<std::size_t>(w);
    }
    ::close(fd);
    if (::rename(tmp.c_str(), path.c_str()) != 0)
    {
        (void)::unlink(tmp.c_str());
        return false;
    }
    return true;
}

bool dir_exists(const std::string &path)
{
    struct stat st = {};
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool file_exists(const std::string &path)
{
    struct stat st = {};
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::string json_escape(const std::string &s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s)
    {
        if (c == '"' || c == '\\')
        {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        }
        else if (c < 0x20)
        {
            out.push_back(' ');
        }
        else
        {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

void load_mappings_from_file(const std::string &path,
                             std::unordered_map<std::string, TrophyMapping> &by_tid,
                             bool overwrite)
{
    std::string text;
    if (!read_text(path, text) || text.empty())
        return;
    json::Value root;
    if (!json::parse(text, root) || !root.is_object())
        return;
    for (const auto &[tid, val] : root.members())
    {
        if (!val.is_object())
            continue;
        if (!overwrite && by_tid.find(tid) != by_tid.end())
            continue;
        const std::string np(val.get("np_comm_id").as_string());
        if (np.size() < 12 || np.rfind("NPWR", 0) != 0)
            continue;
        TrophyMapping m;
        m.title_id = tid;
        m.np_comm_id = np;
        m.ra_game_id = static_cast<std::uint32_t>(std::max<long>(0, val.get("ra_game_id").as_int(0)));
        m.title = std::string(val.get("title").as_string());
        by_tid[tid] = std::move(m);
    }
}

bool write_mappings_file(const std::string &path,
                         const std::unordered_map<std::string, TrophyMapping> &by_tid)
{
    std::vector<std::string> keys;
    keys.reserve(by_tid.size());
    for (const auto &[tid, _] : by_tid)
        keys.push_back(tid);
    std::sort(keys.begin(), keys.end());

    std::string out = "{\n";
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        const TrophyMapping &m = by_tid.at(keys[i]);
        out += "  \"";
        out += json_escape(m.title_id);
        out += "\": {\"np_comm_id\": \"";
        out += json_escape(m.np_comm_id);
        out += "\", \"ra_game_id\": ";
        out += std::to_string(m.ra_game_id);
        out += ", \"title\": \"";
        out += json_escape(m.title);
        out += "\"}";
        if (i + 1 < keys.size())
            out += ",";
        out += "\n";
    }
    out += "}\n";
    return write_text_atomic(path, out);
}

std::int64_t stat_fp(const std::string &path)
{
    struct stat st = {};
    if (::stat(path.c_str(), &st) != 0)
        return 0;
    return static_cast<std::int64_t>(st.st_mtime) ^
           (static_cast<std::int64_t>(st.st_size) << 32);
}

} // namespace

void ensure_storage_layout(const std::string &root_prefix)
{
    (void)::mkdir(prefixed(root_prefix, kDataDir).c_str(), 0777);
    (void)::mkdir(prefixed(root_prefix, kBackupsDir).c_str(), 0777);
    (void)::mkdir(prefixed(root_prefix, kCacheDir).c_str(), 0777);

    const std::string cfg_path = prefixed(root_prefix, kSettingsPath);
    if (!file_exists(cfg_path))
    {
        Config def;
        // Seed RA credentials from legacy Forwarder Manager settings on first run if available.
        std::string legacy;
        if (read_text(prefixed(root_prefix, kLegacySettingsPath), legacy))
        {
            std::size_t pos = 0;
            while (pos < legacy.size())
            {
                const std::size_t nl = legacy.find('\n', pos);
                const std::string line =
                    trim(legacy.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
                pos = nl == std::string::npos ? legacy.size() : nl + 1;
                const std::size_t eq = line.find('=');
                if (eq == std::string::npos)
                    continue;
                const std::string k = trim(line.substr(0, eq));
                const std::string v = trim(line.substr(eq + 1));
                if (k == "ra_username" && !v.empty())
                    def.ra_username = v;
                else if (k == "ra_api_key" && !v.empty())
                    def.ra_api_key = v;
                else if (k == "ra_hardcore_only")
                    def.hardcore_only = parse_bool(v, def.hardcore_only);
                else if (k == "ra_native_toasts")
                    def.native_trophy_popups = parse_bool(v, def.native_trophy_popups);
                else if (k == "forwarders_root" && !v.empty())
                    def.forwarders_root = v;
            }
        }
        (void)save_config(def, root_prefix);
    }
}

Config load_config(const std::string &root_prefix)
{
    ensure_storage_layout(root_prefix);
    Config cfg;
    std::string text;
    if (!read_text(prefixed(root_prefix, kSettingsPath), text))
        return cfg;

    std::size_t pos = 0;
    while (pos < text.size())
    {
        const std::size_t nl = text.find('\n', pos);
        const std::string line =
            trim(text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = nl == std::string::npos ? text.size() : nl + 1;
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[')
            continue;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = trim(line.substr(0, eq));
        const std::string v = trim(line.substr(eq + 1));
        if (k == "sync_on_exit")
            cfg.sync_on_exit = parse_bool(v, cfg.sync_on_exit);
        else if (k == "native_trophy_popups")
            cfg.native_trophy_popups = parse_bool(v, cfg.native_trophy_popups);
        else if (k == "hardcore_only")
            cfg.hardcore_only = parse_bool(v, cfg.hardcore_only);
        else if (k == "startup_toast")
            cfg.startup_toast = parse_bool(v, cfg.startup_toast);
        else if (k == "web_port")
        {
            const int p = std::atoi(v.c_str());
            if (p >= 0 && p <= 65535)
                cfg.web_port = p;
        }
        else if (k == "forwarders_root" && !v.empty())
            cfg.forwarders_root = v;
        else if (k == "ra_username")
            cfg.ra_username = v;
        else if (k == "ra_api_key")
            cfg.ra_api_key = v;
    }
    return cfg;
}

bool save_config(const Config &cfg, const std::string &root_prefix)
{
    (void)::mkdir(prefixed(root_prefix, kDataDir).c_str(), 0777);
    std::string out;
    out += "# ps5-retro-trophies configuration\n";
    out += "# Changes take effect immediately (no payload reload needed, except web_port).\n\n";
    out += "sync_on_exit = " + std::string(cfg.sync_on_exit ? "1" : "0") + "\n";
    out += "native_trophy_popups = " + std::string(cfg.native_trophy_popups ? "1" : "0") + "\n";
    out += "hardcore_only = " + std::string(cfg.hardcore_only ? "1" : "0") + "\n";
    out += "startup_toast = " + std::string(cfg.startup_toast ? "1" : "0") + "\n";
    out += "web_port = " + std::to_string(cfg.web_port) + "\n";
    out += "forwarders_root = " + (cfg.forwarders_root.empty() ? std::string("/data/homebrew") : cfg.forwarders_root) + "\n\n";
    out += "# Optional RetroAchievements credentials (leave blank to auto-detect from emulators)\n";
    out += "ra_username = " + cfg.ra_username + "\n";
    out += "ra_api_key = " + cfg.ra_api_key + "\n";
    return write_text_atomic(prefixed(root_prefix, kSettingsPath), out);
}

std::vector<TrophyMapping> load_trophy_mappings(const std::string &root_prefix)
{
    std::unordered_map<std::string, TrophyMapping> by_tid;
    load_mappings_from_file(prefixed(root_prefix, kLegacyCardsJsonPath), by_tid, true);
    load_mappings_from_file(prefixed(root_prefix, kTrophiesJsonPath), by_tid, true);

    std::vector<TrophyMapping> out;
    out.reserve(by_tid.size());
    for (auto &[_, m] : by_tid)
        out.push_back(std::move(m));
    std::sort(out.begin(), out.end(),
              [](const TrophyMapping &a, const TrophyMapping &b) { return a.title_id < b.title_id; });
    return out;
}

bool upsert_trophy_mapping(const TrophyMapping &entry, const std::string &root_prefix)
{
    if (entry.title_id.empty() || entry.np_comm_id.size() < 12)
        return false;
    (void)::mkdir(prefixed(root_prefix, kDataDir).c_str(), 0777);

    std::unordered_map<std::string, TrophyMapping> by_tid;
    load_mappings_from_file(prefixed(root_prefix, kLegacyCardsJsonPath), by_tid, true);
    load_mappings_from_file(prefixed(root_prefix, kTrophiesJsonPath), by_tid, true);
    by_tid[entry.title_id] = entry;

    const bool ok = write_mappings_file(prefixed(root_prefix, kTrophiesJsonPath), by_tid);
    // Mirror into legacy Forwarder Manager path if directory exists (keeps ps5-badge-loader in sync).
    if (dir_exists(prefixed(root_prefix, kLegacyFmDir)))
        (void)write_mappings_file(prefixed(root_prefix, kLegacyCardsJsonPath), by_tid);
    return ok;
}

bool reassign_trophy_mapping(const std::string &np_comm_id, const std::string &new_title_id,
                             std::uint32_t ra_game_id, const std::string &title,
                             const std::string &root_prefix)
{
    if (np_comm_id.size() < 12 || new_title_id.size() != 9)
        return false;
    (void)::mkdir(prefixed(root_prefix, kDataDir).c_str(), 0777);

    std::unordered_map<std::string, TrophyMapping> by_tid;
    load_mappings_from_file(prefixed(root_prefix, kLegacyCardsJsonPath), by_tid, true);
    load_mappings_from_file(prefixed(root_prefix, kTrophiesJsonPath), by_tid, true);

    std::uint32_t keep_ra_id = ra_game_id;
    std::string keep_title = title;
    for (auto it = by_tid.begin(); it != by_tid.end();)
    {
        if (it->second.np_comm_id == np_comm_id)
        {
            if (keep_ra_id == 0)
                keep_ra_id = it->second.ra_game_id;
            if (keep_title.empty())
                keep_title = it->second.title;
            it = by_tid.erase(it);
        }
        else
        {
            ++it;
        }
    }

    TrophyMapping m;
    m.title_id = new_title_id;
    m.np_comm_id = np_comm_id;
    m.ra_game_id = keep_ra_id;
    m.title = keep_title;
    by_tid[new_title_id] = std::move(m);

    const bool ok = write_mappings_file(prefixed(root_prefix, kTrophiesJsonPath), by_tid);
    if (dir_exists(prefixed(root_prefix, kLegacyFmDir)))
        (void)write_mappings_file(prefixed(root_prefix, kLegacyCardsJsonPath), by_tid);
    return ok;
}

bool remove_trophy_mapping(const std::string &title_or_npwr, const std::string &root_prefix)
{
    if (title_or_npwr.empty())
        return false;

    auto remove_from = [&](const std::string &path) {
        if (!file_exists(path))
            return;
        std::unordered_map<std::string, TrophyMapping> by_tid;
        load_mappings_from_file(path, by_tid, true);
        bool changed = false;
        for (auto it = by_tid.begin(); it != by_tid.end();)
        {
            if (it->first == title_or_npwr || it->second.np_comm_id == title_or_npwr)
            {
                it = by_tid.erase(it);
                changed = true;
            }
            else
            {
                ++it;
            }
        }
        if (changed)
            (void)write_mappings_file(path, by_tid);
    };

    remove_from(prefixed(root_prefix, kTrophiesJsonPath));
    remove_from(prefixed(root_prefix, kLegacyCardsJsonPath));
    return true;
}

std::int64_t mappings_fingerprint(const std::string &root_prefix)
{
    const std::int64_t a = stat_fp(prefixed(root_prefix, kTrophiesJsonPath));
    const std::int64_t b = stat_fp(prefixed(root_prefix, kLegacyCardsJsonPath));
    return a ^ (b * 1315423911LL);
}

} // namespace rt
