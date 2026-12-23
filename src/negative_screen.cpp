// SPDX-License-Identifier: GPL-3.0-or-later
// Port of NegativeScreen color-effect functionality.
// Copyright 2011-2017 Melvyn Laïly; https://zerowidthjoiner.net

#include "negative_screen/negative_screen.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace negativescreen
{
namespace
{
constexpr Matrix5x5 identity{{
    {{1, 0, 0, 0, 0}},
    {{0, 1, 0, 0, 0}},
    {{0, 0, 1, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{0, 0, 0, 0, 1}},
}};

constexpr Matrix5x5 negative{{
    {{-1, 0, 0, 0, 0}},
    {{0, -1, 0, 0, 0}},
    {{0, 0, -1, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{1, 1, 1, 0, 1}},
}};

constexpr Matrix5x5 grayscale{{
    {{0.3f, 0.3f, 0.3f, 0, 0}},
    {{0.6f, 0.6f, 0.6f, 0, 0}},
    {{0.1f, 0.1f, 0.1f, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{0, 0, 0, 0, 1}},
}};

constexpr Matrix5x5 sepia{{
    {{0.393f, 0.349f, 0.272f, 0, 0}},
    {{0.769f, 0.686f, 0.534f, 0, 0}},
    {{0.189f, 0.168f, 0.131f, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{0, 0, 0, 0, 1}},
}};

constexpr Matrix5x5 red_filter{{
    {{1, 0, 0, 0, 0}},
    {{0, 0, 0, 0, 0}},
    {{0, 0, 0, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{0, 0, 0, 0, 1}},
}};

constexpr Matrix5x5 hue_shift_180{{
    {{-0.3333333f, 0.6666667f, 0.6666667f, 0, 0}},
    {{0.6666667f, -0.3333333f, 0.6666667f, 0, 0}},
    {{0.6666667f, 0.6666667f, -0.3333333f, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{0, 0, 0, 0, 1}},
}};

constexpr Matrix5x5 smart_inversion_alt_1{{
    {{1, -1, -1, 0, 0}},
    {{-1, 1, -1, 0, 0}},
    {{-1, -1, 1, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{1, 1, 1, 0, 1}},
}};

constexpr Matrix5x5 smart_inversion_alt_2{{
    {{0.39f, -0.62f, -0.62f, 0, 0}},
    {{-1.21f, -0.22f, -1.22f, 0, 0}},
    {{-0.16f, -0.16f, 0.84f, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{1, 1, 1, 0, 1}},
}};

constexpr Matrix5x5 smart_inversion_alt_3{{
    {{1.089508f, -0.9326327f, -0.932633042f, 0, 0}},
    {{-1.81771779f, 0.1683074f, -1.84169245f, 0, 0}},
    {{-0.244589478f, -0.247815639f, 1.7621845f, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{1, 1, 1, 0, 1}},
}};

constexpr Matrix5x5 smart_inversion_alt_4{{
    {{0.50f, -0.78f, -0.78f, 0, 0}},
    {{-0.56f, 0.72f, -0.56f, 0, 0}},
    {{-0.94f, -0.94f, 0.34f, 0, 0}},
    {{0, 0, 0, 1, 0}},
    {{1, 1, 1, 0, 1}},
}};

[[nodiscard]] std::string_view trim(std::string_view value)
{
    constexpr std::string_view whitespace = " \t\n\r\f\v";
    const auto first = value.find_first_not_of(whitespace);
    if (first == std::string_view::npos)
    {
        return {};
    }
    return value.substr(first, value.find_last_not_of(whitespace) - first + 1);
}

[[nodiscard]] float parse_float(std::string_view token)
{
    token = trim(token);
    std::istringstream input{std::string(token)};
    input.imbue(std::locale::classic());

    float value{};
    if (!(input >> value))
    {
        throw std::invalid_argument("Invalid matrix number: " + std::string(token));
    }
    input >> std::ws;
    if (!input.eof() || !std::isfinite(value))
    {
        throw std::invalid_argument("Invalid matrix number: " + std::string(token));
    }
    return value;
}

[[nodiscard]] std::string_view without_comment(std::string_view line)
{
    bool inside_quotes = false;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        if (line[i] == '"')
        {
            if (inside_quotes && i + 1 < line.size() && line[i + 1] == '"')
            {
                ++i;
                continue;
            }
            inside_quotes = !inside_quotes;
        }
        else if (line[i] == '#' && !inside_quotes)
        {
            return line.substr(0, i);
        }
    }
    return line;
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
}

const std::vector<ColorEffect>& builtin_effects()
{
    static const Matrix5x5 negative_grayscale = multiply(negative, grayscale);
    static const Matrix5x5 red_grayscale = multiply(grayscale, red_filter);
    static const Matrix5x5 negative_red = multiply(negative_grayscale, red_filter);
    static const Matrix5x5 negative_sepia = multiply(negative, sepia);
    static const Matrix5x5 smart_inversion = multiply(negative, hue_shift_180);

    static const std::vector<ColorEffect> effects{
        {"Simple Inversion", negative, "win+alt+F1"},
        {"Smart Inversion", smart_inversion, "win+alt+F2"},
        {"Smart Inversion Alt 1", smart_inversion_alt_1, "win+alt+F3"},
        {"Smart Inversion Alt 2", smart_inversion_alt_2, "win+alt+F4"},
        {"Smart Inversion Alt 3", smart_inversion_alt_3, "win+alt+F5"},
        {"Smart Inversion Alt 4", smart_inversion_alt_4, "win+alt+F6"},
        {"Negative Sepia", negative_sepia, "win+alt+F7"},
        {"Negative Grayscale", negative_grayscale, "win+alt+F8"},
        {"Negative Red", negative_red, "win+alt+F9"},
        {"Red", red_grayscale, "win+alt+F10"},
        {"Grayscale", grayscale, "win+alt+F11"},
        {"Color blindness simulation: Protanopia (Red-Green Color Blindness)", {{
            {{0.567f, 0.558f, 0, 0, 0}},
            {{0.433f, 0.442f, 0.242f, 0, 0}},
            {{0, 0, 0.758f, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{0, 0, 0, 0, 1}},
        }}, ""},
        {"Color blindness simulation: Protanomaly (red-weak)", {{
            {{0.817f, 0.333f, 0, 0, 0}},
            {{0.183f, 0.667f, 0.125f, 0, 0}},
            {{0, 0, 0.875f, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{0, 0, 0, 0, 1}},
        }}, ""},
        {"Color blindness simulation: Deuteranopia (green-blind)", {{
            {{0.625f, 0.7f, 0, 0, 0}},
            {{0.375f, 0.3f, 0.3f, 0, 0}},
            {{0, 0, 0.7f, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{0, 0, 0, 0, 1}},
        }}, ""},
        {"Color blindness simulation: Deuteranomaly (green-weak)", {{
            {{0.8f, 0.258f, 0, 0, 0}},
            {{0.2f, 0.742f, 0.142f, 0, 0}},
            {{0, 0, 0.858f, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{0, 0, 0, 0, 1}},
        }}, ""},
        {"Color blindness simulation: Tritanopia (Blue-Yellow Color Blindness - rare)", {{
            {{0.95f, 0, 0, 0, 0}},
            {{0.05f, 0.433f, 0.475f, 0, 0}},
            {{0, 0.567f, 0.525f, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{0, 0, 0, 0, 1}},
        }}, ""},
        {"Color blindness simulation: Tritanomaly (blue-yellow weak)", {{
            {{0.967f, 0, 0, 0, 0}},
            {{0.033f, 0.733f, 0.183f, 0, 0}},
            {{0, 0.267f, 0.817f, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{0, 0, 0, 0, 1}},
        }}, ""},
        {"Color blindness simulation: Achromatopsia (Total color blindness)", {{
            {{0.299f, 0.299f, 0.299f, 0, 0}},
            {{0.587f, 0.587f, 0.587f, 0, 0}},
            {{0.114f, 0.114f, 0.114f, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{0, 0, 0, 0, 1}},
        }}, ""},
        {"Color blindness simulation: Achromatomaly (Total color weakness)", {{
            {{0.618f, 0.163f, 0.163f, 0, 0}},
            {{0.32f, 0.775f, 0.32f, 0, 0}},
            {{0.062f, 0.062f, 0.516f, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{0, 0, 0, 0, 1}},
        }}, ""},
        {"Binary (Black and white)", {{
            {{127, 127, 127, 0, 0}},
            {{127, 127, 127, 0, 0}},
            {{127, 127, 127, 0, 0}},
            {{0, 0, 0, 1, 0}},
            {{-180, -180, -180, 0, 1}},
        }}, ""},
    };
    return effects;
}

std::optional<ColorEffect> find_effect(std::string_view name)
{
    const auto requested = lower_ascii(trim(name));
    const auto& effects = builtin_effects();
    const auto found = std::find_if(effects.begin(), effects.end(), [&requested](const ColorEffect& effect)
    {
        return lower_ascii(effect.name) == requested;
    });
    if (found == effects.end())
    {
        return std::nullopt;
    }
    return *found;
}

void validate_matrix(const Matrix5x5& matrix)
{
    for (const auto& row : matrix)
    {
        for (const float value : row)
        {
            if (!std::isfinite(value))
            {
                throw std::invalid_argument("Color matrix coefficients must be finite.");
            }
        }
    }
}

Matrix5x5 multiply(const Matrix5x5& left, const Matrix5x5& right)
{
    validate_matrix(left);
    validate_matrix(right);
    Matrix5x5 result{};
    for (std::size_t row = 0; row < 5; ++row)
    {
        for (std::size_t column = 0; column < 5; ++column)
        {
            for (std::size_t inner = 0; inner < 5; ++inner)
            {
                const float product = left[row][inner] * right[inner][column];
                const float sum = result[row][column] + product;
                if (!std::isfinite(product) || !std::isfinite(sum))
                {
                    throw std::overflow_error(
                        "Color matrix multiplication exceeds the finite float range.");
                }
                result[row][column] = sum;
            }
        }
    }
    return result;
}

std::array<float, 4> apply(const Matrix5x5& matrix, const std::array<float, 4>& rgba)
{
    validate_matrix(matrix);
    for (const float component : rgba)
    {
        if (!std::isfinite(component))
        {
            throw std::invalid_argument("Color components must be finite.");
        }
    }

    const std::array<float, 5> input{rgba[0], rgba[1], rgba[2], rgba[3], 1.0f};
    std::array<float, 4> output{};
    for (std::size_t column = 0; column < output.size(); ++column)
    {
        for (std::size_t row = 0; row < input.size(); ++row)
        {
            const float product = input[row] * matrix[row][column];
            const float sum = output[column] + product;
            if (!std::isfinite(product) || !std::isfinite(sum))
            {
                throw std::overflow_error("Color transformation exceeds the finite float range.");
            }
            output[column] = sum;
        }
    }
    return output;
}

std::vector<Matrix5x5> interpolate(const Matrix5x5& from, const Matrix5x5& to, std::size_t steps)
{
    if (steps == 0)
    {
        throw std::invalid_argument("Interpolation requires at least one step.");
    }
    validate_matrix(from);
    validate_matrix(to);

    std::vector<Matrix5x5> frames;
    frames.reserve(steps);
    for (std::size_t step = 1; step <= steps; ++step)
    {
        Matrix5x5 frame{};
        const double amount = static_cast<double>(step) / static_cast<double>(steps);
        for (std::size_t row = 0; row < 5; ++row)
        {
            for (std::size_t column = 0; column < 5; ++column)
            {
                const double value = static_cast<double>(from[row][column])
                    + amount * (static_cast<double>(to[row][column]) - from[row][column]);
                frame[row][column] = step == steps
                    ? to[row][column]
                    : static_cast<float>(value);
            }
        }
        frames.push_back(frame);
    }
    return frames;
}

Matrix5x5 parse_matrix(std::string_view text)
{
    Matrix5x5 matrix{};
    std::size_t row = 0;
    std::size_t position = 0;
    while (true)
    {
        while (position < text.size()
            && std::isspace(static_cast<unsigned char>(text[position])) != 0)
        {
            ++position;
        }
        if (position == text.size())
        {
            break;
        }
        if (text[position] != '{')
        {
            throw std::invalid_argument("Unexpected text outside a color matrix row.");
        }
        const auto end = text.find('}', position + 1);
        if (end == std::string_view::npos)
        {
            throw std::invalid_argument("A matrix row is missing its closing brace.");
        }
        if (row >= matrix.size())
        {
            throw std::invalid_argument("A color matrix must have exactly 5 rows.");
        }

        auto values = text.substr(position + 1, end - position - 1);
        for (std::size_t column = 0; column < matrix[row].size(); ++column)
        {
            const auto comma = values.find(',');
            if ((column < matrix[row].size() - 1 && comma == std::string_view::npos)
                || (column == matrix[row].size() - 1 && comma != std::string_view::npos))
            {
                throw std::invalid_argument("Each color matrix row must have exactly 5 columns.");
            }

            const auto token = values.substr(0, comma);
            matrix[row][column] = parse_float(token);
            if (comma == std::string_view::npos)
            {
                values = {};
            }
            else
            {
                values.remove_prefix(comma + 1);
            }
        }

        if (!trim(values).empty())
        {
            throw std::invalid_argument("Each color matrix row must have exactly 5 columns.");
        }
        ++row;
        position = end + 1;
    }

    if (row != matrix.size())
    {
        throw std::invalid_argument("A color matrix must have exactly 5 rows.");
    }
    return matrix;
}

std::vector<ColorEffect> parse_custom_effects(std::string_view configuration)
{
    struct PendingEffect
    {
        std::string name;
        std::string hotkey;
        std::string matrix_text;
        std::size_t row_count{};
    };

    std::vector<ColorEffect> effects;
    std::optional<PendingEffect> pending;
    std::size_t offset = 0;
    while (offset <= configuration.size())
    {
        const auto line_end = configuration.find('\n', offset);
        auto line = configuration.substr(
            offset,
            line_end == std::string_view::npos ? configuration.size() - offset : line_end - offset);
        if (!line.empty() && line.back() == '\r')
        {
            line.remove_suffix(1);
        }
        line = trim(without_comment(line));

        if (!line.empty())
        {
            const auto equals = line.find('=');
            if (equals != std::string_view::npos)
            {
                if (pending && pending->row_count > 0 && pending->row_count != 5)
                {
                    static_cast<void>(parse_matrix(pending->matrix_text));
                }

                const auto name = trim(line.substr(0, equals));
                const auto value = trim(line.substr(equals + 1));
                pending = PendingEffect{std::string(name), std::string(value), {}, 0};
                const auto first_row = value.find('{');
                if (first_row != std::string_view::npos)
                {
                    pending->matrix_text = std::string(value.substr(first_row));
                    pending->row_count = static_cast<std::size_t>(
                        std::count(value.begin() + static_cast<std::ptrdiff_t>(first_row), value.end(), '{'));
                    if (pending->row_count >= 5)
                    {
                        effects.push_back({
                            pending->name,
                            parse_matrix(pending->matrix_text),
                            pending->hotkey,
                        });
                        pending.reset();
                    }
                }
            }
            else if (!pending && line.find_first_of("{}") != std::string_view::npos)
            {
                throw std::invalid_argument("A matrix row must follow an effect definition.");
            }
            else if (pending)
            {
                const auto first_row = line.find('{');
                if (first_row != std::string_view::npos)
                {
                    if (first_row != 0)
                    {
                        throw std::invalid_argument("Unexpected text before a color matrix row.");
                    }
                    if (pending->matrix_text.empty())
                    {
                        pending->matrix_text = std::string(line.substr(first_row));
                    }
                    else
                    {
                        pending->matrix_text += '\n';
                        pending->matrix_text += line;
                    }
                    pending->row_count += static_cast<std::size_t>(
                        std::count(line.begin() + static_cast<std::ptrdiff_t>(first_row), line.end(), '{'));
                    if (pending->row_count >= 5)
                    {
                        effects.push_back({
                            pending->name,
                            parse_matrix(pending->matrix_text),
                            pending->hotkey,
                        });
                        pending.reset();
                    }
                }
            }
        }

        if (line_end == std::string_view::npos)
        {
            break;
        }
        offset = line_end + 1;
    }

    if (pending && pending->row_count > 0)
    {
        static_cast<void>(parse_matrix(pending->matrix_text));
    }
    return effects;
}
}
