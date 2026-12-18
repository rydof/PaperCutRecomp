#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "runtime/romfs_image.h"

static uint64_t read_u64_le(const uint8_t *p) {
    uint64_t v = 0;
    memcpy(&v, p, sizeof v);
    return v;
}

int main(int argc, char **argv) {
    if (argc != 2 || !argv[1][0]) {
        fprintf(stderr, "usage: %s <romfs_dir>\n", argc > 0 ? argv[0] : "romfs_mount_smoke");
        return 2;
    }

    char error[256] = {0};
    RomfsImage *img = romfs_image_open(argv[1], error, sizeof error);
    if (!img) {
        fprintf(stderr, "romfs_image_open failed: %s\n", error[0] ? error : "unknown error");
        return 1;
    }

    uint64_t size = romfs_image_size(img);
    if (size <= 0x200) {
        fprintf(stderr, "romfs image size too small: %" PRIu64 "\n", size);
        romfs_image_close(img);
        return 1;
    }

    uint8_t header[0x50] = {0};
    if (romfs_image_pread(img, header, sizeof header, 0) != (ssize_t)sizeof header) {
        fprintf(stderr, "failed to pread romfs header\n");
        romfs_image_close(img);
        return 1;
    }

    uint64_t header_magic = read_u64_le(header + 0x00);
    uint64_t dir_hash_off = read_u64_le(header + 0x08);
    uint64_t dir_meta_off = read_u64_le(header + 0x18);
    uint64_t file_hash_off = read_u64_le(header + 0x28);
    uint64_t file_meta_off = read_u64_le(header + 0x38);
    uint64_t file_meta_sz = read_u64_le(header + 0x40);
    uint64_t data_off = read_u64_le(header + 0x48);

    uint8_t slice_data[64] = {0};
    uint8_t slice_meta[64] = {0};
    uint8_t slice_mid[256] = {0};
    uint8_t slice_tail[64] = {0};

    uint64_t data_len = size > data_off ? (size - data_off < sizeof slice_data ? size - data_off : sizeof slice_data) : 0;
    uint64_t meta_len = file_meta_sz < sizeof slice_meta ? file_meta_sz : sizeof slice_meta;
    uint64_t mid_off = size / 2;
    uint64_t mid_len = size - mid_off < sizeof slice_mid ? size - mid_off : sizeof slice_mid;
    uint64_t tail_len = size < sizeof slice_tail ? size : sizeof slice_tail;
    uint64_t tail_off = size - tail_len;

    bool slices_ok =
        (data_len == 0 || romfs_image_pread(img, slice_data, data_len, data_off) == (ssize_t)data_len) &&
        (meta_len == 0 || romfs_image_pread(img, slice_meta, meta_len, file_meta_off) == (ssize_t)meta_len) &&
        (mid_len == 0 || romfs_image_pread(img, slice_mid, mid_len, mid_off) == (ssize_t)mid_len) &&
        (tail_len == 0 || romfs_image_pread(img, slice_tail, tail_len, tail_off) == (ssize_t)tail_len) &&
        (dir_hash_off >= data_off && dir_meta_off >= dir_hash_off && file_hash_off >= dir_meta_off && file_meta_off >= file_hash_off);

    romfs_image_close(img);

    printf("{\"size\":%" PRIu64 ",\"header_magic\":%" PRIu64 ",\"data_off\":%" PRIu64 ",\"slices_ok\":%s}\n",
           size, header_magic, data_off, slices_ok ? "true" : "false");
    return slices_ok ? 0 : 1;
}
