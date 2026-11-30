#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compat/imageload.h"
#include "rt.h"

int main(void) {
    // The present shader's RGBA readback reaches the PNG writer through rt_save_png (a no-op before the bridge).
    const int w = 8, h = 4;
    uint8_t rgba[8 * 4 * 4];
    for (int i = 0; i < (int)sizeof rgba; i += 4) {
        rgba[i + 0] = (uint8_t)i;
        rgba[i + 1] = (uint8_t)(255 - i);
        rgba[i + 2] = (uint8_t)(i * 3u);
        rgba[i + 3] = 255;
    }
    const char *path = "/tmp/opencode/test_rt_save_png.png";
    const char *reference = "/tmp/opencode/test_rt_save_png_ref.png";
    assert(real_frame_write_png(reference, rgba, (unsigned)w, (unsigned)h));
    assert(rt_save_png(path, rgba, w, h));

    FILE *f = fopen(path, "rb"), *r = fopen(reference, "rb");
    assert(f && r);
    uint8_t got[8192], want[8192];
    size_t ng = fread(got, 1, sizeof got, f), nw = fread(want, 1, sizeof want, r);
    fclose(f);
    fclose(r);
    assert(ng == nw && ng > 33 && memcmp(got, want, ng) == 0);
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    assert(memcmp(got, sig, sizeof sig) == 0 && !memcmp(got + 12, "IHDR", 4));
    assert(got[16] == 0 && got[17] == 0 && got[18] == 0 && got[19] == 8);   // width
    assert(got[20] == 0 && got[21] == 0 && got[22] == 0 && got[23] == 4);   // height
    assert(got[24] == 8 && got[25] == 6);                                  // 8-bit RGBA
    assert(!rt_save_png(path, NULL, w, h) && !rt_save_png(path, rgba, 0, h));

    // create_instance() parses this as an app version and puts it in the engine name.
    const char *v = rt_version();
    assert(v && *v);
    unsigned maj = 0, min = 0, patch = 0, pre = 0;
    assert(sscanf(v, "%u.%u.%u-%*[a-z].%u", &maj, &min, &patch, &pre) == 4);
    assert(maj == 0 && min == 4 && patch == 1 && pre == 4);

    // A real_frame milestone needs nonuniform pixels that came from a GPU readback, not a queued or synthetic buffer.
    uint8_t flat[16 * 16 * 4];
    memset(flat, 0x37, sizeof flat);
    assert(!real_frame_nonuniform(flat, 16, 16));
    assert(!real_frame_nonuniform(NULL, 16, 16));
    assert(real_frame_nonuniform(rgba, (unsigned)w, (unsigned)h));

    puts("test_rt_save_png: OK");
    return 0;
}
