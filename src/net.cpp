// MiCam for Windows - socket helpers and loopback HTTP client.
#include "net.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

bool net_init() {
    WSADATA data{};
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
}

int free_tcp_port() {
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) return 0;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    int port = 0;
    if (bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
        int len = sizeof(addr);
        if (getsockname(sock, reinterpret_cast<sockaddr*>(&addr), &len) == 0) port = ntohs(addr.sin_port);
    }
    closesocket(sock);
    return port;
}

int free_webrtc_port() {
    for (int attempt = 0; attempt < 64; attempt++) {
        SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (udp == INVALID_SOCKET) return 0;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = 0;
        if (bind(udp, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            closesocket(udp);
            continue;
        }
        int len = sizeof(addr);
        if (getsockname(udp, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
            closesocket(udp);
            continue;
        }
        int port = ntohs(addr.sin_port);
        closesocket(udp);
        SOCKET tcp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (tcp == INVALID_SOCKET) continue;
        BOOL exclusive = 1;
        setsockopt(tcp, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
        sockaddr_in taddr{};
        taddr.sin_family = AF_INET;
        taddr.sin_addr.s_addr = htonl(INADDR_ANY);
        taddr.sin_port = htons(static_cast<u_short>(port));
        int ok = bind(tcp, reinterpret_cast<sockaddr*>(&taddr), sizeof(taddr)) == 0;
        closesocket(tcp);
        if (ok) return port;
    }
    return 0;
}

SOCKET connect_loopback(int port, int timeout_ms) {
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) return INVALID_SOCKET;
    u_long nonblocking = 1;
    ioctlsocket(sock, FIONBIO, &nonblocking);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<u_short>(port));
    int rc = connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    if (rc != 0) {
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK) {
            closesocket(sock);
            return INVALID_SOCKET;
        }
        fd_set writefds;
        FD_ZERO(&writefds);
        FD_SET(sock, &writefds);
        timeval tv{};
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        int ready = select(0, nullptr, &writefds, nullptr, &tv);
        if (ready <= 0) {
            closesocket(sock);
            return INVALID_SOCKET;
        }
        int so_error = 0;
        int optlen = sizeof(so_error);
        getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_error), &optlen);
        if (so_error != 0) {
            closesocket(sock);
            return INVALID_SOCKET;
        }
    }
    nonblocking = 0;
    ioctlsocket(sock, FIONBIO, &nonblocking);
    BOOL nodelay = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
    return sock;
}

bool send_all(SOCKET sock, const void* data, size_t len) {
    const char* ptr = static_cast<const char*>(data);
    size_t left = len;
    while (left > 0) {
        int chunk = static_cast<int>(std::min<size_t>(left, 1 << 20));
        int sent = send(sock, ptr, chunk, 0);
        if (sent <= 0) return false;
        ptr += sent;
        left -= static_cast<size_t>(sent);
    }
    return true;
}

static std::string decode_chunked(const std::string& raw) {
    std::string out;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t line_end = raw.find("\r\n", pos);
        if (line_end == std::string::npos) break;
        std::string size_line = raw.substr(pos, line_end - pos);
        size_t semi = size_line.find(';');
        if (semi != std::string::npos) size_line.resize(semi);
        size_line = trim(size_line);
        if (size_line.empty()) break;
        char* end = nullptr;
        unsigned long chunk = std::strtoul(size_line.c_str(), &end, 16);
        if (!end || *end != '\0') break;
        pos = line_end + 2;
        if (chunk == 0) break;
        if (pos + chunk > raw.size()) chunk = static_cast<unsigned long>(raw.size() - pos);
        out.append(raw, pos, chunk);
        pos += chunk;
        if (pos + 2 <= raw.size() && raw.compare(pos, 2, "\r\n") == 0) pos += 2;
    }
    return out;
}

HttpResponse http_request(int port, const std::string& method, const std::string& path_query, const std::string& body,
                          const std::string& content_type, int timeout_ms) {
    if (port <= 0) throw Go2RTCError("go2rtc is not reachable: no port");
    SOCKET sock = connect_loopback(port, timeout_ms > 5000 ? 5000 : timeout_ms);
    if (sock == INVALID_SOCKET) throw Go2RTCError("go2rtc is not reachable: connect failed");

    DWORD tv = static_cast<DWORD>(timeout_ms);
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));

    std::string req;
    req.reserve(256 + body.size());
    req += method + " " + path_query + " HTTP/1.1\r\n";
    req += "Host: 127.0.0.1:" + std::to_string(port) + "\r\n";
    req += "Accept: application/json\r\n";
    req += "Connection: close\r\n";
    if (!content_type.empty()) req += "Content-Type: " + content_type + "\r\n";
    if (!body.empty() || method == "POST" || method == "PUT") {
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    req += "\r\n";
    req += body;

    if (!send_all(sock, req.data(), req.size())) {
        closesocket(sock);
        throw Go2RTCError("go2rtc is not reachable: send failed");
    }

    std::string raw;
    char buffer[65536];
    while (true) {
        int n = recv(sock, buffer, sizeof(buffer), 0);
        if (n > 0) {
            raw.append(buffer, static_cast<size_t>(n));
            continue;
        }
        if (n == 0) break;
        int err = WSAGetLastError();
        closesocket(sock);
        if (err == WSAETIMEDOUT || err == WSAEWOULDBLOCK) throw Go2RTCError("go2rtc is not reachable: timed out");
        throw Go2RTCError("go2rtc is not reachable: connection error");
    }
    closesocket(sock);

    size_t head_end = raw.find("\r\n\r\n");
    if (head_end == std::string::npos) throw Go2RTCError("go2rtc returned an incomplete response.");
    std::string head = raw.substr(0, head_end);
    std::string payload = raw.substr(head_end + 4);

    HttpResponse response;
    size_t first_end = head.find("\r\n");
    std::string status_line = first_end == std::string::npos ? head : head.substr(0, first_end);
    size_t sp1 = status_line.find(' ');
    if (sp1 == std::string::npos) throw Go2RTCError("go2rtc returned an invalid response.");
    response.status = std::atoi(status_line.c_str() + sp1 + 1);

    size_t line_start = first_end == std::string::npos ? head.size() : first_end + 2;
    while (line_start < head.size()) {
        size_t line_end = head.find("\r\n", line_start);
        if (line_end == std::string::npos) line_end = head.size();
        std::string line = head.substr(line_start, line_end - line_start);
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = lower_ascii(trim(line.substr(0, colon)));
            std::string value = trim(line.substr(colon + 1));
            response.headers.emplace(name, value);
        }
        line_start = line_end + 2;
    }

    if (lower_ascii(response.header("transfer-encoding")).find("chunked") != std::string::npos) {
        response.body = decode_chunked(payload);
    } else {
        response.body = std::move(payload);
    }
    return response;
}
