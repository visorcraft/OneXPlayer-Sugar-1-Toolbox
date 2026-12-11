#define _POSIX_C_SOURCE 200809L

#include "overlay.h"

#include "overlay_policy.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define OVERLAY_DEADLINE_MS 1000

static long monotonic_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

static int close_on_exec(int fd) {
    int flags = fcntl(fd, F_GETFD);
    return flags >= 0 && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0 ? 0 : -1;
}

static void reap(pid_t pid, int *status) {
    while (waitpid(pid, status, 0) < 0 && errno == EINTR) {
    }
}

/* Runs appops directly. No shell sees any of these arguments. */
static int run_appops(const char *cmd_path, const char *package_name, int set,
                      char *output, size_t output_size) {
    if (!cmd_path || !package_name || (output && output_size < 2)) return -1;

    int fds[2] = {-1, -1};
    if (output) {
        output[0] = '\0';
        if (pipe(fds) != 0) return -1;
        if (close_on_exec(fds[0]) != 0 || close_on_exec(fds[1]) != 0) {
            close(fds[0]);
            close(fds[1]);
            return -1;
        }
    }

    pid_t pid = fork();
    if (pid < 0) {
        if (fds[0] >= 0) close(fds[0]);
        if (fds[1] >= 0) close(fds[1]);
        return -1;
    }

    if (pid == 0) {
        if (output) {
            if (dup2(fds[1], STDOUT_FILENO) < 0) _exit(127);
            if (fds[1] == STDOUT_FILENO) fcntl(STDOUT_FILENO, F_SETFD, 0);
            close(fds[0]);
            if (fds[1] != STDOUT_FILENO) close(fds[1]);
        }
        if (set) {
            execl(cmd_path, cmd_path, "appops", "set", package_name, "SYSTEM_ALERT_WINDOW",
                  "allow", (char *)NULL);
        } else {
            execl(cmd_path, cmd_path, "appops", "get", package_name, "SYSTEM_ALERT_WINDOW",
                  (char *)NULL);
        }
        _exit(127);
    }

    if (output) {
        close(fds[1]);
        fds[1] = -1;
    }

    long deadline = monotonic_ms() + OVERLAY_DEADLINE_MS;
    size_t used = 0;
    int status = 0;
    int reaped = 0;
    int eof = output == NULL;
    int failed = 0;
    int timed_out = 0;

    while (!reaped || !eof) {
        long remaining = deadline - monotonic_ms();
        if (remaining <= 0) {
            timed_out = 1;
            break;
        }

        if (!reaped) {
            pid_t got = waitpid(pid, &status, WNOHANG);
            if (got == pid) {
                reaped = 1;
            } else if (got < 0 && errno != EINTR) {
                failed = 1;
                reaped = 1;
            }
        }

        if (!eof) {
            struct pollfd pfd = {fds[0], POLLIN, 0};
            int ready = poll(&pfd, 1, (int)remaining);
            if (ready < 0) {
                if (errno == EINTR) continue;
                failed = 1;
                break;
            }
            if (ready > 0) {
                char chunk[128];
                ssize_t got = read(fds[0], chunk, sizeof chunk);
                if (got > 0) {
                    size_t available = output_size - 1 - used;
                    size_t copy = (size_t)got < available ? (size_t)got : available;
                    memcpy(output + used, chunk, copy);
                    used += copy;
                    output[used] = '\0';
                    if ((size_t)got > available) failed = 1;
                } else if (got == 0) {
                    eof = 1;
                    close(fds[0]);
                    fds[0] = -1;
                } else if (errno != EINTR && errno != EAGAIN) {
                    failed = 1;
                    break;
                }
            }
        } else if (!reaped) {
            struct timespec pause = {0, 10L * 1000L * 1000L};
            nanosleep(&pause, NULL);
        }
    }

    if ((failed || timed_out) && !reaped) {
        kill(pid, SIGKILL);
        reap(pid, &status);
        reaped = 1;
    }
    if (fds[0] >= 0) close(fds[0]);

    if (timed_out) return 1;
    if (failed || !reaped || !WIFEXITED(status) || WEXITSTATUS(status) != 0) return -1;
    return 0;
}

int overlay_grant(const char *cmd_path, const char *package_name) {
    if (!cmd_path || !package_name) return -1;
    if (run_appops(cmd_path, package_name, 1, NULL, 0) < 0) return -1;

    char output[128];
    if (run_appops(cmd_path, package_name, 0, output, sizeof output) != 0) return -1;
    return overlay_policy_readback_allowed(output);
}
