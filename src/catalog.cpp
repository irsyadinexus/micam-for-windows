// Camera catalog implementation.
#include "catalog.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>

std::string normalize_subtype(const Json* value) {
    std::string text;
    if (!value || value->is_null()) {
        text = "";
    } else if (value->is_string()) {
        text = trim(value->as_string());
    } else if (value->is_number()) {
        text = std::to_string(value->as_int());
    } else {
        throw AppError("Unsupported quality setting.");
    }
    text = lower_ascii(text);
    static const std::set<std::string> allowed = {"", "auto", "sd", "hd", "0", "1", "2", "3", "4", "5"};
    if (!allowed.count(text)) throw AppError("Unsupported quality setting.");
    return text;
}

int normalize_channel(const Json* value) {
    if (!value || value->is_null()) return 0;
    if (value->is_number()) {
        int64_t ch = value->as_int(-1);
        double raw = value->as_number();
        if (raw != static_cast<double>(ch)) throw AppError("Unsupported camera channel.");
        if (ch == 0) return 0;
        if (ch == 1 || ch == 2) return static_cast<int>(ch);
        throw AppError("Unsupported camera channel.");
    }
    if (value->is_string()) {
        std::string text = trim(value->as_string());
        if (text.empty() || text == "0") return 0;
        if (text == "1") return 1;
        if (text == "2") return 2;
        throw AppError("Unsupported camera channel.");
    }
    throw AppError("Unsupported camera channel.");
}

std::string camera_source(const Camera& cam) {
    if (!cam.source.empty()) return cam.source;
    std::string out = "xiaomi://" + url_quote(cam.uid) + ":" + url_quote(cam.region) + "@" + cam.ip + "?did=" + urlencode(cam.did) +
                      "&model=" + urlencode(cam.model);
    if (!cam.subtype.empty()) out += "&subtype=" + urlencode(cam.subtype);
    if (cam.channel) out += "&channel=" + std::to_string(cam.channel);
    return out;
}

Catalog::Catalog(const std::wstring& path) : path_(path) {}

void Catalog::load() {
    cameras.clear();
    account_regions.clear();
    auto raw = read_file_bytes(path_);
    if (!raw) return;
    Json root;
    if (!Json::parse(*raw, root) || !root.is_object()) {
        // Preserve a corrupt file for inspection and start with an empty catalog.
        std::wstring backup = path_;
        size_t dot = backup.find_last_of(L'.');
        if (dot != std::wstring::npos) backup = backup.substr(0, dot);
        backup += L".corrupt.json";
        write_file_atomic(backup, *raw);
        log_warn("catalog", "catalog.json is not valid JSON; saved a copy to catalog.corrupt.json");
        return;
    }
    if (const Json* arr = root.find("cameras"); arr && arr->is_array()) {
        for (const Json& item : arr->items()) {
            if (!item.is_object()) continue;
            Camera cam;
            cam.id = item.string_or("id");
            cam.stream = item.string_or("stream");
            cam.name = item.string_or("name");
            cam.did = item.string_or("did");
            cam.model = item.string_or("model");
            cam.ip = item.string_or("ip");
            cam.uid = item.string_or("uid");
            cam.region = item.string_or("region");
            cam.subtype = item.string_or("subtype");
            cam.channel = static_cast<int>(item.int_or("channel", 0));
            cam.source = item.string_or("source");
            if (cam.id.empty()) continue;
            if (cam.stream.empty()) cam.stream = "micam_" + cam.id;
            cameras.push_back(cam);
        }
    }
    if (const Json* regions = root.find("account_regions"); regions && regions->is_object()) {
        for (const auto& member : regions->members()) {
            if (member.second.is_string()) account_regions[member.first] = member.second.as_string();
        }
    }
}

bool Catalog::save() const {
    Json root = Json::object();
    Json arr = Json::array();
    for (const Camera& cam : cameras) {
        Json item = Json::object();
        item.set("id", cam.id);
        item.set("stream", cam.stream);
        item.set("name", cam.name);
        item.set("did", cam.did);
        item.set("model", cam.model);
        item.set("ip", cam.ip);
        item.set("uid", cam.uid);
        item.set("region", cam.region);
        item.set("subtype", cam.subtype);
        item.set("channel", cam.channel);
        if (!cam.source.empty()) item.set("source", cam.source);
        arr.push(std::move(item));
    }
    root.set("cameras", std::move(arr));
    Json regions = Json::object();
    for (const auto& entry : account_regions) regions.set(entry.first, entry.second);
    root.set("account_regions", std::move(regions));
    return write_file_atomic(path_, root.dump());
}

const Camera* Catalog::camera(const std::string& id) const {
    for (const Camera& cam : cameras) {
        if (cam.id == id) return &cam;
    }
    return nullptr;
}

Camera* Catalog::camera(const std::string& id) {
    for (Camera& cam : cameras) {
        if (cam.id == id) return &cam;
    }
    return nullptr;
}

const Camera* Catalog::find_camera(const std::string& uid, const std::string& did) const {
    for (const Camera& cam : cameras) {
        if (cam.uid == uid && cam.did == did) return &cam;
    }
    return nullptr;
}

void Catalog::upsert(const Camera& cam) {
    for (Camera& existing : cameras) {
        if (existing.id == cam.id) {
            existing = cam;
            return;
        }
    }
    cameras.push_back(cam);
}

bool Catalog::remove(const std::string& id) {
    for (auto it = cameras.begin(); it != cameras.end(); ++it) {
        if (it->id == id) {
            cameras.erase(it);
            return true;
        }
    }
    return false;
}

int Catalog::drop_account(const std::string& uid) {
    size_t before = cameras.size();
    cameras.erase(std::remove_if(cameras.begin(), cameras.end(), [&](const Camera& cam) { return cam.uid == uid; }), cameras.end());
    account_regions.erase(uid);
    return static_cast<int>(before - cameras.size());
}

std::pair<std::string, std::string> Catalog::new_identity() const {
    for (int attempt = 0; attempt < 32; attempt++) {
        std::string id = random_hex(4);
        if (!camera(id)) return {id, "micam_" + id};
    }
    std::string id = random_hex(8);
    return {id, "micam_" + id};
}

std::string Catalog::get_region(const std::string& uid) const {
    auto it = account_regions.find(uid);
    return it == account_regions.end() ? "" : it->second;
}

void Catalog::set_region(const std::string& uid, const std::string& region) {
    account_regions[uid] = region;
}

Json camera_public_json(const Camera& cam) {
    Json out = Json::object();
    out.set("id", cam.id);
    out.set("stream", cam.stream);
    out.set("name", cam.name);
    out.set("did", cam.did);
    out.set("model", cam.model);
    out.set("ip", cam.ip);
    out.set("uid", cam.uid);
    out.set("region", cam.region);
    out.set("subtype", cam.subtype);
    out.set("channel", cam.channel);
    return out;
}
