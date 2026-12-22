#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "runtime/hle.h"
#include "runtime/ipc.h"

extern void nvdrv_impl(Service *s, IpcReq *req, IpcResp *resp);

// The service allocates nvmap backing inside the reserved guest window; the unit test does not use the
// host platform's mmap-backed commit.
void plat_commit(uint64_t addr, uint64_t size) { (void)addr; (void)size; }

// nvdrv.c creates kernel event handles for QueryEvent; the focused service test supplies the kernel side.
static KObject test_events[8];
static uint32_t test_nevents;
uint32_t kernel_new_handle(KObject *o) {
    uint32_t h = 0x100 + ++test_nevents;
    test_events[test_nevents - 1] = *o;
    return h;
}
KObject *handle_get(uint32_t h) {
    uint32_t i = h - 0x101;
    return h >= 0x101 && i < test_nevents ? &test_events[i] : NULL;
}

#define WRAPPER_ADDR ((uint64_t)0x7240000000ull)
#define WRAPPER_SIZE 0x1000u
#define INNER_ADDR (WRAPPER_ADDR + 0x800u)

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, sizeof v); }
static uint32_t get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, sizeof v); return v; }
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, sizeof v); }

int main(void) {
    uint8_t *mem = mmap((void *)(uintptr_t)WRAPPER_ADDR, WRAPPER_SIZE, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    assert(mem != MAP_FAILED);
    memset(mem, 0, WRAPPER_SIZE);

    Service *nv = calloc(1, sizeof *nv);
    assert(nv);
    nv->name = "nvdrv";
    nv->handler = nvdrv_impl;

    IpcReq req = {0};
    IpcResp resp = {0};
    req.cmd = 0;  // Open
    nv->handler(nv, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 8);
    uint32_t fd = get32(resp.data);
    assert(fd != 0);

    // Build the 0xb0 ioctl wrapper; the payload is a separate 0xa0 buffer.
    uint8_t *wrapper = mem;
    uint8_t *inner = mem + 0x800;
    put32(wrapper, 0xa0);
    put64(wrapper + 8, INNER_ADDR);
    for (unsigned i = 0; i < 0xa0; i += 4) put32(inner + i, 0xa5a5a5a5u);

    uint8_t scalar[12] = {0};
    put32(scalar + 0, fd);
    put32(scalar + 4, 0xc0b04705u);
    req = (IpcReq){0};
    req.cmd = 1;
    req.data = scalar;
    req.data_size = sizeof scalar;
    req.nx = 1;
    req.x[0] = (IpcBuf){.addr = WRAPPER_ADDR, .size = 0xb0};
    req.nc = 1;
    req.c[0] = (IpcBuf){.addr = WRAPPER_ADDR, .size = 0xb0};
    resp = (IpcResp){0};
    nv->handler(nv, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 4 && get32(resp.data) == 0);

    uint8_t *out = wrapper + 0x10;
    assert(get32(out + 0x00) == 0x120);
    assert(get32(out + 0x04) == 0x0b);
    assert(get32(out + 0x08) == 0xa1);
    assert(get32(out + 0x58) == 0x902d);
    assert(get32(out + 0x90) == 0x30326d67u);

    // Unknown ioctls reflect the input payload into the output payload.
    put32(inner + 0x20, 0x12345678u);
    put32(scalar + 4, 0x40044701u);
    resp = (IpcResp){0};
    nv->handler(nv, &req, &resp);
    assert(resp.result == 0);
    assert(get32(out + 0x20) == 0x12345678u);

    // NvRmGpuChannelGetErrorNotification issues _IOWR('H', 0x17, 0x10). The guest reads a u16 at reply offset
    // 0xE; leaving it zero means its error handler never advances the syncpoint that the SDK waits on.
    uint8_t *notification = mem + 0x200;
    memset(notification, 0, 16);
    put32(scalar + 4, 0xc0104817u);
    req = (IpcReq){0};
    req.cmd = 1;
    req.data = scalar;
    req.data_size = sizeof scalar;
    req.nx = 1;
    req.x[0] = (IpcBuf){.addr = WRAPPER_ADDR + 0x200, .size = 16};
    req.nc = 1;
    req.c[0] = (IpcBuf){.addr = WRAPPER_ADDR + 0x200, .size = 16};
    resp = (IpcResp){0};
    nv->handler(nv, &req, &resp);
    assert(resp.result == 0);
    uint16_t error_code;
    memcpy(&error_code, notification + 0xe, sizeof error_code);
    assert(error_code != 0);

    // _IOWR('H', 8, variable) is NVGPU_IOCTL_CHANNEL_SUBMIT_GPFIFO. Its in/out fence at +0x10/+0x14 must be
    // replaced with a real channel syncpoint id and threshold; echoing the zero input leaves the SDK waiting
    // on an event that never advances.
    uint8_t *submit = mem + 0x400;
    memset(submit, 0, 0x40);
    put64(submit + 0, INNER_ADDR);
    put32(submit + 8, 5);     // num_entries
    put32(submit + 0xc, 2);   // FENCE_INCREMENT
    put32(submit + 0x14, 0);  // input fence value / increment count
    put32(scalar + 4, 0xc0404808u);
    req = (IpcReq){0};
    req.cmd = 1;
    req.data = scalar;
    req.data_size = sizeof scalar;
    req.nx = 1;
    req.x[0] = (IpcBuf){.addr = WRAPPER_ADDR + 0x400, .size = 0x40};
    req.nc = 1;
    req.c[0] = (IpcBuf){.addr = WRAPPER_ADDR + 0x400, .size = 0x40};
    resp = (IpcResp){0};
    nv->handler(nv, &req, &resp);
    assert(resp.result == 0);
    assert(get32(submit + 0x10) != 0);  // fence.id
    assert(get32(submit + 0x14) != 0);  // fence.value
    assert(get32(submit + 0xc) == 0);   // flags become detailed_error on the reply

    // QueryEvent must return a kernel event handle. Without it the guest's InterProcessEvent holds zero and
    // WaitSynchronization aborts during GPU setup.
    uint8_t query[8] = {0};
    put32(query + 0, fd);
    put32(query + 4, 3);
    req = (IpcReq){.cmd = 4, .data = query, .data_size = sizeof query};
    resp = (IpcResp){0};
    nv->handler(nv, &req, &resp);
    assert(resp.result == 0);
    // The SDK asks for a copy handle (its handle descriptor bit 0 is set).  A move handle changes the HIPC
    // special-header count and makes the guest read data word 0 instead of w[3], leaving its SystemEvent with
    // handle 0 and aborting at WaitSynchronization.
    assert(resp.ncopy == 1 && resp.nmove == 0);
    assert(resp.data_size >= 4);
    assert(*(const uint32_t *)resp.data == resp.copy_handles[0]);
    KObject *event = handle_get(resp.copy_handles[0]);
    assert(event && event->type == KOBJ_EVENT);
    // The GPU thread submits a command buffer, then waits on this event. An unsignaled event returns R_TIMEOUT
    // and the SDK aborts instead of reaching the next present stage.
    assert(event->signaled);

    uint8_t close_req[4];
    put32(close_req, fd);
    req = (IpcReq){.cmd = 2, .data = close_req, .data_size = sizeof close_req};
    resp = (IpcResp){0};
    nv->handler(nv, &req, &resp);
    assert(resp.result == 0);

    free(nv);
    puts("test_nvdrv_service: OK");
    return 0;
}
