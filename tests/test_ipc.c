#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/ipc.h"

static void synthetic_handler(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    (void)req;
    resp->result = 7;
}

int main(void) {
    int state = 42;
    Service *service = service_new("synthetic", synthetic_handler, &state);
    assert(service);
    assert(strcmp(service->name, "synthetic") == 0);
    assert(service->handler == synthetic_handler);
    assert(service->state == &state);

    IpcReq req = {0};
    IpcResp resp = {0};
    service->handler(service, &req, &resp);
    assert(resp.result == 7);

    uint8_t scalar[24];
    for (int i = 0; i < (int)sizeof scalar; i++) scalar[i] = (uint8_t)i;
    IpcReq trace_req = {.cmd = 1, .data = scalar, .data_size = sizeof scalar, .nx = 1, .na = 1, .nb = 1, .nc = 1};
    trace_req.x[0] = (IpcBuf){.addr = 0x7000000000ull, .size = 0x1000};
    trace_req.a[0] = (IpcBuf){.addr = 0x7000001000ull, .size = 0x20};
    trace_req.b[0] = (IpcBuf){.addr = 0x7000002000ull, .size = 0x4000};
    trace_req.c[0] = (IpcBuf){.addr = 0x7000003000ull, .size = 0x40};
    IpcResp trace_resp = {.result = 0, .data_size = 0x40};
    memset(trace_resp.data, 0xA5, sizeof trace_resp.data);
    char trace[512];
    assert(ipc_format_nvdrv_stub_trace(trace, sizeof trace, &trace_req, &trace_resp) < sizeof trace);
    assert(strncmp(trace, "cmd=1 result=0 data=24B", 23) == 0);
    assert(strstr(trace, "x=[1000] a=[20] b=[4000] c=[40]") != NULL);
    assert(strstr(trace, "request=000102030405060708090a0b0c0d0e0f(+8B)") != NULL);
    assert(strstr(trace, "cmif=a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5(+48B)") != NULL);
    assert(strstr(trace, "7000000000") == NULL);

    ipc_return_object(&resp, service);
    assert(resp.nobjects == 1);
    assert(resp.objects[0] == service);

    free((void *)service->name);
    free(service);
    puts("test_ipc: OK");
    return 0;
}
