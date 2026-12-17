// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "sim/Pose.hpp"
#include "sim/Session.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace hr {

// A recorded run, replayed as a see-through car. Like most racing games we
// record where the car was (not the pedals), so a ghost survives physics
// tweaks, and play it back by blending neighbouring samples.
struct Ghost {
    static constexpr int kStepsPerFrame = 3;  // 20 samples a second at 60 Hz physics
    static constexpr float kFrameTime = kStepsPerFrame * kFixedDt;
    // shortcut: recording stops after 30 minutes (the ghost then waits there), raise if runs get longer.
    static constexpr size_t kMaxFrames = 30 * 60 * 20;

    std::string vehicle;  // the vehicle the run was driven with
    float distance = 0.0f;
    std::vector<VehiclePose> frames;  // frame i is `i * kFrameTime` seconds into the run

    // Call after every physics step with the steps taken so far (and with 0 before the first).
    void record(int step, const Session& session)
    {
        if (step % kStepsPerFrame == 0 && frames.size() < kMaxFrames) frames.push_back(poseOf(session));
    }

    // The pose `time` seconds into the run; after the end it stays where the run ended.
    VehiclePose at(float time) const;

    std::string serialize() const;
    // False (and `out` untouched) if the data is truncated, corrupt or from another format.
    static bool deserialize(const std::string& data, Ghost& out);
};

} // namespace hr
