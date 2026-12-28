// What each player hears: the other player's weapon and steps, music, the echo and background of a place.
#include "coop.h"
#include <windows.h>
#include <map>

// ---- the other player's shots and steps come from where they are: both games would play them as one's own
extern "C" {
void EventEntry();
void EchoEntry();
void SoundEntry1();
void SoundEntry2();

void __cdecl PlayEvent(u32 event, u32 cent) {
    u32 snap = G(u32, 0xf5bd28);
    bool other = snap && G(u8, cent + 0xa0) == 1 && G(u16, cent + 0xa8) != G(u32, snap + 0xb0);
    if (other) G(u8, cent + 0xa0) = 2; // any type that is neither a player nor a soldier
    u32 a = event, c = cent, f = 0x4ba8d0;
    __asm__ volatile("call *%2" : "+a"(a), "+c"(c), "+r"(f) : : "edx", "memory", "cc");
    if (other && G(u8, cent + 0xa0) == 2) G(u8, cent + 0xa0) = 1;
}

}

// ---- music: both games start it when the mission does. The host also says what plays and where it is, for a guest
// whose game was loading.
static const int MUSIC = 0x20; // the game's channel
typedef void(__stdcall* StreamAt)(u32, int* length, int* now);
typedef void(__stdcall* StreamTo)(u32, int ms);

static bool Playing() {
    u32 a = 0, slot = MUSIC, f = 0x49f3f0;
    __asm__ volatile("call *%2" : "+a"(a), "+S"(slot), "+r"(f) : : "ecx", "edx", "memory", "cc");
    return !(a & 0xff);
}

static std::string Song() {
    u32 alias = G(u32, 0x793dc0 + MUSIC * 0x50 + 0x20);
    if (!alias || !Playing() || G(float, 0x793ce4) < 0) return ""; // nothing, or it fades out
    return G(const char*, alias);
}

static int SongAt(int* length) {
    int now = 0;
    *length = 0;
    G(StreamAt, 0x56a35c)(G(u32, 0xf48a10 + MUSIC * 4), length, &now);
    return now;
}

static void TellSong(bool always) {
    static std::string told;
    std::string song = Song();
    if (song == told && !always) return;
    told = song;
    int length;
    int at = song.empty() ? 0 : SongAt(&length);
    SendValue("music", std::to_string(at) + " " + std::to_string(g_time) + " " + song);
}

// Guest
static std::string g_song, g_lateEcho;
static int g_songAt, g_songTime; // where it was, and when in the mission
static DWORD g_songTick;

bool TakeSound(const char* name, const char* value) {
    if (!strcmp(name, "echo")) {
        if (strlen(value) < 256) g_lateEcho = value;
        return true;
    }
    if (strcmp(name, "music")) return false;
    int n = 0;
    if (sscanf(value, "%d %d %n", &g_songAt, &g_songTime, &n) < 2 || strlen(value) >= 128) return true;
    g_song = value + n;
    g_songTick = GetTickCount();
    return true;
}

// Each frame of a level that is ready. The mission's own command comes about now too, so give it a moment.
void GuestSong() {
    if (g_song.empty() || GetTickCount() - g_songTick < 500) return;
    std::string song;
    song.swap(g_song);
    if (Song() != song) {
        u32 a = (u32)song.c_str(), f = 0x401e20;
        __asm__ volatile("call *%1" : "+a"(a), "+r"(f) : : "ecx", "edx", "memory", "cc");
        if (!a) return;
        u32 zero = 0, stop = 0x442fb0, start = 0x443030;
        __asm__ volatile("pushl $0\n call *%1\n addl $4,%%esp"
                         : "+D"(zero), "+S"(stop) : : "eax", "ecx", "edx", "memory", "cc");
        __asm__ volatile("pushl $1\n call *%1\n addl $4,%%esp"
                         : "+a"(a), "+S"(start) : : "ecx", "edx", "memory", "cc");
        if (!Playing()) return;
    }
    int length, now = SongAt(&length), since = G(int, 0xf708dc) - g_songTime;
    if (since < 0 || since > 60000) since = GetTickCount() - g_songTick;
    if (length <= 0) return;
    int want = (g_songAt + since) % length;
    if (abs(want - now) < 1000) return;
    G(StreamTo, 0x56a3a8)(G(u32, 0xf48a10 + MUSIC * 4), want);
    Log("music %s from %d ms, was at %d", song.c_str(), want, now);
}

// Guest: the echo that was set while the level was loading.
void LateEcho() {
    if (g_lateEcho.empty()) return;
    std::vector<std::string> word = {"rever2"};
    bool quoted = false, open = false;
    for (char c : g_lateEcho) {
        if (c == '"') quoted = !quoted;
        else if (c == ' ' && !quoted) open = false;
        else {
            if (!open) word.push_back("");
            open = true;
            word.back() += c;
        }
    }
    u32 count = G(u32, 0x6c0280), kept[8];
    if (word.size() > 8) return;
    for (u32 i = 0; i < word.size(); i++) {
        kept[i] = G(u32, 0x6bb680 + i * 4);
        G(u32, 0x6bb680 + i * 4) = (u32)word[i].c_str();
    }
    G(u32, 0x6c0280) = word.size();
    ((void(__cdecl*)())0x4a6ad0)(); // the host's command
    for (u32 i = 0; i < word.size(); i++) G(u32, 0x6bb680 + i * 4) = kept[i];
    G(u32, 0x6c0280) = count;
    Log("late echo%s", g_lateEcho.c_str());
    g_lateEcho.clear();
}

// ---- echo and background sound, by the place where each player is
// The mission has one state for both, which changes with whoever walks into another place. Its name is level.ambient.
struct Place {
    std::string track; // the background sound; empty: not known
    std::string echo;  // the command's text after its name; empty: none
};
static std::map<std::string, Place> g_places;
static std::string g_in[2], g_track[2], g_echo[2], g_map;
static int g_priority, g_lastTime, g_touched[2][2048], g_volume[2];

// The game's list of the names that a map gives values to: text, number, type.
static u32 Field(const char* name) {
    for (const char* p = G(const char*, 0x9bef08); p && *p;) {
        const char* end = p + strlen(p) + 1;
        if (!_stricmp(p, name)) return G(u16, end);
        p = end + 3;
    }
    return 0;
}

static std::string Text(u32 object, const char* field) {
    if (!object) return "";
    u32 name = Field(field), a = name, type = 0, f = 0x4652d0;
    if (!name) return "";
    __asm__ volatile("pushl %%ebx\n movl %3,%%ebx\n call *%2\n popl %%ebx"
                     : "+a"(a), "=d"(type), "+D"(f)
                     : "S"(object)
                     : "ecx", "memory", "cc");
    if (type != 2) return ""; // numbers need no release
    std::string s = Str(a);
    ((void(__cdecl*)(u32))0x4633e0)(a);
    return s;
}

static std::string Now() {
    return Text(G(u32, 0x9bef2c), "ambient");
}

static void SetTrack(int n, const std::string& track, int end) {
    if (track == g_track[n]) return;
    g_track[n] = track;
    std::string s = "n\\" + track + "\\t\\" + std::to_string(end);
    ((void(__cdecl*)(int, const char*))0x448b80)(n ? 5 : 3, s.c_str());
}

static void Send(u32 client, const char* s) {
    u32 c = client, f = 0x44a3b0;
    __asm__ volatile("pushl %2\n pushl $0x56ca4c\n call *%1\n addl $8,%%esp"
                     : "+c"(c), "+D"(f)
                     : "S"(s)
                     : "eax", "edx", "memory", "cc");
}

static void SetEcho(int n, const std::string& echo) {
    if (echo == g_echo[n]) return;
    g_echo[n] = echo;
    std::string s = n ? "rever2" + echo : "reverb" + echo;
    if (echo.empty()) s = (n ? "deactivatereverc " : "deactivatereverb ") + std::to_string(g_priority) + " 2";
    if (!n || g_joined) Send(0, s.c_str());
    if (n && g_joined) SendValue("echo", echo);
}

static void Fresh() {
    if (g_map == MapName() && g_time >= g_lastTime) {
        g_lastTime = g_time;
        return;
    }
    if (g_map != MapName()) g_places.clear();
    g_map = MapName();
    g_lastTime = g_time;
    memset(g_touched, 0, sizeof g_touched);
    memset(g_volume, 0, sizeof g_volume);
    AmbientFresh();
    std::string s = Str(ConfigStr(3)), in = Now();
    size_t a = s.find("n\\"), b = s.find("\\t\\");
    for (int n = 0; n < 2; n++) {
        g_in[n] = in;
        g_echo[n] = in.empty() ? "" : g_places[in].echo;
        g_track[n] = a == 0 && b != std::string::npos ? s.substr(2, b - 2) : "";
    }
}

// What the mission does now is for the players in that place, or for both if nobody is there.
static std::string Current() {
    Fresh();
    std::string in = Now();
    if (g_in[0] != in && g_in[1] != in) g_in[0] = g_in[1] = in;
    return in;
}

static void Enter(int n, const std::string& in) {
    if (g_in[n] != in) Log("player %d in %s", n + 1, in.c_str());
    g_in[n] = in;
    auto p = g_places.find(in);
    if (p == g_places.end() || p->second.track.empty()) return; // the mission is about to say
    SetTrack(n, p->second.track, g_time + 1000);
    SetEcho(n, p->second.echo);
}

static void __cdecl hTrack(int, const char* s) {
    const char* t = strstr(s, "\\t\\");
    std::string in = Current(), track = t && t > s + 2 ? std::string(s + 2, t) : "";
    g_places[in].track = track;
    Log("background %s in %s", track.c_str(), in.c_str());
    for (int n = 0; n < 2; n++)
        if (g_in[n] == in) SetTrack(n, track, t ? atoi(t + 3) : g_time);
}

static void __cdecl hStop(int, const char* s) {
    Fresh();
    for (auto& p : g_places) p.second.track.clear();
    for (int n = 0; n < 2; n++) {
        g_track[n].clear();
        ((void(__cdecl*)(int, const char*))0x448b80)(n ? 5 : 3, s);
    }
}

extern "C" void __cdecl Echo(u32 client, const char*, const char* s) {
    std::string in = Current(), echo = !strncmp(s, "reverb ", 7) ? s + 6 : "";
    // here the echo comes before the name
    if (g_map == "moscow") in = echo.empty() ? "exteriorbattle" : "interiorbattle";
    const char* number = strchr(s, ' ');
    if (number) g_priority = atoi(number);
    g_places[in].echo = echo;
    Log("echo%s in %s", echo.empty() ? " off" : echo.c_str(), in.c_str());
    bool nobody = g_in[0] != in && g_in[1] != in;
    for (int n = 0; n < 2; n++) {
        if (!nobody && g_in[n] != in) continue;
        g_echo[n] = echo;
        if (!n)
            Send(client, s);
        else if (g_joined) {
            Send(0, (echo.empty() ? "deactivatereverc" + std::string(number ? number : " 0 0") : "rever2" + echo).c_str());
            SendValue("echo", echo);
        }
    }
}

void TouchPlace(u32 trig, int n) {
    int t = EntNo(trig);
    if (t < 0 || t >= 2048) return;
    Fresh();
    bool volume = !strcmp(Str(TargetName(trig)), "ambient_volume");
    if (volume) g_volume[n] = g_time;
    int last = g_touched[n][t];
    g_touched[n][t] = g_time;
    if (last && g_time - last < 200) return;
    std::string in = volume ? "interior" : Text(ObjectOf(t), "ambient");
    if (!in.empty()) AmbientEnter(n, in);
    if (!strcmp(Str(TargetName(trig)), "snd_amb_switch"))
        in = Text(ObjectOf(t), "script_noteworthy") == "inside" ? "interiorbattle" : "exteriorbattle";
    if (!in.empty()) Enter(n, in);
}

void Places() {
    for (int n = 0; n < 2; n++)
        if (g_volume[n] && g_time - g_volume[n] > 200) {
            g_volume[n] = 0;
            AmbientEnter(n, "exterior");
            Enter(n, "exterior");
        }
    Fresh();
    Ambients();
    if (g_joined) TellSong(false);
}

// The guest comes in beside the host and hears what they hear.
void JoinSound() {
    Fresh();
    TellSong(true);
    AmbientJoin();
    g_in[1] = g_in[0];
    g_track[1] = g_track[0];
    g_echo[1] = g_echo[0];
    std::string s = Str(ConfigStr(3));
    ((void(__cdecl*)(int, const char*))0x448b80)(5, s.c_str());
    if (!g_echo[1].empty()) Tell(("rever2" + g_echo[1]).c_str());
    SendValue("echo", g_echo[1]);
}

// ---- sounds that the mission plays where the host stands, for "the player": the guest hears them beside themselves
static bool ForPlayer(const char* s) {
    for (const char* p : {"elm_", "duhoc", "US_", "RU_", "UK_", "BR_"})
        if (!_strnicmp(s, p, strlen(p))) return true;
    return false;
}

static bool Near(const float* a, const float* b, float d) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z < d * d;
}

typedef void(__cdecl* Method)(u32);
static Method oPlay[2];

template <int I>
static void __cdecl hPlay(u32 ref) {
    if (!(ref >> 16) && G(u32, g_argTop + 4) == 2) {
        const char* s = Str(G(u32, g_argTop));
        u32 e = Ent(ref);
        bool random = (!_strnicmp(s, "elm_", 4) || !strcmp(s, "null")) && (Fresh(), AmbientLoop(ref, s, Now()));
        if (!random && g_joined && ForPlayer(s) && Type(e) != SOLDIER && Near(Origin(e), Origin(E0), 48)) TellSound(s);
    }
    oPlay[I](ref);
}

// The guest's game leaves out the one at the host; the host's game leaves out random sounds that are not for them.
// A hurt host's breath is the host's own: the guest's comes with TellSound, not through here.
extern "C" bool __cdecl Twice(const char* alias, u32 n, const float* at) {
    if (g_host) return AmbientSilent(n);
    if (g_guest && alias && !_strnicmp(alias, "breathing_", 10)) return true;
    return g_guest && alias && at && ForPlayer(alias) && n < 1024 && G(u8, 0xf7eaf8 + n * 0x184 + 0xa0) != SOLDIER &&
           Near(at, (float*)0xf7ec40, 100);
}

#define SOUND_ENTRY(name, to)                                                                                          \
    ".globl _" name "\n_" name ":\n"                                                                                   \
    " pushl %eax\n pushl 12(%esp)\n pushl 12(%esp)\n pushl %eax\n"                                                  \
    " call _Twice\n testb %al,%al\n leal 12(%esp),%esp\n popl %eax\n"                                               \
    " jne 1f\n pushl $" to "\n ret\n1:\n movl $3000,%eax\n ret\n" /* its length */

__asm__(".globl _EventEntry\n_EventEntry:\n"
        " pushl %ecx\n pushl %eax\n call _PlayEvent\n addl $8,%esp\n ret\n"
        ".globl _EchoEntry\n_EchoEntry:\n"
        " pushl 8(%esp)\n pushl 8(%esp)\n pushl %ecx\n call _Echo\n addl $12,%esp\n ret\n"
        SOUND_ENTRY("SoundEntry1", "0x4a3610")
        SOUND_ENTRY("SoundEntry2", "0x4a3660"));

void HookSound() {
    for (u32 c : {0x4ba61c, 0x4bb889, 0x4bb92e}) HookCall(c, (void*)EventEntry);
    for (u32 c : {0x4bb60d, 0x4bb697}) HookCall(c, (void*)SoundEntry1);
    for (u32 c : {0x4bb640, 0x4bb69e}) HookCall(c, (void*)SoundEntry2);
    if (g_guest) {
        // the guest's own echo and background, beside the host's
        Imm(0x4a6fcf, 0x5758f4, (u32) "rever2");
        Imm(0x4a6ff0, 0x57f5d0, (u32) "deactivatereverc");
        Imm(0x4a3383, 0x6204f6, 0x6204fa);
        u8 five = 5;
        if (G(u32, 0x4a5ae8) == 0x7503fe83) Poke(0x4a5aea, &five, 1);
        return;
    }
    HookCall(0x4f3920, (void*)hTrack);
    HookCall(0x4f39d1, (void*)hStop);
    for (u32 c : {0x5394ec, 0x539518, 0x539678, 0x53969f}) HookCall(c, (void*)EchoEntry);
    Script(0x56f084, "playsound", (void*)hPlay<0>, &oPlay[0]);
    Script(0x56f090, "playsoundasmaster", (void*)hPlay<1>, &oPlay[1]);
}
