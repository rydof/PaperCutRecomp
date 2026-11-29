#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "runtime/services/fs.h"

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

static void write_file(const char *path, const void *data, size_t size) {
    FILE *f = fopen(path, "wb");
    assert(f);
    assert(fwrite(data, 1, size, f) == size);
    assert(fclose(f) == 0);
}

int main(void) {
    char root[] = "build/test/romfs-fixture-XXXXXX";
    assert(mkdtemp(root));
    char data_path[512];
    snprintf(data_path, sizeof data_path, "%s/sample.bin", root);
    static const uint8_t expected[] = {0x50, 0x43, 0x52, 0x4f, 0x4d, 0x46, 0x53};
    write_file(data_path, expected, sizeof expected);

    char error[256] = {0};
    assert(fs_service_init(root, error, sizeof error));
    Service *fsp = fs_service_new();
    assert(fsp && !strcmp(fsp->name, "fsp-srv"));

    IpcReq req = {.cmd = 200};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);
    assert(resp.nobjects == 1);
    Service *storage = resp.objects[0];
    assert(storage && !strcmp(storage->name, "IStorage(romfs)"));

    uint64_t image_size = 0;
    req = (IpcReq){.cmd = 4};
    resp = (IpcResp){0};
    storage->handler(storage, &req, &resp);
    assert(resp.result == 0 && resp.data_size == sizeof image_size);
    memcpy(&image_size, resp.data, sizeof image_size);
    assert(image_size > 0x200);

    uint8_t header[0x50] = {0};
    IpcBuf out = {.addr = (uint64_t)(uintptr_t)header, .size = sizeof header};
    req = (IpcReq){.cmd = 0, .data = (const uint8_t[]){0}, .data_size = 16, .b = {out}, .nb = 1};
    uint64_t read_args[2] = {0, sizeof header};
    req.data = (const uint8_t *)read_args;
    resp = (IpcResp){0};
    storage->handler(storage, &req, &resp);
    assert(resp.result == 0);
    assert(*(uint64_t *)header == 0x50);

    uint64_t file_meta_offset = *(uint64_t *)(header + 56);
    uint8_t entry[0x40] = {0};
    out = (IpcBuf){.addr = (uint64_t)(uintptr_t)entry, .size = sizeof entry};
    read_args[0] = file_meta_offset;
    read_args[1] = sizeof entry;
    req.b[0] = out;
    resp = (IpcResp){0};
    storage->handler(storage, &req, &resp);
    uint64_t file_data_offset = *(uint64_t *)(header + 72) + *(uint64_t *)(entry + 8);
    uint8_t actual[sizeof expected] = {0};
    out = (IpcBuf){.addr = (uint64_t)(uintptr_t)actual, .size = sizeof actual};
    read_args[0] = file_data_offset;
    read_args[1] = sizeof actual;
    req.b[0] = out;
    resp = (IpcResp){0};
    storage->handler(storage, &req, &resp);
    assert(resp.result == 0);
    assert(memcmp(actual, expected, sizeof expected) == 0);

    printf("test_fs_service: OK\n");
    return 0;
}
