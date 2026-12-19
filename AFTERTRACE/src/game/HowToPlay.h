#pragma once

#include <imgui.h>

namespace at {

// The "How to play" guide: a few illustrated pages, opened from the main menu, lobby and pause menu,
// and shown once on first launch. Plus short tips shown at the start of a match.
class HowToPlay {
public:
    void open(int page = 0) {
        open_ = true;
        page_ = page;
    }
    bool isOpen() const { return open_; }
    // Draws the guide if open. Returns true on the frame the player closes it.
    bool draw(float uiScale, ImFont* titleFont);

    static int pageCount();

private:
    bool open_ = false;
    int page_ = 0;
};

// A tip for this moment of the match (rotates every few seconds), or nullptr once the tips are over.
const char* matchTip(float secondsIntoMatch);

} // namespace at
