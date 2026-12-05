// Court list of the "Select Playground" screen (select_venue.big) - 3 Dec 2026, for adding new courts.
// The screen's script asks CmdPlayNow.GetVenueList (sub_821B1750). That function walks the playground rewards table
// (*(*(0x82721844) + 240): count at +16, record i through sub_8215EB48(table, i); record = index, type, court id (+8), name key (+12, 32),
// locked name (+44, 16), description key (+60, 32) ...) and hands every record to the script.  This file logs what the table holds.
#include "guest.h"
#include <cstring>
#include <atomic>
#include <windows.h>
#include <cstdlib>
std::atomic<unsigned long long> g_venueListAt{0};   // 4 Dec 2026: tick when the Select Playground screen asked for its list (The Block autopilot)
void Log(const char* fmt, ...);
extern "C" PPC_FUNC(__imp__sub_8215EB48);
extern "C" PPC_FUNC(__imp__sub_821B1750);
PPC_FUNC(sub_821B1750)
{
    g_venueListAt = GetTickCount64();
    {   // the court the screen opens on (CmdPlayNow.GetDefaultVenue / SetDefaultVenue): *( *(*(*(0x82721898)+12)+2744) + 8 )
        uint32_t a = R32(0x82721898), b = a ? R32(a + 12) : 0, c = b ? R32(b + 2744) : 0;
        Log("[venues] default venue slot %08X = %d\n", c ? c + 8 : 0, c ? (int)R32(c + 8) : -1);
        // The Block: the screen opens on the story's court (the save's bus stop = venue table index; 1 = Hometown Park), so the
        // autopilot only has to press A
        extern bool NbashBlockMode(); extern std::atomic<bool> g_blockLaunched; int NbashBlockSavedCourt();
        if (c && NbashBlockMode() && !g_blockLaunched.load())
        {
            int t = NbashBlockSavedCourt(); if (t < 0) { const char* e = getenv("NBASH_BLOCK_VENUE"); t = e ? atoi(e) : 1; }
            // the slot holds the COURT ID (record +8), not the list position (4 Dec test: 1 opened the locked Hometown Gym)
            uint32_t m = R32(0x82721844), tb = m ? R32(m + 240) : 0;
            if (tb && t >= 0 && t < (int)R32(tb + 16))
            {
                PPCContext q = ctx; q.r3.u64 = tb; q.r4.u64 = uint32_t(t); __imp__sub_8215EB48(q, base);
                if (q.r3.u32) { uint32_t id = R32(q.r3.u32 + 8); W32(c + 8, id); Log("[venues] The Block: court screen opens on venue %d (court id %u)\n", t, id); }
            }
        }
    }
    uint32_t mgr = R32(0x82721844), table = mgr ? R32(mgr + 240) : 0, n = table ? R32(table + 16) : 0;
    Log("[venues] GetVenueList: table %08X, %u records (table words: %08X %08X %08X %08X %08X %08X)\n", table, n,
        table ? R32(table) : 0, table ? R32(table + 4) : 0, table ? R32(table + 8) : 0, table ? R32(table + 12) : 0, table ? R32(table + 16) : 0, table ? R32(table + 20) : 0);
    for (uint32_t i = 0; i < n && i < 32; ++i)
    {
        PPCContext c = ctx; c.r3.u64 = table; c.r4.u64 = i; __imp__sub_8215EB48(c, base);
        uint32_t r = c.r3.u32; if (!r) { Log("[venues]  %u: no record\n", i); continue; }
        char name[33] = {}, desc[33] = {}; memcpy(name, base + r + 12, 32); memcpy(desc, base + r + 60, 32);
        Log("[venues]  %u: rec %08X index %u type %u court id %u name '%s' desc '%s' tail %08X %08X %08X\n", i, r, R32(r), R32(r + 4), R32(r + 8), name, desc, R32(r + 92), R32(r + 96), R32(r + 100));
        // The Block (4 Dec 2026): every court open (+100: 2 = unlocked, 0 = locked - the open ones all read 2). In memory only, for
        // this session; NBASH_UNLOCK_COURTS=0 leaves them as the save has them.
        {
            extern bool NbashBlockMode(); static const bool unlock = NbashBlockMode() && !(getenv("NBASH_UNLOCK_COURTS") && *getenv("NBASH_UNLOCK_COURTS") == '0');
            if (unlock && R32(r + 100) != 2) { W32(r + 100, 2); Log("[venues]  %u: unlocked for The Block\n", i); }
        }
    }
    __imp__sub_821B1750(ctx, base);
}
