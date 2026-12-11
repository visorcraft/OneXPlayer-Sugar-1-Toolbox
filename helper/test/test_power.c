/* Power sysfs tests, against temporary directories shaped like the real
 * /sys/class/onexsugar/bypass and /sys/class/power_supply trees. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/power.h"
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
static char bypass[320];
static char supply[320];

static void write_at(const char *dir, const char *name, const char *body) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("FAIL cannot write %s\n", path);
        failures++;
        return;
    }
    fputs(body, f);
    fclose(f);
}

static long read_at(const char *dir, const char *name) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    if (!f) return -999999;
    long v = -999999;
    if (fscanf(f, "%ld", &v) != 1) v = -999999;
    fclose(f);
    return v;
}

static void make_supply(const char *name, const char *type, const char *online) {
    char dir[512];
    snprintf(dir, sizeof dir, "%s/%s", supply, name);
    mkdir(dir, 0755);
    write_at(dir, "type", type);
    if (online) write_at(dir, "online", online);
}

static void reset_tree(void) {
    if (test_rmtree(root) != 0) {
        printf("FAIL could not clear %s\n", root);
        failures++;
    }
    mkdir(root, 0755);
    snprintf(bypass, sizeof bypass, "%s/bypass", root);
    snprintf(supply, sizeof supply, "%s/power_supply", root);
    mkdir(bypass, 0755);
    mkdir(supply, 0755);
    write_at(bypass, "bypass_mode", "0\n");
    write_at(bypass, "max_capacity", "100\n");
}

static void test_open_finds_both_nodes(void) {
    reset_tree();
    power_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(power_open(&dev, bypass), 0);
    CHECK(strstr(dev.bypass_path, "bypass_mode") != NULL);
    CHECK(strstr(dev.capacity_path, "max_capacity") != NULL);
}

static void test_open_rejects_missing_nodes(void) {
    reset_tree();
    char path[512];

    snprintf(path, sizeof path, "%s/bypass_mode", bypass);
    unlink(path);

    power_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(power_open(&dev, bypass), -1);

    reset_tree();
    snprintf(path, sizeof path, "%s/max_capacity", bypass);
    unlink(path);

    memset(&dev, 0, sizeof dev);
    CHECK_EQ(power_open(&dev, bypass), -1);
}

static void test_read_round_trips(void) {
    reset_tree();
    power_dev_t dev;
    power_open(&dev, bypass);

    int v = -1;
    CHECK_EQ(power_read_bypass(&dev, &v), 0);
    CHECK_EQ(v, 0);
    CHECK_EQ(power_read_capacity(&dev, &v), 0);
    CHECK_EQ(v, 100);
}

static void test_write_round_trips(void) {
    reset_tree();
    power_dev_t dev;
    power_open(&dev, bypass);

    CHECK_EQ(power_write_bypass(&dev, 1), 0);
    CHECK_EQ(read_at(bypass, "bypass_mode"), 1);

    CHECK_EQ(power_write_capacity(&dev, 80), 0);
    CHECK_EQ(read_at(bypass, "max_capacity"), 80);
}

static void test_write_does_not_clamp(void) {
    /* Clamping is power_policy's job, and the caller has already done it.
     * This layer writes exactly what it is given. */
    reset_tree();
    power_dev_t dev;
    power_open(&dev, bypass);

    CHECK_EQ(power_write_capacity(&dev, 250), 0);
    CHECK_EQ(read_at(bypass, "max_capacity"), 250);

    CHECK_EQ(power_write_bypass(&dev, 7), 0);
    CHECK_EQ(read_at(bypass, "bypass_mode"), 7);
}

static void test_write_reports_success_even_if_the_node_disagrees(void) {
    /* A real driver may clamp or reject. The write call reports that the
     * write happened; reading back is the caller's job, and the helper does
     * it on every write. */
    reset_tree();
    power_dev_t dev;
    power_open(&dev, bypass);

    write_at(bypass, "max_capacity", "100\n"); /* pretend the driver clamped */
    CHECK_EQ(power_write_capacity(&dev, 80), 0);
}

static void test_charger_online_when_usb_is_online(void) {
    reset_tree();
    make_supply("usb", "USB_PD", "1");
    make_supply("battery", "Battery", "");

    int online = -1;
    CHECK_EQ(power_charger_online(supply, &online), 0);
    CHECK_EQ(online, 1);
}

static void test_charger_online_for_wireless(void) {
    reset_tree();
    make_supply("wireless", "Wireless", "1");

    int online = -1;
    CHECK_EQ(power_charger_online(supply, &online), 0);
    CHECK_EQ(online, 1);
}

static void test_charger_offline_when_nothing_is_online(void) {
    reset_tree();
    make_supply("usb", "USB_PD", "0");
    make_supply("wireless", "Wireless", "0");
    make_supply("battery", "Battery", "");

    int online = -1;
    CHECK_EQ(power_charger_online(supply, &online), 0);
    CHECK_EQ(online, 0);
}

static void test_battery_alone_is_not_a_charger(void) {
    reset_tree();
    make_supply("battery", "Battery", "1");

    int online = -1;
    CHECK_EQ(power_charger_online(supply, &online), 0);
    CHECK_EQ(online, 0);
}

static void test_charger_reports_a_missing_directory(void) {
    int online = -1;
    CHECK_EQ(power_charger_online("/nonexistent-sugartoolbox/supply", &online), -1);
}

static void test_null_arguments(void) {
    reset_tree();
    power_dev_t dev;
    power_open(&dev, bypass);

    CHECK_EQ(power_open(NULL, bypass), -1);
    CHECK_EQ(power_open(&dev, NULL), -1);
    CHECK_EQ(power_read_bypass(NULL, NULL), -1);
    CHECK_EQ(power_write_bypass(NULL, 1), -1);
    CHECK_EQ(power_charger_online(NULL, NULL), -1);
}

int main(void) {
    snprintf(root, sizeof root, "/tmp/power-test-%d", (int)getpid());

    test_open_finds_both_nodes();
    test_open_rejects_missing_nodes();
    test_read_round_trips();
    test_write_round_trips();
    test_write_does_not_clamp();
    test_write_reports_success_even_if_the_node_disagrees();
    test_charger_online_when_usb_is_online();
    test_charger_online_for_wireless();
    test_charger_offline_when_nothing_is_online();
    test_battery_alone_is_not_a_charger();
    test_charger_reports_a_missing_directory();
    test_null_arguments();

    (void)test_rmtree(root);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
