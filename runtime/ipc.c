// IPC message parsing/serialization and session management.
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "hle.h"
#include "ipc.h"
#include "trace.h"

#ifdef __APPLE__
extern const ServiceDef __start_services[] __asm__("section$start$__DATA$__services");
extern const ServiceDef __stop_services[] __asm__("section$end$__DATA$__services");
#elif defined(__linux__)
extern const ServiceDef __start_services[], __stop_services[];  // (ELF: defined by the linker)
#else
// PE/COFF: .svc$a < .svc$m (entries, ipc.h) < .svc$z (the linker sorts by the text after '$')
__attribute__((section(".svc$a"), used)) static const ServiceDef __start_services[1];
__attribute__((section(".svc$z"), used)) static const ServiceDef __stop_services[1];
#endif

static void trace_hex(char *out, size_t out_size, size_t *used, const uint8_t *data, size_t size) {
    size_t n = size < 16 ? size : 16;
    for (size_t i = 0; i < n && *used < out_size; i++) {
        int wrote = snprintf(out + *used, out_size - *used, "%02x", data[i]);
        if (wrote > 0) *used += (size_t)wrote;
    }
    if (size > n && *used < out_size) {
        int wrote = snprintf(out + *used, out_size - *used, "(+%zuB)", size - n);
        if (wrote > 0) *used += (size_t)wrote;
    }
}

size_t ipc_format_nvdrv_stub_trace(char *out, size_t out_size, const IpcReq *req, const IpcResp *resp) {
    size_t used = 0;
    if (!out_size) return 0;
    out[0] = 0;
#define APPEND(...)                                                                                           \
    do {                                                                                                      \
        if (used < out_size) {                                                                                \
            int wrote = snprintf(out + used, out_size - used, __VA_ARGS__);                                  \
            if (wrote > 0) used += (size_t)wrote;                                                             \
        }                                                                                                     \
    } while (0)
    APPEND("cmd=%u result=%u data=%uB x=[", req->cmd, resp->result, req->data_size);
    const IpcBuf *groups[] = {req->x, req->a, req->b, req->c};
    const int counts[] = {req->nx, req->na, req->nb, req->nc};
    const char *names[] = {" a=[", " b=[", " c=["};
    for (int g = 0; g < 4; g++) {
        int count = counts[g] < 0 ? 0 : counts[g] > 8 ? 8 : counts[g];
        for (int i = 0; i < count; i++) APPEND("%s%llx", i ? "," : "", (unsigned long long)groups[g][i].size);
        APPEND("]%s", g < 3 ? names[g] : "");
    }
    APPEND(" request=");
    trace_hex(out, out_size, &used, req->data, req->data_size);
    APPEND(" cmif=");
    trace_hex(out, out_size, &used, resp->data, resp->data_size);
#undef APPEND
    return used;
}

// TEMPORARY LOCAL-ONLY DIAGNOSTIC (reverted before commit): bounded descriptor dump for nvdrv bring-up.
static void nvdrv_dump_buf(const char *label, const IpcBuf *b) {
    if (!b || !b->size || b->addr < GUEST_LO || b->addr >= GUEST_HI || b->size > GUEST_HI - b->addr) return;
    const uint8_t *p = (const uint8_t *)(uintptr_t)b->addr;
    size_t n = b->size < 0xb0 ? (size_t)b->size : 0xb0;
    fprintf(stderr, "[nvdbg] %s addr=%llx size=%llx words:\n", label, (unsigned long long)b->addr,
            (unsigned long long)b->size);
    for (size_t i = 0; i < n; i += 8) {
        fprintf(stderr, "  +%03zx:", i);
        for (size_t j = i; j < i + 8 && j < n; j += 4) {
            uint32_t w;
            memcpy(&w, p + j, 4);
            fprintf(stderr, " %08x", w);
        }
        fprintf(stderr, "\n");
    }
}

// One IPC observation per completed request, with the service's stub bit and the guest caller's PC.
static uint32_t finish_ipc(Service *s, uint32_t cmd, uint32_t result) {
    KThread *t = kernel_current_thread();
    trace_set_context(t ? t->id : 0, t ? t->cpu.pc : 0, NULL);
    trace_ipc(s ? s->name : "?", cmd, result, s && s->stub);
    return result;
}

static void stub_handler(Service *s, IpcReq *req, IpcResp *resp) {
    resp->result = 0;
    resp_size(resp, 0x40);  // zeroed outputs
    if (!strcmp(s->name, "nvdrv") && getenv("PAPERCUT_NVDRV_DUMP")) {
        LOG("[nvdbg] cmd=%u scalar:", req->cmd);
        for (uint32_t i = 0; i < req->data_size && i < 32; i++) LOG(" %02x", req->data[i]);
        LOG("\n");
        for (int i = 0; i < req->nx; i++) nvdrv_dump_buf("x", &req->x[i]);
        for (int i = 0; i < req->na; i++) nvdrv_dump_buf("a", &req->a[i]);
        for (int i = 0; i < req->nb; i++) nvdrv_dump_buf("b", &req->b[i]);
        for (int i = 0; i < req->nc; i++) nvdrv_dump_buf("c", &req->c[i]);
        for (int i = 0; i < req->nc; i++) {
            if (req->c[i].size < 8 || req->c[i].addr < GUEST_LO || req->c[i].addr >= GUEST_HI) continue;
            uint64_t inner;
            memcpy(&inner, (const void *)(uintptr_t)req->c[i].addr, 8);  // word0 is a size, word2 the pointer
            uint64_t ptr;
            if (req->c[i].size >= 16) memcpy(&ptr, (const void *)(uintptr_t)(req->c[i].addr + 8), 8);
            if (ptr >= GUEST_LO && ptr < GUEST_HI) {
                IpcBuf b = {.addr = ptr, .size = 0xa0};
                nvdrv_dump_buf("inner", &b);
            }
        }
    }
    if (!strcmp(s->name, "nvdrv")) {
        char trace[512];
        ipc_format_nvdrv_stub_trace(trace, sizeof trace, req, resp);
        LOG("[ipc] STUB %s %s\n", s->name, trace);
    } else {
        LOG("[ipc] STUB %s cmd %u (in %u bytes, x%d a%d b%d c%d) -> ok\n", s->name, req->cmd, req->data_size,
            req->nx, req->na, req->nb, req->nc);
    }
}

Service *service_new(const char *name, ServiceHandler h, void *state) {
    Service *s = calloc(1, sizeof *s);
    s->name = strdup(name);
    s->handler = h;
    s->state = state;
    return s;
}

Service *service_lookup(const char *name) {
    const ServiceDef *start = __start_services, *stop = __stop_services;
    __asm__("" : "+r"(start), "+r"(stop));  // separate objects: keep the compiler from reasoning about them
    for (const ServiceDef *d = start; d < stop; d++)
        if (d->name && !strcmp(d->name, name)) return service_new(name, d->handler, NULL);
    LOG("[ipc] no HLE implementation for service '%s', using logging stub\n", name);
    Service *s = service_new(name, stub_handler, NULL);
    s->stub = true;
    return s;
}

void ipc_return_object(IpcResp *resp, Service *s) { resp->objects[resp->nobjects++] = s; }

// Guest threads send requests at the same time, with no kernel lock held (SendSyncRequest), and the clones of a domain
// session share its object table: the table's slots and the services' reference counts change under this lock. Two
// objects made at once could take the same free slot, and closing one then left the other "missing" (Steam Deck,
// Continue: the game's resource loading stopped on the failed request). Handlers run without it.
static pthread_mutex_t g_domain_lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t session_new(Service *s) {
    KSession *k = calloc(1, sizeof *k);
    k->obj.type = KOBJ_SESSION;
    k->svc = s;
    pthread_mutex_lock(&g_domain_lock);
    s->refs++;
    pthread_mutex_unlock(&g_domain_lock);
    return kernel_new_handle(&k->obj);
}

// (caller holds g_domain_lock) -> the service to close once the lock is released (its last holder went), or NULL
static Service *service_release(Service *s) {
    return s && --s->refs == 0 && s->on_close ? s : NULL;
}

uint32_t ipc_connect_named_port(const char *name) {
    if (!strcmp(name, "sm:")) return session_new(service_lookup("sm:"));
    LOG("[ipc] ConnectToNamedPort('%s') unsupported\n", name);
    return 0;
}

// ------------------------------------------------------------------ sm:
SERVICE("sm:", sm_handler) {
    (void)s;
    switch (req->cmd) {
    case 0:  // RegisterClient
        break;
    case 1: {  // GetServiceHandle(name)
        char name[9] = {0};
        memcpy(name, req->data, 8);
        LOG("[sm] GetService %s\n", name);
        trace_milestone("first_service_connect");
        ipc_return_object(resp, service_lookup(name));
        break;
    }
    default:
        LOG("[sm] unknown cmd %u\n", req->cmd);
    }
}

// ------------------------------------------------------------------ message codec
static uint64_t buf_addr(const uint32_t *w) {
    return w[1] | ((uint64_t)(w[2] >> 28) << 32) | ((uint64_t)((w[2] >> 2) & 7) << 36);
}

// TIPC (sm: and a few other system services since 12.0.0) replies with the same HIPC header type as
// the request, the handles in the special header, and raw words holding the result followed by the
// outputs: no SFCO header, no 16-byte alignment and no domains.
static int tipc_write_response(uint32_t *msg, uint32_t type, IpcResp *resp) {
    for (int i = 0; i < resp->nobjects; i++) resp->move_handles[resp->nmove++] = session_new(resp->objects[i]);
    memset(msg, 0, 0x100);
    int has_handles = resp->ncopy || resp->nmove;
    uint32_t words = 1 + (resp->data_size + 3) / 4;
    msg[0] = type;
    msg[1] = words | (has_handles ? 0x80000000u : 0);
    uint32_t *q = msg + 2;
    if (has_handles) {
        *q++ = (resp->ncopy << 1) | (resp->nmove << 5);
        for (int i = 0; i < resp->ncopy; i++) *q++ = resp->copy_handles[i];
        for (int i = 0; i < resp->nmove; i++) *q++ = resp->move_handles[i];
    }
    *q++ = resp->result;
    memcpy(q, resp->data, resp->data_size);
    return 0;
}

int ipc_handle_request(Cpu *c, uint32_t handle) {
    KObject *o = handle_get(handle);
    if (!o || o->type != KOBJ_SESSION) {
        LOG("[ipc] SendSyncRequest on bad handle %x\n", handle);
        return finish_ipc(NULL, 0, 0xE401);
    }
    KSession *sess = (KSession *)o;
    uint32_t *msg = (uint32_t *)(uintptr_t)c->tpidrro;
    IpcReq req = {0};
    IpcResp resp = {0};
    req.type = msg[0] & 0xFFFF;
    int nx = (msg[0] >> 16) & 0xF, na = (msg[0] >> 20) & 0xF, nb = (msg[0] >> 24) & 0xF;
    uint32_t raw_words = msg[1] & 0x3FF;
    uint32_t cflags = (msg[1] >> 10) & 0xF;
    uint32_t *p = msg + 2;
    if (msg[1] & 0x80000000u) {
        uint32_t hd = *p++;
        if (hd & 1) { req.pid = p[0] | ((uint64_t)p[1] << 32); p += 2; }
        req.ncopy = (hd >> 1) & 0xF;
        req.nmove = (hd >> 5) & 0xF;
        for (int i = 0; i < req.ncopy; i++) req.copy_handles[i] = *p++;
        for (int i = 0; i < req.nmove; i++) req.move_handles[i] = *p++;
    }
    for (int i = 0; i < nx; i++, p += 2) {
        req.x[i].addr = p[1] | ((uint64_t)((p[0] >> 12) & 0xF) << 32) | ((uint64_t)((p[0] >> 6) & 0x7) << 36);
        req.x[i].size = p[0] >> 16;
    }
    req.nx = nx;
    for (int i = 0; i < na; i++, p += 3) {
        req.a[i].size = p[0] | ((uint64_t)((p[2] >> 24) & 0xF) << 32);
        req.a[i].addr = buf_addr(p);
    }
    req.na = na;
    for (int i = 0; i < nb; i++, p += 3) {
        req.b[i].size = p[0] | ((uint64_t)((p[2] >> 24) & 0xF) << 32);
        req.b[i].addr = buf_addr(p);
    }
    req.nb = nb;
    uint32_t *raw = p;
    // raw data is aligned to 16 bytes relative to the message start
    uint32_t *aligned = (uint32_t *)(((uintptr_t)raw + 15) & ~(uintptr_t)15);
    if (cflags >= 2) {
        uint32_t *cdesc = raw + raw_words;
        int ncd = cflags == 2 ? 1 : (int)cflags - 2;
        for (int i = 0; i < ncd; i++) {
            req.c[i].addr = cdesc[2 * i] | ((uint64_t)(cdesc[2 * i + 1] & 0xFFFF) << 32);
            req.c[i].size = cdesc[2 * i + 1] >> 16;
        }
        req.nc = ncd;
    }

    if (req.type == 2 || req.type == 15) {  // close (CMIF / TIPC)
        LOG("[ipc] close session %s (handle %x)\n", sess->svc->name, handle);
        if (!sess->domain) {  // (a domain's objects stay: closed one by one)
            pthread_mutex_lock(&g_domain_lock);
            Service *last = service_release(sess->svc);
            pthread_mutex_unlock(&g_domain_lock);
            if (last) last->on_close(last);
        }
        return finish_ipc(sess->svc, req.cmd, 0);
    }
    if (req.type >= 16) {  // TIPC: the command is in the type, the raw words are the arguments
        uint32_t r;
        req.cmd = req.type - 16;
        req.data = (const uint8_t *)raw;
        req.data_size = raw_words * 4;
        sess->svc->handler(sess->svc, &req, &resp);
        r = tipc_write_response(msg, req.type, &resp);
        return finish_ipc(sess->svc, req.cmd, r);
    }
    uint8_t *payload = (uint8_t *)aligned;
    bool dom = false;  // response is domain-wrapped
    if (req.type == 4 || req.type == 6) {
        if (sess->domain) {
            dom = true;
            uint8_t dcmd = payload[0];
            uint8_t nin = payload[1];
            uint16_t dsize = *(uint16_t *)(payload + 2);
            req.domain_obj = *(uint32_t *)(payload + 4);
            if (dcmd == 2) {  // close object
                if (req.domain_obj < 256) {
                    pthread_mutex_lock(&g_domain_lock);
                    Service *o = sess->domain->objs[req.domain_obj];
                    sess->domain->objs[req.domain_obj] = NULL;
                    Service *last = service_release(o);
                    pthread_mutex_unlock(&g_domain_lock);
                    if (last) last->on_close(last);
                }
                goto write_response;
            }
            req.ndomain_in = nin;
            for (int i = 0; i < nin; i++) req.domain_in_objs[i] = *(uint32_t *)(payload + 16 + dsize + 4 * i);
            payload += 16;
        }
        if (memcmp(payload, "SFCI", 4)) {
            LOG("[ipc] bad SFCI magic on %s (domain=%d):", sess->svc->name, sess->domain != NULL);
            for (int i = 0; i < 24; i++) LOG(" %08x", msg[i]);
            LOG("\n");
        }
        req.cmd = *(uint32_t *)(payload + 8);
        req.data = payload + 16;
        req.data_size = raw_words * 4 > 32 ? raw_words * 4 - 32 : 0;
        Service *target = sess->svc;
        if (sess->domain) {
            pthread_mutex_lock(&g_domain_lock);
            target = req.domain_obj < 256 ? sess->domain->objs[req.domain_obj] : NULL;
            pthread_mutex_unlock(&g_domain_lock);
            if (!target) {
                LOG("[ipc] domain object %u missing on %s (cmd %u)\n", req.domain_obj, sess->svc->name, req.cmd);
                return finish_ipc(sess->svc, req.cmd, 0xE401);
            }
        }
        if (!strcmp(sess->svc->name, "nvdrv") && req.cmd == 4)
            LOG("[QIPC] QueryEvent lr=%llx fd=%u id=%u nmove=%u\n", (unsigned long long)c->x[30],
                req.data_size >= 4 ? *(const uint32_t *)req.data : 0,
                req.data_size >= 8 ? *(const uint32_t *)(req.data + 4) : 0, resp.nmove);
        target->handler(target, &req, &resp);
        if (!strcmp(sess->svc->name, "nvdrv") && req.cmd == 4)
            LOG("[QIPC] QueryEvent done handle=%x data0=%x\n", resp.nmove ? resp.move_handles[0] : 0,
                resp.data_size >= 4 ? *(const uint32_t *)resp.data : 0);
    } else if (req.type == 5 || req.type == 7) {  // control
        req.cmd = *(uint32_t *)(payload + 8);
        LOG("[ipc] control %u on %s (handle %x)\n", req.cmd, sess->svc->name, handle);
        switch (req.cmd) {
        case 0:  // ConvertCurrentObjectToDomain
            sess->domain = calloc(1, sizeof(Domain));
            sess->domain->objs[1] = sess->svc;
            resp_size(&resp, 4);
            *(uint32_t *)resp.data = 1;
            break;
        case 2: case 4: {  // CloneCurrentObject(Ex)
            uint32_t h = session_new(sess->svc);
            ((KSession *)handle_get(h))->domain = sess->domain;
            resp.move_handles[resp.nmove++] = h;
            break;
        }
        case 3:  // QueryPointerBufferSize
            *(uint16_t *)resp.data = 0x8000;
            resp_size(&resp, 4);
            break;
        default:
            LOG("[ipc] control cmd %u\n", req.cmd);
        }
    } else {
        LOG("[ipc] message type %u\n", req.type);
    }

write_response:;
    // returned objects: domain objects or new sessions
    uint32_t domain_out[8];
    int ndomain_out = 0;
    for (int i = 0; i < resp.nobjects; i++) {
        if (dom) {
            pthread_mutex_lock(&g_domain_lock);
            int id = 1;
            while (id < 256 && sess->domain->objs[id]) id++;
            if (id == 256) FATAL("[ipc] domain of %s full (256 objects)\n", sess->svc->name);
            sess->domain->objs[id] = resp.objects[i];
            resp.objects[i]->refs++;
            pthread_mutex_unlock(&g_domain_lock);
            domain_out[ndomain_out++] = id;
        } else {
            resp.move_handles[resp.nmove++] = session_new(resp.objects[i]);
        }
    }
    memset(msg, 0, 0x100);
    uint32_t *w = msg;
    int has_handles = resp.ncopy || resp.nmove;
    uint32_t payload_words = 4 + (resp.data_size + 3) / 4;   // SFCO header + data
    if (dom) payload_words += 4 + ndomain_out;
    uint32_t raw_size = payload_words + 4;  // + alignment padding
    w[0] = 0;  // type 0 response
    w[1] = raw_size | (has_handles ? 0x80000000u : 0);
    uint32_t *q = w + 2;
    if (has_handles) {
        *q++ = (resp.ncopy << 1) | (resp.nmove << 5);
        for (int i = 0; i < resp.ncopy; i++) *q++ = resp.copy_handles[i];
        for (int i = 0; i < resp.nmove; i++) *q++ = resp.move_handles[i];
    }
    uint32_t *out = (uint32_t *)(((uintptr_t)q + 15) & ~(uintptr_t)15);
    if (dom) {
        out[0] = ndomain_out;
        out += 4;
    }
    memcpy(out, "SFCO", 4);
    out[1] = 0;
    out[2] = resp.result;
    out[3] = 0;
    memcpy(out + 4, resp.data, resp.data_size);
    if (dom)
        for (int i = 0; i < ndomain_out; i++) out[4 + (resp.data_size + 3) / 4 + i] = domain_out[i];
    return finish_ipc(sess->svc, req.cmd, 0);
}
