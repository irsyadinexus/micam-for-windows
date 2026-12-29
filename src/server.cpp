// Local HTTP server implementation.
#include "server.hpp"

#include "net.h"
#include "resources.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <vector>

namespace {

const char* CSP =
    "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
    "img-src 'self' data: blob:; media-src 'self' blob:; connect-src 'self' ws:; "
    "object-src 'none'; base-uri 'none'; frame-ancestors 'none'";

using HeaderMap = std::map<std::string, std::string>;

struct Asset {
    const char* data = nullptr;
    size_t size = 0;
    const char* content_type = nullptr;
};

bool load_asset(int id, const char* content_type, Asset& out) {
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!res) return false;
    DWORD size = SizeofResource(nullptr, res);
    HGLOBAL handle = LoadResource(nullptr, res);
    if (!handle) return false;
    void* data = LockResource(handle);
    if (!data) return false;
    out.data = static_cast<const char*>(data);
    out.size = size;
    out.content_type = content_type;
    return true;
}

bool find_static(const std::string& name, Asset& out) {
    if (name == "index.html") return load_asset(IDR_WEB_INDEX, "text/html; charset=utf-8", out);
    if (name == "app.js") return load_asset(IDR_WEB_APP, "text/javascript; charset=utf-8", out);
    if (name == "style.css") return load_asset(IDR_WEB_STYLE, "text/css; charset=utf-8", out);
    if (name == "video-rtc.js") return load_asset(IDR_WEB_VRTC, "text/javascript; charset=utf-8", out);
    return false;
}

void send_raw(SOCKET sock, const std::string& data) {
    send_all(sock, data.data(), data.size());
}

void send_response(SOCKET sock, int status, const std::string& content_type, const std::string& body,
                   const std::string& extra_headers = "", bool head_only = false) {
    std::string head;
    head.reserve(256);
    head += "HTTP/1.1 " + std::to_string(status) + " " + http_status_text(status) + "\r\n";
    head += "Content-Type: " + content_type + "\r\n";
    head += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    head += "Cache-Control: no-store\r\n";
    head += "X-Content-Type-Options: nosniff\r\n";
    head += "Referrer-Policy: no-referrer\r\n";
    head += extra_headers;
    head += "Connection: close\r\n\r\n";
    if (!head_only) head += body;
    send_raw(sock, head);
}

void send_json(SOCKET sock, int status, const Json& payload) {
    send_response(sock, status, "application/json; charset=utf-8", payload.dump());
}

void send_error(SOCKET sock, int status, const std::string& message) {
    Json out = Json::object();
    out.set("status", "error");
    out.set("error", message);
    send_json(sock, status, out);
}

bool read_request(SOCKET sock, std::string& buffer, size_t max_head) {
    char chunk[8192];
    while (buffer.find("\r\n\r\n") == std::string::npos) {
        if (buffer.size() > max_head) return false;
        int n = recv(sock, chunk, sizeof(chunk), 0);
        if (n <= 0) return false;
        buffer.append(chunk, static_cast<size_t>(n));
    }
    return true;
}

}  // namespace

std::string http_status_text(int status) {
    switch (status) {
        case 200: return "OK";
        case 201: return "Created";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        default: return "Error";
    }
}

HttpServer::HttpServer(Service& service, int port) : service_(service), port_(port) {}

HttpServer::~HttpServer() {
    stop();
}

bool HttpServer::start() {
    listen_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listen_ == INVALID_SOCKET) return false;
    BOOL exclusive = 1;
    setsockopt(listen_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<u_short>(port_));
    if (bind(listen_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closesocket(listen_);
        listen_ = INVALID_SOCKET;
        return false;
    }
    int len = sizeof(addr);
    getsockname(listen_, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    if (listen(listen_, SOMAXCONN) != 0) {
        closesocket(listen_);
        listen_ = INVALID_SOCKET;
        return false;
    }
    running_ = true;
    accept_thread_ = std::thread([this] { accept_loop(); });
    return true;
}

void HttpServer::stop() {
    if (!running_.exchange(false)) {
        if (listen_ != INVALID_SOCKET) {
            closesocket(listen_);
            listen_ = INVALID_SOCKET;
        }
        return;
    }
    if (listen_ != INVALID_SOCKET) {
        closesocket(listen_);
        listen_ = INVALID_SOCKET;
    }
    if (accept_thread_.joinable()) accept_thread_.join();
}

static void graceful_close(SOCKET client);

void HttpServer::accept_loop() {
    while (running_) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(listen_, &readfds);
        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 250000;
        int ready = select(0, &readfds, nullptr, nullptr, &tv);
        if (!running_) break;
        if (ready <= 0) continue;
        SOCKET client = accept(listen_, nullptr, nullptr);
        if (client == INVALID_SOCKET) continue;
        last_activity_.store(GetTickCount64());
        if (!running_) {
            closesocket(client);
            break;
        }
        DWORD timeout = 30000;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        std::thread([this, client] {
            handle_client(client);
            graceful_close(client);
        }).detach();
    }
}

// Send FIN first, then drain any unread request bytes. Closing a socket that
// still has unread input sends an RST on Windows, which discards the response.
static void graceful_close(SOCKET client) {
    shutdown(client, SD_SEND);
    DWORD timeout = 250;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    char sink[4096];
    size_t total = 0;
    while (total < 512 * 1024) {
        int n = recv(client, sink, sizeof(sink), 0);
        if (n <= 0) break;
        total += static_cast<size_t>(n);
    }
    closesocket(client);
}

void HttpServer::handle_client(SOCKET client) {
    std::string buffer;
    if (!read_request(client, buffer, 128 * 1024)) return;
    size_t head_end = buffer.find("\r\n\r\n");
    std::string head = buffer.substr(0, head_end);
    std::string rest = buffer.substr(head_end + 4);

    size_t first_end = head.find("\r\n");
    std::string request_line = first_end == std::string::npos ? head : head.substr(0, first_end);
    std::vector<std::string> parts = split(request_line, ' ');
    if (parts.size() < 2) return;
    std::string method = parts[0];
    std::string target = parts[1];

    size_t qpos = target.find('?');
    std::string path = qpos == std::string::npos ? target : target.substr(0, qpos);
    std::string query = qpos == std::string::npos ? "" : target.substr(qpos + 1);

    HeaderMap headers;
    size_t line_start = first_end == std::string::npos ? head.size() : first_end + 2;
    while (line_start < head.size()) {
        size_t line_end = head.find("\r\n", line_start);
        if (line_end == std::string::npos) line_end = head.size();
        std::string line = head.substr(line_start, line_end - line_start);
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = lower_ascii(trim(line.substr(0, colon)));
            std::string value = trim(line.substr(colon + 1));
            if (!headers.count(name)) headers[name] = value;
        }
        line_start = line_end + 2;
    }

    auto header = [&](const std::string& name) -> std::string {
        auto it = headers.find(name);
        return it == headers.end() ? "" : it->second;
    };
    auto allowed_origin = [&]() -> bool {
        std::string origin = header("origin");
        if (origin.empty()) return true;
        return origin == "http://127.0.0.1:" + std::to_string(port_) || origin == "http://localhost:" + std::to_string(port_);
    };

    auto read_body = [&](size_t length) -> std::string {
        std::string body = rest;
        while (body.size() < length) {
            char chunk[8192];
            int want = static_cast<int>(std::min<size_t>(length - body.size(), sizeof(chunk)));
            int n = recv(client, chunk, want, 0);
            if (n <= 0) break;
            body.append(chunk, static_cast<size_t>(n));
        }
        if (body.size() > length) body.resize(length);
        return body;
    };

    if (method == "GET" || method == "HEAD") {
        bool head_only = method == "HEAD";
        if (path == "/g2r/ws") {
            // WebSocket upgrade is handled below with its own response path.
            if (!allowed_origin()) {
                send_error(client, 403, "Forbidden origin.");
                return;
            }
            std::string upgrade = lower_ascii(header("upgrade"));
            std::string key = header("sec-websocket-key");
            std::string version = header("sec-websocket-version");
            if (version.empty()) version = "13";
            if (upgrade != "websocket" || key.empty()) {
                send_error(client, 400, "WebSocket upgrade required.");
                return;
            }
            if (query.empty()) {
                send_error(client, 400, "Missing stream name.");
                return;
            }
            Go2RTC& engine = service_.engine();
            if (!engine.alive() || !engine.api_port) {
                send_error(client, 503, "The camera engine is not running.");
                return;
            }
            SOCKET upstream = connect_loopback(engine.api_port, 8000);
            if (upstream == INVALID_SOCKET) {
                send_error(client, 502, "The camera engine refused the connection.");
                return;
            }
            DWORD handshake_timeout = 8000;
            setsockopt(upstream, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&handshake_timeout), sizeof(handshake_timeout));
            std::string request = "GET /api/ws?" + query + " HTTP/1.1\r\n";
            request += "Host: 127.0.0.1:" + std::to_string(engine.api_port) + "\r\n";
            request += "Upgrade: websocket\r\nConnection: Upgrade\r\n";
            request += "Sec-WebSocket-Key: " + key + "\r\n";
            request += "Sec-WebSocket-Version: " + version + "\r\n\r\n";
            if (!send_all(upstream, request.data(), request.size())) {
                closesocket(upstream);
                send_error(client, 502, "The camera engine refused the connection.");
                return;
            }
            std::string up;
            char chunk[4096];
            while (up.find("\r\n\r\n") == std::string::npos) {
                int n = recv(upstream, chunk, sizeof(chunk), 0);
                if (n <= 0) break;
                up.append(chunk, static_cast<size_t>(n));
                if (up.size() > 131072) break;
            }
            size_t sep = up.find("\r\n\r\n");
            if (sep == std::string::npos) {
                closesocket(upstream);
                if (up.empty()) send_error(client, 502, "The camera engine refused the connection.");
                return;
            }
            std::string up_head = up.substr(0, sep);
            std::string up_rest = up.substr(sep + 4);
            size_t first_line_end = up_head.find("\r\n");
            std::string status_line = first_line_end == std::string::npos ? up_head : up_head.substr(0, first_line_end);
            if (status_line.find(" 101 ") == std::string::npos) {
                send_raw(client, up_head + "\r\n\r\n" + up_rest);
                closesocket(upstream);
                return;
            }
            send_raw(client, up_head + "\r\n\r\n" + up_rest);
            if (!running_) {
                closesocket(upstream);
                return;
            }
            DWORD infinite = 0;
            setsockopt(upstream, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&infinite), sizeof(infinite));
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&infinite), sizeof(infinite));
            // Relay WebSocket frames end to end until either side closes.
            while (true) {
                fd_set readfds;
                FD_ZERO(&readfds);
                FD_SET(client, &readfds);
                FD_SET(upstream, &readfds);
                timeval tv{};
                tv.tv_sec = 60;
                int ready = select(0, &readfds, nullptr, nullptr, &tv);
                if (!running_) break;
                if (ready < 0) break;
                if (ready == 0) continue;
                bool done = false;
                for (SOCKET sock : {client, upstream}) {
                    if (!FD_ISSET(sock, &readfds)) continue;
                    char data[65536];
                    int n = recv(sock, data, sizeof(data), 0);
                    if (n <= 0) {
                        done = true;
                        break;
                    }
                    SOCKET peer = sock == client ? upstream : client;
                    if (!send_all(peer, data, static_cast<size_t>(n))) {
                        done = true;
                        break;
                    }
                }
                if (done) break;
            }
            closesocket(upstream);
            return;
        }
        if (starts_with(path, "/api/")) {
            if (!allowed_origin()) {
                send_error(client, 403, "Forbidden origin.");
                return;
            }
            if (path == "/api/app/state") {
                try {
                    send_json(client, 200, service_.state());
                } catch (const std::exception& exc) {
                    log_error("server", std::string("State request failed: ") + exc.what());
                    send_error(client, 500, "Could not read the application state.");
                }
                return;
            }
            if (path == "/api/app/logs") {
                auto params = parse_query(query);
                int tail = 250;
                auto it = params.find("tail");
                if (it != params.end()) {
                    char* end = nullptr;
                    long value = std::strtol(it->second.c_str(), &end, 10);
                    if (end && *end == '\0' && !it->second.empty()) tail = static_cast<int>(value);
                }
                try {
                    send_json(client, 200, service_.logs(tail));
                } catch (const std::exception& exc) {
                    log_error("server", std::string("Log request failed: ") + exc.what());
                    send_error(client, 500, "Could not read the logs.");
                }
                return;
            }
            if (path == "/api/app/health") {
                Json out = Json::object();
                out.set("status", "ok");
                send_json(client, 200, out);
                return;
            }
            send_error(client, 404, "Not found.");
            return;
        }
        std::string name = (path.empty() || path == "/") ? "index.html" : path.substr(1);
        Asset asset;
        if (!find_static(name, asset)) {
            send_response(client, 404, "text/plain; charset=utf-8", "Not found", "", head_only);
            return;
        }
        std::string extra = name == "index.html" ? std::string("Content-Security-Policy: ") + CSP + "\r\n" : "";
        send_response(client, 200, asset.content_type, std::string(asset.data, asset.size), extra, head_only);
        return;
    }

    if (method == "POST") {
        if (!starts_with(path, "/api/app/")) {
            send_error(client, 404, "Not found.");
            return;
        }
        if (!allowed_origin() || header("x-micam") != "1") {
            send_error(client, 403, "Forbidden request.");
            return;
        }
        long length = 0;
        std::string length_text = header("content-length");
        if (!length_text.empty()) {
            char* end = nullptr;
            length = std::strtol(length_text.c_str(), &end, 10);
            if (!end || *end != '\0') length = 0;
        }
        if (length < 0 || length > 64 * 1024) {
            send_error(client, 413, "Request is too large.");
            return;
        }
        std::string body = read_body(static_cast<size_t>(length));
        Json payload = Json::object();
        if (!body.empty()) {
            if (!Json::parse(body, payload)) {
                send_error(client, 400, "Invalid JSON body.");
                return;
            }
            if (!payload.is_object()) {
                send_error(client, 400, "Invalid request.");
                return;
            }
        }
        try {
            Json result;
            if (path == "/api/app/login") result = service_.login(payload);
            else if (path == "/api/app/logout") result = service_.logout(payload);
            else if (path == "/api/app/devices") result = service_.devices(payload);
            else if (path == "/api/app/cameras") result = service_.add_camera(payload);
            else if (path == "/api/app/cameras/update") result = service_.update_camera(payload);
            else if (path == "/api/app/cameras/remove") result = service_.remove_camera(payload);
            else if (path == "/api/app/snapshot") result = service_.snapshot(payload);
            else if (path == "/api/app/firewall/allow") result = service_.allow_firewall();
            else if (path == "/api/app/open") result = service_.open_folder(payload);
            else {
                send_error(client, 404, "Not found.");
                return;
            }
            send_json(client, 200, result);
        } catch (const AppError& exc) {
            send_error(client, 400, exc.what());
        } catch (const Go2RTCError& exc) {
            send_error(client, 400, exc.what());
        } catch (const std::exception& exc) {
            log_error("server", std::string("Unhandled error in ") + path + ": " + exc.what());
            send_error(client, 500, "An unexpected error occurred. Check the logs for details.");
        }
        return;
    }

    send_error(client, 405, "Method not allowed.");
}
