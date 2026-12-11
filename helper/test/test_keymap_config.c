#define _POSIX_C_SOURCE 200809L

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/keymap_config.h"
#include "../src/keymap_policy.h"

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

static const char valid_config[] =
    "btn_a=button:305\n"
    "btn_b=key:28\n"
    "btn_x=touch:0:100:200\n"
    "btn_y=touch:1:1080:1240\n"
    "btn_tl=button:311\n"
    "btn_tr=key:30\n"
    "btn_select=none\n"
    "btn_start=button:316\n"
    "btn_mode=key:1\n"
    "btn_thumbl=touch:0:0:2160\n"
    "btn_thumbr=none\n";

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

static int is_default(const keymap_table_t *table) {
    keymap_table_t defaults;
    keymap_policy_defaults(&defaults);
    return memcmp(table, &defaults, sizeof defaults) == 0;
}

static void assert_defaults(void) {
    keymap_table_t got;
    memset(&got, 0x5a, sizeof got);
    CHECK_EQ(keymap_config_load(path, &got), 0);
    CHECK(is_default(&got));
}

static void fill_nondefault(keymap_table_t *table) {
    keymap_policy_defaults(table);
    keymap_parse_action("button:305", &table->entry[0]);
    keymap_parse_action("key:28", &table->entry[1]);
    keymap_parse_action("touch:0:100:200", &table->entry[2]);
    keymap_parse_action("touch:1:1080:1240", &table->entry[3]);
    keymap_parse_action("button:311", &table->entry[4]);
    keymap_parse_action("key:30", &table->entry[5]);
    keymap_parse_action("button:316", &table->entry[7]);
    keymap_parse_action("key:1", &table->entry[8]);
    keymap_parse_action("touch:0:0:2160", &table->entry[9]);
}

static void test_round_trip_every_button(void) {
    keymap_table_t want;
    fill_nondefault(&want);
    CHECK_EQ(keymap_config_save(path, &want), 0);

    keymap_table_t got;
    memset(&got, 0, sizeof got);
    CHECK_EQ(keymap_config_load(path, &got), 0);
    CHECK_EQ(memcmp(&got, &want, sizeof want), 0);
}

static void test_missing_empty_and_partial_files_use_defaults(void) {
    unlink(path);
    assert_defaults();
    write_config("");
    assert_defaults();
    write_config("btn_a=key:28\n");
    assert_defaults();
}

static void test_corrupt_files_use_defaults(void) {
    const char *bad[] = {
        "btn_a=key:28\nbtn_b=none\nunknown=none\n",
        "btn_a=not-an-action\nbtn_b=none\n",
        "btn_a=touch:1:1081:0\nbtn_b=none\n",
        "btn_a=none\nbtn_a=none\nbtn_b=none\nbtn_x=none\nbtn_y=none\n"
        "btn_tl=none\nbtn_tr=none\nbtn_select=none\nbtn_start=none\n"
        "btn_mode=none\nbtn_thumbl=none\nbtn_thumbr=none\n",
        "not-a-key-value-line\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        write_config(bad[i]);
        assert_defaults();
    }

    const unsigned char garbage[] = {
        'b', 't', 'n', '_', 'a', '=', 'n', 'o', 'n', 'e', '\n',
        0x00, 0x01, 0xff, '\n',
    };
    write_bytes(garbage, sizeof garbage);
    assert_defaults();
}

static void test_every_valid_line_round_trips(void) {
    write_config(valid_config);
    keymap_table_t got;
    CHECK_EQ(keymap_config_load(path, &got), 0);
    keymap_table_t want;
    fill_nondefault(&want);
    CHECK_EQ(memcmp(&got, &want, sizeof want), 0);
}

static void test_invalid_save_does_not_modify_the_file(void) {
    write_config("sentinel\n");
    keymap_table_t table;
    keymap_policy_defaults(&table);
    table.entry[0].kind = KEYMAP_TOUCH;
    table.entry[0].panel = 2;
    CHECK_EQ(keymap_config_save(path, &table), -1);

    FILE *f = fopen(path, "r");
    char body[32] = {0};
    if (f) {
        fgets(body, sizeof body, f);
        fclose(f);
    }
    CHECK(strcmp(body, "sentinel\n") == 0);
}

static void test_null_arguments(void) {
    keymap_table_t table;
    CHECK_EQ(keymap_config_load(NULL, &table), -1);
    CHECK_EQ(keymap_config_load(path, NULL), -1);
    CHECK_EQ(keymap_config_save(NULL, &table), -1);
    CHECK_EQ(keymap_config_save(path, NULL), -1);
}

static volatile int reader_stop = 0;
static volatile int reader_torn = 0;
static volatile long reader_loads = 0;
static keymap_table_t reader_want;

static void *reader_thread(void *arg) {
    (void)arg;
    while (!reader_stop) {
        keymap_table_t got;
        if (keymap_config_load(path, &got) != 0) continue;
        reader_loads++;
        if (memcmp(&got, &reader_want, sizeof got) != 0) reader_torn = 1;
    }
    return NULL;
}

static void test_save_is_atomic_under_a_concurrent_reader(void) {
    fill_nondefault(&reader_want);
    CHECK_EQ(keymap_config_save(path, &reader_want), 0);
    reader_stop = 0;
    reader_torn = 0;
    reader_loads = 0;

    pthread_t reader;
    CHECK_EQ(pthread_create(&reader, NULL, reader_thread, NULL), 0);
    for (int i = 0; i < 2000; i++) {
        if (keymap_config_save(path, &reader_want) != 0) {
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

    keymap_table_t table;
    keymap_policy_defaults(&table);
    CHECK_EQ(keymap_config_save(path, &table), 0);
    CHECK_EQ(access(tmp, F_OK), -1);
}

int main(void) {
    snprintf(path, sizeof path, "/tmp/keymap-config-test-%d.conf", (int)getpid());

    test_round_trip_every_button();
    test_missing_empty_and_partial_files_use_defaults();
    test_corrupt_files_use_defaults();
    test_every_valid_line_round_trips();
    test_invalid_save_does_not_modify_the_file();
    test_null_arguments();
    test_save_is_atomic_under_a_concurrent_reader();
    test_save_leaves_no_temporary_file();

    unlink(path);
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
