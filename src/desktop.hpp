// Desktop window: opens the local UI in an Edge app window (or the default browser).
#pragma once

#include "common.h"

#include <optional>
#include <string>

std::optional<std::wstring> find_edge();
void run_edge_app(const std::string& url, const std::wstring& data_dir, HANDLE stop_event);
void run_default_browser(const std::string& url, HANDLE stop_event);
