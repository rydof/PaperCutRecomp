#include "tests/harness/pc_test.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "runtime/compat/settings.h"
#include "runtime/hle.h"
#include "runtime/ipc.h"
#include "runtime/romfs_image.h"
#include "runtime/save_editor.h"
#include "runtime/services/fs.h"

#define FS_INVALID_ARGUMENT MAKE_RESULT(2, 6001)
#define FS_PATH_NOT_FOUND   MAKE_RESULT(2, 1)
#define FS_ENTRY_EXISTS     MAKE_RESULT(2, 2)
#define FS_OUT_OF_RESOURCES MAKE_RESULT(2, 3200)
#define FS_MAX_PATH         0x301
#define FS_DIR_ENTRY_SIZE   0x310

typedef struct {
    char name[FS_MAX_PATH];
    uint8_t pad[3];
    int8_t type;
    uint8_t pad2[3];
    int64_t file_size;
} TestFsDirEntry;

/* ---- Minimal IPC / runtime stubs for fs.c ---- */
Service *service_new(const char *name, ServiceHandler handler, void *state) {
    Service *s = calloc(1, sizeof *s);
    if (!s) abort();
    s->name = strdup(name ? name : "");
    s->handler = handler;
    s->state = state;
    return s;
}

void ipc_return_object(IpcResp *resp, Service *s) {
    if (resp->nobjects >= 8) abort();
    resp->objects[resp->nobjects++] = s;
}

void rt_fatal_trace(void) {
    abort();
}

/* ---- Local temp tree helpers (always cleaned up inside tests) ---- */
static void rm_rf(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                char child[4096];
                snprintf(child, sizeof child, "%s/%s", path, de->d_name);
                rm_rf(child);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        unlink(path);
    }
}

static void make_tmp_dir(char *buf, size_t cap, const char *prefix) {
    snprintf(buf, cap, "/tmp/%s-XXXXXX", prefix);
    PC_ASSERT(mkdtemp(buf) != NULL, "mkdtemp failed");
}

static void write_file_bytes(const char *path, const void *data, size_t len) {
    FILE *f = fopen(path, "wb");
    PC_ASSERT(f != NULL, "fopen write failed");
    if (len > 0) {
        PC_EQ_U64(fwrite(data, 1, len, f), len, "fwrite length");
    }
    PC_EQ_INT(fclose(f), 0, "fclose write");
}

static int count_open_fds(void) {
    DIR *d = opendir("/proc/self/fd");
    if (!d) return -1;
    int count = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] != '.') count++;
    }
    closedir(d);
    return count;
}

static uint32_t romfs_name_hash(uint32_t parent, const char *name) {
    uint32_t h = parent ^ 123456789u;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        h = ((h >> 5) | (h << 27)) ^ *p;
    }
    return h;
}

static uint32_t rd_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

static uint64_t rd_u64(const uint8_t *p) {
    uint64_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

static bool romfs_find_dir(const uint8_t *img, uint64_t dhash_off, uint64_t dhash_sz,
                           uint64_t dmeta_off, uint32_t parent_off, const char *name,
                           uint32_t *out_off) {
    uint32_t nbuckets = (uint32_t)(dhash_sz / 4);
    uint32_t bucket = romfs_name_hash(parent_off, name) % nbuckets;
    uint32_t cur = rd_u32(img + dhash_off + (size_t)bucket * 4);
    size_t nlen = strlen(name);
    while (cur != 0xffffffffu) {
        const uint8_t *e = img + dmeta_off + cur;
        uint32_t p = rd_u32(e + 0);
        uint32_t hash_next = rd_u32(e + 16);
        uint32_t elen = rd_u32(e + 20);
        if (p == parent_off && elen == nlen && memcmp(e + 0x18, name, nlen) == 0) {
            if (out_off) *out_off = cur;
            return true;
        }
        cur = hash_next;
    }
    return false;
}

static bool romfs_find_file(const uint8_t *img, uint64_t fhash_off, uint64_t fhash_sz,
                            uint64_t fmeta_off, uint32_t parent_off, const char *name,
                            uint64_t *out_data_off, uint64_t *out_size) {
    uint32_t nbuckets = (uint32_t)(fhash_sz / 4);
    uint32_t bucket = romfs_name_hash(parent_off, name) % nbuckets;
    uint32_t cur = rd_u32(img + fhash_off + (size_t)bucket * 4);
    size_t nlen = strlen(name);
    while (cur != 0xffffffffu) {
        const uint8_t *e = img + fmeta_off + cur;
        uint32_t p = rd_u32(e + 0);
        uint64_t data_off = rd_u64(e + 8);
        uint64_t fsize = rd_u64(e + 16);
        uint32_t hash_next = rd_u32(e + 24);
        uint32_t elen = rd_u32(e + 28);
        if (p == parent_off && elen == nlen && memcmp(e + 0x20, name, nlen) == 0) {
            if (out_data_off) *out_data_off = data_off;
            if (out_size) *out_size = fsize;
            return true;
        }
        cur = hash_next;
    }
    return false;
}

/* ============================================================================
 * 1. save_editor.c tests
 * ============================================================================ */

PC_TEST(input_vfs, save_editor_roundtrip_atomic_and_metadata) {
    char dir[256];
    make_tmp_dir(dir, sizeof dir, "pc-save");

    SnipperSaveData d;
    save_editor_init_default(&d);
    PC_ASSERT(d.world_unlocks[0] == true, "world 0 unlocked by default");
    PC_ASSERT(d.world_unlocks[1] == false, "world 1 locked by default");
    PC_EQ_INT(d.music, 1, "default music");
    PC_EQ_INT(d.sfx, 1, "default sfx");
    PC_EQ_INT(d.control_scheme, 0, "default control_scheme");
    PC_ASSERT(save_editor_save(dir, &d), "save default");

    /* Verify save.bin == 5963B, version.bin == 4B BE 14, and no .tmp files left behind */
    char p[512];
    struct stat st;
    snprintf(p, sizeof p, "%s/save.bin", dir);
    PC_EQ_INT(stat(p, &st), 0, "save.bin exists");
    PC_EQ_INT(st.st_size, 5963, "save.bin exact 5963 bytes");

    snprintf(p, sizeof p, "%s/version.bin", dir);
    PC_EQ_INT(stat(p, &st), 0, "version.bin exists");
    PC_EQ_INT(st.st_size, 4, "version.bin exact 4 bytes");
    uint8_t ver[4] = {0};
    FILE *vf = fopen(p, "rb");
    PC_ASSERT(vf != NULL, "open version.bin");
    PC_EQ_U64(fread(ver, 1, 4, vf), 4, "read version.bin");
    fclose(vf);
    uint8_t want_ver[4] = {0, 0, 0, 14};
    PC_EQ_MEM(ver, want_ver, 4, "version.bin BE 14");

    snprintf(p, sizeof p, "%s/save.bin.tmp", dir);
    PC_ASSERT(stat(p, &st) != 0, "no save.bin.tmp leftover");
    snprintf(p, sizeof p, "%s/version.bin.tmp", dir);
    PC_ASSERT(stat(p, &st) != 0, "no version.bin.tmp leftover");

    /* Exact equality after reload */
    SnipperSaveData loaded;
    PC_ASSERT(save_editor_load(dir, &loaded), "load default");
    PC_EQ_MEM(&loaded, &d, sizeof d, "default save exact roundtrip");

    /* Full field coverage round-trip (every level world/complete/bonus, hovered, unlocks, flags, options) */
    for (int i = 0; i < SAVE_MAX_LEVELS; i++) {
        d.levels[i].world = (i % 8);
        d.levels[i].complete = (i % 3 == 0);
        d.levels[i].bonus_complete = (i % 5 == 0);
    }
    static const int ss_slots[9] = {0, 1, 2, 3, 4, 5, 7, 8, 9};
    for (int si = 0; si < 9; si++) {
        int w = ss_slots[si];
        for (int l = 0; l < SAVE_LEVELS_PER_WORLD; l++) {
            d.screen_hovered[w][l] = ((w + l) % 2 == 0);
        }
    }
    for (int w = 0; w < SAVE_MAX_WORLDS; w++) {
        d.world_unlocks[w] = (w % 2 == 0);
    }
    d.played_tutorial = true;
    d.unlocked_random_shape = true;
    d.shown_unlocked_random_shape = true;
    d.music = 0;
    d.sfx = 1;
    d.control_scheme = 2;

    PC_ASSERT(save_editor_save(dir, &d), "save full fields");
    PC_ASSERT(save_editor_load(dir, &loaded), "load full fields");
    PC_EQ_MEM(&loaded, &d, sizeof d, "all fields exact roundtrip");

    /* Leading-zero-padded recovery */
    snprintf(p, sizeof p, "%s/save.bin", dir);
    FILE *sf = fopen(p, "rb");
    PC_ASSERT(sf != NULL, "reopen save.bin");
    uint8_t buf[5963];
    PC_EQ_U64(fread(buf, 1, sizeof buf, sf), sizeof buf, "read 5963B");
    fclose(sf);

    uint8_t zeros[256] = {0};
    sf = fopen(p, "wb");
    PC_ASSERT(sf != NULL, "rewrite padded save.bin");
    PC_EQ_U64(fwrite(zeros, 1, sizeof zeros, sf), sizeof zeros, "write zero padding");
    PC_EQ_U64(fwrite(buf, 1, sizeof buf, sf), sizeof buf, "write payload");
    fclose(sf);

    memset(&loaded, 0, sizeof loaded);
    PC_ASSERT(save_editor_load(dir, &loaded), "load leading-zero-padded save.bin");
    PC_EQ_MEM(&loaded, &d, sizeof d, "padded recovery exact equality");

    /* Metadata consistency across all 7 worlds & 100 levels */
    PC_EQ_INT(save_editor_world_count(), 7, "7 worlds");
    PC_EQ_INT(save_editor_world_index_at(-1), -1, "world index -1 out of range");
    PC_EQ_INT(save_editor_world_index_at(7), -1, "world index 7 out of range");
    PC_ASSERT(save_editor_world_name(99) == NULL, "unknown world name NULL");
    PC_ASSERT(save_editor_world_id(99) == NULL, "unknown world id NULL");
    PC_EQ_INT(save_editor_level_count(99), 0, "unknown world level count 0");
    PC_ASSERT(save_editor_get_level(0, 99) == NULL, "unknown level NULL");

    bool seen_slots[SAVE_MAX_LEVELS] = {false};
    int total_levels = 0;
    for (int wi = 0; wi < save_editor_world_count(); wi++) {
        int widx = save_editor_world_index_at(wi);
        PC_ASSERT(widx >= 0 && widx < SAVE_MAX_WORLDS, "valid world_idx");
        PC_ASSERT(save_editor_world_name(widx) != NULL, "world name present");
        PC_ASSERT(save_editor_world_id(widx) != NULL, "world id present");
        int lc = save_editor_level_count(widx);
        PC_ASSERT(lc > 0, "world has levels");
        total_levels += lc;
        for (int li = 0; li < lc; li++) {
            const SaveLevelMeta *m = save_editor_get_level(widx, li);
            PC_ASSERT(m != NULL, "level metadata present");
            PC_EQ_INT(m->world_idx, widx, "level world_idx matches");
            PC_EQ_INT(m->level_idx, li, "level_idx matches");
            PC_ASSERT(m->name != NULL && m->name[0] != '\0', "level name non-empty");
            PC_ASSERT(m->slot_index >= 0 && m->slot_index < SAVE_MAX_LEVELS, "slot_index in [0,249]");
            PC_ASSERT(!seen_slots[m->slot_index], "no duplicate slot_index");
            seen_slots[m->slot_index] = true;
        }
    }
    PC_EQ_INT(total_levels, 100, "100 total levels across 7 worlds");

    rm_rf(dir);
}

PC_TEST_FORK(input_vfs, save_editor_resolve_dir_precedence) {
    char out[256];
    unsetenv("PAPERCUT_SAVE_DIR");
    g_settings.save_dir[0] = '\0';
    save_editor_resolve_dir(out, sizeof out);
    PC_EQ_STR(out, "save", "default save dir");

    snprintf(g_settings.save_dir, sizeof g_settings.save_dir, "/tmp/settings_save");
    save_editor_resolve_dir(out, sizeof out);
    PC_EQ_STR(out, "/tmp/settings_save", "settings save_dir overrides default");

    setenv("PAPERCUT_SAVE_DIR", "/tmp/env_save", 1);
    save_editor_resolve_dir(out, sizeof out);
    PC_EQ_STR(out, "/tmp/env_save", "PAPERCUT_SAVE_DIR overrides settings");
}

PC_TEST(input_vfs, save_editor_load_validates_version_bin_and_stream_markers) {
    char dir[256];
    make_tmp_dir(dir, sizeof dir, "pc-save-invalid");

    SnipperSaveData d;
    save_editor_init_default(&d);
    PC_ASSERT(save_editor_save(dir, &d), "save baseline");

    char save_path[512], ver_path[512];
    snprintf(save_path, sizeof save_path, "%s/save.bin", dir);
    snprintf(ver_path, sizeof ver_path, "%s/version.bin", dir);

    uint8_t good[5963];
    FILE *f = fopen(save_path, "rb");
    PC_ASSERT(f != NULL, "open baseline save.bin");
    PC_EQ_U64(fread(good, 1, sizeof good, f), sizeof good, "read baseline save.bin");
    fclose(f);

    const uint8_t good_ver[4] = {0, 0, 0, 14};
    SnipperSaveData out;

    /* Missing or invalid version.bin rejects before parsing save.bin */
    PC_EQ_INT(unlink(ver_path), 0, "remove version.bin");
    PC_ASSERT(!save_editor_load(dir, &out), "missing version.bin rejected");
    write_file_bytes(ver_path, good_ver, 3);
    PC_ASSERT(!save_editor_load(dir, &out), "short version.bin rejected");
    uint8_t bad_ver[4] = {0, 0, 0, 13};
    write_file_bytes(ver_path, bad_ver, sizeof bad_ver);
    PC_ASSERT(!save_editor_load(dir, &out), "wrong schema version rejected");
    write_file_bytes(ver_path, good_ver, sizeof good_ver);

    /* Missing, truncated, zero-prefixed, and malformed streams */
    PC_EQ_INT(unlink(save_path), 0, "remove save.bin");
    PC_ASSERT(!save_editor_load(dir, &out), "missing save.bin rejected");

    write_file_bytes(save_path, good, 5961);
    PC_ASSERT(!save_editor_load(dir, &out), "truncated save.bin rejected");

    uint8_t zeros[5963] = {0};
    write_file_bytes(save_path, zeros, sizeof zeros);
    PC_ASSERT(!save_editor_load(dir, &out), "all-zero save.bin rejected");

    uint8_t bad[5963];
    memcpy(bad, good, sizeof bad);
    bad[1] = 0x02;
    write_file_bytes(save_path, bad, sizeof bad);
    PC_ASSERT(!save_editor_load(dir, &out), "bad MS-NRBF stream header rejected");

    static const uint8_t opt_marker[] = "\x07Options\x03\x00\x00\x00\x05music";
    static const uint8_t lvl_marker[] = "\x0bLevelStatus\x03\x00\x00\x00\x05World";
    static const uint8_t wu_marker[]  = "\x0f\x05\x00\x00\x00\x0a\x00\x00\x00\x01";
    static const uint8_t ps_marker[]  = "\x07Options\x02\x00\x00\x00\x02\x00\x00\x00";
    const uint8_t *markers[] = {opt_marker, lvl_marker, wu_marker, ps_marker};
    const size_t marker_lens[] = {
        sizeof opt_marker - 1, sizeof lvl_marker - 1,
        sizeof wu_marker - 1, sizeof ps_marker - 1,
    };
    for (size_t i = 0; i < sizeof markers / sizeof markers[0]; i++) {
        memcpy(bad, good, sizeof bad);
        uint8_t *hit = memmem(bad, sizeof bad, markers[i], marker_lens[i]);
        PC_ASSERT(hit != NULL, "save stream contains expected marker");
        memset(hit, 0, marker_lens[i]);
        write_file_bytes(save_path, bad, sizeof bad);
        PC_ASSERT(!save_editor_load(dir, &out), "missing save marker rejected");
    }

    write_file_bytes(save_path, good, sizeof good);
    PC_ASSERT(save_editor_load(dir, &out), "baseline loads after restoring valid files");
    PC_EQ_MEM(&out, &d, sizeof d, "baseline data unchanged");

    /* Path whose version.bin suffix would overflow SAVE_PATH_MAX is rejected. */
    char longdir[4090];
    memset(longdir, 'a', sizeof longdir - 1);
    longdir[sizeof longdir - 1] = '\0';
    PC_ASSERT(!save_editor_load(longdir, &out), "overlong save dir rejected");

    rm_rf(dir);
}

PC_TEST(input_vfs, save_editor_load_parses_legacy_int32_options) {
    char dir[256];
    make_tmp_dir(dir, sizeof dir, "pc-save-legacy-opts");

    SnipperSaveData d;
    save_editor_init_default(&d);
    d.played_tutorial = true;
    d.unlocked_random_shape = true;
    d.shown_unlocked_random_shape = true;
    PC_ASSERT(save_editor_save(dir, &d), "save baseline");

    char save_path[512];
    snprintf(save_path, sizeof save_path, "%s/save.bin", dir);
    FILE *f = fopen(save_path, "rb");
    PC_ASSERT(f != NULL, "open baseline save.bin");
    uint8_t good[5963];
    PC_EQ_U64(fread(good, 1, sizeof good, f), sizeof good, "read baseline save.bin");
    fclose(f);

    static const uint8_t opt_marker[] = "\x07Options\x03\x00\x00\x00\x05music";
    uint8_t *opt_hdr = memmem(good, sizeof good, opt_marker, sizeof opt_marker - 1);
    PC_ASSERT(opt_hdr != NULL, "find Options header");
    size_t opt_off = (size_t)(opt_hdr - good);
    PC_ASSERT(opt_hdr[39] == 0x01 && opt_hdr[40] == 0x01 && opt_hdr[41] == 0x08,
              "baseline options use bool/bool/int32");

    /* Switch music and sfx type info from Boolean to Int32 and grow values 6 -> 12 bytes. */
    opt_hdr[39] = 0x08;
    opt_hdr[40] = 0x08;
    const uint8_t legacy_vals[12] = {
        7, 0, 0, 0,
        0xFE, 0xFF, 0xFF, 0xFF,  /* -2 */
        3, 0, 0, 0,
    };
    const size_t vals_off = opt_off + 46;
    uint8_t legacy[5963 + 6];
    memcpy(legacy, good, vals_off);
    memcpy(legacy + vals_off, legacy_vals, sizeof legacy_vals);
    memcpy(legacy + vals_off + sizeof legacy_vals, good + vals_off + 6,
           sizeof good - vals_off - 6);
    write_file_bytes(save_path, legacy, sizeof legacy);

    SnipperSaveData loaded;
    PC_ASSERT(save_editor_load(dir, &loaded), "legacy int32 options load");
    PC_EQ_INT(loaded.music, 7, "legacy music");
    PC_EQ_INT(loaded.sfx, -2, "legacy sfx");
    PC_EQ_INT(loaded.control_scheme, 3, "legacy control_scheme");
    PC_EQ_INT(loaded.played_tutorial, 1, "progress bool preserved");
    PC_EQ_INT(loaded.unlocked_random_shape, 1, "unlocked bool preserved");
    PC_EQ_INT(loaded.shown_unlocked_random_shape, 1, "shown bool preserved");
    PC_EQ_INT(loaded.world_unlocks[0], 1, "world unlock preserved");

    rm_rf(dir);
}

PC_TEST(input_vfs, save_editor_save_failure_cleanup) {
    char dir[256];
    make_tmp_dir(dir, sizeof dir, "pc-save-fail");
    SnipperSaveData d;
    save_editor_init_default(&d);

    /* Parent component is a regular file -> mkdir_recursive fails. */
    char blocker[512], nested[512];
    snprintf(blocker, sizeof blocker, "%s/blocker", dir);
    write_file_bytes(blocker, "x", 1);
    snprintf(nested, sizeof nested, "%s/blocker/child", dir);
    PC_ASSERT(!save_editor_save(nested, &d), "save under regular file rejected");

    /* version.bin.tmp is a directory -> opening temp file fails. */
    char tdir[512], tfile[512];
    snprintf(tdir, sizeof tdir, "%s/vtmp", dir);
    PC_EQ_INT(mkdir(tdir, 0755), 0, "mkdir vtmp");
    snprintf(tfile, sizeof tfile, "%s/version.bin.tmp", tdir);
    PC_EQ_INT(mkdir(tfile, 0755), 0, "mkdir version.bin.tmp");
    PC_ASSERT(!save_editor_save(tdir, &d), "save fails when version temp path is a directory");
    struct stat st;
    PC_EQ_INT(stat(tfile, &st), 0, "pre-existing version.bin.tmp directory untouched");

    /* Rename fails because version.bin is a directory; temp file must be removed. */
    char rdir[512], rfile[512], rtmp[512];
    snprintf(rdir, sizeof rdir, "%s/rfail", dir);
    PC_EQ_INT(mkdir(rdir, 0755), 0, "mkdir rfail");
    snprintf(rfile, sizeof rfile, "%s/version.bin", rdir);
    PC_EQ_INT(mkdir(rfile, 0755), 0, "mkdir version.bin");
    snprintf(rtmp, sizeof rtmp, "%s/version.bin.tmp", rdir);
    PC_ASSERT(!save_editor_save(rdir, &d), "save fails when rename target is a directory");
    PC_ASSERT(stat(rtmp, &st) != 0, "failed rename removes version.bin.tmp");
    PC_EQ_INT(stat(rfile, &st), 0, "rename target directory preserved");

    /* Write failure (via /dev/full symlink) must also remove the temp file. */
    if (access("/dev/full", W_OK) == 0) {
        char fdir[512], ffile[512], ftmp[512];
        snprintf(fdir, sizeof fdir, "%s/ffail", dir);
        PC_EQ_INT(mkdir(fdir, 0755), 0, "mkdir ffail");
        snprintf(ffile, sizeof ffile, "%s/version.bin", fdir);
        snprintf(ftmp, sizeof ftmp, "%s/version.bin.tmp", fdir);
        PC_EQ_INT(symlink("/dev/full", ftmp), 0, "symlink version.bin.tmp -> /dev/full");
        PC_ASSERT(!save_editor_save(fdir, &d), "save fails when temp write returns ENOSPC");
        PC_ASSERT(lstat(ftmp, &st) != 0, "failed temp write removes symlink temp file");
        PC_ASSERT(lstat(ffile, &st) != 0, "version.bin target never renamed");
    }

    /* Second write_atomic failure (save.bin target is a directory) also cleans temp file. */
    char sdir[512], sfile[512], stmp[512];
    snprintf(sdir, sizeof sdir, "%s/sfail", dir);
    PC_EQ_INT(mkdir(sdir, 0755), 0, "mkdir sfail");
    snprintf(sfile, sizeof sfile, "%s/save.bin", sdir);
    PC_EQ_INT(mkdir(sfile, 0755), 0, "mkdir save.bin");
    snprintf(stmp, sizeof stmp, "%s/save.bin.tmp", sdir);
    PC_ASSERT(!save_editor_save(sdir, &d), "save fails when save.bin target is a directory");
    PC_ASSERT(stat(stmp, &st) != 0, "failed save.bin rename removes save.bin.tmp");
    char ver[512];
    snprintf(ver, sizeof ver, "%s/version.bin", sdir);
    PC_EQ_INT(stat(ver, &st), 0, "version.bin written before save.bin failure");

    rm_rf(dir);
}

/* ============================================================================
 * 2. romfs_image.c tests
 * ============================================================================ */

PC_TEST(input_vfs, romfs_image_tree_hash_symlinks_and_pread) {
    char dir[256], empty_dir[256], err[256];
    make_tmp_dir(dir, sizeof dir, "pc-romfs");
    make_tmp_dir(empty_dir, sizeof empty_dir, "pc-romfs-empty");

    /* Rejection cases */
    PC_ASSERT(romfs_image_open(NULL, err, sizeof err) == NULL, "NULL dir rejected");
    PC_ASSERT(romfs_image_open("", err, sizeof err) == NULL, "empty path rejected");
    PC_ASSERT(romfs_image_open("/tmp/pc-romfs-does-not-exist-xyz", err, sizeof err) == NULL, "missing dir rejected");
    PC_ASSERT(romfs_image_open(empty_dir, err, sizeof err) == NULL, "empty dir rejected");

    /* Nested tree + empty file + multi-KB file + alignment test files + symlinks */
    char p[512];
    snprintf(p, sizeof p, "%s/sub", dir);
    PC_EQ_INT(mkdir(p, 0755), 0, "mkdir sub");
    snprintf(p, sizeof p, "%s/sub/nested", dir);
    PC_EQ_INT(mkdir(p, 0755), 0, "mkdir sub/nested");

    const char *a_data = "Hello-RomFS!!";  /* 13 bytes (non-16-aligned!) */
    const char *b_data = "SecondFileAfterAlignment";  /* 24 bytes */
    uint8_t multi_kb[5120];
    for (size_t i = 0; i < sizeof multi_kb; i++) multi_kb[i] = (uint8_t)(i * 131u + 7u);
    const char *deep_data = "DeepNestedContent";

    snprintf(p, sizeof p, "%s/a.bin", dir);
    write_file_bytes(p, a_data, 13);
    snprintf(p, sizeof p, "%s/b.bin", dir);
    write_file_bytes(p, b_data, 24);
    snprintf(p, sizeof p, "%s/empty.bin", dir);
    write_file_bytes(p, "", 0);
    snprintf(p, sizeof p, "%s/multi_kb.bin", dir);
    write_file_bytes(p, multi_kb, sizeof multi_kb);
    snprintf(p, sizeof p, "%s/sub/nested/deep.bin", dir);
    write_file_bytes(p, deep_data, strlen(deep_data));

    /* Symlink and dangling symlink must be ignored */
    snprintf(p, sizeof p, "%s/link.bin", dir);
    PC_EQ_INT(symlink("a.bin", p), 0, "create symlink");
    snprintf(p, sizeof p, "%s/dangling.bin", dir);
    PC_EQ_INT(symlink("/nonexistent_target", p), 0, "create dangling symlink");

    RomfsImage *img = romfs_image_open(dir, err, sizeof err);
    PC_ASSERT(img != NULL, err);
    uint64_t total_sz = romfs_image_size(img);
    PC_ASSERT(total_sz > 0x200 + sizeof multi_kb, "total size covers header + data + tables");

    /* Read entire RomFS image into memory to inspect header, alignment, and hash buckets */
    uint8_t *full = malloc((size_t)total_sz);
    PC_ASSERT(full != NULL, "malloc full image");
    PC_EQ_INT(romfs_image_pread(img, full, total_sz, 0), (ssize_t)total_sz, "pread entire image");

    uint64_t hv[10];
    memcpy(hv, full, sizeof hv);
    PC_EQ_U64(hv[0], 0x50, "RomFS header magic/size 0x50");
    PC_EQ_U64(hv[9], 0x200, "RomFS data start 0x200");
    uint64_t dhash_off = hv[1], dhash_sz = hv[2], dmeta_off = hv[3];
    uint64_t fhash_off = hv[5], fhash_sz = hv[6], fmeta_off = hv[7];

    /* Walk directory hash buckets */
    uint32_t root_off = 0, sub_off = 0, nested_off = 0;
    PC_ASSERT(romfs_find_dir(full, dhash_off, dhash_sz, dmeta_off, 0, "", &root_off), "find root dir");
    PC_EQ_U64(root_off, 0, "root dir at off 0");
    PC_ASSERT(romfs_find_dir(full, dhash_off, dhash_sz, dmeta_off, root_off, "sub", &sub_off), "find sub dir");
    PC_ASSERT(romfs_find_dir(full, dhash_off, dhash_sz, dmeta_off, sub_off, "nested", &nested_off), "find nested dir");

    /* Walk file hash buckets & verify 16B alignment + symlinks omitted */
    uint64_t a_off = 0, a_sz = 0, b_off = 0, b_sz = 0, e_off = 0, e_sz = 0, m_off = 0, m_sz = 0, d_off = 0, d_sz = 0;
    PC_ASSERT(romfs_find_file(full, fhash_off, fhash_sz, fmeta_off, root_off, "a.bin", &a_off, &a_sz), "find a.bin");
    PC_ASSERT(romfs_find_file(full, fhash_off, fhash_sz, fmeta_off, root_off, "b.bin", &b_off, &b_sz), "find b.bin");
    PC_ASSERT(romfs_find_file(full, fhash_off, fhash_sz, fmeta_off, root_off, "empty.bin", &e_off, &e_sz), "find empty.bin");
    PC_ASSERT(romfs_find_file(full, fhash_off, fhash_sz, fmeta_off, root_off, "multi_kb.bin", &m_off, &m_sz), "find multi_kb.bin");
    PC_ASSERT(romfs_find_file(full, fhash_off, fhash_sz, fmeta_off, nested_off, "deep.bin", &d_off, &d_sz), "find deep.bin");
    PC_ASSERT(!romfs_find_file(full, fhash_off, fhash_sz, fmeta_off, root_off, "link.bin", NULL, NULL), "symlink skipped");
    PC_ASSERT(!romfs_find_file(full, fhash_off, fhash_sz, fmeta_off, root_off, "dangling.bin", NULL, NULL), "dangling skipped");

    PC_EQ_U64(a_off % 16, 0, "a.bin 16B aligned");
    PC_EQ_U64(b_off % 16, 0, "b.bin 16B aligned");
    PC_EQ_U64(e_off % 16, 0, "empty.bin 16B aligned");
    PC_EQ_U64(m_off % 16, 0, "multi_kb.bin 16B aligned");
    PC_EQ_U64(d_off % 16, 0, "deep.bin 16B aligned");
    PC_EQ_U64(a_sz, 13, "a.bin size");
    PC_EQ_U64(e_sz, 0, "empty.bin size");
    PC_EQ_U64(m_sz, sizeof multi_kb, "multi_kb.bin size");

    /* Partial read inside multi_kb.bin */
    uint8_t slice[256];
    PC_EQ_INT(romfs_image_pread(img, slice, sizeof slice, 0x200 + m_off + 1000), (ssize_t)sizeof slice, "partial multi_kb pread");
    PC_EQ_MEM(slice, multi_kb + 1000, sizeof slice, "partial multi_kb content");

    /* Cross-boundary read spanning a.bin (13B) + 3B zero pad + b.bin (24B) */
    uint8_t cross[40];
    PC_EQ_INT(romfs_image_pread(img, cross, sizeof cross, 0x200 + a_off), (ssize_t)sizeof cross, "cross-boundary pread");
    PC_EQ_MEM(cross, a_data, 13, "cross-boundary part 1 (a.bin)");
    uint8_t pad3[3] = {0, 0, 0};
    PC_EQ_MEM(cross + 13, pad3, 3, "cross-boundary 16B zero padding");
    PC_EQ_MEM(cross + 16, b_data, 24, "cross-boundary part 2 (b.bin)");

    /* Past-EOF zero fill */
    uint8_t tail_buf[64];
    memset(tail_buf, 0xAA, sizeof tail_buf);
    PC_EQ_INT(romfs_image_pread(img, tail_buf, sizeof tail_buf, total_sz - 16), 64, "past-EOF returns requested size");
    PC_EQ_MEM(tail_buf, full + total_sz - 16, 16, "past-EOF valid tail bytes");
    uint8_t zeros48[48] = {0};
    PC_EQ_MEM(tail_buf + 16, zeros48, 48, "past-EOF bytes zero-filled");

    /* Error cases */
    PC_EQ_INT(romfs_image_pread(img, NULL, 16, 0), -1, "NULL dst rejected");
    PC_EQ_INT(romfs_image_pread(img, tail_buf, 16, UINT64_MAX - 8), -1, "offset+size overflow rejected");
    PC_EQ_INT(romfs_image_pread(img, tail_buf, (uint64_t)SSIZE_MAX + 1, 0), -1, "size > SSIZE_MAX rejected");

    free(full);
    romfs_image_close(img);
    rm_rf(dir);
    rm_rf(empty_dir);
}

/* ============================================================================
 * 3. fs.c fsp-srv, IFileSystem CRUD, traversal rejection, errors, on_close
 * ============================================================================ */

PC_TEST_FORK(input_vfs, fs_fsp_srv_crud_traversal_and_cleanup) {
    char tmp_root[256], romfs_dir[256], save_dir[256], err[256];
    make_tmp_dir(tmp_root, sizeof tmp_root, "pc-vfs");
    snprintf(romfs_dir, sizeof romfs_dir, "%s/romfs", tmp_root);
    snprintf(save_dir, sizeof save_dir, "%s/save", tmp_root);
    PC_EQ_INT(mkdir(romfs_dir, 0755), 0, "mkdir romfs");
    PC_EQ_INT(mkdir(save_dir, 0755), 0, "mkdir save");

    char sample_path[512];
    snprintf(sample_path, sizeof sample_path, "%s/hello.txt", romfs_dir);
    write_file_bytes(sample_path, "RomFS-Hello", 11);

    PC_ASSERT(fs_service_init(romfs_dir, err, sizeof err), err);
    Service *fsp = fs_service_new();
    PC_ASSERT(fsp != NULL, "fs_service_new");

    /* SetCurrentProcess (cmd 1) and unsupported fsp-srv cmd */
    IpcReq req = {.cmd = 1};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "SetCurrentProcess");

    req = (IpcReq){.cmd = 9999};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "unknown fsp-srv cmd rejected");

    /* OpenDataStorageByCurrentProcess (cmd 200) -> IStorage */
    req = (IpcReq){.cmd = 200};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenDataStorageByCurrentProcess");
    PC_EQ_INT(resp.nobjects, 1, "IStorage returned");
    Service *stor = resp.objects[0];

    req = (IpcReq){.cmd = 4};  /* GetSize */
    resp = (IpcResp){0};
    stor->handler(stor, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IStorage::GetSize");
    uint64_t rsz = 0;
    memcpy(&rsz, resp.data, 8);
    PC_ASSERT(rsz > 0x200, "RomFS size > 0x200");

    uint8_t hdr[0x50] = {0};
    uint64_t rargs[2] = {0, sizeof hdr};
    IpcBuf obuf = {.addr = (uint64_t)(uintptr_t)hdr, .size = sizeof hdr};
    req = (IpcReq){.cmd = 0, .data = (const uint8_t *)rargs, .data_size = sizeof rargs, .b = {obuf}, .nb = 1};
    resp = (IpcResp){0};
    stor->handler(stor, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IStorage::Read header");
    PC_EQ_U64(*(uint64_t *)hdr, 0x50, "IStorage RomFS header 0x50");

    /* Ephemeral save dir (with TMPDIR scoped to tmp_root so zero leaks) */
    setenv("TMPDIR", tmp_root, 1);
    setenv("PAPERCUT_EPHEMERAL_SAVE", "1", 1);
    req = (IpcReq){.cmd = 51};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenSaveDataFileSystem ephemeral");
    PC_EQ_INT(resp.nobjects, 1, "ephemeral IFileSystem");
    Service *eph = resp.objects[0];
    eph->on_close(eph);
    unsetenv("PAPERCUT_EPHEMERAL_SAVE");

    /* Persistent save_dir via PAPERCUT_SAVE_DIR */
    setenv("PAPERCUT_SAVE_DIR", save_dir, 1);
    unsetenv("PAPERCUT_VIRTUAL_TIME");
    unsetenv("PAPERCUT_PROBE");
    req = (IpcReq){.cmd = 51};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenSaveDataFileSystem save_dir");
    Service *ifs = resp.objects[0];

    int fd_baseline = count_open_fds();

    /* Traversal rejection: .. and backslash */
    const char *bad_paths[] = {"/../evil", "/sub/../../evil", "/foo\\bar"};
    for (size_t i = 0; i < sizeof bad_paths / sizeof bad_paths[0]; i++) {
        IpcBuf x = {.addr = (uint64_t)(uintptr_t)bad_paths[i], .size = FS_MAX_PATH};
        req = (IpcReq){.cmd = 7, .x = {x}, .nx = 1};
        resp = (IpcResp){0};
        ifs->handler(ifs, &req, &resp);
        PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "traversal rejected");
    }

    /* CreateDirectory & duplicate FS_ENTRY_EXISTS */
    const char *dir_p = "/dir1";
    IpcBuf xdir = {.addr = (uint64_t)(uintptr_t)dir_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 2, .x = {xdir}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateDirectory /dir1");

    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_ENTRY_EXISTS, "duplicate CreateDirectory -> FS_ENTRY_EXISTS");

    /* CreateFile (negative size error, valid, duplicate error) */
    const char *f_p = "/dir1/data.bin";
    IpcBuf xf = {.addr = (uint64_t)(uintptr_t)f_p, .size = FS_MAX_PATH};
    uint8_t cf_in[16] = {0};
    int64_t neg_sz = -1;
    memcpy(cf_in + 8, &neg_sz, 8);
    req = (IpcReq){.cmd = 0, .data = cf_in, .data_size = sizeof cf_in, .x = {xf}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "negative CreateFile size rejected");

    int64_t init_sz = 16;
    memcpy(cf_in + 8, &init_sz, 8);
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateFile /dir1/data.bin (16B)");

    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_ENTRY_EXISTS, "duplicate CreateFile -> FS_ENTRY_EXISTS");

    /* OpenFile missing -> FS_PATH_NOT_FOUND */
    const char *missing_p = "/no_such_file";
    IpcBuf xmiss = {.addr = (uint64_t)(uintptr_t)missing_p, .size = FS_MAX_PATH};
    uint32_t ro_mode = 1;
    req = (IpcReq){.cmd = 8, .data = (const uint8_t *)&ro_mode, .data_size = 4, .x = {xmiss}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_PATH_NOT_FOUND, "OpenFile missing -> FS_PATH_NOT_FOUND");

    /* Read-only OpenFile rejects Write */
    req = (IpcReq){.cmd = 8, .data = (const uint8_t *)&ro_mode, .data_size = 4, .x = {xf}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenFile read-only");
    Service *ro_file = resp.objects[0];
    uint8_t wr_in[24] = {0};
    uint64_t wr_off = 0, wr_sz = 4;
    memcpy(wr_in + 8, &wr_off, 8);
    memcpy(wr_in + 16, &wr_sz, 8);
    IpcBuf abuf = {.addr = (uint64_t)(uintptr_t)"ABCD", .size = 4};
    req = (IpcReq){.cmd = 1, .data = wr_in, .data_size = sizeof wr_in, .a = {abuf}, .na = 1};
    resp = (IpcResp){0};
    ro_file->handler(ro_file, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "Write on read-only IFile rejected");
    ro_file->on_close(ro_file);

    /* Read-write OpenFile: Write, Flush, SetSize, GetSize, OperateRange, Read */
    uint32_t rw_mode = 3;
    req = (IpcReq){.cmd = 8, .data = (const uint8_t *)&rw_mode, .data_size = 4, .x = {xf}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenFile read-write");
    Service *rw_file = resp.objects[0];

    wr_off = 4; wr_sz = 4;
    memcpy(wr_in + 8, &wr_off, 8);
    memcpy(wr_in + 16, &wr_sz, 8);
    req = (IpcReq){.cmd = 1, .data = wr_in, .data_size = sizeof wr_in, .a = {abuf}, .na = 1};
    resp = (IpcResp){0};
    rw_file->handler(rw_file, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IFile::Write at offset 4");

    req = (IpcReq){.cmd = 2};  /* Flush */
    resp = (IpcResp){0};
    rw_file->handler(rw_file, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IFile::Flush");

    int64_t bad_sz = -5;
    req = (IpcReq){.cmd = 3, .data = (const uint8_t *)&bad_sz, .data_size = 8};
    resp = (IpcResp){0};
    rw_file->handler(rw_file, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFile::SetSize negative rejected");

    int64_t new_sz = 12;
    req = (IpcReq){.cmd = 3, .data = (const uint8_t *)&new_sz, .data_size = 8};
    resp = (IpcResp){0};
    rw_file->handler(rw_file, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IFile::SetSize(12)");

    req = (IpcReq){.cmd = 4};  /* GetSize */
    resp = (IpcResp){0};
    rw_file->handler(rw_file, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IFile::GetSize");
    int64_t got_sz = 0;
    memcpy(&got_sz, resp.data, 8);
    PC_EQ_INT(got_sz, 12, "IFile::GetSize == 12");

    req = (IpcReq){.cmd = 5};  /* OperateRange */
    resp = (IpcResp){0};
    rw_file->handler(rw_file, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IFile::OperateRange");
    PC_EQ_INT(resp.data_size, 0x38, "OperateRange returns 0x38 FsRangeInfo");

    uint8_t rdbuf[8] = {0};
    IpcBuf bbuf = {.addr = (uint64_t)(uintptr_t)rdbuf, .size = sizeof rdbuf};
    uint64_t rd_in[3] = {0, 0, sizeof rdbuf};
    req = (IpcReq){.cmd = 0, .data = (const uint8_t *)rd_in, .data_size = sizeof rd_in, .b = {bbuf}, .nb = 1};
    resp = (IpcResp){0};
    rw_file->handler(rw_file, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IFile::Read");
    uint64_t bytes_read = 0;
    memcpy(&bytes_read, resp.data, 8);
    PC_EQ_U64(bytes_read, 8, "IFile::Read 8 bytes");
    PC_EQ_MEM(rdbuf, "\0\0\0\0ABCD", 8, "IFile::Read content matches");
    rw_file->on_close(rw_file);

    /* GetEntryType */
    req = (IpcReq){.cmd = 7, .x = {xdir}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetEntryType dir");
    PC_EQ_INT(*(uint32_t *)resp.data, 0, "type 0 = Dir");

    req = (IpcReq){.cmd = 7, .x = {xf}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetEntryType file");
    PC_EQ_INT(*(uint32_t *)resp.data, 1, "type 1 = File");

    /* OpenDirectory filter masks (dirs only vs files only vs both) */
    const char *root_p = "/";
    IpcBuf xroot = {.addr = (uint64_t)(uintptr_t)root_p, .size = FS_MAX_PATH};
    const char *root_f = "/rootfile.txt";
    IpcBuf xrf = {.addr = (uint64_t)(uintptr_t)root_f, .size = FS_MAX_PATH};
    memset(cf_in, 0, sizeof cf_in);
    req = (IpcReq){.cmd = 0, .data = cf_in, .data_size = sizeof cf_in, .x = {xrf}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateFile /rootfile.txt");

    uint32_t mode_dirs = 1u, mode_files = 2u;
    req = (IpcReq){.cmd = 9, .data = (const uint8_t *)&mode_dirs, .data_size = 4, .x = {xroot}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenDirectory dirs only");
    Service *dd = resp.objects[0];
    req = (IpcReq){.cmd = 1};  /* GetEntryCount */
    resp = (IpcResp){0};
    dd->handler(dd, &req, &resp);
    PC_EQ_INT(*(int64_t *)resp.data, 1, "dirs-only count == 1");
    TestFsDirEntry dent;
    IpcBuf dbuf = {.addr = (uint64_t)(uintptr_t)&dent, .size = sizeof dent};
    req = (IpcReq){.cmd = 0, .b = {dbuf}, .nb = 1};
    resp = (IpcResp){0};
    dd->handler(dd, &req, &resp);
    PC_EQ_STR(dent.name, "dir1", "dirs-only entry is dir1");
    PC_EQ_INT(dent.type, 0, "dir1 type == 0");
    dd->on_close(dd);

    req = (IpcReq){.cmd = 9, .data = (const uint8_t *)&mode_files, .data_size = 4, .x = {xroot}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenDirectory files only");
    Service *df = resp.objects[0];
    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    df->handler(df, &req, &resp);
    PC_EQ_INT(*(int64_t *)resp.data, 1, "files-only count == 1");
    req = (IpcReq){.cmd = 0, .b = {dbuf}, .nb = 1};
    resp = (IpcResp){0};
    df->handler(df, &req, &resp);
    PC_EQ_STR(dent.name, "rootfile.txt", "files-only entry is rootfile.txt");
    PC_EQ_INT(dent.type, 1, "rootfile.txt type == 1");
    df->on_close(df);

    /* Commit, SpaceSizes, TimeStamp, Attribute */
    req = (IpcReq){.cmd = 10};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "Commit");

    req = (IpcReq){.cmd = 11, .x = {xroot}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetFreeSpaceSize");
    PC_ASSERT(*(int64_t *)resp.data > 0, "free space > 0");

    req = (IpcReq){.cmd = 12, .x = {xroot}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetTotalSpaceSize");
    PC_ASSERT(*(int64_t *)resp.data > 0, "total space > 0");

    req = (IpcReq){.cmd = 14, .x = {xrf}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetFileTimeStampRaw");
    PC_EQ_INT(resp.data_size, 0x20, "TimeStampRaw 0x20B");

    req = (IpcReq){.cmd = 16};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetFileSystemAttribute");
    PC_EQ_INT(resp.data_size, 0x40, "FileSystemAttribute 0x40B");

    /* RenameFile, RenameDirectory, DeleteFile, DeleteDirectory */
    const char *f_p2 = "/dir1/data2.bin";
    IpcBuf xf2 = {.addr = (uint64_t)(uintptr_t)f_p2, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 5, .x = {xf, xf2}, .nx = 2};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "RenameFile");

    req = (IpcReq){.cmd = 1, .x = {xf2}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "DeleteFile /dir1/data2.bin");

    const char *dir_p2 = "/dir2";
    IpcBuf xdir2 = {.addr = (uint64_t)(uintptr_t)dir_p2, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 6, .x = {xdir, xdir2}, .nx = 2};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "RenameDirectory");

    req = (IpcReq){.cmd = 3, .x = {xdir2}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "DeleteDirectory /dir2");

    if (fd_baseline >= 0) {
        PC_EQ_INT(count_open_fds(), fd_baseline, "zero leaked file descriptors");
    }

    ifs->on_close(ifs);
    free(stor->state);
    free((void *)stor->name);
    free(stor);
    free((void *)fsp->name);
    free(fsp);
    rm_rf(tmp_root);
}

PC_TEST_FORK(input_vfs, fs_storage_and_node_error_paths) {
    char tmp_root[256], romfs_dir[256], err[256];
    make_tmp_dir(tmp_root, sizeof tmp_root, "pc-fs-errors");
    snprintf(romfs_dir, sizeof romfs_dir, "%s/romfs", tmp_root);
    PC_EQ_INT(mkdir(romfs_dir, 0755), 0, "mkdir romfs");
    char romfile[512];
    snprintf(romfile, sizeof romfile, "%s/sample.bin", romfs_dir);
    write_file_bytes(romfile, "abcdef", 6);
    PC_ASSERT(fs_service_init(romfs_dir, err, sizeof err), err);

    Service *fsp = fs_service_new();
    IpcReq req = {.cmd = 200};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenDataStorageByCurrentProcess");
    Service *stor = resp.objects[0];

    /* IStorage Read argument and RomFS read failures */
    uint8_t rargs[16] = {0};
    req = (IpcReq){.cmd = 0, .data = rargs, .data_size = 8};
    resp = (IpcResp){0};
    stor->handler(stor, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IStorage short Read args rejected");

    req = (IpcReq){.cmd = 0, .data = rargs, .data_size = sizeof rargs};
    resp = (IpcResp){0};
    stor->handler(stor, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IStorage Read without B buffer rejected");

    uint64_t bad_read[2] = {UINT64_MAX, 16};
    uint8_t rbuf[16] = {0};
    IpcBuf rb = {.addr = (uint64_t)(uintptr_t)rbuf, .size = sizeof rbuf};
    req = (IpcReq){.cmd = 0, .data = (const uint8_t *)bad_read, .data_size = sizeof bad_read,
                   .b = {rb}, .nb = 1};
    resp = (IpcResp){0};
    stor->handler(stor, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IStorage overflowing Read offset rejected");

    req = (IpcReq){.cmd = 9};
    resp = (IpcResp){0};
    stor->handler(stor, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IStorage unknown cmd rejected");

    free(stor->state);
    free((void *)stor->name);
    free(stor);

    /* Ephemeral IFileSystem for node error testing */
    setenv("TMPDIR", tmp_root, 1);
    setenv("PAPERCUT_EPHEMERAL_SAVE", "1", 1);
    req = (IpcReq){.cmd = 51};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenSaveDataFileSystem ephemeral");
    Service *ifs = resp.objects[0];

    const char *dir_p = "/dir";
    IpcBuf xdir = {.addr = (uint64_t)(uintptr_t)dir_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 2, .x = {xdir}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateDirectory /dir");

    /* 12-byte CreateFile payload places size at +4 (line with 12B compatibility). */
    const char *short_p = "/dir/short.bin";
    IpcBuf xshort = {.addr = (uint64_t)(uintptr_t)short_p, .size = FS_MAX_PATH};
    uint8_t cf12[12] = {0};
    int64_t short_size = 5;
    memcpy(cf12 + 4, &short_size, sizeof short_size);
    req = (IpcReq){.cmd = 0, .data = cf12, .data_size = sizeof cf12, .x = {xshort}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateFile 12-byte payload");

    uint32_t ro_mode = 1;
    req = (IpcReq){.cmd = 8, .data = (const uint8_t *)&ro_mode, .data_size = 4,
                   .x = {xshort}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    Service *short_file = resp.objects[0];
    req = (IpcReq){.cmd = 4};
    resp = (IpcResp){0};
    short_file->handler(short_file, &req, &resp);
    int64_t short_got = 0;
    memcpy(&short_got, resp.data, 8);
    PC_EQ_INT(short_got, 5, "12-byte CreateFile size applied");
    short_file->on_close(short_file);

    /* Create a regular file and exercise IFile error branches */
    const char *file_p = "/file.bin";
    IpcBuf xfile = {.addr = (uint64_t)(uintptr_t)file_p, .size = FS_MAX_PATH};
    uint8_t cf16[16] = {0};
    int64_t file_size = 8;
    memcpy(cf16 + 8, &file_size, sizeof file_size);
    req = (IpcReq){.cmd = 0, .data = cf16, .data_size = sizeof cf16, .x = {xfile}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateFile /file.bin");

    uint32_t rw_mode = 3;
    req = (IpcReq){.cmd = 8, .data = (const uint8_t *)&rw_mode, .data_size = 4,
                   .x = {xfile}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenFile read-write");
    Service *rw = resp.objects[0];

    uint8_t rd_in[24] = {0};
    int64_t neg_off = -1;
    uint64_t io_sz = 4;
    memcpy(rd_in + 8, &neg_off, sizeof neg_off);
    memcpy(rd_in + 16, &io_sz, sizeof io_sz);
    req = (IpcReq){.cmd = 0, .data = rd_in, .data_size = 8};
    resp = (IpcResp){0};
    rw->handler(rw, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFile short Read args rejected");

    req = (IpcReq){.cmd = 0, .data = rd_in, .data_size = sizeof rd_in};
    resp = (IpcResp){0};
    rw->handler(rw, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFile Read without B buffer rejected");

    IpcBuf ib = {.addr = (uint64_t)(uintptr_t)rbuf, .size = sizeof rbuf};
    req = (IpcReq){.cmd = 0, .data = rd_in, .data_size = sizeof rd_in,
                   .b = {ib}, .nb = 1};
    resp = (IpcResp){0};
    rw->handler(rw, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFile Read negative offset rejected");

    req = (IpcReq){.cmd = 1, .data = rd_in, .data_size = 8};
    resp = (IpcResp){0};
    rw->handler(rw, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFile short Write args rejected");

    req = (IpcReq){.cmd = 1, .data = rd_in, .data_size = sizeof rd_in};
    resp = (IpcResp){0};
    rw->handler(rw, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFile Write without A buffer rejected");

    IpcBuf ia = {.addr = (uint64_t)(uintptr_t)rbuf, .size = sizeof rbuf};
    req = (IpcReq){.cmd = 1, .data = rd_in, .data_size = sizeof rd_in,
                   .a = {ia}, .na = 1};
    resp = (IpcResp){0};
    rw->handler(rw, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFile Write negative offset rejected");

    int64_t sz8 = 8;
    req = (IpcReq){.cmd = 3, .data = (const uint8_t *)&sz8, .data_size = 4};
    resp = (IpcResp){0};
    rw->handler(rw, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFile short SetSize args rejected");

    req = (IpcReq){.cmd = 6};
    resp = (IpcResp){0};
    rw->handler(rw, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFile unknown cmd rejected");
    rw->on_close(rw);

    /* Opening a directory for write must fail */
    req = (IpcReq){.cmd = 8, .data = (const uint8_t *)&rw_mode, .data_size = 4,
                   .x = {xdir}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "OpenFile(write) on directory rejected");

    /* IDirectory errors + OpenDirectory missing/non-directory */
    uint32_t all_mode = 3;
    req = (IpcReq){.cmd = 9, .data = (const uint8_t *)&all_mode, .data_size = 4,
                   .x = {xdir}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenDirectory /dir");
    Service *dir = resp.objects[0];
    req = (IpcReq){.cmd = 2};
    resp = (IpcResp){0};
    dir->handler(dir, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IDirectory unknown cmd rejected");
    dir->on_close(dir);

    const char *missing_p = "/missing";
    IpcBuf xmiss = {.addr = (uint64_t)(uintptr_t)missing_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 9, .data = (const uint8_t *)&all_mode, .data_size = 4,
                   .x = {xmiss}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_PATH_NOT_FOUND, "OpenDirectory missing rejected");

    req = (IpcReq){.cmd = 9, .data = (const uint8_t *)&all_mode, .data_size = 4,
                   .x = {xfile}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "OpenDirectory on file rejected");

    /* Delete/cleanup/rename/query errors */
    req = (IpcReq){.cmd = 1, .x = {xmiss}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_PATH_NOT_FOUND, "DeleteFile missing rejected");

    req = (IpcReq){.cmd = 3, .x = {xmiss}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_PATH_NOT_FOUND, "DeleteDirectory missing rejected");

    req = (IpcReq){.cmd = 4, .x = {xmiss}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_PATH_NOT_FOUND, "DeleteDirectoryRecursively missing rejected");

    req = (IpcReq){.cmd = 13, .x = {xmiss}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_PATH_NOT_FOUND, "CleanDirectoryRecursively missing rejected");

    req = (IpcReq){.cmd = 13, .x = {xfile}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "CleanDirectoryRecursively on file rejected");

    const char *nonempty_p = "/nonempty";
    IpcBuf xnonempty = {.addr = (uint64_t)(uintptr_t)nonempty_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 2, .x = {xnonempty}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateDirectory /nonempty");

    const char *nested_file_p = "/nonempty/a.bin";
    IpcBuf xnested = {.addr = (uint64_t)(uintptr_t)nested_file_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 0, .data = cf16, .data_size = sizeof cf16, .x = {xnested}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateFile /nonempty/a.bin");

    req = (IpcReq){.cmd = 3, .x = {xnonempty}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "DeleteDirectory non-empty rejected");

    const char *tree_p = "/tree";
    IpcBuf xtree = {.addr = (uint64_t)(uintptr_t)tree_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 2, .x = {xtree}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateDirectory /tree");

    const char *sub_p = "/tree/sub";
    IpcBuf xsub = {.addr = (uint64_t)(uintptr_t)sub_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 2, .x = {xsub}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateDirectory /tree/sub");

    const char *leaf_p = "/tree/sub/leaf.txt";
    IpcBuf xleaf = {.addr = (uint64_t)(uintptr_t)leaf_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 0, .data = cf16, .data_size = sizeof cf16, .x = {xleaf}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateFile /tree/sub/leaf.txt");

    req = (IpcReq){.cmd = 4, .x = {xtree}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "DeleteDirectoryRecursively /tree");
    req = (IpcReq){.cmd = 7, .x = {xtree}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_PATH_NOT_FOUND, "deleted /tree no longer exists");

    const char *clean_p = "/clean";
    IpcBuf xclean = {.addr = (uint64_t)(uintptr_t)clean_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 2, .x = {xclean}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateDirectory /clean");

    const char *clean_sub_p = "/clean/sub";
    IpcBuf xclean_sub = {.addr = (uint64_t)(uintptr_t)clean_sub_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 2, .x = {xclean_sub}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateDirectory /clean/sub");

    const char *clean_leaf_p = "/clean/sub/leaf.txt";
    IpcBuf xclean_leaf = {.addr = (uint64_t)(uintptr_t)clean_leaf_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 0, .data = cf16, .data_size = sizeof cf16,
                   .x = {xclean_leaf}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateFile /clean/sub/leaf.txt");

    req = (IpcReq){.cmd = 13, .x = {xclean}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CleanDirectoryRecursively nested /clean");

    req = (IpcReq){.cmd = 9, .data = (const uint8_t *)&all_mode, .data_size = 4,
                   .x = {xclean}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenDirectory cleaned /clean");
    Service *clean_dir = resp.objects[0];
    req = (IpcReq){.cmd = 1};
    resp = (IpcResp){0};
    clean_dir->handler(clean_dir, &req, &resp);
    PC_EQ_INT(*(int64_t *)resp.data, 0, "cleaned directory has zero entries");
    clean_dir->on_close(clean_dir);

    /* Rename error branches */
    const char *rename_dst_p = "/renamed";
    IpcBuf xrename_dst = {.addr = (uint64_t)(uintptr_t)rename_dst_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 5, .x = {xmiss, xrename_dst}, .nx = 2};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_PATH_NOT_FOUND, "Rename missing source rejected");

    req = (IpcReq){.cmd = 5, .x = {xfile}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "Rename without destination rejected");

    const char *bad_dst_p = "/../escape";
    IpcBuf xbad_dst = {.addr = (uint64_t)(uintptr_t)bad_dst_p, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 5, .x = {xfile, xbad_dst}, .nx = 2};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "Rename traversal destination rejected");

    req = (IpcReq){.cmd = 5, .x = {xfile, xdir}, .nx = 2};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "Rename file onto directory rejected");

    /* GetEntryType, QueryEntry, default command errors */
    req = (IpcReq){.cmd = 7, .x = {xmiss}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_PATH_NOT_FOUND, "GetEntryType missing rejected");

    req = (IpcReq){.cmd = 15, .x = {xdir}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "QueryEntry unsupported rejected");

    req = (IpcReq){.cmd = 99};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "IFileSystem unknown cmd rejected");

    ifs->on_close(ifs);
    free((void *)fsp->name);
    free(fsp);
    unsetenv("PAPERCUT_EPHEMERAL_SAVE");
    rm_rf(tmp_root);
}

PC_TEST_FORK(input_vfs, fs_fsp_save_modes_and_resource_limits) {
    char tmp_root[256];
    make_tmp_dir(tmp_root, sizeof tmp_root, "pc-fs-fsp");
    Service *fsp = fs_service_new();

    /* No mounted RomFS -> storage open returns invalid argument. */
    for (uint32_t cmd = 200; cmd <= 202; cmd++) {
        IpcReq req = {.cmd = cmd};
        IpcResp resp = {0};
        fsp->handler(fsp, &req, &resp);
        PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "storage open without RomFS rejected");
    }

    char blocker[512], nested[512];
    snprintf(blocker, sizeof blocker, "%s/blocker", tmp_root);
    write_file_bytes(blocker, "x", 1);
    snprintf(nested, sizeof nested, "%s/blocker/child", tmp_root);

    unsetenv("PAPERCUT_VIRTUAL_TIME");
    unsetenv("PAPERCUT_PROBE");
    unsetenv("PAPERCUT_EPHEMERAL_SAVE");
    setenv("PAPERCUT_SAVE_DIR", nested, 1);
    IpcReq req = {.cmd = 51};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, FS_OUT_OF_RESOURCES, "OpenSaveData inside regular file fails");

    /* Ephemeral save open fails when TMPDIR cannot host a temp dir. */
    setenv("TMPDIR", blocker, 1);
    setenv("PAPERCUT_EPHEMERAL_SAVE", "1", 1);
    req = (IpcReq){.cmd = 51};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, FS_OUT_OF_RESOURCES, "ephemeral OpenSaveData with bad TMPDIR fails");

    /* Ephemeral CreateSaveDataFileSystem is a no-op success. */
    req = (IpcReq){.cmd = 22};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "ephemeral CreateSaveDataFileSystem succeeds");
    unsetenv("PAPERCUT_EPHEMERAL_SAVE");
    setenv("TMPDIR", tmp_root, 1);

    /* Overlong PAPERCUT_SAVE_DIR cannot fit root buffer */
    char huge[4097];
    memset(huge, 'a', 4096);
    huge[4096] = '\0';
    setenv("PAPERCUT_SAVE_DIR", huge, 1);
    req = (IpcReq){.cmd = 22};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, FS_INVALID_ARGUMENT, "overlong save root rejected");

    /* 16 distinct roots allowed, 17th reports FS_OUT_OF_RESOURCES */
    for (int i = 0; i < 16; i++) {
        char root[512];
        snprintf(root, sizeof root, "%s/root%02d", tmp_root, i);
        setenv("PAPERCUT_SAVE_DIR", root, 1);
        req = (IpcReq){.cmd = 22};
        resp = (IpcResp){0};
        fsp->handler(fsp, &req, &resp);
        PC_EQ_HEX(resp.result, 0, "CreateSaveDataFileSystem root under limit");
    }
    char overflow_root[512];
    snprintf(overflow_root, sizeof overflow_root, "%s/overflow", tmp_root);
    setenv("PAPERCUT_SAVE_DIR", overflow_root, 1);
    req = (IpcReq){.cmd = 22};
    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, FS_OUT_OF_RESOURCES, "17th CreateSaveDataFileSystem root rejected");

    free((void *)fsp->name);
    free(fsp);
    rm_rf(tmp_root);
}

/* ============================================================================
 * 4. Known Save/VFS bugs captured as PC_XFAIL
 * ============================================================================ */

PC_TEST_FORK(input_vfs, bug_save_001_set_world_complete_0_marks_all_levels) {
    SnipperSaveData d;
    save_editor_init_default(&d);
    save_editor_set_world_complete(&d, 0, true, false);

    /* Slot 25 belongs to World 1 (W2_COMPUTER), must remain incomplete */
    PC_ASSERT(d.levels[25].complete == false, "world 1 level slot 25 should not be marked complete");
}

PC_TEST_FORK(input_vfs, bug_save_002_load_underflow_and_missing_bounds_checks) {
    char dir[256];
    make_tmp_dir(dir, sizeof dir, "pc-save-mal");

    /* Craft a 5963-byte corrupt save.bin with valid stream header at offset 0 and all 4 markers
     * clustered at the tail so LevelStatus[1..249] reads thousands of bytes past heap buffer end. */
    uint8_t buf[5963];
    memset(buf, 0xAA, sizeof buf);
    buf[0] = 0x00; buf[1] = 0x01; buf[5] = 0xff;
    static const uint8_t opt_hdr[] = "\x07Options\x03\x00\x00\x00\x05music";
    static const uint8_t wu_hdr[]  = "\x0f\x05\x00\x00\x00\x0a\x00\x00\x00\x01";
    static const uint8_t ps_end[]  = "\x07Options\x02\x00\x00\x00\x02\x00\x00\x00";
    static const uint8_t lvl_hdr[] = "\x0bLevelStatus\x03\x00\x00\x00\x05World";
    memcpy(buf + 5800, opt_hdr, 18);
    memcpy(buf + 5860, wu_hdr, 10);
    memcpy(buf + 5880, ps_end, 16);
    memcpy(buf + 5930, lvl_hdr, 22);

    char p[512];
    snprintf(p, sizeof p, "%s/save.bin", dir);
    write_file_bytes(p, buf, sizeof buf);

    SnipperSaveData out;
    bool ok = save_editor_load(dir, &out);
    rm_rf(dir);
    PC_ASSERT(!ok, "truncated/corrupted LevelStatus stream must be rejected instead of reading OOB");
}

PC_TEST_FORK(input_vfs, bug_fs_001_idirectory_read_no_cursor_and_wrong_count) {
    char tmp_root[256];
    make_tmp_dir(tmp_root, sizeof tmp_root, "pc-fs-dir");
    setenv("TMPDIR", tmp_root, 1);
    setenv("PAPERCUT_EPHEMERAL_SAVE", "1", 1);

    Service *fsp = fs_service_new();
    IpcReq req = {.cmd = 51};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);
    Service *ifs = resp.objects[0];

    const char *files[] = {"/f1.bin", "/f2.bin", "/f3.bin"};
    uint8_t cf_in[16] = {0};
    for (int i = 0; i < 3; i++) {
        IpcBuf x = {.addr = (uint64_t)(uintptr_t)files[i], .size = FS_MAX_PATH};
        req = (IpcReq){.cmd = 0, .data = cf_in, .data_size = sizeof cf_in, .x = {x}, .nx = 1};
        resp = (IpcResp){0};
        ifs->handler(ifs, &req, &resp);
        PC_EQ_HEX(resp.result, 0, "CreateFile");
    }

    const char *root_p = "/";
    IpcBuf xroot = {.addr = (uint64_t)(uintptr_t)root_p, .size = FS_MAX_PATH};
    uint32_t mode = 3;
    req = (IpcReq){.cmd = 9, .data = (const uint8_t *)&mode, .data_size = 4, .x = {xroot}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    Service *dir = resp.objects[0];

    TestFsDirEntry one;
    IpcBuf obuf = {.addr = (uint64_t)(uintptr_t)&one, .size = FS_DIR_ENTRY_SIZE};
    req = (IpcReq){.cmd = 0, .b = {obuf}, .nb = 1};
    resp = (IpcResp){0};
    dir->handler(dir, &req, &resp);
    int64_t nread = *(int64_t *)resp.data;

    dir->on_close(dir);
    ifs->on_close(ifs);
    free((void *)fsp->name);
    free(fsp);
    rm_rf(tmp_root);

    PC_EQ_INT(nread, 1, "1-entry buffer Read must return 1 entry read, not total dir->count");
}

PC_TEST_FORK(input_vfs, bug_fs_002_create_save_cmd22_is_noop) {
    char tmp_root[256];
    make_tmp_dir(tmp_root, sizeof tmp_root, "pc-fs-22");
    setenv("PAPERCUT_SAVE_DIR", tmp_root, 1);
    unsetenv("PAPERCUT_EPHEMERAL_SAVE");
    unsetenv("PAPERCUT_VIRTUAL_TIME");
    unsetenv("PAPERCUT_PROBE");

    Service *fsp = fs_service_new();
    uint8_t in[160] = {0};
    in[0x20] = 1;  /* Account */
    in[0x64] = 1;  /* User space */

    IpcReq req = {.cmd = 22, .data = in, .data_size = sizeof in};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "first CreateSaveDataFileSystem succeeds");

    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    free((void *)fsp->name);
    free(fsp);
    rm_rf(tmp_root);

    PC_EQ_HEX(resp.result, FS_ENTRY_EXISTS, "duplicate CreateSaveDataFileSystem must return FS_ENTRY_EXISTS");
}

PC_TEST_FORK(input_vfs, bug_fs_003_recursive_dir_ops_unimplemented) {
    char tmp_root[256];
    make_tmp_dir(tmp_root, sizeof tmp_root, "pc-fs-rec");
    setenv("TMPDIR", tmp_root, 1);
    setenv("PAPERCUT_EPHEMERAL_SAVE", "1", 1);

    Service *fsp = fs_service_new();
    IpcReq req = {.cmd = 51};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);
    Service *ifs = resp.objects[0];

    const char *sub = "/sub";
    const char *nested = "/sub/nested.txt";
    IpcBuf xsub = {.addr = (uint64_t)(uintptr_t)sub, .size = FS_MAX_PATH};
    IpcBuf xnested = {.addr = (uint64_t)(uintptr_t)nested, .size = FS_MAX_PATH};
    req = (IpcReq){.cmd = 2, .x = {xsub}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);
    uint8_t cf_in[16] = {0};
    req = (IpcReq){.cmd = 0, .data = cf_in, .data_size = sizeof cf_in, .x = {xnested}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);

    /* CleanDirectoryRecursively (cmd 13) */
    req = (IpcReq){.cmd = 13, .x = {xsub}, .nx = 1};
    resp = (IpcResp){0};
    ifs->handler(ifs, &req, &resp);

    ifs->on_close(ifs);
    free((void *)fsp->name);
    free(fsp);
    rm_rf(tmp_root);

    PC_EQ_HEX(resp.result, 0, "CleanDirectoryRecursively should succeed");
}

PC_TEST_FORK(input_vfs, save_editor_resolve_slot_dir_picks_hashed_slot) {
    char tmp_root[256];
    make_tmp_dir(tmp_root, sizeof tmp_root, "pc-save-slot");

    char out[512];
    save_editor_resolve_slot_dir(tmp_root, out, sizeof out);
    PC_EQ_STR(out, tmp_root, "falls back to base_dir when no slot exists");

    char bogus1[512], bogus2[512], slot[512];
    snprintf(bogus1, sizeof bogus1, "%s/save-short", tmp_root);
    snprintf(bogus2, sizeof bogus2, "%s/other", tmp_root);
    snprintf(slot, sizeof slot, "%s/save-2ff4d4f919c68a43", tmp_root);
    mkdir(bogus1, 0755);
    mkdir(bogus2, 0755);
    save_editor_resolve_slot_dir(tmp_root, out, sizeof out);
    PC_EQ_STR(out, tmp_root, "ignores non-matching subdirectories");

    mkdir(slot, 0755);
    save_editor_resolve_slot_dir(tmp_root, out, sizeof out);
    PC_EQ_STR(out, slot, "picks matching save-<16hex> slot");

    rm_rf(tmp_root);
}

PC_TEST_FORK(input_vfs, fs_migrates_legacy_parent_save_into_hashed_slot) {
    char tmp_root[256];
    make_tmp_dir(tmp_root, sizeof tmp_root, "pc-fs-migrate");
    unsetenv("PAPERCUT_EPHEMERAL_SAVE");
    unsetenv("PAPERCUT_VIRTUAL_TIME");
    unsetenv("PAPERCUT_PROBE");
    setenv("PAPERCUT_SAVE_DIR", tmp_root, 1);

    SnipperSaveData d;
    save_editor_init_default(&d);
    d.world_unlocks[2] = true;
    PC_ASSERT(save_editor_save(tmp_root, &d), "write legacy parent save");

    Service *fsp = fs_service_new();
    uint8_t attr[0x48] = {0};
    attr[8] = 0x11;
    attr[9] = 0x22;
    IpcReq req = {.cmd = 51, .data = attr, .data_size = sizeof attr};
    IpcResp resp = {0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "OpenSaveDataFileSystem should succeed");
    Service *ifs = resp.objects[0];
    ifs->on_close(ifs);

    char slot[512];
    save_editor_resolve_slot_dir(tmp_root, slot, sizeof slot);
    PC_ASSERT(strcmp(slot, tmp_root) != 0, "hashed slot directory created");

    SnipperSaveData loaded;
    PC_ASSERT(save_editor_load(slot, &loaded), "migrated save loads from hashed slot");
    PC_ASSERT(loaded.world_unlocks[2], "migrated save preserves world_unlocks[2]");

    /* Modify slot save and verify a second open does not clobber it. */
    loaded.world_unlocks[3] = true;
    PC_ASSERT(save_editor_save(slot, &loaded), "update slot save");

    resp = (IpcResp){0};
    fsp->handler(fsp, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "second OpenSaveDataFileSystem succeeds");
    ifs = resp.objects[0];
    ifs->on_close(ifs);

    SnipperSaveData reloaded;
    PC_ASSERT(save_editor_load(slot, &reloaded), "reload slot save");
    PC_ASSERT(reloaded.world_unlocks[3], "second open must not overwrite existing slot save");

    free((void *)fsp->name);
    free(fsp);
    rm_rf(tmp_root);
}

PC_TEST_FORK(input_vfs, fs_timestamp_raw_and_fs_attribute) {
    char tmp_root[256];
    make_tmp_dir(tmp_root, sizeof tmp_root, "pc-fs-ts");
    unsetenv("PAPERCUT_EPHEMERAL_SAVE");
    unsetenv("PAPERCUT_VIRTUAL_TIME");
    unsetenv("PAPERCUT_PROBE");
    setenv("PAPERCUT_SAVE_DIR", tmp_root, 1);

    SnipperSaveData d;
    save_editor_init_default(&d);
    PC_ASSERT(save_editor_save(tmp_root, &d), "write save.bin");

    Service *fsp = fs_service_new();
    IpcReq r51 = {.cmd = 51};
    IpcResp p51 = {0};
    fsp->handler(fsp, &r51, &p51);
    PC_EQ_HEX(p51.result, 0, "OpenSaveDataFileSystem succeeds");
    Service *ifs = p51.objects[0];

    const char *path = "/save.bin";
    IpcBuf x_ok = {.addr = (uint64_t)(uintptr_t)path, .size = strlen(path) + 1};
    IpcReq r14 = {.cmd = 14, .x = {x_ok}, .nx = 1};
    IpcResp p14 = {0};
    ifs->handler(ifs, &r14, &p14);
    PC_EQ_HEX(p14.result, 0, "GetFileTimeStampRaw on existing file succeeds");
    PC_EQ_U64(p14.data[24], 1, "is_valid == 1");

    const char *missing = "/does_not_exist.bin";
    IpcBuf x_miss = {.addr = (uint64_t)(uintptr_t)missing, .size = strlen(missing) + 1};
    IpcReq r14_miss = {.cmd = 14, .x = {x_miss}, .nx = 1};
    IpcResp p14_miss = {0};
    ifs->handler(ifs, &r14_miss, &p14_miss);
    PC_ASSERT(p14_miss.result != 0, "GetFileTimeStampRaw on missing file returns error");

    IpcReq r16 = {.cmd = 16};
    IpcResp p16 = {0};
    ifs->handler(ifs, &r16, &p16);
    PC_EQ_HEX(p16.result, 0, "GetFileSystemAttribute succeeds");
    uint32_t max_name = 0;
    memcpy(&max_name, p16.data + 8, 4);
    PC_EQ_U64(max_name, 768, "dir_name_length_max == 768");

    ifs->on_close(ifs);
    free((void *)fsp->name);
    free(fsp);
    rm_rf(tmp_root);
}

PC_MAIN()
