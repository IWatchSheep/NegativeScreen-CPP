// SPDX-License-Identifier: GPL-3.0-or-later

#include "negative_screen/display_controller.hpp"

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

constexpr std::size_t restoration_attempts = 3;
}

DisplayController::DisplayController(DisplayAdapter& adapter)
    : adapter_(adapter), applied_matrix_(identity)
{
}

void DisplayController::request(bool enabled, const Matrix5x5& effect, std::size_t steps)
{
    if (shutdown_started_)
    {
        throw std::logic_error("Display activation is unavailable after shutdown begins.");
    }
    if (steps == 0)
    {
        throw std::invalid_argument("A display transition requires at least one step.");
    }
    validate_matrix(effect);
    if (recovery_required_)
    {
        if (enabled)
        {
            throw std::logic_error("Identity restoration is required before activation.");
        }
        if (!emergency_restore())
        {
            throw std::runtime_error("Identity restoration is still failing.");
        }
        return;
    }

    if (!enabled && !display_touched_)
    {
        requested_enabled_ = false;
        applied_enabled_.reset();
        frames_.clear();
        next_frame_ = 0;
        return;
    }

    const Matrix5x5& target = enabled ? effect : identity;
    auto frames = interpolate(applied_matrix_, target, steps);
    requested_enabled_ = enabled;
    applied_enabled_.reset();
    frames_ = std::move(frames);
    next_frame_ = 0;
}

bool DisplayController::apply_next()
{
    if (shutdown_started_ || recovery_required_)
    {
        frames_.clear();
        next_frame_ = 0;
        return false;
    }
    if (!has_pending_frames())
    {
        return true;
    }

    const Matrix5x5& matrix = frames_[next_frame_];
    validate_matrix(matrix);
    display_touched_ = true;
    if (!adapter_.apply(matrix))
    {
        frames_.clear();
        next_frame_ = 0;
        static_cast<void>(emergency_restore());
        return false;
    }

    applied_matrix_ = matrix;
    ++next_frame_;
    if (!has_pending_frames())
    {
        frames_.clear();
        next_frame_ = 0;
        applied_enabled_ = requested_enabled_;
    }
    return true;
}

bool DisplayController::emergency_restore(bool force)
{
    requested_enabled_ = false;
    frames_.clear();
    next_frame_ = 0;
    if (!display_touched_ && !recovery_required_ && !force)
    {
        applied_enabled_.reset();
        return true;
    }
    if (restore_identity())
    {
        applied_matrix_ = identity;
        applied_enabled_ = false;
        recovery_required_ = false;
        return true;
    }
    applied_enabled_.reset();
    recovery_required_ = true;
    return false;
}

bool DisplayController::restore()
{
    shutdown_started_ = true;
    requested_enabled_ = false;
    return emergency_restore();
}

bool DisplayController::has_pending_frames() const noexcept
{
    return next_frame_ < frames_.size();
}

bool DisplayController::requested_enabled() const noexcept
{
    return requested_enabled_;
}

std::optional<bool> DisplayController::applied_enabled() const noexcept
{
    return applied_enabled_;
}

bool DisplayController::recovery_required() const noexcept
{
    return recovery_required_;
}

bool DisplayController::shutdown_started() const noexcept
{
    return shutdown_started_;
}

const Matrix5x5& DisplayController::applied_matrix() const noexcept
{
    return applied_matrix_;
}

bool DisplayController::restore_identity() noexcept
{
    const Matrix5x5& identity_matrix = identity;
    for (std::size_t attempt = 0; attempt < restoration_attempts; ++attempt)
    {
        display_touched_ = true;
        if (adapter_.apply(identity_matrix))
        {
            return true;
        }
    }
    return false;
}
}
