#include "tests/harness/pc_test.h"
#include "runtime/ipc.h"
#include "runtime/platform.h"
#include "runtime/rt.h"
#include "runtime/services/audio.h"
#include "runtime/compat/perfmon.h"

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

extern void audout_impl(Service *s, IpcReq *req, IpcResp *resp);

// ---- Kernel / platform stubs ----
static KObject g_dummy_event = {.type = KOBJ_EVENT};
static uint64_t g_mock_now_ns = 1000000000ull;
static bool g_vtime_on = false;
static uint64_t g_vtime_ns = 2000000000ull;
KMutex g_klock = KMUTEX_INIT;

KEvent *kernel_create_event_pair(uint32_t *w, uint32_t *r) {
    *w = 0x101;
    *r = 0x102;
    return &g_dummy_event;
}
void klock(void) {}
void kmutex_unlock(KMutex *m) { (void)m; }
void kernel_signal(KObject *o) { o->signaled = true; }
uint64_t plat_now_ns(void) { return g_mock_now_ns; }
bool kernel_virtual_time_enabled(void) { return g_vtime_on; }
static int g_off_cores_calls;
void kernel_thread_off_cores(void) { g_off_cores_calls++; }
uint64_t kernel_virtual_now_ns(void) { return g_vtime_ns; }

Service *service_new(const char *name, ServiceHandler handler, void *state) {
    Service *s = calloc(1, sizeof *s);
    PC_ASSERT(s != NULL, "calloc Service");
    s->name = name;
    s->handler = handler;
    s->state = state;
    return s;
}

void ipc_return_object(IpcResp *resp, Service *s) {
    PC_ASSERT(resp->nobjects < 8, "resp->objects capacity");
    resp->objects[resp->nobjects++] = s;
}

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t rd64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static float rdf32(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

static uint8_t *alloc_guest_buf(size_t size) {
    for (uint64_t addr = 0x7050000000ull; addr < 0x7300000000ull; addr += 0x10000000ull) {
        void *p = mmap((void *)(uintptr_t)addr, size, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (p != MAP_FAILED) return (uint8_t *)p;
    }
    return NULL;
}

static Service *open_audio_out(uint8_t *gw, uint32_t rate, uint16_t ch, IpcResp *out_resp) {
    Service svc = {.name = "audout:u", .handler = audout_impl};
    uint8_t *in_name = gw + 0x100;
    uint8_t *out_name = gw + 0x300;
    memset(in_name, 0, 0x100);
    memset(out_name, 0xA5, 0x100);
    uint8_t args[16] = {0};
    memcpy(args, &rate, 4);
    memcpy(args + 4, &ch, 2);
    IpcBuf a = {.addr = (uint64_t)(uintptr_t)in_name, .size = 0x100};
    IpcBuf b = {.addr = (uint64_t)(uintptr_t)out_name, .size = 0x100};
    IpcReq req = {.cmd = 1, .data = args, .data_size = sizeof(args), .a = {a}, .b = {b}, .na = 1, .nb = 1};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);
    if (out_resp) *out_resp = resp;
    return resp.nobjects > 0 ? resp.objects[0] : NULL;
}

static void close_audio_out(Service *audio_out) {
    if (!audio_out) return;
    if (audio_out->on_close) audio_out->on_close(audio_out);
    free(audio_out);
}

static uint32_t append_audio_buf(Service *audio_out, uint32_t cmd, uint64_t tag,
                                 uint64_t *guest_desc, uint8_t *guest_pcm, uint64_t pcm_bytes) {
    guest_desc[0] = 0;
    guest_desc[1] = (uint64_t)(uintptr_t)guest_pcm;
    guest_desc[2] = pcm_bytes + 64;
    guest_desc[3] = pcm_bytes;
    guest_desc[4] = 64;
    uint8_t args[8];
    memcpy(args, &tag, 8);
    IpcBuf a = {.addr = (uint64_t)(uintptr_t)guest_desc, .size = 0x28};
    IpcReq req = {.cmd = cmd, .data = args, .data_size = sizeof(args), .a = {a}, .na = 1};
    IpcResp resp = {0};
    audio_out->handler(audio_out, &req, &resp);
    return resp.result;
}

// ---- Audio tests ----

PC_TEST_FORK(gfx_audio, audio_list_and_open_rates_channels) {
    uint8_t *gw = alloc_guest_buf(0x10000);
    PC_ASSERT(gw != NULL, "mmap guest window");

    Service svc = {.name = "audout:u", .handler = audout_impl};
    uint8_t *names = gw;
    memset(names, 0xA5, 0x200);
    IpcBuf b = {.addr = (uint64_t)(uintptr_t)names, .size = 0x200};
    // Both cmd 0 (ListAudioOuts) and cmd 2 (ListAudioOutsAuto)
    for (uint32_t c = 0; c <= 2; c += 2) {
        memset(names, 0xA5, 0x200);
        IpcReq req = {.cmd = c, .b = {b}, .nb = 1};
        IpcResp resp = {0};
        svc.handler(&svc, &req, &resp);
        PC_EQ_U64(resp.result, 0, "ListAudioOuts result");
        PC_EQ_U64(rd32(resp.data), 1, "ListAudioOuts count == 1");
        PC_EQ_STR((const char *)names, "DeviceOut", "ListAudioOuts name");
        PC_EQ_INT(names[0x100], 0xA5, "only 1 slot written");
    }

    static const struct { uint32_t in_r; uint16_t in_c; uint32_t exp_r, exp_c; } cases[] = {
        {0, 0, 48000, 2},
        {44100, 1, 44100, 1},
        {48000, 2, 48000, 2},
        {96000, 6, 96000, 6},
        {48000, 3, 48000, 2},  // invalid channel count defaults to 2
        {32000, 99, 32000, 2},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        IpcResp resp = {0};
        Service *ao = open_audio_out(gw, cases[i].in_r, cases[i].in_c, &resp);
        PC_ASSERT(ao != NULL, "OpenAudioOut returns IAudioOut");
        PC_EQ_U64(resp.result, 0, "OpenAudioOut result");
        PC_EQ_U64(rd32(resp.data + 0), cases[i].exp_r, "sample rate");
        PC_EQ_U64(rd32(resp.data + 4), cases[i].exp_c, "channel count");
        PC_EQ_U64(rd32(resp.data + 8), 2, "PcmFormat_Int16");
        PC_EQ_U64(rd32(resp.data + 12), 1, "AudioOutState_Stopped");
        PC_EQ_STR((const char *)(gw + 0x300), "DeviceOut", "output device name");
        close_audio_out(ao);
    }
    munmap(gw, 0x10000);
}

// The game's mixer thread needs up to 27 ms for a block of sound: on the core it shares with the game's other threads
// it held up every fourth frame. In virtual time threads keep taking turns, so that runs repeat exactly.
static int off_cores_calls_after_append(bool virtual_time) {
    uint8_t *gw = alloc_guest_buf(0x10000);
    PC_ASSERT(gw != NULL, "guest window");
    Service *out = open_audio_out(gw, 48000, 2, NULL);
    PC_ASSERT(out != NULL, "audio out");
    g_vtime_on = virtual_time;
    g_off_cores_calls = 0;
    PC_EQ_U64(append_audio_buf(out, 3, 0x1234, (uint64_t *)(gw + 0x1000), gw + 0x2000, 0x400), 0, "append");
    g_vtime_on = false;
    close_audio_out(out);
    return g_off_cores_calls;
}
PC_TEST_FORK(gfx_audio, thread_feeding_audio_out_runs_beside_the_cores) {
    PC_ASSERT(off_cores_calls_after_append(false) > 0, "off the cores");
}
PC_TEST_FORK(gfx_audio, thread_feeding_audio_out_keeps_its_core_in_virtual_time) {
    PC_EQ_U64((uint64_t)off_cores_calls_after_append(true), 0, "off the cores");
}

PC_TEST_FORK(gfx_audio, audio_state_buffers_pump_volume_device) {
    uint8_t *gw = alloc_guest_buf(0x20000);
    PC_ASSERT(gw != NULL, "mmap guest window");
    g_vtime_on = true;
    g_vtime_ns = 5000000000ull;
    g_dummy_event.signaled = false;

    IpcResp resp = {0};
    Service *ao = open_audio_out(gw, 48000, 2, &resp);
    PC_ASSERT(ao != NULL, "open audio out");

    // GetAudioOutState -> Stopped (1), StartAudioOut -> Started (0), Stop -> Stopped (1), Start -> Started (0)
    IpcReq req = {.cmd = 0};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd32(resp.data), 1, "initially stopped");

    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(resp.result, 0, "StartAudioOut");

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd32(resp.data), 0, "state started");

    req = (IpcReq){.cmd = 2};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd32(resp.data), 1, "state stopped");

    req = (IpcReq){.cmd = 1};
    ao->handler(ao, &req, &resp);  // restart for playback

    // RegisterBufferEvent (cmd 4)
    req = (IpcReq){.cmd = 4};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(resp.result, 0, "RegisterBufferEvent");
    PC_EQ_INT(resp.ncopy, 1, "copy handle count");
    PC_ASSERT(resp.copy_handles[0] != 0, "non-zero event handle");
    PC_ASSERT(!g_dummy_event.signaled, "event not signaled on register");

    // AppendAudioOutBuffer (cmd 3) & AppendAudioOutBufferAuto (cmd 7)
    uint64_t *desc1 = (uint64_t *)(gw + 0x1000);
    uint64_t *desc2 = (uint64_t *)(gw + 0x1100);
    uint8_t *pcm = gw + 0x2000;
    uint64_t tag1 = 0x7240001000ull, tag2 = 0x7240002000ull;
    PC_EQ_U64(append_audio_buf(ao, 3, tag1, desc1, pcm, 1920), 0, "AppendAudioOutBuffer");
    PC_EQ_U64(append_audio_buf(ao, 7, tag2, desc2, pcm + 2048, 3840), 0, "AppendAudioOutBufferAuto");

    // ContainsAudioOutBuffer (cmd 6) & GetAudioOutBufferCount (cmd 9)
    uint8_t tag_arg[8];
    memcpy(tag_arg, &tag1, 8);
    req = (IpcReq){.cmd = 6, .data = tag_arg, .data_size = 8};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_INT(resp.data[0], 1, "ContainsAudioOutBuffer(tag1) == 1");

    uint64_t missing_tag = 0xDEADBEEFull;
    memcpy(tag_arg, &missing_tag, 8);
    req = (IpcReq){.cmd = 6, .data = tag_arg, .data_size = 8};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_INT(resp.data[0], 0, "ContainsAudioOutBuffer(missing) == 0");

    req = (IpcReq){.cmd = 9};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd32(resp.data), 2, "GetAudioOutBufferCount == 2");

    // Before deadline: pump does not release
    audout_pump();
    PC_ASSERT(!g_dummy_event.signaled, "event quiet before deadline");

    // Advance virtual time >= 10ms -> pump releases both buffers, increments played_samples (480 + 960 = 1440)
    g_vtime_ns += 10000000ull;
    audout_pump();
    PC_ASSERT(g_dummy_event.signaled, "event signaled after deadline");

    req = (IpcReq){.cmd = 9};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd32(resp.data), 0, "queued count == 0 after pump");

    req = (IpcReq){.cmd = 10};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd64(resp.data), 480 + 960, "played_samples == 1440");

    // GetReleasedAudioOutBuffer (cmd 5) & GetReleasedAudioOutBufferAuto (cmd 8)
    uint64_t *rel_out = (uint64_t *)(gw + 0x4000);
    IpcBuf rel_buf = {.addr = (uint64_t)(uintptr_t)rel_out, .size = 8};  // room for 1 tag
    req = (IpcReq){.cmd = 5, .b = {rel_buf}, .nb = 1};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd32(resp.data), 1, "GetReleasedAudioOutBuffer returns 1 tag");
    PC_EQ_HEX(rel_out[0], tag1, "first released tag");

    req = (IpcReq){.cmd = 8, .b = {rel_buf}, .nb = 1};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd32(resp.data), 1, "GetReleasedAudioOutBufferAuto returns 2nd tag");
    PC_EQ_HEX(rel_out[0], tag2, "second released tag");

    memcpy(tag_arg, &tag1, 8);
    req = (IpcReq){.cmd = 6, .data = tag_arg, .data_size = 8};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_INT(resp.data[0], 0, "ContainsAudioOutBuffer(tag1) == 0 after release drained");

    // SetAudioOutVolume / GetAudioOutVolume
    float vol = 0.25f;
    uint8_t varg[4];
    memcpy(varg, &vol, 4);
    req = (IpcReq){.cmd = 12, .data = varg, .data_size = 4};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(resp.result, 0, "SetAudioOutVolume");

    req = (IpcReq){.cmd = 13};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_NEAR_F(rdf32(resp.data), 0.25, 1e-6, "GetAudioOutVolume == 0.25");

    // ResetAudioOutPlayedSampleCount (cmd 14)
    req = (IpcReq){.cmd = 14};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(resp.result, 0, "ResetAudioOutPlayedSampleCount");
    req = (IpcReq){.cmd = 10};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd64(resp.data), 0, "played_samples == 0 after reset");

    // Global audio_volume_set/get clamping [0.0, 2.0]
    audio_volume_set(-1.5f);
    PC_NEAR_F(audio_volume_get(), 0.0, 1e-6, "volume clamps below 0.0");
    audio_volume_set(0.8f);
    PC_NEAR_F(audio_volume_get(), 0.8, 1e-6, "volume stores 0.8");
    audio_volume_set(5.5f);
    PC_NEAR_F(audio_volume_get(), 2.0, 1e-6, "volume clamps above 2.0");

    // audio_device_set/get/list
    char dev_names[4][128];
    int ndev = audio_devices_list(dev_names, 4);
    PC_ASSERT(ndev >= 1, "audio_devices_list >= 1");
    PC_EQ_STR(dev_names[0], "System Default", "first device System Default");
    audio_device_set("USB DAC");
    PC_EQ_STR(audio_device_get(), "USB DAC", "audio_device_set stores custom name");
    audio_device_set("");
    PC_EQ_STR(audio_device_get(), "System Default", "empty resets to System Default");

    close_audio_out(ao);
    munmap(gw, 0x20000);
}

// ---- Audio bug probes (PC_XFAIL) ----

PC_TEST_FORK(gfx_audio, audout_pump_while_stopped) {
    uint8_t *gw = alloc_guest_buf(0x10000);
    PC_ASSERT(gw != NULL, "mmap guest window");
    g_vtime_on = true;
    g_vtime_ns = 1000000000ull;

    Service *ao = open_audio_out(gw, 48000, 2, NULL);
    PC_ASSERT(ao != NULL, "open audio out");
    // State is STOPPED (StartAudioOut never called)
    PC_EQ_U64(append_audio_buf(ao, 3, 0x7240003000ull, (uint64_t *)(gw + 0x1000), gw + 0x2000, 1920), 0, "append");

    g_vtime_ns += 50000000ull;  // +50ms
    audout_pump();

    IpcReq req = {.cmd = 10};  // GetAudioOutPlayedSampleCount
    IpcResp resp = {0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd64(resp.data), 0, "stopped audio out must not advance played_samples");
}

PC_TEST_FORK(gfx_audio, append_buffer_overflow_silent_drop) {
    uint8_t *gw = alloc_guest_buf(0x10000);
    PC_ASSERT(gw != NULL, "mmap guest window");
    g_vtime_on = true;
    g_vtime_ns = 1000000000ull;

    Service *ao = open_audio_out(gw, 48000, 2, NULL);
    for (uint64_t i = 0; i < 64; i++) {
        uint32_t res = append_audio_buf(ao, 3, 0x7240010000ull + i * 0x100, (uint64_t *)(gw + 0x1000), gw + 0x2000, 1920);
        PC_EQ_U64(res, 0, "first 64 buffers succeed");
    }
    uint64_t tag65 = 0x7240099999ull;
    uint32_t res65 = append_audio_buf(ao, 3, tag65, (uint64_t *)(gw + 0x1000), gw + 0x2000, 1920);
    uint8_t targ[8];
    memcpy(targ, &tag65, 8);
    IpcReq req = {.cmd = 6, .data = targ, .data_size = 8};
    IpcResp resp = {0};
    ao->handler(ao, &req, &resp);
    PC_ASSERT(res65 != 0 || resp.data[0] == 1,
              "buffer #65 must either return an error or be queued, not silently dropped with result=0");
}

PC_TEST_FORK(gfx_audio, flush_discards_without_release_and_empty_true) {
    uint8_t *gw = alloc_guest_buf(0x10000);
    PC_ASSERT(gw != NULL, "mmap guest window");
    g_vtime_on = true;
    g_vtime_ns = 1000000000ull;

    Service *ao = open_audio_out(gw, 48000, 2, NULL);
    IpcReq req = {.cmd = 11};  // FlushAudioOutBuffers on empty queue
    IpcResp resp = {0};
    ao->handler(ao, &req, &resp);
    PC_EQ_INT(resp.data[0], 0, "flush on empty queue must return false (0)");

    append_audio_buf(ao, 3, 0x7240004000ull, (uint64_t *)(gw + 0x1000), gw + 0x2000, 1920);
    req = (IpcReq){.cmd = 11};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    uint64_t *rel_out = (uint64_t *)(gw + 0x4000);
    IpcBuf rel_buf = {.addr = (uint64_t)(uintptr_t)rel_out, .size = 64};
    req = (IpcReq){.cmd = 5, .b = {rel_buf}, .nb = 1};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(rd32(resp.data), 1, "flushed buffer tag must be returned by GetReleasedAudioOutBuffer");
}

PC_TEST_FORK(gfx_audio, open_over_8_leaks_on_close) {
    uint8_t *gw = alloc_guest_buf(0x10000);
    PC_ASSERT(gw != NULL, "mmap guest window");
    Service *outs[9];
    for (int i = 0; i < 9; i++) {
        outs[i] = open_audio_out(gw, 48000, 2, NULL);
        PC_ASSERT(outs[i] != NULL, "open audio out i");
    }
    outs[8]->on_close(outs[8]);
    PC_ASSERT(outs[8]->state == NULL, "9th IAudioOut must be freed and cleared on close");
}

PC_TEST_FORK(gfx_audio, set_volume_accepts_negative_and_nan) {
    uint8_t *gw = alloc_guest_buf(0x10000);
    PC_ASSERT(gw != NULL, "mmap guest window");
    Service *ao = open_audio_out(gw, 48000, 2, NULL);

    float neg = -5.0f;
    uint8_t varg[4];
    memcpy(varg, &neg, 4);
    IpcReq req = {.cmd = 12, .data = varg, .data_size = 4};
    IpcResp resp = {0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(resp.result, 0, "negative volume clamped");

    req = (IpcReq){.cmd = 13};
    IpcResp gresp = {0};
    ao->handler(ao, &req, &gresp);
    PC_NEAR_F(rdf32(gresp.data), 0.0f, 1e-6, "negative volume clamps to 0.0");

    float over = 5.0f;
    memcpy(varg, &over, 4);
    req = (IpcReq){.cmd = 12, .data = varg, .data_size = 4};
    resp = (IpcResp){0};
    ao->handler(ao, &req, &resp);
    PC_EQ_U64(resp.result, 0, "over-max volume clamped");
    req = (IpcReq){.cmd = 13};
    gresp = (IpcResp){0};
    ao->handler(ao, &req, &gresp);
    PC_NEAR_F(rdf32(gresp.data), 2.0f, 1e-6, "over-max volume clamps to 2.0");

    // NaN, +Inf, -Inf must be rejected with non-zero result and preserve 2.0f
    float bad_vols[3] = {NAN, INFINITY, -INFINITY};
    for (int i = 0; i < 3; i++) {
        memcpy(varg, &bad_vols[i], 4);
        req = (IpcReq){.cmd = 12, .data = varg, .data_size = 4};
        resp = (IpcResp){0};
        ao->handler(ao, &req, &resp);
        PC_ASSERT(resp.result != 0, "NaN/Inf volume must return non-zero error");
        req = (IpcReq){.cmd = 13};
        gresp = (IpcResp){0};
        ao->handler(ao, &req, &gresp);
        PC_NEAR_F(rdf32(gresp.data), 2.0f, 1e-6, "rejected volume preserves previous");
    }
    close_audio_out(ao);
    munmap(gw, 0x10000);
}

PC_TEST_FORK(gfx_audio, audio_multi_output_lifecycle) {
    uint8_t *gw = alloc_guest_buf(0x20000);
    PC_ASSERT(gw != NULL, "mmap guest window");
    g_vtime_on = true;
    g_vtime_ns = 3000000000ull;

    Service *ao1 = open_audio_out(gw, 48000, 2, NULL);
    Service *ao2 = open_audio_out(gw, 44100, 1, NULL);
    PC_ASSERT(ao1 != NULL && ao2 != NULL, "open two audio outs");

    // Start ao1, leave ao2 stopped
    IpcReq req = {.cmd = 1};
    IpcResp resp = {0};
    ao1->handler(ao1, &req, &resp);
    PC_EQ_U64(resp.result, 0, "start ao1");

    uint64_t tag1 = 0x7240010000ull, tag2 = 0x7240020000ull;
    PC_EQ_U64(append_audio_buf(ao1, 3, tag1, (uint64_t *)(gw + 0x1000), gw + 0x2000, 1920), 0, "append ao1");
    PC_EQ_U64(append_audio_buf(ao2, 3, tag2, (uint64_t *)(gw + 0x1100), gw + 0x4000, 1764), 0, "append ao2");

    g_vtime_ns += 50000000ull;  // +50ms
    audout_pump();

    req = (IpcReq){.cmd = 10};
    resp = (IpcResp){0};
    ao1->handler(ao1, &req, &resp);
    PC_EQ_U64(rd64(resp.data), 480, "ao1 played 480 samples");

    resp = (IpcResp){0};
    ao2->handler(ao2, &req, &resp);
    PC_EQ_U64(rd64(resp.data), 0, "ao2 (stopped) played 0 samples");

    // Flush ao2 while ao1 is still active
    req = (IpcReq){.cmd = 11};
    resp = (IpcResp){0};
    ao2->handler(ao2, &req, &resp);
    PC_EQ_INT(resp.data[0], 1, "flush ao2 returns true");

    uint64_t *rel_out = (uint64_t *)(gw + 0x6000);
    IpcBuf rel_buf = {.addr = (uint64_t)(uintptr_t)rel_out, .size = 16};
    req = (IpcReq){.cmd = 5, .b = {rel_buf}, .nb = 1};
    resp = (IpcResp){0};
    ao2->handler(ao2, &req, &resp);
    PC_EQ_U64(rd32(resp.data), 1, "ao2 released 1 flushed tag");
    PC_EQ_HEX(rel_out[0], tag2, "ao2 released tag2");

    close_audio_out(ao1);
    close_audio_out(ao2);
    munmap(gw, 0x20000);
}

PC_TEST_FORK(gfx_audio, unknown_audio_ipc_cmd_returns_zero) {
    uint8_t *gw = alloc_guest_buf(0x10000);
    PC_ASSERT(gw != NULL, "mmap guest window");
    Service svc = {.name = "audout:u", .handler = audout_impl};
    IpcReq req = {.cmd = 0x9999};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);
    PC_ASSERT(resp.result != 0, "unknown audout:u command must return non-zero IPC error");
}

// ---- perfmon.c tests ----

PC_TEST(gfx_audio, perfmon_zero_avg_percentiles_minmax_reset) {
    perfmon_reset();
    PerfStats ps;
    perfmon_snapshot(&ps);
    PC_NEAR_F(ps.fps, 0.0f, 1e-6, "zero-frame fps == 0");
    PC_NEAR_F(ps.frame_ms_avg, 0.0f, 1e-6, "zero-frame avg == 0");
    PC_NEAR_F(ps.frame_ms_max, 0.0f, 1e-6, "zero-frame max == 0");
    PC_NEAR_F(ps.fps_1pct_low, 0.0f, 1e-6, "zero-frame 1% low == 0");
    PC_NEAR_F(ps.fps_01pct_low, 0.0f, 1e-6, "zero-frame 0.1% low == 0");

    // Record 199 frames at 10.0ms and 1 spike at 100.0ms (total 200 samples <= PERF_HISTORY=240)
    // Plus invalid outliers (0.0f, -5.0f, 2500.0f, NAN) which must be ignored
    perfmon_record_dt_ms(0.0f);
    perfmon_record_dt_ms(-5.0f);
    perfmon_record_dt_ms(2500.0f);
    perfmon_record_dt_ms(NAN);
    for (int i = 0; i < 199; i++) perfmon_record_dt_ms(10.0f);
    perfmon_record_dt_ms(100.0f);

    perfmon_snapshot(&ps);
    // avg = (199*10 + 100) / 200 = 2090 / 200 = 10.45ms -> fps = 95.69378
    PC_NEAR_F(ps.frame_ms_avg, 10.45f, 1e-3, "avg frametime");
    PC_NEAR_F(ps.fps, 1000.0f / 10.45f, 0.05, "avg fps");
    PC_NEAR_F(ps.frame_ms_max, 100.0f, 1e-3, "max frametime");
    // 1% low: n1 = 200/100 = 2 slowest (100.0, 10.0) -> avg 55.0ms -> 18.1818 fps
    PC_NEAR_F(ps.fps_1pct_low, 1000.0f / 55.0f, 0.05, "1% low fps");
    // 0.1% low: n01 = max(200/1000, 1) = 1 slowest (100.0) -> 10.0 fps
    PC_NEAR_F(ps.fps_01pct_low, 10.0f, 0.05, "0.1% low fps");

    // Verify perfmon_frame() via plat_now_ns()
    perfmon_reset();
    perfmon_snapshot(&ps);
    PC_NEAR_F(ps.fps, 0.0f, 1e-6, "perfmon_reset clears back to zero");

    g_mock_now_ns = 1000000000ull;
    perfmon_frame();  // sets s_last_frame_ns
    g_mock_now_ns += 20000000ull;  // +20 ms
    perfmon_frame();
    g_mock_now_ns += 40000000ull;  // +40 ms
    perfmon_frame();
    perfmon_snapshot(&ps);
    PC_NEAR_F(ps.frame_ms_avg, 30.0f, 0.01, "perfmon_frame avg (20, 40) -> 30ms");
    PC_NEAR_F(ps.frame_ms_max, 40.0f, 0.01, "perfmon_frame max 40ms");

    // Ring wraparound (> PERF_HISTORY=240): oldest outlier evicted
    perfmon_reset();
    perfmon_record_dt_ms(200.0f);
    for (int i = 0; i < PERF_HISTORY; i++) perfmon_record_dt_ms(12.5f);
    perfmon_snapshot(&ps);
    PC_NEAR_F(ps.frame_ms_max, 12.5f, 0.01, "ring wraparound evicts old 200ms outlier");
    PC_NEAR_F(ps.frame_ms_avg, 12.5f, 0.01, "ring wraparound avg == 12.5ms");
    PC_NEAR_F(ps.fps, 80.0f, 0.05, "ring wraparound fps == 80");
    perfmon_reset();
}

static void *perfmon_writer_fn(void *arg) {
    int id = *(const int *)arg;
    for (int i = 0; i < 400; i++) {
        perfmon_record_dt_ms(10.0f + (float)((i + id) % 10));
        if ((i & 31) == 0) perfmon_set_gpu_hint(id ? "GPU-B" : "GPU-A");
    }
    return NULL;
}

static void *perfmon_reader_fn(void *arg) {
    (void)arg;
    for (int i = 0; i < 400; i++) {
        PerfStats ps;
        perfmon_snapshot(&ps);
        if (ps.fps > 0.0f) {
            PC_ASSERT(isfinite(ps.fps) && isfinite(ps.frame_ms_avg) && isfinite(ps.frame_ms_max),
                      "concurrent snapshot stats finite");
            PC_ASSERT(ps.frame_ms_max >= ps.frame_ms_avg, "max >= avg under concurrency");
        }
    }
    return NULL;
}

PC_TEST(gfx_audio, perfmon_multithread_safety) {
    perfmon_reset();
    perfmon_record_dt_ms(16.0f);
    pthread_t th[4];
    int ids[2] = {0, 1};
    PC_EQ_INT(pthread_create(&th[0], NULL, perfmon_writer_fn, &ids[0]), 0, "spawn writer 0");
    PC_EQ_INT(pthread_create(&th[1], NULL, perfmon_writer_fn, &ids[1]), 0, "spawn writer 1");
    PC_EQ_INT(pthread_create(&th[2], NULL, perfmon_reader_fn, NULL), 0, "spawn reader 0");
    PC_EQ_INT(pthread_create(&th[3], NULL, perfmon_reader_fn, NULL), 0, "spawn reader 1");
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);

    PerfStats ps;
    perfmon_snapshot(&ps);
    PC_ASSERT(ps.fps > 0.0f && ps.frame_ms_max >= 10.0f && ps.frame_ms_max <= 19.0f,
              "post-concurrency snapshot valid");
    perfmon_reset();
}

PC_TEST(gfx_audio, perfmon_stall_injection_and_ring_order) {
    perfmon_reset();
    g_mock_now_ns = 1000000000ull;
    perfmon_frame();
    g_mock_now_ns += 16000000ull;  // +16ms
    perfmon_frame();

    // Advance >500ms without calling perfmon_frame() -> live ongoing stall injection
    g_mock_now_ns += 700000000ull;  // +700ms
    PerfStats ps;
    perfmon_snapshot(&ps);
    PC_ASSERT(ps.frame_ms_max >= 699.0f && ps.frame_ms_max <= 701.0f, "stall >500ms reflected in frame_ms_max");
    PC_ASSERT(ps.fps > 0.0f && ps.fps < 3.0f, "stall >500ms drops fps");

    // Ring buffer wrap-around ordering: ps.frame_ms[] is oldest first
    perfmon_reset();
    for (int i = 0; i < PERF_HISTORY + 10; i++) {
        perfmon_record_dt_ms(10.0f + (float)i * 0.1f);
    }
    perfmon_snapshot(&ps);
    PC_NEAR_F(ps.frame_ms[0], 11.0f, 1e-3, "oldest sample after 10 wrap-arounds");
    PC_NEAR_F(ps.frame_ms[PERF_HISTORY - 1], 10.0f + (float)(PERF_HISTORY + 9) * 0.1f, 1e-3,
              "newest sample at end of frame_ms[]");
    perfmon_reset();
}

PC_MAIN()
