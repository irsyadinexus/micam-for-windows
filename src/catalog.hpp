// Camera catalog: accounts, cameras, and go2rtc source URL building.
#pragma once

#include "common.h"
#include "json.hpp"

#include <map>
#include <string>
#include <vector>

struct Camera {
    std::string id;
    std::string stream;
    std::string name;
    std::string did;
    std::string model;
    std::string ip;
    std::string uid;
    std::string region;
    std::string subtype;
    int channel = 0;
    std::string source;  // optional per-camera source override (kept in catalog, not sent to the UI)
};

std::string normalize_subtype(const Json* value);  // throws AppError
int normalize_channel(const Json* value);          // throws AppError
std::string camera_source(const Camera& cam);

class Catalog {
public:
    explicit Catalog(const std::wstring& path);

    std::vector<Camera> cameras;
    std::map<std::string, std::string> account_regions;

    void load();
    bool save() const;

    const Camera* camera(const std::string& id) const;
    Camera* camera(const std::string& id);
    const Camera* find_camera(const std::string& uid, const std::string& did) const;
    void upsert(const Camera& cam);
    bool remove(const std::string& id);
    int drop_account(const std::string& uid);
    std::pair<std::string, std::string> new_identity() const;

    std::string get_region(const std::string& uid) const;
    void set_region(const std::string& uid, const std::string& region);

private:
    std::wstring path_;
};

Json camera_public_json(const Camera& cam);
