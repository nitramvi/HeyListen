/* (hookshot) The Insert menu's Restart now (gpu/vk/vk_menu.cpp): it saves its options and asks the window to close for a
   restart (WM_APP + 9: host/display.c, host/posix/display_sdl.c). The window closes as when the player closes it, and at
   the very end of that, instead of only exiting, the game is started again:
     Linux: the process becomes the game again (execve) with the arguments and the environment it started with
     (/proc/self/cmdline and /proc/self/environ: hookshot_env.txt's lines are read again, not kept), so whatever waits
     for it (the launcher, a stream, a test) still has it. The game is bin/hookshot on disk, never run from inside the
     AppImage (hookshot-launch starts it with the AppImage's variables taken away), so /proc/self/exe is the game;
     argv[0] on the PATH if that is gone (the folder built again meanwhile).
     Windows: a new process of this executable (GetModuleFileNameW) with this one's command line (GetCommandLineW), in
     the same folder and environment; then this one exits. */
#include "hos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#ifdef _WIN32
#include <shellapi.h>   /* ((heylisten-arc) ShellExecuteA: launch_next) */
#endif

static volatile LONG relaunch_asked;

void hos_relaunch_ask(void) { InterlockedExchange(&relaunch_asked, 1); }

#ifdef _WIN32
static void relaunch(void) {
    wchar_t exe[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH * 4);
    if (!n || n >= MAX_PATH * 4) {
        hos_log("restart: this executable's path was not found: the game only exits");
        return;
    }
    const wchar_t *line = GetCommandLineW();
    const size_t len = wcslen(line);
    wchar_t *cmd = (wchar_t *)malloc((len + 1) * sizeof *cmd);   /* (CreateProcessW may write into it) */
    if (!cmd) return;
    memcpy(cmd, line, (len + 1) * sizeof *cmd);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    /* (the new process waits for this one to end before it moves hookshot_log.txt to .1 and opens its own: this one still
       has it open until it exits, and a rename of an open file fails on Windows, so the new run overwrote the old run's
       log. hos_main.c reads HOS_RESTART_OF) */
    wchar_t pid[16];
    swprintf(pid, 16, L"%lu", (unsigned long)GetCurrentProcessId());
    SetEnvironmentVariableW(L"HOS_RESTART_OF", pid);
    if (CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        hos_log("restart: the game could not be started again (error %lu): it only exits", (unsigned long)GetLastError());
        hos_log_flush();
    }
    free(cmd);
}
#else
#include "hos_relaunch.h"
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

extern char **environ;

static void relaunch(void) {
    HosRelaunch r;
    if (!hos_relaunch_command("/proc/self/cmdline", "/proc/self/environ", &r)) {
        hos_log("restart: this process's command was not found: the game only exits");
        hos_log_flush();
        return;
    }
    /* (every file this process opened closes with it, as at an exit: the new one opens its own) */
    DIR *d = opendir("/proc/self/fd");
    if (d) {
        const int skip = dirfd(d);
        for (struct dirent *e; (e = readdir(d));) {
            const int fd = atoi(e->d_name);
            if (fd > 2 && fd != skip) fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC);
        }
        closedir(d);
    }
    fflush(NULL);
    execve("/proc/self/exe", r.argv, r.envp);
    environ = r.envp;   /* (execvp searches the PATH of the environment it is given: the one the game started with) */
    execvp(r.argv[0], r.argv);
    hos_log("restart: the game could not be started again: it only exits");
    hos_log_flush();
}
#endif

/* ((heylisten-arc) the Insert menu's Games tab, gpu/vk/vk_menu.cpp: the game it chose to start next, in this process's
   environment (HL_LAUNCH_NEXT, the program: an .exe or anything Windows opens, a .bat or a shortcut; HL_LAUNCH_ARGS, its
   arguments; HL_LAUNCH_DIR, the folder it starts in, the program's own by default). Started here, at the very end, once this
   game's caches are saved, and this process exits right after: two games never share the memory for long. The variables
   are taken away first, so the game started does not inherit them, nor this run's saves folder) */
static int launch_next(void) {
#ifdef _WIN32
    char prog[MAX_PATH * 4], args[4096], dir[MAX_PATH * 4];
    const DWORD np = GetEnvironmentVariableA("HL_LAUNCH_NEXT", prog, sizeof prog);
    if (!np || np >= sizeof prog) return 0;
    const DWORD na = GetEnvironmentVariableA("HL_LAUNCH_ARGS", args, sizeof args);
    if (na >= sizeof args) args[0] = 0;
    else if (!na) args[0] = 0;
    DWORD nd = GetEnvironmentVariableA("HL_LAUNCH_DIR", dir, sizeof dir);
    if (!nd || nd >= sizeof dir) {   /* (the program's own folder) */
        snprintf(dir, sizeof dir, "%s", prog);
        char *slash = strrchr(dir, 92), *fwd = strrchr(dir, 47);
        if (fwd > slash) slash = fwd;
        if (slash) *slash = 0;
        else dir[0] = 0;
    }
    SetEnvironmentVariableA("HL_LAUNCH_NEXT", NULL);
    SetEnvironmentVariableA("HL_LAUNCH_ARGS", NULL);
    SetEnvironmentVariableA("HL_LAUNCH_DIR", NULL);
    SetEnvironmentVariableA("HL_USER_DIR_NOW", NULL);
    SetEnvironmentVariableA("HOS_RESTART_OF", NULL);
    /* (the code page is UTF-8, nx2/win_manifest.py: the A function takes the paths as they are) */
    const HINSTANCE r = ShellExecuteA(NULL, "open", prog, args[0] ? args : NULL, dir[0] ? dir : NULL, SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32) {
        hos_log("games: %s could not be started (ShellExecute %d): the game only exits", prog, (int)(INT_PTR)r);
        hos_log_flush();
        return 0;
    }
    hos_log("games: started %s", prog);
    hos_log_flush();
    return 1;
#else
    const char *prog = getenv("HL_LAUNCH_NEXT");
    if (!prog || !*prog) return 0;
    char cmd[8192];
    const char *args = getenv("HL_LAUNCH_ARGS"), *dir = getenv("HL_LAUNCH_DIR");
    snprintf(cmd, sizeof cmd, "%s%s%s%s\"%s\" %s &", dir && *dir ? "cd \"" : "", dir && *dir ? dir : "", dir && *dir ? "\" && " : "",
             "exec ", prog, args ? args : "");
    unsetenv("HL_LAUNCH_NEXT"), unsetenv("HL_LAUNCH_ARGS"), unsetenv("HL_LAUNCH_DIR"), unsetenv("HL_USER_DIR_NOW");
    hos_log("games: starting %s", prog);
    hos_log_flush();
    return system(cmd) == 0;
#endif
}

/* The window was closed (host/display.c's WM_CLOSE, host/posix/display_sdl.c's quit): the game exits, and starts again
   first when the menu asked for it */
void hos_window_closed_exit(void) {
    const int again = relaunch_asked != 0;
    hos_log(again ? "display: window closed for a restart (the Insert menu's Restart now)" : "display: window closed, exiting");
    /* (STUT3) the pipeline cache first, as the menu's Restart saves it: the close ended the process with the session's new
       pipelines unsaved. At most a second: the exit stays prompt, and a save cut short leaves the old file whole */
    int rx_save_caches_at_exit(unsigned budget_ms);
    rx_save_caches_at_exit(1000);
    hos_log_flush();
    void hos_crash_clean_end(void);
    hos_crash_clean_end();
    if (again) relaunch();
    else launch_next();
    ExitProcess(0);
}
