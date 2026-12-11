#ifndef SUGARTOOLBOX_COMMAND_H
#define SUGARTOOLBOX_COMMAND_H

#include <stddef.h>

/* Executes cmd_path directly with argv. Returns the child's exit status, or -1
 * for a spawn failure, timeout, signal, or oversized output. */
int run_command(const char *cmd_path, char *const argv[], char *output, size_t output_size);

#endif /* SUGARTOOLBOX_COMMAND_H */
