// The Co-op page of the main menu. Nothing on disk changes: our lines go into ui/main.menu while the game reads it.
#include <stdio.h>
#include <string.h>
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
static const char kPage[] =
    "menuDef { name \"coop_popmenu\" visible 0 fullscreen 0 rect 150 70 340 348\n"
    "focusColor GLOBAL_FOCUSED_COLOR style "
    "WINDOW_STYLE_FILLED border 1 bordercolor .5 .5 .5 .5 backcolor .08 .08 .06 1 popup onESC { close coop_popmenu; }\n"
    "itemDef { name head text \"Co-op\" style 0 textscale HEADER_SIZE textstyle ITEM_TEXTSTYLE_SHADOWED rect 20 8 300 "
    "24\ntextalign 0 textalignx 0 textaligny 20 forecolor POPMENU_HEADER_COLOR visible 1 decoration }\n" LINE(
        "text \"Host: you play the missions, a friend joins you.\"", 40, .22, SHOW("\"none\""))
        BUTTON("host", "Host", 230, 36, SHOW("\"none\""), "setdvar coop_do host;") LINE(
            "text \"Join: type your friend's invite code here.\"", 78, .22,
            SHOW(
                "\"none\"")) "itemDef { name code type ITEM_TYPE_EDITFIELD text \"Code:\" dvar \"coop_join\" style 1 "
                             "maxchars 40 maxPaintChars 24 rect 20 100 200 20\nborder 1 bordercolor .5 .5 .5 .5 "
                             "textalign 0 textaligny 15 textalignx 8 textscale .27 "
                             "forecolor .9 .9 .9 1 backcolor .2 .2 .2 .6 visible 1" SHOW(
                                 "\"none\"") "mouseEnter { play \"mouse_over\"; } action { play \"mouse_click\"; } "
                                             "}\n" BUTTON("join", "Join", 230, 98, SHOW("\"none\""),
                                                          "setdvar coop_do join;") LINE("text \"Your invite code:\"",
                                                                                        40, .25, SHOW("\"host\""))
                                                 LINE("dvar \"coop_invite\"", 60, .45, SHOW("\"host\"")) LINE(
                                                     "text \"Start or resume a mission. Your friend can join at "
                                                     "any time.\"",
                                                     116, .22, SHOW("\"host\""))
                                                     LINE("text \"The host's mission opens here by itself.\"", 60, .22,
                                                          SHOW("\"guest\"")) LINE("dvar \"coop_status\"", 92, .22,
                                                                                  SHOW("\"host\";\"guest\""))
                                                         LINE("text \"To play alone again, restart the game.\"", 272,
                                                              .2, SHOW("\"host\";\"guest\""))
                                                             LINE(
                                                                 "text \"Without a code: a host on this network whose "
                                                                 "code is off.\"",
                                                                 120, .2,
                                                                 SHOW("\"none\"")) SETTING("online",
                                                                                           "Invite code when you host:",
                                                                                           144, SHOW("\"none\""))
                                                                 SETTING("bleedout",
                                                                         "Downed player is back without help after:",
                                                                         162, SHOW("\"none\";\"host\""))
                                                                     SETTING(
                                                                         "key",
                                                                         "Co-op key (tap: mark, hold: bring player 2):",
                                                                         180, "") SETTING("savekey", "Save key:", 198,
                                                                                          SHOW("\"none\";\"host\""))
                                                                         SETTING("loadkey",
                                                                                 "Key to load the last save:", 216,
                                                                                 SHOW("\"none\";\"host\""))
                                                                             SETTING("borderless",
                                                                                     "Window without a frame:", 234, "") SETTING("report", "After a crash, ask to send a report:", 252, "")
 LINE("dvar \"coop_notice\"", 290, .2, "") BUTTON("bug", "Report bug", 60, 314, "", "setdvar coop_do bug;")
                                                                                 BUTTON("close", "Close", 190, 314, "",
                                                                                        "close coop_popmenu;") "}\n";

static int g_file, g_length; // the open ui/main.menu and its own length
static const int EXTRA = sizeof kItem - 1 + sizeof kPage - 1, ROOM = 0x7fff; // the game reads a menu into 0x8000 bytes

int __cdecl MenuOpen(const char* name, int* h, int a, int b) { // the game opens a menu file
    int n = ((int(__cdecl*)(const char*, int*, int, int))0x41cda0)(name, h, a, b);
    g_file = 0;
    if (*h && n > 0 && n < ROOM && (!_stricmp(name, "ui/main.menu") || !_stricmp(name, "ui\\main.menu"))) {
        g_file = *h;
        g_length = n;
        n = n + EXTRA < ROOM ? n + EXTRA : ROOM;
    }
    return n;
}

bool MenuRead(char* p, int n, int h, FileIO read) {
    if (!g_file || h != g_file) return false;
    g_file = 0;
    std::string whole(g_length, ' '), s;
    read(&whole[0], g_length, h);
    // without its indents there is room for our page
    for (size_t i = 0; i < whole.size(); i++)
        if (!strchr(" \t\r", whole[i]) || (!s.empty() && s.back() != '\n' && whole[i] != '\r')) s += whole[i];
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
