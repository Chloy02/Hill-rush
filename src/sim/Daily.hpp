// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "sim/Defs.hpp"

namespace hr {

// One stage, one vehicle and one twist per day, picked from the UTC date with
// our own RNG, so every player on the same version gets the same challenge.
// Played on stock parts at a fixed difficulty, so it is fair for everyone.
enum class DailyTwist { LowGravity, FuelDrought, Slippery, GoldRush, Count };

inline constexpr Difficulty kDailyDifficulty = Difficulty::Medium;

struct DailyChallenge {
    int date = 0;  // YYYYMMDD
    const StageDef* stage = nullptr;
    const VehicleDef* vehicle = nullptr;
    DailyTwist twist = DailyTwist::LowGravity;

    const char* twistName() const;
    // The stage with today's twist applied (difficulty still to be applied on top).
    StageDef stageDef() const;
};

DailyChallenge dailyChallenge(int date);
// Today's date in UTC as YYYYMMDD.
int todayUtc();

} // namespace hr
