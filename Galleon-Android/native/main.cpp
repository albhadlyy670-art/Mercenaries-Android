// The Android host: SDL's window and event loop, the settings and folders, the app's lifecycle; the game is described
// by app::kGame (src/common/game_info.cpp)
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_system.h>
#if defined(__ANDROID__)
#include <jni.h>
#endif
#include <android/log.h>
#include <sys/system_properties.h>
#include <signal.h>
#include <exception>
#include <sys/mman.h>
#include <sys/ucontext.h>
#include <unwind.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#include <imgui.h>
#include <toml++/toml.hpp>

#include "app/app.h"
#include "build_info.h"
#include "common/options.h"
#include "core/input.h"
#include "core/log.h"
#include "host.h"
#include "image_symbols.h"
#include "kernel/kernel.h"

namespace app {
std::filesystem::path ExeDir();
}

// GALLEON-TRACE: switches for the function-entry trace compiled into the recompiled code (see CMakeLists.txt).
// Global scope on purpose: the generated code and the SDK's files.cpp refer to them from other translation units.
std::atomic<int> g_galleon_trace{0};
std::atomic<int> g_galleon_trace_n{0};

namespace {

SDL_Window* g_window = nullptr;
std::atomic<bool> g_foreground{true};
std::atomic<uint32_t> g_surface_epoch{0};
std::mutex g_foreground_lock;
std::condition_variable g_foreground_cv;

std::string Utf8(const wchar_t* w) {
    std::string s;
    for (; w && *w; w++) s += *w < 0x80 ? char(*w) : '?';
    return s;
}

// the log's lines to logcat as well: stderr is read on a thread of its own
void LogToLogcat() {
    int fds[2];
    if (pipe(fds)) return;
    dup2(fds[1], STDERR_FILENO);
    close(fds[1]);
    std::thread([fd = fds[0]] {
        char buf[1024];
        std::string line;
        for (ssize_t n; (n = read(fd, buf, sizeof(buf))) > 0;) {
            line.append(buf, size_t(n));
            for (size_t nl; (nl = line.find('\n')) != std::string::npos; line.erase(0, nl + 1))
                __android_log_write(ANDROID_LOG_INFO, "GALLEON", line.substr(0, nl).c_str());
        }
    }).detach();
}

// FATAL SIGNALS in the app or the guest, caught on the faulting thread: the dump goes to logs/galleon-crash.log
// (via raw write()) and to stderr (which LogToLogcat pipes to logcat). The tombstone still follows by re-raising
// the default signal, so Android also writes logcat and the app still reports as crashed. Only raw write() is
// used here; guest memory is not dereferenced (that may be what faulted), only register values and the unwind.
static volatile sig_atomic_t g_crash_fd = -1;
static volatile sig_atomic_t g_in_handler = 0;
// GALLEON-LAZYRAM: guest RAM touched before it is committed. First faults are recorded here (the handler cannot log).
static std::atomic<unsigned> g_lazy_n{0};
static uint32_t g_lazy_addr[16];
static unsigned g_lazy_dumped = 0;
static std::atomic<uintptr_t> g_frames[32];
static std::atomic<int> g_nframes{0};
static char g_altstack[64 * 1024];

static _Unwind_Reason_Code CrashFrame(_Unwind_Context* uc, void*) {
    int i = g_nframes.load(std::memory_order_relaxed);
    if (i < 32) {
        g_frames[i].store(uintptr_t(_Unwind_GetIP(uc)), std::memory_order_relaxed);
        g_nframes.store(i + 1, std::memory_order_relaxed);
    }
    return _URC_NO_REASON;
}

static void CrashWrite(const void* data, size_t size) {
    if (g_crash_fd >= 0) (void)!::write(g_crash_fd, data, size);
    (void)!::write(STDERR_FILENO, data, size);
}

static void CrashFmt(const char* fmt, ...) {
    char buf[768];
    va_list ap;
    va_start(ap, fmt);
    int n = std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) CrashWrite(buf, size_t(n) < sizeof(buf) ? size_t(n) : sizeof(buf) - 1);
}

static const char* SignalName(int sig) {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV";
        case SIGBUS: return "SIGBUS";
        case SIGFPE: return "SIGFPE";
        case SIGILL: return "SIGILL";
        case SIGABRT: return "SIGABRT";
        default: return "?";
    }
}

// GALLEON-LOWMEM: on the console every guest address is mapped (physical RAM from 0, the BIOS ROM at the top of the
// 4 GB space), so the game reads through null or near-null pointers ([0+0x38], [0-0x18], seen in galleon-crash.log as
// SIGSEGV at 0x100000038 and 0x1FFFFFFE8) and carries on with whatever it finds. Natively those reads are a SIGSEGV,
// and every one of them has to be guarded by hand in the recompiled code. Back the first and the last 64 KB of the
// guest space with zero pages instead, which is what the game sees there in practice.
static void MapGuestZeroPages() {
    uint8_t* base = static_cast<uint8_t*>(kernel::HostPtr(0));
    const size_t n = 0x10000;
    const uint64_t spans[2] = {0u, 0xFFFF0000ull};
    for (uint64_t off : spans) {
        uint8_t* p = base + off;
        if (mprotect(p, n, PROT_READ | PROT_WRITE) == 0) {
            LOGR("app: guest %08llX..%08llX readable (zero page)", (unsigned long long)off, (unsigned long long)(off + n - 1));
            continue;
        }
        void* r = mmap(p, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);  // no MAP_FIXED: never clobber another mapping
        if (r == static_cast<void*>(p)) {
            LOGR("app: guest %08llX..%08llX mapped (zero page)", (unsigned long long)off, (unsigned long long)(off + n - 1));
        } else {
            if (r != MAP_FAILED) munmap(r, n);
            LOGR("app: guest %08llX..%08llX could not be mapped (errno %d)", (unsigned long long)off, (unsigned long long)(off + n - 1), errno);
        }
    }
}

static void CrashHandler(int sig, siginfo_t* info, void* context) {
    // GALLEON-LAZYRAM: every page of the console's 64 MB of RAM is always backed. The game keeps pointers into memory
    // it has already freed (a text layout run list at guest 0x017A0328 in galleon-crash.log) and reads them without
    // harm there; natively the page is uncommitted and the read is a SIGSEGV. Back the page with zeros and retry.
    if (sig == SIGSEGV && info && !g_in_handler) {
        uintptr_t fa = reinterpret_cast<uintptr_t>(info->si_addr);
        uintptr_t gb = reinterpret_cast<uintptr_t>(kernel::HostPtr(0));
        if (fa >= gb && fa - gb < 0x04000000u) {
            unsigned n = g_lazy_n.fetch_add(1, std::memory_order_relaxed);
            if (n < 256 && mprotect(reinterpret_cast<void*>(fa & ~uintptr_t(0xFFF)), 0x1000, PROT_READ | PROT_WRITE) == 0) {
                if (n < 16) g_lazy_addr[n] = static_cast<uint32_t>(fa - gb);
                return;  // the faulting instruction runs again
            }
        }
    }
    if (g_in_handler) _exit(128 + sig);  // a fault inside the handler: don't recurse
    g_in_handler = 1;
    // the decisive facts first, so a fault inside the unwind cannot swallow them
    CrashFmt("\n===== GALLEON crash: signal %d (%s) at address %p =====\n", sig, SignalName(sig), info ? info->si_addr : nullptr);
#if defined(__aarch64__)
    auto* mc = &reinterpret_cast<ucontext_t*>(context)->uc_mcontext;
    CrashFmt("host pc 0x%016llx sp 0x%016llx fp 0x%016llx\n", (unsigned long long)mc->pc, (unsigned long long)mc->sp,
             (unsigned long long)mc->regs[29]);
    CrashFmt("host x0 0x%016llx x1 0x%016llx x2 0x%016llx x3 0x%016llx\n", (unsigned long long)mc->regs[0],
             (unsigned long long)mc->regs[1], (unsigned long long)mc->regs[2], (unsigned long long)mc->regs[3]);
    CrashFmt("host x4 0x%016llx x5 0x%016llx x6 0x%016llx x7 0x%016llx\n", (unsigned long long)mc->regs[4],
             (unsigned long long)mc->regs[5], (unsigned long long)mc->regs[6], (unsigned long long)mc->regs[7]);
    CrashFmt("host x8 0x%016llx x9 0x%016llx x10 0x%016llx x11 0x%016llx\n", (unsigned long long)mc->regs[8],
             (unsigned long long)mc->regs[9], (unsigned long long)mc->regs[10], (unsigned long long)mc->regs[11]);
    CrashFmt("host x12 0x%016llx x13 0x%016llx x14 0x%016llx x15 0x%016llx\n", (unsigned long long)mc->regs[12],
             (unsigned long long)mc->regs[13], (unsigned long long)mc->regs[14], (unsigned long long)mc->regs[15]);
    CrashFmt("host x19 0x%016llx x20 0x%016llx x21 0x%016llx x22 0x%016llx\n", (unsigned long long)mc->regs[19],
             (unsigned long long)mc->regs[20], (unsigned long long)mc->regs[21], (unsigned long long)mc->regs[22]);
    CrashFmt("host x23 0x%016llx x24 0x%016llx x25 0x%016llx x26 0x%016llx\n", (unsigned long long)mc->regs[23],
             (unsigned long long)mc->regs[24], (unsigned long long)mc->regs[25], (unsigned long long)mc->regs[26]);
    if (mc->pc) CrashFmt("host insn 0x%08X\n", *(const uint32_t*)mc->pc);
#endif
    if (kernel::Thread* t = kernel::Current()) {
        const X86Context& c = *t->ctx;
        CrashFmt("guest eax %08X ecx %08X edx %08X ebx %08X\n", c.eax, c.ecx, c.edx, c.ebx);
        CrashFmt("guest esp %08X ebp %08X esi %08X edi %08X last_icall %08X\n", c.esp, c.ebp, c.esi, c.edi, c.last_icall);
        // every recompiled call pushes the guest return address, so the words on the guest stack that fall
        // inside the image (0x00010000..0x0029A100) are guest PCs: rebuild the guest call chain from them
        static const uint32_t kImageLo = 0x00010000, kImageHi = 0x0029A100;
        uint32_t sp = c.esp;
        for (uint32_t a = sp; a < sp + 0x80; a += 4) {
            if (!mem::IsCommitted(a)) break;
            uint32_t w;
            std::memcpy(&w, kernel::HostPtr(a), 4);
            CrashFmt("guest [esp+0x%03X] 0x%08X\n", a - sp, w);
        }
        int n = 0;
        for (uint32_t a = sp; a < sp + 0x1000; a += 4) {
            if (!mem::IsCommitted(a)) break;
            uint32_t w;
            std::memcpy(&w, kernel::HostPtr(a), 4);
            if (w >= kImageLo && w < kImageHi) {
                CrashFmt("guest ret 0x%08X\n", w);
                if (++n >= 48) break;
            }
        }
    } else {
        CrashFmt("(crashed on a host thread)\n");
    }
    for (int i = 0; i < 32; i++) g_frames[i].store(0, std::memory_order_relaxed);
    g_nframes.store(0, std::memory_order_relaxed);
    _Unwind_Backtrace(CrashFrame, nullptr);
    for (int i = 0; i < g_nframes.load(std::memory_order_relaxed); i++)
        CrashFmt("frame %02d 0x%016llx\n", i, (unsigned long long)g_frames[i].load(std::memory_order_relaxed));
    for (int i = 0; i < g_nframes.load(std::memory_order_relaxed); i++) {
        Dl_info di {};
        uintptr_t ip = g_frames[i].load(std::memory_order_relaxed);
        if (ip && dladdr(reinterpret_cast<void*>(ip), &di) && di.dli_fbase && di.dli_fname)
            CrashFmt("frame %02d %s+0x%llx\n", i, di.dli_fname, (unsigned long long)(ip - uintptr_t(di.dli_fbase)));
    }
    CrashFmt("===== end of GALLEON crash =====\n");
    if (g_crash_fd >= 0) { ::close(g_crash_fd); g_crash_fd = -1; }
    logx::Flush();  // the trace/LOGI lines are buffered; without this they die with the process
    signal(sig, SIG_DFL);
    raise(sig);
    _exit(128 + sig);
}

static void InstallCrashHandler() {
    std::filesystem::path p = (app::ExeDir() / "logs" / "galleon-crash.log");
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    g_crash_fd = ::open(p.c_str(), O_CREAT | O_WRONLY | O_APPEND, 0644);
    stack_t ss{};
    ss.ss_sp = g_altstack;
    ss.ss_size = sizeof(g_altstack);
    sigaltstack(&ss, nullptr);
    struct sigaction sa {};
    sa.sa_sigaction = CrashHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGTERM, SIGHUP, SIGQUIT}) sigaction(sig, &sa, nullptr);
    // an uncaught exception aborts with no signal of its own: log it, then abort so the SIGABRT
    // handler above writes the crash file (a silent app death would leave nothing to diagnose)
    std::thread([] {
        for (unsigned n = 1;; ++n) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            // v1.0.17: 1s watchdog with the resident size — the app died silently after the save
            // (no signal, no Exit) which means an outside kill; the last tick shows the memory it
            // stood at and whether Android had already backgrounded it
            unsigned long rss_kb = 0;
            {
                std::FILE* f = std::fopen("/proc/self/statm", "r");
                if (f) {
                    unsigned long total = 0, resident = 0;
                    if (std::fscanf(f, "%lu %lu", &total, &resident) == 2) rss_kb = resident * 4;  // 4K pages
                    std::fclose(f);
                }
            }
            std::string tl;
            for (auto& t : kernel::Threads()) {
                char b[40];
                std::snprintf(b, sizeof(b), " %X:%s", t->id, t->suspend.load() > 0 ? "susp" : "run");
                tl += b;
            }
            for (unsigned tot = g_lazy_n.load(std::memory_order_relaxed); g_lazy_dumped < tot && g_lazy_dumped < 16; g_lazy_dumped++)
                logx::Write(logx::Level::Report, "app: guest page %08X was not committed, backed with zeros on access", g_lazy_addr[g_lazy_dumped] & ~0xFFFu);
            logx::Write(logx::Level::Report, "alive %us rss=%luKB fg=%d%s", n, rss_kb,
                        g_foreground.load() ? 1 : 0, tl.c_str());
        }
    }).detach();
    std::set_terminate([] {
        logx::Write(logx::Level::Error, "std::terminate: uncaught exception");
        try { throw; } catch (const std::exception& e) { logx::Write(logx::Level::Error, "  what: %s", e.what()); } catch (...) {}
        logx::Flush();
        std::abort();
    });
}

std::string Property(const char* name) {
    char v[PROP_VALUE_MAX] = {};
    __system_property_get(name, v);
    return v;
}

void SetForeground(bool on) {
    {
        std::lock_guard lock(g_foreground_lock);
        if (on && !g_foreground) g_surface_epoch++;
        g_foreground = on;
    }
    g_foreground_cv.notify_all();
    LOGR("app: %s", on ? "in front" : "in the background");  // v1.0.17: visible (LOGI is release-invisible)
}

// SDL's display mode in landscape: the window is not up yet when the settings load
app::Mode ScreenMode() {
    if (g_window) {
        int w = 0, h = 0;
        host::WindowPixels(w, h);
        if (w > 0 && h > 0) return {uint32_t(w), uint32_t(h)};
    }
    const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
    if (!m) return {1920, 1080};
    uint32_t w = uint32_t(m->w * m->pixel_density), h = uint32_t(m->h * m->pixel_density);
    return {std::max(w, h), std::min(w, h)};
}

float RefreshRate() {
    SDL_DisplayID d = g_window ? SDL_GetDisplayForWindow(g_window) : SDL_GetPrimaryDisplay();
    const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(d);
    return m && m->refresh_rate > 1 ? m->refresh_rate : 60.0f;
}

}  // namespace

namespace host {

SDL_Window* Window() { return g_window; }
bool Foreground() { return g_foreground; }
uint32_t SurfaceEpoch() { return g_surface_epoch; }

void WaitForeground() {
    std::unique_lock lock(g_foreground_lock);
    g_foreground_cv.wait(lock, [] { return g_foreground.load(); });
}

void WindowPixels(int& w, int& h) {
    w = h = 0;
    if (g_window) SDL_GetWindowSizeInPixels(g_window, &w, &h);
}

}  // namespace host

namespace app {

namespace {

const char* kModes[] = {"fullscreen", "borderless", "windowed"};
// the defaults a settings file was written under: 2 has the frame rate unlimited and vsync off, which a file from
// before takes once, its player's own choices kept from then on
constexpr int kDefaults = 2;

std::filesystem::path File() { return ExeDir() / kGame.settings; }

toml::table Table() {
    const Settings& s = Get();
    toml::table t{{"display_mode", kModes[uint32_t(s.display_mode)]},
                  {"width", int64_t(s.width)},
                  {"height", int64_t(s.height)},
                  {"render_percent", int64_t(s.render_percent)},
                  {"fps_cap", int64_t(s.fps_cap)},
                  {"vsync", s.vsync},
                  {"anisotropic_filtering", int64_t(s.aniso)},
                  {"join_ip", s.join_ip},
                  {"defaults", int64_t(kDefaults)}};
    for (const Option& o : kGame.options) {
        if (o.flag) t.insert(o.key, *o.flag);
        else t.insert(o.key, int64_t(*o.value));
    }
    if (kGame.save) kGame.save(&t);
    return t;
}

// a phone renders the console's frame at about 720p unless the settings say otherwise
constexpr uint32_t kFirstRunRenderPercent = 67;

void PhoneFrameDefaults(Settings& s) {
    s.fps_cap = 0;
    s.vsync = false;
}

}  // namespace

// the settings as a phone starts with them, for a first run and the options' restore
Settings DefaultSettings() {
    Settings s;
    s.render_percent = kFirstRunRenderPercent;
    PhoneFrameDefaults(s);
    return s;
}

Settings& Get() {
    static Settings s = DefaultSettings();
    return s;
}

void Load() {
    Settings& s = Get();
    toml::table t;
    try {
        t = toml::parse_file(File().string());
    } catch (...) {
        return;
    }
    std::string mode = t["display_mode"].value_or(std::string(kModes[uint32_t(s.display_mode)]));
    for (uint32_t i = 0; i < 3; i++)
        if (mode == kModes[i]) s.display_mode = DisplayMode(i);
    s.width = t["width"].value_or(s.width);
    s.height = t["height"].value_or(s.height);
    s.render_percent = t["render_percent"].value_or(s.render_percent);
    s.fps_cap = t["fps_cap"].value_or(s.fps_cap);
    s.vsync = t["vsync"].value_or(s.vsync);
    s.aniso = t["anisotropic_filtering"].value_or(s.aniso);
    s.join_ip = t["join_ip"].value_or(s.join_ip);
    if (t["defaults"].value_or(int64_t(0)) < kDefaults) PhoneFrameDefaults(s);
    for (const Option& o : kGame.options) {
        if (o.flag) *o.flag = t[o.key].value_or(*o.flag);
        else *o.value = t[o.key].value_or(*o.value);
    }
    if (kGame.load) kGame.load(&t);
}

void Save() {
    std::ofstream f(File());
    f << Table() << "\n";
}

void LogSettings() {
    std::ostringstream text;
    text << Table();
    std::istringstream lines(text.str());
    LOGR("Settings:");
    for (std::string line; std::getline(lines, line);)
        if (!line.empty()) LOGR("  %s", line.c_str());
}

void LogSystem() {
    std::time_t now = std::time(nullptr);
    char date[32] = {};
    std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    LOGR("%ls (%s), %s, build %s", kGame.title, IMAGE_XBE, date, GALLEON_COMMIT);
    LOGR("Path: %s", ExeDir().c_str());
    LOGR("Device: %s %s, Android %s (API %d)", Property("ro.product.manufacturer").c_str(),
         Property("ro.product.model").c_str(), Property("ro.build.version.release").c_str(), SDL_GetAndroidSDKVersion());
    LOGR("CPU: %s (%d threads)", Property("ro.soc.model").c_str(), SDL_GetNumLogicalCPUCores());
    LOGR("RAM: %.1f GB", SDL_GetSystemRAM() / 1024.0);
    Mode desk = Desktop();
    LOGR("Display: %ux%u, %.0f Hz", desk.width, desk.height, RefreshRate());
    LogSettings();
}

void ApplyDisplay() {}

Mode Desktop() { return ScreenMode(); }

Mode Output() {
    // the window is the screen: the resolution setting is the screen's own
    return Desktop();
}

bool Widescreen() {
    Mode m = Output();
    return m.width * 2 >= m.height * 3;  // 3:2 or wider
}

// SSAA renders twice as wide and high, the present averaging each 2x2 back to a pixel
float RenderScale(uint32_t guest_height) {
    float ssaa = game::Opt().anti_aliasing == 2 ? 2.0f : 1.0f;
    float h = Output().height * (dynres::Percent() / 100.0f) * ssaa;
    return guest_height ? std::max(h / guest_height, 0.1f) : 1.0f;
}

// app-specific external storage: the player can reach the logs, saves and settings over USB
std::filesystem::path ExeDir() {
    static const std::filesystem::path dir = [] {
        const char* p = nullptr;
        if (SDL_GetAndroidExternalStorageState() & SDL_ANDROID_EXTERNAL_STORAGE_WRITE) p = SDL_GetAndroidExternalStoragePath();
        if (!p) p = SDL_GetAndroidInternalStoragePath();
        return std::filesystem::path(p ? p : ".");
    }();
    return dir;
}

int Instance() { return 0; }

void* Window() { return g_window; }

// no splash and no relaunch into another executable on Android
bool OpenSplash() { return false; }
void SplashFirstFrame() {}
void CloseSplash() {}
void OpenGameWindow(bool) {}
bool StartHandover() { return false; }
bool HandingOver() { return false; }
void FinishHandover() {}

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

void Pace() {
    using clock = std::chrono::steady_clock;
    static clock::time_point next = clock::now();
    uint32_t cap = Get().fps_cap;
    auto now = clock::now();
    if (!cap) {
        next = now;
        return;
    }
    auto period = std::chrono::nanoseconds(1000000000ull / cap);
    next += period;
    if (next < now - period) next = now;
    while (clock::now() + std::chrono::milliseconds(2) < next) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    while (clock::now() < next) std::this_thread::yield();
}

}  // namespace app

namespace {

void InitUi() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_IsTouchScreen;
    io.BackendPlatformName = "android_sdl3";
}

void Dispatch(const SDL_Event& e) {
    switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_TERMINATING:
            LOGR("app: SDL event %u — the system is closing the app", e.type);  // v1.0.17
            logx::Flush();
            kernel::Shutdown(0);
            break;
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
            LOGR("app: SDL event %u — entering background", e.type);  // v1.0.17
            SetForeground(false);
            break;
        case SDL_EVENT_DID_ENTER_FOREGROUND:
            LOGR("app: SDL event %u — entering foreground", e.type);  // v1.0.17
            SetForeground(true);
            break;
        case SDL_EVENT_LOW_MEMORY:
            LOGR("app: Android is low on memory");  // v1.0.17: was LOGW (release-invisible)
            break;
        case SDL_EVENT_SENSOR_UPDATE:
        case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
            gyro::OnEvent(e);
            return;
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
            input::OnPadEvent(e);
            break;
        default:
            break;
    }
    if (touch::OnEvent(e)) return;
    std::lock_guard lock(app::UiLock());
    ui::OnEvent(e);
}

}  // namespace

// v1.0.18: the game relaunches itself after the save flow (HalReturnToFirmware(2) into its own xbe
// to start playing with the selected save). execl cannot restart an Android app — the app runs inside
// the JVM's process image — so the relaunch restarts the activity and exits; Android then starts a
// fresh process for it and the boot picks the launch data page back up from launch.bin.
namespace kernel {
bool GalleonRelaunchHook(const char* exe) {
    LOGR("app: relaunch requested (%s) — restarting the app the Android way", exe ? exe : "?");
    {
        auto lb = app::ExeDir() / "hdd" / "launch.bin";
        if (FILE* lf = fopen(lb.c_str(), "r+b")) {
            uint32_t v = 0;
            if (fseek(lf, 0x400, SEEK_SET) == 0 && fread(&v, 4, 1, lf) == 1 && v == 0xFFFFFFFFu) {
                uint32_t zero = 0;
                fseek(lf, 0x400, SEEK_SET);
                fwrite(&zero, 4, 1, lf);
                LOGR("app: relaunch: patched launch.bin data0 FFFFFFFF -> 0");
            }
            fclose(lf);
        }
    }
#if defined(__ANDROID__)
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) {
        LOGR("app: relaunch: no JNI env/activity");
        return false;
    }
    jclass cls = env->GetObjectClass(activity);
    jmethodID getPkg = env->GetMethodID(cls, "getPackageName", "()Ljava/lang/String;");
    jmethodID getPm = env->GetMethodID(cls, "getPackageManager", "()Landroid/content/pm/PackageManager;");
    jmethodID startAct = env->GetMethodID(cls, "startActivity", "(Landroid/content/Intent;)V");
    if (!getPkg || !getPm || !startAct) return false;
    jstring pkg = static_cast<jstring>(env->CallObjectMethod(activity, getPkg));
    jobject pm = env->CallObjectMethod(activity, getPm);
    if (!pkg || !pm) return false;
    jclass pmCls = env->GetObjectClass(pm);
    jmethodID getLaunch = env->GetMethodID(pmCls, "getLaunchIntentForPackage", "(Ljava/lang/String;)Landroid/content/Intent;");
    if (!getLaunch) return false;
    jobject intent = env->CallObjectMethod(pm, getLaunch, pkg);
    if (!intent) {
        LOGR("app: relaunch: no launch intent for the package");
        return false;
    }
    jclass intentCls = env->GetObjectClass(intent);
    jmethodID addFlags = env->GetMethodID(intentCls, "addFlags", "(I)Landroid/content/Intent;");
    if (!addFlags) return false;
    env->CallObjectMethod(intent, addFlags, 0x10000000 | 0x00008000);  // FLAG_ACTIVITY_NEW_TASK | FLAG_ACTIVITY_CLEAR_TASK
    env->CallVoidMethod(activity, startAct, intent);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        LOGR("app: relaunch: startActivity threw");
        return false;
    }
    LOGR("app: relaunch: activity restart requested — exiting for the fresh process");
    logx::Flush();
    return true;
#else
    (void)exe;
    return false;
#endif
}
}  // namespace kernel

int main(int, char**) {
    LogToLogcat();
    InstallCrashHandler();
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO | SDL_INIT_SENSOR)) {
        __android_log_print(ANDROID_LOG_ERROR, "GALLEON", "SDL_Init: %s", SDL_GetError());
        return 1;
    }
    logx::Init((app::ExeDir() / "logs").string(), app::kGame.log,
               std::filesystem::exists(app::ExeDir() / "hdd" / "launch.bin"));  // v1.0.18: a relaunch appends
    if (std::filesystem::exists(app::ExeDir() / "hdd" / "launch.bin"))
        LOGR("app: relaunched — this log continues the previous run");
    app::Load();
    if (app::kGame.init) app::kGame.init();
    app::LogSystem();

    std::string title = Utf8(app::kGame.title);
    g_window = SDL_CreateWindow(title.c_str(), 0, 0, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!g_window) {
        LOGE("app: no window: %s", SDL_GetError());
        return 1;
    }

    app::GameFiles game;
    if (!app::FindGame(game)) {
        logx::Flush();
        return 1;
    }

    InitUi();
    input::Init();
    if (app::kGame.window) app::kGame.window(g_window);
    if (!kernel::Boot(std::move(game.xbe), IMAGE_XBE, game.dir.string(), (app::ExeDir() / "hdd").string())) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, Utf8(app::kGame.short_title).c_str(),
                                 "The game failed to start, see the log in the logs folder.", g_window);
        return 1;
    }
    MapGuestZeroPages();  // GALLEON-LOWMEM

    // The Xbox dashboard provides the virtual drives T/U/V/W/S at game launch
    // (U: is where Galleon saves its profile: U:\<console id>\Prefs.pro).
    // MountDefaults only maps D: and the E/C/X/Y/Z partitions, so add the
    // the game mounts T:/U: to its per-title TDATA/UDATA folders itself, but only later; before
    // that, and for the other utility drives, the letters need a target or every save/rename
    // resolves to nothing and fails (the file layer only maps D: and the harddisk partitions).
    kernel::CreateSymbolicLink("\\??\\T:", "\\Device\\Harddisk0\\Partition1\\TDATA");
    kernel::CreateSymbolicLink("\\??\\U:", "\\Device\\Harddisk0\\Partition1\\UDATA");
    for (const char* drive : {"V:", "W:", "S:"}) {
        std::string link = std::string("\\??\\") + drive;
        kernel::CreateSymbolicLink(link, "\\Device\\Harddisk0\\Partition1");
    }

    for (;;) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 100)) {
            Dispatch(e);
            while (SDL_PollEvent(&e)) Dispatch(e);
        }
        touch::Pump();
    }
}
