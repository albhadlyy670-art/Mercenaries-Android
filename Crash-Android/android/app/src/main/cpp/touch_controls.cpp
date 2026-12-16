#include "touch_controls.hpp"

#include <algorithm>
#include <cmath>

namespace cb2android {

namespace {
constexpr uint16_t kSelect = 1u << 0, kStart = 1u << 3, kUp = 1u << 4, kRight = 1u << 5, kDown = 1u << 6, kLeft = 1u << 7,
                   kL2 = 1u << 8, kR2 = 1u << 9, kL1 = 1u << 10, kR1 = 1u << 11, kTriangle = 1u << 12, kCircle = 1u << 13, kCross = 1u << 14, kSquare = 1u << 15;
}

struct TouchControls::Layout {
    float u = 40;                                  // the unit everything is measured in: a tenth of the short side
    float dpadX = 0, dpadY = 0, dpadR = 0;         // centre and radius of the D-pad
    float faceX = 0, faceY = 0, faceOffset = 0, faceR = 0;   // centre of the diamond, distance of a button from it, radius of a button
    Rect l1, l2, r1, r2, start, select, menu;
};

void TouchControls::layout(float w, float h, float scale, Layout& l) {
    l.u = std::min(w, h) / 10.0f * scale;
    const float u = l.u;
    l.dpadR = 2.2f * u;
    l.dpadX = 0.6f * u + l.dpadR;
    l.dpadY = h - 0.6f * u - l.dpadR;
    l.faceOffset = 1.45f * u;
    l.faceR = 1.0f * u;
    l.faceX = w - 0.6f * u - l.faceOffset - l.faceR;
    l.faceY = h - 0.6f * u - l.faceOffset - l.faceR;
    const float bw = 2.1f * u, bh = 1.05f * u, m = 0.4f * u;
    l.l1 = {m, m, bw, bh};
    l.l2 = {m + bw + 0.2f * u, m, bw, bh};
    l.r1 = {w - m - bw, m, bw, bh};
    l.r2 = {w - m - 2 * bw - 0.2f * u, m, bw, bh};
    l.select = {w * 0.5f - bw - 0.15f * u, h - m - bh * 0.9f, bw, bh * 0.9f};
    l.start = {w * 0.5f + 0.15f * u, h - m - bh * 0.9f, bw, bh * 0.9f};
    l.menu = {w * 0.5f - bw * 0.5f, m, bw, bh * 0.9f};
}

uint16_t TouchControls::read(const std::vector<TouchPoint>& touches, float w, float h, bool& menuPressed) const {
    Layout l;
    layout(w, h, sizeScale, l);
    uint16_t pad = 0xFFFF;
    menuPressed = false;
    auto inside = [](const Rect& r, const TouchPoint& t) { return t.x >= r.x && t.x <= r.x + r.w && t.y >= r.y && t.y <= r.y + r.h; };
    for (const TouchPoint& t : touches) {
        // D-pad: the direction of the finger from the centre, diagonals included; a generous radius so a thumb can slide off the edge
        const float dx = t.x - l.dpadX, dy = t.y - l.dpadY, dist = std::sqrt(dx * dx + dy * dy);
        if (dist < l.dpadR * 1.35f && dist > l.dpadR * 0.18f) {
            const float nx = dx / dist, ny = dy / dist;
            if (nx > 0.38f) pad &= uint16_t(~kRight);
            if (nx < -0.38f) pad &= uint16_t(~kLeft);
            if (ny > 0.38f) pad &= uint16_t(~kDown);
            if (ny < -0.38f) pad &= uint16_t(~kUp);
        }
        // face buttons: the nearest one within reach
        struct Face { float ox, oy; uint16_t bit; };
        static const Face faces[4] = {{0, -1, kTriangle}, {0, 1, kCross}, {-1, 0, kSquare}, {1, 0, kCircle}};
        for (const Face& f : faces) {
            const float fx = l.faceX + f.ox * l.faceOffset, fy = l.faceY + f.oy * l.faceOffset;
            const float ddx = t.x - fx, ddy = t.y - fy;
            if (std::sqrt(ddx * ddx + ddy * ddy) < l.faceR * 1.15f) pad &= uint16_t(~f.bit);
        }
        if (inside(l.l1, t)) pad &= uint16_t(~kL1);
        if (inside(l.l2, t)) pad &= uint16_t(~kL2);
        if (inside(l.r1, t)) pad &= uint16_t(~kR1);
        if (inside(l.r2, t)) pad &= uint16_t(~kR2);
        if (inside(l.start, t)) pad &= uint16_t(~kStart);
        if (inside(l.select, t)) pad &= uint16_t(~kSelect);
        if (inside(l.menu, t)) menuPressed = true;
    }
    return pad;
}

void TouchControls::draw(cb2ui::Canvas& c, const std::vector<TouchPoint>& touches, float w, float h) const {
    using cb2ui::rgb;
    Layout l;
    layout(w, h, sizeScale, l);
    bool menuDown = false;
    const uint16_t pad = read(touches, w, h, menuDown);
    auto lit = [&](uint16_t bit) { return (pad & bit) == 0; };
    const float a = opacity;
    auto box = [&](const Rect& r, const char* label, bool on) {
        c.rect(r.x, r.y, r.w, r.h, on ? rgb(255, 210, 90) : rgb(240, 240, 240), on ? rgb(220, 140, 30) : rgb(150, 150, 160), a * (on ? 1.6f : 1.0f));
        const float size = r.h * 0.55f;
        c.text(label, r.x + (r.w - c.width(label, size)) * 0.5f, r.y + (r.h - size) * 0.5f, size, rgb(255, 255, 255), false);
    };
    // D-pad: a plus of four arms
    const float arm = l.dpadR * 0.62f, len = l.dpadR;
    c.rect(l.dpadX - arm * 0.5f, l.dpadY - len, arm, len * 2, rgb(240, 240, 240), rgb(150, 150, 160), a * 0.7f);
    c.rect(l.dpadX - len, l.dpadY - arm * 0.5f, len * 2, arm, rgb(240, 240, 240), rgb(150, 150, 160), a * 0.7f);
    const float tri = arm * 0.32f;
    auto arrow = [&](float cx, float cy, float dx, float dy, bool on) {
        const cb2ui::Rgb col = on ? rgb(255, 200, 60) : rgb(60, 60, 70);
        c.triangle(cx + dx * tri * 1.4f, cy + dy * tri * 1.4f, cx - dy * tri - dx * tri * 0.2f, cy + dx * tri - dy * tri * 0.2f, cx + dy * tri - dx * tri * 0.2f, cy - dx * tri - dy * tri * 0.2f, col);
    };
    arrow(l.dpadX, l.dpadY - len * 0.72f, 0, -1, lit(kUp));
    arrow(l.dpadX, l.dpadY + len * 0.72f, 0, 1, lit(kDown));
    arrow(l.dpadX - len * 0.72f, l.dpadY, -1, 0, lit(kLeft));
    arrow(l.dpadX + len * 0.72f, l.dpadY, 1, 0, lit(kRight));
    // face buttons in the colours of the pad; the labels are the shapes' names in the game's own words
    struct Face { float ox, oy; uint16_t bit; const char* label; cb2ui::Rgb colour; };
    const Face faces[4] = {{0, -1, kTriangle, "TRI", rgb(70, 200, 150)}, {0, 1, kCross, "JUMP", rgb(90, 140, 255)}, {-1, 0, kSquare, "SPIN", rgb(230, 120, 190)}, {1, 0, kCircle, "O", rgb(240, 80, 80)}};
    for (const Face& f : faces) {
        const float fx = l.faceX + f.ox * l.faceOffset, fy = l.faceY + f.oy * l.faceOffset, r = l.faceR;
        const bool on = lit(f.bit);
        c.rect(fx - r, fy - r, r * 2, r * 2, f.colour, on ? 0.95f : a);
        if (on) c.rect(fx - r, fy - r, r * 2, r * 2, rgb(255, 255, 255), 0.35f);
        const float size = r * 0.62f;
        c.text(f.label, fx - c.width(f.label, size) * 0.5f, fy - size * 0.5f, size, rgb(255, 255, 255), false);
    }
    box(l.l1, "L1", lit(kL1));
    box(l.l2, "L2", lit(kL2));
    box(l.r1, "R1", lit(kR1));
    box(l.r2, "R2", lit(kR2));
    box(l.select, "SELECT", lit(kSelect));
    box(l.start, "START", lit(kStart));
    box(l.menu, "MENU", menuDown);
}

}  // namespace cb2android
