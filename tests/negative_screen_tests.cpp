#include "negative_screen/negative_screen.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

namespace
{
void require(bool condition, const char* message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

void require_near(float actual, float expected, const char* message)
{
    require(std::abs(actual - expected) < 0.0001f, message);
}

void test_builtins_and_color_application()
{
    using namespace negativescreen;
    require(builtin_effects().size() == 20, "Expected every built-in color effect.");
    require(find_effect("sMaRt InVeRsIoN").has_value(), "Effect lookup should ignore case.");
    require(!find_effect("not an effect").has_value(), "Unknown effects should not resolve.");

    const auto negative = find_effect("Simple Inversion");
    require(negative.has_value(), "Simple Inversion should be available.");
    const auto cyan = apply(negative->matrix, {1, 0, 0, 0.5f});
    require_near(cyan[0], 0, "Inversion should invert red.");
    require_near(cyan[1], 1, "Inversion should produce cyan green.");
    require_near(cyan[2], 1, "Inversion should produce cyan blue.");
    require_near(cyan[3], 0.5f, "Inversion should preserve alpha.");

    const auto gray = find_effect("Grayscale");
    const auto gray_red = apply(gray->matrix, {1, 0, 0, 1});
    require_near(gray_red[0], 0.3f, "Grayscale output red should use the source weights.");
    require_near(gray_red[1], 0.3f, "Grayscale output green should use the source weights.");
    require_near(gray_red[2], 0.3f, "Grayscale output blue should use the source weights.");
}

void test_matrix_parser()
{
    using namespace negativescreen;
    const std::string matrix_text =
        "{1, 0, 0, 0, 0}\n"
        "{0, 1, 0, 0, 0}\n"
        "{0, 0, 1, 0, 0}\n"
        "{0, 0, 0, 1, 0}\n"
        "{0.25, 0.5, 0.75, 0, 1}";
    const auto matrix = parse_matrix(matrix_text);
    require_near(matrix[4][2], 0.75f, "Matrix parser should preserve row and column order.");

    bool rejected = false;
    try
    {
        static_cast<void>(parse_matrix("{1, 2, 3, 4}"));
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    require(rejected, "Malformed matrices should fail explicitly.");

    const auto rejects_matrix = [](std::string_view text)
    {
        try
        {
            static_cast<void>(parse_matrix(text));
        }
        catch (const std::invalid_argument&)
        {
            return true;
        }
        return false;
    };
    require(rejects_matrix("unrelated prefix\n" + matrix_text),
        "Matrix parser should reject unrelated text before its rows.");
    require(rejects_matrix(matrix_text + "\nunrelated suffix"),
        "Matrix parser should reject unrelated text after its rows.");
}

void test_custom_effect_parser()
{
    using namespace negativescreen;
    const auto effects = parse_custom_effects(
        "# example custom effect\n"
        "Toggle=win+alt+N\n"
        "Custom Filter=ctrl+shift+F\n"
        "{ 1, 0, 0, 0, 0 }\n"
        "{ 0, 1, 0, 0, 0 }\n"
        "{ 0, 0, 1, 0, 0 }\n"
        "{ 0, 0, 0, 1, 0 }\n"
        "{ 0.1, 0.2, 0.3, 0, 1 }\n"
        "QuotedNote=\"contains # inside quotes\" # trailing comment\n");
    require(effects.size() == 1, "Only matrix definitions should become color effects.");
    require(effects[0].name == "Custom Filter", "Custom effect name should be retained.");
    require(effects[0].hotkey == "ctrl+shift+F", "Custom effect hotkey should be retained.");
    require_near(effects[0].matrix[4][1], 0.2f, "Custom effect matrix should be parsed.");

    bool rejected = false;
    try
    {
        static_cast<void>(parse_custom_effects(
            "Extra Row=ctrl+shift+E\n"
            "{ 1, 0, 0, 0, 0 }\n"
            "{ 0, 1, 0, 0, 0 }\n"
            "{ 0, 0, 1, 0, 0 }\n"
            "{ 0, 0, 0, 1, 0 }\n"
            "{ 0, 0, 0, 0, 1 }\n"
            "{ 9, 8, 7, 6, 5 }\n"));
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    require(rejected, "Custom effect parser should reject a sixth matrix row.");
}

void test_builtin_configuration_round_trip()
{
    using namespace negativescreen;
    std::ostringstream configuration;
    for (const auto& effect : builtin_effects())
    {
        configuration << effect.name << '=' << effect.hotkey << '\n';
        for (const auto& row : effect.matrix)
        {
            configuration << "{ ";
            for (std::size_t column = 0; column < row.size(); ++column)
            {
                if (column != 0)
                {
                    configuration << ", ";
                }
                configuration << row[column];
            }
            configuration << " }\n";
        }
    }

    const auto parsed = parse_custom_effects(configuration.str());
    require(parsed.size() == builtin_effects().size(),
        "Default effect configuration should load every built-in matrix.");
    for (std::size_t effect = 0; effect < parsed.size(); ++effect)
    {
        require(parsed[effect].name == builtin_effects()[effect].name,
            "Effect names should survive configuration round trips.");
        for (std::size_t row = 0; row < 5; ++row)
        {
            for (std::size_t column = 0; column < 5; ++column)
            {
                require_near(parsed[effect].matrix[row][column],
                    builtin_effects()[effect].matrix[row][column],
                    "Effect matrices should survive configuration round trips.");
            }
        }
    }
}

void test_interpolation()
{
    using namespace negativescreen;
    const auto identity = find_effect("Grayscale")->matrix;
    const auto negative = find_effect("Simple Inversion")->matrix;
    const auto frames = interpolate(identity, negative);
    require(frames.size() == 10, "Default interpolation should produce ten frames.");
    require_near(frames.front()[0][0], identity[0][0] + (negative[0][0] - identity[0][0]) / 10,
        "Interpolation should begin one step from the starting matrix.");
    require_near(frames.back()[0][0], negative[0][0], "Interpolation should end at the target matrix.");

    const float max_float = std::numeric_limits<float>::max();
    Matrix5x5 negative_max{};
    Matrix5x5 positive_max{};
    negative_max[0][0] = -max_float;
    positive_max[0][0] = max_float;
    const auto extreme_frames = interpolate(negative_max, positive_max, 2);
    for (const auto& frame : extreme_frames)
    {
        require(std::isfinite(frame[0][0]),
            "Interpolation between opposite maximum floats should remain finite.");
    }
    require(extreme_frames.back()[0][0] == max_float,
        "Interpolation should reach the positive maximum finite float.");
}
}

int main()
{
    try
    {
        test_builtins_and_color_application();
        test_matrix_parser();
        test_custom_effect_parser();
        test_builtin_configuration_round_trip();
        test_interpolation();
        std::cout << "All NegativeScreen core tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Test failure: " << error.what() << '\n';
        return 1;
    }
}
