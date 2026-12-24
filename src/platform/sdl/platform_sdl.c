/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła
 *
 * src/platform/sdl/platform_sdl.c — portable platform layer (SDL2).
 *
 * Touch modes (g_touch_mode):
 *   "absolute" — punkt na ekranie = kursor; tap = LMB (Vita: touch_vita.c)
 *   "relative" — gładzik: delta ruchu = kursor, bez klików z palca
 *   "off"      — touch wyłączony
 *
 * WACKI_VITA: wszystkie SDL_FINGER* → vita_touch_handle()
 * WACKI_SWITCH: skalowanie myszy w trybie stretch
 */

#include "wacki.h"
#include "wacki/log.h"
#include "wacki/platform/video.h"
#include "wacki/platform/input.h"
#include "wacki/platform/system.h"
#include "sdl_internal.h"            /* platform_pad_* (gamepad_sdl.c) */
#include "virtual_cursor.h"
#ifdef __ANDROID__
#include "wacki/platform/android_touch.h"
#endif

#include <SDL.h>
#include <stdint.h>
#include <string.h>

#define TYPED_QUEUE_SZ            32
#define ASCII_BACKSPACE           0x08
#define ASCII_ENTER               0x0D
#define UTF8_MULTIBYTE_MARK       0x80

static int     s_w = 0, s_h = 0;
static int     s_quit = 0;
static uint8_t s_typed_q[TYPED_QUEUE_SZ];
static int     s_typed_head = 0, s_typed_tail = 0;

/* Virtual cursor: d-pad / arrow keys / stick and the mouse move one cursor
 * (virtual_cursor.c has the arithmetic and the hand-over rule). */
static VirtualCursor s_vcur;
static int           s_vcur_initialized = 0;

extern char g_touch_mode[16];

#ifdef WACKI_VITA
/* Implemented in src/platform/vita/touch_vita.c */
void vita_touch_handle(const SDL_Event *ev);
#endif

/* ---- typed-char ring -------------------------------------------------- */

void PlatformPushTypedChar(uint8_t c)
{
    int next = (s_typed_head + 1) % TYPED_QUEUE_SZ;
    if (next == s_typed_tail) return;
    s_typed_q[s_typed_head] = c;
    s_typed_head = next;
}

uint8_t PlatformPollTypedChar(void)
{
    if (s_typed_head == s_typed_tail) return 0;
    {
        uint8_t c = s_typed_q[s_typed_tail];
        s_typed_tail = (s_typed_tail + 1) % TYPED_QUEUE_SZ;
        return c;
    }
}

static int s_typing = 0;           /* a save name is being typed */

void PlatformSetTextInput(int on)
{
    s_typing = on ? 1 : 0;
    if (g_headless) return;
    if (on) SDL_StartTextInput(); else SDL_StopTextInput();
    s_typed_head = s_typed_tail = 0;
}

/* ---- init / shutdown -------------------------------------------------- */

#ifndef __ANDROID__
/* src/platform/sdl/autoplay.c — only linked into desktop builds */
void AutoplayTick(void) __attribute__((weak));

/* Last OS pointer position in window pixels, and the game position it stood
 * for. s_ptr_valid: the cursor is still where the pointer put it. */
static int s_ptr_valid = 0, s_ptr_wx, s_ptr_wy, s_ptr_gx, s_ptr_gy;
static int s_warp_due  = 0;      /* the mouse took over from keys / pad */
#endif

#ifndef __ANDROID__
/* util/wide_layout.c moved the cursor (panel pop-up): move the OS mouse
 * pointer with it, so the next mouse motion doesn't jump back. */
static void warp_pointer(int gx, int gy)
{
    int wx, wy;
    if (g_headless || !platform_video_game_to_window(gx, gy, &wx, &wy)) return;
    SDL_Window *w = SDL_GetMouseFocus();
    if (!w) return;
    SDL_WarpMouseInWindow(w, wx, wy);
    s_ptr_wx = wx; s_ptr_wy = wy; s_ptr_gx = gx; s_ptr_gy = gy;
    s_ptr_valid = 1;
    vcur_warped(&s_vcur, gx, gy);
}

/* The mouse took over from the keys / pad: move the hidden OS pointer to the
 * cursor, so that from now on both are at the same place. Once per hand-over
 * and not on every key step, because the trip through window pixels rounds and
 * would eat 1 px steps. Where the system refuses the warp (some Wayland
 * compositors) the cursor jumps to the pointer, as it always did. */
static void warp_os_pointer(void)
{
    if (!s_warp_due) return;
    s_warp_due = 0;
    warp_pointer(g_mouse_x, g_mouse_y);
    vcur_warped(&s_vcur, g_mouse_x, g_mouse_y);
}
#endif

int PlatformInit(int w, int h, const char *title)
{
    /* Android starts the game again in the same process, where statics keep
     * their values: a quit latched by the previous run would end this one
     * before its first frame. */
    s_quit = 0;

#ifndef __ANDROID__
    g_pointer_warp_hook = warp_pointer;
#endif
#ifdef SDL_HINT_APP_NAME
    SDL_SetHint(SDL_HINT_APP_NAME, "Wacki");
#endif

#if defined(__ANDROID__) || defined(WACKI_VITA)
    /* Własna obsługa touch — SDL nie generuje sztucznych eventów myszy. */
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#else
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS,
                g_touch_mode[0] == 'a' ? "1" : "0");
#endif

    if (SDL_Init(plat_video_sdl_init_flags()) != 0) {
        LOG_INFO("log", "SDL_Init: %s", SDL_GetError());
        return 0;
    }
    s_w = w;
    s_h = h;

    plat_restore_system_volume();
    if (!g_headless) platform_pad_open();

    if (g_headless) {
        LOG_INFO("platform", "SDL ready (headless): %dx%d", w, h);
        return 1;
    }
    return plat_video_init(w, h, title);
}

void PlatformShutdown(void)
{
    plat_video_shutdown();
    SDL_Quit();
}

void PlatformPresent(const uint8_t *shadow, const uint8_t *pal, int w, int h)
{
    if (g_headless) return;
    plat_video_present(shadow, pal, w, h);
}

/* ---- event handlers --------------------------------------------------- */

#ifdef __APPLE__
void PlatformMenuQuickSave(void)  { g_quicksave_request  = 1; }
void PlatformMenuQuickLoad(void)  { g_quickload_request  = 1; }
void PlatformMenuPause(void)      { g_pause_menu_request = 1; }
void PlatformMenuToggleFull(void) { plat_video_toggle_fullscreen(); }
void PlatformMenuScreenshot(void)
{
    extern void ScreenshotToBmpAutoIncrement(void);
    ScreenshotToBmpAutoIncrement();
}
#endif

static void handle_keydown(const SDL_Event *ev)
{
    SDL_Keycode sym = ev->key.keysym.sym;

    /* Auto-repeat is for text editing only. Everything else here is a
     * one-shot command: a held F12 would reopen the quit window as soon as
     * it closes, a held F2 would flicker the subtitles, and a held ESC would
     * close that window and then — on the next repeat — drop the game to the
     * title without confirmation. */
    if (ev->key.repeat) {
        if (sym == SDLK_BACKSPACE) PlatformPushTypedChar(ASCII_BACKSPACE);
        return;
    }

    /* Only real character keys in the low byte: SDL's other keys carry
     * SDLK_SCANCODE_MASK, and cut to 8 bits they look like letters (LEFT =
     * 'P', which the debug-screenshot handler would take for its key). */
    g_key_state = (sym & SDLK_SCANCODE_MASK) ? 0 : (uint16_t)(sym & 0xFF);

    if (sym == SDLK_F5)  g_quicksave_request  = 1;
    if (sym == SDLK_F9)  g_quickload_request  = 1;
    /* F10: play statistics on screen (was F3, log only). */
    /* F10: statistics on screen + diagnostic log to wacki.log;
     * Shift+F10: diagnostics on/off (src/log.c). */
    if (sym == SDLK_F10) {
        if (SDL_GetModState() & KMOD_SHIFT) DiagToggle();
        else g_stats_dump_request = 1;
    }
    if (sym == SDLK_F12 || sym == SDLK_AC_BACK) g_pause_menu_request = 1;
    if (sym == SDLK_F11) plat_video_toggle_fullscreen();
#ifndef WACKI_PS2
    /* F7: aspect panorama (cropped) -> panorama (bars) -> 4:3. */
    if (sym == SDLK_F7)  platform_video_toggle_aspect_mode();
    if (sym == SDLK_F3)  plat_video_toggle_smoothing();
    if (sym == SDLK_F8)  platform_touch_cycle_mode();
    /* Filters / subtitles (each shows its state at the top of the
     * screen and is saved): F1 colours, F2 subtitles, F4 captions for
     * the deaf (speaker names + sound descriptions). */
    if (sym == SDLK_F1)  ColorFilterCycle();
    if (sym == SDLK_F2)  OptionsToggleSubtitles();
    if (sym == SDLK_F4)  OptionsToggleSdh();
    if (sym == SDLK_F6)  plat_video_cycle_pixel_filter();   /* Scale2x/2xSaI/xBR */
    /* H: hints (off by default — the bulb in Options), not while typing */
    if (sym == SDLK_h && !s_typing) HintsRequest();
#endif
    if (sym == SDLK_TAB) g_swap_actor_request = 1;   /* switch character */
    if (sym == SDLK_BACKSPACE) PlatformPushTypedChar(ASCII_BACKSPACE);
    if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) PlatformPushTypedChar(ASCII_ENTER);
    plat_handle_platform_key((int)sym);
}

static void handle_textinput(const SDL_Event *ev)
{
    const char *p;
    for (p = ev->text.text; *p; ++p) {
        uint8_t c = (uint8_t)*p;
        if (c >= UTF8_MULTIBYTE_MARK) continue;
        PlatformPushTypedChar(c);
    }
}


static void handle_mouse_motion(const SDL_Event *ev)
{
#ifdef __ANDROID__
    if (ev->motion.which == SDL_TOUCH_MOUSEID && wacki_overlay_owns_touch())
        return;
    g_mouse_x = (int16_t)ev->motion.x;
    g_mouse_y = (int16_t)ev->motion.y;
#else
    {
        int gx = ev->motion.x, gy = ev->motion.y;
        platform_video_window_to_game(ev->motion.x, ev->motion.y, &gx, &gy);
        if (ev->motion.which == SDL_TOUCH_MOUSEID) {  /* a finger is where it is */
            g_mouse_x = (int16_t)gx;
            g_mouse_y = (int16_t)gy;
            vcur_warped(&s_vcur, gx, gy);
        } else {
            /* The panorama may have moved under a still pointer since its
             * last report; the distance is measured in today's layout. */
            if (s_vcur.led && s_vcur.seen) {
                int ox = s_vcur.os_x, oy = s_vcur.os_y;
                platform_video_window_to_game(s_ptr_wx, s_ptr_wy, &ox, &oy);
                s_vcur.os_x = ox;
                s_vcur.os_y = oy;
            }
            if (vcur_mouse(&s_vcur, gx, gy, s_w, s_h, &g_mouse_x, &g_mouse_y))
                s_warp_due = 1;
        }
        s_ptr_wx = ev->motion.x; s_ptr_wy = ev->motion.y;
        s_ptr_gx = gx;           s_ptr_gy = gy;
        s_ptr_valid = !s_warp_due;
    }
#endif
}

#ifndef __ANDROID__
/* The panorama's layout (util/wide_layout.c) moves while the inventory
 * panel slides in or out; a mouse that stands still must then point at
 * the new game position, so the last mouse position is mapped again each
 * frame. Only while nothing else (pad cursor, touch, game warp) has moved
 * the cursor since. */
static void remap_still_mouse(void)
{
    if (!s_ptr_valid) return;
    if (g_mouse_x != s_ptr_gx || g_mouse_y != s_ptr_gy) { s_ptr_valid = 0; return; }
    int gx = s_ptr_gx, gy = s_ptr_gy;
    platform_video_window_to_game(s_ptr_wx, s_ptr_wy, &gx, &gy);
    g_mouse_x = (int16_t)gx; g_mouse_y = (int16_t)gy;
    s_ptr_gx = gx;           s_ptr_gy = gy;
    vcur_warped(&s_vcur, gx, gy);
}
#endif

static void handle_mouse_button_down(const SDL_Event *ev)
{
#ifdef __ANDROID__
    if (ev->button.which == SDL_TOUCH_MOUSEID && wacki_overlay_owns_touch())
        return;
#endif
    if (ev->button.button == SDL_BUTTON_LEFT)  g_lmb_clicked = 1;
    if (ev->button.button == SDL_BUTTON_RIGHT) g_rmb_clicked = 1;
    if (ev->button.button == SDL_BUTTON_MIDDLE) g_swap_actor_request = 1;
}

/* ---- touch (Switch / desktop; Vita → touch_vita.c) -------------------- */
#if !defined(__ANDROID__) && !defined(WACKI_VITA)
static int          s_touch_fingers = 0, s_touch_peak = 0;
static int          s_touch_rel_active = 0;
static SDL_FingerID s_touch_rel_id = 0;
static float        s_touch_rel_last_x = 0, s_touch_rel_last_y = 0;

static void handle_finger_down(void)
{
    if (s_touch_fingers == 0) s_touch_peak = 0;
    if (++s_touch_fingers > s_touch_peak) s_touch_peak = s_touch_fingers;
    if (s_touch_fingers == 2) g_lmb_clicked = 0;
}

static void handle_finger_up(void)
{
    if (s_touch_fingers > 0) --s_touch_fingers;
    if (s_touch_fingers != 0) return;
    if (s_touch_peak >= 2) {
        g_rmb_clicked = 1;
        g_lmb_clicked = 0;
    }
    s_touch_peak = 0;
}

static void handle_finger_relative(const SDL_Event *ev)
{
    float nx = ev->tfinger.x, ny = ev->tfinger.y;
    SDL_FingerID fid = ev->tfinger.fingerId;
    if (ev->type == SDL_FINGERDOWN || !s_touch_rel_active || fid != s_touch_rel_id) {
        s_touch_rel_active = (ev->type != SDL_FINGERUP);
        s_touch_rel_id     = fid;
        s_touch_rel_last_x = nx;
        s_touch_rel_last_y = ny;
        return;
    }
    if (ev->type == SDL_FINGERUP) {
        s_touch_rel_active = 0;
        return;
    }
    {
        float dxn = nx - s_touch_rel_last_x, dyn = ny - s_touch_rel_last_y;
        s_touch_rel_last_x = nx;
        s_touch_rel_last_y = ny;
        vcur_step(&s_vcur, 0, 0, dxn * (float)s_w, dyn * (float)s_h,
                  s_w, s_h, &g_mouse_x, &g_mouse_y);
        s_vcur_initialized = 1;
    }
}
#endif /* !ANDROID && !VITA */

/* ---- virtual cursor (d-pad / analog) ---------------------------------- *
 *
 * Polled once per PlatformPumpEvents pass, from SDL's keyboard snapshot (not
 * events: the cursor glides while the d-pad stays pressed). */

static void poll_virtual_cursor(void)
{
    if (!s_vcur_initialized) {
        /* On handhelds there's no real mouse-motion event to set
         * g_mouse_x/y, so without this the drawn cursor sits at (0,0)
         * until the first d-pad press. */
        if (!g_mouse_x) g_mouse_x = (int16_t)(s_w / 2);
        if (!g_mouse_y) g_mouse_y = (int16_t)(s_h / 2);
        s_vcur_initialized = 1;
    }

    const uint8_t *ks = SDL_GetKeyboardState(NULL);
    int   dx = (int)ks[SDL_SCANCODE_RIGHT] - (int)ks[SDL_SCANCODE_LEFT];
    int   dy = (int)ks[SDL_SCANCODE_DOWN]  - (int)ks[SDL_SCANCODE_UP];
    float ax = 0.f, ay = 0.f;
    platform_pad_read_motion(&dx, &dy, &ax, &ay);
    vcur_step(&s_vcur, dx, dy, ax, ay, s_w, s_h, &g_mouse_x, &g_mouse_y);
}

/* ---- event pump ------------------------------------------------------- */

void PlatformPumpEvents(void)
{
    SDL_Event ev;

    if (!g_headless) SDL_ShowCursor(SDL_DISABLE);

    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_QUIT:
            s_quit = 1;
            break;

        case SDL_WINDOWEVENT:
            if (ev.window.event == SDL_WINDOWEVENT_CLOSE)
                s_quit = 1;
            else if (ev.window.event == SDL_WINDOWEVENT_RESIZED &&
                     !g_fullscreen && s_w > 0) {
                int sc = (ev.window.data1 + s_w / 2) / s_w;
                if (sc < 1) sc = 1;
                if (sc > 8) sc = 8;
                if (sc != g_scale_factor) {
                    g_scale_factor = sc;
                    ConfigSave(CFG_SCALE);
                }
            }
            break;

        case SDL_KEYDOWN:
            handle_keydown(&ev);
            break;
        case SDL_KEYUP:
            g_key_state &= 0xFF00;
            break;
        case SDL_TEXTINPUT:
            handle_textinput(&ev);
            break;
        case SDL_MOUSEMOTION:
            handle_mouse_motion(&ev);
            break;
        case SDL_MOUSEBUTTONDOWN:
            handle_mouse_button_down(&ev);
            break;
        case SDL_MOUSEWHEEL:              /* modern controls: switch character */
            if (g_modern_controls && ev.wheel.y != 0) g_swap_actor_request = 1;
            break;

        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
        case SDL_FINGERUP:
#ifdef __ANDROID__
            if (ev.type == SDL_FINGERDOWN)
                wacki_overlay_finger_down(ev.tfinger.fingerId,
                                          ev.tfinger.x, ev.tfinger.y);
            else if (ev.type == SDL_FINGERMOTION)
                wacki_overlay_finger_motion(ev.tfinger.fingerId,
                                             ev.tfinger.x, ev.tfinger.y);
            else
                wacki_overlay_finger_up(ev.tfinger.fingerId,
                                         ev.tfinger.x, ev.tfinger.y);
#elif defined(WACKI_VITA)
            /* off / absolute / relative — wszystko w touch_vita.c */
            vita_touch_handle(&ev);
#else
            if (g_touch_mode[0] == 'a') {
                if (ev.type == SDL_FINGERDOWN) handle_finger_down();
                else if (ev.type == SDL_FINGERUP) handle_finger_up();
            } else if (g_touch_mode[0] == 'r') {
                handle_finger_relative(&ev);
            }
            /* 'o' = off → ignoruj */
#endif
            break;

        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:      /* Switch: MINUS acts on release */
        case SDL_CONTROLLERDEVICEADDED:
        case SDL_CONTROLLERDEVICEREMOVED:
            platform_pad_handle_event(&ev);
            break;

        default:
            break;
        }
    }

    /* After draining the events, so a mouse motion of this frame doesn't get
     * clobbered by the d-pad snapshot. */
#ifndef __ANDROID__
    if (!g_headless) warp_os_pointer();
#endif
    if (!g_headless) poll_virtual_cursor();
#ifndef __ANDROID__
    remap_still_mouse();
    if (AutoplayTick) AutoplayTick();      /* WACKI_AUTOPLAY (desktop) */
#endif
#ifdef __ANDROID__
    if (!g_headless) wacki_overlay_tick();
#endif
}

int PlatformShouldQuit(void)
{
    return s_quit;
}

/* ---- touch mode cycle ------------------------------------------------- */

void platform_touch_cycle_mode(void)
{
    if (strncmp(g_touch_mode, "absolute", 8) == 0)
        strncpy(g_touch_mode, "relative", 15);
    else if (strncmp(g_touch_mode, "relative", 8) == 0)
        strncpy(g_touch_mode, "off", 15);
    else
        strncpy(g_touch_mode, "absolute", 15);
    g_touch_mode[15] = '\0';

#if !defined(__ANDROID__) && !defined(WACKI_VITA)
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS,
                g_touch_mode[0] == 'a' ? "1" : "0");
#endif

    LOG_INFO("platform", "touch_mode=%s", g_touch_mode);
    ConfigSave(0);
}

/* ---- message box ------------------------------------------------------ */

void PlatformShowMessageBox(const char *title, const char *body)
{
    if (g_headless) {
        LOG_TRACE("msgbox", "%s: %s", title, body);
        return;
    }
    plat_video_message_box(title, body);
}
