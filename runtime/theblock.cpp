// THE BLOCK - free-roam story mode built on the game's practice court (4 Dec 2026).
//
// How it fits together:
//   blockmode.cpp  : the menus are walked automatically into a pick-up game that is turned into PRACTICE on the chosen court,
//                    the match HUD is hidden.  input.cpp: on that court the stick walks, turbo runs.
//   drivecam.cpp   : every camera frame calls NbashBlockTick(user court x, z), places the five other players of the practice
//                    set-up at the stations as the people of the block (NbashBlockNpcSpot), and reports made baskets
//                    (NbashBlockMade) and right-stick dribble moves (NbashBlockTrick).
//   input.cpp      : Y (keyboard C) next to a station talks to its person; while a menu is open it gets all of player 1's input.
//   statscreen.cpp : draws BlockView (theblock.h) on top of the game.
//
// Stations (court metres: x along the court, rims at x = +-10.3; z across, sidelines near +-7.5):
//   0 Build Board  - "Old Man Lou"   : pick a build (first visit), cash XP into attribute points, spend them (2K-style caps / potential)
//   1 The Shop     - "Mo Threads"    : accessories bought with Block cash, equip / unequip
//   2 Training     - "Coach Reggie"  : drills (shooting, inside finishing, handles) that raise the drilled attribute and pay XP
//   3 Story        - "Pops"          : the story chapters (the Homecourt road: your court first, then the city's courts)
//   4 Challenger   - "Ace"           : shootout challenges against his score; the story uses them
// Progress is saved in saves\theblock.txt (plain text) after every change.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <array>
#include <algorithm>
#include "theblock.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <windows.h>
bool NbashRoamActive(); void NbashStoryRoamAccept(int hubIdx);
int NbashCranePhase(float& t);   // blockmode.cpp: the camera crane after you pick your team
int NbashStoryTeam(uint32_t ids[3], int live[3][8], bool haveLive[3], const int want[3][8], std::string* names);   // blockmode.cpp: your team
std::string NbashSlotDirRel(); std::vector<std::string> NbashSaveProfiles(); std::string NbashSaveSlotInfo(const std::string&, int); std::string NbashSaveNewProfile(); void NbashSaveSlotPick(const std::string&, int); int NbashSaveSlotsUsed(const std::string&);   // content.cpp: profiles and save slots
bool NbashRecruitRoam(); std::vector<uint32_t> NbashRecruitCandidates(); void NbashStoryRecruitPick(uint32_t id);   // blockmode.cpp: walk-up recruiting   // blockmode.cpp: story free roam
void Log(const char* fmt, ...);
uint64_t NbashMs();
std::string GameRoot();   // kernel.cpp
bool NbashBlockMode();
void NbashScriptPress(const char* keys, int ms, int gap);   // input.cpp

// v327 outfits (defined after the namespace below)
static std::vector<std::pair<int, uint32_t>> NewOutfit(const std::string& notKit, std::string* what); static uint32_t Rnd(); extern uint32_t g_rng;
namespace
{
    std::mutex g_mx;
    // (v292, 11 Dec 2026, test: a recruited baller who is not on the game's own recruit list was put on the OTHER team by the game as
    //  one of a challenge's "two local ballers", and your team played 2 against 3) - only the ballers on the game's own recruit list
    //  for this playground can be recruited; everybody else's card is for looking at
    //  (v295: the crews are put right instead - blockmode.cpp FixCrewConflicts - so everybody can be recruited again; a file
    //   nbash_recruit_listonly brings this lock back)
    bool CanRecruit(uint32_t id) { if (GetFileAttributesA("nbash_recruit_listonly") == INVALID_FILE_ATTRIBUTES) return true; auto c = NbashRecruitCandidates(); return c.empty() || std::find(c.begin(), c.end(), id) != c.end(); }
    std::atomic<int> g_ver{1};
    void Bump() { g_ver++; }
    // the story's road (Select Playground list positions): Hometown Park -> GOAT (East) -> Franklin (Midwest) -> Dirt Bowl (South) ->
    // Venice (West); after Venice the bus goes home for the Homecourt tournament
    int NextCourt(int c) { static const int road[] = { 1, 2, 4, 5, 3 }; for (int i = 0; i < 5; i++) if (road[i] == c) return road[(i + 1) % 5]; return 1; }

    // ------------------------------------------------------------------ saved state
    const char* kAttr[8] = { "Shooting", "Passing", "Dunking", "Blocks / Rebounds", "Handles", "Speed", "Power", "Stealing" };
    struct Build { const char* name; const char* blurb; int start[8]; int cap[8]; };
    const Build kBuilds[4] = {
        { "Sharpshooter", "Lives behind the arc. Shooting and handles grow highest.",   { 55, 45, 35, 30, 50, 50, 35, 40 }, { 95, 80, 65, 60, 88, 85, 65, 78 } },
        { "Slasher",      "Attacks the rim. Dunking, speed and power grow highest.",     { 40, 40, 55, 40, 48, 55, 50, 40 }, { 75, 75, 96, 70, 85, 92, 88, 75 } },
        { "Playmaker",    "Runs the block. Passing, handles and stealing grow highest.", { 45, 58, 35, 30, 55, 52, 35, 50 }, { 82, 96, 65, 60, 95, 88, 62, 90 } },
        { "Big",          "Owns the paint. Blocks, rebounds and power grow highest.",    { 30, 40, 50, 58, 30, 35, 58, 40 }, { 65, 72, 88, 97, 62, 70, 96, 72 } },
    };
    struct Item { const char* name; const char* kind; int price; };
    const Item kItems[10] = {
        { "White headband", "Head", 150 }, { "Black headband", "Head", 150 }, { "White wristbands", "Wrists", 100 }, { "Black wristbands", "Wrists", 100 },
        { "White arm sleeve", "Arm", 200 }, { "Black arm sleeve", "Arm", 200 }, { "White leg sleeve", "Leg", 200 }, { "Black leg sleeve", "Leg", 200 },
        { "Gold chain", "Neck", 600 }, { "Silver chain", "Neck", 450 },
    };
    struct State
    {
        int build = -1;               // -1 = not chosen yet
        int rating[8] = { 40, 40, 40, 40, 40, 40, 40, 40 };
        int xp = 0, xpBanked = 0;     // xpBanked = XP already turned into points
        int points = 0, cash = 300;
        int chapter = 0, step = 0;    // story position; step 0 = talk to Pops, 1 = objective running
        int spentThisChapter = 0, boughtThisChapter = 0, drillsThisChapter = 0, winsThisChapter = 0, tricksThisChapter = 0;
        int baller = 0;               // the story's created baller (player id, seen as the user in a story match)
        int court = 1;                // Select Playground presses of Right for the next visit (bus stop); 1 = Hometown Park, where the story starts
        bool owned[10] = {}, equip[10] = {};
        int best[4] = {};             // best drill results
        int round = 0;                // Homecourt Challenge round on this court (0..2), then the court is done
        int bossWins = 0;             // boss crews beaten this chapter
        std::string beaten;           // one char per roster line of this court: '1' = crew beaten
        int identity = 0;             // 0 = not chosen yet (the first screen asks), 1 = created baller, 2 = NBA superstar
        std::string star;             // superstar's name (identity 2)
        int capOv[8] = {};            // superstar potential per attribute (identity 2)
        uint32_t jumper = 0;          // character hash whose jump shot your player uses (0 = the game's standard jumper)
        // stores (6 Dec 2026): your look. lookHead = your own head part (how your player is recognised when the game builds him);
        // ovr[slot] = the part you chose for that slot of the game's create-a-player parts (1 head/hair, 5 top, 6 shorts, 7 shoes), 0 = your own;
        // acc = an extra accessory (slot 8), 0 = none
        uint32_t lookHead = 0;
        uint32_t base[10] = {}, baseAcc[9] = {}; bool baseAccSeen = false;
        uint32_t pick[12] = {};       // per store category: the item you wear (its first part hash), 0 = your own / none       // your own part per slot, seen before anything was changed (the game keeps the look you wear in your player's record)
    } S;
    // 11 Dec 2026 (user: a new story started in the clothes picked in the story before - every new story and every save has to be
    // separate): in the story everything The Block keeps (cash, XP, what you bought, what you wear) is kept per career, in files named
    // after the career's created player (his player id, 900-999), with the game's saves in use (NBASH_SAVEDIR, else saves). A new
    // career (the create-a-player photo) starts from nothing. Outside the story (no career) the old single files are used.
    uint32_t g_careerId = 0; bool g_newCareer = false;
    std::string SaveDir() { std::string sl = NbashSlotDirRel(); if (!sl.empty()) return sl;   // (the save slot in use - content.cpp)
                            const char* d = getenv("NBASH_SAVEDIR"); return std::string(d && *d ? d : "saves"); }
    std::string SavePath() { if (g_careerId) return SaveDir() + "/theblock_career" + std::to_string(g_careerId) + ".txt"; return "saves/theblock.txt"; }
    void Save()
    {
        FILE* f = fopen(SavePath().c_str(), "w"); if (!f) { Log("[theblock] cannot write %s\n", SavePath().c_str()); return; }
        fprintf(f, "build %d\nxp %d\nxpBanked %d\npoints %d\ncash %d\nchapter %d\nstep %d\ncourt %d\nballer %d\n", S.build, S.xp, S.xpBanked, S.points, S.cash, S.chapter, S.step, S.court, S.baller);
        fprintf(f, "progress %d %d %d %d %d\n", S.spentThisChapter, S.boughtThisChapter, S.drillsThisChapter, S.winsThisChapter, S.tricksThisChapter);
        fprintf(f, "rating"); for (int r : S.rating) fprintf(f, " %d", r); fprintf(f, "\n");
        fprintf(f, "owned"); for (bool b : S.owned) fprintf(f, " %d", b ? 1 : 0); fprintf(f, "\n");
        fprintf(f, "equip"); for (bool b : S.equip) fprintf(f, " %d", b ? 1 : 0); fprintf(f, "\n");
        fprintf(f, "best"); for (int b : S.best) fprintf(f, " %d", b); fprintf(f, "\n");
        fprintf(f, "round %d\nbossWins %d\nbeaten %s\n", S.round, S.bossWins, S.beaten.empty() ? "-" : S.beaten.c_str());
        fprintf(f, "identity %d\njumper %08x\n", S.identity, S.jumper);
        { std::string st = S.star; for (char& c : st) if (c == ' ') c = '_'; fprintf(f, "star %s\n", st.empty() ? "-" : st.c_str()); }
        fprintf(f, "capov"); for (int c : S.capOv) fprintf(f, " %d", c); fprintf(f, "\n");
        fclose(f);
    }
    void Load()
    {
        FILE* f = fopen(SavePath().c_str(), "r"); if (!f) { Log("[theblock] new save\n"); return; }
        char key[32];
        while (fscanf(f, "%31s", key) == 1)
        {
            std::string k = key; int b[10] = {};
            if (k == "rating") { for (int i = 0; i < 8; i++) if (fscanf(f, "%d", &S.rating[i]) != 1) break; }
            else if (k == "owned" || k == "equip") { for (int i = 0; i < 10; i++) { if (fscanf(f, "%d", &b[i]) != 1) break; (k == "owned" ? S.owned : S.equip)[i] = b[i] != 0; } }
            else if (k == "star") { char bb[96] = {}; if (fscanf(f, "%95s", bb) != 1) break; S.star = strcmp(bb, "-") ? bb : ""; for (char& c : S.star) if (c == '_') c = ' '; }
            else if (k == "jumper") { unsigned j = 0; if (fscanf(f, "%x", &j) != 1) break; S.jumper = j; }
            else if (k == "capov") { for (int i = 0; i < 8; i++) if (fscanf(f, "%d", &S.capOv[i]) != 1) break; }
            else if (k == "beaten") { char bb[600] = {}; if (fscanf(f, "%599s", bb) != 1) break; S.beaten = strcmp(bb, "-") ? bb : ""; }
            else if (k == "best") { for (int i = 0; i < 4; i++) if (fscanf(f, "%d", &S.best[i]) != 1) break; }
            else if (k == "progress") { if (fscanf(f, "%d %d %d %d %d", &S.spentThisChapter, &S.boughtThisChapter, &S.drillsThisChapter, &S.winsThisChapter, &S.tricksThisChapter) != 5) break; }
            else
            {
                int v = 0; if (fscanf(f, "%d", &v) != 1) break;
                if (k == "build") S.build = v; else if (k == "xp") S.xp = v; else if (k == "xpBanked") S.xpBanked = v; else if (k == "points") S.points = v;
                else if (k == "cash") S.cash = v; else if (k == "chapter") S.chapter = v; else if (k == "step") S.step = v; else if (k == "court") S.court = v; else if (k == "baller") S.baller = v; else if (k == "round") S.round = v; else if (k == "identity") S.identity = v; else if (k == "bossWins") S.bossWins = v;
            }
        }
        fclose(f);
        Log("[theblock] loaded: build %d, chapter %d step %d, xp %d, points %d, cash %d\n", S.build, S.chapter, S.step, S.xp, S.points, S.cash);
    }
    int Overall() { int s = 0; for (int r : S.rating) s += r; return (s + 4) / 8; }
    int Cap(int a) { if (S.identity == 2 && S.capOv[a] > 0) return S.capOv[a]; return S.build < 0 ? 60 : kBuilds[S.build].cap[a]; }
    int Potential() { if (S.build < 0 && S.identity != 2) return 0; int s = 0; for (int a = 0; a < 8; a++) s += Cap(a); return (s + 4) / 8; }
    std::string WhoAmI() { return S.identity == 2 ? S.star : S.build < 0 ? std::string("No build yet") : std::string(kBuilds[S.build].name); }

    // ------------------------------------------------------------------ NBA superstars (Select a Superstar): every player on an NBA roster
    struct Star { std::string name, team; int rating[8]; int ovr; uint32_t hash = 0; };
    std::vector<Star> g_stars;
    struct Jumper { uint32_t hash; std::string name; };
    std::vector<Jumper> g_jumpers;
    std::string JumperName() { for (auto& j : g_jumpers) if (j.hash == S.jumper) return j.name; return S.jumper ? "custom" : "Standard jumper"; }
    void LoadStars()
    {
        if (!g_stars.empty()) return;
        auto rd = [](const std::string& p) { std::vector<uint8_t> d; if (FILE* f = fopen(p.c_str(), "rb")) { fseek(f, 0, SEEK_END); d.resize(size_t(ftell(f))); fseek(f, 0, SEEK_SET); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); fclose(f); } return d; };
        auto be = [](const uint8_t* q) { return uint32_t(q[0]) << 24 | uint32_t(q[1]) << 16 | uint32_t(q[2]) << 8 | q[3]; };
        auto str = [](const uint8_t* q, size_t n) { std::string t; for (size_t i = 0; i < n && q[i]; i++) t += char(q[i]); while (!t.empty() && !isalpha((unsigned char)t[0])) t.erase(0, 1); return t; };
        std::string db = GameRoot() + "/data/database/";
        auto ps = rd(db + "playerstats.bin"), ts = rd(db + "teams.bin");
        for (size_t r = 0; r + 128 <= ts.size(); r += 128)
        {
            const uint8_t* q = &ts[r]; std::string city = str(q + 36, 32), name; for (int c = 0; c < 32 && q[4 + c]; c++) name += char(q[4 + c]);
            if (city.empty() || city[0] == '~' || name.find("All-Star") != std::string::npos || city == "Home" || city == "Away") continue;
            for (int k = 0; k < 6; k++)
            {
                uint32_t pid = be(q + 68 + 4 * k); if (!pid) continue;
                for (size_t i = 0; i + 288 <= ps.size(); i += 288)
                {
                    if (be(&ps[i]) != pid) continue;
                    Star st; st.name = str(&ps[i] + 40, 32) + " " + str(&ps[i] + 8, 32); st.team = name; int sum = 0;
                    for (int a = 0; a < 8; a++) { st.rating[a] = int(be(&ps[i] + 188 + 4 * a)); sum += st.rating[a]; }
                    st.hash = be(&ps[i] + 4);
                    st.ovr = (sum + 4) / 8;
                    bool dup = false; for (auto& o : g_stars) if (o.name == st.name) dup = true;
                    if (!dup && st.ovr > 0 && st.ovr <= 100) g_stars.push_back(st);
                    break;
                }
            }
        }
        // jump shots: every signature jumper installed in game\mods\shots (<character hash>_shot_reg_peak.ebo), named from playerstats (+4 = hash)
        {
            WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA((GameRoot() + "/mods/shots/????????_shot_reg_peak.ebo").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE)
            {
                do
                {
                    uint32_t hsh = (uint32_t)strtoul(std::string(fd.cFileName, 8).c_str(), nullptr, 16); std::string nm;
                    for (size_t i = 0; i + 288 <= ps.size(); i += 288) if (be(&ps[i] + 4) == hsh) { nm = str(&ps[i] + 40, 32) + " " + str(&ps[i] + 8, 32); break; }
                    if (nm.empty()) { char hb[16]; snprintf(hb, sizeof hb, "%08X", hsh); nm = hb; }
                    g_jumpers.push_back({ hsh, nm });
                } while (FindNextFileA(h, &fd));
                FindClose(h);
            }
            std::sort(g_jumpers.begin(), g_jumpers.end(), [](const Jumper& a, const Jumper& b) { return a.name < b.name; });
            g_jumpers.insert(g_jumpers.begin(), { 0u, std::string("Standard jumper") });
            Log("[theblock] %zu jump shots to pick from\n", g_jumpers.size());
        }
        std::sort(g_stars.begin(), g_stars.end(), [](const Star& a, const Star& b) { return a.ovr != b.ovr ? a.ovr > b.ovr : a.name < b.name; });
        Log("[theblock] %zu NBA superstars to pick from\n", g_stars.size());
    }
    int Cost(int a) { int r = S.rating[a]; return r < 60 ? 1 : r < 75 ? 2 : r < 85 ? 3 : 4; }     // points per +1, rising like 2K's badge-tier costs
    int Unbanked() { return S.xp - S.xpBanked; }

    std::string g_toast; uint64_t g_toastAt = 0;
    void Toast(const std::string& t) { g_toast = t; g_toastAt = NbashMs(); Log("[theblock] %s\n", t.c_str()); Bump(); }
    void GiveXp(int xp, int cash, const char* why) { S.xp += xp; S.cash += cash; char b[160]; snprintf(b, sizeof b, "+%d XP%s%s  (%s)", xp, cash ? "  +$" : "", cash ? std::to_string(cash).c_str() : "", why); Toast(b); }

    // ------------------------------------------------------------------ the story (the Homecourt road)
    struct Chapter { const char* title; const char* talk; const char* goal; int xp, cash; };
    const Chapter kStory[] = {
        { "Nobody From Nowhere", "Pops: Every name on this block started as nobody. Coach Reggie is by the fence - show him you can shoot. Make 5 in his shooting drill.", "Finish Coach Reggie's shooting drill", 150, 100 },
        { "Know Your Game", "Pops: Lou keeps the Build Board. Pick who you are and spend what you earned. Put 3 points into your game.", "Spend 3 attribute points at the Build Board", 120, 150 },
        { "Look The Part", "Pops: Nobody respects a plain tee. Mo has threads and ice. Buy something.", "Buy an item at Mo's shop", 120, 0 },
        { "Next Up", "Pops: Crews are waiting on the court for somebody to run with. Walk up, take one of their challenges and win it.", "Beat a crew on the court", 250, 250 },
        { "Hands", "Pops: Big men will take it from you if your handle is soft. Show Reggie 10 moves in the handles drill.", "Finish the handles drill", 200, 150 },
        { "Finish Strong", "Pops: Shooters get respect, finishers get fear. Finish 3 at the rim in Reggie's inside drill.", "Finish the inside drill", 200, 150 },
        { "Respect", "Pops: The city's courts don't let just anybody in. Get your overall to 60.", "Reach 60 overall", 300, 300 },
        { "Run The Court", "Pops: Every round on this court has one crew that runs it. Clear the court and beat them.", "Beat a round's boss crew", 400, 400 },
        { "Take The Bus", "Pops: You've outgrown this block. The bus stop is open - next time you come out, it's a new court.", "Story continues on the next court", 500, 500 },
    };
    const int kChapters = int(sizeof kStory / sizeof kStory[0]);
    bool GoalDone()
    {
        switch (S.chapter)
        {
            case 0: return S.best[0] >= 5 && S.drillsThisChapter > 0;
            case 1: return S.spentThisChapter >= 3;
            case 2: return S.boughtThisChapter > 0;
            case 3: return S.winsThisChapter > 0;
            case 4: return S.drillsThisChapter > 0 && S.tricksThisChapter >= 10;
            case 5: return S.drillsThisChapter > 0 && S.best[1] >= 3;
            case 6: return Overall() >= 60;
            case 7: return S.bossWins > 0;
            default: return false;
        }
    }
    void CheckStory()
    {
        if (S.chapter < kChapters - 1 && S.step == 1 && GoalDone())
        {
            const Chapter& c = kStory[S.chapter];
            GiveXp(c.xp, c.cash, (std::string("Chapter done: ") + c.title).c_str());
            S.chapter++; S.step = 0; S.spentThisChapter = S.boughtThisChapter = S.drillsThisChapter = S.winsThisChapter = S.tricksThisChapter = S.bossWins = 0;
            if (S.chapter == kChapters - 1) S.court = NextCourt(S.court);     // the bus: the next visit opens on the next court
            Save();
        }
    }

    // ------------------------------------------------------------------ stations
    // Stations live OFF the court, in the park around it; only the challenger stands on the court.  Their spots are per court:
    // game\mods\theblock\stations_<court folder>.txt, one line per station "<index> <x> <z>" (court metres).  Missing file / lines =
    // the defaults below (a ring well outside the court lines).  In The Block, a file "nbash_setstation" in the game folder holding a
    // station number moves that station to where the player stands and saves the court's file (how the spots were picked).
    struct Station { const char* place; const char* npc; float x, z; };
    Station kSt[5] = {
        { "Build Board", "Old Man Lou", -17.0f, -12.0f }, { "The Shop", "Mo Threads", 17.0f, -12.0f },
        { "Training", "Coach Reggie", -17.0f, 12.0f }, { "Story", "Pops", 17.0f, 12.0f }, { "Challenger", "Ace", 0.0f, 2.5f },
    };
    std::mutex g_envMx; std::string g_env;          // court folder name (kernel.cpp file opens)
    std::string g_stationsFor;                       // court whose spots are loaded
    std::string StationFile(const std::string& court) { return "game/mods/theblock/stations_" + court + ".txt"; }
    void LoadStations()
    {
        std::string court; { std::lock_guard lk(g_envMx); court = g_env; }
        if (court.empty() || court == g_stationsFor) return;
        g_stationsFor = court;
        FILE* f = fopen(StationFile(court).c_str(), "r");
        if (!f) { Log("[theblock] court '%s': default station spots (no %s)\n", court.c_str(), StationFile(court).c_str()); return; }
        int i; float x, z; int n = 0; char line[256];
        while (fgets(line, sizeof line, f)) if (sscanf(line, "%d %f %f", &i, &x, &z) == 3 && i >= 0 && i < 5) { kSt[i].x = x; kSt[i].z = z; n++; }   // text after the numbers is a note
        fclose(f); Log("[theblock] court '%s': %d station spots from %s\n", court.c_str(), n, StationFile(court).c_str());
    }
    void SaveStations()
    {
        if (g_stationsFor.empty()) return;
        CreateDirectoryA("game/mods/theblock", nullptr);
        FILE* f = fopen(StationFile(g_stationsFor).c_str(), "w"); if (!f) return;
        for (int i = 0; i < 5; i++) fprintf(f, "%d %.2f %.2f   %s\n", i, kSt[i].x, kSt[i].z, kSt[i].place);   // only the setstation test hook writes this
        fclose(f);
    }
    const float kReach = 2.0f;
    const int kParkStations = 4;     // 0..3 live in the park; the court belongs to the challengers below
    const int kStoryStation = 3;     // 5 Dec 2026: not in the park any more - the story runs through the ballers on the court and the
                                     // chapter goal shows on the info strip by itself (no "talk to Pops" stop)

    // ------------------------------------------------------------------ challengers on the court (the Homecourt Challenge roster)
    // game\mods\theblock\story_<court>.txt, made by _tools\block\blockstory.py from the installed database: "round|kind|names|title|desc|xp".
    // The crews of the current round who are not beaten yet stand on the court ("got next", up to 5 at a time); recruits (1 on 1) with them;
    // the round's boss crew shows up at centre court once every crew of the round is beaten.  Walk up, press Y, take the challenge.
    struct Crew { int round; std::string kind, names, title, desc; int xp; std::vector<uint32_t> ids; int hubIdx = -1; int chId = 0; uint32_t speaker = 0; };   // hubIdx: place in the story hub's challenge list (story free roam)   // ids: the players (database ids), lead first
    std::vector<Crew> g_crews; std::string g_crewsFor;
    struct Spot { float x, z; };
    Spot kCourtSpots[5] = { { -6.5f, -3.6f }, { -6.5f, 3.6f }, { 0.0f, -4.6f }, { 6.5f, -3.6f }, { 6.5f, 3.6f } };
    std::vector<std::pair<int, Spot>> g_onCourt;    // (roster line, spot): the spot is his HOME spot on the court (walk orders go there)
    std::vector<std::pair<int, Spot>> g_live;       // (roster line, where he really is now) - names, talk and bubbles follow this
    Spot Live(const std::pair<int, Spot>& oc) { for (auto& l : g_live) if (l.first == oc.first) return l.second; return oc.second; }
    // story free roam: only people who are really standing on the court get a name and can be talked to
    bool Present(const std::pair<int, Spot>& oc) { if (!NbashRoamActive()) return true; for (auto& l : g_live) if (l.first == oc.first) return true; return false; }
    int g_nearCrew = -1;
    bool Beaten(int i) { return i < (int)S.beaten.size() && S.beaten[i] == '1'; }
    void LoadCrowd(const std::string& court);
    void LoadCrews(const std::string& court)
    {
        LoadCrowd(court);
        if (court.empty() || court == g_crewsFor) return;
        g_crewsFor = court; g_crews.clear();
        FILE* f = fopen(("game/mods/theblock/story_" + court + ".txt").c_str(), "r");
        if (!f) { Log("[theblock] court '%s': no challenger roster (game/mods/theblock/story_%s.txt)\n", court.c_str(), court.c_str()); return; }
        char line[1024];
        while (fgets(line, sizeof line, f))
        {
            if (line[0] == '#') continue;
            std::string l = line; while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            std::vector<std::string> p; size_t a = 0; for (size_t b; (b = l.find('|', a)) != std::string::npos; a = b + 1) p.push_back(l.substr(a, b - a)); p.push_back(l.substr(a));
            if (p.size() < 6) continue;
            Crew c{ atoi(p[0].c_str()), p[1], p[2], p[3], p[4], atoi(p[5].c_str()), {} };
            if (p.size() >= 7) { size_t q = 0; std::string v = p[6] + ","; for (size_t e; (e = v.find(',', q)) != std::string::npos; q = e + 1) { int id = atoi(v.substr(q, e - q).c_str()); if (id >= 0 && e > q) c.ids.push_back(uint32_t(id)); } }
            g_crews.push_back(c);
        }
        fclose(f);
        if (S.beaten.size() < g_crews.size()) S.beaten.resize(g_crews.size(), '0');
        Log("[theblock] court '%s': %zu challengers in the roster, round %d\n", court.c_str(), g_crews.size(), S.round + 1);
    }
    // 5 Dec 2026: where the story's ballers stand comes from the court's own crowd spots (crowdlocator.bin, exported to
    // game/mods/theblock/crowd_<court>.txt in world coordinates by _tools\block\blockspots.py). drivecam.cpp converts them to the court
    // frame with the game's own conversion; the courtside ones (0.3 - 1.8 m outside the lines, at least 4 m apart, facing the court as
    // the data says) become the crews' home spots - the 6th, if there is one, is the boss's.
    std::vector<float> g_crowdWorld; std::vector<int> g_crowdKind; std::string g_crowdFor; bool g_crowdPending = false; float g_crowdHead[6] = {}; Spot g_bossSpot{ 0.0f, 0.0f }; int g_nSpots = 5;
    void LoadCrowd(const std::string& court)
    {
        if (court == g_crowdFor) return;
        g_crowdFor = court; g_crowdWorld.clear(); g_crowdKind.clear(); g_crowdPending = false;
        std::string path = "game/mods/theblock/crowd_" + court + ".txt"; FILE* f = fopen(path.c_str(), "r"); if (!f) return;
        char line[128]; float x, z, h; int kind;
        while (fgets(line, sizeof line, f)) if (line[0] != '#') { int n = sscanf(line, "%f %f %f %d", &x, &z, &h, &kind); if (n < 3) continue; if (n < 4) kind = 8;
            g_crowdWorld.push_back(x); g_crowdWorld.push_back(z); g_crowdWorld.push_back(h); g_crowdKind.push_back(kind); }
        fclose(f); g_crowdPending = !g_crowdWorld.empty();
        Log("[theblock] %s: %zu crowd spots from %s\n", court.c_str(), g_crowdWorld.size() / 3, path.c_str());
    }
    void PlaceCrews()
    {
        g_onCourt.clear(); g_live.clear(); int slot = 0; bool crewsLeft = false;
        for (int i = 0; i < (int)g_crews.size(); i++) if (g_crews[i].round == S.round && g_crews[i].kind == "crew" && !Beaten(i)) crewsLeft = true;
        for (int i = 0; i < (int)g_crews.size() && slot < g_nSpots; i++)
        {
            const Crew& c = g_crews[i]; if (c.round != S.round || Beaten(i)) continue;
            if (c.kind == "boss") continue;
            g_onCourt.push_back({ i, kCourtSpots[slot++] });
        }
        if (!crewsLeft) for (int i = 0; i < (int)g_crews.size(); i++) if (g_crews[i].round == S.round && g_crews[i].kind == "boss" && !Beaten(i)) g_onCourt.push_back({ i, g_bossSpot });
    }
    std::string Lead(const Crew& c) { size_t k = c.names.find(','); return k == std::string::npos ? c.names : c.names.substr(0, k); }
    // 5 Dec 2026, story free roam: the people on the court are the original story's. The hub hands its challenge list (challenge ids,
    // blockmode.cpp catches it); each id is looked up in game/mods/theblock/challenges.txt (_tools\block\blockchallenges.py, made from
    // the installed playerchallenges.bin / challenges.bin / locale - LOCAL ONLY) and the names come from the installed playerstats.bin.
    std::vector<int> g_hubList;
    struct StoryChal { std::string kind, title, rules; std::vector<uint32_t> ids; };
    std::map<int, StoryChal> g_storyChal; std::map<uint32_t, std::string> g_names; bool g_storyLoaded = false;
    struct Ratings { int r[8]; }; std::map<uint32_t, Ratings> g_ratings;   // playerstats +188: the 8 ratings, by player id
    std::vector<int> g_recRows;        // RecruitPick: crew indices listed (the recruits and the ones who joined)
    void LoadStoryData()
    {
        if (g_storyLoaded) return; g_storyLoaded = true;
        if (FILE* f = fopen("game/data/database/playerstats.bin", "rb"))
        {
            unsigned char r[288];
            while (fread(r, 1, 288, f) == 288)
            {
                uint32_t id = (r[0] << 24) | (r[1] << 16) | (r[2] << 8) | r[3];
                std::string first((char*)r + 40, strnlen((char*)r + 40, 32)), last((char*)r + 8, strnlen((char*)r + 8, 32));
                std::string nm = first.empty() ? last : last.empty() ? first : first + " " + last; if (!nm.empty()) g_names[id] = nm;
                Ratings rt; for (int a = 0; a < 8; a++) { const unsigned char* q = r + 188 + 4 * a; rt.r[a] = std::clamp(int((q[0] << 24) | (q[1] << 16) | (q[2] << 8) | q[3]), 0, 99); } g_ratings[id] = rt;
            }
            fclose(f);
        }
        if (FILE* f = fopen("game/mods/theblock/challenges.txt", "r"))
        {
            char line[1024];
            while (fgets(line, sizeof line, f))
            {
                if (line[0] == '#') continue;
                std::string l = line; while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
                std::vector<std::string> p; size_t a = 0; for (size_t b; (b = l.find('|', a)) != std::string::npos; a = b + 1) p.push_back(l.substr(a, b - a)); p.push_back(l.substr(a));
                if (p.size() < 7) continue;
                StoryChal c{ p[3], p[4], p[5], {} };
                size_t q = 0; std::string v = p[6] + ","; for (size_t e; (e = v.find(',', q)) != std::string::npos; q = e + 1) if (e > q) c.ids.push_back(uint32_t(atoi(v.substr(q, e - q).c_str())));
                g_storyChal[atoi(p[0].c_str())] = c;
            }
            fclose(f);
        }
        Log("[theblock] story data: %zu challenges, %zu names\n", g_storyChal.size(), g_names.size());
    }
    // the crews of the story free roam: one per challenge on the hub's list, in the hub's order
    void BuildStoryCrews()
    {
        LoadStoryData(); g_crews.clear(); g_onCourt.clear(); g_live.clear(); g_crewsFor = "@story";
        if (NbashRecruitRoam())
        {   // walk-up recruiting: each candidate on the hub's recruit list is a person to talk to (the game's own question)
            // every playground baller can be recruited: whoever is standing around the court (the game's candidates are not loaded there)
            std::vector<uint32_t> ids; for (uint32_t i = 1000; i <= 1017; i++) ids.push_back(i);
            for (int k = 0; k < (int)ids.size(); k++)
            {
                auto n = g_names.find(ids[k]); std::string nm = n != g_names.end() ? n->second : "Baller " + std::to_string(ids[k]);
                Crew c{ 0, "recruit", nm, "Recruit", "Do you want to recruit " + nm + " to your team?", 0, { ids[k] } };
                c.hubIdx = -1; g_crews.push_back(c); g_onCourt.push_back({ (int)g_crews.size() - 1, kCourtSpots[k % 5] });
                Log("[theblock] recruit on the court: %s (%u)\n", nm.c_str(), ids[k]);
            }
            return;
        }
        for (int k = 0; k < (int)g_hubList.size(); k++)
        {
            auto it = g_storyChal.find(g_hubList[k]); if (it == g_storyChal.end()) { Log("[theblock] story: challenge %d not in challenges.txt\n", g_hubList[k]); continue; }
            Crew c{ 0, it->second.kind, "", it->second.title, it->second.rules, 0, it->second.ids };
            for (uint32_t id : c.ids) { auto n = g_names.find(id); std::string nm = n != g_names.end() ? n->second : "Baller " + std::to_string(id); c.names += (c.names.empty() ? "" : ", ") + nm; }
            c.hubIdx = k; c.chId = g_hubList[k];
            g_crews.push_back(c); g_onCourt.push_back({ (int)g_crews.size() - 1, kCourtSpots[k % 5] });
            Log("[theblock] story: challenge %d (%d) %s - %s: %s\n", k, c.chId, c.title.c_str(), c.names.c_str(), c.desc.c_str());
        }
    }
    // 5 Dec 2026, story free roam: everyone really on the court (drivecam.cpp reports each player: database id, 1 = the challenge's
    // crew, 2 = your teammate, 0 = a baller hanging around the court). Each challenge is spoken for by a real person: the loaded
    // challenge by the nearest of its crew, the others by a baller on the court who plays in it.
    float g_ux = 0, g_uz = 0;   // where you stand (court metres)
    struct Person { uint32_t id; int rel; Spot at; uint64_t seen; };
    std::vector<Person> g_people;
    std::string NameOf(uint32_t id) { auto n = g_names.find(id); return n != g_names.end() ? n->second : std::string(); }
    int CrewOfPerson(const Person& p)
    {
        if (NbashRecruitRoam()) { for (int i = 0; i < (int)g_crews.size(); i++) if (g_crews[i].kind == "recruit" && !g_crews[i].ids.empty() && g_crews[i].ids[0] == p.id) return i; return -1; }
        if (p.rel == 2) return -1;
        if (p.rel == 1) { for (int i = 0; i < (int)g_crews.size(); i++) if (g_crews[i].hubIdx == 0) return i; return -1; }
        for (int i = 0; i < (int)g_crews.size(); i++) if (g_crews[i].hubIdx != 0 && std::find(g_crews[i].ids.begin(), g_crews[i].ids.end(), p.id) != g_crews[i].ids.end()) return i;
        return -1;
    }
    void RoamAssign()
    {
        uint64_t now = NbashMs(); g_people.erase(std::remove_if(g_people.begin(), g_people.end(), [&](const Person& p) { return now - p.seen > 3000; }), g_people.end());
        std::vector<std::pair<int, Spot>> live;
        for (int i = 0; i < (int)g_crews.size(); i++)
        {
            float best = 1e9f; const Person* who = nullptr;
            for (auto& p : g_people) if (CrewOfPerson(p) == i) { float d = std::hypot(g_ux - p.at.x, g_uz - p.at.z); if (d < best) { best = d; who = &p; } }
            if (who) { live.push_back({ i, who->at }); g_crews[i].speaker = who->id; } else g_crews[i].speaker = 0;
        }
        // (v309, 11 Dec 2026: the round's BOSS GAME - an NBA crew, e.g. Carmelo Anthony's - had nobody on the court to speak for it, so it
        //  could never be started from free roam and the story could not move on.) A challenge nobody on the court belongs to is
        //  brought to you by one of the ballers hanging around (the lowest id not speaking for anything else): walk up, Y.
        if (!NbashRecruitRoam())
            for (int i = 0; i < (int)g_crews.size(); i++)
            {
                if (g_crews[i].speaker || g_crews[i].hubIdx <= 0) continue;
                const Person* who = nullptr;
                for (auto& p : g_people)
                {
                    if (p.rel != 0 || CrewOfPerson(p) >= 0) continue;
                    bool used = false; for (auto& c : g_crews) if (c.speaker == p.id) used = true;
                    if (!used && (!who || p.id < who->id)) who = &p;
                }
                if (who) { live.push_back({ i, who->at }); g_crews[i].speaker = who->id; }
            }
        { std::string names; for (auto& p : g_people) if (p.rel == 1) { std::string n = NameOf(p.id); if (!n.empty()) names += (names.empty() ? "" : ", ") + n; }
          for (auto& c : g_crews) if (c.hubIdx == 0 && !names.empty()) c.names = names; }     // the loaded challenge: the crew the game really put out
        g_live = live;
    }
    std::string Speaker(const Crew& c) { if (NbashRoamActive() && c.speaker) { std::string n = NameOf(c.speaker); if (!n.empty()) return n; } return Lead(c); }
    // 11 Dec 2026 (user: fix the other ballers' names - the story mixes them up): a challenge's words name the crew you really play. The
    // database text of some challenges names other people (challenge 25 names three NBA players, its crew is local ballers), and the
    // game fills "two local ballers" in itself. The loaded challenge (the crew standing on the court) is named in full, the one you
    // talk to first; the others by their lead "And Two Local Ballers".
    std::string StoryDesc(const Crew& c)
    {
        if (!NbashRoamActive() || c.kind == "recruit" || c.kind == "joined") return c.desc;
        std::string who;
        if (c.hubIdx == 0 && c.names.find(", ") != std::string::npos)
        {
            std::vector<std::string> n; { size_t a = 0; while (true) { size_t b = c.names.find(", ", a); n.push_back(c.names.substr(a, b == std::string::npos ? b : b - a)); if (b == std::string::npos) break; a = b + 2; } }
            std::string sp = Speaker(c); auto it = std::find(n.begin(), n.end(), sp); if (it != n.end()) std::rotate(n.begin(), it, it + 1);
            for (size_t i = 0; i < n.size(); i++) who += (i == 0 ? "" : i + 1 == n.size() ? " & " : ", ") + n[i];
        }
        else if (c.kind == "boss" && c.names.find(", ") != std::string::npos)
        {   // the boss crew by name (they are not on the court: one of the ballers hanging around brings their call-out)
            who = c.names; size_t k = who.rfind(", "); who = who.substr(0, k) + " & " + who.substr(k + 2);
            return who + " Run This Playground. Beat Them In A Boss Game To Move Up.";
        }
        else { std::string lead = c.ids.empty() ? std::string() : NameOf(c.ids[0]); if (lead.empty()) return c.desc; who = lead + (c.kind == "boss" ? " And His Crew" : " And Two Local Ballers"); }
        size_t a = c.desc.find("Against ");
        if (a == std::string::npos) return c.title + " Against " + who + ".";
        size_t e = c.desc.find('.', a); if (e == std::string::npos) e = c.desc.size();
        return c.desc.substr(0, a + 8) + who + c.desc.substr(e);
    }
    float g_cam[7] = {}; uint64_t g_camAt = 0;
    bool Project(float px, float py, float pz, float& sx, float& sy, float& depth)
    {
        float ex = g_cam[0], ey = g_cam[1], ez = g_cam[2];
        float fx = g_cam[3] - ex, fy = g_cam[4] - ey, fz = g_cam[5] - ez, fl = std::sqrt(fx * fx + fy * fy + fz * fz); if (fl < 1e-4f) return false;
        fx /= fl; fy /= fl; fz /= fl;
        float rx = -fz, rz = fx, rl = std::sqrt(rx * rx + rz * rz); if (rl < 1e-4f) return false; rx /= rl; rz /= rl;   // right = forward x up (y up)
        static const float flip = getenv("NBASH_BLOCK_MARKER_FLIP") ? -1.0f : 1.0f; rx *= flip; rz *= flip;
        float ux = -rz * fy, uy = rz * fx - rx * fz, uz = rx * fy;                                                    // up = right x forward
        float dx = px - ex, dy = py - ey, dz = pz - ez;
        depth = dx * fx + dy * fy + dz * fz; if (depth < 0.4f) return false;
        float t = std::tan((g_cam[6] > 0.05f ? g_cam[6] : 0.54f) * 0.5f);
        sx = 640.0f + (dx * rx + dz * rz) / depth / (t * 16.0f / 9.0f) * 640.0f;
        sy = 360.0f - (dx * ux + dy * uy + dz * uz) / depth / t * 360.0f;
        return sx > -200 && sx < 1480 && sy > -200 && sy < 920;
    }
    int g_near = -1; uint64_t g_posAt = 0;

    // ------------------------------------------------------------------ activities (drills / shootouts)
    enum Act { None, DrillShoot, DrillInside, DrillHandles, Shootout, ShootoutHard, CrewGame };
    Act g_act = None; uint64_t g_actStart = 0; int g_actCount = 0, g_actGoal = 0, g_actSecs = 0;
    int g_actCrew = -1, g_actMode = 0;      // CrewGame: roster line; mode 0 every basket, 1 dunks only, 2 shots only
    void StartCrewGame(int i)
    {
        const Crew& c = g_crews[i]; int n = 7; const char* num = strrchr(c.title.c_str(), ' '); if (num && atoi(num + 1) > 0) n = atoi(num + 1);
        if (c.kind == "boss") n = 15; if (c.kind == "recruit") n = 7;
        g_actMode = c.title.rfind("Dunks", 0) == 0 ? 1 : c.title.rfind("Shots", 0) == 0 ? 2 : 0;
        g_act = CrewGame; g_actCrew = i; g_actStart = NbashMs(); g_actCount = 0; g_actGoal = n; g_actSecs = std::min(180, 30 + 6 * n);
        Toast(c.title + " vs " + Lead(c) + "'s crew - go!");
        Bump();
    }
    void StartAct(Act a)
    {
        g_act = a; g_actStart = NbashMs(); g_actCount = 0;
        switch (a)
        {
            case DrillShoot: g_actGoal = 5; g_actSecs = 60; break;
            case DrillInside: g_actGoal = 3; g_actSecs = 45; break;
            case DrillHandles: g_actGoal = 10; g_actSecs = 30; break;
            case Shootout: g_actGoal = 6; g_actSecs = 60; break;          // Ace's score + 1
            case ShootoutHard: g_actGoal = 9; g_actSecs = 60; break;
            default: break;
        }
        Bump();
    }
    std::string g_actName;
    const char* ActName(Act a) { if (a == CrewGame && g_actCrew >= 0) { { std::string ld = Lead(g_crews[g_actCrew]); size_t sp = ld.rfind(' '); g_actName = g_crews[g_actCrew].title + " VS " + (sp == std::string::npos ? ld : ld.substr(sp + 1)); } for (char& ch : g_actName) ch = (char)toupper((unsigned char)ch); return g_actName.c_str(); } return a == DrillShoot ? "SHOOTING DRILL" : a == DrillInside ? "INSIDE DRILL" : a == DrillHandles ? "HANDLES DRILL" : a == Shootout ? "SHOOTOUT VS ACE" : "ACE'S REMATCH"; }
    void Raise(int attr, int by)
    {
        int before = S.rating[attr]; S.rating[attr] = std::min(Cap(attr), S.rating[attr] + by);
        if (S.rating[attr] > before) { char b[96]; snprintf(b, sizeof b, "%s %d -> %d", kAttr[attr], before, S.rating[attr]); Toast(b); }
    }
    void EndAct(bool won)
    {
        Act a = g_act; g_act = None;
        if (!won) { char b[96]; snprintf(b, sizeof b, "%s over: %d of %d. Try again.", ActName(a), g_actCount, g_actGoal); Toast(b); Bump(); return; }
        if (a == DrillShoot) { S.best[0] = std::max(S.best[0], g_actCount); S.drillsThisChapter++; GiveXp(80, 40, "shooting drill"); Raise(0, 1); }
        if (a == DrillInside) { S.best[1] = std::max(S.best[1], g_actCount); S.drillsThisChapter++; GiveXp(80, 40, "inside drill"); Raise(2, 1); }
        if (a == DrillHandles) { S.best[2] = std::max(S.best[2], g_actCount); S.drillsThisChapter++; S.tricksThisChapter = std::max(S.tricksThisChapter, g_actCount); GiveXp(80, 40, "handles drill"); Raise(4, 1); }
        if (a == CrewGame && g_actCrew >= 0)
        {
            const Crew& c = g_crews[g_actCrew];
            if (S.beaten.size() < g_crews.size()) S.beaten.resize(g_crews.size(), '0');
            S.beaten[g_actCrew] = '1'; S.winsThisChapter++;
            GiveXp(c.xp, c.xp / 2, (c.kind == "recruit" ? "recruited " + Lead(c) : "beat " + Lead(c) + "'s crew").c_str());
            if (c.kind == "recruit") Raise(5, 1);
            if (c.kind == "boss")
            {
                S.bossWins++; S.round++;
                if (S.round > 2) { Toast("You ran this court! The bus is waiting for the next one."); S.court = NextCourt(S.court); }
                else Toast("Round " + std::to_string(S.round + 1) + " - new crews on the court");
            }
            PlaceCrews();
        }
        if (a == Shootout || a == ShootoutHard) { S.best[3] = std::max(S.best[3], g_actCount); S.winsThisChapter++; GiveXp(a == Shootout ? 150 : 250, a == Shootout ? 150 : 250, "beat Ace"); }
        CheckStory(); Save(); Bump();
    }

    // ------------------------------------------------------------------ menus
    enum Menu { Closed, Talk, BuildPick, BuildBoard, Shop, Coach, Challenger, StoryTalk, CrewTalk, Intro, StarPick, JumpPick, StoreCats, StoreItems, PauseMenu, PauseSettings, RecruitPick, PauseTeam, SavePick };

    Menu g_menu = Closed; int g_sel = 0, g_station = -1; std::string g_talk; uint32_t g_talkId = 0;   // who you are talking to (his id: the crew list is rebuilt as people move)
    uint64_t g_talkAt = 0; std::string g_talkBody; uint64_t g_talkDoneAt = 0; bool g_talkSkip = false;
    BlockView g_lastBubble; bool g_haveLast = false; uint64_t g_closeAt = 0;      // the bubble that is closing (exit animation)
    void Open(Menu m, int st) { g_menu = m; g_sel = 0; g_station = st; g_talkBody.clear(); g_closeAt = 0; g_haveLast = false; Bump(); }
    float g_selAnim = 0; uint64_t g_selAnimAt = 0;
    void Close() { if (g_haveLast) g_closeAt = NbashMs(); g_menu = Closed; Bump(); }
    // 11 Dec 2026 (user: multiple profiles, each with multiple saves): the profile / save slot screen, up while the game waits at
    // its storage device question (content.cpp). Stage 0 = profiles (and New Profile), stage 1 = that profile's 10 slots.
    bool g_saveEdit = false; std::string g_saveName;   /* a profile is being renamed (Y on it) */
    int g_saveConfirm = -1;   /* the row X was pressed on once (again = remove it) */
    int g_saveStage = 0; std::string g_saveProfile; std::vector<std::string> g_saveProfiles; std::vector<std::string> g_saveInfo; uint64_t g_saveAt = 0;
    void SaveListRefresh()
    {
        g_saveProfiles = NbashSaveProfiles(); g_saveInfo.clear();
        if (g_saveStage == 1) for (int n = 1; n <= 10; n++) g_saveInfo.push_back(NbashSaveSlotInfo(g_saveProfile, n));
    }
    // ------------------------------------------------------------------ stores (6 Dec 2026, user: a clothing store and a barber shop)
    // Your player is made of the game's own create-a-player parts (data/database/cpsubobjectDB.bin: hash, id, slot, flags, file name):
    // slot 1 head (with the hair), 5 top, 6 shorts, 7 shoes, 8 accessories. The stores swap the part of a slot in the look the game
    // builds your player from (blockmode.cpp hooks sub_821DC080, the look -> model parts step, and asks the game to rebuild him with
    // its own PreviewGear - the outfit changes right there in free roam, tested). What you wear is kept in saves/theblock.txt.
    struct StoreSpot { const char* name; const char* who; float x, z; int kind; };     // kind 0 clothing, 1 barber
    const StoreSpot kStores[2] = { { "LOCKER", "Your locker", 25.5f, -30.6f, 0 }, { "BARBER SHOP", "Fresh Cutz", -34.1f, -9.6f, 1 } };
    // Store items (6 Dec 2026, user: the new shorts and jerseys, socks, shoes, arm wear, headbands): an item is a set of parts
    // (slot, hash). The new NBA kits added to characterModelDB.bin (0x1EB... entries) are worn the way their players wear them:
    // jersey = the cloth top (slot 5) + the jersey piece (slot 8, "...-jersey-msh"); shorts = the hidden shorts base (slot 6) + the
    // shorts piece (slot 8, "...-bcloth-msh"). Socks / sleeves / headbands / leg wear are the players' slot-8 pieces; shoes are the
    // shoe picker's list (game/mods/shoes/shoes.txt). After them come the game's own create-a-player parts (cpsubobjectDB.bin).
    struct StoreItem
    {
        std::string name; std::vector<std::pair<int, uint32_t>> parts;
        std::vector<uint32_t> colours;                                   // the same item in each of its colours (key = its first part)
        std::vector<std::string> colourNames;                            // ("home" / "away" for a team kit; empty = "colour n")
        std::map<uint32_t, std::vector<std::pair<int, uint32_t>>> alts;  // a colour that is a whole other set of parts (team kits)
        std::vector<uint32_t> aliases;                                   // the same piece from other players (a pick saved with one of these still works)
    };
    struct StoreCat { std::string name, one, none; std::vector<StoreItem> items; };
    // (v312, 11 Dec, user: "left / right accessories + swap the created player's own") - arm and leg wear are picked per SIDE (which
    // side a piece is on comes from its mesh: game/mods/theblock/acc_sides.txt), and "My own accessories" takes off what your created
    // player came with. The new categories sit before kCuts; look files written before this (tag v2) had the cut at index 8.
    enum { kJerseys, kShorts, kShoes, kSocks, kArms, kHeadbands, kLegs, kMoreAcc, kArmsR, kLegsR, kOwnAcc, kCuts, kNumCats };
    const uint32_t kOwnOffKey = 0x0000B10C;   // the "take them off" item of kOwnAcc (not a real part)
    const uint32_t kShuffleKey = 0x0000B10D;  // v327: the "random outfit" item at the top of the jerseys (not a real part)
    std::vector<StoreCat> g_cats; std::map<uint32_t, int> g_partSlot; bool g_partsLoaded = false;
    std::map<uint32_t, std::string> g_partName;     // part hash -> mesh / file name (logs)
    std::string PersonLabel(const std::string& code)
    {
        static const std::map<std::string, std::string> k = {
            { "lebron23", "Sixers - James 23" }, { "pg8", "Sixers - George 8" }, { "tm0", "Sixers - Maxey 0" }, { "je21", "Sixers - Embiid 21" },
            { "vj77", "Sixers - Edgecombe 77" }, { "ai3", "Sixers - Iverson 3" }, { "jb7", "Sixers - Brown 7" }, { "jt0", "Celtics - Tatum 0" },
            { "bs55", "Celtics - Scheierman 55" }, { "mb1", "Hornets - Ball 1" }, { "ae5", "Wolves - Edwards 5" }, { "jm3", "Wolves - McDaniels 3" },
            { "ad13", "Bulls - Dosunmu 13" }, { "jbr11", "Knicks - Brunson 11" }, { "kat32", "Knicks - Towns 32" }, { "og8", "Knicks - Anunoby 8" },
            { "mb25", "Knicks - Bridges 25" }, { "jh3", "Knicks - Hart 3" }, { "jc00", "Knicks - Clarkson 00" }, { "sc5", "Spurs - Castle 5" },
            { "df4", "Spurs - Fox 4" }, { "dh2", "Spurs - Harper 2" }, { "vw1", "Spurs - Wembanyama 1" }, { "nj15", "Nuggets - Jokic 15" },
            { "jm27", "Nuggets - Murray 27" }, { "cb0", "Nuggets - Braun 0" }, { "ag32", "Nuggets - Gordon 32" }, { "sga2", "Thunder - Gilgeous-Alexander 2" },
            { "ch7", "Thunder - Holmgren 7" }, { "okc", "Thunder" }, { "den", "Nuggets" }, { "dummy0", "Plain" } };
        auto it = k.find(code); return it == k.end() ? code : it->second;
    }
    std::string TeamOf(const std::string& code) { std::string l = PersonLabel(code); size_t d = l.find(" - "); return d == std::string::npos ? l : l.substr(0, d); }
    std::string ShortName(const std::string& code) { std::string l = PersonLabel(code); size_t d = l.find(" - "); if (d == std::string::npos) return l; std::string n = l.substr(d + 3); size_t sp = n.rfind(' '); return sp == std::string::npos ? n : n.substr(0, sp); }
    void LoadParts()
    {
        if (g_partsLoaded) return; g_partsLoaded = true;
        g_cats.assign(kNumCats, {});
        g_cats[kJerseys] = { "Jerseys", "Jersey", "Your own jersey", {} }; g_cats[kShorts] = { "Shorts", "Shorts", "Your own shorts", {} };
        g_cats[kShoes] = { "Shoes", "Shoes", "Your own shoes", {} }; g_cats[kSocks] = { "Socks", "Socks", "No socks", {} };
        g_cats[kArms] = { "Left arm", "Left arm", "Nothing on the left arm", {} }; g_cats[kHeadbands] = { "Headbands", "Headband", "No headband", {} };
        g_cats[kLegs] = { "Legs / left leg", "Leg wear", "Nothing on the legs", {} }; g_cats[kMoreAcc] = { "More accessories", "Accessory", "None", {} };
        g_cats[kArmsR] = { "Right arm", "Right arm", "Nothing on the right arm", {} }; g_cats[kLegsR] = { "Right leg", "Right leg", "Nothing on the right leg", {} };
        g_cats[kOwnAcc] = { "My own accessories", "My own", "Wearing them", {} };
        { StoreItem off; off.name = "Take them off"; off.parts.push_back({ -1, kOwnOffKey }); g_cats[kOwnAcc].items.push_back(off); }
        std::map<std::string, std::pair<char, int>> sideOf;      // mesh name -> side (L / R / B), length in cm
        if (FILE* sf = fopen("game/mods/theblock/acc_sides.txt", "r")) { char l[200], nm[120], sd; int cm; while (fgets(l, sizeof l, sf)) if (l[0] != '#' && sscanf(l, "%119s %c %d", nm, &sd, &cm) == 3) sideOf[nm] = { sd, cm }; fclose(sf); }
        g_cats[kCuts] = { "Cuts", "Cut", "Your own cut", {} };
        auto readAll = [](const char* path) { std::vector<uint8_t> d; if (FILE* f = fopen(path, "rb")) { fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); d.resize(n > 0 ? n : 0); if (n > 0 && fread(d.data(), 1, n, f) != size_t(n)) d.clear(); fclose(f); } return d; };
        auto be = [](const std::vector<uint8_t>& d, size_t o) { return uint32_t(d[o]) << 24 | uint32_t(d[o + 1]) << 16 | uint32_t(d[o + 2]) << 8 | d[o + 3]; };
        // 1. the new kits and gear (characterModelDB.bin, 276-byte records: hash, id, slot, 2 bytes, mesh name at +14, picture at +78)
        struct M { uint32_t h, slot; std::string mesh, tex; };
        std::vector<M> mods;
        {
            auto d = readAll("game/data/database/characterModelDB.bin");
            for (size_t o = 0; o + 276 <= d.size(); o += 276)
            {
                M m; m.h = be(d, o); m.slot = be(d, o + 8); m.mesh = std::string((const char*)&d[o + 14], strnlen((const char*)&d[o + 14], 60)); m.tex = std::string((const char*)&d[o + 78], strnlen((const char*)&d[o + 78], 60));
                if (m.slot <= 10) g_partSlot[m.h] = int(m.slot);
                g_partName[m.h] = m.mesh + " / " + m.tex;
                if ((m.h >> 20) == 0x1EB) mods.push_back(m);
            }
        }
        auto code = [](const std::string& f) { size_t d = f.find('-'); return d == std::string::npos ? f : f.substr(0, d); };
        auto ver = [](const std::string& f) { size_t d = f.find('-'); return (d != std::string::npos && d + 1 < f.size()) ? f[d + 1] : '0'; };
        auto has = [](const std::string& a, const char* b) { return a.find(b) != std::string::npos; };
        // (user: one Timberwolves jersey, not one per player - and one of each other piece) - one item per team, home / away as its colours
        std::set<std::string> seen;
        auto teamItem = [&](int cat, const std::string& team, char v, const std::vector<std::pair<int, uint32_t>>& parts, const std::string& what)
        {
            StoreItem* it = nullptr; for (auto& x : g_cats[cat].items) if (x.name == team + what) it = &x;
            if (!it) { g_cats[cat].items.push_back({}); it = &g_cats[cat].items.back(); it->name = team + what; }
            std::string vn = v == '0' ? "home" : "away";
            for (auto& n : it->colourNames) if (n == vn) { it->alts[parts[0].second] = parts; return; }   // that team's home (away) is in already (kept for old picks)
            if (it->parts.empty() || v == '0') it->parts = parts;       // shown first: home
            it->colours.push_back(parts[0].second); it->colourNames.push_back(vn); it->alts[parts[0].second] = parts;
        };
        for (auto& m : mods)
            if (m.slot == 5 && has(m.tex, "-tcloth-cm"))
            {   // a new jersey: its top, plus the jersey piece with the same picture when the kit has one
                std::vector<std::pair<int, uint32_t>> parts{ { 5, m.h } };
                for (auto& j : mods) if (j.slot == 8 && has(j.mesh, "-jersey-msh") && j.tex == m.tex) { parts.push_back({ 8, j.h }); break; }
                std::string c = code(m.tex); teamItem(kJerseys, c == "ai3" ? std::string("Sixers classic") : TeamOf(c), ver(m.tex), parts, " jersey");
            }
        for (auto& m : mods)
            if (m.slot == 8 && has(m.mesh, "-bcloth-msh") && has(m.tex, "-bcloth-cm"))
            {   // new shorts: the hidden shorts base with the same picture + the shorts piece
                std::vector<std::pair<int, uint32_t>> parts;
                for (auto& b : mods) if (b.slot == 6 && b.tex == m.tex) { parts.push_back({ 6, b.h }); break; }
                if (parts.empty()) continue;
                parts.push_back({ 8, m.h });
                teamItem(kShorts, TeamOf(code(m.tex)), ver(m.tex), parts, " shorts");
            }
        for (auto& m : mods)
            if (m.slot == 6 && !has(m.mesh, "hidden") && has(m.tex, "-bcloth-cm") && code(m.mesh) == "AllenIverson")
                teamItem(kShorts, "Sixers classic", ver(m.tex), { { 6, m.h } }, " shorts");
        for (int c : { kJerseys, kShorts }) for (auto& it : g_cats[c].items) if (it.colours.size() == 1) { it.colours.clear(); it.colourNames.clear(); }
        { StoreItem sh; sh.name = "Random outfit"; sh.parts.push_back({ -1, kShuffleKey }); g_cats[kJerseys].items.insert(g_cats[kJerseys].items.begin(), sh); }
        seen.clear();
        for (auto& m : mods)
        {
            if (m.slot != 8 || has(m.mesh, "jersey") || has(m.mesh, "bcloth") || has(m.mesh, "acc") || !seen.insert(m.mesh + "|" + m.tex).second) continue;
            int cat = has(m.mesh, "sock") ? kSocks : has(m.mesh, "headband") || has(m.mesh, "-band-") ? kHeadbands
                    : (has(m.mesh, "arm") || has(m.mesh, "wrist") || (has(m.mesh, "sleeve") && !has(m.mesh, "leg"))) ? kArms
                    : (has(m.mesh, "leg") || has(m.mesh, "knee") || has(m.mesh, "thigh") || has(m.mesh, "calf") || has(m.mesh, "pad")) ? kLegs : -1;
            if (cat < 0) continue;
            std::string what = m.mesh.substr(code(m.mesh).size() + 1); size_t e = what.find("-msh"); if (e != std::string::npos) what = what.substr(0, e);
            for (char& c : what) if (c == '-') c = ' ';
            std::string col = has(m.tex, "black") ? "black" : has(m.tex, "green") ? "green" : has(m.tex, "white") ? "white" : "";
            {   // one of each kind: "legs2" = "legs", "kneepad r" = right kneepad ...
                std::string k; for (char c : what) if (!isdigit((unsigned char)c)) k += c;
                while (!k.empty() && k.back() == ' ') k.pop_back();
                auto ends = [&](const char* e) { size_t n = strlen(e); return k.size() > n && k.compare(k.size() - n, n, e) == 0; };
                std::string side; if (ends(" r")) { side = "right "; k.resize(k.size() - 2); } else if (ends(" l")) { side = "left "; k.resize(k.size() - 2); }
                else if (k == "legl") { side = "left "; k = "leg"; } else if (k == "kneer") { side = "right "; k = "knee"; }
                std::string size;
                {   // the side the piece is really on (the names lie: "knee-l" is on the right leg) and, for sleeves, how long it is
                    std::string base = m.mesh; size_t e2 = base.find("-msh"); if (e2 != std::string::npos) base = base.substr(0, e2 + 4);
                    auto sd = sideOf.find(base);
                    if (sd != sideOf.end() && (cat == kArms || cat == kLegs))
                    {
                        char c2 = sd->second.first; int cm = sd->second.second;
                        side = c2 == 'L' ? "left " : c2 == 'R' ? "right " : "";
                        if (c2 == 'R') cat = cat == kArms ? kArmsR : kLegsR;
                        if (cat == kArms || cat == kArmsR) { if (k == "armsleeve" || k == "sleeve") size = cm >= 60 ? ", full arm" : cm >= 42 ? ", long" : ", short"; }
                        else if (c2 != 'B' && (k == "leg" || k == "legsleeve" || k == "knee")) size = cm >= 50 ? ", long" : ", short";
                    }
                    else if (side == "right " && (cat == kArms || cat == kLegs)) cat = cat == kArms ? kArmsR : kLegsR;
                }
                static const std::map<std::string, std::string> nice = { { "legs", "leg sleeves / tights" }, { "legsleeves", "leg sleeves" }, { "legsleeve", "leg sleeve" }, { "kneepads", "kneepads" },
                    { "kneepad", "kneepad" }, { "knee", "knee sleeve" }, { "thigh", "thigh sleeve" }, { "calf", "calf sleeve" }, { "hexpads", "hex pads" }, { "leg", "leg sleeve" },
                    { "armsleeve", "arm sleeve" }, { "armband", "armband" }, { "wrist", "wristband" }, { "sleeve", "arm sleeve" }, { "socks", "socks" }, { "headband", "headband" }, { "band", "headband" }, { "shirt", "undershirt" }, { "tee", "tee" } };
                auto f = nice.find(k); std::string nm = side + (f != nice.end() ? f->second : k) + size; if (!col.empty()) nm += " (" + col + ")";
                if (!nm.empty()) nm[0] = char(toupper((unsigned char)nm[0]));
                bool dup = false; for (auto& x : g_cats[cat].items) if (x.name == nm) { x.aliases.push_back(m.h); dup = true; }
                if (dup) continue;
                StoreItem it; it.parts.push_back({ 8, m.h }); it.name = nm; g_cats[cat].items.push_back(it);
            }
        }
        {   // shoes: the shoe picker's list (names), then the new kits' own shoes
            std::map<uint32_t, std::string> names;
            if (FILE* f = fopen("game/mods/shoes/shoes.txt", "r")) { char l[200]; while (fgets(l, sizeof l, f)) { unsigned h = 0; char nm[160] = {}; if (l[0] != '#' && sscanf(l, "%x|%159[^\r\n]", &h, nm) == 2) names[h] = nm; } fclose(f); }
            for (auto& m : mods) if (m.slot == 7) { StoreItem it; it.parts.push_back({ 7, m.h }); auto n = names.find(m.h); it.name = n != names.end() ? n->second : TeamOf(code(m.tex)) + " shoes" + (ver(m.tex) == '1' ? " (away)" : "");
                bool dup = false; for (auto& x : g_cats[kShoes].items) if (x.name == it.name) dup = true; if (!dup) g_cats[kShoes].items.push_back(it); }
        }
        seen.clear();
        for (auto& m : mods) if (m.slot == 1 && has(m.mesh, "-hair-msh")) { StoreItem it; it.parts.push_back({ 1, m.h }); it.name = ShortName(code(m.mesh)) + "'s cut"; g_cats[kCuts].items.push_back(it); }
        // 2. the game's own create-a-player parts
        {
            auto d = readAll("game/data/database/cpsubobjectDB.bin"); int n[10] = {}; std::map<uint32_t, std::vector<uint32_t>> colourOf;
            for (size_t o = 0; o + 48 < d.size(); o += 4)
            {
                uint32_t h = be(d, o), id = be(d, o + 4), slot = be(d, o + 8); if (!h || id >= 64 || slot > 9) continue;
                const char* nm = (const char*)&d[o + 16]; size_t len = strnlen(nm, 40); if (len < 6 || len >= 40 || !strstr(nm, ".f1")) continue;
                bool ok = true; for (size_t i = 0; i < len; i++) if (nm[i] < 32 || nm[i] > 126) ok = false; if (!ok) continue;
                g_partSlot[h] = int(slot); if (!g_partName.count(h)) g_partName[h] = nm;
                if ((h >> 20) == 0x1EB) continue;     // the new kits' own records (tools/block/blockcpkits.py) - listed above already
                if ((h >> 20) == 0x1EC) { if (o + 632 <= d.size() && !memcmp(&d[o + 620], "COLR", 4)) colourOf[be(d, o + 624)].push_back(h); continue; }   // a colour of a part
                int cat = slot == 5 ? kJerseys : slot == 6 ? kShorts : slot == 7 ? kShoes : slot == 8 ? kMoreAcc : slot == 1 ? kCuts : -1; if (cat < 0) continue;
                StoreItem it; it.parts.push_back({ int(slot), h }); n[slot]++;
                it.name = std::string(slot == 5 ? "Top " : slot == 6 ? "Shorts " : slot == 7 ? "Shoes " : slot == 8 ? "Accessory " : "Cut ") + std::to_string(n[slot]);
                g_cats[cat].items.push_back(it);
            }
            int withColours = 0;
            for (auto& c : g_cats) for (auto& it : c.items) { auto f = colourOf.find(it.parts[0].second); if (f != colourOf.end()) { it.colours = f->second; withColours++; } }
            Log("[store] %d items come in colours\n", withColours);
        }
        Log("[store] items: %zu jerseys, %zu shorts, %zu shoes, %zu socks, %zu arm wear, %zu headbands, %zu leg wear, %zu more accessories, %zu cuts\n",
            g_cats[kJerseys].items.size(), g_cats[kShorts].items.size(), g_cats[kShoes].items.size(), g_cats[kSocks].items.size(), g_cats[kArms].items.size(),
            g_cats[kHeadbands].items.size(), g_cats[kLegs].items.size(), g_cats[kMoreAcc].items.size(), g_cats[kCuts].items.size());
    }
    // what you wear lives with the game's saves in use (NBASH_SAVEDIR, else saves): <dir>/theblock_look.txt
    std::string LookPath() { if (g_careerId) return SaveDir() + "/theblock_look_career" + std::to_string(g_careerId) + ".txt"; return SaveDir() + "/theblock_look.txt"; }
    void SaveLook()
    {
        FILE* f = fopen(LookPath().c_str(), "w"); if (!f) return;
        fprintf(f, "v3 %08x %d", S.lookHead, S.baseAccSeen ? 1 : 0);
        for (uint32_t o : S.base) fprintf(f, " %08x", o); for (uint32_t o : S.baseAcc) fprintf(f, " %08x", o); for (uint32_t o : S.pick) fprintf(f, " %08x", o);
        fprintf(f, "\n"); fclose(f);
    }
    bool g_lookLoaded = false;
    void LoadLook()
    {
        if (g_lookLoaded) return;
        if (!g_careerId) return;      // (which career this is is not known yet: nothing is put on anybody until it is)
        g_lookLoaded = true;
        FILE* f = fopen(LookPath().c_str(), "r"); if (!f) return;
        char tag[8] = {}; unsigned h = 0; int seen = 0;
        if (fscanf(f, "%7s %x %d", tag, &h, &seen) == 3 && (!strcmp(tag, "v2") || !strcmp(tag, "v3")))
        {
            S.lookHead = h; S.baseAccSeen = seen != 0; unsigned o = 0;
            for (uint32_t& x : S.base) { if (fscanf(f, "%x", &o) != 1) break; x = o; }
            for (uint32_t& x : S.baseAcc) { if (fscanf(f, "%x", &o) != 1) break; x = o; }
            for (uint32_t& x : S.pick) { if (fscanf(f, "%x", &o) != 1) break; x = o; }
            if (!strcmp(tag, "v2")) { S.pick[kCuts] = S.pick[8]; S.pick[8] = S.pick[9] = S.pick[10] = 0; }   // (written before the left / right categories: the cut was at 8)
        }
        fclose(f); Log("[store] your look: head %08X\n", S.lookHead);
    }
    int g_storeKind = 0, g_storeCat = 0, g_nearStore = -1;
    // Start menu in free roam (user, 6 Dec 2026): Resume, Locker (anywhere), Jumpshot, Save game, Settings / Quit (the game's own
    // pause screen: controls, sounds, music, quit). g_lockerAnywhere: the locker was opened from it, so walking does not close it.
    int g_vol[3] = { 10, 10, 10 }; bool g_volLoaded = false; std::vector<std::string> g_optReq;   // Settings: music, sound, speech (0..10)
    void LoadVol() { if (g_volLoaded) return; g_volLoaded = true; if (FILE* f = fopen("saves/theblock_settings.txt", "r")) { int a, b, c; if (fscanf(f, "%d %d %d", &a, &b, &c) == 3) { g_vol[0] = a; g_vol[1] = b; g_vol[2] = c; } fclose(f); } }
    void SaveVol() { if (FILE* f = fopen("saves/theblock_settings.txt", "w")) { fprintf(f, "%d %d %d\n", g_vol[0], g_vol[1], g_vol[2]); fclose(f); } }
    void ApplyVol(int i) { static const char* k[3] = { "SetIngameMusicVolume", "SetSFXVolume", "SetPlayerSpeechVolume" }; g_optReq.push_back(std::string("_global.CmdOptions.") + k[i] + "|" + std::to_string(g_vol[i])); }
    bool g_lockerAnywhere = false, g_fromPause = false, g_saveReq = false; uint64_t g_passStartUntil = 0, g_pauseAt = 0;
    int g_prevCat = -1; uint32_t g_prevKey = 0;          // what you are trying on (not bought yet): category and item
    bool g_lookRebuild = false; uint64_t g_lookRebuildAt = 0;
    void RequestRebuild() { g_lookRebuild = true; g_lookRebuildAt = NbashMs(); }
    // an item's key is its first part, or one of that part's colours
    bool IsKeyOf(const StoreItem& it, uint32_t key) { return it.parts[0].second == key || std::find(it.colours.begin(), it.colours.end(), key) != it.colours.end() || it.alts.count(key) || std::find(it.aliases.begin(), it.aliases.end(), key) != it.aliases.end(); }
    uint32_t KeyOf(int cat, int row) { LoadParts(); auto& L = g_cats[cat].items; return (row <= 0 || row > (int)L.size()) ? 0 : L[row - 1].parts[0].second; }
    int RowOfKey(int cat, uint32_t key) { if (!key) return 0; LoadParts(); auto& L = g_cats[cat].items; for (int i = 0; i < (int)L.size(); i++) if (IsKeyOf(L[i], key)) return i + 1; return 0; }
    const StoreItem* ItemOf(int cat, uint32_t key) { if (!key) return nullptr; LoadParts(); for (auto& it : g_cats[cat].items) if (IsKeyOf(it, key)) return &it; return nullptr; }
    int ColourNo(const StoreItem& it, uint32_t key) { for (size_t i = 0; i < it.colours.size(); i++) if (it.colours[i] == key) return int(i) + 1; return 0; }   // 0 = as the game picks it
    void TryOn()
    {   // the row under the cursor, in the colour you wear it in if it is yours
        g_prevCat = g_storeCat; g_prevKey = KeyOf(g_storeCat, g_sel);
        const StoreItem* it = ItemOf(g_storeCat, S.pick[g_storeCat]); if (it && g_prevKey && IsKeyOf(*it, g_prevKey)) g_prevKey = S.pick[g_storeCat];
        RequestRebuild();
    }
    void NextColour(int dir)
    {   // left / right: the colours of the item under the cursor (the game's own pick, then colour 1..n)
        const StoreItem* it = ItemOf(g_storeCat, KeyOf(g_storeCat, g_sel)); if (!it || it->colours.empty()) return;
        bool kit = !it->alts.empty(); int c = (g_prevCat == g_storeCat && IsKeyOf(*it, g_prevKey)) ? ColourNo(*it, g_prevKey) : 0;
        if (kit) { int n = (int)it->colours.size(); int i = std::max(0, c - 1); i = (i + dir + n) % n; g_prevKey = it->colours[i]; }       // a team kit: home / away
        else { int n = (int)it->colours.size() + 1; c = (c + dir + n) % n; g_prevKey = c == 0 ? it->parts[0].second : it->colours[c - 1]; }
        g_prevCat = g_storeCat; RequestRebuild(); Bump();
    }
    int RowCount()
    {
        switch (g_menu)
        {
            case BuildPick: return 4;
            case BuildBoard: return 10;         // 8 attributes + cash in XP + jumpshot
            case Shop: return 10;
            case Coach: return 3;
            case Challenger: return 2;
            case CrewTalk: return 2;
            case RecruitPick: return 1;
            case Intro: return 2;
            case StarPick: return std::max(1, (int)g_stars.size());
            case JumpPick: return std::max(1, (int)g_jumpers.size());
            case SavePick: return g_saveStage == 0 ? (int)g_saveProfiles.size() + 1 : 10;
            case PauseMenu: return 5;
            case PauseSettings: return 4;
            case StoreCats: return kCuts + 2;      // the clothing categories + Jumpshot + Leave
            case StoreItems: { LoadParts(); return 1 + (int)g_cats[g_storeCat].items.size(); }
            default: return 1;
        }
    }
    void Activate()
    {
        switch (g_menu)
        {
            case BuildPick:
            {
                S.build = g_sel; S.identity = 1; S.star.clear(); for (int i = 0; i < 8; i++) { S.rating[i] = kBuilds[g_sel].start[i]; S.capOv[i] = 0; }
                S.points += 10; Save(); Toast(std::string("You are a ") + kBuilds[g_sel].name + ". 10 attribute points to start.");
                LoadStars(); Open(JumpPick, 1); return;      // next screen: the jumpshot (then the Build Board)
            }
            case BuildBoard:
            {
                if (g_sel == 9) { LoadStars(); Open(JumpPick, 0); for (int i = 0; i < (int)g_jumpers.size(); i++) if (g_jumpers[i].hash == S.jumper) g_sel = i; return; }
                if (g_sel == 8) { int n = Unbanked() / 100; if (n <= 0) { Toast("Earn 100 XP for every attribute point."); return; } S.points += n; S.xpBanked += n * 100; Save(); Toast("+" + std::to_string(n) + " attribute points"); return; }
                int a = g_sel, c = Cost(a);
                if (S.rating[a] >= Cap(a)) { Toast(std::string(kAttr[a]) + " is at your potential (" + std::to_string(Cap(a)) + ")"); return; }
                if (S.points < c) { Toast("Not enough points (" + std::to_string(c) + " needed)"); return; }
                S.points -= c; S.rating[a]++; S.spentThisChapter += c; CheckStory(); Save(); Bump(); return;
            }
            case Shop:
            {
                int i = g_sel;
                if (S.owned[i]) { S.equip[i] = !S.equip[i]; if (S.equip[i]) for (int j = 0; j < 10; j++) if (j != i && !strcmp(kItems[j].kind, kItems[i].kind)) S.equip[j] = false; Save(); Bump(); return; }
                if (S.cash < kItems[i].price) { Toast("Not enough cash"); return; }
                S.cash -= kItems[i].price; S.owned[i] = true; S.equip[i] = true; S.boughtThisChapter++;
                for (int j = 0; j < 10; j++) if (j != i && !strcmp(kItems[j].kind, kItems[i].kind)) S.equip[j] = false;
                Toast(std::string("Bought: ") + kItems[i].name); CheckStory(); Save(); return;
            }
            case Coach: Close(); StartAct(g_sel == 0 ? DrillShoot : g_sel == 1 ? DrillInside : DrillHandles); return;
            case Challenger:
                if (g_sel == 0) { Close(); StartAct(S.chapter >= 7 ? ShootoutHard : Shootout); return; }
                Close(); return;
            case Intro:
                if (g_sel == 0) { Open(BuildPick, 0); return; }
                LoadStars(); Open(StarPick, -1); return;
            case StarPick:
            {
                if (g_stars.empty()) { Toast("No player database found"); return; }
                const Star& st = g_stars[std::clamp(g_sel, 0, (int)g_stars.size() - 1)];
                S.identity = 2; S.star = st.name; S.build = -1;
                for (int a = 0; a < 8; a++) { S.rating[a] = std::clamp(st.rating[a], 1, 99); S.capOv[a] = std::min(99, S.rating[a] + 10); }
                S.points += 5; S.jumper = 0; for (auto& j : g_jumpers) if (j.hash == st.hash) S.jumper = st.hash;      // his own jumper when there is one
                Save(); Toast("You are " + st.name + ". 5 attribute points to start.");
                Open(BuildBoard, 0); return;
            }
            case JumpPick:
            {
                if (!g_jumpers.empty()) S.jumper = g_jumpers[std::clamp(g_sel, 0, (int)g_jumpers.size() - 1)].hash;
                Save(); Toast("Jumpshot: " + JumperName());
                if (g_fromPause) { g_fromPause = false; Open(StoreCats, -1); g_sel = kCuts; return; }
                Open(BuildBoard, 0); return;
            }
            case CrewTalk:
                // (5 Dec: the dialog said one name and another joined - the list had been rebuilt under the open dialog) - back to the
                // person the dialog was opened for
                if (g_talkId) for (int k = 0; k < (int)g_crews.size(); k++) if (!g_crews[k].ids.empty() && g_crews[k].ids[0] == g_talkId) { g_station = k; break; }
                if (g_sel == 0 && g_station >= 0)
                {   // story free roam: the real match through the story; practice court: the old timed game
                    if (NbashRoamActive() && g_crews[g_station].kind == "recruit")
                    {   // he joins: his name and tag change, and the pick goes to the game's own Recruit screen once two are picked
                        uint32_t id = g_crews[g_station].ids.empty() ? 0 : g_crews[g_station].ids[0]; std::string nm = g_crews[g_station].names;
                        g_crews[g_station].kind = "joined"; Close();
                        int n = 0; for (auto& c : g_crews) if (c.kind == "joined") n++;
                        (void)n;   // (user: no box after you pick a team mate)
                        NbashStoryRecruitPick(id); return;
                    }
                    if (NbashRoamActive()) { int hub = g_crews[g_station].hubIdx; Close(); NbashStoryRoamAccept(hub); return; }
                    int i = g_station; Close(); StartCrewGame(i); return;
                }
                Close(); return;
            case RecruitPick:
            {   // A: he joins (same as the old "Recruit him"); with two joined the game's own Recruit screen signs them
                if (g_station < 0) { Close(); return; }
                Crew& c = g_crews[g_station];
                if (c.kind == "joined") { Toast(c.names + " is already on your team"); return; }
                uint32_t id = c.ids.empty() ? 0 : c.ids[0]; std::string nm = c.names;
                if (!CanRecruit(id)) return;      // (v292) he runs with another crew: his card is for looking only
                c.kind = "joined"; Close();
                int n = 0; for (auto& o : g_crews) if (o.kind == "joined") n++;
                Toast(nm + " joined your team  (" + std::to_string(n) + " of 2)");
                NbashStoryRecruitPick(id); return;
            }
            case SavePick:
            {
                if (g_saveStage == 0)
                {
                    g_saveProfile = g_sel < (int)g_saveProfiles.size() ? g_saveProfiles[g_sel] : NbashSaveNewProfile();
                    g_saveStage = 1; g_sel = 0; SaveListRefresh();
                    for (int i = 0; i < (int)g_saveInfo.size(); i++) if (!g_saveInfo[i].empty()) { g_sel = i; break; }     // (on the first used slot)
                    Bump(); return;
                }
                int slot = g_sel + 1; std::string prof = g_saveProfile;
                g_menu = Closed; Bump();
                NbashSaveSlotPick(prof, slot); return;
            }
            case PauseMenu:
                switch (g_sel)
                {
                    case 0: Close(); return;
                    case 1: Open(PauseTeam, -1); return;                     // your team's ratings (the game's Team Details, drawn here)
                    case 2: Save(); SaveLook(); g_saveReq = true; Toast("Game saved"); Close(); return;
                    case 3: LoadVol(); Open(PauseSettings, -1); return;      // our own settings (user: the game's mid-game settings must not come up in free roam)
                    case 4:
                    {   // the game's own quit (its pause screen: Quit is the last choice, then its confirmation)
                        Close(); g_passStartUntil = NbashMs() + 6000; NbashScriptPress("G", 150, 900);
                        for (int k = 0; k < 9; k++) NbashScriptPress("V", 120, 220);
                        NbashScriptPress("J", 150, 800); return;
                    }
                }
                return;
            case PauseSettings: if (g_sel == 3) { Open(PauseMenu, -1); g_sel = 3; } return;
            case PauseTeam: Open(PauseMenu, -1); g_sel = 1; return;
            case StoreCats:
            {
                if (g_sel == kCuts) { LoadStars(); g_fromPause = true; Open(JumpPick, 0); for (int i = 0; i < (int)g_jumpers.size(); i++) if (g_jumpers[i].hash == S.jumper) g_sel = i; return; }
                if (g_sel > kCuts) { Close(); return; }
                g_storeCat = g_sel; Open(StoreItems, -1); g_sel = RowOfKey(g_storeCat, S.pick[g_storeCat]);
                TryOn(); return;
            }
            case StoreItems:
            {
                uint32_t key = KeyOf(g_storeCat, g_sel); { const StoreItem* cur = ItemOf(g_storeCat, key); if (cur && g_prevCat == g_storeCat && IsKeyOf(*cur, g_prevKey)) key = g_prevKey; }
                if (g_storeCat == kJerseys && key == kShuffleKey)
                {   // v327 (user: our own player's outfits should have random variations, through the wardrobe): a random jersey, shorts
                    // and shoes, put in your picks like anything you choose yourself - kept, and changed only when you choose again
                    g_rng ^= uint32_t(NbashMs()) * 2654435761u; std::string what; auto want = NewOutfit("", &what);
                    if (!want.empty())
                    {
                        for (auto& [sl, h] : want) if (sl == 5) { S.pick[kJerseys] = h; break; }
                        for (auto& [sl, h] : want) if (sl == 6) { S.pick[kShorts] = h; break; }
                        auto& Sh = g_cats[kShoes].items; if (!Sh.empty() && Rnd() % 3) S.pick[kShoes] = Sh[Rnd() % Sh.size()].parts[0].second;
                        // (a street top / shorts is its own item; a kit's top is the key of its colour)
                        g_prevCat = -1; g_prevKey = 0; SaveLook(); RequestRebuild();
                        const StoreItem* sh = ItemOf(kShoes, S.pick[kShoes]);
                        Toast("Shuffled: " + what + (sh ? " + " + sh->name : std::string()));
                    }
                    int c = g_storeCat; Open(StoreCats, -1); g_sel = c; return;
                }
                S.pick[g_storeCat] = key;
                g_prevCat = -1; g_prevKey = 0; SaveLook(); RequestRebuild();
                const StoreItem* it = ItemOf(g_storeCat, key);
                if (g_storeKind == 1) Toast(it ? "Fresh cut. Looking clean." : "Back to your own cut.");
                else Toast(it ? "Wearing: " + it->name : g_cats[g_storeCat].none);
                if (g_storeKind == 1) Close(); else { int c = g_storeCat; Open(StoreCats, -1); g_sel = c; }
                return;
            }
            case StoryTalk:
                if (S.step == 0 && S.chapter < kChapters - 1) { S.step = 1; Save(); Toast(std::string("New goal: ") + kStory[S.chapter].goal); }
                Close(); return;
            default: Close(); return;
        }
    }
    void Interact(int st)
    {
        switch (st)
        {
            case 0: Open(S.identity == 0 ? Intro : BuildBoard, 0); break;
            case 1: Open(Shop, 1); break;
            case 2: Open(Coach, 2); break;
            case 3: CheckStory(); Open(StoryTalk, 3); break;
            case 4: Open(Challenger, 4); break;
        }
    }
    void Fill(BlockView& v)
    {
        uint64_t now = NbashMs();
        v.hud = true;
        v.hudTitle = "THE BLOCK";
        char b[200];
        snprintf(b, sizeof b, "%s  OVR %d  POT %d  |  XP %d  |  $%d  |  %d pts", WhoAmI().c_str(), Overall(), Potential(), S.xp, S.cash, S.points);
        v.hudLine1 = b;
        if (S.chapter < kChapters) { snprintf(b, sizeof b, "Ch.%d %s: %s", S.chapter + 1, kStory[S.chapter].title, kStory[S.chapter].goal); v.hudLine2 = b; }
        if (NbashRoamActive())
        {   // story free roam: the Homecourt Challenge, nothing of The Block's own progress
            int here = 0; for (auto& oc : g_onCourt) if (Present(oc)) here++;
            v.hudTitle = "HOMECOURT CHALLENGE";
            if (NbashRecruitRoam())
            {
                int n = 0; for (auto& c : g_crews) if (c.kind == "joined") n++;
                v.hudTitle = "PICK TWO RECRUITS";
                snprintf(b, sizeof b, "%d of 2 picked  |  %d recruits around the court", n, (int)g_crews.size()); v.hudLine1 = b;
                v.hudLine2 = "Walk up to a baller and press Y to talk";
            }
            else
            {
                snprintf(b, sizeof b, "%d challenges open  |  %d on the court", (int)g_crews.size(), here); v.hudLine1 = b;
                v.hudLine2 = "Walk up to a baller and press Y";
            }
        }
        if (g_act != None)
        {
            int left = std::max(0, g_actSecs - int((now - g_actStart) / 1000));
            snprintf(b, sizeof b, "%s   %d / %d   0:%02d", ActName(g_act), g_actCount, g_actGoal, left); v.timer = b;
        }
        { float ct_; if (!g_toast.empty() && now - g_toastAt < 3500 && NbashCranePhase(ct_) == 0) v.toast = g_toast; }   // (no notes over the crane shot)
        if (now - g_camAt < 500 && g_menu == Closed)
            for (int i = 0; i < kParkStations; i++)
            {
                if (i == kStoryStation) continue;      // no "Story" spot: the whole mode is the story
                if (NbashRoamActive()) continue;   // story free roam: none of The Block's own stations - only the story's people
                float sx, sy, d; BlockMarker m; m.isNear = i == g_near; m.name = kSt[i].place;
                if (!Project(kSt[i].x, 2.5f, kSt[i].z, sx, sy, d) || sx < 40 || sx > 1240 || sy < 90 || sy > 680)
                {   // off screen: a pointer on the edge of the screen in its direction (behind = bottom)
                    float ex = g_cam[0], ez = g_cam[2], fx = g_cam[3] - ex, fz = g_cam[5] - ez, fl = std::hypot(fx, fz); if (fl < 1e-4f) continue; fx /= fl; fz /= fl;
                    static const float flip = getenv("NBASH_BLOCK_MARKER_FLIP") ? -1.0f : 1.0f;
                    float rx = -fz * flip, rz = fx * flip, dx = kSt[i].x - ex, dz = kSt[i].z - ez;
                    float a = std::atan2(dx * rx + dz * rz, dx * fx + dz * fz);
                    m.x = 640.0f + std::sin(a) * 560.0f; m.y = 390.0f - std::cos(a) * 250.0f; m.scale = 0.5f; m.edge = true;
                    float dist = std::hypot(g_ux - kSt[i].x, g_uz - kSt[i].z); char db[64]; snprintf(db, sizeof db, "%.0f m", dist); m.sub = db;
                    v.markers.push_back(m); continue;
                }
                m.x = sx; m.y = sy; m.scale = std::clamp(9.0f / d, 0.45f, 1.4f);
                float dist = std::hypot(g_ux - kSt[i].x, g_uz - kSt[i].z); m.dist = dist; m.name = kSt[i].npc; m.sub = kSt[i].place;
                for (int k = 0; k < 24; k++) { float a = k * 0.2618f, qx, qy, qd; if (Project(kSt[i].x + 1.3f * std::cos(a), 0.03f, kSt[i].z + 1.3f * std::sin(a), qx, qy, qd)) { m.ring.push_back(qx); m.ring.push_back(qy); } }
                v.markers.push_back(m);
            }
        if (now - g_camAt < 500 && g_menu == Closed && g_act == None)
            for (auto& oc : g_onCourt)
            {   // challengers on the court: a red star for crews, blue for 1-on-1 recruits, gold for the boss; only drawn when on screen
                if (!Present(oc)) continue;
                const Crew& c = g_crews[oc.first]; float sx, sy, d;
                if (!Project(Live(oc).x, 2.3f, Live(oc).z, sx, sy, d) || sx < 40 || sx > 1240 || sy < 90 || sy > 680) continue;
                BlockMarker m; m.isNear = oc.first == g_nearCrew; m.x = sx; m.y = sy; m.scale = std::clamp(9.0f / d, 0.45f, 1.3f);
                m.dist = std::hypot(g_ux - Live(oc).x, g_uz - Live(oc).z);
                m.name = Speaker(c); m.sub = c.kind == "boss" ? "Court boss  -  " + c.title : c.kind == "recruit" ? "1 on 1  -  " + c.title : c.title;
                m.tint = c.kind == "boss" ? 2 : c.kind == "recruit" ? 3 : 1;
                for (int k = 0; k < 24; k++) { float a = k * 0.2618f, qx, qy, qd; if (Project(Live(oc).x + 1.1f * std::cos(a), 0.03f, Live(oc).z + 1.1f * std::sin(a), qx, qy, qd)) { m.ring.push_back(qx); m.ring.push_back(qy); } }
                v.markers.push_back(m);
            }
        if (getenv("NBASH_BLOCK_TAGME") && now - g_camAt < 500)
        {   // test: a tag over your own player (checks the name tags line up with the picture)
            float sx, sy, d; if (Project(g_ux, 2.3f, g_uz, sx, sy, d)) { BlockMarker m; m.isNear = false; m.x = sx; m.y = sy; m.scale = 1; m.name = "ME"; v.markers.push_back(m); }
        }
        if (NbashRoamActive() && now - g_camAt < 500 && g_menu == Closed && g_act == None)
            for (auto& p : g_people)
            {   // story free roam: a name over everyone else on the court (teammates, crew mates, the ballers hanging around)
                bool speaks = false; for (auto& c : g_crews) if (c.speaker == p.id) speaks = true;
                if (speaks) continue;
                std::string n = NameOf(p.id); if (n.empty()) continue;
                float sx, sy, d; if (!Project(p.at.x, 2.3f, p.at.z, sx, sy, d) || sx < 40 || sx > 1240 || sy < 90 || sy > 680) continue;
                BlockMarker m; m.isNear = false; m.x = sx; m.y = sy; m.scale = std::clamp(9.0f / d, 0.45f, 1.3f); m.dist = std::hypot(g_ux - p.at.x, g_uz - p.at.z);
                m.name = n; m.sub = p.rel == 2 ? "Your teammate" : ""; m.tint = p.rel == 2 ? 3 : 0;
                v.markers.push_back(m);
            }
        if (g_menu == Closed && g_near >= 0 && g_near <= 1 && g_act == None && g_nearCrew < 0) v.prompt = std::string("Y   ") + (g_near == 0 ? "Build Board" : "The Shop");
        if (g_menu == Closed && g_act == None && g_nearCrew < 0 && g_nearStore >= 0) v.prompt = std::string("Y   ") + (kStores[g_nearStore].kind ? "Enter the Barber Shop" : "Open your Locker");
        if (g_menu == Closed && g_act == None && (g_nearCrew >= 0 || g_near == 2 || g_near == 4))
        {   // standing with a person: "Y Talk" over his head
            float hx, hz; std::string who;
            if (g_nearCrew >= 0) { for (auto& oc : g_onCourt) if (oc.first == g_nearCrew) { hx = Live(oc).x; hz = Live(oc).z; } who = Speaker(g_crews[g_nearCrew]); }
            else { hx = kSt[g_near].x; hz = kSt[g_near].z; who = kSt[g_near].npc; }
            float sx, sy, d; if (Project(hx, 2.4f, hz, sx, sy, d)) { v.talkHint = true; v.tx = sx; v.ty = sy; v.talkName = who; }
        }
        if (g_menu == Closed) return;
        v.menu = true; v.sel = g_sel; v.rows.clear();
        {   // conversations with a person: a speech bubble over his head
            float ax = 0, az = 0; bool who = false;
            if (g_menu == CrewTalk && g_station >= 0) for (auto& oc : g_onCourt) if (oc.first == g_station) { ax = Live(oc).x; az = Live(oc).z; who = true; }
            if ((g_menu == Coach || g_menu == StoryTalk || g_menu == Challenger) && g_station >= 0 && g_station < 5) { ax = kSt[g_station].x; az = kSt[g_station].z; who = true; }
            if (g_menu == CrewTalk || g_menu == Coach || g_menu == StoryTalk || g_menu == Challenger)
            {
                v.bubble = true; float sx, sy, d;
                if (who && Project(ax, 2.4f, az, sx, sy, d)) { v.anchored = true; v.bx = sx; v.by = sy; }
            }
        }
        auto row = [&](const std::string& l, const std::string& r, bool dim = false) { v.rows.push_back({ l, r, dim }); };
        switch (g_menu)
        {
            case BuildPick:
                v.title = "BUILD BOARD"; v.speaker = "Old Man Lou"; v.body = "First time? Tell me what kind of player you are. That decides how high each part of your game can go.";
                for (auto& bd : kBuilds) row(bd.name, bd.blurb);
                v.footer = "A choose   B leave"; break;
            case BuildBoard:
                v.title = "BUILD BOARD"; v.speaker = "Old Man Lou";
                snprintf(b, sizeof b, "%s  -  overall %d, potential %d.  %d attribute points.  %d XP waiting.", WhoAmI().c_str(), Overall(), Potential(), S.points, Unbanked()); v.body = b;
                for (int a = 0; a < 8; a++) { snprintf(b, sizeof b, "%d / %d   (+1 = %d pt)", S.rating[a], Cap(a), Cost(a)); row(kAttr[a], b, S.rating[a] >= Cap(a)); }
                snprintf(b, sizeof b, "%d points", Unbanked() / 100); row("Cash in XP (100 XP = 1 point)", b, Unbanked() < 100);
                row("Jumpshot", JumperName());
                v.footer = "A spend / cash in   B leave"; break;
            case Shop:
                v.title = "THE SHOP"; v.speaker = "Mo Threads"; snprintf(b, sizeof b, "Fresh gear for the block. You have $%d.", S.cash); v.body = b;
                for (int i = 0; i < 10; i++) { snprintf(b, sizeof b, "%s   %s", kItems[i].kind, S.owned[i] ? (S.equip[i] ? "WEARING" : "owned") : ("$" + std::to_string(kItems[i].price)).c_str()); row(kItems[i].name, b); }
                v.footer = "A buy / wear   B leave"; break;
            case Coach:
                v.title = "TRAINING"; v.speaker = "Coach Reggie"; v.body = "Pick a drill. Finish it and the work shows up in your game.";
                snprintf(b, sizeof b, "make 5 in 60 s  (best %d)  +1 Shooting", S.best[0]); row("Shooting drill", b);
                snprintf(b, sizeof b, "3 finishes at the rim in 45 s  (best %d)  +1 Dunking", S.best[1]); row("Inside drill", b);
                snprintf(b, sizeof b, "10 dribble moves in 30 s  (best %d)  +1 Handles", S.best[2]); row("Handles drill", b);
                v.footer = "A start   B leave"; break;
            case Challenger:
                v.title = "CHALLENGER"; v.speaker = "Ace";
                v.body = S.chapter >= 7 ? "Rematch. I made 8 in a minute. You need 9." : "I made 5 in a minute. Make 6 and you got my respect.";
                row("Take the shootout", S.chapter >= 7 ? "9 makes in 60 s" : "6 makes in 60 s"); row("Not now", "");
                v.footer = "A choose   B leave"; break;
            case Intro:
                v.title = "THE BLOCK"; v.speaker = "Pops";
                v.body = "Every name on this block started somewhere. Who are you going to be? Make your own baller from scratch, or step in as an NBA superstar and take him higher than he has ever been.";
                row("Create a Baller", "pick a build, spend your points");
                row("Select a Superstar", "start as an NBA star, grow past his ratings");
                v.footer = "A choose"; break;
            case StarPick:
            {
                v.title = "SELECT A SUPERSTAR"; v.speaker = "Pops";
                v.body = "You keep his ratings. His potential is 10 more on every attribute (up to 99).";
                int n = (int)g_stars.size(), first = std::clamp(g_sel - 3, 0, std::max(0, n - 8));
                for (int i = first; i < std::min(n, first + 8); i++) { snprintf(b, sizeof b, "%s   OVR %d", g_stars[i].team.c_str(), g_stars[i].ovr); row(g_stars[i].name, b); }
                v.sel = g_sel - first;
                snprintf(b, sizeof b, "%d of %d   A choose   B back", g_sel + 1, n); v.footer = b; break;
            }
            case JumpPick:
            {
                v.title = "PICK A JUMPSHOT"; v.speaker = "Coach Reggie";
                v.body = "Every shooter has a signature. Pick the jumper your player shoots with - you can change it any time at the Build Board.";
                int n = (int)g_jumpers.size(), first = std::clamp(g_sel - 3, 0, std::max(0, n - 8));
                for (int i = first; i < std::min(n, first + 8); i++) row(g_jumpers[i].name, g_jumpers[i].hash == S.jumper ? "CURRENT" : (g_jumpers[i].hash ? "signature jumper" : "the game's own"));
                v.sel = g_sel - first;
                snprintf(b, sizeof b, "%d of %d   A choose   B back", g_sel + 1, n); v.footer = b; break;
            }
            case PauseMenu:
                v.pause = true; v.title = "Pause"; v.body = "";
                v.pop = std::clamp((NbashMs() - g_pauseAt) / 450.0f, 0.0f, 1.0f); if (v.pop < 1) Bump();
                row("Resume", "Back to the block."); row("Team", "Your team's ratings."); row("Save Game", "Save your career, your look and your progress.");
                row("Settings", "Controls, sound, music and camera."); row("Quit Game", "Leave The Block and go back to the main menu.");
                v.footer = "A choose   B resume"; break;
            case PauseTeam:
            {   // 6 Dec 2026 (user: the team stats screen only from the Start menu): you and your two team mates, the game's own order
                v.team = true; v.pause = false; v.title = "Team Details"; LoadStoryData();
                uint32_t ids[3] = {}; int live[3][8] = {}, want[3][8] = {}; bool have[3] = {};
                { uint32_t c0[3] = {}; bool h0[3] = {}; int l0[3][8] = {}; NbashStoryTeam(c0, l0, h0, want, nullptr);    // ids first
                  for (int k = 0; k < 3; k++) { auto it = g_ratings.find(c0[k]); if (it != g_ratings.end()) for (int a = 0; a < 8; a++) want[k][a] = it->second.r[a]; } }
                std::string live_nm[3]; NbashStoryTeam(ids, live, have, want, live_nm);
                int sum[8] = {};
                for (int k = 0; k < 3; k++)
                {
                    if (!ids[k]) continue;
                    auto n = g_names.find(ids[k]); std::string nm = !live_nm[k].empty() ? live_nm[k] : n != g_names.end() ? n->second : "Player " + std::to_string(ids[k]);
                    if (nm.find("cpfirst") != std::string::npos || nm.find("cplast") != std::string::npos) nm = "You";
                    v.teamNames.push_back(nm);
                    std::vector<int> r(8); for (int a = 0; a < 8; a++) r[a] = have[k] ? live[k][a] : want[k][a];
                    if (k == 0 && !have[0])
                    {   // you: The Block's own ratings (the Build Board), in the game's order (its 6th is steals, 8th speed)
                        static const int kFromBlock[8] = { 0, 1, 2, 3, 4, 7, 6, 5 };
                        for (int a = 0; a < 8; a++) r[a] = S.rating[kFromBlock[a]];
                    }
                    for (int a = 0; a < 8; a++) sum[a] += r[a];
                    v.teamVals.push_back(r);
                }
                static const char* kNm[8] = { "SHOOTING", "PASSING", "DUNKING", "BOARDS/BLOCKS", "HANDLES", "STEALS", "POWER", "SPEED" };
                int a1 = 0; for (int a = 1; a < 8; a++) if (sum[a] > sum[a1]) a1 = a;
                int a2 = a1 == 0 ? 1 : 0; for (int a = 0; a < 8; a++) if (a != a1 && sum[a] > sum[a2]) a2 = a;
                v.teamNote = std::string("TEAM STRENGTHS: ") + kNm[a1] + " AND " + kNm[a2];
                v.footer = "B back"; break;
            }
            case RecruitPick:
            {   // 6 Dec 2026 (user: like the locker - he stands on the left of the screen, his stats on the right; no yes / no question)
                v.recruit = true; v.title = "RECRUIT"; int joined = 0;
                for (auto& o : g_crews) if (o.kind == "joined") joined++;
                if (g_station >= 0)
                {
                    const Crew& c = g_crews[g_station]; uint32_t id = c.ids.empty() ? 0 : c.ids[0];
                    auto it = g_ratings.find(id); int t = 0;
                    for (int a = 0; a < 8; a++) { int r = it != g_ratings.end() ? it->second.r[a] : 0; t += r; v.cardLabels.push_back(kAttr[a]); v.cardVals.push_back(r); }
                    v.cardName = c.names; v.cardOvr = (t + 4) / 8;
                    v.cardLocked = c.kind != "joined" && !CanRecruit(id);
                    snprintf(b, sizeof b, "%s  -  %d of 2 picked", c.kind == "joined" ? "On your team" : v.cardLocked ? "Runs with another crew" : "Playground baller", std::min(joined, 2)); v.cardSub = b;
                }
                v.footer = "A recruit   B leave"; break;
            }
            case PauseSettings:
            {
                v.pause = true; v.title = "Settings"; v.pop = 1;
                static const char* nm[3] = { "Music", "Sound", "Speech" };
                for (int i = 0; i < 3; i++) row(nm[i], std::to_string(g_vol[i]));
                row("Back", ""); v.footer = "up / down change   B back"; break;
            }
            case StoreCats:
            {
                LoadParts();
                v.title = "LOCKER"; v.speaker = kStores[0].who;
                v.body = "New kits just came in. Everything you try on shows on you right away - wear what you like.";
                int n = kCuts + 2, first = std::clamp(g_sel - 3, 0, std::max(0, n - 8));
                for (int i = first; i < std::min(n, first + 8); i++)
                {
                    if (i == kCuts) { row("Jumpshot", JumperName()); continue; }
                    if (i == kCuts + 1) { row("Leave", ""); continue; }
                    const StoreItem* it = ItemOf(i, S.pick[i]); std::string r = it ? it->name : "";
                    if (r.size() > 26) r = r.substr(0, 25) + "..";
                    row(g_cats[i].name + "  (" + std::to_string(g_cats[i].items.size()) + ")", r);
                }
                v.sel = g_sel - first;
                v.footer = "A browse   B leave"; break;
            }
            case StoreItems:
            {
                LoadParts(); auto& C = g_cats[g_storeCat]; int n = 1 + (int)C.items.size(), first = std::clamp(g_sel - 3, 0, std::max(0, n - 8));
                { std::string t = C.name; for (char& c : t) c = char(toupper((unsigned char)c)); v.title = g_storeKind == 1 ? "BARBER SHOP" : t; }
                v.speaker = g_storeKind == 1 ? kStores[1].who : std::string("Locker");
                v.body = g_storeKind == 1 ? "Have a seat. Pick a cut - you see it on you as you go. (The classic cuts come with their face shape, so try a few.)"
                                          : "Up / down tries the next one on, left / right changes its colour. A wears it, B puts it back.";
                for (int i = first; i < std::min(n, first + 8); i++)
                {
                    const StoreItem* it = i == 0 ? nullptr : &C.items[i - 1];
                    bool worn = it ? IsKeyOf(*it, S.pick[g_storeCat]) : S.pick[g_storeCat] == 0;
                    std::string r = worn ? "WEARING" : "";
                    if (it && !it->colours.empty() && i == g_sel)
                    {   // the colour you are looking at
                        uint32_t k = (g_prevCat == g_storeCat && IsKeyOf(*it, g_prevKey)) ? g_prevKey : worn ? S.pick[g_storeCat] : it->parts[0].second;
                        int c = ColourNo(*it, k);
                        if (!it->colourNames.empty()) r = "< " + it->colourNames[c ? c - 1 : 0] + " >" + (worn ? "  *" : "");
                        else r = (c ? "< colour " + std::to_string(c) + " of " + std::to_string(it->colours.size()) + " >" : "< colours >") + (worn ? "  *" : "");
                    }
                    row(i == 0 ? C.none : it->name, r);
                }
                v.sel = g_sel - first;
                snprintf(b, sizeof b, "%d of %d   A wear   B back   left/right: colour   LB/RB: 8 at a time", g_sel + 1, n); v.footer = b; break;
            }
            case CrewTalk:
            {
                const Crew& c = g_crews[g_station];
                v.title = c.kind == "boss" ? "BOSS CREW" : c.kind == "recruit" ? "1 ON 1" : "CHALLENGE"; v.speaker = Speaker(c);
                // he says it: a greeting that fits who he is, then the challenge in his words
                static const char* kHiCrew[] = { "You new around here? This is our run.", "Yo, you lost? Nah, I know - you want a game.", "We got next. Unless you think you can take it." };
                static const char* kHiRec[] = { "Heard you got a little game. Show me, one on one.", "Everybody talks. Let's see it - you and me." };
                static const char* kHiBoss[] = { "So you got through my people. Now you got me.", "Whole court's watching. Don't embarrass yourself." };
                int h = int(c.title.size() + c.names.size());
                std::string hi = c.kind == "boss" ? kHiBoss[h % 2] : c.kind == "recruit" ? kHiRec[h % 2] : kHiCrew[h % 3];
                v.body = hi + " " + StoryDesc(c) + " You in?";
                if (NbashRoamActive())
                {   // story free roam: the original challenge, its title and the game's own rules text
                    v.title = c.title; { std::string d = StoryDesc(c); v.body = d.empty() ? c.title : d; }
                    if (c.kind == "recruit") { v.title = "RECRUIT"; row("Recruit him", ""); row("Not right now", ""); v.footer = "A choose   B leave"; break; }
                    row("Accept challenge", ""); row("Not right now", ""); v.footer = "A choose   B leave"; break;
                }
                int n = 7; const char* num = strrchr(c.title.c_str(), ' '); if (num && atoi(num + 1) > 0) n = atoi(num + 1); if (c.kind == "boss") n = 15;
                snprintf(b, sizeof b, "+%d XP  +$%d", c.xp, c.xp / 2); row("Let's run it", b);
                row("Not right now", "");
                v.footer = "A choose   B leave"; break;
            }
            case StoryTalk:
            {
                v.title = "STORY"; v.speaker = "Pops";
                const Chapter& c = kStory[std::min(S.chapter, kChapters - 1)];
                if (S.chapter >= kChapters - 1) v.body = c.talk;
                else if (S.step == 0) v.body = c.talk;
                else { snprintf(b, sizeof b, "Still waiting on you. %s.", c.goal); v.body = b; }
                snprintf(b, sizeof b, "Chapter %d of %d: %s", std::min(S.chapter, kChapters - 1) + 1, kChapters, c.title); row(b, S.step == 0 ? "A  accept" : "");
                v.footer = "A continue   B leave"; break;
            }
            default: break;
        }
    }
    bool g_loaded = false;
    void EnsureLoaded() { if (!g_loaded) { g_loaded = true; Load(); } }
}

// ---------------------------------------------------------------------- called by the rest of the runtime
int NbashBlockViewVersion() { return g_ver.load(); }
bool g_blockActive = false;     // the Block court is up (first tick seen)
bool NbashBlockGetView(BlockView& v)
{
    std::lock_guard lk(g_mx);
    if (g_menu == SavePick)
    {   // the profile / save slot screen (no court is up yet)
        v = BlockView(); v.menu = true; v.saves = true; v.sel = g_sel;
        v.pop = std::clamp((NbashMs() - g_saveAt) / 350.0f, 0.0f, 1.0f); if (v.pop < 1) Bump();
        if (g_saveStage == 0)
        {
            v.title = "Profiles"; v.savesSub = "WHO IS PLAYING?";
            for (auto& p : g_saveProfiles)
            {
                int n = NbashSaveSlotsUsed(p); bool c = g_saveConfirm == (int)v.rows.size(), e = g_saveEdit && g_sel == (int)v.rows.size();
                if (e) { v.rows.push_back({ g_saveName + "_", "A keep   B cancel", false }); v.savesSub = "UP / DOWN LETTER - RIGHT ADD - LEFT ERASE"; }
                else v.rows.push_back({ p, c ? "Remove this profile? Press X again" : n == 1 ? "1 save" : std::to_string(n) + " saves", false });
            }
            v.rows.push_back({ "New Profile", "", false });
            v.footer = "A choose   X remove   Y rename";
        }
        else
        {
            v.title = g_saveProfile; v.savesSub = "PICK A SAVE - AN EMPTY ONE STARTS A NEW STORY";
            for (int n = 0; n < 10; n++) { const std::string& inf = n < (int)g_saveInfo.size() ? g_saveInfo[n] : std::string(); v.rows.push_back({ "Save " + std::to_string(n + 1), inf.empty() ? "Empty" : g_saveConfirm == n ? "Remove this save? Press X again" : inf, inf.empty() }); }
            v.footer = "A choose   X remove   B back";
        }
        return true;
    }
    if (!g_blockActive || NbashMs() - g_posAt > 1500) return false;
    Fill(v);
    if (NbashRoamActive()) { v.markers.clear(); v.hud = false; v.talkName.clear(); }   // 5 Dec (user): story free roam - no name tags, no info strip
    if (v.menu && v.bubble)
    {   // 4 Dec 2026: the line is spoken, not dumped: the bubble pops in (180 ms), the words come in at talking pace (about 16 characters
        // a second faster than speech so it never drags), the replies fade in when he is done. A skips to the end of the line.
        // Voice acting: game/mods/theblock/voice/<id>.wav (id = the line's djb2 hash, logged) plays with the line when it exists, and
        // the words are paced to the length of the recording.
        uint64_t now = NbashMs();
        if (v.body != g_talkBody)
        {
            g_talkBody = v.body; g_talkAt = now; g_talkSkip = false;
            uint32_t h = 5381; for (char c : v.body) h = h * 33 + (unsigned char)c;
            char path[160]; snprintf(path, sizeof path, "game/mods/theblock/voice/%08x.wav", h);
            uint64_t ms = 400 + uint64_t(v.body.size()) * 1000 / 34;        // ~34 characters a second
            if (FILE* f = fopen(path, "rb"))
            {   // WAV: bytes per second at +28, data size at +40 (plain PCM)
                unsigned char hd[44] = {}; size_t got = fread(hd, 1, 44, f); fclose(f);
                uint32_t bps = hd[28] | hd[29] << 8 | hd[30] << 16 | uint32_t(hd[31]) << 24, sz = hd[40] | hd[41] << 8 | hd[42] << 16 | uint32_t(hd[43]) << 24;
                if (got == 44 && bps) ms = uint64_t(sz) * 1000 / bps;
                PlaySoundA(path, nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
                Log("[theblock] voice: %s (%llu ms)\n", path, (unsigned long long)ms);
            }
            else Log("[theblock] line %08x (%s): \"%s\" - record it as %s\n", h, v.speaker.c_str(), v.body.c_str(), path);
            g_talkDoneAt = g_talkAt + 180 + ms;
        }
        if (g_talkSkip) g_talkDoneAt = std::min(g_talkDoneAt, now);
        v.pop = std::clamp((now - g_talkAt) / 180.0f, 0.0f, 1.0f);
        float said = g_talkDoneAt > g_talkAt + 180 ? std::clamp(float(int64_t(now) - int64_t(g_talkAt + 180)) / float(g_talkDoneAt - g_talkAt - 180), 0.0f, 1.0f) : 1.0f;
        v.reveal = now >= g_talkDoneAt ? -1 : int(said * v.body.size());
        v.replies = std::clamp((int64_t(now) - int64_t(g_talkDoneAt)) / 220.0f, 0.0f, 1.0f);
        if (v.replies < 1) Bump();      // keep the overlay redrawing while it animates
        // the highlight slides to the chosen reply (about 90 ms) instead of jumping
        float target = float(v.sel), dtv = std::min(0.05f, (now - g_selAnimAt) / 1000.0f); g_selAnimAt = now;
        if (std::fabs(g_selAnim - target) > 2.5f || v.replies < 0.05f) g_selAnim = target;
        g_selAnim += (target - g_selAnim) * (1.0f - std::exp(-dtv * 28.0f));
        if (std::fabs(g_selAnim - target) < 0.01f) g_selAnim = target; else Bump();
        v.selPos = g_selAnim;
        g_lastBubble = v; g_haveLast = true;
    }
    else if (!v.menu && g_haveLast && g_closeAt)
    {   // the bubble that just closed shrinks away (160 ms); the person stays where he is
        uint64_t now = NbashMs(); float t = (now - g_closeAt) / 160.0f;
        if (t < 1)
        {
            BlockView keep = v; v = g_lastBubble; v.closing = true; v.pop = 1 - t; v.reveal = -1; v.replies = std::max(0.0f, 1 - t * 2);
            v.markers = keep.markers; v.hud = keep.hud; v.hudTitle = keep.hudTitle; v.hudLine1 = keep.hudLine1; v.hudLine2 = keep.hudLine2; v.toast = keep.toast; v.timer = keep.timer; v.prompt.clear(); v.talkHint = false;
            Bump();
        }
        else { g_haveLast = false; g_closeAt = 0; }
    }
    return true;
}
bool NbashBlockMenuOpen() { std::lock_guard lk(g_mx); return g_menu != Closed; }
bool NbashBlockPauseOpen() { std::lock_guard lk(g_mx); return g_menu == PauseMenu || g_menu == PauseSettings || g_menu == PauseTeam; }
std::vector<std::string> NbashBlockTakeOptCalls() { std::lock_guard lk(g_mx); std::vector<std::string> r; r.swap(g_optReq); return r; }
// (v310, 11 Dec: the story itself was never written to the save slot unless you picked Save game - four wins and a boss game were
//  gone after closing the game, while The Block's own file kept the cash) - every time free roam comes up after the hub (a match
//  played, a team signed) the game's profile save runs by itself, 8 s in. Not on the recruit court (its team mates are on loan).
static uint64_t g_autoSaveAt = 0;
bool NbashBlockTakeSaveReq()
{
    std::lock_guard lk(g_mx); bool r = g_saveReq; g_saveReq = false;
    bool NbashRecruitRoam(); extern std::atomic<bool> g_storySession;
    if (!r && g_autoSaveAt && NbashMs() >= g_autoSaveAt)
    {
        g_autoSaveAt = 0;
        if (NbashRoamActive() && !NbashRecruitRoam() && g_storySession.load() && g_menu == Closed) { Save(); SaveLook(); Log("[theblock] autosave: the story is saved to this slot\n"); r = true; }
    }
    return r;
}
// the stores' camera (drivecam.cpp): while a store menu is open, 0 = not open, 1 = upper body (jerseys, headbands, arm wear, cuts), 2 = whole body (shorts, shoes, socks, leg wear)
std::map<uint32_t, std::pair<float, float>> g_facing;   // story free roam: which way each baller faces (unit x, z)
float g_stepX = 0, g_stepZ = 0; bool g_stepWant = false;   // (v286) where you step to when a recruit card opens
// 6 Dec 2026: the recruit card is open - the camera for it (court metres): he stands on the left of the picture, whole body, nobody
// else in the way (user: lock on to HIM). Angles round him are tried, side on first; a spot is skipped when another baller stands at
// the camera or in the line to him; you end up to the right of him (behind the card) when that can be had.
// (v291, 11 Dec 2026: the user still saw backs and sides. Tested in the game: character +0xE0 is his yaw, he faces (cos, -sin) of it,
//  and WRITING it turns him and it holds.) So the card no longer hunts for where his front is: when the card opens the camera spot
//  is picked once - 3.9 m from him on open court, inside the fence, nobody in the way, toward the middle of the court - and he is
//  turned to face it (drivecam.cpp writes his yaw while the card is open). You step to the camera's right, behind the card.
float g_cardDX = 0, g_cardDZ = 1, g_cardDist = 3.9f; int g_cardFor = -1;
static std::string VenueNow(); static bool SegHitsWall(float, float, float, float);
static void PickCardCam(int station)
{
    float rx = 0, rz = 0; bool found = false;
    for (auto& oc : g_onCourt) if (oc.first == station) { rx = Live(oc).x; rz = Live(oc).z; found = true; }
    if (!found) return;
    float bestS = -1e9f;
    static const float kDist[] = { 3.9f, 3.2f, 2.6f };
    for (int di = 0; di < 3; di++)
    for (int ai = 0; ai < 24; ai++)
    {
        float a = ai * 6.2831853f / 24, dx = std::cos(a), dz = std::sin(a), dist = kDist[di];
        float cx = rx + dx * dist, cz = rz + dz * dist;
        float score = -(3.9f - dist) * 3.0f;
        auto blocks = [&](float px, float pz, float r) {
            float vx = rx - cx, vz = rz - cz, L = vx * vx + vz * vz; float t = L > 0 ? std::clamp(((px - cx) * vx + (pz - cz) * vz) / L, 0.0f, 0.9f) : 0;
            return std::hypot(px - (cx + vx * t), pz - (cz + vz * t)) < r; };
        for (auto& oc : g_onCourt) { if (oc.first == station) continue; Spot p = Live(oc); if (blocks(p.x, p.z, 0.8f)) score -= 100; }
        // (v310: other courts have other walls - there the camera spot may not be behind a wall or fence run of that court)
        if (VenueNow() == "hometown_playground") { if (cx < -11.8f || cx > 10.8f || cz > 11.3f || cz < -11.5f) score -= 200; }      // inside the main court's fence
        else if (SegHitsWall(rx, rz, cx + dx * 0.5f, cz + dz * 0.5f)) score -= 200;
        float cl = std::hypot(rx, rz); if (cl > 0.5f) score += 2.0f * (-(rx / cl) * dx - (rz / cl) * dz);   // on the court's middle side of him
        // (behind him from the camera there should be something to see, not the camera looking at a blank stretch: no rule needed)
        if (score > bestS) { bestS = score; g_cardDX = dx; g_cardDZ = dz; g_cardDist = dist; }
    }
    g_cardFor = station;
    // you: to the camera's right of him (camera forward = -d, its right = (dz, -dx)... (-fz, fx) with f = -d), a little behind him
    float sx = g_cardDZ, sz = -g_cardDX;
    g_stepX = rx - g_cardDX * 0.3f + sx * 2.1f; g_stepZ = rz - g_cardDZ * 0.3f + sz * 2.1f; g_stepWant = true;
    Log("[recruit] card for crew %d at %.2f %.2f: camera %.1f m away toward %.2f %.2f; you step to %.2f %.2f\n", station, rx, rz, g_cardDist, g_cardDX, g_cardDZ, g_stepX, g_stepZ);
}
bool NbashBlockRecruitCam(float& ex, float& ez, float& lx, float& lz)
{
    std::lock_guard lk(g_mx); if (g_menu != RecruitPick || g_station < 0) return false;
    float rx = 0, rz = 0; bool found = false;
    for (auto& oc : g_onCourt) if (oc.first == g_station) { rx = Live(oc).x; rz = Live(oc).z; found = true; }
    if (!found) return false;
    if (g_cardFor != g_station) PickCardCam(g_station);
    ex = rx + g_cardDX * g_cardDist; ez = rz + g_cardDZ * g_cardDist;
    float sx = g_cardDZ, sz = -g_cardDX;                       // the camera's right
    lx = rx + sx * 0.75f; lz = rz + sz * 0.75f;                // he stands left of the middle, the card is on the right
    return true;
}
bool NbashBlockRecruitView(float& x, float& z) { float a, b; return NbashBlockRecruitCam(a, b, x, z); }
// drivecam.cpp: the baller whose card is open (player id) and where the camera is - he is turned to face it
uint32_t NbashBlockRecruitFaceCam(float& dx, float& dz)
{
    float ex, ez, lx, lz; if (!NbashBlockRecruitCam(ex, ez, lx, lz)) return 0;
    std::lock_guard lk(g_mx); if (g_station < 0 || g_crews[g_station].ids.empty()) return 0;
    dx = g_cardDX; dz = g_cardDZ; return g_crews[g_station].ids[0];
}
// (v311: in the gym the challenger stood with his back to you while his challenge was on screen) - whoever you are talking to on a
// story court (challenge dialog, crew talk) turns to face you: his id and where you stand
uint32_t NbashBlockTalkFace(float& x, float& z)
{
    std::lock_guard lk(g_mx);
    if (!NbashRoamActive() || (g_menu != Challenger && g_menu != CrewTalk && g_menu != StoryTalk) || g_station < 0 || g_station >= (int)g_crews.size()) return 0;
    const Crew& c = g_crews[g_station]; x = g_ux; z = g_uz;
    return c.speaker ? c.speaker : c.ids.empty() ? 0 : c.ids[0];
}
int NbashBlockStoreView() { std::lock_guard lk(g_mx); if (g_menu == StoreCats) return 2; if (g_menu != StoreItems) return 0; return (g_storeCat == kShorts || g_storeCat == kShoes || g_storeCat == kSocks || g_storeCat == kLegs || g_storeCat == kLegsR) ? 2 : 1; }
// stores: blockmode.cpp asks whether to rebuild your player now (it calls the game's PreviewGear), and passes every look the game
// turns into model parts (17 part hashes); mine = this build was asked for by the stores (it is your player for sure)
bool NbashBlockTakeLookRebuild()
{
    std::lock_guard lk(g_mx);
    if (!g_lookRebuild || NbashMs() < g_lookRebuildAt) return false;
    static uint64_t last = 0; if (NbashMs() - last < 200) return false;       // no faster than 5 a second while you scroll
    last = NbashMs(); g_lookRebuild = false; return true;
}
static uint64_t g_lookAppliedAt = 0;     // when your look last went through a build of your player (v319)
void NbashBlockLookRetry() { std::lock_guard lk(g_mx); g_lookRebuild = true; g_lookRebuildAt = NbashMs() + 250; }
// v325 (12 Dec 2026, user: "the ballers are naked in the game the clothes should be randomized"): every street baller the story builds
// (crews, recruits, the extra players) comes with the same bare-chest top, B734BEEF. Anyone but you who wears it gets an outfit from
// the stores - a top and shorts, mostly of one team, home or away - picked from his own head part, so he wears the same clothes every
// time he is built. (Called with g_mx held, parts loaded.)
static std::string KitCodeOfPart(uint32_t h); static std::string MyKitCodeLocked();
// the outfit pools: team kits (with their jersey piece) and, where they load, the game's own create-a-player tops and shorts
static std::vector<const StoreItem*> g_poolTop, g_poolShorts, g_poolStreetTop, g_poolStreetShorts; static bool g_poolsMade = false;
static void MakePools()
{
    if (g_poolsMade) return; g_poolsMade = true;
    auto kit = [](const StoreItem& it, const char* what) { return it.name.size() > strlen(what) && it.name.compare(it.name.size() - strlen(what), strlen(what), what) == 0 && (it.parts[0].second >> 20) == 0x1EB; };
    for (auto& it : g_cats[kJerseys].items)       // (only kits with their jersey piece: the Sixers classic top alone shows as a bare chest)
    {
        if (kit(it, " jersey"))
        {
            bool piece = false; for (auto& pr : it.parts) if (pr.first == 8) piece = true;
            for (auto& [k, alt] : it.alts) { bool p2 = false; for (auto& pr : alt) if (pr.first == 8) p2 = true; if (!p2) piece = false; }
            if (piece) g_poolTop.push_back(&it);
        }
        else if (it.parts.size() == 1 && it.parts[0].first == 5 && (it.parts[0].second >> 20) != 0x1EB && it.parts[0].second != 0xB734BEEFu) g_poolStreetTop.push_back(&it);
    }
    for (auto& it : g_cats[kShorts].items)
    {
        if (kit(it, " shorts")) g_poolShorts.push_back(&it);
        else if (it.parts.size() == 1 && it.parts[0].first == 6 && (it.parts[0].second >> 20) != 0x1EB) g_poolStreetShorts.push_back(&it);
    }
    Log("[look] outfit pools: %zu team jerseys, %zu team shorts, %zu of the game's own tops, %zu of its own shorts\n", g_poolTop.size(), g_poolShorts.size(), g_poolStreetTop.size(), g_poolStreetShorts.size());
}
static std::vector<std::pair<int, uint32_t>> PartsOf(const StoreItem& it, int colour)
{
    if (!it.alts.empty() && !it.colours.empty()) { auto a = it.alts.find(it.colours[size_t(colour) % it.colours.size()]); if (a != it.alts.end()) return a->second; }
    auto p = it.parts; if (!it.colours.empty() && (it.parts[0].second >> 20) == 0x1EB) p[0].second = it.colours[size_t(colour) % it.colours.size()]; return p;   // (the game's own items: their base colour only)
}
// v327 (user: "store the selections so characters do not change outfits"): every baller's outfit is kept in the save folder,
// theblock_outfits.txt - "<head part> <slot>:<part> ..." - made once, the first time he is built, and put on him every time after
static std::map<uint32_t, std::vector<std::pair<int, uint32_t>>> g_outfits; static std::string g_outfitsFor;
static std::string OutfitPath() { return SaveDir() + "/theblock_outfits.txt"; }
static void LoadOutfits()
{
    std::string p = OutfitPath(); if (p == g_outfitsFor) return; g_outfitsFor = p; g_outfits.clear();
    if (FILE* f = fopen(p.c_str(), "r"))
    {
        char ln[512];
        while (fgets(ln, sizeof ln, f))
        {
            if (ln[0] == '#') continue; char* t = strtok(ln, " \t\r\n"); if (!t) continue; uint32_t head = uint32_t(strtoul(t, nullptr, 16));
            std::vector<std::pair<int, uint32_t>> parts; while ((t = strtok(nullptr, " \t\r\n"))) { int sl = 0; unsigned h = 0; if (sscanf(t, "%d:%x", &sl, &h) == 2) parts.push_back({ sl, h }); }
            if (head && !parts.empty()) g_outfits[head] = parts;
        }
        fclose(f);
    }
    Log("[look] %zu ballers' outfits kept in %s\n", g_outfits.size(), p.c_str());
}
static void SaveOutfit(uint32_t head, const std::vector<std::pair<int, uint32_t>>& parts)
{
    g_outfits[head] = parts;
    if (FILE* f = fopen(OutfitPath().c_str(), "a")) { fprintf(f, "%08x", head); for (auto& [sl, h] : parts) fprintf(f, " %d:%08x", sl, h); fprintf(f, "\n"); fclose(f); }
}
static bool StreetClothesOn() { static uint64_t at = 0; static bool on = true; if (NbashMs() - at > 2000) { at = NbashMs(); on = GetFileAttributesA("nbash_nostreetclothes") == INVALID_FILE_ATTRIBUTES; } return on; }
uint32_t g_rng = 0x9E3779B9u;
static uint32_t Rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
// a new outfit: a team kit (jersey + its shorts, mostly), or the game's own top and shorts
static std::vector<std::pair<int, uint32_t>> NewOutfit(const std::string& notKit, std::string* what)
{
    MakePools(); std::vector<std::pair<int, uint32_t>> want;
    bool street = StreetClothesOn() && !g_poolStreetTop.empty() && !g_poolStreetShorts.empty() && (g_poolTop.empty() || Rnd() % 2 == 0);
    if (street)
    {
        const StoreItem* t = g_poolStreetTop[Rnd() % g_poolStreetTop.size()]; const StoreItem* h = g_poolStreetShorts[Rnd() % g_poolStreetShorts.size()];
        want = PartsOf(*t, 0); auto ws = PartsOf(*h, 0); want.insert(want.end(), ws.begin(), ws.end());
        if (what) *what = t->name + " + " + h->name;
        return want;
    }
    if (g_poolTop.empty() || g_poolShorts.empty()) return want;
    const StoreItem* top = g_poolTop[Rnd() % g_poolTop.size()]; int colour = int(Rnd() % 8);
    for (int tries = 0; tries < 12 && !notKit.empty(); tries++)
    {   // never the kit you wear (same team, same colour)
        auto p = PartsOf(*top, colour); std::string c; for (auto& pr : p) if (pr.first == 5) c = KitCodeOfPart(pr.second);
        if (c != notKit) break;
        if (tries & 1) top = g_poolTop[Rnd() % g_poolTop.size()]; else colour++;
    }
    const StoreItem* shorts = nullptr;
    std::string team = top->name; size_t sp = team.rfind(" jersey"); if (sp != std::string::npos) team = team.substr(0, sp); else team.clear();
    if (!team.empty() && Rnd() % 4 != 0) for (auto* h : g_poolShorts) if (h->name == team + " shorts") shorts = h;
    if (!shorts) shorts = g_poolShorts[Rnd() % g_poolShorts.size()];
    want = PartsOf(*top, colour); auto ws = PartsOf(*shorts, colour); want.insert(want.end(), ws.begin(), ws.end());
    if (what) *what = top->name + " + " + shorts->name + " (" + (colour % 2 ? "away" : "home") + ")";
    return want;
}
static void PutOn(uint32_t* w, const std::vector<std::pair<int, uint32_t>>& want)
{
    std::vector<uint32_t> acc;
    for (auto& [sl, h] : want)
    {
        if (sl == 8) { acc.push_back(h); continue; }
        for (int i = 0; i < 17; i++) { auto it = g_partSlot.find(w[i]); if (it != g_partSlot.end() && it->second == sl) { w[i] = h; break; } }
    }
    // the jersey / shorts pieces go in first; his own accessories keep the places left
    std::vector<uint32_t> own; for (int i = 8; i < 17; i++) { auto it = g_partSlot.find(w[i]); if (w[i] && it != g_partSlot.end() && it->second == 8) { own.push_back(w[i]); w[i] = 0; } }
    for (uint32_t a : own) if (std::find(acc.begin(), acc.end(), a) == acc.end()) acc.push_back(a);
    size_t k = 0; for (int i = 8; i < 17 && k < acc.size(); i++) if (!w[i]) w[i] = acc[k++];
}
static bool DressBaller(uint32_t* w)
{
    constexpr uint32_t kBareTop = 0xB734BEEFu;
    int topAt = -1; for (int i = 0; i < 17; i++) { auto it = g_partSlot.find(w[i]); if (it != g_partSlot.end() && it->second == 5) { topAt = i; break; } }
    if (topAt < 0 || w[topAt] != kBareTop) return false;
    LoadOutfits();
    uint32_t head = w[3]; auto have = g_outfits.find(head);
    if (have != g_outfits.end()) { PutOn(w, have->second); return true; }
    g_rng ^= head * 2654435761u ^ uint32_t(NbashMs());
    // (user: "avoid identical outfits") - a top nobody else wears yet, as long as there are any left
    std::set<uint32_t> used; for (auto& [h, ps] : g_outfits) for (auto& [sl, p] : ps) if (sl == 5) used.insert(p);
    std::string what; std::vector<std::pair<int, uint32_t>> want;
    for (int tries = 0; tries < 30; tries++)
    {
        want = NewOutfit(MyKitCodeLocked(), &what); if (want.empty()) return false;
        uint32_t top = 0; for (auto& [sl, p] : want) if (sl == 5) top = p;
        if (!used.count(top)) break;
    }
    SaveOutfit(head, want); PutOn(w, want);
    Log("[look] baller with head %08X gets his outfit for good: %s\n", head, what.c_str());
    return true;
}
bool NbashBlockLookApply(uint32_t* w, bool mine)
{
    std::lock_guard lk(g_mx); EnsureLoaded(); LoadLook(); LoadParts();
    {   // v325 research: what every built player wears (first 40 builds)
        static int n = 0; if (n++ < 40) { std::string t; char b[200]; for (int i = 0; i < 17; i++) { if (!w[i]) continue; auto sl = g_partSlot.find(w[i]); auto nm = g_partName.find(w[i]);
            snprintf(b, sizeof b, " [%d:%08X s%d %s]", i, w[i], sl == g_partSlot.end() ? -1 : sl->second, nm == g_partName.end() ? "?" : nm->second.c_str()); t += b; }
            Log("[look] build%s:%s\n", mine ? " (yours, stores)" : "", t.c_str()); }
    }
    auto effective = [&](int cat) -> const StoreItem* { uint32_t key = (cat == g_prevCat) ? g_prevKey : S.pick[cat]; return ItemOf(cat, key); };
    const StoreItem* cut = effective(kCuts); uint32_t cutPick = S.pick[kCuts];
    // a build the stores asked for is your player for sure: his own head part is how he is known in every other build (a new career
    // with a different head takes over). The game writes the look it built back into your player's record, so after a cut his
    // record carries the cut's head.
    if (mine && w[3] && w[3] != S.lookHead && w[3] != cutPick) { S.lookHead = w[3]; for (uint32_t& o : S.base) o = 0; S.baseAccSeen = false; SaveLook(); Log("[store] your player: head part %08X\n", w[3]); }
    if (S.lookHead && !mine && w[3] != S.lookHead && (!cutPick || w[3] != cutPick)) return DressBaller(w);
    if (!S.lookHead || (w[3] != S.lookHead && (!cutPick || w[3] != cutPick))) return false;
    {   // your own parts, the first time they are seen (before anything from the stores is on him)
        bool got = false, any = false; for (uint32_t pk : S.pick) if (pk) any = true;
        // v315 (11 Dec 2026, a new 6'10" centre stood naked): when something was already picked before his own parts were ever seen, the
        // own parts were never taken down - the top and shorts were swapped for the hidden bases but the jersey / shorts pieces (which
        // ride with the accessories) were never put on. His own parts are still told apart: the stores' parts are all 0x1EB... records.
        auto storePart = [](uint32_t h) { return (h >> 20) == 0x1EB || (h >> 20) == 0x1EC; };
        for (int i = 0; i < 17; i++) { auto it = g_partSlot.find(w[i]); if (it == g_partSlot.end()) continue; int sl = it->second;
            if ((sl == 1 || sl == 5 || sl == 6 || sl == 7) && !S.base[sl] && (!any || !storePart(w[i]))) { S.base[sl] = w[i]; got = true; } }
        if (!S.baseAccSeen) { S.baseAccSeen = true; int k = 0; for (int i = 8; i < 17 && k < 9; i++) if (w[i] && g_partSlot.count(w[i]) && g_partSlot[w[i]] == 8 && !(any && storePart(w[i]))) S.baseAcc[k++] = w[i]; got = true; }
        if (got) { SaveLook(); Log("[store] your own parts: head %08X top %08X shorts %08X shoes %08X\n", S.base[1], S.base[5], S.base[6], S.base[7]); }
    }
    bool changed = false;
    uint32_t slotWant[10] = {}; for (int sl = 0; sl < 10; sl++) slotWant[sl] = S.base[sl];
    const bool ownOff = ((kOwnAcc == g_prevCat) ? g_prevKey : S.pick[kOwnAcc]) == kOwnOffKey;      // "My own accessories: take them off"
    std::vector<uint32_t> accWant;      // (v315: what you picked goes on FIRST - jersey and shorts pieces before anything - and your own accessories fill what is left of the 9 places; a baller with 8 own accessories lost his jersey piece otherwise)
    for (int c = 0; c < kNumCats; c++)
        if (const StoreItem* it = effective(c))
        {
            uint32_t key = (c == g_prevCat) ? g_prevKey : S.pick[c];
            auto alt = it->alts.find(key); const auto& parts = alt != it->alts.end() ? alt->second : it->parts;
            for (size_t pi = 0; pi < parts.size(); pi++)
            {
                auto pr = parts[pi]; if (pi == 0 && key && alt == it->alts.end()) pr.second = key;     // in the colour you picked
                if (pr.first == 8) { if (std::find(accWant.begin(), accWant.end(), pr.second) == accWant.end()) accWant.push_back(pr.second); }
                else if (pr.first >= 0 && pr.first < 10) slotWant[pr.first] = pr.second;
            }
        }
    if (!ownOff) for (uint32_t a : S.baseAcc) if (a && std::find(accWant.begin(), accWant.end(), a) == accWant.end()) accWant.push_back(a);
    for (int slot : { 1, 5, 6, 7 })
    {
        uint32_t h = slotWant[slot]; if (!h) continue;
        for (int i = 0; i < 17; i++) { auto it = g_partSlot.find(w[i]); if (it != g_partSlot.end() && it->second == slot) { if (w[i] != h) { w[i] = h; changed = true; } break; } }
    }
    if (S.baseAccSeen)
    {   // accessories: your own ones, plus the store's (jersey and shorts pieces, socks, sleeves, headband ...)
        uint32_t nw[17]; memcpy(nw, w, sizeof nw); size_t k = 0;
        for (int i = 8; i < 17; i++) { auto it = g_partSlot.find(nw[i]); if (nw[i] && (it == g_partSlot.end() || it->second != 8)) continue; nw[i] = 0; }       // drop the accessories...
        for (int i = 8; i < 17 && k < accWant.size(); i++) if (!nw[i]) nw[i] = accWant[k++];                                                                    // ...and put back the right ones
        if (k < accWant.size()) { static int nw2 = 0; if (nw2++ < 5) Log("[store] %zu accessories do not fit (9 at most)\n", accWant.size() - k); }
        if (memcmp(nw, w, sizeof nw)) { memcpy(w, nw, sizeof nw); changed = true; }
    }
    {   // research (11 Dec): file "nbash_wtest" = "<index> <hex part>" forces one entry of your player's part list (why do the pieces not draw on one preset?)
        static uint64_t at = 0; static int wi = -1; static uint32_t wh = 0; uint64_t n = GetTickCount64();
        if (n - at > 1000) { at = n; wi = -1; if (FILE* f = fopen("nbash_wtest", "r")) { if (fscanf(f, "%d %x", &wi, &wh) != 2) wi = -1; fclose(f); } }
        if (wi >= 0 && wi < 17 && w[wi] != wh) { w[wi] = wh; changed = true; }
    }
    g_lookAppliedAt = NbashMs();
    if (changed) { static int nl = 0; if (nl++ < 12) Log("[store] look put on: top %08X shorts %08X shoes %08X | accessories %08X %08X %08X %08X %08X %08X %08X %08X %08X\n", w[5], w[6], w[7], w[8], w[9], w[10], w[11], w[12], w[13], w[14], w[15], w[16]); }
    return changed;
}
// saved court choice for the autopilot (bus stop); -1 = no save yet
// actiontrace.cpp: the create-a-player photo was taken - a new career begins. What the last career wore and owned is let go at once
// (so nothing of it is put on the new player), and the new career's files start empty once its player is seen.
void NbashBlockNewCareer()
{
    std::lock_guard lk(g_mx);
    if (!g_newCareer) Log("[theblock] new career: The Block starts from nothing for it\n");
    g_newCareer = true; g_careerId = 0; int court = S.court; S = State(); S.court = court; g_loaded = true; g_lookLoaded = false; g_prevCat = -1; g_prevKey = 0;
}
// drivecam.cpp: your created player in the story (player id 900-999) - the career The Block's files belong to
void NbashBlockCareer(uint32_t id)
{
    extern std::atomic<bool> g_storySession; if (!g_storySession.load() || id < 900 || id >= 1000) return;
    std::lock_guard lk(g_mx);
    if (id == g_careerId && !g_newCareer) return;
    bool fresh = g_newCareer; g_newCareer = false;
    auto exists = [](const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; };
    int court = S.court; S = State(); S.court = court; g_loaded = true; g_lookLoaded = false;
    g_careerId = id;
    if (fresh)
    {   // (an older career that used this player's place: its files are kept aside as .old, not read again)
        for (const std::string& p : { SavePath(), LookPath() }) if (exists(p)) MoveFileExA(p.c_str(), (p + ".old").c_str(), MOVEFILE_REPLACE_EXISTING);
        S.baller = (int)id; Save(); SaveLook(); g_lookLoaded = true;
        Log("[theblock] career %u is new: cash %d, nothing bought, your own clothes\n", id, S.cash);
    }
    else
    {
        if (exists(SavePath())) { Load(); S.court = court; if (S.baller != (int)id) { S.baller = (int)id; Save(); } }
        else { g_careerId = 0; Load(); g_careerId = id; S.court = court; S.baller = (int)id; Save(); Log("[theblock] career %u: carried over from the old single save\n", id); }   // (the career played before this build)
        if (exists(LookPath())) LoadLook();
        else
        {   // the old single look file belongs to the career played before this build: it moves to this career, once
            std::string legacy = SaveDir() + "/theblock_look.txt";
            if (exists(legacy)) { MoveFileExA(legacy.c_str(), LookPath().c_str(), MOVEFILE_REPLACE_EXISTING); LoadLook(); Log("[theblock] career %u: the old look file is now this career's\n", id); }
            else { g_lookLoaded = true; SaveLook(); }
        }
        Log("[theblock] career %u loaded: cash %d, xp %d\n", id, S.cash, S.xp);
    }
    bool any = false; for (uint32_t o : S.pick) if (o) any = true;
    if (any) { g_lookRebuild = true; g_lookRebuildAt = NbashMs() + 1500; }
    Bump();
}
int NbashBlockBaller() { const char* e = getenv("NBASH_BLOCK_BALLER"); if (e && *e) return atoi(e); std::lock_guard lk(g_mx); EnsureLoaded(); return S.baller; }
void NbashBlockSetBaller(int id)
{   // (v310, 11 Dec: in the boss match the game handed its controller class to a team mate for a moment and he became "the story
    //  baller") - once your created player (900-999) is known, nobody else takes his place
    std::lock_guard lk(g_mx); EnsureLoaded();
    if ((id < 900 || id >= 1000) && ((S.baller >= 900 && S.baller < 1000) || g_careerId)) return;
    if (S.baller != id) { S.baller = id; Save(); Log("[theblock] story baller is player %d\n", id); }
}
int NbashBlockSavedCourt() { std::lock_guard lk(g_mx); EnsureLoaded(); FILE* f = fopen(SavePath().c_str(), "r"); if (f) fclose(f); return f ? S.court : -1; }

// every camera frame on the Block court
void NbashBlockTick(float ux, float uz)
{
    std::lock_guard lk(g_mx);
    EnsureLoaded();
    if (!g_blockActive) { g_blockActive = true; Log("[theblock] on the court - stations open\n"); }
    g_ux = ux; g_uz = uz; g_posAt = NbashMs();
    LoadStations();
    {
        static uint64_t lastChk = 0;
        if (g_posAt - lastChk > 300)
        {
            lastChk = g_posAt;
            if (FILE* f = fopen("nbash_setstation", "r"))
            {
                int i = -1; if (fscanf(f, "%d", &i) != 1) i = -1; fclose(f); DeleteFileA("nbash_setstation");
                if (i >= 0 && i < 5) { kSt[i].x = ux; kSt[i].z = uz; SaveStations(); Toast(std::string(kSt[i].place) + " moved here"); Log("[theblock] station %d (%s) set to %.2f %.2f\n", i, kSt[i].place, ux, uz); }
            }
            if (FILE* f = fopen("nbash_crewhere", "r")) { fclose(f); DeleteFileA("nbash_crewhere"); kCourtSpots[0] = { ux, uz }; PlaceCrews(); Bump(); Log("[theblock] test: first court spot moved to %.2f %.2f\n", ux, uz); }
            if (FILE* f = fopen("nbash_where", "r")) { fclose(f); DeleteFileA("nbash_where"); Log("[theblock] player at court %.2f %.2f\n", ux, uz); }
        }
    }
    int nearIdx = -1; float best = kReach;
    for (int i = 0; i < kParkStations; i++) { if (i == kStoryStation || NbashRoamActive()) continue; float d = std::hypot(ux - kSt[i].x, uz - kSt[i].z); if (d < best) { best = d; nearIdx = i; } }
    if (nearIdx != g_near) { g_near = nearIdx; Bump(); }
    {   // the store doors (free roam, Hometown Park)
        int ns = -1; float bs = 2.6f;
        std::string envNow; { std::lock_guard lk2(g_envMx); envNow = g_env; }
        // (v312: the gym has a locker too - other courts get theirs from game/mods/theblock/stores_<court>.txt, "kind x z" per line,
        //  kind 0 = locker, 1 = barber; Hometown's two doors stay where they are)
        static std::string storesFor = "?"; static float sp[2][2]; static bool sOn[2];
        if (envNow != storesFor)
        {
            storesFor = envNow; sOn[0] = sOn[1] = false;
            if (envNow.find("hometown_playground") != std::string::npos) for (int i = 0; i < 2; i++) { sp[i][0] = kStores[i].x; sp[i][1] = kStores[i].z; sOn[i] = true; }
            else if (FILE* sf = fopen(("game/mods/theblock/stores_" + envNow + ".txt").c_str(), "r"))
            { char l[160]; int kd; float x, z; while (fgets(l, sizeof l, sf)) if (l[0] != '#' && sscanf(l, "%d %f %f", &kd, &x, &z) == 3 && kd >= 0 && kd < 2) { sp[kd][0] = x; sp[kd][1] = z; sOn[kd] = true; } fclose(sf); }
            Log("[store] %s: locker %s, barber %s\n", envNow.c_str(), sOn[0] ? "here" : "none", sOn[1] ? "here" : "none");
        }
        if (NbashRoamActive())
            for (int i = 0; i < 2; i++) { if (!sOn[i]) continue; float d = std::hypot(ux - sp[i][0], uz - sp[i][1]); if (d < bs) { bs = d; ns = i; } }
        if (ns != g_nearStore) { g_nearStore = ns; Bump(); }
        if (g_menu != StoreCats && g_menu != StoreItems) g_lockerAnywhere = false;
        if ((g_menu == StoreCats || g_menu == StoreItems) && ns < 0 && !g_lockerAnywhere)
        {   // walked out: what you were trying on goes back
            if (g_prevCat >= 0) { g_prevCat = -1; g_prevKey = 0; RequestRebuild(); }
            Close();
        }
        static bool roamWas = false; bool roamNow = NbashRoamActive();
        if (roamNow && !roamWas) { LoadLook(); bool any = false; for (uint32_t o : S.pick) if (o) any = true; if (any && NbashMs() - g_lookAppliedAt > 20000) { g_lookRebuild = true; g_lookRebuildAt = NbashMs() + 100; } }   /* (v319: only when the court's own build of you did not already come out dressed) */   // your look, as free roam comes up (v318: it used to wait 4 s - you ran your first steps in the story's stock outfit and then it changed on you)
        roamWas = roamNow;
    }
    // a new chapter starts on its own: its goal goes up on the info strip with a short notice (no story stop to walk to)
    if (!NbashRoamActive() && S.identity != 0 && S.step == 0 && S.chapter < kChapters - 1 && g_menu == Closed && g_act == None)
    { S.step = 1; Save(); Toast(std::string("New goal: ") + kStory[S.chapter].goal); Log("[theblock] chapter %d goal up: %s\n", S.chapter + 1, kStory[S.chapter].goal); }
    if (!NbashRoamActive() && S.identity == 0 && g_menu == Closed) { Open(Intro, -1); Log("[theblock] first visit: Create a Baller / Select a Superstar\n"); }
    if (!NbashRoamActive()) { std::string court; { std::lock_guard lk2(g_envMx); court = g_env; } if (court != g_crewsFor) { LoadCrews(court); PlaceCrews(); Bump(); } }
    int nc = -1; float bc = 2.2f;
    for (auto& oc : g_onCourt) { if (!Present(oc)) continue; float d = std::hypot(ux - Live(oc).x, uz - Live(oc).z); if (d < bc) { bc = d; nc = oc.first; } }
    if (nc != g_nearCrew) { g_nearCrew = nc; Bump(); }
    // 5 Dec 2026 (user): conversations are never opened for you - walk up to a person and press Y to talk to him; walking off
    // ends a conversation that is open
    // (hysteresis: you can open a talk within 2.2 m; it stays open until you are 3.5 m away - the baller's position moves a little)
    if (g_menu == CrewTalk)
    {
        float d = 99; for (auto& oc : g_onCourt) if (oc.first == g_station) d = std::hypot(ux - Live(oc).x, uz - Live(oc).z);
        if (d > 3.5f) Close();
    }
    if ((g_menu == Coach || g_menu == Challenger) && g_station != g_near) Close();
    if (g_act != None)
    {
        static int lastLeft = -1; int left = g_actSecs - int((NbashMs() - g_actStart) / 1000);
        if (left != lastLeft) { lastLeft = left; Bump(); }
        if (left <= 0) EndAct(false);
    }
    static uint64_t lastToast = 0; if (g_toastAt != lastToast && NbashMs() - g_toastAt > 3500) { lastToast = g_toastAt; Bump(); }
}
// a made basket (drivecam: the ball drops through a ring); bx = ball court x
void NbashBlockMade(float bx)
{
    std::lock_guard lk(g_mx);
    if (!g_blockActive || g_act == None) return;
    if (g_act == DrillHandles) return;
    if (g_act == CrewGame)
    {   // street scoring: 1 inside the arc, 2 from outside (7.2 m); dunks-only counts finishes within 2.5 m, shots-only counts jumpers from 4 m out
        float rx = bx > 0 ? 10.3f : -10.3f, dist = std::hypot(g_ux - rx, g_uz);
        int pts = dist > 7.2f ? 2 : 1;
        if (g_actMode == 1 && dist > 2.5f) { Toast("Dunks only - take it to the rim"); return; }
        if (g_actMode == 1) pts = 1;
        if (g_actMode == 2 && dist < 4.0f) { Toast("Shots only - pull up from outside"); return; }
        g_actCount += pts; Bump();
        if (g_actCount >= g_actGoal) EndAct(true);
        return;
    }
    if (g_act == DrillInside)
    {   // the shooter must be within 2.5 m of the rim he scored on
        float rx = bx > 0 ? 10.3f : -10.3f;
        if (std::hypot(g_ux - rx, g_uz) > 2.5f) { Toast("Too far out - finish at the rim"); return; }
    }
    g_actCount++; Bump();
    if (g_actCount >= g_actGoal) EndAct(true);
}
// a right-stick dribble move by the ball handler
void NbashBlockTrick()
{
    std::lock_guard lk(g_mx);
    if (!g_blockActive || g_act != DrillHandles) return;
    g_actCount++; Bump();
    if (g_actCount >= g_actGoal) EndAct(true);
}
// where the people of the block stand (court metres); i = 0..4
// 4 Dec 2026: the other players of the practice set-up are the story's ballers - player i stands at the i-th challenger spot on the
// court (the crews of this round, then the boss); players with no challenger to stand for are hidden (drivecam.cpp)
bool NbashBlockNpcSpot(int i, float& x, float& z)
{
    std::lock_guard lk(g_mx);
    if (i < 0 || i >= (int)g_onCourt.size()) return false;
    x = g_onCourt[i].second.x; z = g_onCourt[i].second.z; return true;
}
// 5 Dec 2026: the ballers on the court are real players - at launch the leaders of the challengers this round (first 5) are put into
// the game's own selected-player slots (blockmode.cpp), so the practice set-up loads THEM; out = player ids in on-court order
static const char* CourtFolder(int venue) { switch (venue) { case 1: return "hometown_playground"; case 2: return "goat"; case 3: return "venice"; case 4: return "franklin"; case 5: return "dirt_bowl"; default: return ""; } }
// blockmode.cpp (v327): a court's story intro plays once per career - which courts have had theirs (save folder, theblock_intros.txt)
bool NbashBlockIntroSeen(const std::string& court, bool mark)
{
    std::lock_guard lk(g_mx); EnsureLoaded();
    std::string p = SaveDir() + "/theblock_intros.txt"; std::set<std::string> seen;
    if (FILE* f = fopen(p.c_str(), "r")) { char l[128]; while (fgets(l, sizeof l, f)) { std::string t = l; while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ')) t.pop_back(); if (!t.empty()) seen.insert(t); } fclose(f); }
    bool was = seen.count(court) != 0;
    if (mark && !was) if (FILE* f = fopen(p.c_str(), "a")) { fprintf(f, "%s\n", court.c_str()); fclose(f); }
    return was;
}
// blockmode.cpp (v325, court intro videos): the court about to be played - the story's court (bus stop), else the one loaded last
std::string NbashBlockCourtForIntro() { std::lock_guard lk(g_mx); EnsureLoaded(); const char* f = CourtFolder(S.court); if (*f) return f; std::lock_guard lk2(g_envMx); return g_env; }
// (v310, 11 Dec, user: the next story courts must work like the first) - the fence, solid boxes, ground heights and crowd zones belong
// to the court that is LOADED (the story moves you to Franklin, Cloverdale...), not to the court picked on the Block's own menu.
// A court with no data files simply has no walls of ours.
static std::string VenueNow() { std::string e; { std::lock_guard lk(g_envMx); e = g_env; } if (e.empty()) e = CourtFolder(S.court); return e; }
// 6 Dec 2026 (user: a realistic opening to walk out through the fence): the fence lines of the court's venue, measured from the game's
// own fence art (top-down shots, see PROJECT_NOTES) - game/mods/theblock/fence_<court>.txt, one "x1 z1 x2 z2" line per fence run, court
// frame. Free roam stops you at them (drivecam.cpp); the real openings in the art (hometown: the gap by the light pole beside the red
// court, and the two ends of the field fence) are simply not listed, so you walk out where the fence really stops.
// (v313, 11 Dec, user: "jersey back = your name, no number") - the name on the back of your jersey in the story: your created player's
// last name as the game saved it. The Profiles save holds 3 profiles x 3 ballers, 24-byte names at 9930 + profile * 91603 +
// baller * 25364; the career's player id is 900 + profile * 3 + baller (checked on the test save: 903 = "Junior Santos").
// v326: the kit picture code ("ae5-0" = Edwards home) of a part, from its picture name (characterModelDB: "<code>-<v>-tcloth-cm")
static std::string KitCodeOfPart(uint32_t h)
{
    auto it = g_partName.find(h); if (it == g_partName.end()) return {};
    size_t sl = it->second.find(" / "); if (sl == std::string::npos) return {};
    std::string tex = it->second.substr(sl + 3); size_t d1 = tex.find('-'); if (d1 == std::string::npos) return {}; size_t d2 = tex.find('-', d1 + 1);
    return d2 == std::string::npos ? std::string() : tex.substr(0, d2);
}
static std::string MyKitCodeLocked()
{
    uint32_t key = S.pick[kJerseys]; const StoreItem* it = ItemOf(kJerseys, key); if (!it) return {};
    auto alt = it->alts.find(key); const auto& parts = alt != it->alts.end() ? alt->second : it->parts;
    for (auto& pr : parts) if (pr.first == 5) { std::string c = KitCodeOfPart(alt == it->alts.end() && &pr == &parts[0] ? key : pr.second); if (!c.empty()) return c; }
    return {};
}
// renderer (v326, the other ballers wear kits now): only the picture of the kit YOU wear gets your name on the back
std::string NbashBlockJerseyKitCode() { std::lock_guard lk(g_mx); EnsureLoaded(); LoadLook(); LoadParts(); return MyKitCodeLocked(); }
std::string NbashBlockJerseyName()
{
    extern std::atomic<bool> g_storySession; if (!g_storySession.load()) return {};
    std::lock_guard lk(g_mx);
    static uint32_t forId = 0; static std::string name; static uint64_t at = 0;
    if (!g_careerId || g_careerId < 900 || g_careerId > 908) return {};
    if (forId == g_careerId && NbashMs() - at < 15000) return name;
    forId = g_careerId; at = NbashMs(); name.clear();
    std::string sl = NbashSlotDirRel(); if (sl.empty()) { const char* d = getenv("NBASH_SAVEDIR"); sl = d && *d ? d : "saves"; }
    if (FILE* f = fopen((sl + "/Profiles/Profiles").c_str(), "rb"))
    {
        int k = int(g_careerId - 900); char b[25] = {};
        if (!fseek(f, 9930 + (k / 3) * 91603 + (k % 3) * 25364, SEEK_SET) && fread(b, 1, 24, f) == 24)
        {
            std::string full = b; bool ok = !full.empty(); for (char c : full) if (!isalnum((unsigned char)c) && c != ' ' && c != '-' && c != '.' && c != '\'') ok = false;
            if (ok && full != "NEWBALLER") { size_t sp = full.rfind(' '); name = sp == std::string::npos ? full : full.substr(sp + 1); for (char& c : name) c = char(toupper((unsigned char)c)); }
        }
        fclose(f);
    }
    static std::string told; if (name != told) { told = name; Log("[theblock] the name on your jersey: \"%s\" (career %u)\n", name.c_str(), g_careerId); }
    return name;
}
std::string NbashVenueName() { std::lock_guard lk(g_envMx); return g_env; }   // the court folder that is loaded (renderer: its look file)
bool NbashBlockVenueIs(const char* name) { std::lock_guard lk(g_mx); return VenueNow() == name; }
// where the story-match camera may be (x0 x1 z0 z1, court frame): Hometown's fence; game/mods/theblock/cambounds_<court>.txt
// ("x0 x1 z0 z1") for a measured court; otherwise off the baselines (x within 9.5 m: never behind a hoop, a pole or a backboard) and
// no further than 3 m outside a sideline
void NbashBlockCamBounds(float* b)
{
    std::lock_guard lk(g_mx); static std::string forVen = "?"; static float v[5];
    const std::string ven = VenueNow();
    if (ven != forVen)
    {
        // (test at Cloverdale: held to x 9.5 the camera sat right beside the rim, behind the backboard) - a 5th value: within that many
        //  metres of the court's long axis the camera may not be closer than 3.8 m to a baseline (the hoop, its board and its pole
        //  are there); out toward the corners it may go to the baseline
        forVen = ven; v[0] = -11.0f; v[1] = 11.0f; v[2] = -10.4f; v[3] = 10.4f; v[4] = 4.0f; const char* how = "default";
        if (ven == "hometown_playground") { v[0] = -12.2f; v[1] = 11.0f; v[2] = -10.5f; v[3] = 11.4f; v[4] = 0.0f; how = "Hometown fence"; }
        if (FILE* f = fopen(("game/mods/theblock/cambounds_" + ven + ".txt").c_str(), "r"))
        { char l[160]; float a, c, d, e; while (fgets(l, sizeof l, f)) if (l[0] != '#') { float h5; int n5 = sscanf(l, "%f %f %f %f %f", &a, &c, &d, &e, &h5); if (n5 >= 4) { v[0] = a; v[1] = c; v[2] = d; v[3] = e; if (n5 == 5) v[4] = h5; how = "file"; } } fclose(f); }
        Log("[theblock] %s: match camera stays in x %.1f..%.1f, z %.1f..%.1f, hoop zone %.1f (%s)\n", ven.c_str(), v[0], v[1], v[2], v[3], v[4], how);
    }
    memcpy(b, v, sizeof v);
}
static std::vector<std::array<float, 4>> g_fence; static std::string g_fenceFor = "?"; static size_t g_fenceRuns = 0;
static bool SegHitsWall(float ax, float az, float bx, float bz)
{
    float dx = bx - ax, dz = bz - az;
    for (auto& fr : g_fence)
    {
        float ex = fr[2] - fr[0], ez = fr[3] - fr[1], den = dx * ez - dz * ex; if (std::fabs(den) < 1e-6f) continue;
        float wx = fr[0] - ax, wz = fr[1] - az, t = (wx * ez - wz * ex) / den, u = (wx * dz - wz * dx) / den;
        if (t > 0.0f && t < 1.0f && u >= 0.0f && u <= 1.0f) return true;
    }
    return false;
}
static void FenceLoadLocked()
{
    const std::string ven = VenueNow();
    if (g_fenceFor != ven)
    {
        g_fenceFor = ven; g_fence.clear();
        std::string path = std::string("game/mods/theblock/fence_") + ven + ".txt";
        if (FILE* f = fopen(path.c_str(), "r"))
        {
            char line[160]; float a, b, c, d;
            while (fgets(line, sizeof line, f)) if (line[0] != '#' && sscanf(line, "%f %f %f %f", &a, &b, &c, &d) == 4) g_fence.push_back({ a, b, c, d });
            fclose(f);
        }
        // 6 Dec 2026 (user: the solid items and buildings must be solid - I can walk through everything): solid_<court>.txt boxes (court
        // frame, "box x0 x1 z0 z1 name") become four runs each, so the same push-back keeps you out of them
        size_t runs = g_fence.size(), boxes = 0;
        if (FILE* f = fopen((std::string("game/mods/theblock/solid_") + ven + ".txt").c_str(), "r"))
        {
            char line[200]; float a, b, c, d;
            while (fgets(line, sizeof line, f)) if (!strncmp(line, "box ", 4) && sscanf(line + 4, "%f %f %f %f", &a, &b, &c, &d) == 4)
            {
                g_fence.push_back({ a, c, b, c }); g_fence.push_back({ b, c, b, d }); g_fence.push_back({ b, d, a, d }); g_fence.push_back({ a, d, a, c }); boxes++;
            }
            fclose(f);
        }
        Log("[theblock] %s: %zu fence runs, %zu solid boxes\n", ven.c_str(), runs, boxes);
        g_fenceRuns = runs;
    }
}
bool NbashBlockFence(std::vector<std::array<float, 4>>& out)
{
    std::lock_guard lk(g_mx); EnsureLoaded(); FenceLoadLocked();
    out = g_fence; return !out.empty();
}
// (v310: the Franklin gym's walls are 0.7 m off the sideline - a courtside spot may not be in or behind a wall or a solid box of the
//  loaded court; Hometown keeps its own rules)
static bool SpotBlocked(float x, float z)
{
    FenceLoadLocked(); if (g_fence.empty()) return false;
    float l = std::hypot(x, z); if (l < 0.1f) return false;
    return SegHitsWall(0.0f, 0.0f, x + x / l * 0.6f, z + z / l * 0.6f);
}
// 6 Dec 2026 (user: steps, curbs and ramps must be solid and walkable): game/mods/theblock/height_<court>.bin - ground height
// in the court frame, made from the venue's own walkable triangles (tools/block/blockheight.py): "HMAP", x0 z0 cell (float),
// nx nz (int), then nx*nz uint16 = height in cm + 1 (0 = no ground known there). Returns false when unknown.
static std::vector<uint16_t> g_hmap; static float g_hx0 = 0, g_hz0 = 0, g_hs = 0.1f; static int g_hnx = 0, g_hnz = 0, g_hmapNone = 0; static std::string g_hmapFor = "?";
bool NbashBlockGroundHeight(float x, float z, float& h)
{
    std::lock_guard lk(g_mx); EnsureLoaded();
    const std::string ven = VenueNow();
    if (g_hmapFor != ven)
    {
        g_hmapFor = ven; g_hmap.clear(); g_hnx = g_hnz = 0;
        if (FILE* f = fopen((std::string("game/mods/theblock/height_") + ven + ".bin").c_str(), "rb"))
        {
            char tag[4] = {}; float hd[3]; int n[2];
            if (fread(tag, 1, 4, f) == 4 && !memcmp(tag, "HMAP", 4) && fread(hd, 4, 3, f) == 3 && fread(n, 4, 2, f) == 2 && n[0] > 0 && n[1] > 0 && n[0] * n[1] < 20000000)
            {
                g_hmap.resize(size_t(n[0]) * n[1]);
                if (fread(g_hmap.data(), 2, g_hmap.size(), f) == g_hmap.size()) { g_hx0 = hd[0]; g_hz0 = hd[1]; g_hs = hd[2]; g_hnx = n[0]; g_hnz = n[1]; }
                else g_hmap.clear();
            }
            fclose(f);
        }
        Log("[theblock] %s: ground heights %s (%dx%d)\n", ven.c_str(), g_hmap.empty() ? "none" : "loaded", g_hnx, g_hnz);
    }
    if (g_hmap.empty()) return false;
    int i = int(std::floor((x - g_hx0) / g_hs)), j = int(std::floor((z - g_hz0) / g_hs));
    if (i < 0 || j < 0 || i >= g_hnx || j >= g_hnz) return false;
    uint16_t v = g_hmap[size_t(j) * g_hnx + i]; if (!v) return false;
    h = (v - 1) * 0.01f; return true;
}
// just the fence runs (no box edges) - the camera stays on your side of a fence (drivecam.cpp)
bool NbashBlockFenceOnly(std::vector<std::array<float, 4>>& out)
{
    std::vector<std::array<float, 4>> all; NbashBlockFence(all);
    std::lock_guard lk(g_mx); out.assign(all.begin(), all.begin() + std::min(g_fenceRuns, all.size())); return !out.empty();
}
// 6 Dec 2026 (user: people on the bleachers, never on the court): game/mods/theblock/crowdzone_<court>.txt - "clear x0 x1 z0 z1" boxes
// (world) where no crowd member may be, "keep x0 x1 z0 z1" boxes inside them where they may (the bleachers). blockmode.cpp moves a
// crowd member found in a clear box (and in no keep box) out of sight, whatever way the game laid the crowd out that load.
namespace { std::vector<std::array<float, 4>> g_czClear, g_czKeep; std::string g_czFor = "?"; }
bool NbashBlockCrowdForbidden(float x, float z, bool* any)
{
    std::lock_guard lk(g_mx); EnsureLoaded();
    const std::string ven = VenueNow();
    if (g_czFor != ven)
    {
        g_czFor = ven; g_czClear.clear(); g_czKeep.clear();
        std::string path = std::string("game/mods/theblock/crowdzone_") + ven + ".txt";
        if (FILE* f = fopen(path.c_str(), "r"))
        {
            char l[160], w[16]; float a, b, c, d;
            while (fgets(l, sizeof l, f)) if (l[0] != '#' && sscanf(l, "%15s %f %f %f %f", w, &a, &b, &c, &d) == 5)
                (std::string(w) == "keep" ? g_czKeep : g_czClear).push_back({ std::min(a, b), std::max(a, b), std::min(c, d), std::max(c, d) });
            fclose(f);
            Log("[crowdkeep] %s: %zu clear boxes, %zu keep boxes\n", path.c_str(), g_czClear.size(), g_czKeep.size());
        }
    }
    if (any) *any = !g_czClear.empty();
    auto in = [&](const std::array<float, 4>& r) { return x > r[0] && x < r[1] && z > r[2] && z < r[3]; };
    for (auto& k : g_czKeep) if (in(k)) return false;
    for (auto& c : g_czClear) if (in(c)) return true;
    return false;
}
bool NbashBlockCrowdKept(float x, float z)
{
    std::lock_guard lk(g_mx);
    for (auto& k : g_czKeep) if (x > k[0] && x < k[1] && z > k[2] && z < k[3]) return true;
    return false;
}
// the solid boxes with their heights (solid_<court>.txt "box x0 x1 z0 z1 [h] name", court frame; h missing = 12 m) - for the camera
bool NbashBlockSolidBoxes(std::vector<std::array<float, 5>>& out)
{
    std::lock_guard lk(g_mx); EnsureLoaded();
    static std::string forCourt = "?"; static std::vector<std::array<float, 5>> boxes;
    const std::string ven = VenueNow();
    if (forCourt != ven)
    {
        forCourt = ven; boxes.clear();
        if (FILE* f = fopen((std::string("game/mods/theblock/solid_") + ven + ".txt").c_str(), "r"))
        {
            char line[200]; float a, b, c, d, h;
            while (fgets(line, sizeof line, f)) if (!strncmp(line, "box ", 4))
            {
                int n = sscanf(line + 4, "%f %f %f %f %f", &a, &b, &c, &d, &h); if (n < 4) continue; if (n < 5) h = 12.0f;
                boxes.push_back({ std::min(a, b), std::max(a, b), std::min(c, d), std::max(c, d), h });
            }
            fclose(f);
        }
    }
    out = boxes; return !out.empty();
}
int NbashBlockLaunchLeads(uint32_t* out, int max)
{
    std::lock_guard lk(g_mx); EnsureLoaded();
    LoadCrews(CourtFolder(S.court)); PlaceCrews();
    int n = 0; for (auto& oc : g_onCourt) if (n < max && !g_crews[oc.first].ids.empty()) out[n++] = g_crews[oc.first].ids[0];
    Log("[theblock] launch: %d challenger leaders for %s round %d\n", n, CourtFolder(S.court), S.round + 1);
    return n;
}
// where the baller with this player id stands (his crew's spot); false = not a challenger this round
bool NbashBlockIsCrewLead(uint32_t id)
{
    std::lock_guard lk(g_mx);
    for (auto& oc : g_onCourt) { const Crew& c = g_crews[oc.first]; if (c.kind == "joined" || c.kind == "recruit") continue; if ((c.speaker && c.speaker == id) || (!c.ids.empty() && c.ids[0] == id)) return true; }
    return false;
}
bool NbashBlockSpotOfPlayer(uint32_t id, float& x, float& z)
{
    std::lock_guard lk(g_mx);
    for (auto& oc : g_onCourt) for (uint32_t m : g_crews[oc.first].ids) if (m == id) { x = oc.second.x; z = oc.second.z; return true; }
    return false;
}
// 5 Dec 2026: the challengers cannot be walked anywhere on the practice court (the game holds their position), so each crew's spot
// is wherever its leader really stands - his name, the talk tag and the conversation all go to him (drivecam.cpp reports positions)
void NbashBlockChallengerAt(uint32_t id, float x, float z)
{
    std::lock_guard lk(g_mx);
    if (NbashRoamActive()) return;     // story free roam: NbashBlockPersonAt
    // a baller who leads a challenge stands for that challenge; one who only plays in others stands for the first of them
    bool leads = false; for (auto& oc : g_onCourt) if (!g_crews[oc.first].ids.empty() && g_crews[oc.first].ids[0] == id) leads = true;
    bool taken = false;
    for (auto& oc : g_onCourt)
        if (std::find(g_crews[oc.first].ids.begin(), g_crews[oc.first].ids.end(), id) != g_crews[oc.first].ids.end()
            && (leads ? g_crews[oc.first].ids[0] == id : !taken))
        {
            taken = true;
            bool have = false;
            for (auto& l : g_live) if (l.first == oc.first) { have = true; if (std::fabs(l.second.x - x) > 0.05f || std::fabs(l.second.z - z) > 0.05f) { l.second = { x, z }; Bump(); } }
            if (!have) { g_live.push_back({ oc.first, { x, z } }); Bump(); }
        }
}
// research (5 Dec 2026): NBASH_DUMPIMAGE=1 writes the game's program image (0x82000000..0x82800000) to capture/image.bin once
void NbashBlockDumpImage(uint8_t* base)
{
    static bool done = false; if (done) return; done = true;
    const char* e = getenv("NBASH_DUMPIMAGE"); if (!e || *e != '1') return;
    CreateDirectoryA("capture", nullptr);
    if (FILE* f = fopen("capture/image.bin", "wb")) { fwrite(base + 0x82000000u, 1, 0x800000, f); fclose(f); Log("[theblock] program image written to capture/image.bin\n"); }
}
bool NbashBlockCrowdPending(std::vector<float>& world) { std::lock_guard lk(g_mx); if (!g_crowdPending) return false; world = g_crowdWorld; return true; }
static std::vector<std::array<float, 6>> g_side;     // spots around the court (court x, z, heading, pose: 1 = leaning back on the fence, 0 = standing; tx, tz = who he faces)
bool NbashBlockSideSpot(int i, float& x, float& z, int& pose, float& tx, float& tz) { std::lock_guard lk(g_mx); if (i < 0 || i >= (int)g_side.size()) return false; x = g_side[i][0]; z = g_side[i][1]; pose = (int)g_side[i][3]; tx = g_side[i][4]; tz = g_side[i][5]; return true; }
void NbashBlockCrowdCourt(const std::vector<float>& c)       // court x, z, heading per spot (same order as the world list)
{
    std::lock_guard lk(g_mx); g_crowdPending = false; const bool homeVen = VenueNow() == "hometown_playground";
    struct Cand { float edge, x, z, h; }; std::vector<Cand> cand;
    for (size_t i = 0; i + 2 < c.size(); i += 3)
    {
        float x = c[i], z = c[i + 1], edge = std::hypot(std::max(std::fabs(x) - 11.33f, 0.0f), std::max(std::fabs(z) - 7.355f, 0.0f));
        if (!homeVen && SpotBlocked(x, z)) continue;
        if (edge > 0.3f && edge < 1.8f) cand.push_back({ edge, x, z, c[i + 2] });
    }
    std::sort(cand.begin(), cand.end(), [](const Cand& a, const Cand& b) { return a.edge < b.edge; });
    {   // story free roam: up to 12 courtside spots at least 2.5 m apart, for the people around the court (drivecam places them there)
        g_side.clear();
        // (5 Dec, user: someone under the basket still looked like he was on the court) - only the sidelines, 1 to 3.5 m off the line
        // and not past the baselines; never behind a basket
        // (5 Dec, user: the story has some of them leaning against the fence, in different positions) - research on the story's own
        // recruit scene (the hub, "chars" scan): its five recruits stand on the crowd data's kind-2 spots, and the one on the kind-2 spot
        // behind a baseline leans back against the end fence (SigSIM_Crowd_LeanBack). So: kind-2 spots along the court first (standing),
        // kind-2 spots behind the baselines (leaning back on the fence), then the other courtside spots (standing). Kind 1 is outside
        // the fence (not drawn) and kind 3 a seat - neither is used.
        std::vector<Cand> recruitSpot, lean, side;
        for (size_t i = 0; i + 2 < c.size(); i += 3)
        {
            float x = c[i], z = c[i + 1], off = std::fabs(z) - 7.355f; int kind = i / 3 < g_crowdKind.size() ? g_crowdKind[i / 3] : 8;
            if (!homeVen && SpotBlocked(x, z)) continue;
            if (kind == 2 && std::fabs(x) > 11.33f && std::fabs(x) < 14.5f && std::fabs(z) < 9.0f) lean.push_back({ std::fabs(x) - 11.33f, x, z, c[i + 2] });
            else if (std::fabs(x) >= 11.0f || off <= 0.5f) continue;
            else if (kind == 2 && off < 4.0f) recruitSpot.push_back({ off, x, z, c[i + 2] });
            else if (kind != 1 && kind != 3 && off > 1.0f && off < 3.5f && std::fabs(x) < 10.5f) side.push_back({ off, x, z, c[i + 2] });
        }
        std::sort(side.begin(), side.end(), [](const Cand& a, const Cand& b) { return a.edge < b.edge; });
        auto add = [&](const std::vector<Cand>& v, float pose, size_t upTo) { for (auto& k : v) { if (g_side.size() >= upTo) break; bool ok = true; for (auto& q : g_side) if (std::hypot(k.x - q[0], k.z - q[1]) < 1.8f) ok = false; if (ok) g_side.push_back({ k.x, k.z, k.h, pose, 0.0f, 0.0f }); } };
        // (the fence spots first: the people who are not in the match take the first spots)
        for (auto& k : lean) k.x = std::clamp(k.x, -12.4f, 11.3f);    // leaning on the end fence, not through it
        add(lean, 1.0f, 2);
        // (5 Dec, user: not everyone in a straight line - different spots) - the rest stand in small groups and alone at different
        // distances off both sidelines and by the corners, like the story's own scenes: each group faces its middle, a person alone
        // faces the court. Court frame: x along the length (half 11.33), z across (half 7.355).
        struct G { float x, z; }; struct Grp { std::vector<G> at; };
        // (5 Dec, user: spread everyone out more, more natural) - well off the lines (3 - 8 m), groups 1.5 - 2 m apart, uneven
        // (6 Dec, user: all the ballers inside the gate) - every spot inside the fence: the street fence is at z 12.3, the side fences at
        // x -13 / +11.7, so the near side keeps z 8.6 .. 11.4 and |x| < 11; the far side stays east of the red court (x > 4) and off
        // the east bleachers (z > -10)
        static const Grp kGroups[] = {
            { { { -8.4f, 9.6f }, { -6.8f, 10.8f } } },                    // two talking, near side
            { { { 1.8f, 9.8f }, { 3.6f, 11.0f }, { 4.9f, 9.3f } } },      // three together
            { { { -2.6f, 11.8f } } },                                     // one leaning back on the street fence (pose set below)
            { { { 9.6f, 11.8f } } },                                      // one leaning on the fence by the near corner
            { { { -10.9f, 8.9f } } },                                     // one by the other near corner
            { { { 5.2f, -8.7f }, { 6.8f, -9.5f } } },                     // two on the far side
            { { { 10.4f, -8.9f } } },                                     // one by the far corner
        };
        for (auto& g : kGroups)
        {
            float mx = 0, mz = 0; for (auto& a : g.at) { mx += a.x; mz += a.z; } mx /= g.at.size(); mz /= g.at.size();
            for (auto& a : g.at)
            {
                bool ok = true; for (auto& q : g_side) if (std::hypot(a.x - q[0], a.z - q[1]) < 1.2f) ok = false;
                if (!ok || g_side.size() >= 14) continue;
                float tx = g.at.size() > 1 ? mx : 0.0f, tz = g.at.size() > 1 ? mz : 0.0f;
                if (homeVen && g.at.size() == 1 && a.z > 11.5f) { g_side.push_back({ a.x, a.z, 3.14159f, 1.0f, a.x, 0.0f }); continue; }   // back to the street fence, facing the court
                g_side.push_back({ a.x, a.z, 0.0f, 0.0f, tx, tz });
            }
        }
        (void)recruitSpot; (void)side;
        // not enough of the crowd's own spots on the sidelines: the rest just off the sidelines (1.4 m), 2 m apart, near side first
        for (int i = 0; g_side.size() < 12 && i < 20; i++)
        {
            float x = -8.0f + (i % 10) * 1.8f, z = (i < 10 ? 1.0f : -1.0f) * (7.355f + 1.4f); bool ok = true;
            if (homeVen && z < 0 && x < 4.0f) continue;       // (Hometown: the red court is there)
            if (!homeVen && SpotBlocked(x, z)) continue;
            for (auto& q : g_side) if (std::hypot(x - q[0], z - q[1]) < 1.8f) ok = false;
            if (ok) g_side.push_back({ x, z, 0.0f, 0.0f, 0.0f, 0.0f });
        }
        { int nl = 0; for (auto& q : g_side) if (q[3] > 0.5f) nl++; Log("[theblock] %zu courtside spots for the people around the court (%d against the fence)\n", g_side.size(), nl); }
    }
    std::vector<Cand> pick;
    for (auto& k : cand) { bool ok = true; for (auto& p : pick) if (std::hypot(k.x - p.x, k.z - p.z) < 4.0f) ok = false; if (ok) pick.push_back(k); if (pick.size() == 6) break; }
    if (pick.size() < 3) { Log("[theblock] only %zu courtside crowd spots - the default spots stay\n", pick.size()); return; }
    for (size_t i = 0; i < 5 && i < pick.size(); i++) { kCourtSpots[i] = { pick[i].x, pick[i].z }; g_crowdHead[i] = pick[i].h; }
    g_nSpots = (int)std::min<size_t>(5, pick.size());
    g_bossSpot = pick.size() >= 6 ? Spot{ pick[5].x, pick[5].z } : Spot{ 0.0f, 0.0f };
    for (auto& p : pick) Log("[theblock] courtside spot %.1f %.1f (heading %.0f, %.1f m off the lines)\n", p.x, p.z, p.h, p.edge);
    if (!NbashRoamActive()) PlaceCrews();      // (story free roam keeps its own list of people)
    Bump();
}
// story free roam begins: this court's crews (the challenge's people are recognised by their player ids)
void NbashBlockRoamBegin() { std::lock_guard lk(g_mx); EnsureLoaded(); g_people.clear(); g_autoSaveAt = NbashMs() + 8000; { std::string court; { std::lock_guard lk2(g_envMx); court = g_env; } g_crowdFor.clear(); LoadCrowd(court.empty() ? CourtFolder(S.court) : court); } BuildStoryCrews(); Bump(); Log("[theblock] free roam: %zu story challenges\n", g_onCourt.size()); }
// drivecam.cpp, story free roam: a player on the court (database id; rel 1 crew of the loaded challenge, 2 teammate, 0 hanging around)
void NbashBlockPersonAt(uint32_t id, int rel, float x, float z)
{
    std::lock_guard lk(g_mx);
    if (!NbashRoamActive()) return;
    bool have = false; uint64_t now = NbashMs();
    for (auto& p : g_people) if (p.id == id) { have = true; if (std::fabs(p.at.x - x) > 0.05f || std::fabs(p.at.z - z) > 0.05f) Bump(); p.at = { x, z }; p.rel = rel; p.seen = now; }
    if (!have) { g_people.push_back({ id, rel, { x, z }, now }); Bump(); Log("[theblock] on the court: %s (%u) %s\n", NameOf(id).c_str(), id, rel == 1 ? "crew of the loaded challenge" : rel == 2 ? "your teammate" : "hanging around"); }
    RoamAssign();
}
void NbashBlockPersonFacing(uint32_t id, float fx, float fz) { std::lock_guard lk(g_mx); g_facing[id] = { fx, fz }; }
// drivecam.cpp: the camera's direction on the court (unit x, z) for stick-relative movement
bool NbashBlockCamDir(float& fx, float& fz) { std::lock_guard lk(g_mx); fx = g_cam[3] - g_cam[0]; fz = g_cam[5] - g_cam[2]; float l = std::hypot(fx, fz); if (l < 1e-3f) return false; fx /= l; fz /= l; return true; }
// blockmode.cpp: the challenge ids the story hub just listed (in its order)
void NbashBlockSetHubList(const int* ids, int n) { std::lock_guard lk(g_mx); g_hubList.assign(ids, ids + n); }
int NbashBlockNpcCount() { std::lock_guard lk(g_mx); return g_blockActive ? (int)g_onCourt.size() : 5; }
// player 1's buttons (pressed this read). true = the Block used them (the game must not see them)
bool NbashBlockInput(uint16_t pressed, uint16_t held)
{
    (void)held;
    std::lock_guard lk(g_mx);
    if (g_menu == SavePick)
    {
        int n = RowCount();
        if (pressed & 0x0001) g_sel = (g_sel + n - 1) % n;
        if (pressed & 0x0002) g_sel = (g_sel + 1) % n;
        // (v311: Y renames the profile under the cursor - up / down change the last letter, right adds one, left takes one away,
        //  A keeps the name, B leaves it as it was)
        if (g_saveEdit)
        {
            static const char kSet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ";
            auto step = [&](int d) { if (g_saveName.empty()) g_saveName = "A"; const char* q = strchr(kSet, toupper((unsigned char)g_saveName.back())); int i = q ? int(q - kSet) : 0; i = (i + d + 37) % 37; g_saveName.back() = kSet[i]; };
            if (pressed & 0x0001) step(1);
            if (pressed & 0x0002) step(-1);
            if ((pressed & 0x0008) && g_saveName.size() < 14) g_saveName += 'A';
            if ((pressed & 0x0004) && g_saveName.size() > 1) g_saveName.pop_back();
            if (pressed & 0x2000) g_saveEdit = false;
            if (pressed & 0x1000)
            {
                bool NbashSaveRename(const std::string&, const std::string&);
                if (g_sel < (int)g_saveProfiles.size() && NbashSaveRename(g_saveProfiles[g_sel], g_saveName))
                {
                    std::string nn = g_saveName; while (!nn.empty() && nn.back() == ' ') nn.pop_back();
                    g_saveEdit = false; SaveListRefresh(); for (int i = 0; i < (int)g_saveProfiles.size(); i++) if (g_saveProfiles[i] == nn) g_sel = i;
                }
            }
            g_saveAt = NbashMs() - 1000; Bump(); return true;
        }
        if ((pressed & 0x8000) && g_saveStage == 0 && g_sel < (int)g_saveProfiles.size())
        { g_saveEdit = true; g_saveName = g_saveProfiles[g_sel]; for (char& c : g_saveName) c = char(toupper((unsigned char)c)); g_saveConfirm = -1; Bump(); return true; }
        // (v310: X removes the save or the profile under the cursor - asked twice; it is moved to saves/story/_deleted, not erased)
        if (pressed & 0x4000)
        {
            bool NbashSaveDelete(const std::string&, int);
            bool can = g_saveStage == 0 ? g_sel < (int)g_saveProfiles.size() : (g_sel < (int)g_saveInfo.size() && !g_saveInfo[g_sel].empty());
            if (!can) g_saveConfirm = -1;
            else if (g_saveConfirm != g_sel) g_saveConfirm = g_sel;
            else
            {
                g_saveConfirm = -1;
                if (g_saveStage == 0) NbashSaveDelete(g_saveProfiles[g_sel], 0); else NbashSaveDelete(g_saveProfile, g_sel + 1);
                SaveListRefresh(); if (g_sel >= RowCount()) g_sel = RowCount() - 1;
            }
            Bump(); return true;
        }
        if (pressed & ~0x4000) g_saveConfirm = -1;
        if ((pressed & 0x1000) && NbashMs() - g_saveAt > 400) Activate();
        else if ((pressed & 0x2000) && g_saveStage == 1) { g_saveStage = 0; SaveListRefresh(); g_sel = 0; for (int i = 0; i < (int)g_saveProfiles.size(); i++) if (g_saveProfiles[i] == g_saveProfile) g_sel = i; }
        Bump(); return true;
    }
    if (!g_blockActive || NbashMs() - g_posAt > 1500) return false;
    const uint16_t UP = 0x0001, DOWN = 0x0002, A = 0x1000, B = 0x2000, Y = 0x8000, BACK = 0x0020;
    if (g_menu != Closed)
    {
        int n = RowCount();
        bool talking = (g_menu == CrewTalk || g_menu == Coach || g_menu == StoryTalk || g_menu == Challenger) && NbashMs() < g_talkDoneAt + 120;
        if (talking && (pressed & 0x1000)) { g_talkSkip = true; Bump(); return true; }
        if (g_menu == PauseSettings)
        {   // the bottom row: left / right picks, up / down changes it (0..10), B / Start goes back
            if (pressed & 0x0004) g_sel = (g_sel + n - 1) % n;
            if (pressed & 0x0008) g_sel = (g_sel + 1) % n;
            if (g_sel < 3 && (pressed & (UP | DOWN))) { int& v = g_vol[g_sel]; v = std::clamp(v + ((pressed & UP) ? 1 : -1), 0, 10); ApplyVol(g_sel); SaveVol(); }
            if ((pressed & A) && g_sel == 3) Activate();
            if (pressed & (B | BACK | 0x0010)) { Open(PauseMenu, -1); g_sel = 3; }
            Bump(); return true;
        }
        if (g_menu == PauseTeam) { if (pressed & (A | B | BACK | 0x0010)) { Open(PauseMenu, -1); g_sel = 1; } Bump(); return true; }
        if (g_menu == PauseMenu)
        {   // the bottom row scrolls left / right (up / down do nothing here)
            if (pressed & 0x0004) g_sel = (g_sel + n - 1) % n;
            if (pressed & 0x0008) g_sel = (g_sel + 1) % n;
            if (pressed & A) Activate();
            if (pressed & (B | BACK | 0x0010)) Close();
            Bump(); return true;
        }
        int was = g_sel;
        if (pressed & UP) { g_sel = (g_sel + n - 1) % n; Bump(); }
        if (pressed & DOWN) { g_sel = (g_sel + 1) % n; Bump(); }
        if (g_menu == StoreItems && (pressed & 0x0100)) { g_sel = std::max(0, g_sel - 8); Bump(); }          // LB / RB: 8 at a time
        if (g_menu == StoreItems && (pressed & 0x0200)) { g_sel = std::min(n - 1, g_sel + 8); Bump(); }
        if (g_menu == StoreItems && g_sel != was) TryOn();
        else if (g_menu == StoreItems && (pressed & 0x0004)) NextColour(-1);                                   // left / right: colour
        else if (g_menu == StoreItems && (pressed & 0x0008)) NextColour(+1);
        if (pressed & A) Activate();
        if ((g_menu == StarPick || g_menu == JumpPick) && (pressed & 0x0004)) { g_sel = std::max(0, g_sel - 8); Bump(); }       // left / right: a page of 8
        if ((g_menu == StarPick || g_menu == JumpPick) && (pressed & 0x0008)) { g_sel = std::min(n - 1, g_sel + 8); Bump(); }
        if (g_menu == PauseMenu && (pressed & 0x0010)) { Close(); return true; }
        if (pressed & (B | BACK))
        {   // the first choice has to be made: from the build list / superstar list B goes back to it, the choice screen itself stays
            if (S.identity == 0 && (g_menu == StarPick || g_menu == BuildPick)) Open(Intro, -1);
            else if (g_menu == JumpPick) { if (g_fromPause) { g_fromPause = false; Open(StoreCats, -1); g_sel = kCuts; } else Open(BuildBoard, 0); }
            else if (g_menu == StoreItems)
            {   // put it back
                g_prevCat = -1; g_prevKey = 0; RequestRebuild();
                if (g_storeKind == 1) Close(); else { int c = g_storeCat; Open(StoreCats, -1); g_sel = c; }
            }
            else if (g_menu != Intro) Close();
        }
        return true;
    }
    if (g_act != None && (pressed & BACK)) { EndAct(false); return true; }
    if (NbashRoamActive() && (pressed & 0x0010) && g_act == None && NbashMs() > g_passStartUntil) { Open(PauseMenu, -1); g_pauseAt = NbashMs(); return true; }   // Start: our menu
    if (pressed & Y)
    {   // log each talk press: who is near and how far the people are
        std::string w; char t[96];
        for (auto& oc : g_onCourt) { snprintf(t, sizeof t, " %s %.1f m", Lead(g_crews[oc.first]).c_str(), std::hypot(g_ux - Live(oc).x, g_uz - Live(oc).z)); w += t; }
        Log("[theblock] Y at %.2f %.2f: near crew %d station %d |%s\n", g_ux, g_uz, g_nearCrew, g_near, w.c_str());
    }
    if ((pressed & Y) && g_nearCrew >= 0 && g_act == None && NbashRoamActive() && (g_crews[g_nearCrew].kind == "recruit" || g_crews[g_nearCrew].kind == "joined"))
    {   // 6 Dec 2026: recruiting is a list (everyone you can recruit down the side, the highlighted one's ratings on the right), opened
        // on the baller you walked up to
        LoadStoryData(); Open(RecruitPick, g_nearCrew); g_talkId = 0;
        g_cardFor = -1; PickCardCam(g_nearCrew);
        return true;
    }
    if ((pressed & Y) && g_nearCrew >= 0 && g_act == None) { Open(CrewTalk, g_nearCrew); g_talkId = g_crews[g_nearCrew].ids.empty() ? 0 : g_crews[g_nearCrew].ids[0]; return true; }
    if ((pressed & Y) && g_near >= 0 && g_act == None) { Interact(g_near); return true; }
    if ((pressed & Y) && g_nearStore >= 0 && g_act == None)
    {
        g_storeKind = kStores[g_nearStore].kind; LoadParts(); LoadLook();
        if (g_storeKind == 1) { g_storeCat = kCuts; Open(StoreItems, -1); g_sel = RowOfKey(kCuts, S.pick[kCuts]); }
        else Open(StoreCats, -1);
        Log("[store] entered the %s\n", kStores[g_nearStore].name); return true;
    }
    return false;
}

void NbashBlockCamera(float ex, float ey, float ez, float lx, float ly, float lz, float fov)
{
    std::lock_guard lk(g_mx);
    float c[7] = { ex, ey, ez, lx, ly, lz, fov };
    bool moved = false; for (int i = 0; i < 7; i++) if (std::fabs(c[i] - g_cam[i]) > 0.004f) moved = true;
    memcpy(g_cam, c, sizeof c); g_camAt = NbashMs();
    static uint64_t lastLog = 0;
    if (g_camAt - lastLog > 3000)
    {
        lastLog = g_camAt; float sx = 0, sy = 0, d = 0; bool ok = Project(kSt[2].x, 2.5f, kSt[2].z, sx, sy, d);
        Log("[theblock] camera eye %.1f %.1f %.1f look %.1f %.1f %.1f fov %.2f | me %.1f %.1f | Training marker %s %.0f %.0f depth %.1f\n", ex, ey, ez, lx, ly, lz, fov, g_ux, g_uz, ok ? "on screen" : "off", sx, sy, d);
    }
    if (moved) Bump();      // the markers move with the camera
}

// gpu.cpp (background game): where you stand, court metres (read without the lock - two floats, a stale pair is harmless)
void NbashBlockUserPos(float& x, float& z) { x = g_ux; z = g_uz; }

// kernel.cpp: every file the game opens; data\environment\<court>\environment.big names the court
void NbashNoteEnvironment(const std::string& name)
{
    std::string n = name; for (char& c : n) if (c == '\\') c = '/';
    size_t a = n.find("/environment/"), b = n.rfind("/environment.big");
    if (a == std::string::npos || b == std::string::npos || b <= a + 13) return;
    std::lock_guard lk(g_envMx); g_env = n.substr(a + 13, b - a - 13);
}

// right stick in the free roam: camera look (drivecam reads it); the handles drill keeps the stick for dribble moves
std::atomic<float> g_lookX{0}, g_lookY{0};
bool NbashBlockRightStickIsCamera() { return g_act != DrillHandles; }
void NbashBlockLook(float x, float y) { g_lookX = x; g_lookY = y; static uint64_t lg = 0; if ((x != 0 || y != 0) && NbashMs() - lg > 1000) { lg = NbashMs(); Log("[theblock] right stick look %.2f %.2f\n", x, y); } }
void NbashBlockGetLook(float& x, float& y) { x = g_lookX.load(); y = g_lookY.load(); }

// shotswap.cpp: on the Block court your player shoots with the jumper picked at the Build Board (0 = his own / the standard one)
uint32_t NbashBlockJumper() { return g_blockActive ? S.jumper : 0; }

// drivecam.cpp: where you step to when a recruit card opens (court frame), once
bool NbashBlockTakeStepAside(float& x, float& z) { std::lock_guard lk(g_mx); if (!g_stepWant) return false; g_stepWant = false; x = g_stepX; z = g_stepZ; return true; }

// content.cpp: the game is waiting at its storage device question - the profile / save slot screen comes up
void NbashBlockOpenSavePick()
{
    std::lock_guard lk(g_mx);
    g_saveEdit = false; g_saveConfirm = -1; g_saveStage = 0; g_saveProfile.clear(); SaveListRefresh(); g_menu = SavePick; g_sel = 0; g_saveAt = NbashMs(); Bump();
}
