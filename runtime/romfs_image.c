/*
 * Adapted from PaperCut Recomp runtime/romfs_build.c and romfs_image.c.
 * Copyright (c) 2026 Revivedx and the PaperCut Recomp contributors.
 *
 * MIT License
 *
 * Copyright (c) 2026 Revivedx and the PaperCut Recomp contributors
 * Copyright (c) 2026 Peiikai (LAS Recomp, on which this project is built)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "romfs_image.h"
#include "platform.h"

#include <dirent.h>
#include <stdbool.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ROMFS_DATA_START 0x200u
#define EMPTY 0xffffffffu

typedef struct Dir Dir;
typedef struct File File;
struct File {
    char *name, *path;
    uint64_t size, data_off;
    uint32_t off;
    Dir *parent;
};
struct Dir {
    char *name, *path;
    Dir *parent;
    Dir **dirs;
    File **files;
    size_t ndirs, nfiles, cdirs, cfiles;
    uint32_t off;
};
typedef struct {
    Dir **dirs;
    File **files;
    size_t ndirs, nfiles, cdirs, cfiles;
} Flat;
typedef struct {
    char *path;
    uint64_t start, size;
} ImageFile;
struct RomfsImage {
    uint8_t header[ROMFS_DATA_START];
    uint64_t tables_offset, tables_size, size;
    uint8_t *tables;
    ImageFile *files;
    size_t nfiles;
};

static char *dup_string(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static int dir_cmp(const void *a, const void *b) {
    return strcmp((*(Dir *const *)a)->name, (*(Dir *const *)b)->name);
}
static int file_cmp(const void *a, const void *b) {
    return strcmp((*(File *const *)a)->name, (*(File *const *)b)->name);
}

static void free_tree(Dir *d) {
    if (!d) return;
    for (size_t i = 0; i < d->ndirs; i++) free_tree(d->dirs[i]);
    for (size_t i = 0; i < d->nfiles; i++) {
        free(d->files[i]->name);
        free(d->files[i]->path);
        free(d->files[i]);
    }
    free(d->dirs);
    free(d->files);
    free(d->name);
    free(d->path);
    free(d);
}

static bool grow_array(void **array, size_t *capacity, size_t item_size, size_t needed) {
    if (needed <= *capacity) return true;
    size_t cap = *capacity ? *capacity : 8;
    while (cap < needed) {
        if (cap > SIZE_MAX / 2) return false;
        cap *= 2;
    }
    if (cap > SIZE_MAX / item_size) return false;
    void *p = realloc(*array, cap * item_size);
    if (!p) return false;
    *array = p;
    *capacity = cap;
    return true;
}

static Dir *scan_dir(const char *path, const char *name, Dir *parent, unsigned depth) {
    if (depth > 64) return NULL;
    DIR *stream = opendir(path);
    if (!stream) return NULL;
    Dir *dir = calloc(1, sizeof *dir);
    if (!dir) { closedir(stream); return NULL; }
    dir->name = dup_string(name);
    dir->path = dup_string(path);
    dir->parent = parent;
    bool ok = dir->name && dir->path;
    struct dirent *entry;
    while (ok && (entry = readdir(stream))) {
        if (entry->d_name[0] == '.') continue;
        size_t plen = strlen(path), nlen = strlen(entry->d_name);
        if (plen > SIZE_MAX - nlen - 2) { ok = false; break; }
        char *child_path = malloc(plen + nlen + 2);
        if (!child_path) { ok = false; break; }
        snprintf(child_path, plen + nlen + 2, "%s/%s", path, entry->d_name);
        struct stat st;
#ifdef _WIN32
        if (stat(child_path, &st) != 0) { free(child_path); ok = false; break; }
#else
        if (lstat(child_path, &st) != 0) { free(child_path); ok = false; break; }
#endif
        if (S_ISDIR(st.st_mode)) {
            Dir *child = scan_dir(child_path, entry->d_name, dir, depth + 1);
            free(child_path);
            if (!child || !grow_array((void **)&dir->dirs, &dir->cdirs, sizeof *dir->dirs, dir->ndirs + 1)) {
                free_tree(child);
                ok = false;
                break;
            }
            dir->dirs[dir->ndirs++] = child;
        } else if (S_ISREG(st.st_mode)) {
            File *f = calloc(1, sizeof *f);
            if (f) {
                f->name = dup_string(entry->d_name);
                f->path = child_path;
                f->size = (uint64_t)st.st_size;
                f->parent = dir;
            }
            if (!f || !f->name || !grow_array((void **)&dir->files, &dir->cfiles, sizeof *dir->files, dir->nfiles + 1)) {
                if (f) { free(f->name); free(f->path); free(f); }
                else free(child_path);
                ok = false;
                break;
            }
            dir->files[dir->nfiles++] = f;
        } else {
            free(child_path);  // symlinks and special files are not part of the image
        }
    }
    closedir(stream);
    if (!ok) { free_tree(dir); return NULL; }
    qsort(dir->dirs, dir->ndirs, sizeof *dir->dirs, dir_cmp);
    qsort(dir->files, dir->nfiles, sizeof *dir->files, file_cmp);
    return dir;
}

static bool flat_push_dir(Flat *l, Dir *d) {
    if (!grow_array((void **)&l->dirs, &l->cdirs, sizeof *l->dirs, l->ndirs + 1)) return false;
    l->dirs[l->ndirs++] = d;
    return true;
}
static bool flat_push_file(Flat *l, File *f) {
    if (!grow_array((void **)&l->files, &l->cfiles, sizeof *l->files, l->nfiles + 1)) return false;
    l->files[l->nfiles++] = f;
    return true;
}
static bool flatten(Dir *d, Flat *l) {
    for (size_t i = 0; i < d->nfiles; i++) if (!flat_push_file(l, d->files[i])) return false;
    for (size_t i = 0; i < d->ndirs; i++) if (!flat_push_dir(l, d->dirs[i])) return false;
    for (size_t i = 0; i < d->ndirs; i++) if (!flatten(d->dirs[i], l)) return false;
    return true;
}

static uint32_t name_hash(uint32_t parent, const char *name) {
    uint32_t h = parent ^ 123456789u;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) h = ((h >> 5) | (h << 27)) ^ *p;
    return h;
}
static uint32_t bucket_count(uint32_t n) {
    if (n < 3) return 3;
    if (n < 19) return n | 1;
    uint32_t c = n;
    while (c % 2 == 0 || c % 3 == 0 || c % 5 == 0 || c % 7 == 0 || c % 11 == 0 || c % 13 == 0 || c % 17 == 0) {
        if (c == UINT32_MAX) return 0;
        c++;
    }
    return c;
}
static uint32_t align4(uint32_t x) { return (x + 3u) & ~3u; }
static uint64_t align16(uint64_t x) { return (x + 15u) & ~15ull; }
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, sizeof v); }
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, sizeof v); }

static bool build_image(const char *dir, RomfsImage *img, char *error, size_t error_size) {
    Dir *root = scan_dir(dir, "", NULL, 0);
    Flat l = {0};
    uint8_t *dtab = NULL, *ftab = NULL;
    uint32_t *dbuckets = NULL, *fbuckets = NULL;
    bool ok = false;
    if (!root || !flat_push_dir(&l, root) || !flatten(root, &l)) {
        snprintf(error, error_size, "cannot scan RomFS directory");
        goto done;
    }
    if (!l.nfiles) { snprintf(error, error_size, "RomFS directory contains no files"); goto done; }

    uint64_t dsize64 = 0, fsize64 = 0;
    for (size_t i = 0; i < l.ndirs; i++) {
        uint64_t n = 0x18ull + align4((uint32_t)strlen(l.dirs[i]->name));
        l.dirs[i]->off = (uint32_t)dsize64;
        dsize64 += n;
    }
    for (size_t i = 0; i < l.nfiles; i++) {
        uint64_t n = 0x20ull + align4((uint32_t)strlen(l.files[i]->name));
        l.files[i]->off = (uint32_t)fsize64;
        fsize64 += n;
    }
    if (dsize64 > UINT32_MAX || fsize64 > UINT32_MAX || l.ndirs > UINT32_MAX || l.nfiles > UINT32_MAX) {
        snprintf(error, error_size, "RomFS metadata exceeds format limits");
        goto done;
    }
    uint64_t data = 0;
    for (size_t i = 0; i < l.nfiles; i++) {
        data = align16(data);
        l.files[i]->data_off = data;
        if (l.files[i]->size > UINT64_MAX - data) { snprintf(error, error_size, "RomFS file data size overflow"); goto done; }
        data += l.files[i]->size;
    }
    uint32_t nbd = bucket_count((uint32_t)l.ndirs), nbf = bucket_count((uint32_t)l.nfiles);
    if (!nbd || !nbf) {
        snprintf(error, error_size, "RomFS hash table size overflow");
        goto done;
    }
    dbuckets = malloc((size_t)nbd * sizeof *dbuckets);
    fbuckets = malloc((size_t)nbf * sizeof *fbuckets);
    dtab = calloc(1, (size_t)dsize64);
    ftab = calloc(1, (size_t)fsize64);
    if (!dbuckets || !fbuckets || !dtab || !ftab) { snprintf(error, error_size, "out of memory laying out RomFS"); goto done; }
    for (uint32_t i = 0; i < nbd; i++) dbuckets[i] = EMPTY;
    for (uint32_t i = 0; i < nbf; i++) fbuckets[i] = EMPTY;

    for (size_t i = 0; i < l.ndirs; i++) {
        Dir *d = l.dirs[i];
        uint8_t *e = dtab + d->off;
        uint32_t parent = d->parent ? d->parent->off : 0;
        uint32_t sibling = EMPTY;
        if (d->parent) for (size_t k = 0; k + 1 < d->parent->ndirs; k++)
            if (d->parent->dirs[k] == d) { sibling = d->parent->dirs[k + 1]->off; break; }
        uint32_t h = name_hash(parent, d->name) % nbd;
        put32(e, parent); put32(e + 4, sibling);
        put32(e + 8, d->ndirs ? d->dirs[0]->off : EMPTY);
        put32(e + 12, d->nfiles ? d->files[0]->off : EMPTY);
        put32(e + 16, dbuckets[h]);
        uint32_t nl = (uint32_t)strlen(d->name);
        put32(e + 20, nl);
        memcpy(e + 0x18, d->name, nl);
        dbuckets[h] = d->off;
    }
    for (size_t i = 0; i < l.nfiles; i++) {
        File *f = l.files[i];
        uint8_t *e = ftab + f->off;
        uint32_t sibling = EMPTY;
        for (size_t k = 0; k + 1 < f->parent->nfiles; k++)
            if (f->parent->files[k] == f) { sibling = f->parent->files[k + 1]->off; break; }
        uint32_t h = name_hash(f->parent->off, f->name) % nbf;
        put32(e, f->parent->off); put32(e + 4, sibling);
        put64(e + 8, f->data_off); put64(e + 16, f->size);
        put32(e + 24, fbuckets[h]);
        uint32_t nl = (uint32_t)strlen(f->name);
        put32(e + 28, nl);
        memcpy(e + 0x20, f->name, nl);
        fbuckets[h] = f->off;
    }

    if (data > UINT64_MAX - ROMFS_DATA_START - 3) {
        snprintf(error, error_size, "RomFS file data size overflow");
        goto done;
    }
    uint64_t dhash_off = (ROMFS_DATA_START + data + 3) & ~3ull;
    uint64_t dmeta_off = dhash_off + 4ull * nbd;
    uint64_t fhash_off = dmeta_off + dsize64;
    uint64_t fmeta_off = fhash_off + 4ull * nbf;
    if (dhash_off > UINT64_MAX - 4ull * nbd || dmeta_off > UINT64_MAX - dsize64 ||
        fhash_off > UINT64_MAX - 4ull * nbf || fmeta_off > UINT64_MAX - fsize64) {
        snprintf(error, error_size, "RomFS image size overflow");
        goto done;
    }
    uint64_t hv[10] = {0x50, dhash_off, 4ull * nbd, dmeta_off, dsize64,
                       fhash_off, 4ull * nbf, fmeta_off, fsize64, ROMFS_DATA_START};
    memcpy(img->header, hv, sizeof hv);
    img->tables_offset = dhash_off;
    img->tables_size = fmeta_off + fsize64 - dhash_off;
    img->tables = malloc((size_t)img->tables_size);
    img->files = calloc(l.nfiles, sizeof *img->files);
    if (!img->tables || !img->files) { snprintf(error, error_size, "out of memory storing RomFS metadata"); goto done; }
    memcpy(img->tables, dbuckets, 4ull * nbd);
    memcpy(img->tables + (dmeta_off - dhash_off), dtab, (size_t)dsize64);
    memcpy(img->tables + (fhash_off - dhash_off), fbuckets, 4ull * nbf);
    memcpy(img->tables + (fmeta_off - dhash_off), ftab, (size_t)fsize64);
    img->size = fmeta_off + fsize64;
    img->nfiles = l.nfiles;
    for (size_t i = 0; i < l.nfiles; i++) {
        img->files[i].path = dup_string(l.files[i]->path);
        img->files[i].start = ROMFS_DATA_START + l.files[i]->data_off;
        img->files[i].size = l.files[i]->size;
        if (!img->files[i].path) { snprintf(error, error_size, "out of memory storing RomFS paths"); goto done; }
    }
    ok = true;

done:
    free(dtab); free(ftab); free(dbuckets); free(fbuckets);
    free(l.dirs); free(l.files); free_tree(root);
    if (!ok) {
        free(img->tables); img->tables = NULL;
        if (img->files) for (size_t i = 0; i < img->nfiles; i++) free(img->files[i].path);
        free(img->files); img->files = NULL; img->nfiles = 0;
    }
    return ok;
}

RomfsImage *romfs_image_open(const char *dir, char *error, size_t error_size) {
    if (!dir || !*dir) { if (error && error_size) snprintf(error, error_size, "empty RomFS directory path"); return NULL; }
    RomfsImage *img = calloc(1, sizeof *img);
    if (!img) { if (error && error_size) snprintf(error, error_size, "out of memory opening RomFS"); return NULL; }
    if (!build_image(dir, img, error, error_size)) { romfs_image_close(img); return NULL; }
    return img;
}

uint64_t romfs_image_size(const RomfsImage *image) { return image ? image->size : 0; }

ssize_t romfs_image_pread(RomfsImage *image, void *dst_, uint64_t size, uint64_t offset) {
    if (!image || (!dst_ && size) || size > (uint64_t)SSIZE_MAX || offset > UINT64_MAX - size) return -1;
    uint8_t *dst = dst_;
    memset(dst, 0, (size_t)size);
    uint64_t end = offset + size;
    if (offset < sizeof image->header) {
        uint64_t n = (end < sizeof image->header ? end : sizeof image->header) - offset;
        memcpy(dst, image->header + offset, (size_t)n);
    }
    uint64_t tables_end = image->tables_offset + image->tables_size;
    if (offset < tables_end && end > image->tables_offset) {
        uint64_t a = offset > image->tables_offset ? offset : image->tables_offset;
        uint64_t b = end < tables_end ? end : tables_end;
        memcpy(dst + (size_t)(a - offset), image->tables + (size_t)(a - image->tables_offset), (size_t)(b - a));
    }
    for (size_t i = 0; i < image->nfiles; i++) {
        ImageFile *f = &image->files[i];
        uint64_t file_end = f->start + f->size;
        uint64_t a = offset > f->start ? offset : f->start;
        uint64_t b = end < file_end ? end : file_end;
        if (a >= b) continue;
#ifdef O_CLOEXEC
        int fd = open(f->path, O_RDONLY | O_CLOEXEC);
#else
        int fd = open(f->path, O_RDONLY);
#endif
        if (fd < 0) return -1;
        ssize_t got = pread(fd, dst + (size_t)(a - offset), (size_t)(b - a), (off_t)(a - f->start));
        int saved_errno = errno;
        close(fd);
        errno = saved_errno;
        if (got != (ssize_t)(b - a)) return -1;
    }
    return (ssize_t)size;
}

void romfs_image_close(RomfsImage *image) {
    if (!image) return;
    free(image->tables);
    for (size_t i = 0; i < image->nfiles; i++) free(image->files[i].path);
    free(image->files);
    free(image);
}
