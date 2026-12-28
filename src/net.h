// MiCam for Windows - socket helpers and loopback HTTP client.
#pragma once

#include "common.h"

#include <map>
#include <string>

struct HttpResponse {
    int status = 0;
    std::multimap<std::string, std::string> headers;  // lowercase names
    std::string body;

    std::string header(const std::string& name) const {
        auto it = headers.find(name);
        return it == headers.end() ? "" : it->second;
    }
};

bool net_init();
int free_tcp_port();
int free_webrtc_port();
SOCKET connect_loopback(int port, int timeout_ms);
bool send_all(SOCKET sock, const void* data, size_t len);

// Simple HTTP/1.1 client for the local go2rtc API. Connects to 127.0.0.1:port.
// Throws Go2RTCError on connection or timeout failures.
HttpResponse http_request(int port, const std::string& method, const std::string& path_query, const std::string& body = "",
                          const std::string& content_type = "", int timeout_ms = 15000);
