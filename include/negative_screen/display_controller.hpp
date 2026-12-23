// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "negative_screen/negative_screen.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace negativescreen
{
class DisplayAdapter
{
public:
    virtual ~DisplayAdapter() = default;
    [[nodiscard]] virtual bool apply(const Matrix5x5& matrix) noexcept = 0;
};

class DisplayController
{
public:
    explicit DisplayController(DisplayAdapter& adapter);

    void request(bool enabled, const Matrix5x5& effect, std::size_t steps = 10);
    [[nodiscard]] bool apply_next();
    [[nodiscard]] bool emergency_restore(bool force = false);
    [[nodiscard]] bool restore();

    [[nodiscard]] bool has_pending_frames() const noexcept;
    [[nodiscard]] bool requested_enabled() const noexcept;
    [[nodiscard]] std::optional<bool> applied_enabled() const noexcept;
    [[nodiscard]] bool recovery_required() const noexcept;
    [[nodiscard]] bool shutdown_started() const noexcept;
    [[nodiscard]] const Matrix5x5& applied_matrix() const noexcept;

private:
    [[nodiscard]] bool restore_identity() noexcept;

    DisplayAdapter& adapter_;
    Matrix5x5 applied_matrix_{};
    std::vector<Matrix5x5> frames_;
    std::size_t next_frame_{};
    bool requested_enabled_{};
    bool display_touched_{};
    bool recovery_required_{};
    bool shutdown_started_{};
    std::optional<bool> applied_enabled_;
};
}
