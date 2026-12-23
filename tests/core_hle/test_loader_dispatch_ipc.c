#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <dlfcn.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "runtime/dispatch.h"
#include "runtime/gamelib.h"
#include "runtime/hle.h"
#include "runtime/ipc.h"
#include "runtime/kernel.h"
#include "runtime/rt.h"
#include "runtime/trace.h"
#include "tests/harness/pc_test.h"

/* External declarations from runtime files not in public headers */
extern void dispatch_override(uint64_t addr, GuestFn fn);
extern jmp_buf *rt_setjmp_slot(Cpu *c, uint64_t gbuf);

/* Minimal host/kernel stubs for loader, dispatch, ipc, and trace */
void rt_fatal_trace(void) { abort(); }
void rt_thread_pause_point(void) {}
bool kernel_guest_readable(uint64_t addr, uint64_t len) {
    (void)addr; (void)len;
    return false;
}

static KThread g_fake_thread = {.id = 0x77, .handle = 0x101};
static bool g_use_fake_thread = false;
KThread *kernel_current_thread(void) { return g_use_fake_thread ? &g_fake_thread : NULL; }

static bool g_vk_ui_flag = false;
bool ui_backend_use_vulkan(void) { return g_vk_ui_flag; }

/* Minimal handle table for ipc.c tests */
#define TEST_MAX_HANDLES 256
static KObject *g_handles[TEST_MAX_HANDLES];

static void reset_test_handles(void) {
    memset(g_handles, 0, sizeof g_handles);
}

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

/* Guest memory commit tracking for synthetic NSO loading into MAIN_BASE..MODULES_END */
typedef struct {
    void *addr;
    size_t size;
} MappedSlice;
static MappedSlice g_mapped_slices[16];
static int g_nmapped_slices;

void plat_commit(uint64_t addr, uint64_t size) {
    size_t pg = (size_t)((size + 0xFFFull) & ~0xFFFull);
    void *p = mmap((void *)(uintptr_t)addr, pg, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) abort();
    if (g_nmapped_slices < 16) {
        g_mapped_slices[g_nmapped_slices++] = (MappedSlice){p, pg};
    }
}

static void unmap_all_slices(void) {
    for (int i = 0; i < g_nmapped_slices; i++) {
        munmap(g_mapped_slices[i].addr, g_mapped_slices[i].size);
    }
    g_nmapped_slices = 0;
}

/* HLE_FUNC fixtures for hle_lookup_impl & loader import resolution */
static uint64_t g_hle_calls;
HLE_FUNC("test_custom_hle_sym", hle_test_custom_fn) {
    g_hle_calls++;
    c->x[0] = 0x55667788ull;
}

HLE_FUNC("nvnBootstrapLoader", hle_test_nvn_boot) {
    c->x[0] = 0x1122;
}

HLE_FUNC("_ZN2nn3hid15GetNpadStyleSetERKj", hle_test_hid_style) {
    c->x[0] = 0x3344;
}

/* Registered service fixture for ipc.c tests */
typedef struct {
    int closed;
    uint32_t last_cmd;
    uint64_t last_pid;
    uint32_t last_copy_h;
    uint32_t last_move_h;
    uint64_t x0_addr, x0_size;
    uint64_t a0_addr, a0_size;
    uint64_t b0_addr, b0_size;
    uint64_t c0_addr, c0_size;
    char echoed[32];
} TestSvcState;

static void test_svc_on_close(Service *s) {
    TestSvcState *st = (TestSvcState *)s->state;
    if (st) st->closed++;
}

static void test_svc_handler(Service *s, IpcReq *req, IpcResp *resp) {
    TestSvcState *st = (TestSvcState *)s->state;
    if (st) {
        st->last_cmd = req->cmd;
        st->last_pid = req->pid;
        st->last_copy_h = req->ncopy > 0 ? req->copy_handles[0] : 0;
        st->last_move_h = req->nmove > 0 ? req->move_handles[0] : 0;
        st->x0_addr = req->nx > 0 ? req->x[0].addr : 0;
        st->x0_size = req->nx > 0 ? req->x[0].size : 0;
        st->a0_addr = req->na > 0 ? req->a[0].addr : 0;
        st->a0_size = req->na > 0 ? req->a[0].size : 0;
        st->b0_addr = req->nb > 0 ? req->b[0].addr : 0;
        st->b0_size = req->nb > 0 ? req->b[0].size : 0;
        st->c0_addr = req->nc > 0 ? req->c[0].addr : 0;
        st->c0_size = req->nc > 0 ? req->c[0].size : 0;
        if (req->na > 0 && req->a[0].addr && req->a[0].size > 0) {
            size_t n = req->a[0].size < sizeof st->echoed - 1 ? (size_t)req->a[0].size : sizeof st->echoed - 1;
            memcpy(st->echoed, (const void *)(uintptr_t)req->a[0].addr, n);
            st->echoed[n] = '\0';
        }
    }
    if (req->cmd == 10) {
        /* Return sub-service */
        Service *sub = service_new("testsub", test_svc_handler, st);
        sub->on_close = test_svc_on_close;
        ipc_return_object(resp, sub);
        OUT(uint32_t, 0) = 0x12345678u;
        resp_size(resp, 4);
    } else if (req->cmd == 11) {
        /* Write to B or C buffer + reply word */
        IpcBuf *ob = out_buf(req, 0);
        if (ob && ob->addr && ob->size >= 4) {
            uint32_t magic = 0xCAFEBABEu;
            memcpy((void *)(uintptr_t)ob->addr, &magic, 4);
        }
        if (req->data_size >= 4) {
            OUT(uint32_t, 0) = IN(uint32_t, 0) + 1;
            resp_size(resp, 4);
        }
    } else if (req->cmd == 12) {
        /* Trigger oversized IPC reply (> 0xd0 data bytes) */
        memset(resp->data, 0xAB, 0x140);
        resp_size(resp, 0x140);
    } else if (req->cmd == 13) {
        /* Check if req->nx overflow clobbered req->a[0] */
        OUT(uint32_t, 0) = (uint32_t)req->na;
        OUT(uint64_t, 8) = req->a[0].addr;
        resp_size(resp, 16);
    } else {
        OUT(uint32_t, 0) = req->cmd * 10u;
        resp_size(resp, 4);
    }
}

static TestSvcState g_reg_svc_state;
SERVICE("tsvc", registered_test_svc) {
    s->state = &g_reg_svc_state;
    s->on_close = test_svc_on_close;
    test_svc_handler(s, req, resp);
}

/* ------------------------------------------------------------------ Helpers: Synthetic NSO & gamelib .so */

typedef struct {
    uint32_t name;
    uint8_t info, other;
    uint16_t shndx;
    uint64_t value, size;
} SynSym;

typedef struct {
    uint64_t off, info;
    int64_t addend;
} SynRela;

static size_t lz4_encode_literals_only(const uint8_t *src, size_t len, uint8_t *dst) {
    size_t pos = 0;
    uint8_t tok = (uint8_t)((len < 15 ? len : 15) << 4);
    dst[pos++] = tok;
    if (len >= 15) {
        size_t rem = len - 15;
        while (rem >= 255) { dst[pos++] = 255; rem -= 255; }
        dst[pos++] = (uint8_t)rem;
    }
    memcpy(dst + pos, src, len);
    return pos + len;
}

static void build_synthetic_nso(const char *path, uint8_t build_id_byte) {
    /* Segment 0 (.text, LZ4 compressed with literal + match): 0x0000..0x0100 */
    uint8_t text_raw[64];
    memset(text_raw, 0, sizeof text_raw);
    /* Write MOD0 header at +0x20: "MOD0", dynamic_off = +0x40 - 0x20 = 0x20 */
    *(uint32_t *)(text_raw + 0x04) = 0x20u; /* mod0 offset */
    memcpy(text_raw + 0x20, "MOD0", 4);
    *(int32_t *)(text_raw + 0x24) = 0xFE0; /* dynamic is at seg2 (offset 0x1000 from base): 0x1000 - 0x20 */

    uint8_t text_comp[256];
    /* Encode 64 bytes: 48 literal bytes, 4-byte LZ4 match copying "ABCD" from +44 to +48, then 12 literal bytes */
    memcpy(text_raw + 44, "ABCD", 4);
    memcpy(text_raw + 48, "ABCD", 4);
    memset(text_raw + 52, 'Z', 12);
    size_t tc = 0;
    {
        text_comp[tc++] = (15u << 4) | 0u; /* 48 literals, match len = 4 + 0 */
        text_comp[tc++] = 48 - 15;
        memcpy(text_comp + tc, text_raw, 48);
        tc += 48;
        text_comp[tc++] = 4; /* off lo */
        text_comp[tc++] = 0; /* off hi */
        text_comp[tc++] = (12u << 4);
        memcpy(text_comp + tc, text_raw + 52, 12);
        tc += 12;
    }

    /* Segment 1 (.rodata, uncompressed): 0x800..0x900 */
    uint8_t ro_raw[64];
    memset(ro_raw, 0x33, sizeof ro_raw);

    /* Segment 2 (.data, LZ4 compressed): 0x1000..0x1800 */
    uint8_t data_raw[0x400];
    memset(data_raw, 0, sizeof data_raw);
    /* Layout inside data_raw (base + 0x1000):
       +0x000: DT_DYNAMIC (16 entries * 16B = 0x100)
       +0x100: strtab: "\0syn_fn\0weak_missing\0test_custom_hle_sym\0"
       +0x140: symtab (4 * 24B = 96B):
               0: undef NULL
               1: syn_fn (shndx=1, value=0x100, info=0x12 FUNC)
               2: weak_missing (shndx=0, info=0x22 WEAK FUNC)
               3: test_custom_hle_sym (shndx=0, info=0x12 GLOBAL FUNC)
       +0x1B0: gnu_hash (nbuckets=2, symoffset=1, bloom_size=1, bloom_shift=6, bloom[1]={1}, buckets={1,3}, chain={0,0,1})
       +0x1E0: DT_RELA (3 entries * 24B = 72B):
               [0] off=0x1300, R_RELATIVE (1027), addend=0x200
               [1] off=0x1308, R_ABS64 (257), sym=1 (syn_fn), addend=8
               [2] off=0x1310, R_GLOB_DAT (1025), sym=2 (weak_missing), addend=0
       +0x230: DT_JMPREL (1 entry * 24B = 24B):
               [0] off=0x1318, R_JUMP_SLOT (1026), sym=3 (test_custom_hle_sym), addend=0
       +0x250: DT_RELR (2 * 8B = 16B):
               [0] 0x1320 (relocates word at 0x1320)
               [1] (1ULL | (1ULL << 1) | (1ULL << 3)) (bitmap: bit 1 -> 0x1328, bit 3 -> 0x1338!)
       +0x300..0x340: relocation target words (pre-populated addends for RELR)
    */
    const char strs[] = "\0syn_fn\0weak_missing\0test_custom_hle_sym\0";
    memcpy(data_raw + 0x100, strs, sizeof strs);

    SynSym *syms = (SynSym *)(data_raw + 0x140);
    syms[1] = (SynSym){.name = 1, .info = 0x12, .shndx = 1, .value = 0x100, .size = 0x20};
    syms[2] = (SynSym){.name = 8, .info = 0x22, .shndx = 0, .value = 0, .size = 0}; /* STB_WEAK=2 */
    syms[3] = (SynSym){.name = 21, .info = 0x12, .shndx = 0, .value = 0, .size = 0};

    uint32_t *gh = (uint32_t *)(data_raw + 0x1B0);
    gh[0] = 2; /* nbuckets */
    gh[1] = 1; /* symoffset */
    gh[2] = 1; /* bloom_size */
    gh[3] = 6; /* bloom_shift */
    *(uint64_t *)(gh + 4) = 1; /* bloom[0] */
    gh[6] = 1; /* bucket[0] */
    gh[7] = 3; /* bucket[1] */
    gh[8] = 0; /* chain[0] for sym 1 */
    gh[9] = 0; /* chain[1] for sym 2 */
    gh[10] = 1; /* chain[2] for sym 3 (stop bit) */

    SynRela *rela = (SynRela *)(data_raw + 0x1E0);
    rela[0] = (SynRela){.off = 0x1300, .info = 1027ull, .addend = 0x200};
    rela[1] = (SynRela){.off = 0x1308, .info = (1ull << 32) | 257ull, .addend = 8};
    rela[2] = (SynRela){.off = 0x1310, .info = (2ull << 32) | 1025ull, .addend = 0};

    SynRela *jmprel = (SynRela *)(data_raw + 0x230);
    jmprel[0] = (SynRela){.off = 0x1318, .info = (3ull << 32) | 1026ull, .addend = 0};

    uint64_t *relr = (uint64_t *)(data_raw + 0x250);
    relr[0] = 0x1320ull;
    relr[1] = 1ull | (1ull << 1) | (1ull << 3);

    /* Pre-seed words at +0x310 (weak sentinel), +0x320, +0x328, +0x330, +0x338 */
    *(uint64_t *)(data_raw + 0x310) = 0xDEADBEEFull;
    *(uint64_t *)(data_raw + 0x320) = 0x111ull;
    *(uint64_t *)(data_raw + 0x328) = 0x222ull;
    *(uint64_t *)(data_raw + 0x330) = 0x333ull; /* bit 2 is 0 -> untouched! */
    *(uint64_t *)(data_raw + 0x338) = 0x444ull;

    uint64_t *dyn = (uint64_t *)(data_raw + 0x000);
    int di = 0;
    dyn[di++] = 5; dyn[di++] = 0x1100;         /* DT_STRTAB */
    dyn[di++] = 6; dyn[di++] = 0x1140;         /* DT_SYMTAB */
    dyn[di++] = 0x6FFFFEF5u; dyn[di++] = 0x11B0; /* DT_GNU_HASH (no DT_HASH!) */
    dyn[di++] = 7; dyn[di++] = 0x11E0;         /* DT_RELA */
    dyn[di++] = 8; dyn[di++] = 3 * sizeof(SynRela); /* DT_RELASZ */
    dyn[di++] = 23; dyn[di++] = 0x1230;        /* DT_JMPREL */
    dyn[di++] = 2; dyn[di++] = sizeof(SynRela); /* DT_PLTRELSZ */
    dyn[di++] = 36; dyn[di++] = 0x1250;        /* DT_RELR */
    dyn[di++] = 35; dyn[di++] = 16;            /* DT_RELRSZ */
    dyn[di++] = 0; dyn[di++] = 0;              /* DT_NULL */

    uint8_t data_comp[2048];
    size_t dc = lz4_encode_literals_only(data_raw, sizeof data_raw, data_comp);

    /* Assemble NSO0 file */
    uint8_t hdr[0x100];
    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, "NSO0", 4);
    *(uint32_t *)(hdr + 0x0C) = 0x5u; /* bit 0 (.text) and bit 2 (.data) LZ4 compressed */
    uint32_t f_text = 0x100u;
    uint32_t f_ro = (uint32_t)(f_text + tc);
    uint32_t f_data = (uint32_t)(f_ro + sizeof ro_raw);

    /* seg 0: text */
    *(uint32_t *)(hdr + 0x10) = f_text;
    *(uint32_t *)(hdr + 0x14) = 0x0000u;
    *(uint32_t *)(hdr + 0x18) = sizeof text_raw;
    /* seg 1: ro */
    *(uint32_t *)(hdr + 0x20) = f_ro;
    *(uint32_t *)(hdr + 0x24) = 0x0800u;
    *(uint32_t *)(hdr + 0x28) = sizeof ro_raw;
    /* seg 2: data */
    *(uint32_t *)(hdr + 0x30) = f_data;
    *(uint32_t *)(hdr + 0x34) = 0x1000u;
    *(uint32_t *)(hdr + 0x38) = sizeof data_raw;
    *(uint32_t *)(hdr + 0x3C) = 0x100u; /* bss */

    /* build_id */
    memset(hdr + 0x40, build_id_byte, 32);

    /* compressed sizes */
    *(uint32_t *)(hdr + 0x60) = (uint32_t)tc;
    *(uint32_t *)(hdr + 0x64) = (uint32_t)sizeof ro_raw;
    *(uint32_t *)(hdr + 0x68) = (uint32_t)dc;

    FILE *f = fopen(path, "wb");
    PC_ASSERT(f != NULL, "fopen synthetic NSO");
    fwrite(hdr, 1, sizeof hdr, f);
    fwrite(text_comp, 1, tc, f);
    fwrite(ro_raw, 1, sizeof ro_raw, f);
    fwrite(data_comp, 1, dc, f);
    fclose(f);
}

static bool build_gamelib_fixture_so(const char *dir, char *so_path, size_t so_cap) {
    char c_path[512];
    snprintf(c_path, sizeof c_path, "%s/test_pcgame.c", dir);
    snprintf(so_path, so_cap, "%s/test_pcgame.so", dir);

    FILE *f = fopen(c_path, "w");
    if (!f) return false;
    fputs(
        "#include <stdint.h>\n"
        "#include <stdlib.h>\n"
        "#include <string.h>\n"
        "#include \"runtime/gamelib.h\"\n"
        "static const uint64_t g_addrs[] = {0x7000000100ull};\n"
        "static void fake_fn(Cpu *c) { c->x[0] = 0x9001ull; }\n"
        "static const GuestFn g_ptrs[] = {fake_fn};\n"
        "static const uint64_t g_cnt = 1;\n"
        "static const PcGameModule g_mods[] = {\n"
        "  {\"main\", 0x7000000000ull, 0x2000ull, \"aaaaaaaaaaaaaaaa\", g_addrs, g_ptrs, &g_cnt},\n"
        "};\n"
        "static const PcGameTables g_bad_abi = {999, \"bad\", g_mods, 1, \"1.0\"};\n"
        "static const PcGameTables g_empty = {PCGAME_ABI, \"empty\", g_mods, 0, \"1.0\"};\n"
        "static const PcGameTables g_ok = {PCGAME_ABI, \"ok\", g_mods, 1, \"1.0\"};\n"
        "const PcGameTables *pcgame_get_tables(void) {\n"
        "    const char *m = getenv(\"TEST_GAMELIB_MODE\");\n"
        "    if (m && !strcmp(m, \"null\")) return NULL;\n"
        "    if (m && !strcmp(m, \"bad_abi\")) return &g_bad_abi;\n"
        "    if (m && !strcmp(m, \"empty\")) return &g_empty;\n"
        "    return &g_ok;\n"
        "}\n",
        f);
    fclose(f);

    char cmd[1200];
    snprintf(cmd, sizeof cmd,
             "clang -std=c11 -shared -fPIC -O2 -I. -Iruntime -o '%s' '%s'", so_path, c_path);
    int rc = system(cmd);
    unlink(c_path);
    return rc == 0;
}

/* ------------------------------------------------------------------ Tests: gamelib + loader */

PC_TEST_FORK(core_hle, gamelib_error_paths_and_loader_nso) {
    char dir_tmpl[] = "/tmp/pc_core_hle_gamelib_XXXXXX";
    char *td = mkdtemp(dir_tmpl);
    PC_ASSERT(td != NULL, "mkdtemp");

    char so_path[512], nso_path[512], err[256];
    PC_ASSERT(build_gamelib_fixture_so(td, so_path, sizeof so_path), "compile test_pcgame.so");
    snprintf(nso_path, sizeof nso_path, "%s/main", td);
    build_synthetic_nso(nso_path, 0xAA);

    /* 1. Missing path */
    setenv("PAPERCUT_GAME_LIB", "/tmp/pc_missing_gamelib_nonexistent.so", 1);
    PC_ASSERT(!gamelib_load(NULL, err, sizeof err), "missing gamelib fails");
    PC_ASSERT(strstr(err, "cannot load") != NULL, "missing path error msg");

    /* 2. Null tables */
    setenv("PAPERCUT_GAME_LIB", so_path, 1);
    setenv("TEST_GAMELIB_MODE", "null", 1);
    PC_ASSERT(!gamelib_load(NULL, err, sizeof err), "null tables fails");
    PC_ASSERT(strstr(err, "null tables") != NULL, "null tables error msg");

    /* 3. ABI mismatch */
    setenv("TEST_GAMELIB_MODE", "bad_abi", 1);
    PC_ASSERT(!gamelib_load(NULL, err, sizeof err), "bad ABI fails");
    PC_ASSERT(strstr(err, "ABI") != NULL, "ABI mismatch error msg");

    /* 4. No modules */
    setenv("TEST_GAMELIB_MODE", "empty", 1);
    PC_ASSERT(!gamelib_load(NULL, err, sizeof err), "empty modules fails");
    PC_ASSERT(strstr(err, "no modules") != NULL, "empty modules error msg");

    /* 5. Valid gamelib + loader_load */
    setenv("TEST_GAMELIB_MODE", "ok", 1);
    PC_ASSERT(gamelib_load(NULL, err, sizeof err), "valid gamelib loads");
    PC_ASSERT(gamelib_tables() != NULL, "gamelib_tables populated");

    g_nmodules = 0;
    loader_load(td);
    PC_EQ_INT(g_nmodules, 1, "loaded 1 module");
    Module *m = loader_module("main");
    PC_ASSERT(m != NULL, "loader_module('main')");
    PC_EQ_U64(m->nsyms, 4, "DT_GNU_HASH inferred 4 symbols without DT_HASH");

    /* Verify LZ4 match copy in .text (+48..51 == "ABCD") */
    PC_EQ_MEM((const void *)(uintptr_t)(MAIN_BASE + 48), "ABCD", 4, "LZ4 match decompression");

    /* Verify symbol lookup & weak undef -> 0 */
    PC_EQ_HEX(loader_find_symbol("syn_fn"), MAIN_BASE + 0x100, "loader_find_symbol");
    PC_EQ_HEX(loader_find_symbol_in("main", "syn_fn"), MAIN_BASE + 0x100, "loader_find_symbol_in");
    PC_EQ_U64(loader_find_symbol("weak_missing"), 0, "weak_missing undefined");

    uint64_t sym_off = 0;
    const char *sname = loader_symbol_at(MAIN_BASE + 0x108, &sym_off);
    PC_EQ_STR(sname, "syn_fn", "loader_symbol_at");
    PC_EQ_U64(sym_off, 8, "loader_symbol_at offset");

    /* Verify relocations: RELA, JMPREL, RELR */
    PC_EQ_HEX(*(uint64_t *)(uintptr_t)(MAIN_BASE + 0x1300), MAIN_BASE + 0x200, "R_RELATIVE");
    PC_EQ_HEX(*(uint64_t *)(uintptr_t)(MAIN_BASE + 0x1308), MAIN_BASE + 0x100 + 8, "R_ABS64");
    PC_EQ_U64(*(uint64_t *)(uintptr_t)(MAIN_BASE + 0x1310), 0, "weak undef R_GLOB_DAT -> 0");

    uint64_t hle_addr = *(uint64_t *)(uintptr_t)(MAIN_BASE + 0x1318);
    PC_ASSERT(hle_addr >= HLE_BASE && hle_addr < HLE_BASE + HLE_SIZE, "R_JUMP_SLOT bound HLE stub");
    Cpu cpu = {0};
    cpu.pc = hle_addr;
    rt_dispatch(&cpu);
    PC_EQ_HEX(cpu.x[0], 0x55667788ull, "dispatched HLE import");
    PC_EQ_U64(g_hle_calls, 1, "HLE call count");

    PC_EQ_HEX(*(uint64_t *)(uintptr_t)(MAIN_BASE + 0x1320), MAIN_BASE + 0x111ull, "DT_RELR base entry");
    PC_EQ_HEX(*(uint64_t *)(uintptr_t)(MAIN_BASE + 0x1328), MAIN_BASE + 0x222ull, "DT_RELR bitmap bit 1");
    PC_EQ_HEX(*(uint64_t *)(uintptr_t)(MAIN_BASE + 0x1330), 0x333ull, "DT_RELR bitmap bit 2 clear");
    PC_EQ_HEX(*(uint64_t *)(uintptr_t)(MAIN_BASE + 0x1338), MAIN_BASE + 0x444ull, "DT_RELR bitmap bit 3");

    /* 6. Build-id mismatch rejection in forked grandchild */
    build_synthetic_nso(nso_path, 0xBB);
    fflush(NULL);
    pid_t pid = fork();
    PC_ASSERT(pid >= 0, "fork for build_id mismatch");
    if (pid == 0) {
        g_nmodules = 0;
        loader_load(td);
        _exit(0);
    }
    int wst = 0;
    waitpid(pid, &wst, 0);
    PC_ASSERT(WIFSIGNALED(wst) && WTERMSIG(wst) == SIGABRT, "build-id mismatch triggers FATAL abort");

    unmap_all_slices();
    unlink(nso_path);
    unlink(so_path);
    rmdir(td);
}

/* ------------------------------------------------------------------ Tests: dispatch.c */

static void mod0_fn1(Cpu *c) { c->x[0] = 0xA1; }
static void mod0_fn2(Cpu *c) { c->x[0] = 0xA2; }
static void mod1_fn1(Cpu *c) { c->x[0] = 0xB1; }
static void ovr_fn(Cpu *c) { c->x[0] = 0xFF; }

PC_TEST_FORK(core_hle, dispatch_multimodule_cache_hle_and_gating) {
    setenv("PAPERCUT_TRACE", "1", 1);
    setenv("PAPERCUT_TRACE_NO_ATEXIT", "1", 1);
    trace_init();

    const uint64_t m0_addrs[] = {0x7000100000ull, 0x7000200000ull};
    const GuestFn m0_fns[] = {mod0_fn1, mod0_fn2};
    const uint64_t m0_cnt = 2;

    const uint64_t m1_addrs[] = {0x7000500000ull};
    const GuestFn m1_fns[] = {mod1_fn1};
    const uint64_t m1_cnt = 1;

    const PcGameModule mods[2] = {
        {.name = "main", .base = 0x7000100000ull, .size = 0x200000, .fn_addrs = m0_addrs, .fn_ptrs = m0_fns, .fn_count = &m0_cnt},
        {.name = "sdk", .base = 0x7000500000ull, .size = 0x10000, .fn_addrs = m1_addrs, .fn_ptrs = m1_fns, .fn_count = &m1_cnt},
    };
    const PcGameTables tables = {.abi = PCGAME_ABI, .id = "multi", .modules = mods, .module_count = 2};

    dispatch_init(&tables);
    PC_ASSERT(dispatch_lookup(0x7000100000ull) == mod0_fn1, "mod0 binary search 0");
    PC_ASSERT(dispatch_lookup(0x7000200000ull) == mod0_fn2, "mod0 binary search 1");
    PC_ASSERT(dispatch_lookup(0x7000500000ull) == mod1_fn1, "mod1 binary search");
    PC_ASSERT(dispatch_lookup(0x7000300000ull) == NULL, "unmapped addr -> NULL");

    /* TLS cache + dispatch_override invalidation */
    Cpu c = {0};
    c.pc = 0x7000200000ull;
    rt_dispatch(&c);
    PC_EQ_HEX(c.x[0], 0xA2, "first call populates TLS cache");
    c.x[0] = 0;
    rt_dispatch(&c);
    PC_EQ_HEX(c.x[0], 0xA2, "TLS cache hit");

    dispatch_override(0x7000200000ull, ovr_fn);
    c.x[0] = 0;
    rt_dispatch(&c);
    PC_EQ_HEX(c.x[0], 0xFF, "dispatch_override invalidated TLS cache");

    /* hle_register dedup + unimplemented slot trace_stub */
    uint64_t h1 = hle_register("dup_sym", NULL);
    uint64_t h2 = hle_register("dup_sym", NULL);
    PC_EQ_HEX(h1, h2, "hle_register deduplicates by name");

    c.x[0] = 0x9999;
    c.pc = h1;
    rt_dispatch(&c);
    PC_EQ_U64(c.x[0], 0, "unimplemented HLE slot returns 0");

    char *jbuf = NULL;
    size_t jlen = 0;
    FILE *mf = open_memstream(&jbuf, &jlen);
    PC_ASSERT(mf != NULL, "open_memstream");
    trace_dump_json(mf);
    fclose(mf);
    PC_ASSERT(strstr(jbuf, "\"dup_sym\"") != NULL, "trace_stub recorded unimplemented HLE slot");
    free(jbuf);

    /* hle_lookup_impl env & backend gating */
    g_vk_ui_flag = false;
    PC_ASSERT(hle_lookup_impl("nvnBootstrapLoader") == NULL, "nvn gated off when Vulkan UI disabled");
    g_vk_ui_flag = true;
    PC_ASSERT(hle_lookup_impl("nvnBootstrapLoader") == hle_test_nvn_boot, "nvn enabled when Vulkan UI enabled");

    unsetenv("PAPERCUT_HID_HLE");
    PC_ASSERT(hle_lookup_impl("_ZN2nn3hid15GetNpadStyleSetERKj") == NULL, "HID HLE gated off without env");
    setenv("PAPERCUT_HID_HLE", "1", 1);
    PC_ASSERT(hle_lookup_impl("_ZN2nn3hid15GetNpadStyleSetERKj") == hle_test_hid_style, "HID HLE enabled with env=1");
}

/* ------------------------------------------------------------------ Tests: ipc.c */

/* Helper to construct a CMIF request into a 0x100-byte TLS IPC buffer */
static void build_cmif_msg(uint8_t *buf, uint16_t type, uint32_t cmd, const void *data, uint32_t data_len,
                           bool has_pid, uint64_t pid, const uint32_t *copy_h, int ncopy,
                           const uint32_t *move_h, int nmove, const IpcBuf *x, int nx,
                           const IpcBuf *a, int na, const IpcBuf *b, int nb, const IpcBuf *c, int nc) {
    memset(buf, 0, 0x100);
    uint32_t *w = (uint32_t *)buf;
    int has_hd = has_pid || ncopy > 0 || nmove > 0;
    w[0] = (uint32_t)type | ((uint32_t)nx << 16) | ((uint32_t)na << 20) | ((uint32_t)nb << 24);
    uint32_t cflags = nc == 0 ? 0 : (nc == 1 ? 2u : (uint32_t)(nc + 2));

    uint32_t *p = w + 2;
    if (has_hd) {
        *p++ = (has_pid ? 1u : 0u) | ((uint32_t)ncopy << 1) | ((uint32_t)nmove << 5);
        if (has_pid) { *p++ = (uint32_t)pid; *p++ = (uint32_t)(pid >> 32); }
        for (int i = 0; i < ncopy; i++) *p++ = copy_h[i];
        for (int i = 0; i < nmove; i++) *p++ = move_h[i];
    }
    for (int i = 0; i < nx; i++, p += 2) {
        p[0] = ((uint32_t)x[i].size << 16) | (uint32_t)(((x[i].addr >> 32) & 0xF) << 12) |
               (uint32_t)(((x[i].addr >> 36) & 0x7) << 6);
        p[1] = (uint32_t)x[i].addr;
    }
    for (int i = 0; i < na; i++, p += 3) {
        p[0] = (uint32_t)a[i].size;
        p[1] = (uint32_t)a[i].addr;
        p[2] = (uint32_t)(((a[i].addr >> 32) & 0xF) << 28) |
               (uint32_t)(((a[i].addr >> 36) & 0x7) << 2) |
               (uint32_t)(((a[i].size >> 32) & 0xF) << 24);
    }
    for (int i = 0; i < nb; i++, p += 3) {
        p[0] = (uint32_t)b[i].size;
        p[1] = (uint32_t)b[i].addr;
        p[2] = (uint32_t)(((b[i].addr >> 32) & 0xF) << 28) |
               (uint32_t)(((b[i].addr >> 36) & 0x7) << 2) |
               (uint32_t)(((b[i].size >> 32) & 0xF) << 24);
    }
    uint32_t *raw = p;
    uint8_t *aligned = (uint8_t *)(((uintptr_t)raw + 15) & ~(uintptr_t)15);
    uint32_t pad_words = (uint32_t)((aligned - (uint8_t *)raw) / 4);
    uint32_t payload_words = 4 + (data_len + 3) / 4;
    uint32_t raw_words = pad_words + payload_words + 4;
    w[1] = raw_words | (has_hd ? 0x80000000u : 0u) | (cflags << 10);

    memcpy(aligned, "SFCI", 4);
    *(uint32_t *)(aligned + 8) = cmd;
    if (data && data_len) memcpy(aligned + 16, data, data_len);
    if (nc > 0) {
        uint32_t *cdesc = raw + raw_words;
        for (int i = 0; i < nc; i++) {
            cdesc[2 * i] = (uint32_t)c[i].addr;
            cdesc[2 * i + 1] = (uint32_t)((c[i].addr >> 32) & 0xFFFF) | ((uint32_t)c[i].size << 16);
        }
    }
}

static uint32_t *read_cmif_resp_sfco(uint8_t *buf, uint32_t *out_ncopy, uint32_t *out_nmove,
                                     uint32_t *out_move0, bool is_domain, uint32_t *out_dom_id0) {
    uint32_t *w = (uint32_t *)buf;
    uint32_t *q = w + 2;
    uint32_t ncopy = 0, nmove = 0, move0 = 0;
    if (w[1] & 0x80000000u) {
        uint32_t hd = *q++;
        ncopy = (hd >> 1) & 0xF;
        nmove = (hd >> 5) & 0xF;
        q += ncopy;
        if (nmove > 0) move0 = q[0];
        q += nmove;
    }
    if (out_ncopy) *out_ncopy = ncopy;
    if (out_nmove) *out_nmove = nmove;
    if (out_move0) *out_move0 = move0;
    uint32_t *out = (uint32_t *)(((uintptr_t)q + 15) & ~(uintptr_t)15);
    if (is_domain) {
        uint32_t ndom = out[0];
        out += 4;
        if (out_dom_id0 && ndom > 0) *out_dom_id0 = out[4 + 1]; /* assumes 4B data */
    }
    return out;
}

PC_TEST_FORK(core_hle, ipc_cmif_tipc_domain_and_sm) {
    setenv("PAPERCUT_TRACE", "1", 1);
    setenv("PAPERCUT_TRACE_NO_ATEXIT", "1", 1);
    trace_init();
    reset_test_handles();
    memset(&g_reg_svc_state, 0, sizeof g_reg_svc_state);

    _Alignas(16) uint8_t msg[0x100];
    Cpu c = {0};
    c.tpidrro = (uint64_t)(uintptr_t)msg;

    /* 1. sm: named port + TIPC RegisterClient (type=16) + CMIF GetServiceHandle (known & unknown) */
    uint32_t sm_h = ipc_connect_named_port("sm:");
    PC_ASSERT(sm_h != 0, "connect sm:");
    PC_EQ_U64(ipc_connect_named_port("invalid:"), 0, "unknown named port returns 0");

    /* TIPC cmd 0 -> type 16 */
    memset(msg, 0, sizeof msg);
    uint32_t *tw = (uint32_t *)msg;
    tw[0] = 16; /* TIPC type 16 -> cmd 0 */
    tw[1] = 2;  /* 8 bytes raw */
    PC_EQ_INT(ipc_handle_request(&c, sm_h), 0, "TIPC sm: RegisterClient");
    PC_EQ_U64(tw[0], 16, "TIPC reply keeps type");
    PC_EQ_U64(tw[2], 0, "TIPC reply result=0");

    /* TIPC GetServiceHandle (cmd 1 -> type 17) for "tsvc" */
    memset(msg, 0, sizeof msg);
    tw[0] = 17;
    tw[1] = 2;
    memcpy(tw + 2, "tsvc\0\0\0\0", 8);
    PC_EQ_INT(ipc_handle_request(&c, sm_h), 0, "TIPC sm: GetServiceHandle('tsvc')");
    PC_ASSERT((tw[1] & 0x80000000u) != 0, "TIPC returned handle descriptor");
    uint32_t svc_h = tw[3];
    PC_ASSERT(svc_h != 0, "got session handle for tsvc");

    /* CMIF GetServiceHandle for unknown service -> stub=true */
    uint8_t unk_name[8] = "nosuch!";
    build_cmif_msg(msg, 4, 1, unk_name, 8, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    PC_EQ_INT(ipc_handle_request(&c, sm_h), 0, "CMIF sm: GetServiceHandle unknown");
    uint32_t unk_h = 0, nmove = 0;
    read_cmif_resp_sfco(msg, NULL, &nmove, &unk_h, false, NULL);
    PC_EQ_U64(nmove, 1, "moved unknown stub session");
    KSession *unk_sess = (KSession *)handle_get(unk_h);
    PC_ASSERT(unk_sess && unk_sess->svc && unk_sess->svc->stub, "unknown service marked stub=true");

    /* Send request to unknown stub -> succeeds with 0 */
    build_cmif_msg(msg, 4, 77, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    PC_EQ_INT(ipc_handle_request(&c, unk_h), 0, "stub service call succeeds");
    uint32_t *sfco = read_cmif_resp_sfco(msg, NULL, NULL, NULL, false, NULL);
    PC_EQ_U64(sfco[2], 0, "stub result 0");

    /* 2. CMIF X/A/B/C buffers + PID + copy/move handles (buffers must fit in 39-bit guest address space) */
    uint8_t *gbuf_page = mmap((void *)0x7094000000ull, 0x1000, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    PC_ASSERT(gbuf_page != MAP_FAILED, "mmap 39-bit guest buffer page");
    uint8_t *xbuf = gbuf_page + 0x000;
    uint8_t *abuf = gbuf_page + 0x100;
    uint8_t *bbuf = gbuf_page + 0x200;
    uint8_t *cbuf = gbuf_page + 0x300;
    memcpy(xbuf, "XDATA", 6);
    memcpy(abuf, "HELLO_A", 8);
    IpcBuf xb = {(uint64_t)(uintptr_t)xbuf, 16};
    IpcBuf ab = {(uint64_t)(uintptr_t)abuf, 16};
    IpcBuf bb = {(uint64_t)(uintptr_t)bbuf, 16};
    IpcBuf cb = {(uint64_t)(uintptr_t)cbuf, 16};
    uint32_t copy_h = 0x105u, move_h = 0x106u;
    uint32_t arg11 = 41u;
    build_cmif_msg(msg, 4, 11, &arg11, 4, true, 0x123456789ABCDEF0ull,
                   &copy_h, 1, &move_h, 1, &xb, 1, &ab, 1, &bb, 1, &cb, 1);
    PC_EQ_INT(ipc_handle_request(&c, svc_h), 0, "CMIF full buffers + PID + handles");

    PC_EQ_U64(g_reg_svc_state.last_cmd, 11, "cmd decoded");
    PC_EQ_HEX(g_reg_svc_state.last_pid, 0x123456789ABCDEF0ull, "PID decoded");
    PC_EQ_HEX(g_reg_svc_state.last_copy_h, 0x105u, "copy handle decoded");
    PC_EQ_HEX(g_reg_svc_state.last_move_h, 0x106u, "move handle decoded");
    PC_EQ_HEX(g_reg_svc_state.x0_addr, xb.addr, "X buf addr");
    PC_EQ_U64(g_reg_svc_state.x0_size, xb.size, "X buf size");
    PC_EQ_STR(g_reg_svc_state.echoed, "HELLO_A", "A buf contents");
    PC_EQ_HEX(g_reg_svc_state.b0_addr, bb.addr, "B buf addr");
    PC_EQ_HEX(g_reg_svc_state.c0_addr, cb.addr, "C buf addr");
    PC_EQ_HEX(*(uint32_t *)bbuf, 0xCAFEBABEu, "handler wrote B out_buf");
    sfco = read_cmif_resp_sfco(msg, NULL, NULL, NULL, false, NULL);
    PC_EQ_U64(sfco[4], 42, "CMIF reply word");

    /* 3. Domain conversion, sub-object creation, clone, domain close */
    build_cmif_msg(msg, 5, 3, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    PC_EQ_INT(ipc_handle_request(&c, svc_h), 0, "QueryPointerBufferSize");
    sfco = read_cmif_resp_sfco(msg, NULL, NULL, NULL, false, NULL);
    PC_EQ_HEX((uint16_t)sfco[4], 0x8000u, "pointer buffer size 0x8000");

    build_cmif_msg(msg, 5, 0, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    PC_EQ_INT(ipc_handle_request(&c, svc_h), 0, "ConvertCurrentObjectToDomain");
    sfco = read_cmif_resp_sfco(msg, NULL, NULL, NULL, false, NULL);
    PC_EQ_U64(sfco[4], 1, "domain root object ID = 1");

    /* CloneCurrentObject (control cmd 2) */
    build_cmif_msg(msg, 5, 2, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    PC_EQ_INT(ipc_handle_request(&c, svc_h), 0, "CloneCurrentObject");
    uint32_t clone_h = 0;
    read_cmif_resp_sfco(msg, NULL, &nmove, &clone_h, false, NULL);
    PC_ASSERT(clone_h != 0 && clone_h != svc_h, "CloneCurrentObject returned new handle");

    /* Call cmd 10 on domain obj 1 via clone_h to create domain sub-object */
    memset(msg, 0, sizeof msg);
    uint32_t *dw = (uint32_t *)msg;
    dw[0] = 4;
    dw[1] = 8 + 4; /* domain header (4 words) + SFCI header (4 words) + alignment */
    uint8_t *dp = (uint8_t *)(dw + 4); /* 16-byte aligned */
    dp[0] = 1; /* dcmd = send */
    *(uint16_t *)(dp + 2) = 16; /* dsize */
    *(uint32_t *)(dp + 4) = 1;  /* domain_obj = 1 */
    memcpy(dp + 16, "SFCI", 4);
    *(uint32_t *)(dp + 24) = 10; /* cmd 10 -> return sub-object */
    PC_EQ_INT(ipc_handle_request(&c, clone_h), 0, "domain cmd 10");
    uint32_t sub_id = 0;
    sfco = read_cmif_resp_sfco(msg, NULL, NULL, NULL, true, &sub_id);
    PC_EQ_HEX(sfco[4], 0x12345678u, "domain cmd 10 reply data");
    PC_EQ_U64(sub_id, 2, "domain assigned sub-object id 2");

    /* Close domain sub-object id 2 (dcmd=2) */
    memset(msg, 0, sizeof msg);
    dw[0] = 4;
    dw[1] = 8;
    dp[0] = 2; /* dcmd = close */
    *(uint32_t *)(dp + 4) = sub_id;
    PC_EQ_INT(ipc_handle_request(&c, svc_h), 0, "domain close sub-object 2");
    PC_EQ_INT(g_reg_svc_state.closed, 1, "sub-object on_close fired");

    /* Calling closed domain object returns 0xE401 */
    memset(msg, 0, sizeof msg);
    dw[0] = 4;
    dw[1] = 12;
    dp[0] = 1;
    *(uint16_t *)(dp + 2) = 16;
    *(uint32_t *)(dp + 4) = sub_id;
    memcpy(dp + 16, "SFCI", 4);
    *(uint32_t *)(dp + 24) = 5;
    PC_EQ_HEX((uint32_t)ipc_handle_request(&c, svc_h), 0xE401u, "closed domain obj -> R_INVALID_HANDLE");
    munmap(gbuf_page, 0x1000);
}

/* ------------------------------------------------------------------ Bug Probes (PC_XFAIL) */

PC_TEST_FORK(core_hle, trace_svc_name_table_alignment) {
    setenv("PAPERCUT_TRACE", "1", 1);
    setenv("PAPERCUT_TRACE_NO_ATEXIT", "1", 1);
    trace_init();

    trace_svc(0x21, 0, false); /* 0x21 is SendSyncRequest in kernel.c */
    char *buf = NULL;
    size_t len = 0;
    FILE *mf = open_memstream(&buf, &len);
    PC_ASSERT(mf != NULL, "open_memstream");
    trace_dump_json(mf);
    fclose(mf);

    bool ok = strstr(buf, "\"SendSyncRequest\"") != NULL &&
              strstr(buf, "\"SendAsyncRequestWithUserBuffer\"") == NULL;
    free(buf);
    PC_ASSERT(ok, "svc 0x21 must be named SendSyncRequest, not SendAsyncRequestWithUserBuffer");
}

PC_TEST_FORK(core_hle, ipc_rejects_bad_sfci_magic) {
    reset_test_handles();
    memset(&g_reg_svc_state, 0, sizeof g_reg_svc_state);
    Service *svc = service_new("tsvc", test_svc_handler, &g_reg_svc_state);
    KSession *ks = calloc(1, sizeof *ks);
    ks->obj.type = KOBJ_SESSION;
    ks->svc = svc;
    svc->refs = 1;
    uint32_t h = kernel_new_handle(&ks->obj);

    _Alignas(16) uint8_t msg[0x100];
    build_cmif_msg(msg, 4, 55, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    /* Corrupt SFCI magic at offset 16 (msg + 16) to "XXXX" */
    memcpy(msg + 16, "XXXX", 4);

    Cpu c = {0};
    c.tpidrro = (uint64_t)(uintptr_t)msg;
    int rc = ipc_handle_request(&c, h);
    PC_ASSERT(rc != 0 && g_reg_svc_state.last_cmd != 55,
              "bad SFCI magic must fail without invoking handler");
}

PC_TEST_FORK(core_hle, ipc_bounds_descriptors_and_tls_response) {
    reset_test_handles();
    memset(&g_reg_svc_state, 0, sizeof g_reg_svc_state);
    Service *svc = service_new("tsvc", test_svc_handler, &g_reg_svc_state);
    KSession *ks = calloc(1, sizeof *ks);
    ks->obj.type = KOBJ_SESSION;
    ks->svc = svc;
    svc->refs = 1;
    uint32_t h = kernel_new_handle(&ks->obj);

    _Alignas(16) uint8_t msg[0x300];
    memset(msg, 0xDE, sizeof msg);
    build_cmif_msg(msg, 4, 12, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);

    Cpu c = {0};
    c.tpidrro = (uint64_t)(uintptr_t)msg;
    (void)ipc_handle_request(&c, h);
    PC_EQ_HEX(msg[0x100], 0xDEu, "ipc_handle_request must not overflow past 0x100-byte TLS buffer");
}

PC_TEST_FORK(core_hle, ipc_domain_refcounts_and_lifecycle) {
    reset_test_handles();
    memset(&g_reg_svc_state, 0, sizeof g_reg_svc_state);
    Service *svc = service_new("tsvc", test_svc_handler, &g_reg_svc_state);
    svc->on_close = test_svc_on_close;
    KSession *ks = calloc(1, sizeof *ks);
    ks->obj.type = KOBJ_SESSION;
    ks->svc = svc;
    svc->refs = 1;
    uint32_t h = kernel_new_handle(&ks->obj);

    _Alignas(16) uint8_t msg[0x100];
    Cpu c = {0};
    c.tpidrro = (uint64_t)(uintptr_t)msg;

    /* ConvertCurrentObjectToDomain */
    build_cmif_msg(msg, 5, 0, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    ipc_handle_request(&c, h);

    /* Clone session so 2 domain sessions exist */
    build_cmif_msg(msg, 5, 2, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    ipc_handle_request(&c, h);
    uint32_t clone_h = 0;
    read_cmif_resp_sfco(msg, NULL, NULL, &clone_h, false, NULL);

    /* Close domain object 1 via dcmd=2 */
    memset(msg, 0, sizeof msg);
    uint32_t *dw = (uint32_t *)msg;
    dw[0] = 4; dw[1] = 8;
    uint8_t *dp = (uint8_t *)(dw + 4);
    dp[0] = 2;
    *(uint32_t *)(dp + 4) = 1;
    ipc_handle_request(&c, h);

    /* Close both domain sessions */
    build_cmif_msg(msg, 2, 0, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    ipc_handle_request(&c, h);
    build_cmif_msg(msg, 2, 0, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    ipc_handle_request(&c, clone_h);

    PC_EQ_INT(g_reg_svc_state.closed, 1, "service must be released exactly once after domain + sessions close");
}

PC_TEST_FORK(core_hle, setjmp_slot_reuse_over_256) {
    Cpu c = {0};
    for (int i = 0; i < 300; i++) {
        jmp_buf *jb = rt_setjmp_slot(&c, 0x7200001000ull + (uint64_t)i * 0x100ull);
        PC_ASSERT(jb != NULL, "rt_setjmp_slot returned NULL");
    }
}

PC_TEST_FORK(core_hle, sm_service_validation_and_commands) {
    uint32_t sm_h = ipc_connect_named_port("sm:");
    PC_ASSERT(sm_h != 0, "ConnectToNamedPort(sm:) succeeds");

    _Alignas(16) uint8_t tls[0x100];  // (as a guest thread's: the reply's place depends on it)
    Cpu c = {0};
    c.tpidrro = (uint64_t)(uintptr_t)tls;

    /* Empty service name rejected */
    uint8_t empty_name[8] = {0};
    build_cmif_msg(tls, 4, 1, empty_name, 8, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    PC_EQ_HEX(ipc_handle_request(&c, sm_h), 0u, "sm: GetServiceHandle IPC transport succeeds");
    PC_EQ_HEX(((uint32_t *)tls)[6], (6u << 9) | 21u, "sm: GetServiceHandle rejects empty name");

    /* RegisterService / UnregisterService / DetachClient succeed */
    for (uint32_t cmd = 2; cmd <= 4; cmd++) {
        build_cmif_msg(tls, 4, cmd, empty_name, 8, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
        PC_EQ_HEX(ipc_handle_request(&c, sm_h), 0u, "sm: cmds 2..4 succeed");
        PC_EQ_HEX(((uint32_t *)tls)[6], 0u, "sm: cmds 2..4 result == 0");
    }

    /* Unknown sm: command returns error */
    build_cmif_msg(tls, 4, 99, NULL, 0, false, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
    PC_EQ_HEX(ipc_handle_request(&c, sm_h), 0u, "sm: unknown cmd IPC transport succeeds");
    PC_EQ_HEX(((uint32_t *)tls)[6], (7u << 9) | 21u, "sm: unknown cmd returns MAKE_RESULT(21, 7)");
}

PC_MAIN()
