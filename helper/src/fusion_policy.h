#ifndef SUGARTOOLBOX_FUSION_POLICY_H
#define SUGARTOOLBOX_FUSION_POLICY_H

#include <stddef.h>

/*
 * Fusion: one picture across both panels.
 *
 * The helper owns the canvas. It creates the virtual display the app runs on,
 * and draws that canvas onto the two panels itself, because only root may do
 * either. The app launches the app onto the display and forwards the touch
 * the two panels receive. Everything here is the argument grammar of that
 * conversation, so it can be tested without a device.
 */

#define FUSION_MAX_POINTERS 10
#define FUSION_MAX_PANELS 2

typedef struct {
    int width;
    int height;
    int density_dpi;
    int panel_count;
    int panel_stack[FUSION_MAX_PANELS];
    int panel_width[FUSION_MAX_PANELS];
} fusion_geometry_t;

typedef struct {
    int action;
    int action_index;
    int count;
    int id[FUSION_MAX_POINTERS];
    float x[FUSION_MAX_POINTERS];
    float y[FUSION_MAX_POINTERS];
    float pressure[FUSION_MAX_POINTERS];
    int tool[FUSION_MAX_POINTERS];
} fusion_touch_t;

/* Parses "width,height,dpi,stack:width[,stack:width]". Returns 0 on success
 * and -1 for a wrong field count, a value outside its range, a repeated stack,
 * or trailing text. */
int fusion_policy_parse_geometry(const char *arg, fusion_geometry_t *out);

/* Parses one touch event as a single argument with no spaces:
 *   action,actionIndex,count,id:x:y:pressure:tool[,id:x:y:pressure:tool...]
 * Returns 0 on success and -1 when the grammar, a range, a repeated pointer
 * id or an action index outside the pointer count is wrong. */
int fusion_policy_parse_touch(const char *arg, fusion_touch_t *out);

#endif /* SUGARTOOLBOX_FUSION_POLICY_H */
