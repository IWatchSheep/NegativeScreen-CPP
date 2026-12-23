// SPDX-License-Identifier: GPL-3.0-or-later

#include "negative_screen/http_protocol.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace negativescreen
{
namespace
{
constexpr std::size_t maximum_header_bytes = 8192;
constexpr std::size_t maximum_body_bytes = 256;

[[nodiscard]] bool is_loopback_ipv4_literal(std::string_view host)
{
    if (host.find_first_not_of("0123456789.") != std::string_view::npos)
    {
        return true;
    }

    std::array<unsigned int, 4> octets{};
    std::size_t offset = 0;
    for (std::size_t index = 0; index < octets.size(); ++index)
    {
        const auto end = host.find('.', offset);
        const auto part = host.substr(offset,
            end == std::string_view::npos ? host.size() - offset : end - offset);
        if (part.empty() || (index < octets.size() - 1 && end == std::string_view::npos)
            || (index == octets.size() - 1 && end != std::string_view::npos))
        {
            return false;
        }
        const auto parsed = std::from_chars(part.data(), part.data() + part.size(), octets[index]);
        if (parsed.ec != std::errc{} || parsed.ptr != part.data() + part.size()
            || octets[index] > 255)
        {
            return false;
        }
        offset = end == std::string_view::npos ? host.size() : end + 1;
    }
    return octets[0] == 127;
}

[[nodiscard]] std::string_view trim_http_space(std::string_view value)
{
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
    {
        value.remove_prefix(1);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
    {
        value.remove_suffix(1);
    }
    return value;
}

[[nodiscard]] bool valid_header_name(std::string_view name)
{
    if (name.empty())
    {
        return false;
    }
    for (const unsigned char ch : name)
    {
        if (!(std::isalnum(ch) != 0 || ch == '!' || ch == '#' || ch == '$'
            || ch == '%' || ch == '&' || ch == '\'' || ch == '*'
            || ch == '+' || ch == '-' || ch == '.' || ch == '^'
            || ch == '_' || ch == '`' || ch == '|' || ch == '~'))
        {
            return false;
        }
    }
    return true;
}
}

LoopbackEndpoint parse_loopback_http_uri(std::string_view uri)
{
    constexpr std::string_view scheme = "http://";
    if (uri.rfind(scheme, 0) != 0)
    {
        throw std::invalid_argument("ApiListeningUri must use http://.");
    }

    const auto remainder = uri.substr(scheme.size());
    const auto path_start = remainder.find_first_of("/?#");
    const auto authority = remainder.substr(0, path_start);
    const auto path = path_start == std::string_view::npos
        ? std::string_view{} : remainder.substr(path_start);
    if (authority.empty() || (!path.empty() && path != "/")
        || path.find_first_of("?#") != std::string_view::npos)
    {
        throw std::invalid_argument("ApiListeningUri must contain only an authority and optional / path.");
    }

    const auto colon = authority.rfind(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 == authority.size())
    {
        throw std::invalid_argument("ApiListeningUri must contain a host and port.");
    }
    const auto host = authority.substr(0, colon);
    const auto port = authority.substr(colon + 1);
    if (host == "+" || host == "*" || host.find_first_of("@[] \t\r\n") != std::string_view::npos
        || host.substr(0, host.size() - 1).find(':') != std::string_view::npos
        || !std::all_of(host.begin(), host.end(), [](unsigned char ch)
        {
            return std::isalnum(ch) != 0 || ch == '.' || ch == '-';
        }))
    {
        throw std::invalid_argument("ApiListeningUri must name a loopback IPv4 host; wildcards are forbidden.");
    }
    if (!is_loopback_ipv4_literal(host))
    {
        throw std::invalid_argument("Numeric ApiListeningUri hosts must be within 127.0.0.0/8.");
    }

    std::size_t port_number{};
    const auto parsed = std::from_chars(port.data(), port.data() + port.size(), port_number);
    if (parsed.ec != std::errc{} || parsed.ptr != port.data() + port.size()
        || port_number == 0 || port_number > 65535)
    {
        throw std::invalid_argument("ApiListeningUri has an invalid port.");
    }
    return {std::string(host), std::string(port)};
}

HttpParseResult parse_http_request(std::string_view bytes)
{
    const auto header_end = bytes.find("\r\n\r\n");
    if (header_end == std::string_view::npos)
    {
        return {bytes.size() > maximum_header_bytes
                ? HttpParseState::payload_too_large
                : HttpParseState::incomplete,
            {}};
    }
    if (header_end + 4 > maximum_header_bytes)
    {
        return {HttpParseState::payload_too_large, {}};
    }

    const auto request_line_end = bytes.find("\r\n");
    if (request_line_end == std::string_view::npos || request_line_end >= header_end)
    {
        return {HttpParseState::bad_request, {}};
    }
    const std::string_view request_line = bytes.substr(0, request_line_end);
    const auto method_end = request_line.find(' ');
    const auto target_end = method_end == std::string_view::npos
        ? std::string_view::npos : request_line.find(' ', method_end + 1);
    if (method_end == std::string_view::npos || target_end == std::string_view::npos
        || method_end == 0 || target_end == method_end + 1
        || target_end + 1 == request_line.size()
        || request_line.find(' ', target_end + 1) != std::string_view::npos)
    {
        return {HttpParseState::bad_request, {}};
    }
    const auto method = request_line.substr(0, method_end);
    const auto target = request_line.substr(method_end + 1, target_end - method_end - 1);
    const auto version = request_line.substr(target_end + 1);
    if (!valid_header_name(method)
        || (version != "HTTP/1.0" && version != "HTTP/1.1")
        || target.find_first_of("\r\n \t") != std::string_view::npos)
    {
        return {HttpParseState::bad_request, {}};
    }

    bool has_content_length = false;
    bool has_host = false;
    bool has_origin = false;
    std::string origin;
    std::size_t content_length = 0;
    std::size_t line_start = request_line_end + 2;
    while (line_start < header_end)
    {
        const auto line_end = bytes.find("\r\n", line_start);
        if (line_end == std::string_view::npos || line_end > header_end)
        {
            return {HttpParseState::bad_request, {}};
        }
        const auto line = bytes.substr(line_start, line_end - line_start);
        const auto separator = line.find(':');
        if (separator == std::string_view::npos
            || !valid_header_name(line.substr(0, separator)))
        {
            return {HttpParseState::bad_request, {}};
        }

        std::string name(line.substr(0, separator));
        for (char& ch : name)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        const auto value = trim_http_space(line.substr(separator + 1));
        if (std::any_of(value.begin(), value.end(), [](unsigned char ch)
            {
                return (ch < 0x20 && ch != '\t') || ch == 0x7f;
            }))
        {
            return {HttpParseState::bad_request, {}};
        }
        if (name == "content-length")
        {
            if (has_content_length || value.empty())
            {
                return {HttpParseState::bad_request, {}};
            }
            const auto parsed = std::from_chars(
                value.data(), value.data() + value.size(), content_length);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
            {
                return {HttpParseState::bad_request, {}};
            }
            if (content_length > maximum_body_bytes)
            {
                return {HttpParseState::payload_too_large, {}};
            }
            has_content_length = true;
        }
        else if (name == "transfer-encoding")
        {
            return {HttpParseState::bad_request, {}};
        }
        else if (name == "host")
        {
            if (has_host || value.empty())
            {
                return {HttpParseState::bad_request, {}};
            }
            has_host = true;
        }
        else if (name == "origin")
        {
            if (has_origin || value.empty())
            {
                return {HttpParseState::bad_request, {}};
            }
            origin = value;
            has_origin = true;
        }

        line_start = line_end + 2;
    }

    if (!has_content_length || (version == "HTTP/1.1" && !has_host))
    {
        return {HttpParseState::bad_request, {}};
    }

    const std::size_t body_start = header_end + 4;
    const std::size_t available = bytes.size() - body_start;
    if (available < content_length)
    {
        return {HttpParseState::incomplete, {}};
    }
    if (available != content_length)
    {
        return {HttpParseState::bad_request, {}};
    }

    return {
        HttpParseState::complete,
        {std::string(method), std::string(target),
            std::string(bytes.substr(body_start, content_length)), std::move(origin), has_origin},
    };
}
}
