#ifndef PAPERCUT_SAVE_EDITOR_H
#define PAPERCUT_SAVE_EDITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SAVE_MAX_LEVELS 250
#define SAVE_MAX_WORLDS 10
#define SAVE_LEVELS_PER_WORLD 25

typedef struct {
    int world_idx;
    int level_idx;
    int slot_index;
    const char *name;
} SaveLevelMeta;

typedef struct {
    int32_t world;
    bool complete;
    bool bonus_complete;
} SaveLevelStatus;

typedef struct {
    SaveLevelStatus levels[SAVE_MAX_LEVELS];
    bool screen_hovered[SAVE_MAX_WORLDS][SAVE_LEVELS_PER_WORLD];
    bool world_unlocks[SAVE_MAX_WORLDS];
    bool played_tutorial;
    bool unlocked_random_shape;
    bool shown_unlocked_random_shape;
    int32_t music;
    int32_t sfx;
    int32_t control_scheme;
} SnipperSaveData;

// Initialize save data to a clean default state (world 0 unlocked, audio 1/1).
void save_editor_init_default(SnipperSaveData *data);

// Load version.bin/save.bin from `dir`, skipping any leading 0x00 bytes.
// Returns true on success, false if missing or invalid.
bool save_editor_load(const char *dir, SnipperSaveData *data);

// Atomically write version.bin (4-byte BE int32=14) and save.bin (MS-NRBF
// ProgressStruct) into `dir` using .tmp + rename.
bool save_editor_save(const char *dir, const SnipperSaveData *data);

// Unlock all playable worlds in `data`.
void save_editor_unlock_all_worlds(SnipperSaveData *data);

// Set completion (and optional bonus_complete) for all levels in `world_idx`.
void save_editor_set_world_complete(SnipperSaveData *data, int world_idx,
                                    bool complete, bool bonus);

// Set completion (and optional bonus_complete) for all known levels.
void save_editor_set_all_complete(SnipperSaveData *data, bool complete,
                                  bool bonus);

// Resolve the active save directory (PAPERCUT_SAVE_DIR > g_settings.save_dir > "save").
void save_editor_resolve_dir(char *out, size_t out_size);

// Resolve the active hashed save-<16hex> slot inside `base_dir` if present,
// otherwise fall back to `base_dir`.
void save_editor_resolve_slot_dir(const char *base_dir, char *out, size_t out_size);

// World and level metadata query helpers.
int save_editor_world_count(void);
int save_editor_world_index_at(int list_pos);
const char *save_editor_world_name(int world_idx);
const char *save_editor_world_id(int world_idx);
int save_editor_level_count(int world_idx);
const SaveLevelMeta *save_editor_get_level(int world_idx, int level_idx);

#endif // PAPERCUT_SAVE_EDITOR_H
