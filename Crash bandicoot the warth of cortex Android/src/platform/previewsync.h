#ifndef NUWORLD_PLATFORM_PREVIEWSYNC_H
#define NUWORLD_PLATFORM_PREVIEWSYNC_H

#include <stddef.h>
#include <stdint.h>

typedef struct NwPreviewFile {
    const char *name;
    uint64_t size;
    const char *sha256;
} NwPreviewFile;

extern const NwPreviewFile nw_preview_files[];
extern const size_t nw_preview_files_count;

void nw_preview_sync_start(const char *data_root);

#endif
