// ps5-retro-trophies - Embedded HTTP Web Dashboard server.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <functional>
#include <pthread.h>
#include <string>

namespace web_server
{

using LogFn = std::function<void(const char *)>;

class Server
{
  public:
    explicit Server(LogFn log_fn);
    ~Server();

    // Starts the HTTP server on `preferred_port` (or next free port up to +32).
    // Returns true if started (bound_port() holds the actual bound port).
    bool start(int preferred_port);
    void stop();

    int bound_port() const { return bound_port_; }
    std::string local_ip() const { return local_ip_; }

  private:
    static void *thread_entry(void *arg);
    void run_loop();
    void handle_client(int fd);

    LogFn log_fn_;
    int listen_fd_ = -1;
    int bound_port_ = 0;
    std::string local_ip_;
    std::atomic<bool> stop_{false};
    pthread_t thread_ = {};
    bool running_ = false;
};

} // namespace web_server
