// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>

namespace negativescreen
{
enum class HttpParseState
{
    incomplete,
    complete,
    bad_request,
    payload_too_large,
};

struct HttpRequest
{
    std::string method;
    std::string target;
    std::string body;
    std::string origin;
    bool has_origin{};
};

struct HttpParseResult
{
    HttpParseState state{HttpParseState::incomplete};
    HttpRequest request;
};

struct LoopbackEndpoint
{
    std::string host;
    std::string port;
};

[[nodiscard]] LoopbackEndpoint parse_loopback_http_uri(std::string_view uri);
[[nodiscard]] HttpParseResult parse_http_request(std::string_view bytes);
}
