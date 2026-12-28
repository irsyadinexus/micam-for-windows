// Windows Firewall helper for the go2rtc engine.
#include "firewall.hpp"

#include <shellapi.h>

static std::wstring system32_path(const wchar_t* name) {
    wchar_t buffer[MAX_PATH] = {0};
    UINT size = GetSystemDirectoryW(buffer, MAX_PATH);
    std::wstring dir = size > 0 && size < MAX_PATH ? std::wstring(buffer, size) : std::wstring(L"C:\\Windows\\System32");
    return join_path(dir, name);
}

Firewall::Firewall(const std::wstring& exe_path) : exe_(absolute_path(exe_path)) {}

bool Firewall::is_present() const {
    std::wstring cmd = L"\"" + system32_path(L"netsh.exe") + L"\" advfirewall firewall show rule name=\"" + RULE_NAME + L"\"";
    return run_hidden(cmd) == 0;
}

std::pair<bool, std::string> Firewall::allow() const {
    if (is_present()) return {true, "The firewall rule already exists."};

    std::wstring netsh = system32_path(L"netsh.exe");
    std::wstring args = L"advfirewall firewall add rule name=\"" + std::wstring(RULE_NAME) + L"\" dir=in action=allow program=\"" + exe_ +
                        L"\" enable=yes profile=any";

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = nullptr;
    sei.lpVerb = L"runas";
    sei.lpFile = netsh.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) {
        DWORD err = GetLastError();
        if (err == ERROR_CANCELLED) return {false, "Administrator approval was cancelled."};
        log_warn("firewall", "Elevation failed: error " + std::to_string(err));
        return {false, "Could not start the Windows Firewall command."};
    }
    DWORD exit_code = static_cast<DWORD>(-1);
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 180000);
        GetExitCodeProcess(sei.hProcess, &exit_code);
        CloseHandle(sei.hProcess);
    }
    if (exit_code == 0 && is_present()) return {true, "The firewall rule was added."};
    if (exit_code == ERROR_CANCELLED) return {false, "Administrator approval was cancelled."};
    log_warn("firewall", "Rule failed rc=" + std::to_string(exit_code));
    return {false, "The firewall rule could not be added (exit " + std::to_string(exit_code) + ")."};
}
