#include "build_progress.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define PROGRESS_PREFIX "@@PAPERCUT-PROGRESS"
#define PROGRESS_PREFIX_LEN (sizeof(PROGRESS_PREFIX) - 1)

static float clamp_unit(float value) {
    if (!(value > 0.0f)) return 0.0f;
    if (value > 1.0f) return 1.0f;
    return value;
}

static float overall_for(PcBuildPhase phase, float fraction) {
    switch (phase) {
    case PC_BUILD_IDLE:
        return 0.0f;
    case PC_BUILD_PREPARING:
        return fraction * 0.02f;
    case PC_BUILD_GENERATING:
        return 0.02f + fraction * 0.38f;
    case PC_BUILD_COMPILING:
        return 0.40f + fraction * 0.57f;
    case PC_BUILD_LINKING:
        return 0.97f + fraction * 0.03f;
    case PC_BUILD_DONE:
        return 1.0f;
    case PC_BUILD_FAILED:
    case PC_BUILD_CANCELLED:
        break;
    }
    return 0.0f;
}

static void copy_detail(char dst[192], const char *detail) {
    snprintf(dst, 192, "%s", detail ? detail : "");
}

void pc_build_progress_reset(PcBuildProgress *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    p->phase = PC_BUILD_IDLE;
}

static void apply_values(PcBuildProgress *p, PcBuildPhase phase, unsigned done, unsigned total,
                         float fraction, const char *detail) {
    p->phase = phase;
    p->done = done;
    p->total = total;
    p->stage_fraction = fraction;
    p->overall = overall_for(phase, fraction);
    copy_detail(p->detail, detail);
}

void pc_build_progress_set(PcBuildProgress *p, PcBuildPhase phase, float fraction, const char *detail) {
    if (!p) return;
    if (phase == PC_BUILD_FAILED || phase == PC_BUILD_CANCELLED) {
        p->phase = phase;
        copy_detail(p->detail, detail);
        return;
    }
    if (phase == PC_BUILD_DONE) {
        apply_values(p, phase, 0, 0, 1.0f, detail);
        return;
    }
    apply_values(p, phase, 0, 0, clamp_unit(fraction), detail);
}

void pc_build_progress_set_counts(PcBuildProgress *p, PcBuildPhase phase, unsigned done, unsigned total,
                                  const char *detail) {
    if (!p) return;
    if (phase == PC_BUILD_FAILED || phase == PC_BUILD_CANCELLED) {
        p->phase = phase;
        p->done = done;
        p->total = total;
        copy_detail(p->detail, detail);
        return;
    }
    float fraction = 0.0f;
    if (phase == PC_BUILD_DONE) {
        fraction = 1.0f;
    } else if (total > 0 && done >= total) {
        fraction = 1.0f;
    } else if (total > 0) {
        fraction = (float)done / (float)total;
    }
    apply_values(p, phase, done, total, fraction, detail);
}

static bool parse_uint_token(const char *s, const char **end_out, unsigned *value_out) {
    if (!s || !isdigit((unsigned char)*s)) return false;
    unsigned value = 0;
    const char *p = s;
    while (isdigit((unsigned char)*p)) {
        unsigned digit = (unsigned)(*p - '0');
        if (value > (UINT_MAX - digit) / 10u) return false;
        value = value * 10u + digit;
        p++;
    }
    *end_out = p;
    *value_out = value;
    return true;
}

bool pc_build_progress_parse_line(PcBuildProgress *p, const char *line) {
    if (!p || !line) return false;
    if (strncmp(line, PROGRESS_PREFIX, PROGRESS_PREFIX_LEN) != 0) return false;

    const char *cur = line + PROGRESS_PREFIX_LEN;
    if (*cur != ' ' && *cur != '\t') return false;
    while (*cur == ' ' || *cur == '\t') cur++;

    const char *token_start = cur;
    while (*cur && !isspace((unsigned char)*cur)) cur++;
    size_t token_len = (size_t)(cur - token_start);
    if (token_len == 0 || token_len >= 16) return false;

    PcBuildPhase phase;
    if (token_len == 7 && memcmp(token_start, "prepare", 7) == 0) phase = PC_BUILD_PREPARING;
    else if (token_len == 8 && memcmp(token_start, "generate", 8) == 0) phase = PC_BUILD_GENERATING;
    else if (token_len == 7 && memcmp(token_start, "compile", 7) == 0) phase = PC_BUILD_COMPILING;
    else if (token_len == 4 && memcmp(token_start, "link", 4) == 0) phase = PC_BUILD_LINKING;
    else if (token_len == 4 && memcmp(token_start, "done", 4) == 0) phase = PC_BUILD_DONE;
    else if (token_len == 4 && memcmp(token_start, "fail", 4) == 0) phase = PC_BUILD_FAILED;
    else if (token_len == 6 && memcmp(token_start, "cancel", 6) == 0) phase = PC_BUILD_CANCELLED;
    else return false;

    if (!isspace((unsigned char)*cur)) return false;
    while (*cur == ' ' || *cur == '\t') cur++;

    unsigned done = 0;
    if (!parse_uint_token(cur, &cur, &done)) return false;
    if (!isspace((unsigned char)*cur)) return false;
    while (*cur == ' ' || *cur == '\t') cur++;

    unsigned total = 0;
    if (!parse_uint_token(cur, &cur, &total)) return false;
    if (*cur != '\0' && !isspace((unsigned char)*cur)) return false;

    while (*cur == ' ' || *cur == '\t') cur++;
    const char *detail = cur;
    size_t detail_len = strlen(detail);
    while (detail_len > 0 && (detail[detail_len - 1] == '\r' || detail[detail_len - 1] == '\n')) {
        detail_len--;
    }

    char detail_buf[192];
    size_t copy_len = detail_len;
    if (copy_len >= sizeof(detail_buf)) copy_len = sizeof(detail_buf) - 1;
    memcpy(detail_buf, detail, copy_len);
    detail_buf[copy_len] = '\0';

    PcBuildProgress next = *p;
    pc_build_progress_set_counts(&next, phase, done, total, detail_buf);
    *p = next;
    return true;
}

float pc_build_progress_overall(const PcBuildProgress *p) {
    return p ? p->overall : 0.0f;
}

const char *pc_build_progress_phase_label(PcBuildPhase phase) {
    switch (phase) {
    case PC_BUILD_IDLE:       return "Idle";
    case PC_BUILD_PREPARING:  return "Preparing";
    case PC_BUILD_GENERATING: return "Generating C";
    case PC_BUILD_COMPILING:  return "Compiling";
    case PC_BUILD_LINKING:    return "Linking";
    case PC_BUILD_DONE:       return "Build Complete";
    case PC_BUILD_FAILED:     return "Build Failed";
    case PC_BUILD_CANCELLED:  return "Build Cancelled";
    }
    return "Build";
}

bool pc_build_progress_active(PcBuildPhase phase) {
    return phase == PC_BUILD_PREPARING ||
           phase == PC_BUILD_GENERATING ||
           phase == PC_BUILD_COMPILING ||
           phase == PC_BUILD_LINKING;
}

bool pc_build_ready(bool has_exefs, bool has_romfs, bool has_pcgame, bool build_running) {
    return has_exefs && has_romfs && has_pcgame && !build_running;
}

bool pc_build_unit_needs_o0(const char *c_path, size_t max_func_lines, size_t *out_max_lines) {
    if (out_max_lines) *out_max_lines = 0;
    if (!c_path || !*c_path) return false;
    FILE *f = fopen(c_path, "rb");
    if (!f) return false;

    char buf[1024];
    size_t peak = 0;
    size_t cur = 0;
    bool in_fn = false;
    bool at_line_start = true;

    while (fgets(buf, sizeof(buf), f)) {
        size_t len = strlen(buf);
        bool has_nl = (len > 0 && buf[len - 1] == '\n');
        if (at_line_start &&
            (strncmp(buf, "void f_", 7) == 0 || strncmp(buf, "static void f_", 14) == 0)) {
            if (in_fn && cur > peak) peak = cur;
            cur = has_nl ? 1 : 0;
            in_fn = true;
        } else if (in_fn && has_nl) {
            cur++;
        }
        at_line_start = has_nl;
    }
    if (in_fn && cur > peak) peak = cur;
    fclose(f);

    if (out_max_lines) *out_max_lines = peak;
    return peak >= max_func_lines;
}
