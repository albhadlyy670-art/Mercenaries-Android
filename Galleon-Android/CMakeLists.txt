# Galleon (original Xbox), statically recompiled, as an Android library: libmain.so, loaded by SDL's activity.
# The x86 code is recompiled on the PC first (build.bat): this build takes generated/game as it is, with the SDK's
# portable runtime, the game's sources in src and the Android host in native.

cmake_minimum_required(VERSION 3.22)
project(galleon_android LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(REPO ${CMAKE_CURRENT_SOURCE_DIR})
set(NATIVE ${CMAKE_CURRENT_SOURCE_DIR}/native)
set(GAME ${CMAKE_CURRENT_SOURCE_DIR}/src)  # the port's game-side sources: sound, Direct3D 8, the panel, the options

# the SDK: sdk/ in the repo, a checkout beside it, else downloaded
include(FetchContent)
if(EXISTS ${REPO}/sdk/cmake/XbeRecomp.cmake)
    set(SDK ${REPO}/sdk)
elseif(EXISTS ${REPO}/../XboxXBE-Recomp/cmake/XbeRecomp.cmake)
    get_filename_component(SDK ${REPO}/../XboxXBE-Recomp ABSOLUTE)
else()
    # pinned: the SDK's main moved to game code built into a DLL at first start (Windows), which this port's
    # recompiler step and libmain.so do not take; this is the commit v1.5.0 was built with
    FetchContent_Declare(xbe_sdk GIT_REPOSITORY https://github.com/TGP482/XboxXBE-Recomp.git
                         GIT_TAG 99078b119b5d5e0d1d6afb1390e29437c0c984c0)
    FetchContent_MakeAvailable(xbe_sdk)
    set(SDK ${xbe_sdk_SOURCE_DIR})
endif()

# Galleon fixes for the SDK's file layer, applied at configure time (idempotent, marker-checked):
#   - the profile save rotation renames Prefs.prf to the bare name Prefs.bak: a rename target that
#     does not resolve on its own is resolved within the source file's directory
#   - open on a file inside a missing folder fails with STATUS_OBJECT_PATH_NOT_FOUND as on the console
#   - the file operations and their outcome are logged so crash logs show the failing step
set(_fc ${SDK}/runtime/kernel/files.cpp)
file(READ ${_fc} _fc_src)
string(REPLACE [[        if (delete_on_close) {
            std::error_code ec;
            fs::remove(host, ec);
        }]] [[        if (delete_on_close) {
            std::error_code ec;
            LOGR("files: delete-on-close %s", host.string().c_str());
            fs::remove(host, ec);
        }]] _fc_src "${_fc_src}")
string(REPLACE [[        case 13:  // disposition
            f->delete_on_close = G<uint8_t>(in) != 0;]] [[        case 13:  // disposition
            f->delete_on_close = G<uint8_t>(in) != 0;
            LOGR("files: disposition %u on %s", f->delete_on_close ? 1u : 0u, f->host.string().c_str());]] _fc_src "${_fc_src}")
if(NOT _fc_src MATCHES "GALLEON-FILE-FIXES")
string(REPLACE [[Target Resolve(const std::string& xbox_path, uint32_t root_handle) {
    std::string p = Normalize(xbox_path);
    if (root_handle) {
        if (auto f = FileFromHandle(root_handle)) p = Normalize(f->xbox + "\" + p);
    }]] [[Target Resolve(const std::string& xbox_path, uint32_t root_handle) {
    std::string p = Normalize(xbox_path);
    bool absolute = p.size() >= 2 && (p[1] == ':' || p.compare(0, 4, "\\??\") == 0);
    if (root_handle && !absolute) {
        if (auto f = FileFromHandle(root_handle)) {
            if (!f->entry && !f->host.empty()) {
                // a bare name resolves within the root directory's own host folder (GALLEON-FILE-FIXES):
                // building an xbox path and re-resolving it landed the save reads on stale copies
                std::vector<std::string> parts;
                size_t s = 0;
                while (s < p.size()) {
                    size_t e = p.find('\\', s);
                    if (e == std::string::npos) e = p.size();
                    if (e > s) parts.push_back(p.substr(s, e - s));
                    s = e + 1;
                }
                return {MatchCase(f->host, parts).string()};
            }
            p = Normalize(f->xbox + "\" + p);
        }
    }]] _fc_src "${_fc_src}")
string(REPLACE [[        case 10: {  // rename: ReplaceIfExists, RootDirectory, FileName (ANSI_STRING inline)
            uint32_t root = R32(in + 4);
            std::string target = ReadAnsiString(in + 8);
            std::string host = ResolvePath(target, root);
            if (host.empty()) return kObjectPathNotFound;
            if (f->fp) std::fflush(f->fp);
            fs::rename(f->host, host, ec);
            if (ec) return kAccessDenied;
            f->host = host;
            break;
        }]] [[        case 10: {  // rename: ReplaceIfExists, RootDirectory, FileName (ANSI_STRING inline)  (GALLEON-FILE-FIXES)
            uint32_t root = R32(in + 4);
            std::string target = ReadAnsiString(in + 8);
            std::string host = ResolvePath(target, root);
            if (host.empty()) {
                // a bare target like Prefs.bak renames within the source file's directory
                std::string dir = f->xbox;
                std::string::size_type p = dir.find_last_of("\\/");
                if (p != std::string::npos) host = ResolvePath(dir.substr(0, p + 1) + target, 0);
            }
            LOGR("files: rename %s -> '%s' => %s", f->host.c_str(), target.c_str(),
                 host.empty() ? "no mapping" : host.c_str());
            if (host.empty()) return kObjectPathNotFound;
            if (f->fp) std::fflush(f->fp);
            fs::rename(f->host, host, ec);
            if (ec) {
                LOGR("files: rename failed: %s", ec.message().c_str());
                return kAccessDenied;
            }
            f->host = host;
            break;
        }]] _fc_src "${_fc_src}")
string(REPLACE [[    if (host.empty() || !fs::exists(host, ec)) {
        LOG_FIRST(200, "missing %s", name.c_str());
        IoStatus(iosb, kObjectNameNotFound, 5);
        return host.empty() ? kObjectPathNotFound : kObjectNameNotFound;
    }]] [[    if (host.empty() || !fs::exists(host, ec)) {
        bool missing_path = host.empty() || !fs::is_directory(fs::path(host).parent_path(), ec);
        LOGR("files: open missing %s root %08x (%s) => %s", name.c_str(), root, missing_path ? "path" : "name", host.c_str());
        IoStatus(iosb, missing_path ? kObjectPathNotFound : kObjectNameNotFound, 5);
        return missing_path ? kObjectPathNotFound : kObjectNameNotFound;
    }]] _fc_src "${_fc_src}")
string(REPLACE [[    (void)options;
    W32(handle_out, NewHandle(f));
    IoStatus(iosb, kSuccess, 1);
    return kSuccess;]] [[    (void)options;
    W32(handle_out, NewHandle(f));
    LOGR("files: open ok %s root %08x => %s", name.c_str(), root, host.c_str());
    IoStatus(iosb, kSuccess, 1);
    return kSuccess;]] _fc_src "${_fc_src}")
string(REPLACE [[    while (out.size() > 1 && out.back() == '\\') out.pop_back();
    return out;
}]] [[    while (!out.empty() && out.back() == '\0') out.pop_back();
    while (out.size() > 1 && out.back() == '\\') out.pop_back();
    return out;
}]] _fc_src "${_fc_src}")
string(REPLACE [[    // a file in a missing folder fails as on the console: XAPI probes saves with OPEN_ALWAYS
    if (!exists && !fs::is_directory(fs::path(host).parent_path(), ec)) {]] [[    LOGR("files: open %s disp %u root %08x => %s", name.c_str(), disposition, root, host.c_str());
    // a file in a missing folder fails as on the console: XAPI probes saves with OPEN_ALWAYS
    if (!exists && !fs::is_directory(fs::path(host).parent_path(), ec)) {
        LOGR("files: create %s disp %u in a missing folder", name.c_str(), disposition);]] _fc_src "${_fc_src}")
string(REPLACE [[    f->pos = pos + n;
    if (write && n < len) return Finish(*f, 0xC000007F, n, event, apc, apc_ctx, iosb);  // disk full]] [[    f->pos = pos + n;
    if (write) LOGR("files: write %s %u bytes at %u => %08x", f->xbox.c_str(), n, (uint32_t)pos, n < len ? 0xC000007Fu : 0u);
    if (!write && n && ((f->xbox.size() >= 2 && (f->xbox[0] == 'U' || f->xbox[0] == 'u' || f->xbox[0] == 'T' || f->xbox[0] == 't')) ||
                        f->xbox.find("Prefs") != std::string::npos || f->xbox.find("SaveMeta") != std::string::npos ||
                        f->xbox.find("saveimage") != std::string::npos)) LOGR("files: read %s %u bytes at %u", f->xbox.c_str(), n, (uint32_t)pos);
    if (write && n < len) return Finish(*f, 0xC000007F, n, event, apc, apc_ctx, iosb);  // disk full]] _fc_src "${_fc_src}")
string(REPLACE [[    if (!write && len && !n) return Finish(*f, kEndOfFile, 0, event, apc, apc_ctx, iosb);]] [[    if (!write && len && !n) LOGR("files: read eof %s %u bytes", f->xbox.c_str(), len);
    if (!write && len && !n) return Finish(*f, kEndOfFile, 0, event, apc, apc_ctx, iosb);]] _fc_src "${_fc_src}")
# v1.0.15: every IRP completes its event like the console's, on the failure paths too. The v1.0.14
# freeze parked on `wait: forever on B0001000` right after the save: the save-slot listing's last
# NtQueryDirectoryFile returned STATUS_NO_MORE_FILES without signalling its event, and a wait on it
# (or on an ioctl's) never woke.
string(REPLACE [[    auto f = FileFromHandle(h);
    if (!f || (!f->fp && !f->entry)) return kInvalidHandle;
    if (write && f->entry) return kAccessDenied;
    ResetEvent(*f);]] [[    auto f = FileFromHandle(h);
    if (!f || (!f->fp && !f->entry)) {  // GALLEON-FILE-FIXES: a failed IRP completes like the console's
        IoStatus(iosb, kInvalidHandle, 0);
        Complete(event, apc, apc_ctx, iosb);
        return kInvalidHandle;
    }
    if (write && f->entry) {
        IoStatus(iosb, kAccessDenied, 0);
        SetEvent(*f);
        Complete(event, apc, apc_ctx, iosb);
        return kAccessDenied;
    }
    ResetEvent(*f);]] _fc_src "${_fc_src}")
string(REPLACE [[    auto f = FileFromHandle(h);
    if (!f || !f->dir) return kInvalidHandle;
    if (cls != 1) {
        LOG_FIRST(8, "NtQueryDirectoryFile: class %u", cls);
        return kInvalidParameter;
    }]] [[    auto f = FileFromHandle(h);
    if (!f || !f->dir) {  // GALLEON-FILE-FIXES: a failed IRP completes like the console's
        IoStatus(iosb, kInvalidHandle, 0);
        Complete(event, apc, apc_ctx, iosb);
        return kInvalidHandle;
    }
    if (cls != 1) {
        LOG_FIRST(8, "NtQueryDirectoryFile: class %u", cls);
        IoStatus(iosb, kInvalidParameter, 0);
        Complete(event, apc, apc_ctx, iosb);
        return kInvalidParameter;
    }]] _fc_src "${_fc_src}")
string(REPLACE [[    if (f->next >= (f->entry ? f->disc_entries.size() : f->entries.size())) {
        IoStatus(iosb, kNoMoreFiles, 0);
        return f->next == 0 ? kNoSuchFile : kNoMoreFiles;
    }]] [[    if (f->next >= (f->entry ? f->disc_entries.size() : f->entries.size())) {
        // GALLEON-FILE-FIXES: the end of the listing completes like every other IRP; without the
        // event's signal a save listing that waits on it never wakes (the v1.0.14 freeze)
        uint32_t st = f->next == 0 ? kNoSuchFile : kNoMoreFiles;
        IoStatus(iosb, st, 0);
        {   // GALLEON-DIAG: does the host folder really hold files the listing missed?
            std::error_code dec;
            unsigned host_files = 0;
            for (auto& de : fs::directory_iterator(fs::path(f->host), dec)) { (void)de; ++host_files; }
            LOGR("files: dir diag %s host=%s listed=%u host_files=%u next=%u", f->xbox.c_str(), fs::path(f->host).string().c_str(),
                 (unsigned)(f->entry ? f->disc_entries.size() : f->entries.size()), host_files, (unsigned)f->next);
        }
        LOGR("files: dir end %s => %08X", f->xbox.c_str(), st);
        Complete(event, apc, apc_ctx, iosb);
        return st;
    }]] _fc_src "${_fc_src}")
# GALLEON-MASK: the save-folder listing came back empty (STATUS_NO_SUCH_FILE) although the folder held its files,
# so the game's file lookup failed and it quit with "unable to load". The mask the game passes can carry a path
# prefix or be "*.*", neither of which WildMatch accepts for a plain file name, so reduce it to its file part.
if(NOT _fc_src MATCHES "GALLEON-MASK")
string(REPLACE [[    std::string pat = mask ? ReadAnsiString(mask) : "*";]] [[    std::string pat = mask ? ReadAnsiString(mask) : "*";
    {   // GALLEON-MASK
        std::string raw_pat = pat;
        size_t cut = pat.find_last_of("\\/");
        if (cut != std::string::npos) pat = pat.substr(cut + 1);
        if (pat.empty() || pat == "*.*") pat = "*";
        if (!f->listed || (restart & 0xFF)) LOGR("files: dir mask '%s' -> '%s' for %s", raw_pat.c_str(), pat.c_str(), f->xbox.c_str());
    }]] _fc_src "${_fc_src}")
endif()
string(REPLACE [[    if (len < need) return kBufferTooSmall;]] [[    if (len < need) {  // GALLEON-FILE-FIXES: a failed IRP completes like the console's
        IoStatus(iosb, kBufferTooSmall, 0);
        Complete(event, apc, apc_ctx, iosb);
        return kBufferTooSmall;
    }]] _fc_src "${_fc_src}")
string(REPLACE [[KERNEL_EXPORT(200, NtFsControlFile, 10) {
    IoStatus(a[4], kSuccess, 0);
    return kSuccess;
}]] [[KERNEL_EXPORT(200, NtFsControlFile, 10) {
    // GALLEON-FILE-FIXES: the IRP completes: without the event's signal a wait on it never wakes
    { static unsigned g_n = 0; if (g_n++ < 40) LOGR("files: fsctl code %08X event %08X", a[5], a[1]); }
    IoStatus(a[4], kSuccess, 0);
    Complete(a[1], a[2], a[3], a[4]);
    return kSuccess;
}]] _fc_src "${_fc_src}")
string(REPLACE [[    if (code == 0x70000 && out_len >= 0x18) {  // IOCTL_DISK_GET_DRIVE_GEOMETRY
        W64(out, 1000);
        W32(out + 8, 12);
        W32(out + 12, 255);
        W32(out + 16, 63);
        W32(out + 20, 512);
    }
    IoStatus(iosb, kSuccess, out_len);
    return kSuccess;
}]] [[    if (code == 0x70000 && out_len >= 0x18) {  // IOCTL_DISK_GET_DRIVE_GEOMETRY
        W64(out, 1000);
        W32(out + 8, 12);
        W32(out + 12, 255);
        W32(out + 16, 63);
        W32(out + 20, 512);
    }
    IoStatus(iosb, kSuccess, out_len);
    // GALLEON-FILE-FIXES: the IRP completes like the console's, event and APC included
    { static unsigned g_n = 0; if (g_n++ < 40) LOGR("files: ioctl code %08X event %08X", code, a[1]); }
    Complete(a[1], a[2], a[3], iosb);
    return kSuccess;
}]] _fc_src "${_fc_src}")
if(NOT _fc_src MATCHES "GALLEON-FILE-FIXES")
    message(FATAL_ERROR "the SDK's files.cpp could not be patched (unexpected SDK version)")
endif()
file(WRITE ${_fc} "${_fc_src}")
endif()

# GALLEON-FILE-FIXES-FVF: the SDK's ParseDeclaration stores raw D3DVSDT type constants
# (e.g. 0x23 for FLOAT3, 0x24 for FLOAT4) in vs.inputs[reg].type, but HostFormat and TypeSize
# expect the SDK's own type encoding (0x32 for float3, 0x42 for float4). D3DCOLOR (0x40) and
# FLOAT2 (0x22) happen to match, but FLOAT3/FLOAT4 do not. This causes wrong offset calculations
# (TypeSize returns 8 bytes for FLOAT3 instead of 12) and unreadable elements (HostFormat returns
# {} for 0x23), shifting all subsequent element offsets and producing the white-figure defect and
# distortion. Convert D3DVSDT constants to the SDK's encoding in ParseDeclaration.
#
# The earlier approach of patching FvfInputs/PickLayout was wrong: vs_handle is a vertex shader
# handle (memory address with bit 0 set), not an FVF value. Passing it to FvfInputs decodes random
# bits from a pointer, producing a garbage layout. The declaration layout is the correct one for
# vertex-shader draws — it just needs the type encoding fixed.
file(READ ${SDK}/runtime/gpu/texture.cpp _vfc_src)
if(NOT _vfc_src MATCHES "GALLEON-FILE-FIXES-FVF")
    string(REPLACE
"                uint32_t reg = t & 15, type = (t >> 16) & 0xFF;
                if (type != 0x02) vs.inputs[reg] = {stream, offset, type};  // 0x02 D3DVSDT_NONE
                offset += type == 0x02 ? 0 : TypeSize(type);"
"                uint32_t reg = t & 15, type = (t >> 16) & 0xFF;
                // GALLEON-FILE-FIXES-FVF: convert D3DVSDT constants to the SDK's type encoding
                if (type == 0x23) type = 0x32;          // D3DVSDT_FLOAT3 -> float3
                else if (type == 0x24) type = 0x42;     // D3DVSDT_FLOAT4 -> float4
                else if (type == 0x21) type = 0x12;     // D3DVSDT_FLOAT1 -> float1
                else if (type == 0x41) type = 0x44;     // D3DVSDT_UBYTE4 -> byte4
                else if (type == 0x42) type = 0x21;     // D3DVSDT_SHORT2 -> short2
                else if (type == 0x43) type = 0x41;     // D3DVSDT_SHORT4 -> short4
                { static std::atomic<int> _d{0}; if (_d.fetch_add(1, std::memory_order_relaxed) < 32) LOGR(\"gpu: decl reg %u type %02X -> %02X off %u\", reg, (t >> 16) & 0xFF, type, offset); }
                if (type != 0x02) vs.inputs[reg] = {stream, offset, type};  // 0x02 D3DVSDT_NONE
                offset += type == 0x02 ? 0 : TypeSize(type);" _vfc_src "${_vfc_src}")
    file(WRITE ${SDK}/runtime/gpu/texture.cpp "${_vfc_src}")
    message(STATUS "GALLEON-FILE-FIXES-FVF: patched SDK texture.cpp ParseDeclaration type conversion")
endif()

# GALLEON-DEBUG-LAYOUT: dump the vertex layout (register, stream, offset, type) in CollectRegs
# to diagnose the white-figure defect (texcoord read from wrong offset)
file(READ ${SDK}/runtime/gpu/vertex.cpp _vdbg_src)
if(NOT _vdbg_src MATCHES "GALLEON-DEBUG-LAYOUT")
    string(REPLACE
"        const auto& st = s.streams[size_t(in.stream)];
        if (!st.vb) continue;
        regs[nregs++] = r;
        out.regs |= uint16_t(1u << r);"
"        const auto& st = s.streams[size_t(in.stream)];
        if (!st.vb) continue;
        { static std::atomic<int> _d{0}; if (_d.fetch_add(1, std::memory_order_relaxed) < 32) LOGR(\"gpu: layout v%d str %d off %u type %02X\", r, in.stream, in.offset, in.type); }
        regs[nregs++] = r;
        out.regs |= uint16_t(1u << r);" _vdbg_src "${_vdbg_src}")
    file(WRITE ${SDK}/runtime/gpu/vertex.cpp "${_vdbg_src}")
    message(STATUS "GALLEON-DEBUG-LAYOUT: patched SDK vertex.cpp CollectRegs debug log")
endif()

# GALLEON-LOG-TO-SD: mirror every log line to /sdcard/Download/galleon_gpu.log so the player can read it
# with any file-manager app — no adb, no root, no PC. The default log goes to the app's private external
# storage (ExeDir/logs), which file managers can't browse on modern Android. This opens a second file in the
# public Download folder and writes the same line to it on every Write.
file(READ ${SDK}/runtime/core/log.cpp _lgs_src)
if(NOT _lgs_src MATCHES "GALLEON-LOG-TO-SD")
    string(REPLACE
"static std::mutex g_mutex;
static FILE* g_file = nullptr;
static std::string g_path;"
"static std::mutex g_mutex;
static FILE* g_file = nullptr;
static FILE* g_sd = nullptr;  // GALLEON-LOG-TO-SD: mirror to /sdcard/Download
static std::string g_path;" _lgs_src "${_lgs_src}")
    string(REPLACE
"    std::fwrite(line, 1, size_t(n), stderr);
}

void Flush() {"
"    std::fwrite(line, 1, size_t(n), stderr);
    if (g_sd) { std::fwrite(line, 1, size_t(n), g_sd); std::fflush(g_sd); }  // GALLEON-LOG-TO-SD
}

void Flush() {" _lgs_src "${_lgs_src}")
    string(REPLACE
"void Init(const std::string& dir, const std::string& prefix, bool append) {
    std::lock_guard<std::mutex> lock(g_mutex);"
"void Init(const std::string& dir, const std::string& prefix, bool append) {
    // GALLEON-LOG-TO-SD: open the public mirror file
    if (!g_sd) g_sd = std::fopen(\"/sdcard/Download/galleon_gpu.log\", \"w\");
    std::lock_guard<std::mutex> lock(g_mutex);" _lgs_src "${_lgs_src}")
    file(WRITE ${SDK}/runtime/core/log.cpp "${_lgs_src}")
    message(STATUS "GALLEON-LOG-TO-SD: patched SDK log.cpp to mirror to /sdcard/Download/galleon_gpu.log")
endif()

# GALLEON-WRITE-FLUSH: a profile file comes back 20 bytes short. The game writes Prefs.prf as 1335 data bytes at 0
# and a 20-byte SHA-1 trailer at 1335, keeps that handle open and reads the file through a second handle (it checks
# the trailer before it accepts the profile). Every transfer seeks first, and the seek flushes the previous fwrite
# but not the one before it is followed by another: the trailer stayed in the stdio buffer, the second handle saw a
# 1335-byte file, the trailer read failed and the game reported "unable to load". On the console a write is
# visible to every handle at once, so each write is flushed here.
set(_fcw ${SDK}/runtime/kernel/files.cpp)
file(READ ${_fcw} _fcw_src)
if(NOT _fcw_src MATCHES "GALLEON-WRITE-FLUSH")
string(REPLACE [[    f->pos = pos + n;]] [[    f->pos = pos + n;
    if (write && f->fp) std::fflush(f->fp);  // GALLEON-WRITE-FLUSH]] _fcw_src "${_fcw_src}")
if(NOT _fcw_src MATCHES "GALLEON-WRITE-FLUSH")
    message(FATAL_ERROR "the SDK's files.cpp could not be patched for GALLEON-WRITE-FLUSH (unexpected SDK version)")
endif()
file(WRITE ${_fcw} "${_fcw_src}")
endif()

# v1.0.14: the input chain end to end. v1.0.13's save-select freeze logged no button changes at
# all, so either the game never polls the pads or the host never sees the taps: the XAPI HLEs now
# log what the game asks for and what it gets (first 40 polls each), and port changes as they land.
set(_xapi ${SDK}/runtime/xdk/xapi.cpp)
file(READ ${_xapi} _xapi_src)
if(NOT _xapi_src MATCHES "GALLEON-XAPI-FIXES")
string(REPLACE [[#include "xdk/hle.h"]] [[#include "xdk/hle.h"
#include "core/log.h"]] _xapi_src "${_xapi_src}")
string(REPLACE [[        LOGI("xapi: controller ports now %X", cur);]] [[        LOGR("xapi: controller ports now %X", cur);  // GALLEON-XAPI-FIXES]] _xapi_src "${_xapi_src}")
string(REPLACE [[    UpdatePorts();
    if (!g_poller) {]] [[    UpdatePorts();
    LOGR("input: XInitDevices ports %08X", R32(kGamepadType + XDK_XPP_Current));  // GALLEON-XAPI-FIXES
    if (!g_poller) {]] _xapi_src "${_xapi_src}")
string(REPLACE [[    if (type != kGamepadType || port > 3) return 0;]] [[    if (type != kGamepadType || port > 3) {  // GALLEON-XAPI-FIXES
        LOGR("input: XInputOpen reject type %08X port %u", type, port);
        return 0;
    }]] _xapi_src "${_xapi_src}")
string(REPLACE [[    g_handles[h] = {port, 0, {}};
    return h;]] [[    g_handles[h] = {port, 0, {}};
    LOGR("input: XInputOpen type %08X port %u => %08X", type, port, h);  // GALLEON-XAPI-FIXES
    return h;]] _xapi_src "${_xapi_src}")
string(REPLACE [[HLE_STDCALL(XInputGetState, 2) {
    uint32_t port;
    {
        std::lock_guard<std::mutex> lock(g_ports_lock);
        auto it = g_handles.find(a[0]);
        if (it == g_handles.end()) return 6;  // ERROR_INVALID_HANDLE
        port = it->second.port;
    }
    input::Pad p = input::Poll(int(port));
    if (!p.connected) return 1167;  // ERROR_DEVICE_NOT_CONNECTED]] [[HLE_STDCALL(XInputGetState, 2) {
    static std::atomic<unsigned> g_sn{0};  // GALLEON-XAPI-FIXES
    uint32_t port;
    {
        std::lock_guard<std::mutex> lock(g_ports_lock);
        auto it = g_handles.find(a[0]);
        if (it == g_handles.end()) {
            if (g_sn.fetch_add(1) < 40) LOGR("input: GetState bad handle %08X", a[0]);
            return 6;  // ERROR_INVALID_HANDLE
        }
        port = it->second.port;
    }
    input::Pad p = input::Poll(int(port));
    if (!p.connected) {
        if (g_sn.fetch_add(1) < 40) LOGR("input: GetState disconnected port %u", port);
        return 1167;  // ERROR_DEVICE_NOT_CONNECTED
    }
    if (g_sn.fetch_add(1) < 40) LOGR("input: GetState port %u btn %04x ana %02x%02x", port, p.buttons, p.analog[0], p.analog[1]);  // GALLEON-XAPI-FIXES]] _xapi_src "${_xapi_src}")
string(REPLACE [[    if (std::memcmp(&p, &h.last, sizeof(p))) h.packet++;
    h.last = p;]] [[    if (std::memcmp(&p, &h.last, sizeof(p))) h.packet++;
    if (p.buttons != h.last.buttons || std::memcmp(p.analog, h.last.analog, 8)) {  // GALLEON-XAPI-FIXES
        static unsigned g_bn = 0;
        if (g_bn++ < 200) LOGR("input: pad %04x %02x%02x%02x%02x%02x%02x%02x%02x port %u", p.buttons, p.analog[0],
                               p.analog[1], p.analog[2], p.analog[3], p.analog[4], p.analog[5], p.analog[6],
                               p.analog[7], port);
    }
    h.last = p;]] _xapi_src "${_xapi_src}")
string(REPLACE [[    input::Rumble(int(port), R16(fb + 66), R16(fb + 68));]] [[    { static std::atomic<unsigned> g_rn{0}; if (g_rn.fetch_add(1) < 40) LOGR("input: SetState port %u mot %04X %04X ev %08X", port, R16(fb + 66), R16(fb + 68), R32(fb + 4)); }  // GALLEON-XAPI-FIXES
    input::Rumble(int(port), R16(fb + 66), R16(fb + 68));]] _xapi_src "${_xapi_src}")
if(NOT _xapi_src MATCHES "GALLEON-XAPI-FIXES")
    message(FATAL_ERROR "xapi.cpp could not be patched (unexpected SDK version)")
endif()
file(WRITE ${_xapi} "${_xapi_src}")
endif()

# v1.0.14: log the waits that drag past 300ms and the ones that never come back: a hung frame's
# last lines name the object the game is parked on (a dialog waiting for input waits forever)
set(_obj ${SDK}/runtime/kernel/objects.cpp)
file(READ ${_obj} _obj_src)
if(NOT _obj_src MATCHES "GALLEON-WAIT-FIXES")
string(REPLACE [[uint32_t Wait(const std::vector<ObjectRef>& objs, bool wait_all, int64_t timeout, bool alertable) {
    SuspendPoint();
    uint32_t r = WaitFor(objs, wait_all, timeout, alertable);
    SuspendPoint();
    return r;
}]] [[uint32_t Wait(const std::vector<ObjectRef>& objs, bool wait_all, int64_t timeout, bool alertable) {
    SuspendPoint();
    // GALLEON-WAIT-FIXES: a wait that never ends (a dialog parked on input) and one that drags
    // (a slow save) both show up in the log with the object's guest address
    static std::mutex g_wait_log_lock;
    static std::map<uint32_t, int> g_wait_forever;
    static int g_wait_long = 0;
    uint32_t guest = objs.empty() || !objs[0] ? 0 : objs[0]->guest;
    if (timeout == INT64_MAX) {
        std::lock_guard<std::mutex> lk(g_wait_log_lock);
        int& n = g_wait_forever[guest];
        if (n < 3) {
            n++;
            uint32_t galleon_caller = 0;  // GALLEON-WAIT-FIXES v1.0.17: the guest call site that parked here
            if (Thread* me = Current()) if (me->ctx) galleon_caller = R32(me->ctx->esp);
            static const char* tn[] = {"event", "semaphore", "mutant", "timer", "thread", "file", "symlink", "device", "queue", "other"};
            LOGR("wait: forever on %08X type %s sig %d caller %08X", guest,
                 objs.empty() || !objs[0] || unsigned(objs[0]->type) >= 10 ? "?" : tn[unsigned(objs[0]->type)],
                 objs.empty() || !objs[0] ? 0 : objs[0]->signal, galleon_caller);
        }
    }
    auto t0 = std::chrono::steady_clock::now();
    uint32_t r = WaitFor(objs, wait_all, timeout, alertable);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    if (timeout == INT64_MAX) {  // GALLEON-WAIT-FIXES v1.0.16: how the forever-waits end (the join at the save flow)
        std::lock_guard<std::mutex> lk(g_wait_log_lock);
        static std::map<uint32_t, int> g_wait_done;
        int& n = g_wait_done[guest];
        if (n < 4) {
            n++;
            LOGR("wait: done on %08X r=%u after %dms", guest, r, int(ms));
        }
    }
    if (ms > 300) {
        std::lock_guard<std::mutex> lk(g_wait_log_lock);
        if (g_wait_long < 60) {
            g_wait_long++;
            static const char* tn[] = {"event", "semaphore", "mutant", "timer", "thread", "file", "symlink", "device", "queue", "other"};
            LOGR("wait: %dms on %08X type %s r=%u", int(ms), guest,
                 objs.empty() || !objs[0] || unsigned(objs[0]->type) >= 10 ? "?" : tn[unsigned(objs[0]->type)], r);
        }
    }
    SuspendPoint();
    return r;
}]] _obj_src "${_obj_src}")
if(NOT _obj_src MATCHES "GALLEON-WAIT-FIXES")
    message(FATAL_ERROR "objects.cpp could not be patched (unexpected SDK version)")
endif()
file(WRITE ${_obj} "${_obj_src}")
endif()

# v1.0.16: thread lifecycles in the log (create/start/exit/parked) and the host-thread exit fix:
# StartHostThread's lambda returned without MarkExited, so a host thread that ended (audio, IO worker)
# left its ethread unsignalled and a join on it waited forever
set(_thr ${SDK}/runtime/kernel/threads.cpp)
file(READ ${_thr} _thr_src)
if(NOT _thr_src MATCHES "GALLEON-THREAD-FIXES")
string(REPLACE [[#include "kernel/kernel.h"]] [[#include "kernel/kernel.h"
#include "core/log.h"]] _thr_src "${_thr_src}")
string(REPLACE [[    if (suspended) t->suspend = 1;]] [[    if (suspended) t->suspend = 1;  // GALLEON-THREAD-FIXES
    LOGR("thread: create %X start=%08X ctx=%08X susp=%d stack=%08X ethread=%08X", t->id, start_routine, start_context,
         suspended ? 1 : 0, t->stack_top, t->ethread);]] _thr_src "${_thr_src}")
string(REPLACE [[void MarkExited(Thread& t, uint32_t code) {
    t.exit_code = code;]] [[void MarkExited(Thread& t, uint32_t code) {  // GALLEON-THREAD-FIXES
    LOGR("thread: %X exit code=%08X", t.id, code);
    t.exit_code = code;]] _thr_src "${_thr_src}")
string(REPLACE [[        LOGI("thread %X starts at %08X (%08X, %08X)", t->id, si.system_routine ? si.system_routine : si.start_routine,
             si.start_routine, si.start_context);]] [[        LOGR("thread: %X starts at %08X (%08X, %08X) susp=%d", t->id,  // GALLEON-THREAD-FIXES
             si.system_routine ? si.system_routine : si.start_routine, si.start_routine, si.start_context,
             t->suspend.load());]] _thr_src "${_thr_src}")
string(REPLACE [[        LOGI("thread %X returned %08X", t->id, code);]] [[        LOGR("thread: %X returned %08X", t->id, code);  // GALLEON-THREAD-FIXES]] _thr_src "${_thr_src}")
string(REPLACE [[        fn(ctx);
        t_current.reset();]] [[        fn(ctx);
        MarkExited(*t, 0);  // GALLEON-THREAD-FIXES: signal the ethread so joins on host threads end
        Unregister(t.get());
        t_current.reset();]] _thr_src "${_thr_src}")
string(REPLACE [[        LOGI("thread %X exits with %08X", t->id, code);]] [[        LOGR("thread: %X exits with %08X", t->id, code);  // GALLEON-THREAD-FIXES]] _thr_src "${_thr_src}")
if(NOT _thr_src MATCHES "GALLEON-THREAD-FIXES")
    message(FATAL_ERROR "threads.cpp could not be patched (unexpected SDK version)")
endif()
file(WRITE ${_thr} "${_thr_src}")
endif()

# v1.0.17: the game's exit paths leave visible traces (GALLEON-EXIT-FIXES): after the save flow the app
# died with no signal, no Exit and an empty crash file — only an unlogged _Exit or an outside SIGKILL can
# do that. HalReturnToFirmware's story was LOGI (release-invisible) and Relaunch's execl-failure _Exit
# logged nothing at all; both speak now.
set(_krnl ${SDK}/runtime/kernel/xboxkrnl.cpp)
file(READ ${_krnl} _krnl_src)
if(NOT _krnl_src MATCHES "GALLEON-EXIT-FIXES")
string(REPLACE [[LOGI("HalReturnToFirmware(%u): the title asked to leave", a[0]);]] [[LOGR("game: HalReturnToFirmware(%u): the title asked to leave", a[0]);  // GALLEON-EXIT-FIXES]] _krnl_src "${_krnl_src}")
string(REPLACE [[LOGI("relaunching into %s", path.c_str());]] [[LOGR("game: relaunching into %s", path.c_str());  // GALLEON-EXIT-FIXES]] _krnl_src "${_krnl_src}")
string(REPLACE [[            if (FILE* f = std::fopen(g_launch_file.c_str(), "wb")) {]] [[            LOGR("boot: saving launch page: type %u title %08X data0 %08X", R32(page), R32(page + 4), R32(page + 0x400));  // GALLEON-EXIT-FIXES v1.0.20
            if (FILE* f = std::fopen(g_launch_file.c_str(), "wb")) {]] _krnl_src "${_krnl_src}")
if(NOT _krnl_src MATCHES "GALLEON-EXIT-FIXES")
    message(FATAL_ERROR "xboxkrnl.cpp could not be patched (unexpected SDK version)")
endif()
file(WRITE ${_krnl} "${_krnl_src}")
endif()
set(_boot ${SDK}/runtime/kernel/boot.cpp)
file(READ ${_boot} _boot_src)
if(NOT _boot_src MATCHES "GALLEON-EXIT-FIXES")
string(REPLACE [[    execl(path.c_str(), path.c_str(), nullptr);
    std::_Exit(0);]] [[    {  // GALLEON-EXIT-FIXES v1.0.18: Android cannot execl an app restart — the hook restarts the activity
        bool GalleonRelaunchHook(const char*);
        if (GalleonRelaunchHook(exe)) std::_Exit(0);
    }
    execl(path.c_str(), path.c_str(), nullptr);
    LOGR("app: execl into %s failed — exiting silently", path.c_str());  // GALLEON-EXIT-FIXES
    std::_Exit(0);]] _boot_src "${_boot_src}")
string(REPLACE [[    LOGI("boot: launch data from the previous run, type %u", R32(page));]] [[    LOGR("boot: launch data from the previous run: type %u title %08X expect %08X data0 %08X", R32(page), R32(page + 4), R32(R32(0x10118) + 8), R32(page + 0x400));  // GALLEON-EXIT-FIXES v1.0.20: title vs expect exposes the game's launch-info title check; data0 is the save-payload marker]] _boot_src "${_boot_src}")
if(NOT _boot_src MATCHES "GALLEON-EXIT-FIXES")
    message(FATAL_ERROR "boot.cpp could not be patched (unexpected SDK version)")
endif()
file(WRITE ${_boot} "${_boot_src}")
endif()

set(_log ${SDK}/runtime/core/log.cpp)
file(READ ${_log} _log_src)
if(NOT _log_src MATCHES "GALLEON-LOG-FIXES")
string(REPLACE [[                 : std::snprintf(line, sizeof(line), "[%9.3f] %s%s\n", t, lv == Level::Error ? "error: " : "", msg);]] [[                 : std::snprintf(line, sizeof(line), "[%9.3f] [t%04zx] %s%s\n", t, size_t(tid), lv == Level::Error ? "error: " : "", msg);  // GALLEON-LOG-FIXES]] _log_src "${_log_src}")
if(NOT _log_src MATCHES "GALLEON-LOG-FIXES")
    message(FATAL_ERROR "log.cpp could not be patched (unexpected SDK version)")
endif()
file(WRITE ${_log} "${_log_src}")
endif()

# GALLEON-DISPATCH-FIX: SIGILL crash fix + diagnostics
# v1.0.254 crash: SIGILL at insn 0x00000000 in libmain.so during game data loading.
# Root cause: x86_resume calls dispatch::Find(r.target)(ctx, base) WITHOUT a null
# check. When guest address 0x17F710 is in X86Continuations but has no mapping in
# X86FuncMappings (no implementation in generated code, [functions] empty), Find
# returns nullptr, and nullptr(ctx, base) jumps to a zeroed address -> SIGILL.
# This happens on the galleon.bin/AnimProject.cfa load path after the file-permission grant.
# Fix: (1) null-check in x86_resume -> x86_trap with clear message;
#       (2) log indirect call targets in x86_icall for diagnostics.
# NOTE: both this file and the fetched SDK source use the same line endings on
# Windows (git core.autocrlf), so the [[ ]] patterns match the source directly.
set(_disp ${SDK}/runtime/cpu/dispatch.cpp)
file(READ ${_disp} _disp_src)
if(NOT _disp_src MATCHES "GALLEON-DISPATCH-FIX")
# Fix 1: null-check in x86_resume
string(REPLACE [[void x86_resume(X86Context& ctx, uint8_t* base, const X86Resume& r) {
    ctx.esp = r.esp;
    dispatch::Find(r.target)(ctx, base);
}]] [[void x86_resume(X86Context& ctx, uint8_t* base, const X86Resume& r) {
    ctx.esp = r.esp;
    if (X86Func* f = dispatch::Find(r.target)) { f(ctx, base); return; }
    LOGE("x86_resume: continuation 0x%08X has no recompiled function (ret=%08X)", r.target, kernel::R32(ctx.esp));  // GALLEON-DISPATCH-FIX
    x86_trap(ctx, kernel::R32(ctx.esp), "resume to unknown code");
}]] _disp_src "${_disp_src}")
# Fix 2: log indirect call targets in x86_icall
string(REPLACE [[    ctx.last_icall = target;
    if (target >= g_lo && target < g_hi && g_continuation[target - g_lo]) throw X86Resume{target, ctx.esp};]] [[    ctx.last_icall = target;
    { static std::atomic<int> _d{0}; if (_d.fetch_add(1, std::memory_order_relaxed) < 500) LOGR("icall: target=%08X", target); }  // GALLEON-DISPATCH-FIX
    if (target >= g_lo && target < g_hi && g_continuation[target - g_lo]) throw X86Resume{target, ctx.esp};]] _disp_src "${_disp_src}")
    if(NOT _disp_src MATCHES "GALLEON-DISPATCH-FIX")
        message(WARNING "GALLEON-DISPATCH-FIX: dispatch.cpp patch did not apply; the game.toml [functions] fix is the primary SIGILL fix")
    endif()
    file(WRITE ${_disp} "${_disp_src}")
endif()

# v1.0.10: recompiled-code fix (GALLEON-RECOMP-FIXES): sub_001B5870 keeps its out-pointer in ebp across the
# profile-save call chain, but ebp comes back clobbered (0x10), so the final `mov [ebp],eax` writes to guest 0x10
# and faults (crash-6/7/8, host 0x..00000010). Snapshot arg5 at entry and use the snapshot for both stores.
set(_g53 ${REPO}/generated/game/x86_recomp.53.cpp)
file(READ ${_g53} _g53_src)
if(NOT _g53_src MATCHES "GALLEON-RECOMP-FIXES")
string(REPLACE [[#include "x86_recomp_shared.h"]] [[#include "x86_recomp_shared.h"
#include "core/log.h"]] _g53_src "${_g53_src}")
string(REPLACE [[	// 001B587B mov ebp, [esp+0x120]
	{ uint32_t ea = (uint32_t)(ctx.esp + 0x120u); ctx.ebp = (uint32_t)(X86_MEM32(ea)); }]] [[	// 001B587B mov ebp, [esp+0x120]
	{ uint32_t ea = (uint32_t)(ctx.esp + 0x120u); ctx.ebp = (uint32_t)(X86_MEM32(ea)); }
	const uint32_t galleon_out5 = ctx.ebp;  // GALLEON-RECOMP-FIXES: arg5 snapshot; callees may clobber ebp
	LOGR("save: build out=%08X a1=%08X a4=%08X", galleon_out5, X86_MEM32((uint32_t)(ctx.esp + 0x110u)), X86_MEM32((uint32_t)(ctx.esp + 0x11Cu)));]] _g53_src "${_g53_src}")
string(REPLACE [[	// 001B588F mov dword ptr [ebp], 0x00
	{ uint32_t ea = (uint32_t)(ctx.ebp); X86_MEM32(ea) = (uint32_t)(0x0u); }]] [[	// 001B588F mov dword ptr [ebp], 0x00
	{ uint32_t ea = (uint32_t)(galleon_out5); X86_MEM32(ea) = (uint32_t)(0x0u); }]] _g53_src "${_g53_src}")
string(REPLACE [[	// 001B58ED mov [ebp], eax
	{ uint32_t ea = (uint32_t)(ctx.ebp); X86_MEM32(ea) = (uint32_t)(ctx.eax); }]] [[	// 001B58ED mov [ebp], eax
	{ uint32_t ea = (uint32_t)(galleon_out5); X86_MEM32(ea) = (uint32_t)(ctx.eax); }
	{ char galleon_name[24]; int galleon_i; for (galleon_i = 0; galleon_i < 23; galleon_i++) { galleon_name[galleon_i] = (char)X86_MEM8((uint32_t)(ctx.esp + 0x14u) + (uint32_t)galleon_i); if (!galleon_name[galleon_i]) break; } galleon_name[galleon_i] = 0; LOGR("save: obj=%08X -> out=%08X name=%s", ctx.eax, galleon_out5, galleon_name); }  // GALLEON-RECOMP-FIXES]] _g53_src "${_g53_src}")
if(NOT _g53_src MATCHES "GALLEON-RECOMP-FIXES")
    message(FATAL_ERROR "x86_recomp.53.cpp could not be patched (recompiler output changed?)")
endif()
file(WRITE ${_g53} "${_g53_src}")
endif()

# GALLEON-EBP-2: the same clobbered-ebp fault as above, at the third store of sub_001B5870. When the profile
# file object fails to load (its constructor sub_001B53B0 reports failure) the game deletes the object through its
# virtual destructor and then stores 0 through ebp (001B58FE); ebp is 0x10 by then and the store faults at guest
# 0x10 (galleon-crash.log: host address 0x100000010, ebp 00000010). Use the entry snapshot there too, and log what
# the failed load looked like (obj+4 = open file object, obj+8 = file size).
set(_g53b ${REPO}/generated/game/x86_recomp.53.cpp)
file(READ ${_g53b} _g53b_src)
if(NOT _g53b_src MATCHES "GALLEON-EBP-2")
if(NOT _g53b_src MATCHES "galleon_out5")
    message(FATAL_ERROR "x86_recomp.53.cpp lacks the GALLEON-RECOMP-FIXES snapshot; delete generated/ and rebuild")
endif()
string(REPLACE [[	// 001B58FE mov dword ptr [ebp], 0x00
	{ uint32_t ea = (uint32_t)(ctx.ebp); X86_MEM32(ea) = (uint32_t)(0x0u); }]] [[	LOGR("save: load FAILED obj=%08X file=%08X size=%u out=%08X ebp=%08X", ctx.eax, X86_MEM32((uint32_t)(ctx.eax + 4u)), X86_MEM32((uint32_t)(ctx.eax + 8u)), galleon_out5, ctx.ebp);  // GALLEON-EBP-2
	// 001B58FE mov dword ptr [ebp], 0x00
	{ uint32_t ea = (uint32_t)(galleon_out5); X86_MEM32(ea) = (uint32_t)(0x0u); }]] _g53b_src "${_g53b_src}")
if(NOT _g53b_src MATCHES "GALLEON-EBP-2")
    message(FATAL_ERROR "x86_recomp.53.cpp could not be patched at 001B58FE (recompiler output changed?)")
endif()
file(WRITE ${_g53b} "${_g53b_src}")
endif()

# v1.0.16: save-crash breadcrumbs (GALLEON-RECOMP-FIXES): the save-select's FATX path builds a MU context
# (manager at 0x1E6FC8, init sub_001D8870 -> sub_001DEA00) and later reads it via sub_001D72D0(-1); when the
# init failed and rolled back the manager to NULL the parse derefs garbage and the worker dies mid-save.
# Log the rollback, the init's OOM path and the context the parse gets.
set(_g58 ${REPO}/generated/game/x86_recomp.58.cpp)
file(READ ${_g58} _g58_src)
if(NOT _g58_src MATCHES "GALLEON-RECOMP-FIXES")
string(REPLACE [[#include "x86_recomp_shared.h"]] [[#include "x86_recomp_shared.h"
#include "core/log.h"]] _g58_src "${_g58_src}")
string(REPLACE [[	// 001D88F5 mov dword ptr [0x001E6FC8], 0x00
	{ uint32_t ea = (uint32_t)(0x1E6FC8u); X86_MEM32(ea) = (uint32_t)(0x0u); }]] [[	LOGR("mu: init ROLLED BACK r=%08X (manager cleared)", ctx.esi);  // GALLEON-RECOMP-FIXES
	// 001D88F5 mov dword ptr [0x001E6FC8], 0x00
	{ uint32_t ea = (uint32_t)(0x1E6FC8u); X86_MEM32(ea) = (uint32_t)(0x0u); }]] _g58_src "${_g58_src}")
if(NOT _g58_src MATCHES "GALLEON-RECOMP-FIXES")
    message(FATAL_ERROR "x86_recomp.58.cpp could not be patched (recompiler output changed?)")
endif()
file(WRITE ${_g58} "${_g58_src}")
endif()
set(_g59 ${REPO}/generated/game/x86_recomp.59.cpp)
file(READ ${_g59} _g59_src)
if(NOT _g59_src MATCHES "GALLEON-RECOMP-FIXES")
string(REPLACE [[#include "x86_recomp_shared.h"]] [[#include "x86_recomp_shared.h"
#include "core/log.h"]] _g59_src "${_g59_src}")
string(REPLACE [[	// 001DEA1F mov eax, 0x8007000E
	{ ctx.eax = (uint32_t)(0x8007000Eu); }]] [[	LOGR("mu: init alloc FAILED (E_OUTOFMEMORY)");  // GALLEON-RECOMP-FIXES
	// 001DEA1F mov eax, 0x8007000E
	{ ctx.eax = (uint32_t)(0x8007000Eu); }]] _g59_src "${_g59_src}")
string(REPLACE [[	// 001E25E2 mov ebp, eax
	{ ctx.ebp = (uint32_t)(ctx.eax); }]] [[	// 001E25E2 mov ebp, eax
	{ ctx.ebp = (uint32_t)(ctx.eax); }
	LOGR("mu: parse ctx=%08X mgr=%08X", ctx.ebp, X86_MEM32((uint32_t)(0x1E6FC8u)));  // GALLEON-RECOMP-FIXES]] _g59_src "${_g59_src}")
if(NOT _g59_src MATCHES "GALLEON-RECOMP-FIXES")
    message(FATAL_ERROR "x86_recomp.59.cpp could not be patched (recompiler output changed?)")
endif()
file(WRITE ${_g59} "${_g59_src}")
endif()

# v1.0.100: single crash guard — bail before [esi+0xC5C] write when esi is 0
# This is the only patch: prevents SIGSEGV at the crash site without any complex logic.
set(_cg_files "")
file(GLOB _cg_glob "${REPO}/generated/game/x86_recomp.*.cpp")
foreach(_cg_file ${_cg_glob})
    file(READ ${_cg_file} _cg_src)
    if(_cg_src MATCHES "X86_FUNC\(__imp__sub_00071730\)")
        set(_cg_files "${_cg_files};${_cg_file}")
    endif()
endforeach()
list(REMOVE_DUPLICATES _cg_files)
foreach(_cg ${_cg_files})
    file(READ ${_cg} _cg_src)
    if(NOT _cg_src MATCHES "GALLEON-CRASH-GUARD")
    string(REPLACE [[	{ uint32_t ea = (uint32_t)(ctx.esi + 0xC5Cu); X86_MEM32(ea) = (uint32_t)(ctx.eax); }]] [[
	// [GALLEON-CRASH-GUARD] bail if esi is 0 before [esi+0xC5C] write (SIGSEGV prevention)
	{if (ctx.esi == 0) { ctx.esp += 4; return; }}
	{ uint32_t ea = (uint32_t)(ctx.esi + 0xC5Cu); X86_MEM32(ea) = (uint32_t)(ctx.eax); }]] _cg_src "${_cg_src}")
    endif()
    if(NOT _cg_src MATCHES "GALLEON-CRASH-GUARD")
        message(FATAL_ERROR "crash guard could not be patched in ${_cg} (recompiler output changed?)")
    endif()
    file(WRITE ${_cg} "${_cg_src}")
endforeach()
# v1.0.140: boot to main menu — match 0x217F64u in generated code
file(GLOB _bm140_files "${REPO}/generated/game/x86_recomp.*.cpp")
foreach(_bm140 ${_bm140_files})
    file(READ ${_bm140} _bm140_src)
    if(_bm140_src MATCHES "0x217F64u" AND NOT _bm140_src MATCHES "GALLEON-BOOTMENU-140")
        string(REGEX REPLACE
            "(\{[^\n]*0x217F64u[^\n]*\})"
            "// [GALLEON-BOOTMENU-140] boot to main menu
	if (ctx.ebp > 0x10000u && ctx.ebp < 0x10000000u) {
		X86_MEM32(ctx.ebp + 0x15Cu) = (uint32_t)(0x0u);
		X86_MEM32(ctx.ebp + 0x168u) = (uint32_t)(0x217F64u);
		X86_MEM8(ctx.ebp + 0xC60u) = (uint8_t)(0x1u);
		X86_MEM32(ctx.ebp + 0x10u) = (uint32_t)(0x0u);
		X86_MEM32(ctx.ebp + 0x1Cu) = (uint32_t)(0x800u);
		X86_MEM32(0x238ED4u) = (uint32_t)(ctx.ebp);
	}
	\\1"
            _bm140_src "${_bm140_src}")
        file(WRITE ${_bm140} "${_bm140_src}")
    endif()
endforeach()

# v1.0.143: replace __imp__HalReturnToFirmware(...) call so relaunch never executes
file(GLOB _hr_files "${REPO}/generated/game/x86_recomp.*.cpp")
foreach(_hr ${_hr_files})
    file(READ ${_hr} _hr_src)
    if(_hr_src MATCHES "__imp__HalReturnToFirmware" AND NOT _hr_src MATCHES "GALLEON-NO-RELAUNCH-143")
        string(REGEX REPLACE
            "(__imp__HalReturnToFirmware[^;]*;)"
            "// [GALLEON-NO-RELAUNCH-143] skip HalReturnToFirmware(2)
	{
		uint32_t menu = X86_MEM32((uint32_t)(0x238ED4u));
		if (menu > 0x10000u && menu < 0x10000000u) {
			X86_MEM32(menu + 0x15Cu) = (uint32_t)(0x0u);
			X86_MEM32(menu + 0x168u) = (uint32_t)(0x217F64u);
			X86_MEM8(menu + 0xC60u) = (uint8_t)(0x1u);
			X86_MEM32(menu + 0x10u) = (uint32_t)(0x0u);
			X86_MEM32(menu + 0x1Cu) = (uint32_t)(0x800u);
		}
	}"
            _hr_src "${_hr_src}")
        file(WRITE ${_hr} "${_hr_src}")
    endif()
endforeach()

# v1.0.149: after XLaunchNewImage returns to 0x68ED0, set main-menu mode and return
file(GLOB _bm149_files "${REPO}/generated/game/x86_recomp.*.cpp")
foreach(_bm149 ${_bm149_files})
    file(READ ${_bm149} _bm149_src)
    if(_bm149_src MATCHES "0x68ED0" AND NOT _bm149_src MATCHES "GALLEON-BOOTMENU-149")
        string(REGEX REPLACE
            "(\{[^\n]*0x68ED0[^\n]*\})"
            "// [GALLEON-BOOTMENU-149] set main-menu mode after XLaunchNewImage returns
	{
		uint32_t menu = X86_MEM32((uint32_t)(0x238ED4u));
		if (menu > 0x10000u && menu < 0x10000000u) {
			X86_MEM32(menu + 0x15Cu) = (uint32_t)(0x0u);
			X86_MEM32(menu + 0x168u) = (uint32_t)(0x217F64u);
			X86_MEM8(menu + 0xC60u) = (uint8_t)(0x1u);
			X86_MEM32(menu + 0x10u) = (uint32_t)(0x0u);
			X86_MEM32(menu + 0x1Cu) = (uint32_t)(0x800u);
		}
	}
	ctx.esp += 4; return;
	\\1"
            _bm149_src "${_bm149_src}")
        file(WRITE ${_bm149} "${_bm149_src}")
    endif()
endforeach()

# v1.0.174: the save-slot crash (galleon-crash.log: SIGSEGV at guest 0xFFFFFFF4, edi=FFFFFFEF, x21=0x1C3EB4).
# The v1.0.152/v1.0.173 "edi guards" never applied: they searched for X86_FUNC(sub_...) and `ctx.edi + 5u`, but
# the recompiler writes X86_FUNC(__imp__sub_...) and `ctx.edi + 0x5u`, and a miss was silent. They were also aimed
# at the wrong thing: sub_001B5370 is `mov [ecx+0x4ac],-1; ret` (just the last indirect call) and edi=FFFFFFEF is
# not "invalid edi", it is the header address of a block that was freed as pointer 0xFFFFFFFF (edi = ptr - 16).
# sub_001C3EA8 is the heap's HeapFree(heap, flags, ptr) (stdcall, ret 0xC). Its body reads the block header
# (`test byte [edi+5],8` at 0x1C3F17) inside a __try/__finally, the console's way of surviving a bad pointer is the
# kernel turning the access violation into an exception. Natively that read is a plain SIGSEGV. The save flow gets
# there through sub_00068D10 -> sub_00067DE0, which frees [menu+0x168] (-1 here). Bad pointers now fail the call
# (eax = 0, like HeapFree returning FALSE) and say so in the log, instead of killing the process.
file(GLOB _hf_files "${REPO}/generated/game/x86_recomp.*.cpp")
set(_hf_found FALSE)
foreach(_hf ${_hf_files})
    file(READ ${_hf} _hf_src)
    if(_hf_src MATCHES "X86_FUNC\\(__imp__sub_001C3EA8\\) \\{")
        set(_hf_found TRUE)
        if(NOT _hf_src MATCHES "GALLEON-HEAPFREE-GUARD")
            if(NOT _hf_src MATCHES "core/log\\.h")
                string(REPLACE [=[#include "x86_recomp_shared.h"]=] [=[#include "x86_recomp_shared.h"
#include "core/log.h"]=] _hf_src "${_hf_src}")
            endif()
            string(REPLACE [=[X86_FUNC(__imp__sub_001C3EA8) {]=] [=[X86_FUNC(__imp__sub_001C3EA8) {
	// [GALLEON-HEAPFREE-GUARD] HeapFree(heap, flags, ptr): [esp]=ret, [esp+4]=heap, [esp+8]=flags, [esp+0xC]=ptr
	{
		uint32_t galleon_ptr = X86_MEM32((uint32_t)(ctx.esp + 0xCu));
		if (galleon_ptr != 0u && (galleon_ptr < 0x10000u || galleon_ptr >= 0xFFFFF000u)) {
			static unsigned galleon_hf_n = 0;
			if (galleon_hf_n++ < 32) LOGR("heap: free of invalid pointer %08X ignored (caller %08X)", galleon_ptr, X86_MEM32((uint32_t)(ctx.esp + 0x10u)));
			ctx.eax = 0u;
			ctx.esp += 16u;  // ret 0xC
			return;
		}
	}]=] _hf_src "${_hf_src}")
            if(NOT _hf_src MATCHES "GALLEON-HEAPFREE-GUARD")
                message(FATAL_ERROR "the HeapFree guard could not be patched in ${_hf} (recompiler output changed?)")
            endif()
            file(WRITE ${_hf} "${_hf_src}")
        endif()
    endif()
endforeach()
if(NOT _hf_found)
    message(FATAL_ERROR "sub_001C3EA8 (HeapFree) is not in the recompiled code: was it recompiled from a different default.xbe?")
endif()

# GALLEON-FOCUS-GUARD removed: it skipped sub_0007C4B0 when the GUI object had no current page. With the first and
# last 64 KB of the guest space readable (GALLEON-LOWMEM in native/main.cpp) the original code runs as on the console,
# and the skip only left the screen state half updated. A tree that already carries the guard is restored here.
file(GLOB _fgu_files "${REPO}/generated/game/x86_recomp.*.cpp")
foreach(_fgu ${_fgu_files})
    file(READ ${_fgu} _fgu_src)
    if(_fgu_src MATCHES "GALLEON-FOCUS-GUARD")
        string(REPLACE [=[X86_FUNC(__imp__sub_0007C4B0) {
	// [GALLEON-FOCUS-GUARD] sub_0007C4B0(obj, int, float): [esp]=ret, [esp+4]=obj
	{
		uint32_t galleon_obj = X86_MEM32((uint32_t)(ctx.esp + 4u));
		if (galleon_obj >= 0x10000u && galleon_obj < 0xFFFFF000u && X86_MEM32((uint32_t)(galleon_obj + 0x48u)) == 0u) {
			static unsigned galleon_fg_n = 0;
			if (galleon_fg_n++ < 16) LOGR("gui: sub_0007C4B0 skipped, object %08X has no current page (caller %08X)", galleon_obj, X86_MEM32(ctx.esp));
			ctx.eax = 0u;
			ctx.esp += 16u;  // ret 0xC
			return;
		}
	}]=] [=[X86_FUNC(__imp__sub_0007C4B0) {]=] _fgu_src "${_fgu_src}")
        if(_fgu_src MATCHES "GALLEON-FOCUS-GUARD")
            message(FATAL_ERROR "could not remove the focus guard from ${_fgu}; delete generated/ and rebuild")
        endif()
        file(WRITE ${_fgu} "${_fgu_src}")
    endif()
endforeach()

# GALLEON-TRACE (diagnostic, remove when the load-game problem is solved): after a saved game is read the screen stays
# black and no level file is ever opened. To see where the load path stops, every recompiled function logs
# "trace: <address>" on entry while tracing is on. Tracing starts when a .GDG file is read (load) or when Akbah.GCG is
# opened (new game), restarts its counter each time and stops after 8000 entries.
set(_ft ${SDK}/runtime/kernel/files.cpp)
file(READ ${_ft} _ft_src)
if(NOT _ft_src MATCHES "GALLEON-TRACE")
string(REPLACE [[namespace fs = std::filesystem;]] [[namespace fs = std::filesystem;
#include <atomic>
extern std::atomic<int> g_galleon_trace;    // GALLEON-TRACE
extern std::atomic<int> g_galleon_trace_n;]] _ft_src "${_ft_src}")
string(REPLACE [[    LOGR("files: open %s disp %u root %08x => %s", name.c_str(), disposition, root, host.c_str());]] [[    {   // GALLEON-TRACE: a new game starts by opening Akbah.GCG
        std::string lo_ = name;
        for (auto& c_ : lo_) c_ = (char)std::tolower((unsigned char)c_);
        if (lo_.find("akbah.gcg") != std::string::npos && !lo_.empty() && lo_[0] == 'd') { g_galleon_trace_n.store(0); g_galleon_trace.store(1); }
    }
    LOGR("files: open %s disp %u root %08x => %s", name.c_str(), disposition, root, host.c_str());]] _ft_src "${_ft_src}")
string(REPLACE [[    if (write) LOGR("files: write %s %u bytes at %u => %08x", f->xbox.c_str(), n, (uint32_t)pos, n < len ? 0xC000007Fu : 0u);]] [[    if (!write && f->xbox.find(".GDG") != std::string::npos) { g_galleon_trace_n.store(0); g_galleon_trace.store(1); }  // GALLEON-TRACE: a saved game is being read
    if (write) LOGR("files: write %s %u bytes at %u => %08x", f->xbox.c_str(), n, (uint32_t)pos, n < len ? 0xC000007Fu : 0u);]] _ft_src "${_ft_src}")
if(NOT _ft_src MATCHES "g_galleon_trace_n.store")
    message(FATAL_ERROR "the SDK's files.cpp could not be patched for GALLEON-TRACE (unexpected SDK version)")
endif()
file(WRITE ${_ft} "${_ft_src}")
endif()

file(GLOB _tr_files "${REPO}/generated/game/x86_recomp.*.cpp")
foreach(_tr ${_tr_files})
    file(READ ${_tr} _tr_src)
    if(NOT _tr_src MATCHES "GALLEON_TRACE")
        string(REGEX REPLACE "X86_FUNC\\(__imp__sub_([0-9A-Fa-f]+)\\) \\{" "X86_FUNC(__imp__sub_\\1) {\n\tGALLEON_TRACE(0x\\1);" _tr_src "${_tr_src}")
        set(_tr_head [=[#include <atomic>
#include "core/log.h"
extern std::atomic<int> g_galleon_trace;
extern std::atomic<int> g_galleon_trace_n;
#define GALLEON_TRACE(a) do { if (g_galleon_trace.load(std::memory_order_relaxed)) { int n_ = g_galleon_trace_n.fetch_add(1, std::memory_order_relaxed); if (n_ < 8000) LOGR("trace: %08X", (unsigned)(a)); } } while (0)
]=])
        file(WRITE ${_tr} "${_tr_head}${_tr_src}")
    endif()
endforeach()

# v1.0.109: save-select — write selected slot to marker before relaunch
# sub_00067B70 calls sub_00068F00(1) which relaunches; carry the chosen slot (ebx) into [0x223688]
set(_ss_files "")
file(GLOB _ss_glob "${REPO}/generated/game/x86_recomp.*.cpp")
foreach(_ss_file ${_ss_glob})
    file(READ ${_ss_file} _ss_src)
    if(_ss_src MATCHES "X86_FUNC\\(sub_00068F00\\)")
        set(_ss_files "${_ss_files};${_ss_file}")
    endif()
endforeach()
list(REMOVE_DUPLICATES _ss_files)
foreach(_ss ${_ss_files})
    file(READ ${_ss} _ss_src)
    if(NOT _ss_src MATCHES "GALLEON-SAVESELECT-FIXES-068D10-109")
    string(REPLACE [[X86_FUNC(sub_00068F00)]] [[X86_FUNC(sub_00068F00)
	// v1.0.137: save-select — prevent relaunch, set main-menu mode directly
	{ uint32_t ea = (uint32_t)(0x223688u); X86_MEM32(ea) = (uint32_t)(ctx.ebx); }
	{
		uint32_t menu = X86_MEM32((uint32_t)(0x238ED4u));
		if (menu == 0u && ctx.esi > 0x10000u && ctx.esi < 0x10000000u) menu = ctx.esi;
		if (menu > 0x10000u && menu < 0x10000000u) {
			X86_MEM32(menu + 0x15Cu) = (uint32_t)(ctx.ebx);
			X86_MEM32(menu + 0x168u) = (uint32_t)(0x217F64u);
			X86_MEM8(menu + 0xC60u) = (uint8_t)(0x1u);
			X86_MEM32(menu + 0x10u) = (uint32_t)(0x0u);
			X86_MEM32(menu + 0x1Cu) = (uint32_t)(0x800u);
		}
	}
	ctx.esp += 4; return;]] _ss_src "${_ss_src}")
    endif()
    if(NOT _ss_src MATCHES "GALLEON-SAVESELECT-FIXES-068D10-109")
        message(FATAL_ERROR "save-select marker write could not be patched in ${_ss} (recompiler output changed?)")
    endif()
    file(WRITE ${_ss} "${_ss_src}")
endforeach()


# the recompiled code and the xbe it came from

set(XBE_GENERATED ${REPO}/generated/game CACHE PATH "the recompiled code of default.xbe")
set(XBE_IMAGE ${REPO}/assets/default.xbe CACHE FILEPATH "the xbe it was recompiled from")
set(GEN ${XBE_GENERATED})
set(XBE ${XBE_IMAGE})
if(NOT EXISTS ${GEN}/x86_func_mapping.cpp OR NOT EXISTS ${XBE})
    message(FATAL_ERROR "No recompiled code: put the game in assets/ or iso/ and run build.bat, it writes generated/game")
endif()
file(STRINGS ${REPO}/config/game.toml GAME_PARTITIONS REGEX "^partitions *=")
string(REGEX MATCH "[0-9]+" GAME_PARTITIONS "${GAME_PARTITIONS}")
math(EXPR last "${GAME_PARTITIONS} - 1")
set(GEN_SOURCES ${GEN}/x86_func_mapping.cpp)
foreach(i RANGE ${last})
    list(APPEND GEN_SOURCES ${GEN}/x86_recomp.${i}.cpp)
endforeach()
file(SHA1 ${XBE} xbe_sha1)
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/image_sha1.cpp CONTENT "extern const char kImageSha1[] = \"${xbe_sha1}\";\n")
# the build's version for the log: the commit when the project is in git, else unknown
set(BUILD_COMMIT "unknown")
find_package(Git QUIET)
if(GIT_EXECUTABLE)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD WORKING_DIRECTORY ${REPO}
                    OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE failed)
    if(NOT failed AND head)
        set(BUILD_COMMIT ${head})
    endif()
endif()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/build_info.h CONTENT "#define GALLEON_COMMIT \"${BUILD_COMMIT}\"\n")

# dependencies: SDL3 from the checkout Gradle makes (its Java side goes into the APK), the rest fetched
set(SDL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL)
if(NOT EXISTS ${SDL_DIR}/CMakeLists.txt)
    message(FATAL_ERROR "SDL3 is missing from ${SDL_DIR}: the Gradle build clones it")
endif()
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
add_subdirectory(${SDL_DIR} ${CMAKE_CURRENT_BINARY_DIR}/SDL EXCLUDE_FROM_ALL)

set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL ON CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glslang GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git GIT_TAG 16.0.0 GIT_SHALLOW TRUE)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(glslang tomlplusplus imgui)

# the SDK's runtime but its Windows parts, and those the game replaces (src/sound, src/d3d)
file(GLOB RUNTIME_SOURCES ${SDK}/runtime/*/*.cpp)
list(FILTER RUNTIME_SOURCES EXCLUDE REGEX
     "/runtime/app/|/core/input\\.cpp$|/gpu/(d3d12|render_thread|shaders)\\.cpp$|/audio/xaudio2\\.cpp$|/xdk/(dsound|d3d8)\\.cpp$")
# the host's game-side sources: its sound and Direct3D 8 reimplementations, the settings panel and the port's options
file(GLOB GAME_HOST_SOURCES CONFIGURE_DEPENDS ${GAME}/*/*.cpp)
file(GLOB ANDROID_SOURCES CONFIGURE_DEPENDS ${NATIVE}/*.cpp)
set(IMGUI_SOURCES ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)

add_library(main SHARED ${RUNTIME_SOURCES} ${GAME_HOST_SOURCES} ${ANDROID_SOURCES} ${GEN_SOURCES} ${IMGUI_SOURCES}
            ${CMAKE_CURRENT_BINARY_DIR}/image_sha1.cpp)
# compat/ for the SDK's x86 header, the SDK harness's for the Winsock and DXGI names its portable runtime uses
target_include_directories(main PRIVATE ${NATIVE}/compat ${SDK}/harness/compat ${NATIVE} ${GAME} ${SDK}/runtime ${GEN}
                           ${CMAKE_CURRENT_BINARY_DIR} ${glslang_SOURCE_DIR})
target_include_directories(main SYSTEM PRIVATE ${imgui_SOURCE_DIR})
# x86 chars are signed, as the game's code and the runtime were written for
target_compile_options(main PRIVATE -fno-strict-aliasing -fsigned-char)
set(HOST_SOURCES ${RUNTIME_SOURCES} ${GAME_HOST_SOURCES} ${ANDROID_SOURCES})
set_source_files_properties(${HOST_SOURCES} PROPERTIES COMPILE_OPTIONS "-include;${NATIVE}/compat/crt.h")
set_source_files_properties(${GEN_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-O2;-w;-fno-strict-aliasing;-fsigned-char")
set_source_files_properties(${NATIVE}/vk_shader.cpp PROPERTIES COMPILE_DEFINITIONS ENABLE_HLSL)
target_link_libraries(main PRIVATE SDL3::SDL3 tomlplusplus::tomlplusplus glslang glslang-default-resource-limits
                      vulkan android log dl)
# 16 KB pages, as Android 15 devices may have
target_link_options(main PRIVATE -Wl,-z,max-page-size=16384)
