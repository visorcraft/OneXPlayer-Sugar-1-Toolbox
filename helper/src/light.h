#ifndef SUGARTOOLBOX_LIGHT_H
#define SUGARTOOLBOX_LIGHT_H

/* Thin transport for the USB lighting controller. Frames are written exactly
 * as supplied; validation belongs to light_policy. */
#include <stddef.h>

typedef struct {
    int fd;
    char path[512];
} light_dev_t;

/* Finds the node the lighting controller currently lives on, without opening
 * it. Returns 0 and fills out_path, or -1 when there is no such interface. */
int light_find(const char *hidraw_root, const char *dev_root, char *out_path,
               size_t out_size);

/* Finds USB 1a86:fe00 interface 2 below hidraw_root, then opens the matching
 * node below dev_root. Normally these are /sys/class/hidraw and /dev.
 *
 * Returns 0, -1 when there is no such interface, and -2 when there is one and
 * its node could not be opened. The two failures are different things to the
 * user: the first is a controller that is not there, the second is one that is
 * there and cannot be reached. */
int light_open(light_dev_t *out, const char *hidraw_root, const char *dev_root);

/* Opens the controller, writes every frame, and closes it again.
 *
 * Nothing is left open afterwards. A descriptor held across commands stops
 * reaching the LEDs while the node itself stays the same and every write
 * still returns success; opening for each send is what always works.
 *
 * Returns 0 when every frame was written, -1 when there is no controller, -2
 * when there is one and its node could not be opened, and -3 when a frame did
 * not take. */
int light_send_frames(const char *hidraw_root, const char *dev_root,
                      const unsigned char (*frames)[64], int count);

/* Writes one complete 64-byte frame with no report-ID prefix. */
int light_write(light_dev_t *dev, const unsigned char frame[64]);
void light_close(light_dev_t *dev);

#endif /* SUGARTOOLBOX_LIGHT_H */
