#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "runtime/dispatch.h"
#include "runtime/hle.h"
#include "runtime/trace.h"

#define BINDER_TRANSACT_ADDR       0x7002422e9cull
#define PARCEL_WRITE_I32_ADDR      0x700249b294ull
#define PARCEL_READ_I32_ADDR       0x700249cf84ull
#define PARCEL_READ_STRING_ADDR    0x700242d078ull
#define HEAP_NEW_ADDR              0x700249b7e4ull
#define PARCEL_WRITE_FLAT_ADDR     0x700249ad34ull
#define PARCEL_SET_POS_ADDR        0x700249c454ull
#define FENCE_CTOR_ADDR            0x7002454940ull
#define GRAPHIC_BUFFER_CTOR_ADDR   0x7002454fb0ull
#define ALLOCATOR_ALLOC_ADDR       0x700249b844ull  // android::GraphicBufferAllocator::alloc PLT
#define ALLOCATOR_GET_INSTANCE     0x7002455eb8ull  // lazy Singleton<GraphicBufferAllocator> accessor
#define GRAPHIC_BUFFER_VTABLE_GOT  0x7002564748ull
#define FAKE_GB_ADDR               0x7240004000ull
#define FAKE_HANDLE_ADDR           0x7240006000ull
#define FAKE_SURFACE_ADDR          0x724000a000ull
#define FAKE_OBJECT_ADDR           0x724000c000ull
#define FAKE_PIXEL_ADDR            0x7240010000ull
#define FAKE_ALLOCATOR_ADDR        0x7240009000ull
#define FAKE_GB_VTABLE             0x7002550000ull
#define HANDLE_NUM_FDS             0u
#define HANDLE_NUM_INTS            0x51u  // NV native handle: data[79] at +0x148 is a pointer

extern void hle_binder_transact(Cpu *c);

static int32_t g_written[8];
static unsigned g_count;
static unsigned g_flat_count;
static unsigned g_rewind_count;
static unsigned g_get_instance_count;
static unsigned g_alloc_count;
static uint64_t g_alloc_args[7];
static uint64_t g_flat_helper[2];
static int32_t g_read_values[] = {0, 1280, 720, 1, 0};
static unsigned g_read_index;

static void fake_write_int32(Cpu *c) {
    assert(g_count < sizeof g_written / sizeof g_written[0]);
    g_written[g_count++] = (int32_t)c->x[1];
    c->x[0] = 0;  // NO_ERROR
}

static void fake_read_string16(Cpu *c) {
    assert(c->x[0] == 0x7240001000ull);  // dequeueBuffer data Parcel
    *(uint32_t *)(uintptr_t)c->x[1] = 1;
    c->x[0] = 0x7240005000ull;  // interface token characters
}

static void fake_read_int32(Cpu *c) {
    (void)c;
    assert(g_read_index < sizeof g_read_values / sizeof g_read_values[0]);
    c->x[0] = (uint64_t)(int64_t)g_read_values[g_read_index++];
}

static void fake_heap_new(Cpu *c) {
    c->x[0] = c->x[0] == 8 ? 0x7240003000ull : FAKE_GB_ADDR;
}

static void fake_fence_ctor(Cpu *c) { assert(c->x[0] == 0x7240003000ull); c->x[0] = 0; }
static void fake_gb_ctor(Cpu *c) { assert(c->x[0] == FAKE_GB_ADDR); c->x[0] = 0; }
static void fake_get_allocator_instance(Cpu *c) {
    g_get_instance_count++;
    c->x[0] = FAKE_ALLOCATOR_ADDR;
}
// The guest allocator owns the NV native-handle layout. A fabricated 10-int handle leaves the
// pointer at data[79] (+0x148) inside allocator metadata, which nvgr_inc_write_count dereferences.
static void fake_allocator_alloc(Cpu *c) {
    for (unsigned i = 0; i < 7; i++) g_alloc_args[i] = c->x[i];
    if (c->x[5]) *(uint64_t *)(uintptr_t)c->x[5] = FAKE_HANDLE_ADDR;
    if (c->x[6]) *(int32_t *)(uintptr_t)c->x[6] = -1;
    uint32_t *h = (uint32_t *)(uintptr_t)FAKE_HANDLE_ADDR;
    h[0] = 12;  // version
    h[1] = HANDLE_NUM_FDS;
    h[2] = HANDLE_NUM_INTS;
    h[3] = 1280;
    h[4] = 720;
    // NV gralloc: data[79] (+0x148) is a surface descriptor, not the CPU pixel pointer.
    // GraphicBufferMapper::lock stores the mapped CPU address at surface + 0x48.
    h[82] = (uint32_t)FAKE_SURFACE_ADDR;
    h[83] = (uint32_t)(FAKE_SURFACE_ADDR >> 32);

    uint32_t *surf = (uint32_t *)(uintptr_t)FAKE_SURFACE_ADDR;
    memset(surf, 0, 0x1000);
    surf[0] = 0x00000004;  // descriptor-like header
    *(uint64_t *)(uintptr_t)(FAKE_SURFACE_ADDR + 0x40) = FAKE_OBJECT_ADDR;
    *(uint64_t *)(uintptr_t)(FAKE_SURFACE_ADDR + 0x48) = FAKE_PIXEL_ADDR;

    uint32_t *obj = (uint32_t *)(uintptr_t)FAKE_OBJECT_ADDR;
    memset(obj, 0, 0x1000);
    obj[0] = 0xb00bd00du;
    obj[1] = 1u;  // nonzero write-count / state

    g_alloc_count++;
    c->x[0] = 0;  // NO_ERROR
}

static void fake_set_pos(Cpu *c) {
    assert(c->x[0] == 0x7240002000ull);  // reply Parcel
    assert(c->x[1] == 0);               // rewind to the first written field
    g_rewind_count++;
    c->x[0] = 0;
}
static void fake_write_flat(Cpu *c) {
    const uint64_t *helper = (const uint64_t *)(uintptr_t)c->x[1];
    if (g_flat_count == 1) {  // second flattenable is the GraphicBuffer
        g_flat_helper[0] = helper[0];
        g_flat_helper[1] = helper[1];
    }
    g_flat_count++;
    c->x[0] = 0;
}

int main(void) {
    setenv("PAPERCUT_TRACE", "1", 1);
    setenv("PAPERCUT_TRACE_RING", "16", 1);
    setenv("PAPERCUT_TRACE_NO_ATEXIT", "1", 1);
    trace_init();

    void *got = mmap((void *)(uintptr_t)0x7002564000ull, 0x1000, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    assert(got != MAP_FAILED);
    memset(got, 0, 0x1000);
    *(uint64_t *)(uintptr_t)GRAPHIC_BUFFER_VTABLE_GOT = FAKE_GB_VTABLE;

    void *gb = mmap((void *)(uintptr_t)FAKE_GB_ADDR, 0x1000, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    assert(gb != MAP_FAILED);
    memset(gb, 0, 0x1000);
    void *handle = mmap((void *)(uintptr_t)FAKE_HANDLE_ADDR, 0x1000, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    assert(handle != MAP_FAILED);
    memset(handle, 0, 0x1000);
    void *surface = mmap((void *)(uintptr_t)FAKE_SURFACE_ADDR, 0x1000, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    assert(surface != MAP_FAILED);
    memset(surface, 0, 0x1000);
    void *object = mmap((void *)(uintptr_t)FAKE_OBJECT_ADDR, 0x1000, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    assert(object != MAP_FAILED);
    memset(object, 0, 0x1000);
    size_t pixel_bytes = (size_t)1280 * 720 * 4;
    void *pixels = mmap((void *)(uintptr_t)FAKE_PIXEL_ADDR, pixel_bytes, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    assert(pixels != MAP_FAILED);
    memset(pixels, 0xa5, pixel_bytes);

    // Internal guest calls go directly to the generated function, so the host replacement must be address-based.
    dispatch_override(BINDER_TRANSACT_ADDR, hle_binder_transact);
    dispatch_override(PARCEL_WRITE_I32_ADDR, fake_write_int32);
    dispatch_override(PARCEL_READ_I32_ADDR, fake_read_int32);
    dispatch_override(PARCEL_READ_STRING_ADDR, fake_read_string16);
    dispatch_override(HEAP_NEW_ADDR, fake_heap_new);
    dispatch_override(FENCE_CTOR_ADDR, fake_fence_ctor);
    dispatch_override(GRAPHIC_BUFFER_CTOR_ADDR, fake_gb_ctor);
    dispatch_override(ALLOCATOR_GET_INSTANCE, fake_get_allocator_instance);
    dispatch_override(ALLOCATOR_ALLOC_ADDR, fake_allocator_alloc);
    dispatch_override(PARCEL_WRITE_FLAT_ADDR, fake_write_flat);
    dispatch_override(PARCEL_SET_POS_ADDR, fake_set_pos);
    assert(dispatch_lookup(BINDER_TRANSACT_ADDR) == hle_binder_transact);

    Cpu c = {0};
    c.x[1] = 3;             // DEQUEUE_BUFFER
    c.x[2] = 0x7240001000;  // data Parcel
    c.x[3] = 0x7240002000;  // reply Parcel
    c.x[30] = 0x7002442c9c;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&c);
    assert(c.x[0] == 0);
    assert(g_count == 3);
    assert(g_written[0] == 0);  // slot
    assert(g_written[1] == 1);  // hasFence
    assert(g_written[2] == 0);  // status
    assert(g_flat_count == 1);
    assert(g_rewind_count == 1);  // reply must be rewound before guest reads

    g_count = 0;
    g_rewind_count = 0;
    Cpu req = {0};
    req.x[1] = 1;           // REQUEST_BUFFER
    req.x[2] = 0x7240001000;
    req.x[3] = 0x7240002000;
    req.x[30] = 0x7002442a20;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&req);
    assert(req.x[0] == 0);
    assert(g_count == 2);
    assert(g_written[0] == 1);  // hasGraphicBuffer
    assert(g_written[1] == 0);  // status
    assert(g_flat_count == 2);
    assert(g_flat_helper[0] == FAKE_GB_VTABLE + 0x10);
    assert(g_flat_helper[1] == FAKE_GB_ADDR);
    assert(g_rewind_count == 1);
    assert(*(uint32_t *)(uintptr_t)(FAKE_GB_ADDR + 0x48) == 1280);  // width
    assert(*(uint32_t *)(uintptr_t)(FAKE_GB_ADDR + 0x4c) == 720);   // height
    assert(*(uint32_t *)(uintptr_t)(FAKE_GB_ADDR + 0x50) == 1280);  // stride
    assert(*(uint32_t *)(uintptr_t)(FAKE_GB_ADDR + 0x54) == 1);     // format
    assert(*(uint32_t *)(uintptr_t)(FAKE_GB_ADDR + 0x58) == 0);     // usage

    // REQUEST_BUFFER must use the guest allocator's NV native handle. A small fabricated handle makes
    // nvgr_inc_write_count read allocator metadata at +0x148 instead of a valid pointer.
    assert(g_get_instance_count == 1);
    assert(g_alloc_count == 1);
    assert(g_alloc_args[0] == FAKE_ALLOCATOR_ADDR);  // C++ member call: this in x0
    assert(g_alloc_args[1] == 1280);
    assert(g_alloc_args[2] == 720);
    assert(g_alloc_args[3] == 1);   // format
    assert(g_alloc_args[4] == 0);   // usage
    assert(g_alloc_args[5] != 0);  // native_handle_t const** out param
    assert(g_alloc_args[6] != 0);  // int* fenceFd out param
    assert(*(uint32_t *)(uintptr_t)FAKE_HANDLE_ADDR == 12);           // version
    assert(*(uint32_t *)(uintptr_t)(FAKE_HANDLE_ADDR + 4) == HANDLE_NUM_FDS);
    assert(*(uint32_t *)(uintptr_t)(FAKE_HANDLE_ADDR + 8) == HANDLE_NUM_INTS);
    // The runtime's fd-duplication helper is a hard stub, so the flattened handle carries no fds. Metadata lives in
    // the int array, which starts at +0xc when numFds is zero.
    assert(*(uint32_t *)(uintptr_t)(FAKE_HANDLE_ADDR + 0xc) == 1280);  // first int: width
    assert(*(uint32_t *)(uintptr_t)(FAKE_HANDLE_ADDR + 0x10) == 720);  // second int: height
    assert(*(uint64_t *)(uintptr_t)(FAKE_GB_ADDR + 0x70) == FAKE_HANDLE_ADDR);
    // A freshly allocated GraphicBuffer must start zeroed so frame hashes do not depend on stale host memory.
    // Zero-fill must target the mapped CPU pixel span (surface+0x48), not the nvgr surface descriptor at data[79].
    assert(*(uint32_t *)(uintptr_t)(FAKE_SURFACE_ADDR + 0x00) == 0x00000004);
    assert(*(uint64_t *)(uintptr_t)(FAKE_SURFACE_ADDR + 0x40) == FAKE_OBJECT_ADDR);
    assert(*(uint64_t *)(uintptr_t)(FAKE_SURFACE_ADDR + 0x48) == FAKE_PIXEL_ADDR);
    assert(*(uint32_t *)(uintptr_t)(FAKE_OBJECT_ADDR + 0x00) == 0xb00bd00du);
    assert(*(uint32_t *)(uintptr_t)(FAKE_OBJECT_ADDR + 0x04) == 1u);
    const uint8_t *p = (const uint8_t *)(uintptr_t)FAKE_PIXEL_ADDR;
    for (size_t i = 0; i < pixel_bytes; i += 4096u) assert(p[i] == 0);

    // CODE 7 (QUEUE_BUFFER) is first_present even when pixels are uniform; real_frame needs a rendered image.
    assert(!trace_stage_reached("first_present"));
    assert(!trace_stage_reached("real_frame"));
    g_count = 0;
    g_rewind_count = 0;
    Cpu queued = {0};
    queued.x[1] = 7;
    queued.x[2] = 0x7240001000;
    queued.x[3] = 0x7240002000;
    queued.x[30] = 0x7002442c9c;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&queued);
    assert(queued.x[0] == 0);
    assert(g_count == 5);  // QueueBufferOutput (4 words) + status
    assert(g_written[0] == 1280);  // width
    assert(g_written[1] == 720);   // height
    assert(g_written[2] == 0);     // transformHint
    assert(g_written[3] == 1);     // numPendingBuffers
    assert(g_written[4] == 0);     // status (NO_ERROR)
    assert(g_rewind_count == 1);
    assert(trace_stage_reached("first_present"));
    assert(!trace_stage_reached("real_frame"));

    ((uint8_t *)(uintptr_t)FAKE_PIXEL_ADDR)[4096] = 0x5a;
    g_count = 0;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&queued);
    assert(g_count == 5);
    // Guest memory written by the CPU is still not a GPU-rendered frame.
    assert(!trace_stage_reached("real_frame"));

    Cpu unknown = {0};
    unknown.x[1] = 99;
    dispatch_lookup(BINDER_TRANSACT_ADDR)(&unknown);
    assert((uint32_t)unknown.x[0] == 0xffffffe0u);  // DEAD_OBJECT

    puts("test_binder_hle: OK");
    return 0;
}
