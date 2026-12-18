#include "tests/harness/pc_test.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "runtime/compat/settings.h"
#include "runtime/game_versions.h"
#include "runtime/gamelib.h"
#include "runtime/hle.h"
#include "runtime/ipc.h"
#include "runtime/kernel.h"
#include "runtime/save_editor.h"
#include "runtime/services/fs.h"
#include "runtime/services/hid.h"

extern Service *hid_service_new(void);
extern void hid_shmem_on_map(KSharedMem *s);

extern const ServiceDef __start_services[];
extern const ServiceDef __stop_services[];

#define HID_SHMEM_SIZE  0x40000u
#define HID_NPAD_BASE   0x9a00u
#define HID_STYLE_FULLKEY (1u << 0)
#define HID_STYLE_JOYDUAL (1u << 2)
#define HID_STYLE_JOYLEFT (1u << 3)
#define FS_MAX_PATH     0x301

/* ---- Minimal stubs for am.c, fs.c, hid.c ---- */
KMutex g_klock;
static KSharedMem g_stub_shmem;
static uint32_t g_next_handle = 0x3000;
static const char *g_stub_gamelib_version = "1.0.0";

const PcGameTables *gamelib_tables(void) {
    static PcGameTables tbl;
    tbl.abi = PCGAME_ABI;
    tbl.id = "93a98177f8bc854f";
    tbl.version = g_stub_gamelib_version;
    return &tbl;
}

void klock(void) {}
void kmutex_unlock(KMutex *m) { (void)m; }
void kernel_signal(KObject *o) {
    if (o) o->signaled = true;
}

KEvent *kernel_create_event_pair(uint32_t *w, uint32_t *r) {
    KEvent *ev = calloc(1, sizeof *ev);
    if (!ev) abort();
    ev->type = KOBJ_EVENT;
    uint32_t wh = g_next_handle++;
    uint32_t rh = g_next_handle++;
    if (w) *w = wh;
    if (r) *r = rh;
    return ev;
}

KSharedMem *kernel_create_shared_memory(uint64_t size, void (*on_map)(KSharedMem *), uint32_t *handle) {
    memset(&g_stub_shmem, 0, sizeof g_stub_shmem);
    g_stub_shmem.obj.type = KOBJ_SHMEM;
    g_stub_shmem.size = size;
    g_stub_shmem.on_map = on_map;
    if (handle) *handle = g_next_handle++;
    return &g_stub_shmem;
}

int plat_protect(uint64_t addr, uint64_t size, int prot) {
    (void)addr;
    (void)size;
    (void)prot;
    return 0;
}

uint64_t plat_now_ns(void) { return 123456789ull; }
uint64_t loader_find_symbol_in(const char *m, const char *n) { (void)m; (void)n; return 0; }
uint64_t loader_find_symbol(const char *n) { (void)n; return 0; }
void guest_call(Cpu *c, uint64_t addr) { (void)c; (void)addr; }
void rt_fatal_trace(void) { abort(); }

Service *service_new(const char *name, ServiceHandler handler, void *state) {
    Service *s = calloc(1, sizeof *s);
    if (!s) abort();
    s->name = strdup(name ? name : "");
    s->handler = handler;
    s->state = state;
    return s;
}

void ipc_return_object(IpcResp *resp, Service *s) {
    if (resp->nobjects >= 8) abort();
    resp->objects[resp->nobjects++] = s;
}

static Service *lookup_registered_service(const char *name) {
    const ServiceDef *start = __start_services;
    const ServiceDef *stop = __stop_services;
    __asm__("" : "+r"(start), "+r"(stop));
    for (const ServiceDef *d = start; d < stop; d++) {
        if (d->name && strcmp(d->name, name) == 0) {
            return service_new(name, d->handler, NULL);
        }
    }
    return NULL;
}

static void rm_rf(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                char child[4096];
                snprintf(child, sizeof child, "%s/%s", path, de->d_name);
                rm_rf(child);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        unlink(path);
    }
}

/* ============================================================================
 * 1. Strict v1.0.0 baseline regression checks
 * ============================================================================ */

typedef struct {
    const char *version;
    const char *build_id;
    bool supported;
    int subsdks;
    int extra;
} GameVersionSpec;

#define GV_ENTRY(ver, bid, sup, nsub, ext) {(ver), (bid), (sup), (nsub), (ext)},
static const GameVersionSpec k_game_versions[] = {
    GAME_VERSIONS(GV_ENTRY)
};
#undef GV_ENTRY

PC_TEST(input_vfs, v100_game_versions_header_contract) {
    size_t count = sizeof k_game_versions / sizeof k_game_versions[0];
    PC_EQ_U64(count, 1, "exactly 1 entry in runtime/game_versions.h");
    PC_EQ_STR(k_game_versions[0].version, "1.0.0", "version 1.0.0");
    PC_EQ_STR(k_game_versions[0].build_id, "93a98177f8bc854f", "v1.0.0 main build id");
    PC_ASSERT(k_game_versions[0].supported == true, "v1.0.0 supported");
    PC_EQ_INT(k_game_versions[0].subsdks, 5, "5 subsdks (subsdk0..subsdk4)");
    PC_EQ_INT(k_game_versions[0].extra, 0, "extra field == 0");
}

PC_TEST_FORK(input_vfs, v100_am_display_version_baseline) {
    Service *oe = lookup_registered_service("appletOE");
    PC_ASSERT(oe != NULL, "appletOE registered");

    IpcReq req = {.cmd = 0};
    IpcResp resp = {0};
    oe->handler(oe, &req, &resp);
    PC_EQ_INT(resp.nobjects, 1, "IApplicationProxy");
    Service *proxy = resp.objects[0];

    req = (IpcReq){.cmd = 20};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    PC_EQ_INT(resp.nobjects, 1, "IApplicationFunctions");
    Service *app_fn = resp.objects[0];

    req = (IpcReq){.cmd = 23};  /* GetDisplayVersion */
    resp = (IpcResp){0};
    app_fn->handler(app_fn, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetDisplayVersion result");
    PC_EQ_STR((const char *)resp.data, "1.0.0", "v1.0.0 display version");
}

/* ============================================================================
 * 2. DLC & v1.1.0+ Update Contract Boundaries (PC_XFAIL)
 * ============================================================================ */

PC_XFAIL(input_vfs, bug_dlc_001_am_hardcodes_display_version, "BUG-DLC-001",
         "am.c IApplicationFunctions cmd 23 hardcodes 1.0.0 instead of reading loaded gamelib/NPDM version") {
    g_stub_gamelib_version = "1.1.0";
    Service *oe = lookup_registered_service("appletOE");
    PC_ASSERT(oe != NULL, "appletOE registered");

    IpcReq req = {.cmd = 0};
    IpcResp resp = {0};
    oe->handler(oe, &req, &resp);
    Service *proxy = resp.objects[0];

    req = (IpcReq){.cmd = 20};
    resp = (IpcResp){0};
    proxy->handler(proxy, &req, &resp);
    Service *app_fn = resp.objects[0];

    req = (IpcReq){.cmd = 23};
    resp = (IpcResp){0};
    app_fn->handler(app_fn, &req, &resp);
    PC_EQ_STR((const char *)resp.data, "1.1.0", "GetDisplayVersion should reflect loaded v1.1.0/Plus version");
}

PC_XFAIL(input_vfs, bug_dlc_002_fsp_lacks_patch_and_aoc_storage, "BUG-DLC-002",
         "fsp-srv lacks RomFS patch layering / AOC mounting (cmds 201 and 202 return FS_INVALID_ARGUMENT)") {
    char romfs_dir[256] = "/tmp/pc-dlc-romfs-XXXXXX";
    PC_ASSERT(mkdtemp(romfs_dir) != NULL, "mkdtemp");
    char fpath[512];
    snprintf(fpath, sizeof fpath, "%s/base.bin", romfs_dir);
    FILE *f = fopen(fpath, "wb");
    PC_ASSERT(f != NULL, "fopen");
    fwrite("BASE", 1, 4, f);
    fclose(f);

    char err[256] = {0};
    PC_ASSERT(fs_service_init(romfs_dir, err, sizeof err), err);
    Service *fsp = fs_service_new();

    uint8_t in[16] = {0};
    IpcReq req202 = {.cmd = 202, .data = in, .data_size = sizeof in}; /* OpenPatchDataStorageByCurrentProcess */
    IpcResp resp202 = {0};
    fsp->handler(fsp, &req202, &resp202);

    IpcReq req201 = {.cmd = 201, .data = in, .data_size = sizeof in}; /* OpenDataStorageByDataId */
    IpcResp resp201 = {0};
    fsp->handler(fsp, &req201, &resp201);

    rm_rf(romfs_dir);
    PC_EQ_HEX(resp202.result, 0, "OpenPatchDataStorageByCurrentProcess should succeed for v1.1.0 updates");
    PC_EQ_HEX(resp201.result, 0, "OpenDataStorageByDataId should succeed for AOC DLC");
}

PC_XFAIL(input_vfs, bug_dlc_003_save_open_ignores_attribute, "BUG-DLC-003",
         "fsp-srv cmd 51 (OpenSaveDataFileSystem) ignores FsSaveDataAttribute so users/titles alias same dir") {
    char save_root[256] = "/tmp/pc-dlc-save-XXXXXX";
    PC_ASSERT(mkdtemp(save_root) != NULL, "mkdtemp");
    setenv("PAPERCUT_SAVE_DIR", save_root, 1);
    unsetenv("PAPERCUT_EPHEMERAL_SAVE");
    unsetenv("PAPERCUT_VIRTUAL_TIME");
    unsetenv("PAPERCUT_PROBE");

    Service *fsp = fs_service_new();

    /* User 1 save attribute */
    uint8_t attr1[0x58] = {0};
    attr1[0x00] = 1;       /* User space */
    attr1[0x08 + 0x10] = 1;/* user_id = 1 */
    attr1[0x08 + 0x20] = 1;/* Account save */

    /* User 2 save attribute */
    uint8_t attr2[0x58] = {0};
    attr2[0x00] = 1;
    attr2[0x08 + 0x10] = 2;/* distinct user_id = 2 */
    attr2[0x08 + 0x20] = 1;

    IpcReq req = {.cmd = 51, .data = attr1, .data_size = sizeof attr1};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);
    Service *fs1 = resp.objects[0];

    req = (IpcReq){.cmd = 51, .data = attr2, .data_size = sizeof attr2};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    Service *fs2 = resp.objects[0];

    /* Create a file in User 1's save */
    const char *p = "/user1_only.bin";
    IpcBuf xp = {.addr = (uint64_t)(uintptr_t)p, .size = FS_MAX_PATH};
    uint8_t cf_in[16] = {0};
    req = (IpcReq){.cmd = 0, .data = cf_in, .data_size = sizeof cf_in, .x = {xp}, .nx = 1};
    resp = (IpcResp){0};
    fs1->handler(fs1, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateFile in user 1 save");

    /* User 2 must NOT see User 1's file */
    req = (IpcReq){.cmd = 7, .x = {xp}, .nx = 1};
    resp = (IpcResp){0};
    fs2->handler(fs2, &req, &resp);

    fs1->on_close(fs1);
    fs2->on_close(fs2);
    free((void *)fsp->name);
    free(fsp);
    rm_rf(save_root);

    PC_ASSERT(resp.result != 0, "distinct FsSaveDataAttribute users must isolate save directories");
}

PC_XFAIL(input_vfs, bug_dlc_004_hid_style_set_hardcoded_joydual, "BUG-DLC-004",
         "hid.c cmds 100/120/122/123/124 ignore requested style/hold mode and hardcode HID_STYLE_JOYDUAL in shmem") {
    unsetenv("PAPERCUT_HID_STYLE");
    Service *hid = hid_service_new();

    uint8_t *shmem = calloc(1, HID_SHMEM_SIZE);
    PC_ASSERT(shmem != NULL, "calloc shmem");
    memset(&g_stub_shmem, 0, sizeof g_stub_shmem);
    g_stub_shmem.size = HID_SHMEM_SIZE;
    g_stub_shmem.guest_addr = (uint64_t)(uintptr_t)shmem;
    g_stub_shmem.on_map = hid_shmem_on_map;
    hid_shmem_on_map(&g_stub_shmem);

    /* Request JoyLeft-only style + horizontal hold + single assignment mode (2-4P single Joy-Con) */
    uint32_t style_req = HID_STYLE_JOYLEFT;
    IpcReq req = {.cmd = 100, .data = (const uint8_t *)&style_req, .data_size = 4};
    IpcResp resp = {0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "SetSupportedNpadStyleSet");

    uint64_t hold_horizontal = 1;
    req = (IpcReq){.cmd = 120, .data = (const uint8_t *)&hold_horizontal, .data_size = 8};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);

    uint32_t npad0 = 0;
    req = (IpcReq){.cmd = 122, .data = (const uint8_t *)&npad0, .data_size = 4}; /* SetNpadAssignmentModeSingle */
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);

    input_frame(1);

    uint32_t shmem_style0 = 0;
    memcpy(&shmem_style0, shmem + HID_NPAD_BASE, 4);
    free(shmem);
    free((void *)hid->name);
    free(hid);

    PC_EQ_HEX(shmem_style0, HID_STYLE_JOYLEFT, "shmem slot 0 StyleSet should reflect SetSupportedNpadStyleSet/Single");
}

PC_XFAIL(input_vfs, bug_dlc_005_save_load_ignores_version_bin, "BUG-DLC-005",
         "save_editor_load ignores version.bin completely (no schema/version check for Plus/Random Shapes)") {
    char dir[256] = "/tmp/pc-dlc-savever-XXXXXX";
    PC_ASSERT(mkdtemp(dir) != NULL, "mkdtemp");

    SnipperSaveData d;
    save_editor_init_default(&d);
    PC_ASSERT(save_editor_save(dir, &d), "save default");

    /* Overwrite version.bin with an incompatible future schema version (99) */
    char vpath[512];
    snprintf(vpath, sizeof vpath, "%s/version.bin", dir);
    FILE *vf = fopen(vpath, "wb");
    PC_ASSERT(vf != NULL, "fopen version.bin");
    uint8_t future_ver[4] = {0, 0, 0, 99};
    fwrite(future_ver, 1, 4, vf);
    fclose(vf);

    SnipperSaveData loaded;
    bool ok = save_editor_load(dir, &loaded);
    rm_rf(dir);

    PC_ASSERT(!ok, "save_editor_load should validate version.bin and reject incompatible schema version 99");
}

PC_MAIN()
