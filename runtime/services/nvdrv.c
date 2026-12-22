// Minimal NVDRV host implementation. The guest recompiler does not execute the NVIDIA
// microcode; it only needs the driver IPC replies and ioctl buffers to be populated well
// enough for the SDK's GPU setup to continue.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../hle.h"
#include "../ipc.h"
#include "../trace.h"

// Optional runtime diagnostic hook; the focused service test does not link the kernel.
extern void kernel_log_guest_chain(void) __attribute__((weak));

#define NVDRV_IOCTL_GET_CHARACTERISTICS 0xc0b04705u
#define NVDRV_CHARACTERISTICS_SIZE 0xa0u
#define NVDRV_WRAPPER_HEADER_SIZE 0x10u

// Raw nvmap ioctls use the buffer itself, not the 0xb0 ioctl wrapper.
#define NVDRV_IOCTL_NVMAP_CREATE  0xc0080101u
#define NVDRV_IOCTL_NVMAP_FROM_ID 0xc0080103u
#define NVDRV_IOCTL_NVMAP_ALLOC   0xc0200104u
#define NVDRV_IOCTL_NVMAP_FREE    0xc0180105u
#define NVDRV_IOCTL_NVMAP_PARAM   0xc00c0109u
#define NVDRV_IOCTL_NVMAP_GET_ID  0xc008010eu
#define NVDRV_NVMAP_MAX 256u
#define NVDRV_RAW_MAX 0x200u

typedef struct {
    uint32_t handle, id, size;
    uint64_t addr;
    int used, allocated;
} NvmapObject;

#define NVDRV_FD_MAX 128u
#define NV_ERR_BAD_PARAMETER 3u
#define NV_ERR_TOO_MANY_FDS 4u

static uint32_t g_nvdrv_next_fd = 1;
static uint8_t g_nvdrv_fds[NVDRV_FD_MAX];
static uint32_t g_nvmap_next_handle = 1, g_nvmap_next_id = 1;
static uint64_t g_nvmap_heap_next = HLE_HEAP;
static NvmapObject g_nvmap[NVDRV_NVMAP_MAX];

RT_ON_RESET(nvdrv_reset) {
    g_nvdrv_next_fd = 1;
    memset(g_nvdrv_fds, 0, sizeof g_nvdrv_fds);
    g_nvmap_next_handle = 1;
    g_nvmap_next_id = 1;
    g_nvmap_heap_next = HLE_HEAP;
    memset(g_nvmap, 0, sizeof g_nvmap);
}

static bool nvdrv_fd_valid(uint32_t fd) {
    return fd >= 1 && fd < NVDRV_FD_MAX && g_nvdrv_fds[fd] != 0;
}

static int guest_range_ok(uint64_t addr, uint64_t size) {
    return size != 0 && addr >= GUEST_LO && size <= GUEST_HI - addr;
}

static void put32(uint8_t *p, unsigned off, uint32_t v) { memcpy(p + off, &v, sizeof v); }
static void put64(uint8_t *p, unsigned off, uint64_t v) { memcpy(p + off, &v, sizeof v); }
static uint32_t get32(const uint8_t *p, unsigned off) { uint32_t v; memcpy(&v, p + off, sizeof v); return v; }
static uint64_t get64(const uint8_t *p, unsigned off) { uint64_t v; memcpy(&v, p + off, sizeof v); return v; }

// The host does not execute GPFIFO command buffers, but the SDK still needs a plausible channel syncpoint so its
// post-submit fence waits can finish. Keep one channel-wide counter and return it in every submit's in/out fence.
static uint32_t g_channel_syncpoint_id = 1;
static uint32_t g_channel_syncpoint_value = 1;
#define NVGPU_SUBMIT_GPFIFO_FLAGS_FENCE_INCREMENT 0x2u
#define NVGPU_SUBMIT_GPFIFO_FLAGS_INCREMENT_VALUE 0x100u

static void answer_submit_gpfifo(const IpcBuf *in, const IpcBuf *out) {
    uint32_t flags = 0, input_value = 0;
    if (in && guest_range_ok(in->addr, 0x18)) {
        const uint8_t *p = (const uint8_t *)(uintptr_t)in->addr;
        flags = get32(p, 0xc);
        input_value = get32(p, 0x14);
    }
    uint32_t inc = (flags & NVGPU_SUBMIT_GPFIFO_FLAGS_FENCE_INCREMENT ? 2u : 0u) +
                   (flags & NVGPU_SUBMIT_GPFIFO_FLAGS_INCREMENT_VALUE ? input_value : 0u);
    g_channel_syncpoint_value += inc;
    for (int i = 0; i < 2; i++) {
        const IpcBuf *b = i ? out : in;
        if (!b || !guest_range_ok(b->addr, 0x18)) continue;
        uint8_t *p = (uint8_t *)(uintptr_t)b->addr;
        put32(p, 0xc, 0);  // detailed_error / flags are cleared on the reply
        put32(p, 0x10, g_channel_syncpoint_id);
        put32(p, 0x14, g_channel_syncpoint_value);
    }
}

static NvmapObject *nvmap_find(uint32_t handle) {
    if (!handle) return NULL;
    for (unsigned i = 0; i < NVDRV_NVMAP_MAX; i++)
        if (g_nvmap[i].used && g_nvmap[i].handle == handle) return &g_nvmap[i];
    return NULL;
}

static NvmapObject *nvmap_find_id(uint32_t id) {
    if (!id) return NULL;
    for (unsigned i = 0; i < NVDRV_NVMAP_MAX; i++)
        if (g_nvmap[i].used && g_nvmap[i].id == id) return &g_nvmap[i];
    return NULL;
}

// nvmap ALLOC replies with a host-owned guest address. The guest window is already reserved; handing out page-aligned
// slices of the host HLE area keeps every returned pointer inside it and away from the game's own heap.
static uint64_t nvmap_alloc_guest(uint32_t size) {
    uint64_t bytes = size ? size : 0x1000u;
    bytes = (bytes + 0xfffu) & ~0xfffull;
    if (bytes > HLE_HEAP_SIZE) return 0;
    uint64_t addr = g_nvmap_heap_next;
    if (addr < HLE_HEAP || addr > HLE_HEAP + HLE_HEAP_SIZE - bytes) return 0;
    g_nvmap_heap_next = addr + bytes;
    plat_commit(addr, bytes);
#if PAPERCUT_TRACE
    KThread *t = kernel_current_thread();
    trace_set_context(t ? t->id : 0, t ? t->cpu.pc : 0, NULL);
    trace_milestone("first_gpu_init");
    trace_mem(addr, bytes, "nvmap alloc");
#endif
    return addr;
}

static uint32_t nvmap_create(uint32_t size) {
    for (unsigned i = 0; i < NVDRV_NVMAP_MAX; i++) {
        NvmapObject *o = &g_nvmap[i];
        if (o->used) continue;
        o->used = 1;
        o->handle = g_nvmap_next_handle++;
        o->id = g_nvmap_next_id++;
        o->size = size;
        o->addr = 0;
        o->allocated = 0;
        if (!g_nvmap_next_handle) g_nvmap_next_handle = 1;
        if (!g_nvmap_next_id) g_nvmap_next_id = 1;
        return o->handle;
    }
    return 0;
}

// Returns 1 when the ioctl was handled, even if its buffer was too small to fill.
static int handle_raw_ioctl(uint32_t ioctl_id, IpcBuf *in, IpcBuf *out) {
    if (!in || !out || !in->size || !out->size) return 0;
    if (!guest_range_ok(in->addr, in->size) || !guest_range_ok(out->addr, out->size)) return 1;

    uint64_t n = in->size < out->size ? in->size : out->size;
    if (n > NVDRV_RAW_MAX) n = NVDRV_RAW_MAX;
    if (n && in->addr != out->addr)
        memmove((void *)(uintptr_t)out->addr, (const void *)(uintptr_t)in->addr, (size_t)n);

    uint8_t *dst = (uint8_t *)(uintptr_t)out->addr;
    int trace = getenv("PAPERCUT_NVDRV_TRACE") != NULL;
    switch (ioctl_id) {
    case NVDRV_IOCTL_NVMAP_CREATE: {
        uint32_t size = in->size >= 4 ? get32((const uint8_t *)(uintptr_t)in->addr, 0) : 0;
        uint32_t handle = nvmap_create(size);
        if (out->size >= 8) put32(dst, 4, handle);
        if (trace && out->size >= 8)
            LOG("[nvmap] create size=%u handle=%u\n", size, get32(dst, 4));
        if (!handle) return -1;
        break;
    }
    case NVDRV_IOCTL_NVMAP_ALLOC: {
        if (out->size >= 0x20) {
            NvmapObject *o = nvmap_find(get32(dst, 0));
            uint32_t size = get32(dst, 0xc);
            uint64_t addr = get64(dst, 0x18);
            if (trace)
                LOG("[nvmap] alloc handle=%u flags=%u size=%u heap=%u addr=%llx\n",
                    get32(dst, 0), get32(dst, 8), size, get32(dst, 0x10),
                    (unsigned long long)addr);
            if (o) {
                if (!o->allocated || addr == 0 || addr < HLE_HEAP || addr >= HLE_HEAP + HLE_HEAP_SIZE) {
                    addr = nvmap_alloc_guest(size ? size : o->size);
                    if (addr) put64(dst, 0x18, addr);
                }
                o->addr = addr;
                o->allocated = addr != 0;
            }
        }
        break;
    }
    case NVDRV_IOCTL_NVMAP_FREE: {
        if (out->size >= 0x18) {
            NvmapObject *o = nvmap_find(get32(dst, 0));
            if (o) {
                put64(dst, 8, o->addr);
                put32(dst, 0x10, o->size);
                put32(dst, 0x14, 0);
                memset(o, 0, sizeof *o);
            }
        }
        break;
    }
    case NVDRV_IOCTL_NVMAP_PARAM: {
        if (out->size >= 0xc) {
            NvmapObject *o = nvmap_find(get32(dst, 0));
            uint32_t param = get32(dst, 4);
            uint32_t value = 0;
            if (o) {
                if (param == 1) value = o->size;
                else if (param == 2) value = 0x1000;
                else if (param == 3) value = 1;
            }
            put32(dst, 8, value);
        }
        break;
    }
    case NVDRV_IOCTL_NVMAP_GET_ID: {
        if (out->size >= 8) {
            NvmapObject *o = nvmap_find(get32(dst, 0));
            put32(dst, 4, o ? o->id : 0);
        }
        break;
    }
    case NVDRV_IOCTL_NVMAP_FROM_ID: {
        if (out->size >= 8) {
            NvmapObject *o = nvmap_find_id(get32(dst, 0));
            put32(dst, 4, o ? o->handle : 0);
        }
        break;
    }
    default:
        return 0;
    }
    return 1;
}

// Linux-for-Tegra compatible GM20B values; see libnx nvioctl_gpu_characteristics.
static void fill_gpu_characteristics(uint8_t *p) {
    memset(p, 0, NVDRV_CHARACTERISTICS_SIZE);
    put32(p, 0x00, 0x120);      // arch: GM200
    put32(p, 0x04, 0x0b);       // impl: GM20B
    put32(p, 0x08, 0xa1);       // rev
    put32(p, 0x0c, 0x01);       // num_gpc
    put64(p, 0x10, 0x40000);    // L2 cache size
    put64(p, 0x18, 0);          // on-board video memory
    put32(p, 0x20, 0x02);       // num_tpc_per_gpc
    put32(p, 0x24, 0x20);       // bus_type: AXI
    put32(p, 0x28, 0x20000);    // big_page_size
    put32(p, 0x2c, 0x20000);    // compression_page_size
    put32(p, 0x30, 0x1b);       // pde_coverage_bit_count
    put32(p, 0x34, 0x30000);    // available_big_page_sizes
    put32(p, 0x38, 0x01);       // gpc_mask
    put32(p, 0x3c, 0x503);      // sm_arch_sm_version
    put32(p, 0x40, 0x503);      // sm_arch_spa_version
    put32(p, 0x44, 0x80);       // sm_arch_warp_count
    put32(p, 0x48, 0x28);       // gpu_va_bit_count
    put64(p, 0x50, 0x55);       // flags
    put32(p, 0x58, 0x902d);     // twod_class
    put32(p, 0x5c, 0xb197);     // threed_class
    put32(p, 0x60, 0xb1c0);     // compute_class
    put32(p, 0x64, 0xb06f);     // gpfifo_class
    put32(p, 0x68, 0xa140);     // inline_to_memory_class
    put32(p, 0x6c, 0xb0b5);     // dma_copy_class
    put32(p, 0x70, 0x01);       // max_fbps_count
    put32(p, 0x74, 0);          // fbp_en_mask
    put32(p, 0x78, 0x02);       // max_ltc_per_fbp
    put32(p, 0x7c, 0x01);       // max_lts_per_ltc
    put32(p, 0x80, 0);          // max_tex_per_tpc
    put32(p, 0x84, 0x01);       // max_gpc_count
    put32(p, 0x88, 0x21d70);    // rop_l2_en_mask_0
    put32(p, 0x8c, 0);          // rop_l2_en_mask_1
    put64(p, 0x90, 0x6230326d67ull); // chipname: "gm20b"
    put64(p, 0x98, 0);          // gr_compbit_store_base_hw
}

// The wrapped ioctl passes a 0xb0 buffer: {u32 payload_size, u32 reserved, u64 payload_ptr,
// u8 payload[0xa0]}. The guest reads its result from the inline payload area at +0x10.
static void handle_ioctl(IpcReq *req, IpcResp *resp) {
    uint32_t ioctl_id = req->data_size >= 8 ? *(const uint32_t *)(req->data + 4) : 0;
    uint32_t fd = req->data_size >= 4 ? *(const uint32_t *)(req->data + 0) : 0;
    // `first_command_submit` is raised after every NVDRV Ioctl, so record which ioctl actually crossed it.
    trace_note("nvdrv-ioctl", ((uint64_t)fd << 32) | ioctl_id, 0, NULL);
    IpcBuf *in = req->nx > 0 ? &req->x[0] : NULL;
    IpcBuf *out = req->nc > 0 ? &req->c[0] : NULL;
    if (req->nb > 0 && (!out || out->size == 0)) out = &req->b[0];
    if (ioctl_id == 0xc0104817u) {
        char detail[192];
        size_t used = 0;
        detail[0] = 0;
        if (in && guest_range_ok(in->addr, 32)) {
            for (int i = 0; i < 8; i++) {
                int n = snprintf(detail + used, sizeof detail - used, i ? " %08x" : "%08x",
                                 get32((const uint8_t *)(uintptr_t)in->addr, (size_t)i * 4));
                if (n <= 0) break;
                used += (size_t)n;
            }
        }
        trace_note("nvdrv-ioctl-c0104817", ((uint64_t)(in ? in->size : 0) << 32) | (out ? out->size : 0),
                   in ? in->addr : 0, detail);
        static unsigned chain_count;
        if (getenv("PAPERCUT_NVDRV_CHAIN") && kernel_log_guest_chain && chain_count++ < 3)
            kernel_log_guest_chain();
    }
    if ((ioctl_id == 0xc0404808u || ioctl_id == 0xc0304808u) && getenv("PAPERCUT_NVDRV_CHAIN")) {
        char detail[384];
        size_t used = 0;
        detail[0] = 0;
        if (in && guest_range_ok(in->addr, 64)) {
            for (int i = 0; i < 16; i++) {
                int n = snprintf(detail + used, sizeof detail - used, i ? " %08x" : "%08x",
                                 get32((const uint8_t *)(uintptr_t)in->addr, (size_t)i * 4));
                if (n <= 0) break;
                used += (size_t)n;
            }
        }
        trace_note("nvdrv-ioctl-wait", ((uint64_t)ioctl_id << 32) | (in ? in->size : 0),
                   out ? out->addr : 0, detail);
        static unsigned wait_chain_count;
        if (getenv("PAPERCUT_NVDRV_CHAIN") && kernel_log_guest_chain && wait_chain_count++ < 3)
            kernel_log_guest_chain();
    }

    if (getenv("PAPERCUT_NVDRV_TRACE")) {
        LOG("[nvdrv] ioctl fd=%u id=%08x x=%llu/%llx c=%llu/%llx\n",
            req->data_size >= 4 ? *(const uint32_t *)req->data : 0, ioctl_id,
            in ? (unsigned long long)in->size : 0, in ? (unsigned long long)in->addr : 0,
            out ? (unsigned long long)out->size : 0, out ? (unsigned long long)out->addr : 0);
    }

    // Unknown and raw ioctls generally act as inout buffers. Keep the copy bounded and
    // guest-range checked; known nvmap ioctls then fill their scalar replies below.
    if (in && out && guest_range_ok(in->addr, in->size) && guest_range_ok(out->addr, out->size)) {
        uint64_t n = in->size < out->size ? in->size : out->size;
        if (n > NVDRV_RAW_MAX) n = NVDRV_RAW_MAX;
        if (n && in->addr != out->addr)
            memmove((void *)(uintptr_t)out->addr, (const void *)(uintptr_t)in->addr, (size_t)n);
    }
    // _IOWR('H', 0x17, 0x10) is NvRmGpuChannelGetErrorNotification. The SDK reads the u16 at offset 0xE;
    // zero leaves its error handler inactive and its syncpoint wait never advances.
    if (ioctl_id == 0xc0104817u && out && out->size >= 0x10 && guest_range_ok(out->addr, out->size))
        put32((uint8_t *)(uintptr_t)out->addr, 0xc, 0x00010000u);
    if ((ioctl_id & 0xffffu) == 0x4808u)
        answer_submit_gpfifo(in, out);
    int raw = handle_raw_ioctl(ioctl_id, in, out);
    if (raw) {
        resp->result = raw < 0 ? MAKE_RESULT(128, 1) : 0;
        resp_size(resp, 4);
        *(uint32_t *)resp->data = raw < 0 ? 1 : 0;  // NvResult
        return;
    }

    if (in && out && guest_range_ok(in->addr, in->size) && guest_range_ok(out->addr, out->size) &&
        in->size >= NVDRV_WRAPPER_HEADER_SIZE && out->size >= NVDRV_WRAPPER_HEADER_SIZE + NVDRV_CHARACTERISTICS_SIZE) {
        uint8_t *src = (uint8_t *)(uintptr_t)in->addr;
        uint8_t *dst = (uint8_t *)(uintptr_t)out->addr;
        uint32_t payload_size;
        uint64_t payload_ptr;
        memcpy(&payload_size, src, sizeof payload_size);
        memcpy(&payload_ptr, src + 8, sizeof payload_ptr);
        uint64_t n = payload_size < NVDRV_CHARACTERISTICS_SIZE ? payload_size : NVDRV_CHARACTERISTICS_SIZE;
        if (guest_range_ok(payload_ptr, n)) memcpy(dst + NVDRV_WRAPPER_HEADER_SIZE, (const void *)(uintptr_t)payload_ptr, n);
        if (ioctl_id == NVDRV_IOCTL_GET_CHARACTERISTICS) fill_gpu_characteristics(dst + NVDRV_WRAPPER_HEADER_SIZE);
    }

    resp->result = 0;
    resp_size(resp, 4);
    *(uint32_t *)resp->data = 0;  // NvResult::Success
}

void nvdrv_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0: {  // Open(path) -> fd, error
        uint32_t fd = 0;
        for (uint32_t i = 0; i < NVDRV_FD_MAX - 1; i++) {
            uint32_t cand = 1 + ((g_nvdrv_next_fd - 1 + i) % (NVDRV_FD_MAX - 1));
            if (!g_nvdrv_fds[cand]) {
                fd = cand;
                g_nvdrv_fds[cand] = 1;
                g_nvdrv_next_fd = 1 + (cand % (NVDRV_FD_MAX - 1));
                break;
            }
        }
        resp->result = 0;
        resp_size(resp, 8);
        *(uint32_t *)(resp->data + 0) = fd;
        *(uint32_t *)(resp->data + 4) = fd ? 0 : NV_ERR_TOO_MANY_FDS;
        break;
    }
    case 1: {  // Ioctl(fd, ioctl_id, X, C) -> error
        uint32_t fd = req->data_size >= 4 ? *(const uint32_t *)(req->data + 0) : 0;
        if (!nvdrv_fd_valid(fd)) {
            resp->result = 0;
            resp_size(resp, 4);
            *(uint32_t *)resp->data = NV_ERR_BAD_PARAMETER;
            break;
        }
        handle_ioctl(req, resp);
        trace_milestone("first_command_submit");
        break;
    }
    case 2: {  // Close(fd) -> error
        uint32_t fd = req->data_size >= 4 ? *(const uint32_t *)(req->data + 0) : 0;
        resp->result = 0;
        resp_size(resp, 4);
        if (!nvdrv_fd_valid(fd)) {
            *(uint32_t *)resp->data = NV_ERR_BAD_PARAMETER;
        } else {
            g_nvdrv_fds[fd] = 0;
            *(uint32_t *)resp->data = 0;
        }
        break;
    }
    case 4: {  // QueryEvent(fd, event_id) -> event handle, error
        uint32_t fd = req->data_size >= 4 ? *(const uint32_t *)(req->data + 0) : 0;
        uint32_t event_id = req->data_size >= 8 ? *(const uint32_t *)(req->data + 4) : 0;
        if (!nvdrv_fd_valid(fd)) {
            resp->result = 0;
            resp_size(resp, 8);
            *(uint32_t *)(resp->data + 0) = 0;
            *(uint32_t *)(resp->data + 4) = NV_ERR_BAD_PARAMETER;
            break;
        }
        (void)event_id;
        KObject *ev = calloc(1, sizeof *ev);
        assert(ev);
        ev->type = KOBJ_EVENT;
        // The host does not execute GPU command buffers; a submitted ioctl is considered complete when it is
        // accepted. Signalling the event here prevents the guest's post-submit wait from timing out and aborting.
        ev->signaled = 1;
        uint32_t event_handle = kernel_new_handle(ev);
        trace_note("nvdrv-query-event", ((uint64_t)fd << 32) | event_id, event_handle, "signaled");
        // The SDK's QueryEvent reply descriptor is a copy handle (descriptor bit 0).  Returning a move handle
        // shifts the guest's data/handle offsets: it then reads handle 0 from data word 0 and aborts in
        // WaitSynchronization.  A copy also matches the service keeping ownership of its own event object.
        resp->copy_handles[resp->ncopy++] = event_handle;
        resp->result = 0;
        resp_size(resp, 4);
        // NvOsDrvQueryEvent reads the event handle from CMIF data word 0; the capability descriptor alone is not
        // consumed by the SDK's SystemEvent wrapper.
        *(uint32_t *)resp->data = event_handle;
        // Word 1 carries NvResult::Success (zero); resp is zero-initialised by the IPC layer.
        break;
    }
    case 3:  // Initialize
        resp->result = 0;
        resp_size(resp, 0x40);
        break;
    default:  // Unsupported command
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

SERVICE("nvdrv", nvdrv_handler) {
    nvdrv_impl(s, req, resp);
}
