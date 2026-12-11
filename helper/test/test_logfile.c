/* Log rotation tests. The rule under test is that a log which outgrows its
 * cap loses its oldest lines and nothing else: the newest lines survive, the
 * file never opens with half a line, and a rotation that cannot be completed
 * leaves the original exactly as it was. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/logfile.h"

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

static void write_lines(int count, const char *prefix) {
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("FAIL cannot write %s\n", path);
        failures++;
        return;
    }
    for (int i = 0; i < count; i++) fprintf(f, "%s %04d\n", prefix, i);
    fclose(f);
}

static char *read_all(long *size_out) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)size + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)size, f);
    buf[got] = '\0';
    fclose(f);
    if (size_out) *size_out = (long)got;
    return buf;
}

static long file_size(void) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    return size;
}

/* A file under the cap is left alone. */
static void test_a_small_log_is_left_alone(void) {
    write_lines(10, "line");
    long before = file_size();

    CHECK_EQ(logfile_rotate(path, 4096, 2048), 0);
    CHECK_EQ(file_size(), before);
}

/* A missing file is nothing to rotate, not an error. */
static void test_a_missing_log_is_not_an_error(void) {
    unlink(path);
    CHECK_EQ(logfile_rotate(path, 4096, 2048), 0);
}

/* The newest lines survive and the file is bounded again. */
static void test_rotation_keeps_the_newest_lines(void) {
    write_lines(2000, "line");
    long before = file_size();
    CHECK(before > 8192);

    CHECK_EQ(logfile_rotate(path, 8192, 4096), 1);

    long after = file_size();
    CHECK(after <= 4096 + 64); /* keep_bytes plus the rest of the line it cut */
    CHECK(after < before);

    char *body = read_all(NULL);
    CHECK(body != NULL);
    if (!body) return;

    /* The newest line is still there, and the oldest is gone. */
    CHECK(strstr(body, "line 1999\n") != NULL);
    CHECK(strstr(body, "line 0000\n") == NULL);
    /* And it opens on a line boundary rather than half a line. */
    CHECK(strncmp(body, "line ", 5) == 0);
    free(body);
}

/* Nothing is published unless the copy completed: a rotation that cannot
 * write its temporary file leaves the original alone. */
static void test_a_failed_rotation_leaves_the_original(void) {
    write_lines(2000, "line");
    long before = file_size();

    /* A directory in place of the temporary file makes the copy impossible. */
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    mkdir(tmp, 0700);

    CHECK_EQ(logfile_rotate(path, 8192, 4096), -1);
    CHECK_EQ(file_size(), before);

    char *body = read_all(NULL);
    CHECK(body != NULL);
    if (body) {
        CHECK(strstr(body, "line 0000\n") != NULL);
        free(body);
    }
    rmdir(tmp);
}

static void test_bad_arguments(void) {
    write_lines(10, "line");
    CHECK_EQ(logfile_rotate(NULL, 4096, 2048), -1);
    CHECK_EQ(logfile_rotate(path, 0, 2048), -1);
    CHECK_EQ(logfile_rotate(path, 4096, 0), -1);
    /* Keeping more than the cap is not a rotation anybody asked for. */
    CHECK_EQ(logfile_rotate(path, 2048, 4096), -1);
}

int main(void) {
    snprintf(path, sizeof path, "/tmp/logfile-test-%d.log", (int)getpid());

    test_a_small_log_is_left_alone();
    test_a_missing_log_is_not_an_error();
    test_rotation_keeps_the_newest_lines();
    test_a_failed_rotation_leaves_the_original();
    test_bad_arguments();

    unlink(path);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
