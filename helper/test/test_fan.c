/* Fan device tests, against temporary direct hwmon and parent class trees. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/fan.h"
#include "test_util.h"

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

static char root[256];

static void write_file(const char *name, const char *body) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", root, name);
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("FAIL cannot write %s\n", path);
        failures++;
        return;
    }
    fputs(body, f);
    fclose(f);
}

static long read_long(const char *name) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", root, name);
    FILE *f = fopen(path, "r");
    if (!f) return -999999;
    long v = -999999;
    if (fscanf(f, "%ld", &v) != 1) v = -999999;
    fclose(f);
    return v;
}

static void reset_tree(void) {
    if (test_rmtree(root) != 0) {
        printf("FAIL could not clear %s\n", root);
        failures++;
    }
    mkdir(root, 0755);
}

static void make_dir(const char *name) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", root, name);
    if (mkdir(path, 0755) != 0) {
        printf("FAIL cannot create %s\n", path);
        failures++;
    }
}

static void make_hwmon(const char *entry, const char *name, int with_state, int with_input) {
    char path[128];
    make_dir(entry);
    snprintf(path, sizeof path, "%s/name", entry);
    write_file(path, name);
    if (with_state) {
        snprintf(path, sizeof path, "%s/fan1_state", entry);
        write_file(path, "0\n");
    }
    if (with_input) {
        snprintf(path, sizeof path, "%s/fan1_input", entry);
        write_file(path, "2000\n");
    }
}

static void test_open_finds_nodes(void) {
    reset_tree();
    write_file("name", "pwmfan\n");
    write_file("fan1_state", "0\n");
    write_file("fan1_input", "0\n");

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), 0);
    CHECK(strstr(dev.state_path, "fan1_state") != NULL);
    CHECK(strstr(dev.input_path, "fan1_input") != NULL);
}

static void test_open_rejects_wrong_device(void) {
    reset_tree();
    write_file("name", "some_other_sensor\n");
    write_file("fan1_state", "0\n");
    write_file("fan1_input", "0\n");

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), -1);
}

static void test_open_rejects_missing_state(void) {
    reset_tree();
    write_file("name", "pwmfan\n");
    write_file("fan1_input", "0\n");

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), -1);
}

static void test_open_rejects_missing_input(void) {
    reset_tree();
    write_file("name", "pwmfan\n");
    write_file("fan1_state", "0\n");

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), -1);
}

static void test_open_scans_parent_hwmon_class(void) {
    reset_tree();
    make_hwmon("hwmon0", "AC0\n", 1, 1);
    make_hwmon("hwmon2", "pwmfan\n", 1, 1);

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), 0);

    char expected[512];
    snprintf(expected, sizeof expected, "%s/hwmon2/fan1_state", root);
    CHECK(strcmp(dev.state_path, expected) == 0);
    snprintf(expected, sizeof expected, "%s/hwmon2/fan1_input", root);
    CHECK(strcmp(dev.input_path, expected) == 0);
}

static void test_open_parent_rejects_missing_pwmfan(void) {
    reset_tree();
    make_hwmon("hwmon0", "battery\n", 0, 0);
    make_hwmon("hwmon1", "AC0\n", 0, 0);

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), -1);
}

static void test_open_parent_rejects_incomplete_pwmfan(void) {
    reset_tree();
    make_hwmon("hwmon0", "AC0\n", 0, 0);
    make_hwmon("hwmon2", "pwmfan\n", 0, 1);

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), -1);
}

static void test_open_parent_picks_lowest_hwmon_index(void) {
    reset_tree();
    make_hwmon("hwmon10", "pwmfan\n", 1, 1);
    make_hwmon("hwmon2", "pwmfan\n", 1, 1);

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), 0);

    char expected[512];
    snprintf(expected, sizeof expected, "%s/hwmon2/fan1_state", root);
    CHECK(strcmp(dev.state_path, expected) == 0);
}

static void test_open_parent_ignores_noncanonical_indices(void) {
    reset_tree();
    make_hwmon("hwmon+2", "pwmfan\n", 1, 1);
    make_hwmon("hwmon02", "pwmfan\n", 1, 1);
    make_hwmon("hwmon3", "pwmfan\n", 1, 1);

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), 0);

    char expected[512];
    snprintf(expected, sizeof expected, "%s/hwmon3/fan1_state", root);
    CHECK(strcmp(dev.state_path, expected) == 0);
}

static void test_open_parent_rejects_overflowing_index(void) {
    reset_tree();
    make_hwmon("hwmon999999999999999999999999999999999999", "pwmfan\n", 1, 1);

    fan_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(fan_open(&dev, root), -1);
}

static void test_write_duty_round_trips(void) {
    reset_tree();
    write_file("name", "pwmfan\n");
    write_file("fan1_state", "0\n");
    write_file("fan1_input", "0\n");

    fan_dev_t dev;
    fan_open(&dev, root);

    CHECK_EQ(fan_write_duty(&dev, 35), 0);
    CHECK_EQ(read_long("fan1_state"), 35);
}

static void test_write_duty_clamps(void) {
    reset_tree();
    write_file("name", "pwmfan\n");
    write_file("fan1_state", "0\n");
    write_file("fan1_input", "0\n");

    fan_dev_t dev;
    fan_open(&dev, root);

    /* The driver clamps to 0..99 and there is no 100. */
    CHECK_EQ(fan_write_duty(&dev, 100), 0);
    CHECK_EQ(read_long("fan1_state"), 99);

    CHECK_EQ(fan_write_duty(&dev, -5), 0);
    CHECK_EQ(read_long("fan1_state"), 0);

    CHECK_EQ(fan_write_duty(&dev, 255), 0);
    CHECK_EQ(read_long("fan1_state"), 99);
}

static void test_read_rpm(void) {
    reset_tree();
    write_file("name", "pwmfan\n");
    write_file("fan1_state", "35\n");
    write_file("fan1_input", "2200\n");

    fan_dev_t dev;
    fan_open(&dev, root);

    int rpm = -1;
    CHECK_EQ(fan_read_rpm(&dev, &rpm), 0);
    CHECK_EQ(rpm, 2200);
}

static void test_zero_rpm_is_a_value_not_an_error(void) {
    reset_tree();
    write_file("name", "pwmfan\n");
    write_file("fan1_state", "99\n");
    write_file("fan1_input", "0\n");

    fan_dev_t dev;
    fan_open(&dev, root);

    /* A fan that will not spin reports zero RPM with a success code. It is
     * the caller's job to notice, which the daemon does. */
    int rpm = -1;
    CHECK_EQ(fan_read_rpm(&dev, &rpm), 0);
    CHECK_EQ(rpm, 0);
}

static void test_an_out_of_range_rpm_is_not_a_reading(void) {
    reset_tree();
    write_file("name", "pwmfan\n");
    write_file("fan1_state", "35\n");
    write_file("fan1_input", "99999999999999999999\n");

    fan_dev_t dev;
    fan_open(&dev, root);

    /* A value that does not fit in an int is a faulted sensor, not a fan
     * speed: wrapping it would report a speed nobody measured. */
    int rpm = -1;
    CHECK_EQ(fan_read_rpm(&dev, &rpm), -1);
    CHECK_EQ(rpm, -1);

    write_file("fan1_input", "-5\n");
    CHECK_EQ(fan_read_rpm(&dev, &rpm), -1);

    /* And a reading that fits is still a reading. */
    write_file("fan1_input", "2200\n");
    CHECK_EQ(fan_read_rpm(&dev, &rpm), 0);
    CHECK_EQ(rpm, 2200);
}

int main(void) {
    snprintf(root, sizeof root, "/tmp/fan-test-%d", (int)getpid());

    test_open_finds_nodes();
    test_open_rejects_wrong_device();
    test_open_rejects_missing_state();
    test_open_rejects_missing_input();
    test_open_scans_parent_hwmon_class();
    test_open_parent_rejects_missing_pwmfan();
    test_open_parent_rejects_incomplete_pwmfan();
    test_open_parent_picks_lowest_hwmon_index();
    test_open_parent_ignores_noncanonical_indices();
    test_open_parent_rejects_overflowing_index();
    test_write_duty_round_trips();
    test_write_duty_clamps();
    test_read_rpm();
    test_zero_rpm_is_a_value_not_an_error();
    test_an_out_of_range_rpm_is_not_a_reading();

    (void)test_rmtree(root);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
