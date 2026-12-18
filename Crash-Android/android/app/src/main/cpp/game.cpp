// Port of main() in src/play.cpp to Android: Vulkan instead of OpenGL, touch / game pad / keyboard instead of GLFW, no
// window title, crash reporter, updater, capture / record / test scripting, 60 fps smoothing or native-world mode.
#include "game.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <memory>

#include "audio.hpp"
#include "config.hpp"
#include "hud.hpp"
#include "log.hpp"
#include "multiplayer.hpp"
#include "pausemenu.hpp"
#include "props.hpp"
#include "psx.hpp"
#include "roster.hpp"
#include "runtracker.hpp"
#include "savestate.hpp"
#include "touch_controls.hpp"
#include "vk_renderer.hpp"

namespace fs = std::filesystem;

namespace cb2android {

namespace {

double nowSeconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// the keyboard and game pad part of readPad() in src/play.cpp
uint16_t readPad(const InputSnapshot& in, const cb2input::Keys& keys) {
    uint16_t pad = 0xFFFF;
    for (int i = 0; i < cb2input::kBindingCount; ++i)
        if (keys.key[i] > 0 && keys.key[i] <= GLFW_KEY_LAST && in.keys[keys.key[i]]) pad &= uint16_t(~cb2input::kBindings[i].bit);
    if (in.padConnected) {
        const GLFWgamepadstate& gp = in.pad;
        for (int i = 0; i < cb2input::kBindingCount; ++i) {
            const int code = keys.pad[i];
            if (code == cb2input::kPadNone) continue;
            const bool down = code >= cb2input::kPadAxisBase ? gp.axes[code - cb2input::kPadAxisBase] > 0.5f : (code >= 0 && code <= GLFW_GAMEPAD_BUTTON_LAST && gp.buttons[code]);
            if (down) pad &= uint16_t(~cb2input::kBindings[i].bit);
        }
        const float lx = gp.axes[GLFW_GAMEPAD_AXIS_LEFT_X], ly = gp.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];   // the left stick always works as the D-pad
        if (lx < -0.5f) pad &= uint16_t(~(1u << 7));
        if (lx > 0.5f) pad &= uint16_t(~(1u << 5));
        if (ly < -0.5f) pad &= uint16_t(~(1u << 4));
        if (ly > 0.5f) pad &= uint16_t(~(1u << 6));
    }
    return pad;
}

struct Snapshot { std::vector<uint8_t> bytes; uint64_t frame = 0; };
struct Watchdog {   // the freeze watchdog of play.cpp: the game's page allocator can get stuck when a level fills up
    uint64_t fails = 0, firstFail = 0, lastFail = 0, lastSnap = 0, windowStart = 0;
    int recoveries = 0;
    bool told = false;
    std::deque<Snapshot> snaps;
};

}  // namespace

Game::~Game() { requestStop(); join(); }

bool Game::start(const StartOptions& o, AAssetManager* a) {
    if (thread.joinable()) return false;
    opts = o;
    assets = a;
    stopRequested = false;
    finished = false;
    thread = std::thread([this] { threadMain(); });
    return true;
}

void Game::requestStop() { stopRequested = true; }

void Game::join() {
    if (thread.joinable() && std::this_thread::get_id() != thread.get_id()) thread.join();
}

void Game::setSurface(ANativeWindow* window) {
    std::unique_lock<std::mutex> lock(surfaceMutex);
    if (pendingWindow && pendingWindow != window) ANativeWindow_release(pendingWindow);   // a window that was never used
    pendingWindow = window;
    surfaceDirty = true;
    const uint64_t generation = ++surfaceGeneration;
    if (!window && thread.joinable() && !finished)   // Android needs the window back when surfaceDestroyed returns
        surfaceCv.wait_for(lock, std::chrono::seconds(3), [&] { return surfaceApplied >= generation || finished.load(); });
}

void Game::applySurface(void* rendererPtr) {
    cb2vk::Renderer& renderer = *static_cast<cb2vk::Renderer*>(rendererPtr);
    std::unique_lock<std::mutex> lock(surfaceMutex);
    if (!surfaceDirty) return;
    surfaceDirty = false;
    ANativeWindow* want = pendingWindow;
    pendingWindow = nullptr;
    const uint64_t generation = surfaceGeneration;
    lock.unlock();
    renderer.setWindow(nullptr);
    if (currentWindow) { ANativeWindow_release(currentWindow); currentWindow = nullptr; }
    if (want) {
        currentWindow = want;
        if (!renderer.setWindow(want)) CB2_LOGE("setWindow failed: %s", renderer.error().c_str());
    }
    lock.lock();
    surfaceApplied = generation;
    surfaceCv.notify_all();
}

void Game::threadMain() {
    std::string message;
    int code = kExitError;
    try {
        code = run(message);
    } catch (const std::exception& e) {
        message = std::string("The game stopped: ") + e.what();
        CB2_LOGE("%s", message.c_str());
    }
    {
        std::lock_guard<std::mutex> l(surfaceMutex);
        if (currentWindow) { ANativeWindow_release(currentWindow); currentWindow = nullptr; }
        if (pendingWindow) { ANativeWindow_release(pendingWindow); pendingWindow = nullptr; }
        finished = true;
        surfaceCv.notify_all();
    }
    if (onExit) onExit(code, message);
}

int Game::run(std::string& message) {
    const std::string exeDir = opts.root;
    cb2::Config cfg;
    cfg.load(exeDir);
    if (!opts.region.empty()) cfg.region = opts.region;
    cfg.resolvePaths(exeDir);
    const std::string verr = cfg.validate();
    if (!verr.empty()) { message = "The game files are missing. Import your Crash Bandicoot 2 disc first.\n\n" + verr; return kExitError; }

    const cb2game::Profile& release = cfg.profile ? *cfg.profile : cb2game::ntsc();
    const std::string folder = cfg.game;
    auto platform = std::make_unique<psx::Platform>();   // big: on the heap, not on this thread's stack
    psx::Platform& p = *platform;
    if (cfg.ramMb > 2) p.setRamMegabytes(uint32_t(cfg.ramMb));
    p.echoPrintf = false;
    p.card.path = (fs::path(exeDir) / (cfg.card.empty() ? "memcard0.mcr" : fs::path(cfg.card).filename().string())).string();
    if (!p.card.load()) p.card.save();   // a missing card file starts as a new, formatted card
    cb2net::localRegion() = uint8_t(release.region);   // players of the two releases never share a room
    const std::string exe = (fs::path(folder) / release.exeName).string();
    std::vector<std::string> mods = cfg.mods;
    p.profile = &release;   // keep the chosen release's profile even if a patched executable uses a non-standard entry PC
    if (!p.loadExe(exe)) { message = "Cannot load " + exe; return kExitError; }
    CB2_LOGI("loaded %s (%s), entry PC 0x%08x", release.id, exe.c_str(), p.cpu.pc);
    if (!p.mountDisc(folder, mods)) { message = "Cannot read the game files in " + folder; return kExitError; }

    // ---- the Vulkan renderer; it needs the window first (the device is made for it) ----
    cb2vk::Renderer renderer;
    if (!renderer.init(assets, opts.scale, cfg.vsync)) { message = renderer.error(); return kExitError; }
    cb2ui::canvasSink() = &renderer;
    for (int waited = 0; !stopRequested && waited < 1000; ++waited) {   // up to ten seconds for the activity to hand over its surface
        applySurface(&renderer);
        if (renderer.hasWindow()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (stopRequested) return kExitQuit;
    if (!renderer.hasWindow()) { message = "No window to draw into. " + renderer.error(); return kExitError; }
    CB2_LOGI("graphics: %s", renderer.deviceName());

    r3000::PgxpMap preciseVerts;
    const bool useHires = renderer.hiresAvailable();
    p.gpu.recording = useHires;
    if (useHires) { p.cpu.pgxp = &preciseVerts; p.gpu.pgxp = &preciseVerts; }
    p.gpu.rasterize = !useHires;   // the picture comes from the Vulkan renderer

    cb2mp::Multiplayer mp(p);
    cb2run::Tracker tracker(p, (fs::path(exeDir) / (release.region == cb2game::Region::Pal ? "records-pal.txt" : "records.txt")).string());
    tracker.install();
    cb2prop::Props props(p);
    props.install();
    mp.setTracker(&tracker);
    if (opts.online) {
        cb2mp::Options o;
        o.online = true;
        o.name = opts.name;
        o.room = opts.room.empty() ? "PUBLIC" : opts.room;
        o.rendezvous = opts.rendezvous;
        o.directory = opts.directory;
        o.seeds = opts.seeds;
        o.joinViaDirectory = opts.joinViaDirectory;
        o.password = opts.password;
        std::string err;
        if (!mp.start(o, err)) { message = "Online play: " + err; return kExitError; }
        mp.install();
        CB2_LOGI("online play: room %s, %s", o.room.c_str(), o.rendezvous.empty() ? "this network only" : ("server " + o.rendezvous).c_str());
    }

    bool frameReady = false;
    p.onVblank = [&] { frameReady = true; mp.tick(); };

    cb2menu::Settings settings;
    settings.volume = cfg.volume;
    settings.filter = cfg.filter;
    settings.nameTags = cfg.nameTags;
    settings.opacity = cfg.opacity;
    settings.roster = cfg.roster;
    settings.timer = cfg.timer;
    settings.smooth = false;   // 60 fps smoothing is not in the Android build
    settings.textures = cfg.textures;
    settings.widescreen = cfg.widescreen;
    settings.perspective = cfg.perspective;
    settings.nativeWorld = false;
    settings.props = cfg.props;
    settings.skipIntro = cfg.skipIntro;
    settings.vsync = cfg.vsync;
    settings.keys.load(cfg.keyNames, cfg.padNames);
    p.cd.speedup = uint32_t(cfg.discSpeed);
    p.spu.reverb = cfg.reverb;

    psx::AudioOut audio;
    if (audio.start(44100)) p.spu.sink = [&](int16_t l, int16_t r) {
        const int gain = settings.volume * settings.volume;   // 0..10000: a quadratic curve sounds more even than a linear one
        audio.push(int16_t(int(l) * gain / 10000), int16_t(int(r) * gain / 10000));
    };
    else CB2_LOGW("no audio device; continuing silently");

    auto saveSettings = [&] {
        cfg.remember(exeDir, "volume", std::to_string(settings.volume));
        cfg.remember(exeDir, "filter", std::to_string(settings.filter));
        cfg.remember(exeDir, "nametags", settings.nameTags ? "on" : "off");
        cfg.remember(exeDir, "opacity", std::to_string(settings.opacity));
        cfg.remember(exeDir, "roster", settings.roster ? "on" : "off");
        cfg.remember(exeDir, "timer", settings.timer ? "on" : "off");
        cfg.remember(exeDir, "widescreen", settings.widescreen ? "on" : "off");
        cfg.remember(exeDir, "perspective", settings.perspective ? "on" : "off");
        cfg.remember(exeDir, "props", settings.props ? "on" : "off");
        cfg.remember(exeDir, "skip_intro", settings.skipIntro ? "on" : "off");
        cfg.remember(exeDir, "textures", settings.textures ? "smooth" : "sharp");
        cfg.remember(exeDir, "vsync", settings.vsync ? "on" : "off");
        for (int i = 0; i < cb2input::kBindingCount; ++i) {
            cfg.remember(exeDir, std::string("key_") + cb2input::kBindings[i].id, cb2input::keyName(settings.keys.key[i]));
            cfg.remember(exeDir, std::string("pad_") + cb2input::kBindings[i].id, cb2input::padName(settings.keys.pad[i]));
        }
    };

    cb2hud::Hud hud;
    cb2roster::Roster roster;
    std::vector<cb2roster::Event> rosterEvents;
    cb2menu::PauseMenu menu;
    {
        cb2menu::PauseMenu::Context mc;
        mc.online = mp.active();
        mc.release = release.region == cb2game::Region::Pal ? "PAL" : "NTSC-U";
        mc.isFullscreen = [] { return true; };   // the game always fills the screen
        mc.toggleFullscreen = [] {};
        if (!menu.init(&settings, mc)) CB2_LOGE("the in-game menu could not start");
    }
    TouchControls touch;
    touch.opacity = std::max(0.1f, std::min(1.0f, opts.controlsOpacity));
    touch.sizeScale = std::max(0.6f, std::min(1.6f, opts.controlsSize));

    auto refreshRecords = [&] {
        std::vector<cb2menu::RecordRow> rows;
        for (const auto& [id, b] : tracker.stored().all())
            rows.push_back({cb2roster::levelName(id), b.bestMs ? cb2roster::formatTime(double(b.bestMs) / 1000.0) : "-", std::to_string(b.finishes) + " / " + std::to_string(b.attempts)});
        menu.setRecords(std::move(rows));
    };
    refreshRecords();

    double t0 = nowSeconds();
    uint64_t base = p.frames;
    bool suppressPad = false, wasPaused = false;
    const double emuRate = release.frameRate;   // vertical blanks per second of the release that is running
    Watchdog wd;
    auto afterStateLoad = [&](const std::vector<uint8_t>& extra) {
        uint32_t lvl = 0xFF;
        if (extra.size() >= 4) std::memcpy(&lvl, extra.data(), 4);
        mp.stateLoaded(lvl);
        props.stateLoaded();
        tracker.stateLoaded(extra);
        t0 = nowSeconds();
        base = p.frames;
        suppressPad = true;
        wd.fails = 0; wd.firstFail = wd.lastFail = 0; wd.lastSnap = p.frames; wd.told = false;
    };
    p.addHook(release.allocFail, [&wd](psx::Platform& pl) {
        if (pl.frames - wd.lastFail > 30) { wd.firstFail = pl.frames; wd.fails = 0; }
        wd.lastFail = pl.frames;
        ++wd.fails;
    });
    if (settings.skipIntro && p.frames <= 100) {   // a new game starts in the warp room
        const uint32_t insn = release.bootLevelInsn;
        p.addHook(insn - 4, [insn](psx::Platform& pl) { if (pl.peek32(insn) == 0x3404003Cu) pl.poke32(insn, 0x34040002u); });
    }

    std::vector<uint32_t> rgba(1024 * 512, 0xFF000000u);
    bool menuHeld = false, backWas = false, menuButtonWas = false, padWas[5] = {}, padBWas = false, padPrimed = false;
    float lastMenuX = -1, lastMenuY = -1;
    int result = kExitQuit;
    bool quitRequested = false;
    std::string err;

    while (!quitRequested && !stopRequested) {
        applySurface(&renderer);
        renderer.setVsync(settings.vsync);
        const double now = nowSeconds();
        const InputSnapshot in = input.take();
        const bool haveWindow = renderer.hasWindow();
        const int fw = renderer.surfaceWidth() > 0 ? renderer.surfaceWidth() : 1, fh = renderer.surfaceHeight() > 0 ? renderer.surfaceHeight() : 1;

        // keyboard: Esc opens the menu; with the menu open every key goes to it (like the GLFW key callback of the desktop build)
        for (const KeyEvent& ke : in.keyEvents) {
            if (menu.isOpen()) menu.key(ke.key, ke.action);
            else if (ke.key == GLFW_KEY_ESCAPE && ke.action == GLFW_PRESS) menu.open();
        }
        if (in.back && !backWas) { if (menu.isOpen()) menu.key(GLFW_KEY_ESCAPE, GLFW_PRESS); else menu.open(); }
        backWas = in.back;
        if (appPaused && !menu.isOpen()) menu.open();   // the app went to the background: stop the game and show the menu

        // touch: the menu button; and the on-screen pad
        bool menuButton = false;
        const uint16_t touchPad = opts.touchControls && !menu.isOpen() ? touch.read(in.touches, float(fw), float(fh), menuButton) : uint16_t(0xFFFF);
        if (menuButton && !menuButtonWas) menu.open();
        menuButtonWas = menuButton;

        auto padNow = [&]() {
            uint16_t pad = uint16_t(readPad(in, settings.keys) & touchPad);
            if (suppressPad) { if (pad == 0xFFFF) suppressPad = false; else return uint16_t(0xFFFF); }
            return pad;
        };

        const bool paused = menu.isOpen();
        if (wasPaused && !paused) { wasPaused = false; padPrimed = false; suppressPad = true; t0 = now; base = p.frames; }
        bool render = false;
        if (paused) {
            wasPaused = true;
            // the menu with a finger: the first touch is the mouse (a tap is a click, dragging moves a slider)
            float mx = lastMenuX, my = lastMenuY;
            bool down = false;
            if (!in.touches.empty()) {
                const float mw = std::min(float(fw), float(fh) * 4.0f / 3.0f), mh = mw * 3.0f / 4.0f;
                mx = (in.touches[0].x - (float(fw) - mw) * 0.5f) / mw * cb2ui::kW;
                my = (in.touches[0].y - (float(fh) - mh) * 0.5f) / mh * cb2ui::kH;
                down = true;
            }
            menu.mouse(mx, my, down);
            if (!down) { lastMenuX = mx; lastMenuY = my; }
            if (down != menuHeld) menuHeld = down;
            // the game pad drives the menu too
            if (in.padConnected) {
                const GLFWgamepadstate& gp = in.pad;
                const bool nowDir[5] = {bool(gp.buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP]) || gp.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] < -0.6f, bool(gp.buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN]) || gp.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] > 0.6f,
                                        bool(gp.buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT]) || gp.axes[GLFW_GAMEPAD_AXIS_LEFT_X] < -0.6f, bool(gp.buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT]) || gp.axes[GLFW_GAMEPAD_AXIS_LEFT_X] > 0.6f,
                                        bool(gp.buttons[GLFW_GAMEPAD_BUTTON_A])};
                static const int keysFor[5] = {GLFW_KEY_UP, GLFW_KEY_DOWN, GLFW_KEY_LEFT, GLFW_KEY_RIGHT, GLFW_KEY_ENTER};
                const bool b = gp.buttons[GLFW_GAMEPAD_BUTTON_B];
                if (padPrimed && !menu.capturingPad()) {
                    for (int i = 0; i < 5; ++i) if (nowDir[i] && !padWas[i]) menu.key(keysFor[i], GLFW_PRESS);
                    if (b && !padBWas) menu.key(GLFW_KEY_ESCAPE, GLFW_PRESS);
                }
                for (int i = 0; i < 5; ++i) padWas[i] = nowDir[i];
                padBWas = b;
                padPrimed = true;
            }
            p.padButtons = 0xFFFF;
            mp.tick();
            if (!haveWindow) std::this_thread::sleep_for(std::chrono::milliseconds(30));
            else std::this_thread::sleep_for(std::chrono::milliseconds(8));
            render = haveWindow;
        } else {
            const double due = (now - t0) * emuRate - double(p.frames - base);
            if (due < 1.0) {
                p.padButtons = padNow();
                if ((1.0 - due) / emuRate > 0.0025) std::this_thread::sleep_for(std::chrono::milliseconds(1)); else std::this_thread::yield();
                continue;
            }
            if (due > 8.0) { t0 = now; base = p.frames; }   // far behind (the phone was busy): do not try to catch up
            for (int step = 0; step < std::min(int(due), 4) && err.empty(); ++step) {
                frameReady = false;
                while (!frameReady && err.empty()) err = p.run(20000);
            }
            if (!err.empty()) { message = "The game stopped: " + err; result = kExitError; break; }

            // the freeze watchdog
            const bool failing = wd.fails && p.frames - wd.lastFail <= 30;
            if (failing && wd.fails >= 300 && p.frames - wd.firstFail >= 180) {
                if (p.frames - wd.windowStart > 3600) { wd.windowStart = p.frames; wd.recoveries = 0; }
                if (!wd.snaps.empty() && wd.recoveries < 3) {
                    const Snapshot snap = wd.snaps.front();   // the older one: the newer may already have been taken on the way into the trouble
                    std::vector<uint8_t> extra;
                    std::string serr;
                    if (psx::loadStateFromMemory(p, snap.bytes, extra, serr)) {
                        ++wd.recoveries;
                        afterStateLoad(extra);
                        wd.snaps.clear();
                        wd.snaps.push_back(snap);
                        mp.pauseSpawning(1200);
                        menu.toast("THE GAME FROZE - BACK A FEW SECONDS", now);
                        CB2_LOGW("freeze watchdog: went back to frame %llu", (unsigned long long)snap.frame);
                    } else {
                        CB2_LOGW("freeze watchdog: cannot go back: %s", serr.c_str());
                        wd.fails = 0;
                    }
                } else if (!wd.told) {
                    wd.told = true;
                    menu.toast("THE GAME FROZE - OPEN THE MENU", now);
                }
            } else if (!failing && p.frames - wd.lastSnap >= 900 && p.frames - wd.lastFail > 600 && (p.peek32(cb2game::current().currentLevel) & 0xFFu) != 0xFFu) {
                Snapshot snap;
                std::string serr;
                if (psx::saveStateToMemory(p, tracker.saveExtra(), snap.bytes, serr)) {
                    snap.frame = p.frames;
                    wd.snaps.push_back(std::move(snap));
                    while (wd.snaps.size() > 2) wd.snaps.pop_front();
                }
                wd.lastSnap = p.frames;
            }
            mp.showTags = settings.nameTags;
            props.enabled = settings.props && useHires;
            mp.opacity = settings.opacity;
            for (const cb2run::Event& ev : tracker.takeEvents()) {
                ++mp.runCounter;
                refreshRecords();
                const std::string where = cb2roster::levelName(ev.run.level), time = cb2roster::formatTime(double(ev.run.ms) / 1000.0);
                if (!ev.run.finished) hud.notice("GAME OVER IN " + where + "  " + time, cb2ui::kRed, now);
                else if (ev.newBest) hud.notice("NEW BEST  " + where + "  " + time + (ev.previousBest ? "  (WAS " + cb2roster::formatTime(double(ev.previousBest) / 1000.0) + ")" : ""), cb2ui::kGold1, now);
                else hud.notice("FINISHED " + where + "  " + time + "  (BEST " + cb2roster::formatTime(double(tracker.bestMsFor(ev.run.level)) / 1000.0) + ")", cb2ui::kGreen, now);
            }
            if (mp.active()) {
                roster.update(mp.others(), now, rosterEvents);
                using K = cb2roster::EventKind;
                for (const cb2roster::Event& e : rosterEvents) {
                    if (e.kind == K::Joined) hud.notice(e.name + " JOINED THE ROOM", cb2ui::kGreen, now);
                    else if (e.kind == K::Left) hud.notice(e.name + " LEFT THE ROOM", cb2ui::kRed, now);
                    else if (e.kind == K::EnteredLevel) hud.notice(e.name + " ENTERED " + cb2roster::levelName(e.level), cb2ui::kTeal, now);
                    else if (e.kind == K::Finished) hud.notice(e.name + " FINISHED " + cb2roster::levelName(e.level) + "  " + cb2roster::formatTime(e.seconds), cb2ui::kGold1, now);
                    else if (e.kind == K::Failed) hud.notice(e.name + " GAME OVER IN " + cb2roster::levelName(e.level), cb2ui::kRed, now);
                    else hud.notice(e.name + " LEFT " + cb2roster::levelName(e.level) + "  " + cb2roster::formatTime(e.seconds), cb2ui::rgb(255, 176, 80), now);
                }
                rosterEvents.clear();
            }
            p.padButtons = padNow();
            render = haveWindow;
        }

        if (render && renderer.beginFrame()) {
            const psx::Gpu& g = p.gpu;
            float wideAspect = 4.0f / 3.0f;
            if (settings.widescreen) wideAspect = std::min(2.4f, std::max(4.0f / 3.0f, float(fw) / float(fh)));
            const bool hiPath = useHires;
            if (!paused) p.gpu.flushTags();
            if (hiPath) {
                if (!paused && !p.gpu.cmds.empty()) renderer.renderHires(p.gpu, settings.textures, settings.perspective, (4.0f / 3.0f) / wideAspect);
            } else {
                for (int y = 0; y < g.vres; ++y) {
                    for (int x = 0; x < g.hres; ++x) {
                        uint32_t c = 0xFF000000u;
                        if (g.displayEnabled) {
                            if (g.color24) {   // 24-bit pixels are packed three bytes each
                                const uint8_t* row = reinterpret_cast<const uint8_t*>(&g.vram[size_t((g.displayY + y) & 511) * 1024]);
                                const size_t o = size_t(g.displayX) * 2 + size_t(x) * 3;
                                c = 0xFF000000u | uint32_t(row[o + 2]) << 16 | uint32_t(row[o + 1]) << 8 | row[o];
                            } else {
                                const uint16_t px = g.vram[size_t((g.displayY + y) & 511) * 1024 + size_t((g.displayX + x) & 1023)];
                                c = 0xFF000000u | uint32_t(((px >> 10) & 31) << 3) << 16 | uint32_t(((px >> 5) & 31) << 3) << 8 | uint32_t((px & 31) << 3);
                            }
                        }
                        rgba[size_t(y) * 1024 + size_t(x)] = c;
                    }
                }
                renderer.uploadSoftware(rgba.data());
            }
            renderer.beginPresent();
            cb2vk::DisplayParams d;
            d.hires = hiPath;
            d.displayX = g.displayX; d.displayY = g.displayY; d.hres = g.hres; d.vres = g.vres;
            d.filter = settings.filter;
            d.aspect = hiPath ? wideAspect : 4.0f / 3.0f;
            d.fill = opts.fill;
            renderer.drawDisplay(d);
            renderer.setOverlayMenu();
            menu.draw(now);
            if (!menu.isOpen()) {
                std::vector<cb2hud::Row> rows;
                if (mp.active()) {
                    cb2hud::Row self;
                    self.name = mp.selfName();
                    self.rgb = 0xFFD040;
                    self.self = true;
                    self.inLevel = tracker.level() != cb2run::kNoLevel;
                    self.where = self.inLevel ? cb2roster::levelName(tracker.level()) : "MENU";
                    if (self.inLevel && tracker.timing()) self.time = cb2roster::formatTime(double(tracker.levelMs()) / 1000.0);
                    if (const uint32_t b = tracker.bestMsFor(tracker.level())) self.best = cb2roster::formatTime(double(b) / 1000.0);
                    if (tracker.lastRun().finished) self.finished = cb2roster::levelName(tracker.lastRun().level) + " " + cb2roster::formatTime(double(tracker.lastRun().ms) / 1000.0);
                    rows.push_back(self);
                    for (const cb2roster::Member& m : roster.list()) {
                        cb2hud::Row r;
                        r.name = m.name;
                        r.rgb = cb2roster::playerRgb(m.id);
                        r.inLevel = m.level != 0xFF;
                        r.where = r.inLevel ? cb2roster::levelName(m.level) : "MENU";
                        if (r.inLevel) r.time = cb2roster::formatTime(roster.levelTime(m, now));
                        if (m.bestMs) r.best = cb2roster::formatTime(double(m.bestMs) / 1000.0);
                        if (m.ranFinished && m.ranLevel != 0xFF) r.finished = cb2roster::levelName(m.ranLevel) + " " + cb2roster::formatTime(double(m.ranMs) / 1000.0);
                        rows.push_back(r);
                    }
                }
                hud.setTimer(settings.timer && tracker.timing() ? cb2roster::formatTime(double(tracker.levelMs()) / 1000.0) : std::string());
                hud.draw(menu.surface(), rows, settings.roster, now);
                if (opts.touchControls) {   // the on-screen pad, in screen pixels over the whole screen
                    renderer.setOverlayFullscreen();
                    touch.draw(menu.surface(), in.touches, float(fw), float(fh));
                    menu.surface().flush();
                    renderer.setOverlayMenu();
                }
            }
            renderer.endFrame();
        } else if (render && !paused) {
            // no picture could be drawn (the swap chain is being made again): the commands of this frame are of no use
            p.gpu.cmds.clear(); p.gpu.cmdPool.clear(); p.gpu.textPool.clear();
        }

        const cb2menu::Result menuResult = menu.takeResult();
        if (menuResult == cb2menu::Result::Quit) { quitRequested = true; result = kExitQuit; }
        else if (menuResult == cb2menu::Result::MainMenu) { quitRequested = true; result = kExitMainMenu; }
        if (menu.takeChanged()) saveSettings();
    }

    saveSettings();
    mp.stop();                 // frees the network port
    p.card.save();
    cb2ui::canvasSink() = nullptr;
    return result;
}

}  // namespace cb2android
