// The Block (story mode rebuilt as a walk-around court), 4 Dec 2026.
// The game has its own practice mode: the menu command CmdGame.LaunchPractice (sub_821A8EE0) sets the game manager's launch settings
// mode to 4 and calls sub_821EFF40(manager, settings); LaunchQuickMatch (sub_821A8EA0) does the same with mode 2. sub_821EFF40 also
// gets other calls whose settings+4 is a pointer, not a mode (seen from lr 821EE584 / 821EA274 / 821DD7A8 / 821A8264), and mode 5
// (lr 821A0D58, the demo loop). Only the quick-match call (lr 821A8EC8, mode 2) is changed.
//   NBASH_PRACTICE=1   a pick-up game picked in the menus starts as PRACTICE on that court instead (mode 2 -> 4).
//   NBASH_BLOCK=1      The Block test: practice as above, the menus are walked automatically (input.cpp) and on the court the
//                      left stick walks, turbo runs.
#include "guest.h"
#include <atomic>
#include <cstdlib>
void Log(const char* fmt, ...);

bool NbashBlockMode() { static const bool on = [] { const char* v = getenv("NBASH_BLOCK"); return v && *v == '1'; }(); return on; }
std::atomic<bool> g_blockLaunched{false};

extern "C" PPC_FUNC(__imp__sub_821EFF40);
PPC_FUNC(sub_821EFF40)
{
    uint32_t settings = ctx.r4.u32, mode = settings ? R32(settings + 4) : 0xFFFFFFFF;
    static const bool practice = NbashBlockMode() || [] { const char* v = getenv("NBASH_PRACTICE"); return v && *v == '1'; }();
    const bool swap = practice && settings && mode == 2;
    Log("[block] launch mode %u (manager %08X settings %08X lr %08X)%s\n", mode, ctx.r3.u32, settings, (uint32_t)ctx.lr, swap ? " -> practice (4)" : "");
    if (swap) { W32(settings + 4, 4); g_blockLaunched = true; }
    __imp__sub_821EFF40(ctx, base);
}
