// Minimal HID setup needed to initialize the guest's Npad service.
#include "../hle.h"
#include "../ipc.h"
#include "../kernel.h"

#define HID_INVALID_COMMAND MAKE_RESULT(2, 6001)

static KSharedMem *g_hid_shared_memory;
static uint32_t g_hid_shared_memory_handle;

RT_ON_RESET(hid_reset) {
    g_hid_shared_memory = NULL;
    g_hid_shared_memory_handle = 0;
}

static void applet_resource_handler(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    if (req->cmd != 0) {
        LOG("[hid] IAppletResource cmd %u unsupported\n", req->cmd);
        resp->result = HID_INVALID_COMMAND;
        return;
    }
    if (!g_hid_shared_memory) {
        g_hid_shared_memory = kernel_create_shared_memory(0x40000, NULL, &g_hid_shared_memory_handle);
        if (!g_hid_shared_memory) { resp->result = MAKE_RESULT(2, 2); return; }
    }
    resp->copy_handles[resp->ncopy++] = g_hid_shared_memory_handle;
}

static void hid_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    if (req->cmd == 0) {
        ipc_return_object(resp, service_new("IAppletResource", applet_resource_handler, NULL));
        return;
    }
    if (req->cmd == 1) {  // ActivateDebugPad; no debug-pad input backend is exposed.
        return;
    }
    if (req->cmd == 100 || req->cmd == 102) {  // Set Npad style/id types; host input remains disabled.
        return;
    }
    if (req->cmd == 103) {  // ActivateNpad: initialization succeeds; input state remains empty.
        LOG("[hid] ActivateNpad accepted (no host input backend)\n");
        return;
    }
    if (req->cmd == 120) {  // SetNpadJoyHoldType: accept the host's default; there is no controller backend.
        return;
    }
    LOG("[hid] cmd %u unsupported\n", req->cmd);
    resp->result = HID_INVALID_COMMAND;
}

Service *hid_service_new(void) { return service_new("hid", hid_impl, NULL); }

SERVICE("hid", hid_service_handler) {
    hid_impl(s, req, resp);
}
