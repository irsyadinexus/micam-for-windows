// Manage the bundled go2rtc engine and its local HTTP API.
#pragma once

#include "common.h"
#include "json.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>

struct LoginOutcome {
    int status = 0;
    bool json_dict = false;  // 401 with a JSON object body
    Json data = Json::object();
    std::string text;  // cleaned body for other statuses
};

struct RemoteSource {
    std::string name;
    std::string info;
    std::string url;
};

struct ParsedSource {
    std::string url;
    std::string uid;
    std::string region;
    std::string ip;
    std::string did;
    std::string model;
};

ParsedSource parse_device_source(const std::string& url);

class Go2RTC {
public:
    Go2RTC(std::wstring exe, std::wstring config_path, std::wstring log_path);

    const std::wstring& exe_path() const { return exe_; }
    const std::wstring& log_path() const { return log_path_; }
    int api_port = 0;
    int rtsp_port = 0;
    int webrtc_port = 0;
    std::string version;

    bool alive() const;
    void start();  // throws Go2RTCError
    void stop();

    std::map<std::string, std::string> read_tokens() const;
    void set_tokens(const std::map<std::string, std::string>& tokens);

    std::vector<std::string> account_ids();
    LoginOutcome login(const std::vector<std::pair<std::string, std::string>>& form);
    std::vector<RemoteSource> devices(const std::string& uid, const std::string& region);
    void add_stream(const std::string& name, const std::string& source);
    void delete_stream(const std::string& name);
    Json streams();
    std::string frame_jpeg(const std::string& name, int timeout_ms = 30000);
    std::string log_tail(size_t max_bytes = 48 * 1024) const;

private:
    std::wstring exe_;
    std::wstring config_path_;
    std::wstring log_path_;
    std::wstring pid_path_;
    HANDLE process_ = nullptr;
    HANDLE job_ = nullptr;
    DWORD pid_ = 0;

    void terminate_stale();
    void wait_ready(int timeout_ms);
    void write_config();
};
