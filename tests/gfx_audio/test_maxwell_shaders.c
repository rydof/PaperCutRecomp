#include "tests/harness/pc_test.h"
#include "runtime/nvn/maxwell/shader.h"
#include "runtime/nvn/program_bind.h"
#include "runtime/dispatch.h"
#include "runtime/hle.h"
#include "runtime/rt.h"

#include <shaderc/shaderc.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// ---- Minimal stubs for runtime/dispatch.c + runtime/nvn/nvn_boot.c ----
void rt_thread_pause_point(void) {}
void *kernel_current_thread(void) { return NULL; }
const char *loader_symbol_at(uint64_t addr, uint64_t *offset) {
    (void)addr;
    if (offset) *offset = 0;
    return NULL;
}
void rt_fatal_trace(void) { abort(); }

static uint64_t g_mock_sdk_boot = 0;
static uint64_t g_mock_sym_boot = 0;
static uint64_t g_mock_real_gpa = 0;
static int g_guest_call_count = 0;
static uint64_t g_last_guest_target = 0;
static char g_last_boot_arg[64] = {0};

uint64_t loader_find_symbol_in(const char *module, const char *name) {
    if (module && name && strcmp(module, "sdk") == 0 && strcmp(name, "nvnBootstrapLoader") == 0) {
        return g_mock_sdk_boot;
    }
    return 0;
}

uint64_t loader_find_symbol(const char *name) {
    if (name && strcmp(name, "nvnBootstrapLoader") == 0) {
        return g_mock_sym_boot;
    }
    return 0;
}

static void mock_guest_bootstrap(Cpu *c) {
    g_guest_call_count++;
    g_last_guest_target = c->pc;
    const char *arg = (const char *)(uintptr_t)c->x[0];
    if (arg) snprintf(g_last_boot_arg, sizeof(g_last_boot_arg), "%s", arg);
    c->x[0] = g_mock_real_gpa;
}

static void mock_guest_gpa(Cpu *c) {
    g_guest_call_count++;
    g_last_guest_target = c->pc;
    c->x[0] = 0x7000ABCDEF00ULL;
}

static void register_mock_guest_funcs(void) {
    static const uint64_t addrs[] = {0x7000100000ULL, 0x7000200000ULL};
    static const GuestFn fns[] = {mock_guest_bootstrap, mock_guest_gpa};
    static const uint64_t count = 2;
    static const PcGameModule mod = {
        .name = "sdk",
        .base = 0x7000100000ULL,
        .size = 0x200000ULL,
        .build_id = "synthetic",
        .fn_addrs = addrs,
        .fn_ptrs = fns,
        .fn_count = &count,
    };
    static const PcGameTables tables = {
        .abi = PCGAME_ABI,
        .id = "synthetic",
        .modules = &mod,
        .module_count = 1,
    };
    dispatch_init(&tables);
}

HLE_FUNC("nvnDeviceInitialize", mock_nvn_device_initialize) {
    (void)c;
    c->x[0] = 1;
}

typedef struct { const char *name; HostFn fn; } HleImplView;
extern const HleImplView __start_hle_impls[] __attribute__((weak));
extern const HleImplView __stop_hle_impls[] __attribute__((weak));

static HostFn find_hle_entry_raw(const char *name) {
    for (const HleImplView *p = __start_hle_impls; p < __stop_hle_impls; p++) {
        if (p->name && strcmp(p->name, name) == 0) return p->fn;
    }
    return NULL;
}

// ---- Maxwell SM 5.x test binary builder ----
// Encodes 3 instruction groups (12 words = 96 bytes, with BRA -8 padding at word[11] so binary ends at 11 words = 88 bytes):
//   group 0: sched, MOV32I r0 1.0f, MOV r1 r0, FADD r2 r0 r1
//   group 1: sched, IADD r3 r2 r1, @P0 BRA +16 (to word[9]), IADD r3 r3 r0
//   group 2: sched, FADD r0 r2 r0, EXIT, BRA -8 (self-branch padding)
static size_t build_test_maxwell_binary(uint8_t *buf, size_t cap, int stage, uint32_t omap_target) {
    memset(buf, 0, cap);
    size_t head = (stage == STAGE_COMPUTE) ? 0 : 0x80;
    if (stage != STAGE_COMPUTE) {
        uint32_t magic = 0x12345678u;
        memcpy(buf, &magic, 4);
        uint32_t sph0 = 0;
        if (stage == STAGE_VERTEX) sph0 = 1u << 10;
        else if (stage == STAGE_FRAGMENT) sph0 = 5u << 10;
        memcpy(buf + 0x30, &sph0, 4);
        if (stage == STAGE_FRAGMENT) {
            memcpy(buf + 0x30 + 0x48, &omap_target, 4);
        }
    }

    uint64_t *w = (uint64_t *)(buf + head);
    // Group 0
    w[0] = 0;  // sched
    w[1] = 0x0100000000070000ull | (0x3f800000ull << 20) | 0ull;  // MOV32I r0, 1.0f
    w[2] = 0x5c98000000070000ull | (0ull << 20) | 1ull;           // MOV r1, r0
    w[3] = 0x5c58000000070000ull | (1ull << 20) | (0ull << 8) | 2ull;  // FADD r2, r0, r1
    // Group 1
    w[4] = 0;  // sched
    w[5] = 0x5c10000000070000ull | (1ull << 20) | (2ull << 8) | 3ull;  // IADD r3, r2, r1
    w[6] = 0xe24000000000000full | (16ull << 20);                       // @P0 BRA +16 (pc 0x30 -> 0x48 = word[9])
    w[7] = 0x5c10000000070000ull | (0ull << 20) | (3ull << 8) | 3ull;  // IADD r3, r3, r0
    // Group 2
    w[8] = 0;  // sched
    w[9] = 0x5c58000000070000ull | (0ull << 20) | (2ull << 8) | 0ull;  // FADD r0, r2, r0
    w[10] = 0xe30000000007000full;                                     // EXIT
    w[11] = 0xe24000000007000full | (0xFFFFF8ull << 20);               // BRA -8 (self-branch pad)
    // Add extra trailing junk after BRA -8 to verify maxwell_binary_size stops at word[11]
    w[12] = 0xDEADBEEFCAFEBABEull;
    return head + 11 * 8;
}

static void verify_stage_translation(int stage, shaderc_shader_kind skind, uint32_t omap_target) {
    uint8_t bin[512];
    size_t expected_sz = build_test_maxwell_binary(bin, sizeof(bin), stage, omap_target);
    size_t got_sz = maxwell_binary_size(bin, sizeof(bin), stage);
    PC_EQ_U64(got_sz, expected_sz, "maxwell_binary_size stops before BRA -8 pad");

    // 1. MSL translation (key.glsl = false)
    ShaderKey key_msl = {0};
    key_msl.glsl = 0;
    ShaderInfo *msl = maxwell_translate(bin, sizeof(bin), stage, &key_msl);
    PC_ASSERT(msl != NULL && msl->msl != NULL, "MSL translation must succeed");
    PC_EQ_INT(msl->stage, stage, "ShaderInfo stage matches");
    PC_ASSERT(strstr(msl->msl, "#include <metal_stdlib>") != NULL, "MSL header present");
    PC_ASSERT(strstr(msl->msl, "main0") != NULL, "MSL entry point main0 present");
    PC_ASSERT(strstr(msl->msl, "switch (pc)") != NULL, "MSL branchy switch(pc) present");
    PC_ASSERT(msl->num_insts >= 8, "num_insts counted");
    maxwell_free(msl);

    // 2. Vulkan GLSL translation (key.glsl = true) + real shaderc SPIR-V compile
    ShaderKey key_glsl = {0};
    key_glsl.glsl = 1;
    key_glsl.flip_y = (stage == STAGE_VERTEX);
    key_glsl.depth_minus_one = (stage == STAGE_VERTEX);
    ShaderInfo *glsl = maxwell_translate(bin, sizeof(bin), stage, &key_glsl);
    PC_ASSERT(glsl != NULL && glsl->msl != NULL, "GLSL translation must succeed");
    PC_ASSERT(strstr(glsl->msl, "#version 460") != NULL, "GLSL #version 460 present");
    PC_ASSERT(strstr(glsl->msl, "void main()") != NULL, "GLSL void main() present");
    if (stage == STAGE_VERTEX) {
        PC_ASSERT(strstr(glsl->msl, "gl_Position") != NULL, "vertex GLSL writes gl_Position");
    } else if (stage == STAGE_FRAGMENT) {
        PC_ASSERT(strstr(glsl->msl, "layout(location = 0) out vec4 c0;") != NULL,
                  "fragment GLSL declares color output c0");
    } else {
        PC_ASSERT(strstr(glsl->msl, "local_size_x_id = 0") != NULL,
                  "compute GLSL declares specialization local size");
    }

    shaderc_compiler_t comp = shaderc_compiler_initialize();
    PC_ASSERT(comp != NULL, "shaderc_compiler_initialize");
    shaderc_compile_options_t opts = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(opts, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    shaderc_compile_options_set_optimization_level(opts, shaderc_optimization_level_zero);
    shaderc_compilation_result_t res = shaderc_compile_into_spv(
        comp, glsl->msl, strlen(glsl->msl), skind, "test_shader.glsl", "main", opts);
    shaderc_compile_options_release(opts);
    PC_ASSERT(res != NULL, "shaderc result non-null");
    PC_EQ_INT(shaderc_result_get_compilation_status(res), shaderc_compilation_status_success,
              shaderc_result_get_error_message(res));
    size_t spv_len = shaderc_result_get_length(res);
    PC_ASSERT(spv_len >= 20 && (spv_len % 4) == 0, "SPIR-V byte size valid");
    const uint32_t *words = (const uint32_t *)shaderc_result_get_bytes(res);
    PC_EQ_HEX(words[0], 0x07230203u, "SPIR-V magic 0x07230203");
    shaderc_result_release(res);
    shaderc_compiler_release(comp);
    maxwell_free(glsl);
}

PC_TEST(gfx_audio, maxwell_translate_vs_fs_cs_and_spirv) {
    verify_stage_translation(STAGE_VERTEX, shaderc_vertex_shader, 0);
    verify_stage_translation(STAGE_FRAGMENT, shaderc_fragment_shader, 0xF);
    verify_stage_translation(STAGE_COMPUTE, shaderc_compute_shader, 0);
}

PC_TEST(gfx_audio, maxwell_malformed_opcode_and_small_size) {
    uint8_t bin[256];
    memset(bin, 0, sizeof(bin));
    uint32_t magic = 0x12345678u;
    memcpy(bin, &magic, 4);
    uint32_t sph0 = 1u << 10;
    memcpy(bin + 0x30, &sph0, 4);
    uint64_t *w = (uint64_t *)(bin + 0x80);
    w[0] = 0;
    w[1] = 0xFFFFFFFFFFFFFFFFull;  // illegal / unknown opcode
    w[2] = 0xe30000000007000full;  // EXIT

    ShaderKey key = {.glsl = 1};
    ShaderInfo *info = maxwell_translate(bin, sizeof(bin), STAGE_VERTEX, &key);
    PC_ASSERT(info != NULL, "info non-null on unknown opcode");
    PC_ASSERT(info->msl == NULL, "unknown opcode yields msl == NULL");
    PC_ASSERT(info->error[0] != '\0', "unknown opcode sets error message");
    maxwell_free(info);

    // maxwell_binary_size handles truncated size <= 0x80 safely
    PC_EQ_U64(maxwell_binary_size(bin, 0, STAGE_VERTEX), 0, "binary_size(0) == 0");
    PC_EQ_U64(maxwell_binary_size(bin, 0x40, STAGE_FRAGMENT), 0x40, "binary_size(0x40) == 0x40");
    PC_EQ_U64(maxwell_binary_size(bin, 0, STAGE_COMPUTE), 0, "binary_size(0, CS) == 0");

    // Compute zero-size: code_end(blob, 0) returns 0, emits empty valid kernel
    ShaderInfo *cs0 = maxwell_translate(bin, 0, STAGE_COMPUTE, &key);
    PC_ASSERT(cs0 != NULL && cs0->msl != NULL, "zero-size compute translates empty kernel");
    maxwell_free(cs0);
}

PC_TEST_FORK(gfx_audio, maxwell_translate_truncated_oob_crash) {
    long pg = sysconf(_SC_PAGESIZE);
    PC_ASSERT(pg > 0, "page size");
    uint8_t *mem = mmap(NULL, (size_t)pg * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    PC_ASSERT(mem != MAP_FAILED, "mmap guard test buffer");
    PC_ASSERT(mprotect(mem + pg, (size_t)pg, PROT_NONE) == 0, "mprotect guard page");

    uint8_t *trunc = mem + pg - 16;
    memset(trunc, 0, 16);
    ShaderKey key = {.glsl = 1};
    // Truncated 16-byte fragment shader right before PROT_NONE guard page:
    // maxwell_translate reads sph+0x48 (trunc+0x78) and underflows (16 - 0x80) -> SIGSEGV
    ShaderInfo *info = maxwell_translate(trunc, 16, STAGE_FRAGMENT, &key);
    if (info) {
        PC_ASSERT(info->msl == NULL, "truncated fragment binary must fail cleanly without OOB read");
        maxwell_free(info);
    }
    munmap(mem, (size_t)pg * 2);
}

// ---- program_bind.c tests ----

PC_TEST(gfx_audio, program_bind_merge_overwrite_clear) {
    NvnProgram combined = {0}, vs = {0}, fs = {0}, fs2 = {0}, cs = {0};

    vs.stage_mask = 1u << 0;
    vs.stages[0].stage = 0;
    vs.stages[0].code_addr = 0x1000;
    vs.stages[0].control = (const uint8_t *)(uintptr_t)0x1001;
    vs.stages[0].const_offset = 0x40;
    vs.stages[0].const_size = 0x100;

    fs.stage_mask = 1u << 1;
    fs.stages[1].stage = 1;
    fs.stages[1].code_addr = 0x2000;
    fs.stages[1].control = (const uint8_t *)(uintptr_t)0x2001;

    fs2.stage_mask = 1u << 1;
    fs2.stages[1].stage = 1;
    fs2.stages[1].code_addr = 0x3000;
    fs2.stages[1].control = (const uint8_t *)(uintptr_t)0x3001;

    cs.stage_mask = 1u << 5;
    cs.stages[5].stage = 5;
    cs.stages[5].code_addr = 0x5000;

    // Stage-mask merging
    nvn_program_bind_stage(&combined, &vs, 1u << 0);
    nvn_program_bind_stage(&combined, &fs, 1u << 1);
    PC_EQ_HEX(combined.stage_mask, 0x3u, "VS + FS merged");
    PC_EQ_HEX(combined.stages[0].code_addr, 0x1000, "VS code_addr retained");
    PC_EQ_INT(combined.stages[0].const_size, 0x100, "VS const_size retained");
    PC_EQ_HEX(combined.stages[1].code_addr, 0x2000, "FS code_addr merged");

    // Partial overwrite: replace stage 1 without touching stage 0
    nvn_program_bind_stage(&combined, &fs2, 1u << 1);
    PC_EQ_HEX(combined.stage_mask, 0x3u, "partial overwrite preserves stage 0");
    PC_EQ_HEX(combined.stages[0].code_addr, 0x1000, "stage 0 untouched");
    PC_EQ_HEX(combined.stages[1].code_addr, 0x3000, "stage 1 updated to fs2");

    // Merge compute while keeping VS+FS
    nvn_program_bind_stage(&combined, &cs, 1u << 5);
    PC_EQ_HEX(combined.stage_mask, 0x23u, "multi-stage retention VS+FS+CS");
    PC_EQ_HEX(combined.stages[5].code_addr, 0x5000, "CS bound");

    // Binding a src that lacks a masked stage bit clears that destination stage
    nvn_program_bind_stage(&combined, &vs, (1u << 0) | (1u << 5));
    PC_EQ_HEX(combined.stage_mask, 0x3u, "missing stage bit in src clears stage 5");
    PC_EQ_HEX(combined.stages[5].code_addr, 0, "stage 5 zeroed");

    // NULL src clears only the requested bits
    nvn_program_bind_stage(&combined, NULL, 1u << 0);
    PC_EQ_HEX(combined.stage_mask, 0x2u, "NULL src clears only bit 0");
    PC_EQ_HEX(combined.stages[0].code_addr, 0, "stage 0 cleared");
    PC_EQ_HEX(combined.stages[1].code_addr, 0x3000, "stage 1 remains");

    nvn_program_bind_stage(&combined, NULL, 0x3Fu);
    PC_EQ_HEX(combined.stage_mask, 0, "NULL src with all stage bits clears all");
}

// ---- nvn_boot.c tests ----

PC_TEST_FORK(gfx_audio, nvn_boot_vulkan_ui_on) {
    setenv("PAPERCUT_NVN_UI", "1", 1);
    HostFn boot_fn = hle_lookup_impl("nvnBootstrapLoader");
    HostFn gpa_fn = hle_lookup_impl("nvnDeviceGetProcAddress");
    PC_ASSERT(boot_fn != NULL && gpa_fn != NULL, "PAPERCUT_NVN_UI=1 enables NVN bootstrap HLE");

    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)"nvnDeviceGetProcAddress";
    boot_fn(&c);
    uint64_t gpa_addr = c.x[0];
    PC_ASSERT(gpa_addr >= HLE_BASE && gpa_addr < HLE_BASE + HLE_SIZE,
              "nvnBootstrapLoader returns registered HLE slot");

    // Repeat lookup returns identical slot
    memset(&c, 0, sizeof(c));
    c.x[0] = (uint64_t)(uintptr_t)"nvnDeviceGetProcAddress";
    boot_fn(&c);
    PC_EQ_HEX(c.x[0], gpa_addr, "repeat lookup returns same HLE slot");

    // NULL / empty proc names return 0
    memset(&c, 0, sizeof(c));
    c.x[0] = 0;
    boot_fn(&c);
    PC_EQ_U64(c.x[0], 0, "nvnBootstrapLoader(NULL) -> 0");

    memset(&c, 0, sizeof(c));
    c.x[0] = (uint64_t)(uintptr_t)"";
    boot_fn(&c);
    PC_EQ_U64(c.x[0], 0, "nvnBootstrapLoader(\"\") -> 0");

    // nvnDeviceGetProcAddress(dev, name)
    memset(&c, 0, sizeof(c));
    c.x[0] = 0x1234;
    c.x[1] = (uint64_t)(uintptr_t)"nvnDeviceInitialize";
    gpa_fn(&c);
    PC_ASSERT(c.x[0] >= HLE_BASE && c.x[0] < HLE_BASE + HLE_SIZE,
              "nvnDeviceGetProcAddress returns slot for known func");

    memset(&c, 0, sizeof(c));
    c.x[1] = 0;
    gpa_fn(&c);
    PC_EQ_U64(c.x[0], 0, "nvnDeviceGetProcAddress(NULL) -> 0");

    memset(&c, 0, sizeof(c));
    c.x[1] = (uint64_t)(uintptr_t)"";
    gpa_fn(&c);
    PC_EQ_U64(c.x[0], 0, "nvnDeviceGetProcAddress(\"\") -> 0");
}

PC_TEST_FORK(gfx_audio, nvn_boot_vulkan_ui_off_no_guest) {
    setenv("PAPERCUT_NVN_UI", "0", 1);
    PC_ASSERT(hle_lookup_impl("nvnBootstrapLoader") == NULL, "PAPERCUT_NVN_UI=0 gates bootstrap HLE");
    PC_ASSERT(hle_lookup_impl("nvnDeviceGetProcAddress") == NULL, "PAPERCUT_NVN_UI=0 gates gpa HLE");

    HostFn boot_fn = find_hle_entry_raw("nvnBootstrapLoader");
    HostFn gpa_fn = find_hle_entry_raw("nvnDeviceGetProcAddress");
    PC_ASSERT(boot_fn != NULL && gpa_fn != NULL, "HLE entries compiled into section");

    g_mock_sdk_boot = 0;
    g_mock_sym_boot = 0;
    g_guest_call_count = 0;

    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)"nvnDeviceGetProcAddress";
    boot_fn(&c);
    PC_EQ_U64(c.x[0], 0, "without guest sdk symbol, bootstrap returns 0");
    PC_EQ_INT(g_guest_call_count, 0, "no guest_call when symbol absent");

    memset(&c, 0, sizeof(c));
    c.x[1] = (uint64_t)(uintptr_t)"nvnDeviceInitialize";
    gpa_fn(&c);
    PC_EQ_U64(c.x[0], 0, "without guest sdk symbol, GetProcAddress returns 0");
    PC_EQ_INT(g_guest_call_count, 0, "no guest_call when symbol absent");
}

PC_TEST_FORK(gfx_audio, nvn_boot_vulkan_ui_off_forwards_to_guest) {
    setenv("PAPERCUT_NVN_UI", "0", 1);
    register_mock_guest_funcs();
    HostFn boot_fn = find_hle_entry_raw("nvnBootstrapLoader");
    HostFn gpa_fn = find_hle_entry_raw("nvnDeviceGetProcAddress");
    PC_ASSERT(boot_fn != NULL && gpa_fn != NULL, "HLE entries present");

    g_mock_sdk_boot = 0x7000100000ULL;
    g_mock_real_gpa = 0x7000200000ULL;
    g_guest_call_count = 0;

    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)"nvnDeviceGetProcAddress";
    boot_fn(&c);
    PC_EQ_INT(g_guest_call_count, 1, "nvnBootstrapLoader forwards to guest sdk symbol");
    PC_EQ_HEX(g_last_guest_target, g_mock_sdk_boot, "guest_call target == sdk bootstrap");
    PC_EQ_HEX(c.x[0], g_mock_real_gpa, "returns guest real gpa");

    g_guest_call_count = 0;
    memset(&c, 0, sizeof(c));
    c.x[0] = 0xDEAD;
    c.x[1] = (uint64_t)(uintptr_t)"nvnDeviceInitialize";
    gpa_fn(&c);
    PC_EQ_INT(g_guest_call_count, 2, "GetProcAddress calls guest bootstrap then real_gpa");
    PC_EQ_HEX(g_last_guest_target, g_mock_real_gpa, "second guest_call hits real_gpa");
    PC_EQ_STR(g_last_boot_arg, "nvnDeviceGetProcAddress", "bootstrapped nvnDeviceGetProcAddress");
    PC_EQ_HEX(c.x[0], 0x7000ABCDEF00ULL, "returns guest real_gpa result");
}

PC_TEST_FORK(gfx_audio, maxwell_alu_fadd_and_exit_shader_compiles) {
    verify_stage_translation(STAGE_VERTEX, shaderc_vertex_shader, 0xF);
}

PC_MAIN()
