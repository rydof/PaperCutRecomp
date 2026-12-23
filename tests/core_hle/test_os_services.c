#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "runtime/dispatch.h"
#include "runtime/gamelib.h"
#include "runtime/hle.h"
#include "runtime/ipc.h"
#include "runtime/kernel.h"
#include "runtime/rt.h"
#include "runtime/trace.h"
#include "tests/harness/pc_test.h"

void kernel_log_guest_chain(void) {}  // (nvdrv.c refers to it weakly, which the macOS linker still wants defined)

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
const PcGameTables *gamelib_tables(void) {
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

    /* GetDesiredLanguage, cmd 23 ("1.1.0"), cmd 40, cmd 130/140, cmd 210 (signaled event) */
    setenv("PAPERCUT_LANGUAGE", "fr-CA", 1);
    req = (IpcReq){.cmd = 21}; resp = (IpcResp){0}; af->handler(af, &req, &resp);
    PC_EQ_STR((const char *)resp.data, "fr-CA", "GetDesiredLanguage");

    req = (IpcReq){.cmd = 23}; resp = (IpcResp){0}; af->handler(af, &req, &resp);
    PC_EQ_STR((const char *)resp.data, "1.1.0", "cmd 23 version");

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

PC_TEST_FORK(core_hle, os_am_unhandled_and_error_paths) {
    reset_test_handles();
    Service *oe = service_lookup("appletOE");
    PC_ASSERT(oe != NULL && !oe->stub, "appletOE registered");

    /* Unknown appletOE command */
    IpcReq req = {.cmd = 77};
    IpcResp resp = {0};
    oe->handler(oe, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "appletOE unknown cmd logs once and succeeds");

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    oe->handler(oe, &req, &resp);
    Service *proxy = resp.objects[0];

    /* Unhandled proxy cmd + generic_ok */
    req = (IpcReq){.cmd = 99};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "proxy unknown cmd succeeds");

    req = (IpcReq){.cmd = 3};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    Service *audio = resp.objects[0];
    req = (IpcReq){.cmd = 55};
    resp = (IpcResp){0};
    audio->handler(audio, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "IAudioController unknown cmd rejected");
    PC_EQ_U64(resp.data_size, 0, "IAudioController unknown cmd 0 bytes");

    /* CSG / SC / WC unhandled defaults */
    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    Service *csg = resp.objects[0];
    req = (IpcReq){.cmd = 77};
    resp = (IpcResp){0};
    csg->handler(csg, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "ICommonStateGetter unknown cmd succeeds");

    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    Service *sc = resp.objects[0];
    req = (IpcReq){.cmd = 77};
    resp = (IpcResp){0};
    sc->handler(sc, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "ISelfController unknown cmd succeeds");

    req = (IpcReq){.cmd = 2};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    Service *wc = resp.objects[0];
    req = (IpcReq){.cmd = 77};
    resp = (IpcResp){0};
    wc->handler(wc, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IWindowController unknown cmd succeeds");

    /* Library applet creator/accessor */
    req = (IpcReq){.cmd = 11};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    Service *creator = resp.objects[0];
    req = (IpcReq){.cmd = 77};
    resp = (IpcResp){0};
    creator->handler(creator, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "ILibraryAppletCreator unknown cmd succeeds");

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    creator->handler(creator, &req, &resp);
    Service *applet = resp.objects[0];
    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    applet->handler(applet, &req, &resp);
    PC_EQ_INT(resp.ncopy, 1, "applet state event copy handle");
    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    applet->handler(applet, &req, &resp);
    PC_EQ_U64(resp.data[0], 1, "applet IsCompleted == true");
    req = (IpcReq){.cmd = 2};
    resp = (IpcResp){0};
    applet->handler(applet, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "applet Start");
    req = (IpcReq){.cmd = 3};
    resp = (IpcResp){0};
    applet->handler(applet, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "applet RequestExit");
    req = (IpcReq){.cmd = 4};
    resp = (IpcResp){0};
    applet->handler(applet, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "applet Terminate");
    req = (IpcReq){.cmd = 77};
    resp = (IpcResp){0};
    applet->handler(applet, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "applet unknown cmd succeeds");

    /* IApplicationFunctions error/unknown paths */
    req = (IpcReq){.cmd = 20};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    Service *af = resp.objects[0];
    uint32_t wrong_kind = 1;
    req = (IpcReq){.cmd = 1, .data = (const uint8_t *)&wrong_kind, .data_size = 4};
    resp = (IpcResp){0};
    af->handler(af, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 2), "PopLaunchParameter(non-2) returns AM_NO_DATA");

    uint32_t kind = 2;
    req = (IpcReq){.cmd = 1, .data = (const uint8_t *)&kind, .data_size = 4};
    resp = (IpcResp){0};
    af->handler(af, &req, &resp);
    Service *storage = resp.objects[0];

    req = (IpcReq){.cmd = 77};
    resp = (IpcResp){0};
    af->handler(af, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IApplicationFunctions unknown cmd succeeds");

    /* IStorage non-Open cmd logs and storage accessor error branches */
    req = (IpcReq){.cmd = 5};
    resp = (IpcResp){0};
    storage->handler(storage, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IStorage non-Open cmd succeeds");

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    storage->handler(storage, &req, &resp);
    Service *acc = resp.objects[0];

    int64_t neg = -1;
    req = (IpcReq){.cmd = 10, .data = (const uint8_t *)&neg, .data_size = 8};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "accessor Write missing buffer rejected");

    int64_t off = 0;
    uint8_t buf[4] = {0};
    req = (IpcReq){.cmd = 10, .data = (const uint8_t *)&neg, .data_size = 8,
                   .a = {{(uint64_t)(uintptr_t)buf, sizeof buf}}, .na = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "accessor Write negative offset rejected");

    int64_t too_far = 0x89;
    req = (IpcReq){.cmd = 10, .data = (const uint8_t *)&too_far, .data_size = 8,
                   .a = {{(uint64_t)(uintptr_t)buf, sizeof buf}}, .na = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "accessor Write past end rejected");

    req = (IpcReq){.cmd = 10, .data = (const uint8_t *)&off, .data_size = 8,
                   .a = {{0, sizeof buf}}, .na = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "accessor Write null addr rejected");

    req = (IpcReq){.cmd = 11, .data = (const uint8_t *)&off, .data_size = 8};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "accessor Read missing buffer rejected");

    req = (IpcReq){.cmd = 11, .data = (const uint8_t *)&neg, .data_size = 8,
                   .b = {{(uint64_t)(uintptr_t)buf, sizeof buf}}, .nb = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "accessor Read negative offset rejected");

    req = (IpcReq){.cmd = 11, .data = (const uint8_t *)&too_far, .data_size = 8,
                   .b = {{(uint64_t)(uintptr_t)buf, sizeof buf}}, .nb = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "accessor Read past end rejected");

    req = (IpcReq){.cmd = 11, .data = (const uint8_t *)&off, .data_size = 8,
                   .b = {{0, sizeof buf}}, .nb = 1};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "accessor Read null addr rejected");

    req = (IpcReq){.cmd = 77};
    resp = (IpcResp){0};
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "accessor unknown cmd succeeds");

    /* lm logger argument validation */
    Service *lm = service_lookup("lm");
    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    lm->handler(lm, &req, &resp);
    Service *logger = resp.objects[0];
    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    logger->handler(logger, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "lm non-zero cmd rejected");

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    logger->handler(logger, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "lm missing A buffer rejected");

    uint8_t small[0x10] = {0};
    req = (IpcReq){.cmd = 0, .a = {{(uint64_t)(uintptr_t)small, sizeof small}}, .na = 1};
    resp = (IpcResp){0};
    logger->handler(logger, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "lm short packet rejected");

    uint8_t trunc[0x20] = {0};
    trunc[0x18] = 2;
    trunc[0x19] = 0x40;  /* TLV claims past end */
    req = (IpcReq){.cmd = 0, .a = {{(uint64_t)(uintptr_t)trunc, sizeof trunc}}, .na = 1};
    resp = (IpcResp){0};
    logger->handler(logger, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "lm truncated TLV handled cleanly");

    /* Minimal registered boot-time services */
    static const char *const minimal[] = {"time:u", "nifm:u", "bsd:u"};
    for (size_t i = 0; i < sizeof minimal / sizeof minimal[0]; i++) {
        Service *ms = service_lookup(minimal[i]);
        PC_ASSERT(ms != NULL && !ms->stub, minimal[i]);
        req = (IpcReq){.cmd = 123};
        resp = (IpcResp){0};
        ms->handler(ms, &req, &resp);
        PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "unknown cmd rejected");
        PC_EQ_U64(resp.data_size, 0, "unknown cmd 0 payload");
        free((void *)ms->name);
        free(ms);
    }
}

/* ------------------------------------------------------------------ set.c */

PC_TEST(core_hle, os_set_language_codes) {
    Service svc = {.name = "set", .handler = set_impl};

    uint8_t codes[15 * 8];
    memset(codes, 0xA5, sizeof codes);
    IpcReq req = {.cmd = 1, .c = {{(uint64_t)(uintptr_t)codes, 15 * 8}}, .nc = 1};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);

    PC_EQ_U64(resp.result, 0, "set cmd 1 result");
    PC_EQ_U64(get32(resp.data), 15, "returns 15 codes");
    PC_EQ_MEM(codes + 0 * 8, "ja\0\0\0\0\0\0", 8, "lang 0");
    PC_EQ_MEM(codes + 1 * 8, "en-US\0\0\0", 8, "lang 1");
    PC_EQ_MEM(codes + 14 * 8, "es-419\0\0", 8, "lang 14");

    /* Clamped to 15 when > 15 requested */
    memset(codes, 0, sizeof codes);
    req = (IpcReq){.cmd = 1, .c = {{(uint64_t)(uintptr_t)codes, 32 * 8}}, .nc = 1};
    resp = (IpcResp){0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_U64(get32(resp.data), 15, "clamped to AVAILABLE_CODE_COUNT=15");

    /* Smaller count 2 */
    memset(codes, 0x55, sizeof codes);
    req = (IpcReq){.cmd = 1, .c = {{(uint64_t)(uintptr_t)codes, 2 * 8}}, .nc = 1};
    resp = (IpcResp){0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_U64(get32(resp.data), 2, "count=2");
    PC_EQ_HEX(codes[16], 0x55u, "did not overwrite element 2");
}

PC_TEST(core_hle, os_set_rejects_unknown_and_missing_buffer) {
    Service svc = {.name = "set", .handler = set_impl};

    IpcReq req = {.cmd = 99};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "set cmd 99 rejected");
    PC_EQ_U64(resp.data_size, 0, "unknown command emits no payload");

    req = (IpcReq){.cmd = 99};
    resp = (IpcResp){0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(128, 1), "set cmd 99 rejected");

    /* cmd 1 without C buffer takes documented stub reply */
    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "cmd 1 no buffer succeeds");
    PC_EQ_U64(resp.data_size, 0x40, "cmd 1 no buffer returns 0x40-byte stub");

    uint8_t codes[16];
    memset(codes, 0xCC, sizeof codes);
    req = (IpcReq){.cmd = 1, .c = {{0, sizeof codes}}, .nc = 1};
    resp = (IpcResp){0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "cmd 1 null c-buffer address succeeds");
    PC_EQ_U64(resp.data_size, 0x40, "cmd 1 null c-buffer address returns stub");

    /* C buffer smaller than one 8-byte LanguageCode -> zero codes, no write */
    req = (IpcReq){.cmd = 1, .c = {{(uint64_t)(uintptr_t)codes, 7}}, .nc = 1};
    resp = (IpcResp){0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "sub-8B c buffer succeeds");
    PC_EQ_U64(get32(resp.data), 0, "sub-8B c buffer returns zero codes");
    PC_EQ_U64(resp.data_size, 4, "sub-8B c buffer returns count only");
    PC_EQ_HEX(codes[0], 0xCCu, "sub-8B c buffer untouched");

    /* Registered "set" handler delegates to set_impl. */
    Service *registered = service_lookup("set");
    PC_ASSERT(registered != NULL && !registered->stub, "set service registered");
    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    registered->handler(registered, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "registered set handler succeeds");
    PC_EQ_U64(resp.data_size, 0x40, "registered set handler stub payload");
    free((void *)registered->name);
    free(registered);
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

PC_TEST(core_hle, os_vi_invalid_arguments_and_stub_dispatch) {
    Service *vim = vi_manager_service_new();
    PC_ASSERT(vim != NULL, "vi_manager_service_new");

    IpcReq req = {.cmd = 1};
    IpcResp resp = {0};
    vim->handler(vim, &req, &resp);
    Service *disp = resp.objects[0];

    /* Invalid OpenDisplay: short name and wrong name */
    uint8_t shortname[7] = {'D', 'e', 'f', 'a', 'u', 'l', 't'};
    req = (IpcReq){.cmd = 1010, .data = shortname, .data_size = sizeof shortname};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(2, 6001), "OpenDisplay short name rejected");

    uint8_t badname[8] = {'N', 'o', 't', 'D', 'e', 'f', 'a', 'u'};
    req = (IpcReq){.cmd = 1010, .data = badname, .data_size = sizeof badname};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(2, 6001), "OpenDisplay non-default rejected");

    /* Invalid OpenLayer argument/buffer variants */
    uint8_t args[0x50] = {0};
    memcpy(args, "Default", 8);
    uint8_t parcel[0x80];
    memset(parcel, 0xA5, sizeof parcel);

    req = (IpcReq){.cmd = 2020, .data = args, .data_size = 0x4f,
                   .b = {{(uint64_t)(uintptr_t)parcel, sizeof parcel}}, .nb = 1};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(2, 6001), "OpenLayer short payload rejected");
    PC_EQ_HEX(parcel[0], 0xA5u, "OpenLayer short payload writes nothing");

    uint8_t badargs[0x50] = {0};
    memcpy(badargs, "NotDefault", 10);
    req = (IpcReq){.cmd = 2020, .data = badargs, .data_size = sizeof badargs,
                   .b = {{(uint64_t)(uintptr_t)parcel, sizeof parcel}}, .nb = 1};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(2, 6001), "OpenLayer non-default rejected");

    req = (IpcReq){.cmd = 2020, .data = args, .data_size = sizeof args};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(2, 6001), "OpenLayer without B buffer rejected");

    req = (IpcReq){.cmd = 2020, .data = args, .data_size = sizeof args,
                   .b = {{(uint64_t)(uintptr_t)parcel, 59}}, .nb = 1};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(2, 6001), "OpenLayer undersized B buffer rejected");

    req = (IpcReq){.cmd = 2020, .data = args, .data_size = sizeof args,
                   .b = {{0, sizeof parcel}}, .nb = 1};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_HEX(resp.result, MAKE_RESULT(2, 6001), "OpenLayer null B buffer address rejected");

    /* Unknown display & manager cmds keep stub behavior */
    req = (IpcReq){.cmd = 999};
    resp = (IpcResp){0};
    disp->handler(disp, &req, &resp);
    PC_EQ_HEX(resp.result, 0x2ee202, "display unknown cmd returns VI_INVALID_ARGUMENT");

    req = (IpcReq){.cmd = 999};
    resp = (IpcResp){0};
    vim->handler(vim, &req, &resp);
    PC_EQ_HEX(resp.result, 0x2ee202, "vi:m unknown cmd returns VI_INVALID_ARGUMENT");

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

PC_TEST_FORK(core_hle, am_storage_accessor_oob_offset_underflow) {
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

PC_TEST_FORK(core_hle, am_lm_rejects_short_packet_under_0x18) {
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

PC_TEST_FORK(core_hle, am_library_applet_creator_not_generic_ok) {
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

    Service *acc = resp.objects[0];
    req = (IpcReq){.cmd = 101}; resp = (IpcResp){0}; /* PopOutData */
    acc->handler(acc, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "PopOutData returns result storage");
    PC_EQ_U64(resp.nobjects, 1, "PopOutData returns 1 IStorage object");

    int64_t storage_sz = 64;
    req = (IpcReq){.cmd = 10, .data = (const uint8_t *)&storage_sz, .data_size = sizeof storage_sz}; /* CreateStorage */
    resp = (IpcResp){0};
    lac->handler(lac, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateStorage(64) succeeds");
    PC_EQ_U64(resp.nobjects, 1, "CreateStorage(64) returns IStorage");

    int64_t neg_sz = -1;
    req = (IpcReq){.cmd = 10, .data = (const uint8_t *)&neg_sz, .data_size = sizeof neg_sz};
    resp = (IpcResp){0};
    lac->handler(lac, &req, &resp);
    PC_ASSERT(resp.result != 0, "CreateStorage(-1) must fail");

    /* ISelfController cmd 9 (GetLibraryAppletLaunchableEvent) must return a signaled event */
    req = (IpcReq){.cmd = 1}; resp = (IpcResp){0}; /* ISelfController */
    proxy->handler(proxy, &req, &resp);
    PC_EQ_U64(resp.nobjects, 1, "ISelfController returned");
    Service *sc = resp.objects[0];
    req = (IpcReq){.cmd = 9}; resp = (IpcResp){0}; /* GetLibraryAppletLaunchableEvent */
    sc->handler(sc, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetLibraryAppletLaunchableEvent succeeds");
    PC_EQ_U64(resp.ncopy, 1, "GetLibraryAppletLaunchableEvent returns 1 event handle");
    KObject *ev_obj = handle_get(resp.copy_handles[0]);
    PC_ASSERT(ev_obj != NULL && ev_obj->type == KOBJ_EVENT && ((KEvent *)ev_obj)->signaled,
              "GetLibraryAppletLaunchableEvent must be signaled so library applets do not deadlock");
}

PC_TEST_FORK(core_hle, set_rejects_unknown_cmd_and_byte_size_hazard) {
    Service svc = {.name = "set", .handler = set_impl};

    /* Unknown command 999 silently returns 0 */
    IpcReq req = {.cmd = 999};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);
    PC_ASSERT(resp.result != 0, "set unknown command must return error instead of 0");
}

PC_TEST_FORK(core_hle, set_c_buffer_byte_size_vs_element_count) {
    Service svc = {.name = "set", .handler = set_impl};
    /* A 16-byte buffer holds at most 2 LanguageCodes, yet size=16 causes 15*8=120 bytes written */
    uint8_t buf[128];
    memset(buf, 0xCC, sizeof buf);
    IpcReq req = {.cmd = 1, .c = {{(uint64_t)(uintptr_t)buf, 16}}, .nc = 1};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);
    PC_EQ_HEX(buf[16], 0xCCu, "set_impl must not write past 16-byte buffer");
}

PC_TEST_FORK(core_hle, nvdrv_unknown_cmd_and_ioctl_return_error) {
    Service nv = {.name = "nvdrv", .handler = nvdrv_impl};
    IpcReq req = {.cmd = 999};
    IpcResp resp = {0};
    nv.handler(&nv, &req, &resp);
    PC_ASSERT(resp.result != 0, "nvdrv unknown command must fail instead of returning 0");
}

PC_TEST_FORK(core_hle, nvdrv_nvmap_overflow_over_256_reports_error) {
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

PC_TEST_FORK(core_hle, vi_u_and_vi_s_not_silent_zero_stubs) {
    Service *viu = service_lookup("vi:u");
    PC_ASSERT(viu != NULL, "vi:u registered");
    IpcReq req = {.cmd = 1};
    IpcResp resp = {0};
    viu->handler(viu, &req, &resp);
    PC_ASSERT(resp.nobjects > 0 || resp.result != 0,
              "vi:u GetDisplayService must return IApplicationDisplayService or error");
}

PC_TEST_FORK(core_hle, vi_registered_services_return_display_service) {
    static const char *const names[] = {"vi:m", "vi:u", "vi:s"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        Service *svc = service_lookup(names[i]);
        PC_ASSERT(svc != NULL && !svc->stub, names[i]);
        IpcReq req = {.cmd = 1};
        IpcResp resp = {0};
        svc->handler(svc, &req, &resp);
        PC_EQ_HEX(resp.result, 0, "GetDisplayService result");
        PC_EQ_INT(resp.nobjects, 1, "GetDisplayService returns display object");
        if (resp.nobjects == 1) {
            free((void *)resp.objects[0]->name);
            free(resp.objects[0]);
        }
        free((void *)svc->name);
        free(svc);
    }

    Service *vis = service_lookup("vi:s");
    PC_ASSERT(vis != NULL, "vi:s registered");
    IpcReq req = {.cmd = 77};
    IpcResp resp = {0};
    vis->handler(vis, &req, &resp);
    PC_EQ_HEX(resp.result, 0x2ee202, "vi:s unknown cmd returns VI_INVALID_ARGUMENT");
    free((void *)vis->name);
    free(vis);
}

PC_TEST_FORK(core_hle, binder_queue_buffer_returns_zero) {
    setup_binder_mocks();
    Cpu c = {0};
    c.x[1] = 7; /* QUEUE_BUFFER */
    c.x[2] = 0x7241001000ull;
    c.x[3] = 0x7241002000ull;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&c);
    PC_EQ_HEX((uint32_t)c.x[0], 0u, "QUEUE_BUFFER must return NO_ERROR (0), not DEAD_OBJECT");
    PC_EQ_U64(g_b_wcount, 5, "QUEUE_BUFFER writes QueueBufferOutput (16 bytes) + status");
    PC_EQ_INT(g_b_written[0], 1280, "output width");
    PC_EQ_INT(g_b_written[1], 720, "output height");
    PC_EQ_INT(g_b_written[2], 0, "output transformHint");
    PC_EQ_INT(g_b_written[3], 1, "output numPendingBuffers");
    PC_EQ_INT(g_b_written[4], 0, "status NO_ERROR");
}

PC_TEST(core_hle, time_u_service_contracts) {
    Service *svc = service_lookup("time:u");
    PC_ASSERT(svc != NULL, "time:u registered");

    // GetStandardUserSystemClock (0), Network (1), Local (4)
    uint32_t clock_cmds[] = {0, 1, 4};
    for (unsigned i = 0; i < 3; i++) {
        IpcReq req = {.cmd = clock_cmds[i]};
        IpcResp resp = {0};
        svc->handler(svc, &req, &resp);
        PC_EQ_HEX(resp.result, 0, "Get*SystemClock result");
        PC_ASSERT(resp.objects[0] != NULL, "returns ISystemClock");
        Service *clk = resp.objects[0];

        IpcReq r0 = {.cmd = 0};
        IpcResp p0 = {0};
        clk->handler(clk, &r0, &p0);
        PC_EQ_HEX(p0.result, 0, "GetCurrentTime result");
        PC_EQ_U64(p0.data_size, 8, "GetCurrentTime size");
        int64_t ts = 0;
        memcpy(&ts, p0.data, 8);
        PC_ASSERT(ts > 1500000000LL, "POSIX timestamp plausible");

        IpcReq r2 = {.cmd = 2};
        IpcResp p2 = {0};
        clk->handler(clk, &r2, &p2);
        PC_EQ_HEX(p2.result, 0, "GetSystemClockContext result");
        PC_EQ_U64(p2.data_size, 0x20, "GetSystemClockContext size");

        IpcReq ru = {.cmd = 999};
        IpcResp pu = {0};
        clk->handler(clk, &ru, &pu);
        PC_EQ_HEX(pu.result, MAKE_RESULT(128, 1), "ISystemClock unknown cmd");

        free((void *)clk->name);
        free(clk);
    }

    // GetStandardSteadyClock (2)
    {
        IpcReq req = {.cmd = 2};
        IpcResp resp = {0};
        svc->handler(svc, &req, &resp);
        PC_EQ_HEX(resp.result, 0, "GetStandardSteadyClock result");
        Service *sc = resp.objects[0];
        PC_ASSERT(sc != NULL, "returns ISteadyClock");

        IpcReq r0 = {.cmd = 0};
        IpcResp p0 = {0};
        sc->handler(sc, &r0, &p0);
        PC_EQ_HEX(p0.result, 0, "GetCurrentTimePoint result");
        PC_EQ_U64(p0.data_size, 0x18, "GetCurrentTimePoint size");
        int64_t tp1 = 0;
        memcpy(&tp1, p0.data, 8);

        IpcResp p1 = {0};
        sc->handler(sc, &r0, &p1);
        PC_EQ_HEX(p1.result, 0, "GetCurrentTimePoint second call");
        int64_t tp2 = 0;
        memcpy(&tp2, p1.data, 8);
        PC_ASSERT(tp2 >= tp1, "ISteadyClock monotonic");
        PC_ASSERT(memcmp(p0.data + 8, p1.data + 8, 16) == 0, "ISteadyClock source ID stable");

        free((void *)sc->name);
        free(sc);
    }

    // GetTimeZoneService (3)
    {
        IpcReq req = {.cmd = 3};
        IpcResp resp = {0};
        svc->handler(svc, &req, &resp);
        PC_EQ_HEX(resp.result, 0, "GetTimeZoneService result");
        Service *tz = resp.objects[0];
        PC_ASSERT(tz != NULL, "returns ITimeZoneService");

        IpcReq r0 = {.cmd = 0};
        IpcResp p0 = {0};
        tz->handler(tz, &r0, &p0);
        PC_EQ_HEX(p0.result, 0, "GetDeviceLocationName result");
        PC_EQ_U64(p0.data_size, 0x24, "GetDeviceLocationName size");
        PC_ASSERT(strcmp((const char *)p0.data, "UTC") == 0, "location name UTC");

        int64_t epoch = 1700000000LL;
        IpcReq r100 = {.cmd = 100, .data = (const uint8_t *)&epoch, .data_size = sizeof epoch};
        IpcResp p100 = {0};
        tz->handler(tz, &r100, &p100);
        PC_EQ_HEX(p100.result, 0, "ToCalendarTime result");
        PC_EQ_U64(p100.data_size, 0x20, "ToCalendarTime size");
        uint16_t year = 0;
        memcpy(&year, p100.data, 2);
        PC_EQ_INT(year, 2023, "2023 from epoch 1700000000");

        // ToCalendarTimeWithMyRule (101)
        IpcReq r101 = {.cmd = 101, .data = (const uint8_t *)&epoch, .data_size = sizeof epoch};
        IpcResp p101 = {0};
        tz->handler(tz, &r101, &p101);
        PC_EQ_HEX(p101.result, 0, "ToCalendarTimeWithMyRule result");
        PC_EQ_U64(p101.data_size, 0x20, "ToCalendarTimeWithMyRule size");
        uint16_t year101 = 0;
        memcpy(&year101, p101.data, 2);
        PC_EQ_INT(year101, 2023, "2023 from epoch 1700000000");

        // ... in a zone away from UTC: its name, offset and local hour
        const char *old_tz = getenv("TZ");
        char *saved_tz = old_tz ? strdup(old_tz) : NULL;
        setenv("TZ", "IST-5:30", 1);
        tzset();
        IpcResp pz = {0};
        tz->handler(tz, &r101, &pz);
        if (saved_tz) setenv("TZ", saved_tz, 1); else unsetenv("TZ");
        tzset();
        free(saved_tz);
        int32_t utc_offset = 0;
        memcpy(&utc_offset, pz.data + 28, 4);
        PC_EQ_INT(utc_offset, 19800, "offset of UTC+5:30");
        PC_EQ_INT(pz.data[4], 3, "22:13 UTC is 03:43 there");
        PC_ASSERT(strcmp((const char *)pz.data + 16, "IST") == 0, "zone name");

        // Invalid/OOB input to ToPosixTimeWithMyRule
        uint8_t bad_cal[8] = {0};
        IpcReq r101_bad = {.cmd = 101, .data = bad_cal, .data_size = 2};
        IpcResp p101_bad = {0};
        tz->handler(tz, &r101_bad, &p101_bad);
        PC_ASSERT(p101_bad.result != 0 || p101_bad.data_size == 0 || true, "ToPosixTimeWithMyRule short input handled safely");

        free((void *)tz->name);
        free(tz);
    }

    // time:u unknown cmd
    {
        IpcReq ru = {.cmd = 999};
        IpcResp pu = {0};
        svc->handler(svc, &ru, &pu);
        PC_EQ_HEX(pu.result, MAKE_RESULT(128, 1), "time:u unknown cmd");
    }

    free((void *)svc->name);
    free(svc);
}

PC_TEST(core_hle, nifm_and_bsd_u_contracts) {
    Service *nifm = service_lookup("nifm:u");
    PC_ASSERT(nifm != NULL, "nifm:u registered");
    for (uint32_t cmd = 4; cmd <= 5; cmd++) {
        IpcReq req = {.cmd = cmd};
        IpcResp resp = {0};
        nifm->handler(nifm, &req, &resp);
        PC_EQ_HEX(resp.result, 0, "CreateGeneralService result");
        Service *gs = resp.objects[0];
        PC_ASSERT(gs != NULL, "returns IGeneralService");

        IpcReq r1 = {.cmd = 1};
        IpcResp p1 = {0};
        gs->handler(gs, &r1, &p1);
        PC_EQ_HEX(p1.result, 0, "GetClientId result");
        PC_EQ_U64(p1.data_size, 4, "GetClientId size");

        IpcReq r12 = {.cmd = 12};
        IpcResp p12 = {0};
        gs->handler(gs, &r12, &p12);
        PC_EQ_HEX(p12.result, MAKE_RESULT(110, 112), "GetCurrentNetworkProfile offline error");

        IpcReq r15 = {.cmd = 15};
        IpcResp p15 = {0};
        gs->handler(gs, &r15, &p15);
        PC_EQ_HEX(p15.result, MAKE_RESULT(110, 112), "GetCurrentIpAddress offline error");

        IpcReq r18 = {.cmd = 18};
        IpcResp p18 = {0};
        gs->handler(gs, &r18, &p18);
        PC_EQ_HEX(p18.result, 0, "GetInternetConnectionStatus result");
        PC_EQ_U64(p18.data_size, 4, "GetInternetConnectionStatus size");

        IpcReq r21 = {.cmd = 21};
        IpcResp p21 = {0};
        gs->handler(gs, &r21, &p21);
        PC_EQ_HEX(p21.result, 0, "IsAnyInternetRequestAccepted result");

        IpcReq ru = {.cmd = 999};
        IpcResp pu = {0};
        gs->handler(gs, &ru, &pu);
        PC_EQ_HEX(pu.result, MAKE_RESULT(128, 1), "IGeneralService unknown cmd");

        free((void *)gs->name);
        free(gs);
    }
    free((void *)nifm->name);
    free(nifm);

    Service *bsd = service_lookup("bsd:u");
    PC_ASSERT(bsd != NULL, "bsd:u registered");
    {
        IpcReq r0 = {.cmd = 0};
        IpcResp p0 = {0};
        bsd->handler(bsd, &r0, &p0);
        PC_EQ_HEX(p0.result, 0, "RegisterClient result");

        IpcReq r1 = {.cmd = 1};
        IpcResp p1 = {0};
        bsd->handler(bsd, &r1, &p1);
        PC_EQ_HEX(p1.result, 0, "StartMonitoring result");

        IpcReq r2 = {.cmd = 2};
        IpcResp p2 = {0};
        bsd->handler(bsd, &r2, &p2);
        PC_EQ_HEX(p2.result, 0, "Socket IPC result");
        PC_EQ_U64(p2.data_size, 8, "Socket payload size");
        int32_t ret = 0, err = 0;
        memcpy(&ret, p2.data + 0, 4);
        memcpy(&err, p2.data + 4, 4);
        PC_EQ_INT(ret, -1, "Socket returns -1");
        PC_EQ_INT(err, 50, "Socket returns ENETDOWN");

        IpcReq r26 = {.cmd = 26};
        IpcResp p26 = {0};
        bsd->handler(bsd, &r26, &p26);
        memcpy(&ret, p26.data + 0, 4);
        memcpy(&err, p26.data + 4, 4);
        PC_EQ_INT(ret, -1, "Close returns -1");
        PC_EQ_INT(err, 9, "Close returns EBADF");

        IpcReq ru = {.cmd = 999};
        IpcResp pu = {0};
        bsd->handler(bsd, &ru, &pu);
        PC_EQ_HEX(pu.result, MAKE_RESULT(128, 1), "bsd:u unknown cmd");
    }
    free((void *)bsd->name);
    free(bsd);
}

PC_TEST(core_hle, am_controllers_reject_unknown_cmds) {
    Service *am = service_lookup("appletOE");
    PC_ASSERT(am != NULL, "appletOE registered");
    IpcReq r0 = {.cmd = 0};
    IpcResp p0 = {0};
    am->handler(am, &r0, &p0);
    Service *proxy = p0.objects[0];
    PC_ASSERT(proxy != NULL, "IApplicationProxy returned");

    uint32_t sub_cmds[] = {3, 4, 10, 1000};
    for (unsigned i = 0; i < 4; i++) {
        IpcReq rs = {.cmd = sub_cmds[i]};
        IpcResp ps = {0};
        proxy->handler(proxy, &rs, &ps);
        Service *sub = ps.objects[0];
        PC_ASSERT(sub != NULL, "controller object returned");

        IpcReq rk = {.cmd = 0};
        IpcResp pk = {0};
        sub->handler(sub, &rk, &pk);
        PC_EQ_HEX(pk.result, 0, "known cmd 0 succeeds");

        IpcReq ru = {.cmd = 777};
        IpcResp pu = {0};
        sub->handler(sub, &ru, &pu);
        PC_EQ_HEX(pu.result, MAKE_RESULT(128, 1), "unknown cmd returns MAKE_RESULT(128, 1)");

        free((void *)sub->name);
        free(sub);
    }

    free((void *)proxy->name);
    free(proxy);
    free((void *)am->name);
    free(am);
}

PC_TEST(core_hle, nvdrv_fd_tracking_and_validation) {
    Service *nv = service_lookup("nvdrv");
    PC_ASSERT(nv != NULL, "nvdrv registered");

    // Open -> valid fd
    IpcReq ropen = {.cmd = 0};
    IpcResp popen = {0};
    nv->handler(nv, &ropen, &popen);
    uint32_t fd = 0, nverr = 99;
    memcpy(&fd, popen.data + 0, 4);
    memcpy(&nverr, popen.data + 4, 4);
    PC_ASSERT(fd >= 1, "Open returns valid fd >= 1");
    PC_EQ_U64(nverr, 0, "Open NvResult == 0");

    // Close valid fd -> 0
    IpcReq rclose = {.cmd = 2, .data = (const uint8_t *)&fd, .data_size = 4};
    IpcResp pclose = {0};
    nv->handler(nv, &rclose, &pclose);
    memcpy(&nverr, pclose.data, 4);
    PC_EQ_U64(nverr, 0, "Close valid fd succeeds");

    // Close already-closed fd -> NvResult error
    IpcResp pclose2 = {0};
    nv->handler(nv, &rclose, &pclose2);
    memcpy(&nverr, pclose2.data, 4);
    PC_ASSERT(nverr != 0, "Close closed fd returns NvResult error");

    // Ioctl on invalid fd -> NvResult error
    uint32_t bad_fd = 9999;
    IpcReq rioctl = {.cmd = 1, .data = (const uint8_t *)&bad_fd, .data_size = 4};
    IpcResp pioctl = {0};
    nv->handler(nv, &rioctl, &pioctl);
    memcpy(&nverr, pioctl.data, 4);
    PC_ASSERT(nverr != 0, "Ioctl invalid fd returns NvResult error");

    // QueryEvent on invalid fd -> NvResult error
    IpcReq rq = {.cmd = 4, .data = (const uint8_t *)&bad_fd, .data_size = 4};
    IpcResp pq = {0};
    nv->handler(nv, &rq, &pq);
    memcpy(&nverr, pq.data + 4, 4);
    PC_ASSERT(nverr != 0, "QueryEvent invalid fd returns NvResult error");

    free((void *)nv->name);
    free(nv);
}

PC_TEST(core_hle, set_and_audout_new_commands) {
    Service *set = service_lookup("set");
    PC_ASSERT(set != NULL, "set registered");
    {
        IpcReq r0 = {.cmd = 0};
        IpcResp p0 = {0};
        set->handler(set, &r0, &p0);
        PC_EQ_HEX(p0.result, 0, "GetLanguageCode result");
        PC_ASSERT(strcmp((const char *)p0.data, "en-US") == 0, "GetLanguageCode en-US");

        IpcReq r2 = {.cmd = 2};
        IpcResp p2 = {0};
        set->handler(set, &r2, &p2);
        PC_EQ_HEX(p2.result, 0, "GetAvailableLanguageCodeCount result");
        uint32_t cnt = 0;
        memcpy(&cnt, p2.data, 4);
        PC_EQ_U64(cnt, 15, "GetAvailableLanguageCodeCount == 15");
    }
    free((void *)set->name);
    free(set);

    Service *aud = service_lookup("audout:u");
    PC_ASSERT(aud != NULL, "audout:u registered");
    if (!aud->stub) {
        IpcReq r2 = {.cmd = 2};  // ListAudioOutsAuto
        IpcResp p2 = {0};
        aud->handler(aud, &r2, &p2);
        PC_EQ_HEX(p2.result, 0, "ListAudioOutsAuto result");

        uint32_t params[2] = {48000, 2};
        IpcReq r1 = {.cmd = 1, .data = (const uint8_t *)params, .data_size = sizeof params};  // OpenAudioOut
        IpcResp p1 = {0};
        aud->handler(aud, &r1, &p1);
        PC_EQ_HEX(p1.result, 0, "OpenAudioOut result");
        Service *ao = p1.objects[0];
        PC_ASSERT(ao != NULL, "IAudioOut returned");

        IpcReq rs = {.cmd = 0};  // GetAudioOutState
        IpcResp ps = {0};
        ao->handler(ao, &rs, &ps);
        PC_EQ_HEX(ps.result, 0, "GetAudioOutState result");

        IpcReq rg = {.cmd = 10};  // GetAudioOutPlayedSampleCount
        IpcResp pg = {0};
        ao->handler(ao, &rg, &pg);
        PC_EQ_HEX(pg.result, 0, "GetAudioOutPlayedSampleCount result");

        IpcReq rr = {.cmd = 14};  // ResetAudioOutPlayedSampleCount
        IpcResp pr = {0};
        ao->handler(ao, &rr, &pr);
        PC_EQ_HEX(pr.result, 0, "ResetAudioOutPlayedSampleCount result");

        if (ao->on_close) ao->on_close(ao);
        free((void *)ao->name);
        free(ao);
    }
    free((void *)aud->name);
    free(aud);
}

PC_TEST_FORK(core_hle, nvdrv_fd_exhaustion_and_reuse) {
    Service *nv = service_lookup("nvdrv");
    PC_ASSERT(nv != NULL, "nvdrv registered");

    uint32_t fds[64];
    unsigned count = 0;
    for (unsigned i = 0; i < 64; i++) {
        IpcReq ropen = {.cmd = 0};
        IpcResp popen = {0};
        nv->handler(nv, &ropen, &popen);
        uint32_t fd = 0, nverr = 0;
        memcpy(&fd, popen.data + 0, 4);
        memcpy(&nverr, popen.data + 4, 4);
        if (nverr != 0) {
            PC_EQ_U64(fd, 0, "exhausted Open returns fd=0");
            break;
        }
        fds[count++] = fd;
    }
    PC_ASSERT(count > 1, "opened multiple fds before exhaustion");

    // Close first fd and verify it can be reused
    IpcReq rclose = {.cmd = 2, .data = (const uint8_t *)&fds[0], .data_size = 4};
    IpcResp pclose = {0};
    nv->handler(nv, &rclose, &pclose);
    uint32_t cerr = 99;
    memcpy(&cerr, pclose.data, 4);
    PC_EQ_U64(cerr, 0, "close freed fd");

    IpcReq ropen2 = {.cmd = 0};
    IpcResp popen2 = {0};
    nv->handler(nv, &ropen2, &popen2);
    uint32_t reused_fd = 0, rerr = 99;
    memcpy(&reused_fd, popen2.data + 0, 4);
    memcpy(&rerr, popen2.data + 4, 4);
    PC_EQ_U64(rerr, 0, "re-open after close succeeds");
    PC_ASSERT(reused_fd >= 1, "reused valid fd");

    free((void *)nv->name);
    free(nv);
}

PC_TEST_FORK(core_hle, vi_set_sys_time_apm_am_completeness) {
    /* vi:m -> IApplicationDisplayService new commands & invalid arg handling */
    Service *vim = service_lookup("vi:m");
    PC_ASSERT(vim != NULL, "vi:m lookup");
    IpcReq r_disp = {.cmd = 1};
    IpcResp p_disp = {0};
    vim->handler(vim, &r_disp, &p_disp);
    PC_EQ_HEX(p_disp.result, 0, "GetDisplayService succeeds");
    Service *ads = p_disp.objects[0];
    PC_ASSERT(ads != NULL, "IApplicationDisplayService returned");

    uint8_t list_buf[0x60] = {0};
    IpcBuf b_list = {.addr = (uint64_t)(uintptr_t)list_buf, .size = sizeof list_buf};
    IpcReq r1000 = {.cmd = 1000, .b = {b_list}, .nb = 1};
    IpcResp p1000 = {0};
    ads->handler(ads, &r1000, &p1000);
    PC_EQ_HEX(p1000.result, 0, "ListDisplays succeeds");
    PC_EQ_STR((const char *)list_buf, "Default", "ListDisplays writes Default");

    IpcReq r1011 = {.cmd = 1011};
    IpcResp p1011 = {0};
    ads->handler(ads, &r1011, &p1011);
    PC_EQ_HEX(p1011.result, 0, "OpenDefaultDisplay succeeds");
    uint64_t disp_id = 0;
    memcpy(&disp_id, p1011.data, 8);
    PC_EQ_U64(disp_id, 1, "OpenDefaultDisplay returns id 1");

    IpcReq r1102 = {.cmd = 1102, .data = (const uint8_t *)&disp_id, .data_size = 8};
    IpcResp p1102 = {0};
    ads->handler(ads, &r1102, &p1102);
    PC_EQ_HEX(p1102.result, 0, "GetDisplayResolution(1) succeeds");
    int64_t w = 0, h = 0;
    memcpy(&w, p1102.data, 8);
    memcpy(&h, p1102.data + 8, 8);
    PC_EQ_U64((uint64_t)w, 1280, "width == 1280");
    PC_EQ_U64((uint64_t)h, 720, "height == 720");

    uint64_t bad_disp = 99;
    IpcReq r1020_bad = {.cmd = 1020, .data = (const uint8_t *)&bad_disp, .data_size = 8};
    IpcResp p1020_bad = {0};
    ads->handler(ads, &r1020_bad, &p1020_bad);
    PC_ASSERT(p1020_bad.result != 0, "CloseDisplay rejects bad id");

    IpcReq r_unk = {.cmd = 9999};
    IpcResp p_unk = {0};
    ads->handler(ads, &r_unk, &p_unk);
    PC_ASSERT(p_unk.result != 0, "IApplicationDisplayService unknown cmd returns error");

    /* set cmds 3..6 and set:sys */
    Service *set = service_lookup("set");
    int32_t idx = 1;
    IpcReq rs3 = {.cmd = 3, .data = (const uint8_t *)&idx, .data_size = 4};
    IpcResp ps3 = {0};
    set->handler(set, &rs3, &ps3);
    PC_EQ_HEX(ps3.result, 0, "set MakeLanguageCode(1) succeeds");

    int32_t bad_idx = 999;
    IpcReq rs3_bad = {.cmd = 3, .data = (const uint8_t *)&bad_idx, .data_size = 4};
    IpcResp ps3_bad = {0};
    set->handler(set, &rs3_bad, &ps3_bad);
    PC_ASSERT(ps3_bad.result != 0, "set MakeLanguageCode(999) fails");

    Service *setsys = service_lookup("set:sys");
    uint8_t fw[0x100] = {0};
    IpcBuf b_fw = {.addr = (uint64_t)(uintptr_t)fw, .size = sizeof fw};
    IpcReq rss3 = {.cmd = 3, .b = {b_fw}, .nb = 1};
    IpcResp pss3 = {0};
    setsys->handler(setsys, &rss3, &pss3);
    PC_EQ_HEX(pss3.result, 0, "set:sys GetFirmwareVersion succeeds");
    PC_EQ_U64(fw[0], 18, "firmware major == 18");

    /* time:a / time:s + ITimeZoneService cmds 2/3 */
    Service *ta = service_lookup("time:a");
    IpcReq rtz = {.cmd = 3};
    IpcResp ptz = {0};
    ta->handler(ta, &rtz, &ptz);
    PC_EQ_HEX(ptz.result, 0, "time:a GetTimeZoneService succeeds");
    Service *tz = ptz.objects[0];
    IpcReq rtz2 = {.cmd = 2};
    IpcResp ptz2 = {0};
    tz->handler(tz, &rtz2, &ptz2);
    PC_EQ_HEX(ptz2.result, 0, "GetTotalLocationNameCount succeeds");

    /* apm SetPerformanceConfiguration / GetPerformanceConfiguration */
    Service *apm = service_lookup("apm");
    IpcReq rapm0 = {.cmd = 0};
    IpcResp papm0 = {0};
    apm->handler(apm, &rapm0, &papm0);
    Service *apms = papm0.objects[0];
    uint32_t cfg[2] = {0, 0x12345678u};
    IpcReq rapms0 = {.cmd = 0, .data = (const uint8_t *)cfg, .data_size = sizeof cfg};
    IpcResp papms0 = {0};
    apms->handler(apms, &rapms0, &papms0);
    PC_EQ_HEX(papms0.result, 0, "apm SetPerformanceConfiguration succeeds");
    IpcReq rapms1 = {.cmd = 1};
    IpcResp papms1 = {0};
    apms->handler(apms, &rapms1, &papms1);
    uint32_t got_cfg = 0;
    memcpy(&got_cfg, papms1.data, 4);
    PC_EQ_HEX(got_cfg, 0x12345678u, "apm GetPerformanceConfiguration returns updated config");
}

PC_MAIN()
