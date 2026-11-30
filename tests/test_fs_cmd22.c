// Regression: fsp-srv cmd 22 is CreateSaveDataFileSystem, which nn::fs::MountSaveData
// calls after acc:u0 setup. It returns only a Result; a failure makes the guest abort.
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
    char root[] = "build/test/romfs-cmd22-XXXXXX";
    assert(mkdtemp(root));
    char data_path[512];
    snprintf(data_path, sizeof data_path, "%s/sample.bin", root);
    static const uint8_t payload[] = {0x50, 0x43, 0x52, 0x4f};
    write_file(data_path, payload, sizeof payload);

    char error[256] = {0};
    assert(fs_service_init(root, error, sizeof error));
    Service *fsp = fs_service_new();
    assert(fsp);

    // What the SDK sends for a user save: FsSaveDataAttribute (0x40) with
    // save_data_type = Account (1), FsSaveDataCreationInfo (0x50) with
    // save_data_space_id = User (1), and FsSaveDataMetaInfo (all zero).
    uint8_t in[160] = {0};
    in[0x20] = 1;
    in[0x64] = 1;

    IpcReq req = {.cmd = 22, .data = in, .data_size = sizeof in};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);

    assert(resp.result == 0);
    assert(resp.nobjects == 0);
    assert(resp.data_size == 0);

    printf("test_fs_cmd22: OK\n");
    return 0;
}
