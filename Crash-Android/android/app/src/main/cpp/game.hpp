#pragma once
// The game on Android: the counterpart of main() in src/play.cpp. It runs on its own thread; the Kotlin activity feeds it a
// Surface and input events through jni_bridge.cpp.
#include <android/asset_manager.h>
#include <android/native_window.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "input_state.hpp"

namespace cb2android {

struct StartOptions {
    std::string root;          // the app's files folder: cb2.cfg, memcard, records, data/ and data-pal/ live here
    std::string region;        // "ntsc", "pal" or "" (whatever is installed)
    int scale = 2;             // internal resolution (1 = the console's own resolution, software picture)
    bool online = false;
    std::string name, room = "PUBLIC", password, rendezvous, directory;
    std::vector<std::string> seeds;
    bool joinViaDirectory = false;
    float controlsOpacity = 0.45f, controlsSize = 1.0f;
    bool touchControls = true;
    int fill = 0;              // picture: 0 original 4:3 with bars, 1 stretch to the screen, 2 zoom
};

enum ExitCode { kExitQuit = 0, kExitMainMenu = 1, kExitError = 2 };

class Game {
public:
    ~Game();
    bool start(const StartOptions& options, AAssetManager* assets);
    void requestStop();
    void join();
    bool running() const { return thread.joinable() && !finished; }
    // Called from the UI thread. A null window releases the current one and does not return until the game thread has let go of it.
    void setSurface(ANativeWindow* window);
    void setAppPaused(bool paused) { appPaused = paused; }
    InputState input;
    std::function<void(int code, const std::string& message)> onExit;

private:
    void threadMain();
    int run(std::string& message);
    void applySurface(void* renderer);

    StartOptions opts;
    AAssetManager* assets = nullptr;
    std::thread thread;
    std::atomic<bool> stopRequested{false}, finished{false}, appPaused{false};
    std::mutex surfaceMutex;
    std::condition_variable surfaceCv;
    ANativeWindow* pendingWindow = nullptr;
    ANativeWindow* currentWindow = nullptr;
    bool surfaceDirty = false;
    uint64_t surfaceGeneration = 0, surfaceApplied = 0;
};

}  // namespace cb2android
