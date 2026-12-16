#include "platform/previewsync.h"

#include <stdbool.h>

#include <SDL3/SDL.h>

#include "platform/buildid.h"
#include "platform/http.h"
#include "platform/log.h"
#include "platform/paths.h"
#include "platform/update.h"
#include "vfs/sha256.h"

#define NW_PREVIEW_SYNC_TIMEOUT_MS 30000
#define NW_PREVIEW_SYNC_PATH "assets/previews/"

static char *nw_preview_sync_dir;

static bool nw_preview_sync_matches(const char *path, const NwPreviewFile *f)
{
    size_t size = 0;
    void *data = SDL_LoadFile(path, &size);
    if (!data) {
        return false;
    }
    uint8_t digest[NW_SHA256_SIZE];
    char hex[NW_SHA256_HEX];
    nw_sha256(data, size, digest);
    nw_sha256_hex(digest, hex);
    SDL_free(data);
    return size == f->size && SDL_strcmp(hex, f->sha256) == 0;
}

static bool nw_preview_sync_fetch(const NwPreviewFile *f, const char *path, const char *agent)
{
    char commit[64], version[48];
    SDL_strlcpy(commit, nw_build_commit, sizeof(commit));
    char *dirty = SDL_strchr(commit, '-');
    if (dirty) {
        *dirty = '\0';
    }
    SDL_snprintf(version, sizeof(version), "v%s", nw_build_version);
    const char *refs[] = { commit, version, "main" };
    char *part = NULL;
    if (SDL_asprintf(&part, "%s.part", path) < 0) {
        return false;
    }
    bool ok = false;
    for (size_t i = 0; i < SDL_arraysize(refs) && !ok; i++) {
        char url[384];
        SDL_snprintf(url, sizeof(url), "https://raw.githubusercontent.com/" NW_UPDATE_REPO "/%s/" NW_PREVIEW_SYNC_PATH "%s",
                     refs[i], f->name);
        if (!nw_http_download(url, agent, NW_PREVIEW_SYNC_TIMEOUT_MS, part, f->size, NULL, NULL)) {
            nw_log_debug(NW_LOG_NET, "previews: %s at %s: %s", f->name, refs[i], SDL_GetError());
        } else if (!nw_preview_sync_matches(part, f)) {
            nw_log_debug(NW_LOG_NET, "previews: %s at %s is not this build's", f->name, refs[i]);
            SDL_RemovePath(part);
        } else if (!SDL_RenamePath(part, path)) {
            nw_log_warn(NW_LOG_NET, "previews: %s: %s", path, SDL_GetError());
            SDL_RemovePath(part);
            break;
        } else {
            ok = true;
            nw_log_info(NW_LOG_NET, "previews: downloaded %s (%llu bytes, %s)", f->name, (unsigned long long)f->size,
                        refs[i]);
        }
    }
    SDL_free(part);
    return ok;
}

static int SDLCALL nw_preview_sync_run(void *unused)
{
    (void)unused;
    char agent[64];
    SDL_snprintf(agent, sizeof(agent), "NuWorld/%s", nw_build_version);
    unsigned missing = 0, fetched = 0;
    for (size_t i = 0; i < nw_preview_files_count; i++) {
        const NwPreviewFile *f = &nw_preview_files[i];
        char *path = NULL;
        if (SDL_asprintf(&path, "%s%s", nw_preview_sync_dir, f->name) < 0) {
            continue;
        }
        if (!SDL_GetPathInfo(path, NULL)) {
            missing++;
            if (nw_preview_sync_fetch(f, path, agent)) {
                fetched++;
            } else {
                nw_log_warn(NW_LOG_NET, "previews: %s could not be downloaded, the retail picture stays", f->name);
            }
        }
        SDL_free(path);
    }
    if (missing) {
        nw_log_info(NW_LOG_NET, "previews: %u of %u were missing, %u downloaded to %s", missing,
                    (unsigned)nw_preview_files_count, fetched, nw_preview_sync_dir);
    } else {
        nw_log_info(NW_LOG_LOAD, "previews: all %u in %s", (unsigned)nw_preview_files_count, nw_preview_sync_dir);
    }
    return 0;
}

void nw_preview_sync_start(const char *data_root)
{
    SDL_free(nw_preview_sync_dir);
    nw_preview_sync_dir = nw_paths_dir(data_root, "previews", true);
    if (!nw_preview_sync_dir) {
        nw_log_warn(NW_LOG_LOAD, "previews: %s", SDL_GetError());
        return;
    }
    SDL_Thread *thread = SDL_CreateThread(nw_preview_sync_run, "previews", NULL);
    if (!thread) {
        nw_log_warn(NW_LOG_NET, "previews: %s", SDL_GetError());
        return;
    }
    SDL_DetachThread(thread);
}
