// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// (heylisten-arc) The Games tab's page (gamesmenu.h holds its state and actions). Included by vk_menu.cpp INSIDE its anonymous
// namespace, beside vk_menu_mods.h: it draws with the same cells, help box and prompts.

/// (the next game's command, for host/hos_relaunch.c: the process's own environment, which the host reads at the exit; null takes it away)
void games_env(const char* name, const char* value) {
#ifdef _WIN32
    SetEnvironmentVariableA(name, value);
#else
    if (value) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

void draw_games_page(ui::Ctx& c, float hh) {
    namespace gm = gamesmenu;
    gm::App& A = gm::app();
    const float s = c.s;
    float cx0, cx1, hx0, hx1;
    bool narrow;
    columns(c, &cx0, &cx1, &hx0, &hx1, &narrow);
    column(c, cx0, cx1, hh);
    const float bar_top = ui::prompt_bar_top(c);
    const float bottom = std::min(bar_top, c.h - c.safe) - 10 * s;
    const float rx0 = cx0 + 26 * s, rx1 = cx1 - 26 * s, pitch = 46 * s, rh = 38 * s;
    const float split = rx0 + (rx1 - rx0) * 0.62f;
    const float top = hh + 16 * s;
    // (the result of the last action, over two lines at most, under the list)
    const float result_h = A.result.empty() ? 0 : 44 * s;
    const float list_bottom = bottom - result_h;
    const int n = (int)A.lines.size();
    const int fits = std::max(1, (int)((list_bottom - top) / pitch));
    int first = 0;
    if (n > fits) first = std::clamp(A.sel - fits / 2, 0, n - fits);
    c.d->PushClipRect(ImVec2(cx0, top - 4 * s), ImVec2(cx1, list_bottom + 2 * s), true);
    for (int i = first; i < n && i < first + fits; i++) {
        const gm::Line& l = A.lines[(size_t)i];
        const float y = top + (i - first) * pitch;
        const bool sel = i == A.sel;
        if (l.kind == gm::L_HEAD) {
            const float ty = y + rh * 0.62f, tw = ui::size_of(c.f.heading, 19 * s, l.text.c_str()).x;
            ui::text_mid(c, c.f.heading, 19 * s, rx0 + 2 * s, ty, ui::kGoldHi, l.text.c_str());
            c.d->AddLine(ImVec2(rx0 + tw + 16 * s, ty), ImVec2(rx1, ty), ui::alpha(ui::kEdge, 0.9f), std::max(1.0f, s));
            continue;
        }
        if (l.kind == gm::L_NOTE) {
            ui::text_mid(c, c.f.body, 16 * s, rx0 + 8 * s, y + rh * 0.5f, ui::kSoft, fit(c, c.f.body, 16 * s, rx1 - rx0 - 16 * s, l.text, false).c_str());
            continue;
        }
        const bool pending = A.confirm == i;
        if (l.kind == gm::L_BACKUP_NOW || l.kind == gm::L_RESTART) {
            mods_button(c, ImVec2(rx0, y), ImVec2(rx1, y + rh), l.text.c_str(), sel, false, i, 0);
            hits.add(rx0, y, rx1, y + rh, menu_hit::kGames, i);
            continue;
        }
        name_cell(c, ImVec2(rx0, y), ImVec2(split, y + rh), l.text.c_str(), sel, pending, 18.5f, l.kind == gm::L_SLOT);
        if (l.kind == gm::L_ENV) {
            const bool on = A.env[(size_t)l.index].on;
            halves_cell(c, ImVec2(split, y), ImVec2(rx1, y + rh), "Off", on && !A.env[(size_t)l.index].value.empty() ? l.value.c_str() : "On", on, sel, false);
        } else if (l.kind == gm::L_SLOT) {
            choice_cell(c, ImVec2(split, y), ImVec2(rx1, y + rh), l.value, false, false, false, true);
        } else {
            const std::string v = pending ? std::string("Press again") : l.value;
            choice_cell(c, ImVec2(split, y), ImVec2(rx1, y + rh), v, sel, false, false, l.kind == gm::L_GAME && l.index == A.current);
        }
        if (gm::selectable(l)) hits.add(rx0, y, rx1, y + rh, menu_hit::kGames, i);
    }
    c.d->PopClipRect();
    if (!A.result.empty())
        ui::para(c, c.f.body, 16 * s, ImVec2(rx0 + 4 * s, list_bottom + 6 * s), A.result_bad ? ui::rgba(255, 150, 120) : ui::kInk, A.result.c_str(), rx1 - rx0 - 8 * s);
    // ---- the right side: the selected line's detail
    std::string title, help, gold;
    gm::describe(title, help, gold);
    const float hy = std::max(hh + 26 * s, c.h * 0.22f);
    if (!narrow)
        help_box(c, hx0, hx1, hy, title.empty() ? "Games" : title.c_str(),
                 help.empty() ? "Your games, this game's saves and its switches." : help.c_str(), nullptr, gold.empty() ? nullptr : gold.c_str(), 0, false,
                 hh + 18 * s, bottom);
    // ---- the prompts
    ui::Prompt prompts[5];
    int pn = 0;
    prompts[pn++] = {ui::kUpDown, "Choose"};
    if (const char* w = gm::confirm_word()) prompts[pn++] = {ui::kConfirm, w};
    prompts[pn++] = {ui::kTabs, "Tabs"};
    prompts[pn++] = {ui::kBack, A.confirm >= 0 ? "Cancel" : "Close"};
    ui::prompt_bar(c, prompts, pn);
}
