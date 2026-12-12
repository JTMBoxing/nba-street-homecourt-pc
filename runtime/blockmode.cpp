// The Block (story mode rebuilt as a walk-around court), 4 Dec 2026.
// The game has its own practice mode: the menu command CmdGame.LaunchPractice (sub_821A8EE0) sets the game manager's launch settings
// mode to 4 and calls sub_821EFF40(manager, settings); LaunchQuickMatch (sub_821A8EA0) does the same with mode 2. sub_821EFF40 also
// gets other calls whose settings+4 is a pointer, not a mode (seen from lr 821EE584 / 821EA274 / 821DD7A8 / 821A8264), and mode 5
// (lr 821A0D58, the demo loop). Only the quick-match call (lr 821A8EC8, mode 2) is changed.
//   NBASH_PRACTICE=1   a pick-up game picked in the menus starts as PRACTICE on that court instead (mode 2 -> 4).
//   NBASH_BLOCK=1      The Block: Game Modes -> Homecourt Challenge starts The Block (practice on the story court) instead of the
//                      original Homecourt Challenge match; the test launcher walks the menus there automatically (input.cpp).
#include "guest.h"
#include <atomic>
#include <chrono>
#include <thread>
#include <array>
#include <mutex>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <set>
#include <windows.h>
uint64_t NbashMs();
void Log(const char* fmt, ...);

bool NbashBlockMode() { static const bool on = [] { const char* v = getenv("NBASH_BLOCK"); return v && *v == '1'; }(); return on; }
std::atomic<bool> g_blockLaunched{false};
bool NbashRoamActive();   // (below)
std::atomic<bool> g_storyTestLaunched{false};    // NBASH_BLOCK_STORYTEST: the original Homecourt Challenge match is running
bool NbashBlockLaunched() { return g_blockLaunched.load(); }

extern "C" PPC_FUNC(__imp__sub_821EFF40);
static std::atomic<uint64_t> s_recPhaseAt{0}; static std::atomic<bool> s_contFast{false}; static std::atomic<bool> s_craneIntro{false}; static std::atomic<bool> s_freezeShow{false};
static void BlackOn(uint64_t maxMs);
PPC_FUNC(sub_821EFF40)
{
    uint32_t settings = ctx.r4.u32, mode = settings ? R32(settings + 4) : 0xFFFFFFFF;
    // The Block replaces the HOMECOURT CHALLENGE (story mode, launch mode 1 from Game Modes -> Homecourt Challenge); Pick Up Game (mode 2)
    // stays a normal match.  NBASH_PRACTICE=1 (old test) still turns a pick-up game into practice.
    static const bool pickupPractice = [] { const char* v = getenv("NBASH_PRACTICE"); return v && *v == '1'; }();
    // NBASH_BLOCK_STORYTEST=1 (research, 5 Dec 2026): the autopilot still walks into Homecourt Challenge but the ORIGINAL story match
    // starts (no swap) - to see how the game itself sets up the people of a story court (behaviours / signals are logged)
    static const bool storyTest = [] { const char* v = getenv("NBASH_BLOCK_STORYTEST"); return v && *v == '1'; }();
    const bool swap = settings && !storyTest && ((NbashBlockMode() && mode == 1) || (pickupPractice && mode == 2));
    if (settings && (mode == 1 || mode == 2))
    {   // research: the launch settings (to find the court field)
        char line[1200]; int n = snprintf(line, sizeof line, "[block] settings mode %u:", mode);
        for (uint32_t o = 0; o < 0x100 && n < 1150; o += 4) n += snprintf(line + n, sizeof line - n, " %X=%X", o, R32(settings + o));
        Log("%s\n", line);
    }
    Log("[block] launch mode %u (manager %08X settings %08X lr %08X)%s\n", mode, ctx.r3.u32, settings, (uint32_t)ctx.lr, swap ? " -> practice (4)" : "");
    if ((uint32_t)ctx.lr == 0x821A8264) { extern std::atomic<uint64_t> g_bootMenuAt; if (g_bootMenuAt.exchange(0)) Log("[saves] the main menu is up\n"); }
    // NBASH_BLOCK_STORYROAM=1 (5 Dec 2026, user: free roam on the story mode itself, not a practice court): the original Homecourt
    // Challenge session runs unchanged and The Block's free-roam layer is switched on inside it
    static const bool storyRoam = [] { const char* v = getenv("NBASH_BLOCK_STORYROAM"); return v && *v == '1'; }();
    // (v310, 11 Dec: CONTINUING a saved story launches from the same place with 0 here, not 1 - the session was never switched on, so
    //  the game's own playground screen came up and nothing of The Block ran) - both count
    const bool storyStart = mode == 1 || (mode == 0 && (uint32_t)ctx.lr == 0x821A640C);
    if (storyRoam && storyStart) { extern std::atomic<bool> g_storySession; g_storySession = true; Log("[roam] story session started (%s): free roam runs between its matches\n", mode == 1 ? "new story" : "continued story");
        // v315 (11 Dec 2026, user: "it shows the default menu and then switches over to the free roam - the default menu should not show at
        // all"): a continued story came up on the game's own playground screen for 2-3 s before its challenge list was asked for. The picture
        // is held black from here until the court is up (released where free roam switches on; capped).
        // (21:15, user: "code the seconds out instead of black it out"; it also blacked the intro movie of a NEW story, which launches
        //  from the same place) - no black. Only for a story that is really being continued (its save slot holds a story): the wait
        //  before the hub's challenge list is asked for is gone (s_contFast: asked the moment the hub is up, was 2.2 s), and until the
        //  court is up the last picture stays (the same hold as between a match and free roam), so the hub screen is never drawn.
        { int NbashSaveSlotState(); if (mode == 0 && NbashSaveSlotState() == 2) s_contFast = true;   /* (22:55: the hold itself starts when the hub comes up - a story at its very start plays its intro movie first, and that was hidden behind the held picture) */ } }
    if (storyTest && mode == 1) { g_storyTestLaunched = true; Log("[block] STORY TEST: the original Homecourt Challenge match starts (no swap)\n"); }
    // 5 Dec 2026: free roam launched straight through the game's own Practice (CmdGame.LaunchPractice, mode 4, lr 821A8EE0 path)
    // counts as The Block too; the user's slot gets the story baller (NbashFreeRoamLaunch sets it before the call)
    const bool nativePractice = settings && NbashBlockMode() && mode == 4;
    if (swap || nativePractice)
    {
        if (swap) W32(settings + 4, 4);
        g_blockLaunched = true;
        // 5 Dec 2026: the other five players become the challengers' leaders (real players standing at their spots): the game's
        // selected-player slots (CmdPlayNow.SetSelectedHome/AwayPlayers store them at *(*(*(0x82721898)+12)+2748): home +20 +24 +28,
        // away +32 +36 +40; +20 is the user's player) are rewritten before the court loads
        if (NbashBlockMode())
        {
            int NbashBlockLaunchLeads(uint32_t*, int); uint32_t ids[5] = {}; int n = NbashBlockLaunchLeads(ids, 5);
            uint32_t a = R32(0x82721898), b = a ? R32(a + 12) : 0, sel = b ? R32(b + 2748) : 0;
            static const uint32_t kSlot[5] = { 24, 28, 32, 36, 40 };
            if (sel)
            {
                Log("[block] selected players: home %d %d %d away %d %d %d\n", R32(sel + 20), R32(sel + 24), R32(sel + 28), R32(sel + 32), R32(sel + 36), R32(sel + 40));
                for (int i = 0; i < n; i++) W32(sel + kSlot[i], ids[i]);
                Log("[block] -> home %d %d %d away %d %d %d (challenger leaders)\n", R32(sel + 20), R32(sel + 24), R32(sel + 28), R32(sel + 32), R32(sel + 36), R32(sel + 40));
            }
        }
        // (4 Dec: the option "on-screen help", byte +32 of *(*(0x82721898)+4), was tried - it does NOT draw the practice prompt panel.)
    }
    __imp__sub_821EFF40(ctx, base);
}

// sub_822DFB10(r3 = path of a Flash (Scaleform) function such as "_level0._root.gblShowHud", r4..r6 = arguments) calls into the
// menu / HUD movies. The Block: once the pick-up game has turned into practice, "show the HUD" becomes "hide the HUD", so the
// score bar, gamebreaker meter and practice prompts stay off the walk-around court. Every distinct path is logged once.
// Called from the sub_822DFB10 hook in actiontrace.cpp.
void BlockFlashCall(PPCContext& ctx, uint8_t* base)
{
    static const uint32_t kShowHud = 0x82088394, kHideHud = 0x820883B0;
    const uint32_t path = ctx.r3.u32;
    {   // (6 Dec 2026, user: the intro video sound is messed up) - the opening movie's mute lasts until the game says the movie is over
        extern std::atomic<uint64_t> g_openingDoneAt;
        if (path == 0x820888E4 && !strcmp((const char*)base + path, "_level0.gMainScreen.screen.MovieComplete")) g_openingDoneAt = NbashMs();
    }
    if (!NbashBlockMode()) return;
    if (path == 0x8208841C)
    {   // research (11 Dec 2026): who updates the score (to find where the game keeps it)
        static int n = 0;
        if (n++ < 12)
        {
            auto str = [&](uint32_t p2) { std::string o; if (p2 >= 0x40000000 && p2 < 0xC0000000) for (int i = 0; i < 12 && base[p2 + i]; i++) o += (char)base[p2 + i]; return o; };
            char chain[256]; int cn = 0; uint32_t frame = ctx.r1.u32;
            for (int d = 0; d < 10 && cn < 230; d++) { uint32_t back = R32(frame); if (back <= frame || back - frame > 0x100000) break; cn += snprintf(chain + cn, sizeof chain - cn, " %08X", R32(back - 8)); frame = back; }
            chain[cn] = 0;
            Log("[score] UpdateScore lr %08X argc %u: '%s' '%s' '%s' | callers:%s\n", (uint32_t)ctx.lr, ctx.r6.u32, str(ctx.r7.u32).c_str(), str(ctx.r8.u32).c_str(), str(ctx.r9.u32).c_str(), chain);
        }
    }
    {
        static uint32_t seen[256]; static int nSeen = 0; bool known = false;
        for (int i = 0; i < nSeen; ++i) if (seen[i] == path) { known = true; break; }
        if (!known && nSeen < 256)
        {
            seen[nSeen++] = path; char s[96] = {};
            if (path >= 0x82000000 && path < 0x83000000) for (int i = 0; i < 95 && base[path + i]; ++i) s[i] = (char)base[path + i];
            Log("[block] flash call %08X '%s' (args %08X %08X %08X)\n", path, s, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
        }
    }
    {   // research (5 Dec 2026): who shows the memory-card / profile messages ("Profiles appears to be damaged"), with what arguments
        char s[96] = {}; if (path >= 0x82000000 && path < 0x83000000) for (int i = 0; i < 95 && base[path + i]; ++i) s[i] = (char)base[path + i];
        if (strstr(s, "Memcard"))
        {
            auto str = [&](uint32_t a) { std::string t; if (a >= 0x40000000 && a < 0xC0000000) for (int i = 0; i < 80 && base[a + i] >= 32 && base[a + i] < 127; i++) t += (char)base[a + i]; return t; };
            Log("[save] %s argc %u: r7 %08X '%s' r8 %08X '%s' (lr %08X)\n", s, ctx.r6.u32, ctx.r7.u32, str(ctx.r7.u32).c_str(), ctx.r8.u32, str(ctx.r8.u32).c_str(), (uint32_t)ctx.lr);
            // (v311, 11 Dec, user: "continue the rest" - the game's autosave notice and its Select Profile screen still followed The
            //  Block's save screen) - the game's first save task (loading Options / Profiles) is complete: those two screens are
            //  accepted for you (see the pad poll)
            if (strstr(s, "MemcardComplete") && str(ctx.r7.u32) == "1") { extern std::atomic<uint64_t> g_bootMenuAt; int NbashSaveSlotState(); if (NbashSaveSlotState() > 0) g_bootMenuAt = NbashMs() + 1800; }
        }
    }
    if (path == 0x82088294) { void NbashRoamHudInit(); NbashRoamHudInit(); }      // gHudScreen.InitGUI: a match world is up
    if (NbashBlockMode() && g_blockLaunched.load() && path == kShowHud) { Log("[block] HUD show -> hide\n"); ctx.r3.u64 = kHideHud; }
    if (NbashRoamActive() && path != kHideHud)
    {   // story free roam: nothing of the match shows - no score bar, shot clock or call-outs (a "show" from the match HUD hides it)
        char s[96] = {}; if (path >= 0x82000000 && path < 0x83000000) for (int i = 0; i < 95 && base[path + i]; ++i) s[i] = (char)base[path + i];
        // v321 (demo game): SEEN - the demo game stopped for good at the first shot-clock violation. The game shows its violation banner
        // and goes on when the banner is done; with the call turned into "hide" it waited for ever. While a demo game is on, the
        // banner calls of the (hidden) match HUD go through; the HUD itself stays off.
        bool NbashRoamPlayTest(); const bool banner = NbashRoamPlayTest() && strstr(s, "gHudScreen.screen.Show");
        if (banner) { static int n = 0; if (n++ < 20) Log("[demo] match HUD '%s' let through (hidden HUD)\n", s); }
        else if (strstr(s, "gHudScreen.screen.Show") || strstr(s, "gblShowHud")) { static int n = 0; if (n++ < 20) Log("[roam] match HUD '%s' kept off\n", s); ctx.r3.u64 = kHideHud; }
    }
}

// Research (NBASH_BLOCK only): the menu / HUD commands are registered as sub_822DC0E8(registry, name, command) where command =
// sub_822C0A38(function). Log every name with its function, to find the on-screen help (practice prompt panel) command.
static uint32_t s_lastCmdFunc = 0;
extern "C" PPC_FUNC(__imp__sub_822C0A38);
PPC_FUNC(sub_822C0A38) { s_lastCmdFunc = ctx.r3.u32; __imp__sub_822C0A38(ctx, base); }
extern "C" PPC_FUNC(__imp__sub_822DC0E8);
PPC_FUNC(sub_822DC0E8)
{
    if (NbashBlockMode())
    {
        char s[64] = {}; uint32_t n = ctx.r4.u32;
        if (n >= 0x82000000 && n < 0x83000000) for (int i = 0; i < 63 && base[n + i]; ++i) s[i] = (char)base[n + i];
        Log("[block] command '%s' cmd %08X made from %08X (lr %08X)\n", s, ctx.r5.u32, s_lastCmdFunc, (uint32_t)ctx.lr);
    }
    __imp__sub_822DC0E8(ctx, base);
}

// Research (4 Dec): where does the game's HidePlayer (sub_821833A8 -> sub_82198B00, sub_821896D0 -> sub_8224B0E8) stop?
// Entry / exit of each is logged while The Block hides somebody.
std::atomic<bool> g_blockHiding{false};
#define BLOCK_TRACE(fn) extern "C" PPC_FUNC(__imp__##fn); PPC_FUNC(fn) { bool t = g_blockHiding.load(); if (t) Log("[theblock] > " #fn " r3 %08X r4 %08X\n", ctx.r3.u32, ctx.r4.u32); __imp__##fn(ctx, base); if (t) Log("[theblock] < " #fn "\n"); }
BLOCK_TRACE(sub_82198B00)
BLOCK_TRACE(sub_821896D0)
BLOCK_TRACE(sub_8224B0E8)

// The practice help box (practice alley-oop / jump-off dunk / call out defender / send defender off) is mPracticeOverlay in the
// in-game overlay movie blankoverlay (fe.big), which is the main screen during play.  Its script has HideAllOverlays; The Block
// calls "_level0.gMainScreen.screen.HideAllOverlays" through the game's own Flash call (sub_822DFB10) once the court is up and
// again every 2 s (the script may show it again).  Called from the camera frame (drivecam.cpp).
extern "C" PPC_FUNC(__imp__sub_822DFB10);
extern "C" PPC_FUNC(__imp__sub_821DB798);
extern "C" PPC_FUNC(__imp__sub_821A1588);   // the profile save task (Start menu -> Save game)   // the gear manager's PreviewGear (stores research)
void NbashBlockHideHelp(PPCContext& ctx, uint8_t* base)
{
    static uint32_t path = 0; static uint64_t last = 0; static int n = 0;
    uint64_t now = NbashMs(); if (now - last < 2000) return; last = now;
    if (!path)
    {
        static const char s[] = "_level0.gMainScreen.screen.HideAllOverlays";
        path = AllocSystem(sizeof s + 16, 16); memcpy(base + path, s, sizeof s);
    }
    PPCContext c = ctx; c.r3.u64 = path; c.r4.u64 = 0; c.r5.u64 = 0; c.r6.u64 = 0;
    if (n < 3) { n++; Log("[theblock] practice help box: calling HideAllOverlays\n"); }
    __imp__sub_822DFB10(c, base);
}

// Native UI test (4 Dec 2026): a file "nbash_prompttest" holding "<flash path>|<arg1>|<arg2>|..." calls that function of the game's own
// menu movies with text arguments through the game's Flash call (sub_822DFB10: path, 0, 0, argument count, argument pointers) - to use
// the game's own prompt / pop-up components (e.g. _level0._root.gMainScreen.screen.TutorialPrompt) instead of drawn overlays.
void NbashBlockPromptTest(PPCContext& ctx, uint8_t* base)
{
    static uint64_t last = 0; uint64_t now = NbashMs(); if (now - last < 500) return; last = now;
    FILE* f = fopen("nbash_prompttest", "r"); if (!f) return;
    char line[512] = {}; if (!fgets(line, sizeof line, f)) line[0] = 0; fclose(f); DeleteFileA("nbash_prompttest");
    std::string l = line; while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
    std::vector<std::string> p; size_t a = 0; for (size_t b; (b = l.find('|', a)) != std::string::npos; a = b + 1) p.push_back(l.substr(a, b - a)); p.push_back(l.substr(a));
    if (p.empty() || p[0].empty()) return;
    static uint32_t buf = 0; if (!buf) buf = AllocSystem(2048, 16);
    memset(base + buf, 0, 2048); uint32_t at = buf; std::vector<uint32_t> ptrs;
    for (auto& s : p) { memcpy(base + at, s.c_str(), s.size() + 1); ptrs.push_back(at); at += (uint32_t(s.size()) + 16) & ~15u; }
    PPCContext c = ctx; c.r3.u64 = ptrs[0]; c.r4.u64 = 0; c.r5.u64 = 0; c.r6.u64 = ptrs.size() - 1;
    // varargs: r7..r10 then the caller's stack (the callee spills r7..r10 next to its stack arguments: r1+56.. as seen from here)
    uint64_t* regs[] = { &c.r7.u64, &c.r8.u64, &c.r9.u64, &c.r10.u64 };
    for (size_t i = 1; i < ptrs.size() && i <= 4; i++) *regs[i - 1] = ptrs[i];
    // a fresh frame below the current stack: the callee stores r7..r10 at r1+48..72 and reads later arguments from r1+80, +88 ... (8-byte slots)
    c.r1.u64 = (ctx.r1.u32 - 1024) & ~15u;
    for (size_t i = 5; i < ptrs.size(); i++) { W32(c.r1.u32 + 80 + 8 * uint32_t(i - 5), 0); W32(c.r1.u32 + 80 + 8 * uint32_t(i - 5) + 4, ptrs[i]); }
    Log("[theblock] native UI test: %s with %zu text arguments\n", p[0].c_str(), ptrs.size() - 1);
    __imp__sub_822DFB10(c, base);
}

// Research (5 Dec 2026): the animation signals (SigSIM_*) are registered by sub_821CBC18(registry, index, name); the id each index
// gets is the registry's count (+16) before the call. Kept per registry for the signals The Block wants (theblock / drivecam read
// them with NbashSignalId). 116 PracticeMode, 118 Idle, 140 CreateBaller_Idle, 141 Crowd_Sitting, 142 LeanBack, 143 LeanLeft,
// 157 Relaxed, BallCarrier / CarryBall = their table positions.
static uint32_t s_sigReg[2]; static int32_t s_sigId[2][200];
int32_t NbashSignalId(int reg, int index) { return (reg >= 0 && reg < 2 && index >= 0 && index < 200 && s_sigReg[reg]) ? s_sigId[reg][index] : -1; }
extern "C" PPC_FUNC(__imp__sub_821CBC18);
PPC_FUNC(sub_821CBC18)
{
    uint32_t reg = ctx.r3.u32, idx = ctx.r4.u32, before = R32(reg + 16);
    int r = -1; for (int k = 0; k < 2; k++) if (s_sigReg[k] == reg) r = k;
    if (r < 0) for (int k = 0; k < 2; k++) if (!s_sigReg[k]) { s_sigReg[k] = reg; memset(s_sigId[k], 0xff, sizeof s_sigId[k]); r = k; break; }
    __imp__sub_821CBC18(ctx, base);
    if (r >= 0 && idx < 200)
    {
        s_sigId[r][idx] = (int32_t)before;
        if (idx == 112 || idx == 113 || idx == 116 || idx == 118 || (idx >= 140 && idx <= 143) || idx == 157)
            Log("[signals] registry %d (%08X): index %u -> id %d\n", r, reg, idx, (int)before);
    }
}

// 5 Dec 2026: free roam between story moments. "nbash_freeroam" (or NbashFreeRoamRequest) from the main menu: the story court becomes
// the default venue (what CmdPlayNow.SetDefaultVenue does), the story baller takes the user's selected-player slot (+20), and the game's
// own Practice launch runs (_global.CmdGame.LaunchPractice - the call the court-pick screen makes). The launch hook above fills the other
// five slots with the story's people and turns The Block on.
//   baller: NBASH_BLOCK_BALLER or the id recorded from the story (theblock.cpp NbashBlockBaller); court: the save's story court
extern "C" PPC_FUNC(__imp__sub_8215EB48);
int NbashBlockSavedCourt(); int NbashBlockBaller();
static std::atomic<bool> s_freeRoamRequest{false};
void NbashFreeRoamRequest() { s_freeRoamRequest = true; }
void NbashFreeRoamLaunch(PPCContext& ctx, uint8_t* base)
{
    if (FILE* f = fopen("nbash_freeroam", "r")) { fclose(f); DeleteFileA("nbash_freeroam"); s_freeRoamRequest = true; }
    if (!s_freeRoamRequest.exchange(false)) return;
    uint32_t a = R32(0x82721898), b = a ? R32(a + 12) : 0, venue = b ? R32(b + 2744) : 0, sel = b ? R32(b + 2748) : 0;
    int idx = NbashBlockSavedCourt(); if (idx < 0) idx = 1;
    uint32_t m = R32(0x82721844), tb = m ? R32(m + 240) : 0, courtId = 0;
    if (tb && idx < (int)R32(tb + 16)) { PPCContext q = ctx; q.r3.u64 = tb; q.r4.u64 = uint32_t(idx); __imp__sub_8215EB48(q, base); if (q.r3.u32) courtId = R32(q.r3.u32 + 8); }
    if (venue && courtId) W32(venue + 8, courtId);
    int baller = NbashBlockBaller();
    if (sel && baller > 0) W32(sel + 20, uint32_t(baller));
    // the controller-to-side assignment the Select Sides screen makes (CmdPlayNow.SetDefaultPlayersTeam; LaunchChallengeMatch writes the
    // same block): *(*(*(0x82721898)+12)+2752) +12..+24 = team of controllers 1..4 - pad 1 on the home side (0), the rest out (-1)
    uint32_t sides = b ? R32(b + 2752) : 0;
    if (sides) { W32(sides + 12, 0); W32(sides + 16, 0xFFFFFFFFu); W32(sides + 20, 0xFFFFFFFFu); W32(sides + 24, 0xFFFFFFFFu); }
    // and each pad's profile (CmdPlayNow.SetPlayersCurrentProfile, same block +32..+44): pad 1 = the active profile (whose created
    // players include the story baller), the rest none - MountCreatePlayersInDatabases loads the bodies of these profiles' players
    static const int prof = [] { const char* e = getenv("NBASH_BLOCK_PROFILE"); return e && *e ? atoi(e) : 0; }();
    if (sides) { W32(sides + 32, uint32_t(prof)); W32(sides + 36, 0xFFFFFFFFu); W32(sides + 40, 0xFFFFFFFFu); W32(sides + 44, 0xFFFFFFFFu); }
    Log("[freeroam] launch: venue %d (court id %u), baller %d, user slot %d, pad sides %08X\n", idx, courtId, baller, sel ? (int)R32(sel + 20) : -1, sides);
    // the game's own calls, in the order the Select Sides and court-pick screens make them: created players' bodies into the databases
    // (without it the story baller was a floating jersey and shorts), then the Practice launch
    auto call = [&](const char* text) {
        uint32_t path = AllocSystem(uint32_t(strlen(text)) + 16, 16); memcpy(base + path, text, strlen(text) + 1);
        PPCContext c = ctx; c.r3.u64 = path; c.r4.u64 = 0; c.r5.u64 = 0; c.r6.u64 = 0; c.r1.u64 = (ctx.r1.u32 - 1024) & ~15u;
        Log("[freeroam] calling %s\n", text); __imp__sub_822DFB10(c, base); };
    call("_global.CmdPlayNow.MountCreatePlayersInDatabases");
    call("_global.CmdGame.LaunchPractice");
}

// ============================================================================================================================
// STORY FREE ROAM (5 Dec 2026, recode). The original Homecourt Challenge runs unchanged; between its matches the player roams the story
// court inside the story's own match world:
//   hub (Playground, seen by CmdPlayground.GetChallengeList)  ->  ChallengeAccepted(0) with roam on  ->  the match world loads; while
//   roaming the HUD is hidden, the other players are held (idle behaviours), The Block layer (walk, park camera, people, talk) runs
//   accepting a challenger  ->  roam off, CmdGame.QuitMatch  ->  hub  ->  ChallengeAccepted(0) with roam off: the original intro and
//   the regular match  ->  after it the story's results, the hub again  ->  roam again.
// NBASH_BLOCK_STORYROAM=1 turns it on (with NBASH_BLOCK=1).
std::atomic<bool> g_storySession{false};
std::atomic<int> g_roamWorld{0};   // counts free-roam worlds (drivecam.cpp places people once per world)
static std::atomic<bool> s_roamOn{false}, s_roamPending{false}, s_wantMatch{false}, s_inMatch{false};
std::atomic<uint64_t> g_bootMenuAt{0};   // the autosave notice / Select Profile screens are being accepted (0 = no)
static std::atomic<uint64_t> s_hubCallAt{0};
static std::atomic<uint64_t> s_recTabAt{0};   // the hub showed its recruit list with your team full (it may be waiting on its Recruit tab)
static std::string s_roamQueued; static std::mutex s_roamMx;
bool NbashRoamActive() { return s_roamOn.load(); }
bool NbashStoryMatchActive() { return g_storySession.load() && s_inMatch.load() && !s_roamOn.load(); }   // a real story match is being played
static std::string s_lastCall;   // the last call the pump made
static void RoamQueue(const std::string& path) { std::lock_guard lk(s_roamMx); s_roamQueued = path; }
// 5 Dec 2026, walk-up recruiting. When the story asks for two recruits, the hub's recruit list (player ids, in the menu's order) is
// caught (GetRecruitList asks sub_8215EC10 for each one's name); the story court loads as free roam with the candidates standing
// around it; walking up to one and accepting picks him. With two picked, the game is taken back to its own Recruit screen and the
// picks are made there for you (the same press of A on his name the menu takes), so the roster is the game's own.
static std::mutex s_recMx; static std::vector<uint32_t> s_recruitList, s_picks; static bool s_inRecruitList = false;
static std::atomic<int> s_recPhase{0};      // 0 none, 1 recruit roam (pending / on), 2 back on the Recruit screen applying the picks, 3 done
static std::atomic<bool> s_recruitRoam{false};
static std::atomic<bool> s_showTeam{false}; static uint64_t s_teamCloseAt = 0; static int s_teamCloseTries = 0;   // show Team Details on the hub (pump)
// screen held black while the hub's recruit list would show (5 Dec, user: the selection screen still popped up for a moment, both
// right after creating the player and right after recruiting).  s_blackHold until released, s_blackUntil a short tail, s_blackMax a cap
static std::atomic<bool> s_blackHold{false};
static std::atomic<uint64_t> s_blackUntil{0}, s_blackMax{0};
static void BlackOn(uint64_t maxMs) { s_blackHold = true; s_blackMax = NbashMs() + maxMs; }
static void BlackOff(uint64_t tailMs) { s_blackUntil = NbashMs() + tailMs; s_blackHold = false; }
bool NbashPresentFreeze() { return s_freezeShow.load(); }
bool NbashPresentKeepBright() { return s_contFast.load() && !s_roamOn.load(); }
bool NbashPresentFreezeArm() { return s_roamOn.load() || g_storySession.load(); }   // any free roam (the crane into a match starts there too)
bool NbashPresentHold() { uint64_t n = NbashMs(); return (s_blackHold.load() && n < s_blackMax.load()) || n < s_blackUntil.load(); }
// 5 Dec 2026: at the recruit step you are alone on your team, and the match then starts with YOU taking the ball out (held in place).
// For the recruit court only, the career's two empty team slots (career +2004 / +2008; career = *(*(*(0x82721850)+28)+28), what
// CmdPlayground.Recruit fills through sub_821E2528) get two stand-ins: a team mate inbounds instead, and the stand-ins are hidden
// (drivecam.cpp). The slots are emptied again before the game's own Recruit screen signs your two picks.
static uint32_t s_standIn[2] = {};
static uint32_t CareerPtr() { uint32_t a = R32(0x82721850); if (!a) return 0; a = R32(a + 28); if (!a) return 0; return R32(a + 28); }
bool NbashRecruitStandIn(uint32_t id) { return id && s_recruitRoam.load() && (id == s_standIn[0] || id == s_standIn[1]); }
[[maybe_unused]] static void StandInsOn(const std::vector<uint32_t>& candidates)
{
    uint32_t c = CareerPtr(); if (!c || R32(c + 2004) || R32(c + 2008)) { Log("[recruit] team slots not empty - no stand-ins\n"); return; }
    int n = 0;
    for (uint32_t id = 1017; id >= 1000 && n < 2; id--) if (std::find(candidates.begin(), candidates.end(), id) == candidates.end()) s_standIn[n++] = id;
    W32(c + 2004, s_standIn[0]); W32(c + 2008, s_standIn[1]);
    Log("[recruit] stand-in team mates %u %u (hidden) so you do not have to take the ball out\n", s_standIn[0], s_standIn[1]);
}
static void StandInsOff()
{
    uint32_t c = CareerPtr(); if (!c) return;
    if (s_standIn[0] && R32(c + 2004) == s_standIn[0]) W32(c + 2004, 0);
    if (s_standIn[1] && R32(c + 2008) == s_standIn[1]) W32(c + 2008, 0);
    Log("[recruit] stand-ins taken off the team (slots %u %u)\n", R32(c + 2004), R32(c + 2008));
}
bool NbashRecruitRoam() { return s_recruitRoam.load(); }
// 5 Dec 2026 (user: walk with no ball, a real walk and run): alone on his team at the recruit step, the game makes you the inbounder -
// ball in hand, held in place (walked by hand, no walk cycle). So two of the story's own recruits are signed as team mates (the game's
// own recruit function) just before the court loads: one of them takes the ball out and you walk and run like after recruiting. Once
// you have picked your two, whoever you did not pick is taken off the team again (CmdPlayground.RemoveTeammate) and your picks signed.
// NBASH_RECRUIT_MATES=0: the old way (alone, walked by hand).
static std::vector<uint32_t> s_placeholders; static std::atomic<bool> s_signPlaceholders{false}, s_teamMates{false};
bool NbashRoamDemoOk() { return g_storySession.load() && s_roamOn.load() && !s_recruitRoam.load() && s_recPhase.load() == 0; }
bool NbashRecruitAlone() { return s_recruitRoam.load() && !s_teamMates.load(); }
// 6 Dec 2026 (user: the left stick must walk him smoothly in ANY direction; he kept facing the ball, strafing and backpedalling): the
// game's own off-ball driver keeps every controlled player facing the play (traced: heading stuck, back-pedal / defensive slide when
// walking away from it), and no signal turned that off. So in free roam you are always walked by hand, like on the recruit court: the
// game sees a centred stick (its driver idles), and drivecam.cpp moves you, turns you smoothly into the stick direction and asks for the
// walk / run cycle. NBASH_ROAM_HANDWALK=0 gives the game's own movement back.
bool NbashRoamHandWalk()
{
    // (6 Dec, later: once his "basket" is kept ahead of him - drivecam.cpp AimPut - the game's own walk / run turns him properly in
    //  every direction, with its real animations, so the hand walk is only for the recruit court now; NBASH_ROAM_HANDWALK=1 forces it)
    static const bool on = getenv("NBASH_ROAM_HANDWALK") && *getenv("NBASH_ROAM_HANDWALK") == '1';
    static bool fileOff = false; static uint64_t chk = 0;   // (test: a file "nbash_nohandwalk" = the game's own movement)
    if (NbashMs() - chk > 1000) { chk = NbashMs(); fileOff = GetFileAttributesA("nbash_nohandwalk") != INVALID_FILE_ATTRIBUTES; }
    return s_roamOn.load() && ((on && !fileOff) || NbashRecruitAlone());
}
static std::vector<uint32_t> s_candidates;   // the recruit list as it was when the recruit court was asked for
std::vector<uint32_t> NbashRecruitCandidates() { std::lock_guard lk(s_recMx); return s_candidates; }
extern "C" PPC_FUNC(__imp__sub_8215EC10);
PPC_FUNC(sub_8215EC10)
{
    if (s_inRecruitList) { std::lock_guard lk(s_recMx); if (s_recruitList.size() < 32) s_recruitList.push_back(ctx.r4.u32); }
    __imp__sub_8215EC10(ctx, base);
}
static void RoamQueue(const std::string& path);
void NbashScriptPress(const char* keys, int ms, int gap); bool NbashScriptBusy();
extern "C" PPC_FUNC(__imp__sub_821AB8B0);
PPC_FUNC(sub_821AB8B0)
{
    { std::lock_guard lk(s_recMx); s_recruitList.clear(); }
    s_inRecruitList = true; __imp__sub_821AB8B0(ctx, base); s_inRecruitList = false;
    if (!g_storySession.load()) return;
    std::vector<uint32_t> list, picks; { std::lock_guard lk(s_recMx); list = s_recruitList; picks = s_picks; }
    std::string l; for (uint32_t id : list) l += " " + std::to_string(id);
    Log("[recruit] hub recruit list (%zu):%s | phase %d | menu context %d\n", list.size(), l.c_str(), s_recPhase.load(), (int)R32(0x825609C0));
    if (s_recPhase.load() == 5) { s_recPhase = 6; s_showTeam = true; Log("[recruit] hub back - showing Team Details\n"); return; }
    if (s_recPhase.load() == 6)
    {   // Team Details closed: the hub's first-visit message is up (it held the challenge list back) - it is closed for you and the
        // screen stays black until the court is up for free roam
        s_recPhase = 7; BlackOn(30000); Log("[recruit] Team Details closed - on to free roam\n"); return;   // (the pump closes the message)
    }
    static uint64_t lastAt = 0; uint64_t now = NbashMs(); if (now - lastAt < 2000) return; lastAt = now;
    static const bool recruitRoamEnv = !(getenv("NBASH_RECRUIT_ROAM") && *getenv("NBASH_RECRUIT_ROAM") == '0');   // walk-up recruiting (0 = the game's menu)
    // research: a file "nbash_recruitmenu" in the game folder = the game's own recruit menu this time (to compare with the original)
    const bool recruitRoam = recruitRoamEnv && GetFileAttributesA("nbash_recruitmenu") == INVALID_FILE_ATTRIBUTES;
    // (6 Dec 2026: after a challenge was accepted the hub lists its spare players again and the recruit court came back instead of the
    //  match) - it is the recruit step only while your two team slots are empty
    const bool teamEmpty = [] { uint32_t c = CareerPtr(); return c && !R32(c + 2004) && !R32(c + 2008); }();
    // (an EMPTY list counts too: continuing a story with nobody left to recruit, the hub still came up on its Recruit tab and sat there)
    if (recruitRoam && s_recPhase.load() == 0 && !teamEmpty)
    {
        if (!list.empty()) Log("[recruit] your team is full - the hub's recruit list is left alone\n");
        // (v310, 11 Dec: after the boss win the game's own playground screen came up on its Recruit tab and waited for you) - if the
        //  hub does not list its challenges by itself in the next seconds, it is walked to Challenges for you (see the pad poll)
        // (also with a challenge accepted: in a continued story the hub came up on Recruit when the boss game was to start, and sat there)
        if (now - s_hubCallAt.load() > 20000) s_recTabAt = now;
        if (s_contFast.load() && !s_wantMatch.load()) { BlackOn(40000); s_freezeShow = true; }   // continued story: the hub is never drawn - the last picture stays until the court is up
    }
    if (recruitRoam && s_recPhase.load() == 0 && !list.empty() && teamEmpty)
    {   // the story wants recruits: the court comes up with them on it
        s_recPhase = 1; s_recPhaseAt = NbashMs(); s_recruitRoam = true; s_roamPending = true; { std::lock_guard lk(s_recMx); s_candidates = list; }
        BlackOn(30000);   // the recruit list never shows: held until the court is up
        // v315 (11 Dec 2026, user: "have it zoom down to the player after the name your homecourt screen instead of black"): the last
        // picture (the view over your home court) stays while the court loads, and free roam opens with the crane coming down to you.
        s_freezeShow = true; s_craneIntro = true;
        { static const bool mates = !(getenv("NBASH_RECRUIT_MATES") && *getenv("NBASH_RECRUIT_MATES") == '0');
          if (mates && list.size() >= 2) { std::lock_guard lk(s_recMx); s_placeholders = { list[0], list[1] }; s_signPlaceholders = true; } }
        Log("[recruit] loading the court - walk up to the recruits\n");
        // the story's "Pick two recruits" note is up over the hub: it is closed first (A), or the court loads behind it and stays black
        // The note can come up a moment after the list, so it gets three presses ~1.8 s apart; a press that lands on the list itself
        // would recruit the highlighted name, so the game's recruit function is held off until the court is up (sub_821E2528 below)
        NbashScriptPress("J", 200, 1800); NbashScriptPress("J", 200, 1800); NbashScriptPress("J", 200, 1200);
        // (StandInsOn(list) is not used: the team slots hold player records, not ids - writing ids there is wrong)
        { void NbashStoryPlayersReset(); NbashStoryPlayersReset(); }
        RoamQueue("@challenge:0");
    }
    else if (s_recPhase.load() == 2)
    {   // back on the Recruit screen with the picks: each is the A press on his name (the cursor starts on the first name, and the list
        // closes up after each recruit)
        std::vector<int> order; std::vector<uint32_t> cur = list;
        for (uint32_t id : picks) { auto it = std::find(cur.begin(), cur.end(), id); if (it == cur.end()) { Log("[recruit] %u is not on the list any more\n", id); continue; } order.push_back(int(it - cur.begin())); cur.erase(it); }
        for (int idx : order) { for (int k = 0; k < idx; k++) NbashScriptPress("V", 150, 450); NbashScriptPress("J", 200, 2500); Log("[recruit] recruiting list place %d\n", idx); }
        // (Team Details is accepted when the hub lists its challenges behind it - see GetChallengeList)
        { std::lock_guard lk(s_recMx); s_picks.clear(); }
        s_recPhase = 3;
    }
}
// theblock.cpp: you picked this baller on the court
extern "C" PPC_FUNC(__imp__sub_821E6B90);
// 5 Dec 2026: the people standing around the recruit court are the playground's own ballers, but the game's recruit candidates are
// not loaded into that world. A baller you pick on the court is put on the career's playground list in the place of a candidate he is
// not (node: +0 his character object (+0x68 = player id), +20 his key = the playground's recruit-challenge id, i.e. the list's base key +
// (id - 1000); that key's availability record +24 = 1), so the game's own Recruit screen lists him and signs him.
static std::atomic<uint64_t> s_swapAt{0};
// 6 Dec 2026 (user: a cool transition after you pick your team mates): the camera cranes up high over the court (2 s), that aerial view
// holds (drifting) while the game reloads the court with your team, then it swoops back down behind you (2.4 s)
static std::atomic<uint64_t> s_craneUpAt{0}, s_craneDownAt{0};
static std::atomic<uint64_t> s_acceptAt{0}, s_holdSince{0}; static std::atomic<int> s_acceptIdx{0}; static std::atomic<bool> s_holdForMatch{false}; static std::atomic<uint64_t> s_matchCalledAt{0}, s_roamCalledAt{0};
extern std::atomic<uint64_t> g_matchCamAt;   // drivecam.cpp
// (6 Dec 2026, user: after I make my player the recruit music must not play) - the story's loading / transition steps count as free
// roam for the music: the recruit court loading, the team swap after recruiting, and the hold between them (music.cpp)
bool NbashRoamLoading() { int ph = s_recPhase.load(); return s_roamPending.load() || (ph >= 1 && ph <= 7) || s_freezeShow.load() || s_craneUpAt.load() != 0; }
// (user 6 Dec: after it pans out it must keep zooming up slowly) - the crane ends on a lens 1 / kCrop wider, its picture cropped back to
// the normal view (renderer); the held picture then widens from that crop to the whole frame (the camera still rising), and on the way
// down the lens comes back to normal
static const float kCrop = 0.80f;
int NbashCranePhase(float& t);
float NbashCraneCrop()
{
    float t; int cp = NbashCranePhase(t); if (cp != 1) return 1.0f;
    float u = std::clamp(t, 0.0f, 1.0f), e = u * u * (3 - 2 * u); return 1.0f - (1.0f - kCrop) * e;
}
float NbashCraneFovK()
{
    float t; int cp = NbashCranePhase(t);
    if (cp == 1) return 1.0f / NbashCraneCrop();
    if (cp == 2) { float u = std::clamp(t, 0.0f, 1.0f), e = u * u * (3 - 2 * u); return 1.0f / kCrop + (1.0f - 1.0f / kCrop) * e; }
    return 1.0f;
}
int NbashCranePhase(float& t)
{
    uint64_t n = NbashMs();
    if (s_craneDownAt.load()) { t = (int64_t(n) - int64_t(s_craneDownAt.load())) / 2400.0f; if (t < 1) return 2; s_craneDownAt = 0; }
    if (s_craneUpAt.load()) { t = (int64_t(n) - int64_t(s_craneUpAt.load())) / 2000.0f; return 1; }
    return 0;
}
extern "C" PPC_FUNC(__imp__sub_821E2528);
// the game's recruit function: held off while the recruit court is being loaded (the presses that close the "Pick two recruits" note
// must never sign anybody); our own signing calls __imp__ directly
PPC_FUNC(sub_821E2528)
{
    if (g_storySession.load() && s_recPhase.load() == 1) { Log("[recruit] the recruit list's own recruit held off (id %u)\n", ctx.r4.u32); ctx.r3.u64 = 0; return; }
    __imp__sub_821E2528(ctx, base);
}
// 11 Dec 2026, test help: the score. The HUD's update (sub_8226BB10, this = r3) walks a list at this+44; the entry's +76 and +80 are
// the two teams' points (what UpdateScore shows). A flashcall line "score <a> <b>" writes them (to end test matches quickly).
static std::atomic<uint32_t> s_hudObj{0};
extern "C" PPC_FUNC(__imp__sub_8226BB10);
PPC_FUNC(sub_8226BB10) { if (ctx.r3.u32 >= 0x40000000u) s_hudObj = ctx.r3.u32; __imp__sub_8226BB10(ctx, base); }
static void FixCrewConflicts(uint8_t* base);
// 11 Dec 2026 (v308): WINNING a story match ended the game - a stack overflow in the game's own clean-up (sub_823B7A18, endless
// recursion) on the way back to the hub; losing was fine. It happened in the 6 Dec build too. The picks used to be written into the
// playground list in place of a candidate - his player AND his key (+20) - and the key change is the suspect: the game's recruit
// function (sub_821E2528: finds the list entry holding that player, swaps the entry's player with the team slot's) never touches the
// key. Now nothing in the list is changed for good: while the court is still up the picks' player records are remembered here, and
// at signing a pick who is not on the list borrows an entry for the one call (SignFinalTeam) and the entry gets its own player back.
static std::map<uint32_t, uint32_t> s_pickChar;
static void SwapPicksIn(PPCContext& ctx, uint8_t* base)
{
    (void)ctx; (void)base;
    std::vector<uint32_t> picks; { std::lock_guard lk(s_recMx); picks = s_picks; }
    uint32_t NbashCharOfId(uint32_t);
    for (uint32_t id : picks) { uint32_t ch = NbashCharOfId(id); if (ch) { std::lock_guard lk(s_recMx); s_pickChar[id] = ch; } Log("[recruit] pick %u: player record %08X\n", id, ch); }
}
void NbashStoryRecruitPick(uint32_t id)
{
    size_t n; { std::lock_guard lk(s_recMx); if (std::find(s_picks.begin(), s_picks.end(), id) == s_picks.end()) s_picks.push_back(id); n = s_picks.size(); }
    Log("[recruit] picked %u (%zu of 2)\n", id, n);
    if (n >= 2)
    {
        s_swapAt = NbashMs() + 2300;   // the pump signs your picks and leaves the court once the camera has craned up over the court
        s_craneUpAt = NbashMs() + 150; s_craneDownAt = 0;
    }
}
void NbashRoamHudInit()
{
    if (!g_storySession.load()) return;
    s_contFast = false;
    if (s_roamPending.exchange(false)) { bool crane = s_craneUpAt.exchange(0) != 0; if (s_craneIntro.exchange(false)) crane = true; if (crane) s_craneDownAt = NbashMs() + 500; BlackOff(s_freezeShow.exchange(false) ? 700 : 150); if (s_recPhase.load() >= 7) s_recPhase = 0; g_roamWorld++; s_roamOn = true; g_blockLaunched = true; void NbashBlockRoamBegin(); NbashBlockRoamBegin(); Log("[roam] match world up - free roam on\n"); }
    // at the recruit step you are alone on your team, so the match starts with YOU inbounding - holding the ball, locked in place. The
    // ball is let go once (the game's own shot) so you can walk; nobody plays it after that
    { static uint64_t once = 0; if (s_roamOn.load() && s_recruitRoam.load() && NbashMs() - once > 20000) { once = NbashMs(); Log("[recruit] court up (you are inbounding)\n"); } }
}
static std::atomic<int> s_wantIdx{0};
void NbashStoryRoamAccept(int hubIdx)
{
    if (!s_roamOn.load() || s_acceptAt.load()) return;
    // (6 Dec 2026, user: the original select screen pops up when a match starts) - the camera cranes up over the court first, then the
    // court's last picture holds (drifting) through the hub until the match is on screen, and the match fades in
    s_acceptIdx = hubIdx < 0 ? 0 : hubIdx; s_acceptAt = NbashMs() + 2300; s_craneUpAt = NbashMs() + 150; s_craneDownAt = 0;
    Log("[roam] challenge %d accepted - craning up, then back to the story for the real match\n", s_acceptIdx.load());
}
static void AcceptNow()
{
    s_roamOn = false; g_blockLaunched = false; s_wantMatch = true; s_wantIdx = s_acceptIdx.load();
    BlackOn(40000); s_freezeShow = true; s_holdForMatch = true; s_holdSince = NbashMs();
    Log("[roam] challenge %d - back to the story for the real match\n", s_wantIdx.load());
    RoamQueue("_global.CmdGame.QuitMatch");
}
// the hub's challenge ids: GetChallengeList asks sub_821DF6C8(list, ids out, count out) for them
static bool s_inChallengeList = false;
// 6 Dec 2026 (user: fix the freezing) - both freezes after recruiting / accepting a challenge hung the game's main thread in
// sub_8211B630(?, player): it slides a point from the player (+0x110D0) toward the basket (+0x111D0) in fixed steps until the point is
// within a small radius of it, then walks him there. A player the game had hidden 2 km away (the recruit court's team mate taken off
// with RemoveTeammate is parked at ~2013, 2031) makes every step jump ~29 m, the point never lands inside the radius and the loop
// never ends. Such a player (more than 60 m from the basket) is skipped: there is nowhere on a court for him to walk anyway.
extern "C" PPC_FUNC(__imp__sub_8211B630);
PPC_FUNC(sub_8211B630)
{
    uint32_t pl = ctx.r4.u32;
    if (pl >= 0x40000000u && pl < 0xC0000000u)
    {
        auto F = [&](uint32_t a) { uint32_t u = R32(a); float f; memcpy(&f, &u, 4); return f; };
        float dx = F(pl + 0x110D0) - F(pl + 0x111D0), dz = F(pl + 0x110D8) - F(pl + 0x111D8), d2 = dx * dx + dz * dz;
        if (!(d2 < 3600.0f))
        { static int n = 0; if (n++ < 20) Log("[guard] player %08X is %.0f m from the basket (hidden) - the game's walk-to-the-basket step skipped (it would loop forever)\n", pl, d2 == d2 ? std::sqrt(d2) : -1.0f); return; }
    }
    __imp__sub_8211B630(ctx, base);
}
extern "C" PPC_FUNC(__imp__sub_821DF6C8);
PPC_FUNC(sub_821DF6C8)
{
    uint32_t idsAt = ctx.r4.u32, cntAt = ctx.r5.u32;
    __imp__sub_821DF6C8(ctx, base);
    if (!s_inChallengeList) return;
    int n = (int)PPC_LOAD_U32(cntAt); if (n < 0 || n > 64) return;
    int ids[64]; std::string l; for (int i = 0; i < n; i++) { ids[i] = (int)PPC_LOAD_U32(idsAt + 4 * i); l += " " + std::to_string(ids[i]); }
    void NbashBlockSetHubList(const int*, int); NbashBlockSetHubList(ids, n);
    Log("[roam] hub challenge list (%d):%s\n", n, l.c_str());
}
// CmdPlayground.GetChallengeList (sub_821AB450): the Playground hub is building its challenge list
extern "C" PPC_FUNC(__imp__sub_821AB450);
PPC_FUNC(sub_821AB450)
{
    s_inChallengeList = true; __imp__sub_821AB450(ctx, base); s_inChallengeList = false;
    if (!g_storySession.load()) return;
    Log("[roam] hub challenge list | menu context %d\n", (int)R32(0x825609C0));
    s_recTabAt = 0;
    if (s_recPhase.load() == 7) s_recPhase = 8;   // the message is closed: no more presses
    if (s_recPhase.load() == 5) { s_recPhase = 6; s_showTeam = true; Log("[recruit] hub back - showing Team Details\n"); return; }
    // (6 Dec 2026, user: after recruiting the match glitched - it did not start, then it started outside the court) - the hub lists its
    // challenges as Team Details comes up (and while it is up): nothing starts then; a challenge you accepted waits until Team Details
    // is closed and the story moves on
    if (s_recPhase.load() == 6 || s_recPhase.load() == 5) { Log("[roam] hub challenge list while Team Details is up - left alone%s\n", s_wantMatch.load() ? " (your challenge waits)" : ""); return; }

    {   // v315 (11 Dec 2026, a story continued at its recruit step): the hub filled the team by itself (Team Details came up), the recruit
        // court never loaded, and the recruit step stayed "on" for good - the game's own playground screen then sat there. With the two
        // team places filled there is nothing left to recruit: the step is over and the story goes on to free roam.
        uint32_t c = CareerPtr(); const bool teamFull = c && R32(c + 2004) && R32(c + 2008);
        // (22:35: it also fired in a NEW story - the recruit court's two stand-in team mates fill the places while the court loads - and
        //  skipped the recruiting. Only when the step has been on for 25 s with no court.)
        if ((s_recPhase.load() == 1 || s_recPhase.load() == 2) && teamFull && !s_roamOn.load() && !NbashScriptBusy() && NbashMs() - s_recPhaseAt.load() > 25000)
        { Log("[recruit] the team is full while the recruit step was still on - the step is closed, on to free roam\n"); s_recPhase = 0; s_recruitRoam = false; s_roamPending = false; BlackOn(30000); }
    }
    if (s_recPhase.load() == 1 || s_recPhase.load() == 2 || NbashScriptBusy()) { Log("[roam] hub challenge list while recruiting - left alone\n"); return; }
    uint64_t now = NbashMs(); if (now - s_hubCallAt.load() < 2000) return; s_hubCallAt = now;   // (it lists twice in a row)
    { void NbashStoryPlayersReset(); NbashStoryPlayersReset(); }   // the next world brings its own players
    if (s_roamOn.exchange(false)) { g_blockLaunched = false; }
    if (s_wantMatch.exchange(false)) { s_inMatch = true; void NbashBlockCourtRestore(); NbashBlockCourtRestore(); Log("[roam] hub: starting the real match\n"); }
    else { s_inMatch = false; s_roamPending = true; s_wantIdx = 0; Log("[roam] hub: loading the court for free roam\n"); }
    if (s_recPhase.load() == 3) { s_recPhase = 4; NbashScriptPress("J", 200, 600); Log("[recruit] team signed - Team Details accepted\n"); }   // it is up over the hub
    if (GetFileAttributesA("nbash_stayhub") != INVALID_FILE_ATTRIBUTES) { Log("[roam] research: nbash_stayhub - staying on the hub\n"); return; }   // (the Start menu work: see the hub)
    RoamQueue("@challenge:" + std::to_string(s_wantIdx.load()));
}
// runs on the pad poll (XamInputGetState): queued story calls, 1.5 s after they were queued so the hub has finished building
static void FlashCall(PPCContext& ctx, uint8_t* base, const std::string& path, const char* arg)
{
    static uint32_t buf = 0; if (!buf) buf = AllocSystem(256, 16);
    memset(base + buf, 0, 256); memcpy(base + buf, path.c_str(), path.size() + 1);
    PPCContext c = ctx; c.r3.u64 = buf; c.r4.u64 = 0; c.r5.u64 = 0; c.r6.u64 = 0; c.r1.u64 = (ctx.r1.u32 - 1024) & ~15u;
    if (arg) { memcpy(base + buf + 128, arg, strlen(arg) + 1); c.r6.u64 = 1; c.r7.u64 = buf + 128; }
    Log("[roam] calling %s(%s)\n", path.c_str(), arg ? arg : "");
    __imp__sub_822DFB10(c, base);
}
static bool GuestOk(uint32_t a) { return a >= 0x40000000u && a < 0xC0000000u; }
// 6 Dec 2026 (user: your full team's stats as a Start menu choice): the career's team - you (+2000) and your two team mates (+2004,
// +2008), each a character object with the player id at +0x68. Ratings: "want" holds what playerstats.bin says for each (theblock.cpp);
// the object is searched once for those 8 numbers (32-bit) so the live ones (your progress) are read from where the game keeps them.
static int s_teamPtrOff = -1, s_teamRatOff = -1, s_teamKind = 0;   // where the 8 ratings live: [obj + ptrOff] (or obj itself, ptrOff -4) + ratOff; kind 4 = 32-bit, 1 = bytes, 5 = floats
static bool s_teamTried = false;
static bool RatAt(uint32_t p, int kind, int out[8])
{
    if (!GuestOk(p) || !GuestOk(p + 64)) return false;
    for (int a = 0; a < 8; a++)
    {
        int v = kind == 4 ? int(R32(p + 4 * a)) : kind == 1 ? int(R8(p + a)) : [&] { uint32_t u = R32(p + 4 * a); float f; memcpy(&f, &u, 4); return (f >= 0 && f <= 100) ? int(f + 0.5f) : -1; }();
        if (v < 0 || v > 99) return false; out[a] = v;
    }
    return true;
}
static uint32_t TeamRec(uint32_t obj) { if (s_teamPtrOff == -4) return obj; uint32_t p = R32(obj + s_teamPtrOff); return GuestOk(p) ? p : 0; }
int NbashStoryTeam(uint32_t ids[3], int live[3][8], bool haveLive[3], const int want[3][8], std::string* names)
{
    uint32_t c = CareerPtr(); if (!GuestOk(c)) return 0;
    uint32_t obj[3] = { R32(c + 2000), R32(c + 2004), R32(c + 2008) };
    for (int k = 0; k < 3; k++) { ids[k] = GuestOk(obj[k]) ? R32(obj[k] + 0x68) : 0; haveLive[k] = false; }
    if (s_teamRatOff < 0 && !s_teamTried)
    {
        for (int k = 1; k < 3 && s_teamRatOff < 0; k++)
        {
            if (!ids[k] || !GuestOk(obj[k]) || want[k][6] <= 1) continue;
            s_teamTried = true;
            auto match = [&](uint32_t base, int span, int ptrOff) {
                static const int kinds[3] = { 4, 1, 5 };
                for (int kk : kinds) for (int off = 0; off <= span; off += (kk == 1 ? 1 : 4))
                {
                    int v[8]; if (!RatAt(base + off, kk, v)) continue;
                    bool ok = true; for (int a = 0; a < 8 && ok; a++) ok = v[a] == want[k][a];
                    if (ok) { s_teamPtrOff = ptrOff; s_teamRatOff = off; s_teamKind = kk; return true; }
                }
                return false; };
            if (match(obj[k], 0x800, -4)) break;
            for (int po = 0; po < 0x400 && s_teamRatOff < 0; po += 4)
            {
                uint32_t p = R32(obj[k] + po); if (!GuestOk(p) || (p & 3)) continue;
                if (match(p, 0x300, po)) break;
            }
        }
        if (s_teamRatOff >= 0) Log("[team] ratings found: %s +0x%X, kind %d\n", s_teamPtrOff == -4 ? "in the character object" : ("via pointer at +0x" + [&] { char t[16]; snprintf(t, sizeof t, "%X", s_teamPtrOff); return std::string(t); }()).c_str(), s_teamRatOff, s_teamKind);
        else if (s_teamTried) Log("[team] ratings not found near the character objects - using playerstats.bin\n");
    }
    if (s_teamRatOff >= 0)
        for (int k = 0; k < 3; k++) if (ids[k] && GuestOk(obj[k]))
        {
            uint32_t r = TeamRec(obj[k]); if (!r) continue;
            haveLive[k] = RatAt(r + s_teamRatOff, s_teamKind, live[k]);
            if (names && s_teamKind == 4 && s_teamRatOff >= 188)
            {   // a playerstats record in memory: last name +8, first name +40 (32 characters each)
                uint32_t rec = r + s_teamRatOff - 188; auto str = [&](uint32_t a) { std::string t; for (int i = 0; i < 32; i++) { uint8_t ch = R8(a + i); if (!ch) break; if (ch < 32 || ch > 126) return std::string(); t += char(ch); } return t; };
                std::string f = str(rec + 40), l = str(rec + 8); std::string nm = f.empty() ? l : l.empty() ? f : f + " " + l;
                if (!nm.empty() && nm.find("cpfirst") == std::string::npos && nm.find("cplast") == std::string::npos) names[k] = nm;
            }
        }
    return 3;
}
// stores (6 Dec 2026): sub_821DC080(manager, look, parts out, 18) turns a 68-byte look (17 create-a-player part hashes) into the model
// parts a player is built from. Your player's look gets what you picked at the clothing store / barber (theblock.cpp
// NbashBlockLookApply); g_storeBuild = this build was asked for by the stores.
static bool g_storeBuild = false;
bool NbashBlockLookApply(uint32_t* w, bool mine);
bool NbashBlockTakeLookRebuild();
extern "C" PPC_FUNC(__imp__sub_821DC080);
PPC_FUNC(sub_821DC080)
{
    uint32_t look = ctx.r4.u32; uint32_t lw[17];
    if (g_storySession.load())
    {   // v319 (12 Dec 2026 00:25, user: "the clothes should not have to switch automatically to the right outfit in the beginning"):
        // which career this is was only learned once your baller was seen walking in free roam, so the court's own build of him came
        // out in the story's stock outfit and he was dressed again afterwards. The career's player is read from the story itself
        // (career +2000, id at +0x68) before any look is built - the court loads with him already in his clothes.
        uint32_t g = R32(0x82721850), a = GuestOk(g) ? R32(g + 28) : 0, c = GuestOk(a) ? R32(a + 28) : 0, me = GuestOk(c) ? R32(c + 2000) : 0, id = GuestOk(me) ? R32(me + 0x68) : 0;
        if (id >= 900 && id < 1000) { void NbashBlockCareer(uint32_t); NbashBlockCareer(id); }
    }
    if (GuestOk(look)) { for (int i = 0; i < 17; i++) lw[i] = R32(look + 4 * i); if (NbashBlockLookApply(lw, g_storeBuild)) for (int i = 0; i < 17; i++) W32(look + 4 * i, lw[i]); }
    __imp__sub_821DC080(ctx, base);
}
// the game's PreviewGear(manager, type, item) rebuilds the career's player (career +2000) from his look; type 2 changes nothing in the
// look itself (0 = outfit, 1 = shoes), and the item alternates because PreviewGear skips a repeat of the same item
static void StoreRebuild(PPCContext& ctx, uint8_t* base)
{
    uint32_t o = R32(0x8272189C); uint32_t st = o ? R32(o + 5200) : 0; uint32_t mgr = st ? R32(st + 60) : 0;
    if (!GuestOk(mgr) || !GuestOk(R32(st + 28)) || !GuestOk(R32(R32(st + 28) + 2000)))
    { static int tries = 0; Log("[store] no player to dress yet (manager %08X)\n", mgr); void NbashBlockLookRetry(); if (tries++ < 40) NbashBlockLookRetry(); return; }
    auto t0 = std::chrono::steady_clock::now();
    static uint32_t flip = 0; flip ^= 1;
    PPCContext c = ctx; c.r1.u64 = (ctx.r1.u32 - 2048) & ~15u; c.r3.u64 = mgr; c.r4.u64 = 2; c.r5.u64 = 0x7000 + flip;
    g_storeBuild = true; __imp__sub_821DB798(c, base); g_storeBuild = false;
    void NbashProfNote(const char*, double); NbashProfNote("dressing your player", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

static void SignFinalTeam(PPCContext& ctx, uint8_t* base)
{
        {   // sign both with the game's own recruit function (what CmdPlayground.Recruit calls): sub_821E2528(career, player id, slot),
        // slot 0 or 1 = the first empty of career +2004 / +2008
        uint32_t g = R32(0x82721850); uint32_t c = g ? R32(R32(g + 28) + 28) : 0;
        std::vector<uint32_t> picks; { std::lock_guard lk(s_recMx); picks = s_picks; s_picks.clear(); }
        if (c) for (int slot = 1; slot >= 0; slot--)
        {   // the recruit court's team mates you did not pick leave the team again
            uint32_t o = R32(c + 2004 + 4 * slot); if (!o) continue; uint32_t id = R32(o + 0x68);
            if (std::find(picks.begin(), picks.end(), id) != picks.end()) continue;
            char a[8]; snprintf(a, sizeof a, "%d", slot); FlashCall(ctx, base, "_global.CmdPlayground.RemoveTeammate", a);
            if (R32(c + 2004 + 4 * slot)) { Log("[recruit] RemoveTeammate(%d) left %u on the team - slot cleared\n", slot, id); W32(c + 2004 + 4 * slot, 0); }
            else Log("[recruit] %u off the team again (slot %d)\n", id, slot);
            // (6 Dec 2026: emptying the slot by hand instead left the game thinking your team was empty - RemoveTeammate stays)
        }
        s_teamMates = false;
        for (uint32_t id : picks)
        {
            if (c && ((R32(c + 2004) && R32(R32(c + 2004) + 0x68) == id) || (R32(c + 2008) && R32(R32(c + 2008) + 0x68) == id))) { Log("[recruit] %u is already on the team\n", id); continue; }
            if (!c) break; int slot = R32(c + 2004) == 0 ? 0 : R32(c + 2008) == 0 ? 1 : -1; if (slot < 0) break;
            // (v308) is he on the playground list? If not he borrows an entry for the call: the entry's own player goes back after it
            uint32_t own = 0, borrow = 0, borrowed = 0, pickCh = 0; { std::lock_guard lk(s_recMx); auto it = s_pickChar.find(id); if (it != s_pickChar.end()) pickCh = it->second; }
            for (uint32_t node = R32(c + 24), n = 0; node && n < 40; node = R32(node + 44), n++)
            {
                uint32_t o = R32(node); if (!o) continue; uint32_t oid = R32(o + 0x68);
                if (oid == id) { own = node; break; }
                if (!borrow && std::find(picks.begin(), picks.end(), oid) == picks.end()) borrow = node;
            }
            if (!own)
            {
                if (!borrow || !pickCh) { Log("[recruit] %u cannot be signed (list entry %08X, his record %08X)\n", id, borrow, pickCh); continue; }
                borrowed = R32(borrow); W32(borrow, pickCh);
            }
            PPCContext cc = ctx; cc.r3.u64 = c; cc.r4.u64 = id; cc.r5.u64 = (uint32_t)slot; cc.r1.u64 = (ctx.r1.u32 - 1024) & ~15u;
            __imp__sub_821E2528(cc, base);
            if (!own) { uint32_t now = R32(borrow); W32(borrow, borrowed); Log("[recruit] %u borrowed the list entry of %u for signing (the entry held %08X after it, %u is back in it)\n", id, R32(borrowed + 0x68), now, R32(borrowed + 0x68)); }
            Log("[recruit] %u signed into team slot %d (slot now %08X)\n", id, slot, R32(c + 2004 + 4 * slot));
        }
        { std::lock_guard lk(s_recMx); s_pickChar.clear(); }
        FixCrewConflicts(base);
    }
}
// 6 Dec 2026 (user: his head must aim where he walks/runs): the head and spine turn of every character comes from the game's attitude
// data (EA::Ant PaAttitudeData: HeadPitchMult, HeadYawMult, SpinePitchMult, SpineYawMult, ...), which makes him glance at random targets
// and the ball. In free roam the two yaw factors are set to 0, so his head stays straight over his body - the way he walks or runs
// (the body already turns into the walk); nodding and blinking are left alone. Every record is found by its fixed start (0.5 0.5 0.25
// 0.25 0.5 0 0 0 0 30), once a few seconds into each free-roam world, and the old values go back when free roam ends (matches keep
// the game's own head tracking - looking at the ball and the hoop).
// v318 (11 Dec 2026 23:16, user: "some area where I run the head locks on to a target"): SEEN in the gym - running sideways his body was
// side-on but his head was turned to one end of the court at 5 of 6 spots. The one scan 3 s into the world missed records (the game
// builds more of them later, and some start with other factors than 0.5 / 0.5 / 0.25 / 0.25). Now: the scan runs on its OWN thread
// (it reads the game's memory through ReadProcessMemory, so it cannot fault and no longer stalls a frame - the old scan on the game's
// thread was a visible hitch), 3 s, 9 s, 20 s and 45 s into every free-roam world; a record is anything whose first five values are
// factors 0..1 followed by 0 0 0 0 30; BOTH yaw and pitch factors of head and spine go to 0 (values 0..3). Old values go back when
// free roam ends.
static std::mutex s_headMx; static std::vector<std::pair<uint32_t, std::array<uint32_t, 4>>> s_headSaved;
static std::atomic<bool> s_headBusy{false};
static void RoamHeadScan(uint8_t* base, int pass)
{
    std::vector<uint8_t> buf(1 << 20); int n = 0, strict = 0; HANDLE me = GetCurrentProcess();
    auto f = [](const uint8_t* q) { uint32_t v; memcpy(&v, q, 4); v = __builtin_bswap32(v); float x; memcpy(&x, &v, 4); return x; };
    for (uint64_t a = 0x40000000; a < 0xC0000000; )
    {
        MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(base + a, &mi, sizeof mi)) break;
        uint64_t rb = (uint64_t)((uint8_t*)mi.BaseAddress - base), re = rb + mi.RegionSize;
        if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY)))
            for (uint64_t c = std::max(rb, a); c < re; c += buf.size() - 64)
            {
                SIZE_T got = 0, want = (SIZE_T)std::min<uint64_t>(buf.size(), re - c);
                if (!ReadProcessMemory(me, base + c, buf.data(), want, &got) || got < 44) continue;
                for (size_t o = (4 - (c & 3)) & 3; o + 40 <= got; o += 4)
                {
                    const uint8_t* q = buf.data() + o;
                    if (q[36] != 0x41 || q[37] != 0xF0 || q[38] || q[39]) continue;                      // value 9 = 30.0
                    static const uint8_t z16[16] = {}; if (memcmp(q + 20, z16, 16)) continue;           // values 5..8 = 0
                    bool ok = true, any = false; for (int k = 0; k < 5 && ok; k++) { float x = f(q + 4 * k); ok = x == 0.0f || (x >= 0.01f && x <= 1.0f); if (k < 4 && x > 0.0f) any = true; }   /* (a plain small integer read as a float is ~1e-44: not a factor) */
                    if (!ok || f(q + 16) <= 0.0f) continue;
                    uint32_t r = (uint32_t)(c + o);
                    std::lock_guard lk(s_headMx);
                    bool have = false; for (auto& sv : s_headSaved) if (sv.first == r) { have = true; break; }
                    if (!any && !have) continue;                                                        // all four already 0 and not ours: not a record we know
                    if (!have) { std::array<uint32_t, 4> old; for (int k = 0; k < 4; k++) memcpy(&old[k], q + 4 * k, 4); s_headSaved.push_back({ r, old }); n++; if (f(q) == 0.5f && f(q + 4) == 0.5f) strict++; }
                    if (any) { uint8_t z[16] = {}; SIZE_T w = 0; WriteProcessMemory(me, base + r, z, 16, &w); }
                }
            }
        a = re;
    }
    if (pass == 1) { std::lock_guard lk(s_headMx); std::string l; for (size_t i = 0; i < s_headSaved.size(); i++) { char t[16]; snprintf(t, sizeof t, " %08X", s_headSaved[i].first); l += t; } Log("[roam] head records:%s\n", l.c_str()); }
    size_t tot; { std::lock_guard lk(s_headMx); tot = s_headSaved.size(); }
    Log("[roam] head: scan %d - %d new attitude records (%d with the usual factors), %zu held: head and spine stay straight over the body\n", pass, n, strict, tot);
    s_headBusy = false;
}
static void RoamHeadForward(uint8_t* base, bool roam)
{
    static int worldSeen = -1, passDone = 0; static uint64_t worldAt = 0;
    if (!roam)
    {
        if (s_headBusy.load()) return;
        std::lock_guard lk(s_headMx);
        if (!s_headSaved.empty())
        {
            for (auto& r : s_headSaved) { bool zero = true; for (int k = 0; k < 4; k++) if (*(uint32_t*)(base + r.first + 4 * k)) zero = false;
                if (zero && R32(r.first + 36) == 0x41F00000) for (int k = 0; k < 4; k++) memcpy(base + r.first + 4 * k, &r.second[k], 4); }
            Log("[roam] head: %zu attitude records back to the game's head tracking\n", s_headSaved.size()); s_headSaved.clear();
        }
        worldSeen = -1; return;
    }
    int w = g_roamWorld.load();
    if (w != worldSeen) { worldSeen = w; worldAt = NbashMs(); passDone = 0; }
    static const uint64_t kAt[4] = { 3000, 9000, 20000, 45000 };
    // v318 (12 Dec): TESTED with the scan off - a hardware watch on nine of these records showed the game never reads them while you
    // stand, walk or run, and running up, down and across the gym from four spots the head sat the same with and without the scan
    // (what turned it was the facing target, now set inside the game's facing code - drivecam.cpp, sub_82185690). Each scan also cost
    // a 0.2-0.4 s stall. So it is off; NBASH_HEADSCAN=1 brings it back.
    static const bool noScan = !(getenv("NBASH_HEADSCAN") && *getenv("NBASH_HEADSCAN") == '1');
    if (!noScan && passDone < 4 && NbashMs() - worldAt >= kAt[passDone] && !s_headBusy.exchange(true)) { int pass = ++passDone; std::thread([base, pass] { RoamHeadScan(base, pass); }).detach(); }
}
// 6 Dec 2026 (user: people on the bleachers, never on the court - and the game sometimes lays the whole crowd out mirrored, so a seat
// on the north bleacher can put its person in the air on the main court). Each crowd member is one object (vtable 820ADAA8, 0x878 bytes;
// +848 how many people it draws, +860 one 28-byte entry per person: world x, y, z, ...) - found with a hardware watch on a seat's
// position: sub_822215A8 builds the person's matrix from that entry every frame. In free roam the objects are found (every 4 s) and any
// person standing or sitting where crowdzone_<court>.txt says nobody may be is moved 2 km away - nobody on the courts, every load.
bool NbashBlockCrowdForbidden(float x, float z, bool* any);
static void CrowdKeeper(uint8_t* base)
{
    // v318 / v319 (steady 60 fps): this used to walk half a gigabyte of the game's memory on the game's thread every 4 s. v318 kept the
    // objects it found and only looked at those - but still asked Windows about each one (VirtualQuery), and MEASURED on the home court
    // that alone took 180-210 ms every 4 s, and each of the three whole searches 60-95 ms. Now: the whole search is done a slice at a
    // time (1.2 ms a frame, 4 s / 9 s / 20 s into each world), and the remembered objects are checked with a guarded read each
    // (ReadProcessMemory: cannot fault, no question to Windows).
    bool any = false; NbashBlockCrowdForbidden(0, 0, &any); if (!any) return;
    static int logged = 0; int seen = 0, moved = 0; std::string s_ckList;
    static std::vector<uint32_t> known, found; static int worldSeen = -1, fullScans = 0; static uint64_t worldAt = 0, cursor = 0, last = 0;
    uint64_t t = NbashMs();
    { int w = g_roamWorld.load(); if (w != worldSeen) { worldSeen = w; worldAt = t; fullScans = 0; known.clear(); found.clear(); cursor = 0; } }
    auto t0 = std::chrono::steady_clock::now();
    auto visit = [&](uint32_t o)
    {
        uint32_t n = R32(o + 848); if (n == 0 || n > 40) return;
        for (uint32_t k = 0; k < n; k++)
        {
            uint32_t e = o + 860 + 28 * k; float x, y, z; uint32_t w;
            w = R32(e); memcpy(&x, &w, 4); w = R32(e + 4); memcpy(&y, &w, 4); w = R32(e + 8); memcpy(&z, &w, 4);
            if (!(std::fabs(x) < 500 && std::fabs(z) < 500)) continue;
            seen++; if (s_ckList.size() < 2000) { char b[64]; snprintf(b, sizeof b, " (%.1f %.1f %.1f)", x, y, z); s_ckList += b; }
            if (y < -3.0f || !NbashBlockCrowdForbidden(x, z, nullptr)) continue;   // (already lowered)
            // a person put on a court by the game's front-to-back mirror goes back to the seat he was made for (z and his
            // facing mirrored back: tested 6 Dec, the entry's +16 is his heading in radians, mirroring z turns it to -h);
            // anyone else in a no-crowd place is lowered 6 m under the ground (moving him km away hid his whole stand)
            bool back = false;
            { bool dummy; float mz = -z; if (!NbashBlockCrowdForbidden(x, mz, &dummy) && std::fabs(mz) > 0.5f)
              { extern bool NbashBlockCrowdKept(float, float); back = NbashBlockCrowdKept(x, mz); } }
            if (back) { float nz = -z, h; w = R32(e + 16); memcpy(&h, &w, 4); h = -h; memcpy(&w, &nz, 4); W32(e + 8, w); memcpy(&w, &h, 4); W32(e + 16, w); }
            else { float ny = y - 6.0f; memcpy(&w, &ny, 4); W32(e + 4, w); }
            moved++;
            if (logged < 60) { logged++; Log("[crowdkeep] person at %.2f %.2f %.2f (object %08X) was on a court - %s\n", x, y, z, o, back ? "put back on his bleacher (mirrored)" : "lowered out of sight"); }
        }
    };
    static const uint64_t kFull[3] = { 4000, 9000, 20000 };
    if (!cursor && fullScans < 3 && t - worldAt >= kFull[fullScans]) { fullScans++; cursor = 0xA0000000ull; found.clear(); }
    if (cursor)
    {   // a slice of the whole search: 4 MB a frame, copied out with ReadProcessMemory (it cannot fault on memory that is not there, and
        // nothing is asked of Windows about the region - VirtualQuery on the game's big regions was MEASURED at 12-14 ms a call)
        static std::vector<uint8_t> buf((4u << 20) + 0x1000); HANDLE self = GetCurrentProcess(); const uint64_t CH = 4u << 20;
        auto scan = [&](uint64_t at, size_t len, size_t own) {     // candidates starting in the first "own" bytes, whole object inside len
            for (size_t o = (16 - (at & 15)) & 15; o < own && o + 0x878 <= len; o += 16)
            { if (*(const uint32_t*)(buf.data() + o) != 0xA8DA0A82u || o < 4) continue; uint32_t sz; memcpy(&sz, buf.data() + o - 4, 4); if (sz == __builtin_bswap32(0x878u)) found.push_back((uint32_t)(at + o)); } };
        SIZE_T got = 0; uint64_t at = cursor >= 16 ? cursor - 16 : cursor;   // (16 bytes back: the size word of an object right at the start)
        if (ReadProcessMemory(self, base + at, buf.data(), CH + 0x1000, &got) && got == CH + 0x1000) scan(at, got, CH + 16);
        else for (uint64_t q = at; q < at + CH; q += 0x10000) { if (ReadProcessMemory(self, base + q, buf.data(), 0x11000, &got) && got == 0x11000) scan(q, got, 0x10000); else if (ReadProcessMemory(self, base + q, buf.data(), 0x10000, &got) && got == 0x10000) scan(q, got, got); }
        cursor += CH;
        if (cursor >= 0xC0000000ull) { cursor = 0; known = found; last = 0; }
        else { void NbashProfNote(const char*, double); NbashProfNote("crowd search (a slice)", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()); return; }
    }
    if (t - last < 4000) return; last = t;
    HANDLE self = GetCurrentProcess();
    for (uint32_t o : known)
    {
        uint32_t hd[2] = {}; SIZE_T got = 0;
        if (!ReadProcessMemory(self, base + o - 4, hd, 8, &got) || got != 8 || hd[0] != __builtin_bswap32(0x878u) || hd[1] != 0xA8DA0A82u) continue;
        uint8_t probe; if (!ReadProcessMemory(self, base + o + 0x877, &probe, 1, &got)) continue;
        visit(o);
    }
    { void NbashProfNote(const char*, double); NbashProfNote("crowd check", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()); }
    static int lastSeen = -1; if (seen != lastSeen || moved) { lastSeen = seen; Log("[crowdkeep] %d crowd people, %d moved off the courts:%s\n", seen, moved, s_ckList.c_str()); }
}
// 11 Dec 2026 (user: the game play in a match is not working) - found in the game: a baller you recruited who was not on the game's own
// recruit list stayed in the challenge crews the game had already made up (every entry of the playground list, career +24, is a crew:
// three player pointers at +0 / +4 / +8, the lead's key at +20, next entry at +44; "... and two local ballers" are filled in when the
// career starts). At the match he was loaded once, for the OTHER team, and yours played 2 against 3. Any crew entry that holds one of
// your team mates (career +2004 / +2008) gets another baller from the other crews in his place.
static void FixCrewConflicts(uint8_t* base)
{
    if (!g_storySession.load()) return;
    // (v305, 11 Dec: the game died going back to the hub after a won match - the list is taken down and rebuilt there, and this walked
    //  it through memory that was no longer the game's. Every address is now checked to be readable game memory first, every entry
    //  has to look like a crew entry (a playground baller's key, players with playground ids), and nothing is written otherwise.)
    // (v318: the check asked Windows about every single address - some 200 questions each time, every 0.4 s, and each pass cost the game
    //  a frame or more. A region Windows has already vouched for in this pass is not asked about again.)
    auto t0 = std::chrono::steady_clock::now();
    struct ProfEnd { std::chrono::steady_clock::time_point t; ~ProfEnd() { void NbashProfNote(const char*, double); NbashProfNote("crew check", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count()); } } profEnd{t0};
    std::vector<std::pair<uint8_t*, uint8_t*>> okRegions;
    auto readable = [&](uint32_t p, uint32_t len) {
        if (p < 0x40000000u || p >= 0xC0000000u || (p & 3)) return false;
        uint8_t* h = base + p;
        for (auto& r : okRegions) if (h >= r.first && h + len <= r.second) return true;
        MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(h, &mi, sizeof mi)) return false;
        if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !(mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY))) return false;
        if ((uint8_t*)mi.BaseAddress + mi.RegionSize < h + len) return false;
        okRegions.push_back({ (uint8_t*)mi.BaseAddress, (uint8_t*)mi.BaseAddress + mi.RegionSize }); return true; };
    auto player = [&](uint32_t ch) { if (!readable(ch, 0x70)) return 0u; uint32_t id = R32(ch + 0x68); return (id >= 1000 && id <= 1017) ? id : 0u; };
    if (!readable(0x82721850, 4)) return;
    uint32_t g = R32(0x82721850); if (!readable(g, 32)) return; uint32_t a = R32(g + 28); if (!readable(a, 32)) return; uint32_t c = R32(a + 28); if (!readable(c, 2012)) return;
    uint32_t me = R32(c + 2000), m0 = R32(c + 2004), m1 = R32(c + 2008);
    if ((!m0 && !m1) || (m0 && !player(m0)) || (m1 && !player(m1))) return;
    std::vector<uint32_t> nodes;
    for (uint32_t n = R32(c + 24); n && nodes.size() < 40; n = R32(n + 44))
    {
        if (!readable(n, 48)) return;                                   // (not a list any more: leave everything alone)
        uint32_t key = R32(n + 20); if (key < 300 || key > 900) return;
        for (int k = 0; k < 3; k++) { uint32_t ch = R32(n + 4 * k); if (ch && !player(ch)) return; }
        if (std::find(nodes.begin(), nodes.end(), n) != nodes.end()) return;
        nodes.push_back(n);
    }
    std::vector<uint32_t> pool;
    for (int pass = 0; pass < 2; pass++)       // the crews' fill-ins first (slots 1 and 2), then the leads
        for (uint32_t n : nodes) for (int k = pass ? 0 : 1; k < (pass ? 1 : 3); k++)
        { uint32_t ch = R32(n + 4 * k); if (ch && ch != me && ch != m0 && ch != m1 && std::find(pool.begin(), pool.end(), ch) == pool.end()) pool.push_back(ch); }
    for (uint32_t n : nodes) for (int k = 0; k < 3; k++)
    {
        uint32_t ch = R32(n + 4 * k); if (!ch || (ch != m0 && ch != m1)) continue;
        uint32_t sub = 0;
        for (uint32_t p : pool) if (p != R32(n) && p != R32(n + 4) && p != R32(n + 8)) { sub = p; break; }
        static int lg = 0;
        if (!sub) { if (lg++ < 10) Log("[crew] your team mate %u is in the crew of key %u and there is nobody to take his place\n", R32(ch + 0x68), R32(n + 20)); continue; }
        W32(n + 4 * k, sub);
        Log("[crew] your team mate %u was in the crew of key %u (place %d) - %u plays there instead\n", R32(ch + 0x68), R32(n + 20), k, R32(sub + 0x68));
    }
}
static void NbashRoamPumpBody(PPCContext& ctx, uint8_t* base);
void NbashRoamPump(PPCContext& ctx, uint8_t* base)
{
    auto t0 = std::chrono::steady_clock::now(); NbashRoamPumpBody(ctx, base);
    void NbashProfNote(const char*, double); NbashProfNote("free-roam pump", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}
static void NbashRoamPumpBody(PPCContext& ctx, uint8_t* base)
{
    {   // (v318: measured at 15-19 ms a time - a late frame 2.5 times a second all through free roam. The crews only change in the hub, so
        //  on a court it is done three times as the court comes up and then left alone; in the hub it runs as before.)
        static uint64_t at = 0; static int inRoam = 0; bool roam = s_roamOn.load(); if (!roam) inRoam = 0;
        if (NbashMs() - at > 400 && !s_recruitRoam.load() && s_recPhase.load() == 0 && (!roam || inRoam < 3)) { at = NbashMs(); if (roam) inRoam++; FixCrewConflicts(base); } }   // (not on the recruit court: its two team mates are only on loan)
    { auto t = std::chrono::steady_clock::now(); RoamHeadForward(base, s_roamOn.load()); void NbashProfNote(const char*, double); NbashProfNote("head pass", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count()); }
    if (s_roamOn.load()) CrowdKeeper(base);
    if (s_signPlaceholders.exchange(false))
    {   // the recruit court's two team mates (see NbashRecruitAlone)
        uint32_t g = R32(0x82721850); uint32_t c = g ? R32(R32(g + 28) + 28) : 0; std::vector<uint32_t> ids; { std::lock_guard lk(s_recMx); ids = s_placeholders; }
        int signedN = 0;
        for (uint32_t id : ids)
        {
            if (!c) break; int slot = R32(c + 2004) == 0 ? 0 : R32(c + 2008) == 0 ? 1 : -1; if (slot < 0) break;
            PPCContext cc = ctx; cc.r3.u64 = c; cc.r4.u64 = id; cc.r5.u64 = (uint32_t)slot; cc.r1.u64 = (ctx.r1.u32 - 1024) & ~15u;
            __imp__sub_821E2528(cc, base);
            if (R32(c + 2004 + 4 * slot)) signedN++;
            Log("[recruit] team mate for the recruit court: %u in slot %d (slot now %08X)\n", id, slot, R32(c + 2004 + 4 * slot));
        }
        s_teamMates = signedN == 2;
    }
    {   // test hook: a file "nbash_flashcall" with lines "<flash path>|<argument>" (argument optional) - each is called once
        static uint64_t chk = 0; uint64_t t = NbashMs();
        if (t - chk > 500) { chk = t; if (FILE* f = fopen("nbash_flashcall", "r"))
        {
            char l[256]; std::vector<std::string> calls; while (fgets(l, sizeof l, f)) { std::string x = l; while (!x.empty() && (x.back() == '\n' || x.back() == '\r')) x.pop_back(); if (!x.empty()) calls.push_back(x); }
            fclose(f); DeleteFileA("nbash_flashcall");
            for (auto& x : calls) { unsigned ad = 0, vv = 0;
                if (sscanf(x.c_str(), "w32 %x %x", &ad, &vv) == 2) { Log("[roam] w32 %08X = %X (was %X)\n", ad, vv, R32(ad)); W32(ad, vv); continue; }
                if (sscanf(x.c_str(), "r32 %x", &ad) == 1) { Log("[roam] r32 %08X = %X\n", ad, R32(ad)); continue; }
                {   // research (11 Dec 2026): "scan <dec>" = every u32 in the heap with that value, "next <dec>" = of those, the ones that
                    // have this value now (finding the match score, to win test matches quickly)
                    static std::vector<uint32_t> hits; unsigned sv = 0; bool first = sscanf(x.c_str(), "scan %u", &sv) == 1, nxt = !first && sscanf(x.c_str(), "next %u", &sv) == 1;
                    if (first)
                    {
                        hits.clear();
                        for (uint64_t ad2 = 0xA0000000ull; ad2 < 0xB0000000ull && hits.size() < 30000000; )
                        {
                            MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(base + ad2, &mi, sizeof mi)) break;
                            uint64_t end = (uint64_t)((uint8_t*)mi.BaseAddress - base) + mi.RegionSize; if (end > 0xB0000000ull) end = 0xB0000000ull;
                            if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) && !(mi.Protect & PAGE_GUARD))
                                for (uint64_t q = ad2; q + 4 <= end; q += 4) if (R32((uint32_t)q) == sv) hits.push_back((uint32_t)q);
                            ad2 = end;
                        }
                    }
                    if (nxt) { std::vector<uint32_t> keep; for (uint32_t a2 : hits) if (R32(a2) == sv) keep.push_back(a2); hits.swap(keep); }
                    if (first || nxt)
                    {
                        std::string l2; if (hits.size() <= 60) for (uint32_t a2 : hits) { char t[16]; snprintf(t, sizeof t, " %08X", a2); l2 += t; }
                        Log("[scan] %u: %zu places%s\n", sv, hits.size(), l2.c_str()); continue;
                    }
                }
                {
                    int sa = 0, sb = 0;
                    if (sscanf(x.c_str(), "score %d %d", &sa, &sb) == 2)
                    {
                        uint32_t hud = s_hudObj.load(), e = hud ? R32(hud + 44) : 0;
                        if (!hud || e == hud + 44 || e < 0x40000000u) { Log("[score] no score entry (hud %08X)\n", hud); continue; }
                        Log("[score] entry %08X: %d - %d -> %d - %d\n", e, (int)R32(e + 76), (int)R32(e + 80), sa, sb);
                        if (sa >= 0) W32(e + 76, (uint32_t)sa); if (sb >= 0) W32(e + 80, (uint32_t)sb); continue;
                    }
                }
                { int an = 0; if (sscanf(x.c_str(), "accept %d", &an) == 1) { Log("[roam] test: accepting hub challenge %d\n", an); NbashStoryRoamAccept(an); continue; } }
                if (x == "win" || x == "lose")
                {   // test help: the real score (found 11 Dec: HUD entry - 288 -> match object, +11984 -> rules, +20 -> team records, points at
                    // +4 (yours) and +16) is set past any target, so the match ends at once
                    uint32_t hud = s_hudObj.load(), e = hud ? R32(hud + 44) : 0;
                    if (!hud || e == hud + 44 || e < 0x40000000u) { Log("[score] no match to end (hud %08X)\n", hud); continue; }
                    uint32_t m = R32(e - 288), gm = m >= 0x40000000u ? R32(m + 11984) : 0, t = gm >= 0x40000000u ? R32(gm + 20) : 0;
                    if (t < 0x40000000u) { Log("[score] no score records (match %08X rules %08X)\n", m, gm); continue; }
                    Log("[score] %s: %d - %d\n", x.c_str(), (int)R32(t + 4), (int)R32(t + 16));
                    W32(t + (x == "win" ? 4 : 16), 99); continue;
                }
                if (x == "avail")
                {   // research (11 Dec 2026): the playground list's record of every baller (what marks a candidate / a signed team mate)
                    uint32_t g = R32(0x82721850), g2 = R32(0x82721844);
                    if (g && g2)
                    {
                        uint32_t c = R32(R32(g + 28) + 28), db = R32(g2 + 228); int keyBase = -1; std::string nodesS;
                        for (uint32_t node = R32(c + 24), n = 0; node && n < 40; node = R32(node + 44), n++)
                        { uint32_t o = R32(node); char t[64]; snprintf(t, sizeof t, " [%u key %u]", o ? R32(o + 0x68) : 0, R32(node + 20)); nodesS += t; if (o && keyBase < 0) keyBase = (int)R32(node + 20) - ((int)R32(o + 0x68) - 1000); }
                        Log("[avail] career %08X slots %08X %08X | list:%s | key base %d\n", c, R32(c + 2004), R32(c + 2008), nodesS.c_str(), keyBase);
                        if (keyBase >= 0) for (uint32_t id = 1000; id <= 1017; id++)
                        {
                            PPCContext cc = ctx; cc.r3.u64 = db; cc.r4.u64 = uint32_t(keyBase + (int)id - 1000); cc.r1.u64 = (ctx.r1.u32 - 1024) & ~15u; __imp__sub_821E6B90(cc, base);
                            uint32_t r = cc.r3.u32; if (!r) { Log("[avail] %u: no record\n", id); continue; }
                            Log("[avail] %u: %08X | %X %X %X %X %X %X %X %X %X %X %X %X\n", id, r, R32(r), R32(r + 4), R32(r + 8), R32(r + 12), R32(r + 16), R32(r + 20), R32(r + 24), R32(r + 28), R32(r + 32), R32(r + 36), R32(r + 40), R32(r + 44));
                        }
                    }
                    continue;
                }
                {   // research (11 Dec 2026): "find3 a b c win" (hex) - every place in the game's memory where the three values sit within
                    // win bytes of each other (where a challenge keeps its crew)
                    unsigned fa = 0, fb = 0, fc = 0, fw = 0;
                    if (sscanf(x.c_str(), "find3 %x %x %x %x", &fa, &fb, &fc, &fw) == 4)
                    {
                        int hits = 0; uint64_t pages = 0;
                        for (uint64_t ad2 = 0x40000000ull; ad2 < 0xC0000000ull && hits < 60; )
                        {
                            MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(base + ad2, &mi, sizeof mi)) break;
                            uint64_t end = (uint64_t)((uint8_t*)mi.BaseAddress - base) + mi.RegionSize; if (end > 0xC0000000ull) end = 0xC0000000ull;
                            if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_READONLY | PAGE_EXECUTE_READWRITE)) && !(mi.Protect & PAGE_GUARD))
                            {
                                pages += (end - ad2) >> 12;
                                for (uint64_t q = ad2; q + 4 <= end && hits < 60; q += 4)
                                {
                                    if (R32((uint32_t)q) != fa) continue;
                                    int ob = 0x7fffffff, oc = 0x7fffffff;
                                    for (int o = -(int)fw; o <= (int)fw; o += 4) { uint64_t r = q + o; if (r < ad2 || r + 4 > end) continue; uint32_t v2 = R32((uint32_t)r); if (v2 == fb && ob == 0x7fffffff) ob = o; if (v2 == fc && oc == 0x7fffffff) oc = o; }
                                    if (ob != 0x7fffffff && oc != 0x7fffffff) { hits++; Log("[find3] %08X: b at %+d, c at %+d\n", (uint32_t)q, ob, oc); }
                                }
                            }
                            ad2 = end;
                        }
                        Log("[find3] %X %X %X within %u: %d places (%llu pages read)\n", fa, fb, fc, fw, hits, (unsigned long long)pages);
                        continue;
                    }
                }
                {   // research (6 Dec 2026, stores): "gear <type> <item>" = the game's own PreviewGear (sub_821DB798) on the gear manager,
                    // for the career's player (career +2000) - does the outfit change live in free roam?
                    int gt = 0, gi = 0;
                    if (sscanf(x.c_str(), "gear %d %d", &gt, &gi) == 2)
                    {
                        uint32_t o = R32(0x8272189C); uint32_t st = o ? R32(o + 5200) : 0; uint32_t mgr = st ? R32(st + 60) : 0;
                        Log("[roam] gear test: state %08X manager %08X player %08X\n", st, mgr, st ? R32(R32(st + 28) + 2000) : 0);
                        if (mgr)
                        {
                            PPCContext c = ctx; c.r1.u64 = (ctx.r1.u32 - 2048) & ~15u; c.r3.u64 = mgr; c.r4.u64 = uint32_t(gt); c.r5.u64 = uint32_t(gi);
                            __imp__sub_821DB798(c, base);
                            Log("[roam] PreviewGear(%d, %d) called\n", gt, gi);
                        }
                        continue;
                    }
                }
                size_t b = x.find('|'); std::string pth = x.substr(0, b), arg = b == std::string::npos ? "" : x.substr(b + 1);
                FlashCall(ctx, base, pth, b == std::string::npos ? nullptr : arg.c_str()); }
        } }
    }
    if (NbashRoamActive() && NbashBlockTakeLookRebuild()) StoreRebuild(ctx, base);
    {   // v320 demo games: the game under free roam never ends - both teams' points go back to 0 (twice a second)
        bool NbashRoamPlayTest(); static uint64_t at = 0;
        if (s_roamOn.load() && NbashRoamPlayTest() && NbashMs() - at > 500)
        {
            at = NbashMs(); uint32_t hud = s_hudObj.load(), e = GuestOk(hud) ? R32(hud + 44) : 0;
            if (GuestOk(e) && e != hud + 44)
            {
                uint32_t m = R32(e - 288), gm = GuestOk(m) ? R32(m + 11984) : 0, t = GuestOk(gm) ? R32(gm + 20) : 0;
                if (GuestOk(t) && (R32(t + 4) || R32(t + 16))) { static int n = 0; if (n++ < 5) Log("[demo] score %d - %d back to 0 (the demo game never ends)\n", (int)R32(t + 4), (int)R32(t + 16)); W32(t + 4, 0); W32(t + 16, 0); }
                if (R32(e + 76) || R32(e + 80)) { W32(e + 76, 0); W32(e + 80, 0); }
                // v321: no shot-clock violation in the demo game (it stopped the game: dead ball, banner, a set play that never got
                // going). Found by watching what counts down: m+12008 and m+12044 run from about 20 s to 0 - topped up before they get there.
                for (uint32_t off : { 12008u, 12044u }) { uint32_t u = R32(m + off); float v; memcpy(&v, &u, 4); if (v > 0.05f && v < 7.0f) { v += 12.0f; memcpy(&u, &v, 4); W32(m + off, u); static int k = 0; if (k++ < 8) Log("[demo] clock at +%u topped up to %.1f s\n", off, v); } }
                // research (v321): where is the shot clock? floats in the rules objects that count down about 0.5 per 0.5 s
                {
                    static std::vector<float> prev[3]; static int found = 0; const uint32_t objs[3] = { gm, t, m + 11900 }; const uint32_t len[3] = { 0x600, 0x200, 0x300 };
                    for (int o = 0; o < 3 && found < 24; o++)
                    {
                        if (!GuestOk(objs[o]) || !GuestOk(objs[o] + len[o])) continue;
                        std::vector<float> cur(len[o] / 4); for (uint32_t i = 0; i < len[o] / 4; i++) { uint32_t u = R32(objs[o] + 4 * i); memcpy(&cur[i], &u, 4); }
                        if (prev[o].size() == cur.size()) for (uint32_t i = 0; i < cur.size(); i++) { float dlt = prev[o][i] - cur[i]; if (cur[i] > 0.2f && cur[i] < 40.0f && dlt > 0.3f && dlt < 0.75f && found < 24) { found++; Log("[demo] counts down: object %d (%08X) +%X = %.2f (was %.2f)\n", o, objs[o], 4 * i, cur[i], prev[o][i]); } }
                        prev[o] = cur;
                    }
                }
            }
        }
    }
    {   // Start menu -> Settings: the game's own option setters (CmdOptions.Set...Volume)
        std::vector<std::string> NbashBlockTakeOptCalls();
        for (auto& x : NbashBlockTakeOptCalls()) { size_t bb = x.find('|'); FlashCall(ctx, base, x.substr(0, bb), x.substr(bb + 1).c_str()); }
    }
    {   // Start menu -> Save game: the game's own profile save (what CmdProfile.Save does: sub_821A1588(save manager, profile, user))
        bool NbashBlockTakeSaveReq();
        if (NbashBlockTakeSaveReq())
        {
            uint32_t g6296 = R32(0x82721898), g6300 = R32(0x8272189C);
            uint32_t mgr = g6300 ? R32(g6300 + 5120) : 0, prof = g6296 ? R32(g6296 + 4) : 0, u = g6296 ? R32(g6296 + 12) : 0, ux = u ? R32(u + 2752) : 0;
            if (GuestOk(mgr) && GuestOk(ux))
            {
                PPCContext c = ctx; c.r1.u64 = (ctx.r1.u32 - 2048) & ~15u; c.r3.u64 = mgr; c.r4.u64 = prof; c.r5.u64 = R32(ux + 8);
                __imp__sub_821A1588(c, base); Log("[roam] Save game: the game's profile save started (task %08X)\n", c.r3.u32);
            }
            else Log("[roam] Save game: no save manager (%08X %08X)\n", mgr, ux);
        }
    }   // stores: try-on / wear / your look at the start of free roam
    {   // after Team Details: the hub's message comes up a few seconds later - A every 2.5 s until the hub lists its challenges
        static uint64_t nextAt = 0; static int tries = 0;
        if (s_recPhase.load() == 7)
        {
            uint64_t t = NbashMs(); if (!nextAt) { nextAt = t + 1200; tries = 0; }   // (shorter waits: the hold after you pick your team)
            if (t >= nextAt && !NbashScriptBusy() && tries < 8) { tries++; nextAt = t + 1500; NbashScriptPress("J", 200, 300); Log("[recruit] closing the hub message (%d)\n", tries); }
        }
        else nextAt = 0;
    }
    {   // after The Block's save screen: A on the game's autosave notice, and - when the slot holds a story - A on its Select Profile
        // screen, until the main menu comes up (an empty slot gets the one press: its profile is yours to name)
        static int presses = 0; static uint64_t startedFor = 0; uint64_t at = g_bootMenuAt.load(), t = NbashMs();
        if (!at) presses = 0;
        else if (t >= at && !NbashScriptBusy())
        {
            int NbashSaveSlotState(); const int most = NbashSaveSlotState() == 2 ? 4 : 1;
            if (presses >= most) { g_bootMenuAt = 0; }
            else { presses++; g_bootMenuAt = t + 2200; NbashScriptPress("J", 200, 300); Log("[saves] the game's own start screens: A for you (%d)\n", presses); }
        }
        (void)startedFor;
    }
    {   // the hub is waiting on one of its tabs with your team full (after a boss win, or when a saved story is continued): the hub's
        // own "list the challenges" command is called for it, and the story goes on as after any other win - the court loads for
        // free roam, or the challenge you accepted starts.
        // (v310 tests: first done with button presses - B, left, left, A. The tab row wraps and skips Recruit when nobody is left to
        //  recruit, so the same presses once opened the Team tab instead. The command itself does not care where the cursor is.)
        static int walks = 0; static uint64_t lastWalk = 0;
        uint64_t at = s_recTabAt.load(), t = NbashMs();
        if (at && t > at + (s_contFast.load() ? 0u : s_wantMatch.load() ? 1500u : 2200u) && !NbashScriptBusy() && s_recPhase.load() == 0 && !s_roamOn.load() && !s_roamPending.load() && t - g_matchCamAt.load() > 1500)
        {
            s_recTabAt = 0;
            if (t - lastWalk > 60000) walks = 0;
            if (walks++ < 3)
            {
                lastWalk = t; s_recTabAt = t + 2500;      // (asked again if the hub was not ready to answer)
                Log("[roam] hub waits on a tab (menu context %d) - its challenge list is asked for (%d)\n", (int)R32(0x825609C0), walks);
                if (!s_wantMatch.load()) BlackOn(20000);
                FlashCall(ctx, base, "_global.CmdPlayground.GetChallengeList", nullptr);
            }
        }
    }
    if (s_showTeam.exchange(false))
    {
        SignFinalTeam(ctx, base);   // back on the hub after signing: straight to Team Details (what the game's own recruit screen does once the team is full -
        // "first time in the playground" off, then gTransMan.gotoScreen(playgroundteam)); the recruit list is never shown
        FlashCall(ctx, base, "_global.CmdPlayground.SetFirstTimeInPG", "0");
        FlashCall(ctx, base, "_global.gTransMan.gotoScreen", "playgroundteam");
        // 6 Dec 2026 (user: Team Details must not pop up after you pick your team - it is a Start menu choice now): the screen stays
        // black and Team Details is accepted for you as soon as it is up, so the story goes straight on to free roam
        BlackOn(30000); s_teamCloseAt = NbashMs() + 1300; s_teamCloseTries = 0;
    }
    if (s_teamCloseAt && s_recPhase.load() == 6 && NbashMs() >= s_teamCloseAt && !NbashScriptBusy())
    {
        if (s_teamCloseTries++ < 6) { NbashScriptPress("J", 200, 300); s_teamCloseAt = NbashMs() + 1500; Log("[recruit] Team Details accepted for you (%d)\n", s_teamCloseTries); }
        else { s_teamCloseAt = 0; BlackOff(900); Log("[recruit] Team Details would not close - shown\n"); }
    }
    if (s_teamCloseAt && s_recPhase.load() != 6) s_teamCloseAt = 0;
    if (s_acceptAt.load() && NbashMs() >= s_acceptAt.load()) { s_acceptAt = 0; AcceptNow(); }
    {   // (6 Dec 2026, user: the ballers played a game on the recruit court and then the game's own Recruit Player screen came up) -
        // free roam starts when the match HUD initialises, and once the game did not initialise it: the court ran as the game's own
        // match. Fallback: the court is on screen with you in it 5 s after it was asked for, and still no HUD - free roam starts anyway
        uint64_t called = s_roamCalledAt.load(), n = NbashMs(), cam = g_matchCamAt.load();
        if (called && s_roamPending.load() && n - called > 5000 && cam > called + 3000 && n - cam < 300)
        { s_roamCalledAt = 0; Log("[roam] the court is up but the game did not start its HUD - free roam starts anyway\n"); void NbashRoamHudInit(); NbashRoamHudInit(); }
        if (!s_roamPending.load()) s_roamCalledAt = 0;
    }
    if (s_holdForMatch.load())
    {   // the hold into the match ends once the match camera has been running with you in it for a moment (or after 30 s)
        static uint64_t seenFrom = 0; uint64_t n = NbashMs(), cam = g_matchCamAt.load();
        // (6 Dec: the hub's own 3D scene ended the hold and its challenge list showed) - only after the match was asked for
        uint64_t called = s_matchCalledAt.load();
        bool live = s_inMatch.load() && called > s_holdSince.load() && cam > called + 2500 && n - cam < 200;
        if (!live) seenFrom = 0; else if (!seenFrom) seenFrom = n;
        if ((seenFrom && n - seenFrom > 900) || n - s_holdSince.load() > 30000)
        {
            s_holdForMatch = false; s_craneUpAt = 0; s_freezeShow = false; BlackOff(0); seenFrom = 0; s_matchCalledAt = 0;
            Log("[roam] the match is on screen - the hold ends\n");
        }
    }
    if (s_swapAt.load() && NbashMs() >= s_swapAt.load())
    {
        s_swapAt = 0; BlackOn(20000); s_freezeShow = true;   // held from leaving the court until free roam is back - on the court's last picture (user: no black screen)
        SwapPicksIn(ctx, base);
        // (the team itself is changed on the hub, before Team Details: taking the team mates off while the match still has them
        //  froze the game - tested 5 Dec)
        s_roamOn = false; g_blockLaunched = false; s_recruitRoam = false; s_recPhase = 5;
        Log("[recruit] picks made - back to the hub for Team Details\n");
        RoamQueue("_global.CmdGame.QuitMatch");
    }
    static uint64_t queuedAt = 0; static std::string last;
    std::string q; { std::lock_guard lk(s_roamMx); q = s_roamQueued; }
    if (q.empty() && s_roamOn.load())
    {   // story free roam: keep the match HUD off (the match underneath can put it back up)
        static uint64_t lastHide = 0; uint64_t t = NbashMs();
        if (t - lastHide > 2000)
        {
            lastHide = t; PPCContext c = ctx; c.r3.u64 = 0x820883B0; c.r4.u64 = 0; c.r5.u64 = 0; c.r6.u64 = 0; c.r1.u64 = (ctx.r1.u32 - 1024) & ~15u;
            __imp__sub_822DFB10(c, base);
        }
    }
    if (q.empty())
    {   // (retry kept but off: a call made while Team Details is up is ignored, and the hub lists again once it closes)
        static uint64_t calledAt = 0; static int tries = 0;
        if (s_roamPending.load() && s_lastCall.rfind("@challenge:", 0) == 0)
        {
            uint64_t t = NbashMs(); if (!calledAt) calledAt = t;
            if (t - calledAt > 8000 && tries < 0) { tries++; calledAt = 0; Log("[roam] the court did not come up - asking the hub again (%d)\n", tries); std::lock_guard lk(s_roamMx); s_roamQueued = s_lastCall; }
        }
        else { calledAt = 0; tries = 0; }
        queuedAt = 0; return;
    }
    uint64_t now = NbashMs(); if (!queuedAt || q != last) { queuedAt = now; last = q; return; }
    if (now - queuedAt < 1500) return;
    if (s_recPhase.load() == 1 && NbashScriptBusy()) return;   // the note's presses first
    { std::lock_guard lk(s_roamMx); s_roamQueued.clear(); } s_lastCall = q;
    bool chal = q.rfind("@challenge:", 0) == 0; std::string idx = chal ? q.substr(11) : "";
    std::string path = chal ? "_global.playgroundmenu.mThis.ChallengeAccepted" : q;
    static uint32_t buf = 0; if (!buf) buf = AllocSystem(256, 16);
    memset(base + buf, 0, 256); memcpy(base + buf, path.c_str(), path.size() + 1);
    PPCContext c = ctx; c.r3.u64 = buf; c.r4.u64 = 0; c.r5.u64 = 0; c.r6.u64 = 0; c.r1.u64 = (ctx.r1.u32 - 1024) & ~15u;
    if (chal) { memcpy(base + buf + 128, idx.c_str(), idx.size() + 1); c.r6.u64 = 1; c.r7.u64 = buf + 128; }
    Log("[roam] calling %s%s\n", path.c_str(), chal ? ("(" + idx + ")").c_str() : "");
    if (chal && s_holdForMatch.load()) s_matchCalledAt = NbashMs();
    if (chal && s_roamPending.load()) s_roamCalledAt = NbashMs();   // (the free-roam fallback below waits from here)   // the hold into the match waits for the match itself, not the hub
    __imp__sub_822DFB10(c, base);
}

// research (5 Dec 2026): "nbash_reclist" logs the career's playground baller list (career +24, what GetRecruitList walks): each node's
// player id (*(node)+104), its key (node +20), the availability record (sub_821E6B90(db, key)) and that record's +24 (1 = can be recruited)
extern "C" PPC_FUNC(__imp__sub_821E6B90);
void NbashRecListDump(PPCContext& ctx, uint8_t* base)
{
    static uint64_t chk = 0; if (NbashMs() - chk < 500) return; chk = NbashMs();
    FILE* f = fopen("nbash_reclist", "r"); if (!f) return; fclose(f); DeleteFileA("nbash_reclist");
    uint32_t g = R32(0x82721850), g2 = R32(0x82721844); if (!g || !g2) return;
    uint32_t career = R32(R32(R32(g + 28) + 28)); (void)career;
    uint32_t c = R32(R32(g + 28) + 28), db = R32(g2 + 228);
    std::string l; int n = 0;
    for (uint32_t node = R32(c + 24); node && n < 40; node = R32(node + 44), n++)
    {
        uint32_t rec0 = R32(node); int id = rec0 ? (int)R32(rec0 + 104) : -1;
        PPCContext cc = ctx; cc.r3.u64 = db; cc.r4.u64 = R32(node + 20); cc.r1.u64 = (ctx.r1.u32 - 1024) & ~15u;
        __imp__sub_821E6B90(cc, base); uint32_t r = cc.r3.u32;
        char b[128]; snprintf(b, sizeof b, " [%d key %X rec %08X flag %d n+4 %X node %08X obj %08X]", id, R32(node + 20), r, r ? (int)R32(r + 24) : -9, R32(node + 4), node, rec0); l += b;
    }
    Log("[reclist] career %08X list (%d):%s\n", c, n, l.c_str());
    {   // the game's selected-player block and Select Sides block (*(*(0x82721898)+12) +2748 / +2752), first 0x80 bytes each
        uint32_t a2 = R32(0x82721898), b2 = a2 ? R32(a2 + 12) : 0;
        for (uint32_t off : { 2748u, 2752u }) { uint32_t blk = b2 ? R32(b2 + off) : 0; if (!blk) continue; std::string w; char t[16];
            for (uint32_t o = 0; o < 0x80; o += 4) { snprintf(t, sizeof t, " %d", (int)R32(blk + o)); w += t; } Log("[reclist] block +%u at %08X:%s\n", off, blk, w.c_str()); }
    }
}
// research (5 Dec 2026): nbash_memgrep "<text>" logs every place the text sits in game memory, with the readable strings around it
// (finds the hub's flash function names once its movie is loaded)
void NbashMemGrep(uint8_t* base)
{
    static uint64_t lastChk = 0; uint64_t now = NbashMs(); if (now - lastChk < 500) return; lastChk = now;
    FILE* f = fopen("nbash_memgrep", "r"); if (!f) return;
    char want[128] = {}; if (!fgets(want, sizeof want, f)) want[0] = 0; fclose(f); DeleteFileA("nbash_memgrep");
    size_t n = strlen(want); while (n && (want[n - 1] == '\n' || want[n - 1] == '\r')) want[--n] = 0;
    if (!n) return;
    const bool nearSeat = !strncmp(want, "seat ", 5);   // "seat X Z": the same scan for SEATED people (y 0.2 - 2 m: on a bench)
    if (!strncmp(want, "near ", 5) || nearSeat)
    {   // research: "near X Z" (world) - every 16-aligned object holding a world position (x at +o, z at +o+8, y ~0) within 2.5 m of
        // (X, Z) at one of the usual position offsets, with its first words (who stands there: a player, a crowd member ...)
        float qx = 0, qz = 0; sscanf(want + 5, "%f %f", &qx, &qz); int n = 0;
        for (uint64_t a = 0x40000000; a < 0xC0000000 && n < 60; )
        {
            MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(base + a, &mi, sizeof mi)) break;
            uint64_t rb = (uint64_t)((uint8_t*)mi.BaseAddress - base), re = rb + mi.RegionSize;
            if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                for (uint64_t c = (std::max(rb, a) + 15) & ~15ull; c + 16 <= re && n < 60; c += 16)
                {
                    float x, y, z; uint32_t w; w = R32((uint32_t)c); memcpy(&x, &w, 4); w = R32((uint32_t)c + 4); memcpy(&y, &w, 4); w = R32((uint32_t)c + 8); memcpy(&z, &w, 4);
                    if (!(std::fabs(x - qx) < 2.5f && std::fabs(z - qz) < 2.5f && (nearSeat ? (y > 0.2f && y < 2.0f) : std::fabs(y) < 0.05f)) || (x == 0 && z == 0)) continue;
                    if (std::fabs(x - qx) + std::fabs(z - qz) < 0.001f) continue;
                    if (c >= 0x82000000 && c < 0x83000000) continue;   // (the program itself)
                    if (R32((uint32_t)c + 12) != 0x3F800000) continue;   // a matrix's translation row (x y z 1)
                    if (std::fabs(x) < 0.02f || std::fabs(z) < 0.02f) continue;
                    n++; Log("[near] %08X: %.2f %.2f %.2f | +C %08X | -0x10 %08X -0x20 %08X -0x40 %08X -0xA0 %08X\n", (uint32_t)c, x, y, z, R32((uint32_t)c + 12), R32((uint32_t)c - 0x10), R32((uint32_t)c - 0x20), R32((uint32_t)c - 0x40), R32((uint32_t)c - 0xA0));
                }
            a = re;
        }
        Log("[near] %d positions\n", n); return;
    }
    if (!strcmp(want, "chars"))
    {   // research: every character object (+68 a database id 900..1100, +350 a sub-object, +A0 a position) with its position, heading
        // and pose signals (table = *(*(*(ch+350)+o)+18), o searched) - where the story's own scenes stand their people
        uint32_t NbashSignalKey(const char*); uint32_t NbashFindSignalInst(uint32_t, uint32_t);
        const uint32_t kLean = NbashSignalKey("SigSIM_Crowd_LeanBack"), kLeft = NbashSignalKey("SigSIM_Crowd_LeanLeft"), kSit = NbashSignalKey("SigSIM_Crowd_Sitting"), kCh = NbashSignalKey("SigSIM_Challenge");
        auto sig = [&](uint32_t t, uint32_t k) -> float { uint32_t q = k ? NbashFindSignalInst(t, k) : 0; if (q < 0x40000000 || q >= 0xC0000000) return -1; uint32_t v = R32(q + 4); float f; memcpy(&f, &v, 4); return f; };
        int n = 0;
        for (uint64_t a = 0x40000000; a < 0xC0000000 && n < 200; )
        {
            MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(base + a, &mi, sizeof mi)) break;
            uint64_t rb = (uint64_t)((uint8_t*)mi.BaseAddress - base), re = rb + mi.RegionSize;
            if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && re - rb > 0x400)
                for (uint64_t c = (std::max(rb, a) + 15) & ~15ull; c + 0x400 <= re && n < 200; c += 16)
                {
                    uint32_t id = R32((uint32_t)c + 0x68); if (id < 900 || id > 1100) continue;
                    uint32_t q = R32((uint32_t)c + 0x350); if (q < 0x40000000 || q >= 0xC0000000 || (q & 3)) continue;
                    float x, y, z, h; uint32_t w; w = R32((uint32_t)c + 0xA0); memcpy(&x, &w, 4); w = R32((uint32_t)c + 0xA4); memcpy(&y, &w, 4); w = R32((uint32_t)c + 0xA8); memcpy(&z, &w, 4); w = R32((uint32_t)c + 0x74); memcpy(&h, &w, 4);
                    if (!(std::fabs(x) < 300 && std::fabs(z) < 300 && std::fabs(y) < 20) || std::fabs(x) + std::fabs(z) < 0.5f) continue;
                    uint32_t tbl = 0; for (uint32_t o = 0; o < 0x400 && !tbl; o += 4) { uint32_t q2 = R32(q + o); if (q2 >= 0x40000000 && q2 < 0xC0000000 && !(q2 & 3)) { uint32_t t = R32(q2 + 0x18); if (t >= 0x40000000 && t < 0xC0000000 && sig(t, kLean) >= 0) tbl = t; } }
                    n++; Log("[chars] %08X id %u at %.2f %.2f %.2f heading %.0f | table %08X lean back %g lean left %g sitting %g challenge %g\n", (uint32_t)c, id, x, y, z, h, tbl,
                        tbl ? sig(tbl, kLean) : -1, tbl ? sig(tbl, kLeft) : -1, tbl ? sig(tbl, kSit) : -1, tbl ? sig(tbl, kCh) : -1);
                }
            a = re;
        }
        Log("[chars] %d character objects\n", n); return;
    }
    if (!strncmp(want, "sig:", 4))
    {   // "sig:<signal name>": every character signal table holding that signal with a value that is not 0 (each table's signals logged)
        uint32_t NbashSignalKey(const char*); uint32_t NbashFindSignalInst(uint32_t, uint32_t); void NbashTableSignalsLog(uint32_t, const char*);
        uint32_t key = NbashSignalKey(want + 4); if (!key) { Log("[sigscan] %s: unknown signal\n", want + 4); return; }
        uint32_t b = (key & 0x7FFFFFFF) % 305, be = __builtin_bswap32(key); int found = 0, tables = 0; std::set<uint32_t> seen;
        for (uint64_t a = 0x40000000; a < 0xC0000000 && tables < 200; )
        {
            MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(base + a, &mi, sizeof mi)) break;
            uint64_t rb = (uint64_t)((uint8_t*)mi.BaseAddress - base), re = rb + mi.RegionSize;
            if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                for (uint64_t p2 = (std::max(rb, a) + 3) & ~3ull; p2 + 4 <= re; p2 += 4)
                    if (*(uint32_t*)(base + p2) == be)
                        for (uint32_t i = 0; i < 8; i++)
                        {
                            uint64_t t = p2 - 1240 - b * 64 - i * 8; if (t < 0x40000000 || seen.count((uint32_t)t)) continue;
                            if (NbashFindSignalInst((uint32_t)t, key) == 0) continue;
                            uint32_t inst = NbashFindSignalInst((uint32_t)t, key); if (inst < 0x40000000 || inst >= 0xC0000000) continue;
                            seen.insert((uint32_t)t); tables++;
                            uint32_t v = R32(inst + 4); float f; memcpy(&f, &v, 4);
                            static const uint32_t kIdle = NbashSignalKey("SigSIM_Idle"), kRel = NbashSignalKey("SigSIM_Relaxed");
                            auto okInst = [&](uint32_t k) { uint32_t q = k ? NbashFindSignalInst((uint32_t)t, k) : 0; return q >= 0x40000000 && q < 0xC0000000; };
                            if (!okInst(kIdle) || !okInst(kRel)) continue;   // a real character table has the common signals too
                            if (std::fabs(f) >= 0.5f && std::fabs(f) < 1000.0f) { found++; char tag[64]; snprintf(tag, sizeof tag, "%s=%g", want + 4, f); NbashTableSignalsLog((uint32_t)t, tag); }
                        }
            a = re;
        }
        Log("[sigscan] %s: %d tables, %d with it set\n", want + 4, tables, found); return;
    }
    if (!strncmp(want, "hex:", 4))
    {   // research (6 Dec 2026): "hex:W1 W2 ..." - every aligned run of these big-endian words, with the 48 words from it (data tables)
        uint32_t w[16]; int nw = 0; char* q = want + 4;
        while (nw < 16) { char* e2; unsigned long v = strtoul(q, &e2, 16); if (e2 == q) break; w[nw++] = __builtin_bswap32((uint32_t)v); q = e2; }
        int hits2 = 0;
        for (uint64_t a = 0x40000000; a < 0xC0000000 && nw && hits2 < 40; )
        {
            MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(base + a, &mi, sizeof mi)) break;
            uint64_t rb = (uint64_t)((uint8_t*)mi.BaseAddress - base), re = rb + mi.RegionSize;
            if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                for (uint64_t p2 = (std::max(rb, a) + 3) & ~3ull; p2 + 4 * nw <= re && hits2 < 40; p2 += 4)
                    if (*(uint32_t*)(base + p2) == w[0] && !memcmp(base + p2, w, 4 * nw))
                    {
                        hits2++; char line[700]; int ln = snprintf(line, sizeof line, "[memgrep] hex at %08llX:", (unsigned long long)p2);
                        for (int k = 0; k < 48 && p2 + 4 * k + 4 <= re; k++) ln += snprintf(line + ln, sizeof line - ln, " %08X", R32((uint32_t)(p2 + 4 * k)));
                        Log("%s\n", line);
                    }
            a = re;
        }
        Log("[memgrep] hex: %d runs\n", hits2); return;
    }
    if (!strncmp(want, "0x", 2))
    {   // "0xADDR": every aligned big-endian word holding that value (who points at this object), with the 16 words before it
        uint32_t v = (uint32_t)strtoul(want + 2, nullptr, 16), be = __builtin_bswap32(v); int hits2 = 0;
        for (uint64_t a = 0x40000000; a < 0xC0000000 && hits2 < 60; )
        {
            MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(base + a, &mi, sizeof mi)) break;
            uint64_t rb = (uint64_t)((uint8_t*)mi.BaseAddress - base), re = rb + mi.RegionSize;
            if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                for (uint64_t p2 = (std::max(rb, a) + 3) & ~3ull; p2 + 4 <= re && hits2 < 60; p2 += 4)
                    if (*(uint32_t*)(base + p2) == be) { hits2++; Log("[memgrep] %08X at %08llX (word at -0x40: %08X, -4: %08X)\n", v, (unsigned long long)p2, p2 >= 0x40 ? R32((uint32_t)p2 - 0x40) : 0, R32((uint32_t)p2 - 4)); }
            a = re;
        }
        Log("[memgrep] %08X: %d words\n", v, hits2); return;
    }
    int hits = 0;
    for (uint64_t a = 0x10000; a < 0x100000000ull && hits < 24; )
    {
        MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(base + a, &mi, sizeof mi)) break;
        uint64_t rb = (uint64_t)((uint8_t*)mi.BaseAddress - base), re = rb + mi.RegionSize;
        if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
        {
            for (uint64_t p = std::max(rb, a); p + n < re && hits < 24; p++)
                if (base[p] == (uint8_t)want[0] && !memcmp(base + p, want, n))
                {
                    hits++; std::string ctxs; uint64_t s = p > rb + 600 ? p - 600 : rb, e = std::min(re, p + 900);
                    std::string cur;
                    for (uint64_t q = s; q < e; q++) { char c = (char)base[q]; if (c >= 32 && c < 127) cur += c; else { if (cur.size() >= 4) ctxs += cur + " | "; cur.clear(); } }
                    Log("[memgrep] '%s' at %08llX: %s\n", want, (unsigned long long)p, ctxs.c_str());
                    p += n;
                }
        }
        a = re;
    }
    Log("[memgrep] '%s': %d hits\n", want, hits);
}


// ---------------------------------------------------------------------------------------------------------------------------------
// v325 (12 Dec 2026, user: "the intro videos to every court are off - they are playing randomly and not matching the appropriate
// court"). Before a match the game's sub_821EA848(screen, name out) picks the video: one of 13 pros' hometown pieces at random
// (rand() % 13 from the table at 0x825605E8 - Bibby's Shadow Mountain, Taurasi, LeBron's Akron, Rip's Coatesville, Melo's Cloverdale
// ...), whatever the court. Now the court decides: game\mods\theblock\court_intros.txt, one line per court folder:
//   <court> <video> [<video> ...]   (several = taken in turn, one per visit; "none" = no video)
// A court not in the file plays no video.
std::string NbashBlockCourtForIntro();
extern "C" PPC_FUNC(__imp__sub_821EA848);
PPC_FUNC(sub_821EA848)
{
    uint32_t out = ctx.r4.u32, self = ctx.r3.u32;
    {   // v327 research: the game's own video table (17 names at 0x825605E8) and what the story hands this call
        static bool told = false;
        if (!told) { told = true; std::string t; for (int i = 0; i < 17; i++) { uint32_t p = R32(0x825605E8 + 4 * i); char nm[48] = {}; if (GuestOk(p)) for (int c = 0; c < 47; c++) { nm[c] = char(R8(p + c)); if (!nm[c]) break; } t += " " + std::to_string(i) + "=" + nm; } Log("[intro] the game's video table:%s\n", t.c_str()); }
        uint32_t st = GuestOk(self) ? R32(self + 4) : 0, m = GuestOk(self) ? R32(self + 12) : 0, r9 = GuestOk(m) ? R32(m + 32) : 0;
        uint32_t a = R32(0x82721898), b = GuestOk(a) ? R32(a + 12) : 0, v1 = GuestOk(b) ? R32(b + 2744) : 0, v2 = GuestOk(b) ? R32(b + 2752) : 0;
        Log("[intro] venue slots: +2744 -> %d, +2752 -> %d\n", GuestOk(v1) ? (int)R32(v1 + 8) : -1, GuestOk(v2) ? (int)R32(v2 + 8) : -1);
        Log("[intro] video asked: state %u, match flags %u/%u, setup %08X: flag %u type %u opponent id %u\n", st, GuestOk(m) ? R8(m + 88) : 0, GuestOk(m) ? R8(m + 90) : 0, r9,
            GuestOk(r9) ? R8(r9 + 24) : 0, GuestOk(r9) ? R32(r9 + 32) : 0, GuestOk(r9) ? R32(r9 + 36) : 0);
    }
    __imp__sub_821EA848(ctx, base);
    if (!GuestOk(out)) return;
    char orig[64] = {}; for (int i = 0; i < 63; i++) { orig[i] = char(R8(out + i)); if (!orig[i]) break; }
    if (!orig[0]) return;                                    // the game chose no video: nothing to change
    static std::map<std::string, std::vector<std::string>> table; static bool loaded = false; static std::map<std::string, size_t> turn;
    if (!loaded)
    {
        loaded = true;
        if (FILE* f = fopen("game/mods/theblock/court_intros.txt", "r"))
        {
            char ln[512];
            while (fgets(ln, sizeof ln, f))
            {
                if (ln[0] == '#') continue;
                std::vector<std::string> w; char* t = strtok(ln, " \t\r\n"); while (t) { w.push_back(t); t = strtok(nullptr, " \t\r\n"); }
                if (w.size() >= 2) table[w[0]] = std::vector<std::string>(w.begin() + 1, w.end());
            }
            fclose(f);
        }
        Log("[intro] court videos set for %zu courts\n", table.size());
    }
    // v327 (user: each court plays its correct original story intro, never random ones): the game's table holds 13 general pieces
    // (0-12, picked at random before any match) and the courts' own story videos (13 ash_park, 14 cloverdale_shrt, 15 rupert,
    // 16 cloverdale - the game ties them to the court's story opponents and the Cloverdale tournament). Now: a court's own video
    // (court_intros.txt) plays the first time you play there in this career (kept in the save), and never a random piece.
    std::string court = NbashBlockCourtForIntro(), pick;
    auto it = table.find(court);
    bool NbashBlockIntroSeen(const std::string&, bool);
    if (it != table.end() && !it->second.empty() && it->second[0] != "none")
    {
        if (!NbashBlockIntroSeen(court, false)) { pick = it->second[turn[court]++ % it->second.size()]; NbashBlockIntroSeen(court, true); }
        else Log("[intro] court %s: its story intro has played already in this career\n", court.c_str());
    }
    // keep the game's own form of the name: the table entry may carry a path / suffix around the bare name
    std::string o = orig, name = pick;
    if (!pick.empty())
    {
        size_t s0 = o.find_last_of("\\/"); s0 = s0 == std::string::npos ? 0 : s0 + 1; size_t e = o.find("_ntsc", s0); if (e == std::string::npos) e = o.find('.', s0); if (e == std::string::npos) e = o.size();
        name = o.substr(0, s0) + pick + o.substr(e);
    }
    for (size_t i = 0; i <= name.size() && i < 255; i++) W8(out + uint32_t(i), i < name.size() ? uint8_t(name[i]) : 0);
    Log("[intro] court %s: the game picked '%s' - playing %s\n", court.c_str(), orig, name.empty() ? "no video" : ("'" + name + "'").c_str());
}
