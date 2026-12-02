// Regression: fsp-srv cmd 51 is OpenSaveDataFileSystem. The guest sends
// { u8 save_data_space_id; u8 pad[7]; FsSaveDataAttribute attr (0x40); ... }
// (0x48 bytes per libnx; this game sends 0x58) and expects Result 0 plus one
// IFileSystem object. The returned IFileSystem must support the commands the
// game issues after mounting save data (GetEntryType, OpenFile, OpenDirectory,
// CreateFile, IFile Read/Write/GetSize, ...).
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/services/fs.h"

#define FS_MAX_PATH 0x301

Service *service_new(const char *name, ServiceHandler handler, void *state) {
    Service *s = calloc(1, sizeof *s);
    assert(s);
    s->name = name;
    s->handler = handler;
    s->state = state;
    return s;
}

void ipc_return_object(IpcResp *resp, Service *s) {
    assert(resp->nobjects < 8);
    resp->objects[resp->nobjects++] = s;
}

void rt_fatal_trace(void) { abort(); }

static Service *open_save_data_file_system(Service *fsp) {
    // Captured guest payload for OpenSaveDataFileSystem on this title:
    //   offset 0x00 u8  save_data_space_id = 1 (FsSaveDataSpaceId_User)
    //   offset 0x08     FsSaveDataAttribute (0x40 bytes)
    //   offset 0x28 u8  save_data_type = 1 (FsSaveDataType_Account)
    // total 0x58 bytes, no buffers. We send the libnx-minimum 0x48.
    uint8_t in[0x58] = {0};
    in[0x00] = 1;                 // save_data_space_id = User
    in[0x08 + 0x20] = 1;          // attr.save_data_type = Account

    IpcReq req = {.cmd = 51, .data = in, .data_size = sizeof in};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);

    assert(resp.result == 0);     // success
    assert(resp.nobjects == 1);   // exactly one IFileSystem object
    assert(resp.objects[0] != NULL);
    assert(resp.objects[0]->handler != NULL);
    return resp.objects[0];
}

int main(void) {
    // fs_service_init is not required for save data; fs_service_new builds fsp-srv.
    Service *fsp = fs_service_new();
    assert(fsp);

    Service *ifs = open_save_data_file_system(fsp);
    assert(ifs->name && strstr(ifs->name, "IFileSystem"));

    // GetEntryType (cmd 7): "/" is a directory on a fresh save FS.
    {
        const char *path = "/";
        IpcBuf x = {.addr = (uint64_t)(uintptr_t)path, .size = FS_MAX_PATH};
        IpcReq req = {.cmd = 7, .x = {x}, .nx = 1};
        IpcResp resp = {0};
        ifs->handler(ifs, &req, &resp);
        assert(resp.result == 0);
        assert(resp.data_size >= 4);
        uint32_t type;
        memcpy(&type, resp.data, sizeof type);
        assert(type == 0);  // FsDirEntryType_Dir
    }

    // CreateFile (cmd 0) then OpenFile (cmd 8) returns one IFile object.
    {
        const char *path = "/save.bin";
        IpcBuf x = {.addr = (uint64_t)(uintptr_t)path, .size = FS_MAX_PATH};
        // libnx fsFsCreateFile in = { u32 option; u64 size } (C-padded to 16 bytes; size at +8).
        uint8_t in[16] = {0};
        uint64_t size = 4;
        memcpy(in + 8, &size, sizeof size);
        IpcReq req = {.cmd = 0, .data = in, .data_size = sizeof in, .x = {x}, .nx = 1};
        IpcResp resp = {0};
        ifs->handler(ifs, &req, &resp);
        assert(resp.result == 0);
    }

    Service *file = NULL;
    {
        const char *path = "/save.bin";
        IpcBuf x = {.addr = (uint64_t)(uintptr_t)path, .size = FS_MAX_PATH};
        uint32_t mode = 1 | 2;  // FsOpenMode_Read|FsOpenMode_Write
        IpcReq req = {.cmd = 8, .data = (const uint8_t *)&mode, .data_size = sizeof mode, .x = {x}, .nx = 1};
        IpcResp resp = {0};
        ifs->handler(ifs, &req, &resp);
        assert(resp.result == 0);
        assert(resp.nobjects == 1);
        assert(resp.objects[0] != NULL);
        file = resp.objects[0];
    }

    // IFile::Write (cmd 1) then IFile::Read (cmd 0) round-trip.
    {
        const char payload[4] = {'P', 'C', 'R', '!'};
        IpcBuf a = {.addr = (uint64_t)(uintptr_t)payload, .size = sizeof payload};
        uint8_t in[24] = {0};
        uint64_t off = 0, wsize = sizeof payload;
        // libnx fsFileWrite in = { u32 option; u32 pad; s64 offset; u64 write_size } (24 bytes)
        memcpy(in + 8, &off, sizeof off);
        memcpy(in + 16, &wsize, sizeof wsize);
        IpcReq req = {.cmd = 1, .data = in, .data_size = sizeof in, .a = {a}, .na = 1};
        IpcResp resp = {0};
        file->handler(file, &req, &resp);
        assert(resp.result == 0);
    }
    {
        char out[4] = {0};
        IpcBuf b = {.addr = (uint64_t)(uintptr_t)out, .size = sizeof out};
        uint8_t in[24] = {0};
        uint64_t off = 0, rsize = sizeof out;
        memcpy(in + 8, &off, sizeof off);
        memcpy(in + 16, &rsize, sizeof rsize);
        IpcReq req = {.cmd = 0, .data = in, .data_size = sizeof in, .b = {b}, .nb = 1};
        IpcResp resp = {0};
        file->handler(file, &req, &resp);
        assert(resp.result == 0);
        assert(resp.data_size >= 8);
        uint64_t bytes_read;
        memcpy(&bytes_read, resp.data, sizeof bytes_read);
        assert(bytes_read == sizeof out);
        assert(memcmp(out, "PCR!", 4) == 0);
    }

    // IFile::GetSize (cmd 4)
    {
        IpcReq req = {.cmd = 4};
        IpcResp resp = {0};
        file->handler(file, &req, &resp);
        assert(resp.result == 0);
        assert(resp.data_size >= 8);
        int64_t sz;
        memcpy(&sz, resp.data, sizeof sz);
        assert(sz == 4);
    }

    // OpenDirectory (cmd 9) returns one IDirectory object.
    {
        const char *path = "/";
        IpcBuf x = {.addr = (uint64_t)(uintptr_t)path, .size = FS_MAX_PATH};
        uint32_t mode = 1 | 2;  // FsDirOpenMode_ReadDirs|ReadFiles
        IpcReq req = {.cmd = 9, .data = (const uint8_t *)&mode, .data_size = sizeof mode, .x = {x}, .nx = 1};
        IpcResp resp = {0};
        ifs->handler(ifs, &req, &resp);
        assert(resp.result == 0);
        assert(resp.nobjects == 1);
        assert(resp.objects[0] != NULL);
    }

    // Duplicate CreateFile returns nn::fs::ResultPathAlreadyExists = MAKE_RESULT(2, 2).
    {
        const char *path = "/save.bin";
        IpcBuf x = {.addr = (uint64_t)(uintptr_t)path, .size = FS_MAX_PATH};
        uint8_t in[16] = {0};
        IpcReq req = {.cmd = 0, .data = in, .data_size = sizeof in, .x = {x}, .nx = 1};
        IpcResp resp = {0};
        ifs->handler(ifs, &req, &resp);
        assert(resp.result == ((2u & 0x1ffu) | ((2u & 0x1fffu) << 9)));
    }

    // RenameFile (cmd 5) renames /save.bin -> /save2.bin; missing source returns FS_PATH_NOT_FOUND.
    {
        const char *src = "/save.bin";
        const char *dst = "/save2.bin";
        IpcBuf x0 = {.addr = (uint64_t)(uintptr_t)src, .size = FS_MAX_PATH};
        IpcBuf x1 = {.addr = (uint64_t)(uintptr_t)dst, .size = FS_MAX_PATH};
        IpcReq req = {.cmd = 5, .x = {x0, x1}, .nx = 2};
        IpcResp resp = {0};
        ifs->handler(ifs, &req, &resp);
        assert(resp.result == 0);

        resp = (IpcResp){0};
        ifs->handler(ifs, &req, &resp);
        assert(resp.result == ((2u & 0x1ffu) | ((1u & 0x1fffu) << 9)));
    }

    printf("test_fs_cmd51: OK\n");
    return 0;
}
