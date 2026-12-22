// ps5-retro-trophies - Standalone RetroAchievements client & trophy set manager.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ra_client.hpp"

#include "exit_sync.hpp"
#include "json.hpp"
#include "trophy2.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>

namespace ra_client
{

namespace
{

constexpr std::uint32_t kWarningAchId = 101000001u;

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

std::string to_lower(const std::string &s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::string url_encode(const std::string &s)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s)
    {
        if (std::isalnum(c) != 0 || c == '-' || c == '_' || c == '.' || c == '~')
        {
            out.push_back(static_cast<char>(c));
        }
        else
        {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

bool read_text(const std::string &path, std::string &out)
{
    out.clear();
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    char buf[8192];
    ssize_t n = 0;
    while ((n = ::read(fd, buf, sizeof(buf))) > 0)
        out.append(buf, static_cast<std::size_t>(n));
    ::close(fd);
    return true;
}

bool read_bytes(const std::string &path, std::vector<unsigned char> &out)
{
    out.clear();
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    unsigned char buf[8192];
    ssize_t n = 0;
    while ((n = ::read(fd, buf, sizeof(buf))) > 0)
        out.insert(out.end(), buf, buf + n);
    ::close(fd);
    return !out.empty();
}

bool write_bytes_atomic(const std::string &path, const void *data, std::size_t size)
{
    const std::string tmp = path + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    const auto *p = static_cast<const unsigned char *>(data);
    std::size_t off = 0;
    while (off < size)
    {
        const ssize_t w = ::write(fd, p + off, size - off);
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

bool parse_ini_kv(const std::string &path, const char *user_key, const char *token_key,
                  std::string &out_user, std::string &out_token)
{
    std::string text;
    if (!read_text(path, text))
        return false;
    std::string u, t;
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
        std::string v = trim(line.substr(eq + 1));
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
            v = v.substr(1, v.size() - 2);
        if (k == user_key && !v.empty())
            u = v;
        else if (k == token_key && !v.empty())
            t = v;
    }
    if (u.empty() || t.empty())
        return false;
    out_user = u;
    out_token = t;
    return true;
}

std::int64_t parse_ra_timestamp(std::string_view ts)
{
    if (ts.size() < 19)
        return 0;
    int y = 0, mo = 0, d = 0, hh = 0, mm = 0, ss = 0;
    char buf[32] = {};
    const std::size_t n = std::min<std::size_t>(ts.size(), sizeof(buf) - 1);
    std::memcpy(buf, ts.data(), n);
    if (std::sscanf(buf, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &hh, &mm, &ss) != 6)
        return 0;
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31)
        return 0;
    struct tm t = {};
    t.tm_year = y - 1900;
    t.tm_mon = mo - 1;
    t.tm_mday = d;
    t.tm_hour = hh;
    t.tm_min = mm;
    t.tm_sec = ss;
    return static_cast<std::int64_t>(::timegm(&t));
}

trophy2::Grade grade_for_achievement(int points, const std::string &type)
{
    if (type == "win_condition" || points >= 25)
        return trophy2::Grade::gold;
    if (type == "progression" || points >= 10)
        return trophy2::Grade::silver;
    return trophy2::Grade::bronze;
}

std::string normalize_title(const std::string &raw)
{
    std::string out;
    out.reserve(raw.size());
    bool in_paren = false;
    bool in_bracket = false;
    bool prev_space = true;
    for (unsigned char c : raw)
    {
        if (c == '(') { in_paren = true; continue; }
        if (c == ')') { in_paren = false; continue; }
        if (c == '[') { in_bracket = true; continue; }
        if (c == ']') { in_bracket = false; continue; }
        if (in_paren || in_bracket)
            continue;
        if (std::isalnum(c) != 0)
        {
            out.push_back(static_cast<char>(std::tolower(c)));
            prev_space = false;
        }
        else if (!prev_space)
        {
            out.push_back(' ');
            prev_space = true;
        }
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

std::vector<std::string> split_words(const std::string &norm)
{
    std::vector<std::string> words;
    std::size_t i = 0;
    while (i < norm.size())
    {
        while (i < norm.size() && norm[i] == ' ')
            ++i;
        std::size_t j = i;
        while (j < norm.size() && norm[j] != ' ')
            ++j;
        if (j > i)
            words.push_back(norm.substr(i, j - i));
        i = j;
    }
    return words;
}

bool is_non_retail_tag(const std::string &title)
{
    return title.find("~Hack~") != std::string::npos ||
           title.find("~Homebrew~") != std::string::npos ||
           title.find("~Prototype~") != std::string::npos ||
           title.find("~Demo~") != std::string::npos ||
           title.find("~Unlicensed~") != std::string::npos ||
           title.find("[Subset") != std::string::npos;
}

std::vector<unsigned char> fetch_or_cache_badge(const std::string &badge_name,
                                                const std::string &root_prefix)
{
    if (badge_name.empty())
        return {};
    const std::string dir = root_prefix + rt::kCacheDir + "/badges";
    (void)::mkdir((root_prefix + rt::kDataDir).c_str(), 0777);
    (void)::mkdir((root_prefix + rt::kCacheDir).c_str(), 0777);
    (void)::mkdir(dir.c_str(), 0777);
    const std::string path = dir + "/" + badge_name + ".png";
    std::vector<unsigned char> bytes;
    if (read_bytes(path, bytes))
        return bytes;
    const std::string url = "https://media.retroachievements.org/Badge/" + badge_name + ".png";
    std::string body, err;
    int status = 0;
    if (exit_sync::ps5_https_get(url, body, status, err) && !body.empty())
    {
        bytes.assign(body.begin(), body.end());
        (void)write_bytes_atomic(path, bytes.data(), bytes.size());
    }
    return bytes;
}

std::string find_tile_dir(const rt::Config &cfg, const std::string &title_id,
                          const std::string &root_prefix)
{
    std::string lnk;
    if (read_text(root_prefix + "/user/app/" + title_id + "/mount.lnk", lnk))
    {
        lnk = trim(lnk);
        if (!lnk.empty())
        {
            struct stat st = {};
            if (::stat(lnk.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
                return lnk;
        }
    }
    const std::string base = cfg.forwarders_root.empty() ? "/data/homebrew" : cfg.forwarders_root;
    return root_prefix + base + "/" + title_id;
}

} // namespace

DetectedCreds detect_emulator_creds(const std::string &root_prefix)
{
    struct Source
    {
        const char *name;
        const char *rel;
        const char *uk;
        const char *tk;
    };
    static constexpr Source kSources[] = {
        {"PS5SX2", "/PCSX2/achievements-secrets.ini", "Username", "Token"},
        {"Crux2", "/Crux2/achievements-secrets.ini", "Username", "Token"},
        {"PSSwanStation", "/PSSwanStation/settings.ini", "Username", "Token"},
        {"SwanStationPS5", "/SwanStationPS5/settings.ini", "Username", "Token"},
        {"RetroArch", "/retroarch/retroarch.cfg", "cheevos_username", "cheevos_token"},
    };
    const std::string data_root = root_prefix + "/data";
    for (const Source &s : kSources)
    {
        DetectedCreds c;
        if (parse_ini_kv(data_root + s.rel, s.uk, s.tk, c.username, c.token))
        {
            c.source = s.name;
            return c;
        }
    }
    return {};
}

DetectedCreds resolve_creds(const rt::Config &cfg, const std::string &root_prefix)
{
    DetectedCreds c = detect_emulator_creds(root_prefix);
    if (!cfg.ra_username.empty())
    {
        if (cfg.ra_username != c.username)
            c.token.clear();
        c.username = cfg.ra_username;
        c.source = "settings.ini";
    }
    if (!cfg.ra_api_key.empty())
    {
        c.api_key = cfg.ra_api_key;
        if (c.source.empty())
            c.source = "settings.ini";
    }
    return c;
}

bool is_ra_emulator(const std::string &target)
{
    return target == "PPSA99169" || target == "PPSA99203" || target == "PPSA99249" ||
           target == "PPSA99764" || target == "PPSA99248" || target == "PPSA98510" ||
           target == "PPSA99247" || target == "PPSA99922" || target == "PPSA99921" ||
           target == "PPSA99924" || target == "PPSA99925" || target == "PPSA99927";
}

int console_id_for_target(const std::string &target, const std::string &rom_path)
{
    if (target == "PPSA99203" || target == "PPSA99249")
        return 21; // PlayStation 2
    if (target == "PPSA99248" || target == "PPSA98510")
        return 12; // PlayStation
    if (target == "PPSA99764")
        return 16; // GameCube
    if (target == "PPSA99247")
        return 40; // Dreamcast
    if (target == "PPSA99922")
        return 3; // SNES
    if (target == "PPSA99921")
        return 1; // Mega Drive / Genesis
    if (target == "PPSA99924")
        return 27; // Arcade
    if (target == "PPSA99925")
        return 8; // PC Engine
    if (target == "PPSA99927")
        return 25; // Atari 2600
    if (target == "PPSA99169")
    {
        const std::string low = to_lower(rom_path);
        auto ends = [&](const char *ext) {
            const std::size_t elen = std::strlen(ext);
            return low.size() >= elen && low.compare(low.size() - elen, elen, ext) == 0;
        };
        if (ends(".nes")) return 7;
        if (ends(".sfc") || ends(".smc")) return 3;
        if (ends(".gb")) return 4;
        if (ends(".gbc")) return 6;
        if (ends(".gba")) return 5;
        if (ends(".n64") || ends(".z64") || ends(".v64")) return 2;
        if (ends(".nds")) return 18;
        if (ends(".md") || ends(".gen") || ends(".smd")) return 1;
        if (ends(".sms")) return 11;
        if (ends(".gg")) return 15;
        if (ends(".pce")) return 8;
        if (ends(".a26")) return 25;
        if (ends(".cso") || ends(".pbp")) return 41;
        if (ends(".chd") || ends(".cue") || ends(".bin")) return 12;
    }
    return 0;
}

std::vector<ForwarderInfo> list_forwarders(const rt::Config &cfg, const std::string &root_prefix)
{
    std::vector<ForwarderInfo> out;
    const std::vector<rt::TrophyMapping> maps = rt::load_trophy_mappings(root_prefix);
    std::unordered_map<std::string, rt::TrophyMapping> by_tid;
    for (const auto &m : maps)
        by_tid[m.title_id] = m;

    const std::string base =
        root_prefix + (cfg.forwarders_root.empty() ? "/data/homebrew" : cfg.forwarders_root);
    DIR *d = ::opendir(base.c_str());
    if (d == nullptr)
        return out;
    while (const dirent *ent = ::readdir(d))
    {
        const std::string tid = ent->d_name;
        if (tid.size() != 9 || tid.rfind("PPSA", 0) != 0)
            continue;
        if (tid == "PPSA99940" || tid == "PPSA99930") // skip RetroTile / legacy Forwarder Manager
            continue;
        const std::string dir = base + "/" + tid;
        struct stat st = {};
        if (::stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
            continue;

        ForwarderInfo info;
        info.title_id = tid;
        info.title = tid;

        std::string ptext;
        json::Value pjson;
        if (read_text(dir + "/sce_sys/param.json", ptext) && json::parse(ptext, pjson) &&
            pjson.is_object())
        {
            const json::Value *lp = pjson.find("localizedParameters");
            if (lp && lp->is_object())
            {
                const json::Value *en = lp->find("en-US");
                if (en && en->is_object())
                {
                    const std::string t(en->get("titleName").as_string());
                    if (!t.empty())
                        info.title = t;
                }
            }
        }

        std::string ftext;
        json::Value fjson;
        if (read_text(dir + "/forwarder.json", ftext) && json::parse(ftext, fjson) &&
            fjson.is_object())
        {
            info.target = std::string(fjson.get("target").as_string());
            if (const json::Value *args = fjson.find("args"); args && args->is_array())
            {
                const auto &items = args->items();
                for (std::size_t i = 0; i < items.size(); ++i)
                {
                    const std::string a(items[i].as_string());
                    if (a == "--rom" && i + 1 < items.size())
                    {
                        info.rom_path = std::string(items[i + 1].as_string());
                        break;
                    }
                    if (!a.empty() && a[0] == '/' && info.rom_path.empty())
                        info.rom_path = a;
                }
            }
        }

        info.ra_supported = is_ra_emulator(info.target);
        info.console_id = console_id_for_target(info.target, info.rom_path);
        auto it = by_tid.find(tid);
        if (it != by_tid.end())
        {
            info.has_trophies = true;
            info.np_comm_id = it->second.np_comm_id;
            info.ra_game_id = it->second.ra_game_id;
        }
        out.push_back(std::move(info));
    }
    ::closedir(d);
    std::sort(out.begin(), out.end(),
              [](const ForwarderInfo &a, const ForwarderInfo &b) { return a.title < b.title; });
    return out;
}

bool search_games(const rt::Config &cfg, int console_id, const std::string &query,
                  std::vector<GameCandidate> &out_candidates, std::string &error,
                  const std::string &root_prefix)
{
    out_candidates.clear();
    if (console_id <= 0)
    {
        error = "invalid console_id";
        return false;
    }

    const std::string cache_dir = root_prefix + rt::kCacheDir;
    (void)::mkdir((root_prefix + rt::kDataDir).c_str(), 0777);
    (void)::mkdir(cache_dir.c_str(), 0777);
    const std::string cache_path = cache_dir + "/console_" + std::to_string(console_id) + ".json";
    // Also check RetroTile / legacy Forwarder Manager cache if ours doesn't exist yet.
    const std::string retrotile_cache =
        root_prefix + "/data/retrotile/ra-cache/console_" + std::to_string(console_id) + ".json";
    const std::string legacy_cache =
        root_prefix + "/data/forwarder-manager/ra-cache/console_" + std::to_string(console_id) + ".json";

    std::string list_json;
    struct stat st = {};
    const std::time_t now = std::time(nullptr);
    bool fresh = (::stat(cache_path.c_str(), &st) == 0 && st.st_size > 10 &&
                  (now - st.st_mtime) < 7 * 86400);
    if (fresh)
        (void)read_text(cache_path, list_json);

    if (list_json.empty() && ::stat(retrotile_cache.c_str(), &st) == 0 && st.st_size > 10)
        (void)read_text(retrotile_cache, list_json);
    if (list_json.empty() && ::stat(legacy_cache.c_str(), &st) == 0 && st.st_size > 10)
        (void)read_text(legacy_cache, list_json);

    if (list_json.empty())
    {
        const DetectedCreds creds = resolve_creds(cfg, root_prefix);
        if (creds.api_key.empty())
        {
            error = "RA Web API key required for title search (set in Settings, or enter RA Game ID directly)";
            return false;
        }
        const std::string url =
            "https://retroachievements.org/API/API_GetGameList.php?i=" +
            std::to_string(console_id) + "&f=1&y=" + url_encode(creds.api_key);
        int status = 0;
        if (!exit_sync::ps5_https_get(url, list_json, status, error) || list_json.empty())
        {
            if (error.empty())
                error = "API_GetGameList failed";
            return false;
        }
        (void)write_bytes_atomic(cache_path, list_json.data(), list_json.size());
    }

    json::Value arr;
    if (!json::parse(list_json, arr) || !arr.is_array())
    {
        error = "invalid game list JSON";
        return false;
    }

    const std::string qnorm = normalize_title(query);
    const std::vector<std::string> qwords = split_words(qnorm);

    struct Scored
    {
        int score = 0;
        GameCandidate cand;
    };
    std::vector<Scored> matches;

    for (const json::Value &item : arr.items())
    {
        if (!item.is_object())
            continue;
        const auto id = static_cast<std::uint32_t>(std::max<long>(0, item.get("ID").as_int(0)));
        const std::string title(item.get("Title").as_string());
        const int num_ach = static_cast<int>(item.get("NumAchievements").as_int(0));
        if (id == 0 || title.empty() || num_ach <= 0)
            continue;

        if (qnorm.empty())
        {
            if (!is_non_retail_tag(title))
                matches.push_back({100, {id, title, num_ach}});
            if (matches.size() >= 30)
                break;
            continue;
        }

        const std::string tnorm = normalize_title(title);
        int score = 0;
        if (tnorm == qnorm)
            score = 1000;
        else if (tnorm.find(qnorm) != std::string::npos)
            score = 600 - static_cast<int>(tnorm.size() - qnorm.size());
        else if (!qwords.empty())
        {
            int hits = 0;
            for (const std::string &w : qwords)
                if (w.size() >= 2 && tnorm.find(w) != std::string::npos)
                    ++hits;
            if (hits > 0 && hits * 2 >= static_cast<int>(qwords.size()))
                score = hits * 100;
        }
        if (score <= 0)
            continue;
        if (is_non_retail_tag(title))
            score -= 350;
        matches.push_back({score, {id, title, num_ach}});
    }

    std::sort(matches.begin(), matches.end(), [](const Scored &a, const Scored &b) {
        if (a.score != b.score)
            return a.score > b.score;
        return a.cand.title < b.cand.title;
    });
    if (matches.size() > 25)
        matches.resize(25);
    for (auto &m : matches)
        out_candidates.push_back(std::move(m.cand));
    return true;
}

CreateResult create_trophy_set(const rt::Config &cfg, const std::string &title_id,
                               std::uint32_t ra_game_id, const std::string &title_override,
                               const LogFn &log_fn, const std::string &root_prefix)
{
    CreateResult res;
    if (title_id.size() != 9)
    {
        res.error = "title_id must be 9 characters (e.g. PPSA99320)";
        return res;
    }
    if (ra_game_id == 0)
    {
        res.error = "ra_game_id must be > 0";
        return res;
    }

    const DetectedCreds creds = resolve_creds(cfg, root_prefix);
    if (!creds.usable())
    {
        res.error = "no RetroAchievements credentials configured (set RA username + API key in Settings, or sign into an emulator)";
        return res;
    }

    struct RawAch
    {
        std::uint32_t id = 0;
        int order = 0;
        int points = 0;
        std::string title;
        std::string desc;
        std::string badge;
        std::string type;
        std::int64_t earned = 0;
    };

    std::string game_title = title_override;
    std::string image_icon_path;
    std::vector<RawAch> achs;
    bool fetched = false;

    if (!creds.api_key.empty())
    {
        const std::string url =
            "https://retroachievements.org/API/API_GetGameInfoAndUserProgress.php?g=" +
            std::to_string(ra_game_id) + "&u=" + url_encode(creds.username) +
            "&y=" + url_encode(creds.api_key);
        std::string body, err;
        int status = 0;
        if (exit_sync::ps5_https_get(url, body, status, err))
        {
            json::Value root;
            if (json::parse(body, root) && root.is_object())
            {
                if (game_title.empty())
                    game_title = std::string(root.get("Title").as_string());
                image_icon_path = std::string(root.get("ImageIcon").as_string());
                if (const json::Value *aobj = root.find("Achievements"); aobj && aobj->is_object())
                {
                    for (const auto &[_, v] : aobj->members())
                    {
                        if (!v.is_object())
                            continue;
                        RawAch a;
                        a.id = static_cast<std::uint32_t>(std::max<long>(0, v.get("ID").as_int(0)));
                        if (a.id == 0 || a.id == kWarningAchId)
                            continue;
                        a.order = static_cast<int>(v.get("DisplayOrder").as_int(0));
                        a.points = static_cast<int>(v.get("Points").as_int(0));
                        a.title = std::string(v.get("Title").as_string());
                        a.desc = std::string(v.get("Description").as_string());
                        a.badge = std::string(v.get("BadgeName").as_string());
                        a.type = std::string(v.get("type").as_string());
                        const std::string_view hc = v.get("DateEarnedHardcore").as_string();
                        if (!hc.empty())
                            a.earned = parse_ra_timestamp(hc);
                        if (a.earned == 0 && !cfg.hardcore_only)
                        {
                            const std::string_view sc = v.get("DateEarned").as_string();
                            if (!sc.empty())
                                a.earned = parse_ra_timestamp(sc);
                        }
                        achs.push_back(std::move(a));
                    }
                    fetched = !achs.empty();
                }
            }
        }
        else if (log_fn)
        {
            log_fn(("create: Web API failed (" + err + "), trying token fallback").c_str());
        }
    }

    if (!fetched && !creds.token.empty())
    {
        const std::string patch_url =
            "https://retroachievements.org/dorequest.php?r=patch&u=" +
            url_encode(creds.username) + "&t=" + url_encode(creds.token) +
            "&g=" + std::to_string(ra_game_id);
        std::string pbody, perr;
        int pstatus = 0;
        if (!exit_sync::ps5_https_get(patch_url, pbody, pstatus, perr))
        {
            res.error = "RA patch fetch failed: " + perr;
            return res;
        }
        json::Value proot;
        if (!json::parse(pbody, proot) || !proot.is_object())
        {
            res.error = "RA patch JSON invalid";
            return res;
        }
        const json::Value *pd = proot.find("PatchData");
        if (!pd || !pd->is_object())
        {
            res.error = "RA patch missing PatchData";
            return res;
        }
        if (game_title.empty())
            game_title = std::string(pd->get("Title").as_string());
        const std::string icon_url(pd->get("ImageIconURL").as_string());
        if (const json::Value *aarr = pd->find("Achievements"); aarr && aarr->is_array())
        {
            for (const json::Value &v : aarr->items())
            {
                if (!v.is_object())
                    continue;
                if (v.get("Flags").as_int(3) != 3)
                    continue;
                RawAch a;
                a.id = static_cast<std::uint32_t>(std::max<long>(0, v.get("ID").as_int(0)));
                if (a.id == 0 || a.id == kWarningAchId)
                    continue;
                a.order = static_cast<int>(v.get("DisplayOrder").as_int(0));
                a.points = static_cast<int>(v.get("Points").as_int(0));
                a.title = std::string(v.get("Title").as_string());
                a.desc = std::string(v.get("Description").as_string());
                a.badge = std::string(v.get("BadgeName").as_string());
                a.type = std::string(v.get("Type").as_string());
                achs.push_back(std::move(a));
            }
        }
        // Fetch user unlocks
        const std::string uurl =
            "https://retroachievements.org/dorequest.php?r=unlocks&u=" +
            url_encode(creds.username) + "&t=" + url_encode(creds.token) +
            "&g=" + std::to_string(ra_game_id) + "&h=" + (cfg.hardcore_only ? "1" : "0");
        std::string ubody, uerr;
        int ustatus = 0;
        if (exit_sync::ps5_https_get(uurl, ubody, ustatus, uerr))
        {
            json::Value uroot;
            if (json::parse(ubody, uroot) && uroot.is_object())
            {
                if (const json::Value *uarr = uroot.find("UserUnlocks"); uarr && uarr->is_array())
                {
                    const std::int64_t now_s = static_cast<std::int64_t>(std::time(nullptr));
                    for (const json::Value &uv : uarr->items())
                    {
                        const auto uid = static_cast<std::uint32_t>(uv.as_int(0));
                        for (auto &a : achs)
                            if (a.id == uid)
                                a.earned = now_s;
                    }
                }
            }
        }
        (void)icon_url;
        fetched = !achs.empty();
    }

    if (!fetched || achs.empty())
    {
        res.error = "no achievements found on RetroAchievements for game #" + std::to_string(ra_game_id);
        return res;
    }

    std::sort(achs.begin(), achs.end(), [](const RawAch &a, const RawAch &b) {
        return a.order != b.order ? a.order < b.order : a.id < b.id;
    });
    if (achs.size() > 127)
        achs.resize(127);

    if (game_title.empty())
        game_title = title_id;

    const std::string tile_dir = find_tile_dir(cfg, title_id, root_prefix);
    const std::string np_comm_id = trophy2::set_id_for_ra_game(ra_game_id);

    trophy2::TrophySet set;
    set.np_comm_id = np_comm_id;
    set.title_name = game_title;

    // Prefer the forwarder's own icon0.png if present; otherwise download RA game icon.
    if (!read_bytes(tile_dir + "/sce_sys/icon0.png", set.title_icon_png) && !image_icon_path.empty())
    {
        const std::string url = (image_icon_path.rfind("http", 0) == 0)
                                    ? image_icon_path
                                    : ("https://media.retroachievements.org" + image_icon_path);
        std::string body, err;
        int status = 0;
        if (exit_sync::ps5_https_get(url, body, status, err) && !body.empty())
            set.title_icon_png.assign(body.begin(), body.end());
    }

    // Platinum trophy (ID 0)
    trophy2::TrophyDef plat;
    plat.id = 0;
    plat.grade = trophy2::Grade::platinum;
    plat.name = game_title + " Master";
    plat.detail = "Unlock all achievements in " + game_title + ".";
    plat.icon_png = set.title_icon_png;
    set.trophies.push_back(std::move(plat));

    std::vector<trophy2::UnlockEntry> unlocks;
    std::vector<std::uint32_t> ach_ids;
    ach_ids.reserve(achs.size());

    for (std::size_t i = 0; i < achs.size(); ++i)
    {
        const RawAch &a = achs[i];
        trophy2::TrophyDef td;
        td.id = static_cast<std::uint32_t>(i + 1);
        td.grade = grade_for_achievement(a.points, a.type);
        td.name = a.title.empty() ? ("Achievement #" + std::to_string(a.id)) : a.title;
        td.detail = a.desc;
        td.icon_png = fetch_or_cache_badge(a.badge, root_prefix);
        set.trophies.push_back(std::move(td));
        ach_ids.push_back(a.id);
        if (a.earned > 0)
            unlocks.push_back({static_cast<std::uint32_t>(i + 1), a.earned});
    }

    const std::string user_hex = trophy2::detect_ps5_user_hex(root_prefix);
    std::vector<std::uint32_t> newly_unlocked;
    int total_unlocked = 0;
    if (!trophy2::install_and_sync(set, unlocks, user_hex, cfg.native_trophy_popups,
                                   newly_unlocked, total_unlocked, res.error, root_prefix))
        return res;

    // Persist mapping in /data/ps5-retro-trophies/trophies.json (+ legacy mirror if FM dir exists)
    rt::TrophyMapping map;
    map.title_id = title_id;
    map.np_comm_id = np_comm_id;
    map.ra_game_id = ra_game_id;
    map.title = game_title;
    (void)rt::upsert_trophy_mapping(map, root_prefix);

    // Save <tile_dir>/ra-trophies.json if tile_dir exists (so exit-sync has ach_ids cached)
    struct stat st = {};
    if (::stat(tile_dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
    {
        json::Value state = json::Value::object();
        state.set("ra_game_id", json::Value(static_cast<double>(ra_game_id)));
        state.set("np_comm_id", json::Value(np_comm_id));
        state.set("game_title", json::Value(game_title));
        state.set("trophy_count", json::Value(static_cast<int>(set.trophies.size())));
        state.set("unlocked_count", json::Value(total_unlocked));
        state.set("last_sync_unix",
                  json::Value(static_cast<double>(static_cast<std::int64_t>(std::time(nullptr)))));
        json::Value arr = json::Value::array();
        for (std::uint32_t id : ach_ids)
            arr.push(json::Value(static_cast<double>(id)));
        state.set("ach_ids", std::move(arr));
        const std::string dumped = state.dump(2) + "\n";
        (void)write_bytes_atomic(tile_dir + "/ra-trophies.json", dumped.data(), dumped.size());
    }

    if (log_fn)
    {
        char msg[256];
        std::snprintf(msg, sizeof(msg), "created trophy set %s -> %s (RA #%u, %zu trophies, %d unlocked)",
                      title_id.c_str(), np_comm_id.c_str(), ra_game_id, set.trophies.size(),
                      total_unlocked);
        log_fn(msg);
    }

    res.ok = true;
    res.ra_game_id = ra_game_id;
    res.np_comm_id = np_comm_id;
    res.game_title = game_title;
    res.trophy_count = static_cast<int>(set.trophies.size());
    res.unlocked_count = total_unlocked;
    res.newly_unlocked = static_cast<int>(newly_unlocked.size());
    return res;
}

BatchSyncResult sync_all_sets(const rt::Config &cfg, const LogFn &log_fn,
                              const std::string &root_prefix)
{
    (void)cfg;
    BatchSyncResult out;
    const std::vector<rt::TrophyMapping> maps = rt::load_trophy_mappings(root_prefix);
    if (maps.empty())
    {
        out.error = "no retro trophy sets installed";
        return out;
    }
    for (const rt::TrophyMapping &m : maps)
    {
        const exit_sync::SyncOutcome r =
            exit_sync::sync_title_on_exit(m.title_id, &exit_sync::ps5_https_get, log_fn, root_prefix);
        if (r.ok)
        {
            ++out.synced_games;
            out.newly_unlocked += r.newly_unlocked;
        }
        else
        {
            ++out.failed_games;
            if (out.error.empty())
                out.error = m.title_id + ": " + r.error;
        }
    }
    out.ok = out.synced_games > 0;
    return out;
}

bool delete_trophy_set(const rt::Config &cfg, const std::string &id_or_npwr,
                       std::string &out_removed_npwr, std::string &error,
                       const std::string &root_prefix)
{
    out_removed_npwr.clear();
    std::string target_npwr;
    std::string target_tid;

    const std::vector<rt::TrophyMapping> maps = rt::load_trophy_mappings(root_prefix);
    for (const auto &m : maps)
    {
        if (m.title_id == id_or_npwr || m.np_comm_id == id_or_npwr)
        {
            target_tid = m.title_id;
            target_npwr = m.np_comm_id;
            break;
        }
    }
    if (target_npwr.empty() && id_or_npwr.rfind("NPWR8", 0) == 0)
        target_npwr = id_or_npwr;

    if (target_npwr.empty())
    {
        error = "trophy set not found: " + id_or_npwr;
        return false;
    }

    const std::string uid = trophy2::detect_ps5_user_hex(root_prefix);
    if (!trophy2::remove_trophy_set(target_npwr, uid, error, root_prefix))
        return false;

    (void)rt::remove_trophy_mapping(target_npwr, root_prefix);
    if (!target_tid.empty())
    {
        (void)rt::remove_trophy_mapping(target_tid, root_prefix);
        const std::string tile_dir = find_tile_dir(cfg, target_tid, root_prefix);
        (void)::unlink((tile_dir + "/ra-trophies.json").c_str());
    }
    out_removed_npwr = target_npwr;
    return true;
}

} // namespace ra_client
