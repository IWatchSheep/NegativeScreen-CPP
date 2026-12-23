// SPDX-License-Identifier: GPL-3.0-or-later
// Port of NegativeScreen color-effect functionality.
// Copyright 2011-2017 Melvyn Laïly; https://zerowidthjoiner.net

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace negativescreen
{
using Matrix5x5 = std::array<std::array<float, 5>, 5>;

struct ColorEffect
{
    std::string name;
    Matrix5x5 matrix;
    std::string hotkey;
};

[[nodiscard]] const std::vector<ColorEffect>& builtin_effects();
[[nodiscard]] std::optional<ColorEffect> find_effect(std::string_view name);
void validate_matrix(const Matrix5x5& matrix);
[[nodiscard]] Matrix5x5 multiply(const Matrix5x5& left, const Matrix5x5& right);
[[nodiscard]] std::array<float, 4> apply(
    const Matrix5x5& matrix,
    const std::array<float, 4>& rgba);
[[nodiscard]] std::vector<Matrix5x5> interpolate(
    const Matrix5x5& from,
    const Matrix5x5& to,
    std::size_t steps = 10);

[[nodiscard]] Matrix5x5 parse_matrix(std::string_view text);
[[nodiscard]] std::vector<ColorEffect> parse_custom_effects(std::string_view configuration);
}
