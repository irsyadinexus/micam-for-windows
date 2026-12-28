// MiCam for Windows - shared utilities.
#include "common.h"

#include <bcrypt.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>

// -- text -------------------------------------------------------------------

std::string to_utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring to_wide(const std::string& text) {
    if (text.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring out(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

std::string trim(const std::string& text) {
    size_t start = 0;
    size_t end = text.size();
    while (start < end && static_cast<unsigned char>(text[start]) <= ' ') start++;
    while (end > start && static_cast<unsigned char>(text[end - 1]) <= ' ') end--;
    return text.substr(start, end - start);
}

std::string lower_ascii(std::string text) {
    for (char& ch : text) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return text;
}

std::string collapse_ws(const std::string& text) {
    std::string out;
    bool space = false;
    for (unsigned char ch : text) {
        if (ch <= ' ') {
            space = !out.empty();
        } else {
            if (space) out.push_back(' ');
            space = false;
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

std::vector<std::string> split(const std::string& text, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t pos = text.find(sep, start);
        if (pos == std::string::npos) {
            out.push_back(text.substr(start));
            return out;
        }
        out.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= text.size()) {
        size_t pos = text.find('\n', start);
        if (pos == std::string::npos) {
            std::string line = text.substr(start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) out.push_back(line);
            break;
        }
        std::string line = text.substr(start, pos - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
        start = pos + 1;
    }
    return out;
}

std::string join(const std::vector<std::string>& items, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < items.size(); i++) {
        if (i) out += sep;
        out += items[i];
    }
    return out;
}

std::string replace_all(std::string text, const std::string& from, const std::string& to) {
    if (from.empty()) return text;
    size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

bool starts_with(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

// -- paths and files --------------------------------------------------------

std::wstring exe_dir() {
    std::wstring buffer(1024, L'\0');
    while (true) {
        DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (size == 0) return L".";
        if (size < buffer.size()) {
            buffer.resize(size);
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
    size_t slash = buffer.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return L".";
    return buffer.substr(0, slash);
}

std::wstring join_path(const std::wstring& base, const std::wstring& name) {
    if (base.empty()) return name;
    wchar_t last = base.back();
    if (last == L'\\' || last == L'/') return base + name;
    return base + L"\\" + name;
}

std::wstring absolute_path(const std::wstring& path) {
    if (path.empty()) return path;
    DWORD needed = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (needed == 0) return path;
    std::wstring out(needed, L'\0');
    DWORD size = GetFullPathNameW(path.c_str(), needed, out.data(), nullptr);
    if (size == 0) return path;
    out.resize(size);
    return out;
}

bool file_exists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool dir_exists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool ensure_dir(const std::wstring& path) {
    if (path.empty()) return false;
    if (dir_exists(path)) return true;
    size_t pos = path.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos > 0) {
        std::wstring parent = path.substr(0, pos);
        if (!parent.empty() && parent.back() == L':' ) {
            // drive root like "C:" - nothing to create
        } else if (!ensure_dir(parent)) {
            return false;
        }
    }
    return CreateDirectoryW(path.c_str(), nullptr) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
}

std::optional<std::string> read_file_bytes(const std::wstring& path) {
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return std::nullopt;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle, &size) || size.QuadPart < 0) {
        CloseHandle(handle);
        return std::nullopt;
    }
    std::string data;
    if (size.QuadPart > 0) {
        if (size.QuadPart > 64LL * 1024 * 1024) {
            CloseHandle(handle);
            return std::nullopt;
        }
        data.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        if (!ReadFile(handle, data.data(), static_cast<DWORD>(data.size()), &read, nullptr)) {
            CloseHandle(handle);
            return std::nullopt;
        }
        data.resize(read);
    }
    CloseHandle(handle);
    return data;
}

bool write_file_atomic(const std::wstring& path, const std::string& data) {
    std::wstring tmp = path + L".tmp";
    HANDLE handle = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = data.empty() ? TRUE : WriteFile(handle, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    if (ok && written != data.size()) ok = FALSE;
    if (ok) ok = FlushFileBuffers(handle);
    CloseHandle(handle);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

std::string tail_text(const std::wstring& path, size_t max_bytes) {
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle, &size)) {
        CloseHandle(handle);
        return {};
    }
    uint64_t total = static_cast<uint64_t>(size.QuadPart);
    uint64_t start = total > max_bytes ? total - max_bytes : 0;
    LARGE_INTEGER offset{};
    offset.QuadPart = static_cast<LONGLONG>(start);
    if (!SetFilePointerEx(handle, offset, nullptr, FILE_BEGIN)) {
        CloseHandle(handle);
        return {};
    }
    std::string data;
    data.resize(static_cast<size_t>(total - start));
    DWORD read = 0;
    if (!data.empty() && !ReadFile(handle, data.data(), static_cast<DWORD>(data.size()), &read, nullptr)) {
        CloseHandle(handle);
        return {};
    }
    data.resize(read);
    CloseHandle(handle);
    if (start > 0) {
        size_t nl = data.find('\n');
        if (nl != std::string::npos) data.erase(0, nl + 1);
    }
    return data;
}

// -- encoding ---------------------------------------------------------------

std::string random_hex(size_t bytes) {
    std::vector<unsigned char> buffer(bytes);
    if (BCryptGenRandom(nullptr, buffer.data(), static_cast<ULONG>(buffer.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        // Extremely unlikely fallback: time-seeded xorshift.
        uint64_t state = GetTickCount64() ^ (static_cast<uint64_t>(GetCurrentProcessId()) << 32);
        for (auto& byte : buffer) {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            byte = static_cast<unsigned char>(state & 0xFF);
        }
    }
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(bytes * 2);
    for (unsigned char byte : buffer) {
        out.push_back(hex[byte >> 4]);
        out.push_back(hex[byte & 0xF]);
    }
    return out;
}

std::string base64_encode(const unsigned char* data, size_t len) {
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < len) {
        uint32_t n = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8) | data[i + 2];
        out.push_back(table[(n >> 18) & 63]);
        out.push_back(table[(n >> 12) & 63]);
        out.push_back(table[(n >> 6) & 63]);
        out.push_back(table[n & 63]);
        i += 3;
    }
    if (i + 1 == len) {
        uint32_t n = static_cast<uint32_t>(data[i]) << 16;
        out.push_back(table[(n >> 18) & 63]);
        out.push_back(table[(n >> 12) & 63]);
        out += "==";
    } else if (i + 2 == len) {
        uint32_t n = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8);
        out.push_back(table[(n >> 18) & 63]);
        out.push_back(table[(n >> 12) & 63]);
        out.push_back(table[(n >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

static bool is_unreserved(unsigned char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
           ch == '.' || ch == '~';
}

static std::string percent_encode(const std::string& text, bool plus_for_space) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size());
    for (unsigned char ch : text) {
        if (is_unreserved(ch)) {
            out.push_back(static_cast<char>(ch));
        } else if (ch == ' ' && plus_for_space) {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(hex[ch >> 4]);
            out.push_back(hex[ch & 0xF]);
        }
    }
    return out;
}

std::string url_quote(const std::string& text) {
    return percent_encode(text, false);
}

std::string urlencode(const std::string& text) {
    return percent_encode(text, true);
}

std::string url_decode(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); i++) {
        char ch = text[i];
        if (ch == '+') {
            out.push_back(' ');
        } else if (ch == '%' && i + 2 < text.size()) {
            auto hex_value = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hex_value(text[i + 1]);
            int lo = hex_value(text[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
            out.push_back(ch);
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::map<std::string, std::string> parse_query(const std::string& query) {
    std::map<std::string, std::string> out;
    if (query.empty()) return out;
    for (const std::string& part : split(query, '&')) {
        if (part.empty()) continue;
        size_t eq = part.find('=');
        std::string key = url_decode(eq == std::string::npos ? part : part.substr(0, eq));
        std::string value = eq == std::string::npos ? "" : url_decode(part.substr(eq + 1));
        if (!out.count(key)) out[key] = value;
    }
    return out;
}

std::string form_encode(const std::vector<std::pair<std::string, std::string>>& fields) {
    std::string out;
    for (size_t i = 0; i < fields.size(); i++) {
        if (i) out.push_back('&');
        out += urlencode(fields[i].first);
        out.push_back('=');
        out += urlencode(fields[i].second);
    }
    return out;
}

// -- validation -------------------------------------------------------------

static bool valid_token(const std::string& text, const std::string& extra) {
    if (text.empty() || text.size() > 80) return false;
    for (char ch : text) {
        bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' ||
                  ch == '-';
        if (!ok && extra.find(ch) != std::string::npos) ok = true;
        if (!ok) return false;
    }
    return true;
}

bool is_valid_did(const std::string& text) {
    return valid_token(text, "");
}

bool is_valid_uid(const std::string& text) {
    return valid_token(text, "@");
}

std::optional<std::string> canonical_ipv4(const std::string& text) {
    std::string value = trim(text);
    if (value.empty()) return std::nullopt;
    in_addr addr{};
    if (InetPtonA(AF_INET, value.c_str(), &addr) != 1) return std::nullopt;
    char buffer[INET_ADDRSTRLEN] = {0};
    if (!InetNtopA(AF_INET, &addr, buffer, sizeof(buffer))) return std::nullopt;
    return std::string(buffer);
}

std::string find_mac(const std::string& info) {
    std::string low = lower_ascii(info);
    size_t pos = 0;
    while ((pos = low.find("mac:", pos)) != std::string::npos) {
        size_t i = pos + 4;
        while (i < info.size() && (info[i] == ' ' || info[i] == '\t')) i++;
        size_t start = i;
        auto is_hex_or_colon = [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == ':';
        };
        while (i < info.size() && is_hex_or_colon(info[i]) && i - start < 17) i++;
        size_t len = i - start;
        if (len >= 11) return info.substr(start, len);
        pos += 4;
    }
    return {};
}

std::string clean_message(const std::string& text, size_t limit) {
    std::string out = collapse_ws(text);
    if (out.size() > limit) out.resize(limit);
    return out;
}

// -- time -------------------------------------------------------------------

std::string format_local_time(const char* fmt) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buffer[64] = {0};
    (void)fmt;
    // Build directly to avoid locale surprises.
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                  st.wSecond);
    return buffer;
}

std::string now_stamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buffer[32] = {0};
    std::snprintf(buffer, sizeof(buffer), "%04d%02d%02d-%02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                  st.wSecond);
    return buffer;
}

std::string log_time() {
    return format_local_time(nullptr);
}

uint64_t steady_ms() {
    return GetTickCount64();
}

// -- logging ----------------------------------------------------------------

static std::mutex g_log_mutex;
static HANDLE g_log_handle = INVALID_HANDLE_VALUE;

void init_logger(const std::wstring& log_dir) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (g_log_handle != INVALID_HANDLE_VALUE) {
        CloseHandle(g_log_handle);
        g_log_handle = INVALID_HANDLE_VALUE;
    }
    ensure_dir(log_dir);
    std::wstring path = join_path(log_dir, L"app.log");
    g_log_handle = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
}

static void log_write(const char* level, const std::string& scope, const std::string& message) {
    std::string line = log_time() + " " + level + " " + scope + ": " + message + "\r\n";
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (g_log_handle != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(g_log_handle, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

void log_info(const std::string& scope, const std::string& message) {
    log_write("INFO", scope, message);
}

void log_warn(const std::string& scope, const std::string& message) {
    log_write("WARN", scope, message);
}

void log_error(const std::string& scope, const std::string& message) {
    log_write("ERROR", scope, message);
}

// -- processes --------------------------------------------------------------

int run_hidden(const std::wstring& cmdline) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = nul;
    si.hStdError = nul;
    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = cmdline;
    BOOL ok = CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) return -1;
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = static_cast<DWORD>(-1);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

std::optional<std::wstring> process_image(DWORD pid) {
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!handle) return std::nullopt;
    std::wstring buffer(32768, L'\0');
    DWORD size = static_cast<DWORD>(buffer.size());
    BOOL ok = QueryFullProcessImageNameW(handle, 0, buffer.data(), &size);
    CloseHandle(handle);
    if (!ok) return std::nullopt;
    buffer.resize(size);
    return buffer;
}
