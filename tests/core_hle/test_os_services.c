#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "runtime/dispatch.h"
#include "runtime/hle.h"
#include "runtime/ipc.h"
#include "runtime/kernel.h"
#include "runtime/rt.h"
#include "runtime/trace.h"
#include "tests/harness/pc_test.h"

/* Declarations for runtime functions under test */
extern void set_impl(Service *s, IpcReq *req, IpcResp *resp);
extern void nvdrv_impl(Service *s, IpcReq *req, IpcResp *resp);
extern Service *vi_manager_service_new(void);
extern void hle_binder_transact(Cpu *c);
extern void dispatch_override(uint64_t addr, GuestFn fn);

/* Minimal stubs for standalone linking of ipc + services + binder + dispatch + trace */
KMutex g_klock = KMUTEX_INIT;
void kmutex_lock(KMutex *m) { pthread_mutex_lock(&m->pm); }
void kmutex_unlock(KMutex *m) { pthread_mutex_unlock(&m->pm); }
void klock(void) { kmutex_lock(&g_klock); }
void rt_fatal_trace(void) { abort(); }
void rt_thread_pause_point(void) {}
void plat_commit(uint64_t addr, uint64_t size) { (void)addr; (void)size; }
bool kernel_guest_readable(uint64_t addr, uint64_t len) { (void)addr; (void)len; return false; }
KThread *kernel_current_thread(void) { return NULL; }
bool ui_backend_use_vulkan(void) { return false; }
const char *loader_symbol_at(uint64_t addr, uint64_t *offset) {
    (void)addr;
    if (offset) *offset = 0;
    return NULL;
}
bool real_frame_write_png(const char *path, const uint8_t *rgba, unsigned width, unsigned height) {
    (void)path; (void)rgba; (void)width; (void)height;
    return false;
}

#define TEST_MAX_HANDLES 128
static KObject *g_handles[TEST_MAX_HANDLES];
static void reset_test_handles(void) { memset(g_handles, 0, sizeof g_handles); }

uint32_t kernel_new_handle(KObject *o) {
    for (int i = 1; i < TEST_MAX_HANDLES; i++) {
        if (!g_handles[i]) {
            g_handles[i] = o;
            o->refs++;
            return (uint32_t)(0x100 + i);
        }
    }
    abort();
}

KObject *handle_get(uint32_t h) {
    if (h < 0x101 || h >= 0x100 + TEST_MAX_HANDLES) return NULL;
    return g_handles[h - 0x100];
}

void kernel_signal(KObject *o) {
    if (o) o->signaled = true;
}

KEvent *kernel_create_event_pair(uint32_t *writable, uint32_t *readable) {
    KObject *ev = calloc(1, sizeof *ev);
    ev->type = KOBJ_EVENT;
    *writable = kernel_new_handle(ev);
    *readable = kernel_new_handle(ev);
    return ev;
}

static uint32_t get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, sizeof v); return v; }
static uint64_t get64(const uint8_t *p) { uint64_t v; memcpy(&v, p, sizeof v); return v; }
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, sizeof v); }
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, sizeof v); }

/* ------------------------------------------------------------------ am.c (appletOE / apm / lm) */

PC_TEST_FORK(core_hle, os_am_applet_apm_lm) {
    reset_test_handles();
    Service *applet_oe = service_lookup("appletOE");
    PC_ASSERT(applet_oe != NULL && !applet_oe->stub, "appletOE registered");

    IpcReq req = {.cmd = 0};
    IpcResp resp = {0};
    applet_oe->handler(applet_oe, &req, &resp);
    PC_EQ_U64(resp.result, 0, "appletOE OpenApplicationProxy");
    PC_EQ_INT(resp.nobjects, 1, "returned IApplicationProxy");
    Service *proxy = resp.objects[0];

    /* ICommonStateGetter (cmd 0) */
    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    PC_EQ_INT(resp.nobjects, 1, "ICommonStateGetter");
    Service *csg = resp.objects[0];

    req = (IpcReq){.cmd = 0}; resp = (IpcResp){0};
    csg->handler(csg, &req, &resp);
    PC_EQ_INT(resp.ncopy, 1, "GetEventHandle returns copy handle");
    KObject *msg_ev = handle_get(resp.copy_handles[0]);
    PC_ASSERT(msg_ev && msg_ev->signaled, "initial FocusStateChanged event signaled");

    req = (IpcReq){.cmd = 1}; resp = (IpcResp){0};
    csg->handler(csg, &req, &resp);
    PC_EQ_U64(resp.result, 0, "ReceiveMessage pops FocusStateChanged");
    PC_EQ_U64(get32(resp.data), 15, "FocusStateChanged == 15");

    req = (IpcReq){.cmd = 1}; resp = (IpcResp){0};
    csg->handler(csg, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 3), "empty queue returns AM_NO_MESSAGE");

    req = (IpcReq){.cmd = 5}; resp = (IpcResp){0}; csg->handler(csg, &req, &resp);
    PC_EQ_U64(resp.data[0], 1, "OperationMode docked");
    req = (IpcReq){.cmd = 6}; resp = (IpcResp){0}; csg->handler(csg, &req, &resp);
    PC_EQ_U64(get32(resp.data), 1, "PerformanceMode boost");
    req = (IpcReq){.cmd = 8}; resp = (IpcResp){0}; csg->handler(csg, &req, &resp);
    PC_EQ_U64(resp.data[0], 0, "BootMode 0");
    req = (IpcReq){.cmd = 9}; resp = (IpcResp){0}; csg->handler(csg, &req, &resp);
    PC_EQ_U64(resp.data[0], 1, "CurrentFocusState in-focus");
    req = (IpcReq){.cmd = 13}; resp = (IpcResp){0}; csg->handler(csg, &req, &resp);
    PC_EQ_INT(resp.ncopy, 1, "ICommonStateGetter cmd 13 event");
    req = (IpcReq){.cmd = 61}; resp = (IpcResp){0}; csg->handler(csg, &req, &resp);
    PC_EQ_INT(resp.ncopy, 1, "ICommonStateGetter cmd 61 event");

    setenv("PAPERCUT_DISPLAY_W", "1280", 1);
    req = (IpcReq){.cmd = 60}; resp = (IpcResp){0}; csg->handler(csg, &req, &resp);
    PC_EQ_INT((int32_t)get32(resp.data), 1280, "GetDefaultDisplayResolution W");
    PC_EQ_INT((int32_t)get32(resp.data + 4), 1080, "GetDefaultDisplayResolution H");

    /* ISelfController (cmd 1) & IWindowController (cmd 2) */
    req = (IpcReq){.cmd = 1}; resp = (IpcResp){0}; proxy->handler(proxy, &req, &resp);
    Service *sc = resp.objects[0];
    req = (IpcReq){.cmd = 9}; resp = (IpcResp){0}; sc->handler(sc, &req, &resp);
    PC_EQ_INT(resp.ncopy, 1, "ISelfController cmd 9 event");
    req = (IpcReq){.cmd = 40}; resp = (IpcResp){0}; sc->handler(sc, &req, &resp);
    PC_EQ_U64(get64(resp.data), 1, "CreateManagedDisplayLayer == 1");
    req = (IpcReq){.cmd = 69}; resp = (IpcResp){0}; sc->handler(sc, &req, &resp);
    PC_EQ_U64(resp.data[0], 0, "ISelfController cmd 69 == 0");

    req = (IpcReq){.cmd = 2}; resp = (IpcResp){0}; proxy->handler(proxy, &req, &resp);
    Service *wc = resp.objects[0];
    req = (IpcReq){.cmd = 1}; resp = (IpcResp){0}; wc->handler(wc, &req, &resp);
    PC_EQ_HEX(get64(resp.data), 0x1234ull, "GetAppletResourceUserId");

    /* IApplicationFunctions (cmd 20) */
    req = (IpcReq){.cmd = 20}; resp = (IpcResp){0}; proxy->handler(proxy, &req, &resp);
    Service *af = resp.objects[0];

    uint32_t kind = 2;
    req = (IpcReq){.cmd = 1, .data = (const uint8_t *)&kind, .data_size = 4};
    resp = (IpcResp){0};
    af->handler(af, &req, &resp);
    PC_EQ_U64(resp.result, 0, "PopLaunchParameter(2) succeeds");
    PC_EQ_INT(resp.nobjects, 1, "PopLaunchParameter returns IStorage");
    Service *storage = resp.objects[0];

    /* Second PopLaunchParameter(2) returns AM_NO_DATA */
    req = (IpcReq){.cmd = 1, .data = (const uint8_t *)&kind, .data_size = 4};
    resp = (IpcResp){0};
    af->handler(af, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 2), "second PopLaunchParameter returns AM_NO_DATA");

    /* IStorage -> IStorageAccessor */
    req = (IpcReq){.cmd = 0}; resp = (IpcResp){0}; storage->handler(storage, &req, &resp);
    PC_EQ_INT(resp.nobjects, 1, "IStorage::Open");
    Service *acc = resp.objects[0];

    req = (IpcReq){.cmd = 0}; resp = (IpcResp){0}; acc->handler(acc, &req, &resp);
    PC_EQ_U64(get64(resp.data), 0x88, "IStorageAccessor::GetSize");

    uint8_t sbuf[0x88] = {0};
    int64_t off0 = 0;
    req = (IpcReq){.cmd = 11, .data = (const uint8_t *)&off0, .data_size = 8,
                   .b = {{(uint64_t)(uintptr_t)sbuf, sizeof sbuf}}, .nb = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(get32(sbuf), 0xC79497CAu, "PreselectedUser magic");
    PC_EQ_U64(get32(sbuf + 4), 1, "PreselectedUser count");
    PC_EQ_U64(sbuf[8], 1, "PreselectedUser uid[0]");

    /* Write + Read back */
    uint8_t wdata[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    int64_t woff = 0x20;
    req = (IpcReq){.cmd = 10, .data = (const uint8_t *)&woff, .data_size = 8,
                   .a = {{(uint64_t)(uintptr_t)wdata, sizeof wdata}}, .na = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    uint8_t rdata[4] = {0};
    req = (IpcReq){.cmd = 11, .data = (const uint8_t *)&woff, .data_size = 8,
                   .b = {{(uint64_t)(uintptr_t)rdata, sizeof rdata}}, .nb = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_MEM(rdata, wdata, 4, "IStorageAccessor Write->Read roundtrip");

    req = (IpcReq){.cmd = 20}; resp = (IpcResp){0}; af->handler(af, &req, &resp);
    PC_EQ_U64(get64(resp.data), 0, "EnsureSaveData");

    /* GetDesiredLanguage, cmd 23 ("1.0.0"), cmd 40, cmd 130/140, cmd 210 (signaled event) */
    setenv("PAPERCUT_LANGUAGE", "fr-CA", 1);
    req = (IpcReq){.cmd = 21}; resp = (IpcResp){0}; af->handler(af, &req, &resp);
    PC_EQ_STR((const char *)resp.data, "fr-CA", "GetDesiredLanguage");

    req = (IpcReq){.cmd = 23}; resp = (IpcResp){0}; af->handler(af, &req, &resp);
    PC_EQ_STR((const char *)resp.data, "1.0.0", "cmd 23 version");

    req = (IpcReq){.cmd = 40}; resp = (IpcResp){0}; af->handler(af, &req, &resp);
    PC_EQ_U64(resp.data[0], 0, "NotifyRunning");
    req = (IpcReq){.cmd = 130}; resp = (IpcResp){0}; af->handler(af, &req, &resp);
    PC_EQ_INT(resp.ncopy, 1, "af cmd 130 event");
    req = (IpcReq){.cmd = 140}; resp = (IpcResp){0}; af->handler(af, &req, &resp);
    PC_EQ_INT(resp.ncopy, 1, "af cmd 140 event");

    req = (IpcReq){.cmd = 210}; resp = (IpcResp){0}; af->handler(af, &req, &resp);
    PC_EQ_INT(resp.ncopy, 1, "cmd 210 event handle");
    KObject *hw_ev = handle_get(resp.copy_handles[0]);
    PC_ASSERT(hw_ev && hw_ev->signaled, "cmd 210 health warning event is pre-signaled");

    /* apm */
    Service *apm = service_lookup("apm");
    PC_ASSERT(apm && !apm->stub, "apm registered");
    req = (IpcReq){.cmd = 1}; resp = (IpcResp){0}; apm->handler(apm, &req, &resp);
    PC_EQ_U64(get32(resp.data), 1, "apm cmd 1");
    req = (IpcReq){.cmd = 0}; resp = (IpcResp){0}; apm->handler(apm, &req, &resp);
    Service *apm_s = resp.objects[0];
    req = (IpcReq){.cmd = 1}; resp = (IpcResp){0}; apm_s->handler(apm_s, &req, &resp);
    PC_EQ_HEX(get32(resp.data), 0x92220008u, "apm GetPerformanceConfiguration");

    /* lm TLV logging */
    Service *lm = service_lookup("lm");
    PC_ASSERT(lm && !lm->stub, "lm registered");
    req = (IpcReq){.cmd = 0}; resp = (IpcResp){0}; lm->handler(lm, &req, &resp);
    Service *logger = resp.objects[0];
    uint8_t pkt[0x30];
    memset(pkt, 0, sizeof pkt);
    size_t pos = 0x18;
    pkt[pos++] = 2; pkt[pos++] = 5; memcpy(pkt + pos, "hello", 5); pos += 5;
    pkt[pos++] = 5; pkt[pos++] = 4; memcpy(pkt + pos, "main", 4); pos += 4;
    req = (IpcReq){.cmd = 0, .a = {{(uint64_t)(uintptr_t)pkt, pos}}, .na = 1};
    resp = (IpcResp){0};
    logger->handler(logger, &req, &resp);
    PC_EQ_U64(resp.result, 0, "lm TLV packet logged cleanly");
}

/* ------------------------------------------------------------------ set.c */

PC_TEST(core_hle, os_set_language_codes) {
    Service svc = {.name = "set", .handler = set_impl};

    uint8_t codes[15 * 8];
    memset(codes, 0xA5, sizeof codes);
    IpcReq req = {.cmd = 1, .c = {{(uint64_t)(uintptr_t)codes, 15}}, .nc = 1};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);

    PC_EQ_U64(resp.result, 0, "set cmd 1 result");
    PC_EQ_U64(get32(resp.data), 15, "returns 15 codes");
    PC_EQ_MEM(codes + 0 * 8, "ja\0\0\0\0\0\0", 8, "lang 0");
    PC_EQ_MEM(codes + 1 * 8, "en-US\0\0\0", 8, "lang 1");
    PC_EQ_MEM(codes + 14 * 8, "es-419\0\0", 8, "lang 14");

    /* Clamped to 15 when > 15 requested */
    memset(codes, 0, sizeof codes);
    req = (IpcReq){.cmd = 1, .c = {{(uint64_t)(uintptr_t)codes, 32}}, .nc = 1};
    resp = (IpcResp){0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_U64(get32(resp.data), 15, "clamped to AVAILABLE_CODE_COUNT=15");

    /* Smaller count 2 */
    memset(codes, 0x55, sizeof codes);
    req = (IpcReq){.cmd = 1, .c = {{(uint64_t)(uintptr_t)codes, 2}}, .nc = 1};
    resp = (IpcResp){0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_U64(get32(resp.data), 2, "count=2");
    PC_EQ_HEX(codes[16], 0x55u, "did not overwrite element 2");
}

/* ------------------------------------------------------------------ nvdrv.c */

PC_TEST_FORK(core_hle, os_nvdrv_lifecycle_nvmap_gpfifo) {
    reset_test_handles();
    uint8_t *mem = mmap((void *)0x7240000000ull, 0x2000, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    PC_ASSERT(mem != MAP_FAILED, "mmap nvdrv test guest page");
    memset(mem, 0, 0x2000);

    Service nv = {.name = "nvdrv", .handler = nvdrv_impl};
    IpcReq req = {.cmd = 0};
    IpcResp resp = {0};
    nv.handler(&nv, &req, &resp);
    PC_EQ_U64(resp.result, 0, "nvdrv Open");
    uint32_t fd = get32(resp.data);

    /* GET_CHARACTERISTICS (0xc0b04705) */
    uint8_t *wrapper = mem;
    uint8_t *inner = mem + 0x800;
    put32(wrapper, 0xa0);
    put64(wrapper + 8, 0x7240000800ull);
    memset(inner, 0x55, 0xa0);
    uint8_t scalar[12] = {0};
    put32(scalar, fd);
    put32(scalar + 4, 0xc0b04705u);
    req = (IpcReq){.cmd = 1, .data = scalar, .data_size = 12,
                   .x = {{0x7240000000ull, 0xb0}}, .nx = 1,
                   .c = {{0x7240000000ull, 0xb0}}, .nc = 1};
    resp = (IpcResp){0};
    nv.handler(&nv, &req, &resp);
    PC_EQ_U64(resp.result, 0, "GET_CHARACTERISTICS");
    PC_EQ_HEX(get32(wrapper + 0x10), 0x120u, "arch GM200");
    PC_EQ_HEX(get32(wrapper + 0x14), 0x0bu, "impl GM20B");
    PC_EQ_STR((const char *)(wrapper + 0xa0), "gm20b", "chipname gm20b");

    /* NVMAP lifecycle: CREATE -> ALLOC -> GET_ID -> FROM_ID -> PARAM -> FREE */
    uint8_t *nvbuf = mem + 0x400;
    memset(nvbuf, 0, 0x40);
    put32(nvbuf + 0, 0x4000); /* size */
    put32(scalar + 4, 0xc0080101u); /* CREATE */
    req = (IpcReq){.cmd = 1, .data = scalar, .data_size = 12,
                   .x = {{0x7240000400ull, 8}}, .nx = 1,
                   .c = {{0x7240000400ull, 8}}, .nc = 1};
    resp = (IpcResp){0};
    nv.handler(&nv, &req, &resp);
    uint32_t nv_handle = get32(nvbuf + 4);
    PC_ASSERT(nv_handle != 0, "NVMAP_CREATE handle");

    memset(nvbuf, 0, 0x20);
    put32(nvbuf + 0, nv_handle);
    put32(nvbuf + 0xc, 0x4000);
    put32(scalar + 4, 0xc0200104u); /* ALLOC */
    req.x[0].size = 0x20; req.c[0].size = 0x20;
    resp = (IpcResp){0};
    nv.handler(&nv, &req, &resp);
    uint64_t nv_addr = get64(nvbuf + 0x18);
    PC_ASSERT(nv_addr >= HLE_HEAP && nv_addr < HLE_HEAP + HLE_HEAP_SIZE, "NVMAP_ALLOC inside HLE_HEAP");

    put32(nvbuf + 0, nv_handle);
    put32(nvbuf + 4, 0);
    put32(scalar + 4, 0xc008010eu); /* GET_ID */
    req.x[0].size = 8; req.c[0].size = 8;
    nv.handler(&nv, &req, &resp);
    uint32_t nv_id = get32(nvbuf + 4);
    PC_ASSERT(nv_id != 0, "NVMAP_GET_ID");

    put32(nvbuf + 0, nv_id);
    put32(nvbuf + 4, 0);
    put32(scalar + 4, 0xc0080103u); /* FROM_ID */
    nv.handler(&nv, &req, &resp);
    PC_EQ_U64(get32(nvbuf + 4), nv_handle, "NVMAP_FROM_ID roundtrip");

    put32(nvbuf + 0, nv_handle);
    put32(nvbuf + 4, 1); /* size param */
    put32(nvbuf + 8, 0);
    put32(scalar + 4, 0xc00c0109u); /* PARAM */
    req.x[0].size = 0xc; req.c[0].size = 0xc;
    nv.handler(&nv, &req, &resp);
    PC_EQ_HEX(get32(nvbuf + 8), 0x4000u, "NVMAP_PARAM size");

    memset(nvbuf, 0, 0x18);
    put32(nvbuf + 0, nv_handle);
    put32(scalar + 4, 0xc0180105u); /* FREE */
    req.x[0].size = 0x18; req.c[0].size = 0x18;
    nv.handler(&nv, &req, &resp);
    PC_EQ_HEX(get64(nvbuf + 8), nv_addr, "NVMAP_FREE returned addr");

    /* SUBMIT_GPFIFO syncpoint increment */
    uint8_t *sub = mem + 0x500;
    memset(sub, 0, 0x40);
    put32(sub + 0xc, 0x102u); /* FENCE_INCREMENT (2) | INCREMENT_VALUE (0x100) */
    put32(sub + 0x14, 5u);    /* +5 */
    put32(scalar + 4, 0xc0404808u);
    req = (IpcReq){.cmd = 1, .data = scalar, .data_size = 12,
                   .x = {{0x7240000500ull, 0x40}}, .nx = 1,
                   .c = {{0x7240000500ull, 0x40}}, .nc = 1};
    resp = (IpcResp){0};
    nv.handler(&nv, &req, &resp);
    uint32_t sp1 = get32(sub + 0x14);
    PC_EQ_U64(sp1, 1 + 2 + 5, "SUBMIT_GPFIFO syncpoint incremented by 2+5");
    PC_EQ_U64(get32(sub + 0xc), 0, "flags cleared on reply");

    /* 0xc0104817 GetErrorNotification */
    uint8_t *notif = mem + 0x600;
    memset(notif, 0, 0x10);
    put32(scalar + 4, 0xc0104817u);
    req.x[0] = (IpcBuf){0x7240000600ull, 0x10};
    req.c[0] = (IpcBuf){0x7240000600ull, 0x10};
    resp = (IpcResp){0};
    nv.handler(&nv, &req, &resp);
    uint16_t err16 = 0;
    memcpy(&err16, notif + 0xe, 2);
    PC_EQ_U64(err16, 1, "0xc0104817 sets non-zero error notif u16 at +0xe");

    /* QueryEvent & Close */
    uint8_t qev[8];
    put32(qev, fd); put32(qev + 4, 1);
    req = (IpcReq){.cmd = 4, .data = qev, .data_size = 8};
    resp = (IpcResp){0};
    nv.handler(&nv, &req, &resp);
    PC_EQ_INT(resp.ncopy, 1, "QueryEvent copy handle");
    KObject *ev = handle_get(resp.copy_handles[0]);
    PC_ASSERT(ev && ev->signaled, "QueryEvent signaled");

    req = (IpcReq){.cmd = 2, .data = (const uint8_t *)&fd, .data_size = 4};
    resp = (IpcResp){0};
    nv.handler(&nv, &req, &resp);
    PC_EQ_U64(resp.result, 0, "nvdrv Close");

    munmap(mem, 0x2000);
}

/* ------------------------------------------------------------------ vi.c */

PC_TEST(core_hle, os_vi_manager_display_layer_and_resolution) {
    Service *vim = vi_manager_service_new();
    PC_ASSERT(vim != NULL, "vi_manager_service_new");

    IpcReq req = {.cmd = 1};
    IpcResp resp = {0};
    vim->handler(vim, &req, &resp);
    PC_EQ_U64(resp.result, 0, "GetDisplayService");
    PC_EQ_INT(resp.nobjects, 1, "returned IApplicationDisplayService");
    Service *disp = resp.objects[0];

    /* OpenDisplay valid & invalid */
    uint8_t dname[0x40] = {0};
    memcpy(dname, "Default", 8);
    req = (IpcReq){.cmd = 1010, .data = dname, .data_size = sizeof dname};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_U64(resp.result, 0, "OpenDisplay('Default')");
    PC_EQ_U64(get64(resp.data), 1, "DisplayId == 1");

    memcpy(dname, "BogusDisp", 10);
    req = (IpcReq){.cmd = 1010, .data = dname, .data_size = sizeof dname};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(2, 6001), "OpenDisplay invalid -> VI_INVALID_ARGUMENT");

    /* OpenLayer (cmd 2020) Parcel */
    uint8_t args[0x50] = {0};
    memcpy(args, "Default", 8);
    uint8_t parcel[0x80];
    memset(parcel, 0xA5, sizeof parcel);
    req = (IpcReq){.cmd = 2020, .data = args, .data_size = sizeof args,
                   .b = {{(uint64_t)(uintptr_t)parcel, sizeof parcel}}, .nb = 1};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_U64(resp.result, 0, "OpenLayer('Default')");
    PC_EQ_U64(get64(resp.data), 60, "OpenLayer parcel size == 60");
    PC_EQ_U64(get32(parcel + 0), 40, "ViParcelHeader data_size");
    PC_EQ_U64(get32(parcel + 4), 16, "ViParcelHeader data_offset");
    PC_EQ_U64(get32(parcel + 16), 2, "ViNativeWindow magic");
    PC_EQ_STR((const char *)(parcel + 40), "dispdrv", "binder service name");
    PC_EQ_HEX(parcel[60], 0xA5u, "trailing bytes untouched");

    /* DisplayHandle (0), DisplayLogicalResolution (1), DisplayResolution (2), DisplayMode (3) */
    req = (IpcReq){.cmd = 0}; resp = (IpcResp){0}; disp->handler(disp, &req, &resp);
    PC_EQ_U64(get64(resp.data), 1, "GetDisplayHandle");
    req = (IpcReq){.cmd = 1}; resp = (IpcResp){0}; disp->handler(disp, &req, &resp);
    PC_EQ_U64(get32(resp.data + 0), 1280, "GetDisplayLogicalResolution width");
    PC_EQ_U64(get32(resp.data + 4), 720, "GetDisplayLogicalResolution height");
    req = (IpcReq){.cmd = 2}; resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_U64(get32(resp.data + 0), 1280, "GetDisplayResolution width");
    PC_EQ_U64(get32(resp.data + 4), 720, "GetDisplayResolution height");
    req = (IpcReq){.cmd = 3}; resp = (IpcResp){0}; disp->handler(disp, &req, &resp);
    PC_EQ_U64(get32(resp.data), 0, "GetDisplayMode");

    /* vi:m cmd 2 (GetDisplayServiceWithProxyNameExchange) */
    req = (IpcReq){.cmd = 2}; resp = (IpcResp){0}; vim->handler(vim, &req, &resp);
    PC_EQ_INT(resp.nobjects, 1, "GetDisplayServiceWithProxyNameExchange");
    free((void *)resp.objects[0]->name);
    free(resp.objects[0]);

    free((void *)disp->name);
    free(disp);
    free((void *)vim->name);
    free(vim);
}

/* ------------------------------------------------------------------ binder.c */

#define BINDER_TRANSACT_ADDR       0x7002422e9cull
#define PARCEL_WRITE_I32_ADDR      0x700249b294ull
#define PARCEL_READ_I32_ADDR       0x700249cf84ull
#define PARCEL_READ_STRING_ADDR    0x700242d078ull
#define HEAP_NEW_ADDR              0x700249b7e4ull
#define PARCEL_WRITE_FLAT_ADDR     0x700249ad34ull
#define PARCEL_SET_POS_ADDR        0x700249c454ull
#define FENCE_CTOR_ADDR            0x7002454940ull
#define GRAPHIC_BUFFER_CTOR_ADDR   0x7002454fb0ull
#define ALLOCATOR_ALLOC_ADDR       0x700249b844ull
#define ALLOCATOR_GET_INSTANCE     0x7002455eb8ull
#define GRAPHIC_BUFFER_VTABLE_GOT  0x7002564748ull

static int32_t g_b_written[8];
static unsigned g_b_wcount;
static unsigned g_b_flat_count;
static unsigned g_b_rewind_count;
static int32_t g_b_read_vals[] = {0, 1280, 720, 1, 0};
static unsigned g_b_ridx;

static void b_write_i32(Cpu *c) { g_b_written[g_b_wcount++] = (int32_t)c->x[1]; c->x[0] = 0; }
static void b_read_str(Cpu *c) { *(uint32_t *)(uintptr_t)c->x[1] = 1; c->x[0] = 0x7240005000ull; }
static void b_read_i32(Cpu *c) { c->x[0] = (uint64_t)(int64_t)g_b_read_vals[g_b_ridx++]; }
static void b_heap_new(Cpu *c) { c->x[0] = c->x[0] == 8 ? 0x7241003000ull : 0x7241004000ull; }
static void b_fence_ctor(Cpu *c) { c->x[0] = 0; }
static void b_gb_ctor(Cpu *c) { c->x[0] = 0; }
static void b_alloc_inst(Cpu *c) { c->x[0] = 0x7241009000ull; }
static void b_write_flat(Cpu *c) { (void)c; g_b_flat_count++; c->x[0] = 0; }
static void b_set_pos(Cpu *c) { (void)c; g_b_rewind_count++; c->x[0] = 0; }

static void b_alloc(Cpu *c) {
    *(uint64_t *)(uintptr_t)c->x[5] = 0x7241006000ull;
    *(int32_t *)(uintptr_t)c->x[6] = -1;
    uint32_t *h = (uint32_t *)(uintptr_t)0x7241006000ull;
    h[0] = 12; h[1] = 0; h[2] = 0x51u;
    *(uint64_t *)(uintptr_t)(0x7241006000ull + 0x148) = 0x724100a000ull;
    *(uint64_t *)(uintptr_t)(0x724100a000ull + 0x48) = 0x7241010000ull;
    c->x[0] = 0;
}

static void setup_binder_mocks(void) {
    void *m1 = mmap((void *)0x7002564000ull, 0x1000, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    PC_ASSERT(m1 != MAP_FAILED, "mmap GOT page");
    *(uint64_t *)(uintptr_t)GRAPHIC_BUFFER_VTABLE_GOT = 0x7002550000ull;

    void *m2 = mmap((void *)0x7241000000ull, 0x10000 + 1280 * 720 * 4, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    PC_ASSERT(m2 != MAP_FAILED, "mmap binder arena");
    memset((void *)0x7241010000ull, 0xA5, 1280 * 720 * 4);

    dispatch_override(BINDER_TRANSACT_ADDR, hle_binder_transact);
    dispatch_override(PARCEL_WRITE_I32_ADDR, b_write_i32);
    dispatch_override(PARCEL_READ_I32_ADDR, b_read_i32);
    dispatch_override(PARCEL_READ_STRING_ADDR, b_read_str);
    dispatch_override(HEAP_NEW_ADDR, b_heap_new);
    dispatch_override(FENCE_CTOR_ADDR, b_fence_ctor);
    dispatch_override(GRAPHIC_BUFFER_CTOR_ADDR, b_gb_ctor);
    dispatch_override(ALLOCATOR_GET_INSTANCE, b_alloc_inst);
    dispatch_override(ALLOCATOR_ALLOC_ADDR, b_alloc);
    dispatch_override(PARCEL_WRITE_FLAT_ADDR, b_write_flat);
    dispatch_override(PARCEL_SET_POS_ADDR, b_set_pos);
}

PC_TEST_FORK(core_hle, os_binder_dequeue_request_and_unknown) {
    setup_binder_mocks();
    g_b_wcount = g_b_flat_count = g_b_rewind_count = g_b_ridx = 0;

    /* DEQUEUE_BUFFER (3) */
    Cpu c = {0};
    c.x[1] = 3; c.x[2] = 0x7241001000ull; c.x[3] = 0x7241002000ull;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&c);
    PC_EQ_U64(c.x[0], 0, "DEQUEUE_BUFFER returns 0");
    PC_EQ_U64(g_b_wcount, 3, "DEQUEUE wrote 3 ints");
    PC_EQ_INT(g_b_written[0], 0, "slot 0");
    PC_EQ_INT(g_b_written[1], 1, "hasFence 1");
    PC_EQ_INT(g_b_written[2], 0, "status 0");
    PC_EQ_U64(g_b_rewind_count, 1, "reply rewound");

    /* REQUEST_BUFFER (1) */
    g_b_wcount = 0;
    c.x[1] = 1; c.x[2] = 0x7241001000ull; c.x[3] = 0x7241002000ull;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&c);
    PC_EQ_U64(c.x[0], 0, "REQUEST_BUFFER returns 0");
    PC_EQ_INT(g_b_written[0], 1, "hasGraphicBuffer 1");
    PC_EQ_INT(g_b_written[1], 0, "status 0");
    PC_EQ_HEX(*(uint8_t *)(uintptr_t)0x7241010000ull, 0, "pixels zeroed at alloc");

    /* Unknown transaction code -> DEAD_OBJECT (0xffffffe0) */
    c.x[1] = 99;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&c);
    PC_EQ_HEX((uint32_t)c.x[0], 0xffffffe0u, "unknown binder code -> DEAD_OBJECT");
}

/* ------------------------------------------------------------------ Bug Probes (PC_XFAIL) */

PC_XFAIL(core_hle, am_storage_accessor_oob_offset_underflow, "BUG-CORE-011",
         "IStorageAccessor Read/Write underflows (st->size - off) on OOB/negative offsets") {
    reset_test_handles();
    Service *applet_oe = service_lookup("appletOE");
    IpcReq req = {.cmd = 0}; IpcResp resp = {0};
    applet_oe->handler(applet_oe, &req, &resp);
    Service *proxy = resp.objects[0];
    req = (IpcReq){.cmd = 20}; resp = (IpcResp){0}; proxy->handler(proxy, &req, &resp);
    Service *af = resp.objects[0];
    uint32_t kind = 2;
    req = (IpcReq){.cmd = 1, .data = (const uint8_t *)&kind, .data_size = 4};
    resp = (IpcResp){0};
    af->handler(af, &req, &resp);
    Service *storage = resp.objects[0];
    req = (IpcReq){.cmd = 0}; resp = (IpcResp){0}; storage->handler(storage, &req, &resp);
    Service *acc = resp.objects[0];

    volatile uint8_t out[16] = {0};
    int64_t oob_off = 0x1000; /* > st->size (0x88) -> unsigned underflow in st->size - off */
    req = (IpcReq){.cmd = 11, .data = (const uint8_t *)&oob_off, .data_size = 8,
                   .b = {{(uint64_t)(uintptr_t)out, sizeof out}}, .nb = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_ASSERT(resp.result != 0 && out[0] == 0,
              "IStorageAccessor::Read must reject OOB offset instead of underflowing");
}

PC_XFAIL(core_hle, am_lm_rejects_short_packet_under_0x18, "BUG-CORE-012",
         "lm_logger advances pointer past 0x18 without checking b->size >= 0x18 and returns 0") {
    reset_test_handles();
    Service *lm = service_lookup("lm");
    IpcReq req = {.cmd = 0}; IpcResp resp = {0};
    lm->handler(lm, &req, &resp);
    Service *logger = resp.objects[0];

    uint8_t tiny[4] = {1, 2, 3, 4};
    req = (IpcReq){.cmd = 0, .a = {{(uint64_t)(uintptr_t)tiny, sizeof tiny}}, .na = 1};
    resp = (IpcResp){0};
    logger->handler(logger, &req, &resp);
    PC_ASSERT(resp.result != 0, "lm_logger must return error on truncated <0x18 packet");
}

PC_XFAIL(core_hle, am_library_applet_creator_not_generic_ok, "BUG-CORE-013",
         "ILibraryAppletCreator uses generic_ok stub returning 0 without object or error") {
    reset_test_handles();
    Service *applet_oe = service_lookup("appletOE");
    IpcReq req = {.cmd = 0}; IpcResp resp = {0};
    applet_oe->handler(applet_oe, &req, &resp);
    Service *proxy = resp.objects[0];

    req = (IpcReq){.cmd = 11}; resp = (IpcResp){0}; /* ILibraryAppletCreator */
    proxy->handler(proxy, &req, &resp);
    Service *lac = resp.objects[0];

    req = (IpcReq){.cmd = 0}; resp = (IpcResp){0}; /* CreateLibraryApplet */
    lac->handler(lac, &req, &resp);
    PC_ASSERT(resp.nobjects > 0 || resp.result != 0,
              "CreateLibraryApplet must return ILibraryAppletAccessor or an error, not silent ok");
}

PC_XFAIL(core_hle, set_rejects_unknown_cmd_and_byte_size_hazard, "BUG-CORE-014",
         "set_impl silently returns 0 on unknown cmds and treats C-buffer byte size as element count") {
    Service svc = {.name = "set", .handler = set_impl};

    /* Unknown command 999 silently returns 0 */
    IpcReq req = {.cmd = 999};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);
    PC_ASSERT(resp.result != 0, "set unknown command must return error instead of 0");
}

PC_XFAIL(core_hle, set_c_buffer_byte_size_vs_element_count, "BUG-CORE-015",
         "set_impl treats req->c[0].size (bytes in IPC descriptor) as 8-byte element count") {
    Service svc = {.name = "set", .handler = set_impl};
    /* A 16-byte buffer holds at most 2 LanguageCodes, yet size=16 causes 15*8=120 bytes written */
    uint8_t buf[128];
    memset(buf, 0xCC, sizeof buf);
    IpcReq req = {.cmd = 1, .c = {{(uint64_t)(uintptr_t)buf, 16}}, .nc = 1};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_HEX(buf[16], 0xCCu, "set_impl must not write past 16-byte buffer");
}

PC_XFAIL(core_hle, nvdrv_unknown_cmd_and_ioctl_return_error, "BUG-CORE-016",
         "nvdrv silently returns result=0 / NvResult=Success on unknown commands and ioctls") {
    Service nv = {.name = "nvdrv", .handler = nvdrv_impl};
    IpcReq req = {.cmd = 999};
    IpcResp resp = {0};
    nv.handler(&nv, &req, &resp);
    PC_ASSERT(resp.result != 0, "nvdrv unknown command must fail instead of returning 0");
}

PC_XFAIL(core_hle, nvdrv_nvmap_overflow_over_256_reports_error, "BUG-CORE-017",
         "nvmap_create silently returns handle 0 with NvResult=Success when >256 objects allocated") {
    uint8_t *mem = mmap((void *)0x7242000000ull, 0x1000, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    PC_ASSERT(mem != MAP_FAILED, "mmap nvmap overflow buf");

    Service nv = {.name = "nvdrv", .handler = nvdrv_impl};
    uint8_t scalar[12] = {0};
    put32(scalar + 4, 0xc0080101u); /* NVDRV_IOCTL_NVMAP_CREATE */

    for (unsigned i = 0; i < 257; i++) {
        put32(mem + 0, 0x1000);
        put32(mem + 4, 0);
        IpcReq req = {.cmd = 1, .data = scalar, .data_size = 12,
                      .x = {{0x7242000000ull, 8}}, .nx = 1,
                      .c = {{0x7242000000ull, 8}}, .nc = 1};
        IpcResp resp = {0};
        nv.handler(&nv, &req, &resp);
        if (i == 256) {
            uint32_t nv_res = get32(resp.data);
            uint32_t h = get32(mem + 4);
            PC_ASSERT(resp.result != 0 || nv_res != 0 || h != 0,
                      "257th nvmap create must either succeed with non-zero handle or return error");
        }
    }
    munmap(mem, 0x1000);
}

PC_XFAIL(core_hle, vi_u_and_vi_s_not_silent_zero_stubs, "BUG-CORE-018",
         "vi:u and vi:s silently return 0 with 0 objects on GetDisplayService") {
    Service *viu = service_lookup("vi:u");
    PC_ASSERT(viu != NULL, "vi:u registered");
    IpcReq req = {.cmd = 1};
    IpcResp resp = {0};
    viu->handler(viu, &req, &resp);
    PC_ASSERT(resp.nobjects > 0 || resp.result != 0,
              "vi:u GetDisplayService must return IApplicationDisplayService or error");
}

PC_XFAIL(core_hle, binder_queue_buffer_returns_zero, "BUG-CORE-019",
         "hle_binder_transact leaves err=-1 on QUEUE_BUFFER (code 7) and returns DEAD_OBJECT (0xffffffe0)") {
    setup_binder_mocks();
    Cpu c = {0};
    c.x[1] = 7; /* QUEUE_BUFFER */
    c.x[2] = 0x7241001000ull;
    c.x[3] = 0x7241002000ull;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&c);
    PC_EQ_HEX((uint32_t)c.x[0], 0u, "QUEUE_BUFFER must return NO_ERROR (0), not DEAD_OBJECT");
}

PC_MAIN()
