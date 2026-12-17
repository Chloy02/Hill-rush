#include "core/Math.hpp"
#include "game/Draw.hpp"
#include "game/Hud.hpp"
#include "game/LiveRun.hpp"
#include "game/OnlineUi.hpp"
#include "game/Screens.hpp"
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

// Pick the stage, both cars and the goal.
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
    }

    const char* name() const override { return "two-player"; }

    void update(float dt) override
    {
        time_ += dt;
        if (app_.input().pressed(Action::Back)) app_.showTitle();
    }

    void draw() override
    {
        Ui& ui = app_.ui();
        DrawRectangleGradientV(0, 0, static_cast<int>(ui.width()) + 1, static_cast<int>(ui.height()) + 1,
                               {54, 112, 190, 255}, {120, 190, 240, 255});
        drawScreenTitle(app_, "2 PLAYERS");
        const Rectangle panel = ui.centered(0, 20, 900, 470);
        ui.panel(panel, {44, 52, 74, 245}, {30, 26, 38, 255}, 0.08f);

        auto chooser = [&](const char* id, float dy, const char* label, Color labelColor, int& index, int count,
                           const std::string& value) {
            ui.text(label, {panel.x + ui.px(40), ui.height() * 0.5f + ui.px(dy - 16)}, ui.px(32), labelColor);
            const std::string less = std::string(id) + "-";
            const std::string more = std::string(id) + "+";
            if (ui.button(less.c_str(), ui.centered(-30, dy, 56, 52), "<", ButtonKind::Info, true, 30)) {
                index = (index + count - 1) % count;
            }
            if (ui.button(more.c_str(), ui.centered(370, dy, 56, 52), ">", ButtonKind::Info, true, 30)) {
                index = (index + 1) % count;
            }
            ui.text(value.c_str(), {ui.width() * 0.5f + ui.px(170), ui.height() * 0.5f + ui.px(dy - 16)}, ui.px(30),
                    WHITE, Align::Center);
        };
        const int carCount = static_cast<int>(cars_.size());
        Settings& settings = app_.progress().settings;
        int layout = settings.splitSideBySide ? 1 : 0;
        chooser("stage", -170, "Stage", WHITE, stage_, static_cast<int>(stages_.size()), stages_[static_cast<size_t>(stage_)]->name);
        chooser("p1", -100, "P1 drives", playerColor(0), car_[0], carCount, cars_[static_cast<size_t>(car_[0])]->name);
        chooser("p2", -30, "P2 drives", playerColor(1), car_[1], carCount, cars_[static_cast<size_t>(car_[1])]->name);
        chooser("goal", 40, "Race", WHITE, goal_, static_cast<int>(kGoals.size()), goalText(kGoals[static_cast<size_t>(goal_)]));
        chooser("layout", 110, "Screen", WHITE, layout, 2, layout == 1 ? "SIDE BY SIDE" : "TOP / BOTTOM");
        settings.splitSideBySide = layout == 1;  // saved when the race starts

        ui.text("P1: A / D / W  or gamepad 1        P2: arrow keys  or gamepad 2",
                {ui.width() * 0.5f, ui.height() * 0.5f + ui.px(168)}, ui.px(22), {170, 180, 205, 255}, Align::Center);

        ui.setDefaultFocus("start");
        if (ui.button("start", ui.centered(150, 300, 280, 70), "START", ButtonKind::Go)) {
            app_.saveProgress();
            app_.switchTo(std::make_unique<SplitRaceScreen>(app_, *stages_[static_cast<size_t>(stage_)],
                                                            *cars_[static_cast<size_t>(car_[0])],
                                                            *cars_[static_cast<size_t>(car_[1])],
                                                            kGoals[static_cast<size_t>(goal_)],
                                                            settings.splitSideBySide));
            return;
        }
        if (ui.button("back", ui.centered(-150, 300, 220, 70), "BACK", ButtonKind::Back)) app_.showTitle();
    }

private:
    std::vector<const StageDef*> stages_;
    std::vector<const VehicleDef*> cars_;
    int stage_ = 0;
    std::array<int, 2> car_{0, 0};
    int goal_ = 1;  // 1,000 m
    float time_ = 0.0f;
};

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
