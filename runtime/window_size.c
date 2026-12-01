#include "compat/window_size.h"
#include "compat/settings.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SDL_DisplayID g_current_display = 0;
static bool g_config_mode = false;

static SDL_DisplayID target_display_id(void) {
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    if (!displays || count <= 0) {
        if (displays) SDL_free(displays);
        return SDL_GetPrimaryDisplay();
    }

    SDL_DisplayID chosen = 0;

    /* Match by saved display_name first */
    if (g_settings.display_name[0]) {
        for (int i = 0; i < count; i++) {
            const char *name = SDL_GetDisplayName(displays[i]);
            if (name && strcmp(name, g_settings.display_name) == 0) {
                chosen = displays[i];
                break;
            }
        }
    }

    /* Fall back to 1-based display index */
    if (!chosen && g_settings.display > 0 && g_settings.display <= count) {
        chosen = displays[g_settings.display - 1];
    }

    if (!chosen) {
        chosen = g_current_display ? g_current_display : SDL_GetPrimaryDisplay();
    }

    SDL_free(displays);
    return chosen;
}

unsigned winsize_start_display(void) {
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    if (!displays || count <= 0) {
        if (displays) SDL_free(displays);
        return 0;
    }

    SDL_DisplayID chosen = 0;
    if (g_settings.display_name[0]) {
        for (int i = 0; i < count; i++) {
            const char *name = SDL_GetDisplayName(displays[i]);
            if (name && strcmp(name, g_settings.display_name) == 0) {
                chosen = displays[i];
                break;
            }
        }
    }
    if (!chosen && g_settings.display > 0 && g_settings.display <= count) {
        chosen = displays[g_settings.display - 1];
    }

    SDL_free(displays);
    return (unsigned)chosen;
}

WinSize winsize_desktop(void) {
    SDL_DisplayID id = target_display_id();
    const SDL_DisplayMode *mode = id ? SDL_GetDesktopDisplayMode(id) : NULL;
    if (mode && mode->w > 0 && mode->h > 0) {
        return (WinSize){mode->w, mode->h};
    }
    return (WinSize){1920, 1080};
}

WinSize winsize_default(bool fullscreen) {
    if (fullscreen) return winsize_desktop();
    return (WinSize){1280, 720};
}

WinSize winsize_effective(bool fullscreen) {
    if (g_settings.window_w > 0 && g_settings.window_h > 0) {
        return (WinSize){g_settings.window_w, g_settings.window_h};
    }
    return winsize_default(fullscreen);
}

float winsize_refresh_rate(void) {
    SDL_DisplayID id = g_current_display ? g_current_display : target_display_id();
    const SDL_DisplayMode *mode = id ? SDL_GetDesktopDisplayMode(id) : NULL;
    if (mode && mode->refresh_rate > 0.0f) {
        return mode->refresh_rate;
    }
    return 60.0f;
}

static bool has_size(const WinSize *list, int count, int w, int h) {
    for (int i = 0; i < count; i++) {
        if (list[i].w == w && list[i].h == h) return true;
    }
    return false;
}

int winsize_list(WinSize *out, bool fullscreen) {
    if (!out) return 0;
    WinSize desk = winsize_desktop();
    int n = 0;

    out[n++] = desk;

    static const WinSize common[] = {
        {3840, 2160}, {2560, 1440}, {1920, 1080}, {1600, 900}, {1280, 720},
        {3440, 1440}, {2560, 1080},
        {2560, 1600}, {1920, 1200}, {1680, 1050}, {1440, 900}, {1280, 800},
        {1600, 1200}, {1280, 1024}, {1024, 768},
    };
    int common_count = (int)(sizeof(common) / sizeof(common[0]));
    for (int i = 0; i < common_count && n < WINSIZE_MAX; i++) {
        if (common[i].w <= desk.w && common[i].h <= desk.h &&
            !has_size(out, n, common[i].w, common[i].h)) {
            out[n++] = common[i];
        }
    }

    if (fullscreen) {
        SDL_DisplayID id = target_display_id();
        int mcount = 0;
        SDL_DisplayMode **modes = id ? SDL_GetFullscreenDisplayModes(id, &mcount) : NULL;
        if (modes) {
            for (int i = 0; i < mcount && n < WINSIZE_MAX; i++) {
                if (modes[i] && modes[i]->w > 0 && modes[i]->h > 0 &&
                    !has_size(out, n, modes[i]->w, modes[i]->h)) {
                    out[n++] = (WinSize){modes[i]->w, modes[i]->h};
                }
            }
            SDL_free(modes);
        }
    }

    return n;
}

const char *winsize_aspect(int w, int h) {
    if (w <= 0 || h <= 0) return NULL;
    double r = (double)w / (double)h;
    if (r > 2.25 && r < 2.45) return "21:9";
    if (r > 1.72 && r < 1.82) return "16:9";
    if (r > 1.55 && r < 1.65) return "16:10";
    if (r > 1.30 && r < 1.37) return "4:3";
    if (r > 1.22 && r < 1.28) return "5:4";
    return NULL;
}

void winsize_name(WinSize s, const char *native, char *buf, int n) {
    if (!buf || n <= 0) return;
    const char *aspect = winsize_aspect(s.w, s.h);
    if (aspect && native && native[0]) {
        snprintf(buf, (size_t)n, "%d x %d  (%s, %s)", s.w, s.h, aspect, native);
    } else if (aspect) {
        snprintf(buf, (size_t)n, "%d x %d  (%s)", s.w, s.h, aspect);
    } else if (native && native[0]) {
        snprintf(buf, (size_t)n, "%d x %d  (%s)", s.w, s.h, native);
    } else {
        snprintf(buf, (size_t)n, "%d x %d", s.w, s.h);
    }
}

static const SDL_DisplayMode *find_exclusive_mode(SDL_DisplayID id, int w, int h) {
    int count = 0;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(id, &count);
    if (!modes) return NULL;

    const SDL_DisplayMode *best = NULL;
    for (int i = 0; i < count; i++) {
        if (modes[i] && modes[i]->w == w && modes[i]->h == h) {
            if (!best || modes[i]->refresh_rate > best->refresh_rate) {
                best = modes[i];
            }
        }
    }
    /* Note: SDL_GetFullscreenDisplayModes returns pointers owned by the array;
     * for SDL_SetWindowFullscreenMode we need a stable pointer or copy. */
    static SDL_DisplayMode s_mode_copy;
    if (best) {
        s_mode_copy = *best;
        SDL_free(modes);
        return &s_mode_copy;
    }
    SDL_free(modes);
    return NULL;
}

bool winsize_virtual(int *w, int *h) {
    if (!g_settings.fullscreen) return false;
    WinSize eff = winsize_effective(true);
    WinSize desk = winsize_desktop();
    if (eff.w == desk.w && eff.h == desk.h) return false;
    if (g_settings.fullscreen_mode == FSMODE_BORDERLESS) {
        if (w) *w = eff.w;
        if (h) *h = eff.h;
        return true;
    }
    if (!find_exclusive_mode(target_display_id(), eff.w, eff.h)) {
        if (w) *w = eff.w;
        if (h) *h = eff.h;
        return true;
    }
    return false;
}

int windisplay_list(WinDisplay *out) {
    if (!out) return 0;
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    if (!displays || count <= 0) {
        if (displays) SDL_free(displays);
        return 0;
    }

    SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    int n = count < WINDISPLAY_MAX ? count : WINDISPLAY_MAX;
    for (int i = 0; i < n; i++) {
        const char *name = SDL_GetDisplayName(displays[i]);
        const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(displays[i]);
        snprintf(out[i].name, sizeof(out[i].name), "%s", name ? name : "Display");
        out[i].w = mode ? mode->w : 0;
        out[i].h = mode ? mode->h : 0;
        out[i].primary = (displays[i] == primary);
    }

    SDL_free(displays);
    return n;
}

int windisplay_current(void) {
    if (!g_current_display) return 0;
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    if (!displays) return 0;
    int idx = 0;
    for (int i = 0; i < count; i++) {
        if (displays[i] == g_current_display) {
            idx = i + 1;
            break;
        }
    }
    SDL_free(displays);
    return idx;
}

int windisplay_target(void) {
    if (g_settings.display <= 0 && !g_settings.display_name[0]) return 0;
    SDL_DisplayID target = target_display_id();
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    if (!displays) return 0;
    int idx = 0;
    for (int i = 0; i < count; i++) {
        if (displays[i] == target) {
            idx = i + 1;
            break;
        }
    }
    SDL_free(displays);
    return idx;
}

void windisplay_set(int n) {
    if (n <= 0) {
        g_settings.display = 0;
        g_settings.display_name[0] = '\0';
        return;
    }
    WinDisplay list[WINDISPLAY_MAX];
    int count = windisplay_list(list);
    if (n <= count) {
        g_settings.display = n;
        snprintf(g_settings.display_name, sizeof(g_settings.display_name), "%s", list[n - 1].name);
    }
}

void windisplay_name(const WinDisplay *d, int n, const char *primary, char *buf, int len) {
    if (!d || !buf || len <= 0) return;
    if (d->primary && primary && primary[0]) {
        snprintf(buf, (size_t)len, "%d: %s  (%d x %d, %s)", n, d->name, d->w, d->h, primary);
    } else {
        snprintf(buf, (size_t)len, "%d: %s  (%d x %d)", n, d->name, d->w, d->h);
    }
}

void winsize_refresh(void *sdl_window) {
    SDL_Window *win = (SDL_Window *)sdl_window;
    if (win) {
        SDL_DisplayID id = SDL_GetDisplayForWindow(win);
        if (id) g_current_display = id;
    } else if (!g_current_display) {
        g_current_display = SDL_GetPrimaryDisplay();
    }
}

void winsize_apply(void *sdl_window) {
    SDL_Window *win = (SDL_Window *)sdl_window;
    if (!win) return;

    SDL_DisplayID target = target_display_id();
    SDL_Rect bounds = {0, 0, 1920, 1080};
    if (target) SDL_GetDisplayBounds(target, &bounds);

    if (g_config_mode) {
        int w = 960, h = 640, min_w = 640, min_h = 480;
        winsize_config_size((unsigned)target, &w, &h, &min_w, &min_h);
        SDL_SetWindowFullscreen(win, false);
        SDL_SetWindowSize(win, w, h);
        SDL_SetWindowPosition(win, bounds.x + (bounds.w - w) / 2, bounds.y + (bounds.h - h) / 2);
        SDL_SyncWindow(win);
        g_current_display = SDL_GetDisplayForWindow(win);
        return;
    }

    if (g_settings.fullscreen) {
        WinSize eff = winsize_effective(true);
        bool want_exclusive = (g_settings.fullscreen_mode == FSMODE_EXCLUSIVE) ||
                              (g_settings.fullscreen_mode == FSMODE_AUTO &&
                               (eff.w != bounds.w || eff.h != bounds.h));

        const SDL_DisplayMode *mode = want_exclusive ? find_exclusive_mode(target, eff.w, eff.h) : NULL;
        SDL_SetWindowPosition(win, bounds.x, bounds.y);
        SDL_SetWindowFullscreenMode(win, mode); /* NULL = borderless desktop fullscreen */
        SDL_SetWindowFullscreen(win, true);
    } else {
        WinSize eff = winsize_effective(false);
        SDL_SetWindowFullscreen(win, false);
        SDL_SetWindowSize(win, eff.w, eff.h);
        SDL_SetWindowPosition(win, bounds.x + (bounds.w - eff.w) / 2, bounds.y + (bounds.h - eff.h) / 2);
    }

    SDL_SyncWindow(win);
    g_current_display = SDL_GetDisplayForWindow(win);
}

void winsize_config_mode(bool on) {
    g_config_mode = on;
}

bool winsize_config_active(void) {
    return g_config_mode;
}

void winsize_config_size(unsigned display, int *w, int *h, int *min_w, int *min_h) {
    (void)display;
    if (w) *w = 960;
    if (h) *h = 640;
    if (min_w) *min_w = 640;
    if (min_h) *min_h = 480;
}
