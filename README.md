# NegativeScreen C++20 core

This repository contains a C++20 port of NegativeScreen. The reusable core provides the built-in 5x5 color matrices, custom matrix parsing, color transformation, effect lookup, and smooth matrix interpolation. On Windows, the `negative_screen` application also provides a native system-tray menu, global hotkeys, Windows Magnification API integration, single-instance activation, configuration editing, and the optional HTTP command API.

The desktop shell is Windows-only and cannot run on Meta Quest. For Unreal Engine, use the portable `NegativeScreen::Core` target or add `include/negative_screen/negative_screen.hpp` and `src/negative_screen.cpp` to a module, then apply a matrix in a material/shader to avoid per-pixel CPU work. The optional HTTP listener implements `TOGGLE`, `ENABLE`, `DISABLE`, and `SET <effect name>`; it supports `http://` prefixes (not HTTPS), and defaults to localhost.

## Build and run

```powershell
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

On Windows, run `negative_screen` for the tray application. Use `negative_screen_cli --list` to list effects or transform a normalized color with:

```text
negative_screen_cli --apply "Simple Inversion" 1 0 0
```

Custom effects can be read from configuration text with `parse_custom_effects`. Each definition uses the original format: an effect name followed by `=`, an optional hotkey, and five brace-delimited rows of five comma-separated values.

## Color-effect comparison

The Author reports a Greenshot screenshot comparison of the C++20 built-in effects against NegativeScreen 2.6.1, using the same tested display and `original_pattern.png`. All 20 effects matched 20 of 20 sampled RGB colors each: 400/400 samples, 1,200/1,200 channels, and a maximum difference of zero.

An extended comparison covered 15,735,600 pixels inside the color patches. It found 15,735,456 identical pixels and 144 differences, all attributed to the mouse cursor in the C++ Deuteranopia screenshot; visual inspection confirmed the underlying patch color matched. Both comparison sets contained identical `original_pattern.png` files.

These results apply to the tested display, pattern, and built-in effects. They do not establish equivalence for every possible input color, transition timing, crash recovery, or other Windows application behavior.

## Accepted working version

This tested working version supersedes the earlier application implementation in this repository. Earlier commits remain unchanged in Git history.

This port is based on [mlaily/NegativeScreen](https://github.com/mlaily/NegativeScreen), Copyright 2011-2017 Melvyn Laïly, and is distributed under GPL-3.0-or-later; see [LICENSE.txt](LICENSE.txt).
