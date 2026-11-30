#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/ipc.h"
#include "runtime/platform.h"

extern void audout_impl(Service *s, IpcReq *req, IpcResp *resp);
extern void audout_pump(void);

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

    puts("test_audio_service: OK");
    return 0;
}
