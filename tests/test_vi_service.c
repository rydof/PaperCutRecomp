#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/ipc.h"

extern Service *vi_manager_service_new(void);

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

KEvent *kernel_create_event_pair(uint32_t *w, uint32_t *r) {
    if (w) *w = 1;
    if (r) *r = 2;
    return NULL;
}
KMutex g_klock = KMUTEX_INIT;
void kmutex_unlock(KMutex *m) { (void)m; }
void klock(void) {}
#undef kunlock
void kunlock(void) {}
#undef kernel_signal
void kernel_signal(KObject *o) { (void)o; }

static uint32_t read_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, sizeof v);
    return v;
}
static uint64_t read_u64(const uint8_t *p) {
    uint64_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

int main(void) {
    Service *root = vi_manager_service_new();
    assert(root && !strcmp(root->name, "vi:m"));

    IpcReq req = {.cmd = 2};  // GetDisplayService
    IpcResp resp = {0};
    root->handler(root, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 1);
    Service *display = resp.objects[0];

    uint8_t display_name[0x40] = {0};
    memcpy(display_name, "Default", sizeof "Default");
    req = (IpcReq){.cmd = 1010, .data = display_name, .data_size = sizeof display_name};
    resp = (IpcResp){0};
    display->handler(display, &req, &resp);
    assert(resp.result == 0 && resp.data_size == sizeof(uint64_t));
    assert(read_u64(resp.data) == 1);

    uint8_t args[0x50] = {0};
    memcpy(args, "Default", sizeof "Default");
    uint64_t layer_id = 1, aruid = 0x1234;
    memcpy(args + 0x40, &layer_id, sizeof layer_id);
    memcpy(args + 0x48, &aruid, sizeof aruid);
    uint8_t native_window[0x100];
    memset(native_window, 0xA5, sizeof native_window);
    IpcBuf out = {.addr = (uint64_t)(uintptr_t)native_window, .size = sizeof native_window};
    req = (IpcReq){.cmd = 2020, .data = args, .data_size = sizeof args, .b = {out}, .nb = 1};
    resp = (IpcResp){0};
    display->handler(display, &req, &resp);
    assert(resp.result == 0 && resp.data_size == sizeof(uint64_t));
    assert(read_u64(resp.data) == 60);
    assert(read_u32(native_window) == 40);  // Parcel data size
    assert(read_u32(native_window + 4) == 16);  // Parcel data offset
    assert(read_u32(native_window + 8) == 4);  // one object offset
    assert(read_u32(native_window + 12) == 56);
    assert(read_u32(native_window + 16) == 2);  // NativeWindow magic
    assert(read_u32(native_window + 20) == 1);  // process id
    assert(read_u64(native_window + 24) == 1);  // synthetic producer binder id
    assert(memcmp(native_window + 40, "dispdrv", 8) == 0);
    assert(read_u32(native_window + 56) == 0);  // object offset zero
    assert(native_window[60] == 0xA5);  // bytes beyond the serialized parcel are untouched

    puts("test_vi_service: OK");
    return 0;
}
