// 14 Nov: WHO WRITES THE BALL-PIN SIGNALS?  (diagnostic)
// The game pins the ball to a hand during a trick (SigSIM_BallPinLeft / Right go 1 at ~0.8 s) and clearing the signal afterwards changes nothing, so the
// code that writes it is what has to be found.  Hardware write breakpoints (debug registers) on the two signal values in every thread; the exception
// handler logs the address of the writing instruction and the return addresses on the host stack, as offsets in this exe -> looked up in the cloud
// build (llvm-nm nbash.exe: each recompiled game function is a symbol sub_8xxxxxxx).  Armed once, at the first signature dribble.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include "guest.h"
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#endif
void Log(const char* fmt, ...);
uint64_t NbashMs();
#ifdef _WIN32
namespace
{
    uint8_t* g_w[2] = {}; std::atomic<int> g_hits{0}; uint64_t g_modLo = 0, g_modHi = 0; std::atomic<uint64_t> g_mark{0};
    LONG CALLBACK Veh(EXCEPTION_POINTERS* e)
    {
        if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
        CONTEXT* c = e->ContextRecord; DWORD64 d6 = c->Dr6 & 3; if (!d6) return EXCEPTION_CONTINUE_SEARCH;
        c->Dr6 = 0;
        int n = g_hits.fetch_add(1);
        if (n < 60)
        {
            int which = (d6 & 1) ? 0 : 1; uint32_t v = __builtin_bswap32(*(uint32_t*)g_w[which]); float f; memcpy(&f, &v, 4);
            char buf[400]; int len = 0; const uint64_t* sp = (const uint64_t*)c->Rsp; int found = 0;
            for (int i = 0; i < 400 && found < 14; i++) { uint64_t x = sp[i]; if (x >= g_modLo && x < g_modHi) { len += snprintf(buf + len, sizeof buf - size_t(len), " %llX", (unsigned long long)(x - g_modLo + 0x140000000ull)); found++; } }
            uint64_t m = g_mark.load();
            Log("[pinwatch] BallPin%s = %.0f written at %llX (%lld ms after the flick); stack:%s\n", which ? "Right" : "Left", f, (unsigned long long)(c->Rip - g_modLo + 0x140000000ull), m ? (long long)(NbashMs() - m) : -1ll, buf);
        }
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    void Arm()
    {
        HMODULE h = GetModuleHandleA(nullptr); MEMORY_BASIC_INFORMATION mi; g_modLo = uint64_t(h); g_modHi = g_modLo + 0x8000000ull;
        auto* nt = (IMAGE_NT_HEADERS*)((uint8_t*)h + ((IMAGE_DOS_HEADER*)h)->e_lfanew); g_modHi = g_modLo + nt->OptionalHeader.SizeOfImage; (void)mi;
        AddVectoredExceptionHandler(1, Veh);
        DWORD pid = GetCurrentProcessId(), self = GetCurrentThreadId(); HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 te; te.dwSize = sizeof te; int n = 0;
        if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te))
            do
            {
                if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
                HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, te.th32ThreadID); if (!t) continue;
                if (SuspendThread(t) != DWORD(-1))
                {
                    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
                    if (GetThreadContext(t, &c))
                    {
                        c.Dr0 = DWORD64(g_w[0]); c.Dr1 = DWORD64(g_w[1]); c.Dr6 = 0;
                        c.Dr7 = (c.Dr7 & ~0x00FF000Full) | 0x1 | 0x4 | (0x1ull << 16) | (0x3ull << 18) | (0x1ull << 20) | (0x3ull << 22);      // bp0 + bp1: write, 4 bytes
                        if (SetThreadContext(t, &c)) n++;
                    }
                    ResumeThread(t);
                }
                CloseHandle(t);
            } while (Thread32Next(snap, &te));
        if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
        Log("[pinwatch] armed in %d threads: BallPinLeft value at guest %08X, BallPinRight at %08X; exe base %llX\n", n, uint32_t(g_w[0] - g_base), uint32_t(g_w[1] - g_base), (unsigned long long)g_modLo);
    }
}
#endif
// gameplay.cpp calls this at every signature dribble with the two signal instances (guest addresses); the values are the floats at +4
void NbashPinWatch(uint32_t instL, uint32_t instR)
{
#ifdef _WIN32
    g_mark = NbashMs();
    static std::atomic<bool> armed{false};
    if (armed.exchange(true)) return;
    g_w[0] = g_base + instL + 4; g_w[1] = g_base + instR + 4;
    std::thread(Arm).detach();
#endif
}

// 6 Dec 2026 research: "nbash_hwwatch" holding "<guest addr> [<guest addr>]" puts hardware READ/WRITE breakpoints (Dr2, Dr3, 4 bytes)
// on those guest words in every thread that exists now; each hit logs the instruction (exe offset, as in the unstripped build) and
// the exe return addresses on the host stack. Used to find the code that reads the crowd table (who mirrors the crowd).
#ifdef _WIN32
namespace
{
    uint8_t* g_hw[4] = {}; std::atomic<int> g_hwHits{0}; uint64_t g_hwLo = 0, g_hwHi = 0;
    LONG CALLBACK HwVeh(EXCEPTION_POINTERS* e)
    {
        if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
        CONTEXT* c = e->ContextRecord; DWORD64 d6 = c->Dr6 & 15; if (!d6 || !g_hw[0]) return EXCEPTION_CONTINUE_SEARCH;
        c->Dr6 = 0;
        int n = g_hwHits.fetch_add(1);
        if (n < 400)
        {
            int which = (d6 & 1) ? 0 : (d6 & 2) ? 1 : (d6 & 4) ? 2 : 3;   // (the value is NOT read here: that read would hit the breakpoint again)
            char buf[500]; int len = 0; const uint64_t* sp = (const uint64_t*)c->Rsp; int found = 0;
            const uint64_t* top = (const uint64_t*)((NT_TIB*)NtCurrentTeb())->StackBase; for (int i = 0; i < 600 && found < 16 && sp + i < top; i++) { uint64_t x = sp[i]; if (x >= g_hwLo && x < g_hwHi) { len += snprintf(buf + len, sizeof buf - size_t(len), " %llX", (unsigned long long)(x - g_hwLo + 0x140000000ull)); found++; } }
            Log("[hwwatch] %08X touched at %llX thread %lu; stack:%s\n", uint32_t(g_hw[which] - g_base), (unsigned long long)(c->Rip - g_hwLo + 0x140000000ull), GetCurrentThreadId(), buf);
        }
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    void HwArm()
    {
        HMODULE h = GetModuleHandleA(nullptr); g_hwLo = uint64_t(h);
        auto* nt = (IMAGE_NT_HEADERS*)((uint8_t*)h + ((IMAGE_DOS_HEADER*)h)->e_lfanew); g_hwHi = g_hwLo + nt->OptionalHeader.SizeOfImage;
        static bool veh = false; if (!veh) { veh = true; AddVectoredExceptionHandler(1, HwVeh); }
        DWORD pid = GetCurrentProcessId(), self = GetCurrentThreadId(); HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 te; te.dwSize = sizeof te; int n = 0;
        if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te))
            do
            {
                if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
                HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, te.th32ThreadID); if (!t) continue;
                if (SuspendThread(t) != DWORD(-1))
                {
                    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
                    if (GetThreadContext(t, &c))
                    {
                        uint8_t* w[4]; for (int k = 0; k < 4; k++) w[k] = g_hw[k] ? g_hw[k] : g_hw[0];
                        c.Dr0 = DWORD64(w[0]); c.Dr1 = DWORD64(w[1]); c.Dr2 = DWORD64(w[2]); c.Dr3 = DWORD64(w[3]); c.Dr6 = 0;
                        // all four: local enable (bits 0, 2, 4, 6), RW = 11 (read or write), LEN = 11 (4 bytes) -> bits 16-31 all set
                        c.Dr7 = (c.Dr7 & ~0xFFFF00FFull) | 0x55 | 0xFFFF0000ull;
                        if (SetThreadContext(t, &c)) n++;
                    }
                    ResumeThread(t);
                }
                CloseHandle(t);
            } while (Thread32Next(snap, &te));
        if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
        static int armLogs = 0; if (armLogs++ < 3) Log("[hwwatch] armed in %d threads on guest %08X %08X %08X %08X; exe base %llX\n", n, uint32_t(g_hw[0] - g_base), g_hw[1] ? uint32_t(g_hw[1] - g_base) : 0u, g_hw[2] ? uint32_t(g_hw[2] - g_base) : 0u, g_hw[3] ? uint32_t(g_hw[3] - g_base) : 0u, (unsigned long long)g_hwLo);
    }
}
#endif
void NbashHwWatchPoll()
{
#ifdef _WIN32
    static uint64_t chk = 0; uint64_t t = NbashMs(); if (t - chk < 500) return; chk = t;
    FILE* f = fopen("nbash_hwwatch", "r"); if (!f) return;
    unsigned a = 0, b = 0; int k = fscanf(f, "%x %x", &a, &b); fclose(f); DeleteFileA("nbash_hwwatch");
    if (k < 1 || !a) return;
    g_hw[0] = g_base + (a & ~3u); g_hw[1] = k > 1 && b ? g_base + (b & ~3u) : nullptr; g_hw[2] = g_hw[3] = nullptr; g_hwHits = 0;
    std::thread(HwArm).detach();
#endif
}

// 6 Dec 2026 research: kernel.cpp calls this after every file read; when the read buffer holds the cleaned hometown crowd file (its first
// record: kind 0, flag 1, x = 1994.89 = 44F95C72), hardware read/write breakpoints go on the x and z of seat record 84 IN THAT BUFFER, in
// every thread (the reading one too: the arming runs on a helper thread while this one waits) - the code that reads the spots next is
// what lays the crowd out.
void NbashCrowdReadWatch(uint32_t buf, uint32_t n)
{
#ifdef _WIN32
    static std::atomic<int> done{0}; if (done >= 4) return;   // (the first few reads only: envdb.big at boot, then the court's own archive)
    if (!getenv("NBASH_CROWDWATCH") && GetFileAttributesA("nbash_crowdwatch") == INVALID_FILE_ATTRIBUTES) return;
    for (uint32_t o = 0; o + 84 * 56 + 24 <= n; o += 8)
    {
        const uint8_t* p = g_base + buf + o;
        if (*(const uint32_t*)p != 0 || __builtin_bswap32(*(const uint32_t*)(p + 4)) != 1 || __builtin_bswap32(*(const uint32_t*)(p + 8)) != 0x44F95C72u) continue;
        uint32_t rec = buf + o;
        done++;
        Log("[crowdwatch] crowd file read into guest %08X (%u bytes); watching record 84 at %08X\n", rec, n, rec + 84 * 56);
        // slots 0/1: this buffer's record 84 x / z; slots 2/3: the copy the game keeps (seen at AA9AB070 every load) - x / z
        // the kept copy's z in all three views of the same memory (A, C, and E - E is shifted by 0x1000), and this buffer's z
        { const uint32_t T = 0xAA9AB070u; g_hw[0] = g_base + T + 36 * 56; g_hw[1] = g_base + T + 36 * 56 + 16; g_hw[2] = g_base + T + 50 * 56 + 16; g_hw[3] = g_base + T + 84 * 56; }   // kept copy: seat 36 kind + z, seat 50 z, seat 84 kind
        g_hwHits = 0;
        std::thread(HwArm).join();
        // threads the game starts later get no breakpoints by themselves: re-arm every 300 ms for 90 s
        static std::atomic<bool> rearm{false};
        if (!rearm.exchange(true)) std::thread([] { for (int i = 0; i < 1000; i++) { Sleep(300); HwArm(); } }).detach();
        return;
    }
#endif
}
