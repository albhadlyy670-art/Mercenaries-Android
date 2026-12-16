#include "discimport.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef __ANDROID__
#include <android/log.h>
#define IMP_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "CB2", __VA_ARGS__)
#define IMP_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "CB2", __VA_ARGS__)
#else
#define IMP_LOGI(...) ((void)0)
#define IMP_LOGE(...) ((void)0)
#endif

namespace fs = std::filesystem;

namespace cb2import {
namespace {

std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string extensionOf(const std::string& path) { return upper(fs::path(path).extension().string()); }

std::string formatBytes(uint64_t b) {
    char buf[48];
    if (b >= (1ull << 20)) std::snprintf(buf, sizeof buf, "%.1f MB", double(b) / 1048576.0);
    else if (b >= 1024ull) std::snprintf(buf, sizeof buf, "%.1f KB", double(b) / 1024.0);
    else std::snprintf(buf, sizeof buf, "%llu bytes", (unsigned long long)b);
    return buf;
}

std::string unsupportedHintByExt(const std::string& nameOrPath) {
    const std::string e = extensionOf(nameOrPath);
    if (e == ".CHD") return "CHD compressed images are not supported directly. Convert it to a .bin/.cue or .iso image first.";
    if (e == ".ECM") return "ECM compressed images (.ecm / .bin.ecm) are not supported directly. Decompress it to a .bin file first (for example with unecm / ZArchiver).";
    if (e == ".PBP") return "PSP EBOOT.PBP images are not supported directly. Convert or extract it to a .bin/.iso image first.";
    if (e == ".7Z") return "7-Zip (.7z) archives must be extracted first (for example with ZArchiver), then pick the .bin or .iso file inside.";
    if (e == ".RAR") return "RAR (.rar) archives must be extracted first (for example with ZArchiver or RAR), then pick the .bin or .iso file inside.";
    if (e == ".ZIP") return "ZIP archives must be unpacked before passing them to the raw disc reader.";
    if (e == ".GZ") return "Gzip (.gz) archives must be extracted first, then pick the .bin or .iso file inside.";
    if (e == ".CCD" || e == ".MDS" || e == ".SUB") return "A " + e + " file only describes the disc or subchannel data. Pick the large .img, .mdf or .bin file next to it.";
    if (e == ".CUE") return "A .cue file only lists the tracks. Pick the matching .bin file (or pick the folder containing both).";
    return {};
}

std::string unsupportedHintByMagic(const uint8_t* h, size_t n) {
    if (n >= 4 && h[0] == 'P' && h[1] == 'K' && (h[2] == 3 || h[2] == 5 || h[2] == 7)) return "this file is a ZIP archive, not a raw disc image.";
    if (n >= 6 && h[0] == 0x37 && h[1] == 0x7A && h[2] == 0xBC && h[3] == 0xAF && h[4] == 0x27 && h[5] == 0x1C)
        return "this file is a 7-Zip (.7z) archive. Extract it first and pick the .bin or .iso file inside.";
    if (n >= 4 && std::memcmp(h, "Rar!", 4) == 0)
        return "this file is a RAR (.rar) archive. Extract it first and pick the .bin or .iso file inside.";
    if (n >= 2 && h[0] == 0x1F && h[1] == 0x8B)
        return "this file is a gzip (.gz) archive. Extract it first and pick the .bin or .iso file inside.";
    if (n >= 8 && std::memcmp(h, "MComprHD", 8) == 0)
        return "this file is a CHD compressed disc image. Convert it to a .bin or .iso image first.";
    if (n >= 4 && h[0] == 'E' && h[1] == 'C' && h[2] == 'M' && h[3] == 0)
        return "this file is an ECM compressed disc image (.bin.ecm). Decompress it to a .bin file first.";
    if (n >= 4 && h[0] == 0 && h[1] == 'P' && h[2] == 'B' && h[3] == 'P')
        return "this file is a PSP PBP image (EBOOT.PBP). Convert it to a .bin or .iso image first.";
    if (n >= 5 && (std::memcmp(h, "FILE ", 5) == 0 || std::memcmp(h, "file ", 5) == 0))
        return "this file is a .cue sheet. Pick the matching .bin file (or pick the folder containing both).";
    if (n >= 7 && std::memcmp(h, "MEDIA D", 7) == 0)
        return "this file is an .mds descriptor. Pick the matching .mdf file next to it.";
    if (n >= 9 && std::memcmp(h, "[CloneCD]", 9) == 0)
        return "this file is a .ccd descriptor. Pick the matching .img file next to it.";
    return {};
}

std::string hexPrefix(const uint8_t* h, size_t n) {
    char buf[64] = {};
    size_t out = 0;
    for (size_t i = 0; i < std::min<size_t>(n, 8); ++i) {
        out += size_t(std::snprintf(buf + out, sizeof buf - out, "%s%02X", i ? " " : "", h[i]));
    }
    return buf;
}

#ifndef _WIN32
bool isFallbackErrno(int e) {
    return e == ESPIPE || e == EINVAL || e == ENOSYS || e == EOPNOTSUPP || e == EIO || e == EACCES || e == ENXIO || e == EBADF;
}
#endif

// A disc image backed either by an std::ifstream (path) or an already-open POSIX file descriptor (read via pread, never re-opening /proc/self/fd/N).
class Image {
public:
    uint64_t size = 0;
    uint32_t stride = 2048, offset = 0;
    uint32_t baseLba = 0, pvdLba = 16;
    int lastErrno = 0;
    bool ioError = false;
    bool fromFd = false;

    bool openPath(const std::string& path, std::string& error) {
        fromFd = false;
        errno = 0;
        in.open(fs::u8path(path), std::ios::binary);
        if (!in) {
            lastErrno = errno;
            error = "cannot open the disc file (" + std::string(lastErrno ? std::strerror(lastErrno) : "open failed") + ")";
            return false;
        }
        in.seekg(0, std::ios::end);
        const std::streamoff endPos = in.tellg();
        if (!in || endPos <= 0) {
            error = "the disc file is empty or cannot be read";
            return false;
        }
        size = uint64_t(endPos);
        return probeLayout(path, error);
    }

    bool openFd(int rawFd, const std::string& displayName, std::string& error, bool& needFallback) {
#ifdef _WIN32
        (void)rawFd; (void)displayName; (void)needFallback;
        error = "file descriptor import is not supported on Windows";
        return false;
#else
        fromFd = true;
        fd = rawFd;
        if (fd < 0) {
            needFallback = true;
            error = "invalid file descriptor";
            return false;
        }
        struct stat st{};
        if (fstat(fd, &st) != 0) {
            lastErrno = errno;
            needFallback = isFallbackErrno(lastErrno);
            error = "cannot inspect the disc file (" + std::string(std::strerror(lastErrno)) + ")";
            return false;
        }
        if (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode) || S_ISCHR(st.st_mode)) {
            needFallback = true;
            error = "the selected file is a stream rather than a seekable file";
            return false;
        }
        if (st.st_size > 0) {
            size = uint64_t(st.st_size);
        } else {
            const off_t endPos = lseek(fd, 0, SEEK_END);
            if (endPos <= 0) {
                lastErrno = errno;
                needFallback = true;
                error = "the selected file size could not be read directly";
                return false;
            }
            lseek(fd, 0, SEEK_SET);
            size = uint64_t(endPos);
        }
        // Quick probe of byte 0 via pread so non-seekable / proxy descriptors trigger the copy fallback right away.
        uint8_t first[16] = {};
        if (!readAt(0, first, std::min<uint64_t>(size, sizeof first))) {
            if (ioError && isFallbackErrno(lastErrno)) {
                needFallback = true;
                error = "cannot read the file directly (" + std::string(std::strerror(lastErrno)) + ")";
                return false;
            }
        }
        const bool ok = probeLayout(displayName, error);
        if (!ok && ioError && isFallbackErrno(lastErrno)) needFallback = true;
        return ok;
#endif
    }

    bool sector(uint32_t lba, uint8_t* out2048) {
        return readAt(uint64_t(stride) * (uint64_t(baseLba) + lba) + offset, out2048, 2048);
    }

    bool readSectors(uint32_t lba, uint32_t count, std::vector<uint8_t>& rawBuf, uint8_t* out) {
        if (count == 0) return true;
        if (stride == 2048 && offset == 0) {
            return readAt(uint64_t(2048) * (uint64_t(baseLba) + lba), out, size_t(count) * 2048);
        }
        const size_t rawBytes = size_t(count) * stride;
        if (rawBuf.size() < rawBytes) rawBuf.resize(rawBytes);
        if (!readAt(uint64_t(stride) * (uint64_t(baseLba) + lba), rawBuf.data(), rawBytes)) return false;
        for (uint32_t i = 0; i < count; ++i) {
            std::memcpy(out + size_t(i) * 2048, rawBuf.data() + size_t(i) * stride + offset, 2048);
        }
        return true;
    }

    bool readAt(uint64_t pos, uint8_t* out, size_t n) {
        if (n == 0) return true;
        if (n > size || pos > size - n) return false;
#ifndef _WIN32
        if (fromFd) {
            if (pos > uint64_t(std::numeric_limits<off_t>::max())) return false;
            size_t got = 0;
            while (got < n) {
                const ssize_t r = pread(fd, out + got, n - got, off_t(pos + got));
                if (r > 0) {
                    got += size_t(r);
                } else if (r == 0) {
                    return false;
                } else if (errno == EINTR) {
                    continue;
                } else {
                    lastErrno = errno;
                    ioError = true;
                    return false;
                }
            }
            return true;
        }
#endif
        errno = 0;
        in.clear();
        in.seekg(std::streamoff(pos));
        in.read(reinterpret_cast<char*>(out), std::streamsize(n));
        if (!in) {
            if (!in.eof() && errno != 0) { lastErrno = errno; ioError = true; }
            return false;
        }
        return true;
    }

private:
    bool probeLayout(const std::string& label, std::string& error) {
        struct Layout { uint32_t stride, offset; };
        static const Layout layouts[] = {
            {2048, 0},
            {2352, 24},
            {2352, 16},
            {2336, 8},
            {2336, 0},
            {2448, 24},
            {2448, 16},
            {2324, 0},
            {2056, 8},
        };
        static const uint32_t pregaps[] = {0, 150};
        for (const uint32_t pregap : pregaps) {
            for (const Layout& l : layouts) {
                for (uint32_t vd = 16; vd < 32; ++vd) {
                    uint8_t head[8] = {};
                    const uint64_t pos = uint64_t(l.stride) * (uint64_t(pregap) + vd) + l.offset;
                    if (!readAt(pos, head, 7)) {
                        if (ioError) break;
                        break;
                    }
                    if (std::memcmp(head + 1, "CD001", 5) == 0) {
                        if (head[0] == 1 && head[6] == 1) {
                            stride = l.stride;
                            offset = l.offset;
                            baseLba = pregap;
                            pvdLba = vd;
                            IMP_LOGI("disc layout: size=%llu stride=%u offset=%u pregap=%u pvd=%u (%s)",
                                     (unsigned long long)size, stride, offset, baseLba, pvdLba, label.c_str());
                            return true;
                        }
                        if (head[0] == 255) break;   // volume descriptor set terminator
                    } else if (vd == 16) {
                        break;   // sector 16 isn't an ISO9660 descriptor at this layout
                    }
                }
                if (ioError) break;
            }
            if (ioError) break;
        }

        if (ioError && lastErrno != 0) {
            error = "failed to read the disc image (" + std::string(std::strerror(lastErrno)) + ")";
            return false;
        }
        uint8_t first[16] = {};
        const size_t got = size_t(std::min<uint64_t>(size, sizeof first));
        const bool haveFirst = got > 0 && readAt(0, first, got);
        if (haveFirst) {
            const std::string magicHint = unsupportedHintByMagic(first, got);
            if (!magicHint.empty()) { error = magicHint; return false; }
        }
        const std::string extHint = unsupportedHintByExt(label);
        if (!extHint.empty()) { error = extHint; return false; }
        if (size < 2048ull * 20) {
            error = "this file is too small to be a PlayStation disc image (" + formatBytes(size) + ").";
            return false;
        }
        error = "this does not look like a PlayStation ISO9660 disc image (.bin, .iso, .img or .mdf). Size: " + formatBytes(size) +
                (haveFirst ? ", header: " + hexPrefix(first, got) : "") +
                ". If it is compressed (.chd, .ecm, .pbp, .7z, .rar) convert or extract it first.";
        return false;
    }

    std::ifstream in;
    int fd = -1;
};

uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

struct Entry {
    std::string name;   // without ";1"
    bool dir = false;
    uint32_t lba = 0, size = 0;
};

bool readDirectory(Image& img, uint32_t lba, uint32_t size, std::vector<Entry>& out) {
    if (size == 0 || size > 4u << 20) return false;
    std::vector<uint8_t> data(size_t((size + 2047) / 2048) * 2048);
    for (size_t s = 0; s < data.size() / 2048; ++s)
        if (!img.sector(lba + uint32_t(s), data.data() + s * 2048)) return false;
    size_t pos = 0;
    while (pos < size) {
        const uint8_t len = data[pos];
        if (len == 0) { pos = (pos / 2048 + 1) * 2048; continue; }   // records never cross a sector; zero padding
        if (pos + len > data.size() || len < 34) return false;
        const uint8_t nameLen = data[pos + 32];
        if (33u + nameLen > len) return false;
        Entry e;
        e.lba = le32(&data[pos + 2]);
        e.size = le32(&data[pos + 10]);
        e.dir = (data[pos + 25] & 2) != 0;
        if (!(nameLen == 1 && data[pos + 33] <= 1)) {   // skip "." and ".."
            e.name.assign(reinterpret_cast<const char*>(&data[pos + 33]), nameLen);
            const size_t semi = e.name.find(';');
            if (semi != std::string::npos) e.name.resize(semi);
            if (!e.name.empty() && e.name.back() == '.') e.name.pop_back();
            out.push_back(std::move(e));
        }
        pos += len;
    }
    return true;
}

bool safeName(const std::string& n) {
    if (n.empty() || n == "." || n == "..") return false;
    for (char c : n) if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || static_cast<unsigned char>(c) < 32) return false;
    return true;
}

struct Item {
    std::string rel;   // path below the output folder
    uint32_t lba = 0, size = 0;
    bool isExe = false;
};

// The data track of a .cue sheet: the first FILE entry (with case-insensitive sibling lookup on POSIX).
bool cueDataFile(const std::string& cue, std::string& file, std::string& error) {
    std::ifstream in(fs::u8path(cue));
    if (!in) { error = "the .cue file cannot be opened"; return false; }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t f = upper(line).find("FILE");
        if (f == std::string::npos || line.find_first_not_of(" \t") != f) continue;
        if (f + 4 < line.size() && line[f + 4] != ' ' && line[f + 4] != '\t') continue;
        std::string rest = line.substr(f + 4);
        const size_t q1 = rest.find('"');
        std::string name;
        if (q1 != std::string::npos) {
            const size_t q2 = rest.find('"', q1 + 1);
            if (q2 == std::string::npos) continue;
            name = rest.substr(q1 + 1, q2 - q1 - 1);
        } else {
            std::istringstream ss(rest);
            ss >> name;
        }
        if (name.empty()) continue;
        // Strip Windows directory prefix if a .cue saved on Windows references a path.
        for (char& c : name) if (c == '\\') c = '/';
        const fs::path cueDir = fs::u8path(cue).parent_path();
        fs::path p = fs::u8path(name);
        if (p.is_relative()) p = cueDir / p;
        std::error_code ec;
        if (!fs::exists(p, ec)) {
            const std::string base = fs::u8path(name).filename().u8string();
            const fs::path sibling = cueDir / fs::u8path(base);
            if (fs::exists(sibling, ec)) {
                p = sibling;
            } else if (!cueDir.empty() && fs::is_directory(cueDir, ec)) {
                const std::string want = upper(base);
                for (const auto& e : fs::directory_iterator(cueDir, ec)) {
                    if (e.is_regular_file(ec) && upper(e.path().filename().u8string()) == want) { p = e.path(); break; }
                }
            }
        }
        file = p.u8string();
        return true;
    }
    error = "the .cue file does not name a disc file";
    return false;
}

std::string stripTrailingSlashes(std::string s) {
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\')) s.pop_back();
    return s;
}

std::string readBootLine(Image& img, const std::vector<Entry>& root) {
    for (const Entry& e : root) {
        if (e.dir || upper(e.name) != "SYSTEM.CNF" || e.size == 0 || e.size > 4096) continue;
        uint8_t sec[2048] = {};
        if (!img.sector(e.lba, sec)) return {};
        std::string text(reinterpret_cast<const char*>(sec), std::min<uint32_t>(e.size, 2048));
        std::istringstream ss(text);
        std::string line;
        while (std::getline(ss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (upper(line).find("BOOT") != std::string::npos) return line;
        }
    }
    return {};
}

Result importFromImage(Image& img, const std::string& outDirNtsc, const Progress& progress, const std::string& outDirPal, const cb2game::Profile* expect) {
    Result r;
    auto markFallbackIfIo = [&] {
#ifndef _WIN32
        if (img.fromFd && img.ioError && isFallbackErrno(img.lastErrno)) r.needCopyFallback = true;
#endif
    };

    uint8_t pvd[2048];
    if (!img.sector(img.pvdLba, pvd)) {
        markFallbackIfIo();
        r.error = "the disc image is damaged (cannot read the volume descriptor)";
        return r;
    }
    std::vector<Entry> root;
    if (!readDirectory(img, le32(pvd + 156 + 2), le32(pvd + 156 + 10), root)) {
        markFallbackIfIo();
        r.error = "the disc image is damaged (cannot read its root directory)";
        return r;
    }

    // what the game needs: the executable, its config and the level files in S0..S3
    std::vector<Item> items;
    bool haveNtscExe = false, havePalExe = false, haveJpExe = false;
    Entry ntscEntry{}, palEntry{};
    for (const Entry& e : root) {
        const std::string n = upper(e.name);
        if (!e.dir && (n == "SCUS_941.54" || n == "SCES_009.67" || n == "SYSTEM.CNF") && safeName(n)) {
            const bool isExe = (n == "SCUS_941.54" || n == "SCES_009.67");
            items.push_back({n, e.lba, e.size, isExe});
            if (n == "SCUS_941.54") { haveNtscExe = true; ntscEntry = e; }
            if (n == "SCES_009.67") { havePalExe = true; palEntry = e; }
        } else if (!e.dir && n == "SCPS_100.47") {
            haveJpExe = true;
        } else if (e.dir && (n == "S0" || n == "S1" || n == "S2" || n == "S3")) {
            std::vector<Entry> kids;
            if (!readDirectory(img, e.lba, e.size, kids)) {
                markFallbackIfIo();
                r.error = "the disc image is damaged (cannot read folder " + n + ")";
                return r;
            }
            for (const Entry& k : kids)
                if (!k.dir && safeName(k.name)) items.push_back({n + "\\" + upper(k.name), k.lba, k.size, false});
        }
    }
    if (!haveNtscExe && !havePalExe) {
        std::string found;
        const size_t shown = std::min<size_t>(root.size(), 12);
        for (size_t i = 0; i < shown; ++i) {
            if (i) found += ", ";
            found += root[i].name;
            if (root[i].dir) found += "/";
        }
        if (root.size() > shown) found += ", ...";
        const std::string boot = readBootLine(img, root);
        if (haveJpExe) {
            r.error = "this is the Japanese release (SCPS-10047), which is not supported yet. Only American (NTSC-U, SCUS-94154) and European (PAL, SCES-00967) discs are supported.";
        } else {
            r.error = "this is not Crash Bandicoot 2 (NTSC-U SCUS-94154 or PAL SCES-00967): neither SCUS_941.54 nor SCES_009.67 is in the disc root.";
            if (!boot.empty()) r.error += " SYSTEM.CNF says: " + boot + ".";
            if (!found.empty()) r.error += " Found: " + found + ".";
        }
        return r;
    }
    // If a disc somehow held both executables, respect `expect` when given, otherwise prefer PAL.
    bool usePal = havePalExe;
    if (haveNtscExe && havePalExe && expect == &cb2game::ntsc()) usePal = false;
    r.profile = usePal ? &cb2game::pal() : &cb2game::ntsc();
    if (expect && r.profile != expect) {
        r.error = std::string("this disc is the ") + (usePal ? "EUROPEAN (PAL)" : "AMERICAN (NTSC-U)") + " release, but you chose the " +
                  (expect == &cb2game::pal() ? "EUROPEAN (PAL)" : "AMERICAN (NTSC-U)") +
                  " one. Switch Release to Detect (or the matching release), or pick the other disc image.";
        return r;
    }

    // Verify the executable starts with "PS-X EXE" before copying hundreds of megabytes.
    const Entry& exeEntry = usePal ? palEntry : ntscEntry;
    uint8_t exeHead[2048] = {};
    if (exeEntry.size < 0x800 || !img.sector(exeEntry.lba, exeHead)) {
        markFallbackIfIo();
        r.error = "cannot read the game executable (" + std::string(r.profile->exeName) + ") from the disc image.";
        return r;
    }
    if (std::memcmp(exeHead, "PS-X EXE", 8) != 0) {
        r.error = "the game executable (" + std::string(r.profile->exeName) + ") on this disc is corrupted or in an unsupported sector format (header: " + hexPrefix(exeHead, 8) + ").";
        return r;
    }

    // Drop the non-selected executable if a custom disc ever carried both, and write the executable last.
    const std::string wantExe = r.profile->exeName;
    items.erase(std::remove_if(items.begin(), items.end(), [&](const Item& it) { return it.isExe && it.rel != wantExe; }), items.end());
    std::stable_partition(items.begin(), items.end(), [](const Item& it) { return !it.isExe; });

    const std::string outDir = stripTrailingSlashes((usePal && !outDirPal.empty()) ? outDirPal : outDirNtsc);
    r.folder = outDir;
    int levelFiles = 0;
    uint64_t total = 0;
    for (const Item& it : items) { total += it.size; if (it.rel.size() > 3 && it.rel[2] == '\\') ++levelFiles; }
    if (levelFiles < 8) { r.error = "this disc does not contain the level files (S0..S3); is it the right game?"; return r; }

    // Stage into a sibling folder so a failed import never wipes a working install or leaves a partial release.
    std::error_code ec;
    const fs::path out = fs::u8path(outDir);
    const fs::path parent = out.parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);
    fs::path staging = out;
    staging += ".importing";
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    if (ec) { r.error = "cannot create staging folder " + staging.u8string(); return r; }

    auto fail = [&](const std::string& msg) {
        std::error_code cec;
        fs::remove_all(staging, cec);
        r.error = msg;
        IMP_LOGE("disc import failed: %s", msg.c_str());
        return r;
    };

    constexpr uint32_t kChunkSectors = 128;   // 256 KiB of user data per read/write burst
    std::vector<uint8_t> rawBuf;
    std::vector<uint8_t> userBuf(size_t(kChunkSectors) * 2048);
    uint64_t done = 0;
    if (progress) progress(0, total);
    for (const Item& it : items) {
        std::string hostRel = it.rel;
        for (char& c : hostRel) if (c == '\\') c = '/';
        const fs::path target = staging / fs::u8path(hostRel);
        fs::create_directories(target.parent_path(), ec);
        std::ofstream file(target, std::ios::binary | std::ios::trunc);
        if (!file) return fail("cannot write to " + target.parent_path().u8string() + " (is the folder writable?)");
        uint32_t left = it.size;
        uint32_t s = 0;
        while (left > 0) {
            const uint32_t needSectors = std::min<uint32_t>(kChunkSectors, (left + 2047u) / 2048u);
            if (!img.readSectors(it.lba + s, needSectors, rawBuf, userBuf.data())) {
                file.close();
                markFallbackIfIo();
                if (img.ioError && img.lastErrno != 0)
                    return fail("read error while copying " + it.rel + " (" + std::string(std::strerror(img.lastErrno)) + ")");
                return fail("the disc image ends early (" + it.rel + "): the file is incomplete or truncated");
            }
            const uint32_t bytes = std::min<uint32_t>(left, needSectors * 2048u);
            file.write(reinterpret_cast<const char*>(userBuf.data()), std::streamsize(bytes));
            if (!file) { file.close(); return fail("not enough storage space to write " + it.rel); }
            left -= bytes;
            s += needSectors;
            done += bytes;
            if (progress) progress(done, total);
        }
        file.flush();
        if (!file) { file.close(); return fail("not enough storage space to finish writing " + it.rel); }
        ++r.files;
    }

    fs::path backup = out;
    backup += ".old";
    fs::remove_all(backup, ec);
    const bool hadOld = fs::exists(out, ec);
    if (hadOld) {
        fs::rename(out, backup, ec);
        if (ec) return fail("cannot replace existing game folder: " + ec.message());
    }
    fs::rename(staging, out, ec);
    if (ec) {
        if (hadOld) { std::error_code rec; fs::rename(backup, out, rec); }
        return fail("cannot finalize game folder: " + ec.message());
    }
    if (hadOld) fs::remove_all(backup, ec);

    if (progress) progress(total, total);
    r.bytes = total;
    r.ok = true;
    IMP_LOGI("disc import ok: %s, %d files, %llu bytes -> %s", r.profile->id, r.files, (unsigned long long)r.bytes, outDir.c_str());
    return r;
}

}  // namespace

bool looksLikeImage(const std::string& path) {
    const std::string e = extensionOf(path);
    return e == ".CUE" || e == ".BIN" || e == ".ISO" || e == ".IMG" || e == ".MDF";
}

Result importDisc(const std::string& imagePath, const std::string& outDirNtsc, const Progress& progress, const std::string& outDirPal, const cb2game::Profile* expect) {
    Result r;
    std::string path = imagePath;
    if (extensionOf(path) == ".CUE") {
        std::string bin;
        if (!cueDataFile(path, bin, r.error)) return r;
        path = bin;
    }
    std::error_code ec;
    if (!fs::exists(fs::u8path(path), ec)) {
        r.error = "the disc file was not found: " + path;
        return r;
    }

    Image img;
    if (!img.openPath(path, r.error)) return r;
    return importFromImage(img, outDirNtsc, progress, outDirPal, expect);
}

Result importDiscFd(int fd, const std::string& outDirNtsc, const Progress& progress, const std::string& outDirPal, const cb2game::Profile* expect, const std::string& displayName) {
    Result r;
    Image img;
    if (!img.openFd(fd, displayName, r.error, r.needCopyFallback)) {
        IMP_LOGE("openFd failed (fallback=%d, name=%s): %s", int(r.needCopyFallback), displayName.c_str(), r.error.c_str());
        return r;
    }
    return importFromImage(img, outDirNtsc, progress, outDirPal, expect);
}

bool ask(const std::string& text) {
#ifdef _WIN32
    return MessageBoxA(nullptr, text.c_str(), "Crash Bandicoot 2", MB_OKCANCEL | MB_ICONINFORMATION) == IDOK;
#else
    (void)text;
    return false;
#endif
}

void inform(const std::string& text) {
#ifdef _WIN32
    MessageBoxA(nullptr, text.c_str(), "Crash Bandicoot 2", MB_OK | MB_ICONINFORMATION);
#else
    (void)text;
#endif
}

std::string pickImage(const std::string& startDir, void* ownerWindow, const std::string& title) {
#ifdef _WIN32
    wchar_t file[MAX_PATH * 2] = {};
    const std::wstring dir = fs::u8path(startDir).wstring();
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = static_cast<HWND>(ownerWindow);
    const std::wstring wtitle = title.empty() ? std::wstring(L"Choose your Crash Bandicoot 2 disc image") : fs::u8path(title).wstring();
    ofn.lpstrFilter = L"Disc images (*.cue;*.bin;*.iso;*.img;*.mdf)\0*.cue;*.bin;*.iso;*.img;*.mdf\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = DWORD(std::size(file));
    ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    ofn.lpstrTitle = wtitle.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return {};
    return fs::path(file).u8string();
#else
    (void)startDir; (void)ownerWindow; (void)title;
    return {};
#endif
}

}  // namespace cb2import
