#define _POSIX_C_SOURCE 200809L

#include "perf_config.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "perf_policy.h"

/* The mode that caps nothing, chosen by property rather than by name: the
 * fallback must never be a mode that reduces the device's clocks, or simply
 * installing the toolbox would slow the device without being asked. */
static int uncapped_index(void) {
    for (int i = 0; i < perf_policy_mode_count(); i++) {
        perf_mode_t mode;
        if (perf_policy_mode_at(i, &mode) == 0 && mode.cpu_percent == 100) return i;
    }
    return 0;
}

int perf_config_load(const char *path, int *out_mode_index) {
    if (!path || !out_mode_index) return -1;

    int fallback = uncapped_index();
    *out_mode_index = fallback;

    FILE *f = fopen(path, "rb");
    if (!f) return 0;

    /* Read the whole file. Parsing line by line with fgets and strlen stops
     * at the first NUL, so "mode=quiet\0junk" would read as a clean quiet
     * file and cap the CPU at boot. */
    char buf[513];
    size_t got = fread(buf, 1, sizeof buf - 1, f);
    int too_long = !feof(f);
    int read_error = ferror(f);
    fclose(f);

    if (too_long || read_error) return 0;
    buf[got] = '\0';

    for (size_t i = 0; i < got; i++) {
        if (buf[i] == '\0') return 0;
    }

    int bad = 0;
    int saw_mode = 0;
    char *p = buf;

    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';

        size_t n = strlen(p);
        while (n > 0 && p[n - 1] == '\r') p[--n] = '\0';

        if (n == 0 || saw_mode) {
            bad = 1;
            break;
        }

        char *eq = strchr(p, '=');
        if (!eq) {
            bad = 1;
            break;
        }
        *eq = '\0';
        if (strcmp(p, "mode") != 0 || eq[1] == '\0') {
            bad = 1;
            break;
        }

        int found = -1;
        for (int i = 0; i < perf_policy_mode_count(); i++) {
            perf_mode_t mode;
            if (perf_policy_mode_at(i, &mode) == 0 && strcmp(mode.name, eq + 1) == 0) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            bad = 1;
            break;
        }

        *out_mode_index = found;
        saw_mode = 1;

        if (!nl) break;
        p = nl + 1;
    }

    if (!saw_mode) bad = 1;
    if (bad) *out_mode_index = fallback;
    return 0;
}

/* Connection threads can save a mode and publish its restore target together
 * with startup, so all writers share one temporary-file critical section. */
static pthread_mutex_t g_save_mu = PTHREAD_MUTEX_INITIALIZER;

static int temporary_path(char *tmp, size_t n, const char *path) {
    int written = snprintf(tmp, n, "%s.tmp", path);
    return written >= 0 && written < (int)n ? 0 : -1;
}

static int finish_atomic_write(int fd, int ok, const char *tmp, const char *path) {
    if (fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;
    if (!ok) unlink(tmp);
    return ok ? 0 : -1;
}

int perf_config_save(const char *path, int mode_index) {
    perf_mode_t mode;
    if (!path || perf_policy_mode_at(mode_index, &mode) != 0) return -1;

    char tmp[512];
    if (temporary_path(tmp, sizeof tmp, path) != 0) return -1;

    pthread_mutex_lock(&g_save_mu);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        pthread_mutex_unlock(&g_save_mu);
        return -1;
    }

    int ok = dprintf(fd, "mode=%s\n", mode.name) > 0;
    ok = finish_atomic_write(fd, ok, tmp, path) == 0;
    pthread_mutex_unlock(&g_save_mu);
    return ok ? 0 : -1;
}

int perf_restore_publish(const char *path, const int *policy_indices,
                         const long *policy_khz, size_t n_policy, long gpu_hz) {
    if (!path || !policy_indices || !policy_khz || n_policy == 0) return -1;

    char tmp[512];
    if (temporary_path(tmp, sizeof tmp, path) != 0) return -1;

    pthread_mutex_lock(&g_save_mu);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        pthread_mutex_unlock(&g_save_mu);
        return -1;
    }

    int ok = 1;
    for (size_t i = 0; i < n_policy; i++) {
        if (dprintf(fd, "policy%d=%ld\n", policy_indices[i], policy_khz[i]) <= 0) ok = 0;
    }
    if (dprintf(fd, "gpu=%ld\n", gpu_hz) <= 0) ok = 0;

    ok = finish_atomic_write(fd, ok, tmp, path) == 0;
    pthread_mutex_unlock(&g_save_mu);
    return ok ? 0 : -1;
}

int perf_restore_clear(const char *path) {
    if (!path) return -1;
    if (unlink(path) != 0 && errno != ENOENT) return -1;
    return 0;
}
