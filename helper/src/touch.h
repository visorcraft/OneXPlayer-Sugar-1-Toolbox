#ifndef SUGARTOOLBOX_TOUCH_H
#define SUGARTOOLBOX_TOUCH_H

#include <linux/input.h>

typedef struct {
    int fd;
    int created;
} touch_dev_t;

int touch_probe(const char *uinput_path);
int touch_open(touch_dev_t *out, int panel, const char *uinput_path);
int touch_emit(touch_dev_t *dev, const struct input_event *ev, int n);
void touch_close(touch_dev_t *dev);

#endif
