// The random sounds of a place (a distant shell, a dog): each player hears those of the place where they are.
// The mission has one loop for both (maps/_ambient.gsc), at the place where somebody went last. With two players it
// stays silent, and each of them has their own here, from the mission's own tables.
#include "coop.h"
#include <map>

// ---- the variables of the mission's scripts
enum { REF = 1, STRING = 2, FLOAT = 5, INT = 6, ARRAY = 0x16 };

static u32 Var(u32 id) {
    return 0x8bee80 + id * 16;
}

static u32 Kind(u32 id) {
    return G(u32, Var(id) + 8) & 0x1f;
}

static u32 Next(u32 id) {
    return G(u16, Var(G(u16, Var(id) + 0xe)));
}

static u32 Value(u32 id) {
    return G(u32, Var(id) + 4);
}

static std::vector<u32> Vars(u32 object) {
    std::vector<u32> all;
    if (object)
        for (u32 v = Next(object); v && v != object && all.size() < 4096; v = Next(v)) all.push_back(v);
    return all;
}

static u32 NameOf(u32 id) {
    return G(u32, Var(id) + 8) >> 8;
}

static std::string Key(u32 id) {
    u32 name = NameOf(id);
    return name && name < 0x10000 ? Str(name) : "";
}

static u32 Array(u32 id) { // the array that a variable holds, or 0
    return Kind(id) == REF && Kind(Value(id)) == ARRAY ? Value(id) : 0;
}

static bool Number(u32 id, float& f) {
    if (Kind(id) == FLOAT) f = G(float, Var(id) + 4);
    else if (Kind(id) == INT) f = (float)G(int, Var(id) + 4);
    else return false;
    return true;
}

static std::vector<u32> Level() {
    return Vars(G(u32, 0x9bef2c));
}

// ---- the tables; the scripts' names are gone at run time, so they are known by what they hold
struct Track {
    float min = 0, range = 0;
    std::vector<std::pair<std::string, float>> sounds;
};

// level.ambientEventEnt[name]
static bool Find(const std::string& name, Track& t) {
    if (name.empty()) return false;
    for (u32 l : Level())
        for (u32 e : Vars(Array(l))) {
            if (Kind(e) != REF || Key(e) != name) continue;
            std::vector<float> times;
            std::map<u32, std::string> alias;
            std::map<u32, float> weight;
            for (u32 v : Vars(Value(e))) {
                float f;
                if (Number(v, f)) times.push_back(f);
                for (u32 i : Vars(Array(v)))
                    if (Kind(i) == STRING) alias[NameOf(i)] = Str(Value(i));
                    else if (Number(i, f)) weight[NameOf(i)] = f;
            }
            if (times.size() != 2 || alias.empty() || alias.size() != weight.size()) continue;
            t.min = times[1]; // the newest comes first
            t.range = times[0];
            t.sounds.clear();
            for (auto& a : alias) t.sounds.push_back({a.second, weight[a.first]});
            return true;
        }
    return false;
}

// What activateAmbient makes of a place: its name + level.ambient_modifier for it and for the rain.
static std::string OfPlace(const std::string& in) {
    if (in.empty()) return "";
    for (u32 l : Level()) {
        std::map<std::string, std::string> m;
        for (u32 v : Vars(Array(l)))
            if (Kind(v) == STRING) m[Key(v)] = Str(Value(v));
        if (!m.count("rain") || !m.count("interior") || !m.count("exterior")) continue;
        return in + (in == "interior" || in == "exterior" ? m[in] : "") + m["rain"];
    }
    return "";
}

// ---- the players
static struct {
    std::string place, track; // a place, or what the mission started for both
    int next;
    std::string last;
} g_at[2];
static std::string g_script; // what the mission's loop plays
static int g_ent = -1;       // and where
static bool g_silent;        // the host's game leaves out its next sound
static std::map<std::string, int> g_length;

static std::string TrackOf(int n) {
    return g_at[n].place.empty() ? g_at[n].track : OfPlace(g_at[n].place);
}

static int Pause(const Track& t) {
    return (int)(1000 * (t.min + t.range * rand() / RAND_MAX));
}

static void Restart(int n) {
    Track t;
    g_at[n].next = g_time + (Find(TrackOf(n), t) ? Pause(t) : 1000);
}

void AmbientFresh() {
    g_script.clear();
    g_silent = false;
    g_ent = -1;
    for (auto& p : g_at) p = {};
}

void AmbientJoin() {
    g_at[1] = g_at[0];
    for (int n = 0; n < 2; n++) Restart(n);
}

void AmbientEnter(int n, const std::string& in) {
    if (g_at[n].place == in) return;
    g_at[n].place = in;
    Restart(n);
}

// The mission's loop plays a sound: its own variable tells of which track.
bool AmbientLoop(int ent, const char* alias, const std::string& now) {
    std::string track;
    Track t;
    for (u32 v : Vars(G(u32, G(u32, 0xa0188c) + 4)))
        if (Kind(v) == STRING && Find(Str(Value(v)), t)) track = Str(Value(v));
    if (track.empty()) return false;
    g_ent = ent;
    bool hears[2] = {};
    if (track != g_script) {
        g_script = track;
        bool place = track == OfPlace(now);
        for (int n = 0; n < 2; n++) {
            if (place && !g_at[n].place.empty()) continue;
            g_at[n].place = place ? now : "";
            g_at[n].track = track;
            g_at[n].last = alias;
            hears[n] = true;
            Restart(n);
        }
        Log("random sounds: %s, %s", track.c_str(), place ? "of the place" : "for both");
    }
    g_silent = g_joined && !hears[0];
    if (g_joined && hears[1] && strcmp(alias, "null")) TellSound(alias);
    return true;
}

bool AmbientSilent(int ent) {
    return g_joined && g_silent && ent == g_ent;
}

static int PlayHere(const char* alias) {
    u32 a = (u32)alias, f = 0x4a3610, at = 0xf7ec40, ent = g_ent < 0 ? 0 : g_ent;
    __asm__ volatile("pushl %2\n pushl %3\n call *%1\n addl $8,%%esp"
                     : "+a"(a), "+D"(f)
                     : "S"(at), "b"(ent)
                     : "ecx", "edx", "memory", "cc");
    return a;
}

void Ambients() {
    if (!g_joined) return;
    for (int n = 0; n < 2; n++) {
        auto& p = g_at[n];
        if (g_time < p.next) continue;
        Track t;
        std::string track = TrackOf(n);
        if (!Find(track, t)) {
            p.next = g_time + 1000;
            continue;
        }
        float all = 0;
        for (auto& s : t.sounds) all += s.second;
        std::string pick;
        for (int i = 0; i < 20 && (pick.empty() || pick == p.last); i++) {
            float at = all * rand() / RAND_MAX;
            for (auto& s : t.sounds) {
                pick = s.first;
                if ((at -= s.second) < 0) break;
            }
        }
        p.last = pick;
        if (pick != "null") {
            if (n) TellSound(pick.c_str());
            else g_length[pick] = PlayHere(pick.c_str());
        }
        int ms = g_length.count(pick) ? g_length[pick] : 0;
        p.next = g_time + (ms > 0 && ms < 60000 ? ms : 4000) + Pause(t);
    }
}
