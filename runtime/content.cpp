// Storage devices and saved games (XamContent*), the storage device picker and profile settings.
// Modelled on Xenia: one hard drive (device 1), saves stored as plain folders next to the program
// in saves/<content file name>/. When the game "creates" a save container it mounts it under a
// drive name of its choice (e.g. "save:"), and file paths under that name go to the folder.
#include <cstdlib>
#include "guest.h"
#include <filesystem>
#include <map>
#include <mutex>
#include <vector>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <sys/stat.h>
#include <thread>
#include <string>

namespace fs = std::filesystem;

void CompleteOverlapped(uint32_t ov, uint32_t result, uint32_t extendedError, uint32_t length);
void BroadcastNotification(uint32_t id, uint32_t param);
void SetContentRoot(const std::string& name, const std::string& hostDir);
uint32_t NewPlainHandle();

namespace
{
    constexpr uint32_t kHdd = 1;
    constexpr uint32_t ERROR_SUCCESS_ = 0, ERROR_IO_PENDING = 997, ERROR_NO_MORE_FILES = 0x12,
        ERROR_FUNCTION_FAILED = 0x65B, ERROR_PATH_NOT_FOUND = 3, ERROR_ALREADY_EXISTS = 0xB7,
        ERROR_DEVICE_NOT_CONNECTED = 0x48F, ERROR_INSUFFICIENT_BUFFER = 0x7A;
    constexpr uint32_t kContentDataSize = 0x134;        // XCONTENT_DATA

    // arguments past the 8th are on the guest stack
    uint32_t StackArg(PPCContext& ctx, int n) { return R32(ctx.r1.u32 + 0x54 + (n - 9) * 8); }

    fs::path BaseRoot()
    {
        // NBASH_SAVEDIR (5 Dec 2026): test runs keep their game saves in another folder next to the game (e.g. saves_test), so a
        // test that walks through Homecourt Challenge never writes the player's real profile in saves/
        const char* dir = getenv("NBASH_SAVEDIR");
        fs::path p = fs::path(GameRoot()).parent_path() / (dir && *dir ? dir : "saves");
        std::error_code ec; fs::create_directories(p, ec);
        return p;
    }
    // 11 Dec 2026 (user: multiple profiles, each with multiple saves - 10 slots): The Block's story keeps every save slot in its own
    // folder, <saves>/story/<profile>/slotNN. The game's "Profiles" save (its career) and The Block's own files for that career live
    // there; "Options" (controls, sound) stays shared in <saves>. The slot is picked on The Block's own screen while the game waits
    // at its storage device question (XamShowDeviceSelectorUI), before it has loaded any career.
    std::mutex g_slotMx; std::string g_slotRel;          // "story/<profile>/slotNN", empty = no slot (the plain saves folder)
    bool g_holding = false, g_pickDone = false;
    fs::path SavesRootFor(const std::string& file)
    {
        std::string rel; { std::lock_guard lk(g_slotMx); rel = g_slotRel; }
        if (rel.empty() || file == "Options") return BaseRoot();
        fs::path p = BaseRoot() / rel; std::error_code ec; fs::create_directories(p, ec); return p;
    }
    fs::path SlotPath(const std::string& profile, int n) { char b[16]; snprintf(b, sizeof b, "slot%02d", n); return BaseRoot() / "story" / profile / b; }
    bool SlotUsed(const fs::path& d)
    {
        std::error_code ec; if (!fs::exists(d, ec)) return false;
        for (auto& e : fs::directory_iterator(d, ec)) { std::string n = e.path().filename().string(); if (n == "Profiles" || n.rfind("theblock_career", 0) == 0) return true; }
        return false;
    }
    // the saves from before there were slots become Profile 1, slot 1 (copied, the old ones stay where they are)
    void MigrateOnce()
    {
        std::error_code ec; fs::path story = BaseRoot() / "story"; if (fs::exists(story, ec)) return;
        fs::create_directories(story, ec);
        if (!fs::exists(BaseRoot() / "Profiles", ec)) return;
        fs::path d = SlotPath("Profile 1", 1); fs::create_directories(d, ec);
        fs::copy(BaseRoot() / "Profiles", d / "Profiles", fs::copy_options::recursive, ec);
        fs::copy_file(BaseRoot() / "Profiles.meta", d / "Profiles.meta", ec);
        for (auto& e : fs::directory_iterator(BaseRoot(), ec)) { std::string n = e.path().filename().string(); if (e.is_regular_file() && n.rfind("theblock_", 0) == 0 && n != "theblock_settings.txt" && n.find(".old") == std::string::npos) fs::copy_file(e.path(), d / n, ec); }
        Log("[saves] the saves from before became Profile 1, slot 1\n");
    }

    std::string FileName(uint32_t contentData)          // XCONTENT_DATA.szFileName (char[42] at 0x108)
    {
        std::string s;
        for (int i = 0; i < 42; i++) { char c = (char)R8(contentData + 0x108 + i); if (!c) break; s += c; }
        for (auto& c : s) if (c == '/' || c == '\\' || c == ':') c = '_';
        return s;
    }

    // a save's display name, kept beside it so enumeration can return it
    void SaveMeta(const fs::path& dir, uint32_t contentData)
    {
        std::vector<uint8_t> raw(kContentDataSize);
        memcpy(raw.data(), G2H(contentData), kContentDataSize);
        if (FILE* f = fopen((dir.string() + ".meta").c_str(), "wb")) { fwrite(raw.data(), 1, raw.size(), f); fclose(f); }
    }

    struct Enumerator { std::vector<std::vector<uint8_t>> items; size_t next = 0; };
    std::mutex g_lock;
    std::map<uint32_t, Enumerator> g_enums;
    std::map<std::string, fs::path> g_mounted;           // root name -> folder

    uint32_t Finish(uint32_t ov, uint32_t result, uint32_t length = 0)
    {
        if (!ov) return result;
        CompleteOverlapped(ov, result ? ERROR_FUNCTION_FAILED : 0, result, length);
        return ERROR_IO_PENDING;
    }
}

// XamShowDeviceSelectorUI(user, contentType, contentFlags, bytesRequested(64), deviceId*, overlapped)
// No dialog: the hard drive is chosen, as on a console with only a hard drive (and as Xenia does).
IMPORT(XamShowDeviceSelectorUI)
{
    TRACE_IMPORT();
    uint32_t idPtr = ARG(7).u32, ov = ARG(8).u32;
    {   // The Block: the first time, the game waits here while you pick your profile and save slot. (Tested: the game does not wait for
        // the answer to arrive later - it went on at once to "No storage device selected" - so the call itself waits. It comes from
        // the game's save thread; the main loop keeps drawing and reading the pad.)
        extern bool NbashBlockMode(); void NbashBlockOpenSavePick(); bool NbashSaveAutoPick();
        bool hold = false;
        { std::lock_guard lk(g_slotMx); if (NbashBlockMode() && !g_pickDone && !g_holding) { g_holding = true; hold = true; } }
        if (hold)
        {
            MigrateOnce();
            if (!NbashSaveAutoPick())      // (test runs: a file names the slot)
            {
                Log("[saves] the game waits at its storage device question - pick a profile and a save slot\n");
                NbashBlockOpenSavePick();
                while (true) { { std::lock_guard lk(g_slotMx); if (g_pickDone) break; } std::this_thread::sleep_for(std::chrono::milliseconds(15)); }
            }
        }
    }
    Log("[content] storage device selector -> hard drive\n");
    if (idPtr) W32(idPtr, kHdd);
    BroadcastNotification(0x09, 1);                      // system UI shown...
    BroadcastNotification(0x09, 0);                      // ...and closed
    if (!ov) RETURN(ERROR_SUCCESS_);
    CompleteOverlapped(ov, 0, 0, 0);
    RETURN(ERROR_IO_PENDING);
}

// XamContentGetDeviceState(deviceId, overlapped)
IMPORT(XamContentGetDeviceState)
{
    TRACE_IMPORT();
    uint32_t dev = ARG(3).u32, ov = ARG(4).u32;
    uint32_t r = dev == kHdd ? 0 : ERROR_DEVICE_NOT_CONNECTED;
    RETURN(Finish(ov, r));
}

// XamContentGetDeviceData(deviceId, X_CONTENT_DEVICE_DATA*): id, type, total, free, name[28]
IMPORT(XamContentGetDeviceData)
{
    TRACE_IMPORT();
    uint32_t dev = ARG(3).u32, out = ARG(4).u32;
    if (dev != kHdd) RETURN(ERROR_DEVICE_NOT_CONNECTED);
    memset(G2H(out), 0, 0x50);
    W32(out + 0, kHdd); W32(out + 4, 1);
    W64(out + 8, 20ull << 30); W64(out + 16, 16ull << 30);
    const char* name = "Hard Drive";
    for (int i = 0; name[i]; i++) W16(out + 24 + i * 2, uint16_t(name[i]));
    RETURN(0);
}

// a save is about to be written again: what the game still holds open in it is closed, then its files go. Nothing here may throw
// (an exception ended the game's save thread and no story was ever saved - see kernel.cpp NbashCloseFilesUnder). If a file cannot
// be removed it stays; the game's own create (NtCreateFile, overwrite) empties it.
int NbashCloseFilesUnder(const std::string& hostDir);
static void ClearSave(const fs::path& dir)
{
    int closed = NbashCloseFilesUnder(dir.string());
    std::error_code ec; fs::remove_all(dir, ec);
    Log("[content] save \"%s\" is being replaced: %d open file(s) closed, old files %s\n", dir.filename().string().c_str(), closed, ec ? ("kept (" + ec.message() + ")").c_str() : "removed");
}

// XamContentCreateEx(user, rootName, contentData, flags, disposition*, license*, cacheSize,
//                    contentSize(64), overlapped)
IMPORT(XamContentCreateEx)
{
    TRACE_IMPORT();
    std::string root = (const char*)G2H(ARG(4).u32);
    uint32_t data = ARG(5).u32, flags = ARG(6).u32, dispPtr = ARG(7).u32, licPtr = ARG(8).u32;
    uint32_t ov = StackArg(ctx, 9);
    std::string file = FileName(data);
    if (file.empty()) RETURN(0x7B);                       // ERROR_INVALID_NAME
    fs::path dir = SavesRootFor(file) / file;
    bool exists = fs::exists(dir);
    uint32_t result = 0, disposition = 0;                 // 1 = created, 2 = opened
    switch (flags & 0xF)
    {
    case 1: if (exists) result = ERROR_ALREADY_EXISTS; else disposition = 1; break;           // create new
    case 2: if (exists) ClearSave(dir); disposition = 1; break;                                // create always
    case 3: if (!exists) result = ERROR_PATH_NOT_FOUND; else disposition = 2; break;          // open existing
    case 4: disposition = exists ? 2 : 1; break;                                              // open always
    case 5: if (!exists) result = ERROR_PATH_NOT_FOUND; else { ClearSave(dir); disposition = 1; } break;
    default: disposition = exists ? 2 : 1; break;
    }
    if (!result)
    {
        std::error_code ec; fs::create_directories(dir, ec);
        if (disposition == 1) SaveMeta(dir, data);
        SetContentRoot(root, dir.string());
        std::lock_guard lock(g_lock); g_mounted[root] = dir;
    }
    if (dispPtr) W32(dispPtr, disposition);
    if (licPtr && !result) W32(licPtr, 0);
    Log("[content] %s save \"%s\" as %s -> %s\n", result ? "could not open" : disposition == 1 ? "created" : "opened",
        file.c_str(), root.c_str(), result ? "error" : "ok");
    if (!ov) RETURN(result);
    CompleteOverlapped(ov, result ? ERROR_FUNCTION_FAILED : 0, result, disposition);
    RETURN(ERROR_IO_PENDING);
}

// XamContentClose(rootName, overlapped)
IMPORT(XamContentClose)
{
    TRACE_IMPORT();
    std::string root = (const char*)G2H(ARG(3).u32);
    { fs::path d; { std::lock_guard lock(g_lock); auto it = g_mounted.find(root); if (it != g_mounted.end()) d = it->second; }
      if (!d.empty()) { int n = NbashCloseFilesUnder(d.string()); if (n) Log("[content] save closed: %d file(s) written out\n", n); } }
    SetContentRoot(root, "");
    { std::lock_guard lock(g_lock); g_mounted.erase(root); }
    RETURN(Finish(ARG(4).u32, 0));
}

// XamContentDelete(user, contentData, overlapped)
IMPORT(XamContentDelete)
{
    TRACE_IMPORT();
    fs::path dir = SavesRootFor(FileName(ARG(4).u32)) / FileName(ARG(4).u32);
    std::error_code ec;
    uint32_t r = fs::exists(dir) ? 0 : ERROR_PATH_NOT_FOUND;
    fs::remove_all(dir, ec); fs::remove(dir.string() + ".meta", ec);
    RETURN(Finish(ARG(5).u32, r));
}

// XamContentGetCreator(user, contentData, isCreator*, creatorXuid*, overlapped)
IMPORT(XamContentGetCreator)
{
    TRACE_IMPORT();
    if (ARG(5).u32) W32(ARG(5).u32, 1);
    if (ARG(6).u32) W64(ARG(6).u32, 0xE000000000000001ull);
    RETURN(Finish(ARG(7).u32, 0));
}

// XamContentSetThumbnail(user, contentData, image, imageSize, overlapped)
IMPORT(XamContentSetThumbnail) { TRACE_IMPORT(); RETURN(Finish(ARG(7).u32, 0)); }

// XamContentCreateEnumerator(user, deviceId, contentType, flags, itemsPerCall, bufferSize*, handle*)
IMPORT(XamContentCreateEnumerator)
{
    TRACE_IMPORT();
    { extern std::atomic<uint32_t> g_traceThread; extern std::atomic<int> g_traceLeft; uint64_t NbashMs(); if (NbashMs() > 60000 && t_thread) { g_traceThread = t_thread->id; g_traceLeft = 400; } }
    uint32_t dev = ARG(4).u32, type = ARG(5).u32, items = ARG(7).u32, sizePtr = ARG(8).u32, handlePtr = ARG(9).u32;
    if (dev && dev != kHdd) { if (sizePtr) W32(sizePtr, 0); RETURN(0x80070057); }
    if (sizePtr) W32(sizePtr, kContentDataSize * (items ? items : 1));
    Enumerator e;
    std::error_code ec;
    std::vector<fs::directory_entry> found;
    {   // "Options" from the shared folder, everything else from the save slot in use
        fs::path slot = SavesRootFor("Profiles"); bool slotted = slot != BaseRoot();
        for (auto& d : fs::directory_iterator(BaseRoot(), ec)) if (d.is_directory() && (!slotted || d.path().filename() == "Options")) found.push_back(d);
        if (slotted) for (auto& d : fs::directory_iterator(slot, ec)) if (d.is_directory() && d.path().filename() != "Options") found.push_back(d);
    }
    for (auto& d : found)
    {
        if (!d.is_directory() || d.path().filename() == "story") continue;
        std::vector<uint8_t> raw(kContentDataSize, 0);
        if (FILE* f = fopen((d.path().string() + ".meta").c_str(), "rb")) { fread(raw.data(), 1, raw.size(), f); fclose(f); }
        else
        {
            std::string n = d.path().filename().string();
            raw[3] = 1; raw[7] = 1;                                        // device 1, type 1 (saved game)
            for (size_t i = 0; i < n.size() && i < 41; i++) { raw[0x108 + i] = uint8_t(n[i]); raw[8 + i * 2 + 1] = uint8_t(n[i]); }
        }
        raw[0] = raw[1] = raw[2] = 0; raw[3] = 1;                          // always on the hard drive
        uint32_t itemType = (uint32_t(raw[4]) << 24) | (raw[5] << 16) | (raw[6] << 8) | raw[7];
        if (type && itemType != type) continue;                            // e.g. saves vs. downloadable content
        e.items.push_back(raw);
    }
    uint32_t h = NewPlainHandle();
    { std::lock_guard lock(g_lock); g_enums[h] = std::move(e); }
    if (handlePtr) W32(handlePtr, h);
    Log("[content] enumerator %08X: %zu saves\n", h, g_enums[h].items.size());
    RETURN(0);
}

// XamEnumerate(handle, flags, buffer, bufferSize, itemsReturned*, overlapped)
IMPORT(XamEnumerate)
{
    TRACE_IMPORT();
    uint32_t h = ARG(3).u32, buf = ARG(5).u32, size = ARG(6).u32, countPtr = ARG(7).u32, ov = ARG(8).u32;
    uint32_t n = 0;
    {
        std::lock_guard lock(g_lock);
        auto it = g_enums.find(h);
        if (it != g_enums.end())
        {
            auto& e = it->second;
            while (e.next < e.items.size() && (n + 1) * kContentDataSize <= size)
            {
                memcpy(G2H(buf + n * kContentDataSize), e.items[e.next].data(), kContentDataSize);
                e.next++; n++;
            }
        }
    }
    uint32_t r = n ? 0 : ERROR_NO_MORE_FILES;
    if (countPtr) W32(countPtr, n);
    if (!ov) RETURN(r);
    CompleteOverlapped(ov, r, r, n);
    RETURN(ERROR_IO_PENDING);
}

IMPORT(XamCreateEnumeratorHandle) { TRACE_IMPORT(); RETURN(ERROR_NO_MORE_FILES); }

// XamUserReadProfileSettings(titleId, user, xuidCount, xuids, settingCount, settingIds,
//                            bufferSize*, buffer, overlapped). No stored profile: every setting
//                            comes back "not set", so the game uses its defaults.
IMPORT(XamUserReadProfileSettings)
{
    TRACE_IMPORT();
    uint32_t user = ARG(4).u32, xuidCount = ARG(5).u32, xuids = ARG(6).u32, count = ARG(7).u32,
             ids = ARG(8).u32, sizePtr = ARG(9).u32, buf = ARG(10).u32, ov = StackArg(ctx, 9);
    if (count < 1 || count > 32 || !sizePtr) RETURN(0x57);
    uint32_t perUser = 0, extra = 0;
    for (uint32_t i = 0; i < count; i++)
    {
        uint32_t id = R32(ids + i * 4), type = (id >> 28) & 0xF, sz = (id >> 16) & 0xFFF;
        perUser += 40;
        if (type == 4 || type == 6) extra += sz;          // WSTRING / BINARY data follows the table
    }
    uint32_t users = xuids ? (xuidCount ? xuidCount : 1) : 1;
    uint32_t need = 8 + perUser * users + extra * users;
    uint32_t have = R32(sizePtr);
    if (!buf || have < need) { if (!have) W32(sizePtr, need); RETURN(ERROR_INSUFFICIENT_BUFFER); }
    memset(G2H(buf), 0, need);
    W32(buf, count * users); W32(buf + 4, buf + 8);
    uint32_t s = buf + 8;
    for (uint32_t u = 0; u < users; u++)
        for (uint32_t i = 0; i < count; i++, s += 40)
        {
            uint32_t id = R32(ids + i * 4);
            W32(s + 0, 0);                                // source: not set
            if (xuids) W64(s + 8, R64(xuids + u * 8)); else W32(s + 8, user);
            W32(s + 16, id);
            W8(s + 24, uint8_t((id >> 28) & 0xF));        // data type, value 0 / empty
        }
    static int logged = 0;
    if (logged++ < 3) Log("[profile] read %u settings (all defaults)\n", count);
    if (!ov) RETURN(0);
    CompleteOverlapped(ov, 0, 0, 0);
    RETURN(ERROR_IO_PENDING);
}

// Research (5 Dec 2026): why does the game call the profile save "damaged"? The MC02 save container (EA) is checked by
// sub_8230E6E0: magic, size, then CRCs computed by sub_82315108 (CRC-32, poly 0x04C11DB7, big-endian, init = ~first word).
// Every CRC the game computes during a load is logged with its length and result, and the load's result (*r27 on return).
static std::atomic<int> s_mcLoading{0};
extern "C" PPC_FUNC(__imp__sub_82315108);
PPC_FUNC(sub_82315108)
{
    uint32_t len = ctx.r4.u32, buf = ctx.r3.u32;
    __imp__sub_82315108(ctx, base);
    if (s_mcLoading.load()) { static int n = 0; if (n++ < 40) Log("[save] CRC of %u bytes at %08X = %08X\n", len, buf, ctx.r3.u32); }
}
extern "C" PPC_FUNC(__imp__sub_8230E6E0);
PPC_FUNC(sub_8230E6E0)
{
    uint32_t status = 0; s_mcLoading++;
    __imp__sub_8230E6E0(ctx, base);
    s_mcLoading--;
    Log("[save] MC02 load (sub_8230E6E0) returned %08X\n", ctx.r3.u32);
    (void)status;
}
// research: who asks for each memory-card message (sub_821A09D8 = show message; its caller made the decision)
extern "C" PPC_FUNC(__imp__sub_821A09D8);
PPC_FUNC(sub_821A09D8)
{
    Log("[save] show message: r3 %08X r4 %08X r5 %08X r6 %08X (called from %08X)\n", ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, (uint32_t)ctx.lr);
    __imp__sub_821A09D8(ctx, base);
}

// ---------------------------------------------------------------- The Block: profiles and save slots (theblock.cpp draws the screen)
std::string NbashSlotDirRel()
{
    std::string rel; { std::lock_guard lk(g_slotMx); rel = g_slotRel; } if (rel.empty()) return {};
    const char* dir = getenv("NBASH_SAVEDIR"); return std::string(dir && *dir ? dir : "saves") + "/" + rel;
}
std::vector<std::string> NbashSaveProfiles()
{
    std::vector<std::string> v; std::error_code ec;
    for (auto& e : fs::directory_iterator(BaseRoot() / "story", ec)) if (e.is_directory() && e.path().filename().string()[0] != '_') v.push_back(e.path().filename().string());
    std::sort(v.begin(), v.end()); return v;
}
std::string NbashSaveNewProfile()
{
    std::error_code ec;
    for (int n = 1; n < 100; n++) { std::string nm = "Profile " + std::to_string(n); fs::path d = BaseRoot() / "story" / nm; if (!fs::exists(d, ec)) { fs::create_directories(d, ec); Log("[saves] new profile \"%s\"\n", nm.c_str()); return nm; } }
    return "Profile 1";
}
// "" = empty slot; else when it was last played (and the cash The Block holds in it)
std::string NbashSaveSlotInfo(const std::string& profile, int n)
{
    fs::path d = SlotPath(profile, n); if (!SlotUsed(d)) return {};
    std::error_code ec; time_t newest = 0; int cash = -1;
    for (auto& e : fs::recursive_directory_iterator(d, ec))
    {
        if (!e.is_regular_file()) continue;
        struct stat st; if (!stat(e.path().string().c_str(), &st) && st.st_mtime > newest) newest = st.st_mtime;
        std::string nm = e.path().filename().string();
        if (nm.rfind("theblock_career", 0) == 0 && nm.find(".old") == std::string::npos) if (FILE* f = fopen(e.path().string().c_str(), "r")) { char k[32]; int v2; while (fscanf(f, "%31s", k) == 1) { if (!strcmp(k, "cash") && fscanf(f, "%d", &v2) == 1) cash = v2; } fclose(f); }
    }
    struct tm tmv; localtime_s(&tmv, &newest);
    char b[96]; strftime(b, sizeof b, "Played %b %d, %I:%M %p", &tmv);
    std::string out = b; if (cash >= 0) out += "  -  $" + std::to_string(cash); return out;
}
// (v310, 11 Dec: saves and profiles can be removed from the screen) - nothing is erased: the save (n 1-10) or the whole profile (n 0)
// moves to saves/story/_deleted/<profile>[_slotNN]_<time>, where it can be taken back by hand
// the save screen: a profile gets a new name (its folder is renamed); false = that name is taken or not usable
bool NbashSaveRename(const std::string& from, const std::string& to)
{
    std::string t = to; while (!t.empty() && t.back() == ' ') t.pop_back();
    if (from.empty() || t.empty() || t[0] == '_' || t == from) return t == from;
    fs::path a = BaseRoot() / "story" / from, b = BaseRoot() / "story" / t; std::error_code ec;
    if (!fs::exists(a, ec) || fs::exists(b, ec)) return false;
    fs::rename(a, b, ec); Log("[saves] profile \"%s\" renamed \"%s\" (%s)\n", from.c_str(), t.c_str(), ec ? ec.message().c_str() : "ok");
    return !ec;
}
static std::atomic<int> g_slotState{0};   // 0 no slot picked, 1 an empty one (new story), 2 one with a story
int NbashSaveSlotState() { return g_slotState.load(); }
bool NbashSaveDelete(const std::string& profile, int n)
{
    fs::path src = n ? SlotPath(profile, n) : BaseRoot() / "story" / profile; std::error_code ec;
    if (profile.empty() || !fs::exists(src, ec)) return false;
    fs::path bin = BaseRoot() / "story" / "_deleted"; fs::create_directories(bin, ec);
    char b[64]; if (n) snprintf(b, sizeof b, "_slot%02d_%lld", n, (long long)time(nullptr)); else snprintf(b, sizeof b, "_%lld", (long long)time(nullptr));
    fs::path dst = bin / (profile + b); fs::rename(src, dst, ec);
    Log("[saves] %s \"%s\"%s -> %s (%s)\n", n ? "save of" : "profile", profile.c_str(), n ? (" slot " + std::to_string(n)).c_str() : "", dst.string().c_str(), ec ? ec.message().c_str() : "moved");
    return !ec;
}
int NbashSaveSlotsUsed(const std::string& profile) { int c = 0; for (int n = 1; n <= 10; n++) if (SlotUsed(SlotPath(profile, n))) c++; return c; }
// the slot is chosen: the game's saves and The Block's files now live in it, and the game goes on from its storage device question
void NbashSaveSlotPick(const std::string& profile, int n)
{
    char b[16]; snprintf(b, sizeof b, "slot%02d", n);
    bool used = SlotUsed(SlotPath(profile, n));
    std::error_code ec; fs::create_directories(SlotPath(profile, n), ec);
    g_slotState = used ? 2 : 1;
    { std::lock_guard lk(g_slotMx); g_slotRel = "story/" + profile + "/" + b; g_pickDone = true; g_holding = false; }
    Log("[saves] profile \"%s\", slot %d (%s) - saves in %s\n", profile.c_str(), n, used ? "continue" : "empty: a new story", NbashSlotDirRel().c_str());
}
// test runs: a file "nbash_autoslot" with "<profile>|<slot>" picks without the screen
bool NbashSaveAutoPick()
{
    FILE* f = fopen("nbash_autoslot", "r"); if (!f) return false;
    char l[128] = {}; fgets(l, sizeof l, f); fclose(f);
    std::string x = l; while (!x.empty() && (x.back() == '\n' || x.back() == '\r' || x.back() == ' ')) x.pop_back();
    size_t k = x.find('|'); if (k == std::string::npos || k == 0) return false;
    int n = std::clamp(atoi(x.c_str() + k + 1), 1, 10); std::string prof = x.substr(0, k);
    NbashSaveSlotPick(prof, n); return true;
}
