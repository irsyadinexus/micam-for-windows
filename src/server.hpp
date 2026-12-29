// Local HTTP server: embedded UI, application API, and go2rtc WebSocket tunnel.
#pragma once

#include "common.h"
#include "json.hpp"
#include "service.hpp"

#include <atomic>
#include <string>
#include <thread>

class HttpServer {
public:
    HttpServer(Service& service, int port);
    ~HttpServer();

    bool start();  // binds the socket; throws std::runtime_error on failure
    void stop();
    int port() const { return port_; }
    unsigned long long last_activity_ms() const { return last_activity_.load(); }

private:
    Service& service_;
    SOCKET listen_ = INVALID_SOCKET;
    int port_ = 0;
    std::atomic<bool> running_{false};
    std::atomic<unsigned long long> last_activity_{0};
    std::thread accept_thread_;

    void accept_loop();
    void handle_client(SOCKET client);
};

// Shared helpers (also used by the WebSocket tunnel).
std::string http_status_text(int status);
