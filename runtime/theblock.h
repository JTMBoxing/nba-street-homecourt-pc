// The Block - shared between theblock.cpp (game logic) and statscreen.cpp (drawing).
#pragma once
#include <string>
#include <vector>
#include <cstdint>

struct BlockRow { std::string left, right; bool dim = false; };
struct BlockMarker { float x, y, scale; std::string name, sub; bool isNear; std::vector<float> ring; bool edge = false; int tint = 0; float dist = 0; };   // tint: 0 gold station, 1 red crew, 2 boss, 3 blue recruit   // screen 1280x720; ring = x,y pairs (closed)
struct BlockView
{
    // always-on strip (top left) while on the court
    bool hud = false; std::string hudTitle, hudLine1, hudLine2;
    // "press Y" prompt near a station (bottom centre)
    std::string prompt;
    // drill / challenge timer (top centre)
    std::string timer;
    // short message (centre, fades)
    std::string toast;
    // station markers in the world (projected through the park camera)
    std::vector<BlockMarker> markers;
    // open menu or conversation
    bool menu = false; std::string title, speaker, body; std::vector<BlockRow> rows; int sel = -1; std::string footer;
    // a person talking to you: drawn as a speech bubble over his head (bx, by = screen point above the head; anchored = on screen)
    bool bubble = false, anchored = false; float bx = 0, by = 0;
    // the line is spoken: pop = bubble pop-in 0..1, reveal = characters of body shown so far (-1 = all), replies = 0..1 fade-in once said
    float pop = 1, replies = 1; int reveal = -1;
    float selPos = -1;                 // the highlight's animated row (slides between replies); -1 = use sel
    bool closing = false;              // the bubble is on its way out (pop runs 1 -> 0)
    // "talk" hint over the person you are standing next to (screen point above his head)
    bool talkHint = false; float tx = 0, ty = 0; std::string talkName;
    bool pause = false;                // Start menu: drawn full screen like the game's own pause screen
    // 6 Dec 2026, recruiting: the ballers listed down the left side (rows / sel), the highlighted one's ratings on a card at the right
    // 6 Dec 2026, Start menu > Team: the game's Team Details look (you and your two team mates, 8 ratings each)
    bool team = false; std::vector<std::string> teamNames; std::vector<std::vector<int>> teamVals; std::string teamNote;
    bool recruit = false; bool cardLocked = false; bool saves = false; std::string savesSub; std::string cardName, cardSub; int cardOvr = 0; std::vector<std::string> cardLabels; std::vector<int> cardVals;
};
int NbashBlockViewVersion();                 // changes whenever the view changes
bool NbashBlockGetView(BlockView& out);      // false = nothing to draw
void NbashBlockCamera(float ex, float ey, float ez, float lx, float ly, float lz, float fov);   // court metres, from drivecam
