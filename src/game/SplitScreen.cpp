// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/Math.hpp"
#include "game/Draw.hpp"
#include "game/Hud.hpp"
#include "game/LiveRun.hpp"
#include "game/OnlineUi.hpp"
#include "game/Screens.hpp"
#include "game/WorldView.hpp"
#include "sim/Bot.hpp"

#include <array>
#include <cmath>
#include <cstdio>

namespace hr {

namespace {

// Two players on one computer: each drives in their own physics world (like
// an online race) and sees the other's car; the window is split top/bottom or
// side by side (Settings::splitSideBySide).
constexpr float kCountdown = 3.0f;
constexpr float kFinishGrace = 30.0f;  // like online races
constexpr int kNoLevels = 1 << 20;     // party races pay no level rewards
constexpr float kBarHeight = 50.0f;    // logical px: the race bar (between the halves, or along the bottom)
constexpr float kDivider = 6.0f;       // logical px between side-by-side halves
const std::array<int, 5> kGoals{500, 1000, 2000, 5000, 0};
const Color kInk{36, 26, 34, 255};

float padTrigger(int pad, int axis)
{
    if (!IsGamepadAvailable(pad)) return 0.0f;
    const float t = (GetGamepadAxisMovement(pad, axis) + 1.0f) * 0.5f;  // triggers rest at -1
    return t > 0.08f ? t : 0.0f;
}

bool padDown(int pad, int button) { return IsGamepadAvailable(pad) && IsGamepadButtonDown(pad, button); }

// Player 1: A / D / W and the first gamepad. Player 2: arrow keys and the second.
InputState readPlayer(int i)
{
    const bool p1 = i == 0;
    InputState in;
    in.gas = std::fmax(IsKeyDown(p1 ? KEY_D : KEY_RIGHT) || padDown(i, GAMEPAD_BUTTON_RIGHT_FACE_DOWN) ? 1.0f : 0.0f,
                       padTrigger(i, GAMEPAD_AXIS_RIGHT_TRIGGER));
    in.brake = std::fmax(IsKeyDown(p1 ? KEY_A : KEY_LEFT) || padDown(i, GAMEPAD_BUTTON_RIGHT_FACE_LEFT) ? 1.0f : 0.0f,
                         padTrigger(i, GAMEPAD_AXIS_LEFT_TRIGGER));
    in.special = IsKeyDown(p1 ? KEY_W : KEY_UP) || padDown(i, GAMEPAD_BUTTON_RIGHT_FACE_UP) ? 1.0f : 0.0f;
    return in;
}

const char* playerName(int i) { return i == 0 ? "P1" : "P2"; }

class SplitRaceScreen : public Screen {
public:
    SplitRaceScreen(App& app, const StageDef& stage, const VehicleDef& car1, const VehicleDef& car2, int goal,
                    bool sideBySide)
        : Screen(app), stage_(stage), cars_{&car1, &car2}, goal_(goal), side_(sideBySide)
    {
        start();
        app_.audio().setMusicDuck(0.45f);
    }

    ~SplitRaceScreen() override
    {
        app_.audio().setEngine(false, 0.0f, 0.0f);
        app_.audio().setMusicDuck(1.0f);
    }

    const char* name() const override
    {
        if (results_) return "split-results";
        return paused_ ? "split-pause" : "split-race";
    }

    void update(float dt) override;
    void fixedUpdate() override;
    void draw() override;

private:
    struct Racer {
        std::unique_ptr<LiveRun> run;
        Bot bot;
        bool done = false;
        float finishTime = -1.0f;  // race seconds when they crossed the line
    };

    void start();
    float distance(int i) const { return racers_[static_cast<size_t>(i)].run->session().distance(); }
    bool ahead(int a, int b) const;
    int placeOf(int i) const { return ahead(1 - i, i) ? 2 : 1; }
    Rectangle viewOf(int i) const;
    Rectangle barRect() const;
    void drawTag(int i);
    void drawPlayerHud(int i);
    void drawBar();
    void drawPause();
    void drawResults();

    const StageDef& stage_;
    std::array<const VehicleDef*, 2> cars_;
    int goal_;
    bool side_;  // side by side instead of top/bottom
    std::array<Racer, 2> racers_;
    std::array<InputState, 2> input_{};
    std::vector<OtherCar> others_;  // reused every frame
    float countdown_ = kCountdown;
    int lastCount_ = 0;
    float raceTime_ = 0.0f;
    float graceLeft_ = -1.0f;  // after the first finisher, the other's time to finish
    float time_ = 0.0f;
    float resultsTimer_ = 0.0f;
    bool paused_ = false;
    bool results_ = false;
};

void SplitRaceScreen::start()
{
    const Progress& p = app_.progress();
    for (int i = 0; i < 2; ++i) {
        Racer& r = racers_[static_cast<size_t>(i)];
        r = Racer{};
        // A shared save: both players drive with its upgrades. Nothing is banked afterwards.
        r.run = std::make_unique<LiveRun>(app_, stage_, p.settings.difficulty, *cars_[static_cast<size_t>(i)],
                                          p.upgrades(cars_[static_cast<size_t>(i)]->id), 0.0f, kNoLevels);
        r.run->view().setViewport(viewOf(i));
    }
    input_ = {};
    countdown_ = kCountdown;
    lastCount_ = 0;
    raceTime_ = 0.0f;
    graceLeft_ = -1.0f;
    paused_ = false;
    results_ = false;
}

bool SplitRaceScreen::ahead(int a, int b) const
{
    const Racer& ra = racers_[static_cast<size_t>(a)];
    const Racer& rb = racers_[static_cast<size_t>(b)];
    const bool fa = ra.finishTime >= 0.0f;
    const bool fb = rb.finishTime >= 0.0f;
    if (fa != fb) return fa;
    if (fa) return ra.finishTime < rb.finishTime;
    return distance(a) > distance(b);
}

Rectangle SplitRaceScreen::viewOf(int i) const
{
    const Ui& ui = app_.ui();
    const float bar = ui.px(kBarHeight);
    if (side_) {
        const float half = (ui.width() - ui.px(kDivider)) * 0.5f;
        return {i == 0 ? 0.0f : half + ui.px(kDivider), 0.0f, half, ui.height() - bar};
    }
    const float half = (ui.height() - bar) * 0.5f;
    return {0.0f, i == 0 ? 0.0f : half + bar, ui.width(), half};
}

Rectangle SplitRaceScreen::barRect() const
{
    const Ui& ui = app_.ui();
    const float bar = ui.px(kBarHeight);
    return {0.0f, side_ ? ui.height() - bar : viewOf(0).height, ui.width(), bar};
}

void SplitRaceScreen::update(float dt)
{
    time_ += dt;
    Input& in = app_.input();
    if (!results_ && in.pressed(Action::Pause)) {
        paused_ = !paused_;
        app_.audio().play(Sfx::Click);
    }

    // 3, 2, 1, GO.
    if (!paused_ && !results_ && countdown_ > 0.0f) {
        countdown_ -= dt;
        const int count = static_cast<int>(std::ceil(countdown_));
        if (count != lastCount_ && count > 0) app_.audio().play(Sfx::Click, 0.8f + 0.1f * static_cast<float>(3 - count));
        if (count <= 0 && lastCount_ > 0) app_.audio().play(Sfx::Buy, 1.2f);
        lastCount_ = count;
    }

    const bool racing = !paused_ && !results_ && countdown_ <= 0.0f;
    for (int i = 0; i < 2; ++i) {
        Racer& r = racers_[static_cast<size_t>(i)];
        r.run->view().setViewport(viewOf(i));  // follows window resizes
        if (!paused_) r.run->update(dt);
        input_[static_cast<size_t>(i)] = racing && !r.done ? readPlayer(i) : InputState{};
    }
    if (results_) resultsTimer_ += dt;

    // shortcut: one engine voice for both cars, following the busier one; give each its own if players ask.
    const Session& a = racers_[0].run->session();
    const Session& b = racers_[1].run->session();
    const bool running = racing && (a.state() == RunState::Running || b.state() == RunState::Running);
    app_.audio().setEngine(running, std::fmax(a.engineRpm(), b.engineRpm()), std::fmax(a.throttle(), b.throttle()),
                           engineVoiceFor(cars_[0]->id));
}

void SplitRaceScreen::fixedUpdate()
{
    if (paused_ || results_ || countdown_ > 0.0f) return;
    raceTime_ += kFixedDt;
    for (int i = 0; i < 2; ++i) {
        Racer& r = racers_[static_cast<size_t>(i)];
        Session& s = r.run->session();
        if (s.isOver()) {  // crashed or ran dry: watching now
            r.done = true;
            continue;
        }
        const bool bot = app_.options().autoplay;
        r.run->step(r.done ? InputState{} : (bot ? r.bot.think(s) : input_[static_cast<size_t>(i)]));
        if (!r.done && goal_ > 0 && s.distance() >= static_cast<float>(goal_)) {
            r.done = true;
            r.finishTime = raceTime_;
            if (graceLeft_ < 0.0f) graceLeft_ = kFinishGrace;
            app_.audio().play(Sfx::Fanfare);
        }
    }
    if (graceLeft_ >= 0.0f) {
        graceLeft_ -= kFixedDt;
        if (graceLeft_ <= 0.0f) racers_[0].done = racers_[1].done = true;
    }
    if (racers_[0].done && racers_[1].done) {
        results_ = true;
        resultsTimer_ = 0.0f;
        app_.audio().play(Sfx::GameOver);
        app_.ui().setFocus("rematch");
    }
}

void SplitRaceScreen::draw()
{
    const bool frozen = paused_ || results_;
    for (int i = 0; i < 2; ++i) {
        const Racer& other = racers_[static_cast<size_t>(1 - i)];
        others_.clear();
        others_.push_back({cars_[static_cast<size_t>(1 - i)], other.run->pose(), 1.0f});
        racers_[static_cast<size_t>(i)].run->drawWorld(time_, frozen, false, others_);
        drawTag(i);
        drawPlayerHud(i);
    }
    drawBar();
    if (side_) {
        const Rectangle left = viewOf(0);
        DrawRectangle(static_cast<int>(left.width), 0, static_cast<int>(viewOf(1).x - left.width) + 1,
                      static_cast<int>(left.height), kInk);
    }

    Ui& ui = app_.ui();
    if (countdown_ > 0.0f || raceTime_ < 0.8f) {
        const int count = static_cast<int>(std::ceil(countdown_));
        char text[8];
        std::snprintf(text, sizeof(text), "%s", count > 0 ? std::to_string(count).c_str() : "GO!");
        for (int i = 0; i < 2; ++i) {
            const Rectangle v = viewOf(i);
            ui.text(text, {v.x + v.width * 0.5f, v.y + v.height * 0.5f - ui.px(60)}, ui.px(110), {255, 214, 60, 255},
                    Align::Center);
        }
    }
    if (results_) drawResults();
    else if (paused_) drawPause();
}

void SplitRaceScreen::drawTag(int i)
{
    Ui& ui = app_.ui();
    const Rectangle v = viewOf(i);
    const VehiclePose pose = racers_[static_cast<size_t>(1 - i)].run->pose();
    const b2Vec2 above{pose.chassis.p.x, std::fmax(pose.head.p.y, pose.chassis.p.y) + 0.9f};
    const Vector2 at = racers_[static_cast<size_t>(i)].run->view().toScreen(above);
    if (at.x < v.x + ui.px(40) || at.x > v.x + v.width - ui.px(40)) return;  // off this view: the bar shows the gap
    drawNameTag(ui, {at.x, clampf(at.y, v.y + ui.px(56), v.y + v.height - ui.px(20))}, playerName(1 - i),
                playerColor(static_cast<uint8_t>(1 - i)), 22.0f);
}

void SplitRaceScreen::drawPlayerHud(int i)
{
    Ui& ui = app_.ui();
    const Rectangle v = viewOf(i);
    const Racer& r = racers_[static_cast<size_t>(i)];
    const Session& s = r.run->session();
    const Color color = playerColor(static_cast<uint8_t>(i));
    char line[64];

    const Rectangle pill{v.x + ui.px(16), v.y + ui.px(12), ui.px(76), ui.px(46)};
    outlinedPill(ui, pill, color);
    ui.text(playerName(i), {pill.x + pill.width * 0.5f, pill.y + ui.px(5)}, ui.px(34), WHITE, Align::Center);

    const Rectangle tank{pill.x + pill.width + ui.px(16), v.y + ui.px(16), std::fmin(ui.px(190), v.width * 0.22f),
                         ui.px(16)};
    DrawRectangleRounded({tank.x - ui.px(3), tank.y - ui.px(3), tank.width + ui.px(6), tank.height + ui.px(6)}, 0.6f, 6,
                         kInk);
    const float fuel = clampf(s.fuel(), 0.0f, 1.0f);
    if (fuel > 0.0f) {
        DrawRectangleRounded({tank.x, tank.y, tank.width * fuel, tank.height}, 0.6f, 6,
                             fuel < 0.25f ? Color{240, 80, 60, 255} : Color{120, 210, 70, 255});
    }
    const Vector2 coin{tank.x + ui.px(10), tank.y + ui.px(36)};
    DrawCircleV(coin, ui.px(10), kInk);
    DrawCircleV(coin, ui.px(8), {255, 204, 40, 255});
    ui.text(formatThousands(s.coins()).c_str(), {coin.x + ui.px(16), coin.y - ui.px(13)}, ui.px(24), WHITE);

    std::snprintf(line, sizeof(line), "%dm", static_cast<int>(s.distance()));
    ui.text(line, {v.x + v.width * 0.5f, v.y + ui.px(8)}, ui.px(48), WHITE, Align::Center);

    const int place = placeOf(i);
    ui.text(placeText(place), {v.x + v.width - ui.px(20), v.y + ui.px(6)}, ui.px(52), placeColor(place), Align::Right);
    const int gap = static_cast<int>(std::fabs(distance(0) - distance(1)));
    if (r.finishTime >= 0.0f) std::snprintf(line, sizeof(line), "FINISHED  %s", raceTimeText(r.finishTime).c_str());
    else if (gap == 0) std::snprintf(line, sizeof(line), "LEVEL");
    else std::snprintf(line, sizeof(line), "%dm %s", gap, place == 1 ? "AHEAD" : "BEHIND");
    ui.text(line, {v.x + v.width - ui.px(20), v.y + ui.px(62)}, ui.px(22), {255, 230, 140, 255}, Align::Right);

    const char* status = nullptr;
    if (r.finishTime >= 0.0f) status = "FINISHED!";
    else if (s.state() == RunState::Crashed) status = "DRIVER DOWN";
    else if (s.state() == RunState::OutOfFuel) status = "OUT OF FUEL";
    if (status && !results_) {
        ui.text(status, {v.x + v.width * 0.5f, v.y + v.height * 0.5f - ui.px(40)}, ui.px(64), WHITE, Align::Center);
    }

    if (raceTime_ < 8.0f) {
        ui.text(i == 0 ? "P1 KEYS:  A = brake   D = gas   W = boost" : "P2 KEYS:  LEFT = brake   RIGHT = gas   UP = boost",
                {v.x + v.width - ui.px(20), v.y + v.height - ui.px(32)}, ui.px(20), WHITE, Align::Right);
    }
}

void SplitRaceScreen::drawBar()
{
    Ui& ui = app_.ui();
    const Rectangle bar = barRect();
    const float y = bar.y;
    const float h = bar.height;
    DrawRectangle(0, static_cast<int>(y), static_cast<int>(ui.width()) + 1, static_cast<int>(h) + 1, {32, 36, 52, 255});
    DrawRectangle(0, static_cast<int>(y), static_cast<int>(ui.width()) + 1, static_cast<int>(ui.px(3)), kInk);
    DrawRectangle(0, static_cast<int>(y + h - ui.px(3)), static_cast<int>(ui.width()) + 1, static_cast<int>(ui.px(3)),
                  kInk);
    ui.text(goalText(goal_).c_str(), {ui.px(24), y + ui.px(11)}, ui.px(26), WHITE);

    const float d0 = distance(0);
    const float d1 = distance(1);
    const float full = goal_ > 0 ? static_cast<float>(goal_) : std::fmax(50.0f, std::fmax(d0, d1) * 1.15f);
    const float x0 = ui.width() * 0.3f;
    const float x1 = ui.width() * 0.72f;
    const float mid = y + h * 0.5f;
    DrawLineEx({x0, mid}, {x1, mid}, ui.px(6), {90, 100, 130, 255});
    if (goal_ > 0) DrawLineEx({x1, mid - ui.px(14)}, {x1, mid + ui.px(14)}, ui.px(4), WHITE);
    for (int i = 0; i < 2; ++i) {
        const float x = x0 + (x1 - x0) * clampf((i == 0 ? d0 : d1) / full, 0.0f, 1.0f);
        const Vector2 c{x, mid + (i == 0 ? -ui.px(9) : ui.px(9))};
        DrawCircleV(c, ui.px(11), kInk);
        DrawCircleV(c, ui.px(9), playerColor(static_cast<uint8_t>(i)));
        ui.text(i == 0 ? "1" : "2", {c.x, c.y - ui.px(9)}, ui.px(16), WHITE, Align::Center);
    }

    char line[64];
    const int leader = ahead(0, 1) ? 0 : (ahead(1, 0) ? 1 : -1);
    if (graceLeft_ > 0.0f) std::snprintf(line, sizeof(line), "%s HAS %ds TO FINISH", playerName(1 - leader), static_cast<int>(std::ceil(graceLeft_)));
    else if (leader < 0) std::snprintf(line, sizeof(line), "NECK AND NECK");
    else std::snprintf(line, sizeof(line), "%s LEADS BY %dm", playerName(leader), static_cast<int>(std::fabs(d0 - d1)));
    ui.text(line, {ui.width() - ui.px(24), y + ui.px(11)}, ui.px(26),
            leader < 0 ? WHITE : playerColor(static_cast<uint8_t>(leader)), Align::Right);
}

void SplitRaceScreen::drawPause()
{
    Ui& ui = app_.ui();
    DrawRectangle(0, 0, static_cast<int>(ui.width()) + 1, static_cast<int>(ui.height()) + 1, draw::withAlpha(BLACK, 0.5f));
    const Rectangle panel = ui.centered(0, 0, 420, 350);
    ui.panel(panel, {44, 52, 74, 245}, {30, 26, 38, 255});
    ui.text("PAUSED", {panel.x + panel.width * 0.5f, panel.y + ui.px(24)}, ui.px(54), WHITE, Align::Center);
    ui.setDefaultFocus("resume");
    if (ui.button("resume", ui.centered(0, -30, 300, 64), "RESUME", ButtonKind::Go)) paused_ = false;
    if (ui.button("restart", ui.centered(0, 46, 300, 64), "RESTART", ButtonKind::Normal)) start();
    if (ui.button("menu", ui.centered(0, 122, 300, 64), "MAIN MENU", ButtonKind::Back)) app_.showTitle();
}

void SplitRaceScreen::drawResults()
{
    Ui& ui = app_.ui();
    DrawRectangle(0, 0, static_cast<int>(ui.width()) + 1, static_cast<int>(ui.height()) + 1,
                  draw::withAlpha(BLACK, 0.45f * clampf(resultsTimer_ * 3.0f, 0.0f, 1.0f)));
    const Rectangle panel = ui.centered(0, 0, 620, 400);
    ui.panel(panel, {44, 52, 74, 245}, {30, 26, 38, 255});
    const float cx = panel.x + panel.width * 0.5f;
    const int winner = ahead(0, 1) ? 0 : (ahead(1, 0) ? 1 : -1);
    char line[96];
    std::snprintf(line, sizeof(line), "%s", winner < 0 ? "DRAW!" : (winner == 0 ? "P1 WINS!" : "P2 WINS!"));
    ui.text(line, {cx, panel.y + ui.px(20)}, ui.px(64), winner < 0 ? WHITE : playerColor(static_cast<uint8_t>(winner)),
            Align::Center);

    float y = panel.y + ui.px(120);
    const std::array<int, 2> order = ahead(1, 0) ? std::array<int, 2>{1, 0} : std::array<int, 2>{0, 1};
    for (const int i : order) {
        const int place = placeOf(i);
        {
            const Racer& r = racers_[static_cast<size_t>(i)];
            const Session& s = r.run->session();
            const char* how = r.finishTime >= 0.0f ? nullptr
                              : s.state() == RunState::Crashed ? "DRIVER DOWN"
                              : s.state() == RunState::OutOfFuel ? "OUT OF FUEL" : "DID NOT FINISH";
            ui.text(placeText(place), {panel.x + ui.px(40), y}, ui.px(34), placeColor(place));
            std::snprintf(line, sizeof(line), "%s  %s", playerName(i), cars_[static_cast<size_t>(i)]->name.c_str());
            ui.text(line, {panel.x + ui.px(130), y}, ui.px(30), playerColor(static_cast<uint8_t>(i)));
            std::snprintf(line, sizeof(line), "%sm   %s", formatThousands(static_cast<long long>(s.distance())).c_str(),
                          how ? how : raceTimeText(r.finishTime).c_str());
            ui.text(line, {panel.x + panel.width - ui.px(40), y + ui.px(4)}, ui.px(26), WHITE, Align::Right);
            y += ui.px(54);
        }
    }
    ui.text("Party race: coins and records aren't saved", {cx, panel.y + ui.px(250)}, ui.px(20), {170, 180, 205, 255},
            Align::Center);

    if (resultsTimer_ < 0.6f) return;  // ignore pedals still held from the race
    ui.setDefaultFocus("rematch");
    if (ui.button("rematch", ui.centered(-120, 140, 220, 64), "REMATCH", ButtonKind::Go)) start();
    if (ui.button("menu", ui.centered(120, 140, 220, 64), "MENU", ButtonKind::Back)) app_.showTitle();
}

// Pick the stage, both cars, the race length and the layout.
class TwoPlayerSetupScreen : public Screen {
public:
    explicit TwoPlayerSetupScreen(App& app) : Screen(app)
    {
        const Progress& p = app_.progress();
        for (const StageDef& s : stages()) {
            if (p.stageUnlocked(s.id)) stages_.push_back(&s);
        }
        for (const VehicleDef& v : vehicles()) {
            if (p.vehicleUnlocked(v.id)) cars_.push_back(&v);
        }
        for (size_t i = 0; i < stages_.size(); ++i) {
            if (stages_[i]->id == p.selectedStage) stage_ = static_cast<int>(i);
        }
        for (size_t i = 0; i < cars_.size(); ++i) {
            if (cars_[i]->id == p.selectedVehicle) car_[0] = car_[1] = static_cast<int>(i);
        }
        // Stat bars are relative to the best car in the game (with this save's upgrades).
        for (const VehicleDef& v : vehicles()) {
            const Stats s = statsOf(v);
            for (size_t k = 0; k < 4; ++k) best_[k] = std::fmax(best_[k], s[k]);
        }
    }

    const char* name() const override { return "two-player"; }

    void update(float dt) override
    {
        time_ += dt;
        if (app_.input().pressed(Action::Back)) app_.showTitle();
    }

    void draw() override;

private:
    using Stats = std::array<float, 4>;  // power, top speed, grip, fuel

    Stats statsOf(const VehicleDef& v) const
    {
        const VehicleTuning t = computeTuning(v, app_.progress().upgrades(v.id));
        const float radius = v.wheels.empty() ? 0.4f : v.wheels.front().radius;
        return {t.motorTorque, t.maxWheelSpeed * radius, t.tireFriction, t.fuelSeconds};
    }

    void drawStageBanner(Ui& ui);
    void drawPlayerCard(Ui& ui, int i, Rectangle card);
    void drawKeycap(Ui& ui, Vector2 at, const char* key, const char* label, Color accent);
    void drawRaceLength(Ui& ui, Rectangle r);
    void drawLayoutPicker(Ui& ui, Rectangle r);
    bool clicked(Rectangle r) const
    {
        const Input& in = app_.input();
        return in.mousePressed() && CheckCollisionPointRec(in.mouse(), r);
    }

    std::vector<const StageDef*> stages_;
    std::vector<const VehicleDef*> cars_;
    Stats best_{1.0f, 1.0f, 1.0f, 1.0f};
    int stage_ = 0;
    std::array<int, 2> car_{0, 0};
    int goal_ = 1;  // 1,000 m
    float time_ = 0.0f;
};

void TwoPlayerSetupScreen::draw()
{
    Ui& ui = app_.ui();
    DrawRectangleGradientV(0, 0, static_cast<int>(ui.width()) + 1, static_cast<int>(ui.height()) + 1,
                           {38, 52, 92, 255}, {22, 28, 48, 255});
    drawScreenTitle(app_, "2 PLAYERS");
    if (ui.button("back", ui.anchored(0.0f, 0.0f, 24, 24, 140, 54), "BACK", ButtonKind::Back, true, 26)) {
        app_.showTitle();
        return;
    }

    drawStageBanner(ui);
    drawPlayerCard(ui, 0, ui.centered(-272, 52, 524, 300));
    drawPlayerCard(ui, 1, ui.centered(272, 52, 524, 300));

    const Color label{150, 165, 200, 255};
    const Rectangle raceLabel = ui.centered(-534, 228, 0, 0);
    const Rectangle screenLabel = ui.centered(46, 228, 0, 0);
    ui.text("RACE LENGTH", {raceLabel.x, raceLabel.y}, ui.px(18), label);
    ui.text("SCREEN", {screenLabel.x, screenLabel.y}, ui.px(18), label);
    drawRaceLength(ui, ui.centered(-254, 278, 560, 54));
    drawLayoutPicker(ui, ui.centered(130, 278, 168, 54));

    ui.setDefaultFocus("start");
    if (ui.button("start", ui.centered(420, 278, 260, 70), "START RACE", ButtonKind::Go, true, 34)) {
        app_.saveProgress();
        app_.switchTo(std::make_unique<SplitRaceScreen>(app_, *stages_[static_cast<size_t>(stage_)],
                                                        *cars_[static_cast<size_t>(car_[0])],
                                                        *cars_[static_cast<size_t>(car_[1])],
                                                        kGoals[static_cast<size_t>(goal_)],
                                                        app_.progress().settings.splitSideBySide));
    }
}

void TwoPlayerSetupScreen::drawStageBanner(Ui& ui)
{
    const StageDef& stage = *stages_[static_cast<size_t>(stage_)];
    const Rectangle r = ui.centered(0, -178, 1068, 128);
    DrawRectangleRounded({r.x - ui.px(4), r.y - ui.px(4), r.width + ui.px(8), r.height + ui.px(8)}, 0.16f, 8, kInk);
    drawStagePreview(stage, r, time_);
    // Readable text over the landscape: a dark fade from the left.
    DrawRectangleGradientH(static_cast<int>(r.x), static_cast<int>(r.y), static_cast<int>(r.width * 0.55f),
                           static_cast<int>(r.height), draw::withAlpha(BLACK, 0.62f), draw::withAlpha(BLACK, 0.0f));
    ui.text("STAGE", {r.x + ui.px(84), r.y + ui.px(16)}, ui.px(18), {255, 214, 60, 255});
    ui.text(stage.name.c_str(), {r.x + ui.px(84), r.y + ui.px(36)}, ui.px(46), WHITE);
    ui.text(stage.blurb.c_str(), {r.x + ui.px(84), r.y + ui.px(88)}, ui.px(18), {225, 230, 245, 255});
    char count[16];
    std::snprintf(count, sizeof(count), "%d / %zu", stage_ + 1, stages_.size());
    ui.text(count, {r.x + r.width - ui.px(84), r.y + ui.px(16)}, ui.px(18), WHITE, Align::Right);
    const int n = static_cast<int>(stages_.size());
    if (ui.button("stage-", {r.x + ui.px(14), r.y + r.height * 0.5f - ui.px(28), ui.px(56), ui.px(56)}, "<",
                  ButtonKind::Info, true, 30)) stage_ = (stage_ + n - 1) % n;
    if (ui.button("stage+", {r.x + r.width - ui.px(70), r.y + r.height * 0.5f - ui.px(28), ui.px(56), ui.px(56)}, ">",
                  ButtonKind::Info, true, 30)) stage_ = (stage_ + 1) % n;
}

void TwoPlayerSetupScreen::drawPlayerCard(Ui& ui, int i, Rectangle card)
{
    const Color accent = playerColor(static_cast<uint8_t>(i));
    const VehicleDef& car = *cars_[static_cast<size_t>(car_[static_cast<size_t>(i)])];
    DrawRectangleRounded({card.x - ui.px(4), card.y - ui.px(4), card.width + ui.px(8), card.height + ui.px(8)}, 0.1f, 8,
                         kInk);
    DrawRectangleRounded(card, 0.1f, 8, {44, 52, 78, 255});

    // Header: player badge and car counter.
    const Rectangle head{card.x, card.y, card.width, ui.px(46)};
    DrawRectangleRounded(head, 0.5f, 8, accent);
    DrawRectangle(static_cast<int>(head.x), static_cast<int>(head.y + head.height * 0.5f), static_cast<int>(head.width),
                  static_cast<int>(head.height * 0.5f), accent);
    ui.text(i == 0 ? "PLAYER 1" : "PLAYER 2", {head.x + ui.px(18), head.y + ui.px(7)}, ui.px(32), WHITE);
    char count[32];
    std::snprintf(count, sizeof(count), "CAR %d / %zu", car_[static_cast<size_t>(i)] + 1, cars_.size());
    ui.text(count, {head.x + head.width - ui.px(18), head.y + ui.px(13)}, ui.px(20), WHITE, Align::Right);

    // Car on a little stage.
    const Rectangle stage{card.x + ui.px(14), head.y + head.height + ui.px(10), card.width - ui.px(28), ui.px(104)};
    DrawRectangleGradientV(static_cast<int>(stage.x), static_cast<int>(stage.y), static_cast<int>(stage.width),
                           static_cast<int>(stage.height), {92, 150, 214, 255}, {160, 205, 240, 255});
    DrawRectangle(static_cast<int>(stage.x), static_cast<int>(stage.y + stage.height - ui.px(22)),
                  static_cast<int>(stage.width), static_cast<int>(ui.px(22)), {96, 170, 70, 255});
    DrawRectangle(static_cast<int>(stage.x), static_cast<int>(stage.y + stage.height - ui.px(22)),
                  static_cast<int>(stage.width), static_cast<int>(ui.px(4)), {70, 130, 50, 255});
    // Stand the car on the grass by its lowest wheel, so big wheels don't hang over its name.
    float lowest = 0.0f;
    for (const WheelDef& w : car.wheels) lowest = std::fmin(lowest, w.anchor.y - w.radius);
    // Tall cars shrink to fit the box, from the lowest wheel up to the top of the driver's head.
    const float top = car.neckAnchor.y + car.headLift + car.headRadius;
    const float zoom = std::fmin(32.0f, (stage.height / ui.px(1.0f) - 30.0f) / (top - lowest));
    const float grassY = stage.y + stage.height - ui.px(22);
    // drawVehicleThumb puts the point 0.55 m above the chassis origin at `centre`.
    drawVehicleThumb(ui, car, {stage.x + stage.width * 0.5f, grassY - (0.55f - lowest) * ui.px(zoom)}, zoom, time_);
    const int n = static_cast<int>(cars_.size());
    int& index = car_[static_cast<size_t>(i)];
    const std::string id = std::string("car") + (i == 0 ? "1" : "2");
    if (ui.button((id + "-").c_str(), {stage.x + ui.px(8), stage.y + stage.height * 0.5f - ui.px(30), ui.px(50), ui.px(50)},
                  "<", ButtonKind::Info, true, 28)) index = (index + n - 1) % n;
    if (ui.button((id + "+").c_str(),
                  {stage.x + stage.width - ui.px(58), stage.y + stage.height * 0.5f - ui.px(30), ui.px(50), ui.px(50)},
                  ">", ButtonKind::Info, true, 28)) index = (index + 1) % n;

    ui.text(car.name.c_str(), {card.x + card.width * 0.5f, stage.y + stage.height + ui.px(4)}, ui.px(28), WHITE,
            Align::Center);

    // Stats, relative to the best car in the game.
    const Stats s = statsOf(car);
    static const char* kNames[4] = {"POWER", "SPEED", "GRIP", "FUEL"};
    for (size_t k = 0; k < 4; ++k) {
        const float colX = card.x + ui.px(22) + (k % 2 == 0 ? 0.0f : card.width * 0.5f - ui.px(8));
        const float rowY = stage.y + stage.height + ui.px(40) + ui.px(22) * static_cast<float>(k / 2);
        ui.text(kNames[k], {colX, rowY}, ui.px(16), {170, 182, 210, 255});
        const Rectangle track{colX + ui.px(66), rowY + ui.px(4), card.width * 0.5f - ui.px(104), ui.px(10)};
        DrawRectangleRounded(track, 1.0f, 6, {28, 32, 50, 255});
        DrawRectangleRounded({track.x, track.y, track.width * clampf(s[k] / best_[k], 0.06f, 1.0f), track.height}, 1.0f,
                             6, accent);
    }

    // Controls as key caps.
    const float keyY = card.y + card.height - ui.px(26);
    const float step = card.width / 3.0f;
    const char* const keys1[3] = {"A", "D", "W"};
    const char* const keys2[3] = {"LEFT", "RIGHT", "UP"};
    const char* const labels[3] = {"BRAKE", "GAS", "BOOST"};
    for (int k = 0; k < 3; ++k) {
        drawKeycap(ui, {card.x + step * (static_cast<float>(k) + 0.5f), keyY}, i == 0 ? keys1[k] : keys2[k], labels[k],
                   accent);
    }
}

void TwoPlayerSetupScreen::drawKeycap(Ui& ui, Vector2 at, const char* key, const char* label, Color accent)
{
    const float size = ui.px(18);
    const float w = std::fmax(ui.px(34), measureText(ui.assets(), key, size).x + ui.px(16));
    const float h = ui.px(30);
    const float gap = ui.px(8);
    const float labelW = measureText(ui.assets(), label, ui.px(16)).x;
    const float x0 = at.x - (w + gap + labelW) * 0.5f;
    const Rectangle cap{x0, at.y - h * 0.5f, w, h};
    DrawRectangleRounded({cap.x, cap.y + ui.px(3), cap.width, cap.height}, 0.35f, 6, {20, 22, 34, 255});
    DrawRectangleRounded(cap, 0.35f, 6, {64, 74, 110, 255});
    DrawRectangleRoundedLinesEx(cap, 0.35f, 6, ui.px(2), accent);
    ui.text(key, {cap.x + cap.width * 0.5f, cap.y + ui.px(5)}, size, WHITE, Align::Center);
    ui.text(label, {cap.x + cap.width + gap, cap.y + ui.px(7)}, ui.px(16), {190, 200, 225, 255});
}

void TwoPlayerSetupScreen::drawRaceLength(Ui& ui, Rectangle r)
{
    static const char* kLabels[5] = {"500 m", "1 km", "2 km", "5 km", "ENDLESS"};
    DrawRectangleRounded({r.x - ui.px(3), r.y - ui.px(3), r.width + ui.px(6), r.height + ui.px(6)}, 0.5f, 8, kInk);
    DrawRectangleRounded(r, 0.5f, 8, {30, 36, 58, 255});
    const float w = r.width / 5.0f;
    for (int k = 0; k < 5; ++k) {
        const Rectangle seg{r.x + w * static_cast<float>(k) + ui.px(4), r.y + ui.px(4), w - ui.px(8), r.height - ui.px(8)};
        const bool on = goal_ == k;
        if (on) DrawRectangleRounded(seg, 0.5f, 8, {72, 190, 90, 255});
        else if (CheckCollisionPointRec(app_.input().mouse(), seg)) DrawRectangleRounded(seg, 0.5f, 8, {52, 62, 96, 255});
        ui.text(kLabels[k], {seg.x + seg.width * 0.5f, seg.y + ui.px(10)}, ui.px(22), WHITE, Align::Center);
        if (clicked(seg)) goal_ = k;
    }
}

void TwoPlayerSetupScreen::drawLayoutPicker(Ui& ui, Rectangle r)
{
    Settings& settings = app_.progress().settings;
    for (int k = 0; k < 2; ++k) {
        const Rectangle box{r.x + (r.width * 0.5f + ui.px(4)) * static_cast<float>(k), r.y, r.width * 0.5f - ui.px(4),
                            r.height};
        const bool on = settings.splitSideBySide == (k == 1);
        DrawRectangleRounded({box.x - ui.px(3), box.y - ui.px(3), box.width + ui.px(6), box.height + ui.px(6)}, 0.3f, 8,
                             kInk);
        DrawRectangleRounded(box, 0.3f, 8, on ? Color{72, 190, 90, 255} : Color{30, 36, 58, 255});
        // A tiny screen split the way this option splits it.
        const Rectangle scr{box.x + box.width * 0.22f, box.y + box.height * 0.2f, box.width * 0.56f, box.height * 0.6f};
        const Color a = playerColor(0);
        const Color b = playerColor(1);
        if (k == 0) {
            DrawRectangleRec({scr.x, scr.y, scr.width, scr.height * 0.46f}, a);
            DrawRectangleRec({scr.x, scr.y + scr.height * 0.54f, scr.width, scr.height * 0.46f}, b);
        } else {
            DrawRectangleRec({scr.x, scr.y, scr.width * 0.46f, scr.height}, a);
            DrawRectangleRec({scr.x + scr.width * 0.54f, scr.y, scr.width * 0.46f, scr.height}, b);
        }
        DrawRectangleLinesEx(scr, ui.px(2), WHITE);
        if (clicked(box)) settings.splitSideBySide = k == 1;
    }
}

} // namespace

std::unique_ptr<Screen> makeTwoPlayerSetupScreen(App& app) { return std::make_unique<TwoPlayerSetupScreen>(app); }

std::unique_ptr<Screen> makeTwoPlayerRaceScreen(App& app, const std::string& stageId, const std::string& car1,
                                                const std::string& car2)
{
    const StageDef* stage = findStage(stageId);
    const VehicleDef* a = findVehicle(car1);
    const VehicleDef* b = findVehicle(car2);
    if (!stage) stage = &stages().front();
    if (!a) a = &vehicles().front();
    if (!b) b = a;
    return std::make_unique<SplitRaceScreen>(app, *stage, *a, *b, 1000, app.progress().settings.splitSideBySide);
}

} // namespace hr
