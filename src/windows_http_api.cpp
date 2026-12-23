// SPDX-License-Identifier: GPL-3.0-or-later

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "windows_http_api.hpp"

#include "negative_screen/http_protocol.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace negativescreen::windows
{
namespace
{
constexpr auto request_budget = std::chrono::seconds(2);
constexpr auto receive_budget = std::chrono::milliseconds(1750);
constexpr auto wait_slice = std::chrono::milliseconds(100);

struct Response
{
    unsigned int status{};
    std::string reason;
    std::string body;
    std::string extra_headers;
};

[[nodiscard]] bool is_loopback(const sockaddr* address)
{
    if (address == nullptr || address->sa_family != AF_INET)
    {
        return false;
    }
    const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(address);
    const std::uint32_t host_address = ntohl(ipv4->sin_addr.s_addr);
    return (host_address & 0xff000000u) == 0x7f000000u;
}

[[nodiscard]] Response command_response(
    HWND window, const std::vector<ColorEffect>& effects, const HttpRequest& request)
{
    if (request.has_origin)
    {
        return {403, "Forbidden", "Origin-bearing browser requests are not supported.\n", {}};
    }
    if (request.method != "POST")
    {
        return {405, "Method Not Allowed", "Only POST is supported.\n", "Allow: POST\r\n"};
    }
    if (request.target != "/")
    {
        return {404, "Not Found", "Only / is supported.\n", {}};
    }

    UINT message{};
    WPARAM parameter{};
    if (request.body == "TOGGLE")
    {
        message = api_toggle_message;
    }
    else if (request.body == "ENABLE")
    {
        message = api_enable_message;
    }
    else if (request.body == "DISABLE")
    {
        message = api_disable_message;
    }
    else if (request.body.rfind("SET ", 0) == 0 && request.body.size() > 4)
    {
        const std::string_view name(request.body.data() + 4, request.body.size() - 4);
        const auto found = std::find_if(effects.begin(), effects.end(),
            [name](const ColorEffect& effect) { return effect.name == name; });
        if (found == effects.end())
        {
            return {404, "Not Found", "Effect not found.\n", {}};
        }
        message = api_effect_message;
        parameter = static_cast<WPARAM>(std::distance(effects.begin(), found));
    }
    else
    {
        return {400, "Bad Request", "Unrecognized command.\n", {}};
    }

    if (!PostMessageW(window, message, parameter, 0))
    {
        return {503, "Service Unavailable", "Command could not be queued.\n", {}};
    }
    return {202, "Accepted", "Command queued.\n", {}};
}
}

struct HttpApiServer::Impl
{
    Impl(HWND window_handle, const std::vector<ColorEffect>& configured_effects)
        : window(window_handle), effects(configured_effects)
    {
    }

    void start(const std::string& uri)
    {
        if (worker.joinable() || running.load())
        {
            throw std::logic_error("The HTTP API server is already running.");
        }
        const auto endpoint = parse_loopback_http_uri(uri);
        const std::string& host = endpoint.host;
        const std::string& port = endpoint.port;

        WSADATA winsock_data{};
        const int startup_result = WSAStartup(MAKEWORD(2, 2), &winsock_data);
        if (startup_result != 0)
        {
            throw std::runtime_error("WSAStartup failed: " + std::to_string(startup_result));
        }
        winsock_started = true;

        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        addrinfo* raw_addresses = nullptr;
        const int lookup_result = getaddrinfo(host.c_str(), port.c_str(), &hints, &raw_addresses);
        if (lookup_result != 0)
        {
            stop();
            throw std::runtime_error("Unable to resolve ApiListeningUri host.");
        }
        const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> addresses(
            raw_addresses, &freeaddrinfo);

        SOCKET server = INVALID_SOCKET;
        for (auto* address = addresses.get(); address != nullptr; address = address->ai_next)
        {
            if (!is_loopback(address->ai_addr))
            {
                stop();
                throw std::invalid_argument(
                    "The HTTP API may only bind to a loopback IPv4 address.");
            }
            server = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
            if (server == INVALID_SOCKET)
            {
                continue;
            }
            u_long nonblocking = 1;
            if (ioctlsocket(server, FIONBIO, &nonblocking) == 0
                && bind(server, address->ai_addr, static_cast<int>(address->ai_addrlen)) == 0
                && listen(server, SOMAXCONN) == 0)
            {
                break;
            }
            closesocket(server);
            server = INVALID_SOCKET;
        }
        if (server == INVALID_SOCKET)
        {
            const int error = WSAGetLastError();
            stop();
            throw std::runtime_error("Unable to listen on ApiListeningUri (Winsock "
                + std::to_string(error) + ").");
        }

        listener.store(server);
        running.store(true);
        try
        {
            worker = std::thread([this]
            {
                try
                {
                    listen_loop();
                }
                catch (const std::exception& error)
                {
                    OutputDebugStringA(("NegativeScreen HTTP worker failed: "
                        + std::string(error.what()) + "\n").c_str());
                    running.store(false);
                }
                catch (...)
                {
                    OutputDebugStringA("NegativeScreen HTTP worker failed unexpectedly.\n");
                    running.store(false);
                }
            });
        }
        catch (...)
        {
            stop();
            throw;
        }
    }

    void stop()
    {
        running.store(false);
        const SOCKET server = listener.exchange(INVALID_SOCKET);
        if (server != INVALID_SOCKET)
        {
            shutdown(server, SD_BOTH);
            closesocket(server);
        }
        if (worker.joinable())
        {
            worker.join();
        }
        if (winsock_started)
        {
            WSACleanup();
            winsock_started = false;
        }
    }

    void listen_loop()
    {
        while (running.load())
        {
            const SOCKET server = listener.load();
            if (server == INVALID_SOCKET)
            {
                break;
            }

            fd_set readable{};
            FD_ZERO(&readable);
            FD_SET(server, &readable);
            timeval wait_time{0, static_cast<long>(
                std::chrono::duration_cast<std::chrono::microseconds>(wait_slice).count())};
            const int ready = select(0, &readable, nullptr, nullptr, &wait_time);
            if (ready == 0)
            {
                continue;
            }
            if (ready == SOCKET_ERROR)
            {
                if (!running.load())
                {
                    break;
                }
                continue;
            }

            const SOCKET client = accept(server, nullptr, nullptr);
            if (client == INVALID_SOCKET)
            {
                continue;
            }
            u_long nonblocking = 1;
            if (ioctlsocket(client, FIONBIO, &nonblocking) == 0)
            {
                handle_client(client);
            }
            shutdown(client, SD_BOTH);
            closesocket(client);
        }
    }

    [[nodiscard]] bool wait_ready(
        SOCKET socket_handle, bool writing, std::chrono::steady_clock::time_point deadline)
    {
        while (running.load())
        {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline)
            {
                return false;
            }
            const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(deadline - now);
            const auto slice = std::min(remaining,
                std::chrono::duration_cast<std::chrono::microseconds>(wait_slice));
            timeval wait_time{
                static_cast<long>(slice.count() / 1000000),
                static_cast<long>(slice.count() % 1000000),
            };
            fd_set ready_set{};
            FD_ZERO(&ready_set);
            FD_SET(socket_handle, &ready_set);
            const int result = writing
                ? select(0, nullptr, &ready_set, nullptr, &wait_time)
                : select(0, &ready_set, nullptr, nullptr, &wait_time);
            if (result > 0)
            {
                return true;
            }
            if (result == SOCKET_ERROR && WSAGetLastError() != WSAEINTR)
            {
                return false;
            }
        }
        return false;
    }

    void handle_client(SOCKET client)
    {
        using Clock = std::chrono::steady_clock;
        const auto connected_at = Clock::now();
        const auto receive_deadline = connected_at + receive_budget;
        const auto response_deadline = connected_at + request_budget;
        std::string bytes;
        bytes.reserve(1024);
        HttpParseResult parsed;
        Response response;
        std::array<char, 1024> buffer{};

        while (running.load())
        {
            if (Clock::now() >= receive_deadline)
            {
                response = {408, "Request Timeout", "Request deadline exceeded.\n", {}};
                break;
            }
            if (!wait_ready(client, false, receive_deadline))
            {
                if (!running.load())
                {
                    return;
                }
                response = {408, "Request Timeout", "Request deadline exceeded.\n", {}};
                break;
            }
            const int received = recv(client, buffer.data(), static_cast<int>(buffer.size()), 0);
            if (received == 0)
            {
                response = {400, "Bad Request", "Incomplete request.\n", {}};
                break;
            }
            if (received == SOCKET_ERROR)
            {
                const int error = WSAGetLastError();
                if (error == WSAEWOULDBLOCK || error == WSAEINTR)
                {
                    continue;
                }
                response = {400, "Bad Request", "Unable to read request.\n", {}};
                break;
            }

            bytes.append(buffer.data(), static_cast<std::size_t>(received));
            parsed = parse_http_request(bytes);
            if (parsed.state == HttpParseState::incomplete)
            {
                continue;
            }
            if (parsed.state == HttpParseState::payload_too_large)
            {
                response = {413, "Payload Too Large", "Request is too large.\n", {}};
            }
            else if (parsed.state == HttpParseState::bad_request)
            {
                response = {400, "Bad Request", "Malformed request.\n", {}};
            }
            else
            {
                response = command_response(window, effects, parsed.request);
            }
            break;
        }

        if (!running.load())
        {
            return;
        }
        send_response(client, response, response_deadline);
    }

    void send_response(
        SOCKET client, const Response& response, std::chrono::steady_clock::time_point deadline)
    {
        const std::string body = response.body;
        const std::string message = "HTTP/1.1 " + std::to_string(response.status) + " "
            + response.reason + "\r\n"
            + "Content-Type: text/plain; charset=utf-8\r\n"
            + "Content-Length: " + std::to_string(body.size()) + "\r\n"
            + "Connection: close\r\n" + response.extra_headers + "\r\n" + body;
        std::size_t sent = 0;
        while (sent < message.size() && running.load())
        {
            if (!wait_ready(client, true, deadline))
            {
                return;
            }
            const int result = send(client, message.data() + sent,
                static_cast<int>(message.size() - sent), 0);
            if (result == SOCKET_ERROR)
            {
                const int error = WSAGetLastError();
                if (error == WSAEWOULDBLOCK || error == WSAEINTR)
                {
                    continue;
                }
                return;
            }
            if (result == 0)
            {
                return;
            }
            sent += static_cast<std::size_t>(result);
        }
    }

    HWND window{};
    const std::vector<ColorEffect>& effects;
    std::atomic<SOCKET> listener{INVALID_SOCKET};
    std::atomic<bool> running{false};
    std::thread worker;
    bool winsock_started{};
};

HttpApiServer::HttpApiServer(HWND window, const std::vector<ColorEffect>& effects)
    : impl_(std::make_unique<Impl>(window, effects))
{
}

HttpApiServer::~HttpApiServer()
{
    stop();
}

void HttpApiServer::start(const std::string& uri)
{
    impl_->start(uri);
}

void HttpApiServer::stop()
{
    if (impl_)
    {
        impl_->stop();
    }
}
}
