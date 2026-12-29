// MiCam for Windows - portable entry point.
#include "common.h"
#include "desktop.hpp"
#include "net.h"
#include "server.hpp"
#include "service.hpp"

#include <shellapi.h>

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

HANDLE g_stop_event = nullptr;

BOOL WINAPI console_handler(DWORD type) {
    switch (type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            if (g_stop_event) SetEvent(g_stop_event);
            return TRUE;
        default:
            return FALSE;
    }
}

void print_line(const std::string& text) {
    HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) handle = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) return;
    DWORD mode = 0;
    if (GetConsoleMode(handle, &mode)) {
        std::wstring wide = to_wide(text + "\n");
        DWORD written = 0;
        WriteConsoleW(handle, wide.data(), static_cast<DWORD>(wide.size()), &written, nullptr);
    } else {
        std::string line = text + "\n";
        DWORD written = 0;
        WriteFile(handle, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

void show_message(const std::wstring& text, bool error, bool headless) {
    if (headless) {
        print_line(to_utf8(text));
        return;
    }
    MessageBoxW(nullptr, text.c_str(), L"MiCam for Windows", MB_OK | (error ? MB_ICONERROR : MB_ICONINFORMATION));
}

void print_usage() {
    print_line(std::string("MiCam for Windows ") + MICAM_VERSION);
    print_line("");
    print_line("Usage: MiCam.exe [options]");
    print_line("");
    print_line("  --browser            Open the UI in the default browser instead of an Edge app window");
    print_line("  --headless           Run only the local server (no window) and print its URL");
    print_line("  --port N             Local UI port (default: automatic)");
    print_line("  --data-dir DIR       Store settings, logs and engine config in DIR");
    print_line("  --snapshot-dir DIR   Store snapshots in DIR");
    print_line("  --version            Show the version and exit");
    print_line("  --help               Show this help and exit");
    print_line("");
    print_line("Keep go2rtc.exe in the same folder as MiCam.exe.");
}

struct Options {
    bool headless = false;
    bool browser = false;
    bool help = false;
    bool version = false;
    int port = 0;
    std::wstring data_dir;
    std::wstring snapshot_dir;
};

bool parse_args(int argc, wchar_t** argv, Options& opts) {
    for (int i = 1; i < argc; i++) {
        std::wstring arg = argv[i];
        if (arg == L"--headless") opts.headless = true;
        else if (arg == L"--browser") opts.browser = true;
        else if (arg == L"--help" || arg == L"-h") opts.help = true;
        else if (arg == L"--version") opts.version = true;
        else if (arg == L"--port") {
            if (i + 1 >= argc) return false;
            wchar_t* end = nullptr;
            long value = std::wcstol(argv[++i], &end, 10);
            if (!end || *end != L'\0' || value < 0 || value > 65535) return false;
            opts.port = static_cast<int>(value);
        } else if (arg == L"--data-dir") {
            if (i + 1 >= argc) return false;
            opts.data_dir = argv[++i];
        } else if (arg == L"--snapshot-dir") {
            if (i + 1 >= argc) return false;
            opts.snapshot_dir = argv[++i];
        } else {
            return false;
        }
    }
    return true;
}

bool dir_writable(const std::wstring& dir) {
    if (!ensure_dir(dir)) return false;
    std::wstring probe = join_path(dir, L".micam_write_test");
    HANDLE handle = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    CloseHandle(handle);
    DeleteFileW(probe.c_str());
    return true;
}

std::wstring env_path(const wchar_t* name) {
    wchar_t value[4096] = {0};
    DWORD size = GetEnvironmentVariableW(name, value, 4096);
    if (size == 0 || size >= 4096) return {};
    return std::wstring(value);
}

}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    Options opts;
    bool valid_args = argv && parse_args(argc, argv, opts);
    if (argv) LocalFree(argv);
    if (!valid_args) {
        print_line("Invalid command-line arguments. Use --help for options.");
        return 2;
    }
    if (opts.help) {
        print_usage();
        return 0;
    }
    if (opts.version) {
        print_line(MICAM_VERSION);
        return 0;
    }

    if (!net_init()) {
        show_message(L"Could not initialize Windows networking.", true, opts.headless);
        return 1;
    }

    std::wstring exe_directory = exe_dir();
    std::wstring engine_exe = join_path(exe_directory, L"go2rtc.exe");

    bool portable_data = false;
    std::wstring data_dir;
    if (!opts.data_dir.empty()) {
        data_dir = absolute_path(opts.data_dir);
    } else if (!env_path(L"MICAM_DATA_DIR").empty()) {
        data_dir = absolute_path(env_path(L"MICAM_DATA_DIR"));
    } else {
        std::wstring local = join_path(exe_directory, L"data");
        if (dir_writable(local)) {
            data_dir = local;
            portable_data = true;
        } else {
            std::wstring base = env_path(L"LOCALAPPDATA");
            if (base.empty()) base = env_path(L"USERPROFILE") + L"\\AppData\\Local";
            data_dir = join_path(base, L"MiCam");
        }
    }
    ensure_dir(data_dir);

    std::wstring snapshot_dir;
    if (!opts.snapshot_dir.empty()) {
        snapshot_dir = absolute_path(opts.snapshot_dir);
    } else if (!env_path(L"MICAM_SNAPSHOT_DIR").empty()) {
        snapshot_dir = absolute_path(env_path(L"MICAM_SNAPSHOT_DIR"));
    } else if (portable_data) {
        snapshot_dir = join_path(exe_directory, L"snapshots");
    } else {
        snapshot_dir = join_path(env_path(L"USERPROFILE"), L"Pictures\\MiCam");
    }

    init_logger(join_path(data_dir, L"logs"));
    log_info("app", std::string("MiCam ") + MICAM_VERSION + " starting");

    // Single instance per data folder.
    std::wstring lock_path = join_path(data_dir, L"micam.lock");
    HANDLE lock = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_SHARING_VIOLATION) {
            show_message(L"MiCam for Windows is already running.\n\nLook for its window on the taskbar.", false, opts.headless);
            WSACleanup();
            return 2;
        }
        lock = nullptr;
    }

    g_stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetConsoleCtrlHandler(console_handler, TRUE);

    HttpServer* server_ptr = nullptr;
    Service* service_ptr = nullptr;
    int exit_code = 0;
    try {
        if (!file_exists(engine_exe)) {
            show_message(L"The go2rtc engine is missing.\n\nKeep go2rtc.exe in the same folder as MiCam.exe:\n" + engine_exe, true,
                         opts.headless);
            exit_code = 1;
        } else {
            auto* service = new Service(data_dir, snapshot_dir, engine_exe);
            service_ptr = service;
            try {
                service->start();
            } catch (const std::exception& exc) {
                log_error("app", std::string("Camera engine failed to start: ") + exc.what());
                show_message(L"MiCam could not start its camera engine.\n\n" + to_wide(exc.what()), true, opts.headless);
                exit_code = 1;
            }
            if (exit_code == 0) {
                auto* server = new HttpServer(*service, opts.port);
                server_ptr = server;
                bool started = false;
                try {
                    started = server->start();
                } catch (const std::exception& exc) {
                    log_error("app", std::string("Could not start the local server: ") + exc.what());
                }
                if (!started) {
                    log_error("app", "Could not bind the local interface server");
                    show_message(L"MiCam could not open its local interface.\n\nTry another --port value.", true, opts.headless);
                    exit_code = 1;
                } else {
                    std::string url = "http://127.0.0.1:" + std::to_string(server->port()) + "/";
                    log_info("app", std::string("MiCam ") + MICAM_VERSION + " started; UI at " + url);
                    if (opts.headless) {
                        print_line("MiCam is running at " + url + ". Press Ctrl+C to quit.");
                        std::thread input_thread([] {
                            std::string line;
                            while (std::getline(std::cin, line)) {
                                if (trim(line) == "quit" || trim(line) == "stop") {
                                    if (g_stop_event) SetEvent(g_stop_event);
                                    return;
                                }
                            }
                        });
                        WaitForSingleObject(g_stop_event, INFINITE);
                        if (input_thread.joinable()) input_thread.detach();
                    } else if (opts.browser) {
                        run_default_browser(url, g_stop_event);
                    } else {
                        run_edge_app(url, data_dir, g_stop_event, [server] { return server->last_activity_ms(); });
                    }
                }
            }
        }
    } catch (const std::exception& exc) {
        log_error("app", std::string("Unexpected error: ") + exc.what());
        show_message(L"MiCam stopped because of an unexpected error.\n\n" + to_wide(exc.what()), true, opts.headless);
        exit_code = 1;
    }

    if (server_ptr) {
        server_ptr->stop();
        delete server_ptr;
    }
    if (service_ptr) {
        service_ptr->stop();
        delete service_ptr;
    }
    log_info("app", "MiCam stopped");
    if (lock) CloseHandle(lock);
    if (g_stop_event) CloseHandle(g_stop_event);
    WSACleanup();
    return exit_code;
}
