// Player ratings screen (LB in the menus, Tab on the keyboard): each team's players with the game's own
// 8 skills (the same ones as its "More Info" screen), an overall, master skill and dunk class.
// Drawn on top of the game as a 1280x720 overlay; the data comes from data/database/playerstats.bin
// and teams.bin. Input while open: d-pad / left stick left-right = player, up-down = team, LB or B = close.
#ifndef STATTEST
#include <windows.h>
#include <d3d11.h>
#endif
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <mutex>
#include <string>
#include <vector>
#include "statfont.h"
#include "statfont2.h"
#include "theblock.h"

std::string GameRoot();
std::string NbashShoeLabel(uint32_t);      // shoes.cpp (by the player's characterDB record hash, playerstats +4)
#ifndef STATTEST
ID3DBlob* NbashCompileShader(const char* src, const char* name, const char* profile, const char* entry);
#endif
void Log(const char* fmt, ...);

namespace
{
    const int W = 1280, H = 720;
    struct Player { int id; uint32_t chash = 0; std::string first, last; int team, number, cls; float height, weight; int skill[8]; };
    struct Team { int id; std::string name, city; std::vector<int> players; };
    std::vector<Player> g_players; std::vector<Team> g_teams;
    std::mutex g_mx;
    std::vector<int> g_focus; std::string g_focusTeam;      // 15 Nov: opened from the Select Team & Players screen = that team's players, hovered one first
    std::atomic<bool> g_open{false}; std::atomic<int> g_team{0}, g_slot{0}; std::atomic<int> g_version{1};
    std::atomic<bool> g_camOpen{false}; std::atomic<int> g_camSel{0};      // camera options menu (Back button / F2)
    std::atomic<bool> g_gfxOpen{false}; std::atomic<int> g_gfxSel{0}; std::atomic<bool> g_gfxFromGame{false};      // graphics options menu (pad Back button / F1; LB / RB switches to the camera page)
    uint32_t BE(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
    float BEf(const uint8_t* p) { uint32_t v = BE(p); float f; memcpy(&f, &v, 4); return f; }
    std::vector<uint8_t> Read(const std::string& p)
    {
        std::vector<uint8_t> d; if (FILE* f = fopen(p.c_str(), "rb")) { fseek(f, 0, SEEK_END); d.resize(size_t(ftell(f))); fseek(f, 0, SEEK_SET); fread(d.data(), 1, d.size(), f); fclose(f); } return d;
    }
    std::string Str(const uint8_t* p, size_t n) { std::string s; for (size_t i = 0; i < n && p[i]; i++) s += char(p[i]); return s; }

    void Load()
    {
        std::lock_guard lk(g_mx);
        if (!g_players.empty()) return;
        std::string db = GameRoot() + "\\data\\database\\";
        auto ps = Read(db + "playerstats.bin"), ts = Read(db + "teams.bin");
        for (size_t r = 0; r + 288 <= ps.size(); r += 288)
        {
            const uint8_t* q = &ps[r]; Player p{};
            p.id = int(BE(q)); p.chash = BE(q + 4); p.last = Str(q + 8, 32); p.first = Str(q + 40, 32);
            while (!p.last.empty() && !isalpha((unsigned char)p.last[0])) p.last.erase(0, 1);
            p.height = BEf(q + 144); p.weight = BEf(q + 148); p.team = int(BE(q + 152)); p.number = int(BE(q + 156)); p.cls = int(BE(q + 184));
            for (int k = 0; k < 8; k++) p.skill[k] = int(BE(q + 188 + 4 * k));
            g_players.push_back(p);
        }
        for (size_t r = 0; r + 128 <= ts.size(); r += 128)
        {
            const uint8_t* q = &ts[r]; Team t{}; t.id = int(BE(q)); t.name = Str(q + 4, 32); t.city = Str(q + 36, 32);
            if (t.city.empty() || t.city[0] == '~' || t.name.find("All-Star") != std::string::npos || t.city == "Home" || t.city == "Away") continue;
            for (int s = 0; s < 6; s++)
            {
                int pid = int(BE(q + 68 + 4 * s));
                for (size_t i = 0; i < g_players.size(); i++) if (g_players[i].id == pid && pid > 0) t.players.push_back(int(i));
            }
            if (!t.players.empty()) g_teams.push_back(t);
        }
        Log("[stats] %zu players, %zu teams with rosters\n", g_players.size(), g_teams.size());
    }

    // ---------------- CPU drawing into a 1280x720 RGBA canvas ----------------
    std::vector<uint32_t> g_px;
    void Fill(int x0, int y0, int x1, int y1, uint32_t c, float a = 1)
    {
        for (int y = std::max(0, y0); y < std::min(H, y1); y++)
            for (int x = std::max(0, x0); x < std::min(W, x1); x++)
            {
                uint32_t& d = g_px[size_t(y) * W + x];
                auto mix = [&](int sh) { int s = (c >> sh) & 255, t = (d >> sh) & 255; return uint32_t(t + (s - t) * a) << sh; };
                uint32_t da = std::max<uint32_t>(d >> 24, uint32_t(a * 255));
                d = mix(0) | mix(8) | mix(16) | (da << 24);
            }
    }
    struct Font { const uint8_t* d; const StatGlyph* g; };
    const Font M26{ kFM26Data, kFM26Glyphs }, M40{ kFM40Data, kFM40Glyphs }, M70{ kFM70Data, kFM70Glyphs }, S20{ kFS20Data, kFS20Glyphs }, S34{ kFS34Data, kFS34Glyphs }, S64{ kFS64Data, kFS64Glyphs };
    const Font P48{ kFP48Data, kFP48Glyphs }, P34{ kFP34Data, kFP34Glyphs }, T18{ kFT18Data, kFT18Glyphs }, T22{ kFT22Data, kFT22Glyphs }, K24{ kFK24Data, kFK24Glyphs };   // game-style cards
    int TextW(const Font& f, const std::string& s) { int w = 0; for (char c : s) if (c >= 32 && c < 127) w += f.g[c - 32].adv; return w; }
    void Text(const Font& f, int x, int y, const std::string& s, uint32_t col, int align = 0, float alpha = 1)
    {
        if (align) x -= TextW(f, s) / (align == 1 ? 2 : 1);
        for (char c : s)
        {
            if (c < 32 || c >= 127) continue;
            const StatGlyph& g = f.g[c - 32]; const uint8_t* a = f.d + g.off;
            for (int j = 0; j < g.h; j++)
                for (int i = 0; i < g.w; i++)
                {
                    int px = x + g.ox + i, py = y + g.oy + j; float al = a[j * g.w + i] / 255.f * alpha;
                    if (al > 0 && px >= 0 && py >= 0 && px < W && py < H) Fill(px, py, px + 1, py + 1, col, al);
                }
            x += g.adv;
        }
    }
    uint32_t Rgb(int r, int g, int b) { return uint32_t(std::clamp(r, 0, 255)) | uint32_t(std::clamp(g, 0, 255)) << 8 | uint32_t(std::clamp(b, 0, 255)) << 16; }
    // rounded rectangle (anti-aliased edge)
    void RRect(int x0, int y0, int x1, int y1, int r, uint32_t c, float a = 1)
    {
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
            {
                float dx = std::max({ float(x0 + r) - x - 0.5f, 0.f, x + 0.5f - float(x1 - r) }), dy = std::max({ float(y0 + r) - y - 0.5f, 0.f, y + 0.5f - float(y1 - r) });
                float cov = std::clamp(r - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.f, 1.f);
                if (cov > 0) Fill(x, y, x + 1, y + 1, c, a * cov);
            }
    }
    void Star(float cx, float cy, float R, uint32_t c, uint32_t edge)
    {
        float px[10], py[10];
        for (int k = 0; k < 10; k++) { float ang = -1.5707963f + k * 0.6283185f, rr = (k & 1) ? R * 0.45f : R; px[k] = cx + rr * cosf(ang); py[k] = cy + rr * sinf(ang); }
        for (int y = int(cy - R - 2); y <= int(cy + R + 2); y++)
            for (int x = int(cx - R - 2); x <= int(cx + R + 2); x++)
            {
                int cov = 0;
                for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++)
                {
                    float X = x + (sx + 0.5f) / 4, Y = y + (sy + 0.5f) / 4; bool in = false;
                    for (int i = 0, j = 9; i < 10; j = i++) if (((py[i] > Y) != (py[j] > Y)) && (X < (px[j] - px[i]) * (Y - py[i]) / (py[j] - py[i]) + px[i])) in = !in;
                    cov += in;
                }
                if (cov) Fill(x, y, x + 1, y + 1, cov == 16 ? c : edge, cov / 16.f);
            }
    }
    const char* kSkill[8] = { "Shooting", "Passing", "Dunking", "Blocks / Rebounds", "Handles", "Speed", "Power", "Stealing" };
    const char* kClass[3] = { "SMALL MAN", "HIGH-FLYER", "BIG MAN" };
    int Overall(const Player& p) { int s = 0; for (int k = 0; k < 8; k++) s += std::min(p.skill[k], 100); return (s + 4) / 8; }
    std::string Upper(std::string s) { for (auto& c : s) c = char(toupper((unsigned char)c)); return s; }

    void DrawCamMenu(); void DrawGfxMenu();
    void Draw()
    {
        g_px.assign(size_t(W) * H, 0);
        if (g_gfxOpen && !g_open) { DrawGfxMenu(); return; }
        if (g_camOpen && !g_open) { DrawCamMenu(); return; }
        std::lock_guard lk(g_mx);
        const uint32_t ink = Rgb(28, 24, 22), inkSoft = Rgb(92, 80, 68), red = Rgb(110, 28, 28), redDark = Rgb(70, 16, 16),
                       gold = Rgb(214, 160, 52), goldHi = Rgb(255, 205, 70), cream = Rgb(246, 240, 222), track = Rgb(214, 202, 176);
        const int X0 = 110, Y0 = 46, X1 = 1170, Y1 = 674;
        // the card: a worn, cream photo card with a dark frame and vignette
        RRect(X0 - 14, Y0 - 14, X1 + 14, Y1 + 14, 28, Rgb(8, 8, 8), 0.96f);
        for (int y = Y0; y < Y1; y++)
            for (int x = X0; x < X1; x++)
            {
                float u = (x - X0) / float(X1 - X0), v = (y - Y0) / float(Y1 - Y0);
                float ex = std::min(u, 1 - u) * 2, ey = std::min(v, 1 - v) * 2;
                float vig = std::clamp(std::min(ex * 6.f, ey * 4.5f), 0.f, 1.f); vig = vig * vig * (3 - 2 * vig);
                uint32_t h = uint32_t(x * 374761393u + y * 668265263u); h = (h ^ (h >> 13)) * 1274126177u; float n = ((h >> 24) / 255.f - 0.5f) * 10;
                float warm = 1 - 0.05f * std::sin(u * 3.1f + v * 2.3f);                       // uneven, aged paper
                int r = int((246 * warm + n) * (0.35f + 0.65f * vig)), g = int((240 * warm + n) * (0.33f + 0.67f * vig)), b = int((220 * warm + n) * (0.28f + 0.72f * vig));
                g_px[size_t(y) * W + x] = Rgb(r, g, b) | 0xFF000000u;
            }
        if (g_teams.empty()) { Text(M40, 640, 330, "NO PLAYER DATA FOUND", ink, 1); return; }
        int ti = ((g_team % int(g_teams.size())) + int(g_teams.size())) % int(g_teams.size());
        Team ft; if (!g_focus.empty()) { ft.city = g_focusTeam; ft.players = g_focus; }
        const Team& t = g_focus.empty() ? g_teams[ti] : ft;
        int si = ((g_slot % int(t.players.size())) + int(t.players.size())) % int(t.players.size());
        const Player& p = g_players[t.players[si]];
        // header
        Text(M26, 160, 74, "PLAYER RATINGS", red);
        std::string own; for (auto& tm : g_teams) if (tm.id == p.team) own = tm.city + " " + tm.name;
        Text(S20, 1120, 82, g_focus.empty() ? "<  " + Upper(t.city + " " + t.name) + "  >" : Upper(own), inkSoft, 2);
        Fill(160, 114, 1120, 117, inkSoft, 0.5f);
        // name plate
        Text(M70, 160, 120, Upper(p.first + " " + p.last), ink);
        int inches = int(lroundf(p.height)), lbs = int(lroundf(p.weight));
        char info[128]; snprintf(info, sizeof info, "#%d    %d'%d\"    %d LBS    %s", p.number, inches / 12, inches % 12, lbs, p.cls >= 0 && p.cls < 3 ? kClass[p.cls] : "");
        Text(S20, 164, 214, info, inkSoft);
        char rs[32]; snprintf(rs, sizeof rs, "PLAYER %d OF %zu", si + 1, t.players.size()); if (g_focus.empty()) Text(S20, 900, 214, rs, inkSoft, 2);
        // shoes (shoes.cpp): X / Y change them
        {
            std::string sh = NbashShoeLabel(p.chash);
            if (!sh.empty()) { Text(S20, 164, 240, "SHOES:", red); Text(S20, 164 + TextW(S20, "SHOES:  "), 240, "<  " + Upper(sh) + "  >", ink); }
        }
        // overall: the red tile with gold trim
        RRect(926, 128, 1120, 244, 18, gold); RRect(931, 133, 1115, 239, 14, red);
        char ov[8]; snprintf(ov, sizeof ov, "%d", Overall(p)); Text(S64, 1023, 140, ov, cream, 1);
        Text(S20, 1023, 210, "OVERALL", goldHi, 1);
        // skills
        for (int k = 0; k < 8; k++)
        {
            int col = k / 4, row = k % 4; int x = 160 + col * 490, y = 272 + row * 88;
            int v = p.skill[k]; bool master = v > 100; int shown = std::min(v, 100);
            Text(M26, x, y, kSkill[k], ink);
            if (master) for (int s = 0; s < 3; s++) Star(float(x + 250 + s * 30), float(y + 16), 12.f, goldHi, gold);
            // value tile
            RRect(x + 382, y - 4, x + 450, y + 40, 10, master ? goldHi : gold); RRect(x + 385, y - 1, x + 447, y + 37, 8, master ? Rgb(150, 100, 20) : red);
            char vs[8]; snprintf(vs, sizeof vs, "%d", shown); Text(S34, x + 416, y - 2, vs, cream, 1);
            // bar
            RRect(x, y + 46, x + 450, y + 64, 9, track); RRect(x + 2, y + 48, x + 2 + std::max(18, 446 * shown / 100), y + 62, 7, master ? goldHi : red);
            if (master) Text(S20, x + 6, y + 44, "MASTER", redDark, 0, 0.0f);
        }
        Fill(160, 626, 1120, 628, inkSoft, 0.4f);
        Text(S20, 640, 638, g_focus.empty() ? "LEFT / RIGHT:  PLAYER      UP / DOWN:  TEAM      X / Y:  SHOES      LB:  CLOSE" : "LEFT / RIGHT  OR  X / Y:  CHANGE SHOES        LB:  CLOSE", inkSoft, 1);
    }

#ifndef STATTEST
    // ---------------- D3D11 overlay ----------------
    ID3D11Texture2D* g_tex = nullptr; ID3D11ShaderResourceView* g_srv = nullptr;
    // ---------------- The Block (theblock.cpp): HUD strip, station prompt, drill timer, toast, menus ----------------
    void DrawBlock(const BlockView& v)
    {
        const uint32_t cream = Rgb(246, 240, 222), gold = Rgb(214, 160, 52), goldHi = Rgb(255, 205, 70), ink = Rgb(20, 18, 16), dim = Rgb(150, 140, 125);
        if (v.hud)
        {
            RRect(24, 20, 24 + std::max(420, std::max(TextW(S20, v.hudLine1), TextW(S20, v.hudLine2)) + 36), 124, 12, ink, 0.72f);
            Text(M26, 42, 50, v.hudTitle, goldHi);
            Text(S20, 42, 78, v.hudLine1, cream);
            Text(S20, 42, 106, v.hudLine2, gold);
        }
        // 4 Dec 2026: no boxes over the people of the block - their name and who they are fade in over their heads as you walk up
        // (from 13 m, full at 7 m), plain lettering with a dark outline; the person you are next to is lit gold.  Off screen: nothing.
        for (const BlockMarker& m : v.markers)
        {
            if (m.edge) continue;
            float a = std::clamp((13.0f - m.dist) / 6.0f, 0.0f, 1.0f); if (a <= 0.01f) continue;
            const uint32_t tc = m.tint == 1 ? Rgb(255, 120, 100) : m.tint == 3 ? Rgb(120, 190, 255) : m.tint == 2 ? Rgb(255, 160, 60) : goldHi;
            int sx = int(m.x), sy = int(m.y);
            {   // never over the info strip (top left, 24..~700 x 20..124): a name that would land on it drops just below it
                int w = TextW(M26, Upper(m.name)) / 2 + 8;
                if (sy - 44 < 130 && sx + w > 24 && sx - w < 700) sy = 130 + 44;
                sy = std::max(110, sy);
            }
            auto Outlined = [&](const Font& f, int x, int y, const std::string& t, uint32_t col, float al) {
                for (int oy = -2; oy <= 2; oy++) for (int ox = -2; ox <= 2; ox++) if (ox || oy) Text(f, x + ox, y + oy, t, Rgb(0, 0, 0), 1, al * 0.55f);
                Text(f, x, y, t, col, 1, al); };
            Outlined(M26, sx, sy - 44, Upper(m.name), m.isNear ? goldHi : cream, a);
            if (!m.sub.empty()) Outlined(S20, sx, sy - 14, m.sub, tc, a * 0.95f);
            if (m.isNear)       // a thin underline under the person you are standing with
                Fill(sx - TextW(S20, m.sub) / 2, sy + 12, sx + TextW(S20, m.sub) / 2, sy + 14, goldHi, a * 0.8f);
        }
        if (v.talkHint && !v.menu)
        {   // standing with somebody: a small "Y  Talk" tag under his name (no box over the whole screen, nothing opens by itself)
            const uint32_t yel = Rgb(236, 190, 40);
            int w = TextW(S20, "Talk") + 58, x0 = int(v.tx) - w / 2, y0 = int(v.ty) + 24;
            if (y0 < 186 && x0 + w > 24 && x0 < 700) y0 = 186;      // under his name, below the info strip
            y0 = std::max(140, y0);
            RRect(x0, y0, x0 + w, y0 + 34, 17, Rgb(14, 13, 12), 0.80f);
            RRect(x0 + 6, y0 + 5, x0 + 30, y0 + 29, 12, yel, 1); Text(S20, x0 + 18, y0 + 7, "Y", Rgb(20, 18, 16), 1);
            Text(S20, x0 + 38, y0 + 7, "Talk", cream);
        }
        if (!v.timer.empty())
        {
            int w = TextW(M26, v.timer) + 48; RRect(640 - w / 2, 20, 640 + w / 2, 70, 12, Rgb(110, 28, 28), 0.85f);
            Text(M26, 640, 54, v.timer, cream, 1);
        }
        if (!v.prompt.empty() && !v.menu)
        {
            int w = TextW(M26, v.prompt) + 60; RRect(640 - w / 2, 610, 640 + w / 2, 662, 14, ink, 0.8f);
            Star(640 - w / 2 + 28, 636, 11, goldHi, gold);
            Text(M26, 640 + 10, 645, v.prompt, cream, 1);
        }
        if (!v.toast.empty())
        {
            int w = TextW(M26, v.toast) + 50; RRect(640 - w / 2, 140, 640 + w / 2, 190, 12, Rgb(30, 60, 30), 0.85f);
            Text(M26, 640, 174, v.toast, cream, 1);
        }
        if (v.menu && v.bubble)
        {   // 6 Dec 2026 (user: a better, smoother looking text box when you talk to a player): the game's own paper look - cream parchment
            // in a dark frame with a soft shaded edge, the speaker on a maroon tag, the challenge title in script, the line in typewriter,
            // and your replies on a second sheet with the game's round black buttons and a maroon highlight that slides between them.
            const uint32_t paper = Rgb(236, 230, 212), paperDk = Rgb(206, 196, 170), frame = Rgb(14, 12, 10), maroon = Rgb(128, 28, 26),
                           type = Rgb(26, 23, 20), script = Rgb(34, 28, 24), cream2 = Rgb(246, 236, 214), rule = Rgb(156, 116, 46);
            std::string body = v.body;
            if (!v.speaker.empty() && body.rfind(v.speaker + ": ", 0) == 0) body = body.substr(v.speaker.size() + 2);
            const int BW = 540, padX = 30, textW = BW - 2 * padX;
            std::vector<std::string> lines; { std::string line, word; body += " ";
                for (char c : body) { if (c != ' ') { word += c; continue; } std::string t = line.empty() ? word : line + " " + word;
                    if (TextW(T22, t) > textW) { lines.push_back(line); line = word; } else line = t; word.clear(); }
                if (!line.empty()) lines.push_back(line); }
            const int head = v.title.empty() ? 30 : 58;
            const int BH = head + int(lines.size()) * 27 + 26, rows = int(v.rows.size()), rowH = 40, repH = rows * rowH + 50;
            float hx = v.anchored ? v.bx : 640, hy = v.anchored ? v.by : 430;
            // smoother: an ease-out-back pop (slight settle), a longer slide, fade with it
            const float t0 = std::clamp(v.pop, 0.0f, 1.0f), c1 = 1.4f, c3 = c1 + 1;
            const float pe = v.closing ? t0 * t0 : 1 + c3 * std::pow(t0 - 1, 3.0f) + c1 * std::pow(t0 - 1, 2.0f);
            const float A = std::clamp(v.closing ? t0 : t0 * 1.6f, 0.0f, 1.0f);
            hy += (v.closing ? -1.0f : 1.0f) * (1 - std::clamp(pe, 0.0f, 1.2f)) * 26;
            int x0 = std::clamp(int(hx) - BW / 2, 20, 1260 - BW), tailH = 24;
            int y1 = std::clamp(int(hy) - 16, 172 + BH, 700 - repH - tailH - 10), y0 = y1 - BH;
            auto Sheet = [&](int ax, int ay, int bx2, int by2, float al) {
                RRect(ax + 6, ay + 9, bx2 + 6, by2 + 9, 24, Rgb(0, 0, 0), 0.32f * al);
                RRect(ax - 7, ay - 7, bx2 + 7, by2 + 7, 26, frame, 0.96f * al);
                RRect(ax, ay, bx2, by2, 20, paper, al);
                for (int k = 0; k < 12; k++) { float e = 0.15f * (1 - k / 12.0f) * al;
                    Fill(ax + k, ay + 20, ax + k + 1, by2 - 20, paperDk, e); Fill(bx2 - k - 1, ay + 20, bx2 - k, by2 - 20, paperDk, e);
                    Fill(ax + 20, ay + k, bx2 - 20, ay + k + 1, paperDk, e); Fill(ax + 20, by2 - k - 1, bx2 - 20, by2 - k, paperDk, e); } };
            Sheet(x0, y0, x0 + BW, y1, A);
            {   // the tail toward the speaker: frame colour, paper inside
                float tx = std::clamp(hx, float(x0 + 50), float(x0 + BW - 50)), ty = float(y1 + tailH);
                if (!v.anchored) tx = float(x0 + 80);
                float bxL = std::clamp(tx - 30, float(x0 + 30), float(x0 + BW - 64)), bxR = bxL + 30;
                float tipX = v.anchored ? std::clamp(hx, bxL - 10, bxR + 30) : bxL + 6;
                for (int y = y1 - 2; y <= int(ty) + 4; y++)
                {
                    float t = float(y - (y1 - 2)) / (ty + 4 - (y1 - 2));
                    float l = bxL + (tipX - bxL) * t, r = bxR + (tipX - bxR) * t;
                    Fill(int(l) - 5, y, int(r) + 6, y + 1, frame, 0.96f * A);
                    if (y < int(ty) - 2) Fill(int(l), y, int(r) + 1, y + 1, paper, A);
                }
            }
            // the speaker on a maroon tag over the top-left corner
            std::string nm = Upper(v.speaker.empty() ? v.title : v.speaker);
            int nw = TextW(S20, nm) + 34;
            RRect(x0 + 20, y0 - 18, x0 + 20 + nw, y0 + 14, 9, frame, A);
            RRect(x0 + 22, y0 - 16, x0 + 18 + nw, y0 + 12, 7, maroon, A);
            Text(S20, x0 + 20 + nw / 2, y0 - 14, nm, cream2, 1, A);
            int y = y0 + 22;
            if (!v.title.empty() && !v.speaker.empty())
            {
                std::string tt = v.title; while (tt.size() > 4 && TextW(P34, tt) > BW - 2 * padX) tt.pop_back();
                Text(P34, x0 + padX, y, tt, script, 0, A); y += 36;
                Fill(x0 + padX, y - 2, x0 + BW - padX, y - 1, rule, 0.7f * A); y += 6;
            }
            else y += 8;
            {   // the words come in as they are said; the newest letters fade up so it reads smooth
                int left = v.reveal < 0 ? 1 << 30 : v.reveal;
                for (auto& l : lines)
                {
                    if (left <= 0) break;
                    int n = std::min<int>(int(l.size()), left), x = x0 + padX;
                    for (int k = 0; k < n; k++)
                    {
                        float fa = v.reveal < 0 ? 1.0f : std::clamp((left - k) / 8.0f, 0.15f, 1.0f);
                        std::string ch(1, l[k]); Text(T22, x, y, ch, type, 0, A * fa); x += TextW(T22, ch);
                    }
                    left -= int(l.size()) + 1; y += 27;
                }
            }
            // your replies, on their own sheet
            const float R = v.replies * A;
            int ry = y1 + tailH + 18 + int((1 - v.replies) * 14), rx0 = x0 + 40, rx1 = x0 + BW - 16;
            if (R > 0.01f) Sheet(rx0, ry, rx1, ry + repH - 6, R);
            int yy = ry + 12;
            const float sp = v.selPos >= 0 ? v.selPos : float(v.sel);
            if (R > 0.01f && rows > 0)
            {
                int hy2 = yy + int(sp * rowH + 0.5f);
                RRect(rx0 + 10, hy2, rx1 - 10, hy2 + rowH - 6, 9, maroon, 0.95f * R);
                RRect(rx0 + 20, hy2 + 5, rx0 + 46, hy2 + 31, 13, frame, R); RRect(rx0 + 22, hy2 + 7, rx0 + 44, hy2 + 29, 11, Rgb(60, 56, 52), R);
                Text(S20, rx0 + 33, hy2 + 8, "A", cream2, 1, R);
            }
            for (int i = 0; i < rows && R > 0.01f; i++)
            {
                bool sel = std::fabs(sp - i) < 0.5f;
                int room = rx1 - rx0 - 76 - (v.rows[i].right.empty() ? 0 : TextW(T18, v.rows[i].right) + 14);
                std::string lt = Upper(v.rows[i].left); const Font* lf = &T22;
                if (TextW(T22, lt) > room) { lf = &T18; while (lt.size() > 4 && TextW(T18, lt + "...") > room) lt.pop_back(); lt += "..."; }
                Text(*lf, rx0 + 56, yy + 8, lt, sel ? cream2 : v.rows[i].dim ? Rgb(140, 130, 112) : type, 0, R);
                Text(T18, rx1 - 22, yy + 10, v.rows[i].right, sel ? cream2 : maroon, 2, R);
                yy += rowH;
            }
            if (R > 0.01f)
            {
                int fy = ry + repH - 38;
                Fill(rx0 + 20, fy - 6, rx1 - 20, fy - 5, rule, 0.6f * R);
                RRect(rx0 + 20, fy, rx0 + 46, fy + 26, 13, frame, R); RRect(rx0 + 22, fy + 2, rx0 + 44, fy + 24, 11, Rgb(60, 56, 52), R);
                Text(S20, rx0 + 33, fy + 3, "B", cream2, 1, R); Text(T18, rx0 + 54, fy + 4, "WALK AWAY", type, 0, R);
                if (rows > 1) Text(T18, rx1 - 22, fy + 4, "UP / DOWN CHOOSE", Rgb(120, 110, 95), 2, R);
            }
            else if (A > 0.9f) Text(T18, x0 + BW - padX, y1 - 26, "A  SKIP", Rgb(130, 120, 100), 2, A);
        }
        else if (v.menu && v.saves)
        {   // 11 Dec 2026 (user: multiple profiles, each with multiple saves): the profile / save slot sheet - the game's paper, the
            // title in script, a blue pen note, one typewriter line per profile / slot, the chosen one under a maroon bar
            const uint32_t paper = Rgb(236, 230, 212), paperDk = Rgb(206, 196, 170), frame = Rgb(12, 11, 10), script = Rgb(34, 28, 24),
                           pen = Rgb(36, 66, 168), maroon = Rgb(128, 28, 26), rule = Rgb(156, 116, 46), type = Rgb(26, 23, 20), faint = Rgb(120, 110, 96);
            float t = std::clamp(v.pop, 0.0f, 1.0f);
            Fill(0, 0, W, H, Rgb(6, 6, 5), 0.86f * t);
            const int n = (int)v.rows.size(), rowH = 44, X0 = 300, X1 = 980, listH = std::max(n, 4) * rowH;
            const int Y0 = std::max(24, (H - (listH + 210)) / 2), Y1 = Y0 + listH + 210;
            RRect(X0 + 8, Y0 + 10, X1 + 8, Y1 + 10, 26, Rgb(0, 0, 0), 0.40f * t);
            RRect(X0 - 10, Y0 - 10, X1 + 10, Y1 + 10, 30, frame, 0.97f * t);
            RRect(X0, Y0, X1, Y1, 22, paper, t);
            for (int k = 0; k < 14; k++) { float al = 0.16f * (1 - k / 14.0f) * t; Fill(X0 + k, Y0 + 22, X0 + k + 1, Y1 - 22, paperDk, al); Fill(X1 - k - 1, Y0 + 22, X1 - k, Y1 - 22, paperDk, al); }
            Text(P48, X0 + 34, Y0 + 14, v.title, script, 0, t);
            Text(K24, X0 + 38, Y0 + 82, v.savesSub, pen, 0, t);
            Fill(X0 + 30, Y0 + 122, X1 - 30, Y0 + 124, rule, t);
            int y = Y0 + 136;
            for (int i = 0; i < n; i++, y += rowH)
            {
                bool sel = i == v.sel; const auto& r = v.rows[i];
                if (sel) RRect(X0 + 26, y - 4, X1 - 26, y + rowH - 10, 8, maroon, t);
                Text(T22, X0 + 46, y + 2, Upper(r.left), sel ? Rgb(246, 236, 214) : type, 0, t);
                if (!r.right.empty()) Text(T18, X1 - 46, y + 5, Upper(r.right), sel ? Rgb(246, 236, 214) : r.dim ? faint : pen, 2, t);
            }
            Fill(X0 + 30, Y1 - 64, X1 - 30, Y1 - 62, rule, t);
            {
                auto Btn = [&](int x, int yy, char k, const char* label) {
                    RRect(x, yy, x + 26, yy + 26, 13, Rgb(14, 12, 10), t); RRect(x + 2, yy + 2, x + 24, yy + 24, 11, Rgb(60, 56, 52), t);
                    std::string ks(1, k); Text(S20, x + 13, yy + 3, ks, Rgb(246, 240, 222), 1, t);
                    Text(T18, x + 34, yy + 3, label, type, 0, t); return x + 44 + TextW(T18, label) + 22; };
                int bx = Btn(X0 + 40, Y1 - 46, 'A', "CHOOSE"); if (v.footer.find("X remove") != std::string::npos) bx = Btn(bx, Y1 - 46, 'X', "REMOVE"); if (v.footer.find("Y rename") != std::string::npos) bx = Btn(bx, Y1 - 46, 'Y', "RENAME"); if (v.footer.find("B back") != std::string::npos) Btn(bx, Y1 - 46, 'B', "BACK");
            }
        }
        else if (v.menu && v.pause)
        {   // 6 Dec 2026 (user: the Start menu like the game's own Playground screen): its layout - a dark vignette frame round the
            // picture, the choices as a short list of dark bars on the left (the chosen one red with the white stroke), a paper card at
            // the top right saying what the choice does, and the big tan tab words along the bottom
            const uint32_t bar = Rgb(58, 34, 28), barRed = Rgb(150, 22, 20), cream = Rgb(236, 224, 196), tan = Rgb(196, 132, 74), tanHi = Rgb(240, 196, 120);
            const uint32_t paper = Rgb(238, 226, 196), ink = Rgb(26, 20, 16), title = Rgb(120, 24, 18);
            float t = std::clamp(v.pop, 0.0f, 1.0f);
            // frame: dark edges, softer inside
            for (int k = 0; k < 40; k++) { float a = 0.75f * (1.0f - k / 40.0f) * t; Fill(0, k * 2, W, k * 2 + 2, Rgb(0, 0, 0), a); Fill(0, H - k * 2 - 2, W, H - k * 2, Rgb(0, 0, 0), a); Fill(k * 2, 0, k * 2 + 2, H, Rgb(0, 0, 0), a); Fill(W - k * 2 - 2, 0, W - k * 2, H, Rgb(0, 0, 0), a); }
            Fill(0, 0, W, H, Rgb(8, 10, 8), 0.25f * t);
            Fill(0, H - 120, W, H - 116, Rgb(0, 0, 0), 0.55f * t); Fill(0, H - 116, W, H, Rgb(0, 0, 0), 0.45f * t);
            // (user: only the bottom row - the list and the card in the middle are gone)
            // the tab words along the bottom
            {
                int n = (int)v.rows.size(), tx = n >= 5 ? 90 : 170, gap = (W - 2 * tx) / std::max(1, n);
                for (int i = 0; i < n; i++)
                {
                    int cx = tx + gap * i + gap / 2; bool sel = i == v.sel;
                    Text(S34, cx, H - 96, v.rows[i].left, sel ? tanHi : tan, 1, t);
                    if (sel) { int w = TextW(S34, v.rows[i].left); Fill(cx - w / 2, H - 54, cx + w / 2, H - 50, tanHi, t); }
                    if (!v.rows[i].right.empty() && v.title == "Settings") Text(M40, cx, H - 170, v.rows[i].right, sel ? tanHi : tan, 1, t);   // the value over its word
                }
            }
        }
        else if (v.menu && (v.recruit || v.team))
        {   // 6 Dec 2026 (user: make it look like the game): the game's Team Details paper - cream parchment in a dark frame, the title in
            // script, a blue pen note, a maroon badge per player, his name in brown, "SHOOTING.......12" lines with the numbers in blue
            const uint32_t paper = Rgb(236, 230, 212), paperDk = Rgb(206, 196, 170), frame = Rgb(12, 11, 10), script = Rgb(34, 28, 24),
                           pen = Rgb(36, 66, 168), brown = Rgb(112, 58, 22), maroon = Rgb(128, 28, 26), rule = Rgb(156, 116, 46), type = Rgb(26, 23, 20);
            static const char* kNm[8] = { "SHOOTING", "PASSING", "DUNKING", "BOARDS/BLOCKS", "HANDLES", "STEALS", "POWER", "SPEED" };
            auto Paper = [&](int x0, int y0, int x1, int y1) {
                RRect(x0 + 8, y0 + 10, x1 + 8, y1 + 10, 26, Rgb(0, 0, 0), 0.40f);
                RRect(x0 - 10, y0 - 10, x1 + 10, y1 + 10, 30, frame, 0.97f);
                RRect(x0, y0, x1, y1, 22, paper, 1);
                for (int k = 0; k < 14; k++) { float al = 0.16f * (1 - k / 14.0f); Fill(x0 + k, y0 + 22, x0 + k + 1, y1 - 22, paperDk, al); Fill(x1 - k - 1, y0 + 22, x1 - k, y1 - 22, paperDk, al); }
                for (int k = 0; k < 12; k++) { float al = 0.14f * (1 - k / 12.0f); Fill(x0 + 22, y0 + k, x1 - 22, y0 + k + 1, paperDk, al); Fill(x0 + 22, y1 - k - 1, x1 - 22, y1 - k, paperDk, al); }
            };
            auto Badge = [&](int cx, int y, const std::string& n) {
                RRect(cx - 30, y + 4, cx + 30, y + 58, 9, Rgb(20, 16, 14), 0.9f);
                RRect(cx - 27, y, cx + 27, y + 54, 8, Rgb(232, 214, 176), 1); RRect(cx - 24, y + 3, cx + 24, y + 51, 6, maroon, 1);
                Text(S34, cx, y + 7, n, Rgb(246, 236, 214), 1); };
            auto Line = [&](int x0, int x1, int y, const char* label, int val) {
                std::string l = label, num = std::to_string(val);
                int lw = TextW(T22, l), nw = TextW(T22, num), dw = std::max(1, TextW(T22, "."));
                Text(T22, x0, y, l, type); int dots = (x1 - x0 - lw - nw - 6) / dw;
                if (dots > 0) Text(T22, x0 + lw + 2, y, std::string(dots, '.'), type);
                Text(T22, x1, y, num, pen, 2); };
            auto Btn = [&](int x, int y, char k, const char* label) {
                RRect(x, y, x + 26, y + 26, 13, Rgb(14, 12, 10), 1); RRect(x + 2, y + 2, x + 24, y + 24, 11, Rgb(60, 56, 52), 1);
                std::string ks(1, k); Text(S20, x + 13, y + 3, ks, Rgb(246, 240, 222), 1);
                Text(T18, x + 34, y + 3, label, type); return x + 44 + TextW(T18, label) + 22; };
            if (v.recruit && !v.cardName.empty())
            {   // his card at the right; he stands on the left of the picture
                const int X0 = 806, X1 = 1246, Y0 = 52, Y1 = 690;
                Paper(X0, Y0, X1, Y1);
                Text(P48, X0 + 30, Y0 + 14, "Recruit", script);
                int b1 = 0; for (int a = 1; a < 8 && a < (int)v.cardVals.size(); a++) if (v.cardVals[a] > v.cardVals[b1]) b1 = a;
                int b2 = b1 == 0 ? 1 : 0; for (int a = 0; a < 8 && a < (int)v.cardVals.size(); a++) if (a != b1 && v.cardVals[a] > v.cardVals[b2]) b2 = a;
                std::string note = std::string("BEST AT: ") + kNm[b1] + " AND " + kNm[b2];
                if (TextW(K24, note) > X1 - X0 - 60) note = std::string(kNm[b1]) + " AND " + kNm[b2];
                Text(K24, X0 + 34, Y0 + 84, note, pen);
                Badge(X0 + 66, Y0 + 124, std::to_string(v.cardOvr));
                Text(S20, X0 + 112, Y0 + 126, v.cardName, brown);
                { std::string a = v.cardSub, b2s; size_t k = a.find("  -  "); if (k != std::string::npos) { b2s = a.substr(k + 5); a = a.substr(0, k); }
                  Text(T18, X0 + 112, Y0 + 152, Upper(a), type); if (!b2s.empty()) Text(T18, X0 + 112, Y0 + 174, Upper(b2s), pen); }
                Fill(X0 + 30, Y0 + 204, X1 - 30, Y0 + 206, rule, 1);
                int y = Y0 + 222;
                for (int a = 0; a < 8 && a < (int)v.cardVals.size(); a++) { Line(X0 + 50, X1 - 50, y, kNm[a], v.cardVals[a]); y += 41; }
                Fill(X0 + 30, Y1 - 64, X1 - 30, Y1 - 62, rule, 1);
                if (v.cardLocked) Btn(X0 + 40, Y1 - 46, 'B', "LEAVE"); else { int bx = Btn(X0 + 40, Y1 - 46, 'A', "RECRUIT"); Btn(bx, Y1 - 46, 'B', "LEAVE"); }
            }
            if (v.team)
            {   // Start > Team: the whole team across the page
                const int X0 = 70, X1 = 1210, Y0 = 34, Y1 = 686;
                Paper(X0, Y0, X1, Y1);
                Text(P48, X0 + 40, Y0 + 22, v.title, script);
                Text(K24, X0 + 170, Y0 + 92, v.teamNote, pen);
                int n = std::max(1, (int)v.teamNames.size()), colW = (X1 - X0 - 80) / 3;
                for (int k = 0; k < (int)v.teamNames.size(); k++)
                {
                    int cx0 = X0 + 40 + k * colW, cx1 = cx0 + colW - 40;
                    if (k > 0) Fill(cx0 - 22, Y0 + 150, cx0 - 19, Y1 - 90, rule, 1);
                    Badge(cx0 + 60, Y0 + 150, std::to_string(k + 1));
                    std::string nm = v.teamNames[k]; while (nm.size() > 3 && TextW(S20, nm) > cx1 - cx0) nm.pop_back();
                    Text(S20, cx0 + 4, Y0 + 222, nm, brown);
                    int y = Y0 + 262;
                    for (int a = 0; a < 8 && a < (int)v.teamVals[k].size(); a++) { Line(cx0 + 18, cx1, y, kNm[a], v.teamVals[k][a]); y += 38; }
                }
                (void)n;
                Btn(X0 + 40, Y1 - 52, 'B', "BACK");
            }
        }
        else if (v.menu)
        {   // 4 Dec 2026: the choice card sits at the right of the free-roam view (the park stays visible), Homecourt colours with a
            // modern finish: a cream paper header with the title in marker ink, dark glass body, gold accent, button hints at the bottom
            const int X0 = 800, X1 = 1252, bodyW = X1 - X0 - 48;
            std::vector<std::string> lines; { std::string line, word, body = v.body + " ";
                for (char c : body) { if (c != ' ') { word += c; continue; } std::string t = line.empty() ? word : line + " " + word;
                    if (TextW(S20, t) > bodyW) { lines.push_back(line); line = word; } else line = t; word.clear(); }
                if (!line.empty()) lines.push_back(line); }
            const int rows = int(v.rows.size()), rowH = 36, headH = 62;
            int h = headH + (v.speaker.empty() ? 12 : 34) + int(lines.size()) * 23 + (lines.empty() ? 0 : 14) + rows * rowH + 56;
            const int Y1 = 684, Y0 = std::max(140, Y1 - h);
            const uint32_t paper = Rgb(240, 232, 210), red = Rgb(150, 36, 30), glass = Rgb(16, 15, 14), green = Rgb(60, 170, 70);
            RRect(X0 + 6, Y0 + 8, X1 + 6, Y1 + 8, 18, Rgb(0, 0, 0), 0.35f);              // soft shadow
            RRect(X0, Y0, X1, Y1, 16, glass, 0.86f);
            RRect(X0, Y0, X1, Y0 + headH, 16, paper, 0.98f); Fill(X0, Y0 + headH - 16, X1, Y0 + headH, paper, 0.98f);
            Fill(X0, Y0 + headH, X1, Y0 + headH + 4, gold, 1);                             // gold seam under the header
            Fill(X0, Y0 + 14, X0 + 6, Y0 + headH - 10, red, 1);                              // red tab at the header's left edge
            Text(M40, X0 + 24, Y0 + 12, v.title, ink);
            int y = Y0 + headH + 14;
            if (!v.speaker.empty()) { Text(S20, X0 + 24, y, Upper(v.speaker), gold); y += 26; } else y += 4;
            for (auto& l : lines) { Text(S20, X0 + 24, y, l, cream); y += 23; }
            if (!lines.empty()) y += 14;
            for (int i = 0; i < rows; i++)
            {
                bool sel = i == v.sel;
                if (sel) { RRect(X0 + 14, y - 4, X1 - 14, y + rowH - 6, 10, gold, 0.95f); Fill(X0 + 14, y + 2, X0 + 18, y + rowH - 12, red, 1); }
                else Fill(X0 + 24, y + rowH - 6, X1 - 24, y + rowH - 5, cream, 0.08f);
                uint32_t c = sel ? ink : v.rows[i].dim ? dim : cream;
                // long labels: the smaller face, then cut with "..." so nothing runs past the card or into the right-hand value
                int room = X1 - X0 - 64 - (v.rows[i].right.empty() ? 0 : TextW(S20, v.rows[i].right) + 16);
                std::string lt = v.rows[i].left; const Font* lf = &M26;
                if (TextW(M26, lt) > room) { lf = &S20; while (lt.size() > 3 && TextW(S20, lt + "...") > room) lt.pop_back(); if (lt != v.rows[i].left) lt += "..."; }
                Text(*lf, X0 + 30, lf == &M26 ? y - 2 : y + 3, lt, c);
                Text(S20, X1 - 28, y + 3, v.rows[i].right, sel ? ink : v.rows[i].dim ? dim : gold, 2);
                y += rowH;
            }
            // button hints: A select  B back (and the screen's own footer text, if any)
            int fy = Y1 - 36;
            auto Btn = [&](int x, char k, uint32_t col, const char* label) {
                RRect(x, fy, x + 24, fy + 24, 12, col, 1); std::string ks(1, k); Text(S20, x + 12, fy + 2, ks, Rgb(255, 255, 255), 1);
                Text(S20, x + 32, fy + 2, label, cream); return x + 40 + TextW(S20, label) + 18; };
            // the footer reads like "3 of 29   A choose   B back": "A ..." / "B ..." become button hints, the rest is shown on the right
            std::string aL, bL, extra; { std::string f = v.footer + "   "; size_t at = 0;
                for (size_t e; (e = f.find("   ", at)) != std::string::npos; at = e + 3) { std::string t = f.substr(at, e - at); if (t.empty()) continue;
                    if (t.size() > 2 && t[0] == 'A' && t[1] == ' ') aL = t.substr(2); else if (t.size() > 2 && t[0] == 'B' && t[1] == ' ') bL = t.substr(2); else extra += (extra.empty() ? "" : "  ") + t; } }
            auto Cap = [](std::string t) { if (!t.empty()) t[0] = char(toupper((unsigned char)t[0])); return t; };
            int fx = X0 + 24; if (!aL.empty()) fx = Btn(fx, 'A', green, Cap(aL).c_str()); if (!bL.empty()) fx = Btn(fx, 'B', red, Cap(bL).c_str());
            if (!extra.empty() && TextW(S20, extra) < X1 - 24 - fx) Text(S20, X1 - 24, fy + 2, extra, dim, 2);
        }
    }
    ID3D11VertexShader* g_vs = nullptr; ID3D11PixelShader* g_ps = nullptr; ID3D11BlendState* g_blend = nullptr; ID3D11SamplerState* g_smp = nullptr;
    int g_drawn = 0;
    const char* kSrc = R"(
Texture2D<float4> t : register(t0); SamplerState s : register(s0);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V vs_main(uint id : SV_VertexID) { V o; o.uv = float2((id << 1) & 2, id & 2); o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }
float4 ps_main(V i) : SV_Target { return t.Sample(s, i.uv); }
)";
#endif
}

int NbashCamGet(); void NbashCamSet(int); const char* NbashCamName(int); const char* NbashCamHint(int); bool NbashCamAvailable(); extern const int kNbashCamCount;
extern const int kNbashGfxRows; const char* NbashGfxName(int); const char* NbashGfxValue(int); const char* NbashGfxHint(int); void NbashGfxStep(int row, int d);
namespace
{
    void DrawCamMenu()
    {
        const uint32_t gold = Rgb(255, 205, 70), cream = Rgb(246, 240, 222), soft = Rgb(170, 160, 140), dark = Rgb(10, 10, 12), red = Rgb(140, 34, 34);
        int n = kNbashCamCount, rowH = 62, X0 = 400, X1 = 880, Y0 = 150, Y1 = Y0 + 96 + n * rowH + 86, sel = g_camSel.load();
        RRect(X0 - 6, Y0 - 6, X1 + 6, Y1 + 6, 22, gold, 0.9f);
        RRect(X0, Y0, X1, Y1, 18, dark, 0.93f);
        Text(M40, (X0 + X1) / 2, Y0 + 26, "CAMERA", gold, 1);
        for (int i = 0; i < n; i++)
        {
            int y = Y0 + 92 + i * rowH;
            if (i == sel) RRect(X0 + 22, y - 4, X1 - 22, y + rowH - 10, 12, red, 0.95f);
            Text(S34, X0 + 44, y + 2, NbashCamName(i), i == sel ? cream : soft);
            if (i == sel) Text(S20, X0 + 44, y + 34 - 6 + 6, NbashCamHint(i), cream, 0, 0.0f);
        }
        Text(S20, (X0 + X1) / 2, Y1 - 78, NbashCamHint(sel), cream, 1);
        Text(S20, (X0 + X1) / 2, Y1 - 44, "Up / Down: choose     LB / RB: Graphics     A or Back: close", soft, 1);
    }
    void DrawGfxMenu()
    {
        const uint32_t gold = Rgb(255, 205, 70), cream = Rgb(246, 240, 222), soft = Rgb(170, 160, 140), dark = Rgb(10, 10, 12), red = Rgb(140, 34, 34);
        int n = kNbashGfxRows, rowH = 62, X0 = 340, X1 = 940, Y0 = 150, Y1 = Y0 + 96 + n * rowH + 86, sel = g_gfxSel.load();
        RRect(X0 - 6, Y0 - 6, X1 + 6, Y1 + 6, 22, gold, 0.9f);
        RRect(X0, Y0, X1, Y1, 18, dark, 0.93f);
        Text(M40, (X0 + X1) / 2, Y0 + 26, "GRAPHICS", gold, 1);
        for (int i = 0; i < n; i++)
        {
            int y = Y0 + 92 + i * rowH;
            if (i == sel) RRect(X0 + 22, y - 4, X1 - 22, y + rowH - 10, 12, red, 0.95f);
            Text(S34, X0 + 44, y + 2, NbashGfxName(i), i == sel ? cream : soft);
            Text(S34, X1 - 44, y + 2, std::string(i == sel ? "<  " : "") + NbashGfxValue(i) + (i == sel ? "  >" : ""), i == sel ? gold : soft, 2);
        }
        Text(S20, (X0 + X1) / 2, Y1 - 78, NbashGfxHint(sel), cream, 1);
        Text(S20, (X0 + X1) / 2, Y1 - 44, NbashCamAvailable() ? "Up / Down: choose     Left / Right: change     LB / RB: Camera     B: back" : "Up / Down: choose     Left / Right: change     B: back", soft, 1);
    }
}
namespace { std::atomic<uint64_t> g_acceptMs{0}; }
uint64_t NbashMsSinceAccept() { uint64_t t = g_acceptMs.load(); return t ? GetTickCount64() - t : 1000000; }
void NbashGfxMenuOpen()      // from the game's own Options screen (optionsmenu.cpp)
{
    if (g_open || g_gfxOpen) return;
    g_camOpen = false; g_gfxOpen = true; g_gfxFromGame = true; g_version++; Log("[graphics menu] opened from the Options screen\n");
}
void NbashGfxMenuToggle()
{
    if (g_open) return;
    bool o = !g_gfxOpen.load(); if (o) g_camOpen = false;
    g_gfxOpen = o; g_version++; Log("[graphics menu] %s\n", o ? "opened" : "closed");
}
// camera options menu: toggled by the pad's Back button or F2; up / down picks (applies at once and is remembered)
void NbashGfxMenuToggle();
void NbashCamMenuToggle()
{
    if (g_gfxOpen) { NbashGfxMenuToggle(); return; }
    if (!NbashCamAvailable()) { NbashGfxMenuToggle(); return; }
    if (g_open) return;
    bool o = !g_camOpen.load(); if (o) g_camSel = NbashCamGet();
    g_camOpen = o; g_version++; Log("[camera menu] %s\n", o ? "opened" : "closed");
}
void NbashCamMenuMove(int d)
{
    if (!g_camOpen) return;
    int s = ((g_camSel.load() + d) % kNbashCamCount + kNbashCamCount) % kNbashCamCount; g_camSel = s; NbashCamSet(s); g_version++;
}
bool NbashStatsOpen() { return g_open.load() || g_camOpen.load() || g_gfxOpen.load(); }
std::vector<int> NbashStatsPlayerIds() { Load(); std::vector<int> v; std::lock_guard lk(g_mx); for (auto& p : g_players) v.push_back(p.id); return v; }

// called by the input code with player 1's fresh button presses (XInput bits); returns true if it took the input
bool NbashStatsInput(uint16_t pressed, bool inMatch)
{
    // the menus and the game read the pad through two routes; a press seen by both counts once
    {
        static uint64_t last[16];
        uint64_t now = GetTickCount64(); uint16_t fresh = 0;
        for (int b = 0; b < 16; b++) if (pressed & (1 << b)) { if (now - last[b] > 150) fresh |= uint16_t(1 << b); last[b] = now; }
        if (!fresh) return g_open.load() || g_camOpen.load() || g_gfxOpen.load();
        pressed = fresh;
    }
    if (pressed & 0x1000) g_acceptMs = GetTickCount64();
    if (g_gfxOpen)
    {
        if (pressed & (0x2000 | 0x0010 | 0x0020)) { NbashGfxMenuToggle(); return true; }      // B, Start or Back closes
        if ((pressed & (0x0100 | 0x0200)) && NbashCamAvailable()) { g_gfxOpen = false; g_camSel = NbashCamGet(); g_camOpen = true; g_version++; return true; }
        if (pressed & 0x0001) { g_gfxSel = (g_gfxSel.load() + kNbashGfxRows - 1) % kNbashGfxRows; g_version++; }
        if (pressed & 0x0002) { g_gfxSel = (g_gfxSel.load() + 1) % kNbashGfxRows; g_version++; }
        if (pressed & 0x0004) { NbashGfxStep(g_gfxSel.load(), -1); g_version++; }
        if (pressed & 0x0008) { NbashGfxStep(g_gfxSel.load(), +1); g_version++; }      // right = next value (A does nothing: the panel is opened with A from the game's Options row)
        return true;
    }
    if (g_camOpen)
    {
        if (pressed & (0x0100 | 0x0200)) { g_camOpen = false; g_gfxOpen = true; g_version++; return true; }      // LB / RB: graphics page
        if (pressed & 0x0020) { NbashCamMenuToggle(); return true; }
        if (pressed & (0x1000 | 0x2000 | 0x0010)) NbashCamMenuToggle();        // A, B or Start closes
        if (pressed & 0x0001) NbashCamMenuMove(-1);
        if (pressed & 0x0002) NbashCamMenuMove(+1);
        return true;
    }
    if (!g_open)
    {
        // (14 Nov: the pad's Back button no longer opens the graphics overlay - the user wants these settings inside the game's own Options screen; F1 only)
        if (false && !inMatch && (pressed & 0x0020)) { NbashGfxMenuToggle(); return true; }      // pad Back button (keyboard: Backspace) in the menus: graphics options. In a match Back stays the game's own (camera); there use F1
        // 15 Nov: opens ONLY on the Select Team & Players screen while a player is hovered (selecthover.cpp), on that player
        void NbashSelectInput(uint16_t); int NbashSelectHovered(std::vector<uint32_t>*, int*);
        if (!inMatch && (pressed & 0x0100))
        {
            std::vector<uint32_t> ids; int idx = 0; int hov = NbashSelectHovered(&ids, &idx);
            { static int n = 0; if (n++ < 200) Log("[stats] LB in the menus: hovered player id %d (cursor %d of %d)\n", hov, idx, int(ids.size())); }
            if (hov >= 0)
            {
                Load(); std::lock_guard lk(g_mx); g_focus.clear(); g_focusTeam.clear();
                for (size_t i = 0; i < g_players.size(); i++) if (g_players[i].id == hov) { g_focus.push_back(int(i)); break; }      // 16:22: that player ONLY
                if (!g_focus.empty())
                {
                    int pi = -1; for (size_t i = 0; i < g_players.size(); i++) if (g_players[i].id == hov) pi = int(i);
                    g_slot = 0; for (size_t k = 0; k < g_focus.size(); k++) if (g_focus[k] == pi) g_slot = int(k);
                    for (auto& tm : g_teams) for (int q : tm.players) if (q == pi) g_focusTeam = tm.city + " " + tm.name;
                    g_open = true; g_version++; Log("[stats] opened on the hovered player (id %d)\n", hov); return true;
                }
            }
            return false;
        }
        if (!inMatch) NbashSelectInput(pressed);
        return false;
    }
    if ((pressed & 0x0100) || (g_focus.empty() && (pressed & 0x2000))) { g_open = false; Log("[stats] closed\n"); return true; }      // from the select screen only LB closes (B also reached the game there and sent it back to the team card)
    if (!g_focus.empty())      // opened from the select screen: that player only, no paging; left / right change his shoes too (like X / Y)
    {
        if (pressed & 0x0008) pressed |= 0x4000;
        if (pressed & 0x0004) pressed |= 0x8000;
        pressed &= uint16_t(~(0x0001 | 0x0002 | 0x0004 | 0x0008));
    }
    if (pressed & (0x4000 | 0x8000))      // X = next shoe, Y = previous (shoes.cpp)
    {
        void NbashShoeStep(uint32_t, int);
        std::string f, l; uint32_t ch = 0;
        {
            std::lock_guard lk(g_mx);
            Team ft; if (!g_focus.empty()) ft.players = g_focus;
            if (!g_teams.empty())
            {
                const Team& t = !g_focus.empty() ? ft : g_teams[size_t(((g_team % int(g_teams.size())) + int(g_teams.size())) % int(g_teams.size()))];
                const Player& p = g_players[size_t(t.players[size_t(((g_slot % int(t.players.size())) + int(t.players.size())) % int(t.players.size()))])];
                f = p.first; l = p.last; ch = p.chash;
            }
        }
        if (ch) NbashShoeStep(ch, (pressed & 0x4000) ? +1 : -1);
        g_version++;
    }
    if (pressed & 0x0004) { g_slot--; g_version++; }
    if (pressed & 0x0008) { g_slot++; g_version++; }
    if (pressed & 0x0001) { g_team--; g_slot = 0; g_version++; }
    if (pressed & 0x0002) { g_team++; g_slot = 0; g_version++; }
    return true;
}

#ifndef STATTEST
// called by the renderer after the game picture is drawn into the window's viewport
void NbashStatsDraw(ID3D11Device* dev, ID3D11DeviceContext* ctx)
{
    BlockView bv; const bool blockOn = !g_open && !g_camOpen && !g_gfxOpen && NbashBlockGetView(bv);
    if (!g_open && !g_camOpen && !g_gfxOpen && !blockOn) return;
    if (!g_vs)
    {
        ID3DBlob* vb = NbashCompileShader(kSrc, "stats_vs", "vs_5_0", "vs_main");
        ID3DBlob* pb = NbashCompileShader(kSrc, "stats_ps", "ps_5_0", "ps_main");
        if (!vb || !pb) { Log("[stats] shader compile failed\n"); g_open = false; g_camOpen = false; g_gfxOpen = false; return; }
        dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &g_vs);
        dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &g_ps);
        D3D11_TEXTURE2D_DESC td{}; td.Width = W; td.Height = H; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        dev->CreateTexture2D(&td, nullptr, &g_tex); dev->CreateShaderResourceView(g_tex, nullptr, &g_srv);
        D3D11_BLEND_DESC bd{}; auto& rt = bd.RenderTarget[0]; rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_SRC_ALPHA; rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA; rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE; rt.DestBlendAlpha = D3D11_BLEND_ZERO; rt.BlendOpAlpha = D3D11_BLEND_OP_ADD; rt.RenderTargetWriteMask = 15;
        dev->CreateBlendState(&bd, &g_blend);
        D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
        dev->CreateSamplerState(&sd, &g_smp);
    }
    if (blockOn)
    {   // The Block overlay (only when none of the other screens is open)
        static int drawnBlock = -1; int bvVer = NbashBlockViewVersion();
        if (drawnBlock != bvVer || g_drawn != -2) { drawnBlock = bvVer; g_drawn = -2; g_px.assign(size_t(W) * H, 0); DrawBlock(bv); ctx->UpdateSubresource(g_tex, 0, nullptr, g_px.data(), W * 4, 0); }
    }
    else if (g_drawn != g_version) { g_drawn = g_version; Draw(); ctx->UpdateSubresource(g_tex, 0, nullptr, g_px.data(), W * 4, 0); }
    ctx->VSSetShader(g_vs, nullptr, 0); ctx->PSSetShader(g_ps, nullptr, 0);
    ctx->PSSetShaderResources(0, 1, &g_srv); ctx->PSSetSamplers(0, 1, &g_smp);
    float bf[4] = {}; ctx->OMSetBlendState(g_blend, bf, 0xFFFFFFFF);
    ctx->Draw(3, 0);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
}
#endif
