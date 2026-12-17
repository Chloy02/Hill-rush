// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "game/Draw.hpp"
#include "game/Hud.hpp"
#include "game/Screens.hpp"
#include "sim/Missions.hpp"

#include <cstdio>

namespace hr {

namespace {

std::string progressText(const AchievementDef& a, double current)
{
    const double shown = current < a.target ? current : a.target;
    char buf[64];
    switch (a.unit) {
    case AchievementUnit::Metres:
        if (a.target >= 10000) std::snprintf(buf, sizeof(buf), "%.1f / %.0f km", shown / 1000.0, a.target / 1000.0);
        else std::snprintf(buf, sizeof(buf), "%s / %s m", formatThousands(static_cast<long long>(shown)).c_str(),
                           formatThousands(static_cast<long long>(a.target)).c_str());
        return buf;
    case AchievementUnit::Coins:
    case AchievementUnit::Count:
        return formatThousands(static_cast<long long>(shown)) + " / " +
               formatThousands(static_cast<long long>(a.target));
    }
    return "";
}

// The three active missions and every achievement, with progress.
class MissionsScreen : public Screen {
public:
    explicit MissionsScreen(App& app) : Screen(app)
    {
        // Pay what was reached outside a run (unlocking the last stage or vehicle).
        for (const AchievementDef* a : claimAchievements(app_.progress())) {
            if (!news_.empty()) news_ += ", ";
            news_ += std::string(a->name) + " +" + formatThousands(a->reward);
        }
        if (!news_.empty()) app_.saveProgress();
    }

    const char* name() const override { return "missions"; }

    void update(float) override
    {
        if (app_.input().pressed(Action::Back)) app_.showTitle();
    }

    void draw() override
    {
        Ui& ui = app_.ui();
        const Progress& p = app_.progress();
        DrawRectangleGradientV(0, 0, static_cast<int>(ui.width()) + 1, static_cast<int>(ui.height()) + 1,
                               {54, 112, 190, 255}, {120, 190, 240, 255});
        drawScreenTitle(app_, "MISSIONS");
        drawCoinBalance(app_);

        const Rectangle panel = ui.centered(0, 8, 1140, 480);  // ends above the BACK button
        ui.panel(panel, {44, 52, 74, 245}, {30, 26, 38, 255}, 0.06f);
        const float left = panel.x + ui.px(36);
        const float right = panel.x + panel.width - ui.px(36);
        const Color gold{255, 214, 60, 255};
        const Color dim{170, 180, 205, 255};
        float y = panel.y + ui.px(18);

        char line[96];
        std::snprintf(line, sizeof(line), "MISSIONS  -  finished %d", p.missionsDone);
        ui.text(line, {left, y}, ui.px(30), gold);
        y += ui.px(38);
        for (const int serial : p.missions) {
            const Mission m = makeMission(serial);
            ui.text(m.text().c_str(), {left + ui.px(10), y}, ui.px(26), WHITE);
            ui.text(("+" + formatThousands(m.reward)).c_str(), {right, y}, ui.px(26), gold, Align::Right);
            y += ui.px(32);
        }

        y += ui.px(12);
        const auto& list = achievements();
        int done = 0;
        for (const AchievementDef& a : list) done += p.achieved(a.id) ? 1 : 0;
        std::snprintf(line, sizeof(line), "ACHIEVEMENTS  -  %d of %zu", done, list.size());
        ui.text(line, {left, y}, ui.px(30), gold);
        y += ui.px(38);

        // Two columns, filled top to bottom.
        const size_t rows = (list.size() + 1) / 2;
        const float colWidth = (panel.width - ui.px(72)) * 0.5f;
        for (size_t i = 0; i < list.size(); ++i) {
            const AchievementDef& a = list[i];
            const bool got = p.achieved(a.id);
            const float x = left + (i < rows ? 0.0f : colWidth + ui.px(16));
            const float ry = y + ui.px(38) * static_cast<float>(i % rows);
            const float rx = x + colWidth - ui.px(16);
            ui.text(a.name, {x, ry}, ui.px(22), got ? gold : WHITE);
            ui.text(got ? a.text : (std::string(a.text) + "   " + progressText(a, a.current(p))).c_str(),
                    {x, ry + ui.px(21)}, ui.px(16), dim);
            ui.text(got ? "DONE" : ("+" + formatThousands(a.reward)).c_str(), {rx, ry + ui.px(6)}, ui.px(22),
                    got ? Color{150, 240, 130, 255} : gold, Align::Right);
        }

        if (!news_.empty()) {
            ui.text(("NEW: " + news_).c_str(), {ui.width() * 0.5f, panel.y + panel.height + ui.px(10)}, ui.px(24),
                    {150, 240, 130, 255}, Align::Center);
        }
        ui.setDefaultFocus("back");
        if (ui.button("back", ui.anchored(0.0f, 1.0f, 30, -24, 200, 70), "BACK", ButtonKind::Back)) app_.showTitle();
    }

private:
    std::string news_;  // achievements just paid on opening this screen
};

} // namespace

std::unique_ptr<Screen> makeMissionsScreen(App& app) { return std::make_unique<MissionsScreen>(app); }

} // namespace hr
