// NBA Street Homecourt PC port - entry point
// Usage: nbash [path\to\default.xex]   (game files: folder in NBASH_GAME_DIR, default ".\game")
#include "guest.h"
#include <csignal>
#include <exception>
#ifdef _WIN32
#include <windows.h>
#endif
void WindowStart();
static void OnCrashTail();

static void OnCrash(int sig)
{
    Log("\n[CRASH] signal %d", sig);
    OnCrashTail();
}
#ifndef _WIN32
static void OnCrashInfo(int sig, siginfo_t* info, void*)
{
    uintptr_t a = (uintptr_t)info->si_addr, b = (uintptr_t)g_base;
    Log("\n[CRASH] signal %d at host address %p", sig, info->si_addr);
    if (a >= b && a < b + 0x100000000ull) Log(" = guest address %08llX", (unsigned long long)(a - b));
    {   // 3 Dec 2026: which module the address is in, and the host call chain (addresses relative to this program: look them up in the unstripped exe)
        HMODULE self = GetModuleHandleA(nullptr), mod = nullptr; char name[MAX_PATH] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)e->ExceptionRecord->ExceptionAddress, &mod) && mod)
            GetModuleFileNameA(mod, name, MAX_PATH);
        Log("\n[CRASH] program base %p; the address is in %s (base %p, offset %llX); host thread %lu; call chain:", (void*)self, name, (void*)mod,
            (unsigned long long)((uintptr_t)e->ExceptionRecord->ExceptionAddress - (uintptr_t)mod), GetCurrentThreadId());
        void* fr[24]; USHORT n = CaptureStackBackTrace(0, 24, fr, nullptr);
        for (USHORT i = 0; i < n; ++i)
        {
            HMODULE m2 = nullptr; GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)fr[i], &m2);
            Log(" %s+%llX", m2 == self ? "exe" : "dll", (unsigned long long)((uintptr_t)fr[i] - (uintptr_t)m2));
        }
    }
    else if (a >= b) Log(" = guest base + %llX (past the 4 GB guest space)", (unsigned long long)(a - b));
    OnCrashTail();
}
#else
// 11 Dec 2026: the game vanished without a crash report (going back to the hub after a won match). First-chance report of the
// exceptions that can end the process before the crash handler gets to run: stack overflow, C++ exceptions, heap corruption, plus
// the first few access violations. Written straight to nbash_fatal.txt with no formatting on the heap.
static LONG CALLBACK FirstChance(EXCEPTION_POINTERS* e)
{
    DWORD c = e->ExceptionRecord->ExceptionCode;
    static volatile LONG avs = 0, cpp = 0;
    bool want = c == 0xC00000FD || c == 0xC0000374 || c == 0xC0000409 || c == 0xC000001D || c == 0xC0000096;
    if (c == 0xE06D7363 && InterlockedIncrement(&cpp) <= 6) want = true;
    if (c == 0xC0000005 && InterlockedIncrement(&avs) <= 6) want = true;
    if (!want) return EXCEPTION_CONTINUE_SEARCH;
    static char buf[4096]; HMODULE self = GetModuleHandleA(nullptr);
    uintptr_t a = e->ExceptionRecord->NumberParameters > 1 ? e->ExceptionRecord->ExceptionInformation[1] : 0;
    int n = wsprintfA(buf, "exception %08lX at exe+%IX (data %IX, guest %08lX) thread %lu rsp %IX; return addresses on the stack:", c,
                      (uintptr_t)e->ExceptionRecord->ExceptionAddress - (uintptr_t)self, a, (unsigned long)(a - (uintptr_t)g_base), GetCurrentThreadId(), (uintptr_t)e->ContextRecord->Rsp);
    {   // exe return addresses found on the stack (as in pinwatch.cpp), without walking frames
        auto* nt = (IMAGE_NT_HEADERS*)((uint8_t*)self + ((IMAGE_DOS_HEADER*)self)->e_lfanew); uintptr_t lo = (uintptr_t)self, hi = lo + nt->OptionalHeader.SizeOfImage;
        const uintptr_t* sp = (const uintptr_t*)e->ContextRecord->Rsp; const uintptr_t* top = (const uintptr_t*)((NT_TIB*)NtCurrentTeb())->StackBase; int found = 0;
        for (int i = 0; i < 4000 && found < 6 && sp + i < top; i++) { uintptr_t x = sp[i]; if (x >= lo && x < hi) { n += wsprintfA(buf + n, " %IX", x - lo); found++; } }
        // (a stack overflow: the frames that started it are at the other end of the stack - from the top down, repeats left out)
        n += wsprintfA(buf + n, " | from the top of the stack:"); uintptr_t last = 0; found = 0;
        for (const uintptr_t* q = top - 1; q > sp && found < 40; q--) { uintptr_t x = *q; if (x >= lo && x < hi && x != last) { n += wsprintfA(buf + n, " %IX", x - lo); found++; last = x; } }
    }
    n += wsprintfA(buf + n, "\r\n");
    HANDLE f = CreateFileA("nbash_fatal.txt", FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, buf, (DWORD)n, &w, nullptr); CloseHandle(f); }
    return EXCEPTION_CONTINUE_SEARCH;
}
static LONG WINAPI OnCrashWin(EXCEPTION_POINTERS* e)
{
    uintptr_t a = e->ExceptionRecord->NumberParameters > 1 ? e->ExceptionRecord->ExceptionInformation[1] : 0;
    uintptr_t b = (uintptr_t)g_base;
    Log("\n[CRASH] exception %08lX at %p, data address %p", e->ExceptionRecord->ExceptionCode,
        e->ExceptionRecord->ExceptionAddress, (void*)a);
    if (a >= b && a < b + 0x100000000ull) Log(" = guest address %08llX", (unsigned long long)(a - b));
    {   // 3 Dec 2026: which module the address is in, and the host call chain (addresses relative to this program: look them up in the unstripped exe)
        HMODULE self = GetModuleHandleA(nullptr), mod = nullptr; char name[MAX_PATH] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)e->ExceptionRecord->ExceptionAddress, &mod) && mod)
            GetModuleFileNameA(mod, name, MAX_PATH);
        Log("\n[CRASH] program base %p; the address is in %s (base %p, offset %llX); host thread %lu; call chain:", (void*)self, name, (void*)mod,
            (unsigned long long)((uintptr_t)e->ExceptionRecord->ExceptionAddress - (uintptr_t)mod), GetCurrentThreadId());
        void* fr[24]; USHORT n = CaptureStackBackTrace(0, 24, fr, nullptr);
        for (USHORT i = 0; i < n; ++i)
        {
            HMODULE m2 = nullptr; GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)fr[i], &m2);
            Log(" %s+%llX", m2 == self ? "exe" : "dll", (unsigned long long)((uintptr_t)fr[i] - (uintptr_t)m2));
        }
    }
    MessageBoxA(nullptr, "The game stopped with an error.\nPlease send nbash_log.txt (next to the program) to Claude.",
        "NBA Street Homecourt", MB_ICONERROR);
    OnCrashTail();
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif
static void OnCrashTail()
{
    if (t_thread && t_thread->ctx)
        Log(" in guest thread %u (lr=%08llX, r1=%08X, r3=%08X, last indirect call %08X -> host %p)", t_thread->id,
            (unsigned long long)t_thread->ctx->lr, t_thread->ctx->r1.u32, t_thread->ctx->r3.u32, t_thread->lastIndirect,
            (void*)LookupFunction(t_thread->lastIndirect));
    Log("\n");
    PrintImportSummary();
    _Exit(1);
}

void ProfRegisterThread(uint32_t guestId);
#ifdef _WIN32
// Laptops with two graphics cards: ask the NVIDIA and AMD drivers to run us on the separate, faster one.
extern "C" __declspec(dllexport) unsigned long NvOptimusEnablement = 1;
extern "C" __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#endif
int main(int argc, char** argv)
{
#ifdef _WIN32
    {
        // run from the program's folder and write the log there
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (wchar_t* slash = wcsrchr(exe, L'\\')) { *slash = 0; SetCurrentDirectoryW(exe); }
        // keep the previous two runs' logs too (nbash_log_prev.txt, nbash_log_prev2.txt)
        MoveFileExA("nbash_log_prev.txt", "nbash_log_prev2.txt", MOVEFILE_REPLACE_EXISTING);
        MoveFileExA("nbash_log.txt", "nbash_log_prev.txt", MOVEFILE_REPLACE_EXISTING);
        freopen("nbash_log.txt", "w", stdout);
        // main-build defaults (a launcher can still override each one; "0" switches it off):
        // drive camera with the in-game camera menu, inbound from behind the baseline, no full-court press by the computer
        {
            const char* defs[][2] = { { "NBASH_DRIVECAM", "1" }, { "NBASH_INBOUND", "baseline" }, { "NBASH_NOPRESS", "1" } };
            for (auto& d : defs) if (!getenv(d[0])) SetEnvironmentVariableA(d[0], d[1]), _putenv_s(d[0], d[1]);
        }
        {
            const char* vars[] = { "NBASH_RES_SCALE", "NBASH_MSAA", "NBASH_ANISO", "NBASH_NOMIPS", "NBASH_RSTICK", "NBASH_RS_HOLDMS", "NBASH_RS_BUMPERMS", "NBASH_GPU", "NBASH_DRIVECAM", "NBASH_INBOUND", "NBASH_NOPRESS", "NBASH_RELAY" };
            for (const char* v : vars) if (getenv(v)) printf("[setting] %s=%s\n", v, getenv(v));
        }
        timeBeginPeriod(1);   // 1 ms sleep accuracy for 60 Hz timing
    }
#endif
    setvbuf(stdout, nullptr, _IOLBF, 0);
    const char* xex = argc > 1 ? argv[1] : "default.xex";
    if (argc <= 1)
        if (FILE* f = fopen(xex, "rb")) fclose(f); else xex = "game/default.xex";

    MemoryInit();
    KernelInit();
    Log("NBA Street Homecourt PC runtime - loading %s\n", xex);
    if (!LoadXex(xex))
        return 1;

#ifndef _WIN32
    struct sigaction sa{}; sa.sa_sigaction = OnCrashInfo; sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGBUS, &sa, nullptr);
    signal(SIGTERM, [](int) { PrintImportSummary(); _Exit(0); });   // timeout/kill: show what was called
#else
    SetUnhandledExceptionFilter(OnCrashWin);
    AddVectoredExceptionHandler(1, FirstChance);
    std::set_terminate([] { Log("\n[CRASH] std::terminate (an exception nobody caught)\n"); HANDLE f = CreateFileA("nbash_fatal.txt", FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, "std::terminate\r\n", 16, &w, nullptr); CloseHandle(f); } abort(); });
#endif
    signal(SIGILL, OnCrash);
    signal(SIGFPE, OnCrash);
#ifdef SIGTRAP
    signal(SIGTRAP, OnCrash);
#endif
#ifdef SIGBUS
    signal(SIGBUS, OnCrash);
#endif

    WindowStart();

    // main guest thread
    GuestThread* main = CreateGuestThreadState(g_module.defaultStackSize);
    t_thread = main;
    ProfRegisterThread(main->id);
    uint32_t stackSize = g_module.defaultStackSize < 0x100000 ? 0x100000 : g_module.defaultStackSize;
    uint32_t stack = AllocVirtual(stackSize, 0x1000);
    auto* ctx = new PPCContext();
    InitContext(*ctx, main, stack + stackSize);

    Log("[boot] jumping to entry point %08X\n", g_module.entryPoint);
    try
    {
        GuestCall(*ctx, g_module.entryPoint);
        Log("[boot] entry point returned (r3=%08X)\n", ctx->r3.u32);
    }
    catch (const std::exception& e)
    {
        Log("[boot] main thread stopped: %s\n", e.what());
    }
    PrintImportSummary();
    return 0;
}
