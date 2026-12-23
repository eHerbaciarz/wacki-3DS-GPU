/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła
 *
 * tests/test_config.c — wacki.cfg: load, save, validation (src/config.c).
 *
 * config.c is #included with its public symbols renamed, so it doesn't clash
 * with g_aspect_mode in test_engine_stubs.c; fopen is redirected to a file in
 * /tmp, so no real wacki.cfg is touched.
 */

#include "test.h"
#include "wacki.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static char s_path[128];
static int  s_deny_open;                     /* 1 = every open fails */

static FILE *cfg_fopen(const char *name, const char *mode)
{
    if (s_deny_open || strcmp(name, "wacki.cfg") != 0) return NULL;
    return fopen(s_path, mode);
}

int g_scale_factor, g_fullscreen;

#define ConfigLoad         cfg_ConfigLoad
#define ConfigSave         cfg_ConfigSave
#define g_aspect_mode      cfg_aspect_mode
#define g_touch_mode       cfg_touch_mode
#define g_config_first_run cfg_first_run
#define fopen              cfg_fopen
#include "../src/config.c"
#undef fopen

static void set_defaults(void)
{
    g_scale_factor = 1; g_fullscreen = 0;
    strcpy(g_aspect_mode, "stretch");
    strcpy(g_touch_mode, "absolute");
    g_cfg_diag = 0; g_log_diag = 0;
    g_config_first_run = 0;
}

static void begin(void)
{
    snprintf(s_path, sizeof s_path, "/tmp/wacki-test-cfg-%d", (int)getpid());
    remove(s_path);
    s_deny_open = 0;
    set_defaults();
}

/* Leaves the shared globals as the other suites expect them. */
static void end(void) { remove(s_path); set_defaults(); }

static void load_text(const char *text)
{
    FILE *fp = fopen(s_path, "w");
    ASSERT_NOT_NULL(fp);
    fputs(text, fp);
    fclose(fp);
    cfg_ConfigLoad();
}

TEST(config_first_run_writes_defaults)
{
    begin();
    cfg_ConfigLoad();
    ASSERT_EQ(g_config_first_run, 1);
    FILE *fp = fopen(s_path, "r");
    ASSERT_NOT_NULL(fp);                     /* file created */
    fclose(fp);

    g_config_first_run = 0;
    cfg_ConfigLoad();                        /* second start: no longer first */
    ASSERT_EQ(g_config_first_run, 0);
    ASSERT_STREQ(g_aspect_mode, "stretch");
    ASSERT_STREQ(g_touch_mode, "absolute");
    ASSERT_EQ(g_log_diag, 0);
    end();
}

TEST(config_every_setting_survives_save_and_load)
{
    begin();
    g_fullscreen = 1; g_scale_factor = 3;
    strcpy(g_aspect_mode, "4:3");
    strcpy(g_touch_mode, "relative");
    g_cfg_diag = 1;
    cfg_ConfigSave();
    set_defaults();
    cfg_ConfigLoad();
    ASSERT_EQ(g_fullscreen, 1);
    ASSERT_EQ(g_scale_factor, 3);
    ASSERT_STREQ(g_aspect_mode, "4:3");
    ASSERT_STREQ(g_touch_mode, "relative");
    ASSERT_EQ(g_cfg_diag, 1);
    ASSERT_EQ(g_log_diag, 1);                /* diagnostyka=1 switches the log on */
    end();
}

TEST(config_aspect_and_touch_names)
{
    static const struct { const char *in, *want; } k[] = {
        { "stretch", "stretch" }, { "4:3", "4:3" }, { "4x3", "4:3" }, { "43", "4:3" },
    };
    begin();
    for (size_t i = 0; i < sizeof k / sizeof k[0]; ++i) {
        char line[64];
        snprintf(line, sizeof line, "aspect_mode=%s\n", k[i].in);
        /* start from a value that differs from the expected one */
        strcpy(g_aspect_mode, strcmp(k[i].want, "4:3") ? "4:3" : "stretch");
        load_text(line);
        ASSERT_STREQ(g_aspect_mode, k[i].want);
    }
    load_text("touch_mode=off\n");
    ASSERT_STREQ(g_touch_mode, "off");
    end();
}

/* A wacki.cfg left by Wacki Plus: its own names and keys are skipped. */
TEST(config_file_from_wacki_plus_is_accepted)
{
    begin();
    load_text("fullscreen=1\naspect_mode=wide-bars\ntouch_mode=relative\n"
              "subtitles_lang=pl\nhints=1\nmodern_controls=1\nscale=2\n");
    ASSERT_EQ(g_fullscreen, 1);
    ASSERT_STREQ(g_aspect_mode, "stretch");
    ASSERT_STREQ(g_touch_mode, "relative");
    ASSERT_EQ(g_scale_factor, 2);
    end();
}

TEST(config_bad_values_comments_and_crlf)
{
    begin();
    g_scale_factor = 2;
    load_text("# fullscreen=1\nscale=9\nscale=0\nscale=-1\nscale\n=\n"
              "touch_mode=palec\naspect_mode=kwadrat\n");
    ASSERT_EQ(g_fullscreen, 0);
    ASSERT_EQ(g_scale_factor, 2);
    ASSERT_STREQ(g_touch_mode, "absolute");
    ASSERT_STREQ(g_aspect_mode, "stretch");
    load_text("fullscreen=5\r\naspect_mode=4:3\r\nscale=4\r\n");   /* Notepad */
    ASSERT_EQ(g_fullscreen, 1);
    ASSERT_STREQ(g_aspect_mode, "4:3");
    ASSERT_EQ(g_scale_factor, 4);
    end();
}

/* ConfigLoad reads into a 128-byte buffer: a longer line would come back in
 * two pieces and the second could be taken for a setting. */
TEST(config_saved_lines_fit_the_read_buffer)
{
    begin();
    cfg_ConfigSave();
    FILE *fp = fopen(s_path, "r");
    ASSERT_NOT_NULL(fp);
    char line[512];
    size_t longest = 0;
    while (fgets(line, sizeof line, fp))
        if (strlen(line) > longest) longest = strlen(line);
    fclose(fp);
    ASSERT_TRUE(longest > 0 && longest < 128);
    end();
}

TEST(config_unwritable_folder_is_not_fatal)
{
    begin();
    g_scale_factor = 5;
    s_deny_open = 1;                         /* e.g. read-only SD card */
    cfg_ConfigLoad();
    ASSERT_EQ(g_config_first_run, 1);
    ASSERT_EQ(g_scale_factor, 5);
    end();
}

SUITE(config)
{
    RUN_TEST(config_first_run_writes_defaults);
    RUN_TEST(config_every_setting_survives_save_and_load);
    RUN_TEST(config_aspect_and_touch_names);
    RUN_TEST(config_file_from_wacki_plus_is_accepted);
    RUN_TEST(config_bad_values_comments_and_crlf);
    RUN_TEST(config_saved_lines_fit_the_read_buffer);
    RUN_TEST(config_unwritable_folder_is_not_fatal);
}
