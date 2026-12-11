#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "../src/pad.h"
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
static char input_root[320];
static char fifo_path[384];
static char uinput_path[384];
static char expected_dev_path[64];
static int fifo_holder = -1;
static int grab_should_fail = 0;
static int grab_calls = 0;
static int create_calls = 0;
static int destroy_calls = 0;
static int setup_calls = 0;
static int abs_calls = 0;
static int sleep_calls = 0;
static int key_bits[KEY_MAX + 1];
static int ev_key_calls = 0;
static int ev_syn_calls = 0;
static struct uinput_setup last_setup;
static char power_at_sleep[32];
static char mcu_path[384];
/* Every capability the device under test declares, and what it calls itself. */
static unsigned long declared[64];
static int declared_count;
static char setup_name[128];
static unsigned short setup_bus;

static int is_declared(unsigned long request, unsigned long bit) {
    for (int i = 0; i < declared_count; i++) {
        if (declared[i] == ((request << 32) | bit)) return 1;
    }
    return 0;
}

int __real_open(const char *path, int flags, ...);

int __wrap_open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }

    if (strcmp(path, expected_dev_path) == 0) {
        return __real_open(fifo_path, flags, mode);
    }
    return __real_open(path, flags, mode);
}

int __wrap_ioctl(int fd, unsigned long request, ...) {
    (void)fd;
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);

    if (request == EVIOCGRAB) {
        grab_calls++;
        return grab_should_fail ? -1 : 0;
    }
    if (request == EVIOCGABS(ABS_X) || request == EVIOCGABS(ABS_Y) ||
        request == EVIOCGABS(ABS_RX) || request == EVIOCGABS(ABS_RY)) {
        struct input_absinfo *info = arg;
        memset(info, 0, sizeof *info);
        info->minimum = -32768;
        info->maximum = 32767;
        abs_calls++;
        return 0;
    }
    if (request == EVIOCGABS(ABS_Z) || request == EVIOCGABS(ABS_RZ)) {
        struct input_absinfo *info = arg;
        memset(info, 0, sizeof *info);
        info->maximum = 255;
        abs_calls++;
        return 0;
    }
    if (request == EVIOCGABS(ABS_HAT0X) || request == EVIOCGABS(ABS_HAT0Y)) {
        struct input_absinfo *info = arg;
        memset(info, 0, sizeof *info);
        info->minimum = -1;
        info->maximum = 1;
        abs_calls++;
        return 0;
    }
    if (request == UI_SET_EVBIT || request == UI_SET_KEYBIT || request == UI_SET_ABSBIT ||
        request == UI_SET_RELBIT || request == UI_SET_PROPBIT) {
        if (declared_count < (int)(sizeof declared / sizeof declared[0])) {
            declared[declared_count++] = (request << 32) | (unsigned long)(uintptr_t)arg;
        }
        if (request == UI_SET_EVBIT && (int)(intptr_t)arg == EV_KEY) ev_key_calls++;
        if (request == UI_SET_EVBIT && (int)(intptr_t)arg == EV_SYN) ev_syn_calls++;
        if (request == UI_SET_KEYBIT) {
            int code = (int)(intptr_t)arg;
            if (code >= 0 && code <= KEY_MAX) key_bits[code]++;
        }
        return 0;
    }
    if (request == UI_DEV_SETUP) {
        const struct uinput_setup *setup = arg;
        snprintf(setup_name, sizeof setup_name, "%s", setup->name);
        setup_bus = setup->id.bustype;
        setup_calls++;
        last_setup = *(const struct uinput_setup *)arg;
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
    return 0;
}

int __wrap_nanosleep(const struct timespec *req, struct timespec *rem) {
    (void)rem;
    CHECK_EQ(req->tv_sec, 3);
    sleep_calls++;

    FILE *f = fopen(mcu_path, "r");
    if (f) {
        fgets(power_at_sleep, sizeof power_at_sleep, f);
        fclose(f);
    }
    return 0;
}

static void write_path(const char *path, const char *body) {
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("FAIL cannot write %s\n", path);
        failures++;
        return;
    }
    fputs(body, f);
    fclose(f);
}

static void write_at(const char *dir, const char *name, const char *body) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    write_path(path, body);
}

static void make_event(const char *event, const char *name) {
    char dir[512];
    char device[520];
    snprintf(dir, sizeof dir, "%s/%s", input_root, event);
    snprintf(device, sizeof device, "%s/device", dir);
    mkdir(dir, 0755);
    mkdir(device, 0755);
    write_at(device, "name", name);
}

static void reset_tree(void) {
    if (test_rmtree(root) != 0) failures++;
    mkdir(root, 0755);
    mkdir(input_root, 0755);

    snprintf(fifo_path, sizeof fifo_path, "%s/controller-fifo", root);
    snprintf(uinput_path, sizeof uinput_path, "%s/uinput", root);
    snprintf(mcu_path, sizeof mcu_path, "%s/mcu_power_on", root);
    CHECK_EQ(mkfifo(fifo_path, 0600), 0);
    fifo_holder = open(fifo_path, O_RDWR);
    CHECK(fifo_holder >= 0);

    int fd = open(uinput_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0);
    close(fd);

    snprintf(expected_dev_path, sizeof expected_dev_path, "/dev/input/event7");
    make_event("event3", "Gamepad\n");
    make_event("event4", "hyn_ts\n");
    make_event("event5", "pmic_pwrkey\n");
    make_event("event7", "Microsoft X-Box 360 pad\n");

    grab_should_fail = 0;
    grab_calls = 0;
    create_calls = 0;
    destroy_calls = 0;
    setup_calls = 0;
    abs_calls = 0;
    sleep_calls = 0;
    memset(key_bits, 0, sizeof key_bits);
    memset(&last_setup, 0, sizeof last_setup);
    ev_key_calls = 0;
    ev_syn_calls = 0;
    power_at_sleep[0] = '\0';
    declared_count = 0;
    setup_name[0] = '\0';
    setup_bus = 0;
}

static void close_fifo_holder(void) {
    if (fifo_holder >= 0) close(fifo_holder);
    fifo_holder = -1;
}

static void test_open_discovers_the_controller_by_name(void) {
    reset_tree();
    pad_dev_t dev;
    CHECK_EQ(pad_open(&dev, input_root, uinput_path), 0);
    CHECK(strstr(dev.physical_path, "event7") != NULL);
    CHECK_EQ(grab_calls, 1);
    CHECK_EQ(setup_calls, 1);
    CHECK_EQ(create_calls, 1);
    CHECK_EQ(abs_calls, 8);
    pad_close(&dev);
    close_fifo_holder();
}

static void test_open_rejects_a_tree_without_the_exact_name(void) {
    reset_tree();
    char name_path[512];
    snprintf(name_path, sizeof name_path, "%s/event7/device/name", input_root);
    write_path(name_path, "Microsoft X-Box 360 pad \n");

    pad_dev_t dev;
    CHECK_EQ(pad_open(&dev, input_root, uinput_path), -1);

    unlink(name_path);
    write_path(name_path, "Gamepad\n");
    CHECK_EQ(pad_open(&dev, input_root, uinput_path), -1);
    close_fifo_holder();
}

static void test_open_rejects_a_missing_event_node(void) {
    reset_tree();
    close(fifo_holder);
    fifo_holder = -1;
    unlink(fifo_path);

    pad_dev_t dev;
    CHECK_EQ(pad_open(&dev, input_root, uinput_path), -1);
}

static void test_open_requires_uinput(void) {
    reset_tree();
    unlink(uinput_path);
    pad_dev_t dev;
    CHECK_EQ(pad_open(&dev, input_root, uinput_path), -1);
    close_fifo_holder();

    reset_tree();
    CHECK_EQ(chmod(uinput_path, 0400), 0);
    CHECK_EQ(pad_open(&dev, input_root, uinput_path), -1);
    close_fifo_holder();
}

static void test_open_rejects_a_failed_grab(void) {
    reset_tree();
    grab_should_fail = 1;
    pad_dev_t dev;
    CHECK_EQ(pad_open(&dev, input_root, uinput_path), -1);
    CHECK_EQ(create_calls, 0);
    close_fifo_holder();
}

static void test_read_returns_only_complete_events(void) {
    reset_tree();
    pad_dev_t dev;
    CHECK_EQ(pad_open(&dev, input_root, uinput_path), 0);

    struct input_event input[2];
    memset(input, 0, sizeof input);
    input[0].type = EV_KEY;
    input[0].code = BTN_A;
    input[0].value = 1;
    input[1].type = EV_ABS;
    input[1].code = ABS_X;
    input[1].value = 1234;
    CHECK_EQ(write(fifo_holder, input, sizeof input), (long)sizeof input);

    struct input_event output[4];
    memset(output, 0x5a, sizeof output);
    CHECK_EQ(pad_read(&dev, output, 4), 2);
    CHECK_EQ(memcmp(output, input, sizeof input), 0);
    const unsigned char *rest = (const unsigned char *)output + sizeof input;
    for (size_t i = 0; i < sizeof output - sizeof input; i++) CHECK_EQ(rest[i], 0x5a);

    pad_close(&dev);
    CHECK_EQ(pad_read(&dev, output, 4), -1);
    close_fifo_holder();
}

static void test_emit_preserves_every_event_in_order(void) {
    reset_tree();
    pad_dev_t dev;
    CHECK_EQ(pad_open(&dev, input_root, uinput_path), 0);

    struct input_event input[3];
    memset(input, 0, sizeof input);
    for (int i = 0; i < 3; i++) {
        input[i].type = EV_KEY;
        input[i].code = (unsigned short)(BTN_A + i);
        input[i].value = 10 + i;
    }
    CHECK_EQ(pad_emit(&dev, input, 3), 0);
    pad_close(&dev);

    struct input_event output[3];
    int fd = open(uinput_path, O_RDONLY);
    CHECK(fd >= 0);
    CHECK_EQ(read(fd, output, sizeof output), (long)sizeof output);
    close(fd);
    CHECK_EQ(memcmp(output, input, sizeof input), 0);
    CHECK_EQ(grab_calls, 2);
    CHECK_EQ(destroy_calls, 1);
    close_fifo_holder();
}

/* Android's input system never registers a device that only has relative
 * axes: measured on the device, such a mouse is created by the kernel and
 * then ignored, so no pointer exists. The same device with a button declared
 * is adopted, and this shape is adopted as a mouse with scroll. */
static void test_mouse_device_is_a_shape_android_adopts(void) {
    reset_tree();
    int fd = pad_mouse_open(uinput_path);
    CHECK(fd >= 0);
    CHECK_EQ(create_calls, 1);

    CHECK(strcmp(setup_name, "Sugar Toolbox Mouse") == 0);
    CHECK_EQ(setup_bus, BUS_USB);
    CHECK(is_declared(UI_SET_EVBIT, EV_REL));
    CHECK(is_declared(UI_SET_EVBIT, EV_KEY));
    CHECK(is_declared(UI_SET_RELBIT, REL_X));
    CHECK(is_declared(UI_SET_RELBIT, REL_Y));
    CHECK(is_declared(UI_SET_RELBIT, REL_WHEEL));
    CHECK(is_declared(UI_SET_RELBIT, REL_HWHEEL));
    CHECK(is_declared(UI_SET_KEYBIT, BTN_LEFT));
    CHECK(is_declared(UI_SET_KEYBIT, BTN_RIGHT));
    CHECK(is_declared(UI_SET_PROPBIT, INPUT_PROP_POINTER));

    CHECK_EQ(pad_mouse_emit(fd, 11, -7), 0);
    CHECK_EQ(pad_mouse_emit_key(fd, BTN_LEFT, 1), 0);
    CHECK_EQ(pad_mouse_emit_rel(fd, REL_WHEEL, -1), 0);
    pad_mouse_close(fd);
    CHECK_EQ(destroy_calls, 1);

    struct input_event output[7];
    int read_fd = open(uinput_path, O_RDONLY);
    CHECK(read_fd >= 0);
    CHECK_EQ(read(read_fd, output, sizeof output), (long)sizeof output);
    close(read_fd);

    CHECK_EQ(output[0].type, EV_REL);
    CHECK_EQ(output[0].code, REL_X);
    CHECK_EQ(output[0].value, 11);
    CHECK_EQ(output[1].type, EV_REL);
    CHECK_EQ(output[1].code, REL_Y);
    CHECK_EQ(output[1].value, -7);
    CHECK_EQ(output[2].type, EV_SYN);

    CHECK_EQ(output[3].type, EV_KEY);
    CHECK_EQ(output[3].code, BTN_LEFT);
    CHECK_EQ(output[3].value, 1);
    CHECK_EQ(output[4].type, EV_SYN);

    CHECK_EQ(output[5].type, EV_REL);
    CHECK_EQ(output[5].code, REL_WHEEL);
    CHECK_EQ(output[5].value, -1);
    CHECK_EQ(output[6].type, EV_SYN);

    CHECK_EQ(pad_mouse_emit_key(-1, BTN_LEFT, 1), -1);
    CHECK_EQ(pad_mouse_emit_rel(-1, REL_WHEEL, 1), -1);
    close_fifo_holder();
}

static void test_keyboard_device_declares_only_mapped_keys(void) {
    reset_tree();
    const unsigned short codes[] = {KEY_ENTER, KEY_ESC};
    int fd = pad_keyboard_open(uinput_path, codes, 2);
    CHECK(fd >= 0);
    CHECK_EQ(create_calls, 1);
    CHECK_EQ(ev_key_calls, 1);
    CHECK_EQ(ev_syn_calls, 1);
    CHECK_EQ(key_bits[KEY_ENTER], 1);
    CHECK_EQ(key_bits[KEY_ESC], 1);
    CHECK_EQ(key_bits[KEY_A], 0);
    CHECK(strcmp(last_setup.name, "Sugar Toolbox Keyboard") == 0);

    CHECK_EQ(pad_keyboard_emit(fd, KEY_ENTER, 1), 0);
    pad_keyboard_close(fd);
    CHECK_EQ(destroy_calls, 1);

    struct input_event output[2];
    int read_fd = open(uinput_path, O_RDONLY);
    CHECK(read_fd >= 0);
    CHECK_EQ(read(read_fd, output, sizeof output), (long)sizeof output);
    close(read_fd);
    CHECK_EQ(output[0].type, EV_KEY);
    CHECK_EQ(output[0].code, KEY_ENTER);
    CHECK_EQ(output[0].value, 1);
    CHECK_EQ(output[1].type, EV_SYN);
    CHECK_EQ(output[1].code, SYN_REPORT);
    CHECK_EQ(output[1].value, 0);
    CHECK_EQ(pad_keyboard_emit(fd, KEY_ENTER, 0), -1);
    CHECK_EQ(pad_keyboard_emit(-1, KEY_ENTER, 1), -1);
    close_fifo_holder();
}

static void test_keyboard_open_rejects_bad_arguments(void) {
    reset_tree();
    const unsigned short code = KEY_ENTER;
    CHECK_EQ(pad_keyboard_open(NULL, &code, 1), -1);
    CHECK_EQ(pad_keyboard_open(uinput_path, NULL, 1), -1);
    CHECK_EQ(pad_keyboard_open(uinput_path, &code, 0), -1);
    unlink(uinput_path);
    CHECK_EQ(pad_keyboard_open(uinput_path, &code, 1), -1);
    close_fifo_holder();
}

static void test_mcu_power_cycle_never_touches_upgrade_mode(void) {
    reset_tree();
    char upgrade[384];
    snprintf(upgrade, sizeof upgrade, "%s/upgrade_mode", root);
    write_at(root, "mcu_power_on", "1\n");
    write_at(root, "upgrade_mode", "original-firmware-path\n");

    CHECK_EQ(pad_mcu_power_cycle(root), 0);
    CHECK_EQ(sleep_calls, 1);
    CHECK(strcmp(power_at_sleep, "0\n") == 0);

    FILE *f = fopen(mcu_path, "r");
    char power[32] = {0};
    if (f) {
        fgets(power, sizeof power, f);
        fclose(f);
    }
    CHECK(strcmp(power, "1\n") == 0);

    f = fopen(upgrade, "r");
    char after[64] = {0};
    if (f) {
        CHECK_EQ(fread(after, 1, sizeof after, f), 23);
        fclose(f);
    }
    CHECK(strcmp(after, "original-firmware-path\n") == 0);
    close_fifo_holder();
}

static void test_null_arguments(void) {
    pad_dev_t dev;
    struct input_event ev;
    CHECK_EQ(pad_open(NULL, input_root, uinput_path), -1);
    CHECK_EQ(pad_open(&dev, NULL, uinput_path), -1);
    CHECK_EQ(pad_open(&dev, input_root, NULL), -1);
    CHECK_EQ(pad_read(NULL, &ev, 1), -1);
    CHECK_EQ(pad_emit(NULL, &ev, 1), -1);
    CHECK_EQ(pad_mcu_power_cycle(NULL), -1);
}

int main(void) {
    snprintf(root, sizeof root, "/tmp/pad-test-%d", (int)getpid());
    snprintf(input_root, sizeof input_root, "%s/input", root);

    test_open_discovers_the_controller_by_name();
    test_open_rejects_a_tree_without_the_exact_name();
    test_open_rejects_a_missing_event_node();
    test_open_requires_uinput();
    test_open_rejects_a_failed_grab();
    test_read_returns_only_complete_events();
    test_emit_preserves_every_event_in_order();
    test_mouse_device_is_a_shape_android_adopts();
    test_keyboard_device_declares_only_mapped_keys();
    test_keyboard_open_rejects_bad_arguments();
    test_mcu_power_cycle_never_touches_upgrade_mode();
    test_null_arguments();

    close_fifo_holder();
    (void)test_rmtree(root);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
