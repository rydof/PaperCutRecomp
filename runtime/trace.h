// Boot probe tracing: env/build-flag gated ring buffer, running counters, deterministic tick clock.
// Add-only: no recompiler/lifter logic depends on this header.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

// Set -DPAPERCUT_TRACE=0 to compile every hook out; PAPERCUT_TRACE=1 in the environment enables it at runtime.
#ifndef PAPERCUT_TRACE
#define PAPERCUT_TRACE 1
#endif
#ifndef PAPERCUT_TRACE_RING_DEFAULT
#define PAPERCUT_TRACE_RING_DEFAULT 256
#endif

#if PAPERCUT_TRACE
void trace_init(void);                 // call once, before guest threads start
bool trace_enabled(void);
uint64_t trace_tick(void);             // advances once per recorded event, never by wall time
void trace_set_context(uint64_t tid, uint64_t pc, const char *symbol_or_offset);
void trace_set_symbolizer(const char *(*fn)(uint64_t addr, uint64_t *offset));
bool trace_stage_reached(const char *name);
bool trace_fault_recorded(void);
void trace_milestone(const char *name);
void trace_ipc(const char *service, uint32_t cmd, uint32_t result, bool stub);
void trace_stub(const char *kind, const char *name);
void trace_svc(uint32_t imm, uint32_t result, bool stub);
void trace_thread(uint64_t tid, uint64_t pc, bool create, uint64_t entry);
void trace_wait(const char *kind);     // mutex / event / condvar / arbiter
void trace_mem(uint64_t addr, uint64_t size, const char *what);
void trace_fault(const char *type, uint64_t addr, const uint64_t *regs, size_t nregs,
                 const char *code_context);
// Structured runtime-layer diagnostic note. Use this instead of temporary prints in generated code: the probe
// report carries it in last_events, and the event never changes failure identity (fingerprint).
void trace_note(const char *name, uint64_t v0, uint64_t v1, const char *detail);
void trace_function(uint64_t pc);      // distinct-function counter only (no ring event)
void trace_dump_json(FILE *out);       // compact, stable field order
void trace_dump_to_path(void);         // PAPERCUT_TRACE_OUT, if set
void trace_wait_prof_record(const char *kind, uint64_t tag, uint64_t ns);
void trace_wait_prof_dump(FILE *out);
uint64_t trace_frame_wait_ns_reset(void);
void trace_wait_ns_add(uint64_t ns);
#else
static inline void trace_init(void) {}
static inline bool trace_enabled(void) { return false; }
static inline uint64_t trace_tick(void) { return 0; }
static inline void trace_set_context(uint64_t tid, uint64_t pc, const char *sym) {
    (void)tid; (void)pc; (void)sym;
}
static inline void trace_set_symbolizer(const char *(*fn)(uint64_t, uint64_t *)) { (void)fn; }
static inline bool trace_stage_reached(const char *name) { (void)name; return false; }
static inline bool trace_fault_recorded(void) { return false; }
static inline void trace_milestone(const char *n) { (void)n; }
static inline void trace_ipc(const char *s, uint32_t c, uint32_t r, bool b) { (void)s; (void)c; (void)r; (void)b; }
static inline void trace_stub(const char *k, const char *n) { (void)k; (void)n; }
static inline void trace_svc(uint32_t i, uint32_t r, bool b) { (void)i; (void)r; (void)b; }
static inline void trace_thread(uint64_t t, uint64_t p, bool c, uint64_t e) { (void)t; (void)p; (void)c; (void)e; }
static inline void trace_wait(const char *k) { (void)k; }
static inline void trace_mem(uint64_t a, uint64_t s, const char *w) { (void)a; (void)s; (void)w; }
static inline void trace_fault(const char *t, uint64_t a, const uint64_t *r, size_t n, const char *c) {
    (void)t; (void)a; (void)r; (void)n; (void)c;
}
static inline void trace_note(const char *n, uint64_t a, uint64_t b, const char *d) {
    (void)n; (void)a; (void)b; (void)d;
}
static inline void trace_function(uint64_t p) { (void)p; }
static inline void trace_dump_json(FILE *f) { fputs("{\"enabled\":false,\"events\":[]}", f); }
static inline void trace_dump_to_path(void) {}
static inline void trace_wait_prof_record(const char *k, uint64_t t, uint64_t ns) { (void)k; (void)t; (void)ns; }
static inline void trace_wait_prof_dump(FILE *f) { (void)f; }
static inline uint64_t trace_frame_wait_ns_reset(void) { return 0; }
static inline void trace_wait_ns_add(uint64_t ns) { (void)ns; }
#endif
