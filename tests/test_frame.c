#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rt.h"

static size_t offset(int x, int y, int w) { return ((size_t)y * (size_t)w + (size_t)x) * 4u; }

int main(void) {
    const int w = 8, h = 4;
    frame_reset((unsigned)w, (unsigned)h);

    uint64_t seq = 0;
    const uint8_t *a = frame_next(&seq);
    assert(a != NULL);
    assert(seq == 1);
    uint8_t first[8 * 4 * 4];
    memcpy(first, a, sizeof first);

    // Deterministic gradient background plus a moving white marker.
    assert(a[offset(0, 0, w) + 0] == 0);
    assert(a[offset(0, 0, w) + 1] == 0);
    assert(a[offset(0, 0, w) + 2] == 128);
    assert(a[offset(2, 1, w) + 0] == 255);
    assert(a[offset(2, 1, w) + 1] == 255);
    assert(a[offset(2, 1, w) + 2] == 255);
    assert(a[offset(4, 1, w) + 0] != 255);

    const char *path = "/tmp/opencode/test_frame.ppm";
    assert(frame_write_ppm(path));
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    assert(fseek(f, 0, SEEK_END) == 0);
    long len = ftell(f);
    assert(fseek(f, 0, SEEK_SET) == 0);
    char header[64] = {0};
    assert(fread(header, 1, sizeof header - 1, f) > 0);
    assert(strcmp(header, "P6\n8 4\n255\n") == 0);
    size_t header_len = strlen(header);
    assert(len == (long)(header_len + (size_t)w * (size_t)h * 3u));
    assert(fseek(f, (long)header_len, SEEK_SET) == 0);
    uint8_t ppm[8 * 4 * 3] = {0};
    assert(fread(ppm, 1, sizeof ppm, f) == sizeof ppm);
    fclose(f);
    size_t marker = ((size_t)1 * (size_t)w + (size_t)2) * 3u;
    assert(ppm[marker + 0] == 255 && ppm[marker + 1] == 255 && ppm[marker + 2] == 255);

    const uint8_t *b = frame_next(&seq);
    assert(b != NULL);
    assert(seq == 2);
    assert(memcmp(first, b, (size_t)w * (size_t)h * 4u) != 0);
    assert(b[offset(4, 1, w) + 0] == 255);
    assert(b[offset(4, 1, w) + 1] == 255);
    assert(b[offset(4, 1, w) + 2] == 255);

    puts("test_frame: OK");
    return 0;
}
