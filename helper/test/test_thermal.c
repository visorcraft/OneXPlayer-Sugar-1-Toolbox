/* Thermal discovery and reading tests. Builds a temporary directory shaped
 * like /sys/class/thermal so the logic runs on the host. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/thermal.h"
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

static void write_file(const char *dir, const char *name, const char *body) {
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

/* Creates <root>/<zone> with a type file and, unless temp is NULL, a temp
 * file. A NULL temp leaves the file absent. */
static void make_zone(const char *zone, const char *type, const char *temp) {
    char dir[512];
    snprintf(dir, sizeof dir, "%s/%s", root, zone);
    mkdir(dir, 0755);
    write_file(dir, "type", type);
    if (temp) write_file(dir, "temp", temp);
}

static void reset_tree(void) {
    if (test_rmtree(root) != 0) {
        printf("FAIL could not clear %s\n", root);
        failures++;
    }
    mkdir(root, 0755);
}

static int has_type(const thermal_set_t *set, const char *type) {
    for (int i = 0; i < set->count; i++) {
        if (strcmp(set->zones[i].type, type) == 0) return 1;
    }
    return 0;
}

static void test_matched_by_type_not_number(void) {
    reset_tree();
    /* Deliberately put the interesting zones at the numbers they occupy on
     * the real device, so a number-based implementation would pass by luck. */
    make_zone("thermal_zone10", "cpuss-0", "43600");
    make_zone("thermal_zone26", "cpu-1-2-1", "69100");
    make_zone("thermal_zone48", "gpuss-7", "42600");

    thermal_set_t set;
    memset(&set, 0, sizeof set);
    CHECK_EQ(thermal_discover(&set, root), 0);
    CHECK_EQ(set.count, 3);
    CHECK(has_type(&set, "cpuss-0"));
    CHECK(has_type(&set, "cpu-1-2-1"));
    CHECK(has_type(&set, "gpuss-7"));
}

static void test_bogus_zones_excluded(void) {
    reset_tree();
    /* cam-flash-therm reads 107 C on a device with no camera. A rule over
     * every zone would shut the device down. */
    make_zone("thermal_zone56", "cam-flash-therm", "106923");
    make_zone("thermal_zone38", "camera-0", "38100");
    make_zone("thermal_zone39", "camera-1", "37700");
    make_zone("thermal_zone64", "pm8550b_tz", "34328");
    make_zone("thermal_zone53", "socd", "0");
    make_zone("thermal_zone57", "wlan-therm", "36070");
    make_zone("thermal_zone72", "battery", "27000");
    make_zone("thermal_zone3", "vbat", "4384");
    make_zone("thermal_zone49", "mdmss-0", "40300");
    make_zone("thermal_zone37", "ddr", "41200");
    make_zone("thermal_zone36", "video", "44700");
    make_zone("thermal_zone9", "aoss-0", "40100");
    make_zone("thermal_zone30", "nsphvx-0", "38100");
    /* One real zone so the set is not empty. */
    make_zone("thermal_zone10", "cpuss-0", "43600");

    thermal_set_t set;
    memset(&set, 0, sizeof set);
    CHECK_EQ(thermal_discover(&set, root), 0);
    CHECK_EQ(set.count, 1);
    CHECK(has_type(&set, "cpuss-0"));
    CHECK(!has_type(&set, "cam-flash-therm"));

    int hottest = -1;
    CHECK_EQ(thermal_read_hottest(&set, &hottest), 0);
    CHECK_EQ(hottest, 43600);
}

static void test_all_twenty_seven_real_zones(void) {
    reset_tree();
    const char *types[27] = {
        "cpuss-0", "cpuss-1", "cpuss-2", "cpuss-3",
        "cpu-0-0-0", "cpu-0-1-0",
        "cpu-1-0-0", "cpu-1-0-1", "cpu-1-1-0", "cpu-1-1-1",
        "cpu-1-2-0", "cpu-1-2-1", "cpu-1-2-2",
        "cpu-2-0-0", "cpu-2-0-1", "cpu-2-1-0", "cpu-2-1-1",
        "cpu-2-2-0", "cpu-2-2-1",
        "gpuss-0", "gpuss-1", "gpuss-2", "gpuss-3",
        "gpuss-4", "gpuss-5", "gpuss-6", "gpuss-7"};
    for (int i = 0; i < 27; i++) {
        char zone[64], temp[32];
        snprintf(zone, sizeof zone, "thermal_zone%d", i);
        snprintf(temp, sizeof temp, "%d", 40000 + i * 100);
        make_zone(zone, types[i], temp);
    }

    thermal_set_t set;
    memset(&set, 0, sizeof set);
    CHECK_EQ(thermal_discover(&set, root), 0);
    CHECK_EQ(set.count, 27);
}

static void test_hottest_is_the_maximum(void) {
    reset_tree();
    make_zone("thermal_zone10", "cpuss-0", "43600");
    make_zone("thermal_zone26", "cpu-1-2-1", "69100");
    make_zone("thermal_zone48", "gpuss-7", "42600");

    thermal_set_t set;
    memset(&set, 0, sizeof set);
    thermal_discover(&set, root);

    int hottest = -1;
    CHECK_EQ(thermal_read_hottest(&set, &hottest), 0);
    CHECK_EQ(hottest, 69100);
}

static void test_insane_readings_dropped(void) {
    reset_tree();
    make_zone("thermal_zone1", "cpuss-0", "0");        /* sensor absent */
    make_zone("thermal_zone2", "cpuss-1", "-40960");   /* faulted */
    make_zone("thermal_zone3", "cpuss-2", "200000");   /* past any real die */
    make_zone("thermal_zone4", "cpuss-3", "");         /* empty file */
    make_zone("thermal_zone5", "gpuss-0", NULL);       /* file missing */
    make_zone("thermal_zone6", "gpuss-1", "45500");    /* the only sane one */

    thermal_set_t set;
    memset(&set, 0, sizeof set);
    thermal_discover(&set, root);
    CHECK_EQ(set.count, 6);

    int hottest = -1;
    CHECK_EQ(thermal_read_hottest(&set, &hottest), 0);
    CHECK_EQ(hottest, 45500);
}

static void test_all_insane_returns_error(void) {
    reset_tree();
    make_zone("thermal_zone1", "cpuss-0", "0");
    make_zone("thermal_zone2", "cpuss-1", "-40960");
    make_zone("thermal_zone3", "cpuss-2", "200000");

    thermal_set_t set;
    memset(&set, 0, sizeof set);
    thermal_discover(&set, root);

    int hottest = 999;
    CHECK_EQ(thermal_read_hottest(&set, &hottest), -1);
    CHECK_EQ(hottest, 0);
}

static void test_empty_tree(void) {
    reset_tree();

    thermal_set_t set;
    memset(&set, 0, sizeof set);
    CHECK_EQ(thermal_discover(&set, root), 0);
    CHECK_EQ(set.count, 0);

    int hottest = 999;
    CHECK_EQ(thermal_read_hottest(&set, &hottest), -1);
    CHECK_EQ(hottest, 0);
}

/* The scan stops at the cap. A set that is short of what the kernel exposes
 * has to say so, or the hottest reading quietly ignores the rest. */
static void test_more_zones_than_the_cap_is_reported(void) {
    reset_tree();
    for (int i = 0; i < THERMAL_MAX_ZONES + 8; i++) {
        char zone[64];
        snprintf(zone, sizeof zone, "thermal_zone%d", i);
        make_zone(zone, "cpuss-0", "41000");
    }

    thermal_set_t set;
    CHECK_EQ(thermal_discover(&set, root), 0);
    CHECK_EQ(set.count, THERMAL_MAX_ZONES);
    CHECK_EQ(set.truncated, 1);
}

static void test_a_set_under_the_cap_is_not_truncated(void) {
    reset_tree();
    for (int i = 0; i < 27; i++) {
        char zone[64];
        snprintf(zone, sizeof zone, "thermal_zone%d", i);
        make_zone(zone, "cpuss-0", "41000");
    }

    thermal_set_t set;
    CHECK_EQ(thermal_discover(&set, root), 0);
    CHECK_EQ(set.count, 27);
    CHECK_EQ(set.truncated, 0);
}

int main(void) {
    snprintf(root, sizeof root, "/tmp/thermal-test-%d", (int)getpid());
    reset_tree();

    test_matched_by_type_not_number();
    test_bogus_zones_excluded();
    test_all_twenty_seven_real_zones();
    test_hottest_is_the_maximum();
    test_insane_readings_dropped();
    test_all_insane_returns_error();
    test_empty_tree();
    test_more_zones_than_the_cap_is_reported();
    test_a_set_under_the_cap_is_not_truncated();

    (void)test_rmtree(root);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
