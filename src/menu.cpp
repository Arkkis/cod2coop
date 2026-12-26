// The Co-op page of the main menu. Nothing on disk changes: our lines go into ui/main.menu while the game reads it.
#include <stdio.h>
#include <string.h>
#include <string>
#include "net.h"
void Log(const char* f, ...);
typedef int(__cdecl* FileIO)(void*, int, int);

static const char kItem[] = R"(
itemDef { name coop text "Co-op" type ITEM_TYPE_BUTTON style WINDOW_STYLE_EMPTY textstyle TEXT_ON_BG_STYLE
 rect MAIN_RECT_X 390 MAIN_RECT_WIDTH MAIN_RECT_HEIGHT MAIN_RECT_HORZALIGN MAIN_RECT_VERTALIGN
 textalign 0 textscale MAIN_TEXTSCALE textalignx 0 textaligny MAIN_TEXTALIGN_Y textfont UI_FONT_NORMAL forecolor MAIN_FORECOLOR visible 1
 mouseEnter { play "mouse_over"; } action { play "mouse_click"; open coop_popmenu; } }
)";
#define SHOW(role) " dvarTest coop_role showDvar { " role " } "
#define BUTTON(name, text, x, y, show, act)                                                                            \
    "itemDef { name " name " text \"" text                                                                             \
    "\" type 1 style UI_BUTTON_STYLE textfont UI_FONT_NORMAL textstyle ITEM_TEXTSTYLE_SHADOWED textscale .4 rect " #x  \
    " " #y " 90 24 "                                                                                                   \
    "textalign 1 textalignx 45 textaligny 19 forecolor UI_BUTTON_TEXT_COLOR visible 1" show                            \
    " mouseEnter { play \"mouse_over\"; } action { play \"mouse_click\"; " act " } }\n"
#define LINE(what, y, scale, show)                                                                                     \
    "itemDef { name line " what " style 0 textfont UI_FONT_NORMAL textscale " #scale " rect 20 " #y                    \
    " 300 18 textalign 0 textalignx 0 textaligny 14 forecolor .9 .9 .9 1 visible 1 decoration" show " }\n"
static const char kPage[] =
    "menuDef { name \"coop_popmenu\" visible 0 fullscreen 0 rect 150 140 340 190 focusColor GLOBAL_FOCUSED_COLOR style "
    "1 border 1 popup onESC { close coop_popmenu; }\n"
    "itemDef { name back style WINDOW_STYLE_FILLED rect 0 0 340 190 border 1 bordercolor .5 .5 .5 .5 forecolor 1 1 1 1 "
    "backcolor .08 .08 .06 1 visible 1 decoration }\n"
    "itemDef { name head text \"Co-op\" style 0 textscale HEADER_SIZE textstyle ITEM_TEXTSTYLE_SHADOWED rect 20 8 300 "
    "24 textalign 0 textalignx 0 textaligny 20 forecolor POPMENU_HEADER_COLOR visible 1 decoration }\n" LINE(
        "text \"Host: you play the missions, a friend joins you.\"", 40, .22,
        SHOW("\"none\"")) BUTTON("host", "Host", 230, 36, SHOW("\"none\""), "setdvar coop_do host;")
        LINE("text \"Join: type your friend's invite code here.\"", 78, .22,
             SHOW("\"none\"")) "itemDef { name code type ITEM_TYPE_EDITFIELD text \"Code:\" dvar \"coop_join\" style 1 "
                               "maxchars 40 maxPaintChars 24 rect 20 100 200 20 border 1 bordercolor .5 .5 .5 .5 "
                               "textalign 0 textaligny 15 textalignx 8 textscale .27 "
                               "forecolor .9 .9 .9 1 backcolor .2 .2 .2 .6 visible 1" SHOW(
                                   "\"none\"") "mouseEnter { play \"mouse_over\"; } action { play \"mouse_click\"; } "
                                               "}\n" BUTTON("join", "Join", 230, 98, SHOW("\"none\""),
                                                            "setdvar coop_do join;") LINE("text \"Your invite code:\"",
                                                                                          40, .25, SHOW("\"host\""))
                                                   LINE("dvar \"coop_invite\"", 60, .45, SHOW("\"host\""))
                                                       LINE("text \"Start or resume a mission. Your friend can join at "
                                                            "any time.\"",
                                                            116, .22, SHOW("\"host\""))
                                                           LINE("text \"The host's mission opens here by itself.\"", 60,
                                                                .22,
                                                                SHOW("\"guest\"")) LINE("dvar \"coop_status\"", 92, .22,
                                                                                        SHOW("\"host\";\"guest\""))
                                                               LINE("text \"To play alone again, restart the game.\"",
                                                                    134, .2, SHOW("\"host\";\"guest\""))
                                                                   BUTTON("close", "Close", 125, 158, "",
                                                                          "close coop_popmenu;") "}\n";

static int g_file;
static const int EXTRA = sizeof kItem - 1 + sizeof kPage - 1;

int __cdecl MenuOpen(const char* name, int* h, int a, int b) { // the game opens a menu file
    int n = ((int(__cdecl*)(const char*, int*, int, int))0x41cda0)(name, h, a, b);
    g_file = 0;
    if (*h && n > 0 && (!_stricmp(name, "ui/main.menu") || !_stricmp(name, "ui\\main.menu"))) {
        if (n + EXTRA < 0x8000) {
            g_file = *h;
            n += EXTRA;
        } else
            Log("no room for the co-op page");
    }
    return n;
}

bool MenuRead(char* p, int n, int h, FileIO read) {
    if (!g_file || h != g_file) return false;
    g_file = 0;
    int k = n - EXTRA;
    read(p, k, h);
    std::string s(p, k);
    size_t quit = s.find("open quit_popmenu"), at = quit == s.npos ? quit : s.find("itemDef", quit), end = s.rfind('}');
    if (at == s.npos || end == s.npos || end < at) {
        Log("ui/main.menu is not the known one: no co-op page");
        memset(p + k, ' ', EXTRA);
        return true;
    }
    s.insert(end, kPage);
    s.insert(at, kItem);
    memcpy(p, s.data(), n);
    return true;
}
