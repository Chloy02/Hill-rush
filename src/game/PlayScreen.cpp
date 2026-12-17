// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/Log.hpp"
#include "core/Math.hpp"
#include "core/Paths.hpp"
#include "game/Draw.hpp"
#include "game/Hud.hpp"
#include "game/LiveRun.hpp"
#include "game/Screens.hpp"
#include "sim/Bot.hpp"
#include "sim/Daily.hpp"
#include "sim/Ghost.hpp"
#include "sim/Missions.hpp"
#include "sim/Session.hpp"

#include <cmath>
#include <cstdio>
#include <optional>

namespace hr {

namespace {

// Daily runs pay coins but no level rewards (levels belong to the stage), so
// they start as if every level were already paid.
constexpr int kNoLevels = 1 << 20;

class PlayScreen : public Screen {
public:
    PlayScreen(App& app, const StageDef& stage, const VehicleDef& vehicle,
               std::optional<DailyChallenge> daily = std::nullopt)
        : Screen(app), daily_(daily), dailyStage_(daily ? daily->stageDef() : StageDef{}),
          stage_(daily ? dailyStage_ : stage), vehicle_(vehicle)
    {
        // The autopilot, and --play with content the player hasn't bought, are
        // test drives: fully playable, but nothing is banked into the save.
        // The daily challenge is open to everyone, whatever they have unlocked.
        const Progress& p = app_.progress();
        testDrive_ = app_.options().autoplay ||
                     (!daily_ && (!p.stageUnlocked(stage.id) || !p.vehicleUnlocked(vehicle.id)));
        restart();
        app_.audio().setMusicDuck(0.45f);
    }

    ~PlayScreen() override
    {
        bank();
        app_.audio().setEngine(false, 0.0f, 0.0f);
        app_.audio().setMusicDuck(1.0f);
    }

    const char* name() const override
    {
        if (showResults_) return "results";
        return paused_ ? "pause" : "play";
    }

    void update(float dt) override;
    void fixedUpdate() override;
    void draw() override;
    std::string telemetry() const override;

private:
    void restart();
    void bank();
    void drawPause();
    void drawResults();
    void drawTutorial();
    std::string ghostPath() const;
    void loadGhost();
    void saveGhost(float distance);

    std::optional<DailyChallenge> daily_;
    StageDef dailyStage_;  // today's twist applied; stage_ points here on daily runs
    const StageDef& stage_;
    const VehicleDef& vehicle_;
    std::unique_ptr<LiveRun> run_;
    Bot bot_;
    InputState input_;
    bool paused_ = false;
    bool banked_ = false;
    bool showResults_ = false;
    bool debug_ = false;
    float resultsTimer_ = 0.0f;  // time since the results panel appeared
    float endDelay_ = 0.0f;      // time since the run ended
    float time_ = 0.0f;
    RunResult final_;
    bool recordBroken_ = false;
    bool tutorial_ = false;  // first ever run: explain the controls
    Difficulty difficulty_ = Difficulty::Easy;  // fixed for the run, even if Settings change
    bool testDrive_ = false;  // nothing gets saved
    Ghost ghost_;             // the best run, replayed see-through
    const VehicleDef* ghostDef_ = nullptr;  // null: no ghost to show
    std::string ghostFile_;   // which file ghost_ came from
    Ghost recording_;         // this run, saved as the ghost if it beats the best
    std::vector<OtherCar> others_;  // reused every frame
    unsigned freshMissions_ = 0;    // mission slots handed out this run (they count from the next)
    int rewardCount_ = 0;           // missions and achievements finished this run
    long long rewardCoins_ = 0;     // ...and what they paid
};

void PlayScreen::restart()
{
    bank();
    Progress& p = app_.progress();
    tutorial_ = p.stats.runs == 0 && !app_.options().autoplay;
    difficulty_ = daily_ ? kDailyDifficulty : p.settings.difficulty;
    const float best = daily_ ? p.dailyBest(daily_->date) : p.best(stage_.id, vehicle_.id, difficulty_);
    run_ = std::make_unique<LiveRun>(app_, stage_, difficulty_, vehicle_,
                                     daily_ ? kStockLevels : p.upgrades(vehicle_.id), best,
                                     daily_ ? kNoLevels : p.levelsCompleted(stage_.id, difficulty_));
    bot_ = Bot();
    bot_.setStunts(app_.options().stunts);
    input_ = {};
    paused_ = false;
    banked_ = false;
    showResults_ = false;
    resultsTimer_ = 0.0f;
    endDelay_ = 0.0f;
    recordBroken_ = false;
    freshMissions_ = 0;
    rewardCount_ = 0;
    rewardCoins_ = 0;
    if (ghostPath() != ghostFile_) loadGhost();
    recording_ = Ghost{};
    recording_.vehicle = vehicle_.id;
    recording_.record(0, run_->session());

    char goal[96];
    if (daily_) {
        std::snprintf(goal, sizeof(goal), "DAILY: %s", daily_->twistName());
        run_->hud().shout(goal, {120, 230, 255, 255}, 2.2f);
        if (best > 0.0f) std::snprintf(goal, sizeof(goal), "DAILY: %s      BEST TODAY %dm", daily_->twistName(), static_cast<int>(best));
        else std::snprintf(goal, sizeof(goal), "DAILY CHALLENGE: %s", daily_->twistName());
        run_->hud().setGoalLine(goal);
        return;
    }
    std::snprintf(goal, sizeof(goal), "LEVEL %d: REACH %dm", run_->session().levelsCompleted() + 1,
                  static_cast<int>(run_->session().nextLevelDistance()));
    run_->hud().shout(goal, {255, 236, 140, 255}, 2.2f);
}

std::string PlayScreen::ghostPath() const
{
    const std::string name =
        daily_ ? "daily" : stage_.id + "-" + vehicle_.id + "-" + difficultyDef(difficulty_).key;
    return paths::dataDir() + "/ghosts/" + name + ".ghost";
}

void PlayScreen::loadGhost()
{
    ghostFile_ = ghostPath();
    ghost_ = Ghost{};
    ghostDef_ = nullptr;
    // The daily ghost belongs to the day it was driven; the save knows if that is today.
    if (daily_ && app_.progress().dailyBest(daily_->date) <= 0.0f) return;
    std::string data;
    if (!paths::readFile(ghostFile_, data) || !Ghost::deserialize(data, ghost_)) return;
    ghostDef_ = findVehicle(ghost_.vehicle);
    // Recorded before the car's shape changed (or garbage): don't draw it.
    if (ghostDef_ && ghostDef_->wheels.size() != ghost_.frames.front().wheels.size()) ghostDef_ = nullptr;
}

void PlayScreen::saveGhost(float distance)
{
    if (recording_.frames.size() < 2) return;
    recording_.distance = distance;
    if (!paths::ensureDir(paths::dataDir() + "/ghosts") ||
        !paths::writeFileAtomic(ghostPath(), recording_.serialize())) {
        LOG_WARN("Could not save the ghost to %s", ghostPath().c_str());
    }
    ghost_ = std::move(recording_);  // race it from the next run on, no reload needed
    ghostDef_ = &vehicle_;
    ghostFile_ = ghostPath();
    recording_ = Ghost{};
}

void PlayScreen::bank()
{
    if (banked_ || !run_) return;
    banked_ = true;
    const RunResult& r = run_->session().result();
    final_ = r;
    // A run abandoned on the start line isn't worth a stats entry.
    if (r.distance < 5.0f && r.totalCoins() == 0) return;
    if (testDrive_) {
        LOG_INFO("Test drive over: %.0fm, %lld coins (not saved)", r.distance, r.totalCoins());
        return;
    }
    Progress& p = app_.progress();
    const float previousBest = daily_ ? p.dailyBest(daily_->date) : p.best(stage_.id, vehicle_.id, difficulty_);
    p.coins += r.totalCoins();
    if (daily_) {
        p.recordDaily(daily_->date, r.distance);
    } else {
        p.recordDistance(stage_.id, vehicle_.id, r.distance, difficulty_);
        p.setLevelsCompleted(stage_.id, run_->session().levelsCompleted(), difficulty_);
    }
    p.stats.runs++;
    p.stats.totalDistance += r.distance;
    p.stats.totalCoins += r.totalCoins();
    p.stats.flips += r.flips();
    for (const AchievementDef* a : claimAchievements(p)) {
        rewardCount_++;
        rewardCoins_ += a->reward;
        LOG_INFO("Achievement: %s (+%d)", a->name, a->reward);
    }
    app_.saveProgress();
    if (r.distance > previousBest) saveGhost(r.distance);
    final_ = r;
    recordBroken_ = r.distance > previousBest && previousBest > 0.0f;
    LOG_INFO("Banked run: %.0fm, +%lld coins (balance %lld)", r.distance, r.totalCoins(), p.coins);
}

void PlayScreen::update(float dt)
{
    Input& in = app_.input();
    Ui& ui = app_.ui();
    time_ += dt;

    if (in.pressed(Action::Debug)) debug_ = !debug_;

    // Auto-pause when the window loses focus (not once the run is over:
    // the results screen takes over from there).
    const Session& session = run_->session();
    const bool runOver = session.isOver();
    if (!IsWindowFocused() && !runOver && !app_.options().autoplay && app_.options().script.empty()) paused_ = true;

    if (!runOver) {
        const bool pauseClicked = in.mousePressed() && CheckCollisionPointRec(in.mouse(), Hud::pauseButton(ui));
        if (in.pressed(Action::Pause) || pauseClicked) {
            paused_ = !paused_;
            app_.audio().play(Sfx::Click);
        }
    }

    // Pedals: keyboard/gamepad plus the on-screen pedals (mouse/touch).
    float gas = in.gas();
    float brake = in.brake();
    float special = in.special();
    if (in.mouseDown() && !paused_) {
        if (CheckCollisionPointRec(in.mouse(), Hud::gasPedal(ui))) gas = 1.0f;
        if (CheckCollisionPointRec(in.mouse(), Hud::brakePedal(ui))) brake = 1.0f;
        if ((session.hasThrusters() || session.hasNitro()) &&
            CheckCollisionPointRec(in.mouse(), Hud::specialPedal(ui))) {
            special = 1.0f;
        }
    }
    if (!app_.options().autoplay) input_ = {gas, brake, special};

    if (!paused_) run_->update(dt);

    const bool engineRunning = !paused_ && !session.isOver() && session.state() == RunState::Running;
    app_.audio().setEngine(engineRunning, session.engineRpm(), session.throttle(), engineVoiceFor(vehicle_.id),
                           session.boosting() ? 1.0f : 0.0f, session.thrusting());

    if (runOver && !showResults_) {
        endDelay_ += dt;
        if (endDelay_ > 0.5f) {
            showResults_ = true;
            paused_ = false;
            resultsTimer_ = 0.0f;  // drives the fade-in and the input guard below
            bank();
            app_.audio().play(recordBroken_ ? Sfx::Fanfare : Sfx::GameOver);
            ui.setFocus("retry");
        }
    }

    if (showResults_) {
        resultsTimer_ += dt;
        if (in.pressed(Action::Restart)) restart();
        if (app_.options().autoplay && resultsTimer_ > 3.0f) restart();
    } else if (paused_ && in.pressed(Action::Restart)) {
        restart();
    }
}

void PlayScreen::fixedUpdate()
{
    if (paused_ || showResults_ || run_->session().isOver()) return;
    if (app_.options().autoplay) input_ = bot_.think(run_->session());
    run_->step(input_);
    recording_.record(run_->steps(), run_->session());
    if (testDrive_) return;
    // Missions are checked live, so the banner shows the moment one is done.
    for (const Mission& m : completeMissions(app_.progress(), run_->session().result(), freshMissions_)) {
        rewardCount_++;
        rewardCoins_ += m.reward;
        run_->hud().shout("MISSION COMPLETE  +" + formatThousands(m.reward), {150, 245, 110, 255}, 2.2f);
        app_.audio().play(Sfx::LuckyFuel);
        app_.saveProgress();
    }
}

void PlayScreen::draw()
{
    Ui& ui = app_.ui();
    const bool frozen = paused_ || showResults_;
    others_.clear();
    const bool showGhost = ghostDef_ && app_.progress().settings.showGhost;
    if (showGhost) {
        // Match our own car, which is drawn between the last two physics steps.
        const float t = run_->session().time() - (frozen ? 0.0f : (1.0f - app_.interpolation()) * kFixedDt);
        others_.push_back({ghostDef_, ghost_.at(t), 0.45f});
    }
    run_->drawWorld(time_, frozen, debug_, others_);
    if (showGhost && !showResults_) {
        char tag[32];
        std::snprintf(tag, sizeof(tag), "BEST %dm", static_cast<int>(ghost_.distance));
        const Vector2 at = run_->view().toScreen(b2Add(others_.front().pose.chassis.p, {0.0f, 1.8f}));
        ui.text(tag, at, ui.px(20), draw::withAlpha(WHITE, 0.7f), Align::Center);
    }

    if (!showResults_) {
        const bool gasDown = input_.gas > 0.0f;
        const bool brakeDown = input_.brake > 0.0f;
        const bool specialDown = input_.special > 0.0f;
        run_->hud().draw(run_->session(), ui, gasDown, brakeDown, true, specialDown);
        if (tutorial_) drawTutorial();
        if (testDrive_) {
            float y = 122.0f;
            if (run_->session().hasNitro()) y += 34.0f;
            if (run_->session().vehicle().hasRollCage()) y += 32.0f;
            ui.text(app_.options().autoplay ? "AUTOPILOT - TEST DRIVE" : "TEST DRIVE - progress not saved",
                    {ui.px(20), ui.px(y)}, ui.px(22), {255, 200, 120, 255}, Align::Left);
        }
    }
    if (debug_) {
        char line[160];
        const Vehicle& v = run_->session().vehicle();
        std::snprintf(line, sizeof(line), "x=%.1f y=%.1f v=%.1fm/s ang=%.2f spin=%.2f rpm=%.2f particles=%zu",
                      v.position().x, v.position().y, v.speed(), v.angle(), v.angularVelocity(),
                      run_->session().engineRpm(), run_->particles().count());
        ui.text(line, {ui.px(16), ui.height() - ui.px(200)}, ui.px(20), WHITE, Align::Left);
    }
    if (showResults_) drawResults();
    else if (paused_) drawPause();
}

void PlayScreen::drawTutorial()
{
    // Fades out after the first stretch of road.
    const float t = run_->session().time();
    const float alpha = clampf(std::fmin((14.0f - t) / 2.0f, (70.0f - run_->session().distance()) / 15.0f), 0.0f, 1.0f);
    if (alpha <= 0.0f) return;
    Ui& ui = app_.ui();
    const Rectangle r = ui.anchored(0.5f, 1.0f, 0, -150, 780, 138);
    DrawRectangleRounded(r, 0.3f, 8, draw::withAlpha({20, 22, 34, 255}, 0.75f * alpha));
    const Color white = draw::withAlpha(WHITE, alpha);
    const Color gold = draw::withAlpha({255, 214, 60, 255}, alpha);
    const Color cyan = draw::withAlpha({120, 230, 255, 255}, alpha);
    ui.text("Hold RIGHT (or D) to drive  -  LEFT (or A) brakes and reverses", {r.x + r.width * 0.5f, r.y + ui.px(12)},
            ui.px(25), white, Align::Center);
    ui.text("In the air: RIGHT tips you back, LEFT tips you forward", {r.x + r.width * 0.5f, r.y + ui.px(42)},
            ui.px(23), gold, Align::Center);
    ui.text("Press SPACE for Nitro Boost (or Moonlander Thrusters)", {r.x + r.width * 0.5f, r.y + ui.px(72)},
            ui.px(22), cyan, Align::Center);
    ui.text("Grab fuel cans and never land on your head!", {r.x + r.width * 0.5f, r.y + ui.px(102)}, ui.px(21), white,
            Align::Center);
}

void PlayScreen::drawPause()
{
    Ui& ui = app_.ui();
    DrawRectangle(0, 0, static_cast<int>(ui.width()) + 1, static_cast<int>(ui.height()) + 1, draw::withAlpha(BLACK, 0.5f));
    const Rectangle panel = ui.centered(0, 0, 420, 430);
    ui.panel(panel, {44, 52, 74, 245}, {30, 26, 38, 255});
    ui.text("PAUSED", {panel.x + panel.width * 0.5f, panel.y + ui.px(24)}, ui.px(54), WHITE, Align::Center);
    ui.setDefaultFocus("resume");
    if (ui.button("resume", ui.centered(0, -60, 300, 64), "RESUME", ButtonKind::Go)) paused_ = false;
    if (ui.button("restart", ui.centered(0, 16, 300, 64), "RESTART", ButtonKind::Normal)) restart();
    if (ui.button("garage", ui.centered(0, 92, 300, 64), "GARAGE", ButtonKind::Info)) {
        app_.showGarage();
        return;
    }
    if (ui.button("menu", ui.centered(0, 168, 300, 64), "MAIN MENU", ButtonKind::Back)) app_.showTitle();
}

void PlayScreen::drawResults()
{
    Ui& ui = app_.ui();
    const float fadeIn = clampf(resultsTimer_ * 3.0f, 0.0f, 1.0f);
    DrawTexturePro(app_.assets().vignette, {0, 0, 256, 256}, {0, 0, ui.width(), ui.height()}, {0, 0}, 0.0f,
                   draw::withAlpha(WHITE, fadeIn));
    DrawRectangle(0, 0, static_cast<int>(ui.width()) + 1, static_cast<int>(ui.height()) + 1,
                  draw::withAlpha(BLACK, 0.35f * fadeIn));

    const Rectangle panel = ui.centered(0, -10, 620, 560);
    ui.panel(panel, {44, 52, 74, 245}, {30, 26, 38, 255});
    const float cx = panel.x + panel.width * 0.5f;
    const RunResult& r = final_;
    const bool crashed = r.reason == EndReason::DriverDown;
    ui.text(crashed ? "DRIVER DOWN" : "OUT OF FUEL", {cx, panel.y + ui.px(18)}, ui.px(56),
            crashed ? Color{255, 96, 80, 255} : Color{255, 170, 70, 255}, Align::Center);

    char line[128];
    std::snprintf(line, sizeof(line), "%dm", static_cast<int>(r.distance));
    ui.text(line, {cx, panel.y + ui.px(84)}, ui.px(72), WHITE, Align::Center);
    std::snprintf(line, sizeof(line), "%s%s  -  %s  -  %s", daily_ ? "DAILY: " : "", stage_.name.c_str(),
                  vehicle_.name.c_str(), daily_ ? daily_->twistName() : difficultyDef(difficulty_).name);
    ui.text(line, {cx, panel.y + ui.px(160)}, ui.px(24), {200, 210, 230, 255}, Align::Center);
    if (testDrive_) {
        ui.text("TEST DRIVE - progress not saved", {cx, panel.y + ui.px(194)}, ui.px(26), {255, 200, 120, 255},
                Align::Center);
    } else if (recordBroken_) {
        const float pulse = 1.0f + 0.06f * std::sin(time_ * 6.0f);
        ui.text(daily_ ? "NEW DAILY BEST!" : "NEW RECORD!", {cx, panel.y + ui.px(190)}, ui.px(36) * pulse,
                {255, 214, 60, 255}, Align::Center);
    } else if (daily_) {
        std::snprintf(line, sizeof(line), "BEST TODAY %dm", static_cast<int>(app_.progress().dailyBest(daily_->date)));
        ui.text(line, {cx, panel.y + ui.px(194)}, ui.px(28), {255, 230, 140, 255}, Align::Center);
    } else {
        std::snprintf(line, sizeof(line), "BEST %dm",
                      static_cast<int>(app_.progress().best(stage_.id, vehicle_.id, difficulty_)));
        ui.text(line, {cx, panel.y + ui.px(194)}, ui.px(28), {255, 230, 140, 255}, Align::Center);
    }

    float y = panel.y + ui.px(244);
    auto row = [&](const char* label, const std::string& value, Color color) {
        ui.text(label, {panel.x + ui.px(60), y}, ui.px(28), {220, 226, 240, 255}, Align::Left);
        ui.text(value.c_str(), {panel.x + panel.width - ui.px(60), y}, ui.px(28), color, Align::Right);
        y += ui.px(38);
    };
    row("Coins collected", "+" + formatThousands(r.pickupCoins), {255, 230, 120, 255});
    if (r.wheelies > 0 && r.neckFlips > 0) {
        std::snprintf(line, sizeof(line), "Tricks (air x%d  flip x%d  wheelie x%d  neck x%d)", r.airTimes, r.flips(),
                      r.wheelies, r.neckFlips);
    } else if (r.wheelies > 0) {
        std::snprintf(line, sizeof(line), "Tricks  (air x%d  flips x%d  wheelie x%d)", r.airTimes, r.flips(),
                      r.wheelies);
    } else {
        std::snprintf(line, sizeof(line), "Tricks  (air x%d  flips x%d  neck x%d)", r.airTimes, r.flips(),
                      r.neckFlips);
    }
    row(line, "+" + formatThousands(r.bonusCoins), {150, 220, 255, 255});
    if (r.levelCoins > 0) {
        std::snprintf(line, sizeof(line), "Level rewards  (x%d)", r.levelsReached);
        row(line, "+" + formatThousands(r.levelCoins), {150, 240, 130, 255});
    }
    if (rewardCount_ > 0) {
        std::snprintf(line, sizeof(line), "Missions & achievements  (x%d)", rewardCount_);
        row(line, "+" + formatThousands(rewardCoins_), {150, 240, 130, 255});
    }
    DrawLineEx({panel.x + ui.px(50), y + ui.px(4)}, {panel.x + panel.width - ui.px(50), y + ui.px(4)}, ui.px(3),
               {90, 100, 130, 255});
    y += ui.px(14);
    ui.text("TOTAL", {panel.x + ui.px(60), y}, ui.px(36), WHITE, Align::Left);
    ui.text(("+" + formatThousands(r.totalCoins() + rewardCoins_)).c_str(), {panel.x + panel.width - ui.px(60), y},
            ui.px(36), {255, 214, 60, 255}, Align::Right);

    if (resultsTimer_ < 0.4f) return;  // ignore inputs held over from driving
    ui.setDefaultFocus("retry");
    if (ui.button("garage", ui.centered(-200, 222, 180, 66), "GARAGE", ButtonKind::Info)) {
        app_.showGarage();
        return;
    }
    if (ui.button("retry", ui.centered(0, 222, 180, 66), "RETRY", ButtonKind::Go)) {
        restart();
        return;
    }
    if (ui.button("menu", ui.centered(200, 222, 180, 66), "MENU", ButtonKind::Back)) app_.showTitle();
}

std::string PlayScreen::telemetry() const
{
    const Session& session = run_->session();
    const Vehicle& v = session.vehicle();
    char buf[320];
    const char* state = session.state() == RunState::Running ? "running"
                        : session.state() == RunState::Crashed ? "crashed" : "outoffuel";
    std::snprintf(buf, sizeof(buf),
                  "{\"stage\":\"%s\",\"vehicle\":\"%s\",\"x\":%.1f,\"y\":%.1f,\"speed\":%.1f,\"angle\":%.2f,"
                  "\"fuel\":%.2f,\"coins\":%lld,\"distance\":%.1f,\"run\":\"%s\",\"airborne\":%s,\"paused\":%s,"
                  "\"particles\":%zu}",
                  stage_.id.c_str(), vehicle_.id.c_str(), v.position().x, v.position().y, v.speed(), v.angle(),
                  session.fuel(), session.coins(), session.distance(), state, session.airborne() ? "true" : "false",
                  paused_ ? "true" : "false", run_->particles().count());
    return buf;
}

} // namespace

std::unique_ptr<Screen> makePlayScreen(App& app, const std::string& stageId, const std::string& vehicleId)
{
    const StageDef* stage = findStage(stageId);
    const VehicleDef* vehicle = findVehicle(vehicleId);
    if (!stage) stage = &stages().front();
    if (!vehicle) vehicle = &vehicles().front();
    return std::make_unique<PlayScreen>(app, *stage, *vehicle);
}

std::unique_ptr<Screen> makeDailyPlayScreen(App& app)
{
    const DailyChallenge daily = dailyChallenge(todayUtc());
    return std::make_unique<PlayScreen>(app, *daily.stage, *daily.vehicle, daily);
}

} // namespace hr
