// Minimal fsp-srv and IStorage support required to open the game's RomFS.
#include <stdlib.h>
#include <string.h>

#include "../hle.h"
#include "../ipc.h"
#include "../romfs_image.h"
#include "fs.h"

#define FS_INVALID_ARGUMENT MAKE_RESULT(2, 6001)

typedef struct {
    RomfsImage *image;
    uint64_t size;
} RomfsStorage;

static RomfsImage *g_romfs;

bool fs_service_init(const char *romfs_root, char *error, size_t error_size) {
    RomfsImage *image = romfs_image_open(romfs_root, error, error_size);
    if (!image) return false;
    romfs_image_close(g_romfs);
    g_romfs = image;
    return true;
}

static void storage_handler(Service *s, IpcReq *req, IpcResp *resp) {
    RomfsStorage *storage = s->state;
    switch (req->cmd) {
    case 0: {  // Read(offset, size) -> B buffer
        if (req->data_size < 16) { resp->result = FS_INVALID_ARGUMENT; break; }
        uint64_t offset, size;
        memcpy(&offset, req->data, sizeof offset);
        memcpy(&size, req->data + 8, sizeof size);
        IpcBuf *out = out_buf(req, 0);
        if (!out) { resp->result = FS_INVALID_ARGUMENT; break; }
        if (size > out->size) size = out->size;
        if (size > SIZE_MAX) { resp->result = FS_INVALID_ARGUMENT; break; }
        if (romfs_image_pread(storage->image, (void *)(uintptr_t)out->addr, size, offset) < 0) {
            LOG("[fs] RomFS read failed at %llx\n", (unsigned long long)offset);
            resp->result = FS_INVALID_ARGUMENT;
        }
        break;
    }
    case 4:  // GetSize
        OUT(uint64_t, 0) = storage->size;
        resp_size(resp, sizeof(uint64_t));
        break;
    default:
        LOG("[fs] IStorage cmd %u (unsupported)\n", req->cmd);
        resp->result = FS_INVALID_ARGUMENT;
        break;
    }
}

static void fsp_srv_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 1:  // SetCurrentProcess
        break;
    case 200: {  // OpenDataStorageByCurrentProcess
        if (!g_romfs) { resp->result = FS_INVALID_ARGUMENT; break; }
        RomfsStorage *storage = calloc(1, sizeof *storage);
        if (!storage) { resp->result = MAKE_RESULT(2, 2); break; }
        storage->image = g_romfs;
        storage->size = romfs_image_size(g_romfs);
        Service *object = service_new("IStorage(romfs)", storage_handler, storage);
        if (!object) { free(storage); resp->result = MAKE_RESULT(2, 2); break; }
        LOG("[fs] opened RomFS storage (%llu bytes)\n", (unsigned long long)storage->size);
        ipc_return_object(resp, object);
        break;
    }
    default:
        LOG("[fs] fsp-srv cmd %u (unsupported)\n", req->cmd);
        resp->result = FS_INVALID_ARGUMENT;
        break;
    }
}

Service *fs_service_new(void) { return service_new("fsp-srv", fsp_srv_impl, NULL); }

SERVICE("fsp-srv", fsp_srv_handler) {
    fsp_srv_impl(s, req, resp);
}
