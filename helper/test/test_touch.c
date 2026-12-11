#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/touch.h"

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
static struct uinput_setup last_setup;
static struct uinput_abs_setup abs_setups[16];
static int abs_setup_count;
static int create_calls;
static int destroy_calls;
static int direct_calls;
static int key_bits[KEY_MAX + 1];
static int abs_bits[ABS_MAX + 1];

int __wrap_ioctl(int fd, unsigned long request, ...) {
    (void)fd;
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);

    if (request == UI_DEV_SETUP) {
        last_setup = *(const struct uinput_setup *)arg;
        return 0;
    }
    if (request == UI_ABS_SETUP) {
        if (abs_setup_count < (int)(sizeof abs_setups / sizeof abs_setups[0])) {
            abs_setups[abs_setup_count] = *(const struct uinput_abs_setup *)arg;
        }
        abs_setup_count++;
        return 0;
    }
    if (request == UI_DEV_CREATE) {
        create_calls++;
        return 0;
    }
    if (request == UI_DEV_DESTROY) {
        destroy_calls++;
        return 0;
    }
    if (request == UI_SET_PROPBIT && (int)(intptr_t)arg == INPUT_PROP_DIRECT) {
        direct_calls++;
        return 0;
    }
    if (request == UI_SET_KEYBIT) {
        int code = (int)(intptr_t)arg;
        if (code >= 0 && code <= KEY_MAX) key_bits[code]++;
        return 0;
    }
    if (request == UI_SET_ABSBIT) {
        int code = (int)(intptr_t)arg;
        if (code >= 0 && code <= ABS_MAX) abs_bits[code]++;
        return 0;
    }
    return 0;
}

static void reset_fixture(void) {
    unlink(path);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0);
    close(fd);
    memset(&last_setup, 0, sizeof last_setup);
    memset(abs_setups, 0, sizeof abs_setups);
    memset(key_bits, 0, sizeof key_bits);
    memset(abs_bits, 0, sizeof abs_bits);
    abs_setup_count = 0;
    create_calls = 0;
    destroy_calls = 0;
    direct_calls = 0;
}

static const struct uinput_abs_setup *abs_setup(int code) {
    for (int i = 0; i < abs_setup_count && i < (int)(sizeof abs_setups / sizeof abs_setups[0]); i++) {
        if (abs_setups[i].code == code) return &abs_setups[i];
    }
    return NULL;
}

static void check_panel(int panel, const char *name, int max_y) {
    reset_fixture();
    touch_dev_t dev;
    CHECK_EQ(touch_open(&dev, panel, path), 0);
    CHECK(strcmp(last_setup.name, name) == 0);
    CHECK_EQ(create_calls, 1);
    CHECK_EQ(direct_calls, 1);
    CHECK_EQ(key_bits[BTN_TOUCH], 1);

    const int codes[] = {
        ABS_MT_SLOT, ABS_MT_TRACKING_ID, ABS_MT_POSITION_X,
        ABS_MT_POSITION_Y, ABS_MT_TOUCH_MAJOR, ABS_MT_PRESSURE,
    };
    for (size_t i = 0; i < sizeof codes / sizeof codes[0]; i++) {
        CHECK_EQ(abs_bits[codes[i]], 1);
        CHECK(abs_setup(codes[i]) != NULL);
    }
    CHECK_EQ(abs_setup(ABS_MT_SLOT)->absinfo.minimum, 0);
    CHECK_EQ(abs_setup(ABS_MT_SLOT)->absinfo.maximum, 9);
    CHECK_EQ(abs_setup(ABS_MT_TRACKING_ID)->absinfo.minimum, 0);
    CHECK_EQ(abs_setup(ABS_MT_TRACKING_ID)->absinfo.maximum, 10);
    CHECK_EQ(abs_setup(ABS_MT_POSITION_X)->absinfo.minimum, 0);
    CHECK_EQ(abs_setup(ABS_MT_POSITION_X)->absinfo.maximum, 1080);
    CHECK_EQ(abs_setup(ABS_MT_POSITION_Y)->absinfo.minimum, 0);
    CHECK_EQ(abs_setup(ABS_MT_POSITION_Y)->absinfo.maximum, max_y);
    CHECK_EQ(abs_setup(ABS_MT_TOUCH_MAJOR)->absinfo.maximum, 255);
    CHECK_EQ(abs_setup(ABS_MT_PRESSURE)->absinfo.maximum, 255);
    touch_close(&dev);
    CHECK_EQ(destroy_calls, 1);
}

static void test_panel_zero(void) {
    check_panel(0, "hyn_ts", 2160);
}

static void test_panel_one(void) {
    check_panel(1, "hyn_ts2", 1240);
}

static void test_open_rejects_bad_arguments_and_missing_node(void) {
    reset_fixture();
    touch_dev_t dev;
    CHECK_EQ(touch_open(&dev, -1, path), -1);
    CHECK_EQ(touch_open(&dev, 2, path), -1);
    CHECK_EQ(touch_open(&dev, 0, NULL), -1);
    CHECK_EQ(touch_open(NULL, 0, path), -1);
    unlink(path);
    CHECK_EQ(touch_open(&dev, 0, path), -1);
    CHECK_EQ(create_calls, 0);
}

static void test_emit_writes_exact_events_in_order(void) {
    reset_fixture();
    touch_dev_t dev;
    CHECK_EQ(touch_open(&dev, 1, path), 0);

    struct input_event input[4];
    memset(input, 0, sizeof input);
    for (int i = 0; i < 4; i++) {
        input[i].type = EV_ABS;
        input[i].code = (unsigned short)(ABS_MT_SLOT + i);
        input[i].value = 100 + i;
    }
    CHECK_EQ(touch_emit(&dev, input, 4), 0);
    touch_close(&dev);

    struct input_event output[4];
    int fd = open(path, O_RDONLY);
    CHECK(fd >= 0);
    CHECK_EQ(read(fd, output, sizeof output), (long)sizeof output);
    close(fd);
    CHECK_EQ(memcmp(output, input, sizeof input), 0);
    CHECK_EQ(touch_emit(&dev, input, 4), -1);
}

static void test_emit_rejects_bad_arguments(void) {
    reset_fixture();
    touch_dev_t dev;
    struct input_event event;
    CHECK_EQ(touch_open(&dev, 0, path), 0);
    CHECK_EQ(touch_emit(NULL, &event, 1), -1);
    CHECK_EQ(touch_emit(&dev, NULL, 1), -1);
    CHECK_EQ(touch_emit(&dev, NULL, 0), -1);
    CHECK_EQ(touch_emit(&dev, &event, -1), -1);
    touch_close(&dev);
    touch_close(NULL);
}

int main(void) {
    snprintf(path, sizeof path, "/tmp/touch-test-%d", (int)getpid());
    test_panel_zero();
    test_panel_one();
    test_open_rejects_bad_arguments_and_missing_node();
    test_emit_writes_exact_events_in_order();
    test_emit_rejects_bad_arguments();
    unlink(path);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
