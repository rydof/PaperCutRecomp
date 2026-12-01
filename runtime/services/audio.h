#pragma once

int audio_devices_list(char names[][128], int max_count);
const char *audio_device_get(void);
void audio_device_set(const char *name);
float audio_volume_get(void);
void audio_volume_set(float vol);
void audio_play_test_chime(void);
void audout_pump(void);
