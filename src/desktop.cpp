// Desktop window helper implementation.
#include "desktop.hpp"

#include <shellapi.h>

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

static void wait_or_stop(HANDLE process, HANDLE stop_event) {
    HANDLE handles[2] = {process, stop_event};
    DWORD result = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
    if (result == WAIT_OBJECT_0 + 1) {
        // Stop requested while the window is open: close the browser process tree.
        DWORD pid = GetProcessId(process);
        if (pid != 0) run_hidden(L"taskkill /PID " + std::to_wstring(pid) + L" /T /F");
        WaitForSingleObject(process, 3000);
    }
}

void run_edge_app(const std::string& url, const std::wstring& data_dir, HANDLE stop_event) {
    auto edge = find_edge();
    if (!edge) {
        run_default_browser(url, stop_event);
        return;
    }
    std::wstring profile = join_path(data_dir, L"edge-app");
    ensure_dir(profile);
    std::wstring cmdline = L"\"" + *edge + L"\" --app=" + to_wide(url) + L" --user-data-dir=\"" + profile +
                           L"\" --no-first-run --no-default-browser-check --window-size=1340,860";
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
    wait_or_stop(pi.hProcess, stop_event);
    CloseHandle(pi.hProcess);
}

void run_default_browser(const std::string& url, HANDLE stop_event) {
    std::wstring wurl = to_wide(url);
    ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    WaitForSingleObject(stop_event, INFINITE);
}
