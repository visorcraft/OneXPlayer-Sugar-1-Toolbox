/* Config persistence tests. The rule under test is that a bad file can never
 * stop the helper starting or put a nonsense duty on the fan. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/config.h"
#include "../src/fan_policy.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                    \
    } while (0)

#define CHECK_EQ(got, want)                                                  \
    do {                                                                     \
        checks++;                                                            \
        long g_ = (long)(got), w_ = (long)(want);                            \
        if (g_ != w_) {                                                      \
            failures++;                                                      \
            printf("FAIL %s:%d  %s == %ld, wanted %ld\n", __FILE__,          \
                   __LINE__, #got, g_, w_);                                  \
        }                                                                    \
    } while (0)

static char path[256];

static volatile int reader_stop = 0;
static volatile int reader_torn = 0;
static volatile long reader_loads = 0;

static void write_config(const char *body) {
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("FAIL cannot write %s\n", path);
        failures++;
        return;
    }
    fwrite(body, 1, strlen(body), f);
    fclose(f);
}

/* Writes raw bytes, so a payload containing NUL actually lands in the file. */
static void write_bytes(const void *body, size_t n) {
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("FAIL cannot write %s\n", path);
        failures++;
        return;
    }
    fwrite(body, 1, n, f);
    fclose(f);
}

static void assert_is_default(const char *label) {
    fan_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    CHECK_EQ(config_load(path, &cfg), 0);
    CHECK_EQ(cfg.mode, FAN_MODE_AUTO);
    CHECK_EQ(cfg.manual_duty, 20);
    CHECK_EQ(cfg.curve_len, 6);
    if (cfg.mode != FAN_MODE_AUTO || cfg.curve_len != 6) {
        printf("FAIL %s did not fall back to the default config\n", label);
    }
    /* Whatever came out, the duty must be inside the driver's range. */
    CHECK(cfg.manual_duty >= 0 && cfg.manual_duty <= FAN_DUTY_MAX);
}

static void test_missing_file_is_default(void) {
    unlink(path);
    assert_is_default("missing file");
}

static void test_corrupt_files_fall_back(void) {
    write_config("mode=manual\nmanual_duty=99999\n");
    assert_is_default("out-of-range manual duty");

    write_config("mode=turbo\n");
    assert_is_default("unknown mode");

    write_config("manual_duty=\n");
    assert_is_default("empty value");

    write_config("mode=man");
    assert_is_default("truncated mode");

    write_config("mode=manual\nmanual_duty=42\ngarbage-without-equals\n");
    assert_is_default("unparseable line");

    const unsigned char garbage[] = {
        0x00, 0x01, 0x02, 0xff, 0xfe, 0x7f, 'm', 'o', 'd', 'e', '=',
        0x80, 0x81, 0x00, 'x', '\n'};
    write_bytes(garbage, sizeof garbage);
    assert_is_default("binary garbage");
}

static void test_valid_quiet_keeps_mode_and_default_curve(void) {
    write_config("mode=quiet\n");

    fan_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    CHECK_EQ(config_load(path, &cfg), 0);
    CHECK_EQ(cfg.mode, FAN_MODE_QUIET);
    CHECK_EQ(cfg.curve_len, 6);
    CHECK_EQ(cfg.curve[0].temp_c, 0);
    CHECK_EQ(cfg.curve[0].duty, 0);
}

static void test_round_trip(void) {
    fan_config_t want;
    fan_policy_default_config(&want);
    want.mode = FAN_MODE_MANUAL;
    want.manual_duty = 42;

    CHECK_EQ(config_save(path, &want), 0);

    fan_config_t got;
    memset(&got, 0, sizeof got);
    CHECK_EQ(config_load(path, &got), 0);
    CHECK_EQ(got.mode, FAN_MODE_MANUAL);
    CHECK_EQ(got.manual_duty, 42);
    CHECK_EQ(got.curve_len, 6);
}

static void test_round_trip_every_mode(void) {
    const fan_mode_t modes[4] = {FAN_MODE_AUTO, FAN_MODE_QUIET, FAN_MODE_QUICK, FAN_MODE_MANUAL};
    for (int i = 0; i < 4; i++) {
        fan_config_t want;
        fan_policy_default_config(&want);
        want.mode = modes[i];
        want.manual_duty = 7 + i;

        CHECK_EQ(config_save(path, &want), 0);

        fan_config_t got;
        memset(&got, 0, sizeof got);
        CHECK_EQ(config_load(path, &got), 0);
        CHECK_EQ(got.mode, modes[i]);
        CHECK_EQ(got.manual_duty, 7 + i);
    }
}

static void test_save_to_unwritable_path_fails(void) {
    fan_config_t cfg;
    fan_policy_default_config(&cfg);
    CHECK_EQ(config_save("/nonexistent-dir-sugartoolbox/fan.conf", &cfg), -1);
}

/* A line longer than the buffer is cut by fgets into two lines, and the
 * second half would be parsed as a key of its own. No key this file holds is
 * that long, so it is corrupt. */
static void test_a_line_that_fills_the_buffer_is_corrupt(void) {
    char body[512];
    int n = snprintf(body, sizeof body, "mode=quiet\nmanual_duty=");
    while (n < 300) body[n++] = '7';
    body[n++] = '\n';
    body[n] = '\0';
    write_config(body);

    fan_config_t cfg;
    CHECK_EQ(config_load(path, &cfg), 0);
    fan_config_t want;
    fan_policy_default_config(&want);
    CHECK_EQ(cfg.mode, want.mode);
}

static void *reader_thread(void *arg) {
    const fan_config_t *want = arg;
    while (!reader_stop) {
        fan_config_t got;
        if (config_load(path, &got) != 0) continue;
        reader_loads++;
        /* The default mode means an empty file was read: a save that
         * truncated in place. */
        if (got.mode != want->mode) reader_torn = 1;
    }
    return NULL;
}

/* The save writes beside the target and renames over it, so a load that
 * lands mid-save reads the old file rather than an empty one. */
static void test_a_load_never_sees_a_half_written_save(void) {
    fan_config_t want;
    fan_policy_default_config(&want);
    want.mode = FAN_MODE_QUIET;
    CHECK_EQ(config_save(path, &want), 0);

    reader_stop = 0;
    reader_torn = 0;
    reader_loads = 0;

    pthread_t reader;
    pthread_create(&reader, NULL, reader_thread, &want);
    for (int i = 0; i < 2000 && !reader_torn; i++) {
        fan_config_t cfg = want;
        cfg.manual_duty = 20 + (i % 60);
        if (config_save(path, &cfg) != 0) { reader_torn = 1; break; }
    }
    reader_stop = 1;
    pthread_join(reader, NULL);

    CHECK_EQ(reader_torn, 0);
    CHECK(reader_loads > 0);

    /* And nothing is left behind. */
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    CHECK_EQ(access(tmp, F_OK), -1);
}

static void test_null_arguments(void) {
    fan_config_t cfg;
    CHECK_EQ(config_load(NULL, &cfg), -1);
    CHECK_EQ(config_load(path, NULL), -1);
    CHECK_EQ(config_save(NULL, &cfg), -1);
    CHECK_EQ(config_save(path, NULL), -1);
}

int main(void) {
    snprintf(path, sizeof path, "/tmp/config-test-%d.conf", (int)getpid());

    test_missing_file_is_default();
    test_corrupt_files_fall_back();
    test_valid_quiet_keeps_mode_and_default_curve();
    test_round_trip();
    test_round_trip_every_mode();
    test_save_to_unwritable_path_fails();
    test_a_line_that_fills_the_buffer_is_corrupt();
    test_a_load_never_sees_a_half_written_save();
    test_null_arguments();

    unlink(path);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
