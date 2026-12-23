/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła
 *
 * tests/test_log.c — wacki.log + the RAM ring of diagnostic lines (src/log.c).
 *
 * log.c is #included with renamed symbols, so the suite owns a private copy
 * of the ring and file handle and the log the engine code uses under test is
 * left alone.
 */

#define g_log_min_level      tl_min_level
#define g_log_sink           tl_sink
#define g_log_diag           tl_diag
#define g_log_clock          tl_clock
#define g_log_stderr_is_file tl_stderr_is_file
#define LogOpenFile          tl_LogOpenFile
#define LogDumpRing          tl_LogDumpRing
#define wacki_log            tl_wacki_log
#include "../src/log.c"

#include "test.h"

#include <unistd.h>

static char s_log[128], s_old[160], s_text[1024 * 1024];
static int  s_sink_calls;
static char s_sink_last[64];

static uint32_t fake_clock(void) { return 12345; }
static void     count_sink(WackiLogLevel l, const char *tag, const char *msg)
{
    (void)l; (void)tag;
    ++s_sink_calls;
    snprintf(s_sink_last, sizeof s_sink_last, "%s", msg);
}

static void close_log(void) { if (s_file) { fclose(s_file); s_file = NULL; } }

static void begin(void)
{
    close_log();
    snprintf(s_log, sizeof s_log, "/tmp/wacki-test-%d.log", (int)getpid());
    snprintf(s_old, sizeof s_old, "/tmp/wacki-test-%d.old.log", (int)getpid());
    remove(s_log); remove(s_old);
    memset(s_ring, 0, sizeof s_ring);
    s_ring_next = 0;
    g_log_diag = 0;
    g_log_sink = NULL;
    g_log_clock = fake_clock;
    g_log_min_level = (WackiLogLevel)(WL_ERROR + 1);     /* keep stderr quiet */
}

static void end(void) { close_log(); remove(s_log); remove(s_old); }

static const char *slurp(const char *path)
{
    s_text[0] = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) return s_text;
    size_t n = fread(s_text, 1, sizeof s_text - 1, fp);
    s_text[n] = 0;
    fclose(fp);
    return s_text;
}

TEST(log_file_gets_info_and_up_with_time)
{
    begin();
    LogOpenFile(s_log, "naglowek");
    LOG_INFO("scena", "komnata %d", 7);
    LOG_DEBUG("scena", "ukryte");
    const char *t = slurp(s_log);            /* readable before closing = flushed */
    ASSERT_NOT_NULL(strstr(t, "naglowek\n"));
    ASSERT_NOT_NULL(strstr(t, "   12.345 [info/scena] komnata 7\n"));
    ASSERT_NULL(strstr(t, "ukryte"));
    end();
}

TEST(log_previous_run_is_kept_as_old)
{
    begin();
    LogOpenFile(s_log, "pierwszy");
    close_log();
    LogOpenFile(s_log, "drugi");
    ASSERT_NOT_NULL(strstr(slurp(s_old), "pierwszy"));
    ASSERT_NULL(strstr(slurp(s_log), "pierwszy"));
    ASSERT_NOT_NULL(strstr(slurp(s_log), "drugi"));
    end();
}

TEST(log_trace_lines_only_in_dump_with_diagnostics)
{
    begin();
    LogOpenFile(s_log, NULL);
    LOG_TRACE("klik", "przed");
    g_log_diag = 1;
    LOG_TRACE("klik", "slad");
    ASSERT_NULL(strstr(slurp(s_log), "slad"));      /* RAM only so far */
    LogDumpRing("F10");
    const char *t = slurp(s_log);
    ASSERT_NOT_NULL(strstr(t, "(F10)"));
    ASSERT_NOT_NULL(strstr(t, "[trace/klik] slad"));
    ASSERT_NULL(strstr(t, "przed"));
    end();
}

TEST(log_ring_keeps_newest_lines_in_order)
{
    begin();
    LogOpenFile(s_log, NULL);
    g_log_diag = 1;
    for (int i = 0; i < LOG_RING_LINES + 10; ++i) LOG_TRACE("t", "<%d>", i);
    LogDumpRing("test");
    const char *t = slurp(s_log);
    ASSERT_NULL(strstr(t, "<9>"));                  /* oldest ten overwritten */
    const char *first = strstr(t, "<10>");
    const char *last  = strstr(t, "<2057>");
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(last);
    ASSERT_TRUE(first < last);
    end();
}

TEST(log_long_message_is_cut_safely)
{
    begin();
    LogOpenFile(s_log, NULL);
    static char big[2000];
    memset(big, 'x', sizeof big - 1);
    LOG_WARN("dlugi", "%s", big);
    LogDumpRing(NULL);
    ASSERT_NOT_NULL(strstr(slurp(s_log), "koniec zrzutu"));
    ASSERT_EQ(strlen(s_ring[0]), LOG_LINE_MAX - 1);
    end();
}

TEST(log_sink_gets_only_warnings_and_errors)
{
    begin();
    g_log_sink = count_sink;
    s_sink_calls = 0;
    LOG_INFO("t", "info");
    ASSERT_EQ(s_sink_calls, 0);
    LOG_WARN("t", "uwaga %d", 1);
    LOG_ERROR("t", "blad %d", 2);
    ASSERT_EQ(s_sink_calls, 2);
    ASSERT_STREQ(s_sink_last, "blad 2");
    end();
}

SUITE(log)
{
    RUN_TEST(log_file_gets_info_and_up_with_time);
    RUN_TEST(log_previous_run_is_kept_as_old);
    RUN_TEST(log_trace_lines_only_in_dump_with_diagnostics);
    RUN_TEST(log_ring_keeps_newest_lines_in_order);
    RUN_TEST(log_long_message_is_cut_safely);
    RUN_TEST(log_sink_gets_only_warnings_and_errors);
}
