#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../runtime/compat/settings.h"
#include "../runtime/save_editor.h"

// Stub g_settings for standalone test linkage.
Settings g_settings = {.save_dir = ""};

static void test_default_save_and_reload(const char *dir) {
    SnipperSaveData d;
    save_editor_init_default(&d);
    assert(d.world_unlocks[0] == true);
    assert(d.world_unlocks[1] == false);
    assert(d.music == 1);
    assert(d.sfx == 1);
    assert(d.control_scheme == 0);
    assert(save_editor_save(dir, &d));

    // Verify version.bin is 4-byte BE int32 = 14.
    char ver_path[512];
    snprintf(ver_path, sizeof ver_path, "%s/version.bin", dir);
    FILE *vf = fopen(ver_path, "rb");
    assert(vf != NULL);
    uint8_t ver[8] = {0};
    assert(fread(ver, 1, sizeof ver, vf) == 4);
    fclose(vf);
    uint8_t expected_ver[4] = {0, 0, 0, 14};
    assert(memcmp(ver, expected_ver, 4) == 0);

    // Verify save.bin is 5963 bytes and WorldUnlocks (id=5) is at offset 1612.
    char save_path[512];
    snprintf(save_path, sizeof save_path, "%s/save.bin", dir);
    FILE *sf = fopen(save_path, "rb");
    assert(sf != NULL);
    assert(fseek(sf, 0, SEEK_END) == 0);
    long ssz = ftell(sf);
    assert(ssz == 5963);
    uint8_t wu_hdr[10] = {0};
    assert(fseek(sf, 1612, SEEK_SET) == 0);
    assert(fread(wu_hdr, 1, sizeof wu_hdr, sf) == sizeof wu_hdr);
    fclose(sf);
    static const uint8_t expected_wu[10] = {0x0f, 0x05, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x01};
    assert(memcmp(wu_hdr, expected_wu, sizeof expected_wu) == 0);

    SnipperSaveData loaded;
    assert(save_editor_load(dir, &loaded));
    assert(memcmp(&d, &loaded, sizeof d) == 0);
}

static void test_toggling_save_and_reload(const char *dir) {
    SnipperSaveData d;
    save_editor_init_default(&d);
    save_editor_unlock_all_worlds(&d);
    save_editor_set_world_complete(&d, 0, true, false);
    save_editor_set_world_complete(&d, 7, true, true);
    d.played_tutorial = true;
    d.unlocked_random_shape = true;
    d.shown_unlocked_random_shape = true;
    d.music = 1;
    d.sfx = 0;
    d.control_scheme = 1;
    d.screen_hovered[3][5] = true;

    assert(save_editor_save(dir, &d));

    SnipperSaveData loaded;
    assert(save_editor_load(dir, &loaded));
    assert(loaded.world_unlocks[0] && loaded.world_unlocks[4] && loaded.world_unlocks[7]);
    assert(loaded.levels[0].complete && !loaded.levels[0].bonus_complete);
    assert(loaded.levels[175].complete && loaded.levels[175].bonus_complete);
    assert(loaded.played_tutorial && loaded.unlocked_random_shape && loaded.shown_unlocked_random_shape);
    assert(loaded.music == 1 && loaded.sfx == 0 && loaded.control_scheme == 1);
    assert(loaded.screen_hovered[3][5] == true);
    assert(memcmp(&d, &loaded, sizeof d) == 0);

    save_editor_set_all_complete(&d, true, true);
    assert(d.levels[100].complete && d.levels[150].bonus_complete);
}

static void test_leading_zero_padded_load(const char *dir) {
    char save_path[512];
    snprintf(save_path, sizeof save_path, "%s/save.bin", dir);
    FILE *f = fopen(save_path, "rb");
    assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)sz);
    assert(buf && fread(buf, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);

    // Prepend 5963 zero bytes to simulate the O_APPEND/pwrite bug.
    FILE *pf = fopen(save_path, "wb");
    assert(pf != NULL);
    uint8_t *zeros = calloc(1, 5963);
    assert(zeros && fwrite(zeros, 1, 5963, pf) == 5963);
    assert(fwrite(buf, 1, (size_t)sz, pf) == (size_t)sz);
    fclose(pf);
    free(zeros);
    free(buf);

    SnipperSaveData loaded;
    assert(save_editor_load(dir, &loaded));
    assert(loaded.played_tutorial == true);
    assert(loaded.levels[175].complete == true);
    assert(loaded.levels[175].bonus_complete == true);
}

static void test_metadata_queries(void) {
    assert(save_editor_world_count() == 7);
    assert(strcmp(save_editor_world_name(0), "Noisy Notebook") == 0);
    assert(strcmp(save_editor_world_name(7), "Toybox Tools") == 0);
    assert(strcmp(save_editor_world_id(4), "ARENA") == 0);
    assert(save_editor_level_count(4) == 10);
    assert(save_editor_level_count(6) == 15);
    const SaveLevelMeta *m = save_editor_get_level(7, 3);
    assert(m != NULL && m->slot_index == 178);
    assert(strcmp(m->name, "INTERSECTION INTERCEPTION") == 0);
}

int main(void) {
    char tmpl[] = "/tmp/papercut-test-save-XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir != NULL);

    test_default_save_and_reload(dir);
    test_toggling_save_and_reload(dir);
    test_leading_zero_padded_load(dir);
    test_metadata_queries();

    char cmd[600];
    snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
    (void)system(cmd);
    printf("test_save_editor: all tests passed!\n");
    return 0;
}
