// Minimal PNG writer for pixels that the guest itself wrote into a queued GraphicBuffer.
//
// It uses only stdio and a stored-deflate stream, so the bring-up runtime needs no image library. The caller is
// responsible for checking that the source pixels are guest-owned and non-uniform before publishing a milestone.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_table[256];
static int crc_ready;

static void crc_init(void) {
    if (crc_ready) return;
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
    crc_ready = 1;
}

static uint32_t crc_update(uint32_t c, const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 0xffu] ^ (c >> 8);
    return c;
}

static uint32_t adler32_bytes(const uint8_t *p, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + p[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static bool write_chunk(FILE *f, const char *type, const uint8_t *data, size_t n) {
    uint8_t head[8], tail[4];
    put_be32(head, (uint32_t)n);
    memcpy(head + 4, type, 4);
    crc_init();
    uint32_t crc = crc_update(0xffffffffu, (const uint8_t *)type, 4);
    if (n) crc = crc_update(crc, data, n);
    put_be32(tail, crc ^ 0xffffffffu);
    return fwrite(head, 1, sizeof head, f) == sizeof head &&
           (!n || fwrite(data, 1, n, f) == n) &&
           fwrite(tail, 1, sizeof tail, f) == sizeof tail;
}

bool real_frame_nonuniform(const uint8_t *rgba, unsigned width, unsigned height) {
    if (!rgba || !width || !height) return false;
    uint64_t pixels = (uint64_t)width * height;
    if (pixels > (UINT64_MAX - 63u) / 4u) return false;
    uint64_t bytes = pixels * 4u;
    uint8_t min = 0xff, max = 0;
    for (uint64_t i = 0; i < bytes; i += 64u) {
        uint8_t v = rgba[i];
        if (v < min) min = v;
        if (v > max) max = v;
    }
    return min != max;
}

bool real_frame_write_png(const char *path, const uint8_t *rgba, unsigned width, unsigned height) {
    if (!path || !*path || !rgba || !width || !height) return false;
    size_t stride = (size_t)width * 4u;
    if (stride > SIZE_MAX - 1u || height > SIZE_MAX / (stride + 1u)) return false;
    size_t raw_size = (stride + 1u) * height;
    uint8_t *raw = malloc(raw_size);
    if (!raw) return false;
    for (unsigned y = 0; y < height; y++) {
        uint8_t *dst = raw + (size_t)y * (stride + 1u);
        dst[0] = 0;  // PNG filter: none
        memcpy(dst + 1, rgba + (size_t)y * stride, stride);
    }

    // zlib stream with stored DEFLATE blocks: no compressor dependency and byte-exact across runs.
    size_t blocks = raw_size / 65535u + (raw_size % 65535u ? 1u : 0u);
    if (!blocks) blocks = 1;
    size_t z_size = 2u + blocks * 5u + raw_size + 4u;
    uint8_t *z = malloc(z_size);
    if (!z) {
        free(raw);
        return false;
    }
    size_t zpos = 0;
    z[zpos++] = 0x78;  // zlib CMF: deflate, 32K window
    z[zpos++] = 0x01;  // FLG: fastest, checksum present
    size_t off = 0;
    while (off < raw_size) {
        size_t n = raw_size - off;
        if (n > 65535u) n = 65535u;
        int final = off + n == raw_size;
        z[zpos++] = (uint8_t)(final ? 1 : 0);
        uint16_t len = (uint16_t)n;
        uint16_t inv = (uint16_t)~len;
        z[zpos++] = (uint8_t)(len & 0xffu);
        z[zpos++] = (uint8_t)(len >> 8);
        z[zpos++] = (uint8_t)(inv & 0xffu);
        z[zpos++] = (uint8_t)(inv >> 8);
        memcpy(z + zpos, raw + off, n);
        zpos += n;
        off += n;
    }
    put_be32(z + zpos, adler32_bytes(raw, raw_size));
    zpos += 4;

    bool ok = false;
    FILE *f = fopen(path, "wb");
    if (f) {
        static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
        uint8_t ihdr[13];
        put_be32(ihdr, width);
        put_be32(ihdr + 4, height);
        ihdr[8] = 8;   // bit depth
        ihdr[9] = 6;   // colour type: RGBA
        ihdr[10] = 0;  // compression
        ihdr[11] = 0;  // filter
        ihdr[12] = 0;  // interlace
        ok = fwrite(sig, 1, sizeof sig, f) == sizeof sig &&
             write_chunk(f, "IHDR", ihdr, sizeof ihdr) &&
             write_chunk(f, "IDAT", z, zpos) &&
             write_chunk(f, "IEND", NULL, 0) &&
             fflush(f) == 0;
        if (fclose(f) != 0) ok = false;
    }
    free(z);
    free(raw);
    return ok;
}
