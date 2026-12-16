#pragma once
// On-screen PlayStation pad for touch screens: D-pad, four face buttons, L1/L2/R1/R2, Start, Select and a menu button.
// Drawn with the menu canvas (so it uses the same Vulkan path) in screen pixels; buttons are the union of all fingers that are down.
#include <cstdint>
#include <vector>

#include "input_state.hpp"
#include "ui.hpp"

namespace cb2android {

class TouchControls {
public:
    float opacity = 0.45f;     // 0.1 .. 1
    float sizeScale = 1.0f;    // 0.6 .. 1.6
    // PlayStation pad bits (0 = pressed) for the fingers on the screen. `menuTapped` becomes true on the frame the menu button is touched.
    uint16_t read(const std::vector<TouchPoint>& touches, float screenW, float screenH, bool& menuPressed) const;
    void draw(cb2ui::Canvas& canvas, const std::vector<TouchPoint>& touches, float screenW, float screenH) const;

private:
    struct Rect { float x, y, w, h; };
    struct Layout;
    static void layout(float w, float h, float scale, Layout& out);
};

}  // namespace cb2android
