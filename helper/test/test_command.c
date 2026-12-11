#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../src/command.h"

static int failures = 0;
static int checks = 0;
static char root[256];
static char record[320];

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

static long now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

static void clear_record(void) {
    FILE *f = fopen(record, "w");
    if (f) fclose(f);
}

static void check_record(const char *want) {
    char buf[256] = {0};
    FILE *f = fopen(record, "r");
    size_t got = 0;
    if (f) {
        got = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
    }
    buf[got] = '\0';
    CHECK(strcmp(buf, want) == 0);
    if (strcmp(buf, want) != 0) printf("FAIL arguments were '%s', wanted '%s'\n", buf, want);
}

static void test_runs_the_exact_argument_vector(void) {
    unsetenv("COMMAND_STUB_MODE");
    clear_record();
    char *argv[] = {"cmd", "power", "set-mode", "1", NULL};
    CHECK_EQ(run_command("/proc/self/exe", argv, NULL, 0), 0);
    check_record("power set-mode 1\n");
}

static void test_captures_output(void) {
    setenv("COMMAND_STUB_MODE", "output", 1);
    char output[32];
    char *argv[] = {"cmd", "device_state", "print-state", NULL};
    CHECK_EQ(run_command("/proc/self/exe", argv, output, sizeof output), 0);
    CHECK(strcmp(output, "2\n") == 0);
    unsetenv("COMMAND_STUB_MODE");
}

static void test_bounds_output(void) {
    setenv("COMMAND_STUB_MODE", "bounded", 1);
    char output[16];
    char *argv[] = {"cmd", "device_state", "print-state", NULL};
    CHECK_EQ(run_command("/proc/self/exe", argv, output, sizeof output), -1);
    CHECK_EQ(strlen(output), sizeof output - 1);
    for (size_t i = 0; i < sizeof output - 1; i++) CHECK_EQ(output[i], 'x');
    unsetenv("COMMAND_STUB_MODE");
}

static void test_nonzero_exit_is_an_error(void) {
    setenv("COMMAND_STUB_MODE", "fail", 1);
    char *argv[] = {"cmd", "power", "set-mode", "0", NULL};
    CHECK_EQ(run_command("/proc/self/exe", argv, NULL, 0), 7);
    unsetenv("COMMAND_STUB_MODE");
}

static void test_missing_command_is_an_error(void) {
    char *argv[] = {"cmd", "power", "set-mode", "0", NULL};
    CHECK(run_command("/nonexistent-sugartoolbox/cmd", argv, NULL, 0) != 0);
}

static void test_timeout_kills_and_reaps_the_child(void) {
    setenv("COMMAND_STUB_MODE", "hang", 1);
    char output[32];
    char *argv[] = {"cmd", "device_state", "print-state", NULL};
    long began = now_ms();
    CHECK_EQ(run_command("/proc/self/exe", argv, output, sizeof output), -1);
    CHECK(now_ms() - began < 4000);
    errno = 0;
    CHECK_EQ(waitpid(-1, NULL, WNOHANG), -1);
    CHECK_EQ(errno, ECHILD);
    unsetenv("COMMAND_STUB_MODE");
}

static void test_no_output_timeout_kills_and_reaps_the_child(void) {
    setenv("COMMAND_STUB_MODE", "hang-no-output", 1);
    char *argv[] = {"cmd", "power", "set-mode", "1", NULL};
    long began = now_ms();
    CHECK_EQ(run_command("/proc/self/exe", argv, NULL, 0), -1);
    long elapsed = now_ms() - began;
    CHECK(elapsed >= 900);
    CHECK(elapsed < 4000);
    errno = 0;
    CHECK_EQ(waitpid(-1, NULL, WNOHANG), -1);
    CHECK_EQ(errno, ECHILD);
    unsetenv("COMMAND_STUB_MODE");
}

static void test_invalid_arguments(void) {
    char output[2];
    char *argv[] = {"cmd", NULL};
    CHECK_EQ(run_command(NULL, argv, NULL, 0), -1);
    CHECK_EQ(run_command("/proc/self/exe", NULL, NULL, 0), -1);
    CHECK_EQ(run_command("/proc/self/exe", argv, output, 1), -1);
}

static int stub_main(int argc, char **argv) {
    const char *path = getenv("COMMAND_STUB_RECORD");
    if (path) {
        int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (fd >= 0) {
            for (int i = 1; i < argc; i++) dprintf(fd, "%s%s", argv[i], i + 1 == argc ? "\n" : " ");
            close(fd);
        }
    }

    const char *mode = getenv("COMMAND_STUB_MODE");
    if (mode && strcmp(mode, "fail") == 0) return 7;
    if (mode && strcmp(mode, "output") == 0) {
        dprintf(STDOUT_FILENO, "2\n");
        return 0;
    }
    if (mode && strcmp(mode, "bounded") == 0) {
        char block[256];
        memset(block, 'x', sizeof block);
        ssize_t ignored = write(STDOUT_FILENO, block, sizeof block);
        (void)ignored;
        return 0;
    }
    if (mode && strcmp(mode, "hang-no-output") == 0) {
        struct timespec delay = {5, 0};
        nanosleep(&delay, NULL);
    }
    if (mode && strcmp(mode, "hang") == 0) {
        char block[4096];
        memset(block, 'x', sizeof block);
        for (int i = 0; i < 16; i++) {
            ssize_t ignored = write(STDOUT_FILENO, block, sizeof block);
            (void)ignored;
        }
        struct timespec delay = {5, 0};
        nanosleep(&delay, NULL);
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) return stub_main(argc, argv);

    snprintf(root, sizeof root, "/tmp/command-test-XXXXXX");
    if (!mkdtemp(root)) {
        printf("FAIL could not create test directory\n");
        return 1;
    }
    snprintf(record, sizeof record, "%s/arguments", root);
    setenv("COMMAND_STUB_RECORD", record, 1);

    test_runs_the_exact_argument_vector();
    test_captures_output();
    test_bounds_output();
    test_nonzero_exit_is_an_error();
    test_missing_command_is_an_error();
    test_timeout_kills_and_reaps_the_child();
    test_no_output_timeout_kills_and_reaps_the_child();
    test_invalid_arguments();

    unlink(record);
    rmdir(root);
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
