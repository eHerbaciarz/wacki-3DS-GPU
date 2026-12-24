/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła
 *
 * tests/test_config_plus.c — wacki_plus.cfg: load, save, validation (src/config.c).
 *
 * config.c is #included with its public symbols renamed: the rest of the
 * test binary keeps the no-op ConfigSave from test_engine_stubs.c, so the
 * suites that cycle filters / aspect never write a real wacki_plus.cfg. fopen is
 * redirected to a file in /tmp for the same reason.
 */

#include "test.h"
#include "wacki.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static char s_path[128], s_old_path[140];     /* wacki_plus.cfg, wacki.cfg */
static int  s_old_writes;
static int  s_deny_open;                     /* 1 = every open fails */

static FILE *cfg_fopen(const char *name, const char *mode)
{
    if (s_deny_open) return NULL;
    if (!s_path[0]) return fopen(name, mode);     /* tests/test_config.c */
    if (!strcmp(name, "wacki_plus.cfg")) return fopen(s_path, mode);
    if (!strcmp(name, "wacki.cfg")) {
        if (mode[0] != 'r') ++s_old_writes;
        return fopen(s_old_path, mode);
    }
    return NULL;
}

#define ConfigLoad         cfg_ConfigLoad
#define ConfigSave         cfg_ConfigSave
#define g_aspect_mode      cfg_aspect_mode
#define g_touch_mode       cfg_touch_mode
#define g_config_first_run cfg_first_run
#define fopen              cfg_fopen
extern void cfg_ConfigLoad(void);
extern void cfg_ConfigSave(unsigned changed);
#include "../src/config.c"
#undef fopen

static void set_defaults(void)
{
    g_scale_factor = 1; g_fullscreen = 0;
    strcpy(g_aspect_mode, "wide");
    strcpy(g_touch_mode, "absolute");
    strcpy(g_subtitles_lang, "pl");
    g_subtitles_on = 1;
    g_subtitles_speakers = g_subtitles_sounds = -1;
    g_hints_on = 0; g_hint_wait = 180;
    g_modern_controls = 0; g_cfg_diag = 0; g_log_diag = 0;
    g_pixel_filter = 0; g_color_filter = -1; g_zoom_filter = -1;
    g_smoothing = -1; g_wide_top = -1;
    g_config_first_run = 0;
}

static void begin(void)
{
    snprintf(s_path, sizeof s_path, "/tmp/wacki-test-cfg-%d", (int)getpid());
    snprintf(s_old_path, sizeof s_old_path, "%s-old", s_path);
    remove(s_path);
    remove(s_old_path);
    s_deny_open = s_old_writes = 0;
    set_defaults();
}

/* Leaves the shared globals as the other suites expect them. */
static void end(void)
{
    remove(s_path); remove(s_old_path);
    s_path[0] = 0;
    set_defaults();
}

static void put_file(const char *path, const char *text)
{
    FILE *fp = fopen(path, "w");
    ASSERT_NOT_NULL(fp);
    fputs(text, fp);
    fclose(fp);
}

static void load_text(const char *text)
{
    put_file(s_path, text);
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
    ASSERT_STREQ(g_aspect_mode, "wide");
    ASSERT_EQ(g_hints_on, 0);                /* hints are off by default */
    ASSERT_EQ(g_hint_wait, 180);
    ASSERT_EQ(g_modern_controls, 0);
    end();
}

TEST(config_every_setting_survives_save_and_load)
{
    begin();
    g_fullscreen = 1; g_scale_factor = 3;
    strcpy(g_aspect_mode, "wide-bars");
    strcpy(g_touch_mode, "relative");
    strcpy(g_subtitles_lang, "en");
    g_subtitles_on = 0;
    g_subtitles_speakers = 1; g_subtitles_sounds = 0;
    g_hints_on = 1; g_hint_wait = 45;
    g_modern_controls = 1; g_cfg_diag = 1;
    g_pixel_filter = 3; g_color_filter = 2; g_zoom_filter = 4;
    g_smoothing = 0; g_wide_top = 1;
    cfg_ConfigSave(CFG_FULLSCREEN | CFG_SCALE);
    set_defaults();
    cfg_ConfigLoad();

    ASSERT_EQ(g_fullscreen, 1);
    ASSERT_EQ(g_scale_factor, 3);
    ASSERT_STREQ(g_aspect_mode, "wide-bars");
    ASSERT_STREQ(g_touch_mode, "relative");
    ASSERT_STREQ(g_subtitles_lang, "en");
    ASSERT_EQ(g_subtitles_on, 0);
    ASSERT_EQ(g_subtitles_speakers, 1);
    ASSERT_EQ(g_subtitles_sounds, 0);
    ASSERT_EQ(g_hints_on, 1);
    ASSERT_EQ(g_hint_wait, 45);
    ASSERT_EQ(g_modern_controls, 1);
    ASSERT_EQ(g_cfg_diag, 1);
    ASSERT_EQ(g_log_diag, 1);                /* diagnostyka=1 switches the log on */
    ASSERT_EQ(g_pixel_filter, 3);
    ASSERT_EQ(g_color_filter, 2);
    ASSERT_EQ(g_zoom_filter, 4);
    ASSERT_EQ(g_smoothing, 0);
    ASSERT_EQ(g_wide_top, 1);
    end();
}

TEST(config_aspect_names_old_and_new)
{
    static const struct { const char *in, *want; } k[] = {
        { "stretch", "wide" }, { "16:9", "wide" }, { "wide", "wide" },
        { "wide-bars", "wide-bars" }, { "bars", "wide-bars" },
        { "4:3", "4:3" }, { "4x3", "4:3" }, { "43", "4:3" },
    };
    begin();
    for (size_t i = 0; i < sizeof k / sizeof k[0]; ++i) {
        char line[64];
        snprintf(line, sizeof line, "aspect_mode=%s\n", k[i].in);
        /* start from a value that differs from the expected one */
        strcpy(g_aspect_mode, strcmp(k[i].want, "4:3") ? "4:3" : "wide");
        load_text(line);
        ASSERT_STREQ(g_aspect_mode, k[i].want);
    }
    strcpy(g_aspect_mode, "wide-bars");
    load_text("aspect_mode=kwadrat\n");      /* unknown: keep the current one */
    ASSERT_STREQ(g_aspect_mode, "wide-bars");
    end();
}

TEST(config_out_of_range_values_are_rejected)
{
    begin();
    g_scale_factor = 2;
    load_text("scale=9\nscale=0\nscale=-1\npixel_filter=4\ncolor_filter=4\n"
              "zoom_filter=5\nhint_wait=-10\nsmoothing=-7\nwide_top=9\n"
              "fullscreen=5\ntouch_mode=palec\n");
    ASSERT_EQ(g_scale_factor, 2);
    ASSERT_EQ(g_pixel_filter, 0);
    ASSERT_EQ(g_color_filter, -1);
    ASSERT_EQ(g_zoom_filter, -1);
    ASSERT_EQ(g_hint_wait, 0);
    ASSERT_EQ(g_smoothing, -1);
    ASSERT_EQ(g_wide_top, 1);
    ASSERT_EQ(g_fullscreen, 1);
    ASSERT_STREQ(g_touch_mode, "absolute");
    end();
}

TEST(config_ignores_comments_and_junk)
{
    begin();
    load_text("# hints=1\n\nnieznany=7\nhints\n=\nhints=tak\nhint_wait=60\r\n");
    ASSERT_EQ(g_hints_on, 0);
    ASSERT_EQ(g_hint_wait, 60);              /* CRLF from Notepad is fine */
    end();
}

/* ConfigLoad reads into a 128-byte buffer: a longer line would come back in
 * two pieces and the second could be taken for a setting. */
TEST(config_saved_lines_fit_the_read_buffer)
{
    begin();
    cfg_ConfigSave(CFG_FULLSCREEN | CFG_SCALE);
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
    g_hint_wait = 33;
    s_deny_open = 1;                         /* e.g. read-only SD card */
    cfg_ConfigLoad();
    ASSERT_EQ(g_config_first_run, 1);
    ASSERT_EQ(g_hint_wait, 33);
    end();
}

TEST(config_old_wacki_cfg_is_taken_over_once)
{
    static const char old[] = "fullscreen=1\naspect_mode=stretch\nhints=1\nhint_wait=45\n";
    char back[256] = "";
    begin();
    put_file(s_old_path, old);
    cfg_ConfigLoad();
    ASSERT_EQ(g_config_first_run, 0);        /* no display-mode question again */
    ASSERT_EQ(g_fullscreen, 1);
    ASSERT_EQ(g_hints_on, 1);
    ASSERT_EQ(g_hint_wait, 45);

    ASSERT_EQ(s_old_writes, 0);              /* the plain edition's file: untouched */
    FILE *fp = fopen(s_old_path, "r");
    ASSERT_NOT_NULL(fp);
    size_t n = fread(back, 1, sizeof back - 1, fp);
    fclose(fp);
    back[n] = 0;
    ASSERT_STREQ(back, old);

    put_file(s_old_path, "fullscreen=0\nhint_wait=7\n");   /* plain edition saves */
    set_defaults();
    cfg_ConfigLoad();
    ASSERT_EQ(g_fullscreen, 1);              /* ours wins from now on */
    ASSERT_EQ(g_hints_on, 1);
    ASSERT_EQ(g_hint_wait, 45);
    end();
}

SUITE(config_plus)
{
    RUN_TEST(config_old_wacki_cfg_is_taken_over_once);
    RUN_TEST(config_first_run_writes_defaults);
    RUN_TEST(config_every_setting_survives_save_and_load);
    RUN_TEST(config_aspect_names_old_and_new);
    RUN_TEST(config_out_of_range_values_are_rejected);
    RUN_TEST(config_ignores_comments_and_junk);
    RUN_TEST(config_saved_lines_fit_the_read_buffer);
    RUN_TEST(config_unwritable_folder_is_not_fatal);
}
