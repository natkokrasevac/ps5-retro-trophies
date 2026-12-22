// ps5fwdgen - Standalone payload that injects Forwarder Trophy Cards into SceShellUI.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Browser-close safeguard, helper cleanup, and SceShellUI restart watcher
// adapted from ps5-badge-loader (GPL-3.0).

#include "config.hpp"
#include "exit_sync.hpp"
#include "web_server.hpp"

#include <onion/proc_query.h>

#include <arpa/inet.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

extern "C"
{
    struct proc;
    struct proc *get_proc_by_pid(pid_t pid);
    int inject_elf(struct proc *proc, void *elf);
    extern std::uint8_t fwd_shellui_elf_start[];
    int sceKernelSendNotificationRequest(int, void *, std::size_t, int);
    int sceKernelSetProcessName(const char *name);
}

namespace
{

constexpr const char *kDir = rt::kDataDir;
constexpr const char *kPidFile = rt::kPidPath;
constexpr const char *kLogPath = rt::kLogPath;
constexpr int kControlPort = 10245;

std::string http_local(int port, const char *method, const char *path)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return {};
    timeval tv = {2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<std::uint16_t>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    std::string out;
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0)
    {
        char req[160];
        const int n = std::snprintf(req, sizeof(req),
                                    "%s %s HTTP/1.0\r\nContent-Length: 0\r\n\r\n", method, path);
        if (n > 0)
            (void)::send(fd, req, static_cast<std::size_t>(n), 0);
        char buf[256];
        ssize_t got = 0;
        while ((got = ::recv(fd, buf, sizeof(buf), 0)) > 0)
            out.append(buf, static_cast<std::size_t>(got));
    }
    ::close(fd);
    const std::size_t body = out.find("\r\n\r\n");
    return body == std::string::npos ? out : out.substr(body + 4);
}

void unload_running_module()
{
    const std::string ver = http_local(kControlPort, "GET", "/version");
    if (ver.empty())
        return;
    const std::string bye = http_local(kControlPort, "POST", "/quit");
    (void)bye;
    ::usleep(400 * 1000);
}

struct NotifyRequest
{
    char pad[45];
    char message[3075];
};

void notify(const char *fmt, ...)
{
    NotifyRequest req = {};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(req.message, sizeof(req.message), fmt, ap);
    va_end(ap);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

void logf(const char *fmt, ...)
{
    (void)::mkdir(kDir, 0777);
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

    struct timespec ts = {};
    ::clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm_utc = {};
    ::gmtime_r(&ts.tv_sec, &tm_utc);
    char line[900];
    int len = std::snprintf(line, sizeof(line), "%04d-%02d-%02d %02d:%02d:%02d [payload] %s\n",
                            tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
                            tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec, text);
    if (len > 0)
    {
        if (len > static_cast<int>(sizeof(line)) - 1)
            len = static_cast<int>(sizeof(line)) - 1;
        (void)::write(fd, line, static_cast<std::size_t>(len));
    }
    ::close(fd);
}

void stop_previous_watcher()
{
    (void)::mkdir(kDir, 0777);
    const int fd = ::open(kPidFile, O_RDONLY);
    if (fd >= 0)
    {
        char buf[16] = {};
        (void)::read(fd, buf, sizeof(buf) - 1);
        ::close(fd);
        const pid_t old = static_cast<pid_t>(std::atoi(buf));
        if (old > 1 && old != ::getpid() && ::kill(old, 0) == 0)
        {
            (void)::kill(old, SIGKILL);
            logf("stopped previous watcher pid %d", static_cast<int>(old));
        }
    }
    const int out = ::open(kPidFile, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out >= 0)
    {
        char buf[16];
        const int n = std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(::getpid()));
        if (n > 0)
            (void)::write(out, buf, static_cast<std::size_t>(n));
        ::close(out);
    }
}

bool still_the_watcher()
{
    const int fd = ::open(kPidFile, O_RDONLY);
    if (fd < 0)
        return true;
    char buf[16] = {};
    (void)::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    const pid_t in_file = static_cast<pid_t>(std::atoi(buf));
    return in_file <= 0 || in_file == ::getpid();
}

// Payload Manager runs inside SceNKWebProcess; injecting into SceShellUI while
// the browser or its helpers are alive can freeze ShellUI.
bool wait_browser_closed(const char *when)
{
    if (onion_find_pid("SceNKWebProcess") <= 0)
        return true;
    logf("%s: SceNKWebProcess is open; waiting until payload manager closes", when);
    notify("Forwarder Trophy Cards will load when you leave the payload manager.");
    for (int i = 0; onion_find_pid("SceNKWebProcess") > 0; ++i)
    {
        ::usleep(250 * 1000);
        if (i % 4 == 3 && !still_the_watcher())
        {
            logf("watcher %d superseded while waiting for browser", static_cast<int>(::getpid()));
            return false;
        }
    }
    logf("%s: SceNKWebProcess closed", when);
    ::usleep(500 * 1000);
    return still_the_watcher();
}

void close_browser_helpers()
{
    static constexpr const char *kHelpers[] = {"SceNKUIProcess", "SceNKNetworkProcess"};
    bool any = false;
    for (const char *name : kHelpers)
    {
        const pid_t pid = onion_find_pid(name);
        if (pid <= 0)
            continue;
        any = true;
        (void)::kill(pid, SIGKILL);
        logf("closing browser helper %s (pid=%d)", name, static_cast<int>(pid));
    }
    if (!any)
        return;
    for (int i = 0; i < 100; ++i)
    {
        bool left = false;
        for (const char *name : kHelpers)
        {
            if (onion_find_pid(name) > 0)
                left = true;
        }
        if (!left)
        {
            logf("browser helpers closed; waiting 2s before inject");
            ::sleep(2);
            return;
        }
        ::usleep(50 * 1000);
    }
    logf("browser helpers still running after 5s");
}

pid_t wait_for_shellui()
{
    for (int i = 0; i < 60; ++i)
    {
        const pid_t pid = onion_find_pid("SceShellUI");
        if (pid > 0)
            return pid;
        ::usleep(500 * 1000);
    }
    return -1;
}

bool inject_into(pid_t pid)
{
    for (int attempt = 1; attempt <= 3; ++attempt)
    {
        logf("injecting shellui_mod.elf into SceShellUI (pid=%d, attempt %d/3)",
             static_cast<int>(pid), attempt);
        struct proc *target = get_proc_by_pid(pid);
        if (target == nullptr)
        {
            logf("get_proc_by_pid(%d) failed", static_cast<int>(pid));
            return false;
        }
        const bool ok = inject_elf(target, fwd_shellui_elf_start) != 0;
        std::free(target);
        logf("injection result (attempt %d): %s", attempt, ok ? "ok" : "FAILED");
        if (ok)
            return true;
        if (attempt < 3)
        {
            ::sleep(1);
            pid = onion_find_pid("SceShellUI");
            if (pid <= 0)
                return false;
        }
    }
    return false;
}

} // namespace

int main()
{
    ::signal(SIGPIPE, SIG_IGN);
    (void)sceKernelSetProcessName("ps5-retro-trophies.elf");
    rt::ensure_storage_layout();
    const rt::Config cfg = rt::load_config();
    logf("==== ps5-retro-trophies starting (pid=%d)", static_cast<int>(::getpid()));
    stop_previous_watcher();
    if (!wait_browser_closed("start"))
        return 0;
    close_browser_helpers();
    unload_running_module();

    pid_t shellui_pid = wait_for_shellui();
    if (shellui_pid <= 0)
    {
        logf("SceShellUI not found");
        notify("PS5 Retro Trophies: SceShellUI not found.");
        return 1;
    }

    if (!inject_into(shellui_pid))
    {
        notify("PS5 Retro Trophies: injection failed (check log).");
        return 1;
    }

    web_server::Server web([](const char *msg) { logf("%s", msg); });
    const bool web_ok = web.start(cfg.web_port);
    if (cfg.startup_toast)
    {
        if (web_ok)
            notify("PS5 Retro Trophies active!\nWeb UI: http://%s:%d", web.local_ip().c_str(),
                   web.bound_port());
        else
            notify("PS5 Retro Trophies active!");
    }

    // Watch for SceShellUI restarts (e.g. rest mode) and re-inject,
    // with a circuit breaker if ShellUI restarts rapidly after injection.
    // Also watch synced forwarders and auto-sync RetroAchievements unlocks on exit.
    exit_sync::ExitWatcher exit_watcher(
        [](const char *msg) { logf("%s", msg); },
        [](const char *msg) { notify("%s", msg); });

    time_t last_inject = ::time(nullptr);
    int rapid_restarts = 0;
    for (;;)
    {
        ::sleep(2);
        if (!still_the_watcher())
            return 0;
        exit_watcher.poll_tick();
        pid_t cur = onion_find_pid("SceShellUI");
        if (cur > 0 && cur != shellui_pid)
        {
            const time_t now = ::time(nullptr);
            if (now - last_inject < 30)
            {
                ++rapid_restarts;
                if (rapid_restarts >= 2)
                {
                    logf("SceShellUI restarted %d times within 30s; stopping watcher",
                         rapid_restarts);
                    notify("Forwarder Trophy Cards: paused after rapid ShellUI restarts.");
                    return 1;
                }
            }
            else
            {
                rapid_restarts = 0;
            }
            logf("SceShellUI restarted (%d -> %d), waiting 3s before re-inject",
                 static_cast<int>(shellui_pid), static_cast<int>(cur));
            ::sleep(3);
            if (!still_the_watcher() || !wait_browser_closed("restart"))
                return 0;
            close_browser_helpers();
            cur = onion_find_pid("SceShellUI");
            if (cur <= 0)
                continue;
            shellui_pid = cur;
            last_inject = ::time(nullptr);
            (void)inject_into(shellui_pid);
        }
    }
    return 0;
}
