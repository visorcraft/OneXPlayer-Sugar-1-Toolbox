#ifndef SUGARTOOLBOX_POWER_H
#define SUGARTOOLBOX_POWER_H

/*
 * The two battery nodes under /sys/class/onexsugar/bypass, and the charger
 * state the helper needs before it will allow bypass.
 *
 * This layer reads and writes exactly what it is given. Clamping and
 * validation belong to power_policy, and the caller reads back after every
 * write because the driver clamps and rejects on its own.
 */

typedef struct {
    char bypass_path[512];   /* <root>/bypass_mode */
    char capacity_path[512]; /* <root>/max_capacity */
} power_dev_t;

/* Opens the bypass directory (normally /sys/class/onexsugar/bypass).
 * Returns 0 on success, -1 if either node is missing. */
int power_open(power_dev_t *out, const char *bypass_root);

int power_read_bypass(const power_dev_t *dev, int *out);
int power_read_capacity(const power_dev_t *dev, int *out);

/* Returns 0 when the write itself succeeded. It does not mean the driver
 * accepted the value; read it back to find out. */
int power_write_bypass(const power_dev_t *dev, int value);
int power_write_capacity(const power_dev_t *dev, int value);

/* 1 in *out when any USB, USB_PD or Wireless supply is online, else 0.
 * A Battery entry is never a charger, whatever its online value says.
 * Returns 0 on success, -1 when supply_root cannot be read. */
int power_charger_online(const char *supply_root, int *out);

#endif /* SUGARTOOLBOX_POWER_H */
