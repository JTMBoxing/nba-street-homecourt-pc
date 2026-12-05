// The Block - shared between theblock.cpp (game logic) and statscreen.cpp (drawing).
#pragma once
#include <string>
#include <vector>
#include <cstdint>

struct BlockRow { std::string left, right; bool dim = false; };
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
    // open menu or conversation
    bool menu = false; std::string title, speaker, body; std::vector<BlockRow> rows; int sel = -1; std::string footer;
};
int NbashBlockViewVersion();                 // changes whenever the view changes
bool NbashBlockGetView(BlockView& out);      // false = nothing to draw
