// JNI entry points of com.cb2.online.NativeBridge.
#include <android/asset_manager_jni.h>
#include <android/native_window_jni.h>
#include <jni.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "directory.hpp"
#include "discimport.hpp"
#include "game.hpp"
#include "game_profile.hpp"
#include "log.hpp"
#include "net.hpp"

namespace fs = std::filesystem;
using cb2android::Game;

namespace {

JavaVM* gVm = nullptr;
jclass gBridge = nullptr;   // global reference to NativeBridge (native threads cannot FindClass the app's classes)
AAssetManager* gAssets = nullptr;
std::unique_ptr<Game> gGame;
std::mutex gGameMutex;

// the lobby's room list
std::mutex gBrowseMutex;
cb2net::RoomBrowser* gBrowser = nullptr;
cb2net::DirectoryClient* gDirectory = nullptr;
std::string gBrowseRendezvous;

struct Attached {   // attaches the calling native thread to the JVM for as long as it lives
    JNIEnv* env = nullptr;
    bool attached = false;
    Attached() {
        if (!gVm) return;
        if (gVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) return;
        if (gVm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true; else env = nullptr;
    }
    ~Attached() { if (attached && gVm) gVm->DetachCurrentThread(); }
};
JNIEnv* threadEnv() { thread_local Attached a; return a.env; }

std::string toString(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    return r;
}

// Converts arbitrary UTF-8 (including 4-byte emoji or malformed bytes from filenames) to a jstring via UTF-16
// so ART never aborts on invalid Modified UTF-8 in NewStringUTF.
jstring toJString(JNIEnv* env, const std::string& s) {
    std::vector<jchar> out;
    out.reserve(s.size());
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const uint8_t b0 = static_cast<uint8_t>(s[i]);
        uint32_t cp = 0xFFFD;
        if (b0 < 0x80) {
            cp = b0;
            ++i;
        } else if ((b0 & 0xE0) == 0xC0 && i + 1 < n) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            if ((b1 & 0xC0) == 0x80) { cp = ((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu); if (cp < 0x80) cp = 0xFFFD; i += 2; }
            else ++i;
        } else if ((b0 & 0xF0) == 0xE0 && i + 2 < n) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]), b2 = static_cast<uint8_t>(s[i + 2]);
            if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
                cp = ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
                if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
                i += 3;
            } else ++i;
        } else if ((b0 & 0xF8) == 0xF0 && i + 3 < n) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]), b2 = static_cast<uint8_t>(s[i + 2]), b3 = static_cast<uint8_t>(s[i + 3]);
            if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80) {
                cp = ((b0 & 0x07u) << 18) | ((b1 & 0x3Fu) << 12) | ((b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
                if (cp < 0x10000 || cp > 0x10FFFF) cp = 0xFFFD;
                i += 4;
            } else ++i;
        } else {
            ++i;
        }
        if (cp <= 0xFFFF) {
            out.push_back(static_cast<jchar>(cp));
        } else {
            cp -= 0x10000;
            out.push_back(static_cast<jchar>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<jchar>(0xDC00 + (cp & 0x3FF)));
        }
    }
    if (out.empty()) return env->NewStringUTF("");
    return env->NewString(out.data(), jsize(out.size()));
}

bool hasCompleteRelease(const fs::path& dir, const char* exeName) {
    std::error_code ec;
    const fs::path exe = dir / exeName;
    if (!fs::is_regular_file(exe, ec)) return false;
    const auto sz = fs::file_size(exe, ec);
    if (ec || sz < 0x800) return false;
    std::ifstream f(exe, std::ios::binary);
    char head[8] = {};
    if (!f || !f.read(head, 8) || std::memcmp(head, "PS-X EXE", 8) != 0) return false;
    int levels = 0;
    for (const char* sub : {"S0", "S1", "S2", "S3"}) {
        const fs::path sd = dir / sub;
        if (!fs::is_directory(sd, ec)) continue;
        for (const auto& e : fs::directory_iterator(sd, ec)) {
            if (e.is_regular_file(ec) && ++levels >= 8) return true;
        }
    }
    return false;
}

std::string formatImportResult(const cb2import::Result& r) {
    if (r.ok) {
        const char* id = r.profile ? r.profile->id : "ntsc";
        return std::string("OK\t") + id + "\t" + std::to_string(r.files) + "\t" + std::to_string(r.bytes);
    }
    const std::string msg = r.error.empty() ? "The disc could not be imported." : r.error;
    if (r.needCopyFallback) return "FALLBACK\t" + msg;
    return "ERR\t" + msg;
}

// One HTTP request for the lobby directory, done by Kotlin (HttpURLConnection: the system's TLS and certificates).
bool httpHook(const std::string& method, const std::string& url, const std::string& body, int& status, std::string& out) {
    JNIEnv* env = threadEnv();
    if (!env || !gBridge) return false;
    jmethodID m = env->GetStaticMethodID(gBridge, "httpRequest", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
    if (!m) { env->ExceptionClear(); return false; }
    jstring jm = env->NewStringUTF(method.c_str()), ju = env->NewStringUTF(url.c_str()), jb = env->NewStringUTF(body.c_str());
    jstring r = static_cast<jstring>(env->CallStaticObjectMethod(gBridge, m, jm, ju, jb));
    env->DeleteLocalRef(jm); env->DeleteLocalRef(ju); env->DeleteLocalRef(jb);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
    if (!r) return false;
    const std::string text = toString(env, r);
    env->DeleteLocalRef(r);
    const size_t nl = text.find('\n');   // "status\nbody"
    if (nl == std::string::npos) return false;
    status = std::atoi(text.substr(0, nl).c_str());
    out = text.substr(nl + 1);
    return true;
}

void notifyExit(int code, const std::string& message) {
    JNIEnv* env = threadEnv();
    if (!env || !gBridge) return;
    jmethodID m = env->GetStaticMethodID(gBridge, "onGameExit", "(ILjava/lang/String;)V");
    if (!m) { env->ExceptionClear(); return; }
    jstring jm = toJString(env, message);
    env->CallStaticVoidMethod(gBridge, m, code, jm);
    env->DeleteLocalRef(jm);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

std::string upperOf(std::string s) { for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c))); return s; }

std::vector<std::string> splitCsv(const std::string& s) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        const size_t c = s.find(',', pos);
        const std::string t = s.substr(pos, c == std::string::npos ? std::string::npos : c - pos);
        if (!t.empty()) out.push_back(t);
        if (c == std::string::npos) break;
        pos = c + 1;
    }
    return out;
}

}  // namespace

extern "C" {

JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
    gVm = vm;
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    jclass c = env->FindClass("com/cb2/online/NativeBridge");
    if (!c) return JNI_ERR;
    gBridge = static_cast<jclass>(env->NewGlobalRef(c));
    cb2net::setHttpHook(httpHook);
    return JNI_VERSION_1_6;
}

JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_init(JNIEnv* env, jclass, jobject assetManager) {
    gAssets = AAssetManager_fromJava(env, assetManager);
}

// bit 0: the American release is installed, bit 1: the European one
JNIEXPORT jint JNICALL Java_com_cb2_online_NativeBridge_installedReleases(JNIEnv* env, jclass, jstring jroot) {
    const fs::path root(toString(env, jroot));
    int r = 0;
    if (hasCompleteRelease(root / cb2game::ntsc().folderName, cb2game::ntsc().exeName)) r |= 1;
    if (hasCompleteRelease(root / cb2game::pal().folderName, cb2game::pal().exeName)) r |= 2;
    return r;
}

// Copies the game files out of a disc image at a regular file path. expect: 0 any, 1 NTSC-U, 2 PAL.
// Returns "OK\t<ntsc|pal>\t<files>\t<bytes>" on success, or "ERR\t<message>".
JNIEXPORT jstring JNICALL Java_com_cb2_online_NativeBridge_importDisc(JNIEnv* env, jclass, jstring jpath, jstring jroot, jint expect, jobject progress) {
    const std::string path = toString(env, jpath);
    const fs::path root(toString(env, jroot));
    jmethodID onProgress = nullptr;
    if (progress) { jclass pc = env->GetObjectClass(progress); onProgress = env->GetMethodID(pc, "onProgress", "(JJ)V"); env->DeleteLocalRef(pc); }
    const cb2game::Profile* want = expect == 1 ? &cb2game::ntsc() : expect == 2 ? &cb2game::pal() : nullptr;
    uint64_t lastReported = 0;
    const cb2import::Result r = cb2import::importDisc(
        path, (root / cb2game::ntsc().folderName).string(),
        [&](uint64_t done, uint64_t total) {
            if (!onProgress || (done > lastReported && done - lastReported < (2u << 20) && done != total && done != 0)) return;
            lastReported = done;
            env->CallVoidMethod(progress, onProgress, jlong(done), jlong(total));
            if (env->ExceptionCheck()) env->ExceptionClear();
        },
        (root / cb2game::pal().folderName).string(), want);
    return toJString(env, formatImportResult(r));
}

// Same as importDisc, reading directly from an already-open file descriptor via fstat/pread (never re-opening /proc/self/fd/N).
// Returns "OK\t...", "FALLBACK\t<reason>" (caller should copy via InputStream and retry importDisc), or "ERR\t<message>".
JNIEXPORT jstring JNICALL Java_com_cb2_online_NativeBridge_importDiscFd(JNIEnv* env, jclass, jint fd, jstring jroot, jint expect, jstring jname, jobject progress) {
    const fs::path root(toString(env, jroot));
    const std::string name = toString(env, jname);
    jmethodID onProgress = nullptr;
    if (progress) { jclass pc = env->GetObjectClass(progress); onProgress = env->GetMethodID(pc, "onProgress", "(JJ)V"); env->DeleteLocalRef(pc); }
    const cb2game::Profile* want = expect == 1 ? &cb2game::ntsc() : expect == 2 ? &cb2game::pal() : nullptr;
    uint64_t lastReported = 0;
    const cb2import::Result r = cb2import::importDiscFd(
        int(fd), (root / cb2game::ntsc().folderName).string(),
        [&](uint64_t done, uint64_t total) {
            if (!onProgress || (done > lastReported && done - lastReported < (2u << 20) && done != total && done != 0)) return;
            lastReported = done;
            env->CallVoidMethod(progress, onProgress, jlong(done), jlong(total));
            if (env->ExceptionCheck()) env->ExceptionClear();
        },
        (root / cb2game::pal().folderName).string(), want, name);
    return toJString(env, formatImportResult(r));
}

JNIEXPORT jboolean JNICALL Java_com_cb2_online_NativeBridge_startGame(JNIEnv* env, jclass, jstring root, jstring region, jint scale, jboolean online, jstring name, jstring room,
                                                                      jstring password, jstring rendezvous, jstring directory, jstring seedsCsv, jboolean joinViaDirectory,
                                                                      jfloat controlsOpacity, jfloat controlsSize, jboolean touchControls, jint fill) {
    std::lock_guard<std::mutex> l(gGameMutex);
    if (gGame && gGame->running()) return JNI_FALSE;
    if (gGame) { gGame->join(); gGame.reset(); }
    cb2android::StartOptions o;
    o.root = toString(env, root);
    o.region = toString(env, region);
    o.scale = scale;
    o.online = online == JNI_TRUE;
    o.name = toString(env, name);
    o.room = toString(env, room);
    o.password = toString(env, password);
    o.rendezvous = toString(env, rendezvous);
    o.directory = toString(env, directory);
    o.seeds = splitCsv(toString(env, seedsCsv));
    o.joinViaDirectory = joinViaDirectory == JNI_TRUE;
    o.controlsOpacity = controlsOpacity;
    o.controlsSize = controlsSize;
    o.touchControls = touchControls == JNI_TRUE;
    o.fill = fill;
    if (o.online && o.rendezvous.empty() && !o.directory.empty()) {   // like the desktop lobby: no server chosen, take the first one the directory lists
        std::lock_guard<std::mutex> b(gBrowseMutex);
        if (gDirectory) { const auto servers = gDirectory->servers(); if (!servers.empty()) o.rendezvous = servers.front().text; }
    }
    gGame = std::make_unique<Game>();
    gGame->onExit = notifyExit;
    return gGame->start(o, gAssets) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_stopGame(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> l(gGameMutex);
    if (gGame) gGame->requestStop();
}

JNIEXPORT jboolean JNICALL Java_com_cb2_online_NativeBridge_isRunning(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> l(gGameMutex);
    return gGame && gGame->running() ? JNI_TRUE : JNI_FALSE;
}

// surface == null: the window is going away; this returns when the game thread has let go of it
JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_setSurface(JNIEnv* env, jclass, jobject surface) {
    Game* g;
    { std::lock_guard<std::mutex> l(gGameMutex); g = gGame.get(); }
    if (!g) return;
    ANativeWindow* w = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
    g->setSurface(w);
}

JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_setAppPaused(JNIEnv*, jclass, jboolean paused) {
    std::lock_guard<std::mutex> l(gGameMutex);
    if (gGame) gGame->setAppPaused(paused == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_touch(JNIEnv* env, jclass, jintArray ids, jfloatArray xs, jfloatArray ys, jint count) {
    std::lock_guard<std::mutex> l(gGameMutex);
    if (!gGame) return;
    std::vector<cb2android::TouchPoint> pts;
    if (count > 0) {
        const size_t n = static_cast<size_t>(count);
        std::vector<jint> i(n);
        std::vector<jfloat> x(n), y(n);
        env->GetIntArrayRegion(ids, 0, count, i.data());
        env->GetFloatArrayRegion(xs, 0, count, x.data());
        env->GetFloatArrayRegion(ys, 0, count, y.data());
        for (int k = 0; k < count; ++k) pts.push_back({i[size_t(k)], x[size_t(k)], y[size_t(k)]});
    }
    gGame->input.setTouches(pts);
}

JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_key(JNIEnv*, jclass, jint glfwKey, jint action) {
    std::lock_guard<std::mutex> l(gGameMutex);
    if (gGame) gGame->input.key(glfwKey, action);
}

// buttons: 15 values (GLFW gamepad button order), axes: 6 values (left x/y, right x/y, left/right trigger)
JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_gamepad(JNIEnv* env, jclass, jbooleanArray buttons, jfloatArray axes, jboolean connected) {
    std::lock_guard<std::mutex> l(gGameMutex);
    if (!gGame) return;
    unsigned char b[15] = {};
    float a[6] = {};
    if (buttons) { jboolean tmp[15] = {}; env->GetBooleanArrayRegion(buttons, 0, 15, tmp); for (int i = 0; i < 15; ++i) b[i] = tmp[i] ? 1 : 0; }
    if (axes) env->GetFloatArrayRegion(axes, 0, 6, a);
    gGame->input.gamepad(b, a, connected == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_back(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> l(gGameMutex);
    if (gGame) gGame->input.backPressed();
}

// ---- the lobby's room list ----

JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_browseStart(JNIEnv* env, jclass, jstring rendezvous, jstring directory) {
    std::lock_guard<std::mutex> l(gBrowseMutex);
    delete gBrowser; delete gDirectory;
    gBrowser = new cb2net::RoomBrowser();
    gBrowseRendezvous = toString(env, rendezvous);
    gBrowser->start(gBrowseRendezvous);
    gDirectory = new cb2net::DirectoryClient();
    const std::string dir = toString(env, directory);
    if (!dir.empty() && gDirectory->start(dir)) gDirectory->wantList(true);
}

JNIEXPORT void JNICALL Java_com_cb2_online_NativeBridge_browseStop(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> l(gBrowseMutex);
    delete gBrowser; gBrowser = nullptr;
    delete gDirectory; gDirectory = nullptr;
}

// One string per room: name TAB players TAB locked(0/1) TAB endpoints(comma separated) TAB rendezvous. Rooms heard on this network, from the
// rendezvous server and from the lobby directory are merged by name.
JNIEXPORT jobjectArray JNICALL Java_com_cb2_online_NativeBridge_browseRooms(JNIEnv* env, jclass) {
    struct Row { std::string name; int players = 0; bool locked = false; std::string endpoints, rendezvous; };
    std::map<std::string, Row> rows;
    {
        std::lock_guard<std::mutex> l(gBrowseMutex);
        if (gBrowser) {
            gBrowser->update(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count());
            for (const auto& r : gBrowser->rooms()) {
                Row& row = rows[upperOf(r.name)];
                row.name = r.name; row.players = std::max(row.players, r.players); row.locked = row.locked || r.locked;
                if (r.fromServer) row.rendezvous = gBrowseRendezvous;
            }
        }
        if (gDirectory) {
            for (const auto& r : gDirectory->rooms()) {
                Row& row = rows[upperOf(r.name)];
                if (row.name.empty()) row.name = r.name;
                row.players = std::max(row.players, r.players); row.locked = row.locked || r.locked;
                if (!r.rendezvous.empty()) row.rendezvous = r.rendezvous;
                for (const auto& e : r.endpoints) { if (!row.endpoints.empty()) row.endpoints += ","; row.endpoints += cb2net::endpointText(e); }
            }
        }
    }
    std::vector<Row> list;
    for (auto& kv : rows) list.push_back(kv.second);
    std::sort(list.begin(), list.end(), [](const Row& a, const Row& b) { return a.players > b.players; });
    jclass sc = env->FindClass("java/lang/String");
    jobjectArray out = env->NewObjectArray(jsize(list.size()), sc, nullptr);
    for (size_t i = 0; i < list.size(); ++i) {
        const Row& r = list[i];
        const std::string s = r.name + "\t" + std::to_string(r.players) + "\t" + (r.locked ? "1" : "0") + "\t" + r.endpoints + "\t" + r.rendezvous;
        jstring js = env->NewStringUTF(s.c_str());
        env->SetObjectArrayElement(out, jsize(i), js);
        env->DeleteLocalRef(js);
    }
    return out;
}

}  // extern "C"
