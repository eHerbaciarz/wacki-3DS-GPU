/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła
 *
 * tests/test_fill_layout.c — the "stretch" picture of the plain edition
 * (src/util/fill_layout.c): 16:9 scene above a panel sized as in 4:3.
 */

#include "test.h"
#include "wacki.h"
#include "wacki/api.h"

#include <string.h>

extern char    g_aspect_mode[16];
extern int     g_cutscene_playing;

#define ASSERT_NEARF(a, b) \
    ASSERT_TRUE((a) > (float)(b) - 0.01f && (a) < (float)(b) + 0.01f)

static void frame(const char *mode, int hud)
{
    strcpy(g_aspect_mode, mode);
    if (hud) FillLayoutMarkGameplay();
    FillLayoutFrame();
}

static void reset(void)
{
    g_cutscene_playing = 0;
    g_mouse_x = g_mouse_y = 0;
    frame("stretch", 0);
    frame("stretch", 0);
}

TEST(fill_switch_geometry)
{
    FillRects r;
    reset();
    frame("stretch", 1);
    ASSERT_TRUE(FillLayoutGet(1280, 720, &r));
    ASSERT_NEARF(r.p_w, 960); ASSERT_NEARF(r.p_h, 120);  /* panel as in 4:3 */
    ASSERT_NEARF(r.p_x, 160); ASSERT_NEARF(r.p_y, 600);
    ASSERT_NEARF(r.s_x, 0);   ASSERT_NEARF(r.s_y, 0);    /* scene full width */
    ASSERT_NEARF(r.s_w, 1280); ASSERT_NEARF(r.s_h, 600);
    ASSERT_NEARF(r.src_y, FILL_CROP_TOP);
    ASSERT_NEARF(r.src_y + r.src_h, 400);                /* down to the panel */
    reset();
}

TEST(fill_no_gap_or_overlap_on_real_screens)
{
    static const int scr[][2] = { {1280,720}, {1920,1080}, {960,544},
                                  {400,240}, {800,240}, {1280,800}, {3440,1440} };
    reset();
    for (size_t i = 0; i < sizeof scr / sizeof scr[0]; ++i) {
        FillRects r;
        int w = scr[i][0], h = scr[i][1];
        frame("stretch", 1);
        ASSERT_TRUE(FillLayoutGet(w, h, &r));
        ASSERT_NEARF(r.s_y + r.s_h, r.p_y);
        ASSERT_NEARF(r.p_y + r.p_h, h);
        ASSERT_NEARF(r.p_x * 2 + r.p_w, w);
        ASSERT_TRUE(r.p_x >= 0.0f);
    }
    reset();
}

TEST(fill_off_in_4_3_menus_films_and_narrow_screens)
{
    FillRects r;
    reset();
    frame("4:3", 1);
    ASSERT_FALSE(FillLayoutGet(1280, 720, &r));
    frame("stretch", 0);                     /* menu: no panel painted */
    ASSERT_FALSE(FillLayoutGet(1280, 720, &r));
    g_cutscene_playing = 1;
    frame("stretch", 1);
    ASSERT_FALSE(FillLayoutGet(1280, 720, &r));
    g_cutscene_playing = 0;
    frame("stretch", 1);
    ASSERT_FALSE(FillLayoutGet(640, 480, &r));
    ASSERT_FALSE(FillLayoutGet(0, 0, &r));
    int gx = -5, gy = -5;                    /* outputs untouched when off */
    ASSERT_FALSE(FillLayoutScreenToGame(640, 480, 10, 10, &gx, &gy));
    ASSERT_EQ(gx, -5); ASSERT_EQ(gy, -5);
    reset();
}

TEST(fill_keep_holds_layout_through_a_fade)
{
    FillRects r;
    reset();
    FillLayoutKeep();                        /* nothing to keep yet */
    FillLayoutFrame();
    ASSERT_FALSE(FillLayoutGet(1280, 720, &r));
    frame("stretch", 1);
    FillLayoutKeep();
    FillLayoutFrame();                       /* HUD not painted this time */
    ASSERT_TRUE(FillLayoutGet(1280, 720, &r));
    FillLayoutFrame();
    ASSERT_FALSE(FillLayoutGet(1280, 720, &r));
    reset();
}

TEST(fill_pointer_maps_to_what_is_drawn)
{
    int gx, gy;
    reset();
    frame("stretch", 1);
    ASSERT_TRUE(FillLayoutScreenToGame(1280, 720, 640, 300, &gx, &gy));
    ASSERT_EQ(gx, 320); ASSERT_EQ(gy, 220);  /* middle of rows 40..399 */
    FillLayoutScreenToGame(1280, 720, 0, 0, &gx, &gy);
    ASSERT_EQ(gx, 0); ASSERT_EQ(gy, FILL_CROP_TOP);
    FillLayoutScreenToGame(1280, 720, 1279, 599, &gx, &gy);
    ASSERT_EQ(gx, 639); ASSERT_EQ(gy, 399);  /* last scene row, not panel */
    FillLayoutScreenToGame(1280, 720, 640, 600, &gx, &gy);
    ASSERT_EQ(gx, 320); ASSERT_EQ(gy, 400);  /* first panel row */
    FillLayoutScreenToGame(1280, 720, 660, 660, &gx, &gy);
    ASSERT_EQ(gx, 333); ASSERT_EQ(gy, 440);
    FillLayoutScreenToGame(1280, 720, 5, 719, &gx, &gy);
    ASSERT_EQ(gx, 0); ASSERT_EQ(gy, 479);    /* black beside the panel */
    FillLayoutScreenToGame(1280, 720, -50, -50, &gx, &gy);
    ASSERT_EQ(gx, 0); ASSERT_EQ(gy, FILL_CROP_TOP);
    FillLayoutScreenToGame(1280, 720, 5000, 5000, &gx, &gy);
    ASSERT_EQ(gx, 639); ASSERT_EQ(gy, 479);
    reset();
}

TEST(fill_cursor_kept_out_of_cut_rows_only_when_drawn)
{
    FillRects r;
    reset();
    g_mouse_y = 10;
    frame("stretch", 1);                     /* no backend drew it yet */
    frame("stretch", 1);
    ASSERT_EQ(g_mouse_y, 10);
    ASSERT_EQ(FillLayoutMinY(), 0);
    ASSERT_TRUE(FillLayoutGet(1280, 720, &r));
    frame("stretch", 1);
    ASSERT_EQ(g_mouse_y, FILL_CROP_TOP);
    ASSERT_EQ(FillLayoutMinY(), FILL_CROP_TOP);
    frame("4:3", 1);
    ASSERT_EQ(FillLayoutMinY(), 0);
    reset();
}

SUITE(fill_layout)
{
    RUN_TEST(fill_switch_geometry);
    RUN_TEST(fill_no_gap_or_overlap_on_real_screens);
    RUN_TEST(fill_off_in_4_3_menus_films_and_narrow_screens);
    RUN_TEST(fill_keep_holds_layout_through_a_fade);
    RUN_TEST(fill_pointer_maps_to_what_is_drawn);
    RUN_TEST(fill_cursor_kept_out_of_cut_rows_only_when_drawn);
}
