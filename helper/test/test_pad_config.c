#define _POSIX_C_SOURCE 200809L

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/pad_config.h"
#include "../src/pad_policy.h"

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

static int is_default(const pad_settings_t *st) {
    pad_settings_t defaults;
    memset(&defaults, 0, sizeof defaults);
    pad_policy_defaults(&defaults);
    return memcmp(st, &defaults, sizeof defaults) == 0;
}

static void assert_defaults(void) {
    pad_settings_t got;
    memset(&got, 0xAA, sizeof got);
    CHECK_EQ(pad_config_load(path, &got), 0);
    CHECK(is_default(&got));
}

static void fill_nondefault(pad_settings_t *st) {
    memset(st, 0, sizeof *st);
    st->abxy_style = 1;
    st->l1l2_swap = 1;
    st->locked_mask = 0x15u;
    st->deadzone = 5000;
    st->cal_scale[0] = 1.25;
    st->cal_scale[1] = 0.75;
    st->cal_scale[2] = 2.5;
    st->cal_scale[3] = 4.0;
    st->cal_offset[0] = 100.5;
    st->cal_offset[1] = -200.25;
    st->cal_offset[2] = 0.125;
    st->cal_offset[3] = -32768.0;
    st->rapid_fire_mask = 0x2a1u;
    st->rapid_fire_hz = 10;
    st->mouse_mode = 1;
}

static void test_round_trip_every_key(void) {
    pad_settings_t want;
    fill_nondefault(&want);
    CHECK_EQ(pad_config_save(path, &want), 0);

    pad_settings_t got;
    memset(&got, 0, sizeof got);
    CHECK_EQ(pad_config_load(path, &got), 0);
    CHECK_EQ(memcmp(&got, &want, sizeof want), 0);
}

static void test_missing_empty_and_partial_files_use_defaults(void) {
    unlink(path);
    assert_defaults();
    write_config("");
    assert_defaults();
    write_config("abxy_style=1\ndeadzone=5000\n");
    assert_defaults();
}

static void test_corrupt_files_use_defaults(void) {
    const char *bad[] = {
        "abxy_style=0\nl1l2_swap=0\nlocked_mask=0\ndeadzone=0\n"
        "cal_scale=1,1,1,1\ncal_offset=0,0,0,0\nrapid_fire_mask=0\n"
        "rapid_fire_hz=0\nmouse_mode=0\nunknown=1\n",
        "abxy_style=0\nl1l2_swap=0\nlocked_mask=0\ndeadzone=-1\n"
        "cal_scale=1,1,1,1\ncal_offset=0,0,0,0\nrapid_fire_mask=0\nrapid_fire_hz=0\nmouse_mode=0\n",
        "abxy_style=0\nl1l2_swap=0\nlocked_mask=0\ndeadzone=40000\n"
        "cal_scale=1,1,1,1\ncal_offset=0,0,0,0\nrapid_fire_mask=0\nrapid_fire_hz=0\nmouse_mode=0\n",
        "abxy_style=2\nl1l2_swap=0\nlocked_mask=0\ndeadzone=0\n"
        "cal_scale=1,1,1,1\ncal_offset=0,0,0,0\nrapid_fire_mask=0\nrapid_fire_hz=0\nmouse_mode=0\n",
        "abxy_style=0\nl1l2_swap=0\nlocked_mask=0\ndeadzone=0\n"
        "cal_scale=1,1,1,1\ncal_offset=0,0,0,0\nrapid_fire_mask=0\nrapid_fire_hz=31\nmouse_mode=0\n",
        "abxy_style=0\nl1l2_swap=0\nlocked_mask=0\ndeadzone=0\n"
        "cal_scale=0.1,1,1,1\ncal_offset=0,0,0,0\nrapid_fire_mask=0\nrapid_fire_hz=0\nmouse_mode=0\n",
        "abxy_style=0\nl1l2_swap=0\nlocked_mask=0\ndeadzone=0\n"
        "cal_scale=abc,1,1,1\ncal_offset=0,0,0,0\nrapid_fire_mask=0\nrapid_fire_hz=0\nmouse_mode=0\n",
        "not-a-key-value-line\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        write_config(bad[i]);
        assert_defaults();
    }

    const unsigned char garbage[] = {
        'a', 'b', 'x', 'y', '_', 's', 't', 'y', 'l', 'e', '=', '1', '\n',
        0x00, 0x01, 0xff, '\n',
    };
    write_bytes(garbage, sizeof garbage);
    assert_defaults();
}

static void test_invalid_save_does_not_modify_the_file(void) {
    write_config("sentinel\n");
    pad_settings_t st;
    pad_policy_defaults(&st);
    st.deadzone = -1;
    CHECK_EQ(pad_config_save(path, &st), -1);

    FILE *f = fopen(path, "r");
    char body[32] = {0};
    if (f) {
        fgets(body, sizeof body, f);
        fclose(f);
    }
    CHECK(strcmp(body, "sentinel\n") == 0);
}

static void test_null_arguments(void) {
    pad_settings_t st;
    CHECK_EQ(pad_config_load(NULL, &st), -1);
    CHECK_EQ(pad_config_load(path, NULL), -1);
    CHECK_EQ(pad_config_save(NULL, &st), -1);
    CHECK_EQ(pad_config_save(path, NULL), -1);
}

static volatile int reader_stop = 0;
static volatile int reader_torn = 0;
static volatile long reader_loads = 0;
static pad_settings_t reader_want;

static void *reader_thread(void *arg) {
    (void)arg;
    while (!reader_stop) {
        pad_settings_t got;
        if (pad_config_load(path, &got) != 0) continue;
        reader_loads++;
        if (memcmp(&got, &reader_want, sizeof got) != 0) reader_torn = 1;
    }
    return NULL;
}

static void test_save_is_atomic_under_a_concurrent_reader(void) {
    fill_nondefault(&reader_want);
    CHECK_EQ(pad_config_save(path, &reader_want), 0);
    reader_stop = 0;
    reader_torn = 0;
    reader_loads = 0;

    pthread_t reader;
    CHECK_EQ(pthread_create(&reader, NULL, reader_thread, NULL), 0);
    for (int i = 0; i < 2000; i++) {
        if (pad_config_save(path, &reader_want) != 0) {
            printf("FAIL save %d failed\n", i);
            failures++;
            break;
        }
    }
    reader_stop = 1;
    pthread_join(reader, NULL);

    CHECK(reader_loads > 0);
    CHECK_EQ(reader_torn, 0);
}

static void test_save_leaves_no_temporary_file(void) {
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    unlink(tmp);

    pad_settings_t st;
    pad_policy_defaults(&st);
    CHECK_EQ(pad_config_save(path, &st), 0);
    CHECK_EQ(access(tmp, F_OK), -1);
}

int main(void) {
    snprintf(path, sizeof path, "/tmp/pad-config-test-%d.conf", (int)getpid());

    test_round_trip_every_key();
    test_missing_empty_and_partial_files_use_defaults();
    test_corrupt_files_use_defaults();
    test_invalid_save_does_not_modify_the_file();
    test_null_arguments();
    test_save_is_atomic_under_a_concurrent_reader();
    test_save_leaves_no_temporary_file();

    unlink(path);
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
