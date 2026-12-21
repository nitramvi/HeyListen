// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// (heylisten-arc) The Games tab's state and actions: gamesmenu.h
#include "gamesmenu.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <chrono>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define SEP "\\"
#else
#include <unistd.h>
#define SEP "/"
#endif

namespace gamesmenu {

namespace fs = std::filesystem;

App& app() {
    static App a;
    return a;
}

namespace {

fs::path P(const std::string& s) { return fs::u8path(s); }
std::string S(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

bool read_file(const std::string& path, std::string& out) {
    std::ifstream f(P(path), std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

/// Written whole to a .tmp beside it, then moved over it: a cut write leaves the old file
bool write_file(const std::string& path, const std::string& text) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(P(tmp), std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << text;
        if (!f.flush()) return false;
    }
    std::error_code ec;
    fs::rename(P(tmp), P(path), ec);
    if (ec) fs::remove(P(tmp), ec);
    return !ec;
}

std::time_t file_time(const fs::path& p) {
    std::error_code ec;
    const auto ft = fs::last_write_time(p, ec);
    if (ec) return 0;
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(ft - fs::file_time_type::clock::now() +
                                                                                       std::chrono::system_clock::now());
    return std::chrono::system_clock::to_time_t(sys);
}

std::string parent(const std::string& p) {
    const size_t k = p.find_last_of("\\/");
    return k == std::string::npos ? std::string() : p.substr(0, k);
}

void find_library(App& A) {
    A.games.clear(), A.library_path.clear(), A.current = -1;
    std::string dir = A.game_dir;
    for (int up = 0; up < 3 && !dir.empty(); up++, dir = parent(dir)) {
        const std::string p = dir + SEP "recomps.ini";
        std::string text;
        if (read_file(p, text)) {
            A.library_path = p;
            A.games = parse_library(text, dir);
            break;
        }
    }
    char exe[4096];
    std::string self;
#ifdef _WIN32
    const unsigned long n = GetModuleFileNameA(nullptr, exe, sizeof exe);
    if (n && n < sizeof exe) self.assign(exe, n);
#else
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) self.assign(exe, (size_t)n);
#endif
    for (size_t i = 0; i < A.games.size(); i++)
        if (!self.empty() && same_path(A.games[i].program, self)) A.current = (int)i;
}

void read_saves(App& A) {
    A.slots.clear(), A.backups.clear();
    std::error_code ec;
    const fs::path save = P(A.user_dir) / "save";
    for (fs::directory_iterator prof(save, ec), end; !ec && prof != end; prof.increment(ec)) {
        if (!prof->is_directory(ec)) continue;
        for (fs::directory_iterator slot(prof->path(), ec), e2; !ec && slot != e2; slot.increment(ec)) {
            if (!slot->is_directory(ec)) continue;
            const fs::path sav = slot->path() / "progress.sav";
            const std::time_t t = fs::exists(sav, ec) ? file_time(sav) : file_time(slot->path());
            A.slots.push_back({S(slot->path().filename()), t});
        }
        ec.clear();
    }
    std::sort(A.slots.begin(), A.slots.end());
    ec.clear();
    for (fs::directory_iterator b(P(A.user_dir) / "save-backups", ec), end; !ec && b != end; b.increment(ec))
        if (b->is_directory(ec)) A.backups.push_back({S(b->path().filename())});
    std::sort(A.backups.begin(), A.backups.end(), [](const Backup& x, const Backup& y) { return x.name > y.name; });
}

void read_env(App& A) {
    A.env_text.clear();
    read_file(A.env_path, A.env_text);
    A.env = parse_env(A.env_text);
}

void build_lines(App& A) {
    const int keep_kind = A.sel < (int)A.lines.size() ? A.lines[(size_t)A.sel].kind : -1;
    const int keep_index = A.sel < (int)A.lines.size() ? A.lines[(size_t)A.sel].index : -1;
    A.lines.clear();
    auto add = [&](LineKind k, int i, std::string t, std::string v = std::string()) { A.lines.push_back({k, i, std::move(t), std::move(v)}); };
    add(L_HEAD, -1, "Games");
    if (A.games.empty())
        add(L_NOTE, -1, "Only this game: list your games in a recomps.ini beside the game's folder (see the help).");
    for (size_t i = 0; i < A.games.size(); i++) add(L_GAME, (int)i, A.games[i].name, (int)i == A.current ? "Playing" : "Play");
    add(L_HEAD, -1, "Saves");
    for (const auto& s : A.slots) add(L_SLOT, -1, printable(s.first, 40), time_text(s.second));
    if (A.slots.empty()) add(L_NOTE, -1, "No saves yet.");
    add(L_BACKUP_NOW, -1, "Back up saves now");
    for (size_t i = 0; i < A.backups.size() && i < 20; i++) add(L_BACKUP, (int)i, stamp_text(A.backups[i].name), "Restore");
    add(L_HEAD, -1, "This game's switches");
    for (size_t i = 0; i < A.env.size(); i++) add(L_ENV, (int)i, A.env[i].key, A.env[i].on ? (A.env[i].value.empty() ? "On" : A.env[i].value) : "Off");
    if (A.env.empty()) add(L_NOTE, -1, "hookshot_env.txt has no switches.");
    add(L_RESTART, -1, A.restart_needed ? "Restart now to apply" : "Restart now");
    A.sel = -1;
    for (size_t i = 0; i < A.lines.size() && A.sel < 0; i++)
        if (A.lines[i].kind == keep_kind && A.lines[i].index == keep_index && selectable(A.lines[i])) A.sel = (int)i;
    for (size_t i = 0; i < A.lines.size() && A.sel < 0; i++)
        if (selectable(A.lines[i])) A.sel = (int)i;
    if (A.sel < 0) A.sel = 0;
}

bool copy_tree(const fs::path& from, const fs::path& to, std::string& why) {
    std::error_code ec;
    fs::create_directories(to, ec);
    fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec) why = ec.message();
    return !ec;
}

bool backup_now(App& A, const std::string& suffix) {
    std::error_code ec;
    const fs::path save = P(A.user_dir) / "save";
    if (!fs::exists(save, ec)) {
        A.result = "There are no saves to back up.", A.result_bad = true;
        return false;
    }
    std::string name = stamp_name(std::time(nullptr)) + suffix;
    const fs::path to = P(A.user_dir) / "save-backups" / P(name);
    std::string why;
    if (!copy_tree(save, to, why)) {
        A.result = "The backup failed: " + printable(why, 80), A.result_bad = true;
        return false;
    }
    A.result = "Saves backed up (" + stamp_text(name) + ").", A.result_bad = false;
    return true;
}

bool restore(App& A, const Backup& b) {
    if (!backup_now(A, "_auto")) {
        std::error_code ec;
        if (fs::exists(P(A.user_dir) / "save", ec)) return false;   // (saves there and not backed up: nothing is touched)
    }
    std::error_code ec;
    const fs::path save = P(A.user_dir) / "save", from = P(A.user_dir) / "save-backups" / P(b.name);
    fs::remove_all(save, ec);
    std::string why;
    if (!copy_tree(from, save, why)) {
        A.result = "The restore failed: " + printable(why, 80) + " (the saves from before are in the _auto backup)", A.result_bad = true;
        return false;
    }
    A.result = "Backup " + stamp_text(b.name) + " restored: the game restarts.", A.result_bad = false;
    return true;
}

}  // namespace

bool selectable(const Line& l) { return l.kind == L_GAME || l.kind == L_BACKUP_NOW || l.kind == L_BACKUP || l.kind == L_ENV || l.kind == L_RESTART; }

void shown(const std::string& game_dir) {
    App& A = app();
    A.game_dir = game_dir;
    const char* u = getenv("HL_USER_DIR_NOW");   // (host/hos_main.c: the saves' folder this run uses)
    A.user_dir = u && *u ? u : game_dir + SEP "user";
    const char* other = getenv("HOS_ENV_FILE");
    A.env_path = other && *other ? other : game_dir + SEP "hookshot_env.txt";
    A.confirm = -1;
    find_library(A);
    read_saves(A);
    read_env(A);
    build_lines(A);
}

void point(int line) {
    App& A = app();
    if (line >= 0 && line < (int)A.lines.size() && selectable(A.lines[(size_t)line])) {
        if (A.sel != line) A.confirm = -1;
        A.sel = line;
    }
}

Outcome input(const Keys& k) {
    App& A = app();
    Outcome o;
    if (A.lines.empty()) return o;
    if (k.back && A.confirm >= 0) {
        A.confirm = -1, o.changed = o.back_used = true;
        return o;
    }
    const int n = (int)A.lines.size();
    if (k.up || k.down) {
        int s = A.sel;
        for (int step = 0; step < n; step++) {
            s = (s + (k.up ? n - 1 : 1)) % n;
            if (selectable(A.lines[(size_t)s])) break;
        }
        A.sel = s, A.confirm = -1, o.changed = true;
    }
    Line& l = A.lines[(size_t)A.sel];
    if (l.kind == L_ENV && (k.left || k.right || k.confirm)) {
        const EnvLine& e = A.env[(size_t)l.index];
        const std::string next = toggle_env(A.env_text, e.line, !e.on);
        if (next != A.env_text && write_file(A.env_path, next)) {
            A.restart_needed = true;
            A.result = e.key + (e.on ? " off" : " on") + ": Restart now applies it.", A.result_bad = false;
        } else if (next != A.env_text) A.result = "hookshot_env.txt could not be written.", A.result_bad = true;
        read_env(A), build_lines(A);
        o.changed = true;
        return o;
    }
    if (!k.confirm) return o;
    o.changed = true;
    switch (l.kind) {
    case L_GAME:
        if (l.index == A.current) {
            A.result = "This is the game you are playing.", A.result_bad = false;
        } else if (A.confirm != A.sel) {
            A.confirm = A.sel;
        } else {
            A.confirm = -1;
            o.action = A_LAUNCH, o.launch = A.games[(size_t)l.index];
        }
        break;
    case L_BACKUP_NOW:
        backup_now(A, "");
        read_saves(A), build_lines(A);
        break;
    case L_BACKUP:
        if (A.confirm != A.sel) {
            A.confirm = A.sel;
        } else {
            A.confirm = -1;
            const Backup b = A.backups[(size_t)l.index];
            if (restore(A, b)) o.action = A_RESTART;
            read_saves(A), build_lines(A);
        }
        break;
    case L_RESTART:
        o.action = A_RESTART;
        break;
    default:
        break;
    }
    return o;
}

void describe(std::string& title, std::string& help, std::string& gold) {
    App& A = app();
    title.clear(), help.clear(), gold.clear();
    if (A.sel < 0 || A.sel >= (int)A.lines.size()) return;
    const Line& l = A.lines[(size_t)A.sel];
    switch (l.kind) {
    case L_GAME: {
        const Game& g = A.games[(size_t)l.index];
        title = g.name;
        help = "Starts " + g.name + " (" + printable(g.program, 90) + ") once this game has closed: its options and shader cache are "
               "saved first, as Quit saves them. Each game keeps its own options, switches and saves.";
        if (l.index == A.current) gold = "Playing now";
        else gold = A.confirm == A.sel ? "Press again to close this game and start it" : "Enter, then Enter again";
        break;
    }
    case L_BACKUP_NOW:
        title = "Back up saves now";
        help = "Copies every save slot of this game to " + printable(A.user_dir, 60) + SEP "save-backups, in a folder named by the date and time.";
        break;
    case L_BACKUP:
        title = "Backup " + l.text;
        help = "Puts this backup in place of the saves you have now and restarts the game. The saves you have now are backed up "
               "first (shown as \"before a restore\"), so nothing is lost.";
        gold = A.confirm == A.sel ? "Press again to restore it and restart" : "Enter, then Enter again";
        break;
    case L_ENV: {
        const EnvLine& e = A.env[(size_t)l.index];
        title = e.key;
        help = "A line of this game's hookshot_env.txt" + std::string(e.value.empty() ? "" : " (value " + e.value + ")") +
               ". Off puts a # in front of it, On takes it away; nothing else in the file changes.";
        gold = "Applies after Restart now";
        break;
    }
    case L_RESTART:
        title = "Restart now";
        help = "Closes the game and starts it again, with the switches as they are now. Options and the shader cache are saved first.";
        break;
    default:
        break;
    }
    if (A.library_path.empty() && l.kind == L_GAME) help += " (No recomps.ini was found.)";
}

const char* confirm_word() {
    App& A = app();
    if (A.sel < 0 || A.sel >= (int)A.lines.size()) return nullptr;
    const Line& l = A.lines[(size_t)A.sel];
    switch (l.kind) {
    case L_GAME: return l.index == A.current ? nullptr : A.confirm == A.sel ? "Start it" : "Play";
    case L_BACKUP_NOW: return "Back up";
    case L_BACKUP: return A.confirm == A.sel ? "Restore now" : "Restore";
    case L_ENV: return "On or off";
    case L_RESTART: return "Restart";
    default: return nullptr;
    }
}

}  // namespace gamesmenu
