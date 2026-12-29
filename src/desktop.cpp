// Desktop window helper implementation.
#include "desktop.hpp"

#include <shellapi.h>
#include <tlhelp32.h>

#include <cwctype>
#include <vector>

namespace {

struct UnicodeStringLocal {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
};

std::wstring lower_wide(std::wstring text) {
    for (wchar_t& ch : text) ch = static_cast<wchar_t>(towlower(ch));
    return text;
}

// Reads another process's command line (Windows 8.1+).
std::wstring process_command_line(DWORD pid) {
    using NtQueryInformationProcessFn = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static const NtQueryInformationProcessFn query = [] {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        return ntdll ? reinterpret_cast<NtQueryInformationProcessFn>(GetProcAddress(ntdll, "NtQueryInformationProcess")) : nullptr;
    }();
    if (!query) return {};
    constexpr ULONG kProcessCommandLineInformation = 60;
    const DWORD masks[] = {PROCESS_QUERY_LIMITED_INFORMATION, PROCESS_QUERY_INFORMATION | PROCESS_VM_READ};
    for (DWORD mask : masks) {
        HANDLE process = OpenProcess(mask, FALSE, pid);
        if (!process) continue;
        std::wstring command;
        ULONG size = 0;
        query(process, kProcessCommandLineInformation, nullptr, 0, &size);
        if (size > 0) {
            std::vector<unsigned char> buffer(size + sizeof(wchar_t), 0);
            ULONG returned = 0;
            if (query(process, kProcessCommandLineInformation, buffer.data(), size, &returned) == 0) {
                auto* text = reinterpret_cast<UnicodeStringLocal*>(buffer.data());
                if (text->Buffer && text->Length > 0) command.assign(text->Buffer, text->Length / sizeof(wchar_t));
            }
        }
        CloseHandle(process);
        if (!command.empty()) return command;
    }
    return {};
}

// Edge browser processes (including children) that use our app profile.
std::vector<DWORD> profile_edge_pids(const std::wstring& profile) {
    std::vector<DWORD> pids;
    const std::wstring quoted = lower_wide(L"--user-data-dir=\"" + profile + L"\"");
    const std::wstring plain = lower_wide(L"--user-data-dir=" + profile);
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, L"msedge.exe") != 0) continue;
            std::wstring command = lower_wide(process_command_line(entry.th32ProcessID));
            if (command.empty()) continue;
            if (command.find(quoted) != std::wstring::npos || command.find(plain) != std::wstring::npos) {
                pids.push_back(entry.th32ProcessID);
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return pids;
}

void kill_profile_edges(const std::wstring& profile) {
    for (DWORD pid : profile_edge_pids(profile)) {
        run_hidden(L"taskkill /PID " + std::to_wstring(pid) + L" /T /F");
    }
}

}  // namespace

std::optional<std::wstring> find_edge() {
    const wchar_t* roots[] = {L"ProgramFiles(x86)", L"ProgramFiles", L"LOCALAPPDATA"};
    for (const wchar_t* var : roots) {
        wchar_t value[1024] = {0};
        DWORD size = GetEnvironmentVariableW(var, value, 1024);
        if (size == 0 || size >= 1024) continue;
        std::wstring candidate = join_path(value, L"Microsoft\\Edge\\Application\\msedge.exe");
        if (file_exists(candidate)) return candidate;
    }
    return std::nullopt;
}

void run_edge_app(const std::string& url, const std::wstring& data_dir, HANDLE stop_event,
                  const std::function<unsigned long long()>& last_activity_ms) {
    auto edge = find_edge();
    if (!edge) {
        run_default_browser(url, stop_event);
        return;
    }
    std::wstring profile = join_path(data_dir, L"edge-app");
    ensure_dir(profile);
    std::wstring cmdline = L"\"" + *edge + L"\" --app=" + to_wide(url) + L" --user-data-dir=\"" + profile +
                           L"\" --no-first-run --no-default-browser-check --disable-background-mode --window-size=1340,860";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(edge->c_str(), cmdline.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        log_warn("desktop", "Could not start Edge; using the default browser");
        run_default_browser(url, stop_event);
        return;
    }
    CloseHandle(pi.hThread);
    log_info("desktop", "Opened MiCam in an Edge app window");

    // Watch every Edge process that uses this profile, not only the process we
    // started. On the first start of a new profile Edge can hand the window to
    // a new browser process and exit the launcher. If MiCam stopped its server
    // then, that first page load would fail with "can't reach this page".
    const ULONGLONG launch_time = GetTickCount64();
    bool page_requested = false;
    ULONGLONG absent_since = 0;
    for (;;) {
        if (WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0) {
            kill_profile_edges(profile);
            WaitForSingleObject(pi.hProcess, 3000);
            break;
        }
        // Phase 1: the process we started still runs, so the window is open.
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT) {
            absent_since = 0;
            WaitForSingleObject(stop_event, 250);
            continue;
        }
        // Phase 2: that process exited (Edge first-run handoff or window closed).
        // Fall back to watching every Edge process that uses the profile.
        if (last_activity_ms && !page_requested && last_activity_ms() >= launch_time) page_requested = true;
        if (!profile_edge_pids(profile).empty()) {
            absent_since = 0;
            WaitForSingleObject(stop_event, 250);
            continue;
        }
        ULONGLONG now = GetTickCount64();
        if (absent_since == 0) absent_since = now;
        // Once the page was served, a closed browser is final. Before any page
        // request arrived, wait longer for a first-run browser relaunch.
        ULONGLONG grace = page_requested ? 2500 : 15000;
        if (now - absent_since >= grace) break;
        if (WaitForSingleObject(stop_event, 250) == WAIT_OBJECT_0) {
            kill_profile_edges(profile);
            WaitForSingleObject(pi.hProcess, 3000);
            break;
        }
    }
    CloseHandle(pi.hProcess);
}

void run_default_browser(const std::string& url, HANDLE stop_event) {
    std::wstring wurl = to_wide(url);
    ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    WaitForSingleObject(stop_event, INFINITE);
}
