/* Power config persistence tests.
 *
 * The rule under test is that no file on disk can put the device into bypass.
 * A corrupt, truncated or hostile power.conf has to fall back to bypass off
 * and no charge limit, because bypass with no charger leaves the device with
 * no power path. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/power_config.h"
#include "../src/power_policy.h"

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
    power_want_t want;
    memset(&want, 0xAA, sizeof want);
    CHECK_EQ(power_config_load(path, &want), 0);
    CHECK_EQ(want.bypass, 0);
    CHECK_EQ(want.max_capacity, 100);
    if (want.bypass != 0) {
        printf("FAIL %s left bypass on\n", label);
    }
    /* Whatever came out, the capacity must be inside the driver's range. */
    CHECK(want.max_capacity >= POWER_CAPACITY_MIN && want.max_capacity <= POWER_CAPACITY_MAX);
}

static void test_missing_file_is_default(void) {
    unlink(path);
    assert_is_default("missing file");
}

static void test_corrupt_files_never_enable_bypass(void) {
    write_config("bypass=1\n"); /* max_capacity missing */
    assert_is_default("bypass with no capacity");

    write_config("bypass=7\nmax_capacity=80\n");
    assert_is_default("out-of-range bypass");

    write_config("bypass=0\nmax_capacity=0\n");
    assert_is_default("capacity below the minimum");

    write_config("bypass=0\nmax_capacity=99999\n");
    assert_is_default("capacity above the maximum");

    write_config("bypass=1\nmax_capacity=80\ngarbage-without-equals\n");
    assert_is_default("unparseable line");

    write_config("bypa");
    assert_is_default("truncated key");

    write_config("bypass=1\nmax_capacity=80\nunknown_key=1\n");
    assert_is_default("unknown key");

    const unsigned char garbage[] = {0x00, 0x01, 0xff, 'b', 'y', 'p',
                                     'a', 's', 's', '=', 0x80, 0x00, '\n'};
    write_bytes(garbage, sizeof garbage);
    assert_is_default("binary garbage");
}

static void test_valid_file_is_preserved(void) {
    write_config("bypass=0\nmax_capacity=60\n");

    power_want_t want;
    memset(&want, 0, sizeof want);
    CHECK_EQ(power_config_load(path, &want), 0);
    CHECK_EQ(want.bypass, 0);
    CHECK_EQ(want.max_capacity, 60);
}

static void test_round_trip(void) {
    power_want_t want;
    want.bypass = 1;
    want.max_capacity = 80;

    CHECK_EQ(power_config_save(path, &want), 0);

    power_want_t got;
    memset(&got, 0, sizeof got);
    CHECK_EQ(power_config_load(path, &got), 0);
    CHECK_EQ(got.bypass, 1);
    CHECK_EQ(got.max_capacity, 80);
}

static void test_save_rejects_out_of_range(void) {
    power_want_t want;
    want.bypass = 1;
    want.max_capacity = 0;
    CHECK_EQ(power_config_save(path, &want), -1);

    want.max_capacity = 101;
    CHECK_EQ(power_config_save(path, &want), -1);

    want.bypass = 2;
    want.max_capacity = 50;
    CHECK_EQ(power_config_save(path, &want), -1);
}

static void test_save_to_unwritable_path_fails(void) {
    power_want_t want;
    want.bypass = 0;
    want.max_capacity = 100;
    CHECK_EQ(power_config_save("/nonexistent-dir-sugartoolbox/power.conf", &want), -1);
}

static void test_null_arguments(void) {
    power_want_t want;
    CHECK_EQ(power_config_load(NULL, &want), -1);
    CHECK_EQ(power_config_load(path, NULL), -1);
    CHECK_EQ(power_config_save(NULL, &want), -1);
    CHECK_EQ(power_config_save(path, NULL), -1);
}

/* A save must replace the file, never pass through an empty one.
 *
 * The watcher thread and the connection threads both save. If a save
 * truncates in place, a load that lands between the truncate and the write
 * sees an empty file and falls back to the default — silently losing the
 * user's charge limit, and racing a bypass-off against a bypass-on. */
static volatile int reader_stop = 0;
static volatile int reader_torn = 0;
static volatile long reader_loads = 0;

static void *reader_thread(void *arg) {
    (void)arg;
    while (!reader_stop) {
        power_want_t got;
        if (power_config_load(path, &got) != 0) continue;
        reader_loads++;
        if (got.bypass != 1 || got.max_capacity != 80) reader_torn = 1;
    }
    return NULL;
}

static void test_save_is_atomic_under_a_concurrent_reader(void) {
    power_want_t want;
    want.bypass = 1;
    want.max_capacity = 80;
    CHECK_EQ(power_config_save(path, &want), 0);

    reader_stop = 0;
    reader_torn = 0;
    reader_loads = 0;

    pthread_t reader;
    CHECK_EQ(pthread_create(&reader, NULL, reader_thread, NULL), 0);

    for (int i = 0; i < 2000; i++) {
        if (power_config_save(path, &want) != 0) {
            printf("FAIL save %d failed\n", i);
            failures++;
            break;
        }
    }

    reader_stop = 1;
    pthread_join(reader, NULL);

    CHECK(reader_loads > 0);
    CHECK_EQ(reader_torn, 0);
    if (reader_torn) {
        printf("FAIL a load observed a torn power.conf after %ld loads\n", reader_loads);
    }
}

static void test_save_leaves_no_temporary_file(void) {
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    unlink(tmp);

    power_want_t want;
    want.bypass = 0;
    want.max_capacity = 55;
    CHECK_EQ(power_config_save(path, &want), 0);
    CHECK_EQ(access(tmp, F_OK), -1);
}

int main(void) {
    snprintf(path, sizeof path, "/tmp/power-config-test-%d.conf", (int)getpid());

    test_missing_file_is_default();
    test_corrupt_files_never_enable_bypass();
    test_valid_file_is_preserved();
    test_round_trip();
    test_save_rejects_out_of_range();
    test_save_to_unwritable_path_fails();
    test_null_arguments();
    test_save_is_atomic_under_a_concurrent_reader();
    test_save_leaves_no_temporary_file();

    unlink(path);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
