/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła
 *
 * tests/test_menu_loop.c — RunMenuScene leaving conditions (src/menu/
 * menu_loop.c), mainly issue #18: F12 pressed again while the pause question
 * is open must close it, not queue a second one.
 *
 * The menu runs without a background or button atlas; input is fed from its
 * own on_click callback, frame by frame.
 */

#include "test.h"
#include "wacki.h"
#include "test_engine_stubs.h"

#include <string.h>

#define RC_BACK 4                            /* Esc / "Olej" */
#define RC_QUIT 99                           /* window closed */
#define ESC     0x1B

extern int     RunMenuScene(int transition_mode, SceneDef *scene);
extern uint8_t g_pause_menu_open, g_pause_menu_request, g_menu_free_click;
extern uint16_t g_stub_pending_key;

static int s_frames, s_inits, s_act_frame, s_free_clicks;
static enum { ACT_NONE, ACT_F12, ACT_ESC, ACT_CLICK, ACT_CB_RC } s_act;

static int on_click(int trigger)
{
    if (trigger == 0) { ++s_inits; return 0; }
    ++s_frames;
    s_free_clicks += g_menu_free_click;
    if (s_frames == s_act_frame) {
        if (s_act == ACT_F12)   g_pause_menu_request = 1;
        if (s_act == ACT_ESC)   g_stub_pending_key = ESC;
        if (s_act == ACT_CLICK) g_lmb_clicked = 1;
        if (s_act == ACT_CB_RC) return 3;
    }
    if (s_frames >= 10) g_stub_should_quit = 1;   /* never hang the runner */
    return 0;
}

static int run(int act, int frame, int pause_open, uint32_t flags)
{
    SceneDef sc;
    memset(&sc, 0, sizeof sc);
    sc.on_click = on_click;
    sc.flags = flags;
    vm_stubs_reset();
    g_lmb_clicked = 0;
    s_frames = s_inits = s_free_clicks = 0;
    s_act = act; s_act_frame = frame;
    g_pause_menu_request = 0;
    g_pause_menu_open = (uint8_t)pause_open;
    int rc = RunMenuScene(1, &sc);
    g_pause_menu_open = 0;
    g_stub_should_quit = 0;
    g_stub_pending_key = 0;
    return rc;
}

TEST(issue18_second_f12_closes_pause_question)
{
    ASSERT_EQ(run(ACT_F12, 3, 1, 0), RC_BACK);
    ASSERT_EQ(s_frames, 3);                  /* at once */
    ASSERT_EQ(g_pause_menu_request, 0);      /* nothing left to reopen it */
}

TEST(issue18_f12_in_other_menus_is_dropped)
{
    ASSERT_EQ(run(ACT_F12, 3, 0, 0), RC_QUIT);   /* menu stays till shutdown */
    ASSERT_EQ(s_frames, 10);
    ASSERT_EQ(g_pause_menu_request, 0);
}

TEST(menu_esc_leaves_unless_disabled)
{
    ASSERT_EQ(run(ACT_ESC, 2, 0, 0), RC_BACK);
    ASSERT_EQ(s_frames, 2);
    ASSERT_EQ(run(ACT_ESC, 2, 0, SCENE_FLAG_DISABLE_ESC), RC_QUIT);
}

TEST(menu_callback_result_ends_the_menu)
{
    ASSERT_EQ(run(ACT_CB_RC, 4, 0, 0), 3);
    ASSERT_EQ(s_inits, 1);                   /* INIT once, before the frames */
}

TEST(menu_click_beside_buttons_reaches_port_icons_once)
{
    run(ACT_CLICK, 2, 0, 0);
    ASSERT_EQ(s_free_clicks, 1);
}

SUITE(menu_loop)
{
    RUN_TEST(issue18_second_f12_closes_pause_question);
    RUN_TEST(issue18_f12_in_other_menus_is_dropped);
    RUN_TEST(menu_esc_leaves_unless_disabled);
    RUN_TEST(menu_callback_result_ends_the_menu);
    RUN_TEST(menu_click_beside_buttons_reaches_port_icons_once);
}
