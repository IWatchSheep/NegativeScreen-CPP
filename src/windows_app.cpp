// SPDX-License-Identifier: GPL-3.0-or-later
// Native Win32 application shell for the NegativeScreen C++20 port.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define UNICODE
#define _UNICODE
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>

#include "negative_screen/negative_screen.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
using negativescreen::ColorEffect;
using negativescreen::Matrix5x5;
namespace fs = std::filesystem;

constexpr wchar_t window_class_name[] = L"NegativeScreen.Native.Window";
constexpr UINT tray_message = WM_APP + 1;
constexpr UINT second_instance_message = WM_APP + 42;
constexpr UINT api_toggle_message = WM_APP + 50;
constexpr UINT api_enable_message = WM_APP + 51;
constexpr UINT api_disable_message = WM_APP + 52;
constexpr UINT api_effect_message = WM_APP + 53;
constexpr UINT_PTR transition_timer_id = 1;
constexpr UINT hotkey_toggle_id = 42;
constexpr UINT hotkey_exit_id = 43;
constexpr UINT hotkey_effect_id_base = 100;
constexpr UINT menu_toggle_id = 1000;
constexpr UINT menu_edit_config_id = 1001;
constexpr UINT menu_about_id = 1002;
constexpr UINT menu_exit_id = 1003;
constexpr UINT menu_effect_id_base = 1100;

struct Hotkey
{
    UINT modifiers{};
    UINT virtual_key{};
};

struct Settings
{
    std::string toggle_hotkey{"win+alt+N"};
    std::string exit_hotkey{"win+alt+H"};
    std::string initial_effect{"Smart Inversion"};
    std::string api_uri{"http://localhost:8990/"};
    bool smooth_transitions{true};
    bool smooth_toggles{true};
    bool active_on_startup{true};
    bool show_aero_warning{true};
    bool enable_api{false};
    int main_loop_refresh_time{100};
};

struct Configuration
{
    Settings settings;
    std::vector<ColorEffect> effects;
    fs::path source_path;
    fs::path executable_config_path;
    fs::path appdata_config_path;
    bool using_embedded_defaults{};
};

[[nodiscard]] std::string_view trim(std::string_view value)
{
    constexpr std::string_view whitespace = " \t\r\n\f\v";
    const auto first = value.find_first_not_of(whitespace);
    if (first == std::string_view::npos)
    {
        return {};
    }
    return value.substr(first, value.find_last_not_of(whitespace) - first + 1);
}

[[nodiscard]] std::string lower_ascii(std::string_view text)
{
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char ch)
    {
        return static_cast<char>(std::tolower(ch));
    });
    return result;
}

[[nodiscard]] std::wstring utf8_to_wide(std::string_view value)
{
    if (value.empty())
    {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0);
    if (size <= 0)
    {
        throw std::runtime_error("Configuration contains invalid UTF-8 text.");
    }
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), result.data(), size);
    return result;
}

[[nodiscard]] std::string wide_to_utf8(std::wstring_view value)
{
    if (value.empty())
    {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0)
    {
        throw std::runtime_error("Unable to encode text as UTF-8.");
    }
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), result.data(), size, nullptr, nullptr);
    return result;
}

[[nodiscard]] std::string without_comment(std::string_view line)
{
    bool quoted = false;
    std::string result;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        const char ch = line[i];
        if (ch == '"')
        {
            if (quoted && i + 1 < line.size() && line[i + 1] == '"')
            {
                result += "\"\"";
                ++i;
                continue;
            }
            quoted = !quoted;
        }
        else if (ch == '#' && !quoted)
        {
            break;
        }
        result += ch;
    }
    return result;
}

[[nodiscard]] std::string unquote(std::string_view value)
{
    value = trim(value);
    if (value.size() < 2 || value.front() != '"' || value.back() != '"')
    {
        return std::string(value);
    }

    std::string result;
    for (std::size_t i = 1; i + 1 < value.size(); ++i)
    {
        if (value[i] == '"' && i + 2 < value.size() && value[i + 1] == '"')
        {
            result += '"';
            ++i;
        }
        else
        {
            result += value[i];
        }
    }
    return result;
}

[[nodiscard]] std::unordered_map<std::string, std::string> parse_properties(std::string_view text)
{
    std::unordered_map<std::string, std::string> properties;
    std::size_t offset = 0;
    while (offset <= text.size())
    {
        const auto end = text.find('\n', offset);
        auto line = text.substr(offset, end == std::string_view::npos ? text.size() - offset : end - offset);
        line = trim(without_comment(line));
        if (const auto equals = line.find('='); equals != std::string_view::npos)
        {
            properties[lower_ascii(trim(line.substr(0, equals)))] =
                unquote(line.substr(equals + 1));
        }
        if (end == std::string_view::npos)
        {
            break;
        }
        offset = end + 1;
    }
    return properties;
}

[[nodiscard]] bool parse_bool(const std::unordered_map<std::string, std::string>& values,
    const char* key, bool fallback)
{
    const auto found = values.find(key);
    if (found == values.end())
    {
        return fallback;
    }
    const auto normalized = lower_ascii(trim(found->second));
    if (normalized == "true")
    {
        return true;
    }
    if (normalized == "false")
    {
        return false;
    }
    throw std::invalid_argument(std::string("Invalid boolean value for ") + key + ".");
}

[[nodiscard]] int parse_int(const std::unordered_map<std::string, std::string>& values,
    const char* key, int fallback)
{
    const auto found = values.find(key);
    if (found == values.end())
    {
        return fallback;
    }
    int result{};
    const auto value = trim(found->second);
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || result <= 0)
    {
        throw std::invalid_argument(std::string("Invalid positive integer value for ") + key + ".");
    }
    return result;
}

[[nodiscard]] std::string property_or(const std::unordered_map<std::string, std::string>& values,
    const char* key, std::string fallback)
{
    const auto found = values.find(key);
    return found == values.end() ? std::move(fallback) : found->second;
}

[[nodiscard]] std::string default_configuration()
{
    std::ostringstream output;
    output << "# NegativeScreen configuration\n"
           << "Toggle=win+alt+N\n"
           << "Exit=win+alt+H\n"
           << "SmoothTransitions=true\n"
           << "SmoothToggles=true\n"
           << "MainLoopRefreshTime=100\n"
           << "InitialColorEffect=\"Smart Inversion\"\n"
           << "ActiveOnStartup=true\n"
           << "ShowAeroWarning=true\n"
           << "EnableApi=false\n"
           << "ApiListeningUri=http://localhost:8990/\n\n";
    output << std::setprecision(8);
    for (const auto& effect : negativescreen::builtin_effects())
    {
        output << effect.name << '=' << effect.hotkey << '\n';
        for (const auto& row : effect.matrix)
        {
            output << "{ ";
            for (std::size_t column = 0; column < row.size(); ++column)
            {
                if (column != 0)
                {
                    output << ", ";
                }
                output << row[column];
            }
            output << " }\n";
        }
        output << '\n';
    }
    return output.str();
}

[[nodiscard]] fs::path executable_directory()
{
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size())
    {
        throw std::runtime_error("Unable to determine the executable directory.");
    }
    path.resize(length);
    return fs::path(path).parent_path();
}

[[nodiscard]] fs::path appdata_directory()
{
    wchar_t path[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA | CSIDL_FLAG_CREATE, nullptr,
        SHGFP_TYPE_CURRENT, path)))
    {
        throw std::runtime_error("Unable to find the user's AppData directory.");
    }
    return fs::path(path) / L"NegativeScreen";
}

[[nodiscard]] std::string read_file(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("Unable to read configuration file: " + path.string());
    }
    std::string content{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (content.size() >= 3
        && static_cast<unsigned char>(content[0]) == 0xef
        && static_cast<unsigned char>(content[1]) == 0xbb
        && static_cast<unsigned char>(content[2]) == 0xbf)
    {
        content.erase(0, 3);
    }
    return content;
}

[[nodiscard]] Configuration load_configuration()
{
    Configuration config;
    const auto directory = executable_directory();
    config.executable_config_path = directory / L"negativescreen.conf";
    config.appdata_config_path = appdata_directory() / L"negativescreen.conf";

    std::string content;
    if (fs::exists(config.appdata_config_path))
    {
        content = read_file(config.appdata_config_path);
        config.source_path = config.appdata_config_path;
    }
    else if (fs::exists(config.executable_config_path))
    {
        content = read_file(config.executable_config_path);
        config.source_path = config.executable_config_path;
    }
    else
    {
        content = default_configuration();
        config.using_embedded_defaults = true;
    }

    const auto values = parse_properties(content);
    config.settings.toggle_hotkey = property_or(values, "toggle", config.settings.toggle_hotkey);
    config.settings.exit_hotkey = property_or(values, "exit", config.settings.exit_hotkey);
    config.settings.initial_effect = property_or(values, "initialcoloreffect", config.settings.initial_effect);
    config.settings.api_uri = property_or(values, "apilisteninguri", config.settings.api_uri);
    config.settings.smooth_transitions = parse_bool(values, "smoothtransitions", config.settings.smooth_transitions);
    config.settings.smooth_toggles = parse_bool(values, "smoothtoggles", config.settings.smooth_toggles);
    config.settings.active_on_startup = parse_bool(values, "activeonstartup", config.settings.active_on_startup);
    config.settings.show_aero_warning = parse_bool(values, "showaerowarning", config.settings.show_aero_warning);
    config.settings.enable_api = parse_bool(values, "enableapi", config.settings.enable_api);
    config.settings.main_loop_refresh_time =
        parse_int(values, "mainlooprefreshtime", config.settings.main_loop_refresh_time);
    config.effects = negativescreen::parse_custom_effects(content);
    if (config.effects.empty())
    {
        config.effects.push_back(*negativescreen::find_effect("Simple Inversion"));
    }
    return config;
}

[[nodiscard]] Hotkey parse_hotkey(std::string_view text)
{
    static const std::unordered_map<std::string, UINT> named_keys{
        {"lbutton", VK_LBUTTON}, {"rbutton", VK_RBUTTON}, {"cancel", VK_CANCEL},
        {"mbutton", VK_MBUTTON}, {"xbutton1", VK_XBUTTON1}, {"xbutton2", VK_XBUTTON2},
        {"space", VK_SPACE}, {"tab", VK_TAB}, {"enter", VK_RETURN}, {"return", VK_RETURN},
        {"linefeed", VK_RETURN}, {"clear", VK_CLEAR}, {"shiftkey", VK_SHIFT},
        {"controlkey", VK_CONTROL}, {"menu", VK_MENU}, {"capital", VK_CAPITAL},
        {"capslock", VK_CAPITAL}, {"kana", VK_KANA}, {"hanguel", VK_HANGUL},
        {"hangul", VK_HANGUL}, {"junja", VK_JUNJA}, {"final", VK_FINAL},
        {"hanja", VK_HANJA}, {"kanji", VK_HANJA}, {"imeconvert", VK_CONVERT},
        {"imenonconvert", VK_NONCONVERT}, {"imeaccept", VK_ACCEPT},
        {"imemodechange", VK_MODECHANGE},
        {"escape", VK_ESCAPE}, {"esc", VK_ESCAPE}, {"back", VK_BACK}, {"backspace", VK_BACK},
        {"delete", VK_DELETE}, {"del", VK_DELETE}, {"insert", VK_INSERT}, {"ins", VK_INSERT},
        {"home", VK_HOME}, {"end", VK_END}, {"pageup", VK_PRIOR}, {"prior", VK_PRIOR},
        {"pagedown", VK_NEXT}, {"next", VK_NEXT}, {"left", VK_LEFT}, {"right", VK_RIGHT},
        {"up", VK_UP}, {"down", VK_DOWN}, {"numlock", VK_NUMLOCK},
        {"select", VK_SELECT}, {"print", VK_PRINT}, {"execute", VK_EXECUTE},
        {"snapshot", VK_SNAPSHOT}, {"printscreen", VK_SNAPSHOT}, {"help", VK_HELP},
        {"lwin", VK_LWIN}, {"rwin", VK_RWIN}, {"apps", VK_APPS}, {"sleep", VK_SLEEP},
        {"scroll", VK_SCROLL}, {"pause", VK_PAUSE},
        {"f1", VK_F1}, {"f2", VK_F2}, {"f3", VK_F3}, {"f4", VK_F4},
        {"f5", VK_F5}, {"f6", VK_F6}, {"f7", VK_F7}, {"f8", VK_F8},
        {"f9", VK_F9}, {"f10", VK_F10}, {"f11", VK_F11}, {"f12", VK_F12},
        {"f13", VK_F13}, {"f14", VK_F14}, {"f15", VK_F15}, {"f16", VK_F16},
        {"f17", VK_F17}, {"f18", VK_F18}, {"f19", VK_F19}, {"f20", VK_F20},
        {"f21", VK_F21}, {"f22", VK_F22}, {"f23", VK_F23}, {"f24", VK_F24},
        {"numpad0", VK_NUMPAD0}, {"numpad1", VK_NUMPAD1}, {"numpad2", VK_NUMPAD2},
        {"numpad3", VK_NUMPAD3}, {"numpad4", VK_NUMPAD4}, {"numpad5", VK_NUMPAD5},
        {"numpad6", VK_NUMPAD6}, {"numpad7", VK_NUMPAD7}, {"numpad8", VK_NUMPAD8},
        {"numpad9", VK_NUMPAD9}, {"multiply", VK_MULTIPLY}, {"add", VK_ADD},
        {"separator", VK_SEPARATOR}, {"subtract", VK_SUBTRACT}, {"decimal", VK_DECIMAL},
        {"divide", VK_DIVIDE}, {"lshiftkey", VK_LSHIFT}, {"rshiftkey", VK_RSHIFT},
        {"lcontrolkey", VK_LCONTROL}, {"rcontrolkey", VK_RCONTROL},
        {"lmenukey", VK_LMENU}, {"rmenukey", VK_RMENU},
        {"browserback", VK_BROWSER_BACK}, {"browserforward", VK_BROWSER_FORWARD},
        {"browserrefresh", VK_BROWSER_REFRESH}, {"browserstop", VK_BROWSER_STOP},
        {"browsersearch", VK_BROWSER_SEARCH}, {"browserfavorites", VK_BROWSER_FAVORITES},
        {"browserhome", VK_BROWSER_HOME}, {"volumemute", VK_VOLUME_MUTE},
        {"volumedown", VK_VOLUME_DOWN}, {"volumeup", VK_VOLUME_UP},
        {"medianexttrack", VK_MEDIA_NEXT_TRACK}, {"mediaprevioustrack", VK_MEDIA_PREV_TRACK},
        {"mediastop", VK_MEDIA_STOP}, {"mediaplaypause", VK_MEDIA_PLAY_PAUSE},
        {"launchmail", VK_LAUNCH_MAIL}, {"launchmediaselect", VK_LAUNCH_MEDIA_SELECT},
        {"launchapp1", VK_LAUNCH_APP1}, {"launchapp2", VK_LAUNCH_APP2},
        {"oemsemicolon", VK_OEM_1}, {"oemplus", VK_OEM_PLUS}, {"oemcomma", VK_OEM_COMMA},
        {"oemminus", VK_OEM_MINUS}, {"oemperiod", VK_OEM_PERIOD},
        {"oemquestion", VK_OEM_2}, {"oemtilde", VK_OEM_3},
        {"oemopenbrackets", VK_OEM_4}, {"oempipe", VK_OEM_5},
        {"oemclosebrackets", VK_OEM_6}, {"oemquotes", VK_OEM_7},
        {"oem8", VK_OEM_8}, {"oembackslash", VK_OEM_102},
        {"processkey", VK_PROCESSKEY}, {"packet", VK_PACKET}, {"attn", VK_ATTN},
        {"crsel", VK_CRSEL}, {"exsel", VK_EXSEL}, {"eraseeof", VK_EREOF},
        {"play", VK_PLAY}, {"zoom", VK_ZOOM}, {"pa1", VK_PA1}, {"oemclear", VK_OEM_CLEAR},
        {"d0", '0'}, {"d1", '1'}, {"d2", '2'}, {"d3", '3'}, {"d4", '4'},
        {"d5", '5'}, {"d6", '6'}, {"d7", '7'}, {"d8", '8'}, {"d9", '9'},
    };

    UINT modifiers = 0;
    UINT virtual_key = 0;
    std::size_t offset = 0;
    while (offset <= text.size())
    {
        const auto end = text.find('+', offset);
        const auto part = trim(text.substr(offset,
            end == std::string_view::npos ? text.size() - offset : end - offset));
        const auto token = lower_ascii(part);
        if (token == "alt")
        {
            modifiers |= MOD_ALT;
        }
        else if (token == "ctrl" || token == "control")
        {
            modifiers |= MOD_CONTROL;
        }
        else if (token == "shift")
        {
            modifiers |= MOD_SHIFT;
        }
        else if (token == "win" || token == "windows")
        {
            modifiers |= MOD_WIN;
        }
        else if (const auto found = named_keys.find(token); found != named_keys.end())
        {
            virtual_key = found->second;
        }
        else if (token.size() == 1 && std::isalnum(static_cast<unsigned char>(token[0])))
        {
            virtual_key = static_cast<UINT>(std::toupper(static_cast<unsigned char>(token[0])));
        }
        else
        {
            unsigned int numeric{};
            const auto parsed = std::from_chars(token.data(), token.data() + token.size(), numeric);
            if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size()
                || numeric == 0)
            {
                throw std::invalid_argument("Invalid hotkey key: " + std::string(part));
            }
            virtual_key = numeric;
        }
        if (end == std::string_view::npos)
        {
            break;
        }
        offset = end + 1;
    }
    if (virtual_key == 0)
    {
        throw std::invalid_argument("A hotkey must include a key.");
    }
    return {modifiers | MOD_NOREPEAT, virtual_key};
}

[[nodiscard]] std::wstring format_windows_error(DWORD error)
{
    wchar_t* message = nullptr;
    const DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM
            | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<wchar_t*>(&message), 0, nullptr);
    std::wstring result = size == 0 || message == nullptr
        ? L"Windows error " + std::to_wstring(error)
        : std::wstring(message, size);
    if (message != nullptr)
    {
        LocalFree(message);
    }
    while (!result.empty() && (result.back() == L'\r' || result.back() == L'\n'))
    {
        result.pop_back();
    }
    return result;
}

struct NativeColorEffect
{
    float values[5][5]{};
};

using SetDesktopColorEffect = BOOL(WINAPI*)(NativeColorEffect*);
using MagnificationInitialize = BOOL(WINAPI*)();
using MagnificationUninitialize = BOOL(WINAPI*)();

[[nodiscard]] NativeColorEffect to_native_matrix(const Matrix5x5& matrix)
{
    NativeColorEffect result{};
    for (std::size_t row = 0; row < 5; ++row)
    {
        for (std::size_t column = 0; column < 5; ++column)
        {
            result.values[row][column] = matrix[row][column];
        }
    }
    return result;
}

[[nodiscard]] std::wstring matrix_effect_name(const ColorEffect& effect)
{
    std::wstring result = utf8_to_wide(effect.name);
    if (!effect.hotkey.empty())
    {
        result += L"\t" + utf8_to_wide(effect.hotkey);
    }
    return result;
}

[[nodiscard]] std::uint64_t executable_hash()
{
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size())
    {
        throw std::runtime_error("Unable to determine the executable path.");
    }
    path.resize(length);
    std::transform(path.begin(), path.end(), path.begin(), [](wchar_t ch)
    {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    std::uint64_t hash = 14695981039346656037ull;
    for (const wchar_t ch : path)
    {
        hash ^= static_cast<std::uint16_t>(ch);
        hash *= 1099511628211ull;
    }
    return hash;
}

class App;

class ApiServer
{
public:
    ApiServer(HWND window, const std::vector<ColorEffect>& effects)
        : window_(window), effects_(effects)
    {
    }

    ApiServer(const ApiServer&) = delete;
    ApiServer& operator=(const ApiServer&) = delete;

    ~ApiServer()
    {
        stop();
    }

    void start(const std::string& uri)
    {
        if (uri.rfind("http://", 0) != 0)
        {
            throw std::invalid_argument("The native API supports HTTP listening prefixes only.");
        }
        const auto authority_start = std::string_view(uri).substr(7);
        const auto authority_end = authority_start.find_first_of("/?#");
        const auto authority = authority_start.substr(0, authority_end);
        const auto colon = authority.rfind(':');
        if (colon == std::string_view::npos || colon == 0 || colon + 1 == authority.size())
        {
            throw std::invalid_argument("ApiListeningUri must contain a host and port.");
        }
        const std::string host(authority.substr(0, colon));
        const std::string port(authority.substr(colon + 1));
        unsigned int port_number{};
        const auto parsed = std::from_chars(port.data(), port.data() + port.size(), port_number);
        if (parsed.ec != std::errc{} || parsed.ptr != port.data() + port.size()
            || port_number == 0 || port_number > 65535)
        {
            throw std::invalid_argument("ApiListeningUri has an invalid port.");
        }

        WSADATA winsock_data{};
        const int startup_result = WSAStartup(MAKEWORD(2, 2), &winsock_data);
        if (startup_result != 0)
        {
            throw std::runtime_error("WSAStartup failed: " + std::to_string(startup_result));
        }
        winsock_started_ = true;

        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        hints.ai_flags = AI_PASSIVE;
        addrinfo* addresses = nullptr;
        const std::string bind_host = host == "+" || host == "*" ? "" :
            (lower_ascii(host) == "localhost" ? "127.0.0.1" : host);
        const int lookup_result = getaddrinfo(bind_host.empty() ? nullptr : bind_host.c_str(),
            port.c_str(), &hints, &addresses);
        if (lookup_result != 0)
        {
            stop();
            throw std::runtime_error("Unable to resolve ApiListeningUri host.");
        }

        SOCKET server = INVALID_SOCKET;
        for (auto* address = addresses; address != nullptr; address = address->ai_next)
        {
            server = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
            if (server == INVALID_SOCKET)
            {
                continue;
            }
            BOOL reuse = TRUE;
            setsockopt(server, SOL_SOCKET, SO_REUSEADDR,
                reinterpret_cast<const char*>(&reuse), sizeof(reuse));
            if (bind(server, address->ai_addr, static_cast<int>(address->ai_addrlen)) == 0
                && listen(server, SOMAXCONN) == 0)
            {
                break;
            }
            closesocket(server);
            server = INVALID_SOCKET;
        }
        freeaddrinfo(addresses);
        if (server == INVALID_SOCKET)
        {
            const int error = WSAGetLastError();
            stop();
            throw std::runtime_error("Unable to listen on ApiListeningUri (Winsock "
                + std::to_string(error) + ").");
        }

        listener_.store(server);
        running_.store(true);
        try
        {
            worker_ = std::thread(&ApiServer::listen_loop, this);
        }
        catch (...)
        {
            stop();
            throw;
        }
    }

    void stop()
    {
        running_.store(false);
        const SOCKET server = listener_.exchange(INVALID_SOCKET);
        if (server != INVALID_SOCKET)
        {
            shutdown(server, SD_BOTH);
            closesocket(server);
        }
        if (worker_.joinable())
        {
            worker_.join();
        }
        if (winsock_started_)
        {
            WSACleanup();
            winsock_started_ = false;
        }
    }

private:
    void listen_loop()
    {
        while (running_.load())
        {
            const SOCKET server = listener_.load();
            if (server == INVALID_SOCKET)
            {
                break;
            }
            fd_set readable{};
            FD_ZERO(&readable);
            FD_SET(server, &readable);
            timeval wait_time{0, 250000};
            const int ready = select(0, &readable, nullptr, nullptr, &wait_time);
            if (ready == 0)
            {
                continue;
            }
            if (ready == SOCKET_ERROR)
            {
                if (!running_.load())
                {
                    break;
                }
                continue;
            }
            const SOCKET client = accept(server, nullptr, nullptr);
            if (client == INVALID_SOCKET)
            {
                if (running_.load())
                {
                    Sleep(50);
                }
                continue;
            }
            DWORD timeout_ms = 2000;
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
            handle_client(client);
            shutdown(client, SD_BOTH);
            closesocket(client);
        }
    }

    void handle_client(SOCKET client)
    {
        std::string request;
        std::array<char, 2048> buffer{};
        std::size_t header_end = std::string::npos;
        std::size_t content_length = 0;
        while (request.size() < 8192)
        {
            const int received = recv(client, buffer.data(), static_cast<int>(buffer.size()), 0);
            if (received <= 0)
            {
                break;
            }
            request.append(buffer.data(), static_cast<std::size_t>(received));
            header_end = request.find("\r\n\r\n");
            if (header_end != std::string::npos)
            {
                std::istringstream headers(request.substr(0, header_end));
                std::string line;
                std::getline(headers, line);
                while (std::getline(headers, line))
                {
                    const auto separator = line.find(':');
                    if (separator != std::string::npos
                        && lower_ascii(trim(std::string_view(line).substr(0, separator))) == "content-length")
                    {
                        const auto value = trim(std::string_view(line).substr(separator + 1));
                        const auto parsed = std::from_chars(value.data(), value.data() + value.size(),
                            content_length);
                        if (parsed.ec != std::errc{} || content_length > 1024)
                        {
                            content_length = 1024;
                        }
                    }
                }
                if (request.size() >= header_end + 4 + content_length)
                {
                    break;
                }
            }
        }

        std::string response_text = "NegativeScreen C++20.";
        if (header_end != std::string::npos)
        {
            const auto request_line_end = request.find("\r\n");
            const std::string_view request_line(request.data(),
                request_line_end == std::string::npos ? request.size() : request_line_end);
            const auto method_end = request_line.find(' ');
            const auto method = request_line.substr(0, method_end);
            if (method == "POST")
            {
                const auto body_start = header_end + 4;
                const auto available = request.size() > body_start ? request.size() - body_start : 0;
                const auto body_length = std::min({content_length, available, std::size_t{1024}});
                const std::string body = request.substr(body_start, body_length);
                response_text = handle_command(body);
            }
        }
        response_text += "\r\n";
        std::ostringstream response;
        response << "HTTP/1.1 200 OK\r\n"
                 << "Content-Type: text/plain; charset=utf-8\r\n"
                 << "Content-Length: " << response_text.size() << "\r\n"
                 << "Connection: close\r\n\r\n"
                 << response_text;
        const std::string bytes = response.str();
        std::size_t sent = 0;
        while (sent < bytes.size())
        {
            const int result = send(client, bytes.data() + sent,
                static_cast<int>(bytes.size() - sent), 0);
            if (result <= 0)
            {
                break;
            }
            sent += static_cast<std::size_t>(result);
        }
    }

    [[nodiscard]] std::string handle_command(const std::string& body) const
    {
        if (body == "TOGGLE")
        {
            PostMessageW(window_, api_toggle_message, 0, 0);
            return "Ok.";
        }
        if (body == "ENABLE")
        {
            PostMessageW(window_, api_enable_message, 0, 0);
            return "Ok.";
        }
        if (body == "DISABLE")
        {
            PostMessageW(window_, api_disable_message, 0, 0);
            return "Ok.";
        }
        constexpr std::string_view set_prefix = "SET ";
        if (body.rfind(set_prefix, 0) == 0)
        {
            const std::string_view name(body.data() + set_prefix.size(), body.size() - set_prefix.size());
            for (std::size_t i = 0; i < effects_.size(); ++i)
            {
                if (effects_[i].name == name)
                {
                    PostMessageW(window_, api_effect_message, static_cast<WPARAM>(i), 0);
                    return "Ok.";
                }
            }
            return "Effect not found.";
        }
        return "Unrecognized command.";
    }

    HWND window_{};
    const std::vector<ColorEffect>& effects_;
    std::atomic<SOCKET> listener_{INVALID_SOCKET};
    std::atomic<bool> running_{false};
    std::thread worker_;
    bool winsock_started_{};
};

class App
{
public:
    App(HINSTANCE instance, Configuration configuration, std::wstring unique_title)
        : instance_(instance),
          configuration_(std::move(configuration)),
          unique_title_(std::move(unique_title))
    {
        const auto initial_name = lower_ascii(configuration_.settings.initial_effect);
        auto selected = std::find_if(configuration_.effects.begin(), configuration_.effects.end(),
            [&initial_name](const ColorEffect& effect)
            {
                return lower_ascii(effect.name) == initial_name;
            });
        if (selected == configuration_.effects.end())
        {
            configuration_.effects.push_back(*negativescreen::find_effect("Simple Inversion"));
            selected = std::prev(configuration_.effects.end());
        }
        current_effect_index_ = static_cast<std::size_t>(
            std::distance(configuration_.effects.begin(), selected));
        current_matrix_ = selected->matrix;
    }

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    ~App()
    {
        shutdown();
    }

    int run()
    {
        register_window_class();
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW, window_class_name, unique_title_.c_str(),
            WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance_, this);
        if (window_ == nullptr)
        {
            throw std::runtime_error("Unable to create the application message window.");
        }
        api_server_ = std::make_unique<ApiServer>(window_, configuration_.effects);

        if (!initialize_magnification())
        {
            return 1;
        }
        create_tray_menu();
        add_tray_icon();
        register_hotkeys();

        if (configuration_.settings.enable_api)
        {
            try
            {
                api_server_->start(configuration_.settings.api_uri);
            }
            catch (const std::exception& error)
            {
                show_balloon(L"Warning", utf8_to_wide(error.what()));
            }
        }
        if (configuration_.settings.active_on_startup)
        {
            enabled_ = true;
            start_transition(identity_matrix(), current_matrix_,
                configuration_.settings.smooth_toggles);
        }

        MSG message{};
        int result = 0;
        while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        shutdown();
        return result < 0 ? 1 : static_cast<int>(message.wParam);
    }

    LRESULT handle_message(UINT message, WPARAM wparam, LPARAM lparam)
    {
        switch (message)
        {
        case tray_message:
            if (lparam == WM_LBUTTONUP)
            {
                toggle();
            }
            else if (lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU)
            {
                show_context_menu();
            }
            return 0;
        case WM_COMMAND:
            handle_menu_command(LOWORD(wparam));
            return 0;
        case WM_HOTKEY:
            handle_hotkey(static_cast<UINT>(wparam));
            return 0;
        case WM_TIMER:
            if (wparam == transition_timer_id)
            {
                apply_next_frame();
            }
            return 0;
        case second_instance_message:
            if (configuration_.settings.active_on_startup)
            {
                set_enabled(true);
            }
            return 0;
        case api_toggle_message:
            toggle();
            return 0;
        case api_enable_message:
            set_enabled(true);
            return 0;
        case api_disable_message:
            set_enabled(false);
            return 0;
        case api_effect_message:
            select_effect(static_cast<std::size_t>(wparam));
            return 0;
        case WM_CLOSE:
            shutdown();
            DestroyWindow(window_);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window_, message, wparam, lparam);
        }
    }

private:
    static Matrix5x5 identity_matrix()
    {
        return {{{{1, 0, 0, 0, 0}},
            {{0, 1, 0, 0, 0}},
            {{0, 0, 1, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{0, 0, 0, 0, 1}}}};
    }

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
    {
        App* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE)
        {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
            app = static_cast<App*>(create->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
            app->window_ = window;
        }
        return app == nullptr
            ? DefWindowProcW(window, message, wparam, lparam)
            : app->handle_message(message, wparam, lparam);
    }

    void register_window_class()
    {
        WNDCLASSEXW window_class{};
        window_class.cbSize = sizeof(window_class);
        window_class.lpfnWndProc = window_proc;
        window_class.hInstance = instance_;
        window_class.lpszClassName = window_class_name;
        window_class.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (RegisterClassExW(&window_class) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            throw std::runtime_error("Unable to register the application window class.");
        }
    }

    bool initialize_magnification()
    {
        magnification_module_ = LoadLibraryW(L"Magnification.dll");
        if (magnification_module_ == nullptr)
        {
            show_error(L"Unable to load Magnification.dll.");
            return false;
        }
        mag_initialize_ = reinterpret_cast<MagnificationInitialize>(
            GetProcAddress(magnification_module_, "MagInitialize"));
        mag_uninitialize_ = reinterpret_cast<MagnificationUninitialize>(
            GetProcAddress(magnification_module_, "MagUninitialize"));
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        set_color_effect_ = reinterpret_cast<SetDesktopColorEffect>(
            GetProcAddress(user32, "SetMagnificationDesktopColorEffect"));
        if (mag_initialize_ == nullptr || mag_uninitialize_ == nullptr || set_color_effect_ == nullptr)
        {
            show_error(L"Windows Magnification color-effect APIs are unavailable.");
            return false;
        }
        if (!mag_initialize_())
        {
            show_error(L"MagInitialize failed: " + format_windows_error(GetLastError()));
            return false;
        }
        magnification_initialized_ = true;
        return true;
    }

    void create_tray_menu()
    {
        context_menu_ = CreatePopupMenu();
        effects_menu_ = CreatePopupMenu();
        if (context_menu_ == nullptr || effects_menu_ == nullptr)
        {
            throw std::runtime_error("Unable to create the system-tray menu.");
        }

        AppendMenuW(context_menu_, MF_STRING, menu_toggle_id, L"&Toggle Inversion");
        AppendMenuW(context_menu_, MF_POPUP, reinterpret_cast<UINT_PTR>(effects_menu_), L"Change &Mode");
        for (std::size_t i = 0; i < configuration_.effects.size(); ++i)
        {
            AppendMenuW(effects_menu_, MF_STRING | MFT_RADIOCHECK,
                menu_effect_id_base + static_cast<UINT>(i),
                matrix_effect_name(configuration_.effects[i]).c_str());
        }
        AppendMenuW(context_menu_, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(context_menu_, MF_STRING, menu_edit_config_id, L"Edit &Configuration");
        AppendMenuW(context_menu_, MF_STRING, menu_about_id, L"&About");
        AppendMenuW(context_menu_, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(context_menu_, MF_STRING, menu_exit_id, L"E&xit");
        CheckMenuRadioItem(effects_menu_, menu_effect_id_base,
            menu_effect_id_base + static_cast<UINT>(configuration_.effects.size() - 1),
            menu_effect_id_base + static_cast<UINT>(current_effect_index_), MF_BYCOMMAND);
    }

    void add_tray_icon()
    {
        tray_data_ = {};
        tray_data_.cbSize = sizeof(tray_data_);
        tray_data_.hWnd = window_;
        tray_data_.uID = 1;
        tray_data_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        tray_data_.uCallbackMessage = tray_message;
        tray_data_.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        lstrcpynW(tray_data_.szTip, L"NegativeScreen", static_cast<int>(std::size(tray_data_.szTip)));
        if (!Shell_NotifyIconW(NIM_ADD, &tray_data_))
        {
            show_error(L"Unable to add the NegativeScreen tray icon.");
            throw std::runtime_error("Shell_NotifyIcon failed.");
        }
        tray_icon_added_ = true;
    }

    void register_hotkeys()
    {
        std::string failures;
        const auto register_one = [this, &failures](UINT id, const std::string& text)
        {
            try
            {
                const auto hotkey = parse_hotkey(text);
                if (RegisterHotKey(window_, static_cast<int>(id), hotkey.modifiers, hotkey.virtual_key))
                {
                    registered_hotkeys_.push_back(id);
                }
                else
                {
                    failures += "\n - " + text + ": " + wide_to_utf8(format_windows_error(GetLastError()));
                }
            }
            catch (const std::exception& error)
            {
                failures += "\n - " + text + ": " + error.what();
            }
        };

        register_one(hotkey_toggle_id, configuration_.settings.toggle_hotkey);
        register_one(hotkey_exit_id, configuration_.settings.exit_hotkey);
        for (std::size_t i = 0; i < configuration_.effects.size(); ++i)
        {
            if (!configuration_.effects[i].hotkey.empty())
            {
                register_one(hotkey_effect_id_base + static_cast<UINT>(i),
                    configuration_.effects[i].hotkey);
            }
        }
        if (!failures.empty())
        {
            show_balloon(L"Warning", L"Unable to register one or more hotkeys:" + utf8_to_wide(failures));
        }
    }

    void unregister_hotkeys()
    {
        for (const UINT id : registered_hotkeys_)
        {
            UnregisterHotKey(window_, static_cast<int>(id));
        }
        registered_hotkeys_.clear();
    }

    void show_context_menu()
    {
        POINT cursor{};
        GetCursorPos(&cursor);
        SetForegroundWindow(window_);
        TrackPopupMenu(context_menu_, TPM_RIGHTBUTTON, cursor.x, cursor.y, 0, window_, nullptr);
        PostMessageW(window_, WM_NULL, 0, 0);
    }

    void handle_menu_command(UINT command)
    {
        if (command == menu_toggle_id)
        {
            toggle();
        }
        else if (command == menu_edit_config_id)
        {
            edit_configuration();
        }
        else if (command == menu_about_id)
        {
            MessageBoxW(window_,
                L"NegativeScreen C++20\n\nA native port of the NegativeScreen color-effect utility.\n"
                L"Copyright 2011-2017 Melvyn Laïly.\n"
                L"Distributed under the GNU GPL version 3 or later.",
                L"About NegativeScreen", MB_OK | MB_ICONINFORMATION);
        }
        else if (command == menu_exit_id)
        {
            PostMessageW(window_, WM_CLOSE, 0, 0);
        }
        else if (command >= menu_effect_id_base
            && command < menu_effect_id_base + configuration_.effects.size())
        {
            select_effect(command - menu_effect_id_base);
        }
    }

    void handle_hotkey(UINT id)
    {
        if (id == hotkey_exit_id)
        {
            PostMessageW(window_, WM_CLOSE, 0, 0);
        }
        else if (id == hotkey_toggle_id)
        {
            toggle();
        }
        else if (id >= hotkey_effect_id_base
            && id < hotkey_effect_id_base + configuration_.effects.size())
        {
            select_effect(id - hotkey_effect_id_base);
        }
    }

    void toggle()
    {
        set_enabled(!enabled_);
    }

    void set_enabled(bool enabled)
    {
        if (enabled_ == enabled)
        {
            return;
        }
        enabled_ = enabled;
        if (enabled_)
        {
            start_transition(identity_matrix(), current_matrix_,
                configuration_.settings.smooth_toggles);
        }
        else
        {
            start_transition(applied_matrix_, identity_matrix(),
                configuration_.settings.smooth_toggles);
        }
    }

    void select_effect(std::size_t index)
    {
        if (index >= configuration_.effects.size())
        {
            return;
        }
        current_effect_index_ = index;
        current_matrix_ = configuration_.effects[index].matrix;
        CheckMenuRadioItem(effects_menu_, menu_effect_id_base,
            menu_effect_id_base + static_cast<UINT>(configuration_.effects.size() - 1),
            menu_effect_id_base + static_cast<UINT>(index), MF_BYCOMMAND);
        if (enabled_)
        {
            start_transition(applied_matrix_, current_matrix_,
                configuration_.settings.smooth_transitions);
        }
    }

    void start_transition(const Matrix5x5& from, const Matrix5x5& to, bool smooth)
    {
        if (window_ != nullptr)
        {
            KillTimer(window_, transition_timer_id);
        }
        transition_frames_.clear();
        transition_index_ = 0;
        if (smooth)
        {
            transition_frames_ = negativescreen::interpolate(from, to);
        }
        else
        {
            transition_frames_.push_back(to);
        }
        if (transition_frames_.size() == 1)
        {
            apply_frame(transition_frames_.front());
        }
        else
        {
            SetTimer(window_, transition_timer_id, 15, nullptr);
        }
    }

    void apply_next_frame()
    {
        if (transition_index_ >= transition_frames_.size())
        {
            KillTimer(window_, transition_timer_id);
            transition_frames_.clear();
            return;
        }
        apply_frame(transition_frames_[transition_index_++]);
        if (transition_index_ >= transition_frames_.size())
        {
            KillTimer(window_, transition_timer_id);
            transition_frames_.clear();
        }
    }

    bool apply_native(const Matrix5x5& matrix)
    {
        NativeColorEffect native_matrix = to_native_matrix(matrix);
        SetLastError(ERROR_SUCCESS);
        if (!set_color_effect_(&native_matrix))
        {
            show_balloon(L"Warning", L"Unable to apply the selected color effect: "
                + format_windows_error(GetLastError()));
            return false;
        }
        return true;
    }

    void apply_frame(const Matrix5x5& matrix)
    {
        if (!apply_native(matrix))
        {
            enabled_ = false;
            transition_frames_.clear();
            KillTimer(window_, transition_timer_id);
            return;
        }
        applied_matrix_ = matrix;
    }

    void show_balloon(const std::wstring& title, const std::wstring& message)
    {
        if (!tray_icon_added_)
        {
            MessageBoxW(window_, message.c_str(), title.c_str(), MB_OK | MB_ICONWARNING);
            return;
        }
        tray_data_.uFlags = NIF_INFO;
        lstrcpynW(tray_data_.szInfoTitle, title.c_str(),
            static_cast<int>(std::size(tray_data_.szInfoTitle)));
        lstrcpynW(tray_data_.szInfo, message.c_str(),
            static_cast<int>(std::size(tray_data_.szInfo)));
        tray_data_.dwInfoFlags = NIIF_WARNING;
        tray_data_.uTimeout = 4000;
        Shell_NotifyIconW(NIM_MODIFY, &tray_data_);
        tray_data_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    }

    void show_error(const std::wstring& message)
    {
        MessageBoxW(window_, message.c_str(), L"NegativeScreen", MB_OK | MB_ICONERROR);
    }

    void edit_configuration()
    {
        fs::path path = configuration_.source_path;
        if (path.empty())
        {
            path = configuration_.executable_config_path;
        }
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        bool writable = !error;
        if (writable && !fs::exists(path))
        {
            std::ofstream output(path, std::ios::binary);
            if (!output)
            {
                writable = false;
            }
            else
            {
                output << default_configuration();
                output.close();
            }
        }
        else if (writable)
        {
            std::ofstream probe(path, std::ios::binary | std::ios::app);
            writable = static_cast<bool>(probe);
        }
        if (!writable)
        {
            path = configuration_.appdata_config_path;
            error.clear();
            fs::create_directories(path.parent_path(), error);
            if (error)
            {
                show_error(L"Unable to create the configuration directory.");
                return;
            }
            if (!fs::exists(path))
            {
                std::ofstream fallback(path, std::ios::binary);
                if (!fallback)
                {
                    show_error(L"Unable to create the configuration file.");
                    return;
                }
                fallback << default_configuration();
            }
        }
        const HINSTANCE result = ShellExecuteW(window_, L"open", L"notepad.exe",
            (L"\"" + path.wstring() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) <= 32)
        {
            show_error(L"Unable to open the configuration file in Notepad.");
        }
    }

    void shutdown()
    {
        if (shutting_down_)
        {
            return;
        }
        shutting_down_ = true;
        if (window_ != nullptr)
        {
            KillTimer(window_, transition_timer_id);
        }
        if (api_server_)
        {
            api_server_->stop();
            api_server_.reset();
        }
        unregister_hotkeys();
        if (magnification_initialized_)
        {
            apply_native(identity_matrix());
            mag_uninitialize_();
            magnification_initialized_ = false;
        }
        if (tray_icon_added_)
        {
            Shell_NotifyIconW(NIM_DELETE, &tray_data_);
            tray_icon_added_ = false;
        }
        if (context_menu_ != nullptr)
        {
            DestroyMenu(context_menu_);
            context_menu_ = nullptr;
            effects_menu_ = nullptr;
        }
        else if (effects_menu_ != nullptr)
        {
            DestroyMenu(effects_menu_);
            effects_menu_ = nullptr;
        }
        if (magnification_module_ != nullptr)
        {
            FreeLibrary(magnification_module_);
            magnification_module_ = nullptr;
        }
    }

    HINSTANCE instance_{};
    Configuration configuration_;
    std::wstring unique_title_;
    HWND window_{};
    HMENU context_menu_{};
    HMENU effects_menu_{};
    NOTIFYICONDATAW tray_data_{};
    HMODULE magnification_module_{};
    SetDesktopColorEffect set_color_effect_{};
    MagnificationInitialize mag_initialize_{};
    MagnificationUninitialize mag_uninitialize_{};
    std::unique_ptr<ApiServer> api_server_;
    std::vector<UINT> registered_hotkeys_;
    std::vector<Matrix5x5> transition_frames_;
    Matrix5x5 current_matrix_{};
    Matrix5x5 applied_matrix_{identity_matrix()};
    std::size_t current_effect_index_{};
    std::size_t transition_index_{};
    bool magnification_initialized_{};
    bool tray_icon_added_{};
    bool enabled_{};
    bool shutting_down_{};
};

[[nodiscard]] std::wstring unique_window_title()
{
    std::wostringstream title;
    title << L"NegativeScreen-" << std::hex << executable_hash();
    return title.str();
}
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int)
{
    SetProcessDPIAware();
    HANDLE instance_mutex = nullptr;
    try
    {
        Configuration configuration = load_configuration();
        if (configuration.settings.show_aero_warning)
        {
            BOOL composition_enabled = FALSE;
            if (SUCCEEDED(DwmIsCompositionEnabled(&composition_enabled)) && !composition_enabled)
            {
                const int answer = MessageBoxW(nullptr,
                    L"Windows desktop composition (Aero) should be enabled for this program to work properly.",
                    L"NegativeScreen warning", MB_OKCANCEL | MB_ICONINFORMATION);
                if (answer != IDOK)
                {
                    return 0;
                }
            }
        }

        const std::wstring title = unique_window_title();
        const std::wstring mutex_name = L"Local\\NegativeScreen-" + title.substr(title.find(L'-') + 1);
        instance_mutex = CreateMutexW(nullptr, TRUE, mutex_name.c_str());
        if (instance_mutex == nullptr)
        {
            throw std::runtime_error("Unable to create the single-instance mutex.");
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS)
        {
            for (int attempt = 0; attempt < 10; ++attempt)
            {
                const HWND existing = FindWindowW(window_class_name, title.c_str());
                if (existing != nullptr)
                {
                    PostMessageW(existing, second_instance_message, 0, 0);
                    break;
                }
                Sleep(50);
            }
            CloseHandle(instance_mutex);
            return 0;
        }

        App app(instance, std::move(configuration), title);
        const int result = app.run();
        ReleaseMutex(instance_mutex);
        CloseHandle(instance_mutex);
        return result;
    }
    catch (const std::exception& error)
    {
        const std::wstring message = utf8_to_wide(error.what());
        MessageBoxW(nullptr, message.c_str(), L"NegativeScreen error", MB_OK | MB_ICONERROR);
        if (instance_mutex != nullptr)
        {
            ReleaseMutex(instance_mutex);
            CloseHandle(instance_mutex);
        }
        return 1;
    }
}
