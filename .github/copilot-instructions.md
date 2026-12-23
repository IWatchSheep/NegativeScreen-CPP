# Copilot Instructions

## Project overview

This is an unofficial C++20 port of NegativeScreen. `NegativeScreen::Core` contains the portable color-effect and matrix behavior. The Windows-only executable adds the native tray/hotkey/Magnification shell. The CLI exposes the portable core.

Key targets:
- `negative_screen_core` / `NegativeScreen::Core`: matrix math, built-in effects, interpolation, configuration parsing, display controller, and HTTP protocol parser.
- `negative_screen_cli`: list effects and transform a normalized RGBA input.
- `negative_screen`: Windows desktop shell; on non-Windows platforms, a CLI fallback.
- `negative_screen_tests`: offline C++ tests registered with CTest.
- `NEGATIVE_SCREEN_ENABLE_HTTP_API`: build-time opt-in for the Windows HTTP listener; **OFF by default**.

The original author is Melvyn Laïly (copyright 2011-2017); retain GPL-3.0-or-later notices and both root license files. The port does not record a confirmed source commit for its conversion baseline.

## Build and test

The Visual Studio generator is multi-configuration. Select the configuration with `--config` and `-C`; do not rely on `CMAKE_BUILD_TYPE` for that generator.

```powershell
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

CTest runs tests serially by default. Run all offline tests after code changes; do not launch the desktop executable as a test. To explicitly compile the optional API, configure a separate build with:

```powershell
cmake -S . -B build-http -DNEGATIVE_SCREEN_ENABLE_HTTP_API=ON
cmake --build build-http --config Debug
```

The optional listener is disabled unless both the build option and runtime `EnableApi=true` are set. No test should bind a live listener or change desktop colors.

There is no separate formatter or linter target in CMake. `BUILD_TESTING=OFF` disables tests.

## Architecture and data flow

- `include/negative_screen/negative_screen.hpp` / `src/negative_screen.cpp`: public portable API, `Matrix5x5`, 20 built-in effects, matrix operations, parsers.
- `include/negative_screen/display_controller.hpp` / `src/display_controller.cpp`: tracks requested vs applied state, transition frames, failed-apply recovery, and adapter boundary. Use fake `DisplayAdapter` implementations for tests; never call the real Windows adapter in tests.
- `include/negative_screen/http_protocol.hpp` / `src/http_protocol.cpp`: strict bounded request parsing and listener-address validation, with no platform networking dependency.
- `src/windows_app.cpp`: Win32 tray/message/timer shell and native Magnification adapter.
- `src/windows_http_api.cpp`: separately compiled Winsock worker, only with the explicit build option enabled.
- `main.cpp`: CLI; also used as the non-Windows fallback executable source.

`Matrix5x5` is row-major `float`. Core input is RGBA plus an implicit fifth homogeneous component `1.0f`; application uses `output[column] = sum(input[row] * matrix[row][column])`. Preserve this convention and all original built-in coefficient values.

Matrix coefficients and core color values must be finite representable floats. CLI RGBA values must be finite and in `[0, 1]`; outputs are not clamped. Reject non-finite matrices before they reach a display adapter and report calculation overflow rather than returning infinities.

`DisplayController` tracks the active request separately from the optional successfully applied state, and exposes recovery-required and shutdown state. Interrupted transitions begin at the last accepted matrix. An ordinary disable must not submit identity if this app has never touched the adapter. On application failure or timer setup failure after the adapter has been touched, clear the active request and attempt identity restoration; if timer setup fails before the first adapter call, cancel without changing the external display. A failed restoration blocks non-identity operations until identity succeeds. The tray's Restore Normal Colours command and required Win+Alt+R shortcut force an immediate identity attempt. After shutdown begins, reject activation and ignore tray, hotkey, timer, HTTP, and second-instance commands. Normal shutdown restores identity only if the adapter was touched, before stopping the HTTP worker.

## Windows configuration and isolation

Configuration lookup:
1. `%APPDATA%\NegativeScreen-CPP\negativescreen-cpp.conf`
2. `negativescreen-cpp.conf` beside this executable
3. embedded defaults

Do not read/migrate `%APPDATA%\NegativeScreen\negativescreen.conf` automatically. Original configuration can only be used after the Author explicitly copies it into a port-specific path. `ActiveOnStartup` defaults to `false`; preserve that inactive development default in both settings initialization and `default_configuration()`.

When changing configuration behavior, keep `default_configuration()` and `load_configuration()` consistent. Property-name matching remains lowercase/case-insensitive; preserve existing fallback settings except where the documented inactive default applies.

## HTTP API safety

The listener is opt-in at build time (`NEGATIVE_SCREEN_ENABLE_HTTP_API=OFF` by default) and runtime (`EnableApi=false`). Never permit wildcard or non-loopback binds; resolve hostnames and verify every bound address is IPv4 loopback. Keep the listener off the UI thread.

Require a complete bounded HTTP/1.x `POST /`, exactly one valid `Content-Length`, no transfer-encoding, no `Origin` header, exact command body, and a total request/response deadline. Acknowledge only successful UI-queueing (`202 Accepted`); do not claim the display action completed. Socket waits must be cancellable and shutdown bounded. In the app shutdown path, restore the identity display matrix only if the adapter was previously touched, and do so before joining/stopping the worker.

## Tests and repository conventions

- Use the standalone explicit `require` / `require_near` helpers; report individual test failures instead of aborting at the first one.
- Add focused regressions for parser strictness, numeric boundaries, and state transitions.
- Use only fake display adapters. Avoid real desktop APIs, live HTTP listeners, or screen-color changes in tests.
- Keep Win32/Winsock dependencies out of `negative_screen_core`.
- Preserve `[[nodiscard]]` declarations and public C++20 types.
- Keep MinGW runtime copying in the existing CMake block.
- Document intentional behavioral differences from original NegativeScreen in README/review notes.
