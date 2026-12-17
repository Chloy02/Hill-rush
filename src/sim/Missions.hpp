// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "sim/Progress.hpp"
#include "sim/Session.hpp"

#include <string>
#include <vector>

namespace hr {

// Missions: three goals at a time, each to be done within one run. A finished
// mission pays coins and is replaced by the next, a little harder. A mission is
// fully defined by its serial number, so the save only keeps serials.
enum class MissionKind { Distance, Flips, AirTimes, Wheelies, Coins, CleanLandings, Count };

struct Mission {
    MissionKind kind = MissionKind::Distance;
    int target = 0;
    int reward = 0;

    std::string text() const;                 // "Do 3 flips in one run"
    int progress(const RunResult& r) const;   // towards `target`
    bool done(const RunResult& r) const { return progress(r) >= target; }
};

Mission makeMission(int serial);

// Pays and replaces the active missions `r` has achieved. Slots in `fresh` (a
// bitmask) were handed out during this run and only count from the next run;
// replaced slots are added to it. Returns the missions just finished.
std::vector<Mission> completeMissions(Progress& p, const RunResult& r, unsigned& fresh);

// Achievements: one-time milestones read from the lifetime stats and records.
enum class AchievementUnit { Count, Metres, Coins };

struct AchievementDef {
    const char* id;
    const char* name;
    const char* text;
    double target;
    AchievementUnit unit;
    int reward;
    double (*current)(const Progress& p);
};

const std::vector<AchievementDef>& achievements();
// Pays every achievement reached but not yet claimed, and returns them.
std::vector<const AchievementDef*> claimAchievements(Progress& p);

} // namespace hr
