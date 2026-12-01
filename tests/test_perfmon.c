#include "compat/perfmon.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static uint64_t g_mock_now_ns = 1000000000ull;

uint64_t plat_now_ns(void) {
    return g_mock_now_ns;
}

static void test_99_plus_1_spike(void) {
    perfmon_reset();
    for (int i = 0; i < 99; i++) {
        perfmon_record_dt_ms(16.6667f);
    }
    perfmon_record_dt_ms(50.0f);

    PerfStats ps;
    perfmon_snapshot(&ps);

    assert(fabsf(ps.fps - 58.8235f) < 0.2f);
    assert(fabsf(ps.fps_1pct_low - 20.0f) < 0.1f);
    assert(fabsf(ps.fps_01pct_low - 20.0f) < 0.1f);
    assert(fabsf(ps.frame_ms_max - 50.0f) < 0.01f);
    assert(fabsf(ps.frame_ms_avg - 17.0f) < 0.05f);
    assert(fabsf(ps.frame_ms[0] - 16.6667f) < 0.01f);
    assert(fabsf(ps.frame_ms[99] - 50.0f) < 0.01f);
    assert(ps.ram_game_mb > 0.0f);
}

static void test_perfmon_frame_and_spike_filter(void) {
    perfmon_reset();
    g_mock_now_ns = 1000000000ull;

    perfmon_frame();  // initial timestamp only
    g_mock_now_ns += 16666700ull;  // +16.6667 ms
    perfmon_frame();

    // 0 ms delta should be ignored
    perfmon_frame();

    // >2000 ms spike should be ignored
    g_mock_now_ns += 2500000000ull;
    perfmon_frame();

    // Normal 20 ms frame after spike
    g_mock_now_ns += 20000000ull;
    perfmon_frame();

    PerfStats ps;
    perfmon_snapshot(&ps);

    assert(fabsf(ps.frame_ms[0] - 16.6667f) < 0.01f);
    assert(fabsf(ps.frame_ms[1] - 20.0f) < 0.01f);
    assert(ps.frame_ms[2] == 0.0f);
    assert(fabsf(ps.frame_ms_max - 20.0f) < 0.01f);
}

static void test_ring_wrap_and_gpu_hint(void) {
    perfmon_reset();
    perfmon_set_gpu_hint("NVIDIA GeForce RTX 4090");

    for (int i = 0; i < PERF_HISTORY; i++) {
        perfmon_record_dt_ms(10.0f);
    }
    perfmon_record_dt_ms(25.0f);

    PerfStats ps;
    perfmon_snapshot(&ps);

    assert(strcmp(ps.gpu_name, "NVIDIA GeForce RTX 4090") == 0);
    assert(fabsf(ps.frame_ms[0] - 10.0f) < 0.01f);
    assert(fabsf(ps.frame_ms[PERF_HISTORY - 1] - 25.0f) < 0.01f);
    assert(fabsf(ps.frame_ms_max - 25.0f) < 0.01f);

    // 240 / 100 = 2 slowest frames: 25.0ms and 10.0ms -> avg 17.5ms -> 57.14 fps
    assert(fabsf(ps.fps_1pct_low - (1000.0f / 17.5f)) < 0.2f);
}

static void test_cpu_delta_sampling(void) {
    perfmon_reset();
    g_mock_now_ns = 1000000000ull;

    PerfStats ps;
    perfmon_snapshot(&ps);

    struct timespec ts = {0, 25000000};  // 25 ms so /proc/stat jiffies advance
    nanosleep(&ts, NULL);
    g_mock_now_ns += 600000000ull;  // +600 ms
    perfmon_snapshot(&ps);

    assert(ps.cpu_total_pct >= 0.0f && ps.cpu_total_pct <= 100.0f);
    assert(ps.ram_game_mb > 0.0f);
}

int main(void) {
    test_99_plus_1_spike();
    test_perfmon_frame_and_spike_filter();
    test_ring_wrap_and_gpu_hint();
    test_cpu_delta_sampling();
    printf("test_perfmon: all tests passed\n");
    return 0;
}
