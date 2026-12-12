// Xenos GPU front end (command processor). Consumes the game's PM4 command stream so
// Direct3D's synchronization works: ring buffer, indirect buffers, bin predication, register
// writes, scratch/fence write-back, waits, interrupts and the 60 Hz vblank.
// Packet semantics follow Xenia's command processor (BSD licensed).
// Drawing is not implemented yet - draw packets are only counted.
#include "guest.h"
#include <chrono>
#include <condition_variable>
namespace render { int WaitDisplayVblank(double* hzOut, int fps); }
int NbashFps();
#include <thread>
#include <vector>
#include <map>
#include <mutex>
#include <string>
#include <filesystem>
#include <array>
#include <set>
int NbashPlayerTeamNear(float wx, float wz, float* dist);   // drivecam.cpp (background-game recorder)
bool NbashRoamActive(); bool NbashRoamLoading(); std::string NbashVenueName(); void NbashBlockUserPos(float& x, float& z);   // blockmode.cpp, theblock.cpp (background game per court)
#ifdef _WIN32
#include <direct.h>
#endif
#ifdef _WIN32
#include "render/renderer.h"
#endif
void* WindowHandle();
uint64_t AudioFramesSubmitted();
extern std::atomic<bool> g_rendererActive;
std::atomic<bool> g_captureRequest{false};   // F12 in the game window

void DumpGuestMemory();
uint64_t AudioFramesWithSound();   // audio.cpp
namespace
{
    constexpr uint32_t kRegisterBase = 0x7FC80000;   // MMIO register window seen by the CPU
    constexpr uint32_t REG_CP_RB_RPTR = 0x01C4, REG_CP_RB_WPTR = 0x01C5;
    constexpr uint32_t REG_SCRATCH_UMSK = 0x01DC, REG_SCRATCH_ADDR = 0x01DD;
    constexpr uint32_t REG_SCRATCH_REG0 = 0x0578;
    constexpr uint32_t REG_COHER_STATUS_HOST = 0x0A31;
    constexpr uint32_t REG_D1MODE_VBLANK_STATUS = 0x1951;
    constexpr uint32_t REG_D1MODE_VIEWPORT_SIZE = 0x1961;

    uint32_t g_ringBase = 0, g_ringDwords = 0, g_rptrWriteBack = 0;
    uint32_t g_rptr = 0, g_wrapBuf = 0;
    uint32_t g_interruptCallback = 0, g_interruptData = 0;
    std::vector<uint32_t> g_regs(0x6000);
    uint64_t g_binMask = 0xFFFFFFFFull, g_binSelect = 0xFFFFFFFFull;
    std::atomic<uint32_t> g_vblankCounter{0};
    std::atomic<uint64_t> g_gpuIdleNs{0};   // time the command processor waited for work
    std::atomic<uint64_t> g_waitNs{0};      // time spent in WAIT_REG_MEM
    std::mutex g_waitStatsLock;
    std::map<uint64_t, std::pair<uint64_t, uint64_t>> g_waitStats;   // what was waited on: ns, count
    std::atomic<uint64_t> g_swaps{0}, g_draws{0}, g_packets{0};
    std::atomic<bool> g_started{false};
    std::atomic<uint64_t> g_drawNs{0}, g_presentNs{0};
    std::atomic<uint64_t> g_opCounts[128];   // time spent in the renderer
    std::atomic<uint32_t> g_frontBuffer{0};

    uint32_t Phys(uint32_t a) { return a < 0x20000000 ? a + 0xA0000000 : a; }   // physical -> our mapping

    uint32_t GpuSwap(uint32_t v, uint32_t endian)
    {
        switch (endian & 3)
        {
        case 1: return ((v & 0x00FF00FF) << 8) | ((v & 0xFF00FF00) >> 8);  // 8-in-16
        case 2: return __builtin_bswap32(v);                               // 8-in-32
        case 3: return (v << 16) | (v >> 16);                              // 16-in-32
        default: return v;
        }
    }
    // the low two address bits select the byte swap, as on the real GPU
    void GpuStore(uint32_t address, uint32_t value)
    {
        uint32_t v = GpuSwap(value, address & 3);
        memcpy(G2H(Phys(address & ~3u)), &v, 4);
    }
    uint32_t GpuLoad(uint32_t address)
    {
        uint32_t v; memcpy(&v, G2H(Phys(address & ~3u)), 4);
        return GpuSwap(v, address & 3);
    }

    // Xenia's MatchValueAndRef: 0 never, 1 <, 2 <=, 3 ==, 4 !=, 5 >=, 6 >, 7 always
    bool Match(uint32_t value, uint32_t ref, uint32_t info)
    {
        uint32_t bits = ((value < ref) << 1) | ((value <= ref) << 2) | ((value == ref) << 3) |
                        ((value != ref) << 4) | ((value >= ref) << 5) | ((value > ref) << 6) | (1u << 7);
        return (bits >> (info & 7)) & 1;
    }

    // ---- interrupts (serialized; one guest context acts as the DPC)
    std::mutex g_interruptLock;
    PPCContext* g_interruptCtx = nullptr;
    GuestThread* g_interruptThread = nullptr;

    void Interrupt(uint32_t source, uint32_t cpu)
    {
        if (!g_interruptCallback) return;
        std::lock_guard lock(g_interruptLock);
        if (!g_interruptCtx)
        {
            g_interruptThread = CreateGuestThreadState(0x10000);
            uint32_t stack = AllocVirtual(0x40000, 0x1000);
            g_interruptCtx = new PPCContext();
            InitContext(*g_interruptCtx, g_interruptThread, stack + 0x40000);
        }
        t_thread = g_interruptThread;
        W8(g_interruptThread->pcr + 0x10C, uint8_t(cpu));   // processor number seen by the handler
        g_interruptCtx->r3.u64 = source;
        g_interruptCtx->r4.u64 = g_interruptData;
        GuestCall(*g_interruptCtx, g_interruptCallback);
    }

    void MakeCoherent() { g_regs[REG_COHER_STATUS_HOST] = 0; }   // caches are always coherent here

    FILE* g_capRegLog = nullptr;     // capture: log of fetch-constant writes
    uint32_t g_curOp = 0;
    void WriteRegister(uint32_t index, uint32_t value)
    {
        if (index >= g_regs.size()) return;
        if (g_capRegLog && index >= 0x4800 && index < 0x4810) fprintf(g_capRegLog, "  op %02X reg %04X = %08X\n", g_curOp, index, value);
        g_regs[index] = value;
        if (index >= REG_SCRATCH_REG0 && index < REG_SCRATCH_REG0 + 8)
        {
            uint32_t i = index - REG_SCRATCH_REG0;
            if ((1u << i) & g_regs[REG_SCRATCH_UMSK])
                W32(Phys(g_regs[REG_SCRATCH_ADDR] + i * 4), value);    // stored big-endian
        }
        else if (index == REG_COHER_STATUS_HOST)
        {
            g_regs[index] |= 0x80000000u;                              // pending until a wait polls it
        }
    }

    void Execute(uint32_t addr, uint32_t dwords, int depth);

    // ---- shader programs currently loaded (0 = vertex, 1 = pixel), copied out of memory
    std::vector<uint32_t> g_shader[2];
    uint64_t g_shaderHash[2] = {};

    // ---- renderer (Windows): created on the GPU thread once the game window exists
#ifdef _WIN32
    bool g_renderReady = false, g_renderFailed = false;
    uint8_t* PhysToHostImpl(uint32_t a) { return G2H(0xA0000000u + (a & 0x1FFFFFFFu)); }
    void RenderLog(const char* t) { Log("%s", t); }
    bool RenderAvailable()
    {
        if (g_renderReady || g_renderFailed) return g_renderReady;
        void* wnd = WindowHandle();
        if (!wnd) return false;
        render::PhysToHost = PhysToHostImpl;
        render::LogFn = RenderLog;
        g_renderReady = render::Init(wnd, 1280, 720);
        g_renderFailed = !g_renderReady;
        g_rendererActive = g_renderReady;
        return g_renderReady;
    }
#endif
    void LoadShader(uint32_t type, uint32_t guestAddr, uint32_t dwords)
    {
        if (type > 1) return;
        auto& v = g_shader[type];
        v.resize(dwords);
        for (uint32_t i = 0; i < dwords; i++) v[i] = R32(guestAddr + i * 4);
        uint64_t h = 1469598103934665603ull;
        for (uint32_t x : v) { h ^= x; h *= 1099511628211ull; }
        g_shaderHash[type] = h;
    }
    uint64_t Hash(const std::vector<uint32_t>& v)
    {
        uint64_t h = 1469598103934665603ull;
        for (uint32_t x : v) { h ^= x; h *= 1099511628211ull; }
        return h;
    }

    // ---- frame capture (NBASH_CAPTURE=first[,count]): registers per draw, shaders, memory
    struct Capture
    {
        uint64_t first = ~0ull, count = 1;
        FILE* draws = nullptr;
        std::string dir;
        uint32_t drawIndex = 0;
        bool active = false;
    } g_cap;

    void CaptureBeginFrame(uint64_t frame)
    {
        if (frame < g_cap.first || frame >= g_cap.first + g_cap.count) { g_cap.active = false; return; }
        g_cap.active = true;
        g_cap.drawIndex = 0;
        g_cap.dir = "capture/frame" + std::to_string(frame);
        std::error_code ec;
        std::filesystem::create_directories(g_cap.dir + "/shaders", ec);
        if (ec) Log("[capture] could not create %s: %s\n", g_cap.dir.c_str(), ec.message().c_str());
        g_cap.draws = fopen((g_cap.dir + "/draws.txt").c_str(), "w");
        g_capRegLog = fopen((g_cap.dir + "/fetchwrites.txt").c_str(), "w");
        Log("[capture] recording frame %llu into %s\n", (unsigned long long)frame, g_cap.dir.c_str());
    }
    void SaveShader(const std::vector<uint32_t>& v, uint64_t h)
    {
        std::string f = g_cap.dir + "/shaders/" + std::to_string(h) + ".bin";
        if (std::filesystem::exists(f)) return;
        FILE* o = fopen(f.c_str(), "wb");
        fwrite(v.data(), 4, v.size(), o);                // host-endian dwords
        fclose(o);
    }
    void CaptureDraw(uint32_t op, uint32_t initiator, uint32_t dmaBase, uint32_t dmaSize)
    {
        if (!g_cap.active) return;
        uint64_t vs = Hash(g_shader[0]), ps = Hash(g_shader[1]);
        SaveShader(g_shader[0], vs);
        SaveShader(g_shader[1], ps);
        char name[64];
        snprintf(name, sizeof(name), "/regs%04u.bin", g_cap.drawIndex);
        FILE* o = fopen((g_cap.dir + name).c_str(), "wb");
        fwrite(g_regs.data(), 4, g_regs.size(), o);
        fclose(o);
        if (g_capRegLog) fprintf(g_capRegLog, "DRAW %u vs=%llu\n", g_cap.drawIndex, (unsigned long long)vs);
        fprintf(g_cap.draws, "%u op=%02X init=%08X dma=%08X size=%08X vs=%llu ps=%llu\n", g_cap.drawIndex, op,
            initiator, dmaBase, dmaSize, (unsigned long long)vs, (unsigned long long)ps);
        // Per-draw snapshots of the memory this draw reads (index buffer + every vertex buffer):
        // the game rewrites these dynamic buffers during the frame, so the end-of-frame physmem
        // alone replays garbage. mem%04u.txt lists "addr bytes hash"; blobs/<hash>.bin holds data.
        snprintf(name, sizeof(name), "/mem%04u.txt", g_cap.drawIndex);
        if (FILE* ml = fopen((g_cap.dir + name).c_str(), "w"))
        {
            std::filesystem::create_directories(g_cap.dir + "/blobs");
            auto snap = [&](uint32_t addr, uint32_t bytes) {
                addr &= 0x1FFFFFFF;
                if (!bytes || bytes > (8u << 20) || uint64_t(addr) + bytes > 0x20000000ull) return;
                const uint8_t* p = G2H(0xA0000000u + addr);
                uint64_t h = 1469598103934665603ull;
                for (uint32_t i = 0; i < bytes; i++) { h ^= p[i]; h *= 1099511628211ull; }
                char bn[64]; snprintf(bn, sizeof bn, "/blobs/%016llx.bin", (unsigned long long)h);
                if (!std::filesystem::exists(g_cap.dir + bn))
                    if (FILE* bf = fopen((g_cap.dir + bn).c_str(), "wb")) { fwrite(p, 1, bytes, bf); fclose(bf); }
                fprintf(ml, "%08X %u %016llx\n", addr, bytes, (unsigned long long)h);
            };
            uint32_t count = initiator >> 16;
            if (dmaBase && ((initiator >> 6) & 3) == 0) snap(dmaBase, count * (((initiator >> 11) & 1) ? 4 : 2));
            for (uint32_t fc = 0; fc < 96; fc++)
            {
                uint32_t d0 = g_regs[0x4800 + fc * 2], d1 = g_regs[0x4800 + fc * 2 + 1];
                if ((d0 & 3) != 3) continue;
                snap(d0 & ~3u, ((d1 >> 2) & 0xFFFFFF) * 4);
            }
            // small textures too (the game rewrites some every frame: fades, colour tables)
            for (uint32_t tf = 0; tf < 32; tf++)
            {
                const uint32_t* t = &g_regs[0x4800 + tf * 6];
                if ((t[0] & 3) != 2) continue;
                uint32_t base = t[1] & 0xFFFFF000, dim = (t[5] >> 9) & 3;
                uint64_t bytes;
                if (dim == 2) bytes = uint64_t((t[2] & 0x7FF) + 1) * (((t[2] >> 11) & 0x7FF) + 1) * ((t[2] >> 22) + 1) * 16;
                else bytes = uint64_t((t[2] & 0x1FFF) + 1) * (((t[2] >> 13) & 0x1FFF) + 1) * 16;
                if (base && bytes <= (512u << 10)) snap(base, uint32_t(bytes));
            }
            fclose(ml);
        }
        g_cap.drawIndex++;
    }
    // ---------------------------------------------------------------- background game ("ghost" ballers), step 0: proof
    // (12 Dec 2026, user: extra ballers - not the ones to recruit / challenge - have a game in the background. The game world only
    //  holds six players, so the extra ones are DRAWN by us: the game skins every player on the graphics chip into a buffer of finished
    //  world-space points (20 bytes each: x y z as floats + 8 packed bytes) and then draws that buffer with vertex shader ..522780 /
    //  pixel shader ..755166, the buffer in vertex fetch slot 95. A second draw with another buffer of points is another baller.)
    //  Step 0, file "nbash_ghosttest": every such draw is repeated 3 m to the side - checks that a re-issued draw works.
    const uint64_t kGhostVs = 88257059172522780ull, kGhostPs = 10598609707274755166ull;
    // ================================================================ BACKGROUND GAME ("ghost" ballers), v322
    // (user 12 Dec 2026 09:36-10:01: extra ballers - not the story's recruits / challengers - play a game in the background; "code it in".)
    // The game world only holds six players, so the extra ballers are drawn by us, with the game's own machinery:
    //  * every player is skinned on the graphics card by one memory-export draw per body part (vertex shader kExportVs). The whole
    //    skeleton of that player sits in float constants c10..c221 (bone turns c10+, bone places c116+; c116 = the root, in world metres)
    //    and is the SAME for all his parts; the finished world-space points go to the address in c0 / c1;
    //  * the colour, shadow and depth draws of a part read those points through vertex fetch slot 95.
    // RECORD (file "nbash_ghostrec" holding seconds): every frame, each player's skeleton block is written to
    //    game\mods\theblock\ghostgame.bin (players kept apart by where they stand from frame to frame).
    // PLAY (that file present + a spot for this court in game\mods\theblock\ghost_<court>.txt, or "nbash_ghosttest"):
    //    after each live player's export draw, the same draw runs again for every ghost that wears his clothes, with a RECORDED
    //    skeleton and its output sent to a scratch area; his colour / shadow draws run again reading the scratch area, the points turned
    //    and moved onto the side court on the graphics card (XGhost). The recording loops.
    const uint64_t kExportVs = 5051358554607489202ull;
    constexpr int kBoneLo = 10, kBoneHi = 222, kBoneRegs = kBoneHi - kBoneLo;   // c10..c221
    struct GhostTrack { float x = 0, z = 0; bool seen = false; };
    struct GhostState
    {
        bool loaded = false, play = false, rec = false; uint64_t recUntil = 0, playStart = 0, lastSwap = ~0ull;
        std::vector<std::vector<std::vector<uint32_t>>> frames;   // [frame][track] -> kBoneRegs*4 dwords (empty = not seen)
        int tracks = 0; float pivotX = 0, pivotZ = 0;
        float spot[8] = {};                                       // ghost transform: offset xyz, marker, pivot x z, cos, sin
        // this frame, live
        std::vector<GhostTrack> live, livePrev; std::vector<int> liveOrder;   // live track per group of this frame
        std::map<uint64_t, int> groupOfBlock; int groupsThisFrame = 0;
        std::map<uint32_t, std::vector<std::pair<int, uint32_t>>> scratchOf;  // live export base -> (ghost, scratch base)
        uint32_t scratch = 0, scratchUsed = 0; static constexpr uint32_t kScratch = 24u << 20; uint32_t scratchPeak = 0, scratchMiss = 0;
        FILE* recFile = nullptr; int recFrames = 0; std::vector<GhostTrack> recPrev;
        std::vector<std::vector<uint32_t>> recThis;                // blocks of this frame (recording)
        // clothes from the store (jersey, shorts, sleeves ...) are skinned by a second export shader with their OWN small bone list
        // (28 bones picked out of the full skeleton); they come before the players' own export draws in a frame, so they wait here
        struct Acc { std::vector<uint32_t> regs, vs, ps; render::DrawCall dc; };
        std::vector<Acc> accQueue;
        std::vector<std::vector<uint32_t>> liveBlocks;            // this frame's full skeleton block per live group
        std::vector<int> ghostOfGroupRec;                          // (unused)
        // the ball (v324): its world matrix c4..c7 per recorded frame (empty = no ball that frame)
        std::vector<std::vector<uint32_t>> ballFrames; std::vector<uint32_t> recBall; std::vector<int8_t> recTeam;
    } g_gh;
    int g_ballLogFrames = 0;
    std::mutex g_ghSpotsMx; std::vector<std::array<float, 2>> g_ghSpots;   // ghosts' places this frame (court metres)
    float g_ghCourtD[2] = {}; bool g_ghCourtSet = false;   // background game: world = court + d (court file line "court")
    const uint64_t kExportAccVs = 15258508025455063281ull;
    constexpr int kAccBones = 28;
    float FBits(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
    std::string GhostFile() { return "game/mods/theblock/ghostgame.bin"; }
    std::string g_ghLoadedFile;
    // v326: the recording is kept compact - each bone register as a 16-bit number (turns x 32000, places x 500 = 2 mm), played at its
    // own rate (a tool-made file: 30 a second) with each shown frame blended between the two recorded ones around it.
    struct GhFrame { std::vector<std::vector<int16_t>> tr; std::vector<float> ball; };
    std::vector<GhFrame> g_ghf; int g_ghFps = 60; std::vector<int8_t> g_ghTeam;
    inline float GhScale(int i) { return (i / 4) < (116 - kBoneLo) ? 32000.0f : 500.0f; }
    std::vector<int16_t> GhPack(const float* b) { std::vector<int16_t> q(kBoneRegs * 4); for (int i = 0; i < kBoneRegs * 4; i++) q[i] = int16_t(std::clamp(std::lround(b[i] * GhScale(i)), -32767l, 32767l)); return q; }
    void GhostLoad(const std::string& file)
    {
        g_gh.loaded = true; g_gh.frames.clear(); g_gh.tracks = 0; g_gh.ballFrames.clear(); g_ghLoadedFile = file; g_ghf.clear(); g_ghTeam.clear(); g_ghFps = 60;
        FILE* f = fopen(file.c_str(), "rb"); if (!f) { Log("[ghost] no recording %s\n", file.c_str()); return; }
        uint32_t magic = 0, n = 0; fread(&magic, 4, 1, f);
        // GHS1 (players), GHS2 (+ ball), GHS4 (+ team per player, raw from the game), GHS3 (compact, made by tools/block/ghosttrim.py)
        if (magic != 0x31534847u && magic != 0x32534847u && magic != 0x33534847u && magic != 0x34534847u) { fclose(f); return; }
        int balls = 0; double sx = 0, sz = 0; int cnt = 0;
        std::vector<int> teamVote(32, 0);
        if (magic == 0x33534847u)
        {
            uint32_t fps = 30, tracks = 0, frames = 0; fread(&fps, 4, 1, f); fread(&tracks, 4, 1, f); fread(&frames, 4, 1, f);
            g_ghFps = int(std::clamp<uint32_t>(fps, 1, 60)); tracks = std::min<uint32_t>(tracks, 16); g_gh.tracks = int(tracks);
            g_ghTeam.resize(tracks); if (tracks) fread(g_ghTeam.data(), 1, tracks, f);
            g_ghf.reserve(frames);
            for (uint32_t fi = 0; fi < frames; fi++)
            {
                GhFrame fr; fr.tr.resize(tracks); uint16_t mask = 0; if (fread(&mask, 2, 1, f) != 1) break;
                bool ok = true;
                for (uint32_t k = 0; k < tracks && ok; k++) if (mask & (1u << k)) { fr.tr[k].resize(kBoneRegs * 4); ok = fread(fr.tr[k].data(), 2, kBoneRegs * 4, f) == size_t(kBoneRegs * 4);
                    if (ok) { sx += fr.tr[k][(116 - kBoneLo) * 4] / 500.0; sz += fr.tr[k][(116 - kBoneLo) * 4 + 2] / 500.0; cnt++; } }
                uint8_t hb = 0; if (!ok || fread(&hb, 1, 1, f) != 1) break;
                if (hb) { fr.ball.resize(16); if (fread(fr.ball.data(), 4, 16, f) != 16) break; balls++; }
                g_ghf.push_back(std::move(fr));
            }
        }
        else
        {
            const bool withBall = magic != 0x31534847u, withTeam = magic == 0x34534847u;
            std::vector<float> b(kBoneRegs * 4);
            while (fread(&n, 4, 1, f) == 1 && n <= 16)
            {
                GhFrame fr; bool ok = true;
                for (uint32_t k = 0; k < n && ok; k++)
                {
                    uint8_t t = 0; int8_t tm = -1; ok = fread(&t, 1, 1, f) == 1 && (!withTeam || fread(&tm, 1, 1, f) == 1) && fread(b.data(), 4, b.size(), f) == b.size();
                    if (!ok || t >= 16) break;
                    if (fr.tr.size() <= t) fr.tr.resize(t + 1);
                    fr.tr[t] = GhPack(b.data()); g_gh.tracks = std::max(g_gh.tracks, int(t) + 1);
                    if (tm >= 0) teamVote[t * 2 + (tm & 1)]++;
                    sx += b[(116 - kBoneLo) * 4]; sz += b[(116 - kBoneLo) * 4 + 2]; cnt++;
                }
                if (!ok) break;
                uint8_t hb = 0;
                if (withBall && fread(&hb, 1, 1, f) == 1 && hb) { fr.ball.resize(16); if (fread(fr.ball.data(), 4, 16, f) != 16) fr.ball.clear(); else balls++; }
                g_ghf.push_back(std::move(fr));
            }
            g_ghTeam.assign(g_gh.tracks, -1);
            for (int t = 0; t < g_gh.tracks && t < 16; t++) if (teamVote[t * 2] + teamVote[t * 2 + 1]) g_ghTeam[t] = teamVote[t * 2] >= teamVote[t * 2 + 1] ? 0 : 1;
        }
        for (auto& fr : g_ghf) fr.tr.resize(g_gh.tracks);
        fclose(f);
        if (cnt) { g_gh.pivotX = float(sx / cnt); g_gh.pivotZ = float(sz / cnt); }
        std::string teams; for (int8_t t : g_ghTeam) teams += t < 0 ? '?' : char('A' + t);
        Log("[ghost] %s: %zu frames at %d a second (%.0f s), %d ballers (teams %s), ball in %d frames, middle of the recorded court at world %.1f %.1f\n",
            file.c_str(), g_ghf.size(), g_ghFps, g_ghf.size() / double(g_ghFps), g_gh.tracks, teams.c_str(), balls, g_gh.pivotX, g_gh.pivotZ);
    }
    // where in the recording this frame is (in recorded frames, with the fraction between two of them)
    double GhPos(uint64_t sw) { if (g_ghf.empty()) return 0; double p = double(sw - g_gh.playStart) * g_ghFps / 60.0; return std::fmod(p, double(g_ghf.size())); }
    // one ghost's skeleton at that place, blended between the two recorded frames (turns: normalised blend, the shorter way round)
    bool GhBlock(int k, double pos, uint32_t* out)
    {
        size_t n = g_ghf.size(); if (!n) return false;
        size_t i0 = size_t(pos) % n, i1 = (i0 + 1) % n; float t = float(pos - std::floor(pos));
        const auto* A = size_t(k) < g_ghf[i0].tr.size() && !g_ghf[i0].tr[k].empty() ? &g_ghf[i0].tr[k] : nullptr;
        const auto* B = size_t(k) < g_ghf[i1].tr.size() && !g_ghf[i1].tr[k].empty() ? &g_ghf[i1].tr[k] : nullptr;
        if (!A && !B) return false; if (!A) { A = B; t = 0; } if (!B) { B = A; t = 0; }
        for (int r = 0; r < kBoneRegs; r++)
        {
            const int16_t* a = A->data() + r * 4; const int16_t* b = B->data() + r * 4; float v[4];
            if (r < 116 - kBoneLo)
            {
                float dot = 0; for (int c = 0; c < 4; c++) dot += float(a[c]) * float(b[c]);
                float sg = dot < 0 ? -1.0f : 1.0f, l = 0;
                for (int c = 0; c < 4; c++) { v[c] = (a[c] + (sg * b[c] - a[c]) * t) / 32000.0f; l += v[c] * v[c]; }
                l = l > 1e-8f ? 1.0f / std::sqrt(l) : 1.0f; for (float& x : v) x *= l;
            }
            else for (int c = 0; c < 4; c++) v[c] = (a[c] + (b[c] - a[c]) * t) / 500.0f;
            memcpy(out + r * 4, v, 16);
        }
        return true;
    }
    bool GhBall(double pos, uint32_t* out16)
    {
        size_t n = g_ghf.size(); if (!n) return false;
        size_t i0 = size_t(pos) % n, i1 = (i0 + 1) % n; float t = float(pos - std::floor(pos));
        const auto& A = g_ghf[i0].ball; const auto& B = g_ghf[i1].ball;
        if (A.size() != 16 && B.size() != 16) return false;
        const auto& a = A.size() == 16 ? A : B; const auto& b = B.size() == 16 ? B : A;
        for (int i = 0; i < 16; i++) { float v = a[i] + (b[i] - a[i]) * t; memcpy(out16 + i, &v, 4); }
        return true;
    }
    // nearest-place tracking: which of last frame's players is this one (-1 = new)
    int GhostMatch(std::vector<GhostTrack>& prev, std::vector<bool>& used, float x, float z)
    {
        int best = -1; float bd = 1.5f;
        for (size_t i = 0; i < prev.size(); i++) if (prev[i].seen && !used[i]) { float d = std::hypot(prev[i].x - x, prev[i].z - z); if (d < bd) { bd = d; best = int(i); } }
        return best;
    }
    void GhostNewFrame(uint64_t sw);   // (below)
    void GhostFrameStart()
    {
        uint64_t sw = g_swaps.load(); if (sw == g_gh.lastSwap) return; g_gh.lastSwap = sw;
        if (g_ballLogFrames > 0) g_ballLogFrames--;
        if (sw % 30 == 0) { std::error_code e; if (std::filesystem::exists("nbash_balllog", e)) { std::filesystem::rename("nbash_balllog", "capture/balllog.done", e); g_ballLogFrames = 3; Log("[ghostball] logging the ball shader's draws for 3 frames\n"); } }
        if (sw % 30 == 0)
        {   // switches
            static bool recWas = false; bool rec = std::filesystem::exists("nbash_ghostrec");
            if (rec && !recWas && !g_gh.rec)
            {
                float secs = 30; if (FILE* f = fopen("nbash_ghostrec", "r")) { fscanf(f, "%f", &secs); fclose(f); }
                std::filesystem::create_directories("game/mods/theblock");
                g_gh.recFile = fopen(GhostFile().c_str(), "wb");
                if (g_gh.recFile) { uint32_t m = 0x34534847u; fwrite(&m, 4, 1, g_gh.recFile); g_gh.rec = true; g_gh.recFrames = 0; g_gh.recPrev.clear(); g_gh.recUntil = sw + uint64_t(secs * 60); Log("[ghost] recording the players for %.0f s into %s\n", secs, GhostFile().c_str()); }
            }
            recWas = rec;
            float t[3] = {}; bool test = false, piv = false; float pv[2] = {}; std::string file = GhostFile();
            if (FILE* f = fopen("nbash_ghosttest", "r")) { test = fscanf(f, "%f %f %f", &t[0], &t[1], &t[2]) >= 2; fclose(f); }
            if (!test)
            {   // v324: the court's own background game - game\mods\theblock\ghost_<court folder>.txt, in free roam only:
                //   spot <x> <z> <degrees>   where (world) the middle of the recorded court goes, and how far it is turned
                //   pivot <x> <z>            the middle of the recorded court (default: the average place of the recorded players)
                //   file <name>              the recording in game\mods\theblock (default ghostgame.bin)
                static std::string cfgFor; static bool cfgOk = false; static float cs[3], cp[2]; static bool cpv = false; static std::string cfile;
                std::string venue = NbashVenueName();
                if (venue != cfgFor)
                {
                    cfgFor = venue; cfgOk = false; cpv = false; cfile = GhostFile(); g_ghCourtSet = false; g_ghCourtD[0] = g_ghCourtD[1] = 0;
                    if (FILE* f = fopen(("game/mods/theblock/ghost_" + venue + ".txt").c_str(), "r"))
                    {
                        char ln[512];
                        while (fgets(ln, sizeof ln, f))
                        {
                            char nm[256];
                            if (sscanf(ln, " spot %f %f %f", &cs[0], &cs[1], &cs[2]) == 3) cfgOk = true;
                            else if (sscanf(ln, " pivot %f %f", &cp[0], &cp[1]) == 2) cpv = true;
                            else if (sscanf(ln, " file %255s", nm) == 1) cfile = std::string("game/mods/theblock/") + nm;
                            else if (sscanf(ln, " court %f %f", &g_ghCourtD[0], &g_ghCourtD[1]) == 2) g_ghCourtSet = true;
                        }
                        fclose(f);
                        Log("[ghost] court %s: background game %s\n", venue.c_str(), cfgOk ? "set up" : "file has no spot line");
                    }
                }
                if (cfgOk && NbashRoamActive() && !NbashRoamLoading()) { test = true; memcpy(t, cs, sizeof t); piv = cpv; memcpy(pv, cp, sizeof pv); file = cfile; }
            }
            bool want = test && !g_gh.rec;
            if (want && (!g_gh.loaded || g_ghLoadedFile != file)) GhostLoad(file);
            if (want && g_ghf.empty()) want = false;
            if (want)
            {   // spot: world x z where the middle of the recorded court goes, turned t[2] degrees
                float px = piv ? pv[0] : g_gh.pivotX, pz = piv ? pv[1] : g_gh.pivotZ;
                float c = cosf(t[2] * 0.0174533f), sn = sinf(t[2] * 0.0174533f);
                float g[8] = { t[0] - px, 0, t[1] - pz, 96, px, pz, c, sn }; memcpy(g_gh.spot, g, sizeof g);
            }
            if (want && !g_gh.play) { g_gh.playStart = sw; Log("[ghost] background game on: %d ballers at world %.1f %.1f\n", g_gh.tracks, t[0], t[1]); }
            if (want != g_gh.play) { void GhostForgetDonors(); GhostForgetDonors(); }   // (copies point into the court's memory: never kept past a load)
            if (!want && g_gh.play) Log("[ghost] background game off\n");
            g_gh.play = want;
        }
        // recording: close last frame
        if (g_gh.rec && g_gh.recFile)
        {
            uint32_t n = 0; for (auto& b : g_gh.recThis) if (!b.empty()) n++;
            if (n) { fwrite(&n, 4, 1, g_gh.recFile); for (size_t t = 0; t < g_gh.recThis.size(); t++) if (!g_gh.recThis[t].empty()) { uint8_t tt = uint8_t(t); int8_t tm = t < g_gh.recTeam.size() ? g_gh.recTeam[t] : -1; fwrite(&tt, 1, 1, g_gh.recFile); fwrite(&tm, 1, 1, g_gh.recFile); fwrite(g_gh.recThis[t].data(), 4, g_gh.recThis[t].size(), g_gh.recFile); }
                uint8_t hb = g_gh.recBall.size() == 16; fwrite(&hb, 1, 1, g_gh.recFile); if (hb) fwrite(g_gh.recBall.data(), 4, 16, g_gh.recFile); g_gh.recFrames++; }
            if (sw >= g_gh.recUntil) { fclose(g_gh.recFile); g_gh.recFile = nullptr; g_gh.rec = false; g_gh.loaded = false; Log("[ghost] recording done: %d frames\n", g_gh.recFrames); }
        }
        g_gh.recThis.clear(); g_gh.recBall.clear(); g_gh.recTeam.clear();
        g_gh.livePrev = g_gh.live; g_gh.live.clear(); g_gh.groupOfBlock.clear(); g_gh.groupsThisFrame = 0; g_gh.liveOrder.clear();
        g_gh.scratchPeak = std::max(g_gh.scratchPeak, g_gh.scratchUsed);
        if (g_gh.play && sw % 600 == 0) { Log("[ghost] scratch use peak %.1f MB of %u MB, %u player parts skipped (no room)\n", g_gh.scratchPeak / 1048576.0, GhostState::kScratch >> 20, g_gh.scratchMiss); g_gh.scratchPeak = 0; g_gh.scratchMiss = 0; }
        g_gh.scratchOf.clear(); g_gh.scratchUsed = 0; g_gh.accQueue.clear(); g_gh.liveBlocks.clear();
        GhostNewFrame(sw);
    }
    // ---- v324: DONOR CACHE. The game neither skins nor draws a player who is off screen, so the ghosts cannot just follow a live
    // player's draws (on the home court's side court they were never drawn: the live players were all on the main court, out of view).
    // Every ~2 s, each live player's draws (export draws + the colour / shadow / depth draws that read his points) are copied whole:
    // register file + shader code. Each frame the ghosts are drawn from those copies: the export draws run with a recorded skeleton at
    // frame start; the others run when a live draw of the same shader in the same pass comes by, taking that draw's camera and pass state.
    struct GhDraw { std::vector<uint32_t> regs, vs, ps; uint64_t vsH = 0, psH = 0; uint32_t init = 0, dmaB = 0, dmaS = 0; int part = 0, slot = 0; uint64_t pass = 0; float hy = -9; };
    struct GhDonor { int head = -1, nhead = -1; std::vector<int> heads; std::vector<GhDraw> exports, draws, nexp, ndraws; uint64_t built = 0, buildSwap = ~0ull, seen = 0; bool building = false, you = false; float x = 0, z = 0; };
    std::vector<GhDonor> g_donors;
    std::map<uint32_t, int> g_donorOfBase;                      // live export base -> donor (kept across frames)
    std::map<uint32_t, std::pair<int, int>> g_liveBase;         // this frame: live export base -> (donor, part in the copy being built)
    std::map<int, int> g_grpDonor;                              // this frame: live group -> donor
    std::vector<std::vector<uint32_t>> g_ghostPart;             // this frame: [ghost][part] -> scratch base of its exported points
    std::vector<int> g_ghostDonor;                              // this frame: ghost -> donor
    std::vector<std::vector<std::array<uint32_t, 3>>> g_ghostSrc;  // this frame: ghost -> (donor, part, scratch) of every part he is drawn with
    constexpr uint64_t kPlayerVs = 4029038485926556765ull;   // the players' body shader (reads their skinned points)
    std::set<uint64_t> g_passLivePrev, g_passLive;      // passes with a live player draw: last frame / this frame
    int g_vpCheck = 0, g_vpSame = 0, g_ballTriggers = 0;
    std::map<uint64_t, std::array<uint32_t, 16>> g_ballVP;   // this frame: pass -> the ball's camera
    std::set<uint64_t> g_passDone;                              // this frame: (pass, shader) already drawn for the ghosts
    int g_ghostDraws = 0, g_ghostDrawsMissed = 0;
    uint64_t PassKey(const uint32_t* r) { uint64_t k = 1469598103934665603ull; for (uint32_t i : { 0x2000u, 0x2001u, 0x2002u, 0x2003u }) { k ^= r[i]; k *= 1099511628211ull; } return k; }
    GhDraw GhCopy(const render::DrawCall& dc)
    {
        GhDraw d; d.regs.assign(g_regs.begin(), g_regs.end()); d.vs = *dc.vs; d.ps = *dc.ps; d.vsH = dc.vsHash; d.psH = dc.psHash;
        d.init = dc.initiator; d.dmaB = dc.dmaBase; d.dmaS = dc.dmaSize; d.pass = PassKey(g_regs.data()); return d;
    }
    render::DrawCall GhCall(const GhDraw& d, const std::vector<uint32_t>& regs) { return render::DrawCall{ regs.data(), &d.vs, &d.ps, d.vsH, d.psH, d.init, d.dmaB, d.dmaS }; }
    void GhostForgetDonors() { { std::lock_guard lk(g_ghSpotsMx); g_ghSpots.clear(); } g_ghostSrc.clear(); g_donors.clear(); g_donorOfBase.clear(); g_liveBase.clear(); g_grpDonor.clear(); g_ghostPart.clear(); g_ghostDonor.clear(); }
    // a live export draw: which donor, and (every ~2 s) copy it
    void GhostCacheExport(const render::DrawCall& live, int grp, bool firstOfGroup)
    {
        if (!g_gh.play) return;
        const uint32_t* C = &g_regs[0x4000];
        uint32_t base = (C[0] & 0x3FFFFFFFu) << 2;
        int d;
        auto gd = g_grpDonor.find(grp);
        if (gd != g_grpDonor.end()) d = gd->second;
        else
        {
            auto ob = g_donorOfBase.find(base);
            if (ob != g_donorOfBase.end()) d = ob->second;
            else
            {   // a new output address: the same player if one stood right here a moment ago (the game alternates two buffers per player)
                d = -1; float rx = FBits(C[116 * 4]), rz = FBits(C[116 * 4 + 2]);
                for (size_t i = 0; i < g_donors.size() && d < 0; i++) if (g_gh.lastSwap - g_donors[i].seen <= 3 && std::hypot(g_donors[i].x - rx, g_donors[i].z - rz) < 0.4f) d = int(i);
                for (auto& [gk, gv] : g_grpDonor) if (gv == d && gk != grp) d = -1;   // (not one already taken this frame by another player)
                if (d < 0) { d = int(g_donors.size()); g_donors.emplace_back(); if (g_donors.size() > 24) { g_donors.pop_back(); return; } }
            }
            g_grpDonor[grp] = d;
        }
        g_donorOfBase[base] = d;
        GhDonor& D = g_donors[d];
        D.x = FBits(C[116 * 4]); D.z = FBits(C[116 * 4 + 2]); D.seen = g_gh.lastSwap;
        if (!D.you && !D.building && (D.built == 0 || g_gh.lastSwap - D.built > 120)) { D.building = true; D.buildSwap = g_gh.lastSwap; D.nexp.clear(); D.ndraws.clear(); }
        if (!D.building || D.buildSwap != g_gh.lastSwap) return;
        (void)firstOfGroup;
        g_liveBase[base] = { d, int(D.nexp.size()) };
        D.nexp.push_back(GhCopy(live)); D.nexp.back().part = int(D.nexp.size()) - 1;
        {   // v327: how high this part's points sit above his hips (read back once per copy) - the highest part is his head
            uint32_t cnt = C[3] & 0x7FFFFF; std::vector<uint32_t> pts;
            if (cnt >= 15 && render::ReadExported(base, cnt * 4, pts) && pts.size() >= 15)
            {
                float ry = FBits(C[116 * 4 + 1]), rx = FBits(C[116 * 4]); double sy[2] = {}, dx[2] = {}; int n = 0;
                for (size_t i = 0; i + 4 < pts.size(); i += 5, n++)
                    for (int e = 0; e < 2; e++) { uint32_t vx = e ? __builtin_bswap32(pts[i]) : pts[i], vy = e ? __builtin_bswap32(pts[i + 1]) : pts[i + 1]; float x = FBits(vx), y = FBits(vy);
                        if (std::isfinite(x) && std::isfinite(y)) { sy[e] += y; dx[e] += std::fabs(x - rx); } else dx[e] += 1e6; }
                int e = dx[1] < dx[0] ? 1 : 0;     // (the byte order that puts the points round his hips)
                if (n) D.nexp.back().hy = float(sy[e] / n) - ry;
            }
        }
    }
    // start of a frame: finish last frame's copies; pick a donor for each ghost; run the ghosts' export draws (recorded skeletons)
    void GhostNewFrame(uint64_t sw)
    {
        for (auto& D : g_donors) if (D.building && D.buildSwap != sw)
        {
            D.building = false;
            if (!D.nexp.empty() && !D.ndraws.empty() && D.ndraws.size() * 5 >= D.draws.size() * 4)
            {
                D.exports.swap(D.nexp); D.draws.swap(D.ndraws); D.built = D.buildSwap;
                D.head = -1; float best = 0.45f; for (auto& E : D.exports) if (E.hy > best) { best = E.hy; D.head = E.part; }
                D.heads.clear(); if (D.head >= 0) for (auto& E : D.exports) if (E.hy >= best - 0.12f) D.heads.push_back(E.part);   // head, hair, eyes ...: all within 12 cm of the top
                { static int n = 0; if (n++ < 12) { std::string t; char b[32]; for (auto& E : D.exports) { snprintf(b, sizeof b, " %.2f", E.hy); t += b; } Log("[ghost] copied a live player: %zu parts, heights above his hips%s - head = part %d\n", D.exports.size(), t.c_str(), D.head); } }
            }
            D.nexp.clear(); D.ndraws.clear();
        }
        for (size_t k = 0; k < g_ghostDonor.size(); k++) if (g_ghostDonor[k] >= 0 && size_t(g_ghostDonor[k]) < g_donors.size())
            for (auto& G : g_donors[g_ghostDonor[k]].draws) if (!g_passDone.count(G.pass ^ (G.vsH * 0x9E3779B97F4A7C15ull))) g_ghostDrawsMissed++;
        g_liveBase.clear(); g_grpDonor.clear(); g_passDone.clear(); g_passLivePrev.swap(g_passLive); g_passLive.clear(); g_ballVP.clear();
        if (sw % 600 == 0 && g_gh.play) { Log("[ghost] camera check: ball camera = player camera in %d of %d passes; %d ghost draws made from the ball's camera (no live player in view)\n", g_vpSame, g_vpCheck, g_ballTriggers); g_vpSame = g_vpCheck = g_ballTriggers = 0; }
        if (sw % 600 == 0 && g_gh.play) { int n = 0; for (auto& D : g_donors) if (!D.draws.empty()) n++; Log("[ghost] %d live players copied for the ghosts; last 10 s: %d ghost draws, %d copied draws with no live draw of their shader in their pass\n", n, g_ghostDraws, g_ghostDrawsMissed); g_ghostDraws = g_ghostDrawsMissed = 0; }
        g_ghostPart.assign(g_gh.tracks, {}); g_ghostDonor.assign(g_gh.tracks, -1); g_ghostSrc.assign(g_gh.tracks, {});
        if (!g_gh.play || g_ghf.empty()) return;
        // whose looks the ghosts wear: the live players copied - never YOU (court file line "court <dx> <dz>": world = court + d)
        float ux = 0, uz = 0; NbashBlockUserPos(ux, uz); ux += g_ghCourtD[0]; uz += g_ghCourtD[1];
        if (sw % 600 == 300) { std::string t; char b[64]; for (auto& D : g_donors) { snprintf(b, sizeof b, " (%.1f %.1f%s)", D.x, D.z, D.you ? " you" : D.draws.empty() ? " -" : ""); t += b; } Log("[ghost] you at world %.1f %.1f (court set %d); live players copied:%s\n", ux, uz, int(g_ghCourtSet), t.c_str()); }
        std::vector<int> ready;
        for (size_t i = 0; i < g_donors.size(); i++)
        {
            auto& D = g_donors[i]; if (D.draws.empty() || D.exports.empty()) continue;
            if (g_ghCourtSet && sw - D.seen < 600 && std::hypot(D.x - ux, D.z - uz) < 1.0f) { D.draws.clear(); D.exports.clear(); D.you = true; Log("[ghost] live player at world %.1f %.1f is you - not a look for the ghosts\n", D.x, D.z); continue; }
            ready.push_back(int(i));
        }
        if (ready.empty()) return;
        if (!g_gh.scratch) g_gh.scratch = AllocPhysical(GhostState::kScratch);
        // this frame's skeletons (blended between recorded frames)
        static std::vector<std::vector<uint32_t>> fr; fr.assign(g_gh.tracks, {});
        { double pos = GhPos(sw); for (int k = 0; k < g_gh.tracks; k++) { fr[k].resize(kBoneRegs * 4); if (!GhBlock(k, pos, fr[k].data())) fr[k].clear(); } }
        {   // where the ghosts stand this frame, court metres (drivecam.cpp keeps you from walking through them)
            std::vector<std::array<float, 2>> at; const float* g = g_gh.spot;
            if (g_ghCourtSet) for (int k = 0; k < g_gh.tracks; k++) if (size_t(k) < fr.size() && !fr[k].empty())
            {
                float x = FBits(fr[k][(116 - kBoneLo) * 4]) - g[4], z = FBits(fr[k][(116 - kBoneLo) * 4 + 2]) - g[5];
                at.push_back({ x * g[6] - z * g[7] + g[4] + g[0] - g_ghCourtD[0], x * g[7] + z * g[6] + g[5] + g[2] - g_ghCourtD[1] });
            }
            std::lock_guard lk(g_ghSpotsMx); g_ghSpots.swap(at);
        }
        for (int k = 0; k < g_gh.tracks; k++)
        {
            if (size_t(k) >= fr.size() || fr[k].empty()) continue;
            // (v326: the n-th player of each team gets the n-th look - with fewer looks than ballers, the same look is on the OTHER team,
            //  never twice on one side; ballers with no team known just go in turn)
            int slot = k;
            if (size_t(k) < g_ghTeam.size() && g_ghTeam[k] >= 0) { int nth = 0; for (int j = 0; j < k; j++) if (size_t(j) < g_ghTeam.size() && g_ghTeam[j] == g_ghTeam[k]) nth++; slot = nth + (g_ghTeam[k] ? int(ready.size() + 1) / 2 : 0); }
            int d = ready[size_t(slot) % ready.size()]; g_ghostDonor[k] = d;
            // v327 (user: varied faces on the court players): his head comes from another live player than his body and clothes -
            // with three looks that is six different ballers
            int hd = -1;
            if (ready.size() >= 2 && g_donors[d].head >= 0)
                for (size_t o = 1 + size_t(k % 2); o < ready.size() + 2 && hd < 0; o++) { int c = ready[(size_t(slot) + o) % ready.size()]; if (c != d && g_donors[c].head >= 0) hd = c; }
            auto& parts = g_ghostPart[k];
            auto skin = [&](GhDraw& E) -> uint32_t
            {
                const uint32_t* C = &E.regs[0x4000];
                uint32_t cnt = C[3] & 0x7FFFFF, fmt = (C[2] >> 8) & 63;
                uint32_t es = (fmt == 37 || fmt == 26 || fmt == 32) ? 8 : fmt == 38 ? 16 : fmt == 2 ? 1 : (fmt == 10 || fmt == 24 || fmt == 30) ? 2 : 4;
                uint32_t need = (cnt * es + 255) & ~255u;
                if (g_gh.scratchUsed + need > GhostState::kScratch) { g_gh.scratchMiss++; return 0; }
                uint32_t sc = (g_gh.scratch & 0x1FFFFFFF) + g_gh.scratchUsed; g_gh.scratchUsed += need;
                memcpy(&E.regs[0x4000 + kBoneLo * 4], fr[k].data(), size_t(kBoneRegs) * 16);
                E.regs[0x4000 + 0] = (E.regs[0x4000 + 0] & 0xC0000000u) | (sc >> 2); E.regs[0x4000 + 4] = (E.regs[0x4000 + 4] & 0xC0000000u) | (sc >> 2);
                render::SetGhost(nullptr); render::Draw(GhCall(E, E.regs));
                return sc;
            };
            for (auto& E : g_donors[d].exports)
            {
                if (hd >= 0 && std::find(g_donors[d].heads.begin(), g_donors[d].heads.end(), E.part) != g_donors[d].heads.end()) { parts.push_back(0); continue; }
                uint32_t sc = skin(E); parts.push_back(sc); if (sc) g_ghostSrc[k].push_back({ uint32_t(d), uint32_t(E.part), sc });
            }
            if (hd >= 0) { auto& H = g_donors[hd]; for (auto& E : H.exports) if (std::find(H.heads.begin(), H.heads.end(), E.part) != H.heads.end()) { uint32_t sc = skin(E); if (sc) g_ghostSrc[k].push_back({ uint32_t(hd), uint32_t(E.part), sc }); } }
        }
        { static int n = 0; if (n++ < 2) Log("[ghost] frame start: ghosts skinned from %zu copied live players\n", ready.size()); }
    }
    // a live player's export draw has just run: track him; record him; run it again for his ghosts
    void GhostAfterExport(const render::DrawCall& live)
    {
        if (!g_gh.rec && !g_gh.play) return;
        const uint32_t* C = &g_regs[0x4000];
        uint64_t key = 1469598103934665603ull; for (int i = 0; i < 8; i++) { key ^= C[(kBoneLo) * 4 + i]; key *= 1099511628211ull; } for (int i = 0; i < 4; i++) { key ^= C[116 * 4 + i]; key *= 1099511628211ull; }
        float rx = FBits(C[116 * 4]), rz = FBits(C[116 * 4 + 2]);
        int grp; auto it = g_gh.groupOfBlock.find(key);
        if (it == g_gh.groupOfBlock.end()) { grp = g_gh.groupsThisFrame++; g_gh.groupOfBlock[key] = grp; g_gh.live.push_back({ rx, rz, true }); g_gh.liveBlocks.emplace_back(C + kBoneLo * 4, C + kBoneHi * 4); }
        else grp = it->second;
        // recording: one block per player per frame, kept apart by place
        if (g_gh.rec && it == g_gh.groupOfBlock.end())
        {
            static std::vector<bool> used; used.assign(g_gh.recPrev.size(), false);
            int t = GhostMatch(g_gh.recPrev, used, rx, rz);
            if (t < 0) { t = int(g_gh.recPrev.size()); g_gh.recPrev.push_back({ rx, rz, true }); }
            g_gh.recPrev[t] = { rx, rz, true };
            if (g_gh.recThis.size() <= size_t(t)) g_gh.recThis.resize(t + 1);
            if (g_gh.recThis[t].empty() && t < 12)
            {
                g_gh.recThis[t].assign(C + kBoneLo * 4, C + kBoneHi * 4);
                if (g_gh.recTeam.size() <= size_t(t)) g_gh.recTeam.resize(t + 1, -1);
                float d = 0; g_gh.recTeam[t] = int8_t(NbashPlayerTeamNear(rx, rz, &d));
                { static int nl = 0; if (nl++ < 12) Log("[ghost] recording: player at world %.2f %.2f is on team %d (game's player %.2f m away)\n", rx, rz, (int)g_gh.recTeam[t], d); }
            }
        }
        GhostCacheExport(live, grp, it == g_gh.groupOfBlock.end());
    }
    void GhostQueueAcc(const render::DrawCall& live)
    {
        if (!g_gh.play || g_gh.accQueue.size() >= 64) return;
        g_gh.accQueue.push_back({ g_regs, *live.vs, *live.ps, live });
    }
    // after the players' own export draws: work out, for each queued piece of clothing, whose it is and which of his bones its 28 are,
    // then skin it again for that player's ghosts from their recorded skeletons
    void GhostRunAcc()
    {
        if (g_gh.accQueue.empty()) return;
        auto queue = std::move(g_gh.accQueue); g_gh.accQueue.clear();
        if (!g_gh.play || g_gh.frames.empty() || g_gh.liveBlocks.empty()) return;
        int nLive = std::max<int>(1, int(g_gh.livePrev.size()));
        size_t fi = size_t((g_gh.lastSwap - g_gh.playStart) % g_gh.frames.size());
        const auto& fr = g_gh.frames[fi];
        const int qOff = 0, tOff = (116 - kBoneLo) * 4;          // in a full block: turn of bone b at b*4, place at tOff + b*4
        static std::vector<uint32_t> saved;
        for (auto& a : queue)
        {
            const uint32_t* C = &a.regs[0x4000];
            // owner + bone map: each of the piece's bones is the full-skeleton bone with the same place (and turn)
            int owner = -1; int map[kAccBones]; int matched = 0;
            for (size_t gi = 0; gi < g_gh.liveBlocks.size() && owner < 0; gi++)
            {
                const auto& B = g_gh.liveBlocks[gi]; int m = 0;
                for (int b = 0; b < kAccBones; b++)
                {
                    map[b] = -1;
                    const uint32_t* pq = C + (10 + b) * 4; const uint32_t* pt = C + (38 + b) * 4;
                    if (!pq[0] && !pq[1] && !pq[2] && !pq[3] && !pt[0] && !pt[1] && !pt[2]) continue;   // unused slot
                    for (int j = 0; j < 106; j++) if (!memcmp(&B[tOff + j * 4], pt, 12) && !memcmp(&B[qOff + j * 4], pq, 16)) { map[b] = j; m++; break; }
                }
                int used = 0; for (int b = 0; b < kAccBones; b++) { const uint32_t* pt = C + (38 + b) * 4; const uint32_t* pq = C + (10 + b) * 4; if (pq[0] || pq[1] || pq[2] || pq[3] || pt[0] || pt[1] || pt[2]) used++; }
                if (used && m >= used - 1) { owner = int(gi); matched = m; }
            }
            if (owner < 0) { static int n = 0; if (n++ < 6) Log("[ghost] a piece of clothing matched nobody's skeleton\n"); continue; }
            uint32_t base = (C[0] & 0x3FFFFFFFu) << 2, cnt = C[3] & 0x7FFFFF;
            for (int k = 0; k < g_gh.tracks; k++)
            {
                if (k % nLive != owner % nLive) continue;
                if (size_t(k) >= fr.size() || fr[k].empty()) continue;
                uint32_t need = (cnt * 32 + 255) & ~255u; if (g_gh.scratchUsed + need > GhostState::kScratch) break;
                uint32_t sc = (g_gh.scratch & 0x1FFFFFFF) + g_gh.scratchUsed; g_gh.scratchUsed += need;
                saved = a.regs;
                const auto& R = fr[k];
                for (int b = 0; b < kAccBones; b++) if (map[b] >= 0)
                {
                    memcpy(&saved[0x4000 + (10 + b) * 4], &R[qOff + map[b] * 4], 16);
                    memcpy(&saved[0x4000 + (38 + b) * 4], &R[tOff + map[b] * 4], 16);
                }
                saved[0x4000 + 0] = (C[0] & 0xC0000000u) | (sc >> 2); saved[0x4000 + 4] = (C[4] & 0xC0000000u) | (sc >> 2);
                render::DrawCall dc = a.dc; dc.regs = saved.data(); dc.vs = &a.vs; dc.ps = &a.ps;
                render::SetGhost(nullptr); render::Draw(dc);
                g_gh.scratchOf[base].push_back({ k, sc });
            }
            { static int n = 0; if (n++ < 4) Log("[ghost] clothing piece -> live player %d (%d bones matched)\n", owner, matched); }
        }
    }
    // a colour / shadow / depth draw of a player part: draw it again for each ghost, reading that ghost's scratch points
    void GhostAfterDraw(const render::DrawCall& live)
    {
        if (!g_gh.play || g_liveBase.empty() && g_donors.empty()) return;
        // does this draw read a live player's exported points?
        int slot = -1; int donor = -1, part = -1;
        for (int fc = 95; fc >= 64; fc--)
        {
            uint32_t v = g_regs[0x4800 + fc * 2]; if ((v & 3) != 3) continue;
            uint32_t a = v & 0x1FFFFFFC;
            auto it = g_liveBase.find(a); if (it != g_liveBase.end()) { slot = fc; donor = it->second.first; part = it->second.second; break; }
            if (g_donorOfBase.count(a)) { slot = fc; break; }
        }
        if (slot < 0) return;
        // copy it (when this player's copy is being made this frame)
        if (donor >= 0 && g_donors[donor].building && g_donors[donor].buildSwap == g_gh.lastSwap)
        {
            g_donors[donor].ndraws.push_back(GhCopy(live)); auto& c = g_donors[donor].ndraws.back(); c.slot = slot; c.part = part;
        }
        // first live draw of this shader in this pass: the ghosts' copies of it, with this draw's camera and pass state
        uint64_t pass = PassKey(g_regs.data()), key = pass ^ (live.vsHash * 0x9E3779B97F4A7C15ull);
        g_passLive.insert(pass);
        if (live.vsHash == kPlayerVs) { auto bv = g_ballVP.find(pass); if (bv != g_ballVP.end()) { g_vpCheck++; if (!memcmp(bv->second.data(), &g_regs[0x4000 + 16], 64)) g_vpSame++; } }
        if (!g_passDone.insert(key).second || g_ghostPart.empty()) return;
        static const uint32_t kPassRegs[] = { 0x2000, 0x2001, 0x2002, 0x2003, 0x2004, 0x2005, 0x200E, 0x200F, 0x2080, 0x2081, 0x2082,
                                              0x210F, 0x2110, 0x2111, 0x2112, 0x2113, 0x2114, 0x2206 };
        for (int k = 0; k < int(g_ghostSrc.size()); k++)
          for (auto& src : g_ghostSrc[k])
            for (auto& G : g_donors[src[0]].draws)
            {
                if (G.pass != pass || G.vsH != live.vsHash || uint32_t(G.part) != src[1]) continue;
                // (patched in place: the same registers are overwritten for every ghost)
                auto& R = G.regs;
                for (uint32_t r : kPassRegs) R[r] = g_regs[r];
                memcpy(&R[0x4000], &g_regs[0x4000], 8 * 16);                          // camera: c0..c7
                memcpy(&R[0x4000 + 236 * 4], &g_regs[0x4000 + 236 * 4], 20 * 16);    // and c236..c255
                R[0x4800 + G.slot * 2] = (R[0x4800 + G.slot * 2] & 0xE0000003u) | (src[2] & 0x1FFFFFFC);
                float g[8]; memcpy(g, g_gh.spot, sizeof g); g[3] = float(G.slot + 1);
                render::SetGhost(g); render::Draw(GhCall(G, R)); render::SetGhost(nullptr);
                g_ghostDraws++;
            }
    }
    // ---- the ball (v324): drawn by vertex shader kBallVs with its world place in c4..c7 (c4..c6 turn/size, c7 place; world = x*c4 + y*c5 + z*c6 + c7)
    const uint64_t kBallVs = 5114267766574435460ull;
    // v326: the ball is drawn in every pass every frame (hidden: NaN matrix) wherever the camera looks, and its c0..c3 are that pass's
    // camera (clip = world x c0 + y c1 + z c2 + c3 - the same as the players' c4..c7). When no live player was drawn in a pass last frame
    // (the camera turned away from everyone), the ghosts' copies of the body shader are drawn here with the ball's camera instead.
    void GhostBallPass()
    {
        uint64_t pass = PassKey(g_regs.data());
        std::array<uint32_t, 16> vp; memcpy(vp.data(), &g_regs[0x4000], 64); g_ballVP[pass] = vp;
        if (!g_gh.play || g_ghostPart.empty() || g_passLivePrev.count(pass)) return;
        uint64_t key = pass ^ (kPlayerVs * 0x9E3779B97F4A7C15ull);
        if (!g_passDone.insert(key).second) return;
        static const uint32_t kPassRegs[] = { 0x2000, 0x2001, 0x2002, 0x2003, 0x2004, 0x2005, 0x200E, 0x200F, 0x2080, 0x2081, 0x2082,
                                              0x210F, 0x2110, 0x2111, 0x2112, 0x2113, 0x2114, 0x2206 };
        for (int k = 0; k < int(g_ghostSrc.size()); k++)
          for (auto& src : g_ghostSrc[k])
            for (auto& G : g_donors[src[0]].draws)
            {
                if (G.pass != pass || G.vsH != kPlayerVs || uint32_t(G.part) != src[1]) continue;
                auto& R = G.regs;
                for (uint32_t r : kPassRegs) R[r] = g_regs[r];
                memcpy(&R[0x4000 + 4 * 4], vp.data(), 64);                           // camera: the ball's c0..c3 into c4..c7
                R[0x4800 + G.slot * 2] = (R[0x4800 + G.slot * 2] & 0xE0000003u) | (src[2] & 0x1FFFFFFC);
                float g[8]; memcpy(g, g_gh.spot, sizeof g); g[3] = float(G.slot + 1);
                render::SetGhost(g); render::Draw(GhCall(G, R)); render::SetGhost(nullptr);
                g_ghostDraws++; g_ballTriggers++;
            }
    }
    constexpr uint32_t kBallIndices = 4884;     // the ball's mesh (the same shader also draws a few other props)
    // a draw of the ball (colour, reflection, shadow passes - all with the same world matrix): record it; draw the ghost game's ball
    void GhostBall(const render::DrawCall& dc)
    {
        if ((dc.initiator >> 16) != kBallIndices || (!g_gh.rec && !g_gh.play)) return;
        GhostBallPass();
        uint32_t* C = &g_regs[0x4000 + 16];
        if (g_gh.rec && g_gh.recBall.empty() && std::isfinite(FBits(C[0])) && std::isfinite(FBits(C[12]))) g_gh.recBall.assign(C, C + 16);
        if (!g_gh.play || g_ghf.empty()) return;
        double fi = GhPos(g_gh.lastSwap); uint32_t RB[16]; if (!GhBall(fi, RB)) return;
        const uint32_t* R = RB; const float* g = g_gh.spot;   // offset xyz, marker, pivot x z, cos, sin
        uint32_t saved[16]; memcpy(saved, C, sizeof saved);
        auto put = [&](int i, float v) { memcpy(&C[i], &v, 4); };
        for (int r = 0; r < 3; r++)
        {
            float x = FBits(R[r * 4]), y = FBits(R[r * 4 + 1]), z = FBits(R[r * 4 + 2]);
            put(r * 4, x * g[6] - z * g[7]); put(r * 4 + 1, y); put(r * 4 + 2, x * g[7] + z * g[6]); C[r * 4 + 3] = R[r * 4 + 3];
        }
        float x = FBits(R[12]) - g[4], y = FBits(R[13]), z = FBits(R[14]) - g[5];
        put(12, x * g[6] - z * g[7] + g[4] + g[0]); put(13, y + g[1]); put(14, x * g[7] + z * g[6] + g[5] + g[2]); C[15] = R[15];
        render::SetGhost(nullptr); render::Draw(dc);
        memcpy(C, saved, sizeof saved);
        { static int n = 0; if (n++ < 2) Log("[ghost] ball drawn for the background game (recorded frame %.1f)\n", fi); }
    }
    void GhostBallLog(const render::DrawCall& dc)
    {
        if (g_ballLogFrames <= 0) return;
        const uint32_t* C = &g_regs[0x4000];
        Log("[ghostball] swap %llu draw: indices %u prim %u dma %08X vf0 %08X %08X | c4 %.3f %.3f %.3f %.3f c5 %.3f %.3f %.3f %.3f c6 %.3f %.3f %.3f %.3f c7 %.3f %.3f %.3f %.3f\n",
            (unsigned long long)g_swaps.load(), dc.initiator >> 16, dc.initiator & 0x3F, dc.dmaBase, g_regs[0x4800], g_regs[0x4801],
            FBits(C[16]), FBits(C[17]), FBits(C[18]), FBits(C[19]), FBits(C[20]), FBits(C[21]), FBits(C[22]), FBits(C[23]),
            FBits(C[24]), FBits(C[25]), FBits(C[26]), FBits(C[27]), FBits(C[28]), FBits(C[29]), FBits(C[30]), FBits(C[31]));
    }
    void CaptureEndFrame()
    {
        if (!g_cap.active) return;
        fclose(g_cap.draws);
        if (g_capRegLog) { fclose(g_capRegLog); g_capRegLog = nullptr; }
        // physical memory, non-zero 4 KB pages only: [u32 page index][4096 bytes]...
        FILE* o = fopen((g_cap.dir + "/physmem.bin").c_str(), "wb");
        static const uint8_t zero[4096] = {};
        for (uint32_t p = 0; p < 0x20000000 / 4096; p++)
        {
            const uint8_t* src = G2H(0xA0000000 + p * 4096);
            if (!memcmp(src, zero, 4096)) continue;
            fwrite(&p, 4, 1, o);
            fwrite(src, 1, 4096, o);
        }
        fclose(o);
        // everything except physmem.bin also goes into one bundle.bin ([u32 name length][name]
        // [u32 size][data]...), so the capture can be copied as two files instead of hundreds
        if (FILE* b = fopen((g_cap.dir + "/bundle.bin").c_str(), "wb"))
        {
            std::error_code ec;
            for (auto& e : std::filesystem::recursive_directory_iterator(g_cap.dir, ec))
            {
                if (!e.is_regular_file()) continue;
                std::string rel = std::filesystem::relative(e.path(), g_cap.dir).generic_string();
                if (rel == "physmem.bin" || rel == "bundle.bin") continue;
                FILE* f = fopen(e.path().string().c_str(), "rb");
                if (!f) continue;
                std::vector<char> data(size_t(e.file_size()));
                size_t got = fread(data.data(), 1, data.size(), f);
                fclose(f);
                uint32_t n = uint32_t(rel.size()), sz = uint32_t(got);
                fwrite(&n, 4, 1, b); fwrite(rel.data(), 1, n, b);
                fwrite(&sz, 4, 1, b); fwrite(data.data(), 1, sz, b);
            }
            fclose(b);
        }
        Log("[capture] %u draws saved\n", g_cap.drawIndex);
        g_cap.active = false;
    }

    uint32_t Type3(uint32_t addr, uint32_t hdr, int depth)
    {
        uint32_t op = (hdr >> 8) & 0x7F, count = ((hdr >> 16) & 0x3FFF) + 1;
        g_curOp = op;
        g_opCounts[op & 0x7F]++;
        uint32_t d = addr + 4;
        auto D = [&](uint32_t i) { return R32(d + i * 4); };

        // predicated packets only run when the selected bin is enabled
        if ((hdr & 1) && !(g_binSelect & g_binMask))
        {
#ifdef _WIN32
            // collapsed tiled rendering: the first piece draws the whole frame, so it also runs
            // the DRAWS predicated for the other pieces. Other predicated packets are those
            // pieces' own setup (window offset, scissors, copy destination...) and stay skipped.
            // (resolves are draws too, in EDRAM copy mode: those belong to their own piece)
            if ((op == 0x22 || op == 0x36 || op == 0x34 || op == 0x35) && (g_regs[0x2208] & 7) != 6 &&
                RenderAvailable() && render::TileCollapseQuery(g_regs.data()) == 1)
                return Type3(addr, hdr & ~1u, depth);
#endif
            return 1 + count;
        }

        switch (op)
        {
        case 0x3F: case 0x37:                                       // INDIRECT_BUFFER(_PFD)
            if (depth < 8) Execute(Phys(D(0)), D(1) & 0xFFFFF, depth + 1);
            break;
        case 0x3C:                                                  // WAIT_REG_MEM
        {
            uint32_t info = D(0), poll = D(1), ref = D(2), mask = D(3);
            auto start = std::chrono::steady_clock::now();
            for (int spins = 0;; spins++)
            {
                uint32_t value;
                if (info & 0x10) value = GpuLoad(poll);
                else
                {
                    if ((poll & 0x7FFF) == REG_COHER_STATUS_HOST) MakeCoherent();
                    value = g_regs[poll & 0x5FFF];
                }
                if (Match(value & mask, ref, info)) break;
                // poll tightly (yield) for 2 ms -- a Windows sleep lasts ~1 ms or more, far longer
                // than most of these waits -- then back off
                if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(2)) std::this_thread::sleep_for(std::chrono::microseconds(100));
                else std::this_thread::yield();
                if (std::chrono::steady_clock::now() - start > std::chrono::seconds(5))
                {
                    static std::atomic<int> warned{0};
                    if (warned++ < 10) Log("[gpu] WAIT_REG_MEM gave up: %s %08X & %08X func %u ref %08X (value %08X)\n",
                        (info & 0x10) ? "memory" : "register", poll, mask, info & 7, ref, value);
                    break;
                }
            }
            {
                uint64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
                g_waitNs += ns;
                std::lock_guard<std::mutex> lk(g_waitStatsLock);
                auto& w = g_waitStats[((uint64_t)(info & 0x10) << 32) | poll];
                w.first += ns; w.second++;
            }
            break;
        }
        case 0x21:                                                  // REG_RMW
        {
            uint32_t info = D(0), andm = D(1), orm = D(2), r = info & 0x1FFF;
            uint32_t v = g_regs[r];
            v &= (info >> 31) ? g_regs[andm & 0x1FFF] : andm;
            v |= ((info >> 30) & 1) ? g_regs[orm & 0x1FFF] : orm;
            WriteRegister(r, v);
            break;
        }
        case 0x3E:                                                  // REG_TO_MEM
            GpuStore(D(1), g_regs[D(0) & 0x5FFF]);
            break;
        case 0x3D:                                                  // MEM_WRITE
        {
            uint32_t a = D(0);
            for (uint32_t i = 1; i < count; i++, a += 4) GpuStore(a, D(i));
            break;
        }
        case 0x45:                                                  // COND_WRITE
        {
            uint32_t info = D(0), poll = D(1), ref = D(2), mask = D(3), wa = D(4), wd = D(5);
            uint32_t value = (info & 0x10) ? GpuLoad(poll) : g_regs[poll & 0x5FFF];
            if (Match(value & mask, ref, info))
            {
                if (info & 0x100) GpuStore(wa, wd);
                else WriteRegister(wa & 0x5FFF, wd);
            }
            break;
        }
        case 0x58:                                                  // EVENT_WRITE_SHD: initiator, address, value
        {
            uint32_t init = D(0), a = D(1), v = D(2);
            GpuStore(a, (init >> 31) ? g_vblankCounter.load() : v);
            break;
        }
        case 0x5A:                                                  // EVENT_WRITE_EXT: screen extents (8-in-16)
        {
            uint32_t a = Phys(D(1) & ~3u);
            const uint16_t ext[6] = { 0, 8192 >> 3, 0, 8192 >> 3, 0, 1 };
            for (int i = 0; i < 6; i++) W16(a + i * 2, ext[i]);
            break;
        }
        case 0x54:                                                  // INTERRUPT
        {
            uint32_t mask = D(0);
            for (uint32_t n = 0; n < 6; n++)
                if (mask & (1u << n)) Interrupt(1, n);
            break;
        }
        case 0x60: g_binMask   = (g_binMask   & 0xFFFFFFFF00000000ull) | D(0); break;
        case 0x61: g_binMask   = (g_binMask   & 0xFFFFFFFFull) | (uint64_t(D(0)) << 32); break;
        case 0x62: g_binSelect = (g_binSelect & 0xFFFFFFFF00000000ull) | D(0); break;
        case 0x63: g_binSelect = (g_binSelect & 0xFFFFFFFFull) | (uint64_t(D(0)) << 32); break;
        case 0x50: g_binMask   = (uint64_t(D(0)) << 32) | D(1); break;
        case 0x51: g_binSelect = (uint64_t(D(0)) << 32) | D(1); break;
        case 0x64:                                                  // our VdSwap marker
            g_frontBuffer = D(1);
            {
                // the F12 screenshot shows the captured frame itself (not the one before it)
                bool captured = g_cap.active;
                CaptureEndFrame();
#ifdef _WIN32
                if (captured) render::g_screenshotRequest = true;
#endif
            }
#ifdef _WIN32
            if (g_renderReady)
            {
                auto t0 = std::chrono::steady_clock::now();
                render::Present(g_frontBuffer);
                g_presentNs += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
            }
#endif
            g_swaps++;
            if (g_captureRequest.exchange(false)) { g_cap.first = g_swaps; g_cap.count = 1; }
            CaptureBeginFrame(g_swaps);
            break;
        case 0x2D:                                                  // SET_CONSTANT
        {
            static const uint32_t bases[5] = { 0x4000, 0x4800, 0x4900, 0x4908, 0x2000 };
            uint32_t ot = D(0), index = ot & 0x7FF, type = (ot >> 16) & 0xFF;
            if (type < 5)
                for (uint32_t i = 1; i < count; i++) WriteRegister(bases[type] + index + i - 1, D(i));
            break;
        }
        case 0x55: case 0x56:                                       // SET_CONSTANT2, SET_SHADER_CONSTANTS
        {
            uint32_t index = D(0) & 0xFFFF;
            for (uint32_t i = 1; i < count; i++) WriteRegister(index + i - 1, D(i));
            break;
        }
        case 0x2F:                                                  // LOAD_ALU_CONSTANT (from memory)
        {
            static const uint32_t bases[5] = { 0x4000, 0x4800, 0x4900, 0x4908, 0x2000 };
            uint32_t a = Phys(D(0) & 0x1FFFFFFF), ot = D(1), index = ot & 0x7FF, type = (ot >> 16) & 0xFF;
            uint32_t n = D(2) & 0xFFF;
            if (type < 5)
                for (uint32_t i = 0; i < n; i++) WriteRegister(bases[type] + index + i, R32(a + i * 4));
            break;
        }
        case 0x27:                                                  // IM_LOAD: shader from memory
            LoadShader(D(0) & 3, Phys((D(0) & ~3u) & 0x1FFFFFFF), D(1) & 0xFFFF);
            break;
        case 0x2B:                                                  // IM_LOAD_IMMEDIATE: shader in packet
            LoadShader(D(0), d + 8, D(1) & 0xFFFF);
            break;
        case 0x22: case 0x36: case 0x34: case 0x35:                 // draws
        {
            // DRAW_INDX: viz token, initiator, [dma base, dma size]; DRAW_INDX_2: initiator, indices...
            bool hasViz = op == 0x22 || op == 0x34;
            uint32_t init = D(hasViz ? 1 : 0);
            uint32_t dmaBase = 0, dmaSize = 0;
            if ((init & 0x3F) != 0 && ((init >> 6) & 3) == 0 && count >= uint32_t(hasViz ? 4 : 3))
            {
                dmaBase = D(hasViz ? 2 : 1);
                dmaSize = D(hasViz ? 3 : 2);
            }
            CaptureDraw(op, init, dmaBase, dmaSize);
#ifdef _WIN32
            if (RenderAvailable())
            {
                render::DrawCall dc{ g_regs.data(), &g_shader[0], &g_shader[1], g_shaderHash[0], g_shaderHash[1], init, dmaBase, dmaSize };
                auto t0 = std::chrono::steady_clock::now();
                GhostFrameStart();
                if (g_shaderHash[0] != kExportVs && g_shaderHash[0] != kExportAccVs && !g_gh.accQueue.empty()) GhostRunAcc();
                render::Draw(dc);
                if (g_shaderHash[0] == kExportVs) GhostAfterExport(dc);
                // (kExportAccVs turned out to be the CROWD's skinning, not clothes - not copied)
                g_drawNs += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
                GhostAfterDraw(dc);
                if (g_shaderHash[0] == kBallVs) { GhostBallLog(dc); GhostBall(dc); }
            }
#endif
            g_draws++;
            break;
        }
        default:
            break;                                                  // state/constants/shaders: for the renderer later
        }
        return 1 + count;
    }

    uint32_t Packet(uint32_t addr, int depth)
    {
        uint32_t hdr = R32(addr);
        g_packets++;
        switch (hdr >> 30)
        {
        case 0:
        {
            g_curOp = 0x100;
            uint32_t count = ((hdr >> 16) & 0x3FFF) + 1, base = hdr & 0x7FFF;
            bool one = (hdr >> 15) & 1;
            for (uint32_t i = 0; i < count; i++) WriteRegister(one ? base : base + i, R32(addr + 4 + i * 4));
            return 1 + count;
        }
        case 1:
            WriteRegister(hdr & 0x7FF, R32(addr + 4));
            WriteRegister((hdr >> 11) & 0x7FF, R32(addr + 8));
            return 3;
        case 2:
            return 1;
        default:
            return Type3(addr, hdr, depth);
        }
    }

    void Execute(uint32_t addr, uint32_t dwords, int depth)
    {
        uint32_t i = 0;
        while (i < dwords) i += Packet(addr + i * 4, depth);
    }

    void GpuThread()
    {
        auto idleSince = std::chrono::steady_clock::now();
        for (;;)
        {
            if (g_ringBase && g_ringDwords)
            {
                uint32_t wptr = R32(kRegisterBase + REG_CP_RB_WPTR * 4) % g_ringDwords;
                uint32_t avail = (wptr + g_ringDwords - g_rptr) % g_ringDwords;
                while (avail)
                {
                    uint32_t addr = g_ringBase + g_rptr * 4, hdr = R32(addr);
                    uint32_t size = (hdr >> 30) == 1 ? 3 : (hdr >> 30) == 2 ? 1 : ((hdr >> 16) & 0x3FFF) + 2;
                    if (size > avail) break;                      // rest of the packet not written yet
                    if (g_rptr + size > g_ringDwords)             // packet wraps around the ring end
                    {
                        if (!g_wrapBuf) g_wrapBuf = AllocSystem(0x10000 * 4, 0x100);
                        for (uint32_t i = 0; i < size; i++)
                            W32(g_wrapBuf + i * 4, R32(g_ringBase + ((g_rptr + i) % g_ringDwords) * 4));
                        addr = g_wrapBuf;
                    }
                    Packet(addr, 0);
                    g_rptr = (g_rptr + size) % g_ringDwords;
                    avail -= size;
                    // report progress as we go, so the game sees ring space free up promptly
                    W32(kRegisterBase + REG_CP_RB_RPTR * 4, g_rptr);
                    if (g_rptrWriteBack) W32(g_rptrWriteBack, g_rptr);
                    idleSince = std::chrono::steady_clock::now();
                }
                W32(kRegisterBase + REG_CP_RB_RPTR * 4, g_rptr);
                if (g_rptrWriteBack) W32(g_rptrWriteBack, g_rptr);
            }
            // Idle: keep polling (yielding) for 4 ms after the last packet -- the game often kicks
            // the ring again within microseconds and may be waiting on our progress -- then sleep.
            auto now = std::chrono::steady_clock::now();
            if (now - idleSince < std::chrono::milliseconds(4)) std::this_thread::yield();
            else std::this_thread::sleep_for(std::chrono::microseconds(250));
            g_gpuIdleNs += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - now).count();
        }
    }

    // 60 Hz display refresh (Xenia's MarkVblank): counter + vblank interrupt on CPU 2.
    // 13 Nov (smooth pacing): ONE clock for everything. The tick follows the real monitor's vblank when it can (render::WaitDisplayVblank), otherwise a
    // precise 60 Hz timer (sleep to 2 ms before, then spin - a plain sleep_until was up to 1-2 ms late). The game's main loop now waits for this tick
    // (loopstats.cpp) instead of running on a second, unrelated 60 Hz timer: the two timers drifted against each other, so frames alternately caught and
    // missed the vblank the game's own GPU wait is tied to (measured: frame times 9 .. 26 ms at "60 fps"). NBASH_OLDPACE=1 = the old behaviour.
    std::mutex g_vbMutex; std::condition_variable g_vbCv;
    std::atomic<int> g_vbReal{0}; std::atomic<int> g_vbHz100{0};
    void VblankThread()
    {
        static const bool old = getenv("NBASH_OLDPACE") != nullptr;
        auto next = std::chrono::steady_clock::now();
        for (;;)
        {
            bool real = false; int fps = old ? 60 : NbashFps();
#ifdef _WIN32
            if (!old) { double hz = 0; real = render::WaitDisplayVblank(&hz, fps) == 1; g_vbHz100 = int(hz * 100); }
#endif
            g_vbReal = real;
            if (real) next = std::chrono::steady_clock::now();
            else
            {
                next += std::chrono::nanoseconds(1000000000ll / fps);
                auto now = std::chrono::steady_clock::now();
                if (next < now - std::chrono::milliseconds(50)) next = now;
                if (old) std::this_thread::sleep_until(next);
                else
                {
                    if (next - now > std::chrono::milliseconds(3)) std::this_thread::sleep_until(next - std::chrono::milliseconds(2));
                    while (std::chrono::steady_clock::now() < next) std::this_thread::yield();
                }
            }
            { std::lock_guard<std::mutex> lk(g_vbMutex); g_vblankCounter++; }
            g_vbCv.notify_all();
            W32(kRegisterBase + REG_D1MODE_VBLANK_STATUS * 4, 1);
            Interrupt(0, 2);
        }
    }

    void StatusThread()
    {
        uint64_t lastSwaps = 0;
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(10));
            uint64_t s = g_swaps;
#ifndef _WIN32
            static bool dumped = false;
            if (s == lastSwaps && !dumped && getenv("NBASH_STALLDUMP")) { dumped = true; PrintThreadStatus(); ::DumpGuestMemory(); }
#endif
            Log("[status] %.1f fps, %llu frames, %llu draw calls, %llu packets, render %.1f s draw + %.1f s present, GPU thread idle %.1f s\n", (s - lastSwaps) / 10.0,
                (unsigned long long)s, (unsigned long long)g_draws.load(), (unsigned long long)g_packets.load(),
                g_drawNs.exchange(0) / 1e9, g_presentNs.exchange(0) / 1e9, g_gpuIdleNs.exchange(0) / 1e9);
            Log("[status] GPU waits (WAIT_REG_MEM) %.2f s:", g_waitNs.exchange(0) / 1e9);
            {
                std::lock_guard<std::mutex> lk(g_waitStatsLock);
                for (auto& [k, w] : g_waitStats)
                    if (w.first > 50000000) Log(" %s %08X %.2f s/%llu", (k >> 32) ? "mem" : "reg", uint32_t(k), w.first / 1e9, (unsigned long long)w.second);
                g_waitStats.clear();
            }
            Log("\n");
            lastSwaps = s;

            Log("[status] audio frames submitted: %llu (with sound: %llu)\n", (unsigned long long)AudioFramesSubmitted(), (unsigned long long)AudioFramesWithSound());
            if (getenv("NBASH_OPCOUNTS"))
            {
                std::string line;
                for (int i = 0; i < 128; i++) if (uint64_t c = g_opCounts[i].exchange(0)) { char b[32]; snprintf(b, sizeof b, " %02X:%llu", i, (unsigned long long)c); line += b; }
                Log("[status] packet types:%s\n", line.c_str());
            }
            static int ticks = 0;
            if (g_verbose || ++ticks % 3 == 0) PrintThreadStatus();   // every 30 s: shows where a stuck game waits
        }
    }

    void StartGpu()
    {
        bool expected = false;
        if (!g_started.compare_exchange_strong(expected, true)) return;
        // capture request: NBASH_CAPTURE=frame[,count] or a file nbash_capture.txt with the same text
        static char capText[64] = {};
        const char* c = getenv("NBASH_CAPTURE");
        if (!c)
            if (FILE* cf = fopen("nbash_capture.txt", "r")) { if (fgets(capText, sizeof capText, cf)) c = capText; fclose(cf); }
        {
            char cwd[512] = {};
#ifdef _WIN32
            _getcwd(cwd, sizeof cwd);
#endif
            Log("[capture] request: %s (folder %s)\n", c ? c : "none", cwd);
        }
        if (c)
        {
            g_cap.first = strtoull(c, nullptr, 10);
            if (const char* comma = strchr(c, ',')) g_cap.count = strtoull(comma + 1, nullptr, 10);
        }
        W32(kRegisterBase + 0x0F00 * 4, 0x08100748);                  // RB_EDRAM_TIMING
        W32(kRegisterBase + 0x0F01 * 4, 0x0000200E);                  // RB_BC_CONTROL
        W32(kRegisterBase + REG_D1MODE_VBLANK_STATUS * 4, 1);
        W32(kRegisterBase + REG_D1MODE_VIEWPORT_SIZE * 4, 0x050002D0); // 1280x720
        std::thread(GpuThread).detach();
        std::thread(VblankThread).detach();
        std::thread(StatusThread).detach();
    }
}

uint64_t GpuFrameCount() { return g_swaps; }
uint32_t VblankCount() { return g_vblankCounter; }
// waits (at most 50 ms) until the vblank counter is no longer `last`; returns the new count
uint32_t NbashWaitVblank(uint32_t last)
{
    std::unique_lock<std::mutex> lk(g_vbMutex);
    g_vbCv.wait_for(lk, std::chrono::milliseconds(50), [&] { return g_vblankCounter.load() != last; });
    return g_vblankCounter.load();
}
int NbashVblankSource(int* hz100) { if (hz100) *hz100 = g_vbHz100; return g_vbReal; }
uint64_t GpuDrawCount() { return g_draws; }
uint32_t GpuFrontBuffer() { return g_frontBuffer; }

IMPORT(VdInitializeEngines) { TRACE_IMPORT(); RETURN(1); }
IMPORT(VdSetGraphicsInterruptCallback) { TRACE_IMPORT(); g_interruptCallback = ARG(3).u32; g_interruptData = ARG(4).u32; StartGpu(); RETURN(0); }
IMPORT(VdInitializeRingBuffer)
{
    TRACE_IMPORT();
    g_ringBase = Phys(ARG(3).u32);
    g_ringDwords = (1u << (ARG(4).u32 + 3)) / 4;
    g_rptr = 0;
    Log("[gpu] ring buffer at %08X, %u dwords\n", g_ringBase, g_ringDwords);
    StartGpu();
    RETURN(0);
}
IMPORT(VdEnableRingBufferRPtrWriteBack) { TRACE_IMPORT(); g_rptrWriteBack = Phys(ARG(3).u32); RETURN(0); }
IMPORT(VdGetSystemCommandBuffer) { TRACE_IMPORT(); W32(ARG(3).u32, 0xBEEF0000); W32(ARG(4).u32, 0xBEEF0001); RETURN(0); }
IMPORT(VdSetSystemCommandBufferGpuIdentifierAddress) { TRACE_IMPORT(); RETURN(0); }
IMPORT(VdSwap)
{
    TRACE_IMPORT();
    // Frame limiter: the console shows at most one new frame per 60 Hz refresh. A frame that is
    // already late is never held back (no rounding up to the next refresh), and after a long
    // stall the schedule restarts instead of racing to catch up. NBASH_NOFRAMELIMIT=1 disables.
    {
        static const bool off = getenv("NBASH_FRAMELIMIT") == nullptr;   // off by default: the main loop is paced in input.cpp
        static auto next = std::chrono::steady_clock::now();
        constexpr auto period = std::chrono::nanoseconds(16666667);
        if (!off)
        {
            next += period;
            auto now = std::chrono::steady_clock::now();
            if (next < now - period) next = now;
            else if (now < next)
            {
                if (next - now > std::chrono::milliseconds(3)) std::this_thread::sleep_until(next - std::chrono::milliseconds(2));
                while (std::chrono::steady_clock::now() < next) std::this_thread::yield();
            }
        }
    }
    // D3D leaves 64 dwords at buffer_ptr for the kernel's swap packets. We put one marker
    // packet there (opcode 0x64, as Xenia does) carrying the front buffer address.
    uint32_t buf = ARG(3).u32, frontBufferPtr = ARG(8).u32;
    W32(buf, (3u << 30) | (62u << 16) | (0x64u << 8));
    W32(buf + 4, 0x53574150);   // 'SWAP'
    W32(buf + 8, frontBufferPtr ? R32(frontBufferPtr) : 0);
    for (uint32_t i = 3; i < 64; i++) W32(buf + i * 4, 0);
    RETURN(0);
}

// drivecam.cpp (free roam): where the background game's ballers stand now, court metres - they are solid
bool NbashGhostSpots(std::vector<std::array<float, 2>>& out) { std::lock_guard lk(g_ghSpotsMx); out = g_ghSpots; return !out.empty(); }
