/* Lighting HID discovery and transport tests against temporary device trees. */
#define _POSIX_C_SOURCE 200809L

#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/light.h"
#include "test_util.h"

/* Counts opens of a controller node, so a test can tell one open per frame
 * from one open for a whole send. light.c calls open() by name, and a
 * definition in this executable is what that call binds to. openat is a
 * different symbol, so forwarding to it cannot recurse. */
static int g_node_opens;

int open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    /* The stand-in for the controller node is a regular file, and a
     * character device has no file offset: every frame is a whole
     * transfer. Appending is what makes the stand-in behave like the
     * device it stands for, where a fresh open would otherwise start at
     * offset 0 and overwrite the frame before it. */
    int is_node = strstr(path, "hidraw") != NULL;
    int fd = openat(AT_FDCWD, path, flags | (is_node ? O_APPEND : 0), mode);
    if (fd >= 0 && is_node) g_node_opens++;
    return fd;
}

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
static char hidraw_root[320];
static char dev_root[320];

static void write_at(const char *dir, const char *name, const void *body, size_t n) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("FAIL cannot write %s\n", path);
        failures++;
        return;
    }
    fwrite(body, 1, n, f);
    fclose(f);
}

static void make_interface(int index, const char *hid_id, int input, int make_node) {
    char name[32];
    char dir[512];
    char uevent[512];
    char node[512];

    snprintf(name, sizeof name, "hidraw%d", index);
    snprintf(dir, sizeof dir, "%s/%s", hidraw_root, name);
    mkdir(dir, 0755);
    snprintf(dir, sizeof dir, "%s/%s/device", hidraw_root, name);
    mkdir(dir, 0755);
    snprintf(uevent, sizeof uevent,
             "DRIVER=hid-generic\nHID_ID=%s\nHID_PHYS=usb-0001:01:00.0-2/input%d\n",
             hid_id, input);
    write_at(dir, "uevent", uevent, strlen(uevent));

    if (make_node) {
        snprintf(node, sizeof node, "%s/%s", dev_root, name);
        write_at(dev_root, name, "", 0);
        CHECK_EQ(access(node, F_OK), 0);
    }
}

static void reset_tree(void) {
    if (test_rmtree(root) != 0) {
        printf("FAIL could not clear %s\n", root);
        failures++;
    }

    snprintf(hidraw_root, sizeof hidraw_root, "%s/sys/class/hidraw", root);
    snprintf(dev_root, sizeof dev_root, "%s/dev", root);
    mkdir(root, 0755);

    char path[512];
    snprintf(path, sizeof path, "%s/sys", root);
    mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/sys/class", root);
    mkdir(path, 0755);
    mkdir(hidraw_root, 0755);
    mkdir(dev_root, 0755);
}

static void make_four_interfaces(void) {
    for (int i = 0; i < 4; i++) {
        make_interface(i, "0003:00001A86:0000FE00", i, 1);
    }
}

static void test_open_selects_interface_two_by_identity(void) {
    reset_tree();
    make_four_interfaces();

    light_dev_t dev;
    CHECK_EQ(light_open(&dev, hidraw_root, dev_root), 0);

    char want[512];
    snprintf(want, sizeof want, "%s/hidraw2", dev_root);
    CHECK(strcmp(dev.path, want) == 0);
    light_close(&dev);
}

/* The node number follows the USB enumeration order. Nothing may be chosen
 * by name: the lighting interface is whichever entry carries /input2, even
 * when that is not the entry called hidraw2. */
static void test_open_ignores_the_device_number(void) {
    reset_tree();
    /* The lighting interface enumerated first, and hidraw2 is another one. */
    make_interface(0, "0003:00001A86:0000FE00", 2, 1);
    make_interface(1, "0003:00001A86:0000FE00", 0, 1);
    make_interface(2, "0003:00001A86:0000FE00", 1, 1);
    /* A gap in the numbering must not end the scan either. */
    make_interface(5, "0003:00001A86:0000FE00", 3, 1);

    light_dev_t dev;
    CHECK_EQ(light_open(&dev, hidraw_root, dev_root), 0);

    char want[512];
    snprintf(want, sizeof want, "%s/hidraw0", dev_root);
    CHECK(strcmp(dev.path, want) == 0);
    light_close(&dev);
}

static void test_open_rejects_a_different_hid_id(void) {
    reset_tree();
    make_four_interfaces();
    make_interface(2, "0003:00001234:00005678", 2, 1);

    light_dev_t dev;
    CHECK_EQ(light_open(&dev, hidraw_root, dev_root), -1);
}

static void test_open_requires_interface_two(void) {
    reset_tree();
    make_interface(0, "0003:00001A86:0000FE00", 0, 1);
    make_interface(1, "0003:00001A86:0000FE00", 1, 1);
    make_interface(3, "0003:00001A86:0000FE00", 3, 1);

    light_dev_t dev;
    CHECK_EQ(light_open(&dev, hidraw_root, dev_root), -1);
}

static void test_open_rejects_an_empty_tree(void) {
    reset_tree();
    light_dev_t dev;
    CHECK_EQ(light_open(&dev, hidraw_root, dev_root), -1);
}

/* The interface is there and its node is not: that is a controller which
 * cannot be reached, not one which is absent, and the two are told apart. */
static void test_open_reports_a_missing_device_node_as_unreachable(void) {
    reset_tree();
    make_four_interfaces();
    char path[512];
    snprintf(path, sizeof path, "%s/hidraw2", dev_root);
    unlink(path);

    light_dev_t dev;
    CHECK_EQ(light_open(&dev, hidraw_root, dev_root), -2);
}

static void test_open_reports_a_node_it_cannot_open_as_unreachable(void) {
    reset_tree();
    make_four_interfaces();

    /* A directory where the node should be: there, and not openable for
     * writing, which is what a permission or driver problem looks like. */
    char path[512];
    snprintf(path, sizeof path, "%s/hidraw2", dev_root);
    unlink(path);
    mkdir(path, 0755);

    light_dev_t dev;
    CHECK_EQ(light_open(&dev, hidraw_root, dev_root), -2);

    unsigned char frames[1][64];
    memset(frames[0], 0x11, sizeof frames[0]);
    CHECK_EQ(light_send_frames(hidraw_root, dev_root, frames, 1), -2);
}

static void test_write_sends_all_64_bytes_without_validation(void) {
    /* 0xFF everywhere is not a frame light_policy would ever build: there is
     * no header, no trailer and an out-of-range byte 3. This layer must write
     * it anyway, because validating is not its job. */
    reset_tree();
    make_four_interfaces();

    light_dev_t dev;
    CHECK_EQ(light_open(&dev, hidraw_root, dev_root), 0);

    unsigned char frame[64];
    memset(frame, 0xFF, sizeof frame);
    CHECK_EQ(light_write(&dev, frame), 0);
    light_close(&dev);

    char path[512];
    snprintf(path, sizeof path, "%s/hidraw2", dev_root);
    FILE *f = fopen(path, "r");
    CHECK(f != NULL);
    if (!f) return;

    unsigned char got[65];
    size_t n = fread(got, 1, sizeof got, f);
    fclose(f);
    CHECK_EQ(n, 64);
    CHECK_EQ(memcmp(got, frame, sizeof frame), 0);
}

/* How many descriptors this process holds, so a test can tell whether a call
 * left one behind. The directory's own descriptor is not counted. */
static int open_fd_count(void) {
    DIR *d = opendir("/proc/self/fd");
    if (!d) return -1;

    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        n++;
    }
    closedir(d);
    return n - 1;
}

/* Measured on the device: a descriptor the daemon had held on the controller
 * for half an hour stopped reaching the LEDs. The node had not changed, the
 * frames were byte-identical to ones that worked, and every write still
 * returned success — so the app showed the lights as on while they were
 * dark. Only a fresh open reached the controller again. Sending must
 * therefore leave nothing open. */
static void test_send_frames_leaves_no_descriptor_open(void) {
    reset_tree();
    make_four_interfaces();

    unsigned char frames[2][64];
    memset(frames, 0x11, sizeof frames);

    int before = open_fd_count();
    CHECK_EQ(light_send_frames(hidraw_root, dev_root, frames, 2), 0);
    CHECK_EQ(open_fd_count(), before);
}

static void test_send_frames_writes_every_frame_in_order(void) {
    reset_tree();
    make_four_interfaces();

    unsigned char frames[2][64];
    memset(frames[0], 0x11, sizeof frames[0]);
    memset(frames[1], 0x22, sizeof frames[1]);

    CHECK_EQ(light_send_frames(hidraw_root, dev_root, frames, 2), 0);

    char path[512];
    snprintf(path, sizeof path, "%s/hidraw2", dev_root);
    FILE *f = fopen(path, "r");
    CHECK(f != NULL);
    if (!f) return;

    unsigned char got[128];
    size_t n = fread(got, 1, sizeof got, f);
    fclose(f);
    CHECK_EQ(n, 128);
    CHECK(memcmp(got, frames[0], 64) == 0);
    CHECK(memcmp(got + 64, frames[1], 64) == 0);
}

/* Sending twice must reach the node twice, which it only does if nothing is
 * kept open between the two calls. */
static void test_send_frames_reaches_a_replaced_node(void) {
    reset_tree();
    make_four_interfaces();

    unsigned char frames[1][64];
    memset(frames[0], 0x33, sizeof frames[0]);

    CHECK_EQ(light_send_frames(hidraw_root, dev_root, frames, 1), 0);

    /* The controller went away and came back under the same name. A
     * descriptor kept from the first send would go on writing to the node
     * that was there then, and this one would stay empty. */
    char path[512];
    snprintf(path, sizeof path, "%s/hidraw2", dev_root);
    unlink(path);
    write_at(dev_root, "hidraw2", "", 0);

    CHECK_EQ(light_send_frames(hidraw_root, dev_root, frames, 1), 0);

    struct stat st;
    CHECK_EQ(stat(path, &st), 0);
    CHECK_EQ(st.st_size, 64);
}

/* Measured on the device: the controller takes two frames sent through one
 * descriptor back to back and stays dark, and takes the same two frames sent
 * through an open each and lights. So a send must open the node once per
 * frame, not once for the whole send. */
static void test_send_frames_opens_the_node_once_per_frame(void) {
    reset_tree();
    make_four_interfaces();

    unsigned char frames[2][64];
    memset(frames[0], 0x11, sizeof frames[0]);
    memset(frames[1], 0x22, sizeof frames[1]);

    g_node_opens = 0;
    CHECK_EQ(light_send_frames(hidraw_root, dev_root, frames, 2), 0);
    CHECK_EQ(g_node_opens, 2);
}

static void test_send_frames_reports_no_controller(void) {
    reset_tree();
    unsigned char frames[1][64];
    memset(frames[0], 0x44, sizeof frames[0]);
    CHECK_EQ(light_send_frames(hidraw_root, dev_root, frames, 1), -1);
}

static void test_send_frames_rejects_bad_arguments(void) {
    reset_tree();
    make_four_interfaces();

    unsigned char frames[1][64];
    memset(frames[0], 0x55, sizeof frames[0]);

    CHECK_EQ(light_send_frames(NULL, dev_root, frames, 1), -1);
    CHECK_EQ(light_send_frames(hidraw_root, NULL, frames, 1), -1);
    CHECK_EQ(light_send_frames(hidraw_root, dev_root, NULL, 1), -1);
    CHECK_EQ(light_send_frames(hidraw_root, dev_root, frames, 0), -1);
}

/* Finding must not open anything: the app polls once a second, and a poll
 * that opened the controller would write to it. */
static void test_find_reports_the_node_without_opening_it(void) {
    reset_tree();
    make_four_interfaces();

    char path[512];
    int before = open_fd_count();
    CHECK_EQ(light_find(hidraw_root, dev_root, path, sizeof path), 0);
    CHECK_EQ(open_fd_count(), before);

    char want[512];
    snprintf(want, sizeof want, "%s/hidraw2", dev_root);
    CHECK(strcmp(path, want) == 0);
}

static void test_find_reports_no_controller(void) {
    reset_tree();
    char path[512];
    path[0] = 'x';
    CHECK_EQ(light_find(hidraw_root, dev_root, path, sizeof path), -1);
    CHECK_EQ(path[0], '\0');
}

static void test_null_arguments(void) {
    reset_tree();
    make_four_interfaces();

    light_dev_t dev;
    unsigned char frame[64] = {0};
    CHECK_EQ(light_open(NULL, hidraw_root, dev_root), -1);
    CHECK_EQ(light_open(&dev, NULL, dev_root), -1);
    CHECK_EQ(light_open(&dev, hidraw_root, NULL), -1);
    CHECK_EQ(light_write(NULL, frame), -1);
    CHECK_EQ(light_write(&dev, NULL), -1);
    light_close(NULL);
}

/* The controller drops off the USB bus and comes back on a different node, as
 * it does after an MCU power cycle: hidraw2 stops being the lighting
 * interface and input2 moves to hidraw3. Measured on the device — the helper
 * kept writing to a deleted node and reported success, so the app showed the
 * lights as on while they were dark. */
int main(void) {
    snprintf(root, sizeof root, "/tmp/light-test-%d", (int)getpid());

    test_open_selects_interface_two_by_identity();
    test_open_ignores_the_device_number();
    test_open_rejects_a_different_hid_id();
    test_open_requires_interface_two();
    test_open_rejects_an_empty_tree();
    test_open_reports_a_missing_device_node_as_unreachable();
    test_open_reports_a_node_it_cannot_open_as_unreachable();
    test_write_sends_all_64_bytes_without_validation();
    test_send_frames_leaves_no_descriptor_open();
    test_send_frames_writes_every_frame_in_order();
    test_send_frames_reaches_a_replaced_node();
    test_send_frames_opens_the_node_once_per_frame();
    test_send_frames_reports_no_controller();
    test_send_frames_rejects_bad_arguments();
    test_find_reports_the_node_without_opening_it();
    test_find_reports_no_controller();
    test_null_arguments();

    (void)test_rmtree(root);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}