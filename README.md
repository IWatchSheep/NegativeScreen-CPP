# NegativeScreen C++20 port

This is an **unofficial C++20 port** of [NegativeScreen](https://github.com/mlaily/NegativeScreen), originally authored by Melvyn Laïly. It is not affiliated with or endorsed by the original author. The conversion and subsequent modifications were assisted by GitHub Copilot; this repository's current review/update date is 2026-12-23.

The port is distributed under **GNU GPL version 3 or (at your option) any later version**, consistent with the original source notices. Copyright 2011-2017 Melvyn Laïly. See both [LICENSE](LICENSE) and [LICENSE.txt](LICENSE.txt); their GPLv3 terms are the same, with differing FSF/GPL URL variants retained.

## Project structure

- `include/negative_screen/negative_screen.hpp` and `src/negative_screen.cpp`: portable matrices, the 20 original built-in effects, strict matrix/custom-effect parsing, color application, and interpolation.
- `include/negative_screen/display_controller.hpp` and `src/display_controller.cpp`: requested/applied display state, transitions, failure recovery, and adapter boundary. Tests use a fake display adapter.
- `include/negative_screen/http_protocol.hpp` and `src/http_protocol.cpp`: bounded HTTP request and loopback-address validation, independently testable without networking.
- `src/windows_app.cpp`: Windows tray shell, hotkeys, Magnification integration, isolated configuration, and transition timer.
- `src/windows_http_api.cpp`: optional Windows HTTP worker, compiled only when explicitly enabled.
- `main.cpp`: CLI for effect listing and normalized RGBA color transformation; also the non-Windows fallback executable source.
- `tests/negative_screen_tests.cpp`: offline unit and regression tests registered with CTest.
- `CMakeLists.txt`: C++20 core, CLI, platform executable, tests, and the opt-in HTTP build option.

The reusable core has no third-party library dependency. The Windows application uses Windows SDK libraries (`shell32`, `dwmapi`, and optionally Winsock); MinGW builds may use compiler runtime DLLs.

## Build and test

The Windows Visual Studio generator is multi-configuration. Select the configuration at build/test time; CTest runs tests serially unless explicitly asked otherwise.

```powershell
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

List effects or transform a normalized color with the CLI:

```powershell
.\build\Debug\negative_screen_cli.exe --list
.\build\Debug\negative_screen_cli.exe --apply "Simple Inversion" 1 0 0
```

CLI RGBA components must be finite values in `[0, 1]`; alpha defaults to `1`. Matrix coefficients may be any finite `float`; they are not clamped. Parsing, multiplication, application, or interpolation rejects malformed/non-finite values and throws if a calculation exceeds the finite `float` result range. Color-effect output may legitimately be outside `[0, 1]`.

## Windows configuration isolation

Configuration lookup is:

1. `%APPDATA%\NegativeScreen-CPP\negativescreen-cpp.conf`
2. `negativescreen-cpp.conf` beside this executable
3. embedded defaults

The port does not read or migrate the original application's `%APPDATA%\NegativeScreen\negativescreen.conf`. To import settings, the Author must explicitly copy/edit the original configuration into one of the port-specific paths. The port's embedded `ActiveOnStartup` default is `false`; explicitly setting it to `true` opts in to startup activation.

## Optional HTTP API

The API is disabled at both build and runtime by default. To compile its Windows listener, explicitly configure with `-DNEGATIVE_SCREEN_ENABLE_HTTP_API=ON`; the default is `OFF`. Even in an enabled build, runtime configuration must set `EnableApi=true`.

The listener only binds a resolved IPv4 loopback address; wildcard and non-loopback hosts are rejected. It accepts a bounded HTTP/1.x `POST /` with one valid `Content-Length` and exact commands `TOGGLE`, `ENABLE`, `DISABLE`, or `SET <effect name>`. It rejects incomplete/malformed/oversized requests, transfer encodings, and requests containing an `Origin` header. A `202 Accepted` response means the command was queued to the UI thread, not that the display operation succeeded. Requests have a two-second overall budget; shutdown cancels the worker within its short polling interval. The API remains unauthenticated and unencrypted, so it must not be exposed through a proxy or other forwarding mechanism.

## Intentional differences from the original application

- This C++20 port adds a portable core, CLI, and non-Windows fallback; the original is a Windows/.NET desktop application.
- Startup activation is inactive by default here (the original default is active).
- Configuration names and AppData directory are port-specific; importing the original configuration is manual and explicit.
- The HTTP listener requires a build-time opt-in as well as `EnableApi=true`, binds loopback only, validates requests strictly, and acknowledges queueing with HTTP 202. The original listener allowed configurable non-local prefixes.
- CLI color inputs are constrained to finite normalized RGBA values. Matrix coefficients remain finite floats without clamping; malformed text and arithmetic overflow fail explicitly.
- The shell defaults to making no display API calls at startup. It restores the identity matrix on shutdown only if it previously made a display call; the Windows API does not provide this port with the prior matrix, so it cannot restore another application's effect.
- An ordinary disable before this app has touched the display does not submit an identity matrix. The tray menu's **Restore Normal Colours** command and **Win+Alt+R** emergency shortcut explicitly submit identity. If identity restoration fails, the applied state is unknown and activation remains blocked until restoration succeeds. The app ignores activation messages after shutdown begins.
- This repository has no automatic updater, installer, or Unreal Engine integration guidance.

## Original source and baseline

The original repository's source notices identify Melvyn Laïly, copyright 2011-2017, and GPL-3.0-or-later. Upstream's latest published release is `Release_2.6.1` (2021-04-10; tag commit `d252909c58cacd7449ee6507a09c69fc680e376f`). The 20 built-in effect definitions correspond to the original 2.6.1 default configuration, but this port does not record its conversion commit or a source checksum; the exact conversion baseline is therefore not proven.
