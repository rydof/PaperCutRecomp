#include "save_editor.h"
#include "platform.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "compat/settings.h"

#define SAVE_PATH_MAX 4096
#define SAVE_SCHEMA_VERSION 14u

typedef struct {
    int world_idx;
    const char *id;
    const char *name;
    int level_count;
} WorldMeta;

static const WorldMeta k_worlds[] = {
    {0, "W1_DESK", "Noisy Notebook", 15},
    {1, "W2_COMPUTER", "Retro Reboot", 15},
    {2, "W3_SCIENCE", "Silly Science", 15},
    {3, "W4_COMIC", "Cosmic Comics", 15},
    {7, "W5_TOY", "Toybox Tools", 15},
    {4, "ARENA", "Party Mode", 10},
    {6, "HECTIC", "Harder Challenges", 15},
};

#define NUM_WORLDS ((int)(sizeof(k_worlds) / sizeof(k_worlds[0])))

static const SaveLevelMeta k_levels[] = {
    // World 0: W1_DESK ("Noisy Notebook", slots 0..14)
    {0, 0, 0, "SHAPE MATCH"},
    {0, 1, 1, "FIREFLY FLICKER"},
    {0, 2, 2, "CRANE GAME"},
    {0, 3, 3, "HAMSTER HELPER"},
    {0, 4, 4, "MAKE THE CUT"},
    {0, 5, 5, "BASEBALLIN'"},
    {0, 6, 6, "ALLEY OOP"},
    {0, 7, 7, "BALLOON BURSTER"},
    {0, 8, 8, "MOCKING BIRDS"},
    {0, 9, 9, "SHARPEN UP"},
    {0, 10, 10, "FIREFLY FLICKER 2"},
    {0, 11, 11, "SHAPE MATCH 2"},
    {0, 12, 12, "BOWLING FOR BASKETS"},
    {0, 13, 13, "MAKE THE CUT 2"},
    {0, 14, 14, "MEGA MOCKING BIRDS"},

    // World 1: W2_COMPUTER ("Retro Reboot", slots 25..39)
    {1, 0, 25, "SHAPE MATCH 3"},
    {1, 1, 26, "FROGGY REUNION"},
    {1, 2, 27, "CAGE FREE"},
    {1, 3, 28, "HEART TO REACH"},
    {1, 4, 29, "MAKE THE CUT 3"},
    {1, 5, 30, "PIT CREW"},
    {1, 6, 31, "CRANK A SHOT"},
    {1, 7, 32, "FISH SPLASH"},
    {1, 8, 33, "PRINCESS POWER-UP"},
    {1, 9, 34, "HEART TO REACH 2"},
    {1, 10, 35, "FROGGY REUNION 2"},
    {1, 11, 36, "SHAPE MATCH 4"},
    {1, 12, 37, "FISH SPLASH 2"},
    {1, 13, 38, "MAKE THE CUT 4"},
    {1, 14, 39, "PRINCESS POWER-UP 2"},

    // World 2: W3_SCIENCE ("Silly Science", slots 50..64)
    {2, 0, 50, "SHAPE MATCH 5"},
    {2, 1, 51, "TWIST AND SPOUT"},
    {2, 2, 52, "SLUDGE DODGE"},
    {2, 3, 53, "PLUCKY FLOWER"},
    {2, 4, 54, "MAKE THE CUT 5"},
    {2, 5, 55, "SLUDGE BUCKET"},
    {2, 6, 56, "PERFECT CIRCLES"},
    {2, 7, 57, "GENE MACHINE"},
    {2, 8, 58, "BEDTIME FOR BLOBBY"},
    {2, 9, 59, "SLUDGE SLOPE"},
    {2, 10, 60, "ACTION CACTUS"},
    {2, 11, 61, "SHAPE MATCH 6"},
    {2, 12, 62, "UFO NO"},
    {2, 13, 63, "MAKE THE CUT 6"},
    {2, 14, 64, "BEDTIME FOR BLOBBY 2"},

    // World 3: W4_COMIC ("Cosmic Comics", slots 75..89)
    {3, 0, 75, "SHAPE MATCH 7"},
    {3, 1, 76, "WATER WEIGHT"},
    {3, 2, 77, "COPYCAT CLIMB"},
    {3, 3, 78, "CAPSULE CREW"},
    {3, 4, 79, "MAKE THE CUT 7"},
    {3, 5, 80, "PLANETARY VOYAGER"},
    {3, 6, 81, "SORCERY SLOTS"},
    {3, 7, 82, "BROOMSTICK BREW"},
    {3, 8, 83, "CANNONBALL BLAST"},
    {3, 9, 84, "SHAPE MATCH 8"},
    {3, 10, 85, "BONE APPÉTIT"},
    {3, 11, 86, "SEAFLOOR SALVAGE"},
    {3, 12, 87, "SUPERPOWER OF LOVE"},
    {3, 13, 88, "MAKE THE CUT 8"},
    {3, 14, 89, "GEM CANNON BLAST"},

    // World 7: W5_TOY ("Toybox Tools", slots 175..189)
    {7, 0, 175, "SHAPE MATCH 9"},
    {7, 1, 176, "SPRUE FOR TWO"},
    {7, 2, 177, "PAINTBRUSH PASS-OFF"},
    {7, 3, 178, "INTERSECTION INTERCEPTION"},
    {7, 4, 179, "MAKE THE CUT 9"},
    {7, 5, 180, "BIRD FEEDERS"},
    {7, 6, 181, "R.C. CAROUSEL"},
    {7, 7, 182, "THAT GNAWING FEELING"},
    {7, 8, 183, "THE DRAWING BOARD"},
    {7, 9, 184, "SHAPE MATCH 10"},
    {7, 10, 185, "MOTHERSHIP MISSION"},
    {7, 11, 186, "FLUTE TOOTERS"},
    {7, 12, 187, "CHICKEN CO-OP"},
    {7, 13, 188, "MAKE THE CUT 10"},
    {7, 14, 189, "THE GNAWING BOARD"},

    // World 4: ARENA ("Party Mode", slots 100..109)
    {4, 0, 100, "PARTY MATCH"},
    {4, 1, 101, "TRICK SHOT"},
    {4, 2, 102, "SLUDGE TRUDGE"},
    {4, 3, 103, "THREAD HEADS"},
    {4, 4, 104, "PAINT BY BLUNDERS"},
    {4, 5, 105, "SPORTS GEAR"},
    {4, 6, 106, "MOCKING BIRDS PARTY"},
    {4, 7, 107, "PARTY MATCH 2"},
    {4, 8, 108, "CHUTE AND SCORE"},
    {4, 9, 109, "FUZZY PUZZLE"},

    // World 6: HECTIC ("Harder Challenges", slots 150..164)
    {6, 0, 150, "HARDER OOPS"},
    {6, 1, 151, "HARDER BALLOON BURSTER"},
    {6, 2, 152, "HARDER FIREFLY FLICKER"},
    {6, 3, 153, "HARDER FISH SPLASH"},
    {6, 4, 154, "HARDER HEARTS"},
    {6, 5, 155, "HARDER FROGGIES"},
    {6, 6, 156, "HARDER UFO NO"},
    {6, 7, 157, "HARDER TWIST"},
    {6, 8, 158, "HARDER SLUDGE DODGE"},
    {6, 9, 159, "HARDER SORCERY SLOTS"},
    {6, 10, 160, "HARDER PLANETARY VOYAGER"},
    {6, 11, 161, "HARDER WATER WEIGHT"},
    {6, 12, 162, "HARDER SPRUE FOR TWO"},
    {6, 13, 163, "HARDER FLUTE TOOTERS"},
    {6, 14, 164, "HARDER MOTHERSHIP MISSION"},
};

#define NUM_LEVELS ((int)(sizeof(k_levels) / sizeof(k_levels[0])))

// --- Binary writer / reader helpers ---

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
    bool err;
} BufWriter;

static void bw_init(BufWriter *w, size_t cap) {
    w->buf = malloc(cap);
    w->len = 0;
    w->cap = w->buf ? cap : 0;
    w->err = (w->buf == NULL);
}

static void bw_u8(BufWriter *w, uint8_t v) {
    if (w->err || w->len + 1 > w->cap) { w->err = true; return; }
    w->buf[w->len++] = v;
}

static void bw_i32(BufWriter *w, int32_t v) {
    if (w->err || w->len + 4 > w->cap) { w->err = true; return; }
    uint32_t u = (uint32_t)v;
    w->buf[w->len++] = (uint8_t)(u & 0xff);
    w->buf[w->len++] = (uint8_t)((u >> 8) & 0xff);
    w->buf[w->len++] = (uint8_t)((u >> 16) & 0xff);
    w->buf[w->len++] = (uint8_t)((u >> 24) & 0xff);
}

static void bw_str(BufWriter *w, const char *s) {
    size_t n = strlen(s);
    // 7-bit encoded length (all strings here are < 128 bytes).
    bw_u8(w, (uint8_t)n);
    if (w->err || w->len + n > w->cap) { w->err = true; return; }
    memcpy(w->buf + w->len, s, n);
    w->len += n;
}

static void bw_member_ref(BufWriter *w, int32_t id) {
    bw_u8(w, 0x09); // MemberReference
    bw_i32(w, id);
}

static int32_t rd_i32(const uint8_t *p) {
    uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int32_t)u;
}

static bool mkdir_recursive(const char *path) {
    char tmp[SAVE_PATH_MAX];
    size_t len = strlen(path);
    if (len == 0 || len >= sizeof tmp) return false;
    memcpy(tmp, path, len + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    return mkdir(tmp, 0755) == 0 || errno == EEXIST;
}

static bool write_atomic(const char *path, const void *data, size_t size) {
    char tmp[SAVE_PATH_MAX];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return false;
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = (fwrite(data, 1, size, f) == size);
    if (fclose(f) != 0) ok = false;
    if (!ok) {
        remove(tmp);
        return false;
    }
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return false;
    }
    return true;
}

// --- Public API ---

void save_editor_init_default(SnipperSaveData *data) {
    memset(data, 0, sizeof *data);
    data->world_unlocks[0] = true;
    data->music = 1;
    data->sfx = 1;
    data->control_scheme = 0;
}

void save_editor_resolve_dir(char *out, size_t out_size) {
    const char *dir = getenv("PAPERCUT_SAVE_DIR");
    if (!dir || !*dir) dir = g_settings.save_dir;
    if (!dir || !*dir) dir = "save";
    snprintf(out, out_size, "%s", dir);
}

static bool is_save_slot_dirname(const char *name) {
    if (!name || strncmp(name, "save-", 5) != 0 || strlen(name) != 21) return false;
    for (int i = 5; i < 21; i++) {
        char ch = name[i];
        bool hex = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
        if (!hex) return false;
    }
    return true;
}

void save_editor_resolve_slot_dir(const char *base_dir, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    if (!base_dir || !*base_dir) {
        out[0] = '\0';
        return;
    }
    DIR *dp = opendir(base_dir);
    if (!dp) {
        snprintf(out, out_size, "%s", base_dir);
        return;
    }

    char best_name[64] = {0};
    bool best_has_save = false;
    time_t best_mtime = 0;

    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL) {
        if (!is_save_slot_dirname(ent->d_name)) continue;
        char slot_path[SAVE_PATH_MAX];
        if (snprintf(slot_path, sizeof slot_path, "%s/%s", base_dir, ent->d_name) >= (int)sizeof slot_path) {
            continue;
        }
        struct stat st;
        if (stat(slot_path, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

        char save_path[SAVE_PATH_MAX];
        bool has_save = false;
        time_t mtime = 0;
        if (snprintf(save_path, sizeof save_path, "%s/save.bin", slot_path) < (int)sizeof save_path &&
            stat(save_path, &st) == 0 && S_ISREG(st.st_mode)) {
            has_save = true;
            mtime = st.st_mtime;
        }

        bool pick = false;
        if (best_name[0] == '\0') {
            pick = true;
        } else if (has_save != best_has_save) {
            pick = has_save;
        } else if (has_save && mtime != best_mtime) {
            pick = (mtime > best_mtime);
        } else if (strcmp(ent->d_name, best_name) < 0) {
            pick = true;
        }
        if (pick) {
            snprintf(best_name, sizeof best_name, "%s", ent->d_name);
            best_has_save = has_save;
            best_mtime = mtime;
        }
    }
    closedir(dp);

    if (best_name[0] != '\0') {
        snprintf(out, out_size, "%s/%s", base_dir, best_name);
    } else {
        snprintf(out, out_size, "%s", base_dir);
    }
}

static const uint8_t *find_bytes(const uint8_t *hay, size_t hay_len,
                                 const void *needle, size_t needle_len) {
    if (needle_len == 0 || hay_len < needle_len) return NULL;
    for (size_t i = 0; i <= hay_len - needle_len; i++) {
        if (memcmp(hay + i, needle, needle_len) == 0) return hay + i;
    }
    return NULL;
}

static bool in_bounds(const uint8_t *s, size_t slen, const uint8_t *p, size_t n) {
    uintptr_t base = (uintptr_t)s, end = base + slen, a = (uintptr_t)p;
    if (a < base || a > end) return false;
    return (size_t)(end - a) >= n;
}

static bool save_version_valid(const char *dir) {
    char path[SAVE_PATH_MAX];
    if (snprintf(path, sizeof path, "%s/version.bin", dir) >= (int)sizeof path) {
        return false;
    }
    FILE *vf = fopen(path, "rb");
    if (!vf) return false;
    bool ok = false;
    uint8_t ver[4];
    if (fseek(vf, 0, SEEK_END) == 0) {
        long size = ftell(vf);
        if (size == 4 && fseek(vf, 0, SEEK_SET) == 0 &&
            fread(ver, 1, sizeof ver, vf) == sizeof ver) {
            uint32_t version = ((uint32_t)ver[0] << 24) |
                               ((uint32_t)ver[1] << 16) |
                               ((uint32_t)ver[2] << 8) |
                               (uint32_t)ver[3];
            ok = version == SAVE_SCHEMA_VERSION;
        }
    }
    fclose(vf);
    return ok;
}

bool save_editor_load(const char *dir, SnipperSaveData *data) {
    if (!save_version_valid(dir)) return false;
    char path[SAVE_PATH_MAX];
    if (snprintf(path, sizeof path, "%s/save.bin", dir) >= (int)sizeof path) {
        return false;
    }
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long fsize = ftell(f);
    if (fsize < 5962 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    uint8_t *raw = malloc((size_t)fsize);
    if (!raw) { fclose(f); return false; }
    size_t nread = fread(raw, 1, (size_t)fsize, f);
    fclose(f);
    if (nread != (size_t)fsize) { free(raw); return false; }

    // Skip any leading 0x00 bytes (e.g. from pre-allocated / O_APPEND files).
    size_t off = 0;
    while (off < nread && raw[off] == 0x00) off++;
    if (off == 0 || nread - off < 5962) { free(raw); return false; }

    // Normalize so `s` starts at offset 0 of the MS-NRBF stream
    // (where s[0] == 0x00 is SerializedStreamHeader and s[1] == 0x01).
    const uint8_t *s = raw + off - 1;
    size_t slen = nread - off + 1;
    if (slen < 6 || s[1] != 0x01 || s[5] != 0xff) { free(raw); return false; }

    memset(data, 0, sizeof *data);

    // 1. ProgressStruct bools: PlayedTutorial, UnlockedRandomShape, ShownUnlockedRandomShape
    //    preceded by 3 MemberReferences (15 bytes) after "Options" + libId (4 bytes).
    const uint8_t *opt_hdr = find_bytes(s, slen, "\x07Options\x03\x00\x00\x00\x05music", 18);
    const uint8_t *lvl_hdr = find_bytes(s, slen, "\x0bLevelStatus\x03\x00\x00\x00\x05World", 22);
    const uint8_t *wu_hdr = find_bytes(s, slen, "\x0f\x05\x00\x00\x00\x0a\x00\x00\x00\x01", 10);
    const uint8_t *ps_end = find_bytes(s, slen, "\x07Options\x02\x00\x00\x00\x02\x00\x00\x00", 16);
    if (!opt_hdr || !lvl_hdr || !wu_hdr || !ps_end ||
        !in_bounds(s, slen, opt_hdr, 46) ||
        !in_bounds(s, slen, ps_end + 16 + 15, 3) ||
        !in_bounds(s, slen, wu_hdr, 10 + SAVE_MAX_WORLDS) ||
        !in_bounds(s, slen, lvl_hdr, 55 + 6) ||
        !in_bounds(s, slen, lvl_hdr + 55 + 6, (size_t)(SAVE_MAX_LEVELS - 1) * 15)) {
        free(raw);
        return false;
    }

    // In ProgressStruct, after "\x07Options" + libId(4) + libId(4) + 3*MemberRef(15),
    // come the 3 bools.
    const uint8_t *ps_bools = ps_end + 16 + 15;
    data->played_tutorial = (ps_bools[0] != 0);
    data->unlocked_random_shape = (ps_bools[1] != 0);
    data->shown_unlocked_random_shape = (ps_bools[2] != 0);

    // 2. Options: "\x07Options\x03\x00\x00\x00\x05music\x03sfx\x0dcontrolScheme" (36 bytes)
    //    + 3 type codes + 3 additional infos + libId(4) = +46 bytes.
    const uint8_t *opt_vals = opt_hdr + 46;
    bool bool_opts = opt_hdr[39] == 0x01 && opt_hdr[40] == 0x01;
    if (!in_bounds(s, slen, opt_vals, bool_opts ? 6 : 12)) { free(raw); return false; }
    if (bool_opts) {
        data->music = (opt_vals[0] != 0) ? 1 : 0;
        data->sfx = (opt_vals[1] != 0) ? 1 : 0;
        data->control_scheme = rd_i32(opt_vals + 2);
    } else {
        data->music = rd_i32(opt_vals + 0);
        data->sfx = rd_i32(opt_vals + 4);
        data->control_scheme = rd_i32(opt_vals + 8);
    }

    // 3. LevelStatus[0..249]:
    //    "\x0bLevelStatus\x03\x00\x00\x00\x05World\x08Complete\x0dBonusComplete" (45 bytes)
    //    + 3 type codes + 3 additional infos + libId(4) = +55 bytes.
    const uint8_t *lvl0 = lvl_hdr + 55;
    data->levels[0].world = rd_i32(lvl0 + 0);
    data->levels[0].complete = (lvl0[4] != 0);
    data->levels[0].bonus_complete = (lvl0[5] != 0);

    // LevelStatus[1..249]: 15-byte ClassWithId records
    const uint8_t *lvl_rest = lvl0 + 6;
    for (int i = 1; i < SAVE_MAX_LEVELS; i++) {
        const uint8_t *rec = lvl_rest + (size_t)(i - 1) * 15;
        data->levels[i].world = rd_i32(rec + 9);
        data->levels[i].complete = (rec[13] != 0);
        data->levels[i].bonus_complete = (rec[14] != 0);
    }

    // 4. WorldUnlocks[0..9]: ArraySinglePrimitive id=5 (10-byte header + 10 bools)
    for (int w = 0; w < SAVE_MAX_WORLDS; w++) {
        data->world_unlocks[w] = (wu_hdr[10 + w] != 0);
    }

    // 5. ScreenStates[0..5, 7..9].LevelHovered[0..24]: ArraySinglePrimitive records
    //    (record type 0x0f, id:4, len=25, prim=0x01) after LevelStatus[249].
    const uint8_t *scan = lvl_rest + (size_t)(SAVE_MAX_LEVELS - 1) * 15;
    static const int ss_slots[9] = {0, 1, 2, 3, 4, 5, 7, 8, 9};
    int ss_found = 0;
    while (in_bounds(s, slen, scan, 35) && ss_found < 9) {
        if (scan[0] == 0x0f && rd_i32(scan + 5) == SAVE_LEVELS_PER_WORLD && scan[9] == 0x01) {
            int w = ss_slots[ss_found++];
            for (int l = 0; l < SAVE_LEVELS_PER_WORLD; l++) {
                data->screen_hovered[w][l] = (scan[10 + l] != 0);
            }
            scan += 35;
        } else {
            scan++;
        }
    }

    free(raw);
    return true;
}

bool save_editor_save(const char *dir, const SnipperSaveData *data) {
    if (!mkdir_recursive(dir)) return false;

    // 1. Write version.bin: 4-byte big-endian int32 = 14.
    uint8_t ver[4] = {0, 0, 0, 14};
    char ver_path[SAVE_PATH_MAX];
    if (snprintf(ver_path, sizeof ver_path, "%s/version.bin", dir) >= (int)sizeof ver_path) {
        return false;
    }
    if (!write_atomic(ver_path, ver, sizeof ver)) return false;

    // 2. Build the 5,963-byte MS-NRBF ProgressStruct stream.
    BufWriter w;
    bw_init(&w, 8192);

    // SerializedStreamHeader (17 bytes)
    bw_u8(&w, 0x00);
    bw_i32(&w, 1);   // RootId
    bw_i32(&w, -1);  // HeaderId
    bw_i32(&w, 1);   // MajorVersion
    bw_i32(&w, 0);   // MinorVersion

    // BinaryLibrary id=2 "Assembly-CSharp"
    bw_u8(&w, 0x0c);
    bw_i32(&w, 2);
    bw_str(&w, "Assembly-CSharp");

    // ClassWithMembersAndTypes id=1 "ProgressStruct"
    bw_u8(&w, 0x05);
    bw_i32(&w, 1);
    bw_str(&w, "ProgressStruct");
    bw_i32(&w, 7);
    bw_str(&w, "LevelStatus");
    bw_str(&w, "ScreenStates");
    bw_str(&w, "WorldUnlocks");
    bw_str(&w, "PlayedTutorial");
    bw_str(&w, "UnlockedRandomShape");
    bw_str(&w, "ShownUnlockedRandomShape");
    bw_str(&w, "options");
    // Member types
    bw_u8(&w, 0x04); bw_u8(&w, 0x04); bw_u8(&w, 0x07);
    bw_u8(&w, 0x00); bw_u8(&w, 0x00); bw_u8(&w, 0x00); bw_u8(&w, 0x04);
    // Additional infos
    bw_str(&w, "LevelStatus[]"); bw_i32(&w, 2);
    bw_str(&w, "ScreenStage[]"); bw_i32(&w, 2);
    bw_u8(&w, 0x01); // Boolean
    bw_u8(&w, 0x01); // Boolean
    bw_u8(&w, 0x01); // Boolean
    bw_u8(&w, 0x01); // Boolean
    bw_str(&w, "Options"); bw_i32(&w, 2);
    bw_i32(&w, 2); // LibraryId
    // Member values
    bw_member_ref(&w, 3);
    bw_member_ref(&w, 4);
    bw_member_ref(&w, 5);
    bw_u8(&w, data->played_tutorial ? 1 : 0);
    bw_u8(&w, data->unlocked_random_shape ? 1 : 0);
    bw_u8(&w, data->shown_unlocked_random_shape ? 1 : 0);
    bw_member_ref(&w, 6);

    // BinaryArray id=3: LevelStatus[250]
    bw_u8(&w, 0x07);
    bw_i32(&w, 3);
    bw_u8(&w, 0x00); // Single
    bw_i32(&w, 1);   // Rank
    bw_i32(&w, SAVE_MAX_LEVELS);
    bw_u8(&w, 0x04); // Class
    bw_str(&w, "LevelStatus");
    bw_i32(&w, 2);
    for (int i = 0; i < SAVE_MAX_LEVELS; i++) bw_member_ref(&w, 7 + i);

    // BinaryArray id=4: ScreenStage[10]
    bw_u8(&w, 0x07);
    bw_i32(&w, 4);
    bw_u8(&w, 0x00); // Single
    bw_i32(&w, 1);   // Rank
    bw_i32(&w, SAVE_MAX_WORLDS);
    bw_u8(&w, 0x04); // Class
    bw_str(&w, "ScreenStage");
    bw_i32(&w, 2);
    for (int i = 0; i < SAVE_MAX_WORLDS; i++) {
        if (i == 6) bw_u8(&w, 0x0a); // ObjectNull for ScreenStates[6]
        else bw_member_ref(&w, 257 + (i > 6 ? i - 1 : i));
    }

    // ArraySinglePrimitive id=5: WorldUnlocks[10]
    bw_u8(&w, 0x0f);
    bw_i32(&w, 5);
    bw_i32(&w, SAVE_MAX_WORLDS);
    bw_u8(&w, 0x01);
    for (int i = 0; i < SAVE_MAX_WORLDS; i++) {
        bw_u8(&w, data->world_unlocks[i] ? 1 : 0);
    }

    // ClassWithMembersAndTypes id=6 "Options"
    bw_u8(&w, 0x05);
    bw_i32(&w, 6);
    bw_str(&w, "Options");
    bw_i32(&w, 3);
    bw_str(&w, "music");
    bw_str(&w, "sfx");
    bw_str(&w, "controlScheme");
    bw_u8(&w, 0x00); bw_u8(&w, 0x00); bw_u8(&w, 0x00);
    bw_u8(&w, 0x01); bw_u8(&w, 0x01); bw_u8(&w, 0x08); // Boolean, Boolean, Int32
    bw_i32(&w, 2);
    bw_u8(&w, data->music ? 1 : 0);
    bw_u8(&w, data->sfx ? 1 : 0);
    bw_i32(&w, data->control_scheme);

    // LevelStatus[0]: ClassWithMembersAndTypes id=7
    bw_u8(&w, 0x05);
    bw_i32(&w, 7);
    bw_str(&w, "LevelStatus");
    bw_i32(&w, 3);
    bw_str(&w, "World");
    bw_str(&w, "Complete");
    bw_str(&w, "BonusComplete");
    bw_u8(&w, 0x00); bw_u8(&w, 0x00); bw_u8(&w, 0x00);
    bw_u8(&w, 0x08); bw_u8(&w, 0x01); bw_u8(&w, 0x01);
    bw_i32(&w, 2);
    bw_i32(&w, data->levels[0].world);
    bw_u8(&w, data->levels[0].complete ? 1 : 0);
    bw_u8(&w, data->levels[0].bonus_complete ? 1 : 0);

    // LevelStatus[1..249]: ClassWithId id=8..256
    for (int i = 1; i < SAVE_MAX_LEVELS; i++) {
        bw_u8(&w, 0x01);
        bw_i32(&w, 7 + i);
        bw_i32(&w, 7);
        bw_i32(&w, data->levels[i].world);
        bw_u8(&w, data->levels[i].complete ? 1 : 0);
        bw_u8(&w, data->levels[i].bonus_complete ? 1 : 0);
    }

    // ScreenStage[0]: ClassWithMembersAndTypes id=257
    bw_u8(&w, 0x05);
    bw_i32(&w, 257);
    bw_str(&w, "ScreenStage");
    bw_i32(&w, 1);
    bw_str(&w, "LevelHovered");
    bw_u8(&w, 0x07); // PrimitiveArray
    bw_u8(&w, 0x01); // Boolean
    bw_i32(&w, 2);
    bw_member_ref(&w, 266);

    // ScreenStage[1..8]: ClassWithId id=258..265 (for ScreenStates[1..5, 7..9])
    for (int i = 1; i < 9; i++) {
        bw_u8(&w, 0x01);
        bw_i32(&w, 257 + i);
        bw_i32(&w, 257);
        bw_member_ref(&w, 266 + i);
    }

    // ArraySinglePrimitive id=266..274: ScreenStates[0..5, 7..9].LevelHovered[25]
    static const int ss_slots[9] = {0, 1, 2, 3, 4, 5, 7, 8, 9};
    for (int i = 0; i < 9; i++) {
        int slot = ss_slots[i];
        bw_u8(&w, 0x0f);
        bw_i32(&w, 266 + i);
        bw_i32(&w, SAVE_LEVELS_PER_WORLD);
        bw_u8(&w, 0x01);
        for (int j = 0; j < SAVE_LEVELS_PER_WORLD; j++) {
            bw_u8(&w, data->screen_hovered[slot][j] ? 1 : 0);
        }
    }

    // MessageEnd
    bw_u8(&w, 0x0b);

    char save_path[SAVE_PATH_MAX];
    bool ok = !w.err &&
              snprintf(save_path, sizeof save_path, "%s/save.bin", dir) < (int)sizeof save_path &&
              write_atomic(save_path, w.buf, w.len);
    free(w.buf);
    return ok;
}

void save_editor_unlock_all_worlds(SnipperSaveData *data) {
    for (int i = 0; i < NUM_WORLDS; i++) {
        data->world_unlocks[k_worlds[i].world_idx] = true;
    }
}

void save_editor_set_world_complete(SnipperSaveData *data, int world_idx,
                                    bool complete, bool bonus) {
    for (int i = 0; i < NUM_LEVELS; i++) {
        if (k_levels[i].world_idx == world_idx) {
            int slot = k_levels[i].slot_index;
            data->levels[slot].complete = complete;
            data->levels[slot].bonus_complete = bonus;
        }
    }
}

void save_editor_set_all_complete(SnipperSaveData *data, bool complete,
                                  bool bonus) {
    for (int i = 0; i < NUM_LEVELS; i++) {
        int slot = k_levels[i].slot_index;
        data->levels[slot].complete = complete;
        data->levels[slot].bonus_complete = bonus;
    }
}

int save_editor_world_count(void) { return NUM_WORLDS; }

int save_editor_world_index_at(int list_pos) {
    if (list_pos < 0 || list_pos >= NUM_WORLDS) return -1;
    return k_worlds[list_pos].world_idx;
}

const char *save_editor_world_name(int world_idx) {
    for (int i = 0; i < NUM_WORLDS; i++) {
        if (k_worlds[i].world_idx == world_idx) return k_worlds[i].name;
    }
    return NULL;
}

const char *save_editor_world_id(int world_idx) {
    for (int i = 0; i < NUM_WORLDS; i++) {
        if (k_worlds[i].world_idx == world_idx) return k_worlds[i].id;
    }
    return NULL;
}

int save_editor_level_count(int world_idx) {
    for (int i = 0; i < NUM_WORLDS; i++) {
        if (k_worlds[i].world_idx == world_idx) return k_worlds[i].level_count;
    }
    return 0;
}

const SaveLevelMeta *save_editor_get_level(int world_idx, int level_idx) {
    for (int i = 0; i < NUM_LEVELS; i++) {
        if (k_levels[i].world_idx == world_idx &&
            k_levels[i].level_idx == level_idx) {
            return &k_levels[i];
        }
    }
    return NULL;
}
