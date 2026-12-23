#include "tests/harness/pc_test.h"
#include "runtime/hle.h"
#include "runtime/rt.h"
#include "runtime/nvn/nvn.h"
#include "runtime/nvn/tegra.h"
#include "runtime/nvn/controller_icons.h"
#include "runtime/nvn/vulkan/tex_geometry.h"
#include "runtime/nvn/vulkan/overlap.h"
#include "runtime/compat/game_sites.h"
#include "runtime/compat/output_scale.h"
#include "runtime/compat/perfmon.h"
#include "runtime/compat/settings.h"
#include "runtime/compat/imageload.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// ---- Headless backend / renderer / runtime stubs ----
GameSites g_site = {0};
static uint64_t g_present_count = 1;
static uint64_t g_fence_seq = 1;
static uint64_t g_completed_seq = 1;
static uint64_t g_now_ns = 1000000000ull;

static int g_backend_init_calls = 0;
static int g_backend_exec_calls = 0;
static uint64_t g_last_exec_handle = 0;
static int g_backend_present_calls = 0;
static NvnTexture *g_last_presented_tex = NULL;
static int g_backend_tex_destroyed_calls = 0;
static NvnTexture *g_last_destroyed_tex = NULL;
static int g_backend_pool_written_calls = 0;
static uint64_t g_last_written_addr = 0;
static uint64_t g_last_written_size = 0;
static int g_renderer_sync_calls = 0;
static int g_renderer_wait_calls = 0;
static uint64_t g_last_wait_seq = 0;

void backend_init(void) { g_backend_init_calls++; }
static _Atomic bool g_exec_hold;  // backend_execute waits while set: what is queued after it stays queued
void backend_execute(uint64_t handle) {
    for (int i = 0; g_exec_hold && i < 10000; i++) usleep(200);  // (2 s at most: a broken test must not hang)
    g_backend_exec_calls++;
    g_last_exec_handle = handle;
}
void backend_present(NvnTexture *tex) { g_backend_present_calls++; g_last_presented_tex = tex; g_present_count++; }
void backend_texture_destroyed(NvnTexture *tex) { g_backend_tex_destroyed_calls++; g_last_destroyed_tex = tex; }
void backend_pool_written(uint64_t addr, uint64_t size) {
    g_backend_pool_written_calls++;
    g_last_written_addr = addr;
    g_last_written_size = size;
}

uint64_t renderer_present_count(void) { return g_present_count; }
uint64_t renderer_fence_seq(void) { return g_fence_seq; }
void renderer_wait_seq(uint64_t seq) { g_renderer_wait_calls++; g_last_wait_seq = seq; }
void renderer_sync(void) { g_renderer_sync_calls++; }
void renderer_flush(void) {}
uint64_t vk_completed_seq(void) { return g_completed_seq; }

static bool g_stub_dlssg = false;
static int g_stub_dlssg_max_mult = 2;
static bool g_stub_dlss = false;
static bool g_stub_hdr = false;
static bool g_stub_fsr3 = false;
static bool g_stub_mvec = false;

bool vk_dlssg_available(void) { return g_stub_dlssg; }
int vk_dlssg_max_mult(void) { return g_stub_dlssg_max_mult; }
bool vk_dlss_available(void) { return g_stub_dlss; }
bool vk_hdr_output(void) { return g_stub_hdr; }
bool fsr3_available(void) { return g_stub_fsr3; }
bool mvec_enabled(void) { return g_stub_mvec; }

bool framepace_on(void) { return false; }
uint64_t framepace_period_ns(void) { return 16666667ull; }
void framepace_presented(uint64_t t, bool on_grid) { (void)t; (void)on_grid; }
void perfmon_frame(void) {}
void perfmon_snapshot(PerfStats *out) { if (out) memset(out, 0, sizeof(*out)); }
void prof_thread_name(const char *name) { (void)name; }
void control_prof_thread(const char *name) { (void)name; }
void audout_pump(void) {}

bool kernel_virtual_time_enabled(void) { return true; }
uint64_t kernel_virtual_now_ns(void) { return g_now_ns; }
void kernel_virtual_time_advance_frame(void) { g_now_ns += 16666667ull; }
uint32_t kernel_current_thread_handle(void) { return 1; }
void kernel_host_work_begin(void) {}
void kernel_host_work_end(void) {}
void kernel_sleep_until_ns(uint64_t t) { (void)t; }
void kernel_watch_write(const char *what, uint64_t addr, uint64_t len) { (void)what; (void)addr; (void)len; }
void kernel_sample_host_thread(void) {}

uint64_t plat_now_ns(void) { return g_now_ns; }
void plat_thread_elevate(void) {}
int plat_cpu_count(void) { return 4; }
void rt_fatal_trace(void) { abort(); }

// Guest callback intercept for cmdbuf OOM testing
static int g_oom_cb_calls = 0;
static uint64_t g_oom_last_cmd = 0;
static uint64_t g_oom_last_evt = 999;
static uint64_t g_oom_last_cost = 0;
static uint64_t g_oom_last_data = 0;
static bool g_oom_add_memory = false;
static uint64_t g_oom_add_pool = 0;
static uint64_t g_oom_add_off = 0;
static uint64_t g_oom_add_size = 0;

static HostFn find_nvn(const char *name) {
    const HleImplEntry *start = __start_hle_impls, *stop = __stop_hle_impls;
    __asm__("" : "+r"(start), "+r"(stop));
    for (const HleImplEntry *p = start; p < stop; p++) {
        if (p->name && strcmp(p->name, name) == 0) return p->fn;
    }
    PC_ASSERT(false, name);
    return NULL;
}

static uint64_t call_nvn1(const char *name, uint64_t x0) {
    Cpu c = {0};
    c.x[0] = x0;
    find_nvn(name)(&c);
    return c.x[0];
}

static uint64_t call_nvn2(const char *name, uint64_t x0, uint64_t x1) {
    Cpu c = {0};
    c.x[0] = x0; c.x[1] = x1;
    find_nvn(name)(&c);
    return c.x[0];
}

static uint64_t call_nvn3(const char *name, uint64_t x0, uint64_t x1, uint64_t x2) {
    Cpu c = {0};
    c.x[0] = x0; c.x[1] = x1; c.x[2] = x2;
    find_nvn(name)(&c);
    return c.x[0];
}

static uint64_t call_nvn4(const char *name, uint64_t x0, uint64_t x1, uint64_t x2, uint64_t x3) {
    Cpu c = {0};
    c.x[0] = x0; c.x[1] = x1; c.x[2] = x2; c.x[3] = x3;
    find_nvn(name)(&c);
    return c.x[0];
}

static uint64_t call_nvn5(const char *name, uint64_t x0, uint64_t x1, uint64_t x2, uint64_t x3, uint64_t x4) {
    Cpu c = {0};
    c.x[0] = x0; c.x[1] = x1; c.x[2] = x2; c.x[3] = x3; c.x[4] = x4;
    find_nvn(name)(&c);
    return c.x[0];
}

void guest_call(Cpu *c, uint64_t addr) {
    (void)addr;
    g_oom_cb_calls++;
    g_oom_last_cmd = c->x[0];
    g_oom_last_evt = c->x[1];
    g_oom_last_cost = c->x[2];
    g_oom_last_data = c->x[3];
    if (g_oom_add_memory) {
        g_oom_add_memory = false;
        call_nvn4("nvnCommandBufferAddCommandMemory", c->x[0], g_oom_add_pool, g_oom_add_off, g_oom_add_size);
    }
}

static uint8_t *alloc_guest_window(size_t size) {
    for (uint64_t addr = 0x7040000000ull; addr < 0x7300000000ull; addr += 0x10000000ull) {
        void *p = mmap((void *)(uintptr_t)addr, size, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (p != MAP_FAILED) return (uint8_t *)p;
    }
    return NULL;
}

// ---- texture and memory pool lifetimes
// Unity deletes a texture's memory with nvnTextureGetMemoryPool / GetMemoryOffset, then finalizes the pool once its last
// texture is gone and makes another one over the same memory for the next stage.
static uint64_t pool_over(uint64_t dev, uint64_t mpb, uint64_t pool, uint64_t storage, uint64_t size) {
    call_nvn1("nvnMemoryPoolBuilderSetDefaults", mpb);
    call_nvn2("nvnMemoryPoolBuilderSetDevice", mpb, dev);
    call_nvn3("nvnMemoryPoolBuilderSetStorage", mpb, storage, size);
    return call_nvn2("nvnMemoryPoolInitialize", pool, mpb);
}
static uint64_t bc3_in_pool(uint64_t dev, uint64_t tb, uint64_t tex, uint64_t pool, uint64_t offset) {
    call_nvn2("nvnTextureBuilderSetDevice", tb, dev);
    call_nvn1("nvnTextureBuilderSetDefaults", tb);
    call_nvn2("nvnTextureBuilderSetTarget", tb, 1);
    call_nvn3("nvnTextureBuilderSetSize2D", tb, 128, 128);
    call_nvn2("nvnTextureBuilderSetFormat", tb, 0x44);
    call_nvn3("nvnTextureBuilderSetStorage", tb, pool, offset);
    return call_nvn2("nvnTextureInitialize", tex, tb);
}

// (in its own process, and before every other test: objects.c settles once whether the queue has a thread)
PC_TEST_FORK(gfx_audio, nvn_queued_finalize_spares_texture_initialized_again) {
    setenv("PAPERCUT_ASYNC_EXEC", "1", 1);
    uint8_t *gw = alloc_guest_window(0x200000);
    PC_ASSERT(gw != NULL, "guest window");
    uint64_t g = (uint64_t)(uintptr_t)gw, dev = g, mpb = g + 0x100, tb = g + 0x200, tex = g + 0x400, queue = g + 0x600;
    PC_EQ_U64(pool_over(dev, mpb, g + 0x1000, g + 0x10000, 0x40000), 1, "pool init");
    PC_EQ_U64(bc3_in_pool(dev, tb, tex, g + 0x1000, 0), 1, "texture init");
    NvnTexture *t = nvn_texture_host(tex);
    uint64_t list = 0x1234;
    g_exec_hold = true;  // the submission thread is behind: the finalize below stays queued
    call_nvn3("nvnQueueSubmitCommands", queue, 1, (uint64_t)(uintptr_t)&list);
    call_nvn1("nvnTextureFinalize", tex);
    PC_EQ_U64(bc3_in_pool(dev, tb, tex, g + 0x1000, 0), 1, "initialized again meanwhile");
    PC_ASSERT(nvn_texture_host(tex) == t, "the same host texture is taken again");
    g_exec_hold = false;
    call_nvn1("nvnQueueFinish", queue);
    PC_ASSERT(!t->finalized, "the live texture is not marked finalized by the older call");
    call_nvn1("nvnTextureFinalize", tex);
    call_nvn1("nvnQueueFinish", queue);
    PC_ASSERT(t->finalized, "its own finalize still marks it");
}

// ---- objects.c tests ----

PC_TEST(gfx_audio, nvn_device_queries_modes_handles) {
    uint8_t dev_builder[64] = {0}, dev[64] = {0};
    call_nvn1("nvnDeviceBuilderSetDefaults", (uint64_t)(uintptr_t)dev_builder);
    call_nvn2("nvnDeviceBuilderSetFlags", (uint64_t)(uintptr_t)dev_builder, 0xAB);
    PC_EQ_U64(call_nvn1("nvnDeviceBuilderGetFlags", (uint64_t)(uintptr_t)dev_builder), 0xAB, "DeviceBuilder flags");

    PC_EQ_U64(call_nvn2("nvnDeviceInitialize", (uint64_t)(uintptr_t)dev, (uint64_t)(uintptr_t)dev_builder), 1,
              "nvnDeviceInitialize returns 1");
    PC_ASSERT(g_backend_init_calls >= 1, "backend_init invoked");

    int32_t val = -1;
    call_nvn3("nvnDeviceGetInteger", (uint64_t)(uintptr_t)dev, 0, (uint64_t)(uintptr_t)&val);
    PC_EQ_INT(val, 0x35, "NVN_DEVICE_INFO_API_MAJOR_VERSION == 0x35");

    call_nvn3("nvnDeviceGetInteger", (uint64_t)(uintptr_t)dev, 1, (uint64_t)(uintptr_t)&val);
    PC_EQ_INT(val, 15, "NVN_DEVICE_INFO_API_MINOR_VERSION == 15 (> 4)");
    PC_ASSERT(val > 4, "minor version > 4");

    // Texture limits
    call_nvn3("nvnDeviceGetInteger", (uint64_t)(uintptr_t)dev, 61, (uint64_t)(uintptr_t)&val);
    PC_EQ_INT(val, 16384, "max 2D texture size");
    call_nvn3("nvnDeviceGetInteger", (uint64_t)(uintptr_t)dev, 63, (uint64_t)(uintptr_t)&val);
    PC_EQ_INT(val, 2048, "max 3D texture size");
    call_nvn3("nvnDeviceGetInteger", (uint64_t)(uintptr_t)dev, 64, (uint64_t)(uintptr_t)&val);
    PC_EQ_INT(val, 16384, "max cube texture size");
    call_nvn3("nvnDeviceGetInteger", (uint64_t)(uintptr_t)dev, 65, (uint64_t)(uintptr_t)&val);
    PC_EQ_INT(val, 16384, "max rectangle texture size");

    // Out-of-range device integer query returns 0
    val = 999;
    call_nvn3("nvnDeviceGetInteger", (uint64_t)(uintptr_t)dev, 9999, (uint64_t)(uintptr_t)&val);
    PC_EQ_INT(val, 0, "out-of-range nvnDeviceGetInteger -> 0");

    // WindowOriginMode / DepthMode
    call_nvn2("nvnDeviceSetWindowOriginMode", (uint64_t)(uintptr_t)dev, 1);
    PC_EQ_U64(call_nvn1("nvnDeviceGetWindowOriginMode", (uint64_t)(uintptr_t)dev), 1, "WindowOriginMode");
    call_nvn2("nvnDeviceSetDepthMode", (uint64_t)(uintptr_t)dev, 1);
    PC_EQ_U64(call_nvn1("nvnDeviceGetDepthMode", (uint64_t)(uintptr_t)dev), 1, "DepthMode");

    // Texture handle bit packing: low 20 bits texId, bits 20..31 smpId
    uint64_t h = call_nvn3("nvnDeviceGetTextureHandle", (uint64_t)(uintptr_t)dev, 0x12345, 0xABC);
    PC_EQ_HEX(h, (0xABCULL << 20) | 0x12345ULL, "GetTextureHandle packs 20b tex + 12b smp");
    // Truncation of overflowing high bits
    uint64_t h_mask = call_nvn3("nvnDeviceGetTextureHandle", (uint64_t)(uintptr_t)dev, 0x1FFFFFull, 0x1FFFull);
    PC_EQ_HEX(h_mask, (0xFFFull << 20) | 0xFFFFFull, "GetTextureHandle masks 20b/12b");
    PC_EQ_HEX(call_nvn2("nvnDeviceGetSeparateTextureHandle", (uint64_t)(uintptr_t)dev, 0x12345),
              0x12345ULL, "GetSeparateTextureHandle");
    PC_EQ_HEX(call_nvn2("nvnDeviceGetSeparateSamplerHandle", (uint64_t)(uintptr_t)dev, 0xABC),
              0xABCULL << 20, "GetSeparateSamplerHandle");

    call_nvn1("nvnDeviceFinalize", (uint64_t)(uintptr_t)dev);
}

PC_TEST(gfx_audio, nvn_pool_texture_buffer_sampler_window_sync) {
    uint8_t *gw = alloc_guest_window(0x200000);
    PC_ASSERT(gw != NULL, "mmap guest window in [GUEST_LO, GUEST_HI)");

    uint64_t dev = (uint64_t)(uintptr_t)(gw + 0x0000);
    uint64_t mpb = (uint64_t)(uintptr_t)(gw + 0x0100);
    uint64_t pool = (uint64_t)(uintptr_t)(gw + 0x0200);
    uint64_t storage = (uint64_t)(uintptr_t)(gw + 0x10000);
    uint64_t pool_size = 0x100000;

    call_nvn1("nvnMemoryPoolBuilderSetDefaults", mpb);
    call_nvn2("nvnMemoryPoolBuilderSetDevice", mpb, dev);
    call_nvn2("nvnMemoryPoolBuilderSetFlags", mpb, 0x19);
    call_nvn3("nvnMemoryPoolBuilderSetStorage", mpb, storage, pool_size);
    PC_EQ_U64(call_nvn1("nvnMemoryPoolBuilderGetDevice", mpb), dev, "MPB device");
    PC_EQ_U64(call_nvn1("nvnMemoryPoolBuilderGetFlags", mpb), 0x19, "MPB flags");
    PC_EQ_U64(call_nvn1("nvnMemoryPoolBuilderGetMemory", mpb), storage, "MPB memory");
    PC_EQ_U64(call_nvn1("nvnMemoryPoolBuilderGetSize", mpb), pool_size, "MPB size");
    PC_EQ_U64(call_nvn2("nvnMemoryPoolInitialize", pool, mpb), 1, "MemoryPoolInitialize");
    PC_EQ_U64(call_nvn1("nvnMemoryPoolMap", pool), storage, "MemoryPoolMap");
    PC_EQ_U64(call_nvn1("nvnMemoryPoolGetBufferAddress", pool), storage, "GetBufferAddress");
    PC_EQ_U64(call_nvn1("nvnMemoryPoolGetSize", pool), pool_size, "GetSize");
    PC_EQ_U64(call_nvn1("nvnMemoryPoolGetFlags", pool), 0x19, "GetFlags");

    int prev_written = g_backend_pool_written_calls;
    call_nvn3("nvnMemoryPoolFlushMappedRange", pool, 0x100, 0x200);
    PC_EQ_INT(g_backend_pool_written_calls, prev_written + 1, "FlushMappedRange calls backend");
    PC_EQ_HEX(g_last_written_addr, storage + 0x100, "FlushMappedRange addr");
    PC_EQ_U64(g_last_written_size, 0x200, "FlushMappedRange size");

    // BufferBuilder + Buffer
    uint64_t bb = (uint64_t)(uintptr_t)(gw + 0x0300);
    uint64_t buf = (uint64_t)(uintptr_t)(gw + 0x0400);
    call_nvn2("nvnBufferBuilderSetDevice", bb, dev);
    call_nvn1("nvnBufferBuilderSetDefaults", bb);
    call_nvn4("nvnBufferBuilderSetStorage", bb, pool, 0x1000, 0x400);
    PC_EQ_U64(call_nvn1("nvnBufferBuilderGetMemoryPool", bb), pool, "BB pool");
    PC_EQ_U64(call_nvn1("nvnBufferBuilderGetMemoryOffset", bb), 0x1000, "BB offset");
    PC_EQ_U64(call_nvn1("nvnBufferBuilderGetSize", bb), 0x400, "BB size");
    PC_EQ_U64(call_nvn2("nvnBufferInitialize", buf, bb), 1, "BufferInitialize");
    PC_EQ_HEX(call_nvn1("nvnBufferGetAddress", buf), storage + 0x1000, "BufferGetAddress");
    PC_EQ_HEX(call_nvn1("nvnBufferMap", buf), storage + 0x1000, "BufferMap");
    PC_EQ_U64(call_nvn1("nvnBufferGetSize", buf), 0x400, "BufferGetSize");
    PC_ASSERT(call_nvn1("nvnBufferGetDebugID", buf) > 0, "BufferGetDebugID > 0");
    call_nvn1("nvnBufferFinalize", buf);

    // TextureBuilder: 2D block-linear + mipmaps + ASTC + pitch linear
    uint64_t tb = (uint64_t)(uintptr_t)(gw + 0x0500);
    uint64_t tex1 = (uint64_t)(uintptr_t)(gw + 0x0600);
    uint64_t tex2 = (uint64_t)(uintptr_t)(gw + 0x0700);
    call_nvn2("nvnTextureBuilderSetDevice", tb, dev);
    call_nvn1("nvnTextureBuilderSetDefaults", tb);
    call_nvn2("nvnTextureBuilderSetTarget", tb, 1);  // 2D
    call_nvn3("nvnTextureBuilderSetSize2D", tb, 128, 64);
    call_nvn2("nvnTextureBuilderSetLevels", tb, 4);
    call_nvn2("nvnTextureBuilderSetFormat", tb, 0x25);  // RGBA8
    call_nvn3("nvnTextureBuilderSetStorage", tb, pool, 0x2000);
    PC_EQ_U64(call_nvn1("nvnTextureBuilderGetStorageAlignment", tb), 512, "block-linear alignment 512");
    uint64_t bl_sz = call_nvn1("nvnTextureBuilderGetStorageSize", tb);
    TexLayout expected_tl = {.width = 128, .height = 64, .depth = 1, .layers = 1, .levels = 4, .fmt = nvn_format_info(0x25)};
    tegra_layout_init(&expected_tl);
    PC_EQ_U64(bl_sz, tegra_total_size(&expected_tl), "block-linear size matches tegra_total_size");
    PC_EQ_U64(call_nvn2("nvnTextureInitialize", tex1, tb), 1, "TextureInitialize 2D");
    PC_EQ_U64(call_nvn1("nvnTextureGetWidth", tex1), 128, "TextureGetWidth");
    PC_EQ_U64(call_nvn1("nvnTextureGetHeight", tex1), 64, "TextureGetHeight");
    PC_EQ_U64(call_nvn1("nvnTextureGetLevels", tex1), 4, "TextureGetLevels");
    PC_EQ_U64(call_nvn1("nvnTextureGetFormat", tex1), 0x25, "TextureGetFormat");
    PC_EQ_U64(call_nvn1("nvnTextureGetStorageSize", tex1), bl_sz, "TextureGetStorageSize");
    PC_EQ_U64(call_nvn2("nvnTextureInitialize", tex2, tb), 1, "TextureInitialize tex2 identical");
    PC_EQ_U64(call_nvn2("nvnTextureCompare", tex1, tex2), 1, "nvnTextureCompare equal");

    // ASTC 8x8 texture storage size
    call_nvn1("nvnTextureBuilderSetDefaults", tb);
    call_nvn3("nvnTextureBuilderSetSize2D", tb, 64, 64);
    call_nvn2("nvnTextureBuilderSetFormat", tb, 0x80);  // ASTC 8x8
    uint64_t astc_sz = call_nvn1("nvnTextureBuilderGetStorageSize", tb);
    TexLayout astc_tl = {.width = 64, .height = 64, .depth = 1, .layers = 1, .levels = 1, .fmt = nvn_format_info(0x80)};
    tegra_layout_init(&astc_tl);
    PC_EQ_U64(astc_sz, tegra_total_size(&astc_tl), "ASTC 8x8 storage size");

    // Pitch linear texture
    call_nvn1("nvnTextureBuilderSetDefaults", tb);
    call_nvn2("nvnTextureBuilderSetFlags", tb, 0x10);  // LINEAR
    call_nvn3("nvnTextureBuilderSetSize2D", tb, 100, 32);
    call_nvn2("nvnTextureBuilderSetFormat", tb, 0x25);
    call_nvn2("nvnTextureBuilderSetStride", tb, 512);
    PC_EQ_U64(call_nvn1("nvnTextureBuilderGetStorageAlignment", tb), 32, "pitch linear alignment 32");
    PC_EQ_U64(call_nvn1("nvnTextureBuilderGetStorageSize", tb), 512ULL * 32ULL, "pitch linear size == stride * height");

    // SamplerBuilder + Sampler interning
    uint64_t sb = (uint64_t)(uintptr_t)(gw + 0x0800);
    uint64_t smp1 = (uint64_t)(uintptr_t)(gw + 0x0900);
    uint64_t smp2 = (uint64_t)(uintptr_t)(gw + 0x0980);
    call_nvn2("nvnSamplerBuilderSetDevice", sb, dev);
    call_nvn1("nvnSamplerBuilderSetDefaults", sb);
    call_nvn3("nvnSamplerBuilderSetMinMagFilter", sb, 1, 1);
    call_nvn4("nvnSamplerBuilderSetWrapMode", sb, 2, 2, 2);
    PC_EQ_U64(call_nvn2("nvnSamplerInitialize", smp1, sb), 1, "SamplerInitialize 1");
    PC_EQ_U64(call_nvn2("nvnSamplerInitialize", smp2, sb), 1, "SamplerInitialize 2");
    PC_EQ_U64(call_nvn2("nvnSamplerCompare", smp1, smp2), 1, "identical samplers compare equal");
    uint32_t minf = 99, magf = 99;
    call_nvn3("nvnSamplerGetMinMagFilter", smp1, (uint64_t)(uintptr_t)&minf, (uint64_t)(uintptr_t)&magf);
    PC_EQ_INT(minf, 1, "sampler min_filter");
    PC_EQ_INT(magf, 1, "sampler mag_filter");

    // WindowBuilder + Window + Sync
    uint64_t sync = (uint64_t)(uintptr_t)(gw + 0x0A00);
    PC_EQ_U64(call_nvn2("nvnSyncInitialize", sync, dev), 1, "SyncInitialize");

    uint64_t wb = (uint64_t)(uintptr_t)(gw + 0x0B00);
    uint64_t win = (uint64_t)(uintptr_t)(gw + 0x0C00);
    uint64_t wtex[2] = {tex1, tex2};
    call_nvn1("nvnWindowBuilderSetDefaults", wb);
    call_nvn2("nvnWindowBuilderSetDevice", wb, dev);
    call_nvn3("nvnWindowBuilderSetTextures", wb, 2, (uint64_t)(uintptr_t)wtex);
    call_nvn2("nvnWindowBuilderSetPresentInterval", wb, 2);
    PC_EQ_U64(call_nvn1("nvnWindowBuilderGetNumTextures", wb), 2, "WB num textures");
    PC_EQ_U64(call_nvn2("nvnWindowBuilderGetTexture", wb, 0), tex1, "WB tex[0]");
    PC_EQ_U64(call_nvn2("nvnWindowBuilderGetTexture", wb, 1), tex2, "WB tex[1]");
    PC_EQ_U64(call_nvn2("nvnWindowBuilderGetTexture", wb, 2), 0, "WB tex[2] OOB -> 0");
    PC_EQ_U64(call_nvn2("nvnWindowInitialize", win, wb), 1, "WindowInitialize");
    PC_EQ_U64(call_nvn1("nvnWindowGetNumTextures", win), 2, "Window num textures");
    PC_EQ_U64(call_nvn1("nvnWindowGetPresentInterval", win), 2, "Window interval");

    int32_t idx = -1;
    PC_EQ_U64(call_nvn3("nvnWindowAcquireTexture", win, sync, (uint64_t)(uintptr_t)&idx), 0, "Acquire 0");
    PC_EQ_INT(idx, 0, "Acquire index 0");
    PC_EQ_U64(call_nvn3("nvnWindowAcquireTexture", win, sync, (uint64_t)(uintptr_t)&idx), 0, "Acquire 1");
    PC_EQ_INT(idx, 1, "Acquire index 1");
    PC_EQ_U64(call_nvn3("nvnWindowAcquireTexture", win, sync, (uint64_t)(uintptr_t)&idx), 0, "Acquire wraps");
    PC_EQ_INT(idx, 0, "Acquire index wraps to 0");

    call_nvn5("nvnWindowSetCrop", win, 10, 20, 1280, 720);
    int32_t crop[4] = {0};
    call_nvn2("nvnWindowGetCrop", win, (uint64_t)(uintptr_t)crop);
    PC_EQ_INT(crop[0], 10, "crop x");
    PC_EQ_INT(crop[1], 20, "crop y");
    PC_EQ_INT(crop[2], 1280, "crop w");
    PC_EQ_INT(crop[3], 720, "crop h");

    // Sync / Queue submission & Finish / Present
    uint64_t queue = (uint64_t)(uintptr_t)(gw + 0x0A80);
    uint64_t qb = (uint64_t)(uintptr_t)(gw + 0x0AC0);
    call_nvn1("nvnQueueBuilderSetDefaults", qb);
    call_nvn2("nvnQueueBuilderSetDevice", qb, dev);
    PC_EQ_U64(call_nvn2("nvnQueueInitialize", queue, qb), 1, "QueueInitialize");

    uint64_t dummy_cmd_handle = 0x12345678ULL;
    call_nvn3("nvnQueueSubmitCommands", queue, 1, (uint64_t)(uintptr_t)&dummy_cmd_handle);
    PC_EQ_INT(g_backend_exec_calls, 1, "QueueSubmitCommands calls backend_execute");
    PC_EQ_HEX(g_last_exec_handle, dummy_cmd_handle, "backend_execute handle");

    g_fence_seq = 77;
    call_nvn3("nvnQueueFenceSync", queue, sync, 0);
    call_nvn1("nvnSyncWait", sync);
    PC_EQ_INT(g_renderer_wait_calls, 1, "nvnSyncWait waits on fence seq");
    PC_EQ_U64(g_last_wait_seq, 77, "nvnSyncWait seq matches fence");

    call_nvn1("nvnQueueFinish", queue);
    PC_EQ_INT(g_renderer_sync_calls, 1, "nvnQueueFinish calls renderer_sync");

    call_nvn3("nvnQueuePresentTexture", queue, win, 0);
    PC_EQ_INT(g_backend_present_calls, 1, "QueuePresentTexture calls backend_present");
    PC_ASSERT(g_last_presented_tex != NULL, "presented host texture non-null");

    call_nvn1("nvnTextureFinalize", tex1);
    PC_EQ_INT(g_backend_tex_destroyed_calls, 1, "TextureFinalize calls backend_texture_destroyed");
    PC_ASSERT(g_last_destroyed_tex == g_last_presented_tex, "destroyed tex matches tex1");
    call_nvn1("nvnTextureFinalize", tex2);
    call_nvn1("nvnQueueFinalize", queue);
    call_nvn1("nvnSamplerFinalize", smp1);
    call_nvn1("nvnSamplerFinalize", smp2);
    call_nvn1("nvnSyncFinalize", sync);
    call_nvn1("nvnWindowFinalize", win);
    call_nvn1("nvnMemoryPoolFinalize", pool);
    munmap(gw, 0x200000);
}

// ---- cmdbuf.c tests (forked for clean global graveyard/shadow state) ----

PC_TEST_FORK(gfx_audio, cmdbuf_record_overwrite_pool_gone_graveyard_oom) {
    uint8_t *gw = alloc_guest_window(0x200000);
    PC_ASSERT(gw != NULL, "mmap guest window");
    uint64_t dev = (uint64_t)(uintptr_t)(gw + 0x0000);
    uint64_t mpb = (uint64_t)(uintptr_t)(gw + 0x0100);
    uint64_t pool = (uint64_t)(uintptr_t)(gw + 0x0200);
    uint64_t storage = (uint64_t)(uintptr_t)(gw + 0x10000);
    call_nvn1("nvnMemoryPoolBuilderSetDefaults", mpb);
    call_nvn2("nvnMemoryPoolBuilderSetDevice", mpb, dev);
    call_nvn3("nvnMemoryPoolBuilderSetStorage", mpb, storage, 0x100000);
    PC_EQ_U64(call_nvn2("nvnMemoryPoolInitialize", pool, mpb), 1, "pool init");

    uint64_t cb1 = (uint64_t)(uintptr_t)(gw + 0x0300);
    uint64_t cb2 = (uint64_t)(uintptr_t)(gw + 0x0400);
    PC_EQ_U64(call_nvn2("nvnCommandBufferInitialize", cb1, dev), 1, "cb1 init");
    PC_EQ_U64(call_nvn2("nvnCommandBufferInitialize", cb2, dev), 1, "cb2 init");

    // 1. Basic command memory accounting + Begin/EndRecording
    call_nvn4("nvnCommandBufferAddCommandMemory", cb1, pool, 0x0000, 0x400);
    call_nvn3("nvnCommandBufferAddControlMemory", cb1, (uint64_t)(uintptr_t)(gw + 0x0500), 0x400);
    PC_EQ_U64(call_nvn1("nvnCommandBufferGetCommandMemorySize", cb1), 0x400, "cmd mem size");
    PC_EQ_U64(call_nvn1("nvnCommandBufferGetCommandMemoryUsed", cb1), 0, "cmd mem used initially 0");
    PC_EQ_U64(call_nvn1("nvnCommandBufferGetCommandMemoryFree", cb1), 0x400, "cmd mem free == size");
    PC_EQ_U64(call_nvn1("nvnCommandBufferIsRecording", cb1), 0, "not recording yet");

    g_present_count = 10;
    call_nvn1("nvnCommandBufferBeginRecording", cb1);
    PC_EQ_U64(call_nvn1("nvnCommandBufferIsRecording", cb1), 1, "is recording");
    call_nvn4("nvnCommandBufferDrawArrays", cb1, 4, 0, 3);
    call_nvn5("nvnCommandBufferSetViewport", cb1, 0, 0, 1280, 720);
    uint64_t used1 = call_nvn1("nvnCommandBufferGetCommandMemoryUsed", cb1);
    PC_ASSERT(used1 > 0 && used1 < 0x400, "command memory used increased");
    PC_EQ_U64(call_nvn1("nvnCommandBufferGetCommandMemoryFree", cb1), 0x400 - used1, "free = size - used");
    uint64_t h1 = call_nvn1("nvnCommandBufferEndRecording", cb1);
    PC_EQ_U64(call_nvn1("nvnCommandBufferIsRecording", cb1), 0, "stopped recording");
    PC_ASSERT(h1 != 0, "EndRecording returns non-zero handle");

    // 2. Overlapping command memory rewrite kills prior shadow -> sends block h1 to graveyard at frame 10!
    // Give cb2 an overlapping range [storage + 0x0000, storage + 0x0200) (different win -> kills cb1's shadow at frame 10)
    call_nvn4("nvnCommandBufferAddCommandMemory", cb2, pool, 0x0000, 0x200);
    call_nvn1("nvnCommandBufferBeginRecording", cb2);
    call_nvn4("nvnCommandBufferDrawArrays", cb2, 4, 0, 6);
    uint64_t h2 = call_nvn1("nvnCommandBufferEndRecording", cb2);
    PC_ASSERT(h2 != 0 && h2 != h1, "at frame 10 (diff < 3), h1 is in graveyard so h2 is distinct");

    // 3. 3-frame graveyard reuse:
    // At frame 11 and 12 (< 3 frames since frame 10), h1 must NOT be reused.
    g_present_count = 11;
    call_nvn4("nvnCommandBufferAddCommandMemory", cb1, pool, 0x1000, 0x400);
    call_nvn1("nvnCommandBufferBeginRecording", cb1);
    uint64_t h3 = call_nvn1("nvnCommandBufferEndRecording", cb1);
    PC_ASSERT(h3 != 0 && h3 != h1, "frame 11 (<3 frames): h1 not yet reused");

    g_present_count = 12;
    call_nvn4("nvnCommandBufferAddCommandMemory", cb1, pool, 0x2000, 0x400);
    call_nvn1("nvnCommandBufferBeginRecording", cb1);
    uint64_t h4 = call_nvn1("nvnCommandBufferEndRecording", cb1);
    PC_ASSERT(h4 != 0 && h4 != h1, "frame 12 (<3 frames): h1 not yet reused");

    // At frame 13 (13 - 10 == 3 >= 3), h1 is popped from graveyard and reused!
    g_present_count = 13;
    call_nvn4("nvnCommandBufferAddCommandMemory", cb1, pool, 0x3000, 0x400);
    call_nvn1("nvnCommandBufferBeginRecording", cb1);
    uint64_t h5 = call_nvn1("nvnCommandBufferEndRecording", cb1);
    PC_EQ_HEX(h5, h1, "frame 13 (+3 frames): graveyard block h1 is reused");

    // 4. cmdbuf_pool_gone cleanup via nvnMemoryPoolFinalize
    // Create a second pool, record a list in it at frame 20, finalize pool -> its block enters graveyard
    uint64_t mpb2 = (uint64_t)(uintptr_t)(gw + 0x0600);
    uint64_t pool2 = (uint64_t)(uintptr_t)(gw + 0x0700);
    uint64_t storage2 = (uint64_t)(uintptr_t)(gw + 0x80000);
    call_nvn1("nvnMemoryPoolBuilderSetDefaults", mpb2);
    call_nvn2("nvnMemoryPoolBuilderSetDevice", mpb2, dev);
    call_nvn3("nvnMemoryPoolBuilderSetStorage", mpb2, storage2, 0x10000);
    PC_EQ_U64(call_nvn2("nvnMemoryPoolInitialize", pool2, mpb2), 1, "pool2 init");

    g_present_count = 20;
    call_nvn4("nvnCommandBufferAddCommandMemory", cb2, pool2, 0, 0x400);
    call_nvn1("nvnCommandBufferBeginRecording", cb2);
    call_nvn4("nvnCommandBufferDrawArrays", cb2, 4, 0, 3);
    uint64_t hp2 = call_nvn1("nvnCommandBufferEndRecording", cb2);
    PC_ASSERT(hp2 != 0, "pool2 handle non-zero");

    // Finalizing pool2 calls cmdbuf_pool_gone -> hp2's block goes to graveyard at frame 20
    call_nvn1("nvnMemoryPoolFinalize", pool2);
    g_present_count = 23;  // +3 frames -> hp2 becomes reusable!
    call_nvn4("nvnCommandBufferAddCommandMemory", cb1, pool, 0x4000, 0x400);
    call_nvn1("nvnCommandBufferBeginRecording", cb1);
    uint64_t h_reclaimed = call_nvn1("nvnCommandBufferEndRecording", cb1);
    PC_EQ_HEX(h_reclaimed, hp2, "cmdbuf_pool_gone returned pool2 block to graveyard for +3 frame reuse");

    // 5. OOM callback firing (first with callback expanding memory, then with bare no-op callback)
    uint64_t cb3 = (uint64_t)(uintptr_t)(gw + 0x0800);
    PC_EQ_U64(call_nvn2("nvnCommandBufferInitialize", cb3, dev), 1, "cb3 init");
    call_nvn2("nvnCommandBufferSetMemoryCallback", cb3, 0x7000ABCDEF00ull);
    call_nvn2("nvnCommandBufferSetMemoryCallbackData", cb3, 0xCAFEBABE12345678ull);
    PC_EQ_HEX(call_nvn1("nvnCommandBufferGetMemoryCallback", cb3), 0x7000ABCDEF00ull, "GetMemoryCallback");
    PC_EQ_HEX(call_nvn1("nvnCommandBufferGetMemoryCallbackData", cb3), 0xCAFEBABE12345678ull, "GetMemoryCallbackData");

    call_nvn4("nvnCommandBufferAddCommandMemory", cb3, pool, 0x5000, 8);  // tiny 8B chunk
    call_nvn1("nvnCommandBufferBeginRecording", cb3);
    g_oom_cb_calls = 0;
    g_oom_add_memory = true;
    g_oom_add_pool = pool;
    g_oom_add_off = 0x6000;
    g_oom_add_size = 0x100;
    // DrawArrays costs 8B -> first fits, second overflows 8B -> triggers OOM callback which adds 0x100B!
    call_nvn4("nvnCommandBufferDrawArrays", cb3, 4, 0, 3);
    PC_EQ_INT(g_oom_cb_calls, 0, "first 8B fits in 8B chunk");
    call_nvn4("nvnCommandBufferDrawArrays", cb3, 4, 0, 3);
    PC_EQ_INT(g_oom_cb_calls, 1, "second DrawArrays triggers OOM callback once");
    PC_EQ_HEX(g_oom_last_cmd, cb3, "OOM cb arg0 == cb3");
    PC_EQ_U64(g_oom_last_evt, 0, "OOM cb arg1 == OUT_OF_COMMAND_MEMORY (0)");
    PC_EQ_U64(g_oom_last_cost, 8, "OOM cb arg2 == cost (8)");
    PC_EQ_HEX(g_oom_last_data, 0xCAFEBABE12345678ull, "OOM cb arg3 == callback_data");
    PC_EQ_U64(call_nvn1("nvnCommandBufferGetCommandMemorySize", cb3), 0x100, "callback added 0x100B");

    // Exhaust 0x100B without adding more -> callback fires twice (tries=0,1) then records past chunk
    g_oom_cb_calls = 0;
    g_oom_add_memory = false;
    call_nvn4("nvnCommandBufferAddCommandMemory", cb3, pool, 0x7000, 4);  // 4B chunk -> immediate OOM
    call_nvn4("nvnCommandBufferDrawArrays", cb3, 4, 0, 3);
    PC_EQ_INT(g_oom_cb_calls, 2, "OOM callback without add fires twice then continues recording");
    PC_EQ_U64(call_nvn1("nvnCommandBufferGetCommandMemoryFree", cb3), 0, "GetCommandMemoryFree clamps at 0");
    PC_ASSERT(call_nvn1("nvnCommandBufferEndRecording", cb3) != 0, "EndRecording succeeds after OOM");

    call_nvn1("nvnCommandBufferFinalize", cb1);
    call_nvn1("nvnCommandBufferFinalize", cb2);
    call_nvn1("nvnCommandBufferFinalize", cb3);
    call_nvn1("nvnMemoryPoolFinalize", pool);
    munmap(gw, 0x200000);
}

PC_TEST_FORK(gfx_audio, nvn_window_native_and_packaged_layout_getters) {
    uint8_t wb[128] = {0}, win[64] = {0}, tb[128] = {0};
    uint64_t tex[1] = {0};
    call_nvn1("nvnWindowBuilderSetDefaults", (uint64_t)(uintptr_t)wb);
    call_nvn2("nvnWindowBuilderSetNativeWindow", (uint64_t)(uintptr_t)wb, 0x12345678ULL);
    call_nvn3("nvnWindowBuilderSetTextures", (uint64_t)(uintptr_t)wb, 1, (uint64_t)(uintptr_t)tex);
    call_nvn2("nvnWindowInitialize", (uint64_t)(uintptr_t)win, (uint64_t)(uintptr_t)wb);
    PC_EQ_HEX(call_nvn1("nvnWindowGetNativeWindow", (uint64_t)(uintptr_t)win), 0x12345678ULL,
              "nvnWindowGetNativeWindow should return builder native window");

    uint64_t pkg_layout = 3;
    call_nvn1("nvnTextureBuilderSetDefaults", (uint64_t)(uintptr_t)tb);
    call_nvn2("nvnTextureBuilderSetPackagedTextureLayout", (uint64_t)(uintptr_t)tb, (uint64_t)(uintptr_t)&pkg_layout);
    uint64_t got_layout = 0;
    call_nvn2("nvnTextureBuilderGetPackagedTextureLayout", (uint64_t)(uintptr_t)tb, (uint64_t)(uintptr_t)&got_layout);
    PC_EQ_U64(got_layout, 3, "nvnTextureBuilderGetPackagedTextureLayout should return stored layout");
}

PC_TEST_FORK(gfx_audio, nvn_window_builder_negative_texture_index) {
    uint8_t wb[128] = {0};
    uint64_t tex_pair[2] = {0xDEADBEEFULL, 0x11112222ULL};
    call_nvn1("nvnWindowBuilderSetDefaults", (uint64_t)(uintptr_t)wb);
    call_nvn3("nvnWindowBuilderSetTextures", (uint64_t)(uintptr_t)wb, 1, (uint64_t)(uintptr_t)(tex_pair + 1));
    uint64_t got = call_nvn2("nvnWindowBuilderGetTexture", (uint64_t)(uintptr_t)wb, (uint64_t)(int64_t)-1);
    PC_EQ_U64(got, 0, "negative texture index must return 0 without reading tex_pair[-1]");
}

// ---- output_scale.c tests ----

PC_TEST(gfx_audio, output_scale_modes_and_aspect_centering) {
    memset(&g_settings, 0, sizeof(g_settings));
    g_settings.gpu = -1;
    g_stub_fsr3 = false;
    g_stub_dlss = false;
    g_stub_mvec = false;

    // 50%..200% render scales
    static const struct { int rscale; double factor; } rscales[] = {
        {RSCALE_50, 0.5}, {RSCALE_75, 0.75}, {RSCALE_100, 1.0},
        {RSCALE_125, 1.25}, {RSCALE_150, 1.5}, {RSCALE_200, 2.0}
    };
    g_settings.upscaler = UPSCALE_OFF;
    for (size_t i = 0; i < sizeof(rscales) / sizeof(rscales[0]); i++) {
        OutScale os;
        g_settings.render_scale = rscales[i].rscale;
        output_scale(1920, 1080, false, &os);
        PC_NEAR_F(os.sx, rscales[i].factor, 1e-6, "render scale sx");
        PC_NEAR_F(os.sy, rscales[i].factor, 1e-6, "render scale sy");
        PC_NEAR_F(os.scene_sx, rscales[i].factor, 1e-6, "render scale scene_sx");
    }

    // FSR 1 quality modes (1.3 .. 3.0)
    static const struct { int q; double div; } fsr1[] = {
        {UPQ_ULTRA, 1.3}, {UPQ_QUALITY, 1.5}, {UPQ_BALANCED, 1.7},
        {UPQ_PERFORMANCE, 2.0}, {UPQ_ULTRA_PERFORMANCE, 3.0}
    };
    g_settings.render_scale = RSCALE_100;
    g_settings.upscaler = UPSCALE_FSR1;
    for (size_t i = 0; i < sizeof(fsr1) / sizeof(fsr1[0]); i++) {
        OutScale os;
        g_settings.upscale_quality = fsr1[i].q;
        PC_NEAR_F(upscale_mode_factor(fsr1[i].q), fsr1[i].div, 1e-6, "FSR1 quality factor");
        PC_NEAR_F(upscale_factor(), fsr1[i].div, 1e-6, "upscale_factor matches FSR1 mode");
        output_scale(1920, 1080, false, &os);
        PC_NEAR_F(os.scene_sx, 1.0 / fsr1[i].div, 1e-6, "FSR1 scene_sx");
    }

    // FSR 3 / DLSS fallback when mvec_enabled == false
    g_stub_fsr3 = true;
    g_stub_dlss = true;
    g_stub_mvec = false;
    g_settings.upscaler = UPSCALE_FSR3;
    g_settings.upscale_quality = UPQ_QUALITY;
    PC_ASSERT(!upscaler_available(UPSCALE_FSR3), "FSR3 unavailable without mvec");
    PC_ASSERT(!upscaler_available(UPSCALE_DLSS), "DLSS unavailable without mvec");
    PC_ASSERT(!rt_fsr3(), "rt_fsr3 false without mvec");
    PC_ASSERT(!rt_dlss(), "rt_dlss false without mvec");
    PC_NEAR_F(upscale_factor(), 1.0, 1e-6, "upscale_factor falls back to 1.0 without mvec");

    g_stub_mvec = true;
    PC_ASSERT(upscaler_available(UPSCALE_FSR3), "FSR3 available with mvec");
    PC_ASSERT(rt_fsr3(), "rt_fsr3 true with mvec");
    PC_ASSERT(upscaler_available(UPSCALE_DLSS), "DLSS available with mvec");
    g_settings.upscaler = UPSCALE_DLSS;
    PC_ASSERT(rt_dlss(), "rt_dlss true with mvec");
    g_stub_mvec = false;
    g_settings.upscaler = UPSCALE_OFF;

    // Aspect-ratio viewport centering: 16:9, 21:9 (pillarbox), 4:3 (letterbox)
    OutScale os;
    output_scale(1920, 1080, false, &os);  // 16:9
    PC_NEAR_F(os.vx, 0.0, 1e-6, "16:9 vx");
    PC_NEAR_F(os.vy, 0.0, 1e-6, "16:9 vy");
    PC_NEAR_F(os.vw, 1920.0, 1e-6, "16:9 vw");
    PC_NEAR_F(os.vh, 1080.0, 1e-6, "16:9 vh");

    output_scale(2560, 1080, false, &os);  // 21:9 ultrawide -> centered 1920x1080
    PC_NEAR_F(os.vx, 320.0, 1e-6, "21:9 pillarbox vx");
    PC_NEAR_F(os.vy, 0.0, 1e-6, "21:9 pillarbox vy");
    PC_NEAR_F(os.vw, 1920.0, 1e-6, "21:9 vw");
    PC_NEAR_F(os.vh, 1080.0, 1e-6, "21:9 vh");

    output_scale(3440, 1440, false, &os);  // 21:9 1440p -> centered 2560x1440
    PC_NEAR_F(os.vx, 440.0, 1e-6, "3440x1440 pillarbox vx");
    PC_NEAR_F(os.vy, 0.0, 1e-6, "3440x1440 pillarbox vy");
    PC_NEAR_F(os.vw, 2560.0, 1e-6, "3440x1440 vw");
    PC_NEAR_F(os.vh, 1440.0, 1e-6, "3440x1440 vh");

    output_scale(1280, 960, false, &os);  // 4:3 -> centered 1280x720
    PC_NEAR_F(os.vx, 0.0, 1e-6, "4:3 letterbox vx");
    PC_NEAR_F(os.vy, 120.0, 1e-6, "4:3 letterbox vy");
    PC_NEAR_F(os.vw, 1280.0, 1e-6, "4:3 vw");
    PC_NEAR_F(os.vh, 720.0, 1e-6, "4:3 vh");

    output_scale(1024, 768, false, &os);  // 4:3 -> centered 1024x576
    PC_NEAR_F(os.vx, 0.0, 1e-6, "1024x768 letterbox vx");
    PC_NEAR_F(os.vy, 96.0, 1e-6, "1024x768 letterbox vy");
    PC_NEAR_F(os.vw, 1024.0, 1e-6, "1024x768 vw");
    PC_NEAR_F(os.vh, 576.0, 1e-6, "1024x768 vh");
}

// ---- controller_icons.c tests ----

PC_TEST(gfx_audio, controller_icons_hash_match_bc3_patch) {
    // 1. FNV-1a streaming vs one-shot
    uint8_t data[137];
    for (size_t i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i * 37u + 11u);
    uint64_t one_shot = controller_icons_fnv1a_64(data, sizeof(data));
    uint64_t h = 0xcbf29ce484222325ull;
    h = controller_icons_fnv1a_64_update(h, data, 19);
    h = controller_icons_fnv1a_64_update(h, data + 19, 64);
    h = controller_icons_fnv1a_64_update(h, data + 83, sizeof(data) - 83);
    PC_EQ_HEX(h, one_shot, "FNV-1a streaming matches one-shot");

    // 2. has_dim & match across catalog
    for (uint32_t i = 0; i < CONTROLLER_ATLAS_COUNT; i++) {
        const ControllerAtlasMeta *m = &kControllerAtlases[i];
        PC_ASSERT(controller_icons_has_dim(m->width, m->height, m->nvn_format), "has_dim hit");
        const ControllerAtlasEntry *e = controller_icons_match(m->width, m->height, m->nvn_format, m->level0_fnv1a_64);
        PC_ASSERT(e != NULL && e->atlas_index == i, "match hit");
        PC_ASSERT(controller_icons_match(m->width, m->height, m->nvn_format, m->level0_fnv1a_64 ^ 1ull) == NULL,
                  "match miss on bad hash");
    }
    PC_ASSERT(!controller_icons_has_dim(123, 456, 0x44u), "has_dim miss");

    // 3. BC3 accuracy: both a0 > a1 (8-alpha ramp) and a0 <= a1 (6-alpha + 0/255), plus 5x3 edge clipping
    uint8_t blk1[16] = {
        255, 0, 0x88, 0x04, 0, 0, 0, 0,  // p0=0 (a=255), p1=1 (a=0), p2=2 ((6*255+3)/7=219) -> 0b_010_001_000 = 0x088, rest 0
        0x00, 0xF8, 0x1F, 0x00,          // c0=red, c1=blue
        0x24, 0x00, 0x00, 0x00           // p0=0 (red), p1=1 (blue), p2=2 (170,0,85), p3=0
    };
    uint8_t rgba1[4 * 4 * 4];
    controller_icons_decode_bc3(blk1, 4, 4, rgba1);
    PC_EQ_INT(rgba1[0], 255, "p0 R"); PC_EQ_INT(rgba1[1], 0, "p0 G"); PC_EQ_INT(rgba1[2], 0, "p0 B"); PC_EQ_INT(rgba1[3], 255, "p0 A");
    PC_EQ_INT(rgba1[4], 0, "p1 R"); PC_EQ_INT(rgba1[5], 0, "p1 G"); PC_EQ_INT(rgba1[6], 255, "p1 B"); PC_EQ_INT(rgba1[7], 0, "p1 A");
    PC_EQ_INT(rgba1[8], 170, "p2 R"); PC_EQ_INT(rgba1[10], 85, "p2 B"); PC_EQ_INT(rgba1[11], 219, "p2 A (a0>a1)");

    // a0 <= a1 mode: a0=10, a1=110 -> idx 6 = 0, idx 7 = 255, idx 2 = (4*10+110+2)/5 = 30
    uint8_t blk2[16] = {
        10, 110, 0xFA, 0x03, 0, 0, 0, 0,  // p0=2 (010), p1=7 (111), p2=6 (110) -> 0b_110_111_010 = 0x37A? Wait: 6<<6 | 7<<3 | 2 = 384+56+2 = 442 = 0x1BA!
        0xE0, 0x07, 0x00, 0x00,           // c0=green, c1=black
        0x00, 0x00, 0x00, 0x00
    };
    blk2[2] = 0xBA; blk2[3] = 0x01;
    uint8_t rgba2[4 * 4 * 4];
    controller_icons_decode_bc3(blk2, 4, 4, rgba2);
    PC_EQ_INT(rgba2[1], 255, "green G");
    PC_EQ_INT(rgba2[3], 30, "a0<=a1 idx2 == 30");
    PC_EQ_INT(rgba2[7], 255, "a0<=a1 idx7 == 255");
    PC_EQ_INT(rgba2[11], 0, "a0<=a1 idx6 == 0");

    // 4. patch_atlas across all 5 controller types + malformed/short inputs
    const ControllerAtlasEntry *e0 = controller_icons_match(
        kControllerAtlases[0].width, kControllerAtlases[0].height,
        kControllerAtlases[0].nvn_format, kControllerAtlases[0].level0_fnv1a_64);
    PC_ASSERT(e0 != NULL, "atlas 0 match");
    size_t src_bytes = (e0->nvn_format == 0x44u)
        ? (size_t)((e0->width + 3) / 4) * ((e0->height + 3) / 4) * 16
        : (size_t)e0->width * e0->height * 4;
    uint8_t *src = calloc(1, src_bytes);
    uint8_t *dst = malloc((size_t)e0->width * e0->height * 4);
    uint8_t *joy = malloc((size_t)e0->width * e0->height * 4);
    PC_ASSERT(src && dst && joy, "alloc atlas buffers");
    for (size_t i = 0; i < src_bytes; i++) src[i] = (uint8_t)((i * 19u + 5u) & 0xFFu);

    settings_default_keybinds(g_settings.keybinds);
    static const int ctrls[5] = {CTRL_JOYCON, CTRL_KEYBOARD, CTRL_XBOX, CTRL_PLAYSTATION, CTRL_SWITCH_PRO};
    PC_ASSERT(controller_icons_patch_atlas(e0, src, src_bytes, joy, CTRL_JOYCON), "patch CTRL_JOYCON");
    for (int i = 1; i < 5; i++) {
        PC_ASSERT(controller_icons_patch_atlas(e0, src, src_bytes, dst, ctrls[i]), "patch ctrl type");
        PC_ASSERT(memcmp(joy, dst, (size_t)e0->width * e0->height * 4) != 0, "patched atlas differs from Joy-Con");
    }

    // Malformed / short inputs
    PC_ASSERT(!controller_icons_patch_atlas(NULL, src, src_bytes, dst, CTRL_XBOX), "NULL entry fails");
    PC_ASSERT(!controller_icons_patch_atlas(e0, NULL, src_bytes, dst, CTRL_XBOX), "NULL src fails");
    PC_ASSERT(!controller_icons_patch_atlas(e0, src, src_bytes, NULL, CTRL_XBOX), "NULL dst fails");
    PC_ASSERT(!controller_icons_patch_atlas(e0, src, src_bytes - 1, dst, CTRL_XBOX), "short src_bytes fails");
    ControllerAtlasEntry bad_fmt = *e0;
    bad_fmt.nvn_format = 0x01;
    PC_ASSERT(!controller_icons_patch_atlas(&bad_fmt, src, src_bytes, dst, CTRL_XBOX), "unsupported format fails");

    free(src);
    free(dst);
    free(joy);
}

// ---- frame.c + real_frame.c + tex_geometry.c tests ----

static uint32_t read_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

PC_TEST(gfx_audio, frame_real_frame_png_and_tex_geometry) {
    // 1. frame.c publish / readback / PPM
    frame_reset(0, 0);
    PC_ASSERT(frame_next(NULL) == NULL, "0x0 frame_next returns NULL");
    frame_reset(32, 8);
    PC_EQ_INT(frame_width(), 32, "frame_width");
    PC_EQ_INT(frame_height(), 8, "frame_height");

    uint64_t seq = 0;
    const uint8_t *f1 = frame_next(&seq);
    PC_ASSERT(f1 != NULL, "frame 1 non-null");
    PC_EQ_U64(seq, 1, "seq 1");
    PC_EQ_U64(frame_count(), 1, "frame_count 1");
    uint8_t snap1[32 * 8 * 4];
    memcpy(snap1, f1, sizeof(snap1));

    const uint8_t *f2 = frame_next(&seq);
    PC_EQ_U64(seq, 2, "seq 2");
    PC_ASSERT(memcmp(snap1, f2, sizeof(snap1)) != 0, "moving bar advances pixels");

    char ppm_path[128], png_path[128];
    snprintf(ppm_path, sizeof(ppm_path), "/tmp/pc_test_frame_%ld.ppm", (long)getpid());
    snprintf(png_path, sizeof(png_path), "/tmp/pc_test_real_%ld.png", (long)getpid());
    PC_ASSERT(frame_write_ppm(ppm_path), "frame_write_ppm succeeds");
    FILE *fp = fopen(ppm_path, "rb");
    PC_ASSERT(fp != NULL, "open written ppm");
    char hdr[32] = {0};
    PC_ASSERT(fread(hdr, 1, 12, fp) == 12, "read ppm header");
    fclose(fp);
    unlink(ppm_path);
    PC_EQ_STR(hdr, "P6\n32 8\n255\n", "PPM P6 header");

    // 2. real_frame.c PNG magic / IHDR / IDAT / IEND validation
    uint8_t flat[32 * 8 * 4];
    memset(flat, 0x42, sizeof(flat));
    PC_ASSERT(!real_frame_nonuniform(flat, 32, 8), "flat image is uniform");
    PC_ASSERT(real_frame_nonuniform(f2, 32, 8), "gradient+bar image is nonuniform");
    PC_ASSERT(!real_frame_write_png(png_path, NULL, 32, 8), "NULL pixels fail");
    PC_ASSERT(!real_frame_write_png("", f2, 32, 8), "empty path fails");
    PC_ASSERT(real_frame_write_png(png_path, f2, 32, 8), "real_frame_write_png succeeds");

    FILE *fpng = fopen(png_path, "rb");
    PC_ASSERT(fpng != NULL, "open written png");
    uint8_t png[4096];
    size_t npng = fread(png, 1, sizeof(png), fpng);
    fclose(fpng);
    unlink(png_path);

    static const uint8_t png_sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    PC_ASSERT(npng > 8 + 25 + 12 + 12, "PNG has all chunks");
    PC_EQ_MEM(png, png_sig, 8, "PNG 8-byte signature");
    // IHDR starts at offset 8
    PC_EQ_U64(read_be32(png + 8), 13, "IHDR length == 13");
    PC_EQ_MEM(png + 12, "IHDR", 4, "IHDR tag");
    PC_EQ_U64(read_be32(png + 16), 32, "IHDR width == 32");
    PC_EQ_U64(read_be32(png + 20), 8, "IHDR height == 8");
    PC_EQ_INT(png[24], 8, "IHDR bit depth 8");
    PC_EQ_INT(png[25], 6, "IHDR color type RGBA (6)");

    // IDAT starts at offset 8 + 12 + 13 = 33
    uint32_t idat_len = read_be32(png + 33);
    PC_EQ_MEM(png + 37, "IDAT", 4, "IDAT tag");
    PC_ASSERT(idat_len > 6 && 33u + 12u + idat_len + 12u == npng, "IDAT followed immediately by IEND");
    // zlib header inside IDAT payload
    PC_EQ_INT(png[41], 0x78, "IDAT zlib CMF 0x78");
    PC_EQ_INT(png[42], 0x01, "IDAT zlib FLG 0x01");

    // IEND at end
    size_t iend_off = 33u + 12u + idat_len;
    PC_EQ_U64(read_be32(png + iend_off), 0, "IEND length == 0");
    PC_EQ_MEM(png + iend_off + 4, "IEND", 4, "IEND tag");
    PC_EQ_HEX(read_be32(png + iend_off + 8), 0xAE426082u, "IEND CRC32");

    // 3. tex_geometry.c change detection across all 7 geometry fields
    NvnTexture t = {.width = 1280, .height = 720, .depth = 1, .levels = 1, .samples = 1, .target = 1, .format = 0x25};
    TexBackend b = {0};
    tex_geometry_record(&t, &b);
    PC_ASSERT(!tex_geometry_changed(&t, &b), "unchanged geometry");

    t.width = 640;  PC_ASSERT(tex_geometry_changed(&t, &b), "width change");  tex_geometry_record(&t, &b);
    t.height = 360; PC_ASSERT(tex_geometry_changed(&t, &b), "height change"); tex_geometry_record(&t, &b);
    t.depth = 4;    PC_ASSERT(tex_geometry_changed(&t, &b), "depth change");  tex_geometry_record(&t, &b);
    t.levels = 3;   PC_ASSERT(tex_geometry_changed(&t, &b), "levels change"); tex_geometry_record(&t, &b);
    t.samples = 4;  PC_ASSERT(tex_geometry_changed(&t, &b), "samples change");tex_geometry_record(&t, &b);
    t.target = 2;   PC_ASSERT(tex_geometry_changed(&t, &b), "target change"); tex_geometry_record(&t, &b);
    t.format = 0x44;PC_ASSERT(tex_geometry_changed(&t, &b), "format change"); tex_geometry_record(&t, &b);

    PC_ASSERT(!tex_format_is_block_compressed(NULL), "NULL texture not compressed");
    PC_ASSERT(tex_format_is_block_compressed(&t), "BC3 (0x44) is block compressed");
    t.format = 0x79;
    PC_ASSERT(tex_format_is_block_compressed(&t), "ASTC 4x4 (0x79) is block compressed");
    t.format = 0x25;
    PC_ASSERT(!tex_format_is_block_compressed(&t), "RGBA8 (0x25) is not block compressed");
}

PC_TEST_FORK(gfx_audio, nvn_texture_partial_strided_rw_and_report_value) {
    uint8_t dev_mem[256] = {0};
    uint8_t pool_mem[64 * 64 * 4] = {0};
    uint8_t pool_obj[256] = {0};
    uint8_t tb[256] = {0};
    uint8_t tex[512] = {0};

    call_nvn2("nvnTextureBuilderSetDevice", (uint64_t)(uintptr_t)tb, (uint64_t)(uintptr_t)dev_mem);
    call_nvn1("nvnTextureBuilderSetDefaults", (uint64_t)(uintptr_t)tb);
    call_nvn3("nvnTextureBuilderSetSize2D", (uint64_t)(uintptr_t)tb, 32, 32);
    call_nvn2("nvnTextureBuilderSetFormat", (uint64_t)(uintptr_t)tb, 0x25); /* RGBA8 */
    call_nvn2("nvnTextureBuilderSetTarget", (uint64_t)(uintptr_t)tb, 1); /* 2D */
    call_nvn3("nvnTextureBuilderSetStorage", (uint64_t)(uintptr_t)tb, (uint64_t)(uintptr_t)pool_obj, 0);
    uint8_t mpb[256] = {0};
    call_nvn2("nvnMemoryPoolBuilderSetDevice", (uint64_t)(uintptr_t)mpb, (uint64_t)(uintptr_t)dev_mem);
    call_nvn1("nvnMemoryPoolBuilderSetDefaults", (uint64_t)(uintptr_t)mpb);
    call_nvn3("nvnMemoryPoolBuilderSetStorage", (uint64_t)(uintptr_t)mpb, (uint64_t)(uintptr_t)pool_mem, sizeof pool_mem);
    call_nvn2("nvnMemoryPoolInitialize", (uint64_t)(uintptr_t)pool_obj, (uint64_t)(uintptr_t)mpb);

    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)tex;
    c.x[1] = (uint64_t)(uintptr_t)tb;
    HostFn tex_init = find_nvn("nvnTextureInitialize");
    PC_ASSERT(tex_init != NULL, "nvnTextureInitialize");
    tex_init(&c);
    PC_ASSERT(c.x[0] == 1, "nvnTextureInitialize succeeds");

    /* Partial WriteTexelsStrided & ReadTexelsStrided */
    int32_t region[6] = {4, 4, 0, 8, 8, 1};
    uint8_t src[8 * 64] = {0};
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8 * 4; x++) src[y * 64 + x] = (uint8_t)(0x30 + y * 8 + x);

    Cpu cw = {0};
    cw.x[0] = (uint64_t)(uintptr_t)tex;
    cw.x[1] = 0;
    cw.x[2] = (uint64_t)(uintptr_t)region;
    cw.x[3] = (uint64_t)(uintptr_t)src;
    cw.x[4] = 64;
    cw.x[5] = 0;
    find_nvn("nvnTextureWriteTexelsStrided")(&cw);

    uint8_t dst[8 * 64] = {0};
    Cpu cr = {0};
    cr.x[0] = (uint64_t)(uintptr_t)tex;
    cr.x[1] = 0;
    cr.x[2] = (uint64_t)(uintptr_t)region;
    cr.x[3] = (uint64_t)(uintptr_t)dst;
    cr.x[4] = 64;
    cr.x[5] = 0;
    find_nvn("nvnTextureReadTexelsStrided")(&cr);
    for (int y = 0; y < 8; y++)
        PC_ASSERT(memcmp(src + y * 64, dst + y * 64, 8 * 4) == 0, "partial strided readback matches");

    /* nvnCommandBufferReportValue */
    uint64_t report_buf = 0;
    Cpu crv = {0};
    crv.x[0] = 0;
    crv.x[1] = 0xCAFEBABEu;
    crv.x[2] = (uint64_t)(uintptr_t)&report_buf;
    find_nvn("nvnCommandBufferReportValue")(&crv);
    PC_EQ_U64(report_buf, 0xCAFEBABEu, "nvnCommandBufferReportValue writes 64-bit value");
}

PC_TEST(gfx_audio, nvn_texture_reports_the_pool_it_was_made_in) {
    uint8_t *gw = alloc_guest_window(0x200000);
    PC_ASSERT(gw != NULL, "guest window");
    uint64_t g = (uint64_t)(uintptr_t)gw, dev = g, mpb = g + 0x100, tb = g + 0x200, tex = g + 0x400, storage = g + 0x10000;
    // the same texture made again and again in the same memory, each time in a new pool at another guest address
    for (int i = 0; i < 16; i++) {
        uint64_t pool = g + 0x1000 + (uint64_t)i * 0x100;
        PC_EQ_U64(pool_over(dev, mpb, pool, storage, 0x100000), 1, "pool init");
        PC_EQ_U64(bc3_in_pool(dev, tb, tex, pool, 0x2000), 1, "texture init");
        PC_EQ_HEX(call_nvn1("nvnTextureGetMemoryPool", tex), pool, "the live pool, not one finalized before");
        PC_EQ_HEX(call_nvn1("nvnTextureGetMemoryOffset", tex), 0x2000, "offset in it");
        call_nvn1("nvnTextureFinalize", tex);
        call_nvn1("nvnMemoryPoolFinalize", pool);
    }
}

PC_TEST(gfx_audio, nvn_texture_outlives_its_memory_pool) {
    uint8_t *gw = alloc_guest_window(0x200000);
    PC_ASSERT(gw != NULL, "guest window");
    uint64_t g = (uint64_t)(uintptr_t)gw, dev = g, mpb = g + 0x100, tb = g + 0x200, tex = g + 0x400;
    PC_EQ_U64(pool_over(dev, mpb, g + 0x1000, g + 0x10000, 0x40000), 1, "pool init");
    PC_EQ_U64(bc3_in_pool(dev, tb, tex, g + 0x1000, 0), 1, "texture init");
    NvnTexture *t = nvn_texture_host(tex);
    PC_ASSERT(t && t->pool, "host texture");
    call_nvn1("nvnMemoryPoolFinalize", g + 0x1000);
    // the renderer still reads t->pool (a texture pool entry can name the texture after this): another pool must not
    // have taken the record's place
    for (int i = 0; i < 8; i++) PC_EQ_U64(pool_over(dev, mpb, g + 0x2000 + (uint64_t)i * 0x100, g + 0x80000, 0x1000), 1, "pool init");
    PC_EQ_HEX(t->pool->storage, g + 0x10000, "storage of the texture's own pool");
    PC_EQ_U64(t->pool->size, 0x40000, "size of the texture's own pool");
}

// The game rewrites its sprites' vertices as soon as its frame fence is done, and the GPU reads them in place: told so
// a frame early, it changed one in ten of them under the GPU (torn letters, pencils and faces).
PC_TEST(gfx_audio, frame_fence_is_not_reported_early_by_default) {
    PC_ASSERT(!gpu_overlap_wanted(NULL), "the game's fence waits for the GPU unless asked otherwise");
    PC_ASSERT(!gpu_overlap_wanted("0"), "PAPERCUT_GPU_OVERLAP=0");
    PC_ASSERT(gpu_overlap_wanted("1"), "PAPERCUT_GPU_OVERLAP=1 still turns it on");
}

// Unity reserves this much of its mesh memory for every depth target it creates. Told 0, its allocator returns the
// address of a mesh buffer in use and sets that buffer's recorded size to 0: other meshes then land on top of it.
PC_TEST(gfx_audio, zcull_storage_size_is_never_zero) {
    uint8_t *gw = alloc_guest_window(0x200000);
    PC_ASSERT(gw != NULL, "guest window");
    uint64_t g = (uint64_t)(uintptr_t)gw, dev = g, mpb = g + 0x100, tb = g + 0x200, tex = g + 0x400;
    PC_EQ_U64(pool_over(dev, mpb, g + 0x1000, g + 0x10000, 0x40000), 1, "pool init");
    PC_EQ_U64(bc3_in_pool(dev, tb, tex, g + 0x1000, 0), 1, "texture init");
    PC_ASSERT(call_nvn1("nvnTextureGetZCullStorageSize", tex) != 0, "texture");
    PC_ASSERT(call_nvn1("nvnTextureBuilderGetZCullStorageSize", tb) != 0, "texture builder");
}

PC_MAIN()
