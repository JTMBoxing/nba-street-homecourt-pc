// The Block - shared between theblock.cpp (game logic) and statscreen.cpp (drawing).
#pragma once
#include <string>
#include <vector>
#include <cstdint>

struct BlockRow { std::string left, right; bool dim = false; };
struct BlockMarker { float x, y, scale; std::string name, sub; bool isNear; std::vector<float> ring; bool edge = false; int tint = 0; };   // tint: 0 gold station, 1 red crew, 2 boss, 3 blue recruit   // screen 1280x720; ring = x,y pairs (closed)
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
};
int NbashBlockViewVersion();                 // changes whenever the view changes
bool NbashBlockGetView(BlockView& out);      // false = nothing to draw
void NbashBlockCamera(float ex, float ey, float ez, float lx, float ly, float lz, float fov);   // court metres, from drivecam
