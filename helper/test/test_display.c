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

#include "../src/display.h"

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
    if (strcmp(buf, want) != 0) {
        printf("FAIL arguments were '%s', wanted '%s'\n", buf, want);
    }
}

static void test_set_state_runs_exact_arguments(void) {
    unsetenv("DISPLAY_STUB_MODE");
    clear_record();
    CHECK_EQ(display_set_state("/proc/self/exe", 2), 0);
    check_record("device_state state 2\n");
}

static void test_reset_runs_exact_arguments(void) {
    unsetenv("DISPLAY_STUB_MODE");
    clear_record();
    CHECK_EQ(display_reset_state("/proc/self/exe"), 0);
    check_record("device_state state reset\n");
}

static void test_nonzero_exit_is_an_error(void) {
    setenv("DISPLAY_STUB_MODE", "fail", 1);
    CHECK_EQ(display_set_state("/proc/self/exe", 2), -1);
    CHECK_EQ(display_reset_state("/proc/self/exe"), -1);
    int state = 42;
    CHECK_EQ(display_read_state("/proc/self/exe", &state), -1);
    CHECK_EQ(state, 42);
    unsetenv("DISPLAY_STUB_MODE");
}

static void test_missing_command_is_an_error(void) {
    const char *missing = "/nonexistent-sugartoolbox/cmd";
    CHECK_EQ(display_set_state(missing, 2), -1);
    CHECK_EQ(display_reset_state(missing), -1);
    int state = 42;
    CHECK_EQ(display_read_state(missing, &state), -1);
    CHECK_EQ(state, 42);
}

static void test_read_state_parses_one_valid_number(void) {
    clear_record();
    setenv("DISPLAY_STUB_MODE", "read", 1);
    setenv("DISPLAY_STUB_OUTPUT", "2\n", 1);
    int state = -1;
    CHECK_EQ(display_read_state("/proc/self/exe", &state), 0);
    CHECK_EQ(state, 2);
    check_record("device_state print-state\n");
    unsetenv("DISPLAY_STUB_OUTPUT");
}

static void test_read_state_rejects_bad_output(void) {
    const char *modes[] = {"empty", "text", "outside", "multiple"};
    for (size_t i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        setenv("DISPLAY_STUB_MODE", modes[i], 1);
        int state = 42;
        CHECK_EQ(display_read_state("/proc/self/exe", &state), -1);
        CHECK_EQ(state, 42);
    }
    unsetenv("DISPLAY_STUB_MODE");
}

static void test_read_state_times_out_and_reaps_the_child(void) {
    setenv("DISPLAY_STUB_MODE", "hang", 1);
    int state = 42;
    long began = now_ms();
    CHECK_EQ(display_read_state("/proc/self/exe", &state), -1);
    long elapsed = now_ms() - began;
    CHECK(elapsed < 4000);
    CHECK_EQ(state, 42);

    errno = 0;
    CHECK_EQ(waitpid(-1, NULL, WNOHANG), -1);
    CHECK_EQ(errno, ECHILD);
    unsetenv("DISPLAY_STUB_MODE");
}

static void test_set_state_times_out_and_reaps_the_child(void) {
    setenv("DISPLAY_STUB_MODE", "hang-no-output", 1);
    long began = now_ms();
    CHECK_EQ(display_set_state("/proc/self/exe", 2), -1);
    long elapsed = now_ms() - began;
    CHECK(elapsed >= 900);
    CHECK(elapsed < 4000);

    errno = 0;
    CHECK_EQ(waitpid(-1, NULL, WNOHANG), -1);
    CHECK_EQ(errno, ECHILD);
    unsetenv("DISPLAY_STUB_MODE");
}

static void test_null_arguments(void) {
    CHECK_EQ(display_set_state(NULL, 2), -1);
    CHECK_EQ(display_reset_state(NULL), -1);
    CHECK_EQ(display_read_state(NULL, NULL), -1);
    int state = 42;
    CHECK_EQ(display_read_state("/proc/self/exe", NULL), -1);
    CHECK_EQ(state, 42);
    int tx = 0;
    CHECK_EQ(display_focus(NULL, "/proc/self/exe", "/app_process", "/df.jar", 1, &tx), -1);
    CHECK_EQ(display_focus("/proc/self/exe", NULL, "/app_process", "/df.jar", 1, &tx), -1);
    CHECK_EQ(display_focus("/proc/self/exe", "/proc/self/exe", "/app_process", "/df.jar", 2, &tx), -1);
}

static void test_focus_resolves_caches_and_reuses_tx(void) {
    clear_record();
    setenv("DISPLAY_STUB_MODE", "focus-tx", 1);
    setenv("DISPLAY_STUB_OUTPUT", "32\n", 1);
    int tx = 0;
    CHECK_EQ(display_focus("/proc/self/exe", "/proc/self/exe", "/app_process", "/df.jar", 1, &tx), 0);
    CHECK_EQ(tx, 32);
    check_record("CLASSPATH=/df.jar /app_process /system/bin DisplayFocus tx\n"
                 "call activity_task 32 i32 1\n");

    clear_record();
    CHECK_EQ(display_focus("/proc/self/exe", "/proc/self/exe", "/app_process", "/df.jar", 0, &tx), 0);
    CHECK_EQ(tx, 32);
    check_record("call activity_task 32 i32 0\n");
    unsetenv("DISPLAY_STUB_MODE");
    unsetenv("DISPLAY_STUB_OUTPUT");
}

static void test_focus_falls_back_to_reflection_when_tx_fails(void) {
    clear_record();
    setenv("DISPLAY_STUB_MODE", "focus-tx-fail", 1);
    int tx = 0;
    CHECK_EQ(display_focus("/proc/self/exe", "/proc/self/exe", "/app_process", "/df.jar", 1, &tx), 0);
    CHECK_EQ(tx, 0);
    check_record("CLASSPATH=/df.jar /app_process /system/bin DisplayFocus tx\n"
                 "CLASSPATH=/df.jar /app_process /system/bin DisplayFocus focus 1\n");
    unsetenv("DISPLAY_STUB_MODE");
}

static int stub_main(int argc, char **argv) {
    const char *path = getenv("DISPLAY_STUB_RECORD");
    if (path) {
        int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (fd >= 0) {
            for (int i = 1; i < argc; i++) dprintf(fd, "%s%s", argv[i], i + 1 == argc ? "\n" : " ");
            close(fd);
        }
    }

    const char *mode = getenv("DISPLAY_STUB_MODE");
    if (mode && strcmp(mode, "fail") == 0) return 1;
    if (mode && strcmp(mode, "focus-tx") == 0) {
        if (argc >= 6 && strcmp(argv[5], "tx") == 0) {
            const char *output = getenv("DISPLAY_STUB_OUTPUT");
            dprintf(STDOUT_FILENO, "%s", output ? output : "32\n");
        }
        return 0;
    }
    if (mode && strcmp(mode, "focus-tx-fail") == 0) {
        if (argc >= 6 && strcmp(argv[5], "tx") == 0) return 3;
        return 0;
    }
    if (mode && strcmp(mode, "hang-no-output") == 0) {
        struct timespec delay = {5, 0};
        nanosleep(&delay, NULL);
        return 0;
    }
    if (argc != 3 || strcmp(argv[1], "device_state") != 0 ||
        strcmp(argv[2], "print-state") != 0) {
        return 0;
    }

    if (mode && strcmp(mode, "empty") == 0) return 0;
    if (mode && strcmp(mode, "text") == 0) {
        dprintf(STDOUT_FILENO, "not-a-state\n");
        return 0;
    }
    if (mode && strcmp(mode, "outside") == 0) {
        dprintf(STDOUT_FILENO, "4\n");
        return 0;
    }
    if (mode && strcmp(mode, "multiple") == 0) {
        dprintf(STDOUT_FILENO, "2\n3\n");
        return 0;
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
        return 0;
    }

    const char *output = getenv("DISPLAY_STUB_OUTPUT");
    dprintf(STDOUT_FILENO, "%s", output ? output : "0\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) return stub_main(argc, argv);

    snprintf(root, sizeof root, "/tmp/display-test-XXXXXX");
    if (!mkdtemp(root)) {
        printf("FAIL could not create test directory\n");
        return 1;
    }
    snprintf(record, sizeof record, "%s/arguments", root);
    setenv("DISPLAY_STUB_RECORD", record, 1);

    test_set_state_runs_exact_arguments();
    test_reset_runs_exact_arguments();
    test_nonzero_exit_is_an_error();
    test_missing_command_is_an_error();
    test_read_state_parses_one_valid_number();
    test_read_state_rejects_bad_output();
    test_read_state_times_out_and_reaps_the_child();
    test_set_state_times_out_and_reaps_the_child();
    test_null_arguments();
    test_focus_resolves_caches_and_reuses_tx();
    test_focus_falls_back_to_reflection_when_tx_fails();

    unlink(record);
    rmdir(root);
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
