#ifndef SUGARTOOLBOX_FUSION_H
#define SUGARTOOLBOX_FUSION_H

#include <stddef.h>

/*
 * Fusion: one picture across both panels.
 *
 * Only root may create a virtual display another app can be launched on, and
 * only root may put a layer on a physical panel. So the daemon owns a
 * long-lived host process that creates the display on a surface of its own,
 * draws that canvas onto both panels with the right crop, and injects the
 * touch the app forwards from them. Nothing crosses a process boundary
 * except commands.
 *
 * Every entry point writes a complete reply line and is safe to call from
 * the connection threads.
 */

/* geometry is "width,height,dpi,stack:width[,stack:width]" and component is
 * "<package>/<activity>", the app to put on the canvas. The daemon launches it
 * itself: only root may create the display, and an app may not launch onto a
 * display it does not own. Writes "OK fusion <displayId>" or "ERR <reason>",
 * and leaves nothing running when it fails. */
void fusion_start(const char *geometry, const char *component, char *reply, size_t n);

/* One touch event, already validated by fusion_policy_parse_touch. */
void fusion_touch(const char *csv, char *reply, size_t n);

/* "0" hides the picture on both panels and "1" shows it again, so a window
 * the app needs the user to read is not drawn behind the root layer. */
void fusion_panels(const char *visible, char *reply, size_t n);

/* Stops the host, which releases the display and both panel layers. Idempotent. */
void fusion_stop(char *reply, size_t n);

/* "OK fusion running <displayId>" or "OK fusion stopped". */
void fusion_status(char *reply, size_t n);

#endif /* SUGARTOOLBOX_FUSION_H */
