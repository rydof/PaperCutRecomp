#include "hle.h"
#include "ipc.h"
#include "trace.h"

#define VI_INVALID_ARGUMENT MAKE_RESULT(2, 6001)

typedef struct {
    uint32_t data_size;
    uint32_t data_offset;
    uint32_t objects_size;
    uint32_t objects_offset;
} ViParcelHeader;

// NativeWindow payload carried inside an Android Parcel by VI's OpenLayer response.
typedef struct {
    uint32_t magic;
    uint32_t process_id;
    uint64_t producer_binder_id;
    uint32_t reserved[2];
    char binder_service[8];
    uint32_t tail[2];
} ViNativeWindow;

_Static_assert(sizeof(ViParcelHeader) == 16, "VI parcel header size");
_Static_assert(sizeof(ViNativeWindow) == 0x28, "VI native window size");

static bool is_default_display(const IpcReq *req) {
    return req->data_size >= 8 && memcmp(req->data, "Default", 8) == 0;
}

static void vi_display_handler(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    LOG("[vi] display cmd %u\n", req->cmd);
    resp->result = 0;
    switch (req->cmd) {
    case 1010: {  // OpenDisplay(DisplayName) -> DisplayId
        if (!is_default_display(req)) { resp->result = VI_INVALID_ARGUMENT; break; }
        OUT(uint64_t, 0) = 1;
        resp_size(resp, sizeof(uint64_t));
        break;
    }
    case 2020: {  // OpenLayer -> NativeWindow Parcel in B buffer, then its byte size
        if (req->data_size < 0x50 || !is_default_display(req)) {
            resp->result = VI_INVALID_ARGUMENT;
            break;
        }
        IpcBuf *out = out_buf(req, 0);
        const uint64_t parcel_size = sizeof(ViParcelHeader) + sizeof(ViNativeWindow) + sizeof(uint32_t);
        if (!out || !out->addr || out->size < parcel_size) {
            resp->result = VI_INVALID_ARGUMENT;
            break;
        }

        const ViParcelHeader header = {
            .data_size = sizeof(ViNativeWindow),
            .data_offset = sizeof(ViParcelHeader),
            .objects_size = sizeof(uint32_t),
            .objects_offset = sizeof(ViParcelHeader) + sizeof(ViNativeWindow),
        };
        const ViNativeWindow window = {
            .magic = 2,
            .process_id = 1,
            .producer_binder_id = 1,
            .binder_service = {'d', 'i', 's', 'p', 'd', 'r', 'v', '\0'},
        };
        const uint32_t object_offset = 0;
#if PAPERCUT_TRACE
        KThread *t = kernel_current_thread();
        trace_set_context(t ? t->id : 0, t ? t->cpu.pc : 0, NULL);
        trace_milestone("first_gpu_init");
#endif
        uint8_t *dst = (uint8_t *)(uintptr_t)out->addr;
        memcpy(dst, &header, sizeof header);
        memcpy(dst + header.data_offset, &window, sizeof window);
        memcpy(dst + header.objects_offset, &object_offset, sizeof object_offset);
        OUT(uint64_t, 0) = parcel_size;
        resp_size(resp, sizeof(uint64_t));
        break;
    }
    case 0:  // GetDisplayHandle
        OUT(uint64_t, 0) = 1;
        resp_size(resp, sizeof(uint64_t));
        break;
    case 1:  // GetDisplayLogicalResolution
    case 2:  // GetDisplayResolution
        OUT(uint32_t, 0) = 1280;
        OUT(uint32_t, 4) = 720;
        resp_size(resp, 8);
        break;
    case 3:  // GetDisplayMode
        OUT(uint32_t, 0) = 0;
        resp_size(resp, sizeof(uint32_t));
        break;
    default:
        LOG("[vi] display cmd %u (stub)\n", req->cmd);
        resp_size(resp, 0x40);
        break;
    }
}

static void vi_m_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 1:  // GetDisplayService
    case 2:  // GetDisplayServiceWithProxyNameExchange
        LOG("[vi] GetDisplayService\n");
        ipc_return_object(resp, service_new("IApplicationDisplayService", vi_display_handler, NULL));
        break;
    default:
        LOG("[vi] vi:m cmd %u (stub)\n", req->cmd);
        resp->result = 0;
        resp_size(resp, 0x40);
        break;
    }
}

Service *vi_manager_service_new(void) { return service_new("vi:m", vi_m_impl, NULL); }

SERVICE("vi:m", vi_m_handler) {
    vi_m_impl(s, req, resp);
}

SERVICE("vi:u", vi_u_handler) {
    (void)s;
    LOG("[vi] vi:u cmd %u (stub)\n", req->cmd);
    resp->result = 0;
    resp_size(resp, 0x40);
}

SERVICE("vi:s", vi_s_handler) {
    (void)s;
    LOG("[vi] vi:s cmd %u (stub)\n", req->cmd);
    resp->result = 0;
    resp_size(resp, 0x40);
}
