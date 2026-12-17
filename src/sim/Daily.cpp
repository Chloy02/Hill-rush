// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sim/Daily.hpp"

#include "core/Rng.hpp"

#include <chrono>

namespace hr {

const char* DailyChallenge::twistName() const
{
    switch (twist) {
    case DailyTwist::LowGravity: return "LOW GRAVITY";
    case DailyTwist::FuelDrought: return "FUEL DROUGHT";
    case DailyTwist::Slippery: return "SLIPPERY GROUND";
    case DailyTwist::GoldRush: return "GOLD RUSH";
    case DailyTwist::Count: break;
    }
    return "?";
}

StageDef DailyChallenge::stageDef() const
{
    // Only fields applyDifficulty() leaves alone (or scales), so both stack.
    StageDef s = *stage;
    switch (twist) {
    case DailyTwist::LowGravity: s.gravity *= 0.5f; break;
    case DailyTwist::FuelDrought: s.fuelGap *= 1.5f; break;
    case DailyTwist::Slippery: s.groundFriction *= 0.65f; break;
    case DailyTwist::GoldRush: s.coinRate *= 2.0f; break;
    case DailyTwist::Count: break;
    }
    return s;
}

DailyChallenge dailyChallenge(int date)
{
    // Fixed draw order: stage, vehicle, twist. Changing it changes every day's pick.
    Rng rng(hashCombine(0xDA117u, static_cast<uint64_t>(date)));
    DailyChallenge c;
    c.date = date;
    c.stage = &stages()[static_cast<size_t>(rng.rangeInt(0, static_cast<int>(stages().size()) - 1))];
    c.vehicle = &vehicles()[static_cast<size_t>(rng.rangeInt(0, static_cast<int>(vehicles().size()) - 1))];
    c.twist = static_cast<DailyTwist>(rng.rangeInt(0, static_cast<int>(DailyTwist::Count) - 1));
    return c;
}

int todayUtc()
{
    using namespace std::chrono;
    const year_month_day d{floor<days>(system_clock::now())};  // system_clock counts UTC (C++20)
    return static_cast<int>(d.year()) * 10000 + static_cast<int>(static_cast<unsigned>(d.month())) * 100 +
           static_cast<int>(static_cast<unsigned>(d.day()));
}

} // namespace hr
