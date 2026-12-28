// The other player's name above their head, and markers: a tap on the co-op key marks what the player looks at, for
// both. Holding it brings player 2 to the host. The host decides; each game draws for itself, every picture.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include <algorithm>

static const int HOLD = 2000, STAYS = 12000; // ms

struct Marker {
    bool on;
    float at[3];
    int ent; // the soldier it stays on, or 0
};

struct Mate {
    float at[3];
    int down; // 1: player 1, 2: player 2, 4: the guest plays
    float yaw;
};

// Both sides: what is shown. The guest's comes from the host.
static Marker g_mark[2];
static Mate g_mate;
static int g_helped; // percent: how far the one who is down has been helped up
static int g_quit;   // percent: how long they have held USE to give up
static int g_left;   // seconds until they die, or what else ReviveLeft tells
static std::string g_big; // in the middle of the screen, why the mission starts over
static DWORD g_bigAt;

void ShowBig(const char* s) {
    g_big = s;
    g_bigAt = GetTickCount();
}

// ---- the key

static int g_keys[KEYS] = {'T', VK_F5, VK_F9}; // Windows' numbers of them
#ifdef COOP_TEST
static DWORD g_pressTil[KEYS]; // cmd.txt: held until then

void CoopPress(int ms, int key) {
    if (key >= 0 && key < KEYS) g_pressTil[key] = (GetTickCount() + ms) | 1;
}
#endif

// A letter, a digit, F1 to F12, or "" for none; false: none of these, or another key of ours.
bool SetKey(int key, const char* k) {
    int f = 0, to;
    if ((k[0] == 'F' || k[0] == 'f') && sscanf(k + 1, "%d", &f) == 1 && f >= 1 && f <= 12)
        to = VK_F1 + f - 1;
    else if (isalnum((u8)k[0]) && !k[1])
        to = toupper(k[0]);
    else if (!k[0])
        to = 0;
    else
        return false;
    for (int i = 0; i < KEYS; i++)
        if (to && i != key && g_keys[i] == to) return false;
    g_keys[key] = to;
    return true;
}

// What the player has to press, or "" for none.
std::string KeyName(int key) {
    int k = g_keys[key];
    return !k ? "" : k >= VK_F1 && k <= VK_F12 ? "F" + std::to_string(k - VK_F1 + 1) : std::string(1, (char)k);
}

static bool OurWindow() {
    DWORD p = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &p);
    return p == GetCurrentProcessId();
}

// The key that is pressed now, by the name SetKey knows, or "".
std::string PressedKey() {
    if (!OurWindow()) return "";
    for (int k = '0'; k <= 'Z'; k++)
        if (isalnum(k) && (GetAsyncKeyState(k) & 0x8000)) return std::string(1, (char)k);
    for (int f = 1; f <= 12; f++)
        if (GetAsyncKeyState(VK_F1 + f - 1) & 0x8000) return "F" + std::to_string(f);
    return "";
}

// A key is pressed that SetKey does not take. Return and Escape are the menu's own.
bool OtherKey() {
    if (!OurWindow()) return false;
    for (int k = VK_BACK; k < 0xff; k++)
        if (k != VK_RETURN && k != VK_ESCAPE && !(k >= '0' && k <= 'Z' && isalnum(k)) && !(k >= VK_F1 && k <= VK_F12) &&
            (GetAsyncKeyState(k) & 0x8000))
            return true;
    return false;
}

// Not while the player types, is in a menu, or in another window.
bool CoopKey(int key) {
#ifdef COOP_TEST
    if (g_pressTil[key] && (int)(g_pressTil[key] - GetTickCount()) > 0) return true;
#endif
    if (g_catcher || !(GetAsyncKeyState(g_keys[key]) & 0x8000)) return false;
    return OurWindow();
}

// ---- host

static int g_markEnd[2];

static void Mark(int n) {
    struct {
        float frac;
        u8 a[0x18];
        u16 ent;
        u8 b[0x62];
    } r = {};

    u32 e = Ent(n), p = Ps(e), ride = Rides(e);
    float eye[3], to[3], none[3] = {}, yaw = PsAngles(p)[1] * 0.0174533f, pitch = PsAngles(p)[0] * 0.0174533f;
    CallA(0x4e8b70, e, (u32)eye);
    to[0] = eye[0] + 10000 * cosf(pitch) * cosf(yaw);
    to[1] = eye[1] + 10000 * cosf(pitch) * sinf(yaw);
    to[2] = eye[2] - 10000 * sinf(pitch);
    // through both players: the partner is often right in front
    int was[2] = {(int)Contents(E0), (int)Contents(E1)};
    Contents(E0) = Contents(E1) = 0;
    ((void(__cdecl*)(void*, const float*, float*, float*, const float*, int, int))G(u32, 0x5a9190 + 12))(
        &r, eye, none, none, to, ride < NOBODY ? ride : n, 0x280e831);
    Contents(E0) = was[0];
    Contents(E1) = was[1];
    if (r.frac >= 1) return; // the sky
    Marker& m = g_mark[n];
    m.on = true;
    for (int i = 0; i < 3; i++) m.at[i] = eye[i] + (to[i] - eye[i]) * r.frac;
    u32 hit = r.ent < g_entities ? Ent(r.ent) : 0;
    bool enemy = hit && Type(hit) == SOLDIER && Health(hit) > 0 && Sentient(hit) && Sentient(E0) &&
                 G(int, Sentient(hit) + 4) != G(int, Sentient(E0) + 4);
    m.ent = enemy ? r.ent : 0;
    g_markEnd[n] = g_time + STAYS;
    Log("player %d marks %s at %.0f %.0f %.0f", n + 1, enemy ? "an enemy" : "a place", m.at[0], m.at[1], m.at[2]);
}

// Player n asked for it, and is told when it cannot be.
static void Regroup(int n) {
    if (g_down[n])
        SayTo(n, "You are down. Your friend has to help you up first.");
    else if (g_down[!n])
        SayTo(n, "Help your friend up first.");
    else if (Bring())
        Each(1, "You are beside your friend now.", "Your friend is beside you now.");
    else if (Riding(E0) || Riding(E1))
        SayTo(n, "You cannot be brought together on this ride.");
    else
        SayTo(n, n ? "There is no room for you beside your friend." : "There is no room for your friend beside you.");
}

// The key of a player at a time: a tap marks, holding brings player 2.
void KeyIs(int n, bool held, int time) {
    static int since[2];
    static bool done[2];
    if (since[n] && time < since[n]) since[n] = 0;
    if (held) {
        if (!since[n]) {
            since[n] = time;
            done[n] = false;
        } else if (!done[n] && time - since[n] >= HOLD) {
            done[n] = true;
            Regroup(n);
        }
    } else if (since[n]) {
        if (!done[n]) time - since[n] < 700 ? Mark(n) : SayTo(n, "Hold the key until the bar is full.");
        since[n] = 0;
    }
}

static bool g_pressed; // the host's key, between two server frames

void HostKey() {
    if (CoopKey()) g_pressed = true;
}

// Each server frame.
void Tags() {
    KeyIs(0, g_pressed, g_time);
    g_pressed = false;
    char b[96];
    static std::string sent[2];
    static u32 link;
    bool fresh = link != g_restarts;
    link = g_restarts;
    for (int n = 0; n < 2; n++) {
        Marker& m = g_mark[n];
        u32 e = Ent(m.ent);
        if (m.on &&
            (g_time > g_markEnd[n] || g_markEnd[n] - g_time > STAYS || (m.ent && (!InUse(e) || Health(e) <= 0))))
            m.on = false;
        *b = 0;
        if (m.on) snprintf(b, sizeof b, "%.0f %.0f %.0f %d", m.at[0], m.at[1], m.at[2], m.ent);
        if (!fresh && sent[n] == b) continue;
        sent[n] = b;
        SendValue(n ? "mark1" : "mark0", b);
    }
    int helped = HelpedUp() / 4 * 4;
    if (fresh || helped != g_helped) SendValue("helped", std::to_string(g_helped = helped));
    int quit = GivingUp() / 4 * 4;
    if (fresh || quit != g_quit) SendValue("giveup", std::to_string(g_quit = quit));
    int left = ReviveLeft();
    if (fresh || left != g_left) SendValue("left", std::to_string(g_left = left));
    // the guest's game knows the host's place only while they could see each other
    int down = (g_down[0] ? 1 : 0) | (g_down[1] || g_over ? 2 : 0) | 4;
    float *o = Origin(E0), d = 0, yaw = PsAngles(Ps(E0))[1], turned = fabsf(remainderf(yaw - g_mate.yaw, 360));
    for (int i = 0; i < 3; i++) d += fabsf(o[i] - g_mate.at[i]);
    if (!fresh && d < 80 && turned < 30 && down == g_mate.down) return;
    memcpy(g_mate.at, o, 12);
    g_mate.down = down;
    g_mate.yaw = yaw;
    snprintf(b, sizeof b, "%.0f %.0f %.0f %d %.0f", o[0], o[1], o[2], down, yaw);
    SendValue("mate", b);
}

void ClearTags() {
    g_mark[0].on = g_mark[1].on = false;
    g_mate.down = g_helped = g_quit = g_left = 0;
}

// ---- guest

// Their health does not tell: a hit can leave 1 to a player who still stands.
bool GuestDown() {
    return g_mate.down & 2;
}

bool MeDown() {
    return NetUp() && g_mate.down & 4 && g_mate.down & (g_host ? 1 : 2);
}

bool TakeTag(const char* name, const char* v) {
    if (!strcmp(name, "mate")) {
        sscanf(v, "%f %f %f %d %f", &g_mate.at[0], &g_mate.at[1], &g_mate.at[2], &g_mate.down, &g_mate.yaw);
        return true;
    }
    if (!strcmp(name, "giveup")) {
        g_quit = atoi(v);
        return true;
    }
    if (!strcmp(name, "helped")) {
        g_helped = atoi(v);
        return true;
    }
    if (!strcmp(name, "left")) {
        g_left = atoi(v);
        return true;
    }
    if (!strcmp(name, "big")) {
        ShowBig(v);
        return true;
    }
    if (strcmp(name, "mark0") && strcmp(name, "mark1")) return false;
    Marker& m = g_mark[name[4] - '0'];
    m.on = sscanf(v, "%f %f %f %d", &m.at[0], &m.at[1], &m.at[2], &m.ent) == 4;
    return true;
}

// ---- drawing, in both games

// Where this picture shows an entity.
static bool Shown(int n, float* at) {
    if (n <= 0 || n >= 1024) return false;
    u32 c = 0xf7eb80 + n * 0x184;
    if (!G(u8, c + 0x140)) return false;
    memcpy(at, (float*)(c + 0x148), 12);
    return true;
}

// With no room for both, as in a pipe, the players can stand inside each other. The picture would then show the other
// one's body and gun from within.
extern "C" int __cdecl InsideMate() {
    float at[3];
    const float* eye = (float*)0xf79150;
    if (!Shown(1, at) || (g_mate.down & (g_host ? 2 : 1))) return 0;
    float up = eye[2] - at[2];
    return hypotf(at[0] - eye[0], at[1] - eye[1]) < 22 && up > -10 && up < 80;
}

// A player entity is drawn like any model, 4acf53, or not at all.
__asm__(".globl _MateEntry\n"
        "_MateEntry:\n"
        " pushal\n"
        " call _InsideMate\n"
        " testl %eax,%eax\n"
        " popal\n"
        " jne 1f\n"
        " pushl $0x4acf53\n"
        " ret\n"
        "1:\n"
        " popl %ebx\n"
        " ret\n");

static u32 Bits(float f) {
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

static void Box(float x, float y, float w, float h, const float* color) {
    u32 white = G(u32, 0x1107440);
    if (white)
        ((void(__cdecl*)(float, float, float, float, float, float, float, float, const float*, u32))G(u32, 0x617b5c))(
            x, y, w, h, 0, 0, 1, 1, color, white);
}

// Around the middle x; band: on a dark one.
static void Text(const char* s, float x, float y, const float* color, float size = 0.32f, bool band = false) {
    static const float kBand[4] = {0, 0, 0, 0.6f};
    u32 font = G(u32, 0x1107458);
    if (!font) return;
    float scale = size * G(float, 0x793944);
    int w;
    __asm__ volatile("pushl %2\n pushl $0\n pushl %1\n call *%0\n addl $12,%%esp"
                     : "=a"(w)
                     : "r"(s), "r"(Bits(scale)), "0"(0x4c3720), "S"(font)
                     : "ecx", "edx", "memory", "cc");
    float most = G(int, 0xf79140) * 0.94f;
    if (w > most) {
        scale *= most / w;
        w = most;
    }
    float high = 48 * scale; // of a line
    if (band) Box(x - w / 2 - high / 2, y - high, w + high, high * 1.4f, kBand);
    // 5: the place counts in the screen's own points
    u32 args[7] = {(u32)s, 0x7fffffff, Bits(x - w / 2), Bits(y), Bits(scale), (u32)color, 3};
    u32* p = args;
    __asm__ volatile("pushl %%ebx\n movl $5,%%ebx\n pushl 24(%%eax)\n pushl 20(%%eax)\n pushl 16(%%eax)\n"
                     " pushl 12(%%eax)\n pushl 8(%%eax)\n pushl 4(%%eax)\n pushl (%%eax)\n movl $0x4c3790,%%eax\n"
                     " call *%%eax\n addl $28,%%esp\n popl %%ebx"
                     : "+a"(p)
                     : "S"(font), "D"(5)
                     : "ecx", "edx", "memory", "cc");
}

// Above a place in the world; outside the view: at the edge of the screen, on its side.
static void Above(const float* at, float up, const char* name, const float* color) {
    const float *eye = (float*)0xf79150, *axis = (float*)0xf7915c;
    float d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] + up - eye[2]}, v[3];
    for (int i = 0; i < 3; i++) v[i] = d[0] * axis[i * 3] + d[1] * axis[i * 3 + 1] + d[2] * axis[i * 3 + 2];
    float w = G(int, 0xf79140), h = G(int, 0xf79144);
    float sx = v[1] / tanf(G(float, 0xf79148) * 0.00872665f), sy = v[2] / tanf(G(float, 0xf7914c) * 0.00872665f);
    float depth = v[0], side = std::max(fabsf(sx), fabsf(sy));
    bool behind = depth < 1;
    if (behind) depth = std::max(1.f, side);
    float x = w / 2 * (1 - sx / depth), y = behind ? h : h / 2 * (1 - sy / depth); // behind: at the bottom
    x = std::min(w * 0.94f, std::max(w * 0.06f, x));
    y = std::min(h * 0.85f, std::max(h * 0.08f, y));
    char b[64];
    int away = (int)(sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / 39.37f);
    if (away > 5)
        snprintf(b, sizeof b, "%s  %d m", name, away);
    else
        snprintf(b, sizeof b, "%s", name);
    Text(b, G(int, 0xf79138) + x, G(int, 0xf7913c) + y, color);
}

// In the middle, at a part of the screen's height.
static void Line(const char* s, float y, const float* color, float size = 0.32f) {
    Text(s, G(int, 0xf79138) + G(int, 0xf79140) / 2, G(int, 0xf7913c) + G(int, 0xf79144) * y, color, size, true);
}

// The key that the player has for USE, as the game's own hints name it.
static const char* UseKey() {
    static char name[256];
    static DWORD at;
    if (at && GetTickCount() - at < 1000) return name;
    at = GetTickCount() | 1;
    ((void(__cdecl*)())0x4cd850)();
    int keys;
    u32 what = (u32) "+activate";
    __asm__ volatile("call *%0" : "=a"(keys), "+c"(what) : "0"(0x4cdbf0), "S"(name) : "edx", "memory", "cc");
    if (keys <= 0) strcpy(name, "USE");
    return name;
}

// Beside a player who is down, or looking at them: how to help.
static void HelpHint(const float* at, const float* color) {
    const float *eye = (float*)0xf79150, *ahead = (float*)0xf7915c;
    float d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] + 15 - eye[2]};
    float flat = sqrtf(d[0] * d[0] + d[1] * d[1]), away = sqrtf(flat * flat + d[2] * d[2]);
    bool close = flat < 115 && fabsf(d[2]) < 100; // HelpUp's reach
    if (!close && d[0] * ahead[0] + d[1] * ahead[1] + d[2] * ahead[2] < away * 0.97f) return;
    char b[340];
    snprintf(b, sizeof b, close ? "Hold %s to help your friend up" : "Go closer and hold %s to help your friend up",
             UseKey());
    Line(b, 0.62f, color);
}

static void Bar(float y, float percent, const float* color) {
    static const float kBack[4] = {0, 0, 0, 0.6f};
    float sw = G(int, 0xf79140), sh = G(int, 0xf79144), w = sh * 0.3f, h = sh * 0.014f, edge = std::max(1.f, sh / 480);
    float x = G(int, 0xf79138) + (sw - w) / 2;
    y = G(int, 0xf7913c) + sh * y;
    Box(x - edge, y - edge, w + 2 * edge, h + 2 * edge, kBack);
    Box(x, y, w * std::min(100.f, percent) / 100, h, color);
}

// For both players, under the hint: how far the one who is down has been helped up.
static void HelpBar(bool me, const float* color) {
    static float shown;
    static DWORD last;
    DWORD now = GetTickCount();
    float step = std::min<DWORD>(now - last, 100) * 0.1f; // percent; the values come in steps
    last = now;
    if (g_helped <= 0) {
        shown = 0;
        return;
    }
    shown += std::min(step, std::max(-step, g_helped - shown));
    if (me) Line("Getting up", 0.62f, color);
    Bar(0.64f, shown, color);
}

// For both players while one is down: what happens now, and how long the other one has to help.
static void TimeLeft(bool me) {
    static const float kMe[4] = {1, 0.9f, 0.4f, 1}, kOther[4] = {1, 1, 1, 1};
    if (g_left < -1) return;
    char b[120] = "", left[40] = "";
    if (g_left > 0) snprintf(left, sizeof left, "%d second%s left", g_left, g_left == 1 ? "" : "s");
    if (me)
        snprintf(b, sizeof b, "You are down. %s%s%s",
                 g_left < 0 ? "You get up by yourself on this ride." : "Your friend can help you up.",
                 *left ? " " : "", *left ? (std::string(left) + ".").c_str() : "");
    else if (g_left < 0)
        snprintf(b, sizeof b, "Your friend gets up by themselves on this ride.");
    else if (*left)
        snprintf(b, sizeof b, "%s to help your friend up", left);
    if (*b) Line(b, 0.56f, me ? kMe : kOther, me ? 0.45f : 0.36f);
    if (!me || g_left < 0 || g_helped > 0) return;
    if (g_quit > 0) {
        Line("Giving up. Keep holding.", 0.62f, kOther);
        Bar(0.64f, g_quit, kOther);
    } else {
        char how[340];
        snprintf(how, sizeof how, "Hold %s to give up and load the last checkpoint", UseKey());
        Line(how, 0.62f, kOther);
    }
}

// While the co-op key is held to bring the players together. A tap marks, and shows no bar.
static void HoldBar(const float* color) {
    static DWORD since;
    DWORD now = GetTickCount();
    if (!CoopKey())
        since = 0;
    else if (!since)
        since = now | 1;
    int held = since ? now - since : 0;
    if (held < 300 || held > HOLD) return;
    Line(g_host ? "Bringing your friend to you..." : "Going to your friend...", 0.7f, color);
    Bar(0.72f, held * 100.f / HOLD, color);
}

// Once, when both play and this player has taken their first steps: the keys of co-op.
static void Lesson(const float* color) {
    static DWORD since, shown;
    static float from[3];
    static bool done;
    if (done || g_waiting || g_mate.down & 3) return;
    const float* eye = (float*)0xf79150;
    DWORD now = GetTickCount() | 1;
    if (!since) since = now;
    if (now - since < 9000) { // the mission's black start picture
        memcpy(from, eye, 12);
        return;
    }
    float went = fabsf(eye[0] - from[0]) + fabsf(eye[1] - from[1]);
    if (!shown && (went > 30 || now - since > 25000)) shown = now;
    if (!shown) return;
    if (now - shown > 12000) {
        done = true;
        return;
    }
    std::string k = KeyName(0), save = KeyName(1), load = KeyName(2), b;
    if (!k.empty()) {
        b = "Tap " + k + ": mark an enemy or a place.  Hold " + k +
            (g_host ? ": bring your friend to you." : ": go to your friend.");
        Line(b.c_str(), 0.25f, color, 0.36f);
    }
    if (!g_host) return;
    b = save.empty() ? "" : save + ": save the game.";
    if (!load.empty()) b += (b.empty() ? "" : "  ") + ("Hold " + load) + ": load the last save.";
    if (!b.empty()) Line(b.c_str(), 0.31f, color, 0.36f);
}

void DrawTags() {
    static const float kMate[4] = {0.6f, 0.85f, 1, 0.8f}, kDown[4] = {1, 0.35f, 0.25f, 1},
                       kEnemy[4] = {1, 0.3f, 0.2f, 0.9f}, kPlace[4] = {1, 0.85f, 0.3f, 0.9f};
    if (!g_notice.empty()) Line(g_notice.c_str(), 0.2f, kPlace);
    int load = LoadHeld();
    if (load > 15) {
        Line("Loading the last save...", 0.7f, kPlace);
        Bar(0.72f, load, kPlace);
    }
    if (!NetUp() || !(g_mate.down & 4)) return;
    float at[3];
    // each game shows the other player as entity 1
    if (!Shown(1, at)) memcpy(at, g_host ? Origin(E1) : g_mate.at, 12);
    bool down = g_mate.down & (g_host ? 2 : 1);
    Above(at, down ? 30 : 80,
          down ? "Friend is down" : "Friend", down ? kDown : kMate);
    if (down && !g_over && !(g_mate.down & (g_host ? 1 : 2))) HelpHint(at, kPlace);
    bool me = g_mate.down & (g_host ? 1 : 2);
    HelpBar(me, kPlace);
    if (me || down) TimeLeft(me);
    if (load <= 15) HoldBar(kPlace);
    Lesson(kPlace);
    for (Marker& m : g_mark) {
        if (!m.on) continue;
        bool body = m.ent && Shown(m.ent, at);
        Above(body ? at : m.at, body ? 80 : 10, m.ent ? "Enemy" : "Here", m.ent ? kEnemy : kPlace);
    }
}

// Over the mission's own pictures too.
void DrawBig() {
    static const float color[4] = {1, 0.9f, 0.4f, 1};
    if (!g_big.empty() && GetTickCount() - g_bigAt < 6000) Line(g_big.c_str(), 0.45f, color, 0.45f);
}

static void __cdecl HostDraw() {
    DrawTags();
    ((void(__cdecl*)())0x4bf8b0)();
}

// After the mission's own texts and its black start picture.
static void __cdecl HostDrawLast() {
    static const float color[4] = {1, 0.85f, 0.3f, 0.9f};
    if (g_waiting) {
        char b[64];
        snprintf(b, sizeof b, "Waiting for your friend: %d", WaitLeft());
        Line(b, 0.3f, color);
    }
    DrawBig();
    ((void(__cdecl*)())0x4bf340)();
}

// The compass shows the soldiers of one's own side from a table that it fills from the picture. It is drawn once more
// with only the other player in it, in their colour.
struct Dot {
    int time;
    float x, y, yaw;
    int ping, pinging;
};

static void __cdecl Compass(float* rect, u32 material, float* color) {
    auto draw = (void(__cdecl*)(float*, u32, float*))0x4c0f20;
    draw(rect, material, color);
    if (!NetUp() || !(g_mate.down & 4)) return;
    static const int DOTS = 32;
    Dot *dots = (Dot*)0xf79a88, was[DOTS], mate = {g_drawnTime};
    float at[3];
    if (Shown(1, at))
        mate.yaw = G(float, 0xf7eb80 + 0x184 + 0x158);
    else {
        memcpy(at, g_host ? Origin(E1) : g_mate.at, 12);
        mate.yaw = g_host ? PsAngles(Ps(E1))[1] : g_mate.yaw;
    }
    mate.x = at[0];
    mate.y = at[1];
    int& count = G(int, G(u32, 0xf5bd28) + 0x85c8);
    int n = count;
    memcpy(was, dots, sizeof was);
    memset(dots, 0, sizeof was);
    dots[0] = mate;
    count = 0;
    float blue[4] = {0.35f, 0.75f, 1, color[3]}, red[4] = {1, 0.35f, 0.25f, color[3]};
    u32 white = G(u32, 0xf5bca0); // the icon of a soldier who shoots
    draw(rect, white ? white : material, g_mate.down & (g_host ? 2 : 1) ? red : blue);
    count = n;
    memcpy(dots, was, sizeof was);
}

// Whoever is down sees no gun in their own hands either.
extern "C" int __cdecl NoGun() {
    return MeDown();
}

extern "C" void GunEntry(); // draws the player's own gun and hands, ebx: their state
__asm__(".globl _GunEntry\n"
        "_GunEntry:\n"
        " pushal\n"
        " call _NoGun\n"
        " testl %eax,%eax\n"
        " popal\n"
        " jne 1f\n"
        " pushl $0x4b6d40\n"
        "1:\n"
        " ret\n");

void HookTags() {
    HookCall(0x4b026f, (void*)GunEntry);
    HookCall(0x4aa8a3, (void*)Compass);
    if (!g_host) return; // the guest's: AimDraw
    HookCall(0x4bfabe, (void*)HostDraw);
    HookCall(0x4bfb34, (void*)HostDrawLast);
}
