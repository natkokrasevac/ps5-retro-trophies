// ps5fwdgen - Native SceShellUI hooks for RetroAchievements forwarder Trophy Cards:
//   1. libSceNpTrophy2.sprx :: sceNpTrophy2SystemListTitlesByNpTitleId
//      Maps forwarder PPSA9xxxx title IDs to their generated NPWR8xxxx_00 trophy2 sets
//      so Sony's unmodified Game Hub, Trophy List, and Control Center render native cards.
//   2. libSceNpManager.sprx :: sceNpManagerIntGetSigninState + NpStateManager notify
//      Ensures rnps-action-cards-host runs its native offline Control Center Trophy Card
//      branch (ConsolidatedOfflineTrophyUam) while "Connect to the Internet" stays ON
//      (required for RetroAchievements and Chiaki Remote Play), including when ps5-reborn
//      or an active PSN state reports SCE_NP_SIGNIN_STATE_SIGNED_IN.
//
// Zero JS/React/Mono hooks, zero hardcoded firmware offsets -> compatible with
// ps5-badge-loader and ZhiThemes in any load order.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later

#include <onion/detour.h>
#include <onion/hde64.h>
#include <onion/proc.h>
#include <onion/ucred.h>
#include <ps5/kernel.h>

#include <arpa/inet.h>
#include <atomic>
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
#include <sys/syscall.h>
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

// Parse "PPSAxxxxx": { ... "np_comm_id": "NPWRxxxxx_xx" ... } from trophies.json.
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

// ---- Control Center Offline Trophy Card Support ----
// rnps-action-cards-host checks `checkOffline({ signedIn, connected })` (true when either
// signedIn === 'no' or connected === 'no'). When signedIn === 'no' with Internet ON, Sony's
// native ConsolidatedOfflineTrophyUam reads local trophy2 data via TrophyAccessor (which hits
// our ListTitlesByNpTitleId_Hook above) while Remote Play / Chiaki and RetroAchievements keep
// full network connectivity.
//
// On consoles where PSN sign-in is spoofed (e.g. ps5-reborn returning SIGNED_IN=3 at boot),
// we scope sceNpManagerIntGetSigninState -> SIGNED_OUT(2) for VSH/RNPS UI modules and send a
// one-shot SCE_NP_STATE_SIGNED_OUT(1) notification through libReactNative.Modules.Vsh.sprx's
// NpStateManager so rnps-action-cards-host immediately switches to ConsolidatedOfflineTrophyUam.

struct CodeRange
{
    std::uint64_t start;
    std::uint64_t end;
};

constexpr std::size_t kMaxVshRanges = 8;
CodeRange g_vsh_ranges[kMaxVshRanges] = {};
std::size_t g_vsh_range_count = 0;

using GetSigninStateFn = std::int32_t (*)(std::int32_t user_id, std::int32_t *state);
GetSigninStateFn g_signin_orig = nullptr;
DetourHandle g_signin_hook = {};
bool g_signin_hook_installed = false;

using NpStateCallbackAFn = void (*)(std::int32_t user_id, std::int32_t state, void *userdata);
struct LoginUserIdList
{
    std::int32_t user_id[4];
};
using GetLoginUserIdListFn = std::int32_t (*)(LoginUserIdList *list);

void collect_vsh_signin_ranges(pid_t pid)
{
    g_vsh_range_count = 0;
    static constexpr const char *kTargetMods[] = {
        "Sce.Vsh.Np.Manager.dll.sprx",
        "libReactNative.Modules.Vsh.sprx",
        "ReactNative.Modules.Vsh.dll.sprx",
        "Sce.Vsh.Np.TrophyAccessor.dll.sprx",
        "ReactNative.Modules.Vsh.Trophy.dll.sprx",
    };
    for (const char *name : kTargetMods)
    {
        if (g_vsh_range_count >= kMaxVshRanges)
            break;
        std::uint32_t h = 0;
        if (kernel_dynlib_handle(pid, name, &h) != 0)
            continue;
        module_info_t info = {};
        if (::syscall(SYS_dl_get_info_2, pid, 1, h, &info) != 0)
            continue;
        if (info.sections[0].vaddr != 0 && info.sections[0].size != 0)
        {
            g_vsh_ranges[g_vsh_range_count++] = {
                info.sections[0].vaddr,
                info.sections[0].vaddr + info.sections[0].size,
            };
        }
    }
}

std::int32_t GetSigninState_Hook(std::int32_t user_id, std::int32_t *state)
{
    const std::int32_t rc = g_signin_orig != nullptr ? g_signin_orig(user_id, state) : -1;
    if (g_quit.load(std::memory_order_acquire) || rc != 0 || state == nullptr || *state != 3)
        return rc;

    const std::uint64_t ra0 =
        static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));
    for (std::size_t i = 0; i < g_vsh_range_count; ++i)
    {
        if (ra0 >= g_vsh_ranges[i].start && ra0 < g_vsh_ranges[i].end)
        {
            *state = 2; // SCE_NP_SIGNIN_STATE_SIGNED_OUT
            break;
        }
    }
    return rc;
}

void install_offline_cc_trophy_support(pid_t pid)
{
    collect_vsh_signin_ranges(pid);
    if (g_vsh_range_count == 0)
        return;

    std::uint32_t np_h = 0;
    if (kernel_dynlib_handle(pid, "libSceNpManager.sprx", &np_h) != 0)
        return;
    const std::intptr_t signin_addr =
        kernel_dynlib_dlsym(pid, np_h, "sceNpManagerIntGetSigninState");
    if (signin_addr == 0)
        return;

    if (!InstallDetourEx(static_cast<std::uint64_t>(signin_addr),
                         reinterpret_cast<void *>(&GetSigninState_Hook),
                         reinterpret_cast<void **>(&g_signin_orig), &g_signin_hook))
    {
        log_msg("warn: sceNpManagerIntGetSigninState hook failed: %s", DetourLastError());
        return;
    }
    g_signin_hook_installed = true;
    log_msg("hooked sceNpManagerIntGetSigninState @ 0x%lx OK (scoped to %zu VSH modules)",
            static_cast<unsigned long>(signin_addr), g_vsh_range_count);

    // Check if any logged-in user currently reports SIGNED_IN (3) (e.g. ps5-reborn).
    // If already signed out, rnps-action-cards-host is already in offline Trophy Card mode.
    std::uint32_t us_h = 0;
    if (kernel_dynlib_handle(pid, "libSceUserService.sprx", &us_h) != 0)
        return;
    const std::intptr_t users_addr =
        kernel_dynlib_dlsym(pid, us_h, "sceUserServiceGetLoginUserIdList");
    if (users_addr == 0)
        return;
    auto get_users = reinterpret_cast<GetLoginUserIdListFn>(users_addr);
    LoginUserIdList list = {{-1, -1, -1, -1}};
    if (get_users(&list) != 0)
        return;

    bool any_signed_in = false;
    for (int i = 0; i < 4; ++i)
    {
        if (list.user_id[i] == -1)
            continue;
        std::int32_t st = 0;
        if (g_signin_orig != nullptr && g_signin_orig(list.user_id[i], &st) == 0 && st == 3)
            any_signed_in = true;
    }
    if (!any_signed_in)
        return;

    // Dynamically locate libReactNative.Modules.Vsh.sprx's internal NpStateManager callback and
    // singleton by decoding `leaq cb(%rip), %rdi; leaq mgr(%rip), %rsi; call` inside the exported
    // symbol `NpStateManagerStart`. Zero hardcoded firmware offsets.
    std::uint32_t rn_h = 0;
    if (kernel_dynlib_handle(pid, "libReactNative.Modules.Vsh.sprx", &rn_h) != 0)
        return;
    const std::intptr_t start_addr = kernel_dynlib_dlsym(pid, rn_h, "NpStateManagerStart");
    if (start_addr == 0 || !MakeCodeReadable(static_cast<std::uint64_t>(start_addr), 208))
        return;

    const auto *code = reinterpret_cast<const std::uint8_t *>(start_addr);
    std::size_t off = 0;
    std::uintptr_t last_rdi_target = 0;
    std::uintptr_t last_rsi_target = 0;
    bool have_rdi = false;
    bool have_rsi = false;
    NpStateCallbackAFn np_cb = nullptr;
    void *np_mgr = nullptr;

    while (off < 192)
    {
        hde64s hs = {};
        const unsigned int len = hde64_disasm(code + off, &hs);
        if (len == 0 || (hs.flags & F_ERROR))
            break;
        const std::uintptr_t next_ip = static_cast<std::uintptr_t>(start_addr) + off + len;
        if (len == 7 && code[off] == 0x48 && code[off + 1] == 0x8d && code[off + 2] == 0x3d)
        {
            std::int32_t disp = 0;
            std::memcpy(&disp, code + off + 3, 4);
            last_rdi_target = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(next_ip) + disp);
            have_rdi = true;
            have_rsi = false;
        }
        else if (have_rdi && len == 7 && code[off] == 0x48 && code[off + 1] == 0x8d && code[off + 2] == 0x35)
        {
            std::int32_t disp = 0;
            std::memcpy(&disp, code + off + 3, 4);
            last_rsi_target = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(next_ip) + disp);
            have_rsi = true;
        }
        else if (have_rdi && have_rsi && code[off] == 0xe8)
        {
            np_cb = reinterpret_cast<NpStateCallbackAFn>(last_rdi_target);
            np_mgr = reinterpret_cast<void *>(last_rsi_target);
            break;
        }
        else
        {
            have_rdi = false;
            have_rsi = false;
        }
        off += len;
    }

    if (np_cb == nullptr || np_mgr == nullptr)
        return;
    if (*reinterpret_cast<const std::int32_t *>(np_mgr) <= 0)
        return;

    int notified = 0;
    for (int i = 0; i < 4; ++i)
    {
        if (list.user_id[i] == -1)
            continue;
        np_cb(list.user_id[i], 1 /* SCE_NP_STATE_SIGNED_OUT */, np_mgr);
        ++notified;
    }
    log_msg("notified NpStateManager SIGNED_OUT for %d user(s) -> Control Center offline Trophy Cards active",
            notified);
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

    install_offline_cc_trophy_support(pid);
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
                            send_http(cfd, "fwd-trophy-card 3.0\n");
                        else if (std::strncmp(req, "POST /quit ", 11) == 0)
                        {
                            g_quit.store(true, std::memory_order_release);
                            const bool ok1 = g_hook_installed && RevertDetour(&g_hook);
                            const bool ok2 = !g_signin_hook_installed || RevertDetour(&g_signin_hook);
                            log_msg("unloaded: reverted list=%d signin=%d", ok1 ? 1 : 0, ok2 ? 1 : 0);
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
