// Application logic implementation.
#include "service.hpp"

#include <shellapi.h>

#include <algorithm>
#include <cstdio>

namespace {

const std::set<std::string> REGIONS = {"cn", "de", "i2", "in", "ru", "sg", "tw", "us"};

std::string json_to_id_text(const Json* value) {
    if (!value) return "";
    if (value->is_string()) return trim(value->as_string());
    if (value->is_number()) return std::to_string(value->as_int());
    return "";
}

std::string clean_name(const Json* value) {
    if (!value || !value->is_string()) throw AppError("Camera name is required.");
    std::string name;
    for (char ch : value->as_string()) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F) continue;
        name.push_back(ch);
    }
    name = trim(name);
    if (name.empty()) throw AppError("Camera name is required.");
    if (name.size() > 60) throw AppError("Camera name is too long (maximum 60 characters).");
    return name;
}

std::string clean_did(const Json* value) {
    if (!value || !value->is_string() || !is_valid_did(trim(value->as_string()))) throw AppError("The camera DID is missing or invalid.");
    return trim(value->as_string());
}

std::string clean_model(const Json* value) {
    if (!value || !value->is_string() || !is_valid_did(trim(value->as_string()))) throw AppError("The camera model is missing or invalid.");
    return trim(value->as_string());
}

std::string clean_uid(const Json* value) {
    if (!value || !value->is_string() || !is_valid_uid(trim(value->as_string()))) throw AppError("The Mi account ID is missing or invalid.");
    return trim(value->as_string());
}

std::string clean_ip(const Json* value) {
    if (!value || !value->is_string()) throw AppError("The camera IP address is required.");
    auto canonical = canonical_ipv4(value->as_string());
    if (!canonical) throw AppError("The camera IP address is not a valid IPv4 address.");
    return *canonical;
}

std::string clean_region(const Json* value) {
    if (!value || !value->is_string() || !REGIONS.count(trim(value->as_string()))) throw AppError("Select a valid account region.");
    return trim(value->as_string());
}

std::string safe_file_stem(const std::string& name, const std::string& fallback) {
    std::string out;
    bool replacing = false;
    for (char ch : name) {
        bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
        if (ok) {
            out.push_back(ch);
            replacing = false;
        } else if (!replacing) {
            out.push_back('_');
            replacing = true;
        }
    }
    auto edge = [](char ch) { return ch == '.' || ch == '_' || ch == '-'; };
    size_t start = 0;
    while (start < out.size() && edge(out[start])) start++;
    size_t end = out.size();
    while (end > start && edge(out[end - 1])) end--;
    out = out.substr(start, end - start);
    return out.empty() ? fallback : out;
}

std::string last_chars(const std::string& text, size_t count) {
    return text.size() <= count ? text : text.substr(text.size() - count);
}

}  // namespace

Service::Service(const std::wstring& data_dir, const std::wstring& snapshot_dir, const std::wstring& engine_exe)
    : data_dir_(absolute_path(data_dir)),
      snapshot_dir_(absolute_path(snapshot_dir)),
      log_dir_(join_path(absolute_path(data_dir), L"logs")),
      catalog_(join_path(absolute_path(data_dir), L"catalog.json")),
      go2rtc_(absolute_path(engine_exe), join_path(absolute_path(data_dir), L"go2rtc.yaml"),
              join_path(join_path(absolute_path(data_dir), L"logs"), L"go2rtc.log")),
      firewall_(engine_exe) {
    ensure_dir(data_dir_);
    ensure_dir(log_dir_);
    catalog_.load();
}

void Service::start() {
    go2rtc_.start();
    register_cameras();
}

void Service::stop() {
    go2rtc_.stop();
}

void Service::register_cameras() {
    for (const Camera& cam : catalog_.cameras) {
        try {
            go2rtc_.add_stream(cam.stream, camera_source(cam));
        } catch (const Go2RTCError& exc) {
            log_error("service", "Could not register camera " + cam.id + " (" + cam.name + "): " + exc.what());
        }
    }
}

void Service::require_engine() {
    if (!go2rtc_.alive()) throw AppError("The camera engine is not running. Restart MiCam.");
}

Json Service::firewall_status() {
    uint64_t now = steady_ms();
    if (firewall_checked_at_ == 0 || now - firewall_checked_at_ >= 5000) {
        firewall_cached_ = firewall_.is_present();
        firewall_checked_at_ = now;
    }
    Json out = Json::object();
    out.set("rule", to_utf8(Firewall::RULE_NAME));
    out.set("present", firewall_cached_);
    out.set("program", to_utf8(firewall_.exe()));
    return out;
}

Json Service::state() {
    bool running = go2rtc_.alive();
    Json accounts = Json::array();
    if (running) {
        std::vector<std::string> uids;
        try {
            uids = go2rtc_.account_ids();
        } catch (const Go2RTCError& exc) {
            log_warn("service", std::string("Could not list accounts: ") + exc.what());
        }
        for (const std::string& uid : uids) {
            std::string region = catalog_.get_region(uid);
            if (region.empty()) region = "cn";
            int count = 0;
            for (const Camera& cam : catalog_.cameras) {
                if (cam.uid == uid) count++;
            }
            Json acc = Json::object();
            acc.set("uid", uid);
            acc.set("region", region);
            acc.set("cameras", count);
            accounts.push(std::move(acc));
        }
    }
    Json cams = Json::array();
    for (const Camera& cam : catalog_.cameras) cams.push(camera_public_json(cam));

    Json engine = Json::object();
    engine.set("running", running);
    engine.set("version", go2rtc_.version);

    Json paths = Json::object();
    paths.set("data", to_utf8(data_dir_));
    paths.set("snapshots", to_utf8(snapshot_dir_));

    Json out = Json::object();
    out.set("status", "ok");
    out.set("version", MICAM_VERSION);
    out.set("go2rtc", std::move(engine));
    out.set("accounts", std::move(accounts));
    out.set("cameras", std::move(cams));
    out.set("firewall", firewall_status());
    out.set("paths", std::move(paths));
    out.set("loginPending", pending_login_.has_value());
    return out;
}

Json Service::login(const Json& payload) {
    require_engine();
    bool has_captcha = payload.has("captcha") && !payload.find("captcha")->is_null();
    bool has_verify = payload.has("verify") && !payload.find("verify")->is_null();

    std::string region;
    std::set<std::string> before;
    std::vector<std::pair<std::string, std::string>> form;

    if (has_captcha || has_verify) {
        if (!pending_login_) throw AppError("The sign-in session expired. Start again.");
        region = pending_login_->region;
        before = pending_login_->before;
        const Json* value_json = has_captcha ? payload.find("captcha") : payload.find("verify");
        std::string value;
        if (value_json->is_string()) value = trim(value_json->as_string());
        else if (value_json->is_number()) value = std::to_string(value_json->as_int());
        if (value.empty()) {
            throw AppError(has_verify ? "Enter the verification code." : "Enter the captcha text.");
        }
        form.emplace_back(has_verify ? "verify" : "captcha", value);
    } else {
        const Json* username_json = payload.find("username");
        const Json* password_json = payload.find("password");
        if (!username_json || !username_json->is_string() || trim(username_json->as_string()).empty()) {
            throw AppError("Enter your Mi account name.");
        }
        if (!password_json || !password_json->is_string() || password_json->as_string().empty()) {
            throw AppError("Enter your Mi account password.");
        }
        const Json* region_json = payload.find("region");
        std::string region_text = "cn";
        if (region_json && !region_json->is_null()) {
            if (region_json->is_string() && trim(region_json->as_string()).empty()) region_text = "cn";
            else region_text = clean_region(region_json);
        }
        region = region_text;
        try {
            for (const std::string& uid : go2rtc_.account_ids()) before.insert(uid);
        } catch (const Go2RTCError& exc) {
            throw AppError(exc.what());
        }
        pending_login_ = PendingLogin{region, before};
        form.emplace_back("username", trim(username_json->as_string()));
        form.emplace_back("password", password_json->as_string());
    }

    LoginOutcome outcome;
    try {
        outcome = go2rtc_.login(form);
    } catch (const Go2RTCError& exc) {
        throw AppError(exc.what());
    }

    if (outcome.status == 401 && outcome.json_dict) {
        const Json& data = outcome.data;
        std::string captcha = data.string_or("captcha");
        if (!captcha.empty()) {
            Json out = Json::object();
            out.set("status", "captcha");
            out.set("captcha", "data:image/jpeg;base64," + captcha);
            return out;
        }
        std::string email = data.string_or("verify_email");
        std::string phone = data.string_or("verify_phone");
        std::string hint = !email.empty() ? email : phone;
        if (hint.empty()) {
            Json out = Json::object();
            out.set("status", "error");
            out.set("error", "Xiaomi asked for extra verification. Try again.");
            return out;
        }
        pending_login_ = PendingLogin{region, before};
        Json out = Json::object();
        out.set("status", "verify");
        out.set("hint", hint);
        out.set("email", email);
        out.set("phone", phone);
        return out;
    }

    if (!(outcome.status >= 200 && outcome.status < 300)) {
        Json out = Json::object();
        out.set("status", "error");
        out.set("error", outcome.text.empty() ? "Sign-in failed. Check the account name and password." : outcome.text);
        return out;
    }

    std::set<std::string> after;
    try {
        for (const std::string& uid : go2rtc_.account_ids()) after.insert(uid);
    } catch (const Go2RTCError&) {
    }
    std::string uid;
    for (const std::string& candidate : after) {
        if (!before.count(candidate)) {
            uid = candidate;
            break;
        }
    }
    if (uid.empty() && after.size() == 1) uid = *after.begin();
    if (!uid.empty()) {
        catalog_.set_region(uid, region);
        catalog_.save();
        log_info("service", "Signed in Mi account " + uid + " (region " + region + ")");
    }
    pending_login_.reset();
    Json out = Json::object();
    out.set("status", "ok");
    out.set("uid", uid);
    out.set("region", region);
    return out;
}

Json Service::logout(const Json& payload) {
    std::string uid = clean_uid(payload.find("uid"));
    auto tokens = go2rtc_.read_tokens();
    bool was_running = go2rtc_.alive();
    if (tokens.count(uid)) {
        if (was_running) go2rtc_.stop();
        tokens.erase(uid);
        go2rtc_.set_tokens(tokens);
        int removed = catalog_.drop_account(uid);
        catalog_.save();
        if (was_running) {
            go2rtc_.start();
            register_cameras();
        }
        log_info("service", "Removed account " + uid + " and " + std::to_string(removed) + " camera(s)");
        Json out = Json::object();
        out.set("status", "ok");
        out.set("removed", removed);
        return out;
    }
    int removed = catalog_.drop_account(uid);
    catalog_.save();
    Json out = Json::object();
    out.set("status", "ok");
    out.set("removed", removed);
    return out;
}

Json Service::devices(const Json& payload) {
    std::string uid = clean_uid(payload.find("uid"));
    require_engine();
    std::string region = catalog_.get_region(uid);
    if (region.empty()) region = "cn";
    std::vector<RemoteSource> sources;
    try {
        sources = go2rtc_.devices(uid, region);
    } catch (const Go2RTCError& exc) {
        throw AppError(exc.what());
    }
    std::set<std::string> added;
    for (const Camera& cam : catalog_.cameras) added.insert(cam.uid + "|" + cam.did);
    std::set<std::string> seen;
    Json devices_json = Json::array();
    for (const RemoteSource& item : sources) {
        if (item.url.empty()) continue;
        ParsedSource parsed = parse_device_source(item.url);
        const std::string& did = parsed.did;
        const std::string& model = parsed.model;
        std::string ip = parsed.ip;
        if (did.empty()) continue;
        std::string key = uid + "|" + did;
        if (seen.count(key)) continue;
        seen.insert(key);
        std::string name = !item.name.empty() ? item.name : model + " " + last_chars(did, 4);
        std::string mac = find_mac(item.info);
        bool addable = is_valid_did(model) && is_valid_did(did);
        if (addable) {
            auto canonical = canonical_ipv4(ip);
            if (canonical) ip = *canonical;
            else addable = false;
        }
        Json dev = Json::object();
        dev.set("name", name);
        dev.set("did", did);
        dev.set("model", model);
        dev.set("ip", ip);
        dev.set("mac", mac);
        dev.set("uid", uid);
        dev.set("region", region);
        dev.set("added", added.count(key) > 0);
        dev.set("addable", addable);
        devices_json.push(std::move(dev));
    }
    Json out = Json::object();
    out.set("status", "ok");
    out.set("devices", std::move(devices_json));
    return out;
}

Json Service::add_camera(const Json& payload) {
    std::string uid = clean_uid(payload.find("uid"));
    std::string region = clean_region(payload.find("region"));
    std::string did = clean_did(payload.find("did"));
    std::string model = clean_model(payload.find("model"));
    std::string ip = clean_ip(payload.find("ip"));
    // Name defaults to the model when missing or empty.
    const Json* name_json = payload.find("name");
    std::string resolved_name;
    Json model_json = Json::str(model);
    if (!name_json || name_json->is_null() || (name_json->is_string() && name_json->as_string().empty()) ||
        (name_json->is_bool() && !name_json->as_bool())) {
        resolved_name = clean_name(&model_json);
    } else {
        resolved_name = clean_name(name_json);
    }
    std::string subtype = normalize_subtype(payload.find("subtype"));
    int channel = normalize_channel(payload.find("channel"));

    const Camera* existing = catalog_.find_camera(uid, did);
    Camera candidate;
    bool created = existing == nullptr;
    if (existing) {
        candidate = *existing;
        candidate.name = resolved_name;
        candidate.model = model;
        candidate.ip = ip;
        candidate.region = region;
        candidate.subtype = subtype;
        candidate.channel = channel;
    } else {
        auto identity = catalog_.new_identity();
        candidate.id = identity.first;
        candidate.stream = identity.second;
        candidate.name = resolved_name;
        candidate.did = did;
        candidate.model = model;
        candidate.ip = ip;
        candidate.uid = uid;
        candidate.region = region;
        candidate.subtype = subtype;
        candidate.channel = channel;
        const Json* override_json = payload.find("source");
        if (override_json && override_json->is_string() && !trim(override_json->as_string()).empty()) {
            candidate.source = trim(override_json->as_string());
        }
    }

    require_engine();
    try {
        go2rtc_.add_stream(candidate.stream, camera_source(candidate));
    } catch (const Go2RTCError& exc) {
        throw AppError(exc.what());
    }
    catalog_.upsert(candidate);
    catalog_.save();
    log_info("service", std::string(created ? "Added" : "Updated") + " camera " + candidate.id + " (" + candidate.name + ")");
    Json out = Json::object();
    out.set("status", "ok");
    out.set("camera", camera_public_json(candidate));
    out.set("created", created);
    return out;
}

Json Service::update_camera(const Json& payload) {
    std::string cid = json_to_id_text(payload.find("id"));
    const Camera* cam = catalog_.camera(cid);
    if (!cam) throw AppError("Camera not found.");
    Camera candidate = *cam;
    if (payload.has("name")) candidate.name = clean_name(payload.find("name"));
    if (payload.has("subtype")) candidate.subtype = normalize_subtype(payload.find("subtype"));
    if (payload.has("channel")) candidate.channel = normalize_channel(payload.find("channel"));
    require_engine();
    try {
        go2rtc_.add_stream(candidate.stream, camera_source(candidate));
    } catch (const Go2RTCError& exc) {
        throw AppError(exc.what());
    }
    catalog_.upsert(candidate);
    catalog_.save();
    log_info("service", "Updated camera " + candidate.id + " (" + candidate.name + ")");
    Json out = Json::object();
    out.set("status", "ok");
    out.set("camera", camera_public_json(candidate));
    return out;
}

Json Service::remove_camera(const Json& payload) {
    std::string cid = json_to_id_text(payload.find("id"));
    const Camera* cam = catalog_.camera(cid);
    if (!cam) throw AppError("Camera not found.");
    std::string stream = cam->stream;
    std::string name = cam->name;
    if (go2rtc_.alive()) {
        try {
            go2rtc_.delete_stream(stream);
        } catch (const Go2RTCError& exc) {
            log_warn("service", "Could not remove stream " + stream + ": " + exc.what());
        }
    }
    catalog_.remove(cid);
    catalog_.save();
    log_info("service", "Removed camera " + cid + " (" + name + ")");
    Json out = Json::object();
    out.set("status", "ok");
    out.set("id", cid);
    return out;
}

Json Service::snapshot(const Json& payload) {
    std::string cid = json_to_id_text(payload.find("id"));
    const Camera* cam = catalog_.camera(cid);
    if (!cam) throw AppError("Camera not found.");
    require_engine();
    std::string jpeg;
    try {
        jpeg = go2rtc_.frame_jpeg(cam->stream);
    } catch (const Go2RTCError& exc) {
        throw AppError(std::string("Snapshot failed: ") + exc.what());
    }
    if (!ensure_dir(snapshot_dir_)) throw AppError("Could not create the snapshot folder.");
    std::string stem = safe_file_stem(cam->name, cam->id);
    std::string base = stem + "_" + now_stamp();
    std::wstring folder = snapshot_dir_;
    std::wstring target = join_path(folder, to_wide(base + ".jpg"));
    int counter = 1;
    while (file_exists(target)) {
        target = join_path(folder, to_wide(base + "_" + std::to_string(counter) + ".jpg"));
        counter++;
    }
    if (!write_file_atomic(target, jpeg)) throw AppError("Could not save the snapshot.");
    Json out = Json::object();
    out.set("status", "ok");
    out.set("path", to_utf8(target));
    return out;
}

Json Service::allow_firewall() {
    auto result = firewall_.allow();
    firewall_checked_at_ = 0;
    if (!result.first) throw AppError(result.second);
    Json out = Json::object();
    out.set("status", "ok");
    out.set("message", result.second);
    out.set("present", firewall_.is_present());
    return out;
}

Json Service::logs(int tail) {
    if (tail < 20) tail = 20;
    if (tail > 2000) tail = 2000;
    std::vector<std::string> app_lines = split_lines(tail_text(log_dir_ + L"\\app.log", 96 * 1024));
    if (app_lines.size() > 80) app_lines.erase(app_lines.begin(), app_lines.end() - 80);
    std::vector<std::string> engine_lines = split_lines(go2rtc_.log_tail(96 * 1024));
    if (static_cast<int>(engine_lines.size()) > tail) engine_lines.erase(engine_lines.begin(), engine_lines.end() - tail);

    std::vector<std::string> parts;
    if (!app_lines.empty()) parts.push_back("# MiCam application log\n" + join(app_lines, "\n"));
    parts.push_back(std::string("# go2rtc engine log") + (engine_lines.empty() ? " (empty)" : "") + "\n" + join(engine_lines, "\n"));
    Json out = Json::object();
    out.set("status", "ok");
    out.set("logs", join(parts, "\n\n"));
    return out;
}

Json Service::open_folder(const Json& payload) {
    std::string target = payload.string_or("target");
    std::wstring path;
    if (target == "data") path = data_dir_;
    else if (target == "snapshots") path = snapshot_dir_;
    else if (target == "logs") path = log_dir_;
    else throw AppError("Unknown folder.");
    ensure_dir(path);
    HINSTANCE result = ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) throw AppError("Could not open the folder.");
    Json out = Json::object();
    out.set("status", "ok");
    out.set("path", to_utf8(path));
    return out;
}
