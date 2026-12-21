// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// (heylisten-arc) tests/test_gamesmenu_core.py: the Games tab's parts (gpu/vk/gamesmenu_core.h) and its flow on a folder made here
// (gpu/vk/gamesmenu.cpp: the backup, the restore, a switch toggled in hookshot_env.txt)
#include "../gpu/vk/gamesmenu.cpp"

#include <cstdio>
#include <cstdlib>

static int failures = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

using namespace gamesmenu;

static std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
static void spit(const fs::path& p, const std::string& t) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << t;
}

int main(int argc, char** argv) {
    // ---- the library
    const auto g = parse_library("\xEF\xBB\xBF; my games\r\n[Zelda Ocarina of Time]\r\nprogram=HeyListen\\bin\\HeyListen.exe\r\n\r\n"
                                 "[BotW]\nexe=\"C:\\Recomps\\Jugar BotW.bat\"\nargs=--fast\ndir=BotW\n[No program]\nargs=x\n[]\nprogram=y\n",
                                 "C:\\Recomps");
    CHECK(g.size() == 2);
    CHECK(g[0].name == "Zelda Ocarina of Time" && g[0].program == "C:\\Recomps\\HeyListen\\bin\\HeyListen.exe");
    CHECK(g[1].program == "C:\\Recomps\\Jugar BotW.bat" && g[1].args == "--fast" && g[1].dir == "C:\\Recomps\\BotW");
    CHECK(same_path("C:/Recomps/HeyListen/bin/heylisten.EXE", "c:\\recomps\\heylisten\\bin\\HeyListen.exe"));
    CHECK(!same_path("C:\\a.exe", "C:\\b.exe"));
    // ---- the switches
    const std::string env = "# the traces, for a test run\r\nRX_VK_MIRROR=1\r\n# RX_VK_XESS=1\r\n#HL_MEM_COLD=0\r\nPATH=C:\\x\r\n"
                            "# RX_VK_FOO=this is prose\r\n  HOS_X=2\r\nrx_vk_lower=1";
    const auto e = parse_env(env);
    CHECK(e.size() == 4);
    CHECK(e[0].key == "RX_VK_MIRROR" && e[0].on && e[0].value == "1" && e[0].line == 1);
    CHECK(e[1].key == "RX_VK_XESS" && !e[1].on && e[1].line == 2);
    CHECK(e[2].key == "HL_MEM_COLD" && !e[2].on);
    CHECK(e[3].key == "HOS_X" && e[3].on && e[3].line == 6);
    const std::string off = toggle_env(env, 1, false);
    CHECK(off == "# the traces, for a test run\r\n# RX_VK_MIRROR=1\r\n# RX_VK_XESS=1\r\n#HL_MEM_COLD=0\r\nPATH=C:\\x\r\n"
                 "# RX_VK_FOO=this is prose\r\n  HOS_X=2\r\nrx_vk_lower=1");
    CHECK(toggle_env(off, 1, true) == env);
    CHECK(toggle_env(env, 3, true).find("\r\nHL_MEM_COLD=0\r\n") != std::string::npos);
    CHECK(toggle_env(env, 6, false).find("\r\n  # HOS_X=2\r\n") != std::string::npos);
    CHECK(toggle_env(env, 0, true) == env);   // (prose: not a switch)
    CHECK(toggle_env(env, 1, true) == env);   // (on already)
    CHECK(toggle_env(env, 99, true) == env);
    CHECK(stamp_text("2026-12-21_03-10-42") == "2026-12-21 03:10");
    CHECK(stamp_text("2026-12-21_03-10-42_auto") == "2026-12-21 03:10  (before a restore)");
    CHECK(printable("a\x01" "b\nc") == "abc");
    // ---- the flow, on a folder of its own
    const fs::path dir = fs::path(argc > 1 ? argv[1] : "gamesmenu-test");
    fs::remove_all(dir);
    spit(dir / "recomps.ini", "[Game A]\nprogram=a.exe\n[Game B]\nprogram=b.bat\nargs=-x\n");
    spit(dir / "bin" / "hookshot_env.txt", "RX_VK_MIRROR=1\n# RX_VK_XESS=1\n");
    spit(dir / "bin" / "user" / "save" / "0001" / "slot_01" / "progress.sav", "v1");
    unsetenv("HL_USER_DIR_NOW");
    unsetenv("HOS_ENV_FILE");
    shown((dir / "bin").string());
    App& A = app();
    CHECK(A.games.size() == 2 && A.games[1].args == "-x");
    CHECK(A.slots.size() == 1 && A.slots[0].first == "slot_01");
    CHECK(A.env.size() == 2);
    auto select = [&](LineKind k, int index) {
        for (size_t i = 0; i < A.lines.size(); i++)
            if (A.lines[i].kind == k && A.lines[i].index == index) A.sel = (int)i;
    };
    Keys press;
    press.confirm = true;
    // (a game: two presses)
    select(L_GAME, 1);
    Outcome o = input(press);
    CHECK(o.action == A_NONE && A.confirm == A.sel);
    o = input(press);
    CHECK(o.action == A_LAUNCH && o.launch.name == "Game B");
    // (Esc cancels the second press)
    select(L_GAME, 0);
    input(press);
    Keys back;
    back.back = true;
    o = input(back);
    CHECK(o.back_used && A.confirm < 0);
    // (a backup, then the saves changed, then the backup restored)
    select(L_BACKUP_NOW, -1);
    input(press);
    CHECK(A.backups.size() == 1 && !A.result_bad);
    spit(dir / "bin" / "user" / "save" / "0001" / "slot_01" / "progress.sav", "v2");
    select(L_BACKUP, 0);
    input(press);
    o = input(press);
    CHECK(o.action == A_RESTART);
    CHECK(slurp(dir / "bin" / "user" / "save" / "0001" / "slot_01" / "progress.sav") == "v1");
    CHECK(A.backups.size() == 2);   // (and the saves from before the restore, _auto)
    bool auto_has_v2 = false;
    for (const Backup& b : A.backups)
        if (b.name.find("_auto") != std::string::npos)
            auto_has_v2 = slurp(dir / "bin" / "user" / "save-backups" / b.name / "0001" / "slot_01" / "progress.sav") == "v2";
    CHECK(auto_has_v2);
    // (a switch toggled: the file changes, the rest kept)
    select(L_ENV, 1);
    Keys right;
    right.right = true;
    input(right);
    CHECK(slurp(dir / "bin" / "hookshot_env.txt") == "RX_VK_MIRROR=1\nRX_VK_XESS=1\n");
    CHECK(A.restart_needed);
    select(L_RESTART, -1);
    CHECK(input(press).action == A_RESTART);
    fs::remove_all(dir);
    if (failures) return 1;
    printf("gamesmenu: ok\n");
    return 0;
}
