// Manage the bundled go2rtc engine and its local HTTP API.
#include "go2rtc.hpp"

#include "net.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>

namespace {

std::string yaml_quote(const std::string& text) {
    std::string out = "'";
    for (char ch : text) {
        if (ch == '\'') out += "''";
        else out.push_back(ch);
    }
    out.push_back('\'');
    return out;
}

std::string yaml_unquote(const std::string& raw) {
    std::string s = trim(raw);
    if (s.empty()) return "";
    if (s[0] == '\'') {
        std::string out;
        for (size_t i = 1; i < s.size(); i++) {
            if (s[i] == '\'') {
                if (i + 1 < s.size() && s[i + 1] == '\'') {
                    out.push_back('\'');
                    i++;
                    continue;
                }
                return out;
            }
            out.push_back(s[i]);
        }
        return out;
    }
    if (s[0] == '"') {
        std::string out;
        for (size_t i = 1; i < s.size(); i++) {
            if (s[i] == '"') return out;
            if (s[i] == '\\' && i + 1 < s.size()) {
                i++;
                switch (s[i]) {
                    case 'n': out.push_back('\n'); break;
                    case 't': out.push_back('\t'); break;
                    case 'r': out.push_back('\r'); break;
                    default: out.push_back(s[i]); break;
                }
                continue;
            }
            out.push_back(s[i]);
        }
        return out;
    }
    size_t comment = s.find(" #");
    if (comment != std::string::npos) s = trim(s.substr(0, comment));
    return s;
}

// Split "key: value" (outside quotes) into key and raw value.
bool split_yaml_entry(const std::string& line, std::string& key, std::string& value) {
    std::string s = trim(line);
    if (s.empty() || s[0] == '#') return false;
    if (s[0] == '\'' || s[0] == '"') {
        char quote = s[0];
        size_t i = 1;
        while (i < s.size()) {
            if (s[i] == quote) {
                if (quote == '\'' && i + 1 < s.size() && s[i + 1] == '\'') {
                    i += 2;
                    continue;
                }
                break;
            }
            if (quote == '"' && s[i] == '\\') i++;
            i++;
        }
        if (i >= s.size()) return false;
        key = yaml_unquote(s.substr(0, i + 1));
        size_t colon = s.find(':', i + 1);
        if (colon == std::string::npos) return false;
        value = trim(s.substr(colon + 1));
        return true;
    }
    size_t colon = s.find(':');
    if (colon == std::string::npos) return false;
    key = trim(s.substr(0, colon));
    value = trim(s.substr(colon + 1));
    return !key.empty();
}

std::map<std::string, std::string> tokens_from_yaml(const std::string& text) {
    std::map<std::string, std::string> tokens;
    bool in_xiaomi = false;
    for (const std::string& line : split_lines(text)) {
        if (!in_xiaomi) {
            if (starts_with(line, "xiaomi:")) {
                std::string rest = trim(line.substr(7));
                in_xiaomi = rest.empty() || rest[0] == '#';  // "{}" inline means no tokens
            }
            continue;
        }
        if (trim(line).empty() || trim(line)[0] == '#') continue;
        if (line[0] != ' ' && line[0] != '\t') {
            in_xiaomi = false;
            continue;
        }
        std::string key, value;
        if (!split_yaml_entry(line, key, value)) continue;
        value = yaml_unquote(value);
        if (!key.empty() && !value.empty()) tokens[key] = value;
    }
    return tokens;
}

std::string replace_xiaomi_block(const std::string& existing, const std::map<std::string, std::string>& tokens) {
    std::vector<std::string> lines = split_lines(existing);
    std::vector<std::string> out;
    bool in_xiaomi = false;
    for (const std::string& line : lines) {
        if (!in_xiaomi) {
            if (starts_with(line, "xiaomi:")) {
                in_xiaomi = true;
                continue;
            }
            out.push_back(line);
            continue;
        }
        if (!trim(line).empty() && line[0] != ' ' && line[0] != '\t' && line[0] != '#') {
            in_xiaomi = false;
            if (starts_with(line, "xiaomi:")) continue;
            out.push_back(line);
        }
    }
    std::string text;
    for (const std::string& line : out) text += line + "\n";
    if (!tokens.empty()) {
        if (!text.empty() && text.back() != '\n') text += "\n";
        text += "xiaomi:\n";
        for (const auto& entry : tokens) {
            text += "  " + yaml_quote(entry.first) + ": " + yaml_quote(entry.second) + "\n";
        }
    }
    if (text.empty()) text = "{}\n";
    return text;
}

void sleep_ms(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

}  // namespace

ParsedSource parse_device_source(const std::string& url) {
    ParsedSource out;
    out.url = url;
    std::string rest = url;
    size_t scheme = rest.find("://");
    if (scheme != std::string::npos) rest = rest.substr(scheme + 3);
    std::string query;
    size_t qmark = rest.find('?');
    if (qmark != std::string::npos) {
        query = rest.substr(qmark + 1);
        rest = rest.substr(0, qmark);
    }
    size_t slash = rest.find('/');
    std::string authority = slash == std::string::npos ? rest : rest.substr(0, slash);
    std::string host = authority;
    size_t at = authority.rfind('@');
    if (at != std::string::npos) {
        std::string userinfo = authority.substr(0, at);
        host = authority.substr(at + 1);
        size_t colon = userinfo.find(':');
        if (colon == std::string::npos) {
            out.uid = url_decode(userinfo);
        } else {
            out.uid = url_decode(userinfo.substr(0, colon));
            out.region = url_decode(userinfo.substr(colon + 1));
        }
    }
    out.ip = host;
    auto params = parse_query(query);
    auto get = [&](const std::string& key) {
        auto it = params.find(key);
        return it == params.end() ? std::string() : it->second;
    };
    out.did = get("did");
    out.model = get("model");
    return out;
}

Go2RTC::Go2RTC(std::wstring exe, std::wstring config_path, std::wstring log_path)
    : exe_(std::move(exe)), config_path_(std::move(config_path)), log_path_(std::move(log_path)) {
    pid_path_ = config_path_;
    size_t dot = pid_path_.find_last_of(L'.');
    if (dot != std::wstring::npos) pid_path_ = pid_path_.substr(0, dot);
    pid_path_ += L".pid";
}

bool Go2RTC::alive() const {
    return process_ != nullptr && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT;
}

std::map<std::string, std::string> Go2RTC::read_tokens() const {
    auto raw = read_file_bytes(config_path_);
    if (!raw) return {};
    return tokens_from_yaml(*raw);
}

void Go2RTC::set_tokens(const std::map<std::string, std::string>& tokens) {
    auto raw = read_file_bytes(config_path_);
    std::string text = replace_xiaomi_block(raw ? *raw : std::string(), tokens);
    if (!write_file_atomic(config_path_, text)) log_warn("go2rtc", "Could not write engine config");
}

void Go2RTC::write_config() {
    std::map<std::string, std::string> tokens = read_tokens();
    std::string text;
    text += "api:\n  listen: " + yaml_quote("127.0.0.1:" + std::to_string(api_port)) + "\n";
    text += "rtsp:\n  listen: " + yaml_quote("127.0.0.1:" + std::to_string(rtsp_port)) + "\n";
    text += "webrtc:\n  listen: " + yaml_quote(":" + std::to_string(webrtc_port)) + "\n";
    text += "log:\n  level: info\n";
    if (!tokens.empty()) {
        text += "xiaomi:\n";
        for (const auto& entry : tokens) {
            text += "  " + yaml_quote(entry.first) + ": " + yaml_quote(entry.second) + "\n";
        }
    }
    if (!write_file_atomic(config_path_, text)) throw Go2RTCError("Could not write the engine configuration.");
}

void Go2RTC::terminate_stale() {
    auto pid_text = read_file_bytes(pid_path_);
    if (!pid_text) return;
    DWORD old_pid = static_cast<DWORD>(std::strtoul(trim(*pid_text).c_str(), nullptr, 10));
    if (old_pid != 0) {
        auto image = process_image(old_pid);
        if (image) {
            std::wstring a = *image;
            std::wstring b = exe_;
            std::transform(a.begin(), a.end(), a.begin(), towlower);
            std::transform(b.begin(), b.end(), b.begin(), towlower);
            if (a == b) {
                log_info("go2rtc", "Stopping stale go2rtc process pid=" + std::to_string(old_pid));
                run_hidden(L"taskkill /PID " + std::to_wstring(old_pid) + L" /T /F");
            }
        }
    }
    DeleteFileW(pid_path_.c_str());
}

void Go2RTC::start() {
    if (alive()) return;
    if (!file_exists(exe_)) throw Go2RTCError("The go2rtc engine is missing: " + to_utf8(exe_));

    if (process_) {
        CloseHandle(process_);
        process_ = nullptr;
    }
    if (job_) {
        CloseHandle(job_);
        job_ = nullptr;
    }
    terminate_stale();

    api_port = free_tcp_port();
    rtsp_port = free_tcp_port();
    webrtc_port = free_webrtc_port();
    if (!api_port || !rtsp_port || !webrtc_port) throw Go2RTCError("Could not allocate local ports for the engine.");
    write_config();

    size_t slash = log_path_.find_last_of(L"\\/");
    ensure_dir(slash == std::wstring::npos ? L"." : log_path_.substr(0, slash));

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE log_handle = CreateFileW(log_path_.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log_handle == INVALID_HANDLE_VALUE) throw Go2RTCError("Could not open the engine log file.");
    std::string stamp = "\r\n--- MiCam engine start " + log_time() + " ---\r\n";
    DWORD written = 0;
    WriteFile(log_handle, stamp.data(), static_cast<DWORD>(stamp.size()), &written, nullptr);

    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    std::wstring cmdline = L"\"" + exe_ + L"\" -config \"" + config_path_ + L"\"";
    std::wstring cwd = exe_;
    size_t exe_slash = cwd.find_last_of(L"\\/");
    cwd = exe_slash == std::wstring::npos ? L"." : cwd.substr(0, exe_slash);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = log_handle;
    si.hStdError = log_handle;
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, cwd.c_str(), &si, &pi);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    CloseHandle(log_handle);
    if (!ok) throw Go2RTCError("Could not start go2rtc (error " + std::to_string(GetLastError()) + ").");

    // Put the engine in a job object so child processes (ffmpeg producers) stop with it.
    job_ = CreateJobObjectW(nullptr, nullptr);
    if (job_) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(job_, pi.hProcess);
    }
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    pid_ = pi.dwProcessId;

    std::string pid_text = std::to_string(pid_);
    write_file_atomic(pid_path_, pid_text);
    log_info("go2rtc", "started pid=" + pid_text + " api=127.0.0.1:" + std::to_string(api_port) + " rtsp=127.0.0.1:" +
                           std::to_string(rtsp_port) + " webrtc=:" + std::to_string(webrtc_port));
    wait_ready(12000);
}

void Go2RTC::wait_ready(int timeout_ms) {
    uint64_t deadline = steady_ms() + static_cast<uint64_t>(timeout_ms);
    std::string last_error = "timeout";
    while (steady_ms() < deadline) {
        DWORD code = 0;
        if (process_ && WaitForSingleObject(process_, 0) == WAIT_OBJECT_0 && GetExitCodeProcess(process_, &code)) {
            throw Go2RTCError("go2rtc exited with code " + std::to_string(code) + ". " + trim(tail_text(log_path_, 1200)));
        }
        try {
            HttpResponse resp = http_request(api_port, "GET", "/api", "", "", 1000);
            if (resp.status == 200) {
                Json info;
                if (Json::parse(resp.body, info) && info.is_object()) {
                    std::string v = info.string_or("version");
                    if (!v.empty()) version = v;
                }
                return;
            }
            last_error = "HTTP " + std::to_string(resp.status);
        } catch (const Go2RTCError& exc) {
            last_error = exc.what();
        }
        sleep_ms(150);
    }
    throw Go2RTCError("go2rtc did not become ready: " + last_error);
}

void Go2RTC::stop() {
    if (job_) {
        TerminateJobObject(job_, 1);
    } else if (process_ && alive()) {
        TerminateProcess(process_, 1);
    }
    if (process_) {
        WaitForSingleObject(process_, 3000);
        CloseHandle(process_);
        process_ = nullptr;
    }
    if (job_) {
        CloseHandle(job_);
        job_ = nullptr;
    }
    pid_ = 0;
    DeleteFileW(pid_path_.c_str());
    api_port = 0;
    rtsp_port = 0;
    webrtc_port = 0;
}

std::vector<std::string> Go2RTC::account_ids() {
    if (!alive() || !api_port) throw Go2RTCError("go2rtc is not running.");
    HttpResponse resp = http_request(api_port, "GET", "/api/xiaomi", "", "", 10000);
    if (resp.status != 200) {
        std::string msg = clean_message(resp.body);
        throw Go2RTCError(msg.empty() ? "go2rtc returned HTTP " + std::to_string(resp.status) : msg);
    }
    Json data;
    if (!resp.body.empty() && !Json::parse(resp.body, data)) throw Go2RTCError("Unexpected response from go2rtc account list.");
    if (resp.body.empty()) {
        Json empty;
        if (!Json::parse("[]", empty)) return {};
        data = empty;
    }
    std::vector<std::string> ids;
    if (data.is_array()) {
        for (const Json& item : data.items()) {
            if (item.is_string()) ids.push_back(item.as_string());
            else if (item.is_number()) ids.push_back(std::to_string(item.as_int()));
        }
    }
    return ids;
}

LoginOutcome Go2RTC::login(const std::vector<std::pair<std::string, std::string>>& form) {
    if (!alive() || !api_port) throw Go2RTCError("go2rtc is not running.");
    HttpResponse resp = http_request(api_port, "POST", "/api/xiaomi", form_encode(form), "application/x-www-form-urlencoded", 45000);
    LoginOutcome out;
    out.status = resp.status;
    if (resp.status == 401) {
        Json data;
        if (Json::parse(resp.body, data) && data.is_object()) {
            out.json_dict = true;
            out.data = std::move(data);
        }
        return out;
    }
    out.text = clean_message(resp.body);
    return out;
}

std::vector<RemoteSource> Go2RTC::devices(const std::string& uid, const std::string& region) {
    if (!alive() || !api_port) throw Go2RTCError("go2rtc is not running.");
    HttpResponse resp = http_request(api_port, "GET", "/api/xiaomi?id=" + urlencode(uid) + "&region=" + urlencode(region), "", "", 45000);
    if (resp.status == 404) return {};
    if (resp.status != 200) {
        std::string msg = clean_message(resp.body);
        throw Go2RTCError(msg.empty() ? "go2rtc returned HTTP " + std::to_string(resp.status) : msg);
    }
    Json data;
    if (!Json::parse(resp.body, data)) throw Go2RTCError("Unexpected response from go2rtc device list.");
    std::vector<RemoteSource> out;
    if (const Json* sources = data.find("sources"); sources && sources->is_array()) {
        for (const Json& item : sources->items()) {
            if (!item.is_object()) continue;
            RemoteSource src;
            src.name = item.string_or("name");
            src.info = item.string_or("info");
            src.url = item.string_or("url");
            out.push_back(std::move(src));
        }
    }
    return out;
}

void Go2RTC::add_stream(const std::string& name, const std::string& source) {
    if (!alive() || !api_port) throw Go2RTCError("go2rtc is not running.");
    HttpResponse resp = http_request(api_port, "PUT", "/api/streams?name=" + urlencode(name) + "&src=" + urlencode(source), "", "", 15000);
    if (resp.status != 200) {
        std::string msg = clean_message(resp.body);
        throw Go2RTCError(msg.empty() ? "go2rtc rejected the stream (HTTP " + std::to_string(resp.status) + ")" : msg);
    }
}

void Go2RTC::delete_stream(const std::string& name) {
    if (!alive() || !api_port) throw Go2RTCError("go2rtc is not running.");
    HttpResponse resp = http_request(api_port, "DELETE", "/api/streams?src=" + urlencode(name), "", "", 15000);
    if (resp.status != 200) {
        std::string msg = clean_message(resp.body);
        throw Go2RTCError(msg.empty() ? "go2rtc could not remove the stream (HTTP " + std::to_string(resp.status) + ")" : msg);
    }
}

Json Go2RTC::streams() {
    if (!alive() || !api_port) throw Go2RTCError("go2rtc is not running.");
    HttpResponse resp = http_request(api_port, "GET", "/api/streams", "", "", 15000);
    if (resp.status != 200) {
        std::string msg = clean_message(resp.body);
        throw Go2RTCError(msg.empty() ? "go2rtc returned HTTP " + std::to_string(resp.status) : msg);
    }
    Json data;
    if (!Json::parse(resp.body, data) || !data.is_object()) return Json::object();
    return data;
}

std::string Go2RTC::frame_jpeg(const std::string& name, int timeout_ms) {
    if (!alive() || !api_port) throw Go2RTCError("go2rtc is not running.");
    HttpResponse resp = http_request(api_port, "GET", "/api/frame.jpeg?src=" + urlencode(name), "", "", timeout_ms);
    if (resp.status != 200) {
        std::string msg = clean_message(resp.body);
        throw Go2RTCError(msg.empty() ? "The camera returned HTTP " + std::to_string(resp.status) + "." : msg);
    }
    if (resp.body.size() < 100 || static_cast<unsigned char>(resp.body[0]) != 0xFF || static_cast<unsigned char>(resp.body[1]) != 0xD8) {
        throw Go2RTCError("The camera did not return a JPEG image.");
    }
    return resp.body;
}

std::string Go2RTC::log_tail(size_t max_bytes) const {
    return tail_text(log_path_, max_bytes);
}
