// Minimal host implementation of the small binder surface needed to reach a game-driven frame.
//
// The recompiled guest calls BpBinder::transact directly, so an HLE import slot cannot intercept it. The runtime
// installs this host function as an address override instead. It answers DEQUEUE_BUFFER and REQUEST_BUFFER with
// replies built through the guest's own Parcel and flattenable helpers.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "dispatch.h"
#include "hle.h"
#include "rt.h"
#include "trace.h"

#define BINDER_TRANSACT_ADDR          0x7002422e9cull  // android::BpBinder::transact(uint32_t, Parcel const&, Parcel*, uint32_t)
#define PARCEL_WRITE_I32_ADDR         0x700249b294ull  // android::Parcel::writeInt32(int) PLT thunk
#define PARCEL_READ_I32_ADDR          0x700249cf84ull  // android::Parcel::readInt32() PLT thunk
#define PARCEL_READ_STRING64_ADDR     0x700242d078ull  // android::Parcel::readString16Inplace(size_t*)
#define HEAP_NEW_ADDR                 0x700249b7e4ull  // android::HeapObject::operator new(unsigned long) PLT thunk
#define PARCEL_WRITE_FLAT_ADDR        0x700249ad34ull  // android::Parcel::write(FlattenableHelperInterface const&) PLT
#define PARCEL_SET_POS_ADDR           0x700249c454ull  // android::Parcel::setDataPosition(unsigned long) const PLT
#define FENCE_CTOR_ADDR               0x7002454940ull  // android::Fence::Fence(int)
#define GRAPHIC_BUFFER_CTOR_ADDR      0x7002454fb0ull  // android::GraphicBuffer::GraphicBuffer()
#define FENCE_HELPER_VTABLE_GOT       0x7002564900ull  // sp<Fence> helper vtable; the flattenable uses +0x10
#define GRAPHIC_BUFFER_VTABLE_GOT     0x7002564748ull  // sp<GraphicBuffer> helper vtable; the flattenable uses +0x10
#define ALLOCATOR_ALLOC_ADDR          0x700249b844ull  // android::GraphicBufferAllocator::alloc PLT
#define ALLOCATOR_GET_INSTANCE        0x7002455eb8ull  // lazy Singleton<GraphicBufferAllocator> accessor
#define REQUEST_BUFFER                1u
#define DEQUEUE_BUFFER                3u
#define QUEUE_BUFFER                  7u
#define DEAD_OBJECT                   ((uint32_t)0xffffffe0u)

// GraphicBuffer field offsets used by GraphicBuffer::flatten.
#define GB_WIDTH_OFF                  0x48
#define GB_HEIGHT_OFF                 0x4c
#define GB_STRIDE_OFF                 0x50
#define GB_FORMAT_OFF                 0x54
#define GB_USAGE_OFF                  0x58
#define GB_HANDLE_OFF                 0x70

static struct {
    uint32_t width, height, format, usage;
    int have;
} g_buffer_request;

// Native handle from the last GraphicBuffer handed to the guest; the queue-time capture reads its mapping pointer.
static uint64_t g_slot_handle;

static uint64_t call_guest1(Cpu *c, uint64_t addr, uint64_t a0) {
    GuestFn fn = dispatch_lookup(addr);
    if (!fn) return (uint64_t)-1;
    c->x[0] = a0;
    c->x[30] = BINDER_TRANSACT_ADDR;
    fn(c);
    return c->x[0];
}

static uint64_t call_guest2(Cpu *c, uint64_t addr, uint64_t a0, uint64_t a1) {
    GuestFn fn = dispatch_lookup(addr);
    if (!fn) return (uint64_t)-1;
    c->x[0] = a0;
    c->x[1] = a1;
    c->x[30] = BINDER_TRANSACT_ADDR;
    fn(c);
    return c->x[0];
}

static uint64_t call_guest7(Cpu *c, uint64_t addr, uint64_t a0, uint64_t a1, uint64_t a2,
                            uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6) {
    GuestFn fn = dispatch_lookup(addr);
    if (!fn) return (uint64_t)-1;
    c->x[0] = a0;
    c->x[1] = a1;
    c->x[2] = a2;
    c->x[3] = a3;
    c->x[4] = a4;
    c->x[5] = a5;
    c->x[6] = a6;
    c->x[30] = BINDER_TRANSACT_ADDR;
    fn(c);
    return c->x[0];
}

static int write_reply_int(Cpu *c, uint64_t reply, int32_t value) {
    return (int32_t)call_guest2(c, PARCEL_WRITE_I32_ADDR, reply, (uint64_t)(int64_t)value);
}

static void read_dequeue_params(Cpu *c, uint64_t data) {
    uint64_t token_len = 0;  // Parcel::readString16Inplace writes a size_t (8 bytes)
    call_guest2(c, PARCEL_READ_STRING64_ADDR, data, (uint64_t)(uintptr_t)&token_len);
    uint32_t async = (uint32_t)call_guest2(c, PARCEL_READ_I32_ADDR, data, 0);
    uint32_t width = (uint32_t)call_guest2(c, PARCEL_READ_I32_ADDR, data, 0);
    uint32_t height = (uint32_t)call_guest2(c, PARCEL_READ_I32_ADDR, data, 0);
    uint32_t format = (uint32_t)call_guest2(c, PARCEL_READ_I32_ADDR, data, 0);
    uint32_t usage = (uint32_t)call_guest2(c, PARCEL_READ_I32_ADDR, data, 0);
    if (!async && width && height) {
        g_buffer_request.width = width;
        g_buffer_request.height = height;
        g_buffer_request.format = format;
        g_buffer_request.usage = usage;
        g_buffer_request.have = 1;
    }
}

static int write_reply_fence(Cpu *c, uint64_t reply) {
    uint64_t fence = call_guest2(c, HEAP_NEW_ADDR, 8, 0);
    if (!fence || fence == (uint64_t)-1) return -1;
    call_guest2(c, FENCE_CTOR_ADDR, fence, (uint64_t)-1);  // Fence::Fence(int) returns void
    uint64_t helper[2];
    memcpy(&helper[0], (const void *)(uintptr_t)FENCE_HELPER_VTABLE_GOT, 8);
    helper[0] += 0x10;
    helper[1] = fence;
    return (int32_t)call_guest2(c, PARCEL_WRITE_FLAT_ADDR, reply, (uint64_t)(uintptr_t)helper);
}

static int write_reply_graphic_buffer(Cpu *c, uint64_t reply) {
    uint64_t buffer = call_guest2(c, HEAP_NEW_ADDR, 0xe0, 0);
    if (!buffer || buffer == (uint64_t)-1) return -1;
    call_guest2(c, GRAPHIC_BUFFER_CTOR_ADDR, buffer, 0);  // GraphicBuffer::GraphicBuffer() returns void
    if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] GB obj=%llx mapper=%llx sLock=%llx\n",
        (unsigned long long)buffer,
        (unsigned long long)*(volatile uint64_t *)(uintptr_t)(buffer + 0xc0),
        (unsigned long long)*(volatile uint64_t *)(uintptr_t)0x7002564d70ull);

    uint32_t width = g_buffer_request.have ? g_buffer_request.width : 1280;
    uint32_t height = g_buffer_request.have ? g_buffer_request.height : 720;
    uint32_t format = g_buffer_request.have ? g_buffer_request.format : 1;
    uint32_t usage = g_buffer_request.have ? g_buffer_request.usage : 0;
    // The default constructor has no native handle. Set the ANativeWindowBuffer fields that flatten serializes;
    // unflatten in the guest installs them into its own GraphicBuffer object.
    *(volatile uint32_t *)(uintptr_t)(buffer + GB_WIDTH_OFF) = width;
    *(volatile uint32_t *)(uintptr_t)(buffer + GB_HEIGHT_OFF) = height;
    *(volatile uint32_t *)(uintptr_t)(buffer + GB_STRIDE_OFF) = width;
    *(volatile uint32_t *)(uintptr_t)(buffer + GB_FORMAT_OFF) = format;
    *(volatile uint32_t *)(uintptr_t)(buffer + GB_USAGE_OFF) = usage;

    // GraphicBuffer::flatten() serializes the native handle stored at +0x70. The NV handle has 0x51 ints and a
    // GPU mapping pointer at data[79] (+0x148); a hand-built 10-int handle leaves allocator metadata there and
    // nvgr_inc_write_count faults. Ask the guest allocator for the handle so its layout is complete.
    uint64_t allocator = call_guest1(c, ALLOCATOR_GET_INSTANCE, 0);
    if (!allocator || allocator == (uint64_t)-1) return -1;
    uint64_t handle = 0;
    int32_t fence_fd = -1;
    // C++ member ABI: x0 is `this`, then width, height, format, usage, handle out, fence out.
    uint64_t alloc_status = call_guest7(c, ALLOCATOR_ALLOC_ADDR, allocator, width, height, format, usage,
                                        (uint64_t)(uintptr_t)&handle, (uint64_t)(uintptr_t)&fence_fd);
    if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] allocator=%llx alloc(%ux%u fmt=%u usage=%u) -> %llx handle=%llx\n",
        (unsigned long long)allocator, width, height, format, usage,
        (unsigned long long)alloc_status, (unsigned long long)handle);
    if ((uint32_t)alloc_status != 0 || !handle || handle == (uint64_t)-1) return -1;
    *(volatile uint64_t *)(uintptr_t)(buffer + GB_HANDLE_OFF) = handle;
    g_slot_handle = handle;

    uint64_t helper[2];
    memcpy(&helper[0], (const void *)(uintptr_t)GRAPHIC_BUFFER_VTABLE_GOT, 8);
    helper[0] += 0x10;
    helper[1] = buffer;
    int32_t flat_err = (int32_t)call_guest2(c, PARCEL_WRITE_FLAT_ADDR, reply, (uint64_t)(uintptr_t)helper);
    if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] GB write flat err=%d handle=%llx\n", flat_err,
        (unsigned long long)handle);
    return flat_err;
}

static uint64_t slot_pixel_addr(void) {
    if (!g_slot_handle) return 0;
    uint32_t lo = *(const volatile uint32_t *)(uintptr_t)(g_slot_handle + 0x148);
    uint32_t hi = *(const volatile uint32_t *)(uintptr_t)(g_slot_handle + 0x14c);
    return (uint64_t)lo | ((uint64_t)hi << 32);
}

static void ensure_frame_dir(const char *path) {
    char buf[512];
    size_t n = 0;
    for (const char *p = path; *p && n + 1 < sizeof buf; p++) {
        if (*p == '/' && n) {
            buf[n] = '\0';
            mkdir(buf, 0755);
        }
        buf[n++] = *p;
    }
    buf[n] = '\0';
    if (n) mkdir(buf, 0755);
}

static void publish_queued_frame(void) {
    static int present_reached;
    static unsigned captured;
    uint64_t pixels = slot_pixel_addr();
    if (!pixels || pixels < GUEST_LO || pixels >= GUEST_HI) return;
    const uint8_t *p = (const uint8_t *)(uintptr_t)pixels;
    uint32_t w = g_buffer_request.have ? g_buffer_request.width : 1280;
    uint32_t h = g_buffer_request.have ? g_buffer_request.height : 720;
    if (!w || !h || (uint64_t)w * h > (GUEST_HI - pixels) / 4u) return;

    // A clear-colour buffer is not a game frame. Require at least two distinct sampled bytes before publishing.
    uint8_t min = 0xff, max = 0;
    for (uint64_t i = 0; i < (uint64_t)w * h * 4u; i += 64u) {
        if (p[i] < min) min = p[i];
        if (p[i] > max) max = p[i];
    }
    if (min == max) return;
    if (!present_reached) {
        trace_milestone("first_present");
        present_reached = 1;
    }

    const char *count_env = getenv("PAPERCUT_FRAME_COUNT");
    unsigned limit = count_env && *count_env ? (unsigned)strtoul(count_env, NULL, 0) : 1u;
    if (captured >= limit) return;
    const char *dir = getenv("PAPERCUT_FRAME_DIR");
    if (!dir || !*dir) dir = getenv("PAPERCUT_PROBE") ? "out/frames" : NULL;
    if (!dir) return;
    ensure_frame_dir(dir);
    char path[600];
    snprintf(path, sizeof path, "%s/frame_%u.png", dir, ++captured);
    if (real_frame_write_png(path, p, w, h)) LOG("[frame] captured guest frame %s\n", path);
    else LOG("[frame] failed to capture guest frame %s\n", path);
}

void hle_binder_transact(Cpu *c) {
    Cpu saved = *c;
    uint32_t code = (uint32_t)c->x[1];
    uint64_t data = c->x[2];
    uint64_t reply = c->x[3];
    if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] transact code=%u lr=%llx data=%llx reply=%llx\n", code,
        (unsigned long long)c->x[30], (unsigned long long)data, (unsigned long long)reply);

    int err = -1;
    if (code == DEQUEUE_BUFFER) {
        read_dequeue_params(c, data);
        err = write_reply_int(c, reply, 0);                 // slot
        if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] dequeue stage slot err=%d\n", err);
        if (!err) err = write_reply_int(c, reply, 1);       // hasFence
        if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] dequeue stage fenceflag err=%d\n", err);
        if (!err) err = write_reply_fence(c, reply);
        if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] dequeue stage fence err=%d\n", err);
        if (!err) err = write_reply_int(c, reply, 0);       // status (NO_ERROR)
        if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] dequeue stage status err=%d\n", err);
    } else if (code == QUEUE_BUFFER) {  // IGraphicBufferProducer::QUEUE_BUFFER
        publish_queued_frame();
    } else if (code == REQUEST_BUFFER) {
        err = write_reply_int(c, reply, 1);                 // hasGraphicBuffer
        if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] request stage hasGB err=%d\n", err);
        if (!err) err = write_reply_graphic_buffer(c, reply);
        if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] request stage gb err=%d\n", err);
        if (!err) err = write_reply_int(c, reply, 0);       // status (NO_ERROR)
        if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] request stage status err=%d\n", err);
    }

    // Parcel uses one cursor for writes and reads. BpBinder::transact receives a driver-filled reply whose cursor is
    // already at zero, so rewind after constructing ours or the guest reads past the fields we just wrote.
    if (!err) call_guest2(c, PARCEL_SET_POS_ADDR, reply, 0);

    if (getenv("PAPERCUT_BINDER_TRACE")) LOG("[binder] exit code=%u err=%d\n", code, err);
    *c = saved;
    c->x[0] = err ? (uint64_t)DEAD_OBJECT : 0;
}

void binder_hle_init(void) {
    dispatch_override(BINDER_TRANSACT_ADDR, hle_binder_transact);
}
