// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TestFramework.hpp"

#include "core/Math.hpp"
#include "core/Noise.hpp"
#include "sim/Bot.hpp"
#include "sim/Daily.hpp"
#include "sim/Defs.hpp"
#include "sim/Ghost.hpp"
#include "sim/Missions.hpp"
#include "sim/Pickups.hpp"
#include "sim/Pose.hpp"
#include "sim/Progress.hpp"
#include "sim/Session.hpp"
#include "sim/SimHarness.hpp"
#include "sim/Terrain.hpp"

#include <cmath>
#include <numeric>
#include <set>

using namespace hr;

namespace {

// Runs a session until it ends (or the step budget runs out), collecting events.
std::vector<GameEvent> runFor(Session& s, int steps, InputState input = {})
{
    std::vector<GameEvent> all;
    for (int i = 0; i < steps && !s.isOver(); ++i) {
        s.step(input);
        all.insert(all.end(), s.events().begin(), s.events().end());
        s.events().clear();
    }
    return all;
}

int countEvents(const std::vector<GameEvent>& events, EventType type)
{
    int n = 0;
    for (const GameEvent& e : events) n += e.type == type ? 1 : 0;
    return n;
}

} // namespace

TEST("noise is deterministic and bounded")
{
    Noise1D a(42), b(42), c(43);
    bool differs = false;
    for (int i = 0; i < 2000; ++i) {
        const float x = static_cast<float>(i) * 0.137f - 50.0f;
        CHECK(a(x) == b(x));
        CHECK(a(x) >= -1.0f && a(x) <= 1.0f);
        differs = differs || a(x) != c(x);
    }
    CHECK(differs);
}

TEST("noise is continuous across lattice cells")
{
    Noise1D n(7);
    for (int cell = -20; cell < 20; ++cell) {
        const float x = static_cast<float>(cell);
        CHECK_NEAR(n(x - 1e-4f), n(x + 1e-4f), 1e-3);
    }
}

TEST("wrapAngle stays in range")
{
    for (float a = -50.0f; a < 50.0f; a += 0.37f) {
        const float w = wrapAngle(a);
        CHECK(w >= -kPi && w < kPi);
        CHECK_NEAR(std::sin(w), std::sin(a), 1e-3);
        CHECK_NEAR(std::cos(w), std::cos(a), 1e-3);
    }
}

TEST("every stage has a flat, level start pad")
{
    for (const StageDef& s : stages()) {
        TerrainGenerator gen(s);
        for (float x = TerrainGenerator::kStartWallX; x <= 15.0f; x += 0.5f) CHECK_NEAR(gen.height(x), 0.0, 1e-4);
    }
}

TEST("terrain is continuous and slopes stay drivable")
{
    for (const StageDef& s : stages()) {
        TerrainGenerator gen(s);
        float steepest = 0.0f;
        for (float x = 0.0f; x < 6000.0f; x += 0.5f) {
            const float h0 = gen.height(x);
            const float h1 = gen.height(x + 0.5f);
            CHECK(std::isfinite(h0));
            steepest = std::fmax(steepest, std::fabs(h1 - h0) / 0.5f);
        }
        // 1.6 is about 58 degrees: steep, but never a cliff.
        if (steepest >= 1.6f) std::fprintf(stderr, "  stage %s steepest slope %.2f\n", s.id.c_str(), steepest);
        CHECK(steepest < 1.6f);
    }
}

TEST("start wall rises behind the start line")
{
    TerrainGenerator gen(stages().front());
    CHECK(gen.height(TerrainGenerator::kStartWallX - 10.0f) > 15.0f);
}

TEST("fuel cans never get closer together")
{
    for (const StageDef& s : stages()) {
        float lastGap = 0.0f;
        CHECK(Pickups::fuelPosition(s, 0) >= 50.0f);
        for (int i = 1; i < 60; ++i) {
            const float gap = Pickups::fuelPosition(s, i) - Pickups::fuelPosition(s, i - 1);
            CHECK(gap >= lastGap);
            CHECK(gap >= 60.0f);
            lastGap = gap;
        }
    }
}

TEST("coin clusters follow the original's value rule")
{
    const StageDef& countryside = *findStage("countryside");
    CHECK(Pickups::clusterValue(countryside, 45.0f) == 50);  // 1.2 * 45 = 54 -> 50
    CHECK(Pickups::clusterValue(countryside, 1.0f) == 5);    // never less than one coin
    CHECK(Pickups::clusterValue(countryside, 100000.0f) == Pickups::kMaxClusterValue);

    const std::vector<int> split = Pickups::splitCoins(1015);
    CHECK((split == std::vector<int>{500, 500, 5, 5, 5}));
    for (int value = 5; value <= 7000; value += 5) {
        const std::vector<int> coins = Pickups::splitCoins(value);
        CHECK(std::accumulate(coins.begin(), coins.end(), 0) == value);
        for (size_t i = 1; i < coins.size(); ++i) CHECK(coins[i] <= coins[i - 1]);  // largest first
    }
}

TEST("air time bonus matches the original's table")
{
    CHECK(airTimeBonus(1.99f) == 0);
    CHECK(airTimeBonus(2.0f) == 25);
    CHECK(airTimeBonus(2.26f) == 50);
    CHECK(airTimeBonus(2.99f) == 100);
    CHECK(airTimeBonus(3.0f) == 200);
    CHECK(airTimeBonus(3.99f) == 500);
    CHECK(airTimeBonus(4.0f) == 1000);
    CHECK(airTimeBonus(4.25f) == 1500);
    CHECK(airTimeBonus(60.0f) == 25000);
    CHECK(std::string(airTimeLabel(airTimeStep(2.1f))) == "AIR TIME");
    CHECK(std::string(airTimeLabel(airTimeStep(3.1f))) == "BIG AIR TIME");
    CHECK(std::string(airTimeLabel(airTimeStep(4.1f))) == "INSANE AIR TIME");
}

TEST("upgrade costs grow as L squared and tuning improves")
{
    for (const VehicleDef& v : vehicles()) {
        for (const UpgradeSlot& slot : v.upgrades) {
            CHECK(upgradeCost(slot, 1) == 0);
            CHECK(upgradeCost(slot, 2) == 4LL * slot.costFactor);
            long long previous = 0;
            for (int level = 2; level <= slot.maxLevel; ++level) {
                const long long cost = upgradeCost(slot, level);
                CHECK(cost > previous);
                previous = cost;
            }
        }
        UpgradeLevels maxed;
        for (size_t i = 0; i < 4; ++i) maxed[i] = v.upgrades[i].maxLevel;
        const VehicleTuning base = computeTuning(v, kStockLevels);
        const VehicleTuning top = computeTuning(v, maxed);
        CHECK(top.motorTorque > base.motorTorque);
        CHECK(top.tireFriction > base.tireFriction);
        CHECK(top.maxWheelSpeed > base.maxWheelSpeed);
        if (v.hasThrusters()) {
            CHECK(top.thrusterAccel > base.thrusterAccel);
            CHECK(top.thrusterFuelRate < base.thrusterFuelRate);
        }
        if (v.hasRollCage()) {
            CHECK(top.rollCageHits == base.rollCageHits + 3);
        }
    }
}

TEST("level checkpoints are spaced and rewarded like the original")
{
    const StageDef& countryside = *findStage("countryside");
    CHECK_NEAR(levelDistance(countryside, 1), 200.0, 1e-3);
    CHECK_NEAR(levelDistance(countryside, 3), 600.0, 1e-3);
    CHECK(levelReward(1) == 5000);
    CHECK(levelReward(10) == 32000);
    const StageDef& moon = *findStage("moon");
    CHECK_NEAR(levelDistance(moon, 1), 200.0, 1e-3);
    CHECK_NEAR(levelDistance(moon, 2), 500.0, 1e-3);
}

TEST("progress round-trips through text")
{
    Progress p;
    p.coins = 12345;
    p.unlockVehicle("bike");
    p.unlockStage("desert");
    p.setUpgrade("jeep", 0, 3);
    p.setUpgrade("jeep", 3, 7);
    p.setLevelsCompleted("countryside", 4);
    p.recordDistance("countryside", "jeep", 812.5f);
    p.settings.musicVolume = 0.25f;
    p.settings.fullscreen = true;
    p.selectedVehicle = "bike";

    Progress q;
    q.deserialize(p.serialize());
    CHECK(q.coins == 12345);
    CHECK(q.vehicleUnlocked("bike"));
    CHECK(!q.vehicleUnlocked("monster"));
    CHECK(q.stageUnlocked("desert"));
    CHECK(q.upgrades("jeep")[0] == 3);
    CHECK(q.upgrades("jeep")[1] == 1);
    CHECK(q.upgrades("jeep")[3] == 7);
    CHECK(q.levelsCompleted("countryside") == 4);
    CHECK(q.levelsCompleted("desert") == 0);
    CHECK_NEAR(q.best("countryside", "jeep"), 812.5, 0.01);
    CHECK_NEAR(q.settings.musicVolume, 0.25, 1e-4);
    CHECK(q.settings.fullscreen);
    CHECK(q.selectedVehicle == "bike");
}

TEST("progress ignores garbage and clamps values")
{
    Progress q;
    q.deserialize("coins=-50\nnonsense\nvehicle.jeep.upgrade.0=999\nvehicle.jeep.upgrade.1=-4\n"
                  "settings.sfx=7\nselected.vehicle=ufo\nvehicle.ufo.upgrade.0=3\n=\n");
    CHECK(q.coins == 0);
    CHECK(q.upgrades("jeep")[0] == findVehicle("jeep")->upgrades[0].maxLevel);
    CHECK(q.upgrades("jeep")[1] == 1);
    CHECK(q.upgrades("ufo") == kStockLevels);
    CHECK_NEAR(q.settings.sfxVolume, 1.0, 1e-6);
    CHECK(q.selectedVehicle == "jeep");
}

TEST("spend refuses when broke")
{
    Progress p;
    p.coins = 100;
    CHECK(!p.spend(101));
    CHECK(p.coins == 100);
    CHECK(p.spend(100));
    CHECK(p.coins == 0);
}

TEST("vehicle settles on the start pad without crashing")
{
    for (const VehicleDef& v : vehicles()) {
        Session s(stages().front(), v, kStockLevels, 0.0f);
        runFor(s, 180);
        CHECK(!s.isOver());
        CHECK(s.state() == RunState::Running);
        CHECK(std::fabs(s.vehicle().angle()) < 0.1f);
        CHECK(std::fabs(s.vehicle().position().x) < 0.5f);
        CHECK(s.vehicle().wheelsOnGround() == static_cast<int>(v.wheels.size()));
    }
}

TEST("holding gas drives forward")
{
    for (const VehicleDef& v : vehicles()) {
        Session s(stages().front(), v, kStockLevels, 0.0f);
        runFor(s, 60 * 6, {1.0f, 0.0f});
        if (s.distance() <= 20.0f) std::fprintf(stderr, "  %s only reached %.1f m\n", v.id.c_str(), s.distance());
        CHECK(s.distance() > 20.0f);
    }
}

TEST("fuel runs out when standing still")
{
    const VehicleDef& v = vehicles().front();
    Session s(stages().front(), v, kStockLevels, 0.0f);
    const auto events = runFor(s, static_cast<int>((v.fuelSeconds + 8.0f) / kFixedDt));
    CHECK(countEvents(events, EventType::LowFuel) == 1);
    CHECK(countEvents(events, EventType::OutOfFuel) == 1);
    CHECK(s.isOver());
    CHECK(s.result().reason == EndReason::OutOfFuel);
}

TEST("flipping onto the roof ends the run with Driver Down")
{
    const VehicleDef& v = vehicles().front();
    Session s(stages().front(), v, kStockLevels, 0.0f);
    runFor(s, 30);
    // Turn the whole car upside down a little above the ground; gravity does the rest.
    s.vehicleForTesting().rigidMove(kPi, {0.0f, 2.5f});
    const auto events = runFor(s, 60 * 8);
    CHECK(countEvents(events, EventType::Crash) == 1);
    CHECK(s.isOver());
    CHECK(s.result().reason == EndReason::DriverDown);
}

TEST("gas in the air does a back flip and big air pays out")
{
    const VehicleDef& v = *findVehicle("jeep");
    Session s(stages().front(), v, kStockLevels, 0.0f);
    runFor(s, 30);
    s.vehicleForTesting().rigidMove(0.0f, {0.0f, 45.0f});
    // Hold gas until most of a backflip is done, then level out with the brake.
    std::vector<GameEvent> events;
    for (int i = 0; i < 60 * 6 && !s.isOver(); ++i) {
        InputState in;
        const int flips = s.result().backFlips;
        const float angle = wrapAngle(s.vehicle().angle());
        if (flips == 0) in.gas = 1.0f;
        else if (angle > 0.15f) in.brake = 1.0f;
        else if (angle < -0.15f) in.gas = 1.0f;
        s.step(in);
        events.insert(events.end(), s.events().begin(), s.events().end());
        s.events().clear();
        if (!s.airborne() && s.time() > 2.0f) break;
    }
    CHECK(s.result().backFlips >= 1);
    CHECK(countEvents(events, EventType::Flip) >= 1);
    CHECK(s.result().bonusCoins >= Session::kFlipBonus);
}

TEST("level checkpoints pay out only once per stage")
{
    const StageDef& stage = *findStage("countryside");
    const VehicleDef& v = *findVehicle("jeep");
    UpgradeLevels strong{9, 8, 10, 8};
    {
        Session s(stage, v, strong, 0.0f, 0);
        const auto events = runFor(s, 60 * 40, {1.0f, 0.0f});
        // Bot-free full throttle may crash early; only check what was reached.
        const int levels = countEvents(events, EventType::LevelUp);
        CHECK(levels == s.result().levelsReached);
        CHECK(s.levelsCompleted() == levels);
    }
    {
        // Already completed 50 levels: nothing nearby should pay again.
        Session s(stage, v, strong, 0.0f, 50);
        const auto events = runFor(s, 60 * 20, {1.0f, 0.0f});
        CHECK(countEvents(events, EventType::LevelUp) == 0);
        CHECK(s.result().levelCoins == 0);
    }
}

TEST("bot run is finite and makes progress on every stage")
{
    for (const StageDef& stage : stages()) {
        SimOptions o;
        o.stage = stage.id;
        o.vehicle = "jeep";
        o.maxSeconds = 120.0f;
        const SimReport r = runHeadless(o);
        std::fprintf(stderr, "  %s\n", toJson(o, r).c_str());
        CHECK(r.finite);
        CHECK(r.result.distance > 100.0f);
    }
}

TEST("easy difficulty leaves every stage exactly as it was")
{
    for (const StageDef& s : stages()) {
        const StageDef e = applyDifficulty(s, Difficulty::Easy);
        TerrainGenerator a(s), b(e);
        for (float x = -20.0f; x < 3000.0f; x += 0.5f) CHECK(a.height(x) == b.height(x));
        CHECK(e.coinRate == s.coinRate);
        CHECK(e.fuelGapGrowth == s.fuelGapGrowth);
        CHECK(e.fuelTankScale == 1.0f);
        CHECK(e.levelRewardScale == 1.0f);
    }
}

TEST("harder difficulties are rougher, give less fuel and pay more")
{
    for (const StageDef& s : stages()) {
        const StageDef e = applyDifficulty(s, Difficulty::Easy);
        const StageDef m = applyDifficulty(s, Difficulty::Medium);
        const StageDef h = applyDifficulty(s, Difficulty::Hard);
        CHECK(m.extraBumps > e.extraBumps && h.extraBumps > m.extraBumps);
        CHECK(m.fuelTankScale < 1.0f && h.fuelTankScale < m.fuelTankScale);
        CHECK(m.fuelGapGrowth > e.fuelGapGrowth && h.fuelGapGrowth > m.fuelGapGrowth);
        CHECK(m.coinRate > e.coinRate && h.coinRate > m.coinRate);
        CHECK(h.levelRewardScale > m.levelRewardScale && m.levelRewardScale > 1.0f);
        // Harder modes keep the slope limits, so they add no impassable walls.
        CHECK(h.maxSlopeEnd == s.maxSlopeEnd && h.maxSlopeStart == s.maxSlopeStart);
        TerrainGenerator gen(h);
        float steepest = 0.0f;
        double roughness[2] = {0.0, 0.0};
        TerrainGenerator easyGen(e);
        for (float x = 0.0f; x < 6000.0f; x += 0.5f) {
            const float d = gen.height(x + 0.5f) - gen.height(x);
            steepest = std::fmax(steepest, std::fabs(d) / 0.5f);
            roughness[0] += std::fabs(easyGen.height(x + 0.5f) - easyGen.height(x));
            roughness[1] += std::fabs(d);
        }
        CHECK(steepest <= std::tan(degToRad(h.maxSlopeEnd)) + 1e-3f);
        CHECK(roughness[1] > roughness[0] * 1.05);  // the ground really is bumpier
    }
}

TEST("difficulty setting and per-difficulty records round-trip")
{
    Progress p;
    p.settings.difficulty = Difficulty::Hard;
    p.recordDistance("countryside", "jeep", 900.0f, Difficulty::Easy);
    p.recordDistance("countryside", "jeep", 300.0f, Difficulty::Hard);
    p.setLevelsCompleted("countryside", 4, Difficulty::Easy);
    p.setLevelsCompleted("countryside", 1, Difficulty::Hard);

    Progress q;
    q.deserialize(p.serialize());
    CHECK(q.settings.difficulty == Difficulty::Hard);
    CHECK_NEAR(q.best("countryside", "jeep", Difficulty::Easy), 900.0, 0.01);
    CHECK_NEAR(q.best("countryside", "jeep", Difficulty::Hard), 300.0, 0.01);
    CHECK_NEAR(q.best("countryside", "jeep", Difficulty::Medium), 0.0, 0.01);
    CHECK(q.levelsCompleted("countryside", Difficulty::Easy) == 4);
    CHECK(q.levelsCompleted("countryside", Difficulty::Hard) == 1);
    CHECK(q.levelsCompleted("countryside", Difficulty::Medium) == 0);
}

TEST("the online player name is saved")
{
    Progress p;
    CHECK(p.serialize().find("settings.name") == std::string::npos);  // not chosen yet
    p.settings.playerName = "BIG AL";
    Progress q;
    q.deserialize(p.serialize());
    CHECK(q.settings.playerName == "BIG AL");
}

TEST("saves from before difficulties load as easy progress")
{
    Progress q;
    q.deserialize("coins=500\nbest.countryside|jeep=1620.1\nstage.countryside.levels=8\n");
    CHECK(q.settings.difficulty == Difficulty::Easy);
    CHECK_NEAR(q.best("countryside", "jeep", Difficulty::Easy), 1620.1, 0.01);
    CHECK(q.levelsCompleted("countryside", Difficulty::Easy) == 8);
    CHECK(q.levelsCompleted("countryside", Difficulty::Hard) == 0);
}

TEST("hard mode pays more per level and drains fuel faster")
{
    const StageDef& base = *findStage("countryside");
    const VehicleDef& jeep = *findVehicle("jeep");
    Session easy(applyDifficulty(base, Difficulty::Easy), jeep, kStockLevels, 0.0f);
    Session hard(applyDifficulty(base, Difficulty::Hard), jeep, kStockLevels, 0.0f);
    // Idle for 20 s: the hard tank (70%) empties faster.
    for (int i = 0; i < 60 * 20; ++i) {
        easy.step({});
        hard.step({});
    }
    CHECK(hard.fuel() < easy.fuel());
    CHECK_NEAR(easy.fuel(), 1.0 - 20.0 / 40.0, 0.02);
    CHECK_NEAR(hard.fuel(), 1.0 - 20.0 / (40.0 * difficultyDef(Difficulty::Hard).fuelTankScale), 0.02);
}

TEST("moonlander thrusters lift against gravity and burn extra fuel")
{
    const StageDef& countryside = *findStage("countryside");
    const VehicleDef& lander = *findVehicle("moonlander");
    CHECK(lander.hasThrusters());
    CHECK(!lander.hasRollCage());

    Session s(countryside, lander, kStockLevels, 0.0f);
    CHECK(s.hasThrusters());
    CHECK(!s.hasNitro());
    runFor(s, 30);
    const float startY = s.vehicle().position().y;
    const float fuelBefore = s.fuel();

    runFor(s, 60 * 2, {0.0f, 0.0f, 1.0f});
    CHECK(s.thrusting());
    CHECK(!s.boosting());
    CHECK(poseOf(s).thrusting);
    CHECK(s.vehicle().position().y > startY + 2.0f);
    // 2 seconds at (1 + 2.5)x fuel rate = 7s / 48s (~0.1458).
    CHECK(fuelBefore - s.fuel() > 0.12f);
}

TEST("nitro boosts forward, drains gauge, and recharges from flips")
{
    const StageDef& countryside = *findStage("countryside");
    const VehicleDef& rally = *findVehicle("rally");
    Session s(countryside, rally, kStockLevels, 0.0f);
    CHECK(s.hasNitro());
    CHECK(!s.hasThrusters());
    CHECK_NEAR(s.nitro(), 0.35, 1e-4);

    runFor(s, 20);
    s.step({0.0f, 0.0f, 1.0f});
    CHECK(s.boosting());
    CHECK(poseOf(s).boosting);
    // Drain the starting 0.35 gauge (~0.64 s at 0.55/s).
    runFor(s, 60, {0.0f, 0.0f, 1.0f});
    CHECK_NEAR(s.nitro(), 0.0, 1e-4);
    CHECK(!s.boosting());
    CHECK(s.distance() > 4.0f);

    // Doing a flip in the air recharges nitro and awards a clean landing.
    s.vehicleForTesting().rigidMove(0.0f, {0.0f, 22.0f});
    std::vector<GameEvent> events;
    bool landed = false;
    for (int i = 0; i < 60 * 6 && !s.isOver(); ++i) {
        InputState in;
        const float angle = wrapAngle(s.vehicle().angle());
        const float spin = s.vehicle().angularVelocity();
        if (s.result().backFlips == 0) {
            in.gas = 1.0f;
        } else {
            const float err = angle + spin * 0.25f;
            if (err > 0.06f) in.brake = 1.0f;
            else if (err < -0.06f) in.gas = 1.0f;
        }
        s.step(in);
        events.insert(events.end(), s.events().begin(), s.events().end());
        s.events().clear();
        if (countEvents(events, EventType::Landing) >= 1) {
            landed = true;
            break;
        }
    }
    CHECK(landed);
    CHECK(s.result().backFlips >= 1);
    CHECK(s.nitro() >= 0.40f);
    CHECK(countEvents(events, EventType::CleanLanding) >= 1);
    CHECK(s.result().cleanLandings >= 1);
}

TEST("rally car roll cage absorbs hits before breaking")
{
    const StageDef& countryside = *findStage("countryside");
    const VehicleDef& rally = *findVehicle("rally");
    CHECK(rally.hasRollCage());
    CHECK(rally.rollCageHits == 2);

    Session s(countryside, rally, kStockLevels, 0.0f);
    CHECK(s.vehicle().hasRollCage());
    CHECK(s.vehicle().rollCageMaxHits() == 2);
    CHECK(s.vehicle().rollCageHitsLeft() == 2);
    CHECK(s.vehicle().rollCageIntact());

    // First roof drop: absorbed, vehicle survives.
    runFor(s, 20);
    s.vehicleForTesting().rigidMove(kPi, {0.0f, 2.5f});
    auto events = runFor(s, 75);
    CHECK(countEvents(events, EventType::RollCageHit) == 1);
    CHECK(countEvents(events, EventType::Crash) == 0);
    CHECK(s.vehicle().rollCageHitsLeft() == 1);
    CHECK(s.vehicle().rollCageIntact());
    CHECK(poseOf(s).rollCageDamage == 1);
    CHECK(!poseOf(s).rollCageBroken);

    // Second roof drop after cooldown: breaks the cage on impact without instant crash.
    s.vehicleForTesting().rigidMove(0.0f, {0.0f, 2.5f});
    std::vector<GameEvent> breakEvents;
    for (int i = 0; i < 90 && !s.isOver(); ++i) {
        s.step({});
        breakEvents.insert(breakEvents.end(), s.events().begin(), s.events().end());
        s.events().clear();
        if (countEvents(breakEvents, EventType::RollCageBreak) >= 1) break;
    }
    CHECK(countEvents(breakEvents, EventType::RollCageBreak) == 1);
    CHECK(countEvents(breakEvents, EventType::Crash) == 0);
    CHECK(s.vehicle().rollCageHitsLeft() == 0);
    CHECK(!s.vehicle().rollCageIntact());
    CHECK(poseOf(s).rollCageBroken);
    CHECK(poseOf(s).rollCageDamage == 2);

    // Remaining on the roof with the cage broken crashes Driver Down.
    events = runFor(s, 60 * 6);
    CHECK(countEvents(events, EventType::Crash) == 1);
    CHECK(s.isOver());
    CHECK(s.result().reason == EndReason::DriverDown);
}

TEST("cave ceiling never pinches and blocks upward thrust")
{
    const StageDef& cave = *findStage("cave");
    TerrainGenerator gen(cave);
    CHECK(gen.hasCeiling());
    for (float x = -10.0f; x < 4000.0f; x += 0.5f) {
        float localMax = gen.height(x);
        for (float dx = -2.5f; dx <= 2.5f; dx += 0.5f) localMax = std::fmax(localMax, gen.height(x + dx));
        CHECK(gen.ceilingHeight(x) >= localMax + cave.ceilingMin - 1e-4f);
    }

    // Moonlander flying straight up hits the ceiling rather than soaring into space.
    const VehicleDef& lander = *findVehicle("moonlander");
    Session s(cave, lander, kStockLevels, 0.0f);
    runFor(s, 180, {0.3f, 0.0f, 1.0f});
    const float ceilY = s.terrain().ceilingHeight(s.vehicle().position().x);
    CHECK(s.vehicle().position().y < ceilY + 0.5f);
}

TEST("forest mud pits, plank bridges and pickups behave cleanly")
{
    const StageDef& forest = *findStage("forest");
    TerrainGenerator gen(forest);
    bool sawMud = false;
    for (float x = 85.0f; x < 1000.0f; x += 1.0f) {
        if (gen.isMud(x)) {
            sawMud = true;
            CHECK_NEAR(gen.friction(x), forest.mudFriction, 1e-4);
            CHECK_NEAR(gen.rollingResistance(x), forest.mudRollingResistance, 1e-4);
        }
    }
    CHECK(sawMud);

    const VehicleDef& tank = *findVehicle("tank");
    Session s(forest, tank, kStockLevels, 0.0f);
    // Load around the first bridge at x = 160..172.
    s.vehicleForTesting().rigidMove(0.0f, {150.0f, 2.0f});
    s.step({});
    bool foundBridge = false;
    for (const auto& [chunk, list] : s.terrain().bridges()) {
        (void)chunk;
        for (const auto& b : list) {
            if (std::fabs(b.x0 - TerrainGenerator::kBridgeFirst) < 1.0f) {
                foundBridge = true;
                CHECK(b.planks.size() == 8);
            }
        }
    }
    CHECK(foundBridge);

    // Pickups over the bridge sit on top of the bridge deck, not down in the creek.
    s.pickups().forEachVisible(160.0f, 172.0f, [&](const Pickup& p) {
        CHECK(p.pos.y >= s.terrain().bridgeDeckHeight(p.pos.x));
    });
}

TEST("wheelie bonus table and lucky fuel rescue work")
{
    CHECK(wheelieBonus(1.99f) == 0);
    CHECK(wheelieBonus(2.0f) == 100);
    CHECK(wheelieBonus(2.26f) == 150);
    CHECK(wheelieBonus(3.0f) == 300);
    CHECK(wheelieBonus(100.0f) == 5000);
    CHECK(std::string(wheelieLabel(wheelieStep(2.1f))) == "WHEELIE");
    CHECK(std::string(wheelieLabel(wheelieStep(3.1f))) == "SUPER WHEELIE");
    CHECK(std::string(wheelieLabel(wheelieStep(4.1f))) == "INSANE WHEELIE");

    // Actual physics wheelie on Moon's flat start pad (lower gravity lets groundTilt hold the nose up at steady speed).
    {
        const StageDef& moon = *findStage("moon");
        const VehicleDef& bike = *findVehicle("bike");
        Session s(moon, bike, kStockLevels, 0.0f);
        s.vehicleForTesting().rigidMove(0.45f, {-12.0f, 0.05f});
        runFor(s, 15, {1.0f, 0.0f});
        std::vector<GameEvent> events;
        bool sawWheeling = false;
        for (int i = 0; i < 60 * 5 && !s.isOver(); ++i) {
            const float err = wrapAngle(s.vehicle().angle() - 0.55f) + s.vehicle().angularVelocity() * 0.25f;
            InputState in;
            if (err < 0.0f) in.gas = clampf(-err * 4.0f + 0.25f, 0.25f, 1.0f);
            else in.brake = clampf(err * 2.5f, 0.0f, 0.4f);
            s.step(in);
            if (s.wheeling()) sawWheeling = true;
            events.insert(events.end(), s.events().begin(), s.events().end());
            s.events().clear();
            if (s.vehicle().position().x > 16.0f) break;
        }
        // Settle front wheel back down so the wheelie pays out.
        auto endEvents = runFor(s, 30, {0.0f, 0.6f});
        events.insert(events.end(), endEvents.begin(), endEvents.end());
        CHECK(sawWheeling);
        CHECK(countEvents(events, EventType::Wheelie) >= 1);
        CHECK(s.result().wheelies >= 1);
        CHECK(s.result().bonusCoins >= 100);
    }

    // Lucky fuel: run out of fuel just short of the first fuel can at x = 90m and coast into it.
    const StageDef& countryside = *findStage("countryside");
    const VehicleDef& jeep = *findVehicle("jeep");
    const float firstFuelX = Pickups::fuelPosition(countryside, 0);
    Session s2(countryside, jeep, kStockLevels, 0.0f);
    runFor(s2, static_cast<int>(38.5f / kFixedDt));
    const float startAt = firstFuelX - 15.0f;
    s2.vehicleForTesting().rigidMove(0.0f, {startAt, s2.terrain().surfaceHeight(startAt) + 0.5f});
    const auto ev2 = runFor(s2, 60 * 6, {1.0f, 0.0f});
    CHECK(countEvents(ev2, EventType::OutOfFuel) >= 1);
    CHECK(countEvents(ev2, EventType::Fuel) >= 1);
    CHECK(countEvents(ev2, EventType::LuckyFuel) == 1);
    CHECK(s2.state() == RunState::Running);
    CHECK(s2.result().luckyFuels == 1);
    CHECK(s2.result().bonusCoins >= Session::kLuckyFuelBonus);
}

TEST("new vehicles perform finite bot runs across new and classic stages")
{
    for (const char* veh : {"moonlander", "rally", "tank"}) {
        for (const char* stg : {"countryside", "forest", "cave", "moon"}) {
            SimOptions o;
            o.stage = stg;
            o.vehicle = veh;
            o.maxSeconds = 90.0f;
            const SimReport r = runHeadless(o);
            std::fprintf(stderr, "  %s\n", toJson(o, r).c_str());
            CHECK(r.finite);
            CHECK(r.result.distance > 100.0f);
        }
    }
}

TEST("a wheelie never counts while any front-half wheel is on the ground")
{
    // Tank (6 wheels) and Moonlander (3) used to count cresting a hill as a wheelie,
    // because only the very front wheel was checked.
    for (const char* veh : {"tank", "moonlander"}) {
        Session s(*findStage("countryside"), *findVehicle(veh), kStockLevels, 0.0f);
        Bot bot;
        const Vehicle& v = s.vehicle();
        int bad = 0;
        for (int i = 0; i < 60 * 120 && !s.isOver(); ++i) {
            const float before = s.wheelieTime();
            s.step(bot.think(s));
            s.events().clear();
            if (s.wheelieTime() <= before) continue;  // wheelie clock only runs while one is active
            for (int w = v.wheelCount() / 2; w < v.wheelCount(); ++w) bad += v.wheelOnGround(w) ? 1 : 0;
        }
        std::fprintf(stderr, "  %s: %d bad wheelie steps\n", veh, bad);
        CHECK(bad == 0);
    }
}

TEST("a roll cage takes damage from impacts, not from sliding on it")
{
    Session s(*findStage("countryside"), *findVehicle("rally"), kStockLevels, 0.0f);
    runFor(s, 20);
    // Lay it on its roof just above the ground, then shove it along at 7 m/s.
    s.vehicleForTesting().rigidMove(kPi, {0.0f, 0.4f});
    b2Body_SetLinearVelocity(s.vehicle().chassisBody(), {7.0f, 0.0f});
    const auto events = runFor(s, 60);
    CHECK(countEvents(events, EventType::RollCageHit) == 0);
    CHECK(countEvents(events, EventType::RollCageBreak) == 0);
    CHECK(s.vehicle().rollCageHitsLeft() == s.vehicle().rollCageMaxHits());
    CHECK(countEvents(events, EventType::Crash) == 0);
}

TEST("ghost files round-trip and corrupt ones are refused")
{
    Session s(*findStage("countryside"), *findVehicle("tank"), kStockLevels, 0.0f);
    Ghost g;
    g.vehicle = "tank";
    g.record(0, s);
    for (int i = 1; i <= 30; ++i) {
        s.step({1.0f, 0.0f});
        g.record(i, s);
    }
    g.distance = s.distance();
    CHECK(g.frames.size() == 11);

    Ghost back;
    const std::string data = g.serialize();
    CHECK(Ghost::deserialize(data, back));
    CHECK(back.vehicle == "tank" && back.frames.size() == g.frames.size() && back.frames[5].wheels.size() == 6);
    CHECK_NEAR(back.frames[7].chassis.p.x, g.frames[7].chassis.p.x, 1e-5);
    CHECK_NEAR(back.at(1e6f).chassis.p.x, g.frames.back().chassis.p.x, 1e-5);  // waits where the run ended

    Ghost untouched;
    CHECK(!Ghost::deserialize(data.substr(0, data.size() - 1), untouched));
    CHECK(!Ghost::deserialize("XXXX" + data.substr(4), untouched));
    CHECK(!Ghost::deserialize("", untouched));
    CHECK(untouched.frames.empty());
}

TEST("the daily challenge is the same for everyone on a day and its best is saved")
{
    const DailyChallenge a = dailyChallenge(20261215);
    const DailyChallenge b = dailyChallenge(20261215);
    CHECK(a.stage == b.stage && a.vehicle == b.vehicle && a.twist == b.twist);
    std::set<std::string> combos;
    for (int day = 1; day <= 28; ++day) {
        const DailyChallenge c = dailyChallenge(20270200 + day);
        combos.insert(c.stage->id + c.vehicle->id + c.twistName());
    }
    CHECK(combos.size() > 20);
    CHECK(todayUtc() > 20260000 && todayUtc() < 99991232);

    Progress p;
    p.recordDaily(20261215, 300.0f);
    p.recordDaily(20261215, 120.0f);
    Progress loaded;
    loaded.deserialize(p.serialize());
    CHECK(loaded.dailyBest(20261215) == 300.0f);
    CHECK(loaded.dailyBest(20261216) == 0.0f);  // a new day starts from scratch
}

TEST("missions pay once and are replaced; achievements pay once; both are saved")
{
    Progress p;
    CHECK(makeMission(p.missions[1]).kind == MissionKind::Flips);
    RunResult r;
    r.backFlips = 9;  // enough for the flips mission, nothing else
    unsigned fresh = 0;
    const auto done = completeMissions(p, r, fresh);
    CHECK(done.size() == 1 && p.coins == done[0].reward && p.missionsDone == 1);
    CHECK(fresh == 2u && p.missions[1] == 3);
    // The replacement is a different kind and waits for the next run.
    CHECK(makeMission(p.missions[1]).kind != makeMission(p.missions[0]).kind);
    CHECK(completeMissions(p, r, fresh).empty());

    p.stats.runs = 1;
    CHECK(claimAchievements(p).size() == 1 && p.achieved("first_run"));
    CHECK(claimAchievements(p).empty());

    Progress loaded;
    loaded.deserialize(p.serialize());
    CHECK(loaded.missions == p.missions && loaded.nextMission == p.nextMission && loaded.missionsDone == 1);
    CHECK(loaded.achieved("first_run") && !loaded.achieved("regular"));
}
