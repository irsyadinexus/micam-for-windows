// Windows Firewall helper for the go2rtc engine.
#pragma once

#include "common.h"

#include <string>
#include <utility>

class Firewall {
public:
    static constexpr const wchar_t* RULE_NAME = L"MiCam Viewer (go2rtc)";

    explicit Firewall(const std::wstring& exe_path);

    const std::wstring& exe() const { return exe_; }
    bool is_present() const;
    std::pair<bool, std::string> allow() const;

private:
    std::wstring exe_;
};
