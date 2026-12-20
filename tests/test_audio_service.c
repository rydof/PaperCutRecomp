#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/ipc.h"
#include "runtime/platform.h"
#include "runtime/services/audio.h"

extern void audout_impl(Service *s, IpcReq *req, IpcResp *resp);

// The service creates kernel events for IAudioOut::RegisterBufferEvent; the unit test substitutes a dummy.
static KObject dummy_event = {.type = KOBJ_EVENT};
KEvent *kernel_create_event_pair(uint32_t *w, uint32_t *r) {
    *w = 0x101;
    *r = 0x102;
    return &dummy_event;
}
void klock(void) {}
void kmutex_unlock(KMutex *m) { (void)m; }
void kernel_signal(KObject *o) { o->signaled = true; }
KMutex g_klock = KMUTEX_INIT;
static uint64_t test_now_ns;
uint64_t plat_now_ns(void) { return test_now_ns; }

Service *service_new(const char *name, ServiceHandler handler, void *state) {
    Service *s = calloc(1, sizeof *s);
    assert(s);
    s->name = name;
    s->handler = handler;
    s->state = state;
    return s;
}

void ipc_return_object(IpcResp *resp, Service *s) {
    assert(resp->nobjects < 8);
    resp->objects[resp->nobjects++] = s;
}

static uint32_t read_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

int main(void) {
    Service svc = {.name = "audout:u", .handler = audout_impl};

    // ListAudioOuts (cmd 0): the reply's first word is the number of device names and the B buffer holds
    // one 0x100-byte name per device. The game rejects an empty list before audio setup can continue.
    uint8_t names[0x200];
    memset(names, 0xA5, sizeof names);
    IpcBuf b = {.addr = (uint64_t)(uintptr_t)names, .size = sizeof names};
    IpcReq req = {.cmd = 0, .b = {b}, .nb = 1};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);

    assert(resp.result == 0);
    assert(resp.data_size >= sizeof(uint32_t));
    assert(read_u32(resp.data) == 1);
    assert(!strcmp((const char *)names, "DeviceOut"));
    assert(names[0x100] == 0xA5);  // only the first device slot is written

    // OpenAudioOut (cmd 1) returns an IAudioOut object, the selected device name and the device parameters.
    uint8_t in_name[0x100] = {0};
    uint8_t out_name[0x100];
    memset(out_name, 0xA5, sizeof out_name);
    uint8_t args[16] = {0};
    uint32_t rate = 48000, channels = 2;
    memcpy(args, &rate, sizeof rate);
    memcpy(args + 4, &channels, sizeof channels);
    IpcBuf a = {.addr = (uint64_t)(uintptr_t)in_name, .size = sizeof in_name};
    IpcBuf out_desc = {.addr = (uint64_t)(uintptr_t)out_name, .size = sizeof out_name};
    req = (IpcReq){.cmd = 1, .data = args, .data_size = sizeof args, .a = {a}, .b = {out_desc}, .na = 1, .nb = 1};
    resp = (IpcResp){0};
    svc.handler(&svc, &req, &resp);

    assert(resp.result == 0 && resp.nobjects == 1);
    assert(resp.data_size >= 16);
    assert(read_u32(resp.data) == 48000);
    assert(read_u32(resp.data + 4) == 2);
    assert(read_u32(resp.data + 8) == 2);  // PcmFormat_Int16; 0 (Invalid) makes the game's sample-size lookup abort
    assert(read_u32(resp.data + 12) == 1);  // AudioOutState_Stopped
    assert(!strcmp((const char *)out_name, "DeviceOut"));

    Service *audio_out = resp.objects[0];
    req = (IpcReq){.cmd = 0};  // IAudioOut::GetAudioOutState
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 4 && read_u32(resp.data) == 1);

    // RegisterBufferEvent (cmd 4) must return a real event handle; without it the audio thread waits on
    // handle 0 and spins forever instead of sleeping.
    req = (IpcReq){.cmd = 4};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.ncopy == 1 && resp.copy_handles[0] != 0);
    assert(!dummy_event.signaled);

    // StartAudioOut (cmd 1) transitions the output to Started; the pump must not release buffers while stopped.
    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0);

    // AppendAudioOutBuffer (cmd 3) submits a buffer but must not signal the event synchronously: the SDK
    // clears the event just before it waits, so a signal raised inside the IPC reply is lost forever.
    uint8_t buffer_args[8];
    uint64_t buffer_ptr = 0x7240001000ull;
    memcpy(buffer_args, &buffer_ptr, sizeof buffer_ptr);
    req = (IpcReq){.cmd = 3, .data = buffer_args, .data_size = sizeof buffer_args};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && !dummy_event.signaled);

    // The host playback pump finishes the buffer later. Before the playback deadline nothing is released and
    // the event stays quiet; at the deadline the buffer becomes visible and the event is signaled.
    audout_pump();
    assert(!dummy_event.signaled);
    uint8_t released[16];
    memset(released, 0xA5, sizeof released);
    IpcBuf released_desc = {.addr = (uint64_t)(uintptr_t)released, .size = sizeof released};
    req = (IpcReq){.cmd = 5, .b = {released_desc}, .nb = 1};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 4 && read_u32(resp.data) == 0);

    test_now_ns += 10ull * 1000 * 1000;
    audout_pump();
    assert(dummy_event.signaled);
    dummy_event.signaled = false;

    // The event is edge-triggered from the guest's point of view. Keep re-signaling while an unconsumed
    // released buffer exists so a clear-before-wait race cannot lose the wake-up.
    audout_pump();
    assert(dummy_event.signaled);
    dummy_event.signaled = false;

    memset(released, 0xA5, sizeof released);
    req = (IpcReq){.cmd = 5, .b = {released_desc}, .nb = 1};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 4 && read_u32(resp.data) == 1);
    uint64_t got_ptr;
    memcpy(&got_ptr, released, sizeof got_ptr);
    assert(got_ptr == buffer_ptr);

    audout_pump();
    assert(!dummy_event.signaled);

    // StartAudioOut (cmd 1), StopAudioOut (cmd 2), GetAudioOutState (cmd 0)
    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0);

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 4 && read_u32(resp.data) == 0);

    req = (IpcReq){.cmd = 2};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0);

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 4 && read_u32(resp.data) == 1);

    // AppendAudioOutBuffer with a real AudioOutBuffer descriptor {next, samples, capacity, size, offset}
    // 480 frames of stereo 16-bit PCM = 1920 bytes. Restart the output first: the pump ignores stopped outputs.
    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0);

    uint8_t pcm_buf[2048];
    memset(pcm_buf, 0x11, sizeof pcm_buf);
    uint64_t desc[5] = {
        0,                                      // next
        (uint64_t)(uintptr_t)pcm_buf,           // samples
        sizeof(pcm_buf),                        // capacity
        1920,                                   // size (480 stereo frames)
        64,                                     // offset
    };
    uint64_t tag2 = 0x7240002000ull;
    memcpy(buffer_args, &tag2, sizeof tag2);
    IpcBuf desc_buf = {.addr = (uint64_t)(uintptr_t)desc, .size = sizeof desc};
    req = (IpcReq){.cmd = 3, .data = buffer_args, .data_size = sizeof buffer_args, .a = {desc_buf}, .na = 1};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0);

    // GetAudioOutBufferCount (cmd 9) == 1
    req = (IpcReq){.cmd = 9};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 4 && read_u32(resp.data) == 1);

    // Advance time and pump -> played sample count increases by 480, buffer count becomes 0
    test_now_ns += 10ull * 1000 * 1000;
    audout_pump();
    dummy_event.signaled = false;

    req = (IpcReq){.cmd = 9};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 4 && read_u32(resp.data) == 0);

    req = (IpcReq){.cmd = 10};  // GetAudioOutPlayedSampleCount
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 8);
    uint64_t played = 0;
    memcpy(&played, resp.data, sizeof played);
    assert(played == 480);

    // Drain released buffer
    req = (IpcReq){.cmd = 5, .b = {released_desc}, .nb = 1};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && read_u32(resp.data) == 1);

    // FlushAudioOutBuffers (cmd 11)
    req = (IpcReq){.cmd = 3, .data = buffer_args, .data_size = sizeof buffer_args, .a = {desc_buf}, .na = 1};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0);

    req = (IpcReq){.cmd = 11};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 1 && resp.data[0] == 1);

    req = (IpcReq){.cmd = 9};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && read_u32(resp.data) == 0);

    // SetAudioOutVolume (cmd 12) / GetAudioOutVolume (cmd 13)
    float set_vol = 0.5f;
    uint8_t vol_args[4];
    memcpy(vol_args, &set_vol, sizeof set_vol);
    req = (IpcReq){.cmd = 12, .data = vol_args, .data_size = sizeof vol_args};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0);

    req = (IpcReq){.cmd = 13};
    resp = (IpcResp){0};
    audio_out->handler(audio_out, &req, &resp);
    assert(resp.result == 0 && resp.data_size >= 4);
    float got_vol = 0.0f;
    memcpy(&got_vol, resp.data, sizeof got_vol);
    assert(got_vol == 0.5f);

    // Device selection API
    char dev_names[4][128];
    int ndevs = audio_devices_list(dev_names, 4);
    assert(ndevs >= 1 && !strcmp(dev_names[0], "System Default"));
    assert(!strcmp(audio_device_get(), "System Default"));
    audio_device_set("Headphones");
    assert(!strcmp(audio_device_get(), "Headphones"));
    audio_device_set(NULL);
    assert(!strcmp(audio_device_get(), "System Default"));

    audio_volume_set(0.75f);
    assert(audio_volume_get() == 0.75f);

    puts("test_audio_service: OK");
    return 0;
}
