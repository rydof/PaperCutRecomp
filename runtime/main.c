// Paper Cut entry: load the generated game library, map the modules, and run nn::init::Start.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#include "dispatch.h"
#include "gamelib.h"
#include "hle.h"
#include "kernel.h"
#include "rt.h"
#include "services/audio.h"
#include "services/fs.h"
#include "trace.h"
#include "compat/settings.h"
#include "ui/launcher.h"

static void run_array(Cpu *c, uint64_t arr, uint64_t size) {
    for (uint64_t i = 0; i < size / 8; i++) {
        uint64_t fn = ((uint64_t *)arr)[i];
        if (fn) guest_call(c, fn);
    }
}

static void module_init(Cpu *c, Module *m) {
    LOG("init %s (DT_INIT %llx, %llu init_array entries)\n", m->name,
        (unsigned long long)m->init, (unsigned long long)(m->init_array_sz / 8));
    if (m->init) guest_call(c, m->init);
    else run_array(c, m->init_array, m->init_array_sz);
}

static void rtld_init_sdk(Cpu *c) { module_init(c, loader_module("sdk")); }
static void rtld_init_main(Cpu *c) {
    for (int i = g_nmodules - 1; i >= 0; i--)
        if (strcmp(g_modules[i].name, "sdk")) module_init(c, &g_modules[i]);
}
static void rtld_fini_main(Cpu *c) {
    (void)c;
    LOG("nnMain returned\n");
}

// Synthetic bring-up UI: publish a deterministic host-owned frame while the guest boot is still being reconstructed.
static void *ui_thread(void *arg) {
    (void)arg;
    if (ui_backend_use_vulkan()) nvn_vk_ui_run();
    else ui_run();
    return NULL;
}

// audout:u publishes completed buffers from host time. The guest's audio thread clears its event before it
// waits, so the service must signal on a later tick rather than from inside the Append IPC reply.
static void *audio_pump_thread(void *arg) {
    (void)arg;
    if (kernel_virtual_time_enabled()) return NULL;
    uint64_t next_dump = 0;
    for (;;) {
        uint64_t now = plat_now_ns();
        if (ENV("PAPERCUT_THREAD_DUMP") && now >= next_dump) {
            kernel_dump_threads();
            next_dump = now + 5000000000ull;
        }
        plat_wait_until_ns(now + 16666667ull);
        audout_pump();
    }
    return NULL;
}

// This SDK exposes the pieces nn::init::Start would call instead of Start itself.
static void papercut_start(Cpu *c) {
    uint64_t f;
    if ((f = loader_find_symbol("nnosInitialize"))) { LOG("call nnosInitialize\n"); guest_call(c, f); }
    module_init(c, loader_module("sdk"));
    if ((f = loader_find_symbol("nninitStartup"))) { LOG("call nninitStartup\n"); guest_call(c, f); }
    for (int i = g_nmodules - 1; i >= 0; i--)
        if (strcmp(g_modules[i].name, "sdk")) module_init(c, &g_modules[i]);
    if ((f = loader_find_symbol("nnMain"))) { LOG("call nnMain\n"); guest_call(c, f); }
    LOG("nnMain returned\n");
}

int main(int argc, char **argv) {
    trace_init();
    if (!getenv("PAPERCUT_NVN_UI")) {
        char exe_path[1024];
        if (plat_exe_path(exe_path, sizeof exe_path)) {
            char *sep = strrchr(exe_path, '/');
            char *bsep = strrchr(exe_path, '\\');
            if (bsep && (!sep || bsep > sep)) sep = bsep;
            if (sep) {
                *sep = '\0';
                char pcgen_probe[1100];
#ifdef _WIN32
                snprintf(pcgen_probe, sizeof pcgen_probe, "%s/pcgen/pcgen.exe", exe_path);
#else
                snprintf(pcgen_probe, sizeof pcgen_probe, "%s/pcgen/pcgen", exe_path);
#endif
                FILE *pf = fopen(pcgen_probe, "rb");
#ifdef __APPLE__
                if (!pf) {
                    snprintf(pcgen_probe, sizeof pcgen_probe, "%s/../Resources/pcgen/pcgen", exe_path);
                    pf = fopen(pcgen_probe, "rb");
                }
#endif
                if (pf) {
                    fclose(pf);
#ifdef _WIN32
                    _putenv_s("PAPERCUT_NVN_UI", "1");
#else
                    setenv("PAPERCUT_NVN_UI", "1", 0);
#endif
                }
            }
        }
    }
    bool force_launcher = false;
    bool skip_launcher = false;
    bool explicit_root = false;
    const char *root = "extracted";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--probe")) {
            puts("papercut --probe: layout-only mode");
            puts("main 0x7000000000 build 93a98177f8bc854f");
            puts("furthest milestone: M1 layout");
            return 0;
        } else if (!strcmp(argv[i], "--launcher")) {
            force_launcher = true;
        } else if (!strcmp(argv[i], "--play") || !strcmp(argv[i], "--no-launcher")) {
            skip_launcher = true;
        } else if (argv[i][0] != '-') {
            root = argv[i];
            explicit_root = true;
        }
    }

    const char *headless_env = getenv("PAPERCUT_VK_HEADLESS");
    const char *vtime_env = getenv("PAPERCUT_VIRTUAL_TIME");
    const char *nvn_ui_env = getenv("PAPERCUT_NVN_UI");
    bool is_headless = (headless_env && strcmp(headless_env, "1") == 0);
    bool is_vtime = (vtime_env && strcmp(vtime_env, "1") == 0);
    bool has_nvn_ui = (nvn_ui_env && strcmp(nvn_ui_env, "1") == 0);

    static char chosen_dir[1024];
    if (is_headless || is_vtime) {
        settings_set_defaults();
    } else {
        settings_load();
        if (!explicit_root && g_settings.game_dir[0]) {
            root = g_settings.game_dir;
        }
        if (force_launcher || (has_nvn_ui && !skip_launcher && g_settings.show_launcher)) {
            if (launcher_run(root, chosen_dir, sizeof chosen_dir) == LAUNCHER_PLAY) {
                if (!getenv("PAPERCUT_NVN_UI")) {
#ifdef _WIN32
                    _putenv_s("PAPERCUT_NVN_UI", "1");
#else
                    setenv("PAPERCUT_NVN_UI", "1", 0);
#endif
                }
            } else {
                return 0;
            }
            if (chosen_dir[0]) {
                root = chosen_dir;
            }
            settings_load();
        }
        if (!getenv("PAPERCUT_AUDIO_DEVICE") && g_settings.audio_device[0]) {
            audio_device_set(g_settings.audio_device);
        }
        audio_volume_set(g_settings.volume);
    }
    char exefs[1024], romfs[1024], npdm_path[1024], why[512];
    snprintf(exefs, sizeof exefs, "%s/exefs", root);
    snprintf(romfs, sizeof romfs, "%s/romfs", root);
    snprintf(npdm_path, sizeof npdm_path, "%s/main.npdm", exefs);

    plat_init();

    if (!ui_backend_use_vulkan()) {
        pthread_t ui;
        if (pthread_create(&ui, NULL, ui_thread, NULL) == 0) pthread_detach(ui);
        else LOG("[frame] failed to start synthetic UI thread\n");
    }

    if (!plat_reserve_guest(GUEST_LO, GUEST_HI)) FATAL("cannot reserve guest address range\n");
    if (!gamelib_load(NULL, why, sizeof why)) FATAL("%s\n", why);
    if (!fs_service_init(romfs, why, sizeof why)) FATAL("cannot open %s: %s\n", romfs, why);
    loader_load(exefs);
    trace_set_symbolizer(loader_symbol_at);
    trace_milestone("loader_done");
    dispatch_init(gamelib_tables());
    binder_hle_init();
    kernel_init();

    const char *no_audio = getenv("PAPERCUT_NO_AUDIO");
    if (no_audio && strcmp(no_audio, "0") != 0 && *no_audio != '\0') {
        pthread_t audio_pump;
        if (pthread_create(&audio_pump, NULL, audio_pump_thread, NULL) == 0) pthread_detach(audio_pump);
        else LOG("[audio] failed to start host buffer pump\n");
    }

    uint32_t stack_size = 0x100000;
    int prio = 44;
    FILE *f = fopen(npdm_path, "rb");
    if (f) {
        static uint8_t npdm[0x10000];
        size_t n = fread(npdm, 1, sizeof npdm, f);
        if (n >= 0x80 && !memcmp(npdm, "META", 4)) {
            prio = npdm[0xE];
            stack_size = *(uint32_t *)(npdm + 0x1C);
            // ACI0 header at main.npdm+0x50 holds the title program ID at +8.
            uint32_t aci_off = *(uint32_t *)(npdm + 0x50);
            uint32_t aci_size = *(uint32_t *)(npdm + 0x54);
            if (aci_off && aci_size >= 0x10 && (uint64_t)aci_off + 0x10 <= n &&
                !memcmp(npdm + aci_off, "ACI0", 4)) {
                memcpy(&g_program_id, npdm + aci_off + 8, sizeof g_program_id);
            }
        }
        fclose(f);
    }
    LOG("main thread: prio %d, stack 0x%x\n", prio, stack_size);

    uint64_t start = loader_find_symbol("_ZN2nn4init5StartEmmPFvvES2_S2_");
    bool has_fini = start != 0;
    if (!start) start = loader_find_symbol("_ZN2nn4init5StartEmmPFvvES2_");
    if (!start) {
        LOG("nn::init::Start not found; using explicit SDK startup sequence\n");
        start = hle_register("<papercut_start>", papercut_start);
        has_fini = false;
    } else {
        LOG("nn::init::Start at %llx (%s)\n", (unsigned long long)start, has_fini ? "init, init, fini" : "init, init");
    }
    uint64_t init_sdk = hle_register("<rtld_init_sdk>", rtld_init_sdk);
    uint64_t init_main = hle_register("<rtld_init_main>", rtld_init_main);
    uint64_t fini_main = has_fini ? hle_register("<rtld_fini_main>", rtld_fini_main) : 0;
    trace_milestone("main_entered");
    KThread *t = kernel_create_main_thread(start, stack_size, prio);
    kernel_run_main(t, t->handle, 0, init_sdk, init_main, fini_main);
    if (ui_backend_use_vulkan()) {
        pthread_detach(t->host);
        nvn_vk_ui_run();
    } else {
        pthread_join(t->host, NULL);
    }
    LOG("furthest milestone: main thread ended\n");
    trace_dump_to_path();
    return 0;
}
