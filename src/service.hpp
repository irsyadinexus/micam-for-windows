// Application logic: accounts, cameras, engine lifecycle, snapshots.
#pragma once

#include "catalog.hpp"
#include "firewall.hpp"
#include "go2rtc.hpp"
#include "json.hpp"

#include <optional>
#include <set>
#include <string>

class Service {
public:
    Service(const std::wstring& data_dir, const std::wstring& snapshot_dir, const std::wstring& engine_exe);

    const std::wstring& data_dir() const { return data_dir_; }
    const std::wstring& snapshot_dir() const { return snapshot_dir_; }
    const std::wstring& log_dir() const { return log_dir_; }

    void start();  // throws Go2RTCError / AppError
    void stop();

    Go2RTC& engine() { return go2rtc_; }
    const Go2RTC& engine() const { return go2rtc_; }
    Catalog& catalog() { return catalog_; }
    Firewall& firewall() { return firewall_; }

    Json state();
    Json login(const Json& payload);
    Json logout(const Json& payload);
    Json devices(const Json& payload);
    Json add_camera(const Json& payload);
    Json update_camera(const Json& payload);
    Json remove_camera(const Json& payload);
    Json snapshot(const Json& payload);
    Json allow_firewall();
    Json logs(int tail);
    Json open_folder(const Json& payload);

private:
    struct PendingLogin {
        std::string region;
        std::set<std::string> before;
    };

    std::wstring data_dir_;
    std::wstring snapshot_dir_;
    std::wstring log_dir_;
    Catalog catalog_;
    Go2RTC go2rtc_;
    Firewall firewall_;
    std::optional<PendingLogin> pending_login_;
    uint64_t firewall_checked_at_ = 0;
    bool firewall_cached_ = false;

    void register_cameras();
    void require_engine();
    Json firewall_status();
};
