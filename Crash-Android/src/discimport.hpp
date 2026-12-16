#pragma once
// First-run setup: the player points the game at their own Crash Bandicoot 2 disc image (.cue/.bin, .iso, .img or .mdf) and the files the
// game needs are copied out of it into a folder (<exe folder>\data). Nothing is downloaded and nothing of the game ships with this
// program. Reads ISO9660 from raw 2448/2352-byte (mode 1 or 2), 2336-byte, 2324-byte or plain 2048-byte sector images.
#include <cstdint>
#include <functional>
#include <string>

#include "game_profile.hpp"

namespace cb2import {

struct Result {
    bool ok = false;
    bool needCopyFallback = false;   // importDiscFd: the descriptor could not be read/seeked directly (e.g. pipe or proxy FD); copy to a temp file and retry
    std::string error;               // when !ok: a sentence for the player
    int files = 0;
    uint64_t bytes = 0;
    const cb2game::Profile* profile = nullptr;   // which release the disc was (NTSC-U or PAL)
    std::string folder;                          // where its files were put
};

// Called while copying with the bytes done so far and the total.
using Progress = std::function<void(uint64_t done, uint64_t total)>;

// True for the file extensions importDisc understands (.cue .bin .iso .img .mdf), case-insensitive.
bool looksLikeImage(const std::string& path);

// Copies the executable (SCUS_941.54 of the American disc or SCES_009.67 of the European one), SYSTEM.CNF and everything under S0..S3 from the image into `outDir` - or into
// `outDirPal` when the disc is the European release and that folder is given - (created if needed). A .cue file is followed
// to its first data file. Existing files in outDir are replaced only after the whole import finishes in a staging folder, so a failed import
// never leaves a half-copied release behind or wipes a working one.
// `expect` (optional): the release the player said the disc is; a disc of the other release is refused before anything is copied.
Result importDisc(const std::string& imagePath, const std::string& outDir, const Progress& progress = {}, const std::string& outDirPal = {}, const cb2game::Profile* expect = nullptr);

// POSIX: same as importDisc, reading directly from an already-open file descriptor via fstat/pread (without re-opening /proc/self/fd/N).
// The caller retains ownership of `fd` and is responsible for closing it. `displayName` is optional and used only for format hints/error messages.
Result importDiscFd(int fd, const std::string& outDir, const Progress& progress = {}, const std::string& outDirPal = {}, const cb2game::Profile* expect = nullptr,
                    const std::string& displayName = {});

// Windows: the "open file" dialog for the disc image, starting in `startDir`, on top of the window `ownerWindow` (an HWND, may be null) with the given title.
// Empty when cancelled (or on other systems).
std::string pickImage(const std::string& startDir, void* ownerWindow = nullptr, const std::string& title = {});

// Windows message boxes for the steps around the import (no console in the packaged build). ask: OK / Cancel, true for OK.
bool ask(const std::string& text);
void inform(const std::string& text);

}  // namespace cb2import
