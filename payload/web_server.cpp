// ps5-retro-trophies - Embedded HTTP Web Dashboard server.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later

#include "web_server.hpp"

#include "config.hpp"
#include "exit_sync.hpp"
#include "json.hpp"
#include "ra_client.hpp"
#include "trophy2.hpp"
#include "web_ui.hpp"

#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace web_server
{

namespace
{

std::string detect_lan_ip()
{
    // UDP connect trick (no packets sent) to find the PS5's primary LAN IPv4 address.
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return "ps5-ip";
    sockaddr_in dst = {};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(53);
    ::inet_pton(AF_INET, "1.1.1.1", &dst.sin_addr);
    std::string out = "ps5-ip";
    if (::connect(fd, reinterpret_cast<sockaddr *>(&dst), sizeof(dst)) == 0)
    {
        sockaddr_in local = {};
        socklen_t len = sizeof(local);
        if (::getsockname(fd, reinterpret_cast<sockaddr *>(&local), &len) == 0)
        {
            char buf[64] = {};
            if (::inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf)) != nullptr)
                out = buf;
        }
    }
    ::close(fd);
    return out;
}

void send_all(int fd, const void *data, std::size_t len)
{
    const auto *p = static_cast<const char *>(data);
    std::size_t off = 0;
    while (off < len)
    {
        const ssize_t w = ::send(fd, p + off, len - off, MSG_NOSIGNAL);
        if (w <= 0)
            break;
        off += static_cast<std::size_t>(w);
    }
}

void send_response(int fd, int status, const char *status_text, const char *content_type,
                   const void *body, std::size_t body_len, const char *extra_headers = "")
{
    char hdr[512];
    const int n = std::snprintf(
        hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Access-Control-Allow-Origin: *\r\nConnection: close\r\n%s\r\n",
        status, status_text, content_type, body_len, extra_headers ? extra_headers : "");
    if (n > 0)
        send_all(fd, hdr, static_cast<std::size_t>(n));
    if (body != nullptr && body_len > 0)
        send_all(fd, body, body_len);
}

void send_json(int fd, int status, const json::Value &val)
{
    const std::string body = val.dump(0);
    send_response(fd, status, status == 200 ? "OK" : "Error", "application/json; charset=utf-8",
                  body.data(), body.size());
}

void send_error(int fd, int status, const std::string &msg)
{
    json::Value v = json::Value::object();
    v.set("ok", json::Value(false));
    v.set("error", json::Value(msg));
    send_json(fd, status, v);
}

std::string url_decode(const std::string &s)
{
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '+')
        {
            out.push_back(' ');
        }
        else if (s[i] == '%' && i + 2 < s.size() &&
                 std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
                 std::isxdigit(static_cast<unsigned char>(s[i + 2])))
        {
            char hex[3] = {s[i + 1], s[i + 2], '\0'};
            out.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
            i += 2;
        }
        else
        {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::string query_param(const std::string &query, const std::string &key)
{
    std::size_t pos = 0;
    while (pos < query.size())
    {
        const std::size_t amp = query.find('&', pos);
        const std::string pair =
            query.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        pos = amp == std::string::npos ? query.size() : amp + 1;
        const std::size_t eq = pair.find('=');
        const std::string k = eq == std::string::npos ? pair : pair.substr(0, eq);
        if (k == key)
            return eq == std::string::npos ? std::string() : url_decode(pair.substr(eq + 1));
    }
    return {};
}

bool is_safe_segment(const std::string &s)
{
    if (s.empty() || s.size() > 64)
        return false;
    for (char c : s)
    {
        if (std::isalnum(static_cast<unsigned char>(c)) == 0 && c != '_' && c != '-' && c != '.')
            return false;
    }
    return s.find("..") == std::string::npos;
}

std::string read_log_tail(const char *path, std::size_t max_bytes = 24 * 1024)
{
    const int fd = ::open(path, O_RDONLY);
    if (fd < 0)
        return {};
    struct stat st = {};
    if (::fstat(fd, &st) == 0 && static_cast<std::size_t>(st.st_size) > max_bytes)
        (void)::lseek(fd, st.st_size - static_cast<off_t>(max_bytes), SEEK_SET);
    std::string out;
    char buf[4096];
    ssize_t n = 0;
    while ((n = ::read(fd, buf, sizeof(buf))) > 0)
        out.append(buf, static_cast<std::size_t>(n));
    ::close(fd);
    return out;
}

} // namespace

Server::Server(LogFn log_fn) : log_fn_(std::move(log_fn))
{
}

Server::~Server()
{
    stop();
}

bool Server::start(int preferred_port)
{
    if (preferred_port <= 0)
    {
        if (log_fn_)
            log_fn_("web dashboard disabled (web_port=0)");
        return false;
    }

    int fd = -1;
    int bound = 0;
    for (int offset = 0; offset <= 32; ++offset)
    {
        const int port = preferred_port + offset;
        if (port > 65535)
            break;
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
            break;
        int yes = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(static_cast<std::uint16_t>(port));
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0 &&
            ::listen(fd, 8) == 0)
        {
            bound = port;
            break;
        }
        ::close(fd);
        fd = -1;
    }

    if (fd < 0 || bound <= 0)
    {
        if (log_fn_)
            log_fn_("web dashboard: failed to bind any port starting at preferred port");
        return false;
    }

    listen_fd_ = fd;
    bound_port_ = bound;
    local_ip_ = detect_lan_ip();
    stop_.store(false, std::memory_order_release);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 2u * 1024u * 1024u);
    const int prc = pthread_create(&thread_, &attr, &Server::thread_entry, this);
    pthread_attr_destroy(&attr);
    if (prc != 0)
    {
        ::close(listen_fd_);
        listen_fd_ = -1;
        bound_port_ = 0;
        return false;
    }
    running_ = true;
    if (log_fn_)
    {
        char msg[160];
        std::snprintf(msg, sizeof(msg), "web dashboard listening on http://%s:%d",
                      local_ip_.c_str(), bound_port_);
        log_fn_(msg);
    }
    return true;
}

void Server::stop()
{
    stop_.store(true, std::memory_order_release);
    if (running_)
    {
        pthread_join(thread_, nullptr);
        running_ = false;
    }
    if (listen_fd_ >= 0)
    {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
}

void *Server::thread_entry(void *arg)
{
    static_cast<Server *>(arg)->run_loop();
    return nullptr;
}

void Server::run_loop()
{
    while (!stop_.load(std::memory_order_acquire))
    {
        pollfd pfd = {};
        pfd.fd = listen_fd_;
        pfd.events = POLLIN;
        const int rc = ::poll(&pfd, 1, 500);
        if (rc <= 0)
            continue;
        const int cfd = ::accept(listen_fd_, nullptr, nullptr);
        if (cfd < 0)
            continue;
        handle_client(cfd);
        ::close(cfd);
    }
}

void Server::handle_client(int fd)
{
    timeval tv = {5, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    std::string raw;
    char buf[4096];
    std::size_t header_end = std::string::npos;
    std::size_t content_len = 0;
    while (raw.size() < 256 * 1024)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        raw.append(buf, static_cast<std::size_t>(n));
        if (header_end == std::string::npos)
        {
            header_end = raw.find("\r\n\r\n");
            if (header_end != std::string::npos)
            {
                const std::string hdrs = raw.substr(0, header_end);
                std::size_t cl = hdrs.find("Content-Length:");
                if (cl == std::string::npos)
                    cl = hdrs.find("content-length:");
                if (cl != std::string::npos)
                    content_len = static_cast<std::size_t>(std::strtoul(hdrs.c_str() + cl + 15, nullptr, 10));
            }
        }
        if (header_end != std::string::npos && raw.size() >= header_end + 4 + content_len)
            break;
    }
    if (header_end == std::string::npos)
        return;

    const std::size_t line_end = raw.find("\r\n");
    const std::string req_line = raw.substr(0, line_end);
    const std::size_t sp1 = req_line.find(' ');
    const std::size_t sp2 = sp1 != std::string::npos ? req_line.find(' ', sp1 + 1) : std::string::npos;
    if (sp1 == std::string::npos || sp2 == std::string::npos)
        return;
    const std::string method = req_line.substr(0, sp1);
    const std::string target = req_line.substr(sp1 + 1, sp2 - sp1 - 1);
    const std::size_t qpos = target.find('?');
    const std::string path = qpos == std::string::npos ? target : target.substr(0, qpos);
    const std::string query = qpos == std::string::npos ? std::string() : target.substr(qpos + 1);
    const std::string body = raw.substr(header_end + 4);

    if (method == "OPTIONS")
    {
        send_response(fd, 200, "OK", "text/plain", "", 0,
                      "Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n"
                      "Access-Control-Allow-Headers: Content-Type\r\n");
        return;
    }

    // Main SPA HTML
    if (method == "GET" && (path == "/" || path == "/index.html"))
    {
        send_response(fd, 200, "OK", "text/html; charset=utf-8", web_ui::kIndexHtml,
                      std::strlen(web_ui::kIndexHtml));
        return;
    }

    // GET /api/status
    if (method == "GET" && path == "/api/status")
    {
        json::Value v = json::Value::object();
        v.set("ok", json::Value(true));
        v.set("version", json::Value("2.0"));
        v.set("port", json::Value(bound_port_));
        v.set("ip", json::Value(local_ip_));
        v.set("user_hex", json::Value(trophy2::detect_ps5_user_hex()));
        send_json(fd, 200, v);
        return;
    }

    // GET /api/sets
    if (method == "GET" && path == "/api/sets")
    {
        const std::string uid = trophy2::detect_ps5_user_hex();
        const std::vector<rt::TrophyMapping> maps = rt::load_trophy_mappings();
        std::unordered_map<std::string, rt::TrophyMapping> by_npwr;
        for (const auto &m : maps)
            by_npwr[m.np_comm_id] = m;

        const std::vector<std::string> installed = trophy2::list_installed_retro_sets();
        json::Value arr = json::Value::array();
        for (const std::string &npwr : installed)
        {
            trophy2::InspectedSet info;
            if (!trophy2::inspect_installed_set(npwr, uid, info))
                continue;
            json::Value item = json::Value::object();
            item.set("np_comm_id", json::Value(npwr));
            item.set("title", json::Value(info.title_name));
            item.set("progress", json::Value(info.progress_percent));
            item.set("total", json::Value(info.total));
            item.set("unlocked", json::Value(info.unlocked));
            json::Value earned = json::Value::array();
            json::Value defined = json::Value::array();
            for (int i = 0; i < 4; ++i)
            {
                earned.push(json::Value(info.earned[i]));
                defined.push(json::Value(info.defined[i]));
            }
            item.set("earned", std::move(earned));
            item.set("defined", std::move(defined));
            auto it = by_npwr.find(npwr);
            if (it != by_npwr.end())
            {
                item.set("title_id", json::Value(it->second.title_id));
                item.set("ra_game_id", json::Value(static_cast<double>(it->second.ra_game_id)));
                if (info.title_name.empty())
                    item.set("title", json::Value(it->second.title));
            }
            arr.push(std::move(item));
        }
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("sets", std::move(arr));
        send_json(fd, 200, out);
        return;
    }

    // GET /api/icon/:npwr/:entry
    if (method == "GET" && path.rfind("/api/icon/", 0) == 0)
    {
        const std::string rest = path.substr(10);
        const std::size_t slash = rest.find('/');
        if (slash != std::string::npos)
        {
            const std::string npwr = rest.substr(0, slash);
            const std::string entry = rest.substr(slash + 1);
            if (is_safe_segment(npwr) && is_safe_segment(entry) && npwr.rfind("NPWR8", 0) == 0)
            {
                const std::string ucp = "/user/trophy2/nobackup/conf/" + npwr + "/TROPHY.UCP";
                std::vector<unsigned char> png;
                if (trophy2::extract_ucp_entry(ucp, entry, png) && !png.empty())
                {
                    send_response(fd, 200, "OK", "image/png", png.data(), png.size(),
                                  "Cache-Control: public, max-age=3600\r\n");
                    return;
                }
            }
        }
        send_response(fd, 404, "Not Found", "text/plain", "not found", 9);
        return;
    }

    // GET /api/sets/:npwr (trophy list detail)
    if (method == "GET" && path.rfind("/api/sets/", 0) == 0)
    {
        const std::string npwr = path.substr(10);
        if (!is_safe_segment(npwr) || npwr.rfind("NPWR8", 0) != 0)
        {
            send_error(fd, 400, "invalid set id");
            return;
        }
        const std::string uid = trophy2::detect_ps5_user_hex();
        trophy2::InspectedSet info;
        if (!trophy2::inspect_installed_set(npwr, uid, info))
        {
            send_error(fd, 404, "trophy set not found");
            return;
        }
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("np_comm_id", json::Value(info.np_comm_id));
        out.set("title", json::Value(info.title_name));
        out.set("progress", json::Value(info.progress_percent));
        out.set("total", json::Value(info.total));
        out.set("unlocked", json::Value(info.unlocked));
        json::Value tarr = json::Value::array();
        for (const auto &tr : info.trophies)
        {
            json::Value tv = json::Value::object();
            tv.set("id", json::Value(static_cast<int>(tr.id)));
            tv.set("grade", json::Value(static_cast<int>(tr.grade)));
            tv.set("hidden", json::Value(tr.hidden));
            tv.set("unlocked", json::Value(tr.unlocked));
            tv.set("unlock_unix", json::Value(static_cast<double>(tr.unlock_unix)));
            tv.set("name", json::Value(tr.name));
            tv.set("detail", json::Value(tr.detail));
            tarr.push(std::move(tv));
        }
        out.set("trophies", std::move(tarr));
        send_json(fd, 200, out);
        return;
    }

    // GET /api/forwarders
    if (method == "GET" && path == "/api/forwarders")
    {
        const rt::Config cfg = rt::load_config();
        const std::vector<ra_client::ForwarderInfo> fwds = ra_client::list_forwarders(cfg);
        json::Value arr = json::Value::array();
        for (const auto &f : fwds)
        {
            json::Value fv = json::Value::object();
            fv.set("title_id", json::Value(f.title_id));
            fv.set("title", json::Value(f.title));
            fv.set("target", json::Value(f.target));
            fv.set("rom_path", json::Value(f.rom_path));
            fv.set("console_id", json::Value(f.console_id));
            fv.set("ra_supported", json::Value(f.ra_supported));
            fv.set("has_trophies", json::Value(f.has_trophies));
            fv.set("np_comm_id", json::Value(f.np_comm_id));
            fv.set("ra_game_id", json::Value(static_cast<double>(f.ra_game_id)));
            arr.push(std::move(fv));
        }
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("forwarders", std::move(arr));
        send_json(fd, 200, out);
        return;
    }

    // GET /api/ra/search?console_id=21&q=batman
    if (method == "GET" && path == "/api/ra/search")
    {
        const int cid = std::atoi(query_param(query, "console_id").c_str());
        const std::string q = query_param(query, "q");
        const rt::Config cfg = rt::load_config();
        std::vector<ra_client::GameCandidate> cands;
        std::string err;
        if (!ra_client::search_games(cfg, cid, q, cands, err))
        {
            send_error(fd, 400, err);
            return;
        }
        json::Value arr = json::Value::array();
        for (const auto &c : cands)
        {
            json::Value cv = json::Value::object();
            cv.set("ra_game_id", json::Value(static_cast<double>(c.ra_game_id)));
            cv.set("title", json::Value(c.title));
            cv.set("num_achievements", json::Value(c.num_achievements));
            arr.push(std::move(cv));
        }
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("candidates", std::move(arr));
        send_json(fd, 200, out);
        return;
    }

    // POST /api/sets/create
    if (method == "POST" && path == "/api/sets/create")
    {
        json::Value req;
        if (!json::parse(body, req) || !req.is_object())
        {
            send_error(fd, 400, "invalid JSON body");
            return;
        }
        const std::string tid(req.get("title_id").as_string());
        const auto ra_id = static_cast<std::uint32_t>(std::max<long>(0, req.get("ra_game_id").as_int(0)));
        const std::string title_ov(req.get("title_override").as_string());
        const rt::Config cfg = rt::load_config();
        const ra_client::CreateResult r =
            ra_client::create_trophy_set(cfg, tid, ra_id, title_ov, log_fn_);
        if (!r.ok)
        {
            send_error(fd, 400, r.error);
            return;
        }
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("np_comm_id", json::Value(r.np_comm_id));
        out.set("ra_game_id", json::Value(static_cast<double>(r.ra_game_id)));
        out.set("game_title", json::Value(r.game_title));
        out.set("trophy_count", json::Value(r.trophy_count));
        out.set("unlocked_count", json::Value(r.unlocked_count));
        out.set("newly_unlocked", json::Value(r.newly_unlocked));
        send_json(fd, 200, out);
        return;
    }

    // POST /api/sets/assign { np_comm_id, title_id }
    if (method == "POST" && path == "/api/sets/assign")
    {
        json::Value req;
        if (!json::parse(body, req) || !req.is_object())
        {
            send_error(fd, 400, "invalid JSON body");
            return;
        }
        const std::string npwr(req.get("np_comm_id").as_string());
        const std::string tid(req.get("title_id").as_string());
        if (npwr.size() < 12 || npwr.rfind("NPWR8", 0) != 0)
        {
            send_error(fd, 400, "invalid NPWR8 trophy set id");
            return;
        }
        if (tid.size() != 9)
        {
            send_error(fd, 400, "title_id must be 9 characters (e.g. PPSA99750)");
            return;
        }
        const rt::Config cfg = rt::load_config();
        const std::string uid = trophy2::detect_ps5_user_hex();
        trophy2::InspectedSet info;
        (void)trophy2::inspect_installed_set(npwr, uid, info);

        std::uint32_t ra_id =
            static_cast<std::uint32_t>(std::max<long>(0, req.get("ra_game_id").as_int(0)));
        if (ra_id == 0)
        {
            for (const auto &m : rt::load_trophy_mappings())
                if (m.np_comm_id == npwr && m.ra_game_id > 0)
                    ra_id = m.ra_game_id;
        }

        if (!rt::reassign_trophy_mapping(npwr, tid, ra_id, info.title_name))
        {
            send_error(fd, 500, "failed to save trophies.json");
            return;
        }

        // Also create/update <tile_dir>/ra-trophies.json so exit-sync tracks the new Title ID.
        const std::string base = cfg.forwarders_root.empty() ? "/data/homebrew" : cfg.forwarders_root;
        const std::string tile_dir = base + "/" + tid;
        struct stat st = {};
        if (::stat(tile_dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
        {
            json::Value state = json::Value::object();
            state.set("ra_game_id", json::Value(static_cast<double>(ra_id)));
            state.set("np_comm_id", json::Value(npwr));
            state.set("game_title", json::Value(info.title_name.empty() ? tid : info.title_name));
            state.set("trophy_count", json::Value(info.total));
            state.set("unlocked_count", json::Value(info.unlocked));
            const std::string dumped = state.dump(2) + "\n";
            const int sfd =
                ::open((tile_dir + "/ra-trophies.json").c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (sfd >= 0)
            {
                (void)::write(sfd, dumped.data(), dumped.size());
                ::close(sfd);
            }
        }

        if (log_fn_)
            log_fn_(("web: assigned " + npwr + " -> " + tid).c_str());
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("np_comm_id", json::Value(npwr));
        out.set("title_id", json::Value(tid));
        send_json(fd, 200, out);
        return;
    }

    // POST /api/sets/delete
    if (method == "POST" && path == "/api/sets/delete")
    {
        json::Value req;
        if (!json::parse(body, req) || !req.is_object())
        {
            send_error(fd, 400, "invalid JSON body");
            return;
        }
        const std::string id(req.get("id").as_string());
        const rt::Config cfg = rt::load_config();
        std::string removed, err;
        if (!ra_client::delete_trophy_set(cfg, id, removed, err))
        {
            send_error(fd, 400, err);
            return;
        }
        if (log_fn_)
            log_fn_(("web: deleted trophy set " + removed).c_str());
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("removed", json::Value(removed));
        send_json(fd, 200, out);
        return;
    }

    // POST /api/sets/:tid/sync
    if (method == "POST" && path.rfind("/api/sets/", 0) == 0 &&
        path.size() > 15 && path.compare(path.size() - 5, 5, "/sync") == 0)
    {
        const std::string tid = path.substr(10, path.size() - 15);
        const exit_sync::SyncOutcome r =
            exit_sync::sync_title_on_exit(tid, &exit_sync::ps5_https_get, log_fn_);
        if (!r.ok)
        {
            send_error(fd, 400, r.error);
            return;
        }
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("game_title", json::Value(r.game_title));
        out.set("np_comm_id", json::Value(r.np_comm_id));
        out.set("newly_unlocked", json::Value(r.newly_unlocked));
        out.set("total_unlocked", json::Value(r.total_unlocked));
        send_json(fd, 200, out);
        return;
    }

    // POST /api/sync-all
    if (method == "POST" && path == "/api/sync-all")
    {
        const rt::Config cfg = rt::load_config();
        const ra_client::BatchSyncResult r = ra_client::sync_all_sets(cfg, log_fn_);
        if (!r.ok)
        {
            send_error(fd, 400, r.error.empty() ? "sync all failed" : r.error);
            return;
        }
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("synced_games", json::Value(r.synced_games));
        out.set("failed_games", json::Value(r.failed_games));
        out.set("newly_unlocked", json::Value(r.newly_unlocked));
        send_json(fd, 200, out);
        return;
    }

    // POST /api/backup
    if (method == "POST" && path == "/api/backup")
    {
        int sets = 0;
        std::string err;
        if (!trophy2::backup_retro_trophies(rt::kBackupsDir, "", sets, err))
        {
            send_error(fd, 400, err);
            return;
        }
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("sets", json::Value(sets));
        send_json(fd, 200, out);
        return;
    }

    // POST /api/restore
    if (method == "POST" && path == "/api/restore")
    {
        int sets = 0;
        std::string err;
        if (!trophy2::restore_retro_trophies(rt::kBackupsDir, "", sets, err))
        {
            send_error(fd, 400, err);
            return;
        }
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("sets", json::Value(sets));
        send_json(fd, 200, out);
        return;
    }

    // GET /api/settings
    if (method == "GET" && path == "/api/settings")
    {
        const rt::Config cfg = rt::load_config();
        const ra_client::DetectedCreds det = ra_client::detect_emulator_creds();
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("sync_on_exit", json::Value(cfg.sync_on_exit));
        out.set("native_trophy_popups", json::Value(cfg.native_trophy_popups));
        out.set("hardcore_only", json::Value(cfg.hardcore_only));
        out.set("startup_toast", json::Value(cfg.startup_toast));
        out.set("web_port", json::Value(cfg.web_port));
        out.set("forwarders_root", json::Value(cfg.forwarders_root));
        out.set("ra_username", json::Value(cfg.ra_username));
        out.set("ra_api_key", json::Value(cfg.ra_api_key));
        out.set("detected_user", json::Value(det.username));
        out.set("detected_source", json::Value(det.source));
        out.set("detected_has_token", json::Value(!det.token.empty()));
        send_json(fd, 200, out);
        return;
    }

    // POST /api/settings
    if (method == "POST" && path == "/api/settings")
    {
        json::Value req;
        if (!json::parse(body, req) || !req.is_object())
        {
            send_error(fd, 400, "invalid JSON body");
            return;
        }
        rt::Config cfg = rt::load_config();
        if (const json::Value *v = req.find("sync_on_exit"); v && v->is_bool())
            cfg.sync_on_exit = v->as_bool();
        if (const json::Value *v = req.find("native_trophy_popups"); v && v->is_bool())
            cfg.native_trophy_popups = v->as_bool();
        if (const json::Value *v = req.find("hardcore_only"); v && v->is_bool())
            cfg.hardcore_only = v->as_bool();
        if (const json::Value *v = req.find("startup_toast"); v && v->is_bool())
            cfg.startup_toast = v->as_bool();
        if (const json::Value *v = req.find("web_port"); v && v->is_number())
            cfg.web_port = static_cast<int>(v->as_int(9095));
        if (const json::Value *v = req.find("forwarders_root"); v && v->is_string())
            cfg.forwarders_root = std::string(v->as_string());
        if (const json::Value *v = req.find("ra_username"); v && v->is_string())
            cfg.ra_username = std::string(v->as_string());
        if (const json::Value *v = req.find("ra_api_key"); v && v->is_string())
            cfg.ra_api_key = std::string(v->as_string());
        if (!rt::save_config(cfg))
        {
            send_error(fd, 500, "failed to write settings.ini");
            return;
        }
        if (log_fn_)
            log_fn_("web: updated settings.ini");
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        send_json(fd, 200, out);
        return;
    }

    // GET /api/logs
    if (method == "GET" && path == "/api/logs")
    {
        json::Value out = json::Value::object();
        out.set("ok", json::Value(true));
        out.set("log", json::Value(read_log_tail(rt::kLogPath)));
        send_json(fd, 200, out);
        return;
    }

    send_error(fd, 404, "not found");
}

} // namespace web_server
