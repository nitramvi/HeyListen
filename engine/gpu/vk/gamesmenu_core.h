// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

/* (heylisten-arc) The Insert menu's Games tab: the parts that touch no file and no window, so that a test can run them
   (tests/test_gamesmenu_core.py).

   - The library: recomps.ini, one [section] a game, its title the section's name:
         [Zelda Ocarina of Time]
         program=HeyListen\bin\HeyListen.exe     (an .exe, or anything Windows opens: a .bat, a shortcut)
         args=                                   (optional)
         dir=                                    (optional: the folder it starts in; the program's own by default)
     A relative path is taken from the folder that holds recomps.ini. Lines starting with ; or # are notes.
   - This game's switches: hookshot_env.txt's NAME=VALUE lines, shown On, and its "# NAME=VALUE" lines (a switch put aside),
     shown Off. Toggling one adds or takes away the "# " in front of that one line and leaves every other byte of the file
     as it was. A note in prose ("# the traces, for a test run") is not a switch: only an upper-case NAME the game reads
     from the file (env_line_allowed's prefixes, host/hos_main.c) with an = after it, nothing else before it. */
#pragma once

#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace gamesmenu {

struct Game {
    std::string name, program, args, dir;
};

struct EnvLine {
    int line = 0;          // (0-based, in the file's lines)
    std::string key, value;
    bool on = false;
};

inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

/// Text cut to printable ASCII and UTF-8 (control characters out): what the menu's font draws
inline std::string printable(const std::string& s, size_t most = 120) {
    std::string out;
    for (unsigned char ch : s) {
        if (out.size() >= most) break;
        if (ch >= 0x20 && ch != 0x7f) out += (char)ch;
    }
    return out;
}

inline bool absolute_path(const std::string& p) {
    return (p.size() >= 2 && p[1] == ':') || (!p.empty() && (p[0] == '\\' || p[0] == '/'));
}

/// p from the folder base, unless it is absolute already
inline std::string resolve(const std::string& base, const std::string& p) {
    if (p.empty() || absolute_path(p) || base.empty()) return p;
    const char last = base.back();
    return base + (last == '\\' || last == '/' ? "" : "\\") + p;
}

/// The same file, as Windows compares names: case and the kind of slash ignored
inline bool same_path(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        char x = a[i], y = b[i];
        if (x == '/') x = '\\';
        if (y == '/') y = '\\';
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

/// recomps.ini's games, in the file's order (a section without program= is left out; at most 64)
inline std::vector<Game> parse_library(const std::string& text, const std::string& base) {
    std::vector<Game> out;
    Game cur;
    bool in = false;
    auto flush = [&] {
        if (in && !cur.program.empty() && out.size() < 64) {
            cur.program = resolve(base, cur.program);
            if (!cur.dir.empty()) cur.dir = resolve(base, cur.dir);
            out.push_back(cur);
        }
        cur = Game{}, in = false;
    };
    size_t at = 0;
    while (at <= text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string l = trim(text.substr(at, end - at));
        at = end + 1;
        if (l.size() >= 3 && (unsigned char)l[0] == 0xEF && (unsigned char)l[1] == 0xBB && (unsigned char)l[2] == 0xBF) l = trim(l.substr(3));
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l[0] == '[') {
            flush();
            const size_t close = l.find(']');
            cur.name = printable(trim(l.substr(1, close == std::string::npos ? std::string::npos : close - 1)), 60);
            in = !cur.name.empty();
            continue;
        }
        const size_t eq = l.find('=');
        if (!in || eq == std::string::npos) continue;
        std::string k = trim(l.substr(0, eq)), v = trim(l.substr(eq + 1));
        for (char& ch : k) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
        if (k == "program" || k == "exe") cur.program = v;
        else if (k == "args") cur.args = v;
        else if (k == "dir") cur.dir = v;
    }
    flush();
    return out;
}

/// A name the game takes from hookshot_env.txt (host/hos_main.c env_line_allowed's prefixes)
inline bool env_key(const std::string& k) {
    static const char* const prefixes[] = {"RX_", "HOS_", "HL_", "HOOKSHOT_", "EDEN_", "NVN_", "TOTK_", "SDL_"};
    if (k.empty()) return false;
    for (char ch : k)
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')) return false;
    for (const char* p : prefixes)
        if (!k.compare(0, strlen(p), p)) return true;
    return false;
}

/// The file's lines, each without its line end
inline std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string l = text.substr(at, end - at);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        out.push_back(l);
        at = end + 1;
    }
    return out;
}

/// One line as a switch: true when it is one (on: NAME=VALUE, off: # NAME=VALUE)
inline bool env_parse_line(const std::string& raw, EnvLine& e) {
    std::string l = trim(raw);
    bool on = true;
    if (!l.empty() && l[0] == '#') {
        on = false;
        l = trim(l.substr(1));
    }
    const size_t eq = l.find('=');
    if (eq == std::string::npos) return false;
    const std::string k = l.substr(0, eq);
    if (!env_key(k)) return false;
    std::string v = l.substr(eq + 1);
    if (v.find(' ') != std::string::npos && !on) return false;   // (prose after a name and an =, in a note: not a switch)
    e.key = k, e.value = printable(trim(v), 40), e.on = on;
    return true;
}

inline std::vector<EnvLine> parse_env(const std::string& text) {
    std::vector<EnvLine> out;
    const std::vector<std::string> lines = split_lines(text);
    for (size_t i = 0; i < lines.size() && out.size() < 200; i++) {
        EnvLine e;
        if (env_parse_line(lines[i], e)) e.line = (int)i, out.push_back(e);
    }
    return out;
}

/// The file with line `line` switched on (its leading # taken away) or off ("# " put in front); every other byte kept.
/// The text unchanged when that line is not a switch or is so already
inline std::string toggle_env(const std::string& text, int line, bool on) {
    size_t at = 0;
    for (int i = 0; i < line; i++) {
        at = text.find('\n', at);
        if (at == std::string::npos) return text;
        at++;
    }
    if (at >= text.size()) return text;
    size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    size_t body_end = end;
    if (body_end > at && text[body_end - 1] == '\r') body_end--;
    const std::string body = text.substr(at, body_end - at);
    EnvLine e;
    if (!env_parse_line(body, e) || e.on == on) return text;
    std::string nb;
    if (on) {
        const size_t hash = body.find('#');
        size_t k = hash + 1;
        while (k < body.size() && (body[k] == ' ' || body[k] == '\t')) k++;
        nb = body.substr(0, hash) + body.substr(k);
    } else {
        size_t k = 0;
        while (k < body.size() && (body[k] == ' ' || body[k] == '\t')) k++;
        nb = body.substr(0, k) + "# " + body.substr(k);
    }
    return text.substr(0, at) + nb + text.substr(body_end);
}

/// A backup folder's name for a moment: 2026-12-21_03-10-42
inline std::string stamp_name(std::time_t t) {
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char b[80];
    snprintf(b, sizeof b, "%04d-%02d-%02d_%02d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return b;
}

/// A backup's name as the page shows it: 2026-12-21 03:10, and what follows the time (_auto: made before a restore)
inline std::string stamp_text(const std::string& name) {
    if (name.size() < 16 || name[4] != '-' || name[10] != '_') return printable(name, 40);
    std::string t = name.substr(0, 10) + " " + name.substr(11, 2) + ":" + name.substr(14, 2);
    if (name.size() > 19 && name.compare(19, 5, "_auto") == 0) t += "  (before a restore)";
    return t;
}

/// A file time as the page shows it
inline std::string time_text(std::time_t t) {
    if (t <= 0) return "-";
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char b[80];
    snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
    return b;
}

}  // namespace gamesmenu
