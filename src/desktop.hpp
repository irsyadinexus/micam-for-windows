// Desktop window: opens the local UI in an Edge app window (or the default browser).
#pragma once

#include "common.h"

#include <functional>
#include <optional>
#include <string>

std::optional<std::wstring> find_edge();
void run_edge_app(const std::string& url, const std::wstring& data_dir, HANDLE stop_event,
                  const std::function<unsigned long long()>& last_activity_ms);
void run_default_browser(const std::string& url, HANDLE stop_event);
