#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "runtime/ipc.h"

extern void set_impl(Service *s, IpcReq *req, IpcResp *resp);

static uint32_t read_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

int main(void) {
    Service svc = {.name = "set", .handler = set_impl};

    // GetAvailableLanguageCodes (cmd 1): the reply carries the count, and the C buffer receives packed
    // eight-byte language codes. MakeLanguageCode indexes this list; a zeroed list makes the SDK abort.
    uint8_t codes[15 * 8];
    memset(codes, 0xA5, sizeof codes);
    // IPC C descriptors carry an element count; LanguageCode is eight bytes, but size is 15 elements.
    IpcBuf out = {.addr = (uint64_t)(uintptr_t)codes, .size = 15};
    IpcReq req = {.cmd = 1, .c = {out}, .nc = 1};
    IpcResp resp = {0};
    svc.handler(&svc, &req, &resp);

    assert(resp.result == 0);
    assert(resp.data_size >= sizeof(uint32_t));
    assert(read_u32(resp.data) == 15);
    assert(memcmp(codes, "ja\0\0\0\0\0\0", 8) == 0);
    assert(memcmp(codes + 8, "en-US\0\0\0", 8) == 0);
    assert(memcmp(codes + 14 * 8, "es-419\0\0", 8) == 0);

    puts("test_set_service: OK");
    return 0;
}
