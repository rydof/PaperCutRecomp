#include "compat/ui_menu.h"
extern "C" {
#include "compat/settings.h"
#include "compat/window_size.h"
#include "services/audio.h"
}
#include "nvn/vulkan/imgui_glue.h"
#include "ui/paper_theme.h"

#include "imgui.h"
#include <SDL3/SDL.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static atomic_bool s_open = false;
static atomic_bool s_req_apply = false;
static atomic_bool s_req_refresh = false;
static bool s_imgui_inited = false;

enum { EVENT_QUEUE_CAP = 256 };
static SDL_Event s_event_queue[EVENT_QUEUE_CAP];
static int s_eq_head = 0;
static int s_eq_tail = 0;
static pthread_mutex_t s_eq_mutex = PTHREAD_MUTEX_INITIALIZER;

static bool s_gp_l = false;
static bool s_gp_r = false;
static bool s_gp_start = false;
static bool s_gp_back = false;
static bool s_gp_combo_fired = false;

static void eq_push(const SDL_Event *e) {
    pthread_mutex_lock(&s_eq_mutex);
    int next = (s_eq_tail + 1) % EVENT_QUEUE_CAP;
    if (next != s_eq_head) {
        s_event_queue[s_eq_tail] = *e;
        s_eq_tail = next;
    }
    pthread_mutex_unlock(&s_eq_mutex);
}

static bool eq_pop(SDL_Event *out) {
    bool ok = false;
    pthread_mutex_lock(&s_eq_mutex);
    if (s_eq_head != s_eq_tail) {
        *out = s_event_queue[s_eq_head];
        s_eq_head = (s_eq_head + 1) % EVENT_QUEUE_CAP;
        ok = true;
    }
    pthread_mutex_unlock(&s_eq_mutex);
    return ok;
}

static ImGuiKey sdl_key_to_imgui(SDL_Keycode key) {
    switch (key) {
        case SDLK_TAB: return ImGuiKey_Tab;
        case SDLK_LEFT: return ImGuiKey_LeftArrow;
        case SDLK_RIGHT: return ImGuiKey_RightArrow;
        case SDLK_UP: return ImGuiKey_UpArrow;
        case SDLK_DOWN: return ImGuiKey_DownArrow;
        case SDLK_PAGEUP: return ImGuiKey_PageUp;
        case SDLK_PAGEDOWN: return ImGuiKey_PageDown;
        case SDLK_HOME: return ImGuiKey_Home;
        case SDLK_END: return ImGuiKey_End;
        case SDLK_INSERT: return ImGuiKey_Insert;
        case SDLK_DELETE: return ImGuiKey_Delete;
        case SDLK_BACKSPACE: return ImGuiKey_Backspace;
        case SDLK_SPACE: return ImGuiKey_Space;
        case SDLK_RETURN: return ImGuiKey_Enter;
        case SDLK_ESCAPE: return ImGuiKey_Escape;
        default: return ImGuiKey_None;
    }
}

static void process_sdl_event_imgui(const SDL_Event *e) {
    ImGuiIO &io = ImGui::GetIO();
    switch (e->type) {
        case SDL_EVENT_MOUSE_MOTION:
            io.AddMousePosEvent(e->motion.x, e->motion.y);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            int btn = -1;
            if (e->button.button == SDL_BUTTON_LEFT) btn = 0;
            else if (e->button.button == SDL_BUTTON_RIGHT) btn = 1;
            else if (e->button.button == SDL_BUTTON_MIDDLE) btn = 2;
            if (btn >= 0) {
                io.AddMouseButtonEvent(btn, e->type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            }
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            io.AddMouseWheelEvent(e->wheel.x, e->wheel.y);
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            ImGuiKey k = sdl_key_to_imgui(e->key.key);
            if (k != ImGuiKey_None) {
                io.AddKeyEvent(k, e->type == SDL_EVENT_KEY_DOWN);
            }
            break;
        }
        case SDL_EVENT_TEXT_INPUT:
            io.AddInputCharactersUTF8(e->text.text);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            bool down = (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            switch (e->gbutton.button) {
                case SDL_GAMEPAD_BUTTON_SOUTH: io.AddKeyEvent(ImGuiKey_GamepadFaceDown, down); break;
                case SDL_GAMEPAD_BUTTON_EAST:  io.AddKeyEvent(ImGuiKey_GamepadFaceRight, down); break;
                case SDL_GAMEPAD_BUTTON_WEST:  io.AddKeyEvent(ImGuiKey_GamepadFaceLeft, down); break;
                case SDL_GAMEPAD_BUTTON_NORTH: io.AddKeyEvent(ImGuiKey_GamepadFaceUp, down); break;
                case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  io.AddKeyEvent(ImGuiKey_GamepadDpadLeft, down); break;
                case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: io.AddKeyEvent(ImGuiKey_GamepadDpadRight, down); break;
                case SDL_GAMEPAD_BUTTON_DPAD_UP:    io.AddKeyEvent(ImGuiKey_GamepadDpadUp, down); break;
                case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  io.AddKeyEvent(ImGuiKey_GamepadDpadDown, down); break;
                case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  io.AddKeyEvent(ImGuiKey_GamepadL1, down); break;
                case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: io.AddKeyEvent(ImGuiKey_GamepadR1, down); break;
                default: break;
            }
            break;
        }
        default:
            break;
    }
}

extern "C" {

bool menu_is_open(void) {
    return atomic_load(&s_open);
}

bool menu_render_needed(void) {
    return atomic_load(&s_open);
}

bool menu_handle_event(const SDL_Event *e) {
    if (!e) return false;

    if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat) {
        if (e->key.key == SDLK_F1) {
            bool was_open = atomic_load(&s_open);
            atomic_store(&s_open, !was_open);
            return true;
        }
        if (e->key.key == SDLK_ESCAPE && atomic_load(&s_open)) {
            atomic_store(&s_open, false);
            return true;
        }
    }

    if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        bool down = (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
        switch (e->gbutton.button) {
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  s_gp_l = down; break;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: s_gp_r = down; break;
            case SDL_GAMEPAD_BUTTON_START:          s_gp_start = down; break;
            case SDL_GAMEPAD_BUTTON_BACK:           s_gp_back = down; break;
            default: break;
        }
        bool combo = s_gp_l && s_gp_r && (s_gp_start || s_gp_back);
        if (combo && !s_gp_combo_fired) {
            s_gp_combo_fired = true;
            bool was_open = atomic_load(&s_open);
            atomic_store(&s_open, !was_open);
            return true;
        }
        if (!combo) {
            s_gp_combo_fired = false;
        }
    }

    if (!atomic_load(&s_open)) {
        return false;
    }

    switch (e->type) {
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            eq_push(e);
            break;
        default:
            break;
    }
    return true;
}

void menu_apply_window_requests(void *sdl_window) {
    if (atomic_exchange(&s_req_refresh, false)) {
        winsize_refresh(sdl_window);
    }
    if (atomic_exchange(&s_req_apply, false)) {
        winsize_apply(sdl_window);
    }
}

void menu_render(void *cmd, uint32_t target_w, uint32_t target_h) {
    if (!atomic_load(&s_open)) {
        return;
    }

    if (!s_imgui_inited) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        paper_theme_apply(1.0f);
        if (!vk_imgui_backend_init()) {
            return;
        }
        s_imgui_inited = true;
    }

    SDL_Event ev;
    while (eq_pop(&ev)) {
        process_sdl_event_imgui(&ev);
    }

    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)target_w, (float)target_h);

    vk_imgui_new_frame();
    ImGui::NewFrame();

    ImVec2 win_size(540.0f, 520.0f);
    ImGui::SetNextWindowSize(win_size, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(
        ImVec2((float)target_w * 0.5f, (float)target_h * 0.5f),
        ImGuiCond_Always,
        ImVec2(0.5f, 0.5f)
    );

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize;
    if (ImGui::Begin("Snipperclips - Paper-Craft Settings", nullptr, flags)) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 wp = ImGui::GetWindowPos();
        ImVec2 ws = ImGui::GetWindowSize();
        paper_draw_graph_bg(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), 24.0f);
        paper_draw_cutout_chars(dl, ImVec2(wp.x + ws.x - 42.0f, wp.y + 42.0f), 14.0f);

        // 1. Display Mode
        const char *disp_modes[] = { "Windowed", "Windowed Borderless", "Exclusive Fullscreen" };
        int disp_idx = 0;
        if (g_settings.fullscreen) {
            disp_idx = (g_settings.fullscreen_mode == FSMODE_EXCLUSIVE) ? 2 : 1;
        }
        if (ImGui::Combo("Display Mode", &disp_idx, disp_modes, 3)) {
            if (disp_idx == 0) {
                g_settings.fullscreen = false;
            } else if (disp_idx == 1) {
                g_settings.fullscreen = true;
                g_settings.fullscreen_mode = FSMODE_BORDERLESS;
            } else {
                g_settings.fullscreen = true;
                g_settings.fullscreen_mode = FSMODE_EXCLUSIVE;
            }
            atomic_store(&s_req_apply, true);
        }

        // 2. Output Monitor
        WinDisplay displays[WINDISPLAY_MAX];
        int disp_count = windisplay_list(displays);
        int cur_disp = windisplay_target();
        char cur_disp_label[96] = "Automatic";
        if (cur_disp > 0 && cur_disp <= disp_count) {
            windisplay_name(&displays[cur_disp - 1], cur_disp, "primary", cur_disp_label, sizeof(cur_disp_label));
        }
        if (ImGui::BeginCombo("Output Monitor", cur_disp_label)) {
            if (ImGui::Selectable("Automatic", cur_disp == 0)) {
                windisplay_set(0);
                atomic_store(&s_req_refresh, true);
                atomic_store(&s_req_apply, true);
            }
            for (int i = 0; i < disp_count; i++) {
                char buf[96];
                windisplay_name(&displays[i], i + 1, "primary", buf, sizeof(buf));
                if (ImGui::Selectable(buf, cur_disp == i + 1)) {
                    windisplay_set(i + 1);
                    atomic_store(&s_req_refresh, true);
                    atomic_store(&s_req_apply, true);
                }
            }
            ImGui::EndCombo();
        }

        // 3. Resolution
        WinSize sizes[WINSIZE_MAX];
        int size_count = winsize_list(sizes, g_settings.fullscreen);
        WinSize eff = winsize_effective(g_settings.fullscreen);
        char cur_res_label[64];
        winsize_name(eff, "native", cur_res_label, sizeof(cur_res_label));
        if (ImGui::BeginCombo("Resolution", cur_res_label)) {
            for (int i = 0; i < size_count; i++) {
                char buf[64];
                winsize_name(sizes[i], "native", buf, sizeof(buf));
                bool sel = (sizes[i].w == eff.w && sizes[i].h == eff.h);
                if (ImGui::Selectable(buf, sel)) {
                    g_settings.window_w = sizes[i].w;
                    g_settings.window_h = sizes[i].h;
                    atomic_store(&s_req_apply, true);
                }
            }
            ImGui::EndCombo();
        }

        // 4. VSync
        const char *vsync_items[] = { "Off", "On (FIFO)", "Fast (Mailbox)" };
        int vsync_idx = 1;
        if (g_settings.vsync == VSYNC_OFF) vsync_idx = 0;
        else if (g_settings.vsync == VSYNC_ON) vsync_idx = 1;
        else if (g_settings.vsync == VSYNC_FAST) vsync_idx = 2;
        if (ImGui::Combo("VSync", &vsync_idx, vsync_items, 3)) {
            if (vsync_idx == 0) g_settings.vsync = VSYNC_OFF;
            else if (vsync_idx == 1) g_settings.vsync = VSYNC_ON;
            else g_settings.vsync = VSYNC_FAST;
        }

        ImGui::Separator();

        // 5. Audio Device + Test Sound + Master Volume
        char audio_devs[16][128];
        int audio_count = audio_devices_list(audio_devs, 16);
        const char *cur_audio = audio_device_get();
        if (!cur_audio || !cur_audio[0]) cur_audio = "System Default";
        if (ImGui::BeginCombo("Audio Device", cur_audio)) {
            for (int i = 0; i < audio_count; i++) {
                bool sel = (strcmp(cur_audio, audio_devs[i]) == 0);
                if (ImGui::Selectable(audio_devs[i], sel)) {
                    const char *dev = (strcmp(audio_devs[i], "System Default") == 0) ? "" : audio_devs[i];
                    audio_device_set(dev);
                    snprintf(g_settings.audio_device, sizeof(g_settings.audio_device), "%s", dev);
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::Button("Test Sound")) {
            audio_play_test_chime();
        }
        float vol = audio_volume_get();
        if (ImGui::SliderFloat("Master Volume", &vol, 0.0f, 1.0f, "%.2f")) {
            audio_volume_set(vol);
            g_settings.volume = vol;
        }

        ImGui::Separator();

        // 6. Performance
        ImGui::Checkbox("Async Shaders", &g_settings.async_shaders);
        ImGui::Text("FPS: %.1f", io.Framerate);

        ImGui::Separator();

        // 7. Actions
        if (ImGui::Button("Resume Game")) {
            atomic_store(&s_open, false);
        }
        ImGui::SameLine();
        if (ImGui::Button("Save Settings")) {
            settings_save();
        }
        ImGui::SameLine();
        if (ImGui::Button("Quit Game")) {
            SDL_Event q = {};
            q.type = SDL_EVENT_QUIT;
            SDL_PushEvent(&q);
        }
    }
    ImGui::End();

    ImGui::Render();
    vk_imgui_render_draw_data(ImGui::GetDrawData(), cmd);
}

} // extern "C"
