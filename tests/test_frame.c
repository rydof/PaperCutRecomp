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

    const char *path = "/tmp/papercut_test_frame.ppm";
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

    // A queued GraphicBuffer is captured as RGBA and written as a self-contained PNG (no new link dependency).
    uint8_t rgba[8 * 4 * 4];
    for (int i = 0; i < 8 * 4 * 4; i += 4) {
        rgba[i + 0] = (uint8_t)i;
        rgba[i + 1] = (uint8_t)(255 - i);
        rgba[i + 2] = (uint8_t)(i * 3u);
        rgba[i + 3] = 255;
    }
    const char *png_path = "/tmp/papercut_test_frame.png";
    assert(real_frame_write_png(png_path, rgba, (unsigned)w, (unsigned)h));
    f = fopen(png_path, "rb");
    assert(f != NULL);
    uint8_t png[64] = {0};
    size_t got = fread(png, 1, sizeof png, f);
    fclose(f);
    assert(got >= 33);
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    assert(memcmp(png, sig, sizeof sig) == 0);
    assert(memcmp(png + 12, "IHDR", 4) == 0);
    assert(png[16] == 0 && png[17] == 0 && png[18] == 0 && png[19] == 8);  // width
    assert(png[20] == 0 && png[21] == 0 && png[22] == 0 && png[23] == 4);  // height
    assert(png[24] == 8 && png[25] == 6 && png[26] == 0 && png[27] == 0);  // depth/colour
    assert(png[26] == 0 && png[27] == 0 && png[28] == 0);  // compression/filter/interlace

    puts("test_frame: OK");
    return 0;
}
