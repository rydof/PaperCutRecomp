// Runtime-internal declarations.
#pragma once
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>

#include "cpu.h"
#include "platform.h"

#ifdef __cplusplus
extern "C" {
#endif

// One line = one write. stderr is unbuffered (so nothing is lost in a crash), and fprintf on an unbuffered stream
// writes every piece of the format on its own; on Windows that cost ~2 ms per piece, so the fps line stalled the
// render thread for ~55 ms every interval. Format into a buffer first and write it once.
#include <stdarg.h>
static inline void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static inline void rt_log(const char *fmt, ...) {
    char buf[8192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof buf) n = (int)sizeof buf - 1;  // (cut off, never longer than one line in practice)
    fwrite(buf, 1, (size_t)n, stderr);
}
#define LOG(...) rt_log(__VA_ARGS__)
#define FATAL(...) (fprintf(stderr, "FATAL: " __VA_ARGS__), rt_fatal_trace())

// ---- address space layout (guest addresses == host addresses)
// macOS reserves 0x2_0000_0000-0x70_0000_0000, and guest addresses must fit in 39 bits, so the
// guest lives in a 15.5 GB window at 0x70_0000_0000 claimed at startup (see main.c). It holds the heap at its largest
// (game_memory_mb, HEAP_MAX below); only what the game maps in it is committed.
#define GUEST_LO     0x7000000000ull
#define GUEST_HI     0x73E0000000ull
// The exefs modules (main, subsdk0..9, sdk) sit back to back from MAIN_BASE, main first, as tools/layout.py
// places them; the game code library says where each one is (runtime/gamelib.h). Both bounds: tools/layout.py too.
#define MAIN_BASE    0x7000000000ull
#define MODULES_END  0x7080000000ull
#define HLE_BASE     0x7080000000ull   // fake addresses for host-implemented functions
#define HLE_SIZE     0x0000100000ull
#define TLS_BASE     0x7090000000ull
#define TLS_SIZE     0x0000100000ull
#define HLE_HEAP     0x7092000000ull   // guest-visible memory owned by host code
#define HLE_HEAP_SIZE 0x000E000000ull
#define ALIAS_BASE   0x7100000000ull   // alias region (svcMapMemory targets)
#define ALIAS_SIZE   0x0100000000ull
#define HEAP_BASE    0x7240000000ull
// The heap's limit: 3.25 GB for the game's own 3120 MB heap, more with game_memory_mb (kernel_memory_setup, set once
// at start, before the renderer sizes its view of the heap). At most HEAP_BASE + HEAP_MAX_LARGEST, inside GUEST_HI.
#define HEAP_MAX_CONSOLE 0x00D0000000ull   // 3.25 GB
#define HEAP_MAX_LARGEST 0x0190000000ull   // 6.25 GB: a 6144 MB heap and the same room the game's own has
extern uint64_t g_heap_max;
#define HEAP_MAX     g_heap_max

// ---- loader.c
typedef struct Module {
    const char *name;
    uint64_t base, size;
    uint64_t text_off, text_size, ro_off, ro_size, data_off, data_size;
    uint64_t dynamic, init, fini, init_array, init_array_sz, fini_array, fini_array_sz;
    uint64_t symtab, strtab, nsyms;
} Module;

#define MAX_MODULES 12  // main, subsdk0..9, sdk

extern Module g_modules[MAX_MODULES];  // in load order
extern int g_nmodules;
void loader_load(const char *exefs_dir);  // (again after a reboot: modules are reloaded into wiped memory)
Module *loader_module(const char *name);  // NULL if the game has no such module
uint64_t loader_find_symbol(const char *name);
uint64_t loader_find_symbol_in(const char *module, const char *name);  // an export of that module only
const char *loader_symbol_at(uint64_t addr, uint64_t *offset);

// ---- dispatch.c
typedef void (*HostFn)(Cpu *c);
GuestFn dispatch_lookup(uint64_t addr);
uint64_t hle_register(const char *name, HostFn fn);  // returns fake guest address
HostFn hle_lookup_impl(const char *name);
void hle_override(uint64_t guest_addr, HostFn fn, const char *name);
void rt_fatal_trace(void) __attribute__((noreturn));
extern void (*rt_crash_note)(void);  // (set by the Vulkan recorder) what it was handing the driver, printed by rt_fatal_trace
void crash_handler_install(void);  // per thread (alternate signal stack)

// ---- kernel.c
typedef struct KThread KThread;
void kernel_init(void);
void kernel_stop_threads(void (*idle)(void));  // reboot: unwind every guest thread and join it (idle: called while waiting)
void kernel_reset(void);                       // reboot: empty handle table, memory map, thread list
KThread *kernel_create_main_thread(uint64_t entry, uint64_t stack_size, int prio);
void kernel_run_main(KThread *t, uint64_t x0, uint64_t x1, uint64_t x2, uint64_t x3, uint64_t x4);
uint32_t kernel_current_thread_handle(void);
Cpu *kernel_current_cpu(void);

// ---- ipc.c
typedef struct Service Service;
int ipc_handle_request(Cpu *c, uint32_t handle);
uint32_t ipc_connect_named_port(const char *name);

// ---- services/audio.c
void audout_pump(void);  // host timer: publish due audio buffers and wake the SDK's buffer-event wait

// ---- in-place reboot (main.c): boot again or go back to the start screen without leaving the process
enum { RT_REBOOT_NONE, RT_REBOOT_GAME, RT_REBOOT_TITLE };  // GAME: boot again at once; TITLE: start screen
void rt_request_reboot(int kind);  // any thread; the window loop (ui_run) returns it and main() carries it out
int rt_reboot_requested(void);
extern volatile int g_rt_unwind;   // set while guest threads are being stopped (kernel.c)
void rt_unwind_point(void);        // guest threads: unwind to thread_main if a reboot is stopping them

// Live experiment switches of the guest's threads (cpuopts bits 1024 and 2048, nvn/vulkan/exec.c stage_cpu_publish):
// plain variables, so that the paths they steer read no more than a load. Default off.
extern volatile int g_opt_dispatch_fast;  // dispatch.c: the indirect-call dispatch with the per-thread table (dispatch_fast)
extern volatile int g_opt_cb_unlink;      // nvn/cmdbuf.c: a command buffer leaves the registry in constant time

// ---- synthetic bring-up frame (runtime/frame.c, runtime/ui_synthetic.c)
void frame_reset(unsigned width, unsigned height);
const uint8_t *frame_next(uint64_t *seq);
bool frame_write_ppm(const char *path);
int frame_width(void);
int frame_height(void);
uint64_t frame_count(void);
int ui_run(void);  // host window loop; returns the reboot kind requested
int nvn_vk_ui_run(void);  // ported NVN/Vulkan host loop (runtime/nvn/vulkan/device.c)
bool ui_backend_use_vulkan(void);  // PAPERCUT_NVN_UI selects the real backend; default is the bring-up loop
bool ui_backend_headless_vulkan(void);  // PAPERCUT_VK_HEADLESS: no SDL window/surface, render into an offscreen target
const char *rt_version(void);  // release string used in the Vulkan application/engine name

// A guest-owned GraphicBuffer queued through Binder is captured directly as RGBA; no synthetic pixels are involved.
bool real_frame_write_png(const char *path, const uint8_t *rgba, unsigned width, unsigned height);
// True when sampled pixels from a GPU readback are nonuniform (not a solid clear/boot colour).
bool real_frame_nonuniform(const uint8_t *rgba, unsigned width, unsigned height);


// ---- helpers
void guest_call(Cpu *c, uint64_t addr);   // call guest function at addr (saves/restores x30)
uint64_t guest_sym(const char *name);     // cached loader_find_symbol, fatal if missing
void *hle_alloc(uint64_t size);           // zeroed guest-visible memory (never freed)
extern const char *g_romfs_dir;
extern uint64_t g_program_id;     // from main.npdm's ACI0 (runtime/main.c); 0 before boot
uint64_t fs_aoc_base_id(void);    // add-on content: the base id, and whether index's image is set up (services/fs.c)
bool fs_aoc_present(int index);

// ---- input / controller detection (runtime/hid_sdl.c)
int input_effective_controller_type(void);
const char *input_controller_type_name(int type);
void input_bump_glyph_gen(void);
uint32_t input_glyph_gen(void);
int input_classify_gamepad_ids(int real_type, int type, uint16_t vendor);

#ifdef __cplusplus
}  // extern "C"
#endif
