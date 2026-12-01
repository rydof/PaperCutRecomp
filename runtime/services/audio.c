// Minimal audout:u host service. The game lists audio output devices before starting its audio thread;
// an empty list makes SDK setup abort. Report the Switch's default device and model buffer completion:
// AppendAudioOutBuffer only queues a buffer, a host pump publishes it later and re-signals the event while
// the SDK has not drained the released queue.
#include <stdint.h>
#include <string.h>

#include "../hle.h"
#include "../ipc.h"

#define AUDOUT_NAME_SIZE 0x100u
#define AUDOUT_DEFAULT_NAME "DeviceOut"
#define AUDOUT_SAMPLE_RATE 48000u
#define AUDOUT_CHANNEL_COUNT 2u
#define AUDOUT_PCM_FORMAT 2u       // PcmFormat_Int16; 0 (Invalid) makes the game's sample-size lookup abort
#define AUDOUT_STATE_STOPPED 1u    // AudioOutState_Stopped
#define AUDOUT_RELEASE_DELAY_NS (10ull * 1000 * 1000)
#define MAX_AUDIO_BUFFERS 16

static void write_device_name(const IpcBuf *buf) {
    if (!buf || buf->addr < GUEST_LO || buf->size > GUEST_HI - buf->addr) return;
    uint64_t n = buf->size < AUDOUT_NAME_SIZE ? buf->size : AUDOUT_NAME_SIZE;
    memset((void *)(uintptr_t)buf->addr, 0, (size_t)n);
    size_t len = sizeof(AUDOUT_DEFAULT_NAME);
    if (len <= n) memcpy((void *)(uintptr_t)buf->addr, AUDOUT_DEFAULT_NAME, len);
}

static KEvent *buffer_event;
static uint32_t buffer_event_w, buffer_event_r;

// Buffers submitted by the guest wait here for "playback" to finish. The release queue is what
// GetReleasedAudioOutBuffer reports; the event stays signaled while it is non-empty because the SDK
// clears the event before waiting, so a single synchronous signal from Append would be lost.
static uint64_t pending_buffers[MAX_AUDIO_BUFFERS];
static uint64_t pending_deadline[MAX_AUDIO_BUFFERS];
static int npending;
static uint64_t released_buffers[MAX_AUDIO_BUFFERS];
static int nreleased;

RT_ON_RESET(audio_reset) {
    klock();
    buffer_event = NULL;
    buffer_event_w = 0;
    buffer_event_r = 0;
    npending = 0;
    nreleased = 0;
    memset(pending_buffers, 0, sizeof pending_buffers);
    memset(pending_deadline, 0, sizeof pending_deadline);
    memset(released_buffers, 0, sizeof released_buffers);
    kunlock();
}

// Called by a host timer thread (runtime/main.c). No guest code runs on this thread; g_klock protects the
// queues and is required by kernel_signal.
__attribute__((weak)) bool kernel_virtual_time_enabled(void) { return false; }
__attribute__((weak)) uint64_t kernel_virtual_now_ns(void) { return 0; }

void audout_pump(void) {
    uint64_t now = kernel_virtual_time_enabled() ? kernel_virtual_now_ns() : plat_now_ns();
    klock();
    int kept = 0;
    for (int i = 0; i < npending; i++) {
        if (nreleased < MAX_AUDIO_BUFFERS && now >= pending_deadline[i]) {
            released_buffers[nreleased++] = pending_buffers[i];
        } else {
            pending_buffers[kept] = pending_buffers[i];
            pending_deadline[kept] = pending_deadline[i];
            kept++;
        }
    }
    npending = kept;
    if (nreleased && buffer_event) kernel_signal(buffer_event);
    kunlock();
}

static void audio_out_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    resp->result = 0;
    switch (req->cmd) {
    case 0:  // GetAudioOutState
        OUT(uint32_t, 0) = AUDOUT_STATE_STOPPED;
        resp_size(resp, sizeof(uint32_t));
        break;
    case 4:  // RegisterBufferEvent -> copy handle of an event
        if (!buffer_event) buffer_event = kernel_create_event_pair(&buffer_event_w, &buffer_event_r);
        resp->copy_handles[resp->ncopy++] = buffer_event_r;
        resp_size(resp, 0);
        break;
    case 3: case 7: {  // AppendAudioOutBuffer: the raw input word is the guest AudioOutBuffer address
        uint64_t addr = req->data_size >= 8 ? *(uint64_t *)req->data : 0;
        if (!addr && req->na && req->a[0].addr >= GUEST_LO && req->a[0].addr < GUEST_HI) addr = req->a[0].addr;
        klock();
        if (npending < MAX_AUDIO_BUFFERS) {
            pending_buffers[npending] = addr;
            pending_deadline[npending] = (kernel_virtual_time_enabled() ? kernel_virtual_now_ns() : plat_now_ns()) + AUDOUT_RELEASE_DELAY_NS;
            npending++;
        }
        kunlock();
        resp_size(resp, 0);
        break;
    }
    case 5: case 8: {  // GetReleasedAudioOutBuffer -> u32 count, B: array of released buffer pointers
        if (kernel_virtual_time_enabled()) audout_pump();
        IpcBuf *out = out_buf(req, 0);
        uint32_t count = 0;
        klock();
        if (out && out->addr >= GUEST_LO && out->size <= GUEST_HI - out->addr) {
            uint32_t cap = (uint32_t)(out->size / sizeof(uint64_t));
            count = nreleased < (int)cap ? (uint32_t)nreleased : cap;
            for (uint32_t i = 0; i < count; i++)
                ((uint64_t *)(uintptr_t)out->addr)[i] = released_buffers[i];
            if (count) memmove(released_buffers, released_buffers + count, (size_t)(nreleased - (int)count) * sizeof(uint64_t));
            nreleased -= (int)count;
        }
        kunlock();
        OUT(uint32_t, 0) = count;
        resp_size(resp, sizeof(uint32_t));
        break;
    }
    default:
        resp_size(resp, 0x40);
        break;
    }
}

void audout_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    resp->result = 0;
    switch (req->cmd) {
    case 0: case 2:  // ListAudioOuts -> u32 count, B: array of 0x100-byte NUL-terminated names
        OUT(uint32_t, 0) = 1;
        resp_size(resp, sizeof(uint32_t));
        write_device_name(out_buf(req, 0));
        break;
    case 1: case 3: {  // OpenAudioOut -> IAudioOut object, device name and parameters
        OUT(uint32_t, 0) = AUDOUT_SAMPLE_RATE;
        OUT(uint32_t, 4) = AUDOUT_CHANNEL_COUNT;
        OUT(uint32_t, 8) = AUDOUT_PCM_FORMAT;
        OUT(uint32_t, 12) = AUDOUT_STATE_STOPPED;
        resp_size(resp, 16);
        write_device_name(out_buf(req, 0));
        ipc_return_object(resp, service_new("IAudioOut", audio_out_impl, NULL));
        break;
    }
    default:  // IAudioOut/audout:a/d commands not reached yet: zeroed outputs, no objects
        resp_size(resp, 0x40);
        break;
    }
}

SERVICE("audout:u", audout_handler) { audout_impl(s, req, resp); }
