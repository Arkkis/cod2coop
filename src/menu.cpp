// The Co-op page of the main menu, the mod's version beside the game's, and the guest's screen between two missions. Nothing
// on disk changes: ui/main.menu, ui/background.menu and ui/victoryscreen.menu are changed while the game reads them.
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include "game.h"

static const char kItem[] = R"(
itemDef { name coop text "Co-op" type ITEM_TYPE_BUTTON style WINDOW_STYLE_EMPTY textstyle TEXT_ON_BG_STYLE
 rect MAIN_RECT_X 271 MAIN_RECT_WIDTH MAIN_RECT_HEIGHT MAIN_RECT_HORZALIGN MAIN_RECT_VERTALIGN
 textalign 0 textscale MAIN_TEXTSCALE textalignx 0 textaligny MAIN_TEXTALIGN_Y textfont UI_FONT_NORMAL forecolor MAIN_FORECOLOR visible 1
 mouseEnter { play "mouse_over"; } action { play "mouse_click"; open coop_popmenu; } }
itemDef { name coopgoes text "The game goes on while this menu is open." style 0 textfont UI_FONT_NORMAL textstyle TEXT_ON_BG_STYLE
 rect MAIN_RECT_X 120 MAIN_RECT_WIDTH MAIN_RECT_HEIGHT MAIN_RECT_HORZALIGN MAIN_RECT_VERTALIGN
 textalign 0 textscale .25 textalignx 0 textaligny MAIN_TEXTALIGN_Y forecolor .95 .85 .5 1 visible 1 decoration
 dvarTest coop_goes showDvar { "1" } }
)";
// The items below ours move down: their text, where they are, where they go.
static const struct { const char *text, *from, *to; } kMove[] = {
    {"@MENU_OPTIONS", "MAIN_RECT_X 271", "MAIN_RECT_X 300"},
    {"@MENU_MULTIPLAYER", "MAIN_RECT_X 300", "MAIN_RECT_X 331"},
    {"@MENU_CREDITS", "MAIN_RECT_X 331", "MAIN_RECT_X 360"},
    {"@MENU_QUIT", "MAIN_RECT_X 360", "MAIN_RECT_X 390"},
};
// The page opens with the main menu when coop.cpp asks for it.
static const char kAfter[] = "uiScript openMenuOnDvarNot ui_playerProfileCount 1 player_profile;",
                  kOpen[] = "\nuiScript openMenuOnDvar coop_open \"1\" coop_popmenu;";
// A line ends after each rect: the game takes two more words of that line as its alignment.
// Words that come often are the menu file's own macros, for its size.
#define WORDS                                                                                                          \
    "\n#define CO_T style 0 textfont UI_FONT_NORMAL textscale\n"                                                       \
    "#define CO_A textalign 0 textalignx 0 textaligny 14 forecolor\n"                                                  \
    "#define CO_D visible 1 decoration dvarTest coop_role showDvar\n"                                                  \
    "#define CO_B type 1 style UI_BUTTON_STYLE textfont UI_FONT_NORMAL textstyle ITEM_TEXTSTYLE_SHADOWED textscale\n"  \
    "#define CO_C forecolor UI_BUTTON_TEXT_COLOR visible 1 dvarTest coop_role showDvar\n"                              \
    "#define CO_M mouseEnter { play \"mouse_over\"; } action { play \"mouse_click\"; setdvar coop_do\n"
#define SHOW(role) " { " role " } "
#define NONE "\"none\""
#define HOST "\"host\";\"hostlan\""
#define JOIN "\"join\""
#define GUEST "\"guest\""
#define ALL SHOW(NONE ";" HOST ";" JOIN ";" GUEST)
#define WIDE(name, text, x, y, w, half, scale, show, act)                                                              \
    "itemDef { name " name " text \"" text "\" CO_B " #scale " rect " #x " " #y " " #w " 24\n"                         \
    "textalign 1 textalignx " #half " textaligny 18 CO_C" show "CO_M " act "; } }\n"
#define BUTTON(name, text, x, y, show, act) WIDE(name, text, x, y, 90, 45, .4, show, act)
#define COLORED(what, y, scale, color, show)                                                                           \
    "itemDef { name line " what " CO_T " #scale " rect 20 " #y " 300 18\nCO_A " color " CO_D" show "}\n"
#define LINE(what, y, scale, show) COLORED(what, y, scale, ".9 .9 .9 1", show)
#define GROUP(name, y, show) COLORED("text \"" name "\"", y, .25, "POPMENU_HEADER_COLOR", show)
#define SETTING(what, label, y, show)                                                                                  \
    LINE("text \"" label "\"", y, .2, show)                                                                            \
    "itemDef { name value dvar \"coop_" what "\" CO_T .2 rect 205 " #y " 75 18\nCO_A .95 .85 .5 1 CO_D" show "}\n"     \
    "itemDef { name change text \"Change\" type 1 style WINDOW_STYLE_EMPTY textfont UI_FONT_NORMAL "                   \
    "textstyle ITEM_TEXTSTYLE_SHADOWED textscale .22 rect 285 " #y " 45 16\n"                                          \
    "textalign 0 textalignx 4 textaligny 14 CO_C" show "CO_M " what "; } }\n"
// clang-format off
static const char kPage[] =
    WORDS "menuDef { name \"coop_popmenu\" visible 0 fullscreen 0 rect 150 36 340 408\n"
    "focusColor GLOBAL_FOCUSED_COLOR style WINDOW_STYLE_FILLED border 1 bordercolor .5 .5 .5 .5 backcolor .08 .08 .06 1 "
    "popup onESC { setdvar coop_do no; close coop_popmenu; }\n"
    "itemDef { name head text \"Co-op\" style 0 textscale HEADER_SIZE textstyle ITEM_TEXTSTYLE_SHADOWED rect 20 8 200 24\n"
    "textalign 0 textalignx 0 textaligny 20 forecolor POPMENU_HEADER_COLOR visible 1 decoration }\n"
    // a question
    LINE("dvar \"coop_ask\"", 150, .25, SHOW("\"ask\""))
    BUTTON("yes", "Yes", 70, 190, SHOW("\"ask\""), "yes")
    BUTTON("no", "No", 180, 190, SHOW("\"ask\""), "no")
    // not connected
    LINE("text \"Host: you play the missions, a friend joins you.\"", 40, .22, SHOW(NONE))
    BUTTON("host", "Host", 230, 36, SHOW(NONE), "host")
    LINE("text \"Join: type or paste your friend's code.\"", 78, .22, SHOW(NONE ";" JOIN))
    "itemDef { name code type ITEM_TYPE_EDITFIELD text \"Code:\" dvar \"coop_join\" style 1 maxchars 40 maxPaintChars 24 "
    "rect 20 100 200 20\nborder 1 bordercolor .5 .5 .5 .5 textalign 0 textaligny 15 textalignx 8 textscale .27 "
    "forecolor .9 .9 .9 1 backcolor .2 .2 .2 .6 visible 1 dvarTest coop_role showDvar" SHOW(NONE ";" JOIN)
    "mouseEnter { play \"mouse_over\"; } action { play \"mouse_click\"; } }\n"
    BUTTON("paste", "Paste", 230, 67, SHOW(NONE ";" JOIN), "paste")
    BUTTON("join", "Join", 230, 98, SHOW(NONE ";" JOIN), "join")
    LINE("text \"Same network: leave the code empty.\"", 122, .22, SHOW(NONE ";" JOIN))
    // a guest without a link: the code can be entered again
    LINE("dvar \"coop_status\"", 34, .22, SHOW(JOIN))
    LINE("dvar \"coop_status2\"", 50, .22, SHOW(JOIN))
    // the host, the guest
    LINE("text \"Your invite code:\"", 36, .25, SHOW("\"host\""))
    LINE("dvar \"coop_invite\"", 56, .45, SHOW("\"host\""))
    BUTTON("copy", "Copy", 230, 52, SHOW("\"host\""), "copy")
    LINE("text \"Your friend must be on the same network.\"", 40, .22, SHOW("\"hostlan\""))
    LINE("text \"They leave the code empty and press Join.\"", 56, .22, SHOW("\"hostlan\""))
    LINE("text \"The host's mission opens here by itself.\"", 56, .22, SHOW(GUEST))
    LINE("dvar \"coop_status\"", 82, .22, SHOW(HOST ";" GUEST))
    LINE("dvar \"coop_status2\"", 98, .22, SHOW(HOST ";" GUEST))
    LINE("text \"Start or resume a mission. Your friend can join at any time.\"", 118, .2, SHOW(HOST))
    LINE("text \"Co-op has its own saves. Your saves from playing alone are safe.\"", 134, .2, SHOW(HOST))
    WIDE("stop", "Stop co-op", 230, 8, 90, 45, .3, SHOW(HOST ";" JOIN ";" GUEST), "stop")
    // settings
    GROUP("Game", 156, SHOW(NONE ";" HOST))
    SETTING("revive", "Downed player dies without help after:", 172, SHOW(NONE ";" HOST))
    SETTING("online", "When you host, play over:", 188, SHOW(NONE))
    GROUP("Keys", 208, ALL)
    SETTING("key", "Co-op (tap: mark, hold: get together):", 224, ALL)
    SETTING("savekey", "Save:", 240, SHOW(NONE ";" HOST))
    SETTING("loadkey", "Load the last save (hold):", 256, SHOW(NONE ";" HOST))
    GROUP("Program", 276, ALL)
    SETTING("borderless", "Window without a frame:", 292, ALL)
    SETTING("report", "After a crash, ask to send a report:", 308, ALL)
    SETTING("update", "At the start, look for a newer version:", 324, ALL)
    LINE("dvar \"coop_notice\"", 346, .2, ALL)
    WIDE("bug", "Report bug", 20, 372, 90, 45, .3, ALL, "bug")
    WIDE("look", "Check for update", 118, 372, 114, 57, .3, ALL, "look")
    WIDE("close", "Close", 240, 372, 80, 40, .3, ALL, "no; close coop_popmenu")
    "}\n";
// clang-format on

// Between two missions the guest can't choose anything: a line in place of the buttons.
static const char kNext[] =
    "itemDef { name coopbar style 1 rect 0 418 640 62 HORIZONTAL_ALIGN_FULLSCREEN VERTICAL_ALIGN_FULLSCREEN\n"
    "backcolor .04 .04 .04 1 visible 1 decoration dvarTest coop_role showDvar" SHOW("\"guest\"") "}\n"
    "itemDef { name coopline text \"The host starts the next mission. It opens here by itself.\" style 0 "
    "textfont UI_FONT_NORMAL textscale .35 textstyle ITEM_TEXTSTYLE_SHADOWED rect 0 436 640 24\n"
    "textalign 1 textalignx 320 textaligny 18 forecolor .9 .9 .9 1 visible 1 decoration dvarTest coop_role showDvar" SHOW("\"guest\"") "}\n";

static int g_file, g_length; // the open menu file and its own length
static bool g_main, g_back;  // it is ui/main.menu, ui/background.menu
static const int EXTRA = sizeof kItem + sizeof kPage + sizeof kOpen, ROOM = 0x7fff; // the game reads a menu into 0x8000 bytes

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
    // without its indents, empty lines and remarks there is room for our page
    bool text = false;
    for (size_t i = 0; i < whole.size(); i++) {
        char c = whole[i];
        if (!text && !whole.compare(i, 2, "//")) i = std::min(whole.find('\n', i), whole.size()), c = '\n';
        if (!text && !whole.compare(i, 2, "/*")) i = std::min(whole.find("*/", i + 2), whole.size() - 2) + 1, c = ' ';
        if (c == '"') text = !text;
        if (text || c == '"') {
            s += c;
            continue;
        }
        if (c == '\t' || c == '\r') c = ' ';
        bool gap = s.empty() || s.back() == '\n' || s.back() == ' ';
        if (c == '\n' && gap && !s.empty())
            s.back() = '\n';
        else if (!strchr(" \n", c) || !gap)
            s += c;
    }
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
    size_t move[4], after = s.find(kAfter), end = s.rfind('}'), at = s.npos;
    bool known = after != s.npos && end != s.npos;
    for (int k = 0; k < 4 && known; k++) {
        size_t text = s.find(kMove[k].text);
        move[k] = text == s.npos ? text : s.find(kMove[k].from, text);
        known = move[k] != s.npos && move[k] - text < 200;
        if (!k && known) at = s.rfind("itemDef", text);
    }
    if (!known || at == s.npos || at < after || end < at)
        Log("ui/main.menu is not the known one: no co-op page");
    else if ((int)s.size() + EXTRA > n)
        Log("no room for the co-op page");
    else {
        for (int k = 0; k < 4; k++) s.replace(move[k], strlen(kMove[k].to), kMove[k].to);
        s.insert(end, kPage);
        s.insert(at, kItem);
        s.insert(after + sizeof kAfter - 1, kOpen);
        Log("menu: %d of %d bytes", (int)s.size(), n);
    }
    s.resize(n, ' ');
    memcpy(p, s.data(), n);
    return true;
}
