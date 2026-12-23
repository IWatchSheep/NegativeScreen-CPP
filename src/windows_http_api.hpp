// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "negative_screen/negative_screen.hpp"

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

namespace negativescreen::windows
{
inline constexpr UINT api_toggle_message = WM_APP + 50;
inline constexpr UINT api_enable_message = WM_APP + 51;
inline constexpr UINT api_disable_message = WM_APP + 52;
inline constexpr UINT api_effect_message = WM_APP + 53;

class HttpApiServer
{
public:
    HttpApiServer(HWND window, const std::vector<ColorEffect>& effects);
    HttpApiServer(const HttpApiServer&) = delete;
    HttpApiServer& operator=(const HttpApiServer&) = delete;
    ~HttpApiServer();

    void start(const std::string& uri);
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
