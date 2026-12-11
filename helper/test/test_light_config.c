/* Lighting persistence tests. Invalid or incomplete files always load off. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/light_config.h"
#include "../src/light_policy.h"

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

static void check_state(const light_state_t *got, const light_state_t *want) {
    CHECK_EQ(got->on, want->on);
    CHECK_EQ(got->brightness, want->brightness);
    CHECK_EQ(got->model, want->model);
    CHECK_EQ(got->r, want->r);
    CHECK_EQ(got->g, want->g);
    CHECK_EQ(got->b, want->b);
}

static void assert_is_default(void) {
    const light_state_t want = {0, 1, 0xFD, 0, 0, 0};
    light_state_t got;
    memset(&got, 0xAA, sizeof got);
    CHECK_EQ(light_config_load(path, &got), 0);
    check_state(&got, &want);
}

static void test_valid_file_round_trips_exactly(void) {
    const light_state_t want = {1, 4, 0xFE, 64, 128, 255};
    write_config("on=1\nbrightness=4\nmodel=254\nr=64\ng=128\nb=255\n");

    light_state_t got;
    memset(&got, 0, sizeof got);
    CHECK_EQ(light_config_load(path, &got), 0);
    check_state(&got, &want);
}

static void test_missing_and_invalid_files_load_the_default(void) {
    unlink(path);
    assert_is_default();

    const char *invalid[] = {
        "",
        "on=0\nbrightness=1\n",
        "on=1\n",
        "on=0\nbrightness=1\nmodel=253\nr=0\ng=0\nb=0\nunknown=1\n",
        "on=2\nbrightness=1\nmodel=253\nr=0\ng=0\nb=0\n",
        "on=0\nbrightness=0\nmodel=253\nr=0\ng=0\nb=0\n",
        "on=0\nbrightness=5\nmodel=253\nr=0\ng=0\nb=0\n",
        "on=0\nbrightness=1\nmodel=0\nr=0\ng=0\nb=0\n",
        "on=0\nbrightness=1\nmodel=256\nr=0\ng=0\nb=0\n",
        "on=0\nbrightness=1\nmodel=253\nr=256\ng=0\nb=0\n",
        "on=0\nbrightness=1\nmodel=253\nr=0\ng=0\nb=0\nnot-a-setting\n",
        "on=4294967297\nbrightness=1\nmodel=253\nr=0\ng=0\nb=0\n",
        "on=0\nbrightness=1\nmodel=4294967550\nr=0\ng=0\nb=0\n",
        "on=0\nbrightness=1\nmodel=253\nr=4294967360\ng=0\nb=0\n",
    };

    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
        write_config(invalid[i]);
        assert_is_default();
    }

    const unsigned char garbage[] = {0x00, 0x01, 0xff, 'o', 'n', '=', '1', 0x00, '\n'};
    write_bytes(garbage, sizeof garbage);
    assert_is_default();
}

static void check_save_round_trip(const light_state_t *want) {
    CHECK_EQ(light_config_save(path, want), 0);
    light_state_t got;
    memset(&got, 0, sizeof got);
    CHECK_EQ(light_config_load(path, &got), 0);
    check_state(&got, want);
}

static void test_save_round_trips_default_solid_and_effects(void) {
    const light_state_t initial = {0, 1, 0xFD, 0, 0, 0};
    check_save_round_trip(&initial);

    light_state_t st = {1, 3, 0xFE, 64, 128, 255};
    check_save_round_trip(&st);

    const int effects[] = {0x01, 0x02, 0x08, 0x09, 0x0A, 0x0C};
    st.model = 0x01;
    st.r = st.g = st.b = 0;
    for (size_t i = 0; i < sizeof effects / sizeof effects[0]; i++) {
        st.model = effects[i];
        check_save_round_trip(&st);
    }
}

static void test_invalid_save_returns_error_without_changing_the_file(void) {
    const light_state_t saved = {1, 3, 0xFE, 64, 128, 255};
    CHECK_EQ(light_config_save(path, &saved), 0);

    light_state_t invalid = saved;
    invalid.on = 2;
    CHECK_EQ(light_config_save(path, &invalid), -1);
    invalid = saved;
    invalid.brightness = 0;
    CHECK_EQ(light_config_save(path, &invalid), -1);
    invalid.brightness = 5;
    CHECK_EQ(light_config_save(path, &invalid), -1);
    invalid = saved;
    invalid.model = 0;
    CHECK_EQ(light_config_save(path, &invalid), -1);
    invalid.model = 256;
    CHECK_EQ(light_config_save(path, &invalid), -1);
    invalid = saved;
    invalid.r = 256;
    CHECK_EQ(light_config_save(path, &invalid), -1);
    invalid = saved;
    invalid.g = -1;
    CHECK_EQ(light_config_save(path, &invalid), -1);
    invalid = saved;
    invalid.b = 256;
    CHECK_EQ(light_config_save(path, &invalid), -1);

    light_state_t got;
    CHECK_EQ(light_config_load(path, &got), 0);
    check_state(&got, &saved);
}

static void test_save_to_unwritable_path_fails(void) {
    const light_state_t st = {0, 1, 0xFD, 0, 0, 0};
    CHECK_EQ(light_config_save("/nonexistent-dir-sugartoolbox/light.conf", &st), -1);
}

/* A file that was there and had to be thrown away is worth a line in the log;
 * one that was never there is an ordinary first boot. */
static void test_a_discarded_file_is_reported(void) {
    const light_state_t want_default = {0, 1, 0xFD, 0, 0, 0};
    light_state_t got;
    int discarded = -1;

    unlink(path);
    CHECK_EQ(light_config_load_reporting(path, &got, &discarded), 0);
    CHECK_EQ(discarded, 0);
    check_state(&got, &want_default);

    write_config("on=1\nbrightness=4\nmodel=254\nr=64\ng=128\nb=255\n");
    discarded = -1;
    CHECK_EQ(light_config_load_reporting(path, &got, &discarded), 0);
    CHECK_EQ(discarded, 0);

    write_config("on=1\nbrightness=4\n");
    discarded = -1;
    CHECK_EQ(light_config_load_reporting(path, &got, &discarded), 0);
    CHECK_EQ(discarded, 1);
    check_state(&got, &want_default);
}

static void test_null_arguments(void) {
    light_state_t st;
    CHECK_EQ(light_config_load(NULL, &st), -1);
    CHECK_EQ(light_config_load(path, NULL), -1);
    CHECK_EQ(light_config_save(NULL, &st), -1);
    CHECK_EQ(light_config_save(path, NULL), -1);
}

static volatile int reader_stop = 0;
static volatile int reader_torn = 0;
static volatile long reader_loads = 0;

static void *reader_thread(void *arg) {
    (void)arg;
    const light_state_t want = {1, 3, 0xFE, 64, 128, 255};
    while (!reader_stop) {
        light_state_t got;
        if (light_config_load(path, &got) != 0) continue;
        reader_loads++;
        if (got.on != want.on || got.brightness != want.brightness ||
            got.model != want.model || got.r != want.r || got.g != want.g || got.b != want.b) {
            reader_torn = 1;
        }
    }
    return NULL;
}

static void test_save_is_atomic_under_a_concurrent_reader(void) {
    const light_state_t st = {1, 3, 0xFE, 64, 128, 255};
    CHECK_EQ(light_config_save(path, &st), 0);

    reader_stop = 0;
    reader_torn = 0;
    reader_loads = 0;

    pthread_t reader;
    CHECK_EQ(pthread_create(&reader, NULL, reader_thread, NULL), 0);

    for (int i = 0; i < 2000; i++) {
        if (light_config_save(path, &st) != 0) {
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
        printf("FAIL a load observed a torn light.conf after %ld loads\n", reader_loads);
    }
}

static void test_save_leaves_no_temporary_file(void) {
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    unlink(tmp);

    const light_state_t st = {0, 1, 0xFD, 0, 0, 0};
    CHECK_EQ(light_config_save(path, &st), 0);
    CHECK_EQ(access(tmp, F_OK), -1);
}

int main(void) {
    snprintf(path, sizeof path, "/tmp/light-config-test-%d.conf", (int)getpid());

    test_valid_file_round_trips_exactly();
    test_missing_and_invalid_files_load_the_default();
    test_save_round_trips_default_solid_and_effects();
    test_invalid_save_returns_error_without_changing_the_file();
    test_save_to_unwritable_path_fails();
    test_a_discarded_file_is_reported();
    test_null_arguments();
    test_save_is_atomic_under_a_concurrent_reader();
    test_save_leaves_no_temporary_file();

    unlink(path);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
