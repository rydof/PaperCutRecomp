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

    ipc_return_object(&resp, service);
    assert(resp.nobjects == 1);
    assert(resp.objects[0] == service);

    free((void *)service->name);
    free(service);
    puts("test_ipc: OK");
    return 0;
}
