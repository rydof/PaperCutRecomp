#include "compat/perfmon.h"
#include "platform.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif

enum {
    PERF_MAX_FRAME_MS = 2000,
    PERF_SYS_POLL_NS = 500000000ull,
};

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static float s_ring[PERF_HISTORY];
static int s_head = 0;
static int s_count = 0;
static uint64_t s_last_frame_ns = 0;
static char s_gpu_name[128];

static pthread_mutex_t s_sys_mu = PTHREAD_MUTEX_INITIALIZER;
static bool s_has_sys_sample = false;
static bool s_has_cpu_prev = false;
static uint64_t s_last_sys_ns = 0;
static uint64_t s_prev_cpu_total = 0;
static uint64_t s_prev_cpu_idle = 0;
static float s_cached_cpu_pct = -1.0f;
static float s_cached_rss_mb = -1.0f;

static void record_dt_locked(float dt_ms) {
    if (!(dt_ms > 0.0f && dt_ms <= (float)PERF_MAX_FRAME_MS)) {
        return;
    }
    s_ring[s_head] = dt_ms;
    s_head = (s_head + 1) % PERF_HISTORY;
    if (s_count < PERF_HISTORY) {
        s_count++;
    }
}

void perfmon_reset(void) {
    pthread_mutex_lock(&s_mu);
    memset(s_ring, 0, sizeof(s_ring));
    s_head = 0;
    s_count = 0;
    s_last_frame_ns = 0;
    pthread_mutex_unlock(&s_mu);

    pthread_mutex_lock(&s_sys_mu);
    s_has_sys_sample = false;
    s_has_cpu_prev = false;
    s_last_sys_ns = 0;
    s_prev_cpu_total = 0;
    s_prev_cpu_idle = 0;
    s_cached_cpu_pct = -1.0f;
    s_cached_rss_mb = -1.0f;
    pthread_mutex_unlock(&s_sys_mu);
}

void perfmon_record_dt_ms(float dt_ms) {
    if (!(dt_ms > 0.0f && dt_ms <= (float)PERF_MAX_FRAME_MS)) {
        return;
    }
    pthread_mutex_lock(&s_mu);
    record_dt_locked(dt_ms);
    pthread_mutex_unlock(&s_mu);
}

void perfmon_frame(void) {
    uint64_t now = plat_now_ns();
    pthread_mutex_lock(&s_mu);
    if (s_last_frame_ns == 0) {
        s_last_frame_ns = now;
    } else {
        uint64_t dt_ns = (now > s_last_frame_ns) ? (now - s_last_frame_ns) : 0;
        s_last_frame_ns = now;
        float dt_ms = (float)((double)dt_ns / 1000000.0);
        record_dt_locked(dt_ms);
    }
    static int log_env = -1;
    static uint64_t last_log_ns = 0;
    if (log_env < 0) log_env = getenv("PAPERCUT_PERF_LOG") ? 1 : 0;
    if (log_env && now - last_log_ns >= 1000000000ull && s_count > 0) {
        float samples[PERF_HISTORY];
        int count = s_count < PERF_HISTORY ? s_count : PERF_HISTORY;
        int start = (s_count < PERF_HISTORY) ? 0 : s_head;
        for (int i = 0; i < count; i++) samples[i] = s_ring[(start + i) % PERF_HISTORY];
        last_log_ns = now;
        pthread_mutex_unlock(&s_mu);
        double sum = 0.0;
        for (int i = 0; i < count; i++) sum += samples[i];
        double avg = sum / count;
        // 1% low over window
        for (int i = 0; i < count - 1; i++)
            for (int j = i + 1; j < count; j++)
                if (samples[i] < samples[j]) { float t = samples[i]; samples[i] = samples[j]; samples[j] = t; }
        int n1 = count / 100; if (n1 < 1) n1 = 1;
        double sum1 = 0.0; for (int i = 0; i < n1; i++) sum1 += samples[i];
        double avg1 = sum1 / n1;
        fprintf(stderr, "[perf] fps=%.1f avg=%.2fms max=%.1fms 1%%low=%.1f\n",
                avg > 0 ? 1000.0 / avg : 0.0, avg, samples[0], avg1 > 0 ? 1000.0 / avg1 : 0.0);
        return;
    }
    pthread_mutex_unlock(&s_mu);
}

void perfmon_generated_frame(void) {
}

void perfmon_set_gpu_hint(const char *n) {
    pthread_mutex_lock(&s_mu);
    if (n && n[0]) {
        snprintf(s_gpu_name, sizeof(s_gpu_name), "%s", n);
    } else {
        s_gpu_name[0] = '\0';
    }
    pthread_mutex_unlock(&s_mu);
}

#ifdef __linux__
void perfmon_set_gpu_drm(int major, int minor) {
    (void)major;
    (void)minor;
}
#endif

bool perfmon_position(float out[3]) {
    (void)out;
    return false;
}

static int cmp_float_desc(const void *a, const void *b) {
    float fa = *(const float *)a;
    float fb = *(const float *)b;
    if (fa > fb) return -1;
    if (fa < fb) return 1;
    return 0;
}

#ifdef _WIN32
static uint64_t filetime_to_u64(FILETIME ft) {
    return ((uint64_t)ft.dwHighDateTime << 32) | (uint64_t)ft.dwLowDateTime;
}

static bool read_proc_stat(uint64_t *out_total, uint64_t *out_idle) {
    FILETIME idle_ft, kernel_ft, user_ft;
    if (!GetSystemTimes(&idle_ft, &kernel_ft, &user_ft)) return false;
    uint64_t idle = filetime_to_u64(idle_ft);
    uint64_t kernel = filetime_to_u64(kernel_ft);
    uint64_t user = filetime_to_u64(user_ft);
    *out_idle = idle;
    *out_total = kernel + user;
    return true;
}

static float read_proc_rss_mb(void) {
    PROCESS_MEMORY_COUNTERS pmc;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) return -1.0f;
    return (float)((double)pmc.WorkingSetSize / (1024.0 * 1024.0));
}
#elif defined(__APPLE__)
static bool read_proc_stat(uint64_t *out_total, uint64_t *out_idle) {
    host_cpu_load_info_data_t cpuinfo;
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    if (host_statistics(mach_host_self(), HOST_CPU_LOAD_INFO, (host_info_t)&cpuinfo, &count) != KERN_SUCCESS) {
        return false;
    }
    uint64_t user = cpuinfo.cpu_ticks[CPU_STATE_USER];
    uint64_t sys = cpuinfo.cpu_ticks[CPU_STATE_SYSTEM];
    uint64_t idle = cpuinfo.cpu_ticks[CPU_STATE_IDLE];
    uint64_t nice = cpuinfo.cpu_ticks[CPU_STATE_NICE];
    *out_idle = idle;
    *out_total = user + sys + idle + nice;
    return true;
}

static float read_proc_rss_mb(void) {
    mach_task_basic_info_data_t info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) != KERN_SUCCESS) {
        return -1.0f;
    }
    return (float)((double)info.resident_size / (1024.0 * 1024.0));
}
#elif defined(__linux__)
static bool read_proc_stat(uint64_t *out_total, uint64_t *out_idle) {
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return false;
    char line[512];
    bool ok = false;
    if (fgets(line, sizeof(line), f)) {
        unsigned long long user = 0, nice = 0, sys = 0, idle = 0;
        unsigned long long iowait = 0, irq = 0, softirq = 0, steal = 0;
        int n = sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
                       &user, &nice, &sys, &idle, &iowait, &irq, &softirq, &steal);
        if (n >= 4) {
            *out_idle = (uint64_t)(idle + iowait);
            *out_total = (uint64_t)(user + nice + sys + idle + iowait + irq + softirq + steal);
            ok = true;
        }
    }
    fclose(f);
    return ok;
}

static float read_proc_rss_mb(void) {
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return -1.0f;
    char line[256];
    float rss_mb = -1.0f;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "VmRSS:", 6) == 0) {
            unsigned long long kb = 0;
            if (sscanf(line + 6, "%llu", &kb) == 1) {
                rss_mb = (float)((double)kb / 1024.0);
            }
            break;
        }
    }
    fclose(f);
    return rss_mb;
}
#else
static bool read_proc_stat(uint64_t *out_total, uint64_t *out_idle) {
    (void)out_total;
    (void)out_idle;
    return false;
}

static float read_proc_rss_mb(void) {
    return -1.0f;
}
#endif

static void sample_system_stats(float *out_cpu_pct, float *out_rss_mb) {
    uint64_t now = plat_now_ns();
    pthread_mutex_lock(&s_sys_mu);

    bool elapsed = !s_has_sys_sample || (now >= s_last_sys_ns && (now - s_last_sys_ns) >= PERF_SYS_POLL_NS);
    if (elapsed) {
        s_cached_rss_mb = read_proc_rss_mb();

        uint64_t total = 0, idle = 0;
        if (read_proc_stat(&total, &idle)) {
            if (s_has_cpu_prev && total >= s_prev_cpu_total && idle >= s_prev_cpu_idle) {
                uint64_t dt_total = total - s_prev_cpu_total;
                uint64_t dt_idle = idle - s_prev_cpu_idle;
                if (dt_total > 0) {
                    float pct = 100.0f * (float)(dt_total - dt_idle) / (float)dt_total;
                    if (pct < 0.0f) pct = 0.0f;
                    if (pct > 100.0f) pct = 100.0f;
                    s_cached_cpu_pct = pct;
                }
            }
            s_prev_cpu_total = total;
            s_prev_cpu_idle = idle;
            s_has_cpu_prev = true;
        }

        s_last_sys_ns = now;
        s_has_sys_sample = true;
    }

    *out_cpu_pct = s_cached_cpu_pct;
    *out_rss_mb = s_cached_rss_mb;
    pthread_mutex_unlock(&s_sys_mu);
}

void perfmon_snapshot(PerfStats *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->cpu_total_pct = -1.0f;
    out->cpu_game_pct = -1.0f;
    out->cpu_temp_c = -1.0f;
    out->ram_used_mb = -1.0f;
    out->ram_total_mb = -1.0f;
    out->ram_game_mb = -1.0f;
    out->gpu_pct = -1.0f;
    out->gpu_temp_c = -1.0f;
    out->gpu_power_w = -1.0f;
    out->gpu_clock_mhz = -1.0f;
    out->vram_used_mb = -1.0f;
    out->vram_total_mb = -1.0f;

    float samples[PERF_HISTORY];
    int count = 0;

    pthread_mutex_lock(&s_mu);
    count = s_count;
    if (count > 0) {
        int start = (count < PERF_HISTORY) ? 0 : s_head;
        for (int i = 0; i < count; i++) {
            float v = s_ring[(start + i) % PERF_HISTORY];
            out->frame_ms[i] = v;
            samples[i] = v;
        }
    }
    if (s_last_frame_ns != 0) {
        uint64_t now = plat_now_ns();
        if (now > s_last_frame_ns) {
            float stall_ms = (float)((double)(now - s_last_frame_ns) / 1000000.0);
            if (stall_ms > 500.0f && stall_ms <= (float)PERF_MAX_FRAME_MS) {
                if (count < PERF_HISTORY) {
                    out->frame_ms[count] = stall_ms;
                    samples[count] = stall_ms;
                    count++;
                } else {
                    samples[count - 1] = stall_ms;
                }
            }
        }
    }
    snprintf(out->gpu_name, sizeof(out->gpu_name), "%s", s_gpu_name);
    pthread_mutex_unlock(&s_mu);

    if (count > 0) {
        double sum = 0.0;
        for (int i = 0; i < count; i++) {
            sum += (double)samples[i];
        }
        double avg = sum / (double)count;
        out->frame_ms_avg = (float)avg;
        out->fps = (avg > 0.0) ? (float)(1000.0 / avg) : 0.0f;

        qsort(samples, (size_t)count, sizeof(samples[0]), cmp_float_desc);
        out->frame_ms_max = samples[0];

        int n1 = count / 100;
        if (n1 < 1) n1 = 1;
        double sum1 = 0.0;
        for (int i = 0; i < n1; i++) {
            sum1 += (double)samples[i];
        }
        double avg1 = sum1 / (double)n1;
        out->fps_1pct_low = (avg1 > 0.0) ? (float)(1000.0 / avg1) : 0.0f;

        int n01 = count / 1000;
        if (n01 < 1) n01 = 1;
        double sum01 = 0.0;
        for (int i = 0; i < n01; i++) {
            sum01 += (double)samples[i];
        }
        double avg01 = sum01 / (double)n01;
        out->fps_01pct_low = (avg01 > 0.0) ? (float)(1000.0 / avg01) : 0.0f;
    }

    sample_system_stats(&out->cpu_total_pct, &out->ram_game_mb);
}
