# Copilot Instructions

## Project overview

This is a C++20 port of NegativeScreen. The shared `NegativeScreen::Core` library defines the portable color-effect model; the Windows executable adds the native tray/hotkey/Magnification shell, and the CLI exposes core operations.

Key targets in `CMakeLists.txt`:
- `negative_screen_core` / alias `NegativeScreen::Core`: portable matrix, built-in effects, interpolation, and custom configuration parsing.
- `negative_screen_cli`: command-line lookup and color application.
- `negative_screen`: on Windows, the native tray application in `src/windows_app.cpp`; on other platforms, a fallback executable built from `main.cpp`.
- `negative_screen_tests`: small executable-based tests registered with CTest.

## Build and test

Configure and build from the repository root:

```powershell
cmake -S . -B build
cmake --build build
```

Run the complete test suite:

```powershell
ctest --test-dir build --output-on-failure
```

CTest defines one test (`negative_screen_tests`). Run only that test with:

```powershell
ctest --test-dir build -R ^negative_screen_tests$ --output-on-failure
```

The test executable may also be run directly:

```powershell
.\build\negative_screen_tests.exe
```

The README documents these CLI checks:

```powershell
.\build\negative_screen_cli.exe --list
.\build\negative_screen_cli.exe --apply "Simple Inversion" 1 0 0
```

There is no separate formatter or linter target in the CMake configuration.

Tests can be disabled with `-DBUILD_TESTING=OFF`.

## Architecture and data flow

`include/negative_screen/negative_screen.hpp` is the public core API and `src/negative_screen.cpp` contains all portable implementation.

- `Matrix5x5` is a 5x5 `float` matrix.
- Core input is RGBA plus an implicit fifth homogeneous value `1.0f`.
- `apply()` transforms the 5-vector using the matrix: `output[column] += input[row] * matrix[row][column]`.
- Built-in effects are created in `builtin_effects()`. Composed effects use `multiply()`.
- `parse_matrix()` and `parse_custom_effects()` validate and convert the original text configuration format.
- `interpolate()` produces frames ending at the target matrix; the caller applies these over time.

`src/windows_app.cpp` owns the Windows-only integration:
- A hidden Win32 message window receives tray, hotkey, timer, second-instance, and HTTP API messages.
- The Magnification API is loaded dynamically and applies the selected matrix system-wide.
- Configuration is loaded before the app starts; transitions are implemented by applying interpolated matrices on a `WM_TIMER`.
- The single-instance mutex activates the existing window when another executable starts.

The HTTP API is an optional plain-text `POST` listener. It accepts `TOGGLE`, `ENABLE`, `DISABLE`, and `SET <effect name>`; it expects `http://` prefixes and is disabled by default.

## Windows configuration conventions

Configuration lookup is:
1. `%APPDATA%\NegativeScreen\negativescreen.conf`
2. `negativescreen.conf` beside the executable
3. the embedded default configuration

The desktop shell also supports editing a configuration file from the tray menu. The custom-effect parser accepts effect names as keys, optional hotkeys as values, comments beginning with `#`, quoted `#` characters, and five brace-delimited matrix rows.

When changing configuration behavior, update both `default_configuration()` and `load_configuration()`, preserving lowercase property lookup and the existing fallback settings.

## Repository-specific conventions

- Keep reusable behavior in `negative_screen_core`; do not add Windows APIs or Winsock dependencies to the core target.
- Keep `Windows`/Win32 code in `src/windows_app.cpp` and guard the Windows executable target with `WIN32`.
- Preserve the public C++20 API and `[[nodiscard]]` declarations in `include/negative_screen/negative_screen.hpp`.
- Matrix operations use row-major `Matrix5x5` storage. Preserve the fifth homogeneous component and existing application convention when modifying `apply()` or parsers.
- Effect names are resolved case-insensitively by `find_effect()`; custom-effect API lookup currently uses exact names.
- Configuration property names are parsed case-insensitively. Matrix text must contain exactly five rows and exactly five comma-separated values per row.
- Tests are a standalone executable with explicit `require`/`require_near` helpers rather than a third-party framework. Add focused functions and invoke them from `main()`.
- MinGW builds copy recognized runtime DLLs beside executables in `CMakeLists.txt`; no additional runtime-copy step should be added outside that existing block.
