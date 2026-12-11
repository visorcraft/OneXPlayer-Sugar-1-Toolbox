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

#include "../src/overlay.h"

static int failures = 0;
static int checks = 0;
static char root[256];
static char record[320];

#define OWN_PACKAGE "com.visorcraft.sugar1toolbox"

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
    char buf[512] = {0};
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

static void test_grant_runs_exact_arguments_and_reads_back(void) {
    unsetenv("OVERLAY_STUB_MODE");
    unsetenv("OVERLAY_STUB_OUTPUT");
    clear_record();
    CHECK_EQ(overlay_grant("/proc/self/exe", OWN_PACKAGE), 0);
    check_record("appops set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW allow\n"
                 "appops get com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW\n");
}

static void test_nonzero_set_is_an_error_and_skips_readback(void) {
    clear_record();
    setenv("OVERLAY_STUB_MODE", "set-fails", 1);
    CHECK_EQ(overlay_grant("/proc/self/exe", OWN_PACKAGE), -1);
    check_record("appops set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW allow\n");
    unsetenv("OVERLAY_STUB_MODE");
}

static void test_nonzero_get_is_an_error(void) {
    clear_record();
    setenv("OVERLAY_STUB_MODE", "get-fails", 1);
    CHECK_EQ(overlay_grant("/proc/self/exe", OWN_PACKAGE), -1);
    check_record("appops set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW allow\n"
                 "appops get com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW\n");
    unsetenv("OVERLAY_STUB_MODE");
}

static void test_missing_command_is_an_error(void) {
    CHECK_EQ(overlay_grant("/nonexistent-sugartoolbox/appops", OWN_PACKAGE), -1);
}

static void test_default_readback_is_an_error(void) {
    clear_record();
    setenv("OVERLAY_STUB_OUTPUT", "SYSTEM_ALERT_WINDOW: default\n", 1);
    CHECK_EQ(overlay_grant("/proc/self/exe", OWN_PACKAGE), -1);
    check_record("appops set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW allow\n"
                 "appops get com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW\n");
    unsetenv("OVERLAY_STUB_OUTPUT");
}

static void test_malformed_readback_is_an_error(void) {
    const char *outputs[] = {
        "",
        "not-an-appops-mode\n",
        "SYSTEM_ALERT_WINDOW: deny\n",
        "SYSTEM_ALERT_WINDOW: foreground; time=1s ago\n",
        "SYSTEM_ALERT_WINDOW: allow; time=1s ago\nSYSTEM_ALERT_WINDOW: default\n",
        "SYSTEM_ALERT_WINDOW: allow\nSYSTEM_ALERT_WINDOW: default\n",
    };
    for (size_t i = 0; i < sizeof outputs / sizeof outputs[0]; i++) {
        setenv("OVERLAY_STUB_OUTPUT", outputs[i], 1);
        CHECK_EQ(overlay_grant("/proc/self/exe", OWN_PACKAGE), -1);
    }
    unsetenv("OVERLAY_STUB_OUTPUT");
}

static void test_readback_times_out_and_reaps_the_child(void) {
    setenv("OVERLAY_STUB_MODE", "hang", 1);
    long began = now_ms();
    CHECK_EQ(overlay_grant("/proc/self/exe", OWN_PACKAGE), -1);
    long elapsed = now_ms() - began;
    CHECK(elapsed < 4000);

    errno = 0;
    CHECK_EQ(waitpid(-1, NULL, WNOHANG), -1);
    CHECK_EQ(errno, ECHILD);
    unsetenv("OVERLAY_STUB_MODE");
}

static void test_timed_out_set_still_reads_back_a_landed_grant(void) {
    clear_record();
    setenv("OVERLAY_STUB_MODE", "slow-set", 1);
    setenv("OVERLAY_STUB_OUTPUT", "SYSTEM_ALERT_WINDOW: allow; time=1s ago\n", 1);
    long began = now_ms();
    CHECK_EQ(overlay_grant("/proc/self/exe", OWN_PACKAGE), 0);
    long elapsed = now_ms() - began;
    CHECK(elapsed < 4000);
    check_record("appops set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW allow\n"
                 "appops get com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW\n");

    errno = 0;
    CHECK_EQ(waitpid(-1, NULL, WNOHANG), -1);
    CHECK_EQ(errno, ECHILD);
    unsetenv("OVERLAY_STUB_MODE");
    unsetenv("OVERLAY_STUB_OUTPUT");
}

static void test_null_arguments_do_not_execute_appops(void) {
    clear_record();
    CHECK_EQ(overlay_grant(NULL, OWN_PACKAGE), -1);
    CHECK_EQ(overlay_grant("/proc/self/exe", NULL), -1);
    check_record("");
}

static int stub_main(int argc, char **argv) {
    const char *path = getenv("OVERLAY_STUB_RECORD");
    if (path) {
        int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (fd >= 0) {
            for (int i = 1; i < argc; i++) dprintf(fd, "%s%s", argv[i], i + 1 == argc ? "\n" : " ");
            close(fd);
        }
    }

    const char *mode = getenv("OVERLAY_STUB_MODE");
    if (argc < 2 || strcmp(argv[1], "appops") != 0 || argc < 3) return 2;
    if (mode && strcmp(mode, "set-fails") == 0 && strcmp(argv[2], "set") == 0) return 1;
    if (mode && strcmp(mode, "get-fails") == 0 && strcmp(argv[2], "get") == 0) return 1;
    if (mode && strcmp(mode, "slow-set") == 0 && strcmp(argv[2], "set") == 0) {
        struct timespec delay = {2, 0};
        nanosleep(&delay, NULL);
        return 0;
    }
    if (strcmp(argv[2], "get") != 0) return 0;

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

    const char *output = getenv("OVERLAY_STUB_OUTPUT");
    dprintf(STDOUT_FILENO, "%s", output ? output : "SYSTEM_ALERT_WINDOW: allow\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) return stub_main(argc, argv);

    snprintf(root, sizeof root, "/tmp/overlay-test-XXXXXX");
    if (!mkdtemp(root)) {
        printf("FAIL could not create test directory\n");
        return 1;
    }
    snprintf(record, sizeof record, "%s/arguments", root);
    setenv("OVERLAY_STUB_RECORD", record, 1);

    test_grant_runs_exact_arguments_and_reads_back();
    test_nonzero_set_is_an_error_and_skips_readback();
    test_nonzero_get_is_an_error();
    test_missing_command_is_an_error();
    test_default_readback_is_an_error();
    test_malformed_readback_is_an_error();
    test_readback_times_out_and_reaps_the_child();
    test_timed_out_set_still_reads_back_a_landed_grant();
    test_null_arguments_do_not_execute_appops();

    unlink(record);
    rmdir(root);
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
