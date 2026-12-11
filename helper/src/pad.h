#ifndef SUGARTOOLBOX_PAD_H
#define SUGARTOOLBOX_PAD_H

#include <linux/input.h>

typedef struct {
    int physical_fd;
    int virtual_fd;
    int grabbed;
    int created;
    char physical_path[512];
} pad_dev_t;

int pad_open(pad_dev_t *out, const char *input_class_root, const char *uinput_path);
int pad_read(pad_dev_t *dev, struct input_event *ev, int max);
int pad_emit(pad_dev_t *dev, const struct input_event *ev, int n);
void pad_close(pad_dev_t *dev);
int pad_mouse_open(const char *uinput_path);
int pad_mouse_emit(int fd, int x, int y);
int pad_mouse_emit_key(int fd, unsigned short code, int value);
int pad_mouse_emit_rel(int fd, unsigned short code, int value);
/* Writes finished events, including their SYN_REPORT, exactly as given. */
int pad_mouse_emit_events(int fd, const struct input_event *events, int count);
void pad_mouse_close(int fd);
int pad_keyboard_open(const char *uinput_path, const unsigned short *codes, int count);
int pad_keyboard_emit(int fd, unsigned short code, int value);
void pad_keyboard_close(int fd);
int pad_mcu_power_cycle(const char *mcu_root);

#endif
