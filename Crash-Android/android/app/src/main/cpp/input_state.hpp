#pragma once
// Input from the Android UI thread (touch, keyboard, game pad) for the game thread. One mutex, tiny critical sections.
#include <GLFW/glfw3.h>   // the shim: key and button numbers only

#include <cstdint>
#include <mutex>
#include <vector>

namespace cb2android {

struct TouchPoint { int id = 0; float x = 0, y = 0; };
struct KeyEvent { int key = 0, action = 0; };

struct InputSnapshot {
    std::vector<TouchPoint> touches;        // pointers that are down right now, in screen pixels
    bool keys[GLFW_KEY_LAST + 1] = {};      // keyboard (GLFW key codes)
    GLFWgamepadstate pad{};
    bool padConnected = false;
    std::vector<KeyEvent> keyEvents;        // key presses since the last snapshot (for the menu)
    bool back = false;                      // Android's back button was pressed
};

class InputState {
public:
    void setTouches(const std::vector<TouchPoint>& t) { std::lock_guard<std::mutex> l(mu); touches = t; }
    void key(int glfwKey, int action) {
        if (glfwKey < 0 || glfwKey > GLFW_KEY_LAST) return;
        std::lock_guard<std::mutex> l(mu);
        if (action != GLFW_REPEAT) keys[glfwKey] = action == GLFW_PRESS;
        events.push_back({glfwKey, action});
        if (events.size() > 64) events.erase(events.begin());
    }
    void gamepad(const unsigned char* buttons, const float* axes, bool connected) {
        std::lock_guard<std::mutex> l(mu);
        for (int i = 0; i < 15; ++i) pad.buttons[i] = buttons[i];
        for (int i = 0; i < 6; ++i) pad.axes[i] = axes[i];
        padConnected = connected;
    }
    void backPressed() { std::lock_guard<std::mutex> l(mu); backFlag = true; }
    InputSnapshot take() {
        std::lock_guard<std::mutex> l(mu);
        InputSnapshot s;
        s.touches = touches;
        for (int i = 0; i <= GLFW_KEY_LAST; ++i) s.keys[i] = keys[i];
        s.pad = pad;
        s.padConnected = padConnected;
        s.keyEvents.swap(events);
        s.back = backFlag;
        backFlag = false;
        return s;
    }
private:
    std::mutex mu;
    std::vector<TouchPoint> touches;
    bool keys[GLFW_KEY_LAST + 1] = {};
    GLFWgamepadstate pad{};
    bool padConnected = false;
    std::vector<KeyEvent> events;
    bool backFlag = false;
};

}  // namespace cb2android
