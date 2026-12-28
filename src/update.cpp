// A newer release of the mod, offered at the game's start and installed from GitHub if the player says so:
// core/src/update.cpp for a d3d9.dll. It asks at the game's first call for Direct3D: there is no game window yet and
// nothing of the game is changed. The release to offer, the checksum and the look at the download are
// core/shared/coop_update.cpp's.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <memory>
#include <string>
#include "game.h"
#include "../core/shared/coop_os.h"
#include "../core/shared/coop_update.h"
#include "../core/src/win.h"
#include "../build/version.h" // made by build.sh from VERSION

extern "C" IMAGE_DOS_HEADER __ImageBase;

static const char LIST[] = "https://api.github.com/repos/Arkkis/cod2coop/releases?per_page=30", FILENAME[] = "d3d9.dll";
static const DWORD WAIT = 5000; // the most the game's start waits for the list
static const char AGAIN[] = "COOP_UPDATED", OLDPID[] = "COOP_UPDATED_PID"; // for the game that an update starts
static const char NOW[] = "COOP_UPDATE_NOW"; // the player asked for it on the Co-op page
static const wchar_t TITLE[] = L"Call of Duty 2 co-op";

static CoopRelease g_rel;
static std::string g_dll; // this file

// ---- the check
struct Check { // shared with its thread, which may outlive the wait
    std::string url, err;
    bool found = false;
    CoopRelease rel;
};

static DWORD WINAPI CheckThread(void* p) {
    std::shared_ptr<Check> c = *(std::shared_ptr<Check>*)p;
    delete (std::shared_ptr<Check>*)p;
    DWORD status = 0;
    std::string list;
    char err[256] = "";
    if (!WinHttp("GET", c->url.c_str(), L"Accept: application/vnd.github+json\r\n", "", WAIT, 4 << 20, status, list,
                 err, sizeof err))
        c->err = err;
    else if (status != 200)
        c->err = "the server said " + std::to_string(status);
    else // a development build is offered the next one too
        c->found = CoopUpdatePick(list.c_str(), MOD_VERSION, CoopVersionIsPre(MOD_VERSION), FILENAME, c->rel);
    return 0;
}

static HANDLE Look(const std::shared_ptr<Check>& c) {
    c->url = LIST;
#ifdef COOP_TEST // no test waits for GitHub
    const char* t = getenv("COOP_UPDATE_URL");
    if (!t) return 0;
    c->url = t;
#endif
    auto* mine = new std::shared_ptr<Check>(c);
    HANDLE h = CreateThread(0, 0, CheckThread, mine, 0, 0);
    if (!h) delete mine;
    return h;
}

// asked: by the player, so no version is skipped.
static bool Newer(bool asked) {
    auto c = std::make_shared<Check>();
    HANDLE h = Look(c);
    if (!h) return false;
    bool done = WaitForSingleObject(h, WAIT) == WAIT_OBJECT_0;
    CloseHandle(h);
    if (!done || !c->err.empty()) {
        Log("update: no check (%s)", done ? c->err.c_str() : "it took too long");
        return false;
    }
    if (!c->found) {
        Log("update: " MOD_VERSION " is the newest");
        return false;
    }
    char skip[64];
    CoopIniString("update", "skip", "", skip, sizeof skip);
    g_rel = c->rel;
#ifdef COOP_TEST // the list must name https addresses; a test's own server on this PC has none
    for (std::string* u : {&g_rel.assetUrl, &g_rel.sumsUrl})
        if (!u->compare(0, 18, "https://127.0.0.1:")) u->erase(4, 1);
#endif
    bool skipped = !asked && !CoopVersionCompare(skip, g_rel.version.c_str());
    Log("update: %s is out%s", g_rel.version.c_str(), skipped ? ", the player skips it" : "");
    return !skipped;
}

// ---- installing
static std::string Fetch(const std::string& url, size_t most, std::string& out) {
    DWORD status = 0;
    char err[256] = "";
    if (!WinHttp("GET", url.c_str(), 0, "", 30000, most, status, out, err, sizeof err))
        return std::string("the download failed: ") + err;
    return status == 200 ? "" : "the download failed: the server said " + std::to_string(status);
}

static bool Put(const std::string& name, const std::string& data) {
    HANDLE f = CreateFileA(name.c_str(), GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    bool ok = WriteFile(f, data.data(), data.size(), &n, 0) && n == data.size() && FlushFileBuffers(f);
    CloseHandle(f);
    return ok;
}

// "": the new file is in place. Else why not, and the old one still is.
static std::string Install() {
    std::string sums, file, err = Fetch(g_rel.sumsUrl, 64 << 10, sums);
    if (!err.empty()) return err;
    std::string want = CoopSumsFind(sums.c_str(), FILENAME);
    if (want.empty()) return "the release has no checksum for d3d9.dll";
    err = Fetch(g_rel.assetUrl, 32 << 20, file);
    if (!err.empty()) return err;
    if (CoopSha256Hex(file.data(), file.size()) != want) return "the download does not match its checksum";
    if (!CoopLooksLikeDll32(file.data(), file.size())) return "the download is not the mod";
    std::string fresh = g_dll + ".new", old = g_dll + ".old";
    if (!Put(fresh, file)) {
        DeleteFileA(fresh.c_str());
        return "the game's folder cannot be written to";
    }
    // a DLL in use can be renamed, not overwritten
    if (!MoveFileExA(g_dll.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileA(fresh.c_str());
        return "the old d3d9.dll could not be moved aside";
    }
    if (!MoveFileExA(fresh.c_str(), g_dll.c_str(), 0)) {
        MoveFileExA(old.c_str(), g_dll.c_str(), 0);
        DeleteFileA(fresh.c_str());
        return "the new d3d9.dll could not take its place";
    }
    return "";
}

// ---- from the Co-op page
static std::shared_ptr<Check> g_look;
static HANDLE g_looking;

void UpdateLook() {
    if (g_looking) return;
    g_look = std::make_shared<Check>();
    g_looking = Look(g_look);
    if (!g_looking) g_look->err = "no thread";
}

int UpdateLooked(std::string& version) {
    if (!g_look || (g_looking && WaitForSingleObject(g_looking, 0) != WAIT_OBJECT_0)) return 0;
    if (g_looking) CloseHandle(g_looking);
    g_looking = 0;
    auto c = g_look;
    g_look.reset();
    if (!c->err.empty()) Log("update: no check (%s)", c->err.c_str());
    version = c->rel.version;
    return !c->err.empty() ? -1 : c->found ? 2 : 1;
}

bool StartAnew(bool update) {
    char exe[MAX_PATH];
    GetModuleFileNameA(0, exe, sizeof exe);
    SetEnvironmentVariableA("COOP_ROLE", "none");
    SetEnvironmentVariableA(NOW, update ? "1" : 0);
    SetEnvironmentVariableA(OLDPID, std::to_string(GetCurrentProcessId()).c_str());
    std::string cmd = GetCommandLineA();
    STARTUPINFOA si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (CreateProcessA(exe, &cmd[0], 0, 0, FALSE, 0, 0, 0, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Log("the game starts anew");
        Cmd("quit"); // the new one waits for it
        return true;
    }
    Log("the game did not start anew (error %lu)", GetLastError());
    SetEnvironmentVariableA(NOW, 0);
    SetEnvironmentVariableA(OLDPID, 0);
    return false;
}

// Returns only if the game did not start again.
static void Restart() {
    char exe[MAX_PATH];
    GetModuleFileNameA(0, exe, sizeof exe);
    SetEnvironmentVariableA(AGAIN, g_rel.version.c_str());
    SetEnvironmentVariableA(OLDPID, std::to_string(GetCurrentProcessId()).c_str());
    DeleteFileA("__CoD2SP_s"); // the game's mark of a start that never ended: it would ask about safe mode
    std::string cmd = GetCommandLineA();
    STARTUPINFOA si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (CreateProcessA(exe, &cmd[0], 0, 0, FALSE, 0, 0, 0, &si, &pi)) {
        Log("update: %s installed, the game starts again", g_rel.version.c_str());
        ReportEnd();
        ExitProcess(0);
    }
    Log("update: %s installed, the game did not start again (error %lu)", g_rel.version.c_str(), GetLastError());
    SetEnvironmentVariableA(AGAIN, 0);
    SetEnvironmentVariableA(OLDPID, 0);
    MessageBoxW(0, L"The update is installed. It is used from the next start of the game.", TITLE,
                MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
}

// ---- the window that asks
enum { INSTALL = 201, LATER, SKIP, INSTALLED = WM_APP + 1 };

static int g_pick;
static bool g_done;
static std::string g_err;
static HWND g_head;

static DWORD WINAPI InstallThread(void* w) {
    g_err = Install();
    PostMessageW((HWND)w, INSTALLED, 0, 0);
    return 0;
}

static bool CanInstall() {
    return !g_rel.assetUrl.empty() && !g_rel.sumsUrl.empty();
}

static LRESULT CALLBACK AskProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    int id = LOWORD(wp);
    if (m == WM_COMMAND && id >= INSTALL && id <= SKIP) {
        if (id == INSTALL && CanInstall()) {
            g_pick = INSTALL;
            SetWindowTextW(g_head, WinWide("Downloading version " + g_rel.version + "...").c_str());
            for (int i = INSTALL; i <= SKIP; i++) EnableWindow(GetDlgItem(w, i), FALSE);
            g_err = "the download did not start";
            if (HANDLE t = CreateThread(0, 0, InstallThread, w, 0, 0))
                CloseHandle(t);
            else
                PostMessageW(w, INSTALLED, 0, 0);
            return 0;
        }
        if (id == INSTALL) ShellExecuteA(0, "open", g_rel.pageUrl.c_str(), 0, 0, SW_SHOWNORMAL);
        g_pick = id == SKIP ? SKIP : LATER;
        DestroyWindow(w);
        return 0;
    }
    if (m == INSTALLED || (m == WM_CLOSE && g_pick != INSTALL)) DestroyWindow(w);
    if (m == INSTALLED || m == WM_CLOSE) return 0;
    if (m == WM_DESTROY) g_done = true;
    return DefWindowProcW(w, m, wp, lp);
}

static void Ask() {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = AskProc;
    wc.hInstance = (HINSTANCE)&__ImageBase;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"CoopUpdate";
    RegisterClassW(&wc);
    const int W = 600, H = 440;
    g_pick = LATER;
    g_done = false;
    HWND w = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"Call of Duty 2 co-op: update",
                             WS_CAPTION | WS_SYSMENU | WS_VISIBLE, (GetSystemMetrics(SM_CXSCREEN) - W) / 2,
                             (GetSystemMetrics(SM_CYSCREEN) - H) / 2, W, H, 0, 0, wc.hInstance, 0);
    if (!w) return;
    HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    std::string head = "Version " + g_rel.version + " of the co-op mod is out (you have " MOD_VERSION "). ";
    head += CanInstall() ? "Install it now? It is downloaded from GitHub and checked, then the game starts again. Both "
                           "players should have the same version."
                         : "The game cannot install this one by itself: its page has the download.";
    RECT r;
    GetClientRect(w, &r);
    int right = r.right - 12, low = r.bottom - 38;
    g_head = WinControl(w, L"STATIC", WinWide(head).c_str(), 0, 12, 10, right - 12, 44, 0, font);
    std::string notes = CoopNotesPlain(g_rel.notes, 6000);
    HWND n = WinControl(w, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 12, 58, right - 12,
                        low - 70, 0, font);
    SetWindowTextW(n, WinWide(notes.empty() ? "(no notes)" : notes).c_str());
    WinControl(w, L"BUTTON", CanInstall() ? L"Install" : L"Open the download page", BS_DEFPUSHBUTTON | WS_TABSTOP,
               right - 420, low, 160, 28, INSTALL, font);
    WinControl(w, L"BUTTON", L"Not now", WS_TABSTOP, right - 250, low, 110, 28, LATER, font);
    WinControl(w, L"BUTTON", L"Skip this version", WS_TABSTOP, right - 130, low, 130, 28, SKIP, font);
    SetForegroundWindow(w);
    SetFocus(GetDlgItem(w, INSTALL));
    MSG m;
    while (!g_done && GetMessageW(&m, 0, 0, 0) > 0) {
        if (IsDialogMessageW(w, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

// Before the log is opened: the game that installed an update still has it.
void UpdateWaitForOld() {
    char pid[16];
    if (!GetEnvironmentVariableA(OLDPID, pid, sizeof pid)) return;
    SetEnvironmentVariableA(OLDPID, 0);
    if (HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, strtoul(pid, 0, 10))) {
        WaitForSingleObject(p, 10000);
        CloseHandle(p);
    }
}

void UpdateCheck() {
    char s[MAX_PATH];
    GetModuleFileNameA((HMODULE)&__ImageBase, s, sizeof s);
    g_dll = s;
    DeleteFileA((g_dll + ".old").c_str());
    if (GetEnvironmentVariableA(AGAIN, s, sizeof s)) { // never twice in a row
        SetEnvironmentVariableA(AGAIN, 0);
        Log("update: started again after the update to %s, this is " MOD_VERSION, s);
        return;
    }
    CoopIniString("update", "check", "ask", s, sizeof s);
    char now[4];
    bool asked = GetEnvironmentVariableA(NOW, now, sizeof now);
    SetEnvironmentVariableA(NOW, 0);
    if ((!asked && !strncmp(s, "off", 3)) || !Newer(asked)) return;
    Ask();
    if (g_pick == SKIP) CoopIniWrite("update", "skip", g_rel.version.c_str());
    if (g_pick != INSTALL) {
        Log("update: %s", g_pick == SKIP ? "the player skips it" : "not now");
        return;
    }
    if (g_err.empty()) return Restart();
    Log("update: not installed: %s", g_err.c_str());
    MessageBoxW(0,
                WinWide("The update was not installed: " + g_err +
                        ".\n\nThe game starts with the version you have. The "
                        "download is also at\n" +
                        g_rel.pageUrl)
                    .c_str(),
                TITLE, MB_OK | MB_ICONWARNING | MB_TOPMOST);
}
