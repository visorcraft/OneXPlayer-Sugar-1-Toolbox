#ifndef SUGARTOOLBOX_OVERLAY_POLICY_H
#define SUGARTOOLBOX_OVERLAY_POLICY_H

/* Only this app's own overlay operation may be changed. */
int overlay_policy_package_allowed(const char *package_name);

/* Returns 0 only when appops reports SYSTEM_ALERT_WINDOW in mode allow. */
int overlay_policy_readback_allowed(const char *output);

#endif /* SUGARTOOLBOX_OVERLAY_POLICY_H */
