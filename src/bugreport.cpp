// Report bug on the Co-op page. The window of core/src/crashwatch.cpp opens beside the game, shows this game's log and
// takes a note; the game runs on. Once it is sent, the other player is told, and their next Report bug goes to the
// server under the same id. No log leaves a game without its own player's Send.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>

// core/src/crashwatch.cpp
int CoopBugReportOpen(char* id, size_t size, const char* side, bool joins); // 1 opened, 0 one is open, -1 not started
int CoopBugReportResult(char* out, size_t size); // 0 nothing new, 1 sent, 2 closed without sending, -1 not sent

static const DWORD HELD = 5 * 60 * 1000; // so long the other player's report can be joined

std::string g_notice;
static DWORD g_til;

static char g_mine[17]; // the open window's report, if the other player is to be told of it
static u32 g_mineLink;
static std::string g_theirs; // the other player's report
static u32 g_theirsLink;
static DWORD g_theirsAt;

void Notice(const char* s, bool page, int ms) {
    g_notice = s;
    g_til = GetTickCount() + ms;
    if (page) Cmd((std::string("set coop_notice \"") + s + "\"").c_str());
    Log("notice: %s", s);
}

void ReportBug() {
    char id[17] = "";
    bool joins = !g_theirs.empty() && NetLinkNo() == g_theirsLink && GetTickCount() - g_theirsAt < HELD;
    if (joins) strcpy(id, g_theirs.c_str());
    int r = CoopBugReportOpen(id, sizeof id, !NetUp() ? "alone" : g_host ? "host" : "guest", joins);
    if (r < 0) return Notice("The report window did not open. Send coop.log by hand.");
    if (!r) return Notice("A bug report is open already. Finish that one first.");
    g_theirs.clear();
    g_mineLink = joins ? 0 : NetLinkNo();
    strcpy(g_mine, id);
    Notice("The bug report is open in its own window. Write there what went wrong.");
}

void BugFrame() {
    if (!g_notice.empty() && (int)(GetTickCount() - g_til) > 0) {
        g_notice.clear();
        Cmd("set coop_notice \"\"");
    }
    std::string id;
    if (NetTakeBug(id)) {
        g_theirs = id;
        g_theirsLink = NetLinkNo();
        g_theirsAt = GetTickCount();
        Notice("Your friend reported a bug. To add your log, open Co-op and press Report bug.");
    }
    char said[256];
    int r = CoopBugReportResult(said, sizeof said);
    if (!r) return;
    // a report that could not be sent is saved, and may still be sent by hand
    if (r != 2 && g_mineLink && g_mineLink == NetLinkNo()) NetSendBug(g_mine);
    g_mineLink = 0;
    Notice(r == 1   ? "The bug report was sent. Thank you!"
           : r == 2 ? "The bug report was not sent."
                    : "The bug report was not sent. It is saved as coop-bug-report.txt beside the game.");
}
