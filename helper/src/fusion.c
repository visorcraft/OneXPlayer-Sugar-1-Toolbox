#define _POSIX_C_SOURCE 200809L

#include "fusion.h"

#include "fusion_policy.h"
#include "protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* The host ships in the module. */
#define FUSION_JAR "/data/adb/modules/sugar-toolbox-helper/fusion-host.jar"
#define FUSION_APP_PROCESS "/system/bin/app_process"

#define FUSION_START_DEADLINE_MS 8000
#define FUSION_TOUCH_DEADLINE_MS 500
#define FUSION_PANELS_DEADLINE_MS 1000
#define FUSION_STOP_DEADLINE_MS 2000

static pthread_mutex_t g_fusion_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t g_fusion_once = PTHREAD_ONCE_INIT;
static pid_t g_host_pid = -1;
static int g_host_in = -1;
static int g_host_out = -1;
static int g_display_id = -1;

/* A host that has gone away must not take the daemon with it: writing to its
 * pipe would raise SIGPIPE, and this daemon owns the fan. */
static void ignore_sigpipe(void) {
    signal(SIGPIPE, SIG_IGN);
}

static long now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

/* Reads one line, giving up once deadline_ms has elapsed in total. Reads a
 * byte at a time on purpose: the host writes exactly one reply per command,
 * and a chunked read that ran past the newline would swallow the next one. */
static ssize_t host_read_line(int fd, char *buf, size_t n, int deadline_ms) {
    size_t used = 0;
    long deadline = now_ms() + deadline_ms;

    while (used + 1 < n) {
        long remaining = deadline - now_ms();
        if (remaining <= 0) return -1;

        struct pollfd pfd = {fd, POLLIN, 0};
        int ready = poll(&pfd, 1, (int)remaining);
        if (ready < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (ready == 0) return -1;

        char c;
        ssize_t r = read(fd, &c, 1);
        if (r == 0) break;
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (c == '\n') {
            buf[used] = '\0';
            return (ssize_t)used;
        }
        buf[used++] = c;
    }
    return -1;
}

static int write_all(int fd, const void *buf, size_t len) {
    const char *p = buf;
    while (len > 0) {
        ssize_t written = write(fd, p, len);
        if (written < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += written;
        len -= (size_t)written;
    }
    return 0;
}

static void host_reset(void) {
    if (g_host_in >= 0) close(g_host_in);
    if (g_host_out >= 0) close(g_host_out);
    g_host_in = -1;
    g_host_out = -1;
    g_host_pid = -1;
    g_display_id = -1;
}

/* A host that died takes its display and both panel layers with it, so the
 * state has to follow. */
static void reap_if_dead(void) {
    if (g_host_pid <= 0) return;
    int status = 0;
    pid_t got = waitpid(g_host_pid, &status, WNOHANG);
    if (got == g_host_pid) host_reset();
}

static void host_kill(pid_t pid, int in_fd, int out_fd) {
    if (in_fd >= 0) close(in_fd);
    if (out_fd >= 0) close(out_fd);
    kill(pid, SIGKILL);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
}

/* Starts the host and returns its first reply in reply. */
static int host_start(const char *geometry, const char *package, char *reply, size_t n) {
    int to_child[2] = {-1, -1};
    int from_child[2] = {-1, -1};
    if (pipe(to_child) != 0 || pipe(from_child) != 0) {
        if (to_child[0] >= 0) {
            close(to_child[0]);
            close(to_child[1]);
        }
        snprintf(reply, n, "ERR could not create a pipe for the fusion host");
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(to_child[0]);
        close(to_child[1]);
        close(from_child[0]);
        close(from_child[1]);
        snprintf(reply, n, "ERR could not start the fusion host");
        return -1;
    }

    if (pid == 0) {
        if (dup2(to_child[0], STDIN_FILENO) < 0 || dup2(from_child[1], STDOUT_FILENO) < 0) {
            _exit(127);
        }
        close(to_child[0]);
        close(to_child[1]);
        close(from_child[0]);
        close(from_child[1]);
        setenv("CLASSPATH", FUSION_JAR, 1);
        char *argv[] = {(char *)FUSION_APP_PROCESS, (char *)"/system/bin",
                        (char *)"FusionHost", NULL};
        execv(FUSION_APP_PROCESS, argv);
        _exit(127);
    }

    close(to_child[0]);
    close(from_child[1]);

    char header[512];
    int header_len = snprintf(header, sizeof header, "start %s %s\n", geometry, package);
    if (header_len <= 0 || (size_t)header_len >= sizeof header ||
        write_all(to_child[1], header, (size_t)header_len) != 0) {
        host_kill(pid, to_child[1], from_child[0]);
        snprintf(reply, n, "ERR could not talk to the fusion host");
        return -1;
    }

    char line[256];
    if (host_read_line(from_child[0], line, sizeof line, FUSION_START_DEADLINE_MS) < 0) {
        host_kill(pid, to_child[1], from_child[0]);
        snprintf(reply, n, "ERR the fusion host did not answer");
        return -1;
    }

    if (strncmp(line, "OK ", 3) != 0) {
        /* The host already says why; a second ERR in front of it says nothing. */
        const char *reason = strncmp(line, "ERR ", 4) == 0 ? line + 4 : line;
        host_kill(pid, to_child[1], from_child[0]);
        snprintf(reply, n, "ERR %s", reason[0] == '\0' ? "the fusion host refused" : reason);
        return -1;
    }

    char *end = NULL;
    long id = strtol(line + 3, &end, 10);
    if (end == line + 3 || id < 0) {
        host_kill(pid, to_child[1], from_child[0]);
        snprintf(reply, n, "ERR the fusion host reported no display");
        return -1;
    }

    g_host_pid = pid;
    g_host_in = to_child[1];
    g_host_out = from_child[0];
    g_display_id = (int)id;
    return 0;
}

/* Sends one line and returns the host's reply, or -1 when it does not come. */
static int host_exchange(const char *line, int deadline_ms, char *out, size_t n) {
    char buf[512];
    int len = snprintf(buf, sizeof buf, "%s\n", line);
    if (len <= 0 || (size_t)len >= sizeof buf) return -1;
    if (write_all(g_host_in, buf, (size_t)len) != 0) return -1;
    return host_read_line(g_host_out, out, n, deadline_ms) < 0 ? -1 : 0;
}

/* Puts the target on the canvas. am is a shell script that runs cmd by name,
 * so the child needs a PATH even when the daemon started without one. */
static int launch_on_canvas(int display_id, const char *component) {
    char id[16];
    int written = snprintf(id, sizeof id, "%d", display_id);
    if (written <= 0 || (size_t)written >= sizeof id) return -1;

    pid_t pid = fork();
    if (pid < 0) return -1;

    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) close(devnull);
        }
        setenv("PATH", "/system/bin:/system/xbin:/vendor/bin:/product/bin", 0);

        char *argv[] = {(char *)"/system/bin/am", (char *)"start",
                        (char *)"--display", id,
                        (char *)"-n", (char *)component, NULL};
        execv("/system/bin/am", argv);
        _exit(127);
    }

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

/* Stops the host and reaps it. Returns 1 when the host answered the stop
 * command and 0 when it had to be killed. The caller holds the lock and has
 * already checked that a host is running. */
static int host_teardown(void) {
    char answer[256];
    int answered = host_exchange("stop", FUSION_STOP_DEADLINE_MS, answer, sizeof answer) == 0;

    /* Closing the pipe makes the host exit even if it never saw the command,
     * so the display and both layers cannot outlive this call. */
    close(g_host_in);
    g_host_in = -1;

    int status = 0;
    long deadline = now_ms() + FUSION_STOP_DEADLINE_MS;
    int reaped = 0;
    while (now_ms() < deadline) {
        pid_t got = waitpid(g_host_pid, &status, WNOHANG);
        if (got == g_host_pid) {
            reaped = 1;
            break;
        }
        if (got < 0 && errno != EINTR) break;
        struct timespec pause = {0, 10L * 1000L * 1000L};
        nanosleep(&pause, NULL);
    }
    if (!reaped) {
        kill(g_host_pid, SIGKILL);
        while (waitpid(g_host_pid, &status, 0) < 0 && errno == EINTR) {}
    }

    host_reset();
    return answered;
}

void fusion_start(const char *geometry, const char *component, char *reply, size_t n) {
    pthread_once(&g_fusion_once, ignore_sigpipe);
    pthread_mutex_lock(&g_fusion_mu);

    reap_if_dead();
    if (g_host_pid > 0) {
        snprintf(reply, n, "ERR fusion is already running on display %d", g_display_id);
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    fusion_geometry_t parsed;
    if (fusion_policy_parse_geometry(geometry, &parsed) != 0) {
        snprintf(reply, n, "ERR geometry must be width,height,dpi,stack:width[,stack:width]");
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    char package[PROTO_MAX_PACKAGE];
    if (proto_valid_component(component, package, sizeof package) != 0) {
        snprintf(reply, n, "ERR that is not a component name");
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    if (host_start(geometry, package, reply, n) != 0) {
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    /* The app that asked for the session cannot do this part: a display this
     * daemon creates belongs to root, and launching onto a display you do not
     * own is refused. So the target goes on from here, and a failure here
     * leaves no display behind. */
    if (launch_on_canvas(g_display_id, component) != 0) {
        host_teardown();
        snprintf(reply, n, "ERR could not put %s on the canvas", package);
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    snprintf(reply, n, "OK fusion %d", g_display_id);
    pthread_mutex_unlock(&g_fusion_mu);
}

void fusion_touch(const char *csv, char *reply, size_t n) {
    pthread_once(&g_fusion_once, ignore_sigpipe);
    pthread_mutex_lock(&g_fusion_mu);

    reap_if_dead();
    if (g_host_pid <= 0) {
        snprintf(reply, n, "ERR fusion is not running");
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    fusion_touch_t event;
    if (fusion_policy_parse_touch(csv, &event) != 0) {
        snprintf(reply, n, "ERR malformed touch event");
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    char line[512];
    int len = snprintf(line, sizeof line, "touch %s", csv);
    char answer[256];
    if (len <= 0 || (size_t)len >= sizeof line ||
        host_exchange(line, FUSION_TOUCH_DEADLINE_MS, answer, sizeof answer) != 0) {
        snprintf(reply, n, "ERR the fusion host stopped answering");
        host_reset();
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    if (strncmp(answer, "OK", 2) != 0) {
        const char *reason = strncmp(answer, "ERR ", 4) == 0 ? answer + 4 : answer;
        snprintf(reply, n, "ERR %s", reason);
    } else {
        snprintf(reply, n, "OK");
    }
    pthread_mutex_unlock(&g_fusion_mu);
}

void fusion_panels(const char *visible, char *reply, size_t n) {
    pthread_once(&g_fusion_once, ignore_sigpipe);
    pthread_mutex_lock(&g_fusion_mu);

    reap_if_dead();
    if (g_host_pid <= 0) {
        snprintf(reply, n, "ERR fusion is not running");
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }
    if (visible == NULL || (strcmp(visible, "0") != 0 && strcmp(visible, "1") != 0)) {
        snprintf(reply, n, "ERR panels must be 0 or 1");
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    char line[32];
    snprintf(line, sizeof line, "panels %s", visible);

    char answer[256];
    if (host_exchange(line, FUSION_PANELS_DEADLINE_MS, answer, sizeof answer) != 0) {
        /* A host that will not answer cannot be trusted to show the
         * picture again either, so the session ends here. */
        host_teardown();
        snprintf(reply, n, "ERR the fusion host stopped answering");
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    if (strncmp(answer, "OK", 2) != 0) {
        const char *reason = strncmp(answer, "ERR ", 4) == 0 ? answer + 4 : answer;
        snprintf(reply, n, "ERR %s", reason);
    } else {
        snprintf(reply, n, "OK");
    }
    pthread_mutex_unlock(&g_fusion_mu);
}

void fusion_stop(char *reply, size_t n) {
    pthread_once(&g_fusion_once, ignore_sigpipe);
    pthread_mutex_lock(&g_fusion_mu);

    reap_if_dead();
    if (g_host_pid <= 0) {
        snprintf(reply, n, "OK fusion stopped");
        pthread_mutex_unlock(&g_fusion_mu);
        return;
    }

    int answered = host_teardown();
    snprintf(reply, n, answered ? "OK fusion stopped" : "OK fusion stopped, the host did not answer");
    pthread_mutex_unlock(&g_fusion_mu);
}

void fusion_status(char *reply, size_t n) {
    pthread_mutex_lock(&g_fusion_mu);
    reap_if_dead();
    if (g_host_pid > 0) {
        snprintf(reply, n, "OK fusion running %d", g_display_id);
    } else {
        snprintf(reply, n, "OK fusion stopped");
    }
    pthread_mutex_unlock(&g_fusion_mu);
}
