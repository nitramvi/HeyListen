// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

/* (heylisten-arc) The Insert menu's Games tab: the state and the actions (vk_menu.cpp draws it, vk_menu_games.h, and feeds
   it the keys, the pad and the mouse). One page of lines, in three sections:

   - Games: the games recomps.ini lists (gamesmenu_core.h), this one marked Playing. Choosing another and pressing again
     closes this game, as Quit does (the options and the pipeline cache saved first), and starts that one once this process
     has ended (host/hos_relaunch.c reads HL_LAUNCH_NEXT): never two games in memory at once. recomps.ini is looked for
     beside the executable, then one and two folders up (C:\Recomps\recomps.ini for C:\Recomps\HeyListen\bin\HeyListen.exe).
   - Saves: this game's slots and when each was last written; Back up now copies the whole save folder to
     <user>/save-backups/<date and time>; Restore (pressed twice) backs up the saves as they are first (_auto), puts the backup
     in their place and restarts the game, which reads its saves at the start.
   - This game's switches: hookshot_env.txt's lines, On or Off, applied by Restart now.

   Everything runs on the menu's thread: the files are small (a save folder is a few hundred KB). */
#pragma once

#include <ctime>
#include <string>
#include <vector>

#include "gamesmenu_core.h"

namespace gamesmenu {

enum LineKind { L_HEAD, L_GAME, L_NOTE, L_BACKUP_NOW, L_SLOT, L_BACKUP, L_ENV, L_RESTART };

struct Line {
    LineKind kind = L_NOTE;
    int index = -1;       // (the game, the backup or the switch it stands for)
    std::string text, value;
};

struct Backup {
    std::string name;     // (the folder's name)
};

struct App {
    std::string game_dir, user_dir, env_path, library_path;
    std::vector<Game> games;
    int current = -1;     // (this game in games, -1 when recomps.ini does not list it)
    std::vector<std::pair<std::string, std::time_t>> slots;   // (slot folder's name, its progress.sav's time)
    std::vector<Backup> backups;
    std::string env_text;
    std::vector<EnvLine> env;
    std::vector<Line> lines;
    int sel = 0;
    int confirm = -1;     // (the line whose action waits for its second press)
    bool restart_needed = false;
    std::string result;
    bool result_bad = false;
};
App& app();

enum Action { A_NONE = 0, A_LAUNCH, A_RESTART };

struct Keys {
    bool up = false, down = false, left = false, right = false, confirm = false, back = false;
};
struct Outcome {
    bool changed = false, back_used = false;
    Action action = A_NONE;
    Game launch;          // (A_LAUNCH: what to start once this game has closed)
};

/// The tab is on screen: everything read again. game_dir: the executable's folder
void shown(const std::string& game_dir);
/// One tick of keys
Outcome input(const Keys& k);
/// The mouse over or on a line
void point(int line);
/// Whether a line can be selected
bool selectable(const Line& l);
/// What the selected line says under the list (its help and its gold line)
void describe(std::string& title, std::string& help, std::string& gold);
/// The confirm prompt's word for the selected line
const char* confirm_word();

}  // namespace gamesmenu
