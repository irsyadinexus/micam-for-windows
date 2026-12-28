// MiCam for Windows - shared utilities (UTF-8 strings, paths, files, logging).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

constexpr const char* MICAM_VERSION = "1.0.0";

// An error with a message that is safe to show to the user (HTTP 400).
struct AppError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// An engine/network error.
struct Go2RTCError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// -- text -------------------------------------------------------------------
std::string to_utf8(const std::wstring& text);
std::wstring to_wide(const std::string& text);
std::string trim(const std::string& text);
std::string lower_ascii(std::string text);
std::string collapse_ws(const std::string& text);
std::vector<std::string> split(const std::string& text, char sep);
std::vector<std::string> split_lines(const std::string& text);
std::string join(const std::vector<std::string>& items, const std::string& sep);
std::string replace_all(std::string text, const std::string& from, const std::string& to);
bool starts_with(const std::string& text, const std::string& prefix);

// -- paths and files --------------------------------------------------------
std::wstring exe_dir();
std::wstring join_path(const std::wstring& base, const std::wstring& name);
std::wstring absolute_path(const std::wstring& path);
bool file_exists(const std::wstring& path);
bool dir_exists(const std::wstring& path);
bool ensure_dir(const std::wstring& path);
std::optional<std::string> read_file_bytes(const std::wstring& path);
bool write_file_atomic(const std::wstring& path, const std::string& data);
std::string tail_text(const std::wstring& path, size_t max_bytes);

// -- encoding ---------------------------------------------------------------
std::string random_hex(size_t bytes);
std::string base64_encode(const unsigned char* data, size_t len);
std::string url_quote(const std::string& text);   // like urllib.parse.quote(text, safe="")
std::string urlencode(const std::string& text);   // query/form encoding (space -> +)
std::string url_decode(const std::string& text);  // plus -> space
std::map<std::string, std::string> parse_query(const std::string& query);
std::string form_encode(const std::vector<std::pair<std::string, std::string>>& fields);

// -- validation -------------------------------------------------------------
bool is_valid_did(const std::string& text);
bool is_valid_uid(const std::string& text);
std::optional<std::string> canonical_ipv4(const std::string& text);
std::string find_mac(const std::string& info);
std::string clean_message(const std::string& text, size_t limit = 400);

// -- time -------------------------------------------------------------------
std::string now_stamp();       // local time YYYYMMDD-HHMMSS
std::string log_time();        // local time YYYY-MM-DD HH:MM:SS
uint64_t steady_ms();

// -- logging ----------------------------------------------------------------
void init_logger(const std::wstring& log_dir);
void log_info(const std::string& scope, const std::string& message);
void log_warn(const std::string& scope, const std::string& message);
void log_error(const std::string& scope, const std::string& message);

// -- processes --------------------------------------------------------------
int run_hidden(const std::wstring& cmdline);
std::optional<std::wstring> process_image(DWORD pid);
