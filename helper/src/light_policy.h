#ifndef SUGARTOOLBOX_LIGHT_POLICY_H
#define SUGARTOOLBOX_LIGHT_POLICY_H

/*
 * Validation and 64-byte frame building for the lighting controller.
 *
 * One frame is one command, identified by the byte at offset 3:
 *
 *   offset  0  1  2  3   4  5  6  7   8  9  10 11  12 13 14  15..61  62 63
 *           B8 3F 01 M   P0 P1 P2 P3  M  M  00 00  R  G  B   00      3F B8
 *
 *   0xFD  switch and brightness   P0 = on or off, P1 = 0x05, P2 = brightness
 *   0xFE  solid colour            R, G, B
 *   else  an animated effect      nothing
 *
 * The descriptor declares no report ID, so a frame is the 64 bytes as they
 * are, with nothing in front of them.
 *
 * Measured on this device: a 64-byte colour frame written to the hidraw node
 * is accepted.
 *
 * Two rules here are deliberate and look like omissions:
 *
 * Any model byte from 0x01 to 0xFF is valid, not only the ones with a name.
 * The stock string table names eight effects that this unit's UI never
 * exposes, and the way to find their ids is to try bytes by hand.
 *
 * The on/off bit and the brightness exist only in the switch frame. So a
 * state cannot be sent as one frame: light_policy_build_sequence says which
 * frames carry it.
 */
typedef struct {
    int on;          /* 0 or 1 */
    int brightness;  /* 1..4, sent only in a 0xFD frame */
    int model;       /* byte 3: 0xFD, 0xFE, or an effect id 0x01..0xFF */
    int r, g, b;     /* 0..255, sent only in a 0xFE frame */
} light_state_t;

int light_policy_build(const light_state_t *st, unsigned char frame[64]);
int light_policy_validate(const light_state_t *st);
int light_policy_model_name(int model, const char **out);

/* Whether a byte can be used as an effect id.
 *
 * 0xFD and 0xFE are the switch and solid-colour command bytes, not effects.
 * Selecting either through the raw id field would not set an effect at all:
 * 0xFD sends the switch frame alone, and 0xFE re-sends the stored colour.
 * Every other byte the device accepts is an effect id, named or not — the
 * unnamed ones are found by trying them. */
int light_policy_is_effect_id(int model);

/* Builds every frame that carries a whole state, in the order they are sent:
 * the switch frame, and then the state's own frame when the lights are on
 * and a colour or an effect is selected. With the lights off that second
 * frame is never built, because it carries no off and might turn them on.
 *
 * frames must have room for two. Each one is exactly what light_policy_build
 * makes for that command. Returns how many were written, 1 or 2, or -1 for a
 * null argument or a state light_policy_validate rejects. */
int light_policy_build_sequence(const light_state_t *st, unsigned char frames[2][64]);

/* Parse a command argument without the truncation a cast would introduce.
 *
 * A caller that does strtol and casts the result to int before validating
 * turns 4294967297 into 1, so a nonsense request becomes "lights on". These
 * refuse anything that does not fit an int.
 *
 * They do not check the value against the range the device accepts: that is
 * light_policy_validate's job, so that every bad value gets the one answer.
 *
 * light_policy_parse_int returns 0 on success with the value in *out.
 * light_policy_parse_color takes exactly three comma-separated whole decimal
 * numbers, and writes all three to rgb[0..2] only when every one parses.
 * Both return -1 for a null argument or text that is not such a number, and
 * leave the output untouched on failure. */
int light_policy_parse_int(const char *arg, int *out);
int light_policy_parse_color(const char *arg, int rgb[3]);

#endif /* SUGARTOOLBOX_LIGHT_POLICY_H */
