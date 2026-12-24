/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła
 *
 * tests/test_scene_input_plus.c — click routing (src/scene/scene_input.c) and the
 * two halves of the issue #14 fix (the girl in the sandbox laughing forever):
 *   - an actor busy with a scripted action ignores scene clicks;
 *   - attach-prop drops the waypoint legs of the walk it interrupted.
 */

#include "test.h"
#include "wacki.h"
#include "entity_offsets.h"
#include "test_engine_stubs.h"

#include <string.h>

#define EBEK 0
#define FJEJ 1
#define BUSY 0x8000u
#define NEUTRAL 0x26

extern void HandleSceneInput(void);
extern int  BindActorWalker(int actor_idx, int target_x, int target_y);
extern void ActorWaypointsSceneInit(int actor_idx);
extern void ActorWaypointsCancel(int actor_idx);
extern void PerActorWaypointAdvanceTick(void);
extern void ScriptCallAttachProp(uint16_t actor, uint16_t prop, int keep);

extern const DemoScene *g_current_scene;
extern const char *g_actor_walk_anim[2][6];
extern int16_t  g_persp_profile[];
extern int      g_persp_band_count;
extern uint16_t g_stub_dispatch_obj[], g_stub_dispatch_verb[];
extern int      g_stub_dispatch_count;
extern void     menu_set_player(void (*player)(int frame));  /* test_menu.c */
extern uint16_t g_key_state;

static const DemoScene s_scene = { .name = "test" };
static uint8_t s_actor[2][256];
static uint8_t s_hot[256], s_hot_click[256];

/* Walk script: a filler op, op 0x15 WALK_TO x y, end. The filler is needed
 * because index 0 means "not found" to the binder. */
static uint16_t s_walk[2][6];

static int16_t target_x(int a) { return EOFF((Entity *)s_actor[a], ENT_OFF_WALKER_TGT_X, int16_t); }
static int16_t target_y(int a) { return EOFF((Entity *)s_actor[a], ENT_OFF_WALKER_TGT_Y, int16_t); }

/* The line tracer truncates 16.16 steps, so a diagonal walk may end one
 * pixel short of the click. */
#define ASSERT_NEAR(a, b) ASSERT_TRUE((a) >= (b) - 1 && (a) <= (b) + 1)

static void setup(void)
{
    vm_stubs_reset();
    memset(g_script_vars, 0, sizeof(uint32_t) * 0x200);
    memset(s_actor, 0, sizeof s_actor);
    for (int a = 0; a < 2; ++a) {
        s_walk[a][0] = 0x0101;
        s_walk[a][1] = 0x0315; s_walk[a][2] = s_walk[a][3] = s_walk[a][4] = 0;
        s_walk[a][5] = 0x0121;
        for (int d = 0; d < 6; ++d) g_actor_walk_anim[a][d] = (const char *)s_walk[a];
        g_actor[a] = (Entity *)s_actor[a];
        EOFF(g_actor[a], ENT_OFF_ANCHOR_X, int16_t) = 100;
        EOFF(g_actor[a], ENT_OFF_ANCHOR_Y, int16_t) = 200;
    }
    g_persp_band_count = 0;
    ActorWaypointsSceneInit(EBEK);
    ActorWaypointsSceneInit(FJEJ);

    g_current_scene = &s_scene;
    g_active_actor = EBEK;
    g_held_item = NEUTRAL;
    g_komnata_flags = 0;                     /* no panel verbs */
    g_lmb_clicked = g_rmb_clicked = g_swap_actor_request = 0;
    g_modern_controls = 0;
    WideLayoutSetScreen(640, 480);
    WideLayoutFrame();                       /* no panorama, no pop-up */
}

static void teardown(void)
{
    vm_stubs_reset();
    g_current_scene = NULL;
    g_actor[0] = g_actor[1] = NULL;
    memset(g_actor_walk_anim, 0, sizeof(const char *) * 12);
    memset(g_script_vars, 0, sizeof(uint32_t) * 0x200);
    g_persp_band_count = 0;
    g_active_actor = 0;
    g_held_item = NEUTRAL;
    g_mouse_x = g_mouse_y = 0;
}

/* EntityListClearAll renumbers interned pointers while actors are alive, so
 * the list is cleared first and the fixture interned after it. */
extern Entity *g_click_list_head;
extern void EntityListClearAll(void);
extern void LinkEntityToList(Entity **head, Entity *e, int position);

/* A bbox-only hotspot 40x40 at (300,200) answering with `verb`. */
static void put_hotspot(uint16_t verb)
{
    EntityListClearAll();
    memset(s_hot, 0, sizeof s_hot);
    memset(s_hot_click, 0, sizeof s_hot_click);
    *(int16_t  *)(s_hot + 0x0A) = 300;
    *(int16_t  *)(s_hot + 0x0C) = 200;
    *(uint16_t *)(s_hot + 0x0E) = 40;
    *(uint16_t *)(s_hot + 0x10) = 40;
    *(uint16_t *)(s_hot + 0x14) = 0x8004;
    *(uint16_t *)(s_hot_click + 0x08) = 2;
    *(uint32_t *)(s_hot_click + 0x0A) = ent_ptr_intern(s_hot);
    *(uint16_t *)(s_hot_click + 0x12) = verb;
    LinkEntityToList(&g_click_list_head, (Entity *)s_hot_click, 0);
}

/* Let scripts find the actor by id (1 Ebek, 2 Fjej), as in the game. */
static void register_actor(int a)
{
    static uint16_t verbs[2];
    EntityListClearAll();
    verbs[0] = 1; verbs[1] = (uint16_t)(a + 1);
    memset(s_hot_click, 0, sizeof s_hot_click);
    *(uint16_t *)(s_hot_click + 0x08) = 1;
    *(uint32_t *)(s_hot_click + 0x0A) = ent_ptr_intern(s_actor[a]);
    *(uint32_t *)(s_hot_click + 0x0E) = ent_ptr_intern(verbs);
    LinkEntityToList(&g_click_list_head, (Entity *)s_hot_click, 0);
}

static void click(int x, int y)
{
    g_mouse_x = (int16_t)x; g_mouse_y = (int16_t)y;
    g_lmb_clicked = 1;
    HandleSceneInput();
}

TEST(input_free_click_walks_active_actor)
{
    setup();
    g_active_actor = FJEJ;
    click(250, 300);
    ASSERT_NEAR(target_x(FJEJ), 250);
    ASSERT_NEAR(target_y(FJEJ), 300);
    ASSERT_EQ(target_x(EBEK), 0);
    ASSERT_EQ(g_lmb_clicked, 0);             /* consumed */
    teardown();
}

TEST(input_hotspot_click_dispatches_with_held_item)
{
    setup();
    put_hotspot(0x42);
    g_held_item = 0x60;
    click(310, 210);
    ASSERT_EQ(g_stub_dispatch_count, 1);
    ASSERT_EQ(g_stub_dispatch_obj[0], 0x60);
    ASSERT_EQ(g_stub_dispatch_verb[0], 0x42);
    ASSERT_EQ(g_held_item, NEUTRAL);         /* the item is used up */
    ASSERT_EQ(target_x(EBEK), 0);            /* the script walks him, not us */
    teardown();
}

TEST(issue14_busy_actor_ignores_scene_clicks)
{
    static const int who[2] = { EBEK, FJEJ };
    for (int i = 0; i < 2; ++i) {
        setup();
        g_active_actor = (uint16_t)who[i];
        g_script_vars[1 + who[i]] = BUSY;
        put_hotspot(0x42);
        click(310, 210);                     /* another object's verb */
        click(150, 300);                     /* a walk */
        ASSERT_EQ(g_stub_dispatch_count, 0);
        ASSERT_EQ(target_x(who[i]), 0);
        ASSERT_EQ(g_lmb_clicked, 0);         /* dropped, not queued for later */

        g_script_vars[1 + who[i]] = 0;       /* action over: works again */
        click(310, 210);
        ASSERT_EQ(g_stub_dispatch_count, 1);
        teardown();
    }
}

TEST(issue14_other_actor_is_not_blocked)
{
    setup();
    g_script_vars[1 + FJEJ] = BUSY;
    g_active_actor = EBEK;
    click(150, 300);
    ASSERT_NEAR(target_x(EBEK), 150);
    teardown();
}

TEST(issue14_busy_actor_can_be_switched_away_from)
{
    setup();
    g_active_actor = FJEJ;
    g_script_vars[1 + FJEJ] = BUSY;
    put_hotspot(1);                          /* click on Ebek himself */
    click(310, 210);
    ASSERT_EQ(g_active_actor, EBEK);
    teardown();
}

/* The real options menu runs; the player sees it and presses ESC. */
static int s_options_opened;
static void leave_options(int frame)
{
    if (frame == 1) ++s_options_opened;
    g_key_state = 0x1B;
}

TEST(issue14_busy_actor_can_still_open_options)
{
    s_options_opened = 0;
    menu_set_player(leave_options);
    setup();
    g_script_vars[1 + EBEK] = BUSY;
    click(250, 440);                         /* OPCJE on the panel */
    menu_set_player(NULL);
    g_key_state = 0;
    ASSERT_EQ(s_options_opened, 1);
    teardown();
}

TEST(input_right_button_and_swap_request_switch_actor)
{
    setup();
    g_rmb_clicked = 1;
    HandleSceneInput();
    ASSERT_EQ(g_active_actor, FJEJ);
    HandleSceneInput();                      /* one press = one switch */
    ASSERT_EQ(g_active_actor, FJEJ);
    g_swap_actor_request = 1;
    HandleSceneInput();
    ASSERT_EQ(g_active_actor, EBEK);
    ASSERT_EQ(g_swap_actor_request, 0);
    teardown();
}

TEST(input_modern_controls_right_button_opens_panel)
{
    setup();
    g_modern_controls = 1;
    WideLayoutSetScreen(1280, 720);
    WideLayoutMarkGameplay();
    g_mouse_x = 100; g_mouse_y = 200;
    WideLayoutFrame();
    g_rmb_clicked = 1;
    HandleSceneInput();
    ASSERT_TRUE(WideLayoutPopupOpen());
    ASSERT_EQ(g_active_actor, EBEK);         /* character unchanged */

    click(250, 300);                         /* beside it: closes, no walk */
    ASSERT_FALSE(WideLayoutPopupOpen());
    ASSERT_EQ(target_x(EBEK), 0);

    g_modern_controls = 0;
    WideLayoutSetScreen(640, 480);
    WideLayoutFrame();
    teardown();
}

/* ---- waypoints ------------------------------------------------------ *
 * A wall at x=200 above y=300; the only way from (100,200) to (300,200) is
 * through the band at (200,350). */
static int wall(int x, int y) { return !(x == 200 && y < 300); }

static void start_detour(void)
{
    setup();
    g_stub_is_walkable = wall;
    memset(g_persp_profile, 0, sizeof(int16_t) * 10);
    g_persp_profile[8] = 200;
    g_persp_profile[9] = 350;
    g_persp_band_count = 5;
    ActorWaypointsSceneInit(FJEJ);
    BindActorWalker(FJEJ, 300, 200);
}

/* The walker has run out of steps (reached the leg's end, or was stopped). */
static void drain(int a)
{
    EOFF(g_actor[a], ENT_OFF_WALKER_DX_REM, uint32_t) = 0;
    EOFF(g_actor[a], ENT_OFF_WALKER_DY_REM, uint32_t) = 0;
}

static void reach_band(void)
{
    EOFF(g_actor[FJEJ], ENT_OFF_ANCHOR_X, int16_t) = 200;
    EOFF(g_actor[FJEJ], ENT_OFF_ANCHOR_Y, int16_t) = 350;
    drain(FJEJ);
}

TEST(waypoints_go_round_the_wall)
{
    start_detour();
    ASSERT_EQ(target_x(FJEJ), 200);
    ASSERT_EQ(target_y(FJEJ), 350);
    PerActorWaypointAdvanceTick();           /* still walking: no change */
    ASSERT_EQ(target_x(FJEJ), 200);
    reach_band();
    PerActorWaypointAdvanceTick();
    ASSERT_NEAR(target_x(FJEJ), 300);
    ASSERT_NEAR(target_y(FJEJ), 200);
    teardown();
}

TEST(issue14_attach_prop_drops_pending_walk)
{
    start_detour();
    register_actor(FJEJ);
    ScriptCallAttachProp(2, 0x777, 0);       /* op 0x3B: action takes over */
    PerActorWaypointAdvanceTick();
    ASSERT_EQ(target_x(FJEJ), 200);          /* no new leg bound */
    ASSERT_EQ(EOFF(g_actor[FJEJ], ENT_OFF_WALKER_DX_REM, uint32_t), 0);
    ASSERT_EQ(EOFF(g_actor[FJEJ], ENT_OFF_WALKER_DY_REM, uint32_t), 0);
    teardown();
}

TEST(waypoints_attach_prop_keep_continues_walk)
{
    start_detour();
    register_actor(FJEJ);
    ScriptCallAttachProp(2, 0x777, 1);       /* op 0x3C: walk goes on */
    reach_band();
    PerActorWaypointAdvanceTick();
    ASSERT_NEAR(target_x(FJEJ), 300);
    teardown();
}

TEST(waypoints_cancel_is_per_actor)
{
    start_detour();
    ActorWaypointsCancel(-1);
    ActorWaypointsCancel(2);                 /* out of range: no-op */
    ActorWaypointsCancel(EBEK);
    reach_band();
    PerActorWaypointAdvanceTick();
    ASSERT_NEAR(target_x(FJEJ), 300);
    teardown();
}

SUITE(scene_input_plus)
{
    RUN_TEST(input_free_click_walks_active_actor);
    RUN_TEST(input_hotspot_click_dispatches_with_held_item);
    RUN_TEST(issue14_busy_actor_ignores_scene_clicks);
    RUN_TEST(issue14_other_actor_is_not_blocked);
    RUN_TEST(issue14_busy_actor_can_be_switched_away_from);
    RUN_TEST(issue14_busy_actor_can_still_open_options);
    RUN_TEST(input_right_button_and_swap_request_switch_actor);
    RUN_TEST(input_modern_controls_right_button_opens_panel);
    RUN_TEST(waypoints_go_round_the_wall);
    RUN_TEST(issue14_attach_prop_drops_pending_walk);
    RUN_TEST(waypoints_attach_prop_keep_continues_walk);
    RUN_TEST(waypoints_cancel_is_per_actor);
}
