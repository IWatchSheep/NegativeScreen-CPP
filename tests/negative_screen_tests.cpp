// SPDX-License-Identifier: GPL-3.0-or-later

#include "negative_screen/negative_screen.hpp"
#include "negative_screen/display_controller.hpp"
#include "negative_screen/http_protocol.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

namespace
{
class FakeDisplayAdapter final : public negativescreen::DisplayAdapter
{
public:
    [[nodiscard]] bool apply(const negativescreen::Matrix5x5& matrix) noexcept override
    {
        if (call_count < calls.size())
        {
            calls[call_count++] = matrix;
        }
        if (failures_remaining != 0)
        {
            --failures_remaining;
            return false;
        }
        return !always_fail;
    }

    std::array<negativescreen::Matrix5x5, 16> calls{};
    std::size_t call_count{};
    std::size_t failures_remaining{};
    bool always_fail{};
};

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
    const auto matrix = parse_matrix(
        "{1, 0, 0, 0, 0}\n"
        "{0, 1, 0, 0, 0}\n"
        "{0, 0, 1, 0, 0}\n"
        "{0, 0, 0, 1, 0}\n"
        "{0.25, 0.5, 0.75, 0, 1}");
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

    rejected = false;
    try
    {
        static_cast<void>(parse_matrix(
            "{nan, 0, 0, 0, 0}\n"
            "{0, 1, 0, 0, 0}\n"
            "{0, 0, 1, 0, 0}\n"
            "{0, 0, 0, 1, 0}\n"
            "{0, 0, 0, 0, 1}"));
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    require(rejected, "Non-finite matrix coefficients must be rejected.");
}

void test_matrix_parser_rejects_unrelated_text()
{
    using namespace negativescreen;
    bool rejected = false;
    try
    {
        static_cast<void>(parse_matrix(
            "prefix\n"
            "{1, 0, 0, 0, 0}\n"
            "{0, 1, 0, 0, 0}\n"
            "{0, 0, 1, 0, 0}\n"
            "{0, 0, 0, 1, 0}\n"
            "{0, 0, 0, 0, 1}\n"
            "suffix"));
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    require(rejected, "Matrix text outside the five rows must be rejected.");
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
}

void test_custom_effect_parser_rejects_sixth_row()
{
    using namespace negativescreen;
    bool rejected = false;
    try
    {
        static_cast<void>(parse_custom_effects(
            "Too Many Rows=\n"
            "{1, 0, 0, 0, 0}\n"
            "{0, 1, 0, 0, 0}\n"
            "{0, 0, 1, 0, 0}\n"
            "{0, 0, 0, 1, 0}\n"
            "{0, 0, 0, 0, 1}\n"
            "{9, 9, 9, 9, 9}\n"));
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    require(rejected, "A sixth row after a complete matrix must be rejected.");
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
}

void test_interpolation_of_extreme_finite_coefficients()
{
    using namespace negativescreen;
    Matrix5x5 from{};
    Matrix5x5 to{};
    from[0][0] = -std::numeric_limits<float>::max();
    to[0][0] = std::numeric_limits<float>::max();
    const auto frames = interpolate(from, to, 4);
    for (const auto& frame : frames)
    {
        require(std::isfinite(frame[0][0]),
            "Interpolation between finite endpoints must remain finite.");
    }
    require(frames.back()[0][0] == to[0][0],
        "Interpolation must end at the exact target coefficient.");
}

void test_finite_math_rejects_nonfinite_inputs_and_overflow()
{
    using namespace negativescreen;
    const Matrix5x5 identity{{
        {{1, 0, 0, 0, 0}},
        {{0, 1, 0, 0, 0}},
        {{0, 0, 1, 0, 0}},
        {{0, 0, 0, 1, 0}},
        {{0, 0, 0, 0, 1}},
    }};
    bool nonfinite_input_rejected = false;
    try
    {
        static_cast<void>(apply(identity,
            {std::numeric_limits<float>::quiet_NaN(), 0, 0, 1}));
    }
    catch (const std::invalid_argument&)
    {
        nonfinite_input_rejected = true;
    }
    require(nonfinite_input_rejected, "Core color inputs must be finite.");

    Matrix5x5 large_left{};
    Matrix5x5 large_right{};
    large_left[0][0] = std::numeric_limits<float>::max();
    large_right[0][0] = std::numeric_limits<float>::max();
    bool multiplication_overflow_rejected = false;
    try
    {
        static_cast<void>(multiply(large_left, large_right));
    }
    catch (const std::overflow_error&)
    {
        multiplication_overflow_rejected = true;
    }
    require(multiplication_overflow_rejected,
        "Matrix multiplication must report values outside the finite float range.");

    Matrix5x5 large_transform = identity;
    large_transform[4][0] = std::numeric_limits<float>::max();
    bool application_overflow_rejected = false;
    try
    {
        static_cast<void>(apply(large_transform,
            {std::numeric_limits<float>::max(), 0, 0, 0}));
    }
    catch (const std::overflow_error&)
    {
        application_overflow_rejected = true;
    }
    require(application_overflow_rejected,
        "Color application must report values outside the finite float range.");
}

void test_display_controller_tracks_requested_and_applied_state()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);
    const auto effect = find_effect("Simple Inversion")->matrix;

    require(!controller.applied_enabled().has_value(),
        "Display state should start unknown until an adapter accepts a matrix.");
    controller.request(true, effect, 1);
    require(controller.requested_enabled(), "Requested state should update before application.");
    require(!controller.applied_enabled().has_value(),
        "Applied state should remain unknown while a frame is pending.");
    require(controller.apply_next(), "Fake adapter should accept a valid effect.");
    require(controller.applied_enabled() == true,
        "Applied state should update only after the target is accepted.");
    require(!controller.has_pending_frames(), "The completed transition should have no frames.");
}

void test_display_controller_leaves_untouched_display_alone()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);

    controller.request(true, find_effect("Simple Inversion")->matrix, 10);
    require(controller.emergency_restore(), "An untouched transition is safe to cancel.");
    require(adapter.call_count == 0,
        "Cancelling a transition before its first display call must not overwrite external state.");
    require(!controller.has_pending_frames(), "Emergency cancellation must clear pending frames.");
    require(!controller.applied_enabled().has_value(),
        "The applied state remains unknown when cancellation makes no adapter call.");

    require(controller.restore(), "Shutdown is safe when this app never changed the display.");
    require(adapter.call_count == 0,
        "An inactive app must not submit an identity matrix without having changed the display.");
    require(!controller.applied_enabled().has_value(),
        "The external display state remains unknown when the adapter was never called.");
}

void test_disable_does_not_touch_an_unmodified_display()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);

    controller.request(false, find_effect("Simple Inversion")->matrix, 1);
    require(controller.apply_next(), "An inactive disable request should complete.");
    require(adapter.call_count == 0,
        "Disabling an untouched display must not overwrite another application's transformation.");
}

void test_emergency_restore_clears_the_active_request()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);

    controller.request(true, find_effect("Simple Inversion")->matrix, 1);
    require(controller.apply_next(), "The fake adapter should apply the requested effect.");
    require(controller.emergency_restore(), "Emergency identity restoration should succeed.");
    require(!controller.requested_enabled(),
        "Emergency recovery must clear the active request.");
    require(controller.applied_enabled() == false,
        "Successful emergency recovery should report an inactive applied state.");
    require(!controller.recovery_required(),
        "Successful identity restoration should clear recovery-required state.");
}

void test_timer_failure_cancels_an_untouched_request()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);

    controller.request(true, find_effect("Simple Inversion")->matrix, 10);
    require(controller.emergency_restore(),
        "A timer setup failure before the first adapter call should cancel cleanly.");
    require(!controller.requested_enabled(),
        "Timer setup failure must clear the active request.");
    require(adapter.call_count == 0,
        "A failed first timer must not change an untouched display.");
    controller.request(false, find_effect("Simple Inversion")->matrix, 1);
    require(!controller.requested_enabled(),
        "Selecting or disabling after timer failure must not retain an activation request.");

    controller.request(true, find_effect("Simple Inversion")->matrix, 1);
    require(controller.apply_next(), "The fake adapter should apply an effect before timer failure.");
    controller.request(true, find_effect("Grayscale")->matrix, 10);
    require(controller.emergency_restore(),
        "A timer setup failure during an active transformation should restore identity.");
    require(!controller.requested_enabled(),
        "Timer setup failure after an active transformation must clear the request.");
    require(controller.applied_enabled() == false,
        "Successful timer-failure recovery should leave the display inactive.");
}

void test_explicit_emergency_restore_forces_identity()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);

    require(controller.emergency_restore(true),
        "The explicit restore command should submit identity even when untouched.");
    require(adapter.call_count == 1,
        "Explicit emergency restore must immediately call the adapter.");
    require(controller.applied_enabled() == false,
        "Successful explicit restore should report an inactive applied state.");
}

void test_failed_recovery_blocks_activation_until_identity_succeeds()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);
    const auto inversion = find_effect("Simple Inversion")->matrix;
    const auto grayscale = find_effect("Grayscale")->matrix;

    controller.request(true, inversion, 1);
    require(controller.apply_next(), "The fake adapter should apply the initial effect.");
    adapter.always_fail = true;
    require(!controller.emergency_restore(),
        "Persistent identity failures must be reported.");
    require(controller.recovery_required(),
        "Failed identity restoration must require recovery.");
    require(!controller.requested_enabled(),
        "Failed emergency recovery must clear the active request.");
    require(!controller.applied_enabled().has_value(),
        "Failed identity restoration must report the applied display state as unknown.");
    const std::size_t failed_recovery_calls = adapter.call_count;

    adapter.always_fail = false;
    bool activation_blocked = false;
    try
    {
        controller.request(true, grayscale, 1);
    }
    catch (const std::logic_error&)
    {
        activation_blocked = true;
    }
    require(activation_blocked,
        "Activation must be blocked while the display requires identity recovery.");
    require(adapter.call_count == failed_recovery_calls,
        "A blocked activation must not call the display adapter.");

    require(controller.emergency_restore(),
        "A later identity restoration retry should be permitted.");
    require(controller.applied_enabled() == false,
        "Successful retry should resolve the uncertain display state.");
    require(!controller.recovery_required(),
        "A successful restoration retry should clear recovery-required state.");
    controller.request(true, grayscale, 1);
    require(controller.apply_next(),
        "A new explicit activation should work after identity recovery succeeds.");
    require(controller.applied_enabled() == true,
        "The newly requested effect should become active after recovery.");
}

void test_shutdown_blocks_future_activation()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);
    controller.request(true, find_effect("Simple Inversion")->matrix, 10);
    require(controller.restore(), "Shutdown should succeed without touching the display.");
    require(!controller.has_pending_frames(),
        "Shutdown must cancel an in-progress transition.");
    require(!controller.apply_next(),
        "A queued timer callback must not apply a frame after shutdown begins.");

    bool activation_blocked = false;
    try
    {
        controller.request(true, find_effect("Simple Inversion")->matrix, 1);
    }
    catch (const std::logic_error&)
    {
        activation_blocked = true;
    }
    require(activation_blocked,
        "Activation requests must be rejected after shutdown begins.");
    require(controller.shutdown_started(),
        "Restoration should permanently mark the controller as shutting down.");
    require(adapter.call_count == 0,
        "A post-shutdown request must not reach the display adapter.");
}

void test_display_controller_restores_after_apply_failure()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    adapter.failures_remaining = 1;
    DisplayController controller(adapter);
    controller.request(true, find_effect("Simple Inversion")->matrix, 1);

    require(!controller.apply_next(), "A failed display call should report failure.");
    require(!controller.requested_enabled(),
        "Emergency restoration must clear the active request.");
    require(controller.applied_enabled() == false,
        "Successful emergency restoration should record the inactive applied state.");
    require(controller.applied_matrix()[0][0] == 1,
        "Emergency restoration should apply the identity matrix.");
    require(adapter.call_count == 2,
        "A failed effect should be followed immediately by identity restoration.");
}

void test_display_controller_retries_shutdown_restoration()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);
    controller.request(true, find_effect("Simple Inversion")->matrix, 1);
    require(controller.apply_next(), "The fake adapter should apply before shutdown.");

    adapter.failures_remaining = 2;
    require(controller.restore(), "Restoration should retry transient adapter failures.");
    require(adapter.call_count == 4,
        "Restoration should stop after its first successful retry.");
    require(!controller.requested_enabled(), "Shutdown restoration should clear requested state.");
    require(controller.applied_enabled() == false,
        "Successful shutdown restoration should record an inactive display.");

    adapter.always_fail = true;
    require(!controller.restore(), "Persistent adapter failures must be reported.");
    require(!controller.applied_enabled().has_value(),
        "A failed restoration must mark the applied state as unknown.");
}

void test_display_controller_interrupted_transition_uses_applied_frame()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);
    const auto inversion = find_effect("Simple Inversion")->matrix;
    const auto grayscale = find_effect("Grayscale")->matrix;
    controller.request(true, inversion, 2);
    require(controller.apply_next(), "The first transition frame should apply.");
    const Matrix5x5 interrupted_at = controller.applied_matrix();

    controller.request(true, grayscale, 2);
    require(controller.apply_next(), "The replacement transition frame should apply.");
    const float expected = interrupted_at[0][0]
        + (grayscale[0][0] - interrupted_at[0][0]) / 2.0f;
    require_near(controller.applied_matrix()[0][0], expected,
        "An interrupted transition should resume from the last accepted frame.");
    require(controller.apply_next(), "The replacement transition should complete.");
    require(controller.applied_enabled() == true,
        "The final applied state should reflect the latest request.");
}

void test_display_controller_rejects_nonfinite_matrices()
{
    using namespace negativescreen;
    FakeDisplayAdapter adapter;
    DisplayController controller(adapter);
    Matrix5x5 invalid{};
    invalid[3][2] = std::numeric_limits<float>::quiet_NaN();
    bool rejected = false;
    try
    {
        controller.request(true, invalid);
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    require(rejected, "Non-finite matrices must be rejected before reaching the adapter.");
    require(adapter.call_count == 0, "The adapter must not receive an invalid matrix.");
}

void test_http_request_parser()
{
    using namespace negativescreen;
    const auto endpoint = parse_loopback_http_uri("http://localhost:8990/");
    require(endpoint.host == "localhost" && endpoint.port == "8990",
        "A loopback host and valid port should be accepted.");
    require(parse_loopback_http_uri("http://127.0.0.2:8990/").host == "127.0.0.2",
        "Numeric loopback aliases should be accepted.");
    for (const std::string_view uri : {
             "http://+:8990/", "http://*:8990/", "http://0.0.0.0:8990/",
             "http://192.168.1.2:8990/", "https://localhost:8990/",
             "http://user@localhost:8990/", "http://[::1]:8990/"})
    {
        bool rejected = false;
        try
        {
            static_cast<void>(parse_loopback_http_uri(uri));
        }
        catch (const std::invalid_argument&)
        {
            rejected = true;
        }
        require(rejected, "Unsafe or malformed listener addresses must be rejected.");
    }

    const auto complete = parse_http_request(
        "POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 6\r\n\r\nENABLE");
    require(complete.state == HttpParseState::complete,
        "A complete, bounded HTTP request should parse.");
    require(complete.request.method == "POST" && complete.request.target == "/"
            && complete.request.body == "ENABLE",
        "Parsed HTTP request fields should be exact.");
    const auto browser_request = parse_http_request(
        "POST / HTTP/1.1\r\nHost: localhost\r\nOrigin: https://example.test\r\n"
        "Content-Length: 6\r\n\r\nENABLE");
    require(browser_request.state == HttpParseState::complete
            && browser_request.request.has_origin
            && browser_request.request.origin == "https://example.test",
        "Browser Origin headers must remain visible for request rejection.");

    require(parse_http_request("POST / HTTP/1.1\r\nHost:").state
            == HttpParseState::incomplete,
        "Partial headers should remain incomplete until the request deadline.");
    require(parse_http_request(
                "POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 6\r\n\r\nEN")
                .state == HttpParseState::incomplete,
        "A short request body must not be interpreted as a complete command.");
    require(parse_http_request(
                "POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\n"
                "Content-Length: 0\r\n\r\n")
                .state == HttpParseState::bad_request,
        "Duplicate content lengths must be rejected.");
    require(parse_http_request(
                "POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\n"
                "Transfer-Encoding: chunked\r\n\r\n")
                .state == HttpParseState::bad_request,
        "Unsupported transfer encodings must be rejected.");
    require(parse_http_request(
                "POST / HTTP/1.1\r\nHost: localhost\r\nOrigin: https://a.test\r\n"
                "Origin: https://b.test\r\nContent-Length: 0\r\n\r\n")
                .state == HttpParseState::bad_request,
        "Duplicate Origin headers must be rejected.");
    require(parse_http_request(
                "POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 1\r\n\r\nXextra")
                .state == HttpParseState::bad_request,
        "Bytes beyond Content-Length must be rejected.");
    require(parse_http_request(
                "POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 257\r\n\r\n")
                .state == HttpParseState::payload_too_large,
        "Oversized request bodies must be rejected.");
    require(parse_http_request(
                "PO(ST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\n\r\n")
                .state == HttpParseState::bad_request,
        "Invalid HTTP method tokens must be rejected.");
}

void run_test(const char* name, void (*test)(), int& failures)
{
    try
    {
        test();
    }
    catch (const std::exception& error)
    {
        ++failures;
        std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        return;
    }
    std::cout << "PASS " << name << '\n';
}
}

int main()
{
    int failures = 0;
    run_test("builtins and color application", test_builtins_and_color_application, failures);
    run_test("matrix parser", test_matrix_parser, failures);
    run_test("matrix parser rejects unrelated text", test_matrix_parser_rejects_unrelated_text, failures);
    run_test("custom effect parser", test_custom_effect_parser, failures);
    run_test("custom effect parser rejects a sixth row",
        test_custom_effect_parser_rejects_sixth_row, failures);
    run_test("built-in configuration round trip", test_builtin_configuration_round_trip, failures);
    run_test("interpolation", test_interpolation, failures);
    run_test("interpolation of extreme finite coefficients",
        test_interpolation_of_extreme_finite_coefficients, failures);
    run_test("finite math validation and overflow",
        test_finite_math_rejects_nonfinite_inputs_and_overflow, failures);
    run_test("display controller state tracking",
        test_display_controller_tracks_requested_and_applied_state, failures);
    run_test("display controller leaves an untouched display alone",
        test_display_controller_leaves_untouched_display_alone, failures);
    run_test("disable does not touch an unmodified display",
        test_disable_does_not_touch_an_unmodified_display, failures);
    run_test("emergency restoration clears the active request",
        test_emergency_restore_clears_the_active_request, failures);
    run_test("timer failure cancels an untouched request",
        test_timer_failure_cancels_an_untouched_request, failures);
    run_test("explicit emergency restore forces identity",
        test_explicit_emergency_restore_forces_identity, failures);
    run_test("failed recovery blocks activation until restoration succeeds",
        test_failed_recovery_blocks_activation_until_identity_succeeds, failures);
    run_test("shutdown blocks future activation",
        test_shutdown_blocks_future_activation, failures);
    run_test("display controller emergency restoration",
        test_display_controller_restores_after_apply_failure, failures);
    run_test("display controller shutdown restoration retries",
        test_display_controller_retries_shutdown_restoration, failures);
    run_test("display controller interrupted transition",
        test_display_controller_interrupted_transition_uses_applied_frame, failures);
    run_test("display controller rejects non-finite matrices",
        test_display_controller_rejects_nonfinite_matrices, failures);
    run_test("HTTP request parser", test_http_request_parser, failures);
    if (failures != 0)
    {
        std::cerr << failures << " test(s) failed.\n";
        return 1;
    }
    std::cout << "All NegativeScreen core tests passed.\n";
    return 0;
}
