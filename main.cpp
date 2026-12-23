// SPDX-License-Identifier: GPL-3.0-or-later

#include "negative_screen/negative_screen.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
void print_usage(const char* executable)
{
    std::cout << "NegativeScreen C++20 color-effect core\n"
              << "Usage:\n"
              << "  " << executable << " --list\n"
              << "  " << executable << " --apply \"Effect name\" R G B [A]\n"
              << "Colors are floating-point values, normally in the range 0..1.\n";
}

float parse_component(const char* text)
{
    char* end = nullptr;
    const float value = std::strtof(text, &end);
    if (end == text || *end != '\0')
    {
        throw std::invalid_argument("Color components must be numbers.");
    }
    if (!std::isfinite(value) || value < 0.0f || value > 1.0f)
    {
        throw std::invalid_argument("Color components must be finite values in the range 0..1.");
    }
    return value;
}
}

int main(int argc, char* argv[])
{
    try
    {
        if (argc == 2 && std::string_view(argv[1]) == "--list")
        {
            for (const auto& effect : negativescreen::builtin_effects())
            {
                std::cout << effect.name;
                if (!effect.hotkey.empty())
                {
                    std::cout << " (" << effect.hotkey << ')';
                }
                std::cout << '\n';
            }
            return 0;
        }

        if ((argc == 6 || argc == 7) && std::string_view(argv[1]) == "--apply")
        {
            const auto effect = negativescreen::find_effect(argv[2]);
            if (!effect)
            {
                throw std::invalid_argument("Unknown color effect: " + std::string(argv[2]));
            }
            const float alpha = argc == 7 ? parse_component(argv[6]) : 1.0f;
            const std::array<float, 4> input{
                parse_component(argv[3]),
                parse_component(argv[4]),
                parse_component(argv[5]),
                alpha,
            };
            const auto result = negativescreen::apply(effect->matrix, input);
            std::cout << std::fixed << std::setprecision(6)
                      << result[0] << ' ' << result[1] << ' '
                      << result[2] << ' ' << result[3] << '\n';
            return 0;
        }

        print_usage(argv[0]);
        return argc == 1 ? 0 : 2;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}