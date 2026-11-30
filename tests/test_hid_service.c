#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/hle.h"
#include "runtime/ipc.h"

extern Service *hid_service_new(void);

static KSharedMem shared_memory;
static uint32_t next_handle = 0x1234;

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

KSharedMem *kernel_create_shared_memory(uint64_t size, void (*on_map)(KSharedMem *), uint32_t *handle) {
    memset(&shared_memory, 0, sizeof shared_memory);
    shared_memory.size = size;
    shared_memory.on_map = on_map;
    *handle = next_handle;
    return &shared_memory;
}

uint32_t kernel_new_handle(KObject *object) {
    assert(object);
    return next_handle++;
}

void rt_fatal_trace(void) { abort(); }

int main(void) {
    Service *hid = hid_service_new();
    assert(hid && !strcmp(hid->name, "hid"));
    IpcReq req = {.cmd = 1};  // ActivateDebugPad
    IpcResp resp = {0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 100, .data_size = 16};  // SetSupportedNpadStyleSet
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 102, .data_size = 16};  // SetSupportedNpadIdType
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 103};  // ActivateNpad in this SDK
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    // SetNpadJoyHoldType (cmd 120) must succeed: nn::hid aborts if this setup call returns an error.
    uint8_t hold_args[16] = {0};
    req = (IpcReq){.cmd = 120, .data = hold_args, .data_size = sizeof hold_args};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 1);
    Service *applet_resource = resp.objects[0];
    assert(!strcmp(applet_resource->name, "IAppletResource"));

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    applet_resource->handler(applet_resource, &req, &resp);
    assert(resp.result == 0 && resp.ncopy == 1);
    assert(resp.copy_handles[0] == 0x1234);
    assert(shared_memory.size == 0x40000);

    puts("test_hid_service: OK");
    return 0;
}
