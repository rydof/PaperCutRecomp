// audout:u host service with SDL3 audio playback, device selection, and deterministic virtual-time fallback.
#include "audio.h"

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef PAPERCUT_AUDIO_NO_SDL
#include <SDL3/SDL.h>
#endif

#include "../hle.h"
#include "../ipc.h"
#include "../platform.h"

#define AUDOUT_NAME_SIZE 0x100u
#define AUDOUT_DEFAULT_NAME "DeviceOut"
#define AUDOUT_SAMPLE_RATE 48000u
#define AUDOUT_CHANNEL_COUNT 2u
#define AUDOUT_PCM_FORMAT 2u       // PcmFormat_Int16
#define AUDOUT_STATE_STARTED 0u    // AudioOutState_Started
#define AUDOUT_STATE_STOPPED 1u    // AudioOutState_Stopped
#define AUDOUT_RELEASE_DELAY_NS (10ull * 1000 * 1000)
#define MAX_AUDIO_BUFFERS 64
#define MAX_AUDIO_OUTS 8

__attribute__((weak)) bool kernel_virtual_time_enabled(void) { return false; }
__attribute__((weak)) uint64_t kernel_virtual_now_ns(void) { return 0; }
__attribute__((weak)) void kernel_thread_off_cores(void) {}

typedef struct {
    uint64_t tag;
    uint64_t data_ptr;
    uint64_t data_size;
    uint64_t deadline;
} QueuedAudioBuffer;

typedef struct AudioOut {
    uint32_t rate;
    uint32_t channels;
    uint32_t state;
    float volume;
    QueuedAudioBuffer queue[MAX_AUDIO_BUFFERS];
    int queued;
    uint64_t released[MAX_AUDIO_BUFFERS];
    int released_n;
#ifndef PAPERCUT_AUDIO_NO_SDL
    SDL_AudioStream *stream;
#else
    void *stream;
#endif
    KEvent *event;
    uint32_t ev_w, ev_r;
    uint64_t played_samples;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    pthread_t thread;
    bool has_thread;
    volatile bool quit;
} AudioOut;

static pthread_mutex_t g_audio_lock = PTHREAD_MUTEX_INITIALIZER;
static AudioOut *g_outs[MAX_AUDIO_OUTS];
static char g_audio_device[128] = "System Default";
static bool g_audio_device_inited = false;
static float g_audio_volume = 1.0f;

#ifndef PAPERCUT_AUDIO_NO_SDL
static bool audio_disabled(void) {
    if (kernel_virtual_time_enabled()) return true;
    const char *no_audio = getenv("PAPERCUT_NO_AUDIO");
    if (no_audio && strcmp(no_audio, "0") != 0 && *no_audio != '\0') return true;
    return false;
}
#endif

static void init_audio_device_name_locked(void) {
    if (g_audio_device_inited) return;
    g_audio_device_inited = true;
    const char *env_dev = getenv("PAPERCUT_AUDIO_DEVICE");
    if (env_dev && *env_dev) {
        snprintf(g_audio_device, sizeof g_audio_device, "%s", env_dev);
    } else {
        snprintf(g_audio_device, sizeof g_audio_device, "System Default");
    }
}

#ifndef PAPERCUT_AUDIO_NO_SDL
static bool ensure_sdl_audio(void) {
    if (audio_disabled()) return false;
    if (SDL_WasInit(SDL_INIT_AUDIO)) return true;
    return SDL_InitSubSystem(SDL_INIT_AUDIO);
}

static SDL_AudioDeviceID resolve_sdl_device_locked(void) {
    init_audio_device_name_locked();
    if (!strcmp(g_audio_device, "System Default") || !*g_audio_device) {
        return SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    }
    int count = 0;
    SDL_AudioDeviceID *devs = SDL_GetAudioPlaybackDevices(&count);
    if (!devs) return SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;

    SDL_AudioDeviceID match = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    // Exact match first, then substring match
    for (int i = 0; i < count; i++) {
        const char *name = SDL_GetAudioDeviceName(devs[i]);
        if (name && strcmp(name, g_audio_device) == 0) {
            match = devs[i];
            break;
        }
    }
    if (match == SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
        for (int i = 0; i < count; i++) {
            const char *name = SDL_GetAudioDeviceName(devs[i]);
            if (name && strstr(name, g_audio_device) != NULL) {
                match = devs[i];
                break;
            }
        }
    }
    SDL_free(devs);
    return match;
}

static SDL_AudioStream *open_stream_for_out(uint32_t rate, uint32_t channels, float out_vol) {
    if (!ensure_sdl_audio()) return NULL;
    SDL_AudioDeviceID dev_id = resolve_sdl_device_locked();
    SDL_AudioSpec spec = {SDL_AUDIO_S16, (int)(channels ? channels : 2), (int)(rate ? rate : 48000)};
    SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(dev_id, &spec, NULL, NULL);
    if (stream) {
        SDL_SetAudioStreamGain(stream, g_audio_volume * out_vol);
        SDL_ResumeAudioStreamDevice(stream);
        fprintf(stderr, "[audio] opened SDL3 playback device '%s' (%u Hz, %u ch)\n",
                g_audio_device[0] ? g_audio_device : "System Default",
                rate ? rate : 48000, channels ? channels : 2);
    } else {
        fprintf(stderr, "[audio] SDL3 playback unavailable (%s); using silent pacing\n",
                SDL_GetError());
    }
    return stream;
}
#endif

int audio_devices_list(char names[][128], int max_count) {
    if (!names || max_count <= 0) return 0;
    int idx = 0;
    snprintf(names[idx++], 128, "System Default");
#ifndef PAPERCUT_AUDIO_NO_SDL
    if (ensure_sdl_audio()) {
        int count = 0;
        SDL_AudioDeviceID *devs = SDL_GetAudioPlaybackDevices(&count);
        if (devs) {
            for (int i = 0; i < count && idx < max_count; i++) {
                const char *name = SDL_GetAudioDeviceName(devs[i]);
                if (name && *name) {
                    snprintf(names[idx++], 128, "%s", name);
                }
            }
            SDL_free(devs);
        }
    }
#endif
    return idx;
}

const char *audio_device_get(void) {
    pthread_mutex_lock(&g_audio_lock);
    init_audio_device_name_locked();
    pthread_mutex_unlock(&g_audio_lock);
    return g_audio_device;
}

void audio_device_set(const char *name) {
    pthread_mutex_lock(&g_audio_lock);
    g_audio_device_inited = true;
    if (name && *name) {
        snprintf(g_audio_device, sizeof g_audio_device, "%s", name);
    } else {
        snprintf(g_audio_device, sizeof g_audio_device, "System Default");
    }
#ifndef PAPERCUT_AUDIO_NO_SDL
    for (int i = 0; i < MAX_AUDIO_OUTS; i++) {
        AudioOut *a = g_outs[i];
        if (!a) continue;
        pthread_mutex_lock(&a->lock);
        if (a->stream) {
            SDL_DestroyAudioStream(a->stream);
            a->stream = open_stream_for_out(a->rate, a->channels, a->volume);
        }
        pthread_mutex_unlock(&a->lock);
    }
#endif
    pthread_mutex_unlock(&g_audio_lock);
}

float audio_volume_get(void) {
    pthread_mutex_lock(&g_audio_lock);
    float v = g_audio_volume;
    pthread_mutex_unlock(&g_audio_lock);
    return v;
}

void audio_volume_set(float vol) {
    if (vol < 0.0f) vol = 0.0f;
    if (vol > 2.0f) vol = 2.0f;
    pthread_mutex_lock(&g_audio_lock);
    g_audio_volume = vol;
#ifndef PAPERCUT_AUDIO_NO_SDL
    for (int i = 0; i < MAX_AUDIO_OUTS; i++) {
        AudioOut *a = g_outs[i];
        if (!a) continue;
        pthread_mutex_lock(&a->lock);
        if (a->stream) SDL_SetAudioStreamGain(a->stream, g_audio_volume * a->volume);
        pthread_mutex_unlock(&a->lock);
    }
#endif
    pthread_mutex_unlock(&g_audio_lock);
}

#ifndef PAPERCUT_AUDIO_NO_SDL
static void *test_chime_thread(void *arg) {
    SDL_AudioStream *stream = (SDL_AudioStream *)arg;
    // Synthesize a brief pleasant 2-note chime (C6 -> E6) ~180ms
    const int rate = 48000;
    const int total_frames = (rate * 180) / 1000;
    int16_t pcm[48000 * 180 / 1000 * 2];
    for (int i = 0; i < total_frames; i++) {
        float t = (float)i / (float)rate;
        float freq = (i < total_frames / 2) ? 1046.50f : 1318.51f;
        float env = expf(-t * 14.0f) * 0.25f;
        float s = sinf(2.0f * 3.14159265f * freq * t) * env;
        int16_t v = (int16_t)(s * 32767.0f);
        pcm[i * 2 + 0] = v;
        pcm[i * 2 + 1] = v;
    }
    SDL_PutAudioStreamData(stream, pcm, (int)sizeof(pcm));
    SDL_FlushAudioStream(stream);
    plat_wait_until_ns(plat_now_ns() + 200000000ull);
    SDL_DestroyAudioStream(stream);
    return NULL;
}
#endif

void audio_play_test_chime(void) {
#ifndef PAPERCUT_AUDIO_NO_SDL
    pthread_mutex_lock(&g_audio_lock);
    SDL_AudioStream *stream = open_stream_for_out(48000, 2, 1.0f);
    pthread_mutex_unlock(&g_audio_lock);
    if (!stream) return;

    pthread_t th;
    if (pthread_create(&th, NULL, test_chime_thread, stream) == 0) {
        pthread_detach(th);
    } else {
        SDL_DestroyAudioStream(stream);
    }
#endif
}

static void write_device_name(const IpcBuf *buf) {
    if (!buf || buf->addr < GUEST_LO || buf->size > GUEST_HI - buf->addr) return;
    uint64_t n = buf->size < AUDOUT_NAME_SIZE ? buf->size : AUDOUT_NAME_SIZE;
    memset((void *)(uintptr_t)buf->addr, 0, (size_t)n);
    size_t len = sizeof(AUDOUT_DEFAULT_NAME);
    if (len <= n) memcpy((void *)(uintptr_t)buf->addr, AUDOUT_DEFAULT_NAME, len);
}

static void audio_track(AudioOut *a) {
    pthread_mutex_lock(&g_audio_lock);
    for (int i = 0; i < MAX_AUDIO_OUTS; i++) {
        if (!g_outs[i]) {
            g_outs[i] = a;
            break;
        }
    }
    pthread_mutex_unlock(&g_audio_lock);
}

static void audout_free(AudioOut *a) {
    pthread_mutex_lock(&a->lock);
    a->quit = true;
    pthread_cond_signal(&a->cond);
    pthread_mutex_unlock(&a->lock);
    if (a->has_thread) pthread_join(a->thread, NULL);
#ifndef PAPERCUT_AUDIO_NO_SDL
    if (a->stream) SDL_DestroyAudioStream(a->stream);
#endif
    pthread_cond_destroy(&a->cond);
    pthread_mutex_destroy(&a->lock);
    free(a);
}

static void audout_close(Service *s) {
    AudioOut *a = s->state;
    if (!a) return;
    pthread_mutex_lock(&g_audio_lock);
    for (int i = 0; i < MAX_AUDIO_OUTS; i++) {
        if (g_outs[i] == a) {
            g_outs[i] = NULL;
            break;
        }
    }
    pthread_mutex_unlock(&g_audio_lock);
    s->state = NULL;
    audout_free(a);
}

RT_ON_RESET(audio_reset) {
    pthread_mutex_lock(&g_audio_lock);
    for (int i = 0; i < MAX_AUDIO_OUTS; i++) {
        if (g_outs[i]) {
            AudioOut *a = g_outs[i];
            g_outs[i] = NULL;
            pthread_mutex_unlock(&g_audio_lock);
            audout_free(a);
            pthread_mutex_lock(&g_audio_lock);
        }
    }
    pthread_mutex_unlock(&g_audio_lock);
}

void audout_pump(void) {
    uint64_t now = kernel_virtual_time_enabled() ? kernel_virtual_now_ns() : plat_now_ns();
    pthread_mutex_lock(&g_audio_lock);
    for (int i = 0; i < MAX_AUDIO_OUTS; i++) {
        AudioOut *a = g_outs[i];
        if (!a || a->stream || a->state != AUDOUT_STATE_STARTED) continue;
        pthread_mutex_lock(&a->lock);
        int kept = 0;
        for (int j = 0; j < a->queued; j++) {
            if (a->released_n < MAX_AUDIO_BUFFERS && now >= a->queue[j].deadline) {
                a->released[a->released_n++] = a->queue[j].tag;
                uint32_t ch = a->channels ? a->channels : 2;
                a->played_samples += a->queue[j].data_size / (2u * ch);
            } else {
                a->queue[kept++] = a->queue[j];
            }
        }
        a->queued = kept;
        bool sig = (a->released_n > 0 && a->event != NULL);
        KEvent *ev = a->event;
        pthread_mutex_unlock(&a->lock);
        if (sig) {
            klock();
            kernel_signal(ev);
            kunlock();
        }
    }
    pthread_mutex_unlock(&g_audio_lock);
}

#ifndef PAPERCUT_AUDIO_NO_SDL
static void *audout_thread(void *arg) {
    AudioOut *a = arg;
    uint32_t ch = a->channels ? a->channels : 2;
    int target = 2 * 1024 * 2 * (int)ch;

    pthread_mutex_lock(&a->lock);
    if (a->stream) {
        SDL_AudioSpec dev;
        int dev_frames = 0;
        if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(a->stream), &dev, &dev_frames) && dev_frames > 0) {
            target = 2 * dev_frames * 2 * (int)ch;
        }
    }
    pthread_mutex_unlock(&a->lock);

    while (!a->quit) {
        pthread_mutex_lock(&a->lock);
        QueuedAudioBuffer buf = {0};
        bool has_buf = (a->state == AUDOUT_STATE_STARTED && a->queued > 0);
        if (has_buf) buf = a->queue[0];
        bool sig_pending = (a->released_n > 0 && a->event != NULL);
        KEvent *ev = a->event;
        pthread_mutex_unlock(&a->lock);

        if (sig_pending) {
            klock();
            kernel_signal(ev);
            kunlock();
        }

        if (!has_buf) {
            pthread_mutex_lock(&a->lock);
            if (!a->quit && !(a->state == AUDOUT_STATE_STARTED && a->queued > 0) &&
                !(a->released_n > 0 && a->event != NULL)) {
                struct timespec ts;
                clock_gettime(CLOCK_REALTIME, &ts);
                ts.tv_nsec += 50000000L;
                if (ts.tv_nsec >= 1000000000L) {
                    ts.tv_sec += 1;
                    ts.tv_nsec -= 1000000000L;
                }
                pthread_cond_timedwait(&a->cond, &a->lock, &ts);
            }
            pthread_mutex_unlock(&a->lock);
            continue;
        }

        uint64_t frames = buf.data_size / (2u * ch);
        pthread_mutex_lock(&a->lock);
        SDL_AudioStream *stream = a->stream;
        if (stream && buf.data_ptr && buf.data_size) {
            SDL_PutAudioStreamData(stream, (const void *)(uintptr_t)buf.data_ptr, (int)buf.data_size);
        }
        pthread_mutex_unlock(&a->lock);

        if (stream) {
            while (!a->quit) {
                pthread_mutex_lock(&a->lock);
                int qbytes = a->stream ? SDL_GetAudioStreamQueued(a->stream) : 0;
                pthread_mutex_unlock(&a->lock);
                if (qbytes <= target) break;
                uint64_t wait_ns = (uint64_t)(qbytes - target) * 1000000000ull / ((uint64_t)(a->rate ? a->rate : 48000) * 2 * ch);
                if (wait_ns < 1000000ull) wait_ns = 1000000ull;
                if (wait_ns > 5000000ull) wait_ns = 5000000ull;
                plat_wait_until_ns(plat_now_ns() + wait_ns);
            }
        } else {
            uint64_t ns = frames * 1000000000ull / (a->rate ? a->rate : 48000);
            if (!ns) ns = AUDOUT_RELEASE_DELAY_NS;
            plat_wait_until_ns(plat_now_ns() + ns);
        }

        pthread_mutex_lock(&a->lock);
        if (a->queued > 0 && a->queue[0].tag == buf.tag) {
            if (a->released_n < MAX_AUDIO_BUFFERS) {
                a->released[a->released_n++] = a->queue[0].tag;
            }
            if (a->queued > 1) {
                memmove(&a->queue[0], &a->queue[1], (size_t)(a->queued - 1) * sizeof(QueuedAudioBuffer));
            }
            a->queued--;
            a->played_samples += frames;
        }
        ev = a->event;
        bool sig = (a->released_n > 0 && ev != NULL);
        pthread_mutex_unlock(&a->lock);

        if (sig) {
            klock();
            kernel_signal(ev);
            kunlock();
        }
    }
    return NULL;
}
#endif

static void audio_out_impl(Service *s, IpcReq *req, IpcResp *resp) {
    AudioOut *a = s->state;
    resp->result = 0;
    if (!a) {
        resp_size(resp, 0x40);
        return;
    }

    switch (req->cmd) {
    case 0:  // GetAudioOutState
        pthread_mutex_lock(&a->lock);
        OUT(uint32_t, 0) = a->state;
        pthread_mutex_unlock(&a->lock);
        resp_size(resp, sizeof(uint32_t));
        break;
    case 1:  // StartAudioOut
        pthread_mutex_lock(&a->lock);
        a->state = AUDOUT_STATE_STARTED;
        pthread_cond_signal(&a->cond);
        pthread_mutex_unlock(&a->lock);
        resp_size(resp, 0);
        break;
    case 2:  // StopAudioOut
        pthread_mutex_lock(&a->lock);
        a->state = AUDOUT_STATE_STOPPED;
        pthread_mutex_unlock(&a->lock);
        resp_size(resp, 0);
        break;
    case 3:
    case 7: {  // AppendAudioOutBuffer / AppendAudioOutBufferAuto
        // The thread that feeds the output is the game's mixer (FMOD's "audio out thread"), above every other thread of
        // the game: it held the one core they share for up to 27 ms a block of sound, and a quarter of all frames came
        // late (55 fps with nothing else to do). Beside the cores it holds up nobody.
        if (!kernel_virtual_time_enabled()) kernel_thread_off_cores();
        uint64_t tag = req->data_size >= 8 ? IN(uint64_t, 0) : 0;
        if (!tag && req->na && req->a[0].addr >= GUEST_LO && req->a[0].addr < GUEST_HI) {
            tag = req->a[0].addr;
        }
        IpcBuf *b = in_buf(req, 0);
        uint64_t samples = 0;
        uint64_t data_size = 0;
        if (b && b->size >= 0x28 && b->addr >= GUEST_LO && b->size <= GUEST_HI - b->addr) {
            const uint64_t *desc = (const uint64_t *)(uintptr_t)b->addr;
            samples = desc[1] + desc[4];
            data_size = desc[3];
            if (samples < GUEST_LO || data_size > GUEST_HI - samples) {
                samples = 0;
                data_size = 0;
            }
        }
        uint64_t now = kernel_virtual_time_enabled() ? kernel_virtual_now_ns() : plat_now_ns();
        pthread_mutex_lock(&a->lock);
        if (a->queued < MAX_AUDIO_BUFFERS) {
            a->queue[a->queued++] = (QueuedAudioBuffer){
                .tag = tag,
                .data_ptr = samples,
                .data_size = data_size,
                .deadline = now + AUDOUT_RELEASE_DELAY_NS,
            };
            pthread_cond_signal(&a->cond);
        } else {
            resp->result = MAKE_RESULT(128, 1);
        }
        pthread_mutex_unlock(&a->lock);
        if (resp->result) break;
        resp_size(resp, 0);
        break;
    }
    case 4:  // RegisterBufferEvent
        pthread_mutex_lock(&a->lock);
        if (!a->event) a->event = kernel_create_event_pair(&a->ev_w, &a->ev_r);
        resp->copy_handles[resp->ncopy++] = a->ev_r;
        pthread_mutex_unlock(&a->lock);
        resp_size(resp, 0);
        break;
    case 5:
    case 8: {  // GetReleasedAudioOutBuffer / GetReleasedAudioOutBufferAuto
        if (kernel_virtual_time_enabled()) audout_pump();
        IpcBuf *out = out_buf(req, 0);
        uint32_t count = 0;
        pthread_mutex_lock(&a->lock);
        if (out && out->addr >= GUEST_LO && out->size <= GUEST_HI - out->addr) {
            uint32_t cap = (uint32_t)(out->size / sizeof(uint64_t));
            count = a->released_n < (int)cap ? (uint32_t)a->released_n : cap;
            for (uint32_t i = 0; i < count; i++) {
                ((uint64_t *)(uintptr_t)out->addr)[i] = a->released[i];
            }
            if (count && a->released_n > (int)count) {
                memmove(a->released, a->released + count, (size_t)(a->released_n - (int)count) * sizeof(uint64_t));
            }
            a->released_n -= (int)count;
        }
        pthread_mutex_unlock(&a->lock);
        OUT(uint32_t, 0) = count;
        resp_size(resp, sizeof(uint32_t));
        break;
    }
    case 6: {  // ContainsAudioOutBuffer
        uint64_t tag = req->data_size >= 8 ? IN(uint64_t, 0) : 0;
        uint8_t found = 0;
        pthread_mutex_lock(&a->lock);
        for (int i = 0; i < a->queued; i++) {
            if (a->queue[i].tag == tag) { found = 1; break; }
        }
        if (!found) {
            for (int i = 0; i < a->released_n; i++) {
                if (a->released[i] == tag) { found = 1; break; }
            }
        }
        pthread_mutex_unlock(&a->lock);
        OUT(uint8_t, 0) = found;
        resp_size(resp, 1);
        break;
    }
    case 9:  // GetAudioOutBufferCount
        pthread_mutex_lock(&a->lock);
        OUT(uint32_t, 0) = (uint32_t)a->queued;
        pthread_mutex_unlock(&a->lock);
        resp_size(resp, sizeof(uint32_t));
        break;
    case 10:  // GetAudioOutPlayedSampleCount
        pthread_mutex_lock(&a->lock);
        OUT(uint64_t, 0) = a->played_samples;
        pthread_mutex_unlock(&a->lock);
        resp_size(resp, sizeof(uint64_t));
        break;
    case 11: {  // FlushAudioOutBuffers
        pthread_mutex_lock(&a->lock);
        uint8_t flushed = 0;
        for (int i = 0; i < a->queued; i++) {
            flushed = 1;
            if (a->released_n < MAX_AUDIO_BUFFERS) {
                a->released[a->released_n++] = a->queue[i].tag;
            }
        }
        a->queued = 0;
#ifndef PAPERCUT_AUDIO_NO_SDL
        if (a->stream) SDL_ClearAudioStream(a->stream);
#endif
        bool sig = (a->released_n > 0 && a->event != NULL);
        KEvent *ev = a->event;
        pthread_mutex_unlock(&a->lock);
        if (sig) {
            klock();
            kernel_signal(ev);
            kunlock();
        }
        OUT(uint8_t, 0) = flushed;
        resp_size(resp, 1);
        break;
    }
    case 12: {  // SetAudioOutVolume
        float vol = req->data_size >= 4 ? IN(float, 0) : 1.0f;
        if (!isfinite(vol)) {
            resp->result = MAKE_RESULT(128, 1);
            break;
        }
        if (vol < 0.0f) vol = 0.0f;
        if (vol > 2.0f) vol = 2.0f;
        pthread_mutex_lock(&a->lock);
        a->volume = vol;
#ifndef PAPERCUT_AUDIO_NO_SDL
        if (a->stream) SDL_SetAudioStreamGain(a->stream, g_audio_volume * a->volume);
#endif
        pthread_mutex_unlock(&a->lock);
        resp_size(resp, 0);
        break;
    }
    case 13:  // GetAudioOutVolume
        pthread_mutex_lock(&a->lock);
        OUT(float, 0) = a->volume;
        pthread_mutex_unlock(&a->lock);
        resp_size(resp, sizeof(float));
        break;
    case 14:  // ResetAudioOutPlayedSampleCount
        pthread_mutex_lock(&a->lock);
        a->played_samples = 0;
        pthread_mutex_unlock(&a->lock);
        resp_size(resp, 0);
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

void audout_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    resp->result = 0;
    switch (req->cmd) {
    case 0:
    case 2:  // ListAudioOuts -> u32 count, B: array of 0x100-byte NUL-terminated names
        OUT(uint32_t, 0) = 1;
        resp_size(resp, sizeof(uint32_t));
        write_device_name(out_buf(req, 0));
        break;
    case 1:
    case 3: {  // OpenAudioOut -> IAudioOut object, device name and parameters
        AudioOut *a = calloc(1, sizeof *a);
        if (!a) {
            resp->result = 0x1;
            resp_size(resp, 0);
            break;
        }
        uint32_t req_rate = req->data_size >= 4 ? IN(uint32_t, 0) : 0;
        uint16_t req_ch = req->data_size >= 6 ? IN(uint16_t, 4) : 0;
        a->rate = req_rate ? req_rate : AUDOUT_SAMPLE_RATE;
        a->channels = (req_ch == 1 || req_ch == 2 || req_ch == 6) ? req_ch : AUDOUT_CHANNEL_COUNT;
        a->state = AUDOUT_STATE_STOPPED;
        a->volume = 1.0f;
        pthread_mutex_init(&a->lock, NULL);
        pthread_cond_init(&a->cond, NULL);

#ifndef PAPERCUT_AUDIO_NO_SDL
        pthread_mutex_lock(&g_audio_lock);
        a->stream = open_stream_for_out(a->rate, a->channels, a->volume);
        pthread_mutex_unlock(&g_audio_lock);
        if (!kernel_virtual_time_enabled() && !audio_disabled()) {
            if (pthread_create(&a->thread, NULL, audout_thread, a) == 0) {
                a->has_thread = true;
            }
        }
#endif
        audio_track(a);

        OUT(uint32_t, 0) = a->rate;
        OUT(uint32_t, 4) = a->channels;
        OUT(uint32_t, 8) = AUDOUT_PCM_FORMAT;
        OUT(uint32_t, 12) = AUDOUT_STATE_STOPPED;
        resp_size(resp, 16);
        write_device_name(out_buf(req, 0));

        Service *svc = service_new("IAudioOut", audio_out_impl, a);
        svc->on_close = audout_close;
        ipc_return_object(resp, svc);
        break;
    }
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

SERVICE("audout:u", audout_handler) { audout_impl(s, req, resp); }
