// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sim/Missions.hpp"

#include "core/Format.hpp"

#include <algorithm>

namespace hr {

namespace {

constexpr int kMaxTier = 8;  // targets stop growing here so missions stay doable

std::string plural(int n, const char* one, const char* many)
{
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

} // namespace

Mission makeMission(int serial)
{
    // Kinds take turns; targets and rewards grow every four missions.
    const int t = std::min(kMaxTier, serial / 4);
    Mission m;
    m.kind = static_cast<MissionKind>(serial % static_cast<int>(MissionKind::Count));
    switch (m.kind) {
    case MissionKind::Distance: m.target = 300 + 150 * t; break;
    case MissionKind::Flips: m.target = 2 + t; break;
    case MissionKind::AirTimes: m.target = 2 + t; break;
    case MissionKind::Wheelies: m.target = 1 + t / 2; break;  // 2 s each: hard to chain
    case MissionKind::Coins: m.target = 1500 + 1000 * t; break;
    case MissionKind::CleanLandings: m.target = 1 + t / 2; break;
    case MissionKind::Count: break;
    }
    m.reward = 1000 + 500 * t;
    return m;
}

std::string Mission::text() const
{
    switch (kind) {
    case MissionKind::Distance: return "Reach " + formatThousands(target) + " m in one run";
    case MissionKind::Flips: return "Do " + plural(target, "flip", "flips") + " in one run";
    case MissionKind::AirTimes: return "Get " + plural(target, "air time bonus", "air time bonuses") + " in one run";
    case MissionKind::Wheelies: return "Pull " + plural(target, "wheelie", "wheelies") + " in one run";
    case MissionKind::Coins: return "Collect " + formatThousands(target) + " coins in one run";
    case MissionKind::CleanLandings: return "Make " + plural(target, "clean landing", "clean landings") + " in one run";
    case MissionKind::Count: break;
    }
    return "?";
}

int Mission::progress(const RunResult& r) const
{
    switch (kind) {
    case MissionKind::Distance: return static_cast<int>(r.distance);
    case MissionKind::Flips: return r.flips();
    case MissionKind::AirTimes: return r.airTimes;
    case MissionKind::Wheelies: return r.wheelies;
    case MissionKind::Coins: return static_cast<int>(r.pickupCoins);
    case MissionKind::CleanLandings: return r.cleanLandings;
    case MissionKind::Count: break;
    }
    return 0;
}

std::vector<Mission> completeMissions(Progress& p, const RunResult& r, unsigned& fresh)
{
    std::vector<Mission> finished;
    for (int slot = 0; slot < 3; ++slot) {
        if (fresh & (1u << slot)) continue;
        const Mission m = makeMission(p.missions[static_cast<size_t>(slot)]);
        if (!m.done(r)) continue;
        finished.push_back(m);
        p.coins += m.reward;
        p.missionsDone++;
        // The next serial whose kind isn't already on the board (at most two skips).
        auto onBoard = [&](MissionKind k) {
            for (int s = 0; s < 3; ++s) {
                if (s != slot && makeMission(p.missions[static_cast<size_t>(s)]).kind == k) return true;
            }
            return false;
        };
        int next = p.nextMission;
        while (onBoard(makeMission(next).kind)) ++next;
        p.missions[static_cast<size_t>(slot)] = next;
        p.nextMission = next + 1;
        fresh |= 1u << slot;
    }
    return finished;
}

const std::vector<AchievementDef>& achievements()
{
    using U = AchievementUnit;
    static const std::vector<AchievementDef> list = {
        {"first_run", "First Drive", "Finish your first run", 1, U::Count, 500,
         [](const Progress& p) { return static_cast<double>(p.stats.runs); }},
        {"regular", "Regular", "Finish 50 runs", 50, U::Count, 5000,
         [](const Progress& p) { return static_cast<double>(p.stats.runs); }},
        {"road_trip", "Road Trip", "Drive 10 km in total", 10000, U::Metres, 5000,
         [](const Progress& p) { return p.stats.totalDistance; }},
        {"marathon", "Marathon", "Drive 100 km in total", 100000, U::Metres, 25000,
         [](const Progress& p) { return p.stats.totalDistance; }},
        {"acrobat", "Acrobat", "Do 100 flips in total", 100, U::Count, 5000,
         [](const Progress& p) { return static_cast<double>(p.stats.flips); }},
        {"stunt_master", "Stunt Master", "Do 1,000 flips in total", 1000, U::Count, 25000,
         [](const Progress& p) { return static_cast<double>(p.stats.flips); }},
        {"kilometre", "Kilometre", "Reach 1,000 m in one run", 1000, U::Metres, 10000,
         [](const Progress& p) { return static_cast<double>(p.bestEver()); }},
        {"far_away", "Far Away", "Reach 3,000 m in one run", 3000, U::Metres, 30000,
         [](const Progress& p) { return static_cast<double>(p.bestEver()); }},
        {"hoarder", "Coin Hoarder", "Earn 100,000 coins in total", 100000, U::Coins, 5000,
         [](const Progress& p) { return static_cast<double>(p.stats.totalCoins); }},
        {"millionaire", "Millionaire", "Earn 1,000,000 coins in total", 1000000, U::Coins, 50000,
         [](const Progress& p) { return static_cast<double>(p.stats.totalCoins); }},
        {"explorer", "Explorer", "Unlock every stage", static_cast<double>(stages().size()), U::Count, 25000,
         [](const Progress& p) {
             double n = 0;
             for (const StageDef& s : stages()) n += p.stageUnlocked(s.id) ? 1 : 0;
             return n;
         }},
        {"collector", "Collector", "Unlock every vehicle", static_cast<double>(vehicles().size()), U::Count, 25000,
         [](const Progress& p) {
             double n = 0;
             for (const VehicleDef& v : vehicles()) n += p.vehicleUnlocked(v.id) ? 1 : 0;
             return n;
         }},
        {"daily", "Daily Driver", "Play a daily challenge", 1, U::Count, 2000,
         [](const Progress& p) { return p.playedDaily() ? 1.0 : 0.0; }},
        {"mission_ace", "Mission Ace", "Finish 25 missions", 25, U::Count, 20000,
         [](const Progress& p) { return static_cast<double>(p.missionsDone); }},
    };
    return list;
}

std::vector<const AchievementDef*> claimAchievements(Progress& p)
{
    std::vector<const AchievementDef*> claimed;
    for (const AchievementDef& a : achievements()) {
        if (p.achieved(a.id) || a.current(p) < a.target) continue;
        p.setAchieved(a.id);
        p.coins += a.reward;
        claimed.push_back(&a);
    }
    return claimed;
}

} // namespace hr
