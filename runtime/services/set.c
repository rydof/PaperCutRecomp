// Minimal HLE for the `set` service.
#include <string.h>

#include "../hle.h"
#include "../ipc.h"

static const char language_codes[][8] = {
    "ja", "en-US", "fr", "de", "it", "es", "zh-CN", "ko", "nl", "pt", "ru", "zh-TW", "en-GB", "fr-CA", "es-419",
    "zh-Hans", "zh-Hant", "pt-BR",
};
#define LANGUAGE_CODE_COUNT (sizeof language_codes / sizeof language_codes[0])
#define AVAILABLE_CODE_COUNT 15u

void set_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0: {  // GetLanguageCode -> u64 (8-byte LanguageCode)
        uint64_t code = 0;
        memcpy(&code, language_codes[1], sizeof code);  // "en-US"
        OUT(uint64_t, 0) = code;
        resp_size(resp, 8);
        break;
    }
    case 1: {  // GetAvailableLanguageCodes
        if (!req->nc || !req->c[0].addr) {
            resp_size(resp, 0x40);
            return;
        }
        // IPC C-buffer descriptors store the byte size; each LanguageCode is 8 bytes.
        uint32_t count = (uint32_t)(req->c[0].size / 8);
        if (count > AVAILABLE_CODE_COUNT) count = AVAILABLE_CODE_COUNT;
        uint8_t *out = (uint8_t *)(uintptr_t)req->c[0].addr;
        for (uint32_t i = 0; i < count; i++) memcpy(out + i * 8, language_codes[i], 8);
        OUT(uint32_t, 0) = count;
        resp_size(resp, 4);
        break;
    }
    case 2:  // GetAvailableLanguageCodeCount
        OUT(uint32_t, 0) = AVAILABLE_CODE_COUNT;
        resp_size(resp, 4);
        break;
    default:
        resp->result = MAKE_RESULT(128, 1);
        break;
    }
}

SERVICE("set", set_handler) { set_impl(s, req, resp); }
