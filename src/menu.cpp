// The Co-op page of the main menu, the mod's version beside the game's, and the guest's screen between two missions. Nothing
// on disk changes: ui/main.menu, ui/background.menu and ui/victoryscreen.menu are changed while the game reads them.
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include "game.h"

static const char kItem[] = R"(
itemDef { name coop text "Co-op" type ITEM_TYPE_BUTTON style WINDOW_STYLE_EMPTY textstyle TEXT_ON_BG_STYLE
 rect MAIN_RECT_X 390 MAIN_RECT_WIDTH MAIN_RECT_HEIGHT MAIN_RECT_HORZALIGN MAIN_RECT_VERTALIGN
 textalign 0 textscale MAIN_TEXTSCALE textalignx 0 textaligny MAIN_TEXTALIGN_Y textfont UI_FONT_NORMAL forecolor MAIN_FORECOLOR visible 1
 mouseEnter { play "mouse_over"; } action { play "mouse_click"; open coop_popmenu; } }
)";
// A line ends after each rect: the game takes two more words of that line as its alignment.
#define SHOW(role) " dvarTest coop_role showDvar { " role " } "
#define BUTTON(name, text, x, y, show, act)                                                                            \
    "itemDef { name " name " text \"" text                                                                             \
    "\" type 1 style UI_BUTTON_STYLE textfont UI_FONT_NORMAL textstyle ITEM_TEXTSTYLE_SHADOWED textscale .4 rect " #x  \
    " " #y " 90 24\n"                                                                                                  \
    "textalign 1 textalignx 45 textaligny 19 forecolor UI_BUTTON_TEXT_COLOR visible 1" show                            \
    " mouseEnter { play \"mouse_over\"; } action { play \"mouse_click\"; " act " } }\n"
#define LINE(what, y, scale, show)                                                                                     \
    "itemDef { name line " what " style 0 textfont UI_FONT_NORMAL textscale " #scale " rect 20 " #y                    \
    " 300 18\ntextalign 0 textalignx 0 textaligny 14 forecolor .9 .9 .9 1 visible 1 decoration" show " }\n"
#define SETTING(what, label, y, show)                                                                                  \
    LINE("text \"" label "\"", y, .22, show)                                                                           \
    "itemDef { name value dvar \"coop_" what "\" style 0 textfont UI_FONT_NORMAL textscale .22 rect 205 " #y           \
    " 70 18\ntextalign 0 textalignx 0 textaligny 14 forecolor .95 .85 .5 1 visible 1 decoration" show " }\n"           \
    "itemDef { name change text \"Change\" type 1 style WINDOW_STYLE_EMPTY textfont UI_FONT_NORMAL "                   \
    "textstyle ITEM_TEXTSTYLE_SHADOWED textscale .24 rect "                                                            \
    "280 " #y " 50 18\ntextalign 0 textalignx 4 textaligny 14 forecolor UI_BUTTON_TEXT_COLOR visible 1" show           \
    " mouseEnter { play \"mouse_over\"; } action { play \"mouse_click\"; setdvar coop_do " what "; } }\n"
// clang-format off
static const char kPage[] =
    "menuDef { name \"coop_popmenu\" visible 0 fullscreen 0 rect 150 70 340 348\n"
    "focusColor GLOBAL_FOCUSED_COLOR style WINDOW_STYLE_FILLED border 1 bordercolor .5 .5 .5 .5 backcolor .08 .08 .06 1 "
    "popup onESC { close coop_popmenu; }\n"
    "itemDef { name head text \"Co-op\" style 0 textscale HEADER_SIZE textstyle ITEM_TEXTSTYLE_SHADOWED rect 20 8 300 24\n"
    "textalign 0 textalignx 0 textaligny 20 forecolor POPMENU_HEADER_COLOR visible 1 decoration }\n"
    // not connected
    LINE("text \"Host: you play the missions, a friend joins you.\"", 40, .22, SHOW("\"none\""))
    BUTTON("host", "Host", 230, 36, SHOW("\"none\""), "setdvar coop_do host;")
    LINE("text \"Join: type or paste your friend's code.\"", 78, .22, SHOW("\"none\";\"join\""))
    "itemDef { name code type ITEM_TYPE_EDITFIELD text \"Code:\" dvar \"coop_join\" style 1 maxchars 40 maxPaintChars 24 "
    "rect 20 100 200 20\nborder 1 bordercolor .5 .5 .5 .5 textalign 0 textaligny 15 textalignx 8 textscale .27 "
    "forecolor .9 .9 .9 1 backcolor .2 .2 .2 .6 visible 1" SHOW("\"none\";\"join\"")
    "mouseEnter { play \"mouse_over\"; } action { play \"mouse_click\"; } }\n"
    BUTTON("paste", "Paste", 230, 67, SHOW("\"none\";\"join\""), "setdvar coop_do paste;")
    BUTTON("join", "Join", 230, 98, SHOW("\"none\";\"join\""), "setdvar coop_do join;")
    // a guest without a link: the code can be entered again
    LINE("dvar \"coop_status\"", 40, .22, SHOW("\"join\""))
    // the host, the guest
    LINE("text \"Your invite code:\"", 40, .25, SHOW("\"host\""))
    LINE("dvar \"coop_invite\"", 60, .45, SHOW("\"host\""))
    BUTTON("copy", "Copy", 230, 56, SHOW("\"host\""), "setdvar coop_do copy;")
    LINE("text \"Start or resume a mission. Your friend can join at any time.\"", 116, .22, SHOW("\"host\""))
    LINE("text \"The host's mission opens here by itself.\"", 60, .22, SHOW("\"guest\""))
    LINE("dvar \"coop_status\"", 92, .22, SHOW("\"host\";\"guest\""))
    LINE("text \"To play alone again, restart the game.\"", 272, .2, SHOW("\"host\";\"guest\";\"join\""))
    // settings
    LINE("text \"Without a code: a host on this network whose code is off.\"", 120, .2, SHOW("\"none\""))
    SETTING("online", "Invite code when you host:", 144, SHOW("\"none\""))
    SETTING("revive", "Downed player dies without help after:", 162, SHOW("\"none\";\"host\""))
    SETTING("key", "Co-op key (tap: mark, hold: bring player 2):", 180, "")
    SETTING("savekey", "Save key:", 198, SHOW("\"none\";\"host\""))
    SETTING("loadkey", "Key to load the last save:", 216, SHOW("\"none\";\"host\""))
    SETTING("borderless", "Window without a frame:", 234, "")
    SETTING("report", "After a crash, ask to send a report:", 252, "")
    SETTING("update", "At the start, look for a newer version:", 270, SHOW("\"none\""))
    LINE("dvar \"coop_notice\"", 290, .2, "")
    BUTTON("bug", "Report bug", 60, 314, "", "setdvar coop_do bug;")
    BUTTON("close", "Close", 190, 314, "", "close coop_popmenu;")
    "}\n";
// clang-format on

// Between two missions the guest can't choose anything: a line in place of the buttons.
static const char kNext[] =
    "itemDef { name coopbar style 1 rect 0 418 640 62 HORIZONTAL_ALIGN_FULLSCREEN VERTICAL_ALIGN_FULLSCREEN\n"
    "backcolor .04 .04 .04 1 visible 1 decoration" SHOW("\"guest\"") "}\n"
    "itemDef { name coopline text \"The host starts the next mission. It opens here by itself.\" style 0 "
    "textfont UI_FONT_NORMAL textscale .35 textstyle ITEM_TEXTSTYLE_SHADOWED rect 0 436 640 24\n"
    "textalign 1 textalignx 320 textaligny 18 forecolor .9 .9 .9 1 visible 1 decoration" SHOW("\"guest\"") "}\n";

static int g_file, g_length; // the open menu file and its own length
static bool g_main, g_back;  // it is ui/main.menu, ui/background.menu
static const int EXTRA = sizeof kItem - 1 + sizeof kPage - 1, ROOM = 0x7fff; // the game reads a menu into 0x8000 bytes

static bool Is(const char* name, const char* file) {
    return !_strnicmp(name, "ui", 2) && (name[2] == '/' || name[2] == '\\') && !_stricmp(name + 3, file);
}

int __cdecl MenuOpen(const char* name, int* h, int a, int b) { // the game opens a menu file
    int n = ((int(__cdecl*)(const char*, int*, int, int))0x41cda0)(name, h, a, b);
    g_file = 0;
    g_main = Is(name, "main.menu");
    g_back = Is(name, "background.menu");
    if (*h && n > 0 && n < ROOM && (g_main || g_back || Is(name, "victoryscreen.menu"))) {
        g_file = *h;
        g_length = n;
        if (!g_back) n = std::min(n + (g_main ? EXTRA : (int)sizeof kNext - 1), ROOM);
    }
    return n;
}

bool MenuRead(char* p, int n, int h, FileIO read) {
    if (!g_file || h != g_file) return false;
    g_file = 0;
    std::string whole(g_length, ' '), s;
    read(&whole[0], g_length, h);
    if (g_back) { // the line with the game's version shows ours too (coop.cpp); the two names are equally long
        size_t at = whole.find("\"shortversion\"");
        if (at == whole.npos)
            Log("ui/background.menu is not the known one: no co-op version");
        else
            whole.replace(at, 14, "\"coop_version\"");
        memcpy(p, whole.data(), std::min(n, g_length));
        return true;
    }
    // without its indents there is room for our page
    for (size_t i = 0; i < whole.size(); i++)
        if (!strchr(" \t\r", whole[i]) || (!s.empty() && s.back() != '\n' && whole[i] != '\r')) s += whole[i];
    if (!g_main) {
        // the end of the first menu of the file; the second one is a notice
        size_t first = s.find("menuDef"), second = first == s.npos ? first : s.find("menuDef", first + 7),
               end = second == s.npos ? second : s.rfind('}', second);
        if (end == s.npos || end < first || (int)(s.size() + sizeof kNext - 1) > n)
            Log("ui/victoryscreen.menu is not the known one: no line for the guest");
        else
            s.insert(end, kNext);
        s.resize(n, ' ');
        memcpy(p, s.data(), n);
        return true;
    }
    size_t quit = s.find("open quit_popmenu"), at = quit == s.npos ? quit : s.find("itemDef", quit), end = s.rfind('}');
    if (at == s.npos || end == s.npos || end < at)
        Log("ui/main.menu is not the known one: no co-op page");
    else if ((int)s.size() + EXTRA > n)
        Log("no room for the co-op page");
    else {
        s.insert(end, kPage);
        s.insert(at, kItem);
    }
    s.resize(n, ' ');
    memcpy(p, s.data(), n);
    return true;
}
