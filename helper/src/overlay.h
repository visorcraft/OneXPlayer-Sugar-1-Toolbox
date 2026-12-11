#ifndef SUGARTOOLBOX_OVERLAY_H
#define SUGARTOOLBOX_OVERLAY_H

/* Grants this app's overlay operation and confirms it by reading it back. */
int overlay_grant(const char *cmd_path, const char *package_name);

#endif /* SUGARTOOLBOX_OVERLAY_H */
