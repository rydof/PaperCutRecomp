// Applet manager (appletOE), apm, and lm.
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../gamelib.h"
#include "../hle.h"
#include "../ipc.h"


#define AM_NO_MESSAGE MAKE_RESULT(128, 3)
#define AM_NO_DATA MAKE_RESULT(128, 2)

static uint32_t msg_event_r, msg_event_w;
static KEvent *msg_event;
static uint32_t msg_queue[16];
static int msg_count;

static bool preselected_popped;
RT_ON_RESET(am_reset) {  // (reboot: the message queue starts over with FocusStateChanged)
    msg_event = NULL;
    msg_event_r = msg_event_w = 0;
    msg_count = 0;
    preselected_popped = false;
}

static void am_init_once(void) {
    if (msg_event) return;
    msg_event = kernel_create_event_pair(&msg_event_w, &msg_event_r);
    msg_queue[msg_count++] = 15;  // FocusStateChanged
    klock();
    kernel_signal(msg_event);
    kunlock();
}

static uint32_t new_event(void) {
    uint32_t w, r;
    kernel_create_event_pair(&w, &r);
    return r;
}

// An event that is already signaled: the state it reports has been reached.
static uint32_t new_signaled_event(void) {
    uint32_t w, r;
    KEvent *ev = kernel_create_event_pair(&w, &r);
    klock();
    kernel_signal(ev);
    kunlock();
    return r;
}

// Logged the first time each: BOTW asks ICommonStateGetter 50 every frame (formatting and writing the line was ~1% of
// the main thread).
static void unhandled(const char *iface, uint32_t cmd) {
    static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    static struct { const char *iface; uint32_t cmd; } seen[64];
    static int n;
    pthread_mutex_lock(&m);
    for (int i = 0; i < n; i++)
        if (seen[i].cmd == cmd && !strcmp(seen[i].iface, iface)) { pthread_mutex_unlock(&m); return; }
    if (n < 64) seen[n++] = (__typeof__(seen[0])){iface, cmd};
    pthread_mutex_unlock(&m);
    LOG("[am] %s cmd %u (unhandled, ok; logged once)\n", iface, cmd);
}
#define UNHANDLED(iface) unhandled(iface, req->cmd)

static void common_state_getter(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0: resp->copy_handles[resp->ncopy++] = msg_event_r; break;  // GetEventHandle
    case 1:  // ReceiveMessage
        klock();
        if (msg_count) {
            OUT(uint32_t, 0) = msg_queue[0];
            memmove(msg_queue, msg_queue + 1, --msg_count * sizeof(uint32_t));
            if (!msg_count) msg_event->signaled = false;
            resp_size(resp, 4);
        } else {
            resp->result = AM_NO_MESSAGE;
        }
        kunlock();
        break;
    case 5: OUT(uint8_t, 0) = 1; resp_size(resp, 1); break;   // GetOperationMode: docked
    case 6: OUT(uint32_t, 0) = 1; resp_size(resp, 4); break;  // GetPerformanceMode: boost
    case 8: OUT(uint8_t, 0) = 0; resp_size(resp, 1); break;   // GetBootMode
    case 9: OUT(uint8_t, 0) = 1; resp_size(resp, 1); break;   // GetCurrentFocusState: in focus
    case 13: case 61: resp->copy_handles[resp->ncopy++] = new_event(); break;
    case 60: {  // GetDefaultDisplayResolution
        int w = getenv("PAPERCUT_DISPLAY_W") ? atoi(getenv("PAPERCUT_DISPLAY_W")) : 1920;
        LOG("[am] GetDefaultDisplayResolution -> %dx1080\n", w);
        OUT(int32_t, 0) = w; OUT(int32_t, 4) = 1080; resp_size(resp, 8); break;
    }
    default: UNHANDLED("ICommonStateGetter");
    }
}

static uint8_t g_idle_time_detection_ext;
static uint32_t g_apm_perf_config = 0x92220008u;

static void self_controller(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0: LOG("[am] application requested exit\n"); exit(0);
    case 9: resp->copy_handles[resp->ncopy++] = new_signaled_event(); break;  // GetLibraryAppletLaunchableEvent
    case 11: case 12: case 13: case 14: case 15: case 16: case 19: case 50:
        resp->result = 0;
        break;
    case 40: OUT(uint64_t, 0) = 1; resp_size(resp, 8); break;  // CreateManagedDisplayLayer
    case 62:  // SetIdleTimeDetectionExtension
        if (req->data && req->data_size >= 4) g_idle_time_detection_ext = (uint8_t)IN(uint32_t, 0);
        break;
    case 63:  // GetIdleTimeDetectionExtension
        OUT(uint32_t, 0) = g_idle_time_detection_ext;
        resp_size(resp, 4);
        break;
    case 69: OUT(uint8_t, 0) = 0; resp_size(resp, 1); break;
    default: UNHANDLED("ISelfController");
    }
}

static void window_controller(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 1: OUT(uint64_t, 0) = 0x1234; resp_size(resp, 8); break;  // GetAppletResourceUserId
    default: UNHANDLED("IWindowController");
    }
}

// ------------------------------------------------------------------ IStorage / IStorageAccessor
typedef struct { uint8_t *data; uint64_t size; } AmStorage;

static void storage_accessor(Service *s, IpcReq *req, IpcResp *resp) {
    AmStorage *st = s->state;
    switch (req->cmd) {
    case 0: OUT(int64_t, 0) = (int64_t)st->size; resp_size(resp, 8); break;  // GetSize
    case 10: {  // Write(offset, A)
        int64_t off = IN(int64_t, 0);
        IpcBuf *a = in_buf(req, 0);
        if (!a || off < 0 || (uint64_t)off > st->size) {
            resp->result = MAKE_RESULT(128, 1);
            break;
        }
        uint64_t n = a->size;
        uint64_t avail = st->size - (uint64_t)off;
        if (n > avail) n = avail;
        if (n && !a->addr) {
            resp->result = MAKE_RESULT(128, 1);
            break;
        }
        if (n) memcpy(st->data + off, (void *)(uintptr_t)a->addr, n);
        break;
    }
    case 11: {  // Read(offset, B)
        int64_t off = IN(int64_t, 0);
        IpcBuf *b = out_buf(req, 0);
        if (!b || off < 0 || (uint64_t)off > st->size) {
            resp->result = MAKE_RESULT(128, 1);
            break;
        }
        uint64_t n = b->size;
        uint64_t avail = st->size - (uint64_t)off;
        if (n > avail) n = avail;
        if (n && !b->addr) {
            resp->result = MAKE_RESULT(128, 1);
            break;
        }
        if (n) memcpy((void *)(uintptr_t)b->addr, st->data + off, n);
        break;
    }
    default: LOG("[am] IStorageAccessor cmd %u (ok)\n", req->cmd);
    }
}

static void am_storage(Service *s, IpcReq *req, IpcResp *resp) {
    if (req->cmd == 0) ipc_return_object(resp, service_new("IStorageAccessor", storage_accessor, s->state));
    else LOG("[am] IStorage cmd %u (ok)\n", req->cmd);
}

static Service *new_am_storage(const void *data, uint64_t size) {
    AmStorage *st = calloc(1, sizeof *st);
    st->data = calloc(1, size);
    st->size = size;
    if (data) memcpy(st->data, data, size);
    return service_new("IStorage", am_storage, st);
}

static const uint8_t g_user_id[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};

static void application_functions(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 1:  // PopLaunchParameter(kind)
        if (IN(uint32_t, 0) == 2 && !preselected_popped) {  // PreselectedUser
            uint8_t p[0x88] = {0};
            *(uint32_t *)p = 0xC79497CA;
            *(uint32_t *)(p + 4) = 1;
            memcpy(p + 8, g_user_id, 16);
            preselected_popped = true;
            ipc_return_object(resp, new_am_storage(p, sizeof p));
        } else {
            resp->result = AM_NO_DATA;
        }
        break;
    case 20: OUT(uint64_t, 0) = 0; resp_size(resp, 8); break;  // EnsureSaveData
    case 21: {  // GetDesiredLanguage: the text language (runtime/language.c)
        const char *code = getenv("PAPERCUT_LANGUAGE") ? getenv("PAPERCUT_LANGUAGE") : "en-US";
        memset(resp->data, 0, 8);
        memcpy(resp->data, code, strlen(code) < 8 ? strlen(code) : 8);
        resp_size(resp, 8);
        LOG("[am] GetDesiredLanguage -> %s\n", code);
        break;
    }
    case 23: {  // GetDisplayVersion
        memset(resp->data, 0, 0x10);
        const PcGameTables *tables = gamelib_tables();
        const char *version = (tables && tables->version && tables->version[0])
                                  ? tables->version : "1.1.0";
        size_t n = strlen(version);
        if (n > 0x10) n = 0x10;
        memcpy(resp->data, version, n);
        resp_size(resp, 0x10);
        break;
    }
    case 22:  // SetTerminateResult
    case 66:  // SetGamePlayRecordingState
    case 67:  // IsGamePlayRecordingSupported
        resp->result = 0;
        break;
    case 40: OUT(uint8_t, 0) = 0; resp_size(resp, 1); break;  // NotifyRunning
    case 130: case 140: resp->copy_handles[resp->ncopy++] = new_event(); break;
    // GetHealthWarningDisappearedSystemEvent: BOTW 1.8.2 waits on it before its first frame; there is no
    // health warning screen here, so it is gone from the start
    case 210: resp->copy_handles[resp->ncopy++] = new_signaled_event(); break;
    default: UNHANDLED("IApplicationFunctions");
    }
}

static void library_applet_accessor(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0: resp->copy_handles[resp->ncopy++] = new_signaled_event(); break;  // GetAppletStateChangedEvent
    case 1: OUT(uint8_t, 0) = 1; resp_size(resp, 1); break;                   // IsCompleted
    case 2: case 3: case 4:
    case 10: case 20: case 25: case 30: case 100:                             // Start / RequestExit / Terminate / GetResult / PushInData
        resp_size(resp, 0);
        break;
    case 101: {  // PopOutData: return a small zeroed result storage (e.g. ControllerSupportResultInfo)
        uint8_t out[0x100] = {0};
        out[0] = 1;  // player_count = 1 (safe default for ControllerSupportResultInfo)
        ipc_return_object(resp, new_am_storage(out, sizeof out));
        break;
    }
    default: UNHANDLED("ILibraryAppletAccessor");
    }
}

static void library_applet_creator(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    if (req->cmd == 0) {  // CreateLibraryApplet
        ipc_return_object(resp, service_new("ILibraryAppletAccessor", library_applet_accessor, NULL));
        return;
    }
    if (req->cmd == 10 || req->cmd == 11) {  // CreateStorage / CreateTransferMemoryStorage(int64_t size)
        int64_t sz = (req->data && req->data_size >= 8) ? IN(int64_t, 0) : 0;
        if (sz < 0 || sz > (16ll << 20)) {
            resp->result = MAKE_RESULT(128, 1);
            return;
        }
        ipc_return_object(resp, new_am_storage(NULL, sz ? (uint64_t)sz : 1));
        return;
    }
    UNHANDLED("ILibraryAppletCreator");
}

static void audio_controller(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0:  // SetExpectedMasterVolume
    case 1:  // SetMainAppletExpectedMasterVolume
    case 2:  // SetLibraryAppletExpectedMasterVolume
    case 3:  // ChangeMainAppletMasterVolume
    case 4:  // SetTransparentVolumeRate
        resp->result = 0;
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

static void display_controller(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0:  // UpdateLastForegroundCaptureImage
    case 1:  // UpdateCallerAppletCaptureImage
    case 2:  // GetLastForegroundCaptureImage
    case 5:  // GetLastForegroundCaptureImageEx
    case 6:  // GetLastApplicationCaptureImageEx
    case 7:  // GetCallerAppletCaptureImageEx
        resp->result = 0;
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

static void process_winding_controller(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0:  // GetLaunchReason
        OUT(uint32_t, 0) = 0;
        resp_size(resp, 4);
        break;
    case 11:  // OpenCallingLibraryApplet
    case 21:  // PushContext
    case 22:  // PopContext
    case 23:  // CancelWindingReservation
    case 30:  // WindAndDoReserved
    case 40:  // ReserveToStartAndWaitAndUnwindThis
    case 41:  // ReserveToStartAndWait
        resp->result = 0;
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

static void debug_functions(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0:   // NotifyMessageToHomeMenuForDebug
    case 10:  // OpenMainApplication
    case 20:  // PerformSystemButtonPressing
    case 30:  // InvalidateTransitionLayer
        resp->result = 0;
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

static void application_proxy(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    static const struct { int cmd; const char *name; ServiceHandler h; } subs[] = {
        {0, "ICommonStateGetter", common_state_getter},
        {1, "ISelfController", self_controller},
        {2, "IWindowController", window_controller},
        {3, "IAudioController", audio_controller},
        {4, "IDisplayController", display_controller},
        {10, "IProcessWindingController", process_winding_controller},
        {11, "ILibraryAppletCreator", library_applet_creator},
        {20, "IApplicationFunctions", application_functions},
        {1000, "IDebugFunctions", debug_functions},
    };
    for (unsigned i = 0; i < sizeof subs / sizeof *subs; i++) {
        if (subs[i].cmd == (int)req->cmd) {
            ipc_return_object(resp, service_new(subs[i].name, subs[i].h, NULL));
            return;
        }
    }
    UNHANDLED("IApplicationProxy");
}

SERVICE("appletOE", applet_oe) {
    (void)s;
    am_init_once();
    if (req->cmd == 0) ipc_return_object(resp, service_new("IApplicationProxy", application_proxy, NULL));
    else UNHANDLED("appletOE");
}

// ------------------------------------------------------------------ apm
static void apm_session(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0:  // SetPerformanceConfiguration(u32 mode, u32 config)
        if (req->data && req->data_size >= 8) g_apm_perf_config = IN(uint32_t, 4);
        break;
    case 1:  // GetPerformanceConfiguration
        OUT(uint32_t, 0) = g_apm_perf_config;
        resp_size(resp, 4);
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

SERVICE("apm", apm) {
    (void)s;
    if (req->cmd == 0) ipc_return_object(resp, service_new("apm:ISession", apm_session, NULL));
    else if (req->cmd == 1) { OUT(uint32_t, 0) = 1; resp_size(resp, 4); }
}

// ------------------------------------------------------------------ lm (guest log output)
static void lm_logger(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    if (req->cmd != 0) {
        resp->result = MAKE_RESULT(128, 1);
        return;
    }
    IpcBuf *b = in_buf(req, 0);
    if (!b || !b->addr || b->size < 0x18) {
        resp->result = MAKE_RESULT(128, 1);
        return;
    }
    // Log packets are TLV chunks after a 0x18-byte header; print the string chunks.
    const uint8_t *p = (const uint8_t *)(uintptr_t)b->addr, *end = p + b->size;
    p += 0x18;
    char line[1024];
    int n = 0;
    while (p + 2 <= end) {
        uint8_t key = p[0], len = p[1];
        p += 2;
        if (p + len > end) break;
        if (key == 2 || key == 4 || key == 5 || key == 6 || key == 7) {  // message, file, function, module, thread
            n += snprintf(line + n, sizeof line - n, "%s%.*s", n ? " | " : "", len, (const char *)p);
            if (n >= (int)sizeof line) break;
        }
        p += len;
    }
    if (n) LOG("[lm] %s\n", line);
}

SERVICE("lm", lm) {
    (void)s;
    if (req->cmd == 0) ipc_return_object(resp, service_new("lm:ILogger", lm_logger, NULL));
}

// ------------------------------------------------------------------ time:u
static int64_t monotonic_seconds(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) return (int64_t)ts.tv_sec;
    return (int64_t)time(NULL);
}

static void time_system_clock(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0:  // GetCurrentTime -> s64 posix_time
        OUT(int64_t, 0) = (int64_t)time(NULL);
        resp_size(resp, 8);
        break;
    case 2:  // GetSystemClockContext -> 0x20 bytes (offset + SteadyClockTimePoint)
        memset(resp->data, 0, 0x20);
        OUT(int64_t, 0) = 0;
        OUT(int64_t, 8) = monotonic_seconds();
        resp_size(resp, 0x20);
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

static void time_steady_clock(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0:  // GetCurrentTimePoint -> 0x18 bytes (s64 time_point + 16-byte clock_source_id)
        memset(resp->data, 0, 0x18);
        OUT(int64_t, 0) = monotonic_seconds();
        resp_size(resp, 0x18);
        break;
    case 2:  // GetTestOffset
        OUT(int64_t, 0) = 0;
        resp_size(resp, 8);
        break;
    case 3:  // SetTestOffset
        resp->result = 0;
        break;
    case 100:  // GetRtcValue
        OUT(int64_t, 0) = (int64_t)time(NULL);
        resp_size(resp, 8);
        break;
    case 101:  // IsRtcResetDetected
        OUT(uint8_t, 0) = 0;
        resp_size(resp, 1);
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

// t as calendar time, in the host's zone or UTC, with the zone's short name and offset from UTC in seconds
static bool calendar_time(time_t t, bool local, struct tm *out, char zone[8], int32_t *offset) {
    snprintf(zone, 8, "UTC");
    *offset = 0;
#ifdef _WIN32
    if ((local ? localtime_s(out, &t) : gmtime_s(out, &t)) != 0) return false;
    if (local) {  // (Windows has only long zone names: "+0530", as zones without a short name have elsewhere)
        struct tm utc = *out;
        *offset = (int32_t)(_mkgmtime(&utc) - t);
        int m = abs(*offset) / 60;
        if (m) snprintf(zone, 8, "%c%02d%02d", *offset < 0 ? '-' : '+', m / 60 % 100, m % 60);
    }
#else
    if (!(local ? localtime_r(&t, out) : gmtime_r(&t, out))) return false;
    if (local) {
        if (out->tm_zone) snprintf(zone, 8, "%s", out->tm_zone);
        *offset = (int32_t)out->tm_gmtoff;
    }
#endif
    return true;
}

static void fill_calendar_reply(IpcResp *resp, int64_t posix_time, bool use_local) {
    struct tm tm_buf, *tm_ptr = &tm_buf;
    char zone[8];
    int32_t offset;
    if (!calendar_time((time_t)posix_time, use_local, tm_ptr, zone, &offset)) {
        resp->result = MAKE_RESULT(116, 102);
        return;
    }
    memset(resp->data, 0, 0x20);
    // CalendarTime (8 bytes): year(u16), month(u8, 1-12), day(u8, 1-31), hour(u8), min(u8), sec(u8), pad(u8)
    OUT(uint16_t, 0) = (uint16_t)(tm_ptr->tm_year + 1900);
    OUT(uint8_t, 2) = (uint8_t)(tm_ptr->tm_mon + 1);
    OUT(uint8_t, 3) = (uint8_t)tm_ptr->tm_mday;
    OUT(uint8_t, 4) = (uint8_t)tm_ptr->tm_hour;
    OUT(uint8_t, 5) = (uint8_t)tm_ptr->tm_min;
    OUT(uint8_t, 6) = (uint8_t)tm_ptr->tm_sec;
    // CalendarAdditionalInfo (0x18 bytes at offset 8): tm_wday(u32), tm_yday(u32), tz_name[8], is_dst(u32), utc_offset(s32)
    OUT(uint32_t, 8) = (uint32_t)tm_ptr->tm_wday;
    OUT(uint32_t, 12) = (uint32_t)tm_ptr->tm_yday;
    memcpy(resp->data + 16, zone, 8);
    OUT(uint32_t, 24) = (uint32_t)(tm_ptr->tm_isdst > 0 ? 1 : 0);
    OUT(int32_t, 28) = offset;
    resp_size(resp, 0x20);
}

static void time_zone_service(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0:  // GetDeviceLocationName -> 0x24 bytes
        memset(resp->data, 0, 0x24);
        snprintf((char *)resp->data, 0x24, "%s", "UTC");
        resp_size(resp, 0x24);
        break;
    case 2:  // GetTotalLocationNameCount -> s32
        OUT(int32_t, 0) = 1;
        resp_size(resp, 4);
        break;
    case 3: {  // LoadLocationNameList(s32 index) -> s32 count + B: LocationName[0x24]
        IpcBuf *b = out_buf(req, 0);
        if (!b || !b->addr || b->size < 0x24) {
            resp->result = MAKE_RESULT(128, 1);
            break;
        }
        uint8_t name[0x24] = {0};
        snprintf((char *)name, sizeof name, "%s", "UTC");
        memcpy((void *)(uintptr_t)b->addr, name, sizeof name);
        OUT(int32_t, 0) = 1;
        resp_size(resp, 4);
        break;
    }
    case 100:  // ToCalendarTime
    case 101: {  // ToCalendarTimeWithMyRule
        int64_t pt = (req->data && req->data_size >= 8) ? IN(int64_t, 0) : (int64_t)time(NULL);
        fill_calendar_reply(resp, pt, req->cmd == 101);
        break;
    }
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

static void time_u_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0:  // GetStandardUserSystemClock
    case 1:  // GetStandardNetworkSystemClock
    case 4:  // GetStandardLocalSystemClock
        ipc_return_object(resp, service_new("ISystemClock", time_system_clock, NULL));
        break;
    case 2:  // GetStandardSteadyClock
        ipc_return_object(resp, service_new("ISteadyClock", time_steady_clock, NULL));
        break;
    case 3:  // GetTimeZoneService
        ipc_return_object(resp, service_new("ITimeZoneService", time_zone_service, NULL));
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

SERVICE("time:u", time_u_service) { time_u_impl(s, req, resp); }
SERVICE("time:a", time_a_service) { time_u_impl(s, req, resp); }
SERVICE("time:s", time_s_service) { time_u_impl(s, req, resp); }

// ------------------------------------------------------------------ nifm:u
#define NIFM_NO_NETWORK MAKE_RESULT(110, 112)

static void nifm_general_service(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 1:  // GetClientId
        OUT(uint32_t, 0) = 1;
        resp_size(resp, 4);
        break;
    case 12:  // GetCurrentNetworkProfile
    case 15:  // GetCurrentIpAddress
        resp->result = NIFM_NO_NETWORK;
        break;
    case 18:  // GetInternetConnectionStatus -> type(u8), wifi_strength(u8), state(u8)
        OUT(uint32_t, 0) = 0;
        resp_size(resp, 4);
        break;
    case 21:  // IsAnyInternetRequestAccepted
        OUT(uint8_t, 0) = 0;
        resp_size(resp, 1);
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

SERVICE("nifm:u", nifm_u_service) {
    (void)s;
    switch (req->cmd) {
    case 4:  // CreateGeneralServiceOld
    case 5:  // CreateGeneralService
        ipc_return_object(resp, service_new("IGeneralService", nifm_general_service, NULL));
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

// ------------------------------------------------------------------ bsd:u
#define BSD_ENETDOWN 50
#define BSD_EBADF    9

SERVICE("bsd:u", bsd_u_service) {
    (void)s;
    switch (req->cmd) {
    case 0:  // RegisterClient
        OUT(int32_t, 0) = 0;
        resp_size(resp, 4);
        break;
    case 1:  // StartMonitoring
        resp->result = 0;
        break;
    case 2:  // Socket -> ret=-1, bsd_errno=ENETDOWN
        OUT(int32_t, 0) = -1;
        OUT(int32_t, 4) = BSD_ENETDOWN;
        resp_size(resp, 8);
        break;
    case 26:  // Close -> ret=-1, bsd_errno=EBADF
        OUT(int32_t, 0) = -1;
        OUT(int32_t, 4) = BSD_EBADF;
        resp_size(resp, 8);
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}
