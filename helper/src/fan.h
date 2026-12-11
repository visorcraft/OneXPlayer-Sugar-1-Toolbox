#ifndef SUGARTOOLBOX_FAN_H
#define SUGARTOOLBOX_FAN_H

/*
 * The PWM fan found by its "pwmfan" hwmon name.
 *
 * fan1_state is the duty cycle and is authoritative: writing 20 sets pwm1 to
 * 51, writing 99 sets it to 255. The driver clamps to 0..99, so there is no
 * 100, and this module clamps before writing rather than relying on that.
 */

#define FAN_DUTY_MAX 99

typedef struct {
    char state_path[512]; /* <root>/fan1_state */
    char input_path[512]; /* <root>/fan1_input  */
} fan_dev_t;

/* Opens either a direct hwmon device directory or a parent class directory
 * (normally /sys/class/hwmon). A device must have `name` set to "pwmfan" and
 * both fan nodes. For a parent, the lowest numbered matching hwmon is used.
 * Returns 0 on success, -1 otherwise. */
int fan_open(fan_dev_t *out, const char *hwmon_root);

/* Writes a duty cycle, clamped to 0..FAN_DUTY_MAX first. Returns 0 on
 * success, -1 if the node could not be written. */
int fan_write_duty(const fan_dev_t *dev, int duty);

/* Reads the speed in RPM. Returns 0 on success, -1 if the node could not be
 * read. A fan that is not spinning reports 0 RPM with a success code; it is
 * the caller's job to notice. */
int fan_read_rpm(const fan_dev_t *dev, int *out_rpm);

#endif /* SUGARTOOLBOX_FAN_H */
