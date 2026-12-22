// ps5fwdgen - Native SceShellUI hook on libSceNpTrophy2.sprx :: sceNpTrophy2SystemListTitlesByNpTitleId.
// Maps forwarder PPSA9xxxx title IDs to their generated NPWR8xxxx_00 trophy2 sets
// so Sony's own unmodified Game Hub renders the native Trophy Card and Trophy List.
//
// Zero JS/React/Mono hooks -> zero conflict with ps5-badge-loader or ZhiThemes in any load order.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later

#include <onion/detour.h>
#include <onion/proc.h>
#include <onion/ucred.h>
#include <ps5/kernel.h>

#include <arpa/inet.h>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>

// Exported at global scope for libonion_detour (weak reference).
int (*sceKernelMprotect)(void *addr, std::size_t len, int prot) = nullptr;

namespace
{

constexpr const char *kDir = "/user/data/ps5-retro-trophies";
constexpr const char *kCardsJsonPath = "/user/data/ps5-retro-trophies/trophies.json";
constexpr const char *kLegacyCardsJsonPath = "/user/data/forwarder-manager/trophy-cards.json";
constexpr const char *kLogPath = "/user/data/ps5-retro-trophies/ps5-retro-trophies.log";
constexpr int kControlPort = 10245;

struct SceNpTitleId
{
    char id[12];
    std::uint8_t padding[4];
};
static_assert(sizeof(SceNpTitleId) == 16);

struct SceNpCommunicationId
{
    char data[9];
    char term;
    std::uint8_t num;
    char dummy;
};
static_assert(sizeof(SceNpCommunicationId) == 12);

struct TitleMapping
{
    char title_id[10]; // "PPSA99320"
    char comm_id[10];  // "NPWR80924"
    std::uint8_t num;  // 0 for "_00"
};

void log_msg(const char *fmt, ...)
{
    (void)::mkdir(kDir, 0777);
    struct stat st = {};
    if (::stat(kLogPath, &st) == 0 && st.st_size > (256 * 1024))
        (void)::unlink(kLogPath);
    const int fd = ::open(kLogPath, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd < 0)
        return;
    char text[768];
    va_list ap;
    va_start(ap, fmt);
    int n = std::vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (n < 0)
        n = 0;
    if (n > static_cast<int>(sizeof(text)) - 1)
        n = static_cast<int>(sizeof(text)) - 1;
    text[n] = '\0';
    for (int i = 0; i < n; ++i)
        if (text[i] == '\n' || text[i] == '\r')
            text[i] = ' ';
    char line[820];
    int len = std::snprintf(line, sizeof(line), "[shellui] %s\n", text);
    if (len > 0)
    {
        if (len > static_cast<int>(sizeof(line)) - 1)
            len = static_cast<int>(sizeof(line)) - 1;
        (void)::write(fd, line, static_cast<std::size_t>(len));
    }
    ::close(fd);
}

std::string read_file_text(const char *path)
{
    const int fd = ::open(path, O_RDONLY);
    if (fd < 0)
        return {};
    std::string out;
    char buf[4096];
    ssize_t n = 0;
    while ((n = ::read(fd, buf, sizeof(buf))) > 0)
        out.append(buf, static_cast<std::size_t>(n));
    ::close(fd);
    return out;
}

bool is_title_id_9(const char *s)
{
    for (int i = 0; i < 4; ++i)
        if (s[i] < 'A' || s[i] > 'Z')
            return false;
    for (int i = 4; i < 9; ++i)
        if (s[i] < '0' || s[i] > '9')
            return false;
    return true;
}

// Parse "PPSAxxxxx": { ... "np_comm_id": "NPWRxxxxx_xx" ... } from trophy-cards.json.
std::vector<TitleMapping> parse_cards_json(const std::string &json)
{
    std::vector<TitleMapping> out;
    std::size_t pos = 0;
    while (pos < json.size())
    {
        const std::size_t q1 = json.find('"', pos);
        if (q1 == std::string::npos)
            break;
        const std::size_t q2 = json.find('"', q1 + 1);
        if (q2 == std::string::npos)
            break;
        if (q2 - q1 - 1 == 9 && is_title_id_9(json.c_str() + q1 + 1))
        {
            const std::size_t colon = json.find(':', q2 + 1);
            const std::size_t brace = colon != std::string::npos ? json.find('{', colon + 1) : std::string::npos;
            const std::size_t close_brace = brace != std::string::npos ? json.find('}', brace + 1) : std::string::npos;
            if (brace != std::string::npos && close_brace != std::string::npos)
            {
                const std::string block = json.substr(brace, close_brace - brace + 1);
                const std::size_t nk = block.find("\"np_comm_id\"");
                if (nk != std::string::npos)
                {
                    const std::size_t nc = block.find(':', nk + 12);
                    const std::size_t v1 = nc != std::string::npos ? block.find('"', nc + 1) : std::string::npos;
                    const std::size_t v2 = v1 != std::string::npos ? block.find('"', v1 + 1) : std::string::npos;
                    if (v1 != std::string::npos && v2 != std::string::npos && v2 - v1 - 1 >= 12)
                    {
                        const std::string np = block.substr(v1 + 1, v2 - v1 - 1);
                        if (std::strncmp(np.c_str(), "NPWR", 4) == 0 && np[9] == '_')
                        {
                            TitleMapping m = {};
                            std::memcpy(m.title_id, json.c_str() + q1 + 1, 9);
                            std::memcpy(m.comm_id, np.c_str(), 9);
                            m.num = static_cast<std::uint8_t>(std::atoi(np.c_str() + 10));
                            out.push_back(m);
                        }
                    }
                }
                pos = close_brace + 1;
                continue;
            }
        }
        pos = q2 + 1;
    }
    return out;
}

pthread_mutex_t g_map_mu = PTHREAD_MUTEX_INITIALIZER;
std::vector<TitleMapping> g_mappings;
std::int64_t g_last_fp = -1;

std::int64_t stat_fp(const char *path)
{
    struct stat st = {};
    if (::stat(path, &st) != 0)
        return 0;
    return static_cast<std::int64_t>(st.st_mtime) ^
           (static_cast<std::int64_t>(st.st_size) << 32);
}

std::int64_t cards_fingerprint()
{
    return stat_fp(kCardsJsonPath) ^ (stat_fp(kLegacyCardsJsonPath) * 1315423911LL);
}

void refresh_mappings_if_needed()
{
    const std::int64_t fp = cards_fingerprint();
    pthread_mutex_lock(&g_map_mu);
    if (fp != g_last_fp)
    {
        g_last_fp = fp;
        // Primary trophies.json takes precedence; legacy trophy-cards.json fills any gaps.
        std::vector<TitleMapping> merged = parse_cards_json(read_file_text(kCardsJsonPath));
        const std::vector<TitleMapping> legacy = parse_cards_json(read_file_text(kLegacyCardsJsonPath));
        for (const auto &lm : legacy)
        {
            bool exists = false;
            for (const auto &m : merged)
            {
                if (std::memcmp(m.title_id, lm.title_id, 9) == 0)
                {
                    exists = true;
                    break;
                }
            }
            if (!exists)
                merged.push_back(lm);
        }
        g_mappings = std::move(merged);
        log_msg("loaded %zu trophy card mapping(s)", g_mappings.size());
        for (const auto &m : g_mappings)
            log_msg("  map: %s -> %s_%02u", m.title_id, m.comm_id, static_cast<unsigned>(m.num));
    }
    pthread_mutex_unlock(&g_map_mu);
}

bool lookup_mapping(const char *np_title_id_bytes, TitleMapping &out)
{
    if (np_title_id_bytes == nullptr)
        return false;
    refresh_mappings_if_needed();
    bool found = false;
    pthread_mutex_lock(&g_map_mu);
    for (const auto &m : g_mappings)
    {
        if (std::memcmp(np_title_id_bytes, m.title_id, 9) == 0)
        {
            out = m;
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_map_mu);
    return found;
}

using ListByNpTitleIdFn = std::int32_t (*)(std::int32_t, const SceNpTitleId *, std::uint64_t,
                                           SceNpCommunicationId *, std::uint64_t *);

ListByNpTitleIdFn g_list_by_nptitle_orig = nullptr;
DetourHandle g_hook = {};
bool g_hook_installed = false;
std::atomic<bool> g_quit{false};
std::atomic<int> g_map_logs{0};

std::int32_t ListTitlesByNpTitleId_Hook(std::int32_t handle, const SceNpTitleId *np_title_id,
                                        std::uint64_t offset, SceNpCommunicationId *comm_ids,
                                        std::uint64_t *inout_num)
{
    const std::uint64_t capacity = inout_num != nullptr ? *inout_num : 0;
    const std::int32_t rc = g_list_by_nptitle_orig != nullptr
                                ? g_list_by_nptitle_orig(handle, np_title_id, offset, comm_ids, inout_num)
                                : -1;

    if (g_quit.load(std::memory_order_acquire) || np_title_id == nullptr)
        return rc;

    // Never override a title that already has real Sony trophy2 bindings.
    if (rc == 0 && inout_num != nullptr && *inout_num > 0)
        return rc;

    // We only return 1 trophy set at offset 0 (avoid pagination loops if offset > 0).
    if (offset != 0)
        return rc;

    TitleMapping m = {};
    if (lookup_mapping(np_title_id->id, m))
    {
        if (inout_num != nullptr)
            *inout_num = 1;
        if (comm_ids != nullptr && capacity >= 1)
        {
            std::memset(&comm_ids[0], 0, sizeof(SceNpCommunicationId));
            std::memcpy(comm_ids[0].data, m.comm_id, 9);
            comm_ids[0].term = '\0';
            comm_ids[0].num = m.num;
            comm_ids[0].dummy = '\0';
        }
        if (g_map_logs.fetch_add(1) < 20)
        {
            char tid_str[13] = {};
            std::memcpy(tid_str, np_title_id->id, 12);
            log_msg("mapped %.12s -> %s_%02u", tid_str, m.comm_id, static_cast<unsigned>(m.num));
        }
        return 0;
    }

    return rc;
}

template <typename T>
bool resolve_kdyn(pid_t pid, std::uint32_t handle, const char *name, T &out)
{
    const std::intptr_t addr = kernel_dynlib_dlsym(pid, handle, name);
    if (addr == 0)
        return false;
    out = reinterpret_cast<T>(addr);
    return true;
}

} // namespace

int main()
{
    const pid_t pid = ::getpid();
    const std::uint64_t old_authid = set_ucred_to_ptrace();
    log_msg("---- fwd-trophy-card native trophy2 hook starting (pid=%d)", static_cast<int>(pid));

    std::uint32_t libkernelsys = 0;
    if (kernel_dynlib_handle(pid, "libkernel_sys.sprx", &libkernelsys) == 0)
        (void)resolve_kdyn(pid, libkernelsys, "sceKernelMprotect", sceKernelMprotect);

    std::uint32_t libtrp2 = 0;
    if (kernel_dynlib_handle(pid, "libSceNpTrophy2.sprx", &libtrp2) != 0)
    {
        log_msg("error: libSceNpTrophy2.sprx not loaded in pid %d", static_cast<int>(pid));
        set_proc_authid(pid, old_authid);
        return 1;
    }

    const std::intptr_t fn_addr =
        kernel_dynlib_dlsym(pid, libtrp2, "sceNpTrophy2SystemListTitlesByNpTitleId");
    if (fn_addr == 0)
    {
        log_msg("error: sceNpTrophy2SystemListTitlesByNpTitleId not found");
        set_proc_authid(pid, old_authid);
        return 1;
    }

    refresh_mappings_if_needed();

    if (!InstallDetourEx(static_cast<std::uint64_t>(fn_addr),
                         reinterpret_cast<void *>(&ListTitlesByNpTitleId_Hook),
                         reinterpret_cast<void **>(&g_list_by_nptitle_orig), &g_hook))
    {
        log_msg("hook at 0x%lx failed: %s", static_cast<unsigned long>(fn_addr), DetourLastError());
        set_proc_authid(pid, old_authid);
        return 1;
    }
    g_hook_installed = true;
    log_msg("hooked sceNpTrophy2SystemListTitlesByNpTitleId @ 0x%lx OK",
            static_cast<unsigned long>(fn_addr));
    set_proc_authid(pid, old_authid);

    // Control server (127.0.0.1:10245) for clean /quit hot-reload
    int srv = -1;
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        srv = ::socket(AF_INET, SOCK_STREAM, 0);
        if (srv < 0)
            break;
        int yes = 1;
        ::setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(static_cast<std::uint16_t>(kControlPort));
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::bind(srv, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0 &&
            ::listen(srv, 4) == 0)
            break;
        ::close(srv);
        srv = -1;
        ::usleep(200 * 1000);
    }

    auto send_http = [](int fd, const char *body) {
        char resp[256];
        const int n = std::snprintf(resp, sizeof(resp),
                                    "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n"
                                    "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                                    std::strlen(body), body);
        if (n > 0)
            (void)::send(fd, resp, static_cast<std::size_t>(n), 0);
    };

    while (!g_quit.load(std::memory_order_acquire))
    {
        if (srv >= 0)
        {
            pollfd pfd = {};
            pfd.fd = srv;
            pfd.events = POLLIN;
            const int prc = ::poll(&pfd, 1, 2000);
            if (prc > 0)
            {
                const int cfd = ::accept(srv, nullptr, nullptr);
                if (cfd >= 0)
                {
                    timeval ctv = {2, 0};
                    ::setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &ctv, sizeof(ctv));
                    char req[256] = {};
                    const ssize_t n = ::recv(cfd, req, sizeof(req) - 1, 0);
                    if (n > 0)
                    {
                        if (std::strncmp(req, "GET /version ", 13) == 0)
                            send_http(cfd, "fwd-trophy-card 2.0\n");
                        else if (std::strncmp(req, "POST /quit ", 11) == 0)
                        {
                            g_quit.store(true, std::memory_order_release);
                            const bool ok = g_hook_installed && RevertDetour(&g_hook);
                            log_msg("unloaded: reverted hook=%d", ok ? 1 : 0);
                            send_http(cfd, "bye\n");
                        }
                        else
                            send_http(cfd, "ok\n");
                    }
                    ::close(cfd);
                }
            }
        }
        else
        {
            ::sleep(2);
        }
    }
    if (srv >= 0)
        ::close(srv);
    return 0;
}
