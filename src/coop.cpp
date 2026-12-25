// A real second player on the host (COOP_ROLE=host, or d3d9.ini [coop] role=), the host's world shown live on the guest (guest).
// The host builds the guest's own snapshots in the demo format; the guest's demo playback reads them from the network (net.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <vector>
#include "net.h"
#define G(T,a) (*(T*)(a))
void Log(const char* f, ...); bool Poke(u32 a, const void* p, int n); void* Hook(u32 a, void* to, int n, const char* expect); bool HookCall(u32 site, void* to); void Cmd(const char* s);

static const int ENT = 0x1b15f00, ENTSZ = 0x1fc, CLSZ = 0xaa08, GCLSZ = 0x86b8, PSSZ = 0x85c0;
#define g_recording G(u8, 0x617dbe)
#define g_demoFile  G(int, 0x617e00)
#define g_connState G(int, 0x5d5680)
#define SVCL(i) (G(u32, 0x825508) + (i) * CLSZ)
bool g_host, g_guest;

// ---- register-argument calls into the game
static void CallA(u32 fn, u32 eax, u32 edx = 0) { u32 c = fn; __asm__ volatile("call *%%ecx" : "+a"(eax), "+d"(edx), "+c"(c) : : "memory", "cc"); }
static void CallDI(u32 fn, u32 edi) { u32 a, d, c = fn; __asm__ volatile("call *%%ecx" : "=a"(a), "=d"(d), "+c"(c) : "D"(edi) : "memory", "cc"); }
static void CallSI(u32 fn, void* esi, u32 edx) { u32 a, c = fn; __asm__ volatile("call *%%ecx" : "=a"(a), "+d"(edx), "+c"(c) : "S"(esi) : "memory", "cc"); }

// ---- host: file writes of the demo code end up here
static Bytes g_cap, g_snap; static Frame g_frame; static bool g_inSnap;
bool CoopWrite(const void* p, int n, int h) { // true: taken, nothing goes to disk
    if (!g_host || !h || h != g_demoFile) return false;
    if (g_inSnap) g_snap.insert(g_snap.end(), (u8*)p, (u8*)p + n); else if (g_recording) g_cap.insert(g_cap.end(), (u8*)p, (u8*)p + n);
    return true;
}
static bool g_streaming, g_joined;
static void CopyModel(u32 to, u32 from) { G(u8, to + 0x114) = G(u8, from + 0x114); G(u8, to + 0x115) = G(u8, from + 0x115); memcpy((void*)(to + 0x1d4), (void*)(from + 0x1d4), 0x16); CallA(0x4d6110, to); }
static void Join(bool all) {
    u32 e0 = ENT, e1 = ENT + ENTSZ, p0 = G(u32, e0 + 0xfc), p1 = G(u32, e1 + 0xfc);
    if (all) memcpy((void*)p1, (void*)p0, PSSZ); G(u32, p1 + 0xa8) = 1; // same weapons and stance as the host's player
    float o[3]; memcpy(o, (void*)(p0 + 0x14), 12); const char* s = getenv("COOP_OFFSET"); float fw = 45, le = 0; if (s) sscanf(s, "%f,%f", &fw, &le); float yaw = G(float, p0 + 0xc8) * 0.0174533f, c = cosf(yaw), n = sinf(yaw); o[0] += fw * c - le * n; o[1] += fw * n + le * c; o[2] += 4;
    CallA(0x4e8890, e1, (u32)o);
    for (int i = 0; i < 3; i++) G(int, p1 + 0x54 + i * 4) = ((int)(G(float, p0 + 0xc4 + i * 4) * 65536 / 360) - G(int, p1 + 0x85d0 + i * 4)) & 0xffff; // looking the same way
    float best = 1e18f; u32 from = 0;
    for (int i = 2; i < G(int, 0x1c6050c); i++) { u32 e = ENT + i * ENTSZ; if (!G(u8, e + 0xa4) || G(u8, e) != 9 || !G(u8, e + 0x114)) continue;
        float dx = G(float, e + 0xdc) - o[0], dy = G(float, e + 0xe0) - o[1], d = dx * dx + dy * dy; if (d < best) { best = d; from = e; } }
    if (from) { CopyModel(e0, from); CopyModel(e1, from); }
    Log("yaw %.0f", G(float, p0 + 0xc8)); Log("player 2 in: at %.0f %.0f %.0f, model %u from entity %d, linked %d flags %x, entities %d", o[0], o[1], o[2], G(u8, e1 + 0x114), from ? (from - ENT) / ENTSZ : -1, G(u8, e1 + 0xa0), G(u8, e1 + 0xa2), G(int, 0x1c6050c));
    g_joined = true;
}
static bool Snapshot2() { // the guest's snapshot, with the players' numbers swapped: the guest's game must see itself as player 0
    u32 cl = SVCL(1); CallA(0x44b0c0, cl);
    int* list = (int*)0x8224a4; int n = G(int, 0x8224a0); u32 e0 = ENT;
    bool hostIn = n > 0 && list[0] == 0; if (hostIn) list[0] = 1;
    static u8 buf[0x4000]; struct { int over; u8* data; int max, cur, rd, bit; } m = { 0, buf, 0x4000, 0, 0, 0 };
    G(u32, cl + 0x2444 + 0xa8) = 0;
    CallSI(0x44af00, &m, cl); if (m.over || m.cur >= m.max) { Log("snapshot too long"); return false; }
    buf[m.cur++] = 4;
    g_snap.clear(); g_inSnap = true;
    for (int i = 0; i < n; i++) {
        u32 e = ENT + list[i] * ENTSZ; if (i == 0 && hostIn) { e = e0; G(u16, e + 8) = 1; }
        ((void(__cdecl*)(u32))0x407af0)(e); if (e == e0) G(u16, e + 8) = 0;
    }
    Bytes ents; ents.swap(g_snap); ((void(__cdecl*)())0x4078b0)(); g_inSnap = false; Bytes msg(buf, buf + m.cur);
    static FILE* df = getenv("COOP_DUMP") ? fopen(getenv("COOP_DUMP"), "wb") : 0; // measuring only: the frames for tests/frametest.cpp
    if (df) { u32 h[4] = { 0x504d5544, G(u32, 0x1c60534), (u32)m.cur, (u32)n }, k = ents.size(), l = g_snap.size(); fwrite(h, 1, 16, df); fwrite(buf, 1, m.cur, df); fwrite(&k, 1, 4, df); fwrite(ents.data(), 1, k, df); fwrite(&l, 1, 4, df); fwrite(g_snap.data(), 1, l, df); }
    if (!FrameFromDemo(msg, ents, n, g_snap, g_frame)) { Log("a frame does not parse"); return false; }
    return true;
}
static void GuestInputs() { // each server frame, before the snapshots
    if (!g_joined) return;
    static u32 n; u8 c[48]; while (NetNextInput(c)) { memcpy((void*)(SVCL(1) + 0x2410), c, 48); CallA(0x4e7ee0, 1); n++; }
    static bool stick = getenv("COOP_STICK"); // measuring only: the guest stays above the host and neither can die
    if (stick) { float o[3]; memcpy(o, (void*)(G(u32, 0x1c60500) + 0x14), 12); o[2] += 80; CallA(0x4e8890, ENT + ENTSZ, (u32)o); G(u32, ENT + 0x128) |= 1; G(u32, ENT + ENTSZ + 0x128) |= 1; }
    static u32 k; if (++k % 40 == 0) { u32 p0 = G(u32, 0x1c60500), p1 = p0 + GCLSZ; Log("players: 1 at %.0f %.0f %.0f  2 at %.0f %.0f %.0f, %u guest inputs", G(float, p0 + 0x14), G(float, p0 + 0x18), G(float, p0 + 0x1c), G(float, p1 + 0x14), G(float, p1 + 0x18), G(float, p1 + 0x1c), n); }
}
extern "C" void __cdecl SnapHook(u32 cl) {
    GuestInputs();
    u8 rec = g_recording; g_recording = 0; CallDI(0x44b180, cl); g_recording = rec; // the host's own snapshot is not recorded
    if (!rec || !g_streaming || !NetUp()) return;
    static int f; if (!g_joined) { f = 0; Join(true); } else if (++f == 60) Join(false); // again once the mission script has put the host's player at the start
    if (!g_cap.empty()) { static bool h; NetSendReliable(h ? 'C' : 'H', g_cap); if (!h) Log("header sent, %u bytes", g_cap.size()); h = true; g_cap.clear(); }
    if (Snapshot2()) NetSendFrame(g_frame);
}
extern "C" void SnapEntry(); // edi = client_t
__asm__(".globl _SnapEntry\n_SnapEntry:\n pushal\n pushl %edi\n call _SnapHook\n addl $4,%esp\n popal\n ret\n");

static void __cdecl hConnect(int n) {
    auto f = (u32(__cdecl*)(int))0x4e8f40; f(n); f(1); G(u16, ENT + ENTSZ + 0x118) = 0; /* scripts expect one entity of class "player" */ G(u32, SVCL(1) + 0x2440) = ENT + ENTSZ; g_joined = false; Log("both players connected, storage %x", G(u32, 0x1c60500));
}
static void __cdecl hSpawn(u32 ent) { auto f = (void(__cdecl*)(u32))0x4e9010; f(ent); G(u32, G(u32, 0x1c60500) + GCLSZ + 0x85c0) = 2; f(ENT + ENTSZ); G(u16, ENT + ENTSZ + 0x118) = 0; Log("both players spawned"); }
__asm__(".globl _Two1\n_Two1:\n movl $2,0x1c6052c\n ret\n.globl _Two2\n_Two2:\n movl $2,0x1c6050c\n ret\n.globl _Two3\n_Two3:\n movl $2,0x82242c\n ret\n");
extern "C" void Two1(); extern "C" void Two2(); extern "C" void Two3();
static void Two(u32 a, void* f) { if (G(u16, a) != 0x2d89) { Log("site %x differs", a); return; } u8 j[6] = { 0xE8, 0, 0, 0, 0, 0x90 }; *(int*)(j + 1) = (int)f - (int)(a + 5); Poke(a, j, 6); }
static void Imm(u32 a, u32 was, u32 to) { if (G(u32, a) != was) { Log("value at %x differs", a); return; } Poke(a, &to, 4); }

// ---- guest: the playback's file reads
bool CoopRead(void* p, int n, int h, int* got) {
    if (!g_guest || !h || h != g_demoFile) return false;
    static Bytes cur; static size_t at; static u32 waits, skipped, shown; int k = 0;
    while (k < n) {
        if (at < cur.size()) { int c = (int)(cur.size() - at); if (c > n - k) c = n - k; memcpy((u8*)p + k, &cur[at], c); k += c; at += c; continue; }
        DWORD t0 = GetTickCount(); bool waited = false;
        for (;;) {
            NetRec r; bool have = NetNextRec(r, skipped); if (have) { if (r.type == 'S') shown++; cur.swap(r.d); at = 0; }
            if (have) break;
            if (!NetUp() && GetTickCount() - t0 > 3000 && shown) { *got = k; return true; }
            if (GetTickCount() - t0 > 60000) { *got = k; return true; }
            waited = true; Sleep(1);
        }
        waits += waited; if (shown && shown % 100 == 0 && at == 0) Log("shown %u snapshots, %u skipped, waited for the host %u times", shown, skipped, waits);
    }
    *got = n; return true;
}
void CoopFrame() {
    if (g_host && NetUp() && !g_streaming && g_connState == 4) { g_streaming = true; Cmd("record coop"); Log("streaming"); }
    static DWORD t0 = GetTickCount(); static bool was; was |= NetUp(); if (g_guest && was && !NetUp()) ExitProcess(0);
    if (g_guest && NetUp() && GetTickCount() - t0 > 2000) { static bool d; if (!d) { d = true; CreateDirectoryA("main/demos", 0); if (FILE* f = fopen("main/demos/coop.spd", "wb")) { fputc(0, f); fclose(f); } Cmd("demo coop"); }
        static u32 sent; u32 now = G(u32, 0x622190); if (now - sent > 32) sent = now;
        while (sent != now) { sent++; u8* c = (u8*)0x621590 + (sent & 0x3f) * 0x30; NetSendInput(c); } }
}
static void WINAPI hExit(UINT c) { NetBye(); ExitProcess(c); }
static void HookExit() { // the game's own way out tells the other player
    u8* m = (u8*)GetModuleHandleA(0); auto nt = (IMAGE_NT_HEADERS*)(m + ((IMAGE_DOS_HEADER*)m)->e_lfanew); u32 real = (u32)GetProcAddress(GetModuleHandleA("kernel32.dll"), "ExitProcess"), to = (u32)hExit;
    for (auto d = (IMAGE_IMPORT_DESCRIPTOR*)(m + nt->OptionalHeader.DataDirectory[1].VirtualAddress); d->Name; d++) for (u32* t = (u32*)(m + d->FirstThunk); *t; t++) if (*t == real) { Poke((u32)t, &to, 4); return; }
    Log("no exit hook");
}
void CoopInit() {
    char ini[MAX_PATH], rb[16]; GetModuleFileNameA(0, ini, MAX_PATH); strcpy(strrchr(ini, '\\') + 1, "d3d9.ini"); GetPrivateProfileStringA("coop", "role", "", rb, sizeof rb, ini);
    const char* r = getenv("COOP_ROLE"); if (!r) r = rb; g_host = !strcmp(r, "host"); g_guest = !strcmp(r, "guest"); if (!g_host && !g_guest) return;
    u32 a = 0x4acfb0; Poke(0x4acfb4, (void*)a, 4); // a player entity is drawn like any model
    if (g_host) {
        u32 st = (u32)VirtualAlloc(0, GCLSZ * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Imm(0x4d9b2c, 0x21ae, 0x435c); Imm(0x4d9b31, 0x1c57e00, st); Imm(0x4d9b4d, 0x1c57e00, st);
        Two(0x4d9b3f, (void*)Two1); Two(0x4d9bc7, (void*)Two2); Two(0x4d9be9, (void*)Two3);
        Imm(0x448ecb, CLSZ, CLSZ * 2); Imm(0x448ede, CLSZ, CLSZ * 2);
        HookCall(0x448944, (void*)hConnect); HookCall(0x447592, (void*)hConnect); HookCall(0x4da4ca, (void*)hSpawn);
        HookCall(0x448aff, (void*)SnapEntry); HookCall(0x44a951, (void*)SnapEntry); HookCall(0x44b251, (void*)SnapEntry);
        Poke(0x44a230, "\x33\xc0\xa3\xdc\x59\x82\x00\xa2\xe0\x59\x82\x00\xc3", 13); // no saves with two players
    }
    HookExit(); NetStart(g_host); Log("role %s", r);
}
