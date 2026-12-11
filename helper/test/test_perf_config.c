/* Performance mode persistence and thermal-guard restore-target tests. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/perf_config.h"
#include "../src/perf_policy.h"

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
static char restore_path[256];
static const int policy_indices[] = {0, 2, 5, 7};
static const long policy_khz[] = {1246080, 1731840, 1626240, 1816320};

static void write_bytes(const void *body, size_t n);

static void write_config(const char *body) {
    write_bytes(body, strlen(body));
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

/* A missing or corrupt file must fall back to the mode that caps nothing.
 * Falling back to a capped mode would mean installing the toolbox silently
 * reduces the device's clocks without the user having asked. */
static void assert_uncapped(const char *label) {
    int index = -999;
    CHECK_EQ(perf_config_load(path, &index), 0);
    CHECK_EQ(index, 2);
    if (index != 2) printf("FAIL %s did not fall back to the uncapped mode\n", label);
}

static void test_valid_mode_loads(void) {
    write_config("mode=quiet\n");
    int index = -1;
    CHECK_EQ(perf_config_load(path, &index), 0);
    CHECK_EQ(index, 0);
}

static void test_missing_file_is_uncapped(void) {
    unlink(path);
    assert_uncapped("missing file");
}

static void test_corrupt_files_are_uncapped(void) {
    const char *bad[] = {
        "mode=turbo\n", "mode=\n", "mode\n", "mode=quiet\nmode=performance\n",
        "mode=quiet\nunknown_key=1\n", "",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        write_config(bad[i]);
        assert_uncapped(bad[i]);
    }

    const unsigned char garbage[] = {0x00, 0x01, 0xff, 'm', 'o', 'd', 'e', '=', 0x80, 0x00, '\n'};
    write_bytes(garbage, sizeof garbage);
    assert_uncapped("binary garbage");

    /* A NUL after a valid mode name must not hide the corruption. Reading with
     * strlen stops at the NUL, so "mode=quiet\0junk" looked like a clean
     * quiet file and would have capped the CPU at boot. */
    const unsigned char nul_after[] = {'m', 'o', 'd', 'e', '=', 'q', 'u', 'i', 'e',
                                       't', 0x00, 'j', 'u', 'n', 'k', '\n'};
    write_bytes(nul_after, sizeof nul_after);
    assert_uncapped("a valid mode followed by a NUL");
}

static void test_save_rejects_unknown_indices_without_writing(void) {
    unlink(path);
    CHECK_EQ(perf_config_save(path, -1), -1);
    CHECK_EQ(perf_config_save(path, perf_policy_mode_count()), -1);
    CHECK_EQ(access(path, F_OK), -1);
}

static void test_save_round_trips_every_mode(void) {
    for (int want = 0; want < perf_policy_mode_count(); want++) {
        CHECK_EQ(perf_config_save(path, want), 0);
        int got = -1;
        CHECK_EQ(perf_config_load(path, &got), 0);
        CHECK_EQ(got, want);
    }
}

static void test_restore_publish_format_and_temporary_file(void) {
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", restore_path);
    unlink(tmp);

    CHECK_EQ(perf_restore_publish(restore_path, policy_indices, policy_khz, 4, 422000000), 0);

    FILE *f = fopen(restore_path, "r");
    CHECK(f != NULL);
    char body[512] = {0};
    if (f) {
        fread(body, 1, sizeof body - 1, f);
        fclose(f);
    }
    CHECK(strcmp(body,
                 "policy0=1246080\npolicy2=1731840\npolicy5=1626240\n"
                 "policy7=1816320\ngpu=422000000\n") == 0);
    CHECK_EQ(access(tmp, F_OK), -1);
}

static void test_restore_clear_is_idempotent(void) {
    CHECK_EQ(perf_restore_publish(restore_path, policy_indices, policy_khz, 4, 422000000), 0);
    CHECK_EQ(perf_restore_clear(restore_path), 0);
    CHECK_EQ(access(restore_path, F_OK), -1);
    CHECK_EQ(perf_restore_clear(restore_path), 0);
}

static int restore_file_valid(void) {
    FILE *f = fopen(restore_path, "r");
    if (!f) return 0;

    char line[128];
    int valid = 1;
    for (size_t i = 0; i < 4; i++) {
        char key[32];
        snprintf(key, sizeof key, "policy%d", policy_indices[i]);
        if (!fgets(line, sizeof line, f)) {
            valid = 0;
            break;
        }
        size_t n = strlen(line);
        if (n == 0 || line[n - 1] != '\n') {
            valid = 0;
            break;
        }
        line[n - 1] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) {
            valid = 0;
            break;
        }
        *eq = '\0';
        char *end = NULL;
        long value = strtol(eq + 1, &end, 10);
        if (strcmp(line, key) != 0 || end == eq + 1 || *end != '\0' || value <= 0) {
            valid = 0;
            break;
        }
    }

    if (valid && (!fgets(line, sizeof line, f) || strncmp(line, "gpu=", 4) != 0)) valid = 0;
    if (valid && fgets(line, sizeof line, f) != NULL) valid = 0;
    if (ferror(f)) valid = 0;
    fclose(f);
    return valid;
}

/* volatile is not synchronisation: these are read and written from two
 * threads, so a plain volatile is a data race and undefined behaviour under
 * C11. A mutex makes the check mean what it claims. */
static pthread_mutex_t reader_mu = PTHREAD_MUTEX_INITIALIZER;
static int reader_stop = 0;
static int reader_torn = 0;
static long reader_loads = 0;

static void *reader_thread(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&reader_mu);
        int stop = reader_stop;
        pthread_mutex_unlock(&reader_mu);
        if (stop) break;

        int valid = restore_file_valid();

        pthread_mutex_lock(&reader_mu);
        reader_loads++;
        if (!valid) reader_torn = 1;
        pthread_mutex_unlock(&reader_mu);
    }
    return NULL;
}

static void test_restore_publish_is_atomic_under_a_concurrent_reader(void) {
    CHECK_EQ(perf_restore_publish(restore_path, policy_indices, policy_khz, 4, 422000000), 0);
    pthread_mutex_lock(&reader_mu);
    reader_stop = 0;
    reader_torn = 0;
    reader_loads = 0;
    pthread_mutex_unlock(&reader_mu);

    pthread_t reader;
    CHECK_EQ(pthread_create(&reader, NULL, reader_thread, NULL), 0);
    for (int i = 0; i < 2000; i++) {
        if (perf_restore_publish(restore_path, policy_indices, policy_khz, 4,
                                 i % 2 == 0 ? 422000000 : 720000000) != 0) {
            printf("FAIL publish %d failed\n", i);
            failures++;
            break;
        }
    }
    pthread_mutex_lock(&reader_mu);
    reader_stop = 1;
    pthread_mutex_unlock(&reader_mu);
    pthread_join(reader, NULL);

    pthread_mutex_lock(&reader_mu);
    long loads = reader_loads;
    int torn = reader_torn;
    pthread_mutex_unlock(&reader_mu);

    CHECK(loads > 0);
    CHECK_EQ(torn, 0);
    if (torn) printf("FAIL a reader observed a torn restore file after %ld loads\n", loads);
}

static void test_null_arguments(void) {
    int index = 0;
    CHECK_EQ(perf_config_load(NULL, &index), -1);
    CHECK_EQ(perf_config_load(path, NULL), -1);
    CHECK_EQ(perf_config_save(NULL, 0), -1);
    CHECK_EQ(perf_restore_publish(NULL, policy_indices, policy_khz, 4, 422000000), -1);
    CHECK_EQ(perf_restore_publish(restore_path, NULL, policy_khz, 4, 422000000), -1);
    CHECK_EQ(perf_restore_publish(restore_path, policy_indices, NULL, 4, 422000000), -1);
    CHECK_EQ(perf_restore_clear(NULL), -1);
}

int main(void) {
    snprintf(path, sizeof path, "/tmp/perf-config-test-%d.conf", (int)getpid());
    snprintf(restore_path, sizeof restore_path, "/tmp/perf-restore-test-%d.conf", (int)getpid());

    test_valid_mode_loads();
    test_missing_file_is_uncapped();
    test_corrupt_files_are_uncapped();
    test_save_rejects_unknown_indices_without_writing();
    test_save_round_trips_every_mode();
    test_restore_publish_format_and_temporary_file();
    test_restore_clear_is_idempotent();
    test_restore_publish_is_atomic_under_a_concurrent_reader();
    test_null_arguments();

    unlink(path);
    unlink(restore_path);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
