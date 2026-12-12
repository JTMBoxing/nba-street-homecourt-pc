// Drive camera + two gameplay rules, in code (Nov 10-11). All OFF unless the environment variables are set.
//
//  NBASH_DRIVECAM=1   gameplay camera sits behind the player the USER controls and looks at the hoop the offence attacks;
//                     it swings round (flips) when possession changes.  NBASH_DC_BACK / _HT / _AHEAD (metres) tune it.
//                     How: the key-frame camera's per-frame function sub_82164D20(this, .., r7 = result) leaves eye at
//                     result+0 and a second vector at result+16 (look-at point, or look - eye: detected at run time).
//                     The user's player = the AI player object last given cAssignUser (class id 32) through the slot
//                     setter sub_820F6F48(table, slot, id, player); a player's court position is the vec at player+0x110D0.
//  NBASH_INBOUND=baseline   every inbound is taken from behind the baseline under the basket: the team's inbound type
//                     (team+0x114A4: 1 = behind the baseline, the normal one after a basket; 0 / 2 = side line, e.g. at the start) is forced to 1 when the inbound strategies (27/28) start.
//  NBASH_NOPRESS=1    computer defenders do not press full court: while the user's team has the ball, every move target
//                     of a computer player (sub_820EDBE8(player, player, x, z)) is kept in the half they defend.
//  NBASH_DRIVECAM=log  only writes what it sees to nbash_log.txt ([drivecam] lines).
#include "guest.h"
#include <map>
#include <mutex>
#ifdef _WIN32
#include <windows.h>
#endif
#include <vector>
#include <algorithm>
#include <thread>
#include "indirect.h"
#include <array>
#include <cmath>
#include <cstdlib>
#include <string>
bool NbashRoamPlayTest();   // (below) demo games under free roam
static float g_myCourtX = 0, g_myCourtZ = 0;   // where you are in court metres (set with the camera)
static uint32_t g_demoL2[256];   // last layer-2 class per player (key: low byte of the player address; value: address << 8 | class)
static bool DemoLead(uint32_t pl);
static bool g_sizesOpenNow = false;      // inside a call that is working on you (demo game)   // (below) the crew lead who waits for you while the others play
bool NbashRoamActive();                   // blockmode.cpp: story free roam is on

std::atomic<uint64_t> g_nbashFastUntil{0};   // while NbashMs() < this: game clock speed = g_nbashFastSpeed (actiontrace.cpp) and the main loop is not held to 60 Hz (loopstats.cpp)
float g_nbashFastSpeed = 5.0f;
void Log(const char* fmt, ...);
// camera option picked in the in-game camera menu (statscreen.cpp): 0 Drive, 1 Drive High, 2 Drive Close, 3 Classic (the game's own)
std::atomic<int> g_nbashCam{-1};
extern const int kNbashCamCount; const int kNbashCamCount = 6;
const char* NbashCamName(int i) { static const char* n[] = { "DRIVE", "DRIVE HIGH", "DRIVE CLOSE", "CLASSIC", "SIDELINE", "SPECTATOR" }; return n[i < 0 || i >= kNbashCamCount ? 0 : i]; }
const char* NbashCamHint(int i) { static const char* n[] = { "Behind the ball handler, flips with possession", "Same, higher and further back", "Same, lower and closer", "The game's original camera", "The game's sideline camera", "The game's spectator camera" }; return n[i < 0 || i >= kNbashCamCount ? 0 : i]; }
int NbashCamGet()
{
    int v = g_nbashCam.load();
    if (v < 0) { v = 0; if (FILE* f = fopen("nbash_camera.txt", "r")) { int k = 0; if (fscanf(f, "%d", &k) == 1 && k >= 0 && k < kNbashCamCount) v = k; fclose(f); } g_nbashCam = v; Log("[drivecam] camera option: %s\n", NbashCamName(v)); }
    return v;
}
void NbashCamSet(int v)
{
    v = ((v % kNbashCamCount) + kNbashCamCount) % kNbashCamCount; g_nbashCam = v;
    if (FILE* f = fopen("nbash_camera.txt", "w")) { fprintf(f, "%d\n", v); fclose(f); }
    Log("[drivecam] camera option -> %s\n", NbashCamName(v));
}
bool NbashCamAvailable() { const char* v = getenv("NBASH_DRIVECAM"); return v && *v && *v != '0'; }
uint64_t NbashMs();
bool NbashBlockMode();   // blockmode.cpp
int NbashHumanOnDefense();
uint64_t NbashShotPressMs(); uint32_t NbashShotHolderHash(); uint32_t NbashShotHoldMs();
static std::atomic<uint64_t> g_trickMs{0}; static const char* g_trickName = "";
// ms since the last right-stick SIGNATURE dribble flick (gameplay.cpp: the ball-pin hooks), -1 if the last gesture was something else
int NbashSigDribbleMs() { uint64_t t = g_trickMs.load(); if (!t || strncmp(g_trickName, "signature", 9)) return -1; uint64_t n = NbashMs(); return n >= t && n - t < 5000 ? int(n - t) : -1; }
int NbashAnyTrickMs(const char** name) { uint64_t t = g_trickMs.load(); if (!t) return -1; if (name) *name = g_trickName; uint64_t n = NbashMs(); return n >= t && n - t < 5000 ? int(n - t) : -1; }
// story free roam: each person's pose at his spot (pl -> 1 leaning back on the fence, 0 standing), set where he is placed
static std::mutex g_roamPoseMx; static std::map<uint32_t, int> g_roamPose; static std::map<uint32_t, int> g_roamPoseAge;   // passes since the pose was given

#include <atomic>
extern std::atomic<uint64_t> g_matchCamAt;
std::atomic<uint64_t> g_matchCamAt{0};   // blockmode.cpp: a match world with you in it is on screen
std::atomic<uint32_t> g_myBaller{0};
static std::atomic<int> g_roamAutoOrbit{0};   // free roam off Hometown: the camera is swinging round you to a side with room (+1 / -1)     // your created baller (id 900-999) in a story match
namespace render { extern std::atomic<int> g_shotBurstFrames; }
bool NbashStoryMatchActive();   // blockmode.cpp
bool CpuMatchOn();             // below (v324: nbash_cpumatch)
void NbashTrickMark(const char* name)
{
    g_trickName = name; g_trickMs = NbashMs();
    { void NbashBlockTrick(); NbashBlockTrick(); }   // The Block handles drill
    // 14 Nov: with game\mods\shots\record_tricks.txt present the first 8 dribble gestures of a session are saved as frame strips (capture\shotN_FF.bmp,
    // 26 frames each) - to SEE what a converted dribble move really looks like in the game.  It halves the frame rate while it records.
    static const bool on = [] { FILE* f = fopen((GameRoot() + "/mods/shots/record_tricks.txt").c_str(), "r"); if (f) fclose(f); return f != nullptr; }();
    static int rec = 0; if (on && rec < 8 && render::g_shotBurstFrames.load() == 0) { rec++; render::g_shotBurstFrames = 52; Log("[trick] recording gesture %d (%s)\n", rec, name); }
}

namespace
{
    struct CourtOpen { uint32_t addr; float orig, now; }; static std::vector<CourtOpen> g_courtOpened; static uint32_t opened = 0;   // walk-anywhere court sizes (put back for matches)
float g_roamGroundY = 0.0f;      // free roam: your height above the court (steps, ramp) - the camera rises with you
    const uint32_t kPos = 0x110D0, kBrain = 0x119B0, kTeam = 0x110C0, kInboundType = 0x114A4;   // kTeam: team object (same for the 3 team mates); kBrain: per-player AI data
    float Env(const char* n, float d) { const char* v = getenv(n); return v && *v ? float(atof(v)) : d; }
    int CamMode() { static const int m = [] { const char* v = getenv("NBASH_DRIVECAM"); return !v || !*v || *v == '0' ? 0 : !strcmp(v, "log") ? 1 : 2; }(); return m; }
    bool StoryMatchNow() { return ::NbashStoryMatchActive(); }
    // (6 Dec 2026, user: in the story match my player is not playing right - he stood behind the fence with the ball) - the story
    //  playgrounds are fenced right behind the baseline, so story matches keep the game's own inbound
    bool Baseline() { static const bool b = [] { const char* v = getenv("NBASH_INBOUND"); return v && !strcmp(v, "baseline"); }(); return b && !StoryMatchNow(); }
    bool NoPress() { static const bool b = [] { const char* v = getenv("NBASH_NOPRESS"); return v && *v == '1'; }(); return b; }
    bool Any() { return CamMode() || Baseline() || NoPress(); }
    bool Guest(uint32_t a) { return a >= 0x40000000 && a < 0xF0000000; }
    float RF(uint32_t a) { uint32_t v = R32(a); float f; memcpy(&f, &v, 4); return f; }
    void WF(uint32_t a, float f) { uint32_t v; memcpy(&v, &f, 4); W32(a, v); }

    std::atomic<uint32_t> g_user{0};       // AI player object the user controls
    std::atomic<uint64_t> g_userSeen{0};
    std::atomic<uint32_t> g_carrier{0}, g_receiver{0};   // player holding the ball (cGameplayBallCarrier, id 121 in slot 7) / player a pass is going to (cAssignReceivePass 45, cAssignReceiveInbound 47)
    std::atomic<uint64_t> g_carrierLost{0}, g_receiverAt{0};
    std::atomic<uint32_t> g_inbounder{0};  // player currently given cAssignInboundBall (id 46): the camera shows him while he inbounds
    // which way the user's team attacks along x (+1 / -1): voted from where the user stands when possession changes
    std::atomic<int> g_votes{0};
    int g_lastDef = -1; uint64_t g_lastFlip = 0;
    float g_yaw = 0; bool g_yawInit = false; uint64_t g_lastCam = 0;
    int g_logged = 0;
    std::atomic<uint64_t> g_ffArm{0};      // match-start inbound: the walk to the baseline is fast-forwarded
    std::atomic<uint64_t> g_tpArm{0};      // match-start inbound: the inbounder is put on his spot instead of walking there
    std::atomic<uint64_t> g_msUntil{0};    // match-start window
    std::atomic<uint64_t> g_ovUntil{0};    // until then the match-start inbounder's spot is moved beside the basket support
    std::atomic<bool> g_tpHave{false}; float g_tpX = 0, g_tpZ = 0;   // his spot (world x, z), from his own "go to" call
    std::atomic<uint32_t> g_chaser{0}; std::atomic<uint64_t> g_chaserAt{0};   // player sent after a loose ball / stealing it
    std::atomic<uint32_t> g_players[8];
    std::atomic<uint32_t> g_dead{0}; std::atomic<uint64_t> g_deadAt{0};   // player sent to pick up the dead ball after a basket (id 44)
    std::atomic<bool> g_dirLocked{false};
    std::atomic<bool> g_practice{false};      // practice mode (players run cGameplayPractice 124 / cGameplayPracticeBallCarrier 125): the camera keeps facing one rim
    void Register(uint32_t pl) { for (auto& a : g_players) { uint32_t v = a.load(); if (v == pl) return; if (!v) { a = pl; return; } } }
    bool Mapped(uint32_t a, uint32_t len)
    {
#ifdef _WIN32
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(g_base + a, &mi, sizeof mi)) return false;
        if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !(mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE))) return false;
        return (uint8_t*)mi.BaseAddress + mi.RegionSize >= g_base + a + len;
#else
        return false;
#endif
    }      // set when the match-start inbound begins (NBASH_INBOUND_SKIPWALK, on with NBASH_INBOUND=baseline)

    void RelayWatch(PPCContext& ctx, uint8_t* base, uint64_t now);
    void CamMenuFrame();
    int AttackSign() { static int last = 1; int v = g_votes.load(); if (v) last = v < 0 ? -1 : 1; return last; }

    // court-local position of a player (the camera works in court coordinates: hoops at x = +-10, court centre at 0).
    // court object = *(*(*(player+0x119B0)+24)+144); the game's own sub_82270C68(out, court, in) converts world -> court.
    bool CourtPos(PPCContext& ctx, uint8_t* base, uint32_t player, float& x, float& y, float& z);


    void TrackPossession(float ux)
    {
        int d = NbashHumanOnDefense();
        if (d < 0) return;
        if (!g_dirLocked.load() && g_lastDef >= 0 && d != g_lastDef && std::fabs(ux) > 3.5f)
        {
            // just got the ball: the user is near the basket they defend.  just lost it: near the one they attack.
            int own = (d == 0) ? (ux > 0 ? 1 : -1) : (ux > 0 ? -1 : 1);
            int v = g_votes.load() - own; g_votes = v > 6 ? 6 : v < -6 ? -6 : v;
            if (g_logged < 300) { Log("[drivecam] possession -> %s, user x %.1f, attack-direction votes %d\n", d ? "DEFENSE" : "OFFENSE", ux, g_votes.load()); g_logged++; }
        }
        g_lastDef = d;
    }
}

extern "C" PPC_FUNC(__imp__sub_82270C68);   // world -> court (out, court, in; "in" is changed)
extern "C" PPC_FUNC(__imp__sub_82270C08);   // court -> world (out, court, in)
namespace
{
    uint32_t CourtOf(uint32_t player)
    {
        uint32_t team = R32(player + kBrain); if (!Guest(team)) return 0;
        uint32_t t2 = R32(team + 24); if (!Guest(t2)) return 0;
        uint32_t court = R32(t2 + 144); return Guest(court) ? court : 0;
    }
    // converts v (x, y, z) between world and court coordinates with the game's own functions
    bool Convert(PPCContext& ctx, uint8_t* base, uint32_t court, bool toCourt, float& x, float& y, float& z)
    {
        static uint32_t scratch = 0;
        if (!scratch) scratch = AllocSystem(64, 16);
        if (!court) return false;
        WF(scratch, x); WF(scratch + 4, y); WF(scratch + 8, z); WF(scratch + 12, 1.0f);
        memset(g_base + scratch + 16, 0, 16);
        PPCContext saved = ctx;
        ctx.r3.u64 = scratch + 16; ctx.r4.u64 = court; ctx.r5.u64 = scratch;
        if (toCourt) __imp__sub_82270C68(ctx, base); else __imp__sub_82270C08(ctx, base);
        ctx = saved;
        x = RF(scratch + 16); y = RF(scratch + 20); z = RF(scratch + 24);
        return std::isfinite(x) && std::isfinite(z);
    }
    bool CourtPos(PPCContext& ctx, uint8_t* base, uint32_t player, float& x, float& y, float& z)
    {
        x = RF(player + kPos); y = RF(player + kPos + 4); z = RF(player + kPos + 8);
        // The Block opens the whole park (see NbashBlockWalkPeople): positions far from the court are real there
        const float lim = NbashBlockMode() ? 400.0f : 40.0f;
        return Convert(ctx, base, CourtOf(player), true, x, y, z) && std::fabs(x) < lim && std::fabs(z) < (NbashBlockMode() ? 400.0f : 30.0f);
    }
}

// the player object that has the ball, or had it last (*lost = the ball has left him); 0 when the tracking is off
uint32_t NbashCarrier(bool* lost) { if (lost) *lost = g_carrierLost.load() != 0; return g_carrier.load(); }
// 16 Nov (new controller layout): does the user's player hold the ball, and how far (m) is the nearest opponent from him?
// Worked out every camera frame below; -1 = not known (drive camera off, or before the first frame).
static std::atomic<int> g_userHasBall{-1}; static std::atomic<float> g_oppDist{-1.0f}; static std::atomic<uint64_t> g_oppAt{0};
int NbashUserHasBall() { return NbashMs() - g_oppAt.load() < 500 ? g_userHasBall.load() : -1; }
float NbashOppDist() { return NbashMs() - g_oppAt.load() < 500 ? g_oppDist.load() : -1.0f; }

// ---------------------------------------------------------------- the pause menu's own "Camera Type" option
// The game: settings object S = *(*(0x82721898)+4), camera index at S+4 (0 Default, 1 Sideline, 2 Spectator - clamped to
// 0..2 where the camera is chosen, sub_82255A04..).  The menu's script calls GetGameCameraIndex (sub_821AE850) when it opens
// and SetGameCameraIndex (sub_821AED30) on left / right, and shows the locale strings 563 "DEFAULT", 557 "SIDELINE",
// 556 "SPECTATOR" (stloc.en, 3689 strings, kept in memory as loaded: 'LOCL', size, 0, count, offsets[], UTF-16 text).
// Here: each left / right step of the menu moves through OUR six camera options instead, the three locale strings are
// re-pointed to one buffer holding the current option's name, and S+4 is kept on the game camera that option needs.
extern "C" PPC_FUNC(__imp__sub_821AE850);
extern "C" PPC_FUNC(__imp__sub_821AED30);
namespace
{
    std::atomic<uint32_t> g_locl{0}; std::atomic<int> g_loclBE{0}; std::atomic<int> g_loclState{3};   // 0 not searched, 1 searching, 2 found, 3 not found
    int g_uiIndex = 0;
    uint32_t Settings() { uint32_t a = R32(0x82721898); if (!Guest(a)) return 0; uint32_t s = R32(a + 4); return Guest(s) ? s : 0; }
    int EngineIndex(int opt) { return opt == 4 ? 1 : opt == 5 ? 2 : 0; }
    uint32_t RdLoc(uint32_t a, bool be) { uint32_t v; memcpy(&v, g_base + a, 4); return be ? __builtin_bswap32(v) : v; }
    bool LoclText(uint32_t L, bool be, uint32_t idx, const char* want)
    {
        uint32_t o = L + RdLoc(L + 16 + idx * 4, be);
        for (size_t i = 0;; i++) { uint16_t c; memcpy(&c, g_base + o + i * 2, 2); if (be) c = uint16_t(c << 8 | c >> 8); if (c != uint16_t(want[i])) return false; if (!want[i]) return true; }
    }
    // The text is not kept the way the file has it (test: no 'LOCL' table in memory), so the three strings themselves are
    // looked for (UTF-16, either byte order: "SPECTATOR" directly followed by "SIDELINE", and "SFX" followed by "DEFAULT"
    // a little further on), then every pointer to them.  Pointers found -> they are re-pointed to our buffer (any length);
    // none found -> the text is overwritten in place with short names that fit.
    struct LabelSlot { uint32_t text = 0; int cap = 0; std::vector<uint32_t> ptrBE, ptrLE; };
    LabelSlot g_slots[3]; bool g_textBE = true;
    bool Wide(uint32_t a, bool be, const char* want, bool withNul = true)
    {
        for (size_t i = 0;; i++) { if (!want[i] && !withNul) return true; uint16_t c; memcpy(&c, g_base + a + i * 2, 2); if (be) c = uint16_t(c << 8 | c >> 8); if (c != uint16_t(want[i])) return false; if (!want[i]) return true; }
    }
    void FindLocl()
    {
#ifdef _WIN32
        uint64_t t0 = NbashMs(); bool found = false;
        struct Region { uint64_t a, e; }; std::vector<Region> regs;
        for (uint64_t a = 0x40000000ull; a < 0xFFFF0000ull;)
        {
            MEMORY_BASIC_INFORMATION mi;
            if (!VirtualQuery(g_base + a, &mi, sizeof mi)) break;
            uint64_t e = uint64_t((uint8_t*)mi.BaseAddress + mi.RegionSize - g_base); if (e > 0xFFFF0000ull) e = 0xFFFF0000ull;
            if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && !(a >= 0x82000000ull && a < 0x82800000ull)) regs.push_back({ a, e });
            if (e <= a) break;
            a = e;
        }
        for (auto& r : regs)
        {
            if (found) break;
            const uint8_t* m = g_base + r.a; size_t n = size_t(r.e - r.a);
            for (size_t k = 0; k + 600 < n && !found; k += 2)
            {
                // 'S' 'P' in either byte order
                bool be = m[k] == 0 && m[k + 1] == 'S' && m[k + 2] == 0 && m[k + 3] == 'P', le = m[k] == 'S' && m[k + 1] == 0 && m[k + 2] == 'P' && m[k + 3] == 0;
                if (!be && !le) continue;
                uint32_t A = uint32_t(r.a + k);
                if (!Wide(A, be, "SPECTATOR") || !Wide(A + 20, be, "SIDELINE")) continue;
                uint32_t D = 0;
                for (uint32_t o = 38; o < 560; o += 2) if (Wide(A + o, be, "SFX") && Wide(A + o + 8, be, "DEFAULT")) { D = A + o + 8; break; }
                if (!D) continue;
                g_textBE = be; g_slots[0] = { A, 9 }; g_slots[1] = { A + 20, 8 }; g_slots[2] = { D, 7 }; found = true;
                Log("[camera menu] pause-menu camera names found at %08X / %08X / %08X (%s-endian text), %llu ms\n", A, A + 20, D, be ? "big" : "little", (unsigned long long)(NbashMs() - t0));
            }
        }
        if (found)
        {
            uint32_t want[3] = { g_slots[0].text, g_slots[1].text, g_slots[2].text }, wantSw[3];
            for (int i = 0; i < 3; i++) wantSw[i] = __builtin_bswap32(want[i]);
            for (auto& r : regs)
            {
                const uint32_t* w = (const uint32_t*)(g_base + r.a); size_t n = size_t((r.e - r.a) / 4);
                for (size_t k = 0; k < n; k++)
                {
                    uint32_t v = w[k];
                    for (int i = 0; i < 3; i++)
                    {
                        if (v == wantSw[i] && g_slots[i].ptrBE.size() < 16) g_slots[i].ptrBE.push_back(uint32_t(r.a + k * 4));     // stored big-endian (the game's own pointers)
                        else if (v == want[i] && g_slots[i].ptrLE.size() < 16) g_slots[i].ptrLE.push_back(uint32_t(r.a + k * 4));
                    }
                }
            }
            for (int i = 0; i < 3; i++)
            {
                Log("[camera menu]   name %d: %d pointers (big-endian), %d (little-endian)\n", i, int(g_slots[i].ptrBE.size()), int(g_slots[i].ptrLE.size()));
                for (uint32_t a : g_slots[i].ptrBE) Log("[camera menu]     pointer at %08X\n", a);
            }
            Log("[camera menu] search finished in %llu ms\n", (unsigned long long)(NbashMs() - t0));
            g_loclState = 2; return;
        }
        Log("[camera menu] the pause menu's camera names were not found in memory (%llu ms) - it keeps saying DEFAULT / SIDELINE / SPECTATOR\n", (unsigned long long)(NbashMs() - t0));
#endif
        g_loclState = 3;
    }
    // the three camera names of the pause menu all show the current option's name
    void LabelSync()
    {
        if (g_loclState.load() != 2) return;
        static uint32_t buf = 0; if (!buf) buf = AllocSystem(96, 16);
        int opt = NbashCamGet(); const char* name = NbashCamName(opt);
        auto put = [&](uint32_t at, const char* t, size_t cap) { for (size_t i = 0; i <= cap; i++) { char ch = i < cap ? t[i] : 0; uint16_t c = uint16_t(uint8_t(ch)); if (g_textBE) c = uint16_t(c << 8 | c >> 8); memcpy(g_base + at + i * 2, &c, 2); if (!ch) break; } };
        put(buf, name, 40);
        static const char* shortName[] = { "DRIVE", "DRV HI", "DRV LOW", "CLASSIC", "SIDE", "CROWD" };
        static const char* orig[] = { "SPECTATOR", "SIDELINE", "DEFAULT" };
        for (int i = 0; i < 3; i++)
        {
            LabelSlot& sl = g_slots[i];
            if (!sl.ptrBE.empty())
            {
                uint32_t be = __builtin_bswap32(buf);
                for (uint32_t a : sl.ptrBE) { uint32_t cur; memcpy(&cur, g_base + a, 4); if (cur == __builtin_bswap32(sl.text) || cur == be) memcpy(g_base + a, &be, 4); }
            }
            else put(sl.text, strlen(name) <= size_t(sl.cap) ? name : shortName[opt], size_t(sl.cap));   // in place: must fit the old text's room
            (void)orig;
        }
    }
    // every frame of a match: start the search for the text table once, keep the game's own index on the camera we need
    void CamMenuFrame()
    {
        int st = 0;
        if (g_loclState.compare_exchange_strong(st, 1)) std::thread(FindLocl).detach();
        static int synced = -2; int opt = NbashCamGet();
        if (g_loclState.load() == 2 && synced != opt) { LabelSync(); synced = opt; }
        uint32_t S = Settings();
        if (S && int32_t(R32(S + 4)) != EngineIndex(opt)) W32(S + 4, uint32_t(EngineIndex(opt)));
    }
}
PPC_FUNC(sub_821AE850)     // GetGameCameraIndex: the menu gets the position it had (0..2); the game keeps its own value
{
    uint32_t S = Settings();
    if (!NbashCamAvailable() || !S) { __imp__sub_821AE850(ctx, base); return; }
    LabelSync();
    uint32_t keep = R32(S + 4); W32(S + 4, uint32_t(g_uiIndex));
    __imp__sub_821AE850(ctx, base);
    W32(S + 4, keep);
}
PPC_FUNC(sub_821AED30)     // SetGameCameraIndex: one step right / left in the menu = next / previous of our options
{
    __imp__sub_821AED30(ctx, base);
    uint32_t S = Settings();
    if (!NbashCamAvailable() || !S) return;
    int v = int32_t(R32(S + 4)); if (v < 0) v = 0; if (v > 2) v = 2;
    int d = ((v - g_uiIndex) % 3 + 3) % 3, opt = NbashCamGet();
    if (d == 1) NbashCamSet(opt + 1); else if (d == 2) NbashCamSet(opt - 1);
    Log("[camera menu] pause menu: index %d -> %d, camera option %s\n", g_uiIndex, v, NbashCamName(NbashCamGet()));
    g_uiIndex = v;
    LabelSync();
    W32(S + 4, uint32_t(EngineIndex(NbashCamGet())));
}

// The menus' text lookup: sub_8216D560(loc, key, 0) upper-cases the key ("~KEY" without the ~), hashes it and returns the text
// (UTF-16 as in stloc.en).  Menu text fields that hold "~KEY" are translated when they are drawn.  The Camera Type row uses
// OPT_SIDELINE ("DEFAULT", index 0), OPT_FAR ("SIDELINE", 1) and OPT_END_TO_END ("SPECTATOR", 2): for these the name of
// OUR current camera option is returned instead, so the row always shows the camera that is really on.
extern "C" PPC_FUNC(__imp__sub_8216D560);
PPC_FUNC(sub_8216D560)
{
    uint32_t key = ctx.r4.u32; int r = -1;
    if (NbashCamAvailable() && Guest(key))
    {
        char k[20]; int i = 0; for (; i < 19; i++) { char c = char(g_base[key + i]); if (c >= 'a' && c <= 'z') c = char(c - 32); k[i] = c; if (!c) break; } k[19] = 0;
        r = !strcmp(k, "OPT_SIDELINE") ? 0 : !strcmp(k, "OPT_FAR") ? 1 : !strcmp(k, "OPT_END_TO_END") ? 2 : -1;
    }
    __imp__sub_8216D560(ctx, base);
    if (r < 0) return;
    uint32_t t = ctx.r3.u32; if (!Guest(t)) return;
    static const char* orig[] = { "DEFAULT", "SIDELINE", "SPECTATOR" };
    bool le = g_base[t] == uint8_t(orig[r][0]) && g_base[t + 1] == 0, be = g_base[t] == 0 && g_base[t + 1] == uint8_t(orig[r][0]);
    static int said = 0;
    if (!le && !be) { if (said < 3) { said++; Log("[camera menu] text of camera name %d is not in a known form (%02X %02X %02X %02X) - left alone\n", r, g_base[t], g_base[t + 1], g_base[t + 2], g_base[t + 3]); } return; }
    int d = ((r - g_uiIndex) % 3 + 3) % 3, opt = NbashCamGet();                      // asked for the neighbour's name just before the step is made
    if (d == 1) opt = (opt + 1) % kNbashCamCount; else if (d == 2) opt = (opt + kNbashCamCount - 1) % kNbashCamCount;
    static uint32_t buf[kNbashCamCount][2] = {};
    uint32_t& b = buf[opt][le ? 0 : 1];
    if (!b)
    {
        b = AllocSystem(64, 16); const char* name = NbashCamName(opt);
        for (size_t i = 0; i < 31; i++) { uint8_t ch = uint8_t(name[i]); g_base[b + i * 2 + (le ? 0 : 1)] = ch; g_base[b + i * 2 + (le ? 1 : 0)] = 0; if (!ch) break; }
    }
    if (said < 3) { said++; Log("[camera menu] camera name %d shown as %s (%s text)\n", r, NbashCamName(opt), le ? "little-endian" : "big-endian"); }
    ctx.r3.u32 = b;
}

// ---------------------------------------------------------------- relay inbound after a basket (NBASH_RELAY=1)
// The game's own inbound: sub_82133110(strategy, team) picks the ball holder, or else the team mate closest to the ball;
// sub_82133240(strategy, team, P) hands out the roles: P = holder -> cGameplayBallCarrier (slot 7, 121) + cAssignInboundBall
// (slot 2, 46: walks behind the baseline, then passes in); P without the ball -> cAssignPickupBall (43); P's partner
// *(P+0x11984) -> cAssignReceiveInbound (47); the rest cAssignAttack (33); human players cAssignUser (32).
// An AI pass (sub_8211A068): passer+0x11984 = receiver, team+0x114AC = receiver, action slot 3 := cActionPass (67),
// receiver's slot 7 := cGameplayOffense (119).  Slots: 2 assign, 3 action, 4 move, 7 gameplay.
// Relay: while P goes for the loose ball, another computer-controlled team mate (I) is sent behind the baseline
// (assign NULL 31, move cMoveToInbound 101).  When P has the ball he passes it to I; the game then makes I, the new holder,
// the inbounder by itself.  Anything unexpected (5 s without progress) -> the game's own roles are handed out again.
extern "C" PPC_FUNC(__imp__sub_82133240);
extern "C" PPC_FUNC(__imp__sub_820EFA10);
PPC_FUNC(sub_820F6F48);   // (no extern "C": the hooks override the C++-named recompiled functions; with it the hook was dead in test 15)
namespace
{
    bool RelayOn() { static const bool b = [] { const char* v = getenv("NBASH_RELAY"); return v && *v == '1'; }(); return b; }
    struct RelayState { bool active = false; uint32_t team = 0, strat = 0, P = 0, I = 0; int phase = 0; uint64_t t0 = 0, tPhase = 0, tRetry = 0; } g_relay;
    struct TeamStrat { uint32_t team = 0, id = 0; } g_teamStrat[4];
    int g_relayLog = 0;
    void NoteStrategy(uint32_t team, uint32_t id) { for (auto& t : g_teamStrat) if (t.team == team || !t.team) { t.team = team; t.id = id; return; } }
    uint32_t StrategyOf(uint32_t team) { for (auto& t : g_teamStrat) if (t.team == team) return t.id; return 0; }
    void SetSlot(PPCContext& ctx, uint8_t* base, uint32_t pl, uint32_t slot, uint32_t id)
    {
        uint32_t brain = R32(pl + kBrain); if (!Guest(brain)) return;
        PPCContext saved = ctx;
        ctx.r3.u64 = brain + 0x13D50; ctx.r4.u64 = slot; ctx.r5.u64 = id; ctx.r6.u64 = pl;
        sub_820F6F48(ctx, base);
        ctx = saved;
    }
    uint32_t Holder(PPCContext& ctx, uint8_t* base, uint32_t team)
    {
        PPCContext saved = ctx; ctx.r3.u64 = team; __imp__sub_820EFA10(ctx, base); uint32_t h = ctx.r3.u32; ctx = saved; return Guest(h) ? h : 0;
    }
    bool Human(uint32_t pl) { uint32_t brain = R32(pl + kBrain); return Guest(brain) && int32_t(R32(brain + 684)) != -1; }
    void SendBehindBaseline(PPCContext& ctx, uint8_t* base, uint32_t I) { SetSlot(ctx, base, I, 2, 31); SetSlot(ctx, base, I, 3, 66); SetSlot(ctx, base, I, 4, 101); }
    void RelayCancel(PPCContext& ctx, uint8_t* base, const char* why)
    {
        RelayState r = g_relay; g_relay.active = false;
        if (g_relayLog++ < 200) Log("[relay] cancelled (%s) - the game's own inbound takes over\n", why);
        if (StrategyOf(r.team) != 27 || !Guest(r.strat)) return;
        uint32_t h = Holder(ctx, base, r.team);
        PPCContext saved = ctx; ctx.r3.u64 = r.strat; ctx.r4.u64 = r.team; ctx.r5.u64 = h ? h : r.P; __imp__sub_82133240(ctx, base); ctx = saved;
    }
    // the fetcher has the ball: he stops and throws it to the inbounder, who keeps standing behind the baseline
    void RelayPass(PPCContext& ctx, uint8_t* base, uint64_t now)
    {
        RelayState& r = g_relay;
        SendBehindBaseline(ctx, base, r.I);
        SetSlot(ctx, base, r.P, 2, 31);
        W32(r.P + 0x11984, r.I); W32(r.team + 0x114AC, r.I);
        SetSlot(ctx, base, r.P, 4, 90);
        SetSlot(ctx, base, r.P, 3, 67);
        SetSlot(ctx, base, r.I, 7, 119);
        if (r.phase != 2) { r.phase = 2; r.tPhase = now; }
        if (g_relayLog++ < 200) Log("[relay] %08X has the ball -> passes to the inbounder %08X\n", r.P, r.I);
    }
    void RelayWatch(PPCContext& ctx, uint8_t* base, uint64_t now)
    {
        RelayState& r = g_relay; if (!r.active) return;
        if (StrategyOf(r.team) != 27) { r.active = false; if (g_relayLog++ < 200) Log("[relay] over (inbound finished)\n"); return; }
        uint32_t h = Holder(ctx, base, r.team);
        if (r.phase == 1 && h == r.P) RelayPass(ctx, base, now);
        else if (r.phase == 2 && h == r.P && now - r.tPhase > 700 && now - r.tRetry > 700) { r.tRetry = now; RelayPass(ctx, base, now); }   // still holding it: order the pass again
        else if (h == r.I) { r.active = false; if (g_relayLog++ < 200) Log("[relay] inbounder %08X has the ball after %llu ms\n", r.I, (unsigned long long)(now - r.t0)); }
        else if (r.phase == 1 && now - r.t0 > 7000) RelayCancel(ctx, base, "nobody picked the ball up in 7 s");
        else if (r.phase == 2 && now - r.tPhase > 2200) RelayCancel(ctx, base, "the pass to the inbounder did not arrive in 2.2 s");
    }
}
// v321 demo game: the last inbound roles the game handed out (for the watchdog below)
static struct { uint32_t strat = 0, team = 0, P = 0; uint64_t at = 0; int kicks = 0; } g_demoRoles;
// Seen on the home court after a basket: the game named one player to fetch the ball (class 43) while a team mate already had it in his
// hands - nobody moved again. When an inbound has not got anywhere for 4 s the game's own role hand-out is run again with the player
// who really holds the ball (the same thing the relay code does when it gives up).
static void DemoInboundWatch(PPCContext& ctx, uint8_t* base)
{
    auto& d = g_demoRoles; uint64_t now = NbashMs();
    if (!d.at || !Guest(d.team) || !Guest(d.strat)) return;
    // (second run: the fetcher - class 43 - HAD picked the ball up and then just stood with it; the game never made him the inbounder.
    //  So: a player of that team who holds the ball while his class is still "go and pick up the ball" for 2.5 s gets the inbound roles.)
    uint32_t h = Holder(ctx, base, d.team); static uint32_t hWas = 0; static uint64_t hSince = 0;
    if (h != hWas) { hWas = h; hSince = now; }
    static float bx0 = 0, bz0 = 0; static uint64_t still = 0;      // ... or whatever class he has, when he has not moved 1 m in 5 s
    { float x = h ? RF(h + kPos) : 1e9f, z = h ? RF(h + kPos + 8) : 1e9f; if (!h || std::hypot(x - bx0, z - bz0) > 1.0f) { bx0 = x; bz0 = z; still = now; } }
    bool fetch = h && g_demoL2[h & 0xFF] == ((h << 8) | 43) && now - hSince >= 2500, stuck = h && now - still >= 5000;
    if (!h || !(fetch || stuck) || now - d.at < 2500) return;
    still = now;
    d.at = now;
    if (d.kicks++ < 30) Log("[demo] %08X has the ball and stands with it (class %u) - the inbound roles are handed out (strategy now %u)\n", h, g_demoL2[h & 0xFF] & 0xFF, StrategyOf(d.team));
    PPCContext saved = ctx; ctx.r3.u64 = d.strat; ctx.r4.u64 = d.team; ctx.r5.u64 = h; __imp__sub_82133240(ctx, base); ctx = saved; d.P = h;
}
// v321 (fourth run): what stopped the demo game each time was ONE role hand-out of the game, sub_82131FF0(.., team): one player of the
// team gets class 41 and every other one 34 (defend) - he then tries a pass that never leaves his hands (seen: class 41 with action 67
// over and over, for your team and for the other one). While a demo game is on that hand-out is replaced: the player with the ball
// gets the computer's ball-handler class (61), his team mates the attack class (33) - you are left alone.
extern "C" PPC_FUNC(__imp__sub_82131FF0);
PPC_FUNC(sub_82131FF0)
{
    uint32_t team = ctx.r4.u32;
    if (!(NbashRoamActive() && NbashRoamPlayTest() && Guest(team))) { __imp__sub_82131FF0(ctx, base); return; }
    uint32_t h = Holder(ctx, base, team), me = g_user.load(); int n = (int)R32(team + 0x10F00);
    { static int k = 0; if (k++ < 12) Log("[demo] set play for team %08X replaced (ball with %08X, %d players)\n", team, h, n); }
    for (int i = 0; i < n && i < 5; i++)
    {
        uint32_t pl = R32(team + 0x10F04 + 4 * i); if (!Guest(pl) || pl == me) continue;
        if (h && pl == h) { SetSlot(ctx, base, pl, 2, 61); SetSlot(ctx, base, pl, 7, 121); }
        else if (h) { SetSlot(ctx, base, pl, 2, 33); SetSlot(ctx, base, pl, 7, 119); }
        else { SetSlot(ctx, base, pl, 2, 34); SetSlot(ctx, base, pl, 7, 123); }
    }
}
PPC_FUNC(sub_82133240)
{
    uint32_t strat = ctx.r3.u32, team = ctx.r4.u32, P = ctx.r5.u32;
    __imp__sub_82133240(ctx, base);
    if (NbashRoamActive() && NbashRoamPlayTest()) { g_demoRoles.strat = strat; g_demoRoles.team = team; g_demoRoles.P = P; g_demoRoles.at = NbashMs(); }
    if (!RelayOn() || !Guest(team) || !Guest(P)) return;
    if (R32(P + kTeam) != team) { static int n = 0; if (n++ < 3) Log("[relay] team object mismatch: roles for team %08X, player %08X belongs to %08X - relay not used\n", team, P, R32(P + kTeam)); return; }
    { static int n = 0; if (n++ < 40) Log("[relay] roles handed out: team %08X, first player %08X, holder %08X, strategy id %u\n", team, P, Holder(ctx, base, team), StrategyOf(team)); }
    uint64_t now = NbashMs();
    if (g_msUntil.load() && now < g_msUntil.load()) return;                 // not at the start of the match
    RelayState& r = g_relay;
    uint32_t h = Holder(ctx, base, team);
    if (r.active && r.team == team)
    {
        r.strat = strat;
        if (h == r.I) { r.active = false; if (g_relayLog++ < 200) Log("[relay] inbounder %08X has the ball\n", r.I); return; }
        if (!h && P == r.P && r.phase == 1) { SendBehindBaseline(ctx, base, r.I); return; }       // roles were handed out again: keep ours
        if (h == r.P) { RelayPass(ctx, base, now); return; }      // the game has just made the fetcher the inbounder (46): our orders go on top
        r.active = false;
        if (g_relayLog++ < 200) Log("[relay] dropped (holder %08X, fetcher now %08X)\n", h, P);
    }
    if (h || Human(P)) return;        // somebody already has it, or you fetch it yourself: the normal inbound
    // the inbounder: a computer-controlled team mate, the one nearest to the baseline on the ball's side
    float bx = RF(P + 0x11270), by = RF(P + 0x11274), bz = RF(P + 0x11278);
    if (!Convert(ctx, base, CourtOf(P), true, bx, by, bz) || std::fabs(bx) < 7.0f) return;         // only for a ball near a baseline (after a basket)
    uint32_t n = R32(team + 0x10F00), best = 0; float bestV = -99;
    for (uint32_t i = 0; i < n && i < 5; i++)
    {
        uint32_t pl = R32(team + 0x10F04 + i * 4); float x, y, z;
        if (!Guest(pl) || pl == P || Human(pl) || !CourtPos(ctx, base, pl, x, y, z)) continue;
        float v = (bx > 0 ? x : -x); if (v > bestV) { bestV = v; best = pl; }
    }
    if (!best) return;
    r = RelayState{}; r.active = true; r.team = team; r.strat = strat; r.P = P; r.I = best; r.phase = 1; r.t0 = now;
    SendBehindBaseline(ctx, base, best);
    if (g_relayLog++ < 200) Log("[relay] ball loose at court x %.1f: %08X fetches it, %08X goes behind the baseline to inbound\n", bx, P, best);
}

// ---------------------------------------------------------------- user-controlled player
extern "C" PPC_FUNC(__imp__sub_821833A8);
extern std::atomic<bool> g_blockHiding;   // blockmode.cpp
bool NbashBlockSpotOfPlayer(uint32_t id, float& x, float& z);   // theblock.cpp
namespace
{
    // 5 Dec 2026: which challenger (player id) a gameplay player is - the id is looked for in his character object and in the
    // gameplay player itself (first 0x800 bytes each) as a value theblock.cpp knows as a leader this round; found once, cached
    uint32_t g_idOf[8][2]; int g_idN = 0;
    uint32_t ChallengerIdOf(uint32_t pl, uint32_t ch, uint8_t* base)
    {
        for (int k = 0; k < g_idN; k++) if (g_idOf[k][0] == pl) return g_idOf[k][1];
        float x, z; uint32_t found = 0, where = 0, at = 0;
        for (int obj = 0; obj < 2 && !found; obj++)
        {
            uint32_t o0 = obj ? pl : ch; if (!Guest(o0)) continue;
            for (uint32_t o = 0; o < 0x800 && !found; o += 4) { uint32_t v = R32(o0 + o); if (v >= 100 && v < 100000 && NbashBlockSpotOfPlayer(v, x, z)) { found = v; where = obj; at = o; } }
        }
        if (g_idN < 8) { g_idOf[g_idN][0] = pl; g_idOf[g_idN][1] = found; g_idN++; }
        Log("[theblock] player %08X is %s%u%s (+%X in the %s)\n", pl, found ? "challenger " : "nobody (", found, found ? "" : ")", at, where ? "gameplay player" : "character object");
        return found;
    }
    uint32_t CachedChallengerId(uint32_t pl) { for (int k = 0; k < g_idN; k++) if (g_idOf[k][0] == pl) return g_idOf[k][1]; return 0; }
    uint32_t g_hideDone[8]; int g_hideN = 0;
    void BlockHidePending(PPCContext& ctx, uint8_t* base, uint32_t seen)
    {
        static const bool hide = !(getenv("NBASH_BLOCK_SOLO") && *getenv("NBASH_BLOCK_SOLO") == '0');
        uint32_t me = g_user.load(); if (!hide || !Guest(me)) return;
        (void)seen;
        // never the user's own player: the first user seen on the Block court is remembered (g_user can change for a moment - 4 Dec freeze)
        static uint32_t firstMe = 0; if (!firstMe) firstMe = me;
        static uint32_t okMgr = 0;      // every hidden player shares one manager; anything else (e.g. fill pattern B5B5B5B5) is refused
        for (auto& a : g_players)
        {
            uint32_t pl = a.load(); if (!Guest(pl) || pl == me || pl == firstMe) continue;
            bool done = false; for (int k = 0; k < g_hideN; k++) if (g_hideDone[k] == pl) done = true;
            if (done || g_hideN >= 8) continue;
            // the hide function wants the CHARACTER object (index at +100, team at +16 with its manager at +12), not this gameplay
            // player: look for a pointer to one in the gameplay player (once per player, logged)
            static uint32_t charOf[8][2]; static int nChar = 0;
            uint32_t ch = 0; for (int k = 0; k < nChar; k++) if (charOf[k][0] == pl) ch = charOf[k][1];
            if (!ch && nChar < 8)
            {
                // 4 Dec: the game keeps it at +0x119B0 (the AI data pointer, kBrain); the scan below is only the fallback, and it now
                // takes aligned objects only (Hometown Park: the scan found an odd address at +1D18 and the hide never happened)
                auto isChar = [&](uint32_t q) { if (!Guest(q) || (q & 3)) return false; uint32_t idx = R32(q + 100), qt = R32(q + 16);
                    return idx < 8 && Guest(qt) && !(qt & 3) && Guest(R32(qt + 12)) && Guest(R32(qt + 40)) && Guest(R32(qt + 124)); };
                if (isChar(R32(pl + 0x119B0))) { ch = R32(pl + 0x119B0); Log("[theblock] player %08X: character object %08X at +119B0\n", pl, ch); }
                for (uint32_t o = 0; o < 0x14000 && !ch; o += 4)
                {
                    uint32_t q = R32(pl + o); if (!Guest(q) || (q & 3) || (q >= pl && q < pl + 0x14000)) continue;
                    uint32_t idx = R32(q + 100), qt = R32(q + 16);
                    if (isChar(q)) { ch = q; Log("[theblock] player %08X: character object %08X at +%X (index %u)\n", pl, q, o, idx); }
                }
                if (ch) { charOf[nChar][0] = pl; charOf[nChar][1] = ch; nChar++; }      // not found yet: look again next time
            }
            if (!ch) continue;
            if (ChallengerIdOf(pl, ch, base)) continue;      // a challenger leader (the story's baller): he stays, at his spot
            uint32_t t = R32(ch + 16); if (!Guest(t)) continue;
            uint32_t mgr = R32(t + 12), l40 = R32(t + 40), l44 = R32(t + 44), l60 = R32(t + 60), l64 = R32(t + 64), l124 = R32(t + 124);
            // a real manager is an object whose first word is its class table in the game's code (0x82..); fill patterns such as
            // 99995555 / B5B5B5B5 (Hometown Park, 4 Dec: froze in sub_82198B00) are not
            auto fill = [](uint32_t v) { uint8_t b0 = v >> 24, b1 = v >> 16, b2 = v >> 8, b3 = v; return (b0 == b1 && b2 == b3) || (b0 == b2 && b1 == b3); };
            if (Guest(mgr) && !okMgr && (fill(mgr) || R32(mgr) < 0x82000000 || R32(mgr) >= 0x83000000))
            {
                static int n = 0; if (n++ < 6) Log("[theblock] player %08X: manager %08X is not an object yet (first word %08X) - waiting\n", pl, mgr, R32(mgr));
                continue;
            }
            if (mgr >= 0xB0000000 || (okMgr && mgr != okMgr)) { g_hideDone[g_hideN++] = pl; Log("[theblock] player %08X skipped (manager %08X)\n", pl, mgr); continue; }
            if (!Guest(mgr) || !Guest(l40) || !Guest(l44) || !Guest(l60) || !Guest(l64) || !Guest(l124))
            {
                static int n = 0; static uint64_t lastAt = 0; if (n < 12 && NbashMs() - lastAt > 2000) { lastAt = NbashMs(); n++; Log("[theblock] not yet: player %08X team %08X manager %08X lists %08X %08X %08X %08X %08X\n", pl, t, mgr, l40, l44, l60, l64, l124); }
                continue;
            }
            g_hideDone[g_hideN++] = pl; if (!okMgr) okMgr = mgr;
            PPCContext c = ctx; c.r3.u64 = ch;
            Log("[theblock] hiding player %08X (manager %08X) ...\n", pl, mgr);
            g_blockHiding = true;
            __imp__sub_821833A8(c, base);
            g_blockHiding = false;
            Log("[theblock] player %08X hidden\n", pl);
        }
    }
}
extern "C" PPC_FUNC(__imp__sub_820F6F48);
// NBASH_BLOCK_STORYTEST research (5 Dec 2026): every player object the original story gives behaviours to, with its latest class per
// layer; NbashStoryDump (called from the pad poll, which runs in menus and the hub too) logs their positions and classes every 4 s
struct StoryPl { uint32_t pl; uint32_t cls[8] = {}; uint32_t table = 0; };
static std::mutex g_storyMx; static std::vector<StoryPl> g_storyPl;
uint32_t NbashCharOfId(uint32_t id) { std::lock_guard lk(g_storyMx); for (auto& q : g_storyPl) { uint32_t ch = R32(q.pl + 0x119B0); if (Guest(ch) && R32(ch + 0x68) == id) return ch; } return 0; }
void NbashStoryPlayersReset() { std::lock_guard lk(g_storyMx); g_storyPl.clear(); }   // a new match world (blockmode.cpp)
static std::atomic<uint32_t> g_storyControl{0};      // research: this player keeps the user's controller class on layer 2
void NbashStoryDump(PPCContext& ctx, uint8_t* base)
{
    {   // research: "nbash_dumpplayers" writes every story player object (0x14100 bytes), its team object and its character object
        // (+0x119B0, 0x2000 bytes) to capture/pl_<addr>.bin / team_<addr>.bin / ch_<addr>.bin, with each player's layer classes
        extern std::atomic<bool> g_storyTestLaunched;
        if (g_storyTestLaunched.load()) if (FILE* f = fopen("nbash_dumpplayers", "r"))
        {
            fclose(f); DeleteFileA("nbash_dumpplayers"); CreateDirectoryA("capture", nullptr);
            std::lock_guard lk(g_storyMx);
            auto dump = [&](const char* pre, uint32_t a, uint32_t n) { if (!Guest(a)) return; char fn[64]; snprintf(fn, sizeof fn, "capture/%s_%08X.bin", pre, a);
                if (FILE* o = fopen(fn, "wb")) { fwrite(base + a, 1, n, o); fclose(o); } };
            for (auto& q : g_storyPl)
            {
                dump("pl", q.pl, 0x14100); dump("team", R32(q.pl + kTeam), 0x800); dump("ch", R32(q.pl + 0x119B0), 0x2000);
                Log("[story] dumped %08X team %08X ch %08X cls %u/%u/%u/%u/%u/%u\n", q.pl, R32(q.pl + kTeam), R32(q.pl + 0x119B0), q.cls[2], q.cls[3], q.cls[4], q.cls[5], q.cls[6], q.cls[7]);
            }
        }
    }
    {   // research: "nbash_poke" lines "N pl|ch <hex offset> <hex value>" write a word into story player N (pl = gameplay player,
        // ch = its character object) - kept written every frame afterwards (the game may reset it)
        extern std::atomic<bool> g_storyTestLaunched;
        static std::vector<std::pair<uint32_t, uint32_t>> pokes;
        if (g_storyTestLaunched.load()) if (FILE* f = fopen("nbash_poke", "r"))
        {
            char line[128]; std::lock_guard lk(g_storyMx);
            while (fgets(line, sizeof line, f))
            {
                int k; char which[8]; unsigned off, val;
                if (sscanf(line, "%d %7s %x %x", &k, which, &off, &val) != 4 || k < 0 || k >= (int)g_storyPl.size()) continue;
                uint32_t baseAddr = !strcmp(which, "ch") ? R32(g_storyPl[k].pl + 0x119B0) : g_storyPl[k].pl;
                if (Guest(baseAddr)) { pokes.push_back({ baseAddr + off, val }); Log("[story] poke %08X (%s +%X of player %d) = %X (was %X)\n", baseAddr + off, which, off, k, val, R32(baseAddr + off)); }
            }
            fclose(f); DeleteFileA("nbash_poke");
        }
        for (auto& pk : pokes) W32(pk.first, pk.second);
        if (FILE* f = fopen("nbash_unpoke", "r")) { fclose(f); DeleteFileA("nbash_unpoke"); pokes.clear(); Log("[story] pokes cleared\n"); }
    }
    {   // research: "nbash_takecontrol" holding N gives story player N (dump order) the user's controller class (layer 2, class 32)
        // through the game's own behaviour setter sub_820F6F48(table, layer, class, player)
        extern std::atomic<bool> g_storyTestLaunched;
        FILE* f = g_storyTestLaunched.load() ? fopen("nbash_takecontrol", "r") : nullptr;
        if (f)
        {
            int k = -1, layer = 2, cls = 32; if (fscanf(f, "%d %d %d", &k, &layer, &cls) < 1) k = -1; fclose(f); DeleteFileA("nbash_takecontrol");
            StoryPl q{}; { std::lock_guard lk(g_storyMx); if (k >= 0 && k < (int)g_storyPl.size()) q = g_storyPl[k]; }
            if (q.pl && q.table)
            {
                PPCContext c = ctx; c.r3.u64 = q.table; c.r4.u64 = uint32_t(layer); c.r5.u64 = uint32_t(cls); c.r6.u64 = q.pl;
                Log("[story] take control: player %d (%08X) layer %d class %d (table %08X)\n", k, q.pl, layer, cls, q.table);
                if (layer == 2 && cls == 32) g_storyControl = q.pl;
                sub_820F6F48(c, base);
            }
            else Log("[story] take control: no player %d yet\n", k);
        }
    }
    extern std::atomic<bool> g_storyTestLaunched; if (!g_storyTestLaunched.load()) return;
    static uint64_t last = 0; uint64_t now = NbashMs(); if (now - last < 4000) return; last = now;
    std::lock_guard lk(g_storyMx); if (g_storyPl.empty()) return;
    char line[2400]; int n = snprintf(line, sizeof line, "[story] players:");
    for (auto& q : g_storyPl)
    {
        uint32_t ch = R32(q.pl + 0x119B0); int pid = Guest(ch) ? (int)R32(ch + 0x68) : -1;
        n += snprintf(line + n, sizeof line - n, " | %08X id %d team %X at %.1f %.1f %.1f cls %u/%u/%u/%u/%u", q.pl, pid, R32(q.pl + kTeam), RF(q.pl + kPos), RF(q.pl + kPos + 4), RF(q.pl + kPos + 8),
                      q.cls[2], q.cls[3], q.cls[4], q.cls[5], q.cls[7]);
    }
    Log("%s\n", line);
}
PPC_FUNC(sub_820F6F48)
{
    // The Block (4 Dec 2026): log the behaviour classes handed out on the practice court; NBASH_BLOCK_NOBALL=1 tries giving the
    // ball carrier the plain practice class (125 cGameplayPracticeBallCarrier -> 124 cGameplayPractice).
    {
        extern bool NbashBlockMode(); extern bool NbashBlockLaunched();
        {   // NBASH_BLOCK_STORYTEST research: every behaviour the original story match gives (layer, class, player)
            extern std::atomic<bool> g_storyTestLaunched;
            {   // the story's user (layer 2 class 32 in a story match) is the career baller: remember his player id (character +0x68)
                extern std::atomic<bool> g_storyTestLaunched; static uint32_t seen = 0;
                if (g_storyTestLaunched.load() && ctx.r4.u32 == 2 && ctx.r5.u32 == 32 && Guest(ctx.r6.u32) && ctx.r6.u32 != seen && ctx.r6.u32 != g_storyControl.load())
                { uint32_t ch = R32(ctx.r6.u32 + 0x119B0); if (Guest(ch)) { seen = ctx.r6.u32; void NbashBlockSetBaller(int); NbashBlockSetBaller((int)R32(ch + 0x68)); } }
            }
            {   // story free roam: everybody but the user stands idle (the classes the game itself gives a player standing on a practice court)
                static std::atomic<uint32_t> roamUser{0};
                if (ctx.r4.u32 == 2 && ctx.r5.u32 == 32 && !NbashRoamActive()) roamUser = ctx.r6.u32;
                static std::atomic<uint64_t> created{0};   // when a created baller (id 900-999) was last seen in free roam
                if (NbashRoamActive() && Guest(ctx.r6.u32))
                {   // the story baller is you even when the game gives him no controller class (alone on his team at the recruit step it
                    // makes him the inbounder): he gets the controller class, and the camera and free roam follow him
                    int NbashBlockBaller(); uint32_t ch = R32(ctx.r6.u32 + 0x119B0); int b = NbashBlockBaller();
                    // (5 Dec, user: the camera lost him) - at the recruit step the game hands its controller class to one of the other ballers,
                    // which made him "the career baller" too, so "you" flipped between the two and the camera with it. Your created baller
                    // (id 900-999) is you whenever he is on the court; the career baller's id only counts when there is none.
                    const uint32_t cid = Guest(ch) ? R32(ch + 0x68) : 0; const bool isCreated = cid >= 900 && cid < 1000;
                    if (isCreated) { created = NbashMs(); static uint32_t told = 0; static uint64_t toldAt = 0; if (cid != told || NbashMs() - toldAt > 2000) { told = cid; toldAt = NbashMs(); void NbashBlockCareer(uint32_t); NbashBlockCareer(cid); } }   // (v298: the career The Block's files belong to)
                    const bool createdHere = NbashMs() - created.load() < 4000;
                    if (Guest(ch) && (isCreated || (!createdHere && b > 0 && (int)cid == b)))   // (900-999: the created ballers)
                    {
                        roamUser = ctx.r6.u32; g_user = ctx.r6.u32; g_userSeen = NbashMs();
                        // (test 6 Dec: a file "nbash_userclass31" = you get the bystanders' class 31 instead - no controller driver turning you
                        //  toward the play; you are walked by hand anyway)
                        static const uint32_t myCls = GetFileAttributesA("nbash_userclass31") != INVALID_FILE_ATTRIBUTES ? 31u : 32u;
                        if (ctx.r4.u32 == 2 && ctx.r5.u32 != myCls) { static int n = 0; if (n++ < 10) Log("[roam] you (%08X): class %u -> %u (you control him)\n", ctx.r6.u32, ctx.r5.u32, myCls); ctx.r5.u64 = myCls; }
                        if (ctx.r4.u32 == 7 && ctx.r5.u32 != 118) ctx.r5.u64 = 118;      // no ball carrier / inbound gameplay for you either
                        // (6 Dec 2026, user: his head is still locked onto something as he walks away from the court) - layer 6 (the
                        // performance layer) class 117 has a real update (8210A318) that turns the head toward the play / people around;
                        // 116 is the same family with no update at all: in free roam you get 116, so the head stays with the body.
                        // A file "nbash_head117" puts 117 back (test).
                        { static uint64_t chk = 0; static bool keep117 = false; if (NbashMs() - chk > 1000) { chk = NbashMs(); keep117 = GetFileAttributesA("nbash_head117") != INVALID_FILE_ATTRIBUTES; }
                          if (ctx.r4.u32 == 6 && ctx.r5.u32 == 117 && !keep117) { static int n = 0; if (n++ < 6) Log("[roam] you: performance layer 117 -> 116 (head free of the play)\n"); ctx.r5.u64 = 116; } }
                        {   // (5 Dec, user: the created baller must not lock onto anything or anyone, balls included) - everywhere in free roam
                            // his offense / defense / marking layers get the null behaviours (66 / 88 / 112): nothing steers him to a spot, a
                            // man or the ball (the game had 113 there - a spot to go back to)
                          {
                              static const uint32_t me3[8] = { 0, 0, 0, 66, 88, 112, 0, 0 };
                              uint32_t L = ctx.r4.u32; if (L < 8 && me3[L] && ctx.r5.u32 != me3[L]) ctx.r5.u64 = me3[L];
                          } }
                    }
                }
                if (NbashRoamActive() && Guest(ctx.r6.u32))
                {   // research: what the story itself asks for in the free-roam world, before anything is changed
                    static int n = 0; uint32_t tm = R32(ctx.r6.u32 + kTeam); uint32_t ch = R32(ctx.r6.u32 + 0x119B0);
                    if (ctx.r4.u32 == 2 && Guest(ctx.r6.u32)) g_demoL2[ctx.r6.u32 & 0xFF] = (ctx.r6.u32 << 8) | (ctx.r5.u32 & 0xFF);
                    if (n < (NbashRoamPlayTest() ? 6000 : 400)) { n++; Log("[roamcls] t=%llu layer %u class %u player %08X id %d team %X%s\n", (unsigned long long)NbashMs(), ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, Guest(ch) ? (int)R32(ch + 0x68) : -1, tm, ctx.r6.u32 == roamUser.load() ? " (you)" : ""); }
                }
                static const bool roamForce = !(getenv("NBASH_ROAM_FORCE") && *getenv("NBASH_ROAM_FORCE") == '0');
                bool NbashRoamPlayTest(); 
                if (roamForce && (!NbashRoamPlayTest() || DemoLead(ctx.r6.u32)) && NbashRoamActive() && Guest(ctx.r6.u32) && ctx.r6.u32 != roamUser.load())
                {   // everybody but you: no assignment, action, movement, navigation or gameplay (nobody walks back onto the court, nobody plays
                    // the ball); layer 6 (the performance animation) is left to the game
                    static const uint32_t idle[8] = { 0, 0, 31, 66, 88, 112, 0, 118 };
                    uint32_t L = ctx.r4.u32; if (L >= 2 && L < 8 && idle[L] && ctx.r5.u32 != idle[L]) ctx.r5.u64 = idle[L];
                }
            }
            {   // 6 Dec 2026 (user: MyCAREER-style matches - you control ONE player all game; a pass never hands you the teammate who
                // catches it, defense never switches you to the nearest man; teammates and opponents are AI). The game gives the human's
                // controller behaviour (layer 2 class 32 cAssignUser) to whoever it wants you to control - the ball carrier, the receiver,
                // the closest defender. In a story match only your created baller (id 900-999) keeps it: any other player the game offers
                // it to gets the AI's off-ball role instead (33, what the strategy gives the other team mates), so he plays by himself, and
                // your baller is put back on 32 whenever the game moves it away. NBASH_ONEPLAYER=0 turns this off.
                bool NbashStoryMatchActive();
                static const bool onePlayerEnv = !(getenv("NBASH_ONEPLAYER") && *getenv("NBASH_ONEPLAYER") == '0');
                static uint64_t opChk = 0; static bool opOff = false;   // research: a file "nbash_oneplayer_off" turns it off live
                if (NbashMs() - opChk > 1000) { opChk = NbashMs(); opOff = GetFileAttributesA("nbash_oneplayer_off") != INVALID_FILE_ATTRIBUTES; }
                const bool onePlayer = onePlayerEnv && !opOff && !CpuMatchOn();
                auto& mine = g_myBaller;
                if (onePlayer && ctx.r4.u32 == 2 && (NbashStoryMatchActive() || (NbashRoamActive() && NbashRoamPlayTest())) && Guest(ctx.r6.u32))   /* (v320: in the demo game under free roam too - the ball handler of your team must not become "you") */
                {
                    uint32_t ch = R32(ctx.r6.u32 + 0x119B0); uint32_t cid = Guest(ch) ? R32(ch + 0x68) : 0;
                    if (cid >= 900 && cid < 1000) { mine = ctx.r6.u32; static uint32_t told = 0; static uint64_t toldAt = 0; if (cid != told || NbashMs() - toldAt > 2000) { told = cid; toldAt = NbashMs(); void NbashBlockCareer(uint32_t); NbashBlockCareer(cid); } }
                    if (Guest(mine.load()))
                    {
                        // (6 Dec 2026: in story matches he stood frozen at the court's corner - the game had given him 45, the walk to the
                        //  inbound spot, and this turned it into 32, so he never got there and was held as the inbounder for good) - only the
                        //  off-ball / idle classes the game gives when it moves your control away (31 idle, 33 / 34 off the ball) become 32
                        if (ctx.r6.u32 == mine.load() && (ctx.r5.u32 == 31 || ctx.r5.u32 == 33 || ctx.r5.u32 == 34))
                        { static int n = 0; if (n++ < 40) Log("[match] you keep control (class %u -> 32)\n", ctx.r5.u32); ctx.r5.u64 = 32; }   // (46/47: the inbound pass itself)
                        else if (ctx.r6.u32 != mine.load() && ctx.r5.u32 == 32)
                        {
                            static int n = 0; if (n++ < 40) Log("[match] player %08X (id %u) was to become you - stays AI (class 33) (called from %08X, table %08X)\n", ctx.r6.u32, cid, (uint32_t)ctx.lr, ctx.r3.u32); ctx.r5.u64 = 33;
                            // v321 (12 Dec 2026): in the demo game under free roam he has the BALL when this happens, and with 33 (off the
                            // ball) he walked to you and stood holding it - the game stopped. Read from the other team: their ball handler
                            // gets class 61. So does yours here.
                            if (NbashRoamActive() && NbashRoamPlayTest()) { ctx.r5.u64 = 61; static int m = 0; if (m++ < 6) Log("[demo] your team's ball handler %u plays on by himself (class 61)\n", cid); }
                            // (6 Dec 2026: the class alone left your stick driving nobody - the controller follows its own "controlled player"
                            //  pointer) - in his team's object and the player itself every field pointing at him is pointed at your baller
                            uint32_t tm = R32(ctx.r6.u32 + kTeam), me2 = mine.load();
                            // one level deeper too: objects the team points to (a controller / user object holding "his" player)
                            if (Guest(tm) && Guest(me2) && R32(me2 + kTeam) == tm)
                                for (uint32_t po = 0; po < 0x400; po += 4)
                                {
                                    uint32_t obj = R32(tm + po); if (!Guest(obj) || obj == ctx.r6.u32 || obj == me2 || R32(obj + kTeam) == tm) continue;   // (not a player)
                                    for (uint32_t o = 0; o < 0x200; o += 4)
                                        if (R32(obj + o) == ctx.r6.u32 && [&] {
                                                for (int k = -2; k <= 2; k++) { if (!k) continue; uint32_t q = R32(obj + o + 4 * k); if (Guest(q) && q != ctx.r6.u32 && R32(q + kTeam) == tm) return false; }
                                                return true; }())
                                        { static int m = 0; if (m++ < 30) Log("[match] team %08X +%X -> %08X +%X pointed at %08X - now at your baller %08X\n", tm, po, obj, o, ctx.r6.u32, me2); W32(obj + o, me2); }
                                }
                            if (Guest(tm) && Guest(me2) && R32(me2 + kTeam) == tm)
                                for (uint32_t o = 4; o < 0x800; o += 4)
                                    if (R32(tm + o) == ctx.r6.u32 && [&] {   // (not a roster slot: no team mate in the fields next to it)
                                            for (int k = -2; k <= 2; k++) { if (!k) continue; uint32_t q = R32(tm + o + 4 * k); if (Guest(q) && q != ctx.r6.u32 && R32(q + kTeam) == tm) return false; }
                                            return true; }()) { static int m = 0; if (m++ < 30) Log("[match] team %08X +%X pointed at %08X - now at your baller %08X\n", tm, o, ctx.r6.u32, me2); W32(tm + o, me2); }
                        }
                    }
                }
            }
            if (g_storyTestLaunched.load() && ctx.r6.u32 == g_storyControl.load() && ctx.r4.u32 == 2 && ctx.r5.u32 != 32)
            { static int n = 0; if (n++ < 20) Log("[story] kept player %08X on class 32 (game wanted %u)\n", ctx.r6.u32, ctx.r5.u32); ctx.r5.u64 = 32; }
            extern std::atomic<bool> g_storySession;
            if (g_storyTestLaunched.load() || g_storySession.load()) { static int n = 0; if (n < 3000 && g_storyTestLaunched.load()) { n++; Log("[story] behaviour layer %u class %u player %08X\n", ctx.r4.u32, ctx.r5.u32, ctx.r6.u32); }
                if (Guest(ctx.r6.u32)) { std::lock_guard lk(g_storyMx); bool have = false; for (auto& q : g_storyPl) if (q.pl == ctx.r6.u32) { have = true; q.cls[ctx.r4.u32 & 7] = ctx.r5.u32; q.table = ctx.r3.u32; }
                    if (!have && g_storyPl.size() < 16) { StoryPl q{ ctx.r6.u32 }; q.cls[ctx.r4.u32 & 7] = ctx.r5.u32; q.table = ctx.r3.u32; g_storyPl.push_back(q); } } }
        }
        if (NbashBlockMode() && NbashBlockLaunched() && Guest(ctx.r6.u32))
        {
            {   // 5 Dec 2026, research: every behaviour class's real name, from the C++ type info of its object (table *(0x82721848),
                // entry class+1; vtable[-1] = complete object locator, +12 = type descriptor, name at +8) - logged once
                static bool dumped = false;
                if (!dumped)
                {
                    dumped = true; uint32_t tb = R32(0x82721848);
                    for (uint32_t id = 0; id < 220 && Guest(tb); id++)
                    {
                        uint32_t o = R32(tb + (id + 1) * 4); if (!Guest(o)) continue;
                        uint32_t vt = R32(o), col = (vt >= 0x82000000 && vt < 0x83000000) ? R32(vt - 4) : 0, td = (col >= 0x82000000 && col < 0x83000000) ? R32(col + 12) : 0;
                        char nm[96] = {}; if (td >= 0x82000000 && td < 0x83000000) for (int k = 0; k < 95 && base[td + 8 + k]; k++) nm[k] = (char)base[td + 8 + k];
                        Log("[behaviours] %3u: obj %08X vtable %08X id %u  %s | %08X %08X %08X %08X %08X %08X %08X %08X\n", id, o, vt, R32(o + 4), nm,
                            R32(vt), R32(vt + 4), R32(vt + 8), R32(vt + 12), R32(vt + 16), R32(vt + 20), R32(vt + 24), R32(vt + 28));
                    }
                }
            }
            static int n = 0; if (n < 1500) { n++; Log("[block] behaviour layer %u class %u player %08X%s\n", ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r6.u32 == g_user.load() ? " (user)" : ""); }
            // 5 Dec 2026: the challengers (the other five on The Block) must not join the practice line-up: on the main layer (7) they get
            // 118 first, then the practice classes 119 / 124 that line them up on the baseline and ignore walk orders - they keep 118.
            // NBASH_BLOCK_KEEPCLASS=0 turns this off.
            {
                static const bool keep = !(getenv("NBASH_BLOCK_KEEPCLASS") && *getenv("NBASH_BLOCK_KEEPCLASS") == '0');
                // the user is the one the game gives the controller class (layer 2, class 32) - set before layer 7, so he is known here
                // (5 Dec: in the game's own Practice the user starts WITHOUT the ball and gets 124 like the others)
                // the user: class 32 on layer 2 (matches), or the player whose character is the story baller (the game's own Practice,
                // where the user starts as a normal player), or else the first player the game set up
                static std::atomic<uint32_t> userPl{0}, firstPl{0};
                if (!firstPl.load() && Guest(ctx.r6.u32)) firstPl = ctx.r6.u32;
                if (ctx.r4.u32 == 2 && ctx.r5.u32 == 32) userPl = ctx.r6.u32;
                if (Guest(ctx.r6.u32)) { int NbashBlockBaller(); uint32_t ch = R32(ctx.r6.u32 + 0x119B0); int b = NbashBlockBaller();
                    if (b > 0 && Guest(ch) && (int)R32(ch + 0x68) == b) userPl = ctx.r6.u32; }
                if (!userPl.load()) userPl = firstPl.load();
                if (keep && ctx.r4.u32 == 7 && (ctx.r5.u32 == 119 || ctx.r5.u32 == 124) && ctx.r6.u32 != g_user.load() && ctx.r6.u32 != userPl.load())
                {
                    // the practice court is still a practice court: note it before the class is changed (the camera / The Block
                    // switch on from seeing 124 - 5 Dec: without this The Block never started and the practice help box came back)
                    if (ctx.r5.u32 == 124 && !g_practice.exchange(true)) Log("[drivecam] practice mode: the camera keeps facing the rim (no flip)\n");
                    // the story's ballers get a behaviour from the game's own "move to" family instead (its Enter issues a walk order,
                    // which the sub_820EDBE8 hook sends to his crew's spot), so the game itself walks him there. NBASH_BLOCK_MOVECLASS
                    // picks the class (default 103; 118 = stand where the game put him).
                    static int n = 0; if (n++ < 10) Log("[theblock] player %08X: practice class %u -> 118 (no practice line-up)\n", ctx.r6.u32, ctx.r5.u32); ctx.r5.u64 = 118;
                }
            }
            // 5 Dec 2026: movement is layer 4 (the "move to" family: 88 = its base / standing, 92 98 103 105 issue a walk order on Enter).
            // The story's ballers get 103 there instead of 88: its walk order is sent to his crew's home spot by the sub_820EDBE8 hook and
            // the game walks him. NBASH_BLOCK_MOVECLASS picks the class (0 = leave 88).
            {
                static const uint32_t mv = [] { const char* e = getenv("NBASH_BLOCK_MOVECLASS"); return e && *e ? uint32_t(atoi(e)) : 0u; }();      // 5 Dec: default off - they are placed now, and 103 left them walking in place
                static uint32_t firstSeen = 0; if (ctx.r4.u32 == 4 && !firstSeen) firstSeen = ctx.r6.u32;     // the user's player is set up first
                if (mv && ctx.r4.u32 == 4 && ctx.r5.u32 == 88 && ctx.r6.u32 != g_user.load() && ctx.r6.u32 != firstSeen)
                { static int n = 0; if (n++ < 12) Log("[theblock] player %08X: movement class 88 -> %u (walks to his spot)\n", ctx.r6.u32, mv); ctx.r5.u64 = mv; }
            }
            static const bool noBall = getenv("NBASH_BLOCK_NOBALL") && *getenv("NBASH_BLOCK_NOBALL") == '1';
            if (noBall && ctx.r4.u32 == 7 && ctx.r5.u32 == 125) { ctx.r5.u64 = 124; Log("[block] carrier class 125 -> 124\n"); }
            // The Block: every other player is taken out of the scene with the game's own HidePlayer (sub_821833A8 = sub_82198B00(manager,
            // player) + sub_821896D0(player, 1)), in the game-logic thread.  Not before his manager (*(*(player+16)+12)) exists: at set-up
            // it is still 0 and the list walk then never ends (4 Dec trace).  Pending players are retried on every behaviour call.
            if (!NbashRoamActive()) BlockHidePending(ctx, base, ctx.r6.u32);
        }
    }
    if (Any() && ctx.r4.u32 == 2 && ctx.r5.u32 == 32 && Guest(ctx.r6.u32))
    {
        if (g_user.exchange(ctx.r6.u32) != ctx.r6.u32 && g_logged < 300) { Log("[drivecam] user player = %08X\n", ctx.r6.u32); g_logged++; }
        g_userSeen = NbashMs();
    }
    if (Any() && ctx.r4.u32 == 2 && Guest(ctx.r6.u32))
    {
        if (ctx.r5.u32 == 46) { if (g_inbounder.exchange(ctx.r6.u32) != ctx.r6.u32 && g_logged < 300) { Log("[drivecam] inbounder = %08X\n", ctx.r6.u32); g_logged++; } }
        else if (g_inbounder.load() == ctx.r6.u32) g_inbounder = 0;
    }
    if (Any() && Guest(ctx.r6.u32))
    {
        uint32_t pl = ctx.r6.u32, id = ctx.r5.u32;
        if (ctx.r4.u32 == 7)
        {
            if (id == 124 || id == 125) { if (!g_practice.exchange(true)) Log("[drivecam] practice mode: the camera keeps facing the rim (no flip)\n"); }
            else if (id == 123) { if (g_practice.exchange(false)) Log("[drivecam] practice mode ended (inbound play)\n"); }   // practice players also get the normal offense / defense / carrier ids, only an inbound means a real game
            if (id == 121 || id == 125) { g_carrier = pl; g_carrierLost = 0; g_receiver = 0; }
            else if (g_carrier.load() == pl && !g_carrierLost.load()) g_carrierLost = NbashMs();
        }
        else if (ctx.r4.u32 == 2 && (id == 45 || id == 47)) { g_receiver = pl; g_receiverAt = NbashMs(); }
        Register(pl);
        // cAssignPickupBall 43, cAssignPickupDeadBall 44, cActionDiveForBall 72, cActionStealAttacker 79, cMoveToBall 97, cMoveToPickUpBall 110
        if (id == 44) { g_dead = pl; g_deadAt = NbashMs(); }
        if (ctx.r4.u32 == 2 && id == 46) g_dead = 0;
        if (ctx.r4.u32 == 2 && (id == 46 || id == 47 || id == 48) && g_practice.exchange(false)) Log("[drivecam] practice mode ended (inbound)\n");
        if (id == 43 || id == 44 || id == 72 || id == 79 || id == 97 || id == 110) { g_chaser = pl; g_chaserAt = NbashMs(); }
    }
    __imp__sub_820F6F48(ctx, base);
}

// 6 Dec 2026 (user: it still switches me to whoever has the ball) - the game's control switch is sub_82272348(controller, character):
// the controller object (+0 its port, +4 the character it drives) moves to the new player's character object (player +0x119B0): the
// old one gets +680 = 0, +684 = -1, the new one +680 = 1, +684 = port, +5796 = port. A pass, a steal or a defensive switch calls it.
// In a story match every switch goes to your created baller instead, so you play ONE player all game (2K MyPLAYER style).
// nbash_oneplayer_off / NBASH_ONEPLAYER=0 turn it off.
bool NbashStoryMatchActive();
static std::atomic<uint32_t> g_ctrlObj{0};
// v324 (12 Dec 2026, for recording a background game): file "nbash_cpumatch" - in a story match EVERY player is the computer's (no pad
// number on anybody, control switches skipped), so a whole match plays itself; the ghost recorder takes it down for the background game.
bool CpuMatchOn()
{
    static uint64_t chk = 0; static bool on = false;
    if (NbashMs() - chk > 1000) { chk = NbashMs(); on = GetFileAttributesA("nbash_cpumatch") != INVALID_FILE_ATTRIBUTES; }
    return on && NbashStoryMatchActive();
}
static void CpuMatchSweep()
{
    if (!CpuMatchOn()) return;
    for (auto& a : g_players)
    {
        uint32_t pl = a.load(); if (!Guest(pl)) continue;
        uint32_t ch = R32(pl + kBrain); if (!Guest(ch) || R32(ch + 684) == 0xFFFFFFFFu) continue;
        static int n = 0; if (n++ < 20) Log("[cpumatch] player %u handed to the computer (pad number was %d)\n", R32(ch + 0x68), (int)R32(ch + 684));
        W32(ch + 680, 0); W32(ch + 684, 0xFFFFFFFFu);
    }
}
static bool OnePlayerOn()
{
    static const bool onePlayerEnv = !(getenv("NBASH_ONEPLAYER") && *getenv("NBASH_ONEPLAYER") == '0');
    static uint64_t chk = 0; static bool off = false;
    if (NbashMs() - chk > 1000) { chk = NbashMs(); off = GetFileAttributesA("nbash_oneplayer_off") != INVALID_FILE_ATTRIBUTES; }
    return onePlayerEnv && !off && !CpuMatchOn() && NbashStoryMatchActive() && !NbashRoamActive();
}
extern "C" PPC_FUNC(__imp__sub_82272348);
PPC_FUNC(sub_82272348)
{
    uint32_t ctl = ctx.r3.u32, want = ctx.r4.u32;
    if (Guest(ctl)) g_ctrlObj = ctl;
    uint32_t mine = g_myBaller.load(), myCh = Guest(mine) ? R32(mine + kBrain) : 0;
    if (CpuMatchOn()) { static int n = 0; if (n++ < 10) Log("[cpumatch] control switch skipped\n"); return; }
    if (OnePlayerOn() && Guest(want) && Guest(myCh) && want != myCh)
    {
        static int n = 0; if (n++ < 40) Log("[match] control switch to character %08X (lr %08X) -> your baller's %08X\n", want, (uint32_t)ctx.lr, myCh);
        ctx.r4.u64 = myCh;
    }
    __imp__sub_82272348(ctx, base);
}
// (and when control is already on a team mate - the match began that way - the switch is made once, the game's own way)
static void PinControlToMine(PPCContext& ctx, uint8_t* base)
{
    // (v306, 11 Dec: the game vanished without a crash report going back to the hub after a WON match. The switch call below can come
    //  back into here - through the class hand-out it triggers - and when the switch does not take (the match is over, the players are
    //  being put away) that went round for ever until the stack ran out.) Never re-entered, and at most twice a second.
    static thread_local bool inside = false; if (inside) return;
    struct In { bool& b; In(bool& x) : b(x) { b = true; } ~In() { b = false; } } in(inside);
    if (!OnePlayerOn()) return;
    uint32_t mine = g_myBaller.load(); if (!Guest(mine)) return;
    uint32_t myCh = R32(mine + kBrain), ctl = g_ctrlObj.load(); if (!Guest(myCh)) return;
    if (!Guest(ctl))
    {   // (v289: in story matches the switch function is not what moves control - tested, it is never called) - the port number itself
        // (character +684, -1 = AI) is taken from any team mate holding it and put on your baller (v285 did this and the match ran:
        // the inbounder passed in by himself)
        uint32_t myTeam = R32(mine + kTeam);
        for (auto& a : g_players)
        {
            uint32_t pl = a.load(); if (!Guest(pl) || pl == mine || R32(pl + kTeam) != myTeam) continue;
            uint32_t ch = R32(pl + kBrain); if (!Guest(ch)) continue;
            int32_t port = int32_t(R32(ch + 684)); if (port == -1) continue;
            W32(myCh + 680, 1); W32(myCh + 684, uint32_t(port)); W32(myCh + 5796, uint32_t(port));
            W32(ch + 680, 0); W32(ch + 684, 0xFFFFFFFFu);
            static int n = 0; if (n++ < 40) Log("[match] controller %d was on team mate %08X - back on your baller %08X\n", port, pl, mine);
        }
        return;
    }
    uint32_t cur = R32(ctl + 4); if (!Guest(cur) || cur == myCh) return;
    bool mate = false; uint32_t myTeam = R32(mine + kTeam);
    for (auto& a : g_players) { uint32_t pl = a.load(); if (Guest(pl) && R32(pl + kBrain) == cur && R32(pl + kTeam) == myTeam) mate = true; }
    if (!mate) return;
    { uint32_t idMine = R32(myCh + 0x68); if (idMine < 900 || idMine >= 1000) return; }          // (your player's record is gone: the match is being taken down)
    static uint64_t lastTry = 0; if (NbashMs() - lastTry < 500) return; lastTry = NbashMs();
    static int n = 0; if (n++ < 20) Log("[match] controller %08X was on team mate character %08X - moved to your baller's %08X\n", ctl, cur, myCh);
    PPCContext saved = ctx; ctx.r3.u64 = ctl; ctx.r4.u64 = myCh; __imp__sub_82272348(ctx, base); ctx = saved;
}
extern "C" PPC_FUNC(__imp__sub_821236A0);
PPC_FUNC(sub_821236A0) { PinControlToMine(ctx, base); __imp__sub_821236A0(ctx, base); }

// ---------------------------------------------------------------- camera
extern "C" PPC_FUNC(__imp__sub_82164D20);
PPC_FUNC(sub_82164D20)
{
    uint32_t out = ctx.r7.u32, camSelf = ctx.r3.u32, camIface = ctx.r4.u32;
    PinControlToMine(ctx, base);
    __imp__sub_82164D20(ctx, base);
    if (!CamMode() || !Guest(out)) return;
    uint32_t u = g_user.load();
    if (!Guest(u)) return;
    float ux, uy, uz;
    if (!CourtPos(ctx, base, u, ux, uy, uz)) return;
    const float meX = ux, meZ = uz;   // the user himself (free roam: the camera always follows him, never the ball)
    g_matchCamAt = NbashMs();         // a match world with you in it is on screen (blockmode.cpp: the hold into a story match ends)
    { extern bool NbashBlockMode(); extern bool NbashBlockLaunched(); void NbashBlockTick(float, float);
      if (NbashBlockMode() && NbashBlockLaunched() && (g_practice.load() || NbashRoamActive()))
      {
          NbashBlockTick(ux, uz);
          extern void NbashBlockHideHelp(PPCContext& ctx, uint8_t* base); NbashBlockHideHelp(ctx, base);   // the practice help box
          extern void NbashBlockPromptTest(PPCContext& ctx, uint8_t* base); NbashBlockPromptTest(ctx, base);
          // the people of the block: anyone more than 0.8 m from his station gets the walk order again (every 0.7 s)
          extern void NbashBlockWalkPeople(PPCContext& ctx, uint8_t* base, uint32_t me); NbashBlockWalkPeople(ctx, base, u);
      } }
    TrackPossession(ux);
    {   // 16 Nov: ball + nearest opponent for the controller layout (input.cpp)
        uint32_t car = g_carrier.load(); g_userHasBall = (car == u && !g_carrierLost.load()) ? 1 : 0;
        float mn = -1.0f; uint32_t myTeam = R32(u + kTeam);
        for (auto& a : g_players) { uint32_t pl = a.load(); float qx, qy, qz; if (pl != u && Guest(pl) && R32(pl + kTeam) != myTeam && CourtPos(ctx, base, pl, qx, qy, qz)) { float d = std::hypot(qx - ux, qz - uz); if (mn < 0 || d < mn) mn = d; } }
        g_oppDist = mn; g_oppAt = NbashMs();
    }

    float ex = RF(out), ey = RF(out + 4), ez = RF(out + 8), vx = RF(out + 16), vy = RF(out + 20), vz = RF(out + 24);
    uint64_t now = NbashMs();
    RelayWatch(ctx, base, now);
    static uint64_t lastLog = 0;
    if (g_logged < 300 && now - lastLog > 2500)
    {
        lastLog = now; g_logged++;
        Log("[drivecam] t=%llu game eye (%.2f %.2f %.2f) v2 (%.2f %.2f %.2f) s32..48 %.2f %.2f %.2f %.2f %.2f | user %08X pos (%.2f %.2f %.2f) defense %d attack %+d yaw %.2f\n",
            (unsigned long long)now, ex, ey, ez, vx, vy, vz, RF(out + 32), RF(out + 36), RF(out + 40), RF(out + 44), RF(out + 48), u, ux, uy, uz, NbashHumanOnDefense(), AttackSign(), g_yaw);
    }
    if (CamMode() != 2) return;
    int camOpt = NbashCamGet();
    static int lastOpt = -1; bool optChanged = camOpt != lastOpt; lastOpt = camOpt;

    static const float BACK0 = Env("NBASH_DC_BACK", 9.0f), HT0 = Env("NBASH_DC_HT", 4.0f), AHEAD0 = Env("NBASH_DC_AHEAD", 4.0f), LOOKH0 = Env("NBASH_DC_LOOKH", 1.2f);
    const float BACK = camOpt == 1 ? 11.5f : camOpt == 2 ? 7.0f : BACK0, HT = camOpt == 1 ? 6.5f : camOpt == 2 ? 3.2f : HT0;
    const float AHEAD = camOpt == 1 ? 3.0f : AHEAD0, LOOKH = camOpt == 1 ? 1.0f : LOOKH0;
    static const float TURN = Env("NBASH_DC_TURN", 1.0f);     // seconds for the half-circle when possession changes
    static const float FOLLOW = Env("NBASH_DC_FOLLOW", 3.0f); // how quickly the camera catches up with the followed player (1/s)
    // direction the camera looks along the court: towards the hoop the offence attacks.  The engine's offence/defence
    // signal flickers around rebounds and loose balls, so a change only counts once it has lasted 0.45 s.
    int def = NbashHumanOnDefense();
    static int stable = -1, pending = -1; static uint64_t pendingSince = 0;
    if (def >= 0 && !Guest(g_carrier.load()))
    {
        if (stable < 0) stable = def;
        if (def != stable) { if (pending != def) { pending = def; pendingSince = now; } else if (now - pendingSince > 450) { stable = def; pending = -1; } }
        else pending = -1;
    }
    // who to follow: the player with the ball; while a pass is in the air, the player it is going to (the eased follow makes
    // the camera travel with the ball); the user's own player only when nobody is known to have it
    bool loose = false, teamKnown = true; uint32_t follow = 0;
    bool shot = false;   // the ball has left the carrier and nobody is receiving a pass: a shot, lay-up or dunk
    {
        uint32_t f = g_carrier.load(), rcv = g_receiver.load(); uint64_t lost = g_carrierLost.load();
        bool pass = lost && Guest(rcv) && now - g_receiverAt.load() < 2500 && g_receiverAt.load() + 400 >= lost;
        if (pass) f = rcv;
        loose = lost && !pass;
        uint32_t ch = g_chaser.load(); uint64_t chAt = g_chaserAt.load();
        bool chase = loose && Guest(ch) && chAt + 300 >= lost && now - chAt < 3500;
        if (chase) { f = ch; teamKnown = false; }
        shot = loose && !chase && now - lost < 3000;
        follow = f;
        float fx, fy, fz;
        if (Guest(f) && CourtPos(ctx, base, f, fx, fy, fz))
        {
            ux = fx; uz = fz;
            int d2 = (R32(f + kTeam) == R32(u + kTeam)) ? 0 : 1;      // ball with the user's team = offence
            if (!teamKnown) d2 = stable < 0 ? d2 : stable;            // nobody has the ball yet: the camera keeps its direction
            if (stable < 0) stable = d2;
            static int pend2 = -1; static uint64_t since2 = 0;
            if (d2 != stable) { if (pend2 != d2) { pend2 = d2; since2 = now; } else if (now - since2 > 300) { stable = d2; pend2 = -1; } } else pend2 = -1;
        }
    }
    // the ball: the game's own camera asks its subject interface (r4; virtual +8: (out, this, subject, kind)) for three
    // vectors each frame (kinds 15, 16, 17).  Which of them is the ball, and whether it is in court or world coordinates,
    // is worked out while playing: the ball is always with the carrier while somebody has it, and away from everybody
    // at some point of a pass or a shot.
    float ballUp = 0;
    static float ballX = 0, ballY = 0, ballZ = 0; static bool ballOk = false;
    static uint64_t scoredAt = 0; static float scoreSide = 0; static bool scoreInbSeen = false;
    {
        static uint32_t scr = 0; if (!scr) scr = AllocSystem(64, 16);
        struct Cand { int nr = 0, tot = 0; float away = 0; };
        static Cand cand[3][2]; static int bk = -1, bm = -1;
        float v[3][2][3] = {}; bool ok[3][2] = {};
        uint32_t subj = Guest(camSelf) ? R32(camSelf + 0x125D0) : 0, vt = Guest(camIface) ? R32(camIface) : 0, fn = Guest(vt) ? R32(vt + 8) : 0;
        uint32_t court = CourtOf(u);
        if (fn >= 0x82000000 && fn < 0x82600000)
            for (int k = 0; k < 3; k++)
            {
                memset(g_base + scr, 0, 32);
                PPCContext saved = ctx;
                ctx.r3.u64 = scr; ctx.r4.u64 = camIface; ctx.r5.u64 = subj; ctx.r6.u64 = 15 + k;
                PPC_CALL_INDIRECT_FUNC(fn);
                uint32_t r = ctx.r3.u32; ctx = saved;
                if (!Guest(r)) r = scr;
                float x = RF(r), y = RF(r + 4), z = RF(r + 8);
                if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) continue;
                v[k][0][0] = x; v[k][0][1] = y; v[k][0][2] = z; ok[k][0] = std::fabs(x) < 30 && std::fabs(z) < 25 && y > -1 && y < 12;
                float cx2 = x, cy2 = y, cz2 = z;
                if (Convert(ctx, base, court, true, cx2, cy2, cz2)) { v[k][1][0] = cx2; v[k][1][1] = cy2; v[k][1][2] = cz2; ok[k][1] = std::fabs(cx2) < 30 && std::fabs(cz2) < 25 && cy2 > -1 && cy2 < 12; }
            }
        uint32_t car = g_carrier.load(); uint64_t lost = g_carrierLost.load(); float px, py, pz;
        if (bk < 0)
        {
            if (Guest(car) && !lost && CourtPos(ctx, base, car, px, py, pz))
            {
                for (int k = 0; k < 3; k++) for (int m = 0; m < 2; m++)
                { Cand& c = cand[k][m]; c.tot++; if (ok[k][m] && std::hypot(v[k][m][0] - px, v[k][m][2] - pz) < 1.6f) c.nr++; }
            }
            else if (lost && now - lost < 2500)
            {
                for (int k = 0; k < 3; k++) for (int m = 0; m < 2; m++)
                {
                    if (!ok[k][m]) continue;
                    float mn = 99;
                    for (auto& a : g_players) { uint32_t pl = a.load(); if (Guest(pl) && CourtPos(ctx, base, pl, px, py, pz)) { float d = std::hypot(v[k][m][0] - px, v[k][m][2] - pz); if (d < mn) mn = d; } }
                    if (mn < 90 && mn > cand[k][m].away) cand[k][m].away = mn;
                }
            }
            for (int k = 0; k < 3 && bk < 0; k++) for (int m = 0; m < 2; m++)
            {
                Cand& c = cand[k][m];
                if (c.tot >= 60 && c.nr > c.tot * 0.9f && c.away > 2.0f)
                { bk = k; bm = m; Log("[drivecam] BALL found: subject vector kind %d in %s coordinates (with the carrier %d of %d frames, up to %.1f m from every player when loose)\n", 15 + k, m ? "world" : "court", c.nr, c.tot, c.away); break; }
            }
        }
        {   // 13 Nov 06:00: FLIGHT LOG - after every shoot press by the ball handler: the real in-game height of his hips (subject vector 15) and of the ball (16),
            // every frame for 1.9 s.  No pictures, no cost; this is what the clips are checked against (take-off, top, landing, when the ball comes up).
            static uint64_t cur = 0, seen = 0; static int n = 0, flights = 0; static char buf[2000]; static int len = 0; static float x0 = 0, z0 = 0; static uint32_t hh = 0;
            uint64_t pr = NbashShotPressMs();
            if (pr && pr != seen && now >= pr && now - pr < 250) { seen = pr; if (flights < 120 && Guest(car) && !lost && car == u) { cur = pr; n = 0; len = 0; flights++; x0 = v[0][0][0]; z0 = v[0][0][2]; hh = NbashShotHolderHash(); Log("[flight] %d: shoot press at t=%llu, character %08X (0 = an original player); columns = ms after the press : hip height / ball height / hips x / hips z from the start (m); he stood at %.2f %.2f\n", flights, (unsigned long long)pr, hh, x0, z0); } }
            if (cur)
            {
                if (now - cur <= 1900 && n < 130) { n++; len += snprintf(buf + len, sizeof buf - size_t(len), " %d:%.3f/%.2f/%.3f/%.3f", int(now - cur), v[0][0][1], v[1][0][1], v[0][0][0] - x0, v[0][0][2] - z0); }
                if (len > 1700 || now - cur > 1900 || n >= 130) { if (len) Log("[flight] %d:%s\n", flights, buf); len = 0; buf[0] = 0; }
                if (now - cur > 1900 || n >= 130) { Log("[flight] %d: end (button held %u ms)\n", flights, NbashShotHoldMs()); cur = 0; }
            }
        {   // 14 Nov: TRICK LOG - after every right-stick dribble gesture of the ball handler: hip height / ball height / hips x,z every frame for 1.3 s.
            // Compared offline with the game's trick clips (cloud drib/tricklib.json) this tells WHICH clip the gesture played.
            static uint64_t tcur = 0, tseen = 0; static int tn = 0, tricks = 0; static char tb[2000]; static int tl = 0; static float tx0 = 0, tz0 = 0;
            uint64_t pr = g_trickMs.load();
            if (pr && pr != tseen && now >= pr && now - pr < 250) { tseen = pr; if (tricks < 150 && Guest(car) && !lost && car == u) { tcur = pr; tn = 0; tl = 0; tricks++; tx0 = v[0][0][0]; tz0 = v[0][0][2]; Log("[trick] %d: %s at t=%llu, character %08X; columns = ms after : hip height / ball height / ball x / ball z from his start / hips x / hips z (m)\n", tricks, g_trickName, (unsigned long long)pr, NbashShotHolderHash()); } }
            { extern void NbashSignalTrace(int); static uint64_t sg = 0; if (tcur) sg = tcur; NbashSignalTrace(sg && now - sg <= 1600 ? int(now - sg) : -1); }
            { extern void NbashBallPinOverride(int, bool); uint64_t tm = g_trickMs.load(); bool sgn = !strncmp(g_trickName, "signature", 9); NbashBallPinOverride(tm && now >= tm && now - tm <= 1700 ? int(now - tm) : -1, sgn); }
            if (tcur)
            {
                if (now - tcur <= 1700 && tn < 110) { tn++; tl += snprintf(tb + tl, sizeof tb - size_t(tl), " %d:%.3f/%.2f/%.2f/%.2f/%.2f/%.2f", int(now - tcur), v[0][0][1], v[1][0][1], v[1][0][0] - tx0, v[1][0][2] - tz0, v[0][0][0] - tx0, v[0][0][2] - tz0); }
                if (tl > 1700 || now - tcur > 1700 || tn >= 110) { if (tl) Log("[trick] %d:%s\n", tricks, tb); tl = 0; tb[0] = 0; }
                if (now - tcur > 1700 || tn >= 110) tcur = 0;
            }
        }
        }
        static uint64_t lastB = 0;
        if (now - lastB > 2500 && g_logged < 300)
        {
            lastB = now;
            Log("[drivecam] subject %08X kinds 15/16/17: (%.2f %.2f %.2f) (%.2f %.2f %.2f) (%.2f %.2f %.2f) | follow point (%.2f %.2f) carrier %08X lost %d | near/tot/away court %d/%d/%.1f %d/%d/%.1f %d/%d/%.1f world %d/%d/%.1f %d/%d/%.1f %d/%d/%.1f\n",
                subj, v[0][0][0], v[0][0][1], v[0][0][2], v[1][0][0], v[1][0][1], v[1][0][2], v[2][0][0], v[2][0][1], v[2][0][2], ux, uz, car, lost ? 1 : 0,
                cand[0][0].nr, cand[0][0].tot, cand[0][0].away, cand[1][0].nr, cand[1][0].tot, cand[1][0].away, cand[2][0].nr, cand[2][0].tot, cand[2][0].away,
                cand[0][1].nr, cand[0][1].tot, cand[0][1].away, cand[1][1].nr, cand[1][1].tot, cand[1][1].away, cand[2][1].nr, cand[2][1].tot, cand[2][1].away);
        }
        // once the ball is known: whenever nobody holds it (pass, shot, lay-up, dunk, steal, loose ball) the camera follows the ball itself
        // a made basket: the loose ball drops through the ring (court x = +-10.2 .. 10.5, z = 0, 3.05 m high)
        {
            bool okb = bk >= 0 && ok[bk][bm];
            float bx = okb ? v[bk][bm][0] : 0, by = okb ? v[bk][bm][1] : 0, bz = okb ? v[bk][bm][2] : 0;
            if (okb && ballOk && lost && std::fabs(bz) < 0.32f && std::fabs(std::fabs(bx) - 10.3f) < 0.4f && by < ballY && ballY >= 2.75f && by < 2.95f && by > 2.0f && now - scoredAt > 3000)
            {
                if (!g_practice.load()) { scoredAt = now; scoreSide = bx > 0 ? 1.0f : -1.0f; scoreInbSeen = false; }   // practice: no behind-the-baseline view after a made shot
                { void NbashBlockMade(float); NbashBlockMade(bx); scoredAt = g_practice.load() ? now - 2000 : scoredAt; }   // The Block drills count makes (1 s apart)
                if (g_logged < 300)
                {
                    g_logged++; char line[400]; int n = snprintf(line, sizeof line, "[drivecam] BASKET at court x %.1f; players (distance to the ball):", bx);
                    for (auto& a : g_players) { uint32_t pl = a.load(); float qx, qy, qz; if (Guest(pl) && CourtPos(ctx, base, pl, qx, qy, qz)) n += snprintf(line + n, sizeof line - n, " %08X%s %.1f", pl, R32(pl + kTeam) == R32(u + kTeam) ? "u" : "c", std::hypot(qx - bx, qz - bz)); }
                    Log("%s\n", line);
                }
            }
            ballOk = okb; if (okb) { ballX = bx; ballY = by; ballZ = bz; }
        }
        static float upS = 0;
        bool useBall = bk >= 0 && ok[bk][bm] && lost;
        if (useBall)
        {
            ux = v[bk][bm][0]; uz = v[bk][bm][2]; shot = false;
            if (uz > 8.5f) uz = 8.5f; if (uz < -8.5f) uz = -8.5f; if (ux > 13.0f) ux = 13.0f; if (ux < -13.0f) ux = -13.0f;
        }
        float wantUp = useBall ? (v[bk][bm][1] - 1.5f) * 0.55f : 0.0f; if (wantUp < 0) wantUp = 0; if (wantUp > 1.8f) wantUp = 1.8f;
        upS += (wantUp - upS) * 0.08f; ballUp = upS;
    }
    float target = (((stable == 1) ? -AttackSign() : AttackSign()) > 0) ? 0.0f : 3.14159265f;
    {   // practice mode only: no flip - always look at the rim on the half of the court that is being used
        static int rim = 0; static uint64_t otherSince = 0;
        if (!g_practice.load()) rim = 0;
        else
        {
            int side = ux > 0.5f ? 1 : ux < -0.5f ? -1 : 0; uint64_t t = NbashMs();
            if (!rim) rim = side ? side : 1;
            if (side == -rim && std::fabs(ux) > 3.0f) { if (!otherSince) otherSince = t; else if (t - otherSince > 4000) { rim = side; otherSince = 0; } }   // play really moved to the other basket
            else otherSince = 0;
            target = rim > 0 ? 0.0f : 3.14159265f;
        }
    }
    const float playTarget = target;   // (story match: the end the play goes toward, before the inbound view changes it)
    // shot / lay-up / dunk: the camera keeps its distance (no zoom) and just travels with the ball to the hoop
    float lookUp = 0;
    {
        static float shotW = 0;
        float hx = std::cos(target) * 10.2f;
        bool on = shot && std::fabs(hx - ux) < 9.5f;
        float dt0 = 0.016f; shotW += ((on ? 1.0f : 0.0f) - shotW) * (1.0f - std::exp(-(on ? 2.5f : 5.0f) * dt0));
        ux += (hx - ux) * 0.8f * shotW; uz += (0.0f - uz) * 0.8f * shotW; lookUp = 1.3f * shotW;
    }
    // inbound: a view from the corner behind the baseline, so the inbounder and the court he passes into are both in the picture
    uint32_t inb = g_inbounder.load(); float ix, iy, iz; bool inbView = false;
    if (!g_practice.load() && Guest(inb) && CourtPos(ctx, base, inb, ix, iy, iz) && std::fabs(ix) > 6.0f)
    {
        ux = ix; uz = iz; target = ix < 0 ? 0.0f : 3.14159265f; inbView = true;
        // a team inbounds behind the baseline it defends, so this settles which way each team attacks
        if (std::fabs(ix) > 9.5f)
        {
            int a = ((R32(inb + kTeam) == R32(u + kTeam)) == (ix < 0)) ? 6 : -6;
            g_dirLocked = true;
            if (g_votes.exchange(a) != a && g_logged < 300) { Log("[drivecam] attack direction of the user's team = %+d (inbounder %08X at court x %.1f)\n", a > 0 ? 1 : -1, inb, ix); g_logged++; }
        }
    }
    // after a basket the camera already goes behind that baseline while the ball is being fetched: one move instead of two
    bool realInb = inbView;
    // after a made basket the camera sits behind that baseline from the moment the ball is fetched until it is passed in,
    // and looks at whoever has the ball (or at the ball itself while it is loose or thrown to the inbounder)
    bool scoreView = false;
    if (scoredAt)
    {
        if (realInb) scoreInbSeen = true;
        uint32_t car = g_carrier.load(); bool held = Guest(car) && !g_carrierLost.load(); float qx = 0, qy = 0, qz = 0;
        bool heldPos = held && CourtPos(ctx, base, car, qx, qy, qz);
        bool over = g_practice.load() || now - scoredAt > 12000 || (scoreInbSeen && !realInb) || (!scoreInbSeen && now - scoredAt > 2500 && heldPos && qx * scoreSide < 6.0f);
        if (over) { if (g_logged < 300) { Log("[drivecam] basket view ended after %llu ms (%s)\n", (unsigned long long)(now - scoredAt), scoreInbSeen ? "passed in" : "play went on"); g_logged++; } scoredAt = 0; }
        else if (!realInb)
        {
            if (heldPos) { ix = qx; iz = qz; } else if (ballOk) { ix = ballX; iz = ballZ; } else { ix = scoreSide * 10.5f; iz = 0; }
            if (ix * scoreSide < 4.0f) ix = scoreSide * 4.0f;
            ux = ix; uz = iz; target = scoreSide < 0 ? 0.0f : 3.14159265f; inbView = true; scoreView = true;
        }
        else scoreView = true;
    }
    if (!inbView)
    {
        uint32_t dp = g_dead.load();
        if (Guest(dp) && now - g_deadAt.load() < 6000 && CourtPos(ctx, base, dp, ix, iy, iz) && std::fabs(ix) > 7.5f)
        { ux = ix; uz = iz; target = ix < 0 ? 0.0f : 3.14159265f; inbView = true; }
    }
    static uint32_t lastInb = 0; static float lix = 0, liz = 0;
    if (realInb) { lastInb = inb; lix = ix; liz = iz; }
    else if (lastInb) { if (g_logged < 300) { Log("[drivecam] inbound passed in from court x %.1f z %.1f\n", lix, liz); g_logged++; } lastInb = 0; }
    // match start: the inbounder's walk from the side line to the baseline is fast-forwarded (game clock x5) until he stands still there
    if (uint64_t arm = g_ffArm.load())
    {
        static float px = 0, pz = 0; static int still = 0; static bool seen = false; static int frames = 0;
        bool done = now - arm > 5000; frames++;
        if (realInb)
        {
            seen = true;
            float m = std::fabs(ix - px) + std::fabs(iz - pz); px = ix; pz = iz;
            still = (m < 0.01f && std::fabs(ix) > 9.5f) ? still + 1 : 0;
            if (still > 5) done = true;
        }
        else if (seen && !Guest(inb)) done = true;
        if (done) { Log("[drivecam] match-start inbound: fast-forward ended after %llu ms, %d frames (inbounder court x %.1f z %.1f)\n", (unsigned long long)(now - arm), frames, px, pz); g_ffArm = 0; g_nbashFastUntil = 0; seen = false; still = 0; frames = 0; }
        else g_nbashFastUntil = now + 150;
    }
    // match start: the inbounder is PLACED on his spot behind the basket.  His position is searched in the whole game
    // memory as single numbers (world x, world z, court z) while he stands still; once he has taken his first step only the
    // addresses that followed him are kept (constants drop out), and those are set to the spot for half a second.
    if (uint64_t arm = g_tpArm.load())
    {
        static std::vector<uint32_t> LX, LZ, LC; static int phase = 0, pokes = 0, waited = 0; static float x0, z0, c0; static bool fx = false, fz = false;
        bool end = now - arm > 9000;
        float cxw = 0, czw = 0, ccx = 0, ccy = 0, ccz = 0;
        bool have = !end && Guest(inb) && g_tpHave.load();
        if (have) { cxw = RF(inb + kPos); czw = RF(inb + kPos + 8); ccx = cxw; ccy = RF(inb + kPos + 4); ccz = czw; have = Convert(ctx, base, CourtOf(inb), true, ccx, ccy, ccz); }
        if (have)
        {
            float tx = g_tpX, tz = g_tpZ, tcx = tx, tcy = 0, tcz = tz; Convert(ctx, base, CourtOf(inb), true, tcx, tcy, tcz);
            float dist = std::hypot(cxw - tx, czw - tz);
            if (phase == 0)
            {
                LX.clear(); LZ.clear(); LC.clear(); x0 = cxw; z0 = czw; c0 = ccz; fx = fz = false; pokes = 0; waited = 0;
                uint64_t scanned = 0; uint64_t t0 = NbashMs();
#ifdef _WIN32
                for (uint64_t a = 0x90000000ull; a < 0xD0000000ull;)
                {
                    MEMORY_BASIC_INFORMATION mi;
                    if (!VirtualQuery(g_base + a, &mi, sizeof mi)) break;
                    uint64_t e = uint64_t((uint8_t*)mi.BaseAddress + mi.RegionSize - g_base); if (e > 0xD0000000ull) e = 0xD0000000ull;
                    if (mi.State == MEM_COMMIT && (mi.Protect & PAGE_READWRITE) && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && !(a >= 0x82000000ull && a < 0x82800000ull))
                    {
                        scanned += e - a;
                        const uint32_t* w = (const uint32_t*)(g_base + (a & ~3ull)); size_t n = size_t((e - (a & ~3ull)) / 4);
                        for (size_t k = 0; k < n; k++)
                        {
                            uint32_t raw = w[k]; if (!raw) continue;
                            uint32_t v = __builtin_bswap32(raw); float f; memcpy(&f, &v, 4);
                            if (std::fabs(f - cxw) < 1e-4f) { if (LX.size() < 20000) LX.push_back(uint32_t((a & ~3ull) + k * 4)); }
                            else if (std::fabs(f - czw) < 1e-4f) { if (LZ.size() < 20000) LZ.push_back(uint32_t((a & ~3ull) + k * 4)); }
                            else if (std::fabs(f - ccz) < 1e-4f) { if (LC.size() < 20000) LC.push_back(uint32_t((a & ~3ull) + k * 4)); }
                        }
                    }
                    if (e <= a) break;
                    a = e;
                }
#endif
                Log("[drivecam] placing: inbounder %08X world (%.4f, %.4f) court (%.4f, %.4f); spot world (%.2f, %.2f) court (%.2f, %.2f), %.1f m away; searched %llu MB in %llu ms: %d / %d / %d numbers equal world x / world z / court z\n",
                    inb, cxw, czw, ccx, ccz, tx, tz, tcx, tcz, dist, (unsigned long long)(scanned >> 20), (unsigned long long)(NbashMs() - t0), int(LX.size()), int(LZ.size()), int(LC.size()));
                phase = 1;
            }
            else if (phase == 1)
            {
                // keep what moved with him
                waited++;
                auto filter = [&](std::vector<uint32_t>& v, float was, float is, const char* name)
                {
                    std::vector<uint32_t> keep;
                    for (uint32_t a : v) { float f = RF(a); if (std::fabs(f - is) < 0.06f && std::fabs(f - was) > 0.05f) keep.push_back(a); }
                    v.swap(keep);
                    Log("[drivecam] placing: %d numbers follow his %s (%.3f -> %.3f)\n", int(v.size()), name, was, is);
                    for (size_t k = 0; k < v.size() && k < 40; k++) { if (v[k] - inb < 0x140C0) Log("[drivecam]     player+%05X\n", v[k] - inb); else Log("[drivecam]     %08X\n", v[k]); }
                };
                if (!fx && std::fabs(cxw - x0) > 0.12f) { filter(LX, x0, cxw, "world x"); fx = true; }
                static bool fc = false; if (waited == 1) fc = false;
                if (!fc && std::fabs(ccz - c0) > 0.12f) { filter(LC, c0, ccz, "court z"); fc = true; }
                if (waited > 45 && !fc) LC.clear();
                if (!fz && std::fabs(czw - z0) > 0.12f) { filter(LZ, z0, czw, "world z"); fz = true; }
                if ((fx && fz && fc) || waited > 45)
                {
                    if (!fx) LX.clear(); if (!fz) LZ.clear(); if (!fc) LC.clear();
                    phase = 2;
                }
            }
            if (phase == 2)
            {
                if (pokes < 30 && LX.size() + LZ.size() + LC.size() < 3000)
                {
                    for (uint32_t a : LX) WF(a, tx);
                    for (uint32_t a : LZ) WF(a, tz);
                    for (uint32_t a : LC) WF(a, tcz);
                    if (pokes < 8 || pokes == 29) Log("[drivecam]   placing %d: inbounder %.2f m from his spot (court %.2f, %.2f)\n", pokes, dist, ccx, ccz);
                    pokes++;
                }
                else { end = true; Log("[drivecam] placing finished: inbounder %.2f m from his spot -> %s\n", dist, dist < 1.0f ? "PLACED" : "not placed"); }
            }
        }
        if (end) { g_tpArm = 0; g_tpHave = false; phase = 0; LX.clear(); LZ.clear(); LC.clear(); }
    }

    bool storyFrame = false; float storyMeX = 0, storyMeZ = 0; const bool storyInb = realInb;
    {   // 6 Dec 2026 (user: don't track the ball, track my created player - 2K MyPLAYER style): in a story match the camera's
        // subject is always your created baller, never the ball carrier, a pass receiver, a loose ball or the inbounder. Which end it
        // looks toward still comes from the play (offense / defense). The inbound / made-basket wide views are not used.
        bool NbashStoryMatchActive();
        uint32_t mb = g_myBaller.load(); float mx2, my2, mz2;
        CpuMatchSweep();
        if (NbashStoryMatchActive() && !NbashRoamActive() && Guest(mb) && CourtPos(ctx, base, mb, mx2, my2, mz2))
        {
            follow = mb; loose = false; inbView = false; ballUp = 0; lookUp = 0; target = playTarget;
            // (user 6 Dec: zoom out to catch everybody on the court, zoom in once they close in on the basket - tracking and panning,
            //  smooth) - the camera's point is between you and the middle of all six players, so it pans with the play and you stay in it
            float gx = 0, gz = 0; int gn = 0;
            for (auto& a : g_players) { uint32_t pl = a.load(); float px, py, pz; if (Guest(pl) && CourtPos(ctx, base, pl, px, py, pz) && std::fabs(px) < 16 && std::fabs(pz) < 12) { gx += px; gz += pz; gn++; } }
            if (gn) { gx /= gn; gz /= gn; ux = mx2 * 0.6f + gx * 0.4f; uz = mz2 * 0.6f + gz * 0.4f; } else { ux = mx2; uz = mz2; }
            storyFrame = true; storyMeX = mx2; storyMeZ = mz2;
        }
    }
    float dt = (g_lastCam && now - g_lastCam < 200) ? float(now - g_lastCam) / 1000.0f : 0.016f; g_lastCam = now;
    static float sx = 0, sz = 0, side = 1.0f;
    if (!g_yawInit) { g_yaw = target; g_yawInit = true; sx = ux; sz = uz; }
    // a real rotation: the camera goes round the player at a steady rate (eased at both ends), always on the same side
    {
        float d = target - g_yaw, step = (3.14159265f / TURN) * dt;
        float ease = std::fabs(d) < 0.5f ? 0.35f + 1.3f * std::fabs(d) : 1.0f;
        step *= ease;
        if (std::fabs(d) <= step) g_yaw = target; else g_yaw += d > 0 ? step : -step;
    }
    float kp = 1.0f - std::exp(-FOLLOW * dt);
    sx += (ux - sx) * kp; sz += (uz - sz) * kp;
    float dx = std::cos(g_yaw), dz = std::sin(g_yaw);
    // zoom: the camera backs away (and rises a little) just enough to keep the ball handler's team mates in the picture
    // (an alley-oop runner, a cutter); while the ball is loose - a steal, a rebound - it keeps everybody in the picture
    static float back = 9.0f; if (optChanged) back = BACK;
    {
        static const float ZMAX = Env("NBASH_DC_ZOOMMAX", 14.5f), ZLOOSE = Env("NBASH_DC_ZOOMLOOSE", 17.0f);
        float need = BACK; uint32_t ft = Guest(follow) ? R32(follow + kTeam) : 0;
        if (storyFrame)
        {   // story match: everybody on the court, both teams, has to fit (17 m at most); bunched up at a basket it comes back in to 9 m.
            // Slower in and out than the plain drive cam, so the zoom is a smooth glide
            for (auto& a : g_players)
            {
                uint32_t pl = a.load(); float px, py, pz;
                if (!Guest(pl) || !CourtPos(ctx, base, pl, px, py, pz) || std::fabs(px) > 16 || std::fabs(pz) > 12) continue;
                float rx = px - sx, rz = pz - sz, along = rx * dx + rz * dz, lat = std::fabs(-rx * dz + rz * dx);
                float n = (lat + 1.2f) / 0.62f - along; if (-along + 4.0f > n) n = -along + 4.0f;
                if (n > need) need = n;
            }
            if (need > 17.0f) need = 17.0f;
            back += (need - back) * (1.0f - std::exp(-(need > back ? 1.1f : 0.6f) * dt));
        }
        else if (!inbView)
            for (auto& a : g_players)
            {
                uint32_t pl = a.load(); float px, py, pz;
                if (!Guest(pl) || pl == follow) continue;
                if (!loose && R32(pl + kTeam) != ft) continue;
                if (!CourtPos(ctx, base, pl, px, py, pz)) continue;
                float rx = px - sx, rz = pz - sz, along = rx * dx + rz * dz, lat = std::fabs(-rx * dz + rz * dx);
                if (along < -7.0f) continue;                       // far behind the play: not worth zooming out for
                float n = lat / 0.72f - along; if (-along + 3.0f > n) n = -along + 3.0f;
                if (n > need) need = n;
            }
        if (!storyFrame) {
        float mx = loose ? ZLOOSE : ZMAX; if (need > mx) need = mx;
        back += (need - back) * (1.0f - std::exp(-(need > back ? 2.2f : 1.0f) * dt)); }
    }
    float nex = sx - dx * back, nez = sz * 0.6f - dz * back, ney = HT + 0.35f * (back - BACK);
    // never look through a backboard: behind a baseline the camera moves to the side of the hoop, a little higher, and not far out
    if (nex > 14.5f) nex = 14.5f; if (nex < -14.5f) nex = -14.5f;
    float over = std::fabs(nex) - 10.0f;
    if (sz > 1.5f) side = 1.0f; else if (sz < -1.5f) side = -1.0f;        // keeps its side until the player is clearly on the other one
    if (over > 0)
    {
        float w = over > 1.5f ? 1.0f : over / 1.5f;
        float zs = side * (std::fabs(nez) > 3.4f ? std::fabs(nez) : 3.4f);
        nez += (zs - nez) * w; ney += 0.8f * w;
    }
    if (nez > 9.0f) nez = 9.0f; if (nez < -9.0f) nez = -9.0f;
    float lx = sx + dx * AHEAD, ly = LOOKH + lookUp + ballUp, lz = sz * 0.85f + dz * AHEAD;
    if (storyFrame)
    {   // (user 6 Dec: the tree is in the way when inbounding) - the camera never goes behind a baseline in a story match (the trees
        //  are out there).
        // (v290, test of v289: the side-on swing looked across an empty court and lost the players) - one plain 2K-style camera instead:
        //  behind the play on the line the play runs along, 9 m back and 4.2 m up when everybody is close, out to 17 m / 6.4 m when
        //  they spread. It stays inside the fence.
        {
            // (v296, tests of v292-v295: pushed in by the fence the camera ended close over your head, looking straight down) - the
            //  camera always keeps its full distance: where the spot behind the play is outside the fence it swings round the play,
            //  just as far as it takes to be inside, and glides there. Near a baseline that makes it the side / corner view.
            const float h = 4.2f + 0.28f * (back - BACK), tz0 = sz * 0.6f;
            // (v310, 11 Dec: the boss game is played at Cloverdale and the camera still used Hometown's fence, so a pole and a backboard
            //  were in the way) - the limits belong to the court that is loaded (theblock.cpp NbashBlockCamBounds: Hometown's fence,
            //  a cambounds_<court>.txt, or limits that keep the camera off the baselines on a court nobody measured)
            void NbashBlockCamBounds(float*); static float cb[5] = { -12.2f, 11.0f, -10.5f, 11.4f, 0.0f }; static uint64_t cbAt = 0;
            if (NbashMs() - cbAt > 2000) { cbAt = NbashMs(); NbashBlockCamBounds(cb); }
            auto insideF = [&](float x, float z) { return x > cb[0] && x < cb[1] && z > cb[2] && z < cb[3] && !(cb[4] > 0 && std::fabs(z) < cb[4] && std::fabs(x) > 7.5f); };   // (Hometown fence: west x -12.9, east 11.7, street side z 12.3)
            const float a0 = std::atan2(-dz, -dx);
            static float swingS = 0; static int swingSign = 1;
            float want = 0; bool got = false;
            for (int st = 0; st <= 36 && !got; st++)
            {
                float d = st * 0.0873f;                                              // 5 degree steps
                bool okP = insideF(sx + std::cos(a0 + d) * back, tz0 + std::sin(a0 + d) * back), okN = insideF(sx + std::cos(a0 - d) * back, tz0 + std::sin(a0 - d) * back);
                if (!okP && !okN) continue;
                // (the side it is already swinging to is kept unless only the other one works)
                if (okP && okN) want = swingSign * d; else { want = okP ? d : -d; if (d > 0.01f) swingSign = okP ? 1 : -1; }
                got = true;
            }
            swingS += (want - swingS) * (1.0f - std::exp(-2.2f * dt));
            float ang = a0 + swingS, ox2 = std::cos(ang), oz2 = std::sin(ang);
            nex = std::clamp(sx + ox2 * back, cb[0] - 0.1f, cb[1] + 0.1f); nez = std::clamp(tz0 + oz2 * back, cb[2] - 0.1f, cb[3] + 0.1f); ney = h;
            if (cb[4] > 0 && std::fabs(nez) < cb[4] && std::fabs(nex) > 7.5f) nex = nex > 0 ? 7.5f : -7.5f;   // (never beside the rim while the swing is still gliding)
            lx = sx - ox2 * 3.0f; lz = tz0 - oz2 * 3.0f; ly = 0.9f;
            // (v292, test of v291: run into a corner away from the others and you were off the screen, only the red arrow left) - your
            //  created player is ALWAYS in the picture: the look point slides toward you just as far as it takes to have you inside the
            //  middle 70% of the screen (eased, so it pans instead of snapping)
            auto inside = [&](float w) {
                float ax = lx + (storyMeX - lx) * w, ay = ly, az = lz + (storyMeZ - lz) * w;
                float fx = ax - nex, fy = ay - ney, fz = az - nez, fl = std::sqrt(fx * fx + fy * fy + fz * fz); if (fl < 0.01f) return true;
                fx /= fl; fy /= fl; fz /= fl;
                float rxx = -fz, rzz = fx, rl = std::hypot(rxx, rzz); if (rl < 1e-4f) return true; rxx /= rl; rzz /= rl;   // right
                // up = right x forward
                float upx = rzz * fy, upy = rxx * fz - rzz * fx, upz = -rxx * fy;
                if (upy < 0) { upx = -upx; upy = -upy; upz = -upz; }
                float mx = storyMeX - nex, my = 0.9f - ney, mz = storyMeZ - nez;
                float df = mx * fx + my * fy + mz * fz; if (df < 0.5f) return false;
                float dr = mx * rxx + mz * rzz, du = mx * upx + my * upy + mz * upz;
                return std::fabs(du / df) < std::tan(0.27f) * 0.70f && std::fabs(dr / df) < std::tan(0.27f) * 1.78f * 0.70f; };
            float wNeed = 0; while (wNeed < 1.0f && !inside(wNeed)) wNeed += 0.05f;
            static float wS = 0; wS += (wNeed - wS) * (1.0f - std::exp(-(wNeed > wS ? 9.0f : 1.5f) * dt));   // (v297: 5 was slow enough to lose you for a moment on a sprint across the court)
            lx += (storyMeX - lx) * wS; lz += (storyMeZ - lz) * wS;
        }
        (void)storyMeX; (void)storyMeZ;
    }
    if (inbView)
    {
        // centred behind the baseline, well back and high, looking up the court: the inbounder and everybody he can pass to
        float so = ix > 0 ? 1.0f : -1.0f, ax = 11.8f;
        static const float ID = Env("NBASH_DC_INB_BACK", 7.0f), IH = Env("NBASH_DC_INB_HT", 6.8f), IC = Env("NBASH_DC_INB_CENTER", 0.5f);
        static const float IF = Env("NBASH_DC_INB_FOCUS", 0.65f);     // 1 = looks straight at the player with the ball, 0 = at the court in front of him
        nex = so * (ax + ID); ney = IH; nez = iz * IC;
        if (nex > 21.0f) nex = 21.0f; if (nex < -21.0f) nex = -21.0f;
        lx = so * 5.0f + (ix - so * 5.0f) * IF; ly = 1.0f; lz = iz * (IC + (1.0f - IC) * IF);
        (void)scoreView;
        // the orbit carries on from this view when the ball is passed in
        g_yaw = std::atan2(lz - nez, lx - nex);
        while (target - g_yaw > 3.14159265f) g_yaw += 6.2831853f;
        while (g_yaw - target > 3.14159265f) g_yaw -= 6.2831853f;
    }
    {   // 6 Dec 2026 (user: MyCAREER-style matches - a player-focused Drive Cam that follows YOUR player, never switching to the man
        // with the ball, the pass receiver or the inbounder): in a story match the camera's subject is always your baller; which end it
        // faces still comes from the play (offense / defense, inbounds) as before
        bool NbashStoryMatchActive();
        static const bool onePlayer = !(getenv("NBASH_ONEPLAYER") && *getenv("NBASH_ONEPLAYER") == '0');
        if (onePlayer && NbashStoryMatchActive()) { ux = meX; uz = meZ; }
    }
    {   // The Block (4 Dec 2026): a park camera like the 2K park - low, close and behind the player, turning to follow the way he walks
        // (court metres).  NBASH_BLOCK_CAM_BACK / _HT / _LOOKH / _AHEAD tune it.
        extern bool NbashBlockMode(); extern bool NbashBlockLaunched();
        if (NbashBlockMode() && NbashBlockLaunched() && (g_practice.load() || NbashRoamActive()))
        {
            // (5 Dec, user: the player must be the focus, not the ball) - in story free roam the loose ball, the inbound and the made-basket
            // views never take the camera: it stays on you
            if (NbashRoamActive()) { ux = meX; uz = meZ; }
            static float hx = 1.0f, hz = 0.0f, px = ux, pz = uz; static bool init = false;
            if (!init) { init = true; px = ux; pz = uz; hx = ux > 0 ? 1.0f : -1.0f; hz = 0.0f; }
            float mx = ux - px, mz = uz - pz, step = std::hypot(mx, mz); px = ux; pz = uz;
            // 4 Dec 2026: the camera does not chase the dribble. Crossovers, hesitations and dribbling in place move the player back and
            // forth, which used to swing the camera round. Now only real travel turns it: the position is smoothed (0.35 s), and the camera
            // follows only while he covers ground (over 1.4 m/s) in a direction that is not back toward the camera; walking toward the
            // camera or circling slowly holds it. The turn is gentle (walk 0.8, run 1.4 per second).
            static float sx = ux, sz = uz, svx = 0, svz = 0;
            if (step >= 1.0f) { sx = ux; sz = uz; svx = svz = 0; }          // a jump in position (reset / teleport): start again
            {
                float kp = 1.0f - std::exp(-dt / 0.35f), nsx = sx + (ux - sx) * kp, nsz = sz + (uz - sz) * kp;
                float d = std::max(dt, 0.001f), kv = 1.0f - std::exp(-dt / 0.25f);
                svx += ((nsx - sx) / d - svx) * kv; svz += ((nsz - sz) / d - svz) * kv; sx = nsx; sz = nsz;
            }
            const bool roamCam = NbashRoamActive();
            const float speed = std::hypot(svx, svz); const bool travelling = speed > (roamCam ? 0.6f : 1.4f);
            if (travelling)
            {
                float dx = svx / speed, dz = svz / speed, dot = dx * hx + dz * hz;
                if (roamCam)
                {   // free roam (5 Dec, user's spec: the right stick alone turns the camera; walking never turns it, nothing is tracked):
                    // the camera's direction is left as it is - only the right stick (orbit below) changes it
                    (void)dot;
                }
                else if (dot > -0.25f)
                {
                    float k = 1.0f - std::exp(-(speed > 4.0f ? 1.4f : 0.8f) * dt);
                    hx += (dx - hx) * k; hz += (dz - hz) * k; float l = std::hypot(hx, hz); if (l > 0.001f) { hx /= l; hz /= l; }
                }
            }
            static const float PB = Env("NBASH_BLOCK_CAM_BACK", 4.4f), PH = Env("NBASH_BLOCK_CAM_HT", 2.2f), PL = Env("NBASH_BLOCK_CAM_LOOKH", 1.3f), PA = Env("NBASH_BLOCK_CAM_AHEAD", 1.5f);
            // right stick: orbit round the player (left/right) and tilt (up/down), like the 2K park.  The turn stays where you leave
            // it while standing; walking slowly brings the camera back behind the player.
            static float orbit = 0.0f, tilt = 0.0f;
            { void NbashBlockGetLook(float&, float&); float lkx, lky; NbashBlockGetLook(lkx, lky);
              static const float INV = Env("NBASH_BLOCK_CAM_INVERT", 0.0f);
              orbit += lkx * 2.6f * dt; tilt += (INV > 0 ? lky : -lky) * 1.2f * dt;
              if (lkx == 0) orbit += g_roamAutoOrbit.load() * 1.9f * dt;   // (no room behind you on a walled court: see the camera's wall check below)
              if (tilt > 0.9f) tilt = 0.9f; if (tilt < -0.45f) tilt = -0.45f;
              if (lkx == 0 && travelling && !NbashRoamActive()) orbit -= orbit * (1.0f - std::exp(-0.6f * dt));   // (free roam: no drift back)
              while (orbit > 3.14159265f) orbit -= 6.2831853f; while (orbit < -3.14159265f) orbit += 6.2831853f; }
            float co = std::cos(orbit), so = std::sin(orbit), ox = hx * co - hz * so, oz = hx * so + hz * co;
            float back = PB * (1.0f + 0.25f * std::max(0.0f, tilt));
            {   // test hook: a file "nbash_camhigh" holding "<back> <height>" lifts the camera (aerial look at the venue); an empty file ends it
                static float hb = 0, hh = 0; static uint64_t chk = 0;
                if (NbashMs() - chk > 500) { chk = NbashMs(); if (FILE* f = fopen("nbash_camhigh", "r")) { float b2 = 0, h2 = 0; if (fscanf(f, "%f %f", &b2, &h2) != 2) b2 = h2 = 0; fclose(f); DeleteFileA("nbash_camhigh"); hb = b2; hh = h2; Log("[drivecam] high camera %.1f %.1f\n", hb, hh); } }
                if (hb > 0) { nex = ux - ox * hb; ney = hh; nez = uz - oz * hb; lx = ux; ly = 0.0f; lz = uz; inbView = false; goto camDone; }
            }
            nex = ux - ox * back; ney = PH + tilt * 3.0f; nez = uz - oz * back;
            lx = ux + ox * PA; ly = PL - tilt * 0.4f; lz = uz + oz * PA;
            inbView = false;
            camDone:;
            // (6 Dec 2026, user: 2K-style match camera - the gate and trees must never block the view in a match, without touching the
            //  gameplay) - in story matches the same fence / wall check keeps the camera inside the fence; there it rises instead of
            //  coming in close, so it looks down over the wire with the floor in view
            const bool matchCam = NbashStoryMatchActive() && !NbashRoamActive();
            if (NbashRoamActive() || matchCam)
            {   // 6 Dec 2026 (user: the camera goes through walls - dark, odd colours on screen): the camera may not sit inside a solid box
                // (solid_<court>.txt, with its height): along the line from you to the camera, the first wall it would cross stops it 0.35 m
                // short, on your side
                bool NbashBlockSolidBoxes(std::vector<std::array<float, 5>>&);
                static std::vector<std::array<float, 5>> boxes; static uint64_t boxAt = 0;
                if (NbashMs() - boxAt > 2000) { boxAt = NbashMs(); NbashBlockSolidBoxes(boxes); }
                float dx = nex - ux, dz = nez - uz, best = 1.0f;
                for (auto& b : boxes)
                {
                    // (user 6 Dec: the hoop poles block too much) - a thin thing like a pole hides only a sliver of the view, so the
                    //  camera does not jump in front of it; only walls and big objects stop the camera
                    if (std::min(b[1] - b[0], b[3] - b[2]) < 1.0f) continue;
                    // slab test of the segment (ux,uz) -> (nex,nez) against the box grown by 0.35 m
                    const float g = 0.35f; float t0 = 0.0f, t1 = 1.0f; bool ok = true;
                    auto slab = [&](float p, float d, float lo, float hi) { if (std::fabs(d) < 1e-6f) { if (p < lo || p > hi) ok = false; return; }
                        float a = (lo - p) / d, c = (hi - p) / d; if (a > c) std::swap(a, c); t0 = std::max(t0, a); t1 = std::min(t1, c); if (t0 > t1) ok = false; };
                    slab(ux, dx, b[0] - g, b[1] + g); slab(uz, dz, b[2] - g, b[3] + g);
                    if (!ok || t0 <= 0.0f) continue;                                   // (you are inside it, or it is behind the camera)
                    float camY = ney * t0; if (camY > b[4]) continue;                  // passes over its top
                    best = std::min(best, t0);
                }
                // (user 6 Dec: the camera ended up outside the fence, looking at you through the wire) - the fence runs stop it too,
                //  0.35 m short of the wire on your side
                bool NbashBlockFenceOnly(std::vector<std::array<float, 4>>&);
                static std::vector<std::array<float, 4>> fenceCam; static uint64_t fenceCamAt = 0;
                if (NbashMs() - fenceCamAt > 2000) { fenceCamAt = NbashMs(); NbashBlockFenceOnly(fenceCam); }
                float segLen = std::hypot(dx, dz);
                // (v310, the gym: walking along a wall the camera sat ON the wall line and showed the black outside - a wall just
                //  beyond the camera did not count.) Off Hometown a wall up to 0.6 m past the camera stops it as well.
                bool NbashBlockVenueIs(const char*); static bool home = true; static uint64_t homeAt = 0;
                if (NbashMs() - homeAt > 2000) { homeAt = NbashMs(); home = NbashBlockVenueIs("hometown_playground"); }
                const float ext = (home || matchCam || segLen < 0.05f) ? 0.0f : 0.6f / segLen;
                if (segLen > 0.05f)
                    for (auto& fr : fenceCam)
                    {
                        float ex = fr[2] - fr[0], ez = fr[3] - fr[1], den = dx * ez - dz * ex; if (std::fabs(den) < 1e-6f) continue;
                        float wx = fr[0] - ux, wz = fr[1] - uz;
                        float t = (wx * ez - wz * ex) / den, u = (wx * dz - wz * dx) / den;     // t along you->camera, u along the run
                        if (t <= 0.0f || t >= 1.0f + ext || u < 0.0f || u > 1.0f) continue;
                        best = std::min(best, std::max(0.0f, t - 0.35f / segLen));
                    }
                {   // (v310, 11 Dec, the Franklin gym: walls all round, one of them 0.7 m behind the sideline - with your back near a
                    //  wall the camera had no room, came in over your head and looked straight down.) In free roam on the other
                    //  story courts the camera now swings round you to the nearest side that has room, and stops there. Hometown
                    //  keeps the camera you already know.
                    int dir = 0;
                    if (!matchCam && !home && segLen > 0.5f)
                    {
                        auto fracOf = [&](float ddx, float ddz) {
                            float bf = 1.0f;
                            for (auto& b : boxes)
                            {
                                if (std::min(b[1] - b[0], b[3] - b[2]) < 1.0f) continue;
                                const float g = 0.35f; float t0 = 0.0f, t1 = 1.0f; bool ok = true;
                                auto slab = [&](float p0, float d, float lo, float hi) { if (std::fabs(d) < 1e-6f) { if (p0 < lo || p0 > hi) ok = false; return; }
                                    float a2 = (lo - p0) / d, c2 = (hi - p0) / d; if (a2 > c2) std::swap(a2, c2); t0 = std::max(t0, a2); t1 = std::min(t1, c2); if (t0 > t1) ok = false; };
                                slab(ux, ddx, b[0] - g, b[1] + g); slab(uz, ddz, b[2] - g, b[3] + g);
                                if (!ok || t0 <= 0.0f || ney * t0 > b[4]) continue;
                                bf = std::min(bf, t0);
                            }
                            for (auto& fr : fenceCam)
                            {
                                float ex = fr[2] - fr[0], ez = fr[3] - fr[1], den = ddx * ez - ddz * ex; if (std::fabs(den) < 1e-6f) continue;
                                float wx = fr[0] - ux, wz = fr[1] - uz, t = (wx * ez - wz * ex) / den, u = (wx * ddz - wz * ddx) / den;
                                if (t <= 0.0f || t >= 1.0f + ext || u < 0.0f || u > 1.0f) continue;
                                bf = std::min(bf, std::max(0.0f, t - 0.35f / segLen));
                            }
                            return bf; };
                        static bool swinging = false; static int swingDir = 1;
                        if (best < 0.6f) swinging = true; else if (best >= 0.97f) swinging = false;
                        if (swinging)
                        {
                            bool found = false;
                            for (int k = 1; k <= 12 && !found; k++)
                            {
                                float a2 = k * 0.2618f;   // 15 degree steps
                                bool okP = fracOf(dx * std::cos(a2) - dz * std::sin(a2), dx * std::sin(a2) + dz * std::cos(a2)) >= 0.97f;
                                bool okN = fracOf(dx * std::cos(-a2) - dz * std::sin(-a2), dx * std::sin(-a2) + dz * std::cos(-a2)) >= 0.97f;
                                if (!okP && !okN) continue;
                                if (!(okP && okN)) swingDir = okP ? 1 : -1;      // (both work: it keeps turning the way it already turns)
                                found = true;
                            }
                            dir = found ? swingDir : 0;
                        }
                    }
                    g_roamAutoOrbit = dir;
                }
                if (best < 1.0f && matchCam)
                {   // match: at most 30% closer (it keeps its distance to see the play), the rest is made up in height
                    float keep = std::max(best, 0.7f), pulled = 1.0f - best;
                    if (best < 0.7f) { nex = ux + dx * keep; nez = uz + dz * keep; }
                    else { nex = ux + dx * best; nez = uz + dz * best; }
                    ney += 6.0f * pulled; ly += (0.6f - ly) * std::min(1.0f, pulled);
                }
                else if (best < 1.0f)
                {   // (user 6 Dec: when the camera comes in close it messes up the player) - it used to drop to chest height (1.2 m) as it
                    //  came in, so near a wall it sat inside his head and shoulders. Now it rises instead and looks down over him: the
                    //  closer the wall forces it, the higher it goes (up to 1.6 m above where it was)
                    nex = ux + dx * best; nez = uz + dz * best;
                    float dist = segLen * best, lift = std::clamp((2.2f - dist) / 2.2f, 0.0f, 1.0f);
                    ney = ney + 1.1f * lift;
                    // ...and looks at you rather than past you (tested: right against a wall it looked at the ground ahead and you
                    //  were under the camera, off the picture)
                    lx += (ux - lx) * lift * 0.8f; lz += (uz - lz) * lift * 0.8f; ly += (1.1f - ly) * lift * 0.8f;
                }
            }
        }
    }
    // the final camera position itself is eased too, so nothing ever jumps
    static float cx = 0, cy = 0, cz = 0, clx = 0, cly = 0, clz = 0; static bool cInit = false;
    if (!cInit) { cx = nex; cy = ney; cz = nez; clx = lx; cly = ly; clz = lz; cInit = true; }
    // going into and out of the inbound view is one slow glide; the normal follow tightens up again over two seconds
    static bool wasInb = false; static uint64_t modeAt = 0;
    if (inbView != wasInb) { wasInb = inbView; modeAt = now; }
    float ramp = float(now - modeAt) / 2000.0f; if (ramp > 1) ramp = 1;
    float kc = 1.0f - std::exp(-(1.6f + 4.4f * ramp * ramp) * dt);
    if (NbashRoamActive()) kc = 1.0f - std::exp(-9.0f * dt);   // free roam: the camera stays right with you (the follow above is already smooth)
    if (NbashRoamActive()) { ney += g_roamGroundY; ly += g_roamGroundY; }   // up a ramp or steps the camera keeps the same height above you
    if (NbashRoamActive())
    {   // 6 Dec 2026 (user: let me see my shoes and socks while I shop): with a store menu open the camera steps back and frames you -
        // the whole body for shorts / shoes / socks / leg wear, chest up for the rest - with you on the left of the picture (the menu
        // is on the right). It keeps the side it was looking from.
        {   // Start menu (user: a nice transition - zoom out from where you are to the Playground screen's kind of view): the camera
            // eases up and back over 0.9 s to a high view over you and the court (and eases back when the menu closes)
            bool NbashBlockPauseOpen();
            static float pz = 0; static uint64_t pAt = 0; uint64_t tnow = NbashMs(); float pdt = pAt ? std::min(0.1f, (tnow - pAt) / 1000.0f) : 0; pAt = tnow;
            pz = std::clamp(pz + (NbashBlockPauseOpen() ? pdt : -pdt) / 0.9f, 0.0f, 1.0f);
            if (pz > 0)
            {
                float e = pz * pz * (3 - 2 * pz);
                float dx = nex - ux, dz = nez - uz, dl = std::hypot(dx, dz); if (dl < 0.01f) { dx = 0; dz = -1; dl = 1; } dx /= dl; dz /= dl;
                float ax = ux + dx * 13.0f, az = uz + dz * 13.0f, ay = g_roamGroundY + 11.0f;      // high and back
                float bx = ux - dx * 4.0f, bz = uz - dz * 4.0f, by = g_roamGroundY + 0.5f;         // looking down past you onto the court
                nex += (ax - nex) * e; nez += (az - nez) * e; ney += (ay - ney) * e;
                lx += (bx - lx) * e; lz += (bz - lz) * e; ly += (by - ly) * e;
            }
        }
        {   // the crane after you pick your team (blockmode.cpp): up over the court, then back down to you
            int NbashCranePhase(float&); float ct = 0; int cp = NbashCranePhase(ct);
            // test: a file "nbash_cranetest" with "ex ey ez lx lz" holds the aerial shot in free roam (to frame it)
            static uint64_t ctChk = 0; static bool ctOn = false; static float ctv[5] = { 0, 19, 27, 0, 3 }; static float ctLookY = 0;   // (v314: a 6th number = look height, for close-ups)
            if (NbashMs() - ctChk > 500) { ctChk = NbashMs(); ctOn = false; ctLookY = 0; if (FILE* f = fopen("nbash_cranetest", "r")) { ctOn = fscanf(f, "%f %f %f %f %f", &ctv[0], &ctv[1], &ctv[2], &ctv[3], &ctv[4]) == 5; if (ctOn && fscanf(f, "%f", &ctLookY) != 1) ctLookY = 0; fclose(f); } }
            static float cv[5] = { 0.0f, 22.0f, 17.0f, 0.0f, 4.0f };   // the aerial shot: eye x, height, z; look x, z
            if (ctOn) { memcpy(cv, ctv, sizeof cv); cp = 1; ct = 1; }
            if (cp)
            {
                float t = std::clamp(ct, 0.0f, 1.0f), e = t * t * (3 - 2 * t); if (cp == 2) e = 1 - e;
                // high over the court, the whole court and everyone on it in the picture (user: so it is not a separate scene)
                const float ax = cv[0], ay = g_roamGroundY + cv[1], az = cv[2], bx = cv[3], by = g_roamGroundY + (ctOn ? ctLookY : 0.0f), bz = cv[4];
                nex += (ax - nex) * e; ney += (ay - ney) * e; nez += (az - nez) * e;
                lx += (bx - lx) * e; ly += (by - ly) * e; lz += (bz - lz) * e;
            }
        }
        int NbashBlockStoreView();
        int sv = NbashBlockStoreView();
        bool NbashBlockRecruitCam(float&, float&, float&, float&); float rex = 0, rez = 0, rlx = 0, rlz = 0;
        if (NbashBlockRecruitCam(rex, rez, rlx, rlz))
        {   // 6 Dec 2026, recruit card: the baller you are talking to framed like you are in the locker - whole body, on the left of the
            // picture (his stats card is on the right); theblock.cpp picks a spot with nobody in the way
            nex = rex; nez = rez; ney = g_roamGroundY + 1.45f;
            lx = rlx; lz = rlz; ly = g_roamGroundY + 1.12f;   // (v292: heads were cut off at the top)
        }
        else if (sv)
        {
            float dx = nex - ux, dz = nez - uz, dl = std::hypot(dx, dz); if (dl < 0.01f) { dx = 0; dz = -1; dl = 1; }
            dx /= dl; dz /= dl;
            float dist = sv == 2 ? 5.0f : 4.2f, eyeH = sv == 2 ? 1.15f : 1.55f, lookH = sv == 2 ? 0.85f : 1.35f, side = sv == 2 ? 0.95f : 0.6f;
            float fx = -dx, fz = -dz, rx = -fz, rz = fx;              // looking at you; the camera's right
            nex = ux + dx * dist; nez = uz + dz * dist; ney = g_roamGroundY + eyeH;
            lx = ux + rx * side; lz = uz + rz * side; ly = g_roamGroundY + lookH;
        }
    }
    g_myCourtX = ux; g_myCourtZ = uz;
    if (NbashRoamActive())
    {   // v318 (user: run and move normally everywhere; seen in a run of pictures - sprinting across the court he slid a quarter of the
        // screen off centre, because the eased camera trailed him by v / 9 = 0.85 m). The camera's place RELATIVE to you is what is
        // eased now (turns, tilts, walls, the crane: as smooth as before); your own movement is followed almost at once (lag 0.2 m at
        // a sprint, enough to take the animation's little jolts out).
        static float ax = 0, az = 0, oex = 0, oez = 0, olx = 0, olz = 0; static uint64_t at = 0;
        if (now - at > 500 || std::hypot(ux - ax, uz - az) > 3.0f) { ax = ux; az = uz; oex = cx - ux; oez = cz - uz; olx = clx - ux; olz = clz - uz; }
        at = now;
        float ka = 1.0f - std::exp(-36.0f * dt); ax += (ux - ax) * ka; az += (uz - az) * ka;
        oex += (nex - ux - oex) * kc; oez += (nez - uz - oez) * kc; olx += (lx - ux - olx) * kc; olz += (lz - uz - olz) * kc;
        cy += (ney - cy) * kc; cly += (ly - cly) * kc;
        cx = ax + oex; cz = az + oez; clx = ax + olx; clz = az + olz;
    }
    else
    { cx += (nex - cx) * kc; cy += (ney - cy) * kc; cz += (nez - cz) * kc; clx += (lx - clx) * kc; cly += (ly - cly) * kc; clz += (lz - clz) * kc; }
    nex = cx; ney = cy; nez = cz; lx = clx; ly = cly; lz = clz;

    // the game's second vector: a look-at point, or (look - eye) (possibly unit length)?
    float gdx = vx, gdy = vy, gdz = vz, len = std::sqrt(gdx * gdx + gdy * gdy + gdz * gdz);
    static int kind = -1;   // 0 absolute point, 1 look - eye, 2 unit direction
    if (kind < 0 && len > 0.01f)
    {
        float ay = ey + vy;                               // if v2 is (look - eye), eye.y + v2.y is a look height (0..3 m) and v2.y is negative
        kind = (std::fabs(len - 1.0f) < 0.02f) ? 2 : (vy < -0.3f && ay > -0.5f && ay < 3.5f) ? 1 : 0;
        Log("[drivecam] result vector 2 is %s (eye %.2f %.2f %.2f, v2 %.2f %.2f %.2f)\n", kind == 2 ? "a unit direction" : kind == 1 ? "look - eye" : "a look-at point", ex, ey, ez, vx, vy, vz);
    }
    if (kind < 0) return;
    CamMenuFrame();
    { extern bool NbashBlockMode(); extern bool NbashBlockLaunched(); if (NbashBlockMode() && NbashBlockLaunched() && (g_practice.load() || NbashRoamActive())) camOpt = 0; }   // The Block: always the park camera
    if (camOpt >= 3) return;      // Classic / Sideline / Spectator: everything above keeps running (so switching back is seamless) but the game's own camera is left alone
    WF(out, nex); WF(out + 4, ney); WF(out + 8, nez);
    { extern bool NbashBlockLaunched(); if (NbashBlockMode() && NbashBlockLaunched() && (g_practice.load() || NbashRoamActive())) { void NbashBlockCamera(float, float, float, float, float, float, float); static const float FV = Env("NBASH_DC_FOV", 0.54f); NbashBlockCamera(nex, ney, nez, lx, ly, lz, FV); } }
    // same lens all the time: the game widens it and tilts the picture when the gamebreaker meter is full (+32 = field of view, +36 = roll)
    { static const float FOVV = Env("NBASH_DC_FOV", 0.54f);
      float NbashCraneFovK(); const float k = NbashCraneFovK();   // the crane's wider lens (blockmode.cpp)
      if (FOVV > 0) { WF(out + 32, k > 1.0001f ? 2.0f * std::atan(std::tan(FOVV * 0.5f) * k) : FOVV); WF(out + 36, 0.0f); } }
    // 6 Dec 2026 (user: bodies tear into shards when the camera is close - you and the recruits): +40 is the camera's near clip plane,
    // which the game keeps at ~4.2 m (its match camera is never closer). Anything nearer than that was crushed to one depth and fought
    // itself. In free roam the near plane comes in to 1 m, and to 0.5 m for the close-ups (locker, recruit card); never pushed out.
    if (NbashRoamActive())
    {
        float nearNow = RF(out + 40); bool NbashBlockRecruitView(float&, float&); int NbashBlockStoreView(); float tx_, tz_;
        float want = (NbashBlockStoreView() || NbashBlockRecruitView(tx_, tz_)) ? 0.5f : 1.0f;
        if (nearNow > want || !(nearNow > 0)) WF(out + 40, want);
    }
    {   // research (6 Dec): a file "nbash_camval" with lines "<offset> <value>" writes those camera result floats every frame
        static uint64_t chk = 0; static std::vector<std::pair<int, float>> cv;
        if (NbashMs() - chk > 500) { chk = NbashMs(); cv.clear(); if (FILE* f = fopen("nbash_camval", "r")) { int o; float v; while (fscanf(f, "%d %f", &o, &v) == 2) if (o >= 0 && o < 128) cv.push_back({ o, v }); fclose(f); } }
        for (auto& p : cv) WF(out + p.first, p.second);
    }
    float ox = lx - nex, oy = ly - ney, oz = lz - nez;
    if (kind == 0) { WF(out + 16, lx); WF(out + 20, ly); WF(out + 24, lz); }
    else
    {
        if (kind == 2) { float l = std::sqrt(ox * ox + oy * oy + oz * oz); if (l > 0.001f) { ox /= l; oy /= l; oz /= l; } }
        WF(out + 16, ox); WF(out + 20, oy); WF(out + 24, oz);
    }
}

// ---------------------------------------------------------------- inbound from the baseline
// sub_820F6FF0(?, strategy id, team): 27 = cStrategyInboundOffense, 28 = cStrategyInboundDefense
extern "C" PPC_FUNC(__imp__sub_820F6FF0);
PPC_FUNC(sub_820F6FF0)
{
    if (Guest(ctx.r5.u32)) NoteStrategy(ctx.r5.u32, ctx.r4.u32);
    if (Baseline() && (ctx.r4.u32 == 27 || ctx.r4.u32 == 28) && Guest(ctx.r5.u32))
    {
        uint32_t t = R32(ctx.r5.u32 + kInboundType);
        static const bool skip = !getenv("NBASH_INBOUND_SKIPWALK") || *getenv("NBASH_INBOUND_SKIPWALK") != '0';
        static const bool ff = getenv("NBASH_INBOUND_FF") != nullptr;   // fast-forward of the walk: only on request
        if (ff && t == 0 && skip && CamMode() == 2 && !g_ffArm.load()) { g_nbashFastSpeed = Env("NBASH_INBOUND_FF", 5.0f); g_ffArm = NbashMs(); }
        if (t == 0) g_msUntil = NbashMs() + 9000;                        // match start: the inbound spot is moved behind the basket (sub_82102000 hook)
        static const bool tp = !getenv("NBASH_INBOUND_TP") || *getenv("NBASH_INBOUND_TP") != '0';
        if (tp && t == 0 && skip && CamMode() == 2 && !g_tpArm.load()) { g_tpHave = false; g_tpArm = NbashMs(); }
        if (t != 1) { W32(ctx.r5.u32 + kInboundType, 1); if (g_logged < 300) { Log("[drivecam] inbound type %u (side line) -> 1 (behind the baseline), team %08X strategy %u\n", t, ctx.r5.u32, ctx.r4.u32); g_logged++; } }
    }
    __imp__sub_820F6FF0(ctx, base);
}

// ---------------------------------------------------------------- match-start inbound spot behind the basket
// sub_82102000(?, player): the "behind the baseline" spot of cMoveToInbound.  It keeps the player's own court z (only
// staying 1.5 m clear of the basket support), so from the side line at half court he ends up in the corner.  During the
// match-start window his AI position is, for the length of this call only, replaced by one beside the basket: the spot
// then comes out 1.5 m from the basket support.  The spot is left in player+0x110E0 by the function.
extern "C" PPC_FUNC(__imp__sub_82102000);
static bool DemoSizes(); static void CourtSizes(bool open);
PPC_FUNC(sub_82102000)
{
    uint32_t p = ctx.r4.u32; uint64_t until = g_msUntil.load();
    if (NbashRoamActive() && NbashRoamPlayTest())
    {   // v320 demo game under free roam: the inbound spot is worked out on the REAL court (the sizes are opened to 200 m for you)
        const bool sw = !DemoSizes() && !g_courtOpened.empty(); if (sw) CourtSizes(false);
        __imp__sub_82102000(ctx, base);
        if (sw) CourtSizes(true);
        static int n = 0; if (n++ < 6 && Guest(p)) Log("[demo] inbound spot for %08X: world %.2f %.2f\n", p, RF(p + 0x110E0), RF(p + 0x110E8));
        return;
    }
    if (!(Baseline() && until && NbashMs() < until && Guest(p))) { __imp__sub_82102000(ctx, base); return; }
    uint32_t court = CourtOf(p);
    uint32_t o0 = R32(p + kPos), o1 = R32(p + kPos + 4), o2 = R32(p + kPos + 8);
    float x = RF(p + kPos), y = RF(p + kPos + 4), z = RF(p + kPos + 8), cz0 = 0;
    bool ok = Convert(ctx, base, court, true, x, y, z);
    if (ok) { cz0 = z; z = Env("NBASH_INBOUND_SIDE", 1.0f) * 0.4f; ok = Convert(ctx, base, court, false, x, y, z); }
    if (ok) { WF(p + kPos, x); WF(p + kPos + 8, z); }
    __imp__sub_82102000(ctx, base);
    W32(p + kPos, o0); W32(p + kPos + 4, o1); W32(p + kPos + 8, o2);
    if (ok)
    {
        float tx = RF(p + 0x110E0), ty = RF(p + 0x110E4), tz = RF(p + 0x110E8), sx = tx, sy = ty, sz = tz;
        Convert(ctx, base, court, true, sx, sy, sz);
        if (!g_tpHave.load()) Log("[drivecam] match-start inbound spot for %08X: court (%.2f, %.2f) instead of z %.2f (world %.2f, %.2f)\n", p, sx, sz, cz0, tx, tz);
        g_tpX = tx; g_tpZ = tz; g_tpHave = true;
    }
}

// ---------------------------------------------------------------- no full-court press
// The Block: the extra arguments of the first walk order each person got (f3 / f4 = the game's speed values, r5..r7), reused below
static double g_npcF3[5], g_npcF4[5]; static uint32_t g_npcR3[5], g_npcR5[5], g_npcR6[5], g_npcR7[5]; static bool g_npcOrderHave[5];
// 6 Dec 2026 (user: the left stick must turn him to any direction): the game puts the real basket back into pl+0x111D0 every frame
// (traced), so free roam's "basket ahead of you" is also written right inside the two functions that read it for turning him:
// sub_820EB388(?, player) (basket - position, the facing-up vector) and sub_820FBE68(?, player). Written just before they run.
std::atomic<uint32_t> g_aimPl{0}; std::atomic<float> g_aimX{0}, g_aimZ{0}; std::atomic<bool> g_aimOn{false};
static void AimPut(uint32_t p)
{
    if (!g_aimOn.load() || !NbashRoamActive() || p != g_aimPl.load() || !Guest(p)) return;
    float x = g_aimX.load(), y = 3.05f, z = g_aimZ.load(); uint32_t a, b, c; memcpy(&a, &x, 4); memcpy(&b, &y, 4); memcpy(&c, &z, 4);
    W32(p + 0x111D0, a); W32(p + 0x111D4, b); W32(p + 0x111D8, c);
    static int n = 0; if (n < 3) { n++; Log("[walk] basket ahead written inside the facing code for %08X\n", p); }
}
extern "C" PPC_FUNC(__imp__sub_820EB388);
PPC_FUNC(sub_820EB388) { AimPut(ctx.r4.u32); __imp__sub_820EB388(ctx, base); }
// v318 (11 Dec 2026, user: "the head locks on to a target" while running): a hardware watch on his basket target while he ran showed
// one more reader, twice every frame - sub_82185690 (through sub_82192410 and sub_821866F0), with the game's REAL basket back in the
// target by then: his head and upper body turned to that basket wherever he ran. The free-roam target (60 m ahead of where he goes)
// is put in for it as well, before and after (whatever it leaves behind is ours again).
static void AimPutMe()
{
    uint32_t p = g_aimPl.load(); if (!p || !g_aimOn.load() || !NbashRoamActive() || !Guest(p)) return;
    float x = g_aimX.load(), y = 3.05f, z = g_aimZ.load(); uint32_t a, b, c; memcpy(&a, &x, 4); memcpy(&b, &y, 4); memcpy(&c, &z, 4);
    W32(p + 0x111D0, a); W32(p + 0x111D4, b); W32(p + 0x111D8, c);
}
// v320 (12 Dec 2026, user: demo games on the courts while you walk up to other ballers). Free roam opens the court's size values to
// 200 m so you can walk anywhere - and the game's own play then puts its inbound spot 200 m away and stops (tested with the old
// nbash_roamplay switch). With demo play on, the sizes are the REAL ones for everything the game does, and are opened only for the
// length of each per-player call that is working on YOU (found with a hardware watch on a size value: these are the calls that read it).
bool NbashRoamPlayTest();
// The crew lead - the baller you walk up to for the challenge - stays out of the demo game: he waits at the side like before.
static bool DemoLead(uint32_t pl)
{
    // (tested on the home court: with the leads stood aside the three left on the court stopped playing - one dribbled on the spot. So
    //  everybody plays, and you walk up to the lead where he is; a file "nbash_demolead" stands the leads aside again.)
    static const bool aside = GetFileAttributesA("nbash_demolead") != INVALID_FILE_ATTRIBUTES; if (!aside) return false;
    static uint32_t cPl[8], cAns[8]; static int cN = 0; static uint64_t cAt = 0;
    if (NbashMs() - cAt > 3000) { cAt = NbashMs(); cN = 0; }
    for (int k = 0; k < cN; k++) if (cPl[k] == pl) return cAns[k] != 0;
    uint32_t ch = Guest(pl) ? R32(pl + 0x119B0) : 0, id = Guest(ch) ? R32(ch + 0x68) : 0; bool NbashBlockIsCrewLead(uint32_t); bool a = id && NbashBlockIsCrewLead(id);
    if (cN < 8) { cPl[cN] = pl; cAns[cN++] = a; }
    return a;
}
// (v320, later the same night: the per-call opening found most of the readers but not the one that keeps YOU on the court - you stopped
//  at the lines on the home court. Turned round: the sizes stay opened as free roam always had them, and the REAL ones are put in only
//  for the game's inbound-spot call, the one thing the demo game could not do without them. A file "nbash_demowrap" = the first way.)
static bool DemoSizes() { return NbashRoamActive() && NbashRoamPlayTest() && !g_courtOpened.empty(); }   // (v320l: with the court's own point test wrapped too, you walk off the court freely while the game keeps the real sizes)

static int g_openLo = -1, g_openHi = -1;   // research: entries always left open (file "nbash_openmask" = "<first> <last>")
static void CourtSizes(bool open) { int i = 0; for (auto& c : g_courtOpened) { bool o = open || (i >= g_openLo && i <= g_openHi); i++; float v = o ? 200.0f * (c.orig > 12.5f ? 2.0f : 1.0f) : c.orig; if (c.now != v) { c.now = v; uint32_t u; memcpy(&u, &v, 4); W32(c.addr, u); } } }
static int WhoIs(PPCContext& ctx, const char* fn)
{   // 1 = this call is about you, 0 = about another player / nobody
    uint32_t me = g_user.load(); int reg = 0;
    // (read from the calls themselves: they are handed your character (player +0x119B0) or a part of it - +0x24, +0x2C - or player +0xC)
    uint32_t ch = Guest(me) ? R32(me + 0x119B0) : 0, v = ctx.r3.u32;
    if (Guest(me) && v && ((v >= me && v < me + 0x20) || (Guest(ch) && v >= ch && v < ch + 0x40))) reg = 3;
    // (the team-wide calls read the sizes themselves for each of the team's players: your team's object, 0xB4 before the team pointer)
    if (!reg && Guest(me) && (!strcmp(fn, "sub_82192410") || !strcmp(fn, "sub_82192B88"))) { uint32_t tm = R32(me + kTeam); if (Guest(tm) && v + 0x200 > tm && v < tm + 0x100) reg = 3; }
    // (the court's own "keep this point inside" - sub_8226EF58(court, point, ..): yours when the point is where you stand)
    // (the court's own point tests - sub_822704A8 / sub_82270778 / sub_82136440: yours when a point they are handed is where you stand,
    //  in world or in court metres)
    if (!reg && Guest(me) && (!strcmp(fn, "sub_822704A8") || !strcmp(fn, "sub_82270778") || !strcmp(fn, "sub_82136440")))
    {
        float mx = RF(me + kPos), mz = RF(me + kPos + 8), cx = g_myCourtX, cz = g_myCourtZ;
        for (int k = 3; k <= 6 && !reg; k++)
        {
            uint32_t a = k == 3 ? ctx.r3.u32 : k == 4 ? ctx.r4.u32 : k == 5 ? ctx.r5.u32 : ctx.r6.u32; if (a < 0x40000000u || a >= 0xC0000000u || (a & 3)) continue;
            if (a >= me && a < me + 0x14000) { reg = k; break; }
            float a0 = RF(a), a2 = RF(a + 8);
            if (std::hypot(a0 - mx, a2 - mz) < 0.7f || std::hypot(a0 - cx, a2 - cz) < 0.7f) reg = k;
        }
        static std::map<std::string, int> raw; if (raw[fn]++ < 10) Log("[demo] %s args %08X %08X %08X %08X%s\n", fn, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, reg ? " (yours)" : "");
    }
    { static std::map<std::string, int> seen; if (reg && seen[fn]++ < 2) Log("[demo] %s: you are in r%d\n", fn, reg); }
    return reg ? 1 : 0;
}
#define SIZEWRAP(fn) extern "C" PPC_FUNC(__imp__##fn); PPC_FUNC(fn) { if (!DemoSizes() || g_openLo == -2) { __imp__##fn(ctx, base); return; } static thread_local int depth = 0; (void)depth; bool mine = WhoIs(ctx, #fn) != 0; bool was = g_sizesOpenNow; if (mine && !was) { CourtSizes(true); g_sizesOpenNow = true; DemoPad(true); } __imp__##fn(ctx, base); if (mine && !was) { CourtSizes(false); g_sizesOpenNow = false; DemoPad(false); } }
static void DemoPad(bool on) { uint32_t me = g_user.load(), ch = Guest(me) ? R32(me + 0x119B0) : 0; if (Guest(ch)) W32(ch + 684, on ? 0u : 0xFFFFFFFFu); }
SIZEWRAP(sub_82192410) SIZEWRAP(sub_82192B88) SIZEWRAP(sub_822530F0) SIZEWRAP(sub_82186020) SIZEWRAP(sub_822704A8) SIZEWRAP(sub_82270778) SIZEWRAP(sub_82136440) SIZEWRAP(sub_82247760) SIZEWRAP(sub_82184710) SIZEWRAP(sub_8218C9C0) SIZEWRAP(sub_821866F0)
extern "C" PPC_FUNC(__imp__sub_82185690);
PPC_FUNC(sub_82185690) { AimPutMe(); __imp__sub_82185690(ctx, base); AimPutMe(); }
extern "C" PPC_FUNC(__imp__sub_820FBE68);
PPC_FUNC(sub_820FBE68) { AimPut(ctx.r4.u32); __imp__sub_820FBE68(ctx, base); }
// sub_820EDBE8(player, player, f1 = x, f2 = z, ..): "walk / run to this spot" used by every cMoveTo* class
extern "C" PPC_FUNC(__imp__sub_820EDBE8);
PPC_FUNC(sub_820EDBE8)
{
    {   // The Block (4 Dec 2026): the five other players of the practice set-up are the people of the block. Writing their position
        // does not move them on screen (tried: player+10FE0/110D0/111A0/11A50/11AC0), so every "walk to this spot" order the game gives
        // them is changed to their station (theblock.cpp NbashBlockNpcSpot, court metres -> world).  NBASH_BLOCK_SOLO=0 leaves them alone.
        extern bool NbashBlockMode(); extern bool NbashBlockLaunched(); bool NbashBlockNpcSpot(int, float&, float&);
        static const bool people = !(getenv("NBASH_BLOCK_SOLO") && *getenv("NBASH_BLOCK_SOLO") == '0');
        uint32_t p = ctx.r4.u32, me = g_user.load();
        if (NbashBlockMode() && NbashBlockLaunched() && !NbashRoamActive()) BlockHidePending(ctx, base, p);
        if (people && NbashBlockMode() && NbashBlockLaunched() && Guest(p) && Guest(me) && p != me)
        {
            int i = 0, slot = -1;
            for (auto& a : g_players) { uint32_t pl = a.load(); if (!Guest(pl) || pl == me) continue; if (pl == p) { slot = i; break; } i++; }
            float x, y = 0, z; uint32_t cid = CachedChallengerId(p);
            bool spot = cid ? NbashBlockSpotOfPlayer(cid, x, z) : false;       // a challenger walks to (and stays at) his crew's spot
            if (NbashRoamActive() && NbashRoamPlayTest() && !DemoLead(p)) spot = false;   // (v320: not while he plays in the demo game)
            if (spot) slot = slot < 0 ? 0 : slot;
            if (slot >= 0 && spot && Convert(ctx, base, CourtOf(p), false, x, y, z))
            {
                static int n = 0; if (n < 60) { n++; Log("[theblock] person %d (%08X, r3 %08X): walk order %.2f %.2f -> station %.2f %.2f (f3 %.2f f4 %.2f r5 %08X r6 %08X r7 %u)\n", slot, p, ctx.r3.u32, ctx.f1.f64, ctx.f2.f64, x, z, ctx.f3.f64, ctx.f4.f64, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32); }
                ctx.f1.f64 = double(x); ctx.f2.f64 = double(z);
                if (slot < 5 && !g_npcOrderHave[slot]) { g_npcR3[slot] = ctx.r3.u32; g_npcF3[slot] = ctx.f3.f64; g_npcF4[slot] = ctx.f4.f64; g_npcR5[slot] = ctx.r5.u32; g_npcR6[slot] = ctx.r6.u32; g_npcR7[slot] = ctx.r7.u32; g_npcOrderHave[slot] = true; }
                __imp__sub_820EDBE8(ctx, base);
                return;
            }
        }
    }
    if (g_ovUntil.load() && NbashMs() < g_ovUntil.load() && Guest(ctx.r4.u32) && ctx.r4.u32 == g_inbounder.load())
    {
        // match start: his spot is moved from the corner to beside the basket support (court z = 1.2), as after a made basket
        float x = float(ctx.f1.f64), y = 0, z = float(ctx.f2.f64); uint32_t court = CourtOf(ctx.r4.u32);
        static const float UZ = Env("NBASH_INBOUND_Z", 1.2f);
        if (Convert(ctx, base, court, true, x, y, z) && std::fabs(x) > 10.0f)
        {
            float oz = z; z = UZ;
            if (Convert(ctx, base, court, false, x, y, z))
            {
                if (!g_tpHave.load()) Log("[drivecam] match-start inbound spot: court z %.1f -> %.1f (world %.2f, %.2f)\n", oz, UZ, x, z);
                ctx.f1.f64 = double(x); ctx.f2.f64 = double(z);
                g_tpX = x; g_tpZ = z; g_tpHave = true;
            }
        }
    }
    if (NoPress() && g_votes.load() != 0 && NbashHumanOnDefense() == 0)
    {
        uint32_t p = ctx.r4.u32, u = g_user.load();
        if (Guest(p) && Guest(u) && R32(p + kTeam) != R32(u + kTeam))
        {
            float a = float(AttackSign()), keep = Env("NBASH_NOPRESS_LINE", 1.5f);
            float x = float(ctx.f1.f64), y = 0, z = float(ctx.f2.f64); uint32_t court = CourtOf(p);
            if (Convert(ctx, base, court, true, x, y, z) && a * x < keep)      // target is in world coordinates; the half-court line is court x = 0
            {
                float ox = x; x = a * keep;
                if (Convert(ctx, base, court, false, x, y, z))
                {
                    static int n = 0; if (n++ < 12) Log("[drivecam] no press: computer player %08X target court x %.1f -> %.1f (world %.1f, %.1f)\n", p, ox, a * keep, x, z);
                    ctx.f1.f64 = double(x); ctx.f2.f64 = double(z);
                }
            }
        }
    }
    __imp__sub_820EDBE8(ctx, base);
}

// 4 Dec 2026, The Block: lets input.cpp know when the practice court is up
bool NbashRoamActive();
bool NbashPracticeOn() { return g_practice.load() || NbashRoamActive(); }   // The Block court: practice, or story free roam

// The Block: nobody but the user's player on the court (now done in the sub_820F6F48 hook with sub_821833A8).  The game's own hide function sub_821896D0(player, hide) (it logs
// "Player is already Hidden" / "Expose the hidden Player"; flag byte at player+0x13DD8) takes a player out of the scene lists.
// Called once for each of the other five players when the Block court is up.  Also (research) logs every float in the court
// object that looks like a court half-size, to find the walking boundary.
extern "C" PPC_FUNC(__imp__sub_821896D0);
void NbashBlockWalkPeople(PPCContext& ctx, uint8_t* base, uint32_t me)
{
    if (!NbashRoamActive()) BlockHidePending(ctx, base, me);     // (practice court only - free roam hides nobody)
    { void NbashBlockDumpImage(uint8_t*); NbashBlockDumpImage(base); }
    {   // 5 Dec 2026: the court's crowd spots (world) -> court frame, with the game's own conversion, for theblock.cpp to pick from
        bool NbashBlockCrowdPending(std::vector<float>& world); void NbashBlockCrowdCourt(const std::vector<float>& c);
        std::vector<float> w;
        if (NbashBlockCrowdPending(w))
        {
            std::vector<float> c; uint32_t court = CourtOf(me);
            for (size_t i = 0; i + 2 < w.size(); i += 3) { float x = w[i], y = 0, z = w[i + 1]; if (Convert(ctx, base, court, true, x, y, z)) { c.push_back(x); c.push_back(z); c.push_back(w[i + 2]); } }
            NbashBlockCrowdCourt(c);
        }
    }
    {   // 5 Dec 2026: where each challenger really stands goes to theblock.cpp (his crew's spot follows him). Walk orders do not move
        // anyone but the user on the practice court (tested: re-sent every 0.7 s with the game's own arguments, nobody moved).
        void NbashBlockChallengerAt(uint32_t id, float x, float z);
        if (NbashRoamActive())
        {   // 5 Dec 2026, story free roam: the players' animation states. Every character has an EA ANT signal table; the user's is known
            // (the pad drives it). Where it hangs off the player is learnt once from the user, then every other player gets the story's
            // idle signals instead of the basketball ones (NBASH_ROAM_SIGS = name=value,... ; default below).
            uint32_t NbashLatestPadTable(); float NbashTableSignal(uint32_t, const char*, float); void NbashTableSignalsLog(uint32_t, const char*);
            static int tblWhere = -1; static uint32_t tblOff = 0, tblSub = 0, tblSub2 = 0, tblDelta = 0;   // where: 0 player+off, 1 character+off, 2 *(character+sub)+off
            uint32_t myTbl = NbashLatestPadTable();
            if (tblWhere < 0 && Guest(myTbl))
            {
                uint32_t ch = R32(me + 0x119B0);
                for (uint32_t o = 0; o < 0x14000 && tblWhere < 0; o += 4) if (R32(me + o) == myTbl) { tblWhere = 0; tblOff = o; }
                if (Guest(ch)) for (uint32_t o = 0; o < 0x3000 && tblWhere < 0; o += 4) if (R32(ch + o) == myTbl) { tblWhere = 1; tblOff = o; }
                if (Guest(ch)) for (uint32_t so = 0; so < 0x800 && tblWhere < 0; so += 4)
                { uint32_t q = R32(ch + so); if (!Guest(q) || (q & 3)) continue; for (uint32_t o = 0; o < 0x800 && tblWhere < 0; o += 4) if (R32(q + o) == myTbl) { tblWhere = 2; tblSub = so; tblOff = o; } }
                if (tblWhere < 0)
                {   // 2 levels down from the character, pointing into the table's object (up to 0x2000 before it)
                    for (uint32_t so = 0; so < 0x800 && tblWhere < 0; so += 4)
                    {
                        uint32_t q = R32(ch + so); if (!Guest(q) || (q & 3)) continue;
                        for (uint32_t o2 = 0; o2 < 0x400 && tblWhere < 0; o2 += 4)
                        {
                            uint32_t q2 = R32(q + o2); if (!Guest(q2) || (q2 & 3)) continue;
                            for (uint32_t o = 0; o < 0x400 && tblWhere < 0; o += 4) if (R32(q2 + o) == myTbl) { tblWhere = 3; tblSub = so; tblSub2 = o2; tblOff = o; }
                        }
                    }
                }
                if (tblWhere < 0 && Guest(ch)) { tblWhere = 4; tblDelta = myTbl - ch; }   // last resort: the same distance from the character (checked per player)
                static int tries = 0; if (tblWhere >= 0 || ++tries == 200) Log("[roamsig] signal table %08X of the user: %s +%X +%X\n", myTbl, tblWhere == 0 ? "player" : tblWhere == 1 ? "character" : tblWhere == 2 ? "character sub-object" : tblWhere == 3 ? "character sub-sub-object" : tblWhere == 4 ? "same distance from the character" : "NOT FOUND", tblSub, tblWhere == 4 ? tblDelta : tblOff);
                if (tblWhere < 0 && tries >= 200) tblWhere = 99;
            }
            auto tableOf = [&](uint32_t pl) -> uint32_t {
                uint32_t ch = R32(pl + 0x119B0);
                if (tblWhere == 0) return R32(pl + tblOff);
                if (tblWhere == 1 && Guest(ch)) return R32(ch + tblOff);
                if (tblWhere == 2 && Guest(ch) && Guest(R32(ch + tblSub))) return R32(R32(ch + tblSub) + tblOff);
                if (tblWhere == 3 && Guest(ch) && Guest(R32(ch + tblSub)) && Guest(R32(R32(ch + tblSub) + tblSub2))) return R32(R32(R32(ch + tblSub) + tblSub2) + tblOff);
                if (tblWhere == 4 && Guest(ch)) { uint32_t t = ch + tblDelta; return NbashTableSignal(t, "SigSIM_DunkGate_1", NAN) > -1.5f ? t : 0u; }
                return 0; };
            static std::vector<std::pair<std::string, float>> sigs = [] {
                std::vector<std::pair<std::string, float>> v; const char* e = getenv("NBASH_ROAM_SIGS");
                std::string spec = e && *e ? e : "";     // (empty: the story poses below)
                size_t a2 = 0; while (a2 < spec.size()) { size_t c = spec.find(',', a2); if (c == std::string::npos) c = spec.size(); std::string t = spec.substr(a2, c - a2); size_t eq = t.find('=');
                    if (eq != std::string::npos) v.push_back({ t.substr(0, eq), (float)atof(t.c_str() + eq + 1) }); a2 = c + 1; }
                return v; }();
            {   // test: nbash_roamsigs (same form as NBASH_ROAM_SIGS) replaces the set while running
                static uint64_t chk = 0; if (NbashMs() - chk > 1000) { chk = NbashMs();
                    if (FILE* f = fopen("nbash_roamsigs", "r")) { char l[512] = {}; if (!fgets(l, sizeof l, f)) l[0] = 0; fclose(f); DeleteFileA("nbash_roamsigs");
                        std::string spec = l; while (!spec.empty() && (spec.back() == '\n' || spec.back() == '\r')) spec.pop_back();
                        sigs.clear(); size_t a2 = 0; while (a2 < spec.size()) { size_t c = spec.find(',', a2); if (c == std::string::npos) c = spec.size(); std::string t = spec.substr(a2, c - a2); size_t eq = t.find('=');
                            if (eq != std::string::npos) sigs.push_back({ t.substr(0, eq), (float)atof(t.c_str() + eq + 1) }); a2 = c + 1; }
                        Log("[roamsig] test set: %s\n", spec.c_str()); } } }
            std::vector<StoryPl> plist; { std::lock_guard lk(g_storyMx); plist = g_storyPl; }
            static uint64_t lastLog = 0; bool logNow = NbashMs() - lastLog > 6000; if (logNow) lastLog = NbashMs();
            if (logNow && Guest(myTbl)) NbashTableSignalsLog(myTbl, "you");
            if (Guest(myTbl))
            {   // you: the story's standing-easy idle when you stand still (no basketball stance in free roam); walking clears it
                // (by the stick, not by moving: the standing idle holds a player in place, so it is let go the moment you push the stick)
                extern std::atomic<uint64_t> g_lastStickAt;
                bool still = NbashMs() - g_lastStickAt.load() > 500;
                {   // (test 6 Dec: a file "nbash_nocab" = never the create-a-baller idle for you - that screen's idle turns the model to
                    //  face the camera; suspected of keeping him turned toward the camera)
                    static bool noCab = false; static uint64_t chk = 0;
                    if (NbashMs() - chk > 1000) { chk = NbashMs(); noCab = GetFileAttributesA("nbash_nocab") != INVALID_FILE_ATTRIBUTES; }
                    NbashTableSignal(myTbl, "SigSIM_CreateBaller_Idle", still && !noCab ? 1.0f : 0.0f);
                    if (noCab) { NbashTableSignal(myTbl, "SigSIM_Idle", still ? 1.0f : 0.0f); NbashTableSignal(myTbl, "SigSIM_Relaxed", 1.0f); }
                }
                NbashTableSignal(myTbl, "SigSIM_CarryBall", 0.0f); NbashTableSignal(myTbl, "SigSIM_BallCarrier", 0.0f); NbashTableSignal(myTbl, "SigSIM_PracticeMode", 0.0f);
                // v319 (12 Dec 2026 00:25, user: "he's still running with his hands out like he's waiting for a pass"): read from his own
                // signal table while he ran on the home court - SigSIM_Pass_Run = 1 (the run of a player a pass is coming to: both hands
                // out in front). Nobody passes to you in free roam: it is kept off, so he runs with his arms swinging.
                NbashTableSignal(myTbl, "SigSIM_Pass_Run", 0.0f);
                if (NbashRoamPlayTest()) DemoInboundWatch(ctx, base);
                if (NbashRoamPlayTest()) for (const char* nm : { "SigSIM_OnDefense", "SigSIM_OnOffense", "SigSIM_Marking", "SigSIM_InteractFront", "SigSIM_InteractLeft", "SigSIM_InteractRight", "SigSIM_InteractBack", "SigSIM_PadToTarget" }) NbashTableSignal(myTbl, nm, 0.0f);   // (v320: a demo game is on - no defensive stance for you)
                {   // recruit court (walked by hand, the game holds him as the inbounder): the walk / run cycle is asked for with the same
                    // signals the game sets when it walks him itself after recruiting (SigPAD_Locomotion, SigPAD_Walk, stick magnitude, speed)
                    bool NbashRecruitAlone(); extern std::atomic<int> g_stickX, g_stickY, g_stickRT;
                    if (true)
                    {   // 6 Dec 2026 (user: the left stick only walks him straight back and forth, he keeps facing the ball - he must turn
                        // smoothly to any direction he is pushed). Traced (nbash_walktrace): the game moved him the right way but kept his
                        // heading fixed (180 the whole time) - he strafed and backpedalled facing the ball. Now his heading (+0x74, degrees,
                        // same convention as the walk code: atan2(-dx, -dz)) turns toward the camera-relative stick direction at up to
                        // 720 deg/s (eased), and is held every frame so nothing turns him back toward the ball; the stick is reported to the
                        // animation as straight ahead, so he walks / runs forward instead of side-stepping or backpedalling.
                        bool NbashBlockCamDir(float&, float&);
                        static float hdg = NAN; static uint64_t lastT = 0; uint64_t t = NbashMs(); float dt = lastT ? std::min(0.1f, (t - lastT) / 1000.0f) : 0.0f; lastT = t;
                        float sx = g_stickX.load() / 32767.0f, sy = g_stickY.load() / 32767.0f, mag = std::min(1.0f, std::hypot(sx, sy)), fx, fz;
                        uint32_t ch = R32(me + 0x119B0);
                        if (Guest(ch))
                        {
                            float cur = RF(ch + 0x74); if (std::isnan(hdg)) hdg = std::isfinite(cur) && std::fabs(cur) < 1000.0f ? cur : 0.0f;
                            bool moving = mag > 0.25f;
                            if (moving && NbashBlockCamDir(fx, fz))
                            {
                                float wx = fx * sy + (-fz) * sx, wz = fz * sy + fx * sx;
                                float want = std::atan2(-wx, -wz) * 57.29578f;
                                // v318 (11 Dec 2026 23:26, user: "the way he runs in the beginning is not right"): from a standstill the heading
                                // was eased round from wherever he last faced (12 / s, 720 deg / s at most), so the first steps of a run went
                                // sideways or backwards while his body came round. A start from standing takes the stick's direction at once;
                                // changes while already moving are still eased (a little quicker: 16 / s, 1080 deg / s).
                                static uint64_t lastMoveAt = 0; uint64_t tm = NbashMs();
                                if (tm - lastMoveAt > 200) hdg = want;
                                lastMoveAt = tm;
                                float d = want - hdg; while (d > 180.0f) d -= 360.0f; while (d < -180.0f) d += 360.0f;
                                float step = std::clamp(d * std::min(1.0f, 16.0f * dt), -1080.0f * dt, 1080.0f * dt);
                                hdg += step; while (hdg < 0) hdg += 360.0f; while (hdg >= 360.0f) hdg -= 360.0f;
                            }
                            {   // test: a file "nbash_sethdg" holding degrees sets the heading (he stands that way until he walks)
                                static uint64_t chk2 = 0; if (NbashMs() - chk2 > 500) { chk2 = NbashMs(); if (FILE* f = fopen("nbash_sethdg", "r")) { float v = 0; if (fscanf(f, "%f", &v) == 1) hdg = v; fclose(f); DeleteFileA("nbash_sethdg"); Log("[walk] heading set to %.0f\n", hdg); } }
                            }
                            uint32_t u0; memcpy(&u0, &hdg, 4); W32(ch + 0x74, u0);
                            {   // (6 Dec, traced) the body really faces along the gameplay facing vector pl+0x11160 / +0x11168 (x, z; copied to
                                // character +0x12E0 / +0x12E8, and the player's matrix row 0 follows it) - +0x74 alone did not turn him. The
                                // vector is written every frame from the smoothed heading, so he faces where he walks and nothing turns him away.
                                // (tested 6 Dec: writing that vector or +0x74 changed nothing - the game rebuilds them. What really turns him is
                                //  the basket he attacks, pl+0x111D0 (x, y, z world): a controlled player always faces up his basket (standing he
                                //  faced it whichever way the camera looked; walking away from it he back-pedalled). Poking it turned him. So in
                                //  free roam "his basket" is kept 60 m ahead of him in the direction he should face - he faces where he walks.)
                                static const bool aim = !(getenv("NBASH_ROAM_FACEAIM") && *getenv("NBASH_ROAM_FACEAIM") == '0');
                                {   // trace: what the game left in his basket target since our last write (every 2 s while walktrace is on)
                                    static float lastX = 0; static uint64_t lt = 0; float gx = RF(me + 0x111D0), gz = RF(me + 0x111D8);
                                    if (GetFileAttributesA("nbash_walktrace") != INVALID_FILE_ATTRIBUTES && NbashMs() - lt > 300) { lt = NbashMs(); Log("[walk] basket target found %.2f %.2f (we wrote x %.2f)\n", gx, gz, lastX); }
                                    lastX = RF(me + kPos) - std::sin(hdg / 57.29578f) * 60.0f;
                                }
                                if (aim)
                                {
                                    extern std::atomic<uint32_t> g_aimPl; extern std::atomic<float> g_aimX, g_aimZ; extern std::atomic<bool> g_aimOn;
                                    // v317 (11 Dec 2026 23:06, user: "the walking is messed up on the gym court free roam" - he walked BACKWARDS there):
                                    // the heading comes from the camera in COURT metres, his basket target is in WORLD metres. On the home court
                                    // the two frames agree; the Franklin gym's world is turned half round (court = -(x + 0.134), 7.355 - z), so
                                    // the target sat 60 m BEHIND him and he back-pedalled. The direction is turned into world with the court's
                                    // own convert (measured: one metre along world x -> which way in court x).
                                    static float wsign = 1.0f; static uint64_t wsAt = 0;
                                    if (NbashMs() - wsAt > 2000)
                                    {
                                        wsAt = NbashMs(); uint32_t crt = CourtOf(me); float ax = RF(me + kPos), ay = 0, az = RF(me + kPos + 8), bx = ax + 1.0f, by = 0, bz = az;
                                        if (Convert(ctx, base, crt, true, ax, ay, az) && Convert(ctx, base, crt, true, bx, by, bz))
                                        { float ns = (bx - ax) < 0 ? -1.0f : 1.0f; if (ns != wsign) Log("[walk] court frame is %s the world here - facing target turned to match\n", ns < 0 ? "turned half round against" : "the same way as"); wsign = ns; }
                                    }
                                    { float r0 = hdg / 57.29578f; float px0 = RF(me + kPos), pz0 = RF(me + kPos + 8); g_aimX = px0 - wsign * std::sin(r0) * 60.0f; g_aimZ = pz0 - wsign * std::cos(r0) * 60.0f; g_aimPl = me; g_aimOn = true; }
                                    float r = hdg / 57.29578f, vx = -wsign * std::sin(r), vz = -wsign * std::cos(r);
                                    float px = RF(me + kPos), py = RF(me + kPos + 4), pz = RF(me + kPos + 8);   // world
                                    float tx = px + vx * 60.0f, ty = 3.05f, tz = pz + vz * 60.0f; uint32_t a, b, c2; memcpy(&a, &tx, 4); memcpy(&b, &ty, 4); memcpy(&c2, &tz, 4);
                                    W32(me + 0x111D0, a); W32(me + 0x111D4, b); W32(me + 0x111D8, c2);
                                    // (tested 6 Dec: also moving the other copy +0x11000 or the defended basket +0x111B0 broke the walking turn)
                                }
                            }
                            {   // test: a file "nbash_dfa" holding a number k: SigDRV_DesiredFacingAngle is written every frame from the heading
                                // (k=1: radians of the heading, 2: minus it, 3: heading - 90, 4: 90 - heading, 5: +180), 0 = leave it to the game
                                static int k = 0; static uint64_t chk = 0;
                                if (NbashMs() - chk > 1000) { chk = NbashMs(); if (FILE* f = fopen("nbash_dfa", "r")) { if (fscanf(f, "%d", &k) != 1) k = 0; fclose(f); DeleteFileA("nbash_dfa"); Log("[walk] facing test %d\n", k); } }
                                float r = hdg / 57.29578f, v = NAN;
                                if (k == 1) v = r; else if (k == 2) v = -r; else if (k == 3) v = r - 1.5708f; else if (k == 4) v = 1.5708f - r; else if (k == 5) v = r + 3.14159f; else if (k == 6) v = 3.14159f - r;
                                if (k && !std::isnan(v)) { while (v > 3.14159f) v -= 6.28318f; while (v < -3.14159f) v += 6.28318f; NbashTableSignal(myTbl, "SigDRV_DesiredFacingAngle", v); }
                            }
                            if (moving)
                            {
                                NbashTableSignal(myTbl, "SigPAD_Lstick_Forward", 1.0f); NbashTableSignal(myTbl, "SigPAD_Lstick_FrontLeft", 0.0f);
                                NbashTableSignal(myTbl, "SigPAD_Lstick_FrontRight", 0.0f); NbashTableSignal(myTbl, "SigPAD_Lstick_Back", 0.0f);
                            }
                        }
                    }
                    bool NbashRoamHandWalk();
                    if (NbashRoamHandWalk())
                    {
                        float sx = g_stickX.load() / 32767.0f, sy = g_stickY.load() / 32767.0f, mag = std::min(1.0f, std::hypot(sx, sy)); bool moving = mag > 0.25f, run = moving && g_stickRT.load() > 100;
                        NbashTableSignal(myTbl, "SigPAD_Locomotion", moving ? 1.0f : 0.0f);
                        NbashTableSignal(myTbl, "SigPAD_Walk", moving && !run ? 1.0f : 0.0f);
                        NbashTableSignal(myTbl, "SigPAD_Lstick_Forward", moving ? 1.0f : 0.0f);
                        NbashTableSignal(myTbl, "SigDRV_LeftStickMag", moving ? mag : 0.0f);
                        NbashTableSignal(myTbl, "SigDRV_PlayerSpeed", moving ? (run ? 1.0f : 0.5f) : 0.0f);
                        if (moving) NbashTableSignal(myTbl, "SigSIM_Idle", 0.0f);
                    }
                }
            }
            for (auto& q : plist)
            {
                uint32_t pl = q.pl; if (!Guest(pl) || pl == me) continue;   // (the ballers hanging around too: no crouch)
                uint32_t t = tableOf(pl); if (!Guest(t)) continue;
                if (!sigs.empty()) for (auto& [n, v] : sigs) NbashTableSignal(t, n.c_str(), v);
                else
                {   // the story's own idles (the animations the story's front-end scenes and its people on the courts use), one per person,
                    // picked from his database id so he keeps it: standing easy, arms folded, leaning back, leaning on one side.
                    // Nothing of basketball: no ball carried, no ball-carrier stance.
                    static const char* kPose[4] = { "SigSIM_CreateBaller_Idle", "SigSIM_Crowd_Sitting", "SigSIM_Crowd_LeanBack", "SigSIM_Crowd_LeanLeft" };
                    uint32_t ch = R32(pl + 0x119B0); uint32_t id = Guest(ch) ? R32(ch + 0x68) : pl >> 4;
                    // (tested 5 Dec: standing easy and arms folded play on every player; the two lean poses did not take on all of them,
                    //  so they are kept for when they do: NBASH_ROAM_LEANS=1)
                    // (5 Dec, research: the story's own recruit scene has SigSIM_CreateBaller_Idle + SigSIM_Idle + SigSIM_Relaxed on every
                    //  recruit, and SigSIM_Crowd_LeanBack on top for the one leaning on the fence - the lean needs the idle with it)
                    // The idle only picks its pose when it starts, so for the first passes after a person gets his pose the idles are off
                    // (tested 5 Dec: then the lean plays)
                    (void)id; int pose = 0, age = 99;
                    if (NbashRoamPlayTest())
                    {   // v321 (12 Dec 2026): who the game treats as "played by the pad" is one number in each character (+684: the pad's
                        // number, -1 = the computer's - read in the game's own class choice, sub_821236A0). The game hands that number to
                        // whichever of your team has the ball, and that team mate then waited for buttons: he stood holding the ball and
                        // the demo game stopped. While a demo game is on the number stays with YOU and every other player is the computer's.
                        uint32_t och = R32(pl + 0x119B0), mch = R32(me + 0x119B0);
                        if (Guest(och) && R32(och + 684) != 0xFFFFFFFFu) { static int n = 0; if (n++ < 12) Log("[demo] player %u is the computer's again (pad number was %d)\n", R32(och + 0x68), (int)R32(och + 684)); W32(och + 684, 0xFFFFFFFFu); }
                        // (third run: with the number on you, your team mate with the ball got class 41 and "pass" over and over - the
                        //  game wants its human player to have the ball - and stood there. So for the game's thinking NOBODY is the
                        //  pad's: your number is -1 too, and it is put on only inside the calls that work on you - see SIZEWRAP.)
                        if (Guest(mch) && !g_sizesOpenNow && R32(mch + 684) != 0xFFFFFFFFu) W32(mch + 684, 0xFFFFFFFFu);
                    }
                    if (NbashRoamPlayTest())
                    {   // v320 demo play: the standing idles hold a player where he is - the players of the demo game get none of them
                        // (the crew lead you walk up to keeps his)
                        static std::map<uint32_t, bool> cleared; bool lead = DemoLead(pl);
                        if (!lead) { if (!cleared[pl]) { cleared[pl] = true; for (const char* nm : { "SigSIM_CreateBaller_Idle", "SigSIM_Crowd_Sitting", "SigSIM_Crowd_LeanBack", "SigSIM_Crowd_LeanLeft", "SigSIM_Challenge", "SigSIM_Celebrate_Dejected", "SigSIM_Idle", "SigSIM_Relaxed" }) NbashTableSignal(t, nm, 0.0f); } continue; }
                    }
                    { std::lock_guard lk(g_roamPoseMx); auto it = g_roamPose.find(pl); if (it != g_roamPose.end()) { pose = it->second; age = g_roamPoseAge[pl]++; } }
                    const float on = age < 12 ? 0.0f : 1.0f;
                    // pose 0 standing easy, 1 leaning back (fence), 2 slumped stand (Celebrate_Dejected), 3 arms folded (SigSIM_Challenge)
                    NbashTableSignal(t, kPose[0], on); NbashTableSignal(t, kPose[1], 0.0f); NbashTableSignal(t, kPose[2], pose == 1 ? 1.0f : 0.0f); NbashTableSignal(t, kPose[3], 0.0f);
                    NbashTableSignal(t, "SigSIM_Challenge", pose == 3 ? 1.0f : 0.0f); NbashTableSignal(t, "SigSIM_Celebrate_Dejected", pose == 2 ? 1.0f : 0.0f);
                    NbashTableSignal(t, "SigSIM_Idle", on);
                    NbashTableSignal(t, "SigSIM_CarryBall", 0.0f); NbashTableSignal(t, "SigSIM_BallCarrier", 0.0f); NbashTableSignal(t, "SigSIM_PracticeMode", 0.0f);
                    NbashTableSignal(t, "SigSIM_Relaxed", on);
                }
                static int logged = 0; if (logNow && logged < 60) { logged++; char tag[48]; snprintf(tag, sizeof tag, "player %08X", pl); NbashTableSignalsLog(t, tag); }
            }
        }
        if (NbashRoamActive())
        {   // the recruit court's two stand-in team mates (blockmode.cpp) are taken out of the scene with the game's own HidePlayer
            bool NbashRecruitStandIn(uint32_t);
            static uint32_t hidden[4]; static int nHidden = 0; static uint64_t worldAt = 0;
            std::vector<StoryPl> list; { std::lock_guard lk(g_storyMx); list = g_storyPl; }
            if (list.empty()) { nHidden = 0; worldAt = NbashMs(); }
            for (auto& q : list)
            {
                uint32_t pl = q.pl; if (!Guest(pl) || pl == me) continue;
                uint32_t ch = R32(pl + 0x119B0); if (!Guest(ch) || !NbashRecruitStandIn(R32(ch + 0x68))) continue;
                bool done = false; for (int k = 0; k < nHidden; k++) if (hidden[k] == pl) done = true;
                if (done || nHidden >= 4) continue;
                uint32_t t = R32(ch + 16); if (!Guest(t)) continue;
                uint32_t mgr = R32(t + 12);
                if (!Guest(mgr) || R32(mgr) < 0x82000000 || R32(mgr) >= 0x83000000 || !Guest(R32(t + 40)) || !Guest(R32(t + 44)) || !Guest(R32(t + 60)) || !Guest(R32(t + 64)) || !Guest(R32(t + 124))) continue;
                hidden[nHidden++] = pl;
                PPCContext c = ctx; c.r3.u64 = ch; g_blockHiding = true; __imp__sub_821833A8(c, base); g_blockHiding = false;
                Log("[recruit] stand-in %u hidden\n", R32(ch + 0x68));
            }
        }
        if (NbashRoamActive())
        {   // the recruit court: you are alone on your team, so the game holds you out of bounds to take the ball out and never lets go.
            // There you are walked by hand: the stick (camera-relative) moves every copy of your position, 2.2 m/s, 5 m/s with RT held.
            bool NbashRecruitRoam(); bool NbashBlockCamDir(float&, float&);
            extern std::atomic<int> g_stickX, g_stickY, g_stickRT;
            static uint64_t lastT = 0; uint64_t t = NbashMs(); float dt = lastT ? std::min(0.1f, (t - lastT) / 1000.0f) : 0.0f; lastT = t;
            float sx = g_stickX.load() / 32767.0f, sy = g_stickY.load() / 32767.0f, mag = std::hypot(sx, sy), fx, fz;
            uint32_t ch = R32(me + 0x119B0);
            bool NbashRoamHandWalk();
            if (NbashRoamHandWalk() && mag > 0.25f && Guest(ch) && NbashBlockCamDir(fx, fz))
            {
                float rx = -fz, rz = fx;      // right of the camera (same convention as the screen projection)
                // (6 Dec: everywhere in free roam now; a light push walks slower, RT runs)
                float dx = (fx * sy + rx * sx) / mag, dz = (fz * sy + rz * sx) / mag, sp = g_stickRT.load() > 100 ? 5.0f : 2.2f * std::clamp((mag - 0.25f) / 0.6f + 0.35f, 0.35f, 1.0f);
                uint32_t court = CourtOf(me);
                float px = RF(me + kPos), py = RF(me + kPos + 4), pz = RF(me + kPos + 8), cx = px, cy = py, cz = pz;
                if (Convert(ctx, base, court, true, cx, cy, cz))
                {
                    cx += dx * sp * dt; cz += dz * sp * dt;
                    float wx = cx, wy = 0, wz = cz;
                    if (Convert(ctx, base, court, false, wx, wy, wz))
                    {
                        auto put = [&](uint32_t o) { if (!Guest(o)) return; uint32_t ux2, uz2; memcpy(&ux2, &wx, 4); memcpy(&uz2, &wz, 4); W32(o, ux2); W32(o + 8, uz2); };
                        for (uint32_t k : { 0xA0u, 0xB0u, 0x1200u, 0x12C0u, 0x1E50u, 0x1E80u }) put(ch + k);
                        put(R32(ch + 0x18) + 0x130); put(R32(ch + 0x348) + 0x2C0); put(R32(ch + 0x354) + 0x2C0); put(R32(ch + 0x38C) + 0x70);
                        for (uint32_t k : { 0x10u, 0x5F0u, 0x600u, 0x610u, 0x630u }) put(R32(ch + 0x394) + k);
                        for (uint32_t k : { 0x10FE0u, 0x110D0u, 0x111A0u, 0x11A50u, 0x11AC0u }) put(me + k);
                        // (his heading is turned smoothly toward this direction in the signal block - NbashBlockWalkPeople)
                    }
                }
            }
        }
        if (NbashRoamActive())
        {   // 6 Dec 2026 (user: a realistic opening to walk out through the fence, not a fake one): the venue's fences have no collision of
            // their own, so free roam keeps you on your side of each fence run (theblock.cpp NbashBlockFence, measured from the fence art):
            // if a step would take you through one, or closer than 0.35 m to the wire, you are put back on the side you came from and slide
            // along it. Where the art has an opening there is no run, so that is where you walk out.
            bool NbashBlockFence(std::vector<std::array<float, 4>>&);
            static std::vector<std::array<float, 4>> fence; static uint64_t fenceAt = 0;
            if (NbashMs() - fenceAt > 2000) { fenceAt = NbashMs(); NbashBlockFence(fence); }
            static float lx = 0, lz = 0; static bool have = false;
            uint32_t ch = R32(me + 0x119B0); uint32_t court = CourtOf(me);
            float px = RF(me + kPos), py = RF(me + kPos + 4), pz = RF(me + kPos + 8), cx = px, cy = py, cz = pz;
            if (!fence.empty() && Guest(ch) && Convert(ctx, base, court, true, cx, cy, cz))
            {
                if (!have || std::hypot(cx - lx, cz - lz) > 3.0f) { lx = cx; lz = cz; have = true; }    // first look, or a jump (new world)
                const float r = 0.35f; float nx = cx, nz = cz; bool moved = false;
                for (int pass = 0; pass < 2; pass++)
                    for (auto& fr : fence)
                    {
                        float ax = fr[0], az = fr[1], bx = fr[2], bz = fr[3], ex = bx - ax, ez = bz - az, len2 = ex * ex + ez * ez; if (len2 < 1e-4f) continue;
                        float len = std::sqrt(len2), qx = -ez / len, qz = ex / len;                        // the run's normal
                        float sPrev = (lx - ax) * qx + (lz - az) * qz, sNow = (nx - ax) * qx + (nz - az) * qz;
                        float t = ((nx - ax) * ex + (nz - az) * ez) / len2, tc = std::clamp(t, 0.0f, 1.0f);
                        float kx = ax + ex * tc, kz = az + ez * tc, d = std::hypot(nx - kx, nz - kz);
                        bool crossed = false;
                        if ((sPrev > 0) != (sNow > 0) && std::fabs(sPrev - sNow) > 1e-5f)
                        {   // where the step met the run's line - inside the run?
                            float f2 = sPrev / (sPrev - sNow), ix = lx + (nx - lx) * f2, iz = lz + (nz - lz) * f2;
                            float ti = ((ix - ax) * ex + (iz - az) * ez) / len2; crossed = ti >= 0.0f && ti <= 1.0f;
                        }
                        if (!crossed && d >= r) continue;
                        // (tested 6 Dec: putting him back to exactly 0.35 m caught him again every frame, and writing his position every frame
                        //  froze him at the wire - so he goes back to 0.40 m and is left alone until he presses into the fence again)
                        float side = sPrev >= 0 ? 1.0f : -1.0f; const float back = r + 0.05f;
                        if (t > 0.0f && t < 1.0f) { float along = (nx - ax) * (ex / len) + (nz - az) * (ez / len); nx = ax + ex / len * along + qx * side * back; nz = az + ez / len * along + qz * side * back; }
                        else { float ox = nx - kx, oz = nz - kz, ol = std::hypot(ox, oz); if (ol < 1e-4f) { ox = qx * side; oz = qz * side; ol = 1; } nx = kx + ox / ol * back; nz = kz + oz / ol * back; }   // round the end post
                        moved = true;
                    }
                {   // v325: the background game's ballers are solid too (gpu.cpp NbashGhostSpots): you are kept 0.6 m from each
                    bool NbashGhostSpots(std::vector<std::array<float, 2>>&); static std::vector<std::array<float, 2>> gs;
                    if (NbashGhostSpots(gs))
                        for (auto& g : gs)
                        {
                            float ox = nx - g[0], oz = nz - g[1], d = std::hypot(ox, oz); if (d >= 0.55f) continue;
                            if (d < 1e-3f) { ox = lx - g[0]; oz = lz - g[1]; d = std::hypot(ox, oz); if (d < 1e-3f) { ox = 1; oz = 0; d = 1; } }
                            nx = g[0] + ox / d * 0.6f; nz = g[1] + oz / d * 0.6f; moved = true;
                        }
                }
                if (moved)
                {
                    float wx = nx, wy = 0, wz = nz;
                    if (Convert(ctx, base, court, false, wx, wy, wz))
                    {
                        auto put = [&](uint32_t o) { if (!Guest(o)) return; uint32_t ux2, uz2; memcpy(&ux2, &wx, 4); memcpy(&uz2, &wz, 4); W32(o, ux2); W32(o + 8, uz2); };
                        for (uint32_t k : { 0xA0u, 0xB0u, 0x1200u, 0x12C0u, 0x1E50u, 0x1E80u }) put(ch + k);
                        put(R32(ch + 0x18) + 0x130); put(R32(ch + 0x348) + 0x2C0); put(R32(ch + 0x354) + 0x2C0); put(R32(ch + 0x38C) + 0x70);
                        for (uint32_t k : { 0x10u, 0x5F0u, 0x600u, 0x610u, 0x630u }) put(R32(ch + 0x394) + k);
                        for (uint32_t k : { 0x10FE0u, 0x110D0u, 0x111A0u, 0x11A50u, 0x11AC0u }) put(me + k);
                        static int n = 0; if (n++ < 20) Log("[roam] fence: kept you at %.2f %.2f (stepped to %.2f %.2f)\n", nx, nz, cx, cz);
                    }
                    else { nx = cx; nz = cz; }
                }
                lx = nx; lz = nz;
            }
            else have = false;
        }
        if (NbashRoamActive())
        {   // 6 Dec 2026 (user: make steps, curbs and the ramp solid so I can walk up on them): the game keeps everyone at height 0, so
            // free roam sets your height from the venue's ground map (NbashBlockGroundHeight): up a curb, a step or the ramp you rise
            // with it; a rise of more than 0.45 m in one step (a ledge, a table, a wall) stops you like a wall; off an edge you drop.
            // Where the map knows no ground, your height stays as it is. "nbash_noheights" in the game folder turns it off.
            bool NbashBlockGroundHeight(float, float, float&);
            static float roamY = 0.0f, hx = 0, hz = 0; static bool hHave = false; static uint64_t offAt = 0; static bool off = false;
            if (NbashMs() - offAt > 1000) { offAt = NbashMs(); off = GetFileAttributesA("nbash_noheights") != INVALID_FILE_ATTRIBUTES; }
            uint32_t ch = R32(me + 0x119B0); uint32_t court = CourtOf(me);
            float px = RF(me + kPos), py = RF(me + kPos + 4), pz = RF(me + kPos + 8), cx = px, cy = py, cz = pz;
            if (off) g_roamGroundY = 0.0f;
            if (!off && Guest(ch) && Convert(ctx, base, court, true, cx, cy, cz))
            {
                if (!hHave || std::hypot(cx - hx, cz - hz) > 3.0f) { hx = cx; hz = cz; hHave = true; float h0; roamY = NbashBlockGroundHeight(cx, cz, h0) ? h0 : 0.0f; }
                auto TeleportTo = [&](float tx, float tz, bool ok)
                {
                        float wx2 = tx, wy2 = 0, wz2 = tz;
                        if (ok && Convert(ctx, base, court, false, wx2, wy2, wz2))
                        {
                            auto put2 = [&](uint32_t o) { if (!Guest(o)) return; uint32_t a2, c2; memcpy(&a2, &wx2, 4); memcpy(&c2, &wz2, 4); W32(o, a2); W32(o + 8, c2); };
                            for (uint32_t k : { 0xA0u, 0xB0u, 0x1200u, 0x12C0u, 0x1E50u, 0x1E80u }) put2(ch + k);
                            put2(R32(ch + 0x18) + 0x130); put2(R32(ch + 0x348) + 0x2C0); put2(R32(ch + 0x354) + 0x2C0); put2(R32(ch + 0x38C) + 0x70);
                            for (uint32_t k : { 0x10u, 0x5F0u, 0x600u, 0x610u, 0x630u }) put2(R32(ch + 0x394) + k);
                            for (uint32_t k : { 0x10FE0u, 0x110D0u, 0x111A0u, 0x11A50u, 0x11AC0u }) put2(me + k);
                            Log("[roam] teleported to %.2f %.2f\n", tx, tz); px = wx2; pz = wz2; cx = tx; cz = tz; hx = tx; hz = tz; { float h0; roamY = NbashBlockGroundHeight(tx, tz, h0) ? h0 : 0.0f; }
                        }
                };
                {   // test hook: a file "nbash_teleport" with "x z" (court frame) puts you there
                    static uint64_t tpAt = 0;
                    if (NbashMs() - tpAt > 500) { tpAt = NbashMs(); if (FILE* f = fopen("nbash_teleport", "r"))
                    {
                        float tx = 0, tz = 0; bool ok = fscanf(f, "%f %f", &tx, &tz) == 2; fclose(f); DeleteFileA("nbash_teleport");
                        TeleportTo(tx, tz, ok);
                    } }
                    {   bool NbashBlockTakeStepAside(float&, float&); float sx2, sz2; if (NbashBlockTakeStepAside(sx2, sz2)) TeleportTo(sx2, sz2, true); }
                }
                float h = roamY; bool known = NbashBlockGroundHeight(cx, cz, h);
                bool blocked = known && h - roamY > 0.45f;
                float wx = px, wz = pz;
                if (blocked) { float bx = hx, by = 0, bz = hz; if (Convert(ctx, base, court, false, bx, by, bz)) { wx = bx; wz = bz; } cx = hx; cz = hz; }
                else if (known) roamY = h > roamY ? h : std::max(h, roamY - 0.12f);       // up at once, down at a falling pace
                float wy = roamY;
                auto put = [&](uint32_t o) { if (!Guest(o)) return; uint32_t a, b2, c; memcpy(&a, &wx, 4); memcpy(&b2, &wy, 4); memcpy(&c, &wz, 4);
                    W32(o, a); W32(o + 4, b2); W32(o + 8, c); };
                if (blocked || std::fabs(py - wy) > 0.004f)
                {
                    for (uint32_t k : { 0xA0u, 0xB0u, 0x1200u, 0x12C0u, 0x1E50u, 0x1E80u }) put(ch + k);
                    put(R32(ch + 0x18) + 0x130); put(R32(ch + 0x348) + 0x2C0); put(R32(ch + 0x354) + 0x2C0); put(R32(ch + 0x38C) + 0x70);
                    for (uint32_t k : { 0x10u, 0x5F0u, 0x600u, 0x610u, 0x630u }) put(R32(ch + 0x394) + k);
                    for (uint32_t k : { 0x10FE0u, 0x110D0u, 0x111A0u, 0x11A50u, 0x11AC0u }) put(me + k);
                }
                static int nlog = 0; static float lastLogY = -99;
                if (std::fabs(roamY - lastLogY) > 0.1f && nlog < 60) { nlog++; lastLogY = roamY; Log("[roam] ground: height %.2f at %.2f %.2f%s\n", roamY, cx, cz, blocked ? " (too high a step - stopped)" : ""); }
                hx = cx; hz = cz; g_roamGroundY = roamY;
            }
            else { hHave = false; g_roamGroundY = 0.0f; }
        }
        if (NbashRoamActive())
        {   // research (6 Dec 2026, user: he only walks straight back and forth, locks onto the ball): with a file "nbash_walktrace" in the
            // game folder, every 150 ms: where the stick asks to go (camera-relative, court frame), which way he really moved, his
            // heading (+0x74, degrees) and the game's desired facing signal
            static bool on = false; static uint64_t chk = 0, last = 0; static float px = 0, pz = 0;
            if (NbashMs() - chk > 1000) { chk = NbashMs(); on = GetFileAttributesA("nbash_walktrace") != INVALID_FILE_ATTRIBUTES; }
            if (on && NbashMs() - last > 150)
            {
                last = NbashMs(); bool NbashBlockCamDir(float&, float&); extern std::atomic<int> g_stickX, g_stickY;
                float fx = 0, fz = 0; NbashBlockCamDir(fx, fz); float sx = g_stickX.load() / 32767.0f, sy = g_stickY.load() / 32767.0f;
                float wx = fx * sy + (-fz) * sx, wz = fz * sy + fx * sx;
                float cx = RF(me + kPos), cy = RF(me + kPos + 4), cz = RF(me + kPos + 8); Convert(ctx, base, CourtOf(me), true, cx, cy, cz);
                uint32_t ch = R32(me + 0x119B0); float hd = Guest(ch) ? RF(ch + 0x74) : 0;
                uint32_t NbashLatestPadTable(); float NbashTableSignal(uint32_t, const char*, float);
                uint32_t car = g_carrier.load(); float bx = 0, by = 0, bz = 0; bool hb = Guest(car) && CourtPos(ctx, base, car, bx, by, bz);
                uint32_t tb = NbashLatestPadTable(); float dfa = Guest(tb) ? NbashTableSignal(tb, "SigDRV_DesiredFacingAngle", NAN) : NAN;
                Log("[walk] vec pl+11160 %.2f %.2f ch+12E0 %.2f %.2f | mtx pl+11170 %.2f %.2f %.2f | ch+12C8? %.2f %.2f\n", RF(me + 0x11160), RF(me + 0x11168), Guest(ch) ? RF(ch + 0x12E0) : 0, Guest(ch) ? RF(ch + 0x12E8) : 0,
                    RF(me + 0x11170), RF(me + 0x11174), RF(me + 0x11178), Guest(ch) ? RF(ch + 0x1290) : 0, Guest(ch) ? RF(ch + 0x1298) : 0);
                Log("[walk] stick %.2f %.2f -> want %.0f deg | moved %.2f m to %.0f deg | heading %.0f | DFA %.3f rad = %.0f deg | ball dir %.0f deg (atan2(-dx,-dz)) %.0f (atan2(dx,dz))\n", sx, sy, std::atan2(-wx, -wz) * 57.3f,
                    std::hypot(cx - px, cz - pz), std::atan2(-(cx - px), -(cz - pz)) * 57.3f, hd, dfa, dfa * 57.3f,
                    hb ? std::atan2(-(bx - cx), -(bz - cz)) * 57.3f : -999.0f, hb ? std::atan2(bx - cx, bz - cz) * 57.3f : -999.0f);
                px = cx; pz = cz;
            }
        }
        bool NbashRoamPlayTest();
        if (NbashRoamActive())
        {   // 5 Dec 2026 (user: nobody standing around ON the court): in free roam everybody but you stands along the court's edge, at the
            // courtside spots of the court's own crowd data (just outside the lines, 2.5 m apart), facing the court. Placed by writing every
            // copy of his position (the practice-era placement, see below), again whenever he drifts more than 1.5 m off his spot.
            bool NbashBlockSideSpot(int, float&, float&, int&, float&, float&);
            std::vector<StoryPl> list; { std::lock_guard lk(g_storyMx); list = g_storyPl; }
            std::sort(list.begin(), list.end(), [&](const StoryPl& a2, const StoryPl& b2) { return (R32(a2.pl + kTeam) == 0) > (R32(b2.pl + kTeam) == 0); });
            int slot = 0;
            for (auto& q : list)
            {
                uint32_t pl = q.pl; if (!Guest(pl) || pl == me) continue;
                uint32_t ch = R32(pl + 0x119B0); if (!Guest(ch)) continue;
                { bool NbashRecruitStandIn(uint32_t); if (NbashRecruitStandIn(R32(ch + 0x68))) continue; }
                if (NbashRoamPlayTest() && !DemoLead(pl)) continue;   // (v320: the players of the demo game are not stood at the side)
                float hx, hz, ftx = 0, ftz = 0; int pose = 0; if (!NbashBlockSideSpot(slot++, hx, hz, pose, ftx, ftz)) break;
                // (5 Dec, user: different poses like the game does them) - the fence spots lean back; everyone else gets one of the story's
                // idles from his id, so he keeps it: standing easy, leaning back, leaning to the side, arms folded (no sitting - nothing to sit on)
                // (tested 5 Dec: the side lean and the lean back need something to lean on - in the open they lean on air - so away from
                //  the fence a person either stands easy or folds his arms)
                // (tested 5 Dec, every SigSIM pose on the recruit court: SigSIM_Challenge = arms folded / sizing you up, Celebrate_Dejected =
                //  a slumped stand; Crowd_LeanLeft leans on air and Crowd_Sitting sits on nothing - not used in the open)
                if (pose == 0) { static const int kMix[4] = { 0, 3, 2, 3 }; pose = kMix[(R32(ch + 0x68) * 2654435761u) >> 30]; }
                { std::lock_guard lk(g_roamPoseMx); auto it = g_roamPose.find(pl); if (it == g_roamPose.end() || it->second != pose) { g_roamPose[pl] = pose; g_roamPoseAge[pl] = 0; } }
                // facing the court, every pass (5 Dec: the heading at +0x74 points the other way round from the walking direction's
                // atan2 - the story's own fence leaner at the left baseline has 270, facing the court)
                // facing his group's middle, or the court's (0, 0)
                { float deg0 = std::atan2(-(ftx - hx), -(ftz - hz)) * 57.29578f; if (deg0 < 0) deg0 += 360.0f; uint32_t u0; memcpy(&u0, &deg0, 4); W32(ch + 0x74, u0); }
                uint32_t court = CourtOf(R32(pl + kTeam) ? pl : me);
                float px = RF(pl + kPos), py = RF(pl + kPos + 4), pz = RF(pl + kPos + 8), cx = px, cy = py, cz = pz;
                if (!Convert(ctx, base, court, true, cx, cy, cz) || std::hypot(cx - hx, cz - hz) < 1.5f) continue;
                {   // once per player per world: placing him again every time he drifts left his legs stretched between two spots
                    static uint32_t done[16]; static int nDone = 0; static int worldSeen = -1; extern std::atomic<int> g_roamWorld;
                    if (worldSeen != g_roamWorld.load()) { worldSeen = g_roamWorld.load(); nDone = 0; }
                    bool was = false; for (int k = 0; k < nDone; k++) if (done[k] == pl) was = true;
                    if (was) continue; if (nDone < 16) done[nDone++] = pl;
                }
                float wx = hx, wy = 0, wz = hz; if (!Convert(ctx, base, court, false, wx, wy, wz)) continue;
                auto put = [&](uint32_t o) { if (!Guest(o)) return; uint32_t ux2, uz2; memcpy(&ux2, &wx, 4); memcpy(&uz2, &wz, 4); W32(o, ux2); W32(o + 8, uz2); };
                for (uint32_t k : { 0xA0u, 0xB0u, 0x1200u, 0x12C0u, 0x1E50u, 0x1E80u }) put(ch + k);
                put(R32(ch + 0x18) + 0x130); put(R32(ch + 0x348) + 0x2C0); put(R32(ch + 0x354) + 0x2C0); put(R32(ch + 0x38C) + 0x70);
                for (uint32_t k : { 0x10u, 0x5F0u, 0x600u, 0x610u, 0x630u }) put(R32(ch + 0x394) + k);
                for (uint32_t k : { 0x10FE0u, 0x110D0u, 0x111A0u, 0x11A50u, 0x11AC0u }) put(pl + k);
                // facing the middle of the court (heading in degrees at character +0x74)
                static int n = 0; if (n++ < 30) Log("[roam] player %u to the court's edge %.1f %.1f (was %.1f %.1f)\n", R32(ch + 0x68), hx, hz, cx, cz);
            }
            {   // research: where your body really is (character +A0) against the gameplay position, on nbash_where
                static uint64_t chk = 0; if (NbashMs() - chk > 500) { chk = NbashMs(); if (FILE* f = fopen("nbash_whereme", "r")) { fclose(f); DeleteFileA("nbash_whereme");
                    uint32_t ch = R32(me + 0x119B0); Log("[roam] you: gameplay %.2f %.2f | character +A0 %.2f %.2f +1200 %.2f %.2f\n", RF(me + kPos), RF(me + kPos + 8), RF(ch + 0xA0), RF(ch + 0xA8), RF(ch + 0x1200), RF(ch + 0x1208)); } }
            }
        }
        if (NbashRoamActive())
        {   // story free roam: every player on the court with his database id and who he is to you
            void NbashBlockPersonAt(uint32_t id, int rel, float x, float z);
            std::vector<StoryPl> list; { std::lock_guard lk(g_storyMx); list = g_storyPl; }
            uint32_t myTeam = R32(me + kTeam);
            for (auto& q : list)
            {
                uint32_t pl = q.pl; if (!Guest(pl) || pl == me) continue;
                uint32_t ch = R32(pl + 0x119B0); if (!Guest(ch)) continue;
                uint32_t id = R32(ch + 0x68); if (id > 100000) continue;
                // (5 Dec, research: on the recruit court the players who are not in the match - team 0, the story's recruit-scene people
                //  left in memory - are not drawn: talking to them would be talking to nobody)
                { bool NbashRecruitRoam(); if (NbashRecruitRoam() && R32(pl + kTeam) == 0) continue; }
                { bool NbashRecruitStandIn(uint32_t); if (NbashRecruitStandIn(id)) continue; }
                uint32_t team = R32(pl + kTeam); int rel = team == myTeam ? 2 : team == 0 ? 0 : 1;
                float px = RF(pl + kPos), py = RF(pl + kPos + 4), pz = RF(pl + kPos + 8), rx = px, rz = pz;
                // (the ballers hanging around have no team: the court is found through yours)
                bool ok = Convert(ctx, base, CourtOf(team ? pl : me), true, px, py, pz);
                static uint32_t logged[16]; static int nl = 0; bool seen = false; for (int i = 0; i < nl; i++) if (logged[i] == id) seen = true;
                if (!seen && nl < 16) { logged[nl++] = id; Log("[roam] player %u team %X raw %.1f %.1f -> court %s %.1f %.1f\n", id, team, rx, rz, ok ? "ok" : "FAILED", px, pz); }
                if (ok) NbashBlockPersonAt(id, rel, px, pz);
                {   // (6 Dec 2026, user: the recruit card must show his FRONT - turning him did not stick, the game decides how he stands)
                    // where his body really faces: character +0xE0, radians, facing = (sin, -cos) (tested: 0 faced south, pi north)
                    void NbashBlockPersonFacing(uint32_t id, float fx, float fz);
                    float yaw = RF(ch + 0xE0); if (ok && yaw == yaw && std::fabs(yaw) < 20.0f) NbashBlockPersonFacing(id, std::cos(yaw), -std::sin(yaw));   // (v291, tested by writing it: yaw 0 faces +x, pi/2 faces -z)
                    {   // the baller whose recruit card is open turns to face the card's camera (eased, about half a second)
                        uint32_t NbashBlockRecruitFaceCam(float&, float&); float cdx, cdz;
                        if (ok && NbashBlockRecruitFaceCam(cdx, cdz) == id && yaw == yaw && std::fabs(yaw) < 20.0f)
                        {
                            float want = std::atan2(-cdz, cdx), d = std::remainder(want - yaw, 6.2831853f);
                            float ny = yaw + d * 0.12f; uint32_t u; memcpy(&u, &ny, 4); W32(ch + 0xE0, u);
                        }
                        {   // ...and whoever you are talking to turns to face you
                            uint32_t NbashBlockTalkFace(float&, float&); float tx2, tz2;
                            if (ok && NbashBlockTalkFace(tx2, tz2) == id && yaw == yaw && std::fabs(yaw) < 20.0f && std::hypot(tx2 - px, tz2 - pz) > 0.3f)
                            {
                                float want = std::atan2(-(tz2 - pz), tx2 - px), d = std::remainder(want - yaw, 6.2831853f);
                                float ny = yaw + d * 0.12f; uint32_t u; memcpy(&u, &ny, 4); W32(ch + 0xE0, u);
                            }
                        }
                    }
                }
            }
        }
        else
        for (auto& a : g_players)
        {
            uint32_t pl = a.load(); if (!Guest(pl) || pl == me) continue;
            uint32_t cid = CachedChallengerId(pl); if (!cid) continue;
            float px = RF(pl + kPos), py = RF(pl + kPos + 4), pz = RF(pl + kPos + 8);
            if (Convert(ctx, base, CourtOf(pl), true, px, py, pz)) NbashBlockChallengerAt(cid, px, pz);
        }
        if (!NbashRoamActive())   // practice court only
        {   // 5 Dec 2026, research: where else does a challenger's position live? The +0x110D0 copy can be written without moving him.
            // Scan his character object (+0x119B0) and the objects it points to (first 0x3000 bytes) for his world x, z; log once.
            static bool scanned = false;
            for (auto& a : g_players)
            {
                uint32_t pl = a.load(); if (scanned || !Guest(pl) || pl == me || !CachedChallengerId(pl)) continue;
                scanned = true; float wx = RF(pl + kPos), wz = RF(pl + kPos + 8);
                uint32_t roots[3] = { R32(pl + 0x119B0), pl, 0 };
                for (int r = 0; r < 2; r++)
                {
                    uint32_t o = roots[r]; if (!Guest(o)) continue;
                    for (uint32_t k = 0; k < (r == 1 ? 0x14000u : 0x3000u); k += 4)
                    {
                        if (std::fabs(RF(o + k) - wx) < 0.01f && std::fabs(RF(o + k + 8) - wz) < 0.01f) Log("[theblock] position copy: %s +%X (%.2f %.2f %.2f)\n", r ? "player" : "character", k, RF(o + k), RF(o + k + 4), RF(o + k + 8));
                        if (r == 0) { uint32_t q = R32(o + k); if (Guest(q) && !(q & 3) && k < 0x400)
                            for (uint32_t j = 0; j < 0x800; j += 4) if (std::fabs(RF(q + j) - wx) < 0.01f && std::fabs(RF(q + j + 8) - wz) < 0.01f) Log("[theblock] position copy: character +%X -> +%X (%.2f %.2f %.2f)\n", k, j, RF(q + j), RF(q + j + 4), RF(q + j + 8)); }
                    }
                }
                Log("[theblock] position scan done for %08X (world %.2f %.2f)\n", pl, wx, wz);
                {   // research: the transform around the position copy at character +A0 / +B0, and at +1200 (rotation rows?)
                    uint32_t c = R32(pl + 0x119B0);
                    for (uint32_t b : { 0x60u, 0x70u, 0x80u, 0x90u, 0xA0u, 0xB0u, 0x11C0u, 0x11D0u, 0x11E0u, 0x11F0u, 0x1200u, 0x1280u, 0x1290u, 0x12A0u, 0x12B0u, 0x12C0u })
                        Log("[theblock] character +%X: %.3f %.3f %.3f %.3f\n", b, RF(c + b), RF(c + b + 4), RF(c + b + 8), RF(c + b + 12));
                }
            }
        }
        if (!NbashRoamActive())   // practice court only
        {   // 5 Dec 2026: place each challenger at his crew's home spot. The practice set-up places players straight on its line instead of
            // walking them, and their movement never runs, so they are placed the same way: every copy of the position (found by the scan
            // above: character object +A0 +B0 +1200 +12C0 +1E50 +1E80, the objects at character +18 (+130), +348 / +354 (+2C0),
            // +38C (+70), +394 (+10 +5F0 +600 +610 +630) and the gameplay player +10FE0 +110D0 +111A0 +11A50 +11AC0) gets the spot's world
            // x / z, once per player (again only if he ends up more than 1.5 m away). NBASH_BLOCK_PLACE=0 turns it off.
            static const bool place = !(getenv("NBASH_BLOCK_PLACE") && *getenv("NBASH_BLOCK_PLACE") == '0');
            static uint32_t placedPl[8]; static uint64_t placedAt[8]; static int nPlaced = 0;
            for (auto& a : g_players)
            {
                uint32_t pl = a.load(); if (!place || !Guest(pl) || pl == me) continue;
                uint32_t cid = CachedChallengerId(pl), ch = R32(pl + 0x119B0); float hx, hz;
                if (!cid || !Guest(ch) || !NbashBlockSpotOfPlayer(cid, hx, hz)) continue;
                int slot = -1; for (int k = 0; k < nPlaced; k++) if (placedPl[k] == pl) slot = k;
                float px = RF(pl + kPos), py = RF(pl + kPos + 4), pz = RF(pl + kPos + 8); uint32_t court = CourtOf(pl);
                float cx = px, cy = py, cz = pz; if (!Convert(ctx, base, court, true, cx, cy, cz)) continue;
                if (std::hypot(cx - hx, cz - hz) < 1.5f) continue;
                if (slot >= 0 && NbashMs() - placedAt[slot] < 3000) continue;
                float wx = hx, wy = 0, wz = hz; if (!Convert(ctx, base, court, false, wx, wy, wz)) continue;
                auto put = [&](uint32_t o) { if (!Guest(o)) return; uint32_t ux, uz; memcpy(&ux, &wx, 4); memcpy(&uz, &wz, 4); W32(o, ux); W32(o + 8, uz); };
                for (uint32_t k : { 0xA0u, 0xB0u, 0x1200u, 0x12C0u, 0x1E50u, 0x1E80u }) put(ch + k);
                put(R32(ch + 0x18) + 0x130); put(R32(ch + 0x348) + 0x2C0); put(R32(ch + 0x354) + 0x2C0); put(R32(ch + 0x38C) + 0x70);
                for (uint32_t k : { 0x10u, 0x5F0u, 0x600u, 0x610u, 0x630u }) put(R32(ch + 0x394) + k);
                for (uint32_t k : { 0x10FE0u, 0x110D0u, 0x111A0u, 0x11A50u, 0x11AC0u }) put(pl + k);
                if (slot < 0 && nPlaced < 8) { slot = nPlaced++; placedPl[slot] = pl; }
                if (slot >= 0) placedAt[slot] = NbashMs();
                Log("[theblock] challenger %u placed at his spot %.1f %.1f (was %.1f %.1f)\n", cid, hx, hz, cx, cz);
            }
        }
        if (!NbashRoamActive())   // practice court only
        {   // 5 Dec 2026: a baller you walk up to turns to face you (within 9 m); further away he keeps the heading the court's crowd
            // data gives his spot. Research: character +0x74 holds a heading in degrees (180 on the practice line). NBASH_BLOCK_FACE=0 off.
            static const bool face = !(getenv("NBASH_BLOCK_FACE") && *getenv("NBASH_BLOCK_FACE") == '0');
            float ux = RF(me + kPos), uz = RF(me + kPos + 8);
            for (auto& a : g_players)
            {
                uint32_t pl = a.load(); if (!face || !Guest(pl) || pl == me || !CachedChallengerId(pl)) continue;
                uint32_t ch = R32(pl + 0x119B0); if (!Guest(ch)) continue;
                float px = RF(pl + kPos), pz = RF(pl + kPos + 8), dx = ux - px, dz = uz - pz;
                if (std::hypot(dx, dz) > 9.0f) continue;
                float deg = std::atan2(dx, dz) * 57.29578f; if (deg < 0) deg += 360.0f;
                static int n = 0; if (n < 6 && std::fabs(RF(ch + 0x74) - deg) > 5) { n++; Log("[theblock] challenger %u turns to face you: %.0f -> %.0f\n", CachedChallengerId(pl), RF(ch + 0x74), deg); }
                uint32_t u; memcpy(&u, &deg, 4); W32(ch + 0x74, u);
            }
        }
        // with a "move to" behaviour (class 103, set in the sub_820F6F48 hook) the game walks them; anyone still away from his home spot
        // gets the walk order again every second; positions are logged every 3 s
        static uint64_t last = 0, lastLog = 0; uint64_t now = NbashMs();
        if (now - last >= 1000)
        {
            last = now; bool log = now - lastLog > 3000; if (log) lastLog = now; int slot = 0;
            for (auto& a : g_players)
            {
                uint32_t pl = a.load(); if (!Guest(pl) || pl == me) continue;
                int sl = slot++; uint32_t cid = CachedChallengerId(pl); float hx, hz;
                if (!cid || !NbashBlockSpotOfPlayer(cid, hx, hz)) continue;
                float px = RF(pl + kPos), py = RF(pl + kPos + 4), pz = RF(pl + kPos + 8); uint32_t court = CourtOf(pl);
                if (!Convert(ctx, base, court, true, px, py, pz)) continue;
                float dist = std::hypot(px - hx, pz - hz);
                if (log) Log("[theblock] challenger %u at %.1f %.1f (home %.1f %.1f, %.1f m away)\n", cid, px, pz, hx, hz, dist);
                static const bool resend = getenv("NBASH_BLOCK_MOVECLASS") && atoi(getenv("NBASH_BLOCK_MOVECLASS")) > 0;
                if (!resend || dist < 0.8f || sl >= 5 || !g_npcOrderHave[sl]) continue;
                float wx = hx, wy = 0, wz = hz; if (!Convert(ctx, base, court, false, wx, wy, wz)) continue;
                PPCContext c = ctx; c.r3.u64 = g_npcR3[sl] ? g_npcR3[sl] : pl; c.r4.u64 = pl; c.f1.f64 = wx; c.f2.f64 = wz; c.f3.f64 = g_npcF3[sl]; c.f4.f64 = g_npcF4[sl];
                c.r5.u64 = g_npcR5[sl]; c.r6.u64 = g_npcR6[sl]; c.r7.u64 = g_npcR7[sl];
                __imp__sub_820EDBE8(c, base);
            }
        }
    }
    static uint32_t hidden[8] = {}; static int nHidden = 0;
    for (auto& a : g_players)
    {
        uint32_t pl = a.load(); if (!Guest(pl) || pl == me) continue;
        bool done = false; for (int k = 0; k < nHidden; k++) if (hidden[k] == pl) done = true;
        if (done || nHidden >= 8) continue;
        hidden[nHidden++] = pl;
        // calling sub_821896D0 from the camera frame froze the game, and setting only its flag bytes does not hide anybody (4 Dec tests);
        // it is now called from the behaviour setter hook (sub_820F6F48, game logic) - see NbashBlockHideFromLogic
        (void)base;
    }
    // the walking boundary: the court object keeps the court's size (half length 11.33, half width 7.35 / 7.36, full 22.66 x 14.71,
    // 4 Dec scan) and the player stopped exactly at that corner.  The Block makes them big so the whole park is open.
    // NBASH_BLOCK_OPEN=0 keeps the court limits.
    {
        uint32_t court = CourtOf(me);
        static const bool open = !(getenv("NBASH_BLOCK_OPEN") && *getenv("NBASH_BLOCK_OPEN") == '0');
        { static uint64_t chk = 0; if (NbashMs() - chk > 500) { chk = NbashMs(); if (FILE* f = fopen("nbash_openmask", "r")) { int a = -1, b2 = -1; if (fscanf(f, "%d %d", &a, &b2) == 2) { g_openLo = a; g_openHi = b2; } fclose(f); DeleteFileA("nbash_openmask"); std::string l; for (int i = a; i <= b2 && i >= 0 && i < (int)g_courtOpened.size(); i++) { char t[40]; snprintf(t, sizeof t, " +%X=%.2f", g_courtOpened[i].addr - opened, g_courtOpened[i].orig); l += t; } Log("[demo] left open: entries %d..%d:%s\n", a, b2, l.c_str()); if (DemoSizes()) CourtSizes(false); } } }
        { static bool demoWas = false; bool d = DemoSizes(); if (d != demoWas) { demoWas = d; CourtSizes(!d); g_sizesOpenNow = false; Log("[demo] court sizes: %s\n", d ? "the real ones for the game, opened only for you" : "opened for everyone (no demo play)"); } }
        if (open && Guest(court) && opened != court)
        {
            opened = court; int n = 0;
            // (v310, 11 Dec: in the Franklin gym "you" read 192.6 m off the court and the camera sat at a wall. One of the values this
            //  scan changed there - a 7.355 - is not a size but part of the court's own world <-> court transform.) Outside Hometown
            //  only the four size pairs every court keeps at the same place are changed, plus values that can only be the playing
            //  area's edges; and if your court position still jumps, the extra ones are put back.
            bool NbashBlockVenueIs(const char*); const bool home = NbashBlockVenueIs("hometown_playground") || !NbashRoamActive();
            auto common = [](uint32_t o) { return o == 0x2F4 || o == 0x2F8 || o == 0x754 || o == 0x758 || o == 0xA74 || o == 0xA78 || o == 0xED4 || o == 0xED8; };
            float bx = RF(me + kPos), by = RF(me + kPos + 4), bz = RF(me + kPos + 8); bool bOk = Convert(ctx, base, court, true, bx, by, bz);
            { float o0x = 0, o0y = 0, o0z = 0, o1x = 1, o1y = 0, o1z = 0, o2x = 0, o2y = 0, o2z = 1;
              if (Convert(ctx, base, court, false, o0x, o0y, o0z) && Convert(ctx, base, court, false, o1x, o1y, o1z) && Convert(ctx, base, court, false, o2x, o2y, o2z))
                  Log("[theblock] court frame: court (0,0) = world %.3f %.3f | court +x = world %.3f %.3f | court +z = world %.3f %.3f\n", o0x, o0z, o1x - o0x, o1z - o0z, o2x - o0x, o2z - o0z); }
            size_t firstNew = g_courtOpened.size();
            for (uint32_t o = 0; o < 0x1000; o += 4)
            {
                float f = RF(court + o), nf = 0;
                if (!home)
                {
                    if (common(o)) { if (f > 6.5f && f < 12.0f) nf = 200.0f; else if (f > 13.0f && f < 24.0f) nf = 400.0f; }
                    else if (f > 11.0f && f < 11.6f) nf = 200.0f;
                    else if (f > 7.0f && f < 7.5f && std::fabs(f - 7.355f) > 0.004f) nf = 200.0f;
                    if (nf != 0) { Log("[theblock] court +%X: %.3f -> %.0f\n", o, f, nf); g_courtOpened.push_back({ court + o, f, nf }); WF(court + o, nf); n++; }
                    continue;
                }
                // (5 Dec, user: the whole venue walkable) - 400 x 400 m
                if (std::fabs(f - 11.33f) < 0.02f) nf = 200.0f; else if (std::fabs(f - 7.355f) < 0.015f) nf = 200.0f;
                else if (std::fabs(f - 22.66f) < 0.02f) nf = 400.0f; else if (std::fabs(f - 14.71f) < 0.02f) nf = 400.0f;
                // (5 Dec: the story courts have their own sizes - the hometown playground is 22.6 x 14.48 - so in free roam any value
                //  near a court half length / half width / length / width is taken; each one is logged)
                else if (NbashRoamActive() && f > 11.0f && f < 11.6f) nf = 200.0f; else if (NbashRoamActive() && f > 7.0f && f < 7.5f) nf = 200.0f;
                else if (NbashRoamActive() && f > 22.0f && f < 23.2f) nf = 400.0f; else if (NbashRoamActive() && f > 14.0f && f < 15.0f) nf = 400.0f;
                if (nf != 0) { Log("[theblock] court +%X: %.3f -> %.0f\n", o, f, nf); g_courtOpened.push_back({ court + o, f, nf }); WF(court + o, nf); n++; }
            }
            if (!home && bOk)
            {
                float ax = RF(me + kPos), ay = RF(me + kPos + 4), az = RF(me + kPos + 8);
                if (Convert(ctx, base, court, true, ax, ay, az) && std::hypot(ax - bx, az - bz) > 1.0f)
                {
                    int back = 0;
                    for (size_t k = firstNew; k < g_courtOpened.size(); k++) { uint32_t o = g_courtOpened[k].addr - court; if (!common(o)) { WF(g_courtOpened[k].addr, g_courtOpened[k].orig); g_courtOpened[k].now = g_courtOpened[k].orig; back++; } }
                    Log("[theblock] court: your position moved %.1f m with the sizes opened - %d extra values put back\n", std::hypot(ax - bx, az - bz), back);
                }
            }
            Log("[theblock] court %08X: %d size values opened up (walk anywhere)\n", court, n);
        }
    }
    static bool scanned = true;
    if (!scanned)
    {
        scanned = true; uint32_t court = CourtOf(me);
        Log("[theblock] court object %08X - half-size candidates:", court);
        if (Guest(court)) for (uint32_t o = 0; o < 0x1000; o += 4) { float f = RF(court + o); if ((f > 6.5f && f < 8.5f) || (f > 10.8f && f < 12.6f) || (f > 13.5f && f < 16.5f) || (f > 21.5f && f < 25.0f)) Log(" +%X=%.2f", o, f); }
        Log("\n");
    }
}

// 6 Dec 2026 (user: after recruiting the match ran outside the court, my player kept backing up): the court object is kept for the real
// match, so the walk-anywhere sizes (200 / 400 m) were still in it - the match laid itself out on a 400 m court (players at 200, 200).
// Every value opened up is put back when the real match comes (blockmode.cpp calls this) and the court is opened again in free roam.
void NbashBlockCourtRestore()
{
    if (g_courtOpened.empty()) return;
    int n = 0;
    for (auto& c : g_courtOpened) if (Guest(c.addr) && std::fabs(RF(c.addr) - c.now) < 0.01f) { WF(c.addr, c.orig); n++; }
    Log("[theblock] court sizes put back for the real match (%d of %zu values)\n", n, g_courtOpened.size());
    g_courtOpened.clear(); opened = 0;
}
// 6 Dec 2026 (user: the people on the bleachers and outside the fence must stay, not pop out as I move / turn the camera). The crowd
// draw (sub_822215A8) tests each person against the GAME's camera frustum (sub_82232730, 6 planes) - in free roam the picture comes
// from our own camera, so people the game thinks are out of its view vanished from ours. In The Block the crowd's test always passes.
extern "C" PPC_FUNC(__imp__sub_82232730);
PPC_FUNC(sub_82232730)
{
    const uint32_t lr = ctx.lr;
    __imp__sub_82232730(ctx, base);
    extern bool NbashBlockMode();
    if (lr == 0x8222188Cu && ctx.r3.u32 == 0 && NbashBlockMode()) ctx.r3.u64 = 2;
}

// 6 Dec 2026 research (user: the ballers can have a game on the main court during free roam): a file "nbash_roamplay" = the other
// players keep the behaviours the game gives them and are not moved to the sidelines (checked once a second)
// v320 (12 Dec 2026, user: "we need some demo games playing on the courts while going up to other ballers"): ON in story free roam
// (not on the recruit court, whose team mates are stand-ins); a file "nbash_nodemo" turns it off, "nbash_roamplay" forces it on.
bool NbashRoamPlayTest()
{
    static std::atomic<uint64_t> chk{0}; static std::atomic<bool> on{false}, off{false}; uint64_t t = NbashMs();
    if (t - chk.load() > 1000) { chk = t; on = GetFileAttributesA("nbash_roamplay") != INVALID_FILE_ATTRIBUTES; off = GetFileAttributesA("nbash_nodemo") != INVALID_FILE_ATTRIBUTES; }
    // (12 Dec 2026 02:40: NOT on by itself yet. Tested: in the Franklin gym the five others played a running game around you; on the home
    //  court the game stopped after the first inbound - two players sent after the ball stood in a corner, one dribbled on the spot.
    //  Until that is solved the demo game only runs with the file "nbash_roamplay" in the game folder.)
    bool NbashRoamDemoOk(); return on.load() && !off.load() && NbashRoamDemoOk();
}
// gpu.cpp (v326, background-game recorder): which team the player standing at this world place is on (0 / 1, -1 = nobody within
// 1.0 m - the game's place is the feet, the skeleton's root the hips: 0.3-0.6 m apart while running). Teams are numbered in the order they are first seen in the player list, so the numbers stay the same through a match.
int NbashPlayerTeamNear(float wx, float wz, float* dist)
{
    static uint32_t teamObj[2] = {};
    int best = -1; float bd = 1.0f;
    for (auto& a : g_players)
    {
        uint32_t pl = a.load(); if (!Guest(pl)) continue;
        float d = std::hypot(RF(pl + kPos) - wx, RF(pl + kPos + 8) - wz); if (d >= bd) continue;
        uint32_t t = R32(pl + kTeam); int ti = -1;
        for (int i = 0; i < 2 && ti < 0; i++) { if (!teamObj[i]) teamObj[i] = t; if (teamObj[i] == t) ti = i; }
        if (ti >= 0) { bd = d; best = ti; }
    }
    if (dist) *dist = bd;
    return best;
}
