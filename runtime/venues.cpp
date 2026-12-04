// Court list of the "Select Playground" screen (select_venue.big) - 3 Dec 2026, for adding new courts.
// The screen's script asks CmdPlayNow.GetVenueList (sub_821B1750). That function walks the playground rewards table
// (*(*(0x82721844) + 240): count at +16, record i through sub_8215EB48(table, i); record = index, type, court id (+8), name key (+12, 32),
// locked name (+44, 16), description key (+60, 32) ...) and hands every record to the script.  This file logs what the table holds.
#include "guest.h"
#include <cstring>
#include <atomic>
#include <windows.h>
std::atomic<unsigned long long> g_venueListAt{0};   // 4 Dec 2026: tick when the Select Playground screen asked for its list (The Block autopilot)
void Log(const char* fmt, ...);
extern "C" PPC_FUNC(__imp__sub_8215EB48);
extern "C" PPC_FUNC(__imp__sub_821B1750);
PPC_FUNC(sub_821B1750)
{
    g_venueListAt = GetTickCount64();
    uint32_t mgr = R32(0x82721844), table = mgr ? R32(mgr + 240) : 0, n = table ? R32(table + 16) : 0;
    Log("[venues] GetVenueList: table %08X, %u records (table words: %08X %08X %08X %08X %08X %08X)\n", table, n,
        table ? R32(table) : 0, table ? R32(table + 4) : 0, table ? R32(table + 8) : 0, table ? R32(table + 12) : 0, table ? R32(table + 16) : 0, table ? R32(table + 20) : 0);
    for (uint32_t i = 0; i < n && i < 32; ++i)
    {
        PPCContext c = ctx; c.r3.u64 = table; c.r4.u64 = i; __imp__sub_8215EB48(c, base);
        uint32_t r = c.r3.u32; if (!r) { Log("[venues]  %u: no record\n", i); continue; }
        char name[33] = {}, desc[33] = {}; memcpy(name, base + r + 12, 32); memcpy(desc, base + r + 60, 32);
        Log("[venues]  %u: rec %08X index %u type %u court id %u name '%s' desc '%s' tail %08X %08X %08X\n", i, r, R32(r), R32(r + 4), R32(r + 8), name, desc, R32(r + 92), R32(r + 96), R32(r + 100));
    }
    __imp__sub_821B1750(ctx, base);
}
