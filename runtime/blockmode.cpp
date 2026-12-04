// The Block (new story mode), milestone 1: walk a court with no match running - 4 Dec 2026.
// The game has its own practice mode: the menu command CmdGame.LaunchPractice (sub_821A8EE0) sets the game manager's launch settings
// mode word to 4 and calls the launcher sub_821EFF40(manager, settings); LaunchQuickMatch (sub_821A8EA0) does the same with mode 2.
// manager = *(0x82721850), settings = *(manager + 176), mode = settings + 4  (GetGameContext names: quickMatch / playground / online /
// createplayer / practice / demoloop).
//   NBASH_PRACTICE=1   a quick match picked in the menus starts as PRACTICE on that court instead (mode 2 -> 4).
//   every launch is logged:  [block] launch mode N (lr XXXXXXXX)
#include "guest.h"
#include <cstdlib>
void Log(const char* fmt, ...);
extern "C" PPC_FUNC(__imp__sub_821EFF40);
PPC_FUNC(sub_821EFF40)
{
    uint32_t settings = ctx.r4.u32, mode = settings ? R32(settings + 4) : 0xFFFFFFFF;
    static const bool practice = [] { const char* v = getenv("NBASH_PRACTICE"); return v && *v == '1'; }();
    Log("[block] launch mode %u (manager %08X settings %08X lr %08X)%s\n", mode, ctx.r3.u32, settings, (uint32_t)ctx.lr,
        (practice && mode == 2) ? " -> practice (4)" : "");
    if (practice && settings && mode == 2) W32(settings + 4, 4);
    __imp__sub_821EFF40(ctx, base);
}
