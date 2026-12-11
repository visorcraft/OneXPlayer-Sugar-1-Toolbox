#define _POSIX_C_SOURCE 200809L

/*
 * sugartoolboxd — the root helper.
 *
 * Owns every privileged operation: reading the thermal zones, writing the
 * fan, and serving the app over a loopback socket. The app carries no SELinux
 * rules and never touches sysfs.
 *
 * The thermal guard in onexplayer-sugar-1 keeps the 80 / 95 / 105 C ladder
 * and the power-off. This daemon never powers the device off. It publishes a
 * heartbeat counter, and the guard yields the fan to it only while that
 * counter keeps advancing — so a crash here hands the fan straight back.
 */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "command.h"
#include "config.h"
#include "display.h"
#include "display_policy.h"
#include "fan.h"
#include "fan_policy.h"
#include "fusion.h"
#include "light.h"
#include "light_config.h"
#include "logfile.h"
#include "light_policy.h"
#include "keymap_config.h"
#include "keymap_policy.h"
#include "overlay.h"
#include "overlay_policy.h"
#include "pad.h"
#include "pad_config.h"
#include "pad_policy.h"
#include "perf.h"
#include "perf_config.h"
#include "perf_policy.h"
#include "power.h"
#include "power_config.h"
#include "power_policy.h"
#include "protocol.h"
#include "thermal.h"
#include "touch.h"

#define STATE_DIR "/data/adb/sugar-toolbox"
#define LOCK_PATH STATE_DIR "/helper.lock"
#define CONF_PATH STATE_DIR "/fan.conf"
#define HEARTBEAT_PATH STATE_DIR "/heartbeat"
#define LOG_PATH STATE_DIR "/helper.log"
/* The log is rotated to its newest LOG_KEEP_BYTES once it passes
 * LOG_MAX_BYTES, so a failure that logs every poll cannot fill the disk. */
#define LOG_MAX_BYTES (256 * 1024)
#define LOG_KEEP_BYTES (192 * 1024)

#define APP_DIR "/data/data/com.visorcraft.sugar1toolbox"
#define APP_CONF_PATH APP_DIR "/files/helper.conf"
#define ROOT_CONF_PATH STATE_DIR "/helper.conf"

#define POWER_CONF_PATH STATE_DIR "/power.conf"
#define BYPASS_ROOT "/sys/class/onexsugar/bypass"
#define SUPPLY_ROOT "/sys/class/power_supply"

#define LIGHT_CONF_PATH STATE_DIR "/light.conf"
#define HIDRAW_ROOT "/sys/class/hidraw"
#define DEV_ROOT "/dev"

#define PAD_CONF_PATH STATE_DIR "/pad.conf"
#define KEYMAP_CONF_PATH STATE_DIR "/keymap.conf"
#define PAD_INPUT_ROOT "/sys/class/input"
#define PAD_UINPUT_PATH "/dev/uinput"
#define PAD_MCU_ROOT "/sys/devices/platform/soc/soc:gamepad_upgrade"
#define PAD_READ_BATCH 32
#define PAD_RETRY_SECONDS 5

#define PERF_CONF_PATH STATE_DIR "/perf.conf"
#define PERF_RESTORE_PATH STATE_DIR "/cpufreq.restore"
#define CPUFREQ_ROOT "/sys/devices/system/cpu/cpufreq"
#define GPU_ROOT "/sys/class/kgsl/kgsl-3d0"
#define WALT_ROOT "/proc/sys/walt"
#define CPUCTL_ROOT "/dev/cpuctl"
#define CPU_ROOT "/sys/devices/system/cpu"
#define BUS_DCVS_ROOT "/sys/devices/system/cpu/bus_dcvs"
#define PERF_POWER_SAVE_RETRY_MS 5000
#define PERF_TUNING_CHECK_MS 5000

#define THERMAL_ROOT "/sys/class/thermal"
#define HWMON_ROOT "/sys/class/hwmon"

/* Measured on this device: this ELF binary runs from the helper's
 * u:r:magisk:s0 domain. */
#define CMD_PATH "/system/bin/cmd"
#define SERVICE_PATH "/system/bin/service"
#define ENV_PATH "/system/bin/env"
#define APP_PROCESS_PATH "/system/bin/app_process"
#define DISPLAY_FOCUS_JAR "/data/adb/modules/sugar-toolbox-helper/display-focus.jar"

#define LOOP_SECONDS 1
#define SOCKET_TIMEOUT_SEC 5
/* Total budget for one connection, start to finish. The app writes its
 * whole request the moment it connects, so anything slower than this is not
 * the app. A per-read timeout alone does not bound a connection: a client
 * sending one byte just inside it can hold a slot indefinitely. */
#define CONNECTION_DEADLINE_MS 2000
#define APP_CONF_REFRESH_EVERY 10
#define MAX_CONNECTIONS 64

/* A fan that will not spin must escalate rather than wait for temperature. */
#define STALL_DUTY_THRESHOLD 50
#define STALL_FORCE_AFTER 5
#define STALL_LOG_AFTER 15
#define STALL_LOG_EVERY 10

/* If the fan node cannot be written at all, this daemon does not own the
 * fan and must stop claiming it, or the guard keeps yielding to something
 * that cannot drive it. */
#define WRITE_FAIL_HEARTBEAT_STOP 5

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_log_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_conn_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_connections = 0;
static int g_bad_tokens = 0;

static fan_config_t g_cfg;
static proto_status_t g_status;
static char g_token[PROTO_TOKEN_LEN + 1];
static int g_listen_fd = -1;
static int g_port = 0;
static power_dev_t g_power;
static perf_dev_t g_perf;
static int g_perf_mode_index = -1;
static int g_perf_power_save = 0;
static int g_perf_power_save_wanted = 0;
static int g_perf_power_save_pending = 0;
static long g_perf_power_save_retry_ms = 0;
static long g_perf_tuning_next_check_ms = 0;

/* Lighting is the one device this daemon can do without: the fan and the
 * power paths do not depend on it, so a missing controller is never a reason
 * to exit. Nothing is held open on it: every send opens the node and closes
 * it again.
 *
 * One dedicated worker owns the controller. A write to it can block, and a
 * connection thread that blocks inside that write never comes back: it holds
 * a connection slot for good, and it holds g_light_mu with it. So no
 * connection thread ever touches the device. It hands the worker a request
 * and waits with a bound, the worker does the open, the write and the close,
 * and no mutex is held while it does. */
static pthread_mutex_t g_light_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_light_work_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t g_light_done_cv = PTHREAD_COND_INITIALIZER;

static pthread_mutex_t g_pad_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_pad_config_mu = PTHREAD_MUTEX_INITIALIZER;
static pad_settings_t g_pad_settings;
static keymap_table_t g_keymap;
static int g_pad_present;
static int g_pad_neutral_pending;
static int g_pad_wake_fds[2] = {-1, -1};
static pthread_mutex_t g_pad_mouse_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_pad_mouse_fd = -1;

/* The node the saved state was last written to, so a controller that comes
 * back as a different node can be told apart from the one that already holds
 * the state. */
static char g_light_node[512];
static dev_t g_light_rdev;
static ino_t g_light_ino;
static int g_light_absent_at_start; /* the controller was not there at boot */

/* How long a connection thread waits for g_light_mu before answering instead.
 *
 * No send holds it any more: the worker does its device work with nothing
 * held, and takes the mutex only to move a few globals. The bound stays
 * because a connection thread must never be parked for good on a lock. */
#define LIGHT_LOCK_WAIT_MS 2000

/* How long a connection thread waits for the lighting worker before it
 * answers and goes.
 *
 * Under the app's own two-second socket timeout, so a controller that has
 * stopped answering costs the app an error reply rather than an IOException
 * and a dropped connection. */
#define LIGHT_REPLY_WAIT_MS 1500

/* Takes g_light_mu, or gives up and returns non-zero rather than queueing
 * behind a send that may never finish. */
static int light_lock(void) {
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += LIGHT_LOCK_WAIT_MS / 1000;
    deadline.tv_nsec += (LIGHT_LOCK_WAIT_MS % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }
    return pthread_mutex_timedlock(&g_light_mu, &deadline);
}

/* Serialises a whole mode change: apply, publish the restore target, save the
 * config and update the reported mode. Each request runs on its own thread and
 * the app can have more than one in flight, so without this two overlapping
 * changes can leave the hardware caps, the restore target, the saved config
 * and the reported mode referring to different selections. */
static pthread_mutex_t g_perf_mu = PTHREAD_MUTEX_INITIALIZER;
static light_state_t g_light_state; /* the last state the device accepted */
static int g_light_applied;         /* has the saved state reached the device */

static long light_now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

typedef enum {
    LIGHT_JOB_APPLY,  /* apply one setter's edit and send the result */
    LIGHT_JOB_ATTACH  /* make sure the controller holds the saved state */
} light_job_kind_t;

typedef enum {
    LIGHT_EDIT_POWER,
    LIGHT_EDIT_BRIGHTNESS,
    LIGHT_EDIT_EFFECT,
    LIGHT_EDIT_COLOR
} light_edit_kind_t;

/* What one setter changes, already parsed. The worker applies it to whatever
 * the device holds when its turn comes, so two commands that arrive together
 * are applied one after the other rather than one on top of a stale copy. */
typedef struct {
    light_edit_kind_t kind;
    int a, b, c;
} light_edit_t;

typedef enum {
    LIGHT_RESULT_OK = 0,
    LIGHT_RESULT_NOT_FOUND,    /* there is no controller */
    LIGHT_RESULT_OPEN_FAILED,  /* there is one and its node cannot be opened */
    LIGHT_RESULT_WRITE_FAILED, /* a frame did not take */
    LIGHT_RESULT_SAVE_FAILED,  /* applied, but could not be persisted */
    LIGHT_RESULT_INVALID       /* the edit does not make a state the device takes */
} light_result_t;

typedef struct {
    int in_use;
    int started;   /* the worker has taken it */
    int done;      /* the worker has finished it */
    int cancelled; /* the connection thread stopped waiting for it */
    unsigned long seq; /* submission order; the worker takes the smallest */
    light_job_kind_t kind;
    light_edit_t edit;
    light_result_t result;
} light_job_t;

/* The queue is a fixed array, and it is as long as the connection cap plus
 * the one request made at start: every queued request belongs to a thread
 * that is waiting for it, and the accept loop caps those at MAX_CONNECTIONS.
 * A worker that is stuck must not be able to make this daemon allocate, and
 * a full queue means the daemon is already at its connection cap.
 *
 * The queue is bounded by refusing, not by coalescing. A refused command is
 * answered at once and leaves nothing behind; a coalesced one would drop a
 * state the user asked for and answer "OK" for something the device never
 * took. Refusing costs the app a retry, which its own poll already makes. */
#define LIGHT_QUEUE_MAX (MAX_CONNECTIONS + 1)

static light_job_t g_light_jobs[LIGHT_QUEUE_MAX];
static int g_light_worker_running;
static int g_light_job_running;
static long g_light_running_since_ms;
static unsigned long g_light_job_seq;

/* Reads the driver state and the charger state into one snapshot. */
static void power_snapshot(proto_power_t *out) {
    int bypass = 0, capacity = POWER_CAPACITY_MAX, charger = 0;

    if (power_read_bypass(&g_power, &bypass) != 0) bypass = 0;
    if (power_read_capacity(&g_power, &capacity) != 0) capacity = POWER_CAPACITY_MAX;
    if (power_charger_online(SUPPLY_ROOT, &charger) != 0) charger = 0;

    out->bypass = bypass;
    out->max_capacity = capacity;
    out->charger_online = charger;
    out->bypass_allowed = power_policy_bypass_allowed(charger);
}

static void logmsg(const char *fmt, ...) {
    pthread_mutex_lock(&g_log_mu);

    /* Anything that logs on every poll of a persistent failure writes for
     * ever. Keep the newest part of the file and drop the rest. */
    logfile_rotate(LOG_PATH, LOG_MAX_BYTES, LOG_KEEP_BYTES);

    FILE *f = fopen(LOG_PATH, "a");
    if (f) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);

        fprintf(f, "%02d:%02d:%02d ", tm.tm_hour, tm.tm_min, tm.tm_sec);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fputc('\n', f);
        fclose(f);
    }

    pthread_mutex_unlock(&g_log_mu);
}

static perf_tuning_paths_t perf_current_tuning_paths(void) {
    perf_tuning_paths_t paths = {
        .walt_root = WALT_ROOT,
        .cpuctl_root = CPUCTL_ROOT,
        .cpu_root = CPU_ROOT,
        .bus_dcvs_root = BUS_DCVS_ROOT,
        .gpu_root = GPU_ROOT,
    };
    return paths;
}

static int perf_calculate_caps(const perf_mode_t *mode, long *policy_khz, long *gpu_hz) {
    for (int i = 0; i < g_perf.policy_count; i++) {
        long min_khz = 0;
        long max_khz = 0;
        /* Read hardware cpuinfo_min_freq rather than live scaling_min_freq:
         * a 100-200ms Qualcomm touch boost raises scaling_min_freq to full
         * clock right as the user taps a mode button, which otherwise raised
         * Quiet/Balanced caps up to 3.15 GHz. */
        if (perf_read_policy_cpuinfo_min(&g_perf, i, &min_khz) != 0 ||
            perf_read_policy_cpuinfo_max(&g_perf, i, &max_khz) != 0 ||
            perf_policy_cpu_cap_for_policy(mode, g_perf.policies[i].index,
                                           min_khz, max_khz, &policy_khz[i]) != 0) {
            return -1;
        }
    }

    long bins[64];
    size_t n_bins = 0;
    if (perf_read_gpu_bins(&g_perf, bins, sizeof bins / sizeof bins[0], &n_bins) != 0 ||
        perf_policy_gpu_cap(mode, bins, n_bins, gpu_hz) != 0) {
        return -1;
    }
    return 0;
}

static int perf_publish(const long *policy_khz, long gpu_hz) {
    int indices[PERF_MAX_POLICIES];
    for (int i = 0; i < g_perf.policy_count; i++) indices[i] = g_perf.policies[i].index;
    return perf_restore_publish(PERF_RESTORE_PATH, indices, policy_khz,
                                (size_t)g_perf.policy_count, gpu_hz);
}

static long perf_now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

static int perf_set_power_save(int wanted) {
    char *argv[] = {"cmd", "power", "set-mode", wanted ? "1" : "0", NULL};
    return run_command(CMD_PATH, argv, NULL, 0);
}

/* The caller holds g_perf_mu, except during startup before threads exist. */
static void perf_record_result(int mode_index, int power_save, int command_status) {
    g_perf_power_save_wanted = power_save;
    g_perf_power_save_pending = command_status != 0;
    g_perf_power_save_retry_ms = perf_now_ms() + PERF_POWER_SAVE_RETRY_MS;

    pthread_mutex_lock(&g_mu);
    g_perf_mode_index = mode_index;
    if (command_status == 0) g_perf_power_save = power_save;
    pthread_mutex_unlock(&g_mu);

    if (command_status != 0) {
        logmsg("could not set power save mode %d (status %d); retrying every five seconds",
               power_save, command_status);
    }
}

static void perf_retry_power_save(void) {
    if (pthread_mutex_trylock(&g_perf_mu) != 0) return;
    if (!g_perf_power_save_pending || perf_now_ms() < g_perf_power_save_retry_ms) {
        pthread_mutex_unlock(&g_perf_mu);
        return;
    }

    int wanted = g_perf_power_save_wanted;
    int status = perf_set_power_save(wanted);
    if (status == 0) {
        g_perf_power_save_pending = 0;
        pthread_mutex_lock(&g_mu);
        g_perf_power_save = wanted;
        pthread_mutex_unlock(&g_mu);
        logmsg("applied power save mode %d after retry", wanted);
    } else {
        g_perf_power_save_retry_ms = perf_now_ms() + PERF_POWER_SAVE_RETRY_MS;
    }
    pthread_mutex_unlock(&g_perf_mu);
}

/* init.kernel.post_boot runs on sys.boot_completed=1 after Magisk service.sh
 * starts this daemon, overwriting WALT/core_ctl/bus_dcvs back to defaults.
 * Vendor perf2-hal and poweropt-service can also lift scaling_max_freq above
 * a Quiet/Balanced ceiling when a boost expires. Check every five seconds and
 * re-apply drifted tuning nodes; for capped modes, re-assert a policy or GPU
 * cap ONLY when actual > requested (never raise actual when Thermal Guard has
 * clamped a policy down to its hardware floor). */
static void perf_maintain_tuning(void) {
    long now = perf_now_ms();
    if (now < g_perf_tuning_next_check_ms) return;
    if (pthread_mutex_trylock(&g_perf_mu) != 0) return;

    g_perf_tuning_next_check_ms = now + PERF_TUNING_CHECK_MS;

    pthread_mutex_lock(&g_mu);
    int mode_index = g_perf_mode_index;
    pthread_mutex_unlock(&g_mu);

    perf_mode_t mode;
    if (perf_policy_mode_at(mode_index, &mode) == 0) {
        perf_tuning_paths_t tuning_paths = perf_current_tuning_paths();
        if (perf_tuning_needs_reapply(&tuning_paths, mode.tuning)) {
            int nodes = perf_apply_tuning(&tuning_paths, mode.tuning);
            logmsg("re-applied %s tuning (%d nodes) after system reset", mode.name, nodes);
        }

        if (mode.cpu_percent < 100) {
            long policy_khz[PERF_MAX_POLICIES];
            long gpu_hz = 0;
            if (perf_calculate_caps(&mode, policy_khz, &gpu_hz) == 0) {
                for (int i = 0; i < g_perf.policy_count; i++) {
                    long actual = 0;
                    if (perf_read_policy_max(&g_perf, i, &actual) == 0 && actual > policy_khz[i]) {
                        if (perf_write_policy_max(&g_perf, i, policy_khz[i]) == 0) {
                            logmsg("re-applied %s policy%d cap %ld (drifted to %ld)",
                                   mode.name, g_perf.policies[i].index, policy_khz[i], actual);
                        }
                    }
                }
                long actual_gpu = 0;
                if (perf_read_gpu_max(&g_perf, &actual_gpu) == 0 && actual_gpu > gpu_hz) {
                    if (perf_write_gpu_max(&g_perf, gpu_hz) == 0) {
                        logmsg("re-applied %s GPU cap %ld (drifted to %ld)",
                               mode.name, gpu_hz, actual_gpu);
                    }
                }
            }
        }
    }
    pthread_mutex_unlock(&g_perf_mu);
}

/* A cpufreq cap may not land on the first write when a 100-200ms Qualcomm
 * perf2-hal touch boost is holding a policy's QoS floor up right as the user
 * taps a mode button. Re-assert unsettled policies across a shared ~900ms
 * window (staying well inside the app's 2000ms socket timeout). */
#define SETTLE_ATTEMPTS 30
#define SETTLE_SLEEP_NS (30L * 1000L * 1000L)

static void settle_pause(void) {
    struct timespec ts = {0, SETTLE_SLEEP_NS};
    nanosleep(&ts, NULL);
}

static int settle_all_policies(const long *requested, long *actuals, int *failed_policy) {
    int settled[PERF_MAX_POLICIES] = {0};

    for (int attempt = 0; attempt < SETTLE_ATTEMPTS; attempt++) {
        int pending = 0;
        for (int i = 0; i < g_perf.policy_count; i++) {
            if (settled[i]) continue;
            long actual = 0;
            if (perf_read_policy_max(&g_perf, i, &actual) != 0) {
                *failed_policy = g_perf.policies[i].index;
                return -1;
            }
            actuals[i] = actual;
            if (perf_policy_cap_accepted(requested[i], actual) == 0) {
                settled[i] = 1;
            } else {
                /* Re-write so we win the instant a transient touch boost ends. */
                (void)perf_write_policy_max(&g_perf, i, requested[i]);
                pending++;
            }
        }
        if (pending == 0) return 0;
        if (attempt + 1 < SETTLE_ATTEMPTS) settle_pause();
    }

    for (int i = 0; i < g_perf.policy_count; i++) {
        if (!settled[i]) {
            *failed_policy = g_perf.policies[i].index;
            return -1;
        }
    }
    return 0;
}

static int settle_gpu_max(long requested, long *out_actual) {
    for (int attempt = 0; attempt < SETTLE_ATTEMPTS; attempt++) {
        long actual = 0;
        if (perf_read_gpu_max(&g_perf, &actual) != 0) return -1;
        if (perf_policy_cap_accepted(requested, actual) == 0) {
            *out_actual = actual;
            return 0;
        }
        (void)perf_write_gpu_max(&g_perf, requested);
        if (attempt + 1 < SETTLE_ATTEMPTS) settle_pause();
    }
    return -1;
}

static int perf_apply_mode(const perf_mode_t *mode, long *policy_khz, long *gpu_hz,
                           int *power_save_status, char *error, size_t error_size) {
    if (perf_calculate_caps(mode, policy_khz, gpu_hz) != 0) {
        snprintf(error, error_size, "could not calculate performance caps");
        return -1;
    }

    /* Apply WALT/core_ctl/input_boost/bwmon tuning first so Quiet disables
     * input_boost and tightens sched_fmax_cap before cpufreq caps are written. */
    perf_tuning_paths_t tuning_paths = perf_current_tuning_paths();
    int tuning_nodes = perf_apply_tuning(&tuning_paths, mode->tuning);
    logmsg("performance mode %s updated %d kernel tuning nodes", mode->name, tuning_nodes);

    for (int i = 0; i < g_perf.policy_count; i++) {
        int policy = g_perf.policies[i].index;
        if (perf_write_policy_max(&g_perf, i, policy_khz[i]) != 0) {
            snprintf(error, error_size, "could not write policy%d/scaling_max_freq", policy);
            return -1;
        }
    }

    long actuals[PERF_MAX_POLICIES] = {0};
    int failed_policy = -1;
    if (settle_all_policies(policy_khz, actuals, &failed_policy) != 0) {
        long target = 0;
        for (int i = 0; i < g_perf.policy_count; i++) {
            if (g_perf.policies[i].index == failed_policy) {
                target = policy_khz[i];
                break;
            }
        }
        snprintf(error, error_size,
                 "policy%d/scaling_max_freq did not settle at or below %ld",
                 failed_policy, target);
        return -1;
    }
    for (int i = 0; i < g_perf.policy_count; i++) {
        /* Keep the requested cap for the restore target. Publishing the
         * observed value would be wrong: if a mode is applied while the guard
         * is clamping, the observed value is the clamp minimum, and the guard
         * would then restore every policy to that minimum on release. */
        logmsg("performance policy%d scaling_max_freq=%ld (requested %ld)",
               g_perf.policies[i].index, actuals[i], policy_khz[i]);
    }

    if (perf_write_gpu_max(&g_perf, *gpu_hz) != 0) {
        snprintf(error, error_size, "could not write devfreq/max_freq");
        return -1;
    }
    long actual_gpu = 0;
    if (settle_gpu_max(*gpu_hz, &actual_gpu) != 0) {
        snprintf(error, error_size, "devfreq/max_freq did not settle at or below %ld", *gpu_hz);
        return -1;
    }
    logmsg("performance GPU max_freq=%ld (requested %ld)", actual_gpu, *gpu_hz);

    *power_save_status = perf_set_power_save(mode->power_save);
    return 0;
}

static void perf_snapshot(proto_perf_t *out) {
    pthread_mutex_lock(&g_mu);
    out->mode_index = g_perf_mode_index;
    out->power_save = g_perf_power_save;
    pthread_mutex_unlock(&g_mu);

    out->cpu_capped = 0;
    out->gpu_capped = 0;

    perf_mode_t mode;
    if (perf_policy_mode_at(out->mode_index, &mode) != 0) return;

    long policy_khz[PERF_MAX_POLICIES];
    long gpu_hz = 0;
    if (perf_calculate_caps(&mode, policy_khz, &gpu_hz) != 0) return;

    /* "Capped" means the cap is in force, not that the kernel holds the exact
     * value that was requested: a cpufreq maximum is snapped down to a
     * frequency the kernel supports, so an equality test reports every
     * capped mode as uncapped. */
    out->cpu_capped = 1;
    for (int i = 0; i < g_perf.policy_count; i++) {
        long actual = 0;
        if (perf_read_policy_max(&g_perf, i, &actual) != 0 ||
            perf_policy_cap_accepted(policy_khz[i], actual) != 0) {
            out->cpu_capped = 0;
            break;
        }
    }

    long actual_gpu = 0;
    if (perf_read_gpu_max(&g_perf, &actual_gpu) == 0 &&
        perf_policy_cap_accepted(gpu_hz, actual_gpu) == 0) {
        out->gpu_capped = 1;
    }
}

/* Sends a whole state to the lighting controller.
 *
 * Only the switch frame carries the on/off bit and the brightness, so the
 * state goes as that frame first and as the colour or effect frame after it.
 * With the lights off the second frame is withheld: it carries no off, and
 * might turn them on.
 *
 * The node is opened for the send and closed again, once for every frame. A
 * descriptor held across commands stops reaching the LEDs while the node
 * itself stays the same and every write still returns success, which is how
 * the app came to show the lights as on while they were dark; and two frames
 * written through one descriptor back to back leave the controller dark.
 *
 * Returns 0 only when every frame was accepted, and -1 when there is no
 * controller or a frame did not take.
 *
 * The lighting worker calls this, and holds no mutex while it does. */
static int light_device_send(const light_state_t *st) {
    unsigned char frames[2][64];
    int count = light_policy_build_sequence(st, frames);
    if (count < 0) return -1;

    /* 0, or the transport's own code: -1 no controller, -2 cannot open it,
     * -3 a frame did not take. */
    return light_send_frames(HIDRAW_ROOT, DEV_ROOT, frames, count);
}

/* Records what the last send did, and which node took it, so a controller
 * that comes back after a bus reset can be recognised and re-applied. Fills
 * node with the node that took the state, when there is one.
 *
 * The lighting worker calls this with no mutex held: the sysfs scan and the
 * stat are not the controller, and nothing here can block on it. */
static void light_note_send(int ok, char *node, size_t node_size) {
    char path[sizeof g_light_node];
    struct stat st;
    int found = light_find(HIDRAW_ROOT, DEV_ROOT, path, sizeof path) == 0 &&
                stat(path, &st) == 0;

    pthread_mutex_lock(&g_light_mu);
    if (!ok) {
        /* The device may hold only part of what was sent, or nothing at all.
         * Clearing this is what stops the next command, and the app's poll,
         * short-circuiting on a state that never reached it. */
        g_light_applied = 0;
    } else if (found) {
        snprintf(g_light_node, sizeof g_light_node, "%s", path);
        g_light_rdev = st.st_rdev;
        g_light_ino = st.st_ino;
        g_light_applied = 1;
        if (node && node_size) snprintf(node, node_size, "%s", path);
    }
    pthread_mutex_unlock(&g_light_mu);
}

/* Makes sure the controller is present and holds the saved state.
 *
 * The daemon can start before every device node exists, so an absent
 * controller is looked for again on every lighting command instead of being
 * written off at start.
 *
 * Returns 0 when the controller holds the saved state, -1 when there is no
 * controller, -2 when there is one but the saved state would not take, and -3
 * when there is one and its node cannot be opened. A state that never reached
 * the device must not be reported as the current one.
 *
 * The lighting worker calls this, and holds no mutex while it does. */
static int light_device_attach(char *node, size_t node_size) {
    char path[sizeof g_light_node];
    struct stat st;
    if (light_find(HIDRAW_ROOT, DEV_ROOT, path, sizeof path) != 0) return -1;
    if (stat(path, &st) != 0) return -1;

    pthread_mutex_lock(&g_light_mu);
    /* Re-apply when this is not the node the state was last written to: a
     * controller that came back after a bus reset holds none of what we
     * stored, and without this the helper keeps reporting a state the LEDs do
     * not have. The app polls once a second, so a controller that drops and
     * returns heals within a second instead of waiting for a write to fail. */
    int already = g_light_applied && strcmp(path, g_light_node) == 0 &&
                  st.st_rdev == g_light_rdev && st.st_ino == g_light_ino;
    light_state_t saved_state = g_light_state;
    int absent_at_start = g_light_absent_at_start;
    pthread_mutex_unlock(&g_light_mu);

    if (already) return 0;

    int sent = light_device_send(&saved_state);
    if (sent != 0) {
        light_note_send(0, NULL, 0);
        /* A node that is there and cannot be opened is not a frame that did
         * not take, and saying so is the difference between a controller that
         * is absent and one that is present and out of reach. */
        return sent == -2 ? -3 : -2;
    }
    light_note_send(1, node, node_size);

    /* A controller that was not there when the daemon started is worth one
     * line of its own: it is the difference between a normal boot and a boot
     * that raced the USB enumeration. */
    if (absent_at_start) {
        pthread_mutex_lock(&g_light_mu);
        g_light_absent_at_start = 0;
        pthread_mutex_unlock(&g_light_mu);
        logmsg("lighting controller found after start at %s", node);
    }
    logmsg("applied the saved lighting state to %s", node);
    return 0;
}

static void light_apply_edit(const light_edit_t *edit, light_state_t *st);

/* The worker's answer to an attach request. */
static light_result_t light_job_attach(char *node, size_t node_size) {
    int attached = light_device_attach(node, node_size);
    if (attached == 0) return LIGHT_RESULT_OK;
    if (attached == -1) return LIGHT_RESULT_NOT_FOUND;
    return attached == -3 ? LIGHT_RESULT_OPEN_FAILED : LIGHT_RESULT_WRITE_FAILED;
}

/* The worker's answer to one of the four setters.
 *
 * The order is the point: validate, write, and only then persist. A write
 * that fails must not leave light.conf claiming a state the device does not
 * have, and the in-memory state, which is what "light" reports, moves only
 * once the device holds the new one.
 *
 * The edit is applied to whatever the device holds when this request's turn
 * comes, not to a copy taken when the command arrived: two commands that
 * arrive together are applied one after the other, so a colour is never
 * persisted on top of an effect that was written after it. */
static light_result_t light_job_apply(const light_edit_t *edit, char *node, size_t node_size) {
    pthread_mutex_lock(&g_light_mu);
    light_state_t candidate = g_light_state;
    pthread_mutex_unlock(&g_light_mu);

    light_apply_edit(edit, &candidate);
    if (light_policy_validate(&candidate) != 0) return LIGHT_RESULT_INVALID;

    int attached = light_device_attach(node, node_size);
    if (attached == -1) return LIGHT_RESULT_NOT_FOUND;
    if (attached == -3) return LIGHT_RESULT_OPEN_FAILED;
    if (attached == -2) return LIGHT_RESULT_WRITE_FAILED;

    int sent = light_device_send(&candidate);
    if (sent != 0) {
        light_note_send(0, NULL, 0);
        if (sent == -1) return LIGHT_RESULT_NOT_FOUND;
        return sent == -2 ? LIGHT_RESULT_OPEN_FAILED : LIGHT_RESULT_WRITE_FAILED;
    }
    light_note_send(1, node, node_size);

    /* The device holds this state now, so it is what "light" reports from
     * here on, whether or not it could be saved for the next boot. */
    pthread_mutex_lock(&g_light_mu);
    g_light_state = candidate;
    pthread_mutex_unlock(&g_light_mu);

    if (light_config_save(LIGHT_CONF_PATH, &candidate) != 0) return LIGHT_RESULT_SAVE_FAILED;
    return LIGHT_RESULT_OK;
}

/* Reads what one setter changes. Returns -1 only when the argument is not a
 * value at all. Whether a value is one the device accepts is for
 * light_policy_validate to say, so that every bad value gets the one answer. */
static int light_parse_edit(const char *cmd, const char *arg, light_edit_t *out) {
    if (strcmp(cmd, "set-light-power") == 0) {
        out->kind = LIGHT_EDIT_POWER;
        return light_policy_parse_int(arg, &out->a);
    }

    if (strcmp(cmd, "set-light-brightness") == 0) {
        out->kind = LIGHT_EDIT_BRIGHTNESS;
        return light_policy_parse_int(arg, &out->a);
    }

    /* Choosing an effect turns the lights on. The id is not checked against
     * the ones that have a name: trying bytes by hand is how the unnamed
     * ones are found. It is checked against the two command bytes, which are
     * not effects and would silently do something else. */
    if (strcmp(cmd, "set-light-effect") == 0) {
        out->kind = LIGHT_EDIT_EFFECT;
        if (light_policy_parse_int(arg, &out->a) != 0) return -1;
        if (!light_policy_is_effect_id(out->a)) return -1;
        return 0;
    }

    /* set-light-color. Choosing a colour turns the lights on too. */
    out->kind = LIGHT_EDIT_COLOR;
    int rgb[3];
    if (light_policy_parse_color(arg, rgb) != 0) return -1;
    out->a = rgb[0];
    out->b = rgb[1];
    out->c = rgb[2];
    return 0;
}

/* Writes one parsed edit into *st. */
static void light_apply_edit(const light_edit_t *edit, light_state_t *st) {
    switch (edit->kind) {
        case LIGHT_EDIT_POWER:
            st->on = edit->a;
            break;
        case LIGHT_EDIT_BRIGHTNESS:
            st->brightness = edit->a;
            break;
        case LIGHT_EDIT_EFFECT:
            st->model = edit->a;
            st->on = 1;
            break;
        case LIGHT_EDIT_COLOR:
            st->r = edit->a;
            st->g = edit->b;
            st->b = edit->c;
            st->model = 0xFE;
            st->on = 1;
            break;
    }
}

/* The oldest request the worker has not taken yet, or NULL. A request whose
 * connection thread gave up before it started has already been freed.
 *
 * Oldest by submission, not by slot. A slot is freed when its request
 * completes, so a request submitted later can sit in a lower slot than one
 * submitted earlier that is still queued; taking the lowest slot would apply
 * those two backwards and leave the device holding the older command while
 * both callers were told theirs was taken. */
static light_job_t *light_take_job_locked(void) {
    light_job_t *oldest = NULL;
    for (int i = 0; i < LIGHT_QUEUE_MAX; i++) {
        light_job_t *job = &g_light_jobs[i];
        if (!job->in_use || job->started) continue;
        if (oldest && oldest->seq <= job->seq) continue;
        oldest = job;
    }
    if (oldest) oldest->started = 1;
    return oldest;
}

/* The lighting worker: the only thread that touches the controller.
 *
 * It takes one queued request at a time and runs it with no mutex held, so a
 * write that never returns costs this thread and nothing else. */
static void *light_worker(void *arg) {
    (void)arg;

    for (;;) {
        pthread_mutex_lock(&g_light_mu);
        light_job_t *job;
        while ((job = light_take_job_locked()) == NULL) {
            pthread_cond_wait(&g_light_work_cv, &g_light_mu);
        }
        g_light_job_running = 1;
        g_light_running_since_ms = light_now_ms();
        pthread_mutex_unlock(&g_light_mu);

        char node[sizeof g_light_node];
        node[0] = '\0';
        light_result_t result = job->kind == LIGHT_JOB_APPLY
                                    ? light_job_apply(&job->edit, node, sizeof node)
                                    : light_job_attach(node, sizeof node);

        pthread_mutex_lock(&g_light_mu);
        job->result = result;
        job->done = 1;
        /* A request whose connection thread gave up has nobody left to wait
         * for it, and this thread is the one still holding its slot. */
        if (job->cancelled) job->in_use = 0;
        g_light_job_running = 0;
        pthread_cond_broadcast(&g_light_done_cv);
        pthread_mutex_unlock(&g_light_mu);
    }
    return NULL;
}

/* Hands one request to the lighting worker and waits for its answer, with a
 * bound. Returns 0 and fills *out when the worker answered, or -1 when the
 * request was refused or the wait ran out.
 *
 * Two refusals, and both answer at once rather than queueing:
 *
 * The queue is full. Every request in it belongs to a connection thread that
 * is waiting for it, and the accept loop caps those at MAX_CONNECTIONS, so
 * this only happens when the daemon is already at its connection cap.
 *
 * The worker is inside a write that has already outlived the bound its own
 * caller had. Nothing queued behind it can be answered in time, so queueing
 * would only hold a connection thread for a reply that is already late. This
 * is what keeps a stuck controller from costing connection threads at all.
 *
 * A request that is refused or abandoned is marked cancelled. The worker
 * skips it when it has not started it yet. When it has, the worker finishes
 * it: the frames reached the device, so the state it wrote is what the device
 * holds, and that is what "light" reports from then on. */
static int light_submit(light_job_kind_t kind, const light_edit_t *edit, light_result_t *out) {
    if (light_lock() != 0) return -1;

    if (!g_light_worker_running ||
        (g_light_job_running &&
         light_now_ms() - g_light_running_since_ms >= LIGHT_REPLY_WAIT_MS)) {
        pthread_mutex_unlock(&g_light_mu);
        return -1;
    }

    light_job_t *job = NULL;
    for (int i = 0; i < LIGHT_QUEUE_MAX; i++) {
        if (!g_light_jobs[i].in_use) {
            job = &g_light_jobs[i];
            break;
        }
    }
    if (!job) {
        pthread_mutex_unlock(&g_light_mu);
        return -1;
    }

    job->in_use = 1;
    job->started = 0;
    job->done = 0;
    job->cancelled = 0;
    job->seq = ++g_light_job_seq;
    job->kind = kind;
    job->result = LIGHT_RESULT_OK;
    if (edit) job->edit = *edit;

    pthread_cond_signal(&g_light_work_cv);

    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += LIGHT_REPLY_WAIT_MS / 1000;
    deadline.tv_nsec += (LIGHT_REPLY_WAIT_MS % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }

    while (!job->done) {
        if (pthread_cond_timedwait(&g_light_done_cv, &g_light_mu, &deadline) == ETIMEDOUT) break;
    }

    if (!job->done) {
        job->cancelled = 1;
        if (!job->started) job->in_use = 0;
        pthread_mutex_unlock(&g_light_mu);
        return -1;
    }

    *out = job->result;
    job->in_use = 0;
    pthread_mutex_unlock(&g_light_mu);
    return 0;
}

/* Applies one of the four set-light-* commands.
 *
 * The command is validated here, before anything is queued, so a value the
 * device would not take never reaches the controller and never waits for it.
 * The write itself belongs to the lighting worker: a connection thread must
 * never be the one inside a write that can block for ever. */
static void handle_light_set(const char *cmd, const char *arg, char *reply, size_t n) {
    light_edit_t edit;
    if (light_parse_edit(cmd, arg, &edit) != 0) {
        snprintf(reply, n, "ERR invalid light state");
        return;
    }

    if (light_lock() != 0) {
        snprintf(reply, n, "ERR lighting busy");
        return;
    }
    light_state_t candidate = g_light_state;
    pthread_mutex_unlock(&g_light_mu);

    light_apply_edit(&edit, &candidate);
    if (light_policy_validate(&candidate) != 0) {
        snprintf(reply, n, "ERR invalid light state");
        return;
    }

    light_result_t result;
    if (light_submit(LIGHT_JOB_APPLY, &edit, &result) != 0) {
        snprintf(reply, n, "ERR lighting busy");
        return;
    }

    switch (result) {
        case LIGHT_RESULT_OK:
            snprintf(reply, n, "OK");
            break;
        case LIGHT_RESULT_NOT_FOUND:
            snprintf(reply, n, "ERR lighting controller not found");
            break;
        case LIGHT_RESULT_OPEN_FAILED:
            snprintf(reply, n, "ERR lighting controller could not be opened");
            break;
        case LIGHT_RESULT_WRITE_FAILED:
            snprintf(reply, n, "ERR could not write the light frame");
            break;
        case LIGHT_RESULT_SAVE_FAILED:
            snprintf(reply, n, "ERR light state applied but could not be saved");
            break;
        default:
            snprintf(reply, n, "ERR invalid light state");
            break;
    }
}

/* Answers the app's once-a-second `light` poll.
 *
 * Nothing here opens the controller: a poll must not write to it. When the
 * controller is the node that last took the state, the answer is the state
 * the device holds and no request is made at all, so a poll is answered even
 * while the worker is inside a write that never returns.
 *
 * When the node changed, or the last write did not take, the controller may
 * hold none of what was stored, and re-applying it is the worker's. A stuck
 * controller then answers "busy" rather than a state it may not have. */
static void handle_light_status(char *reply, size_t n) {
    char path[sizeof g_light_node];
    struct stat node;
    if (light_find(HIDRAW_ROOT, DEV_ROOT, path, sizeof path) != 0 || stat(path, &node) != 0) {
        snprintf(reply, n, "ERR lighting controller not found");
        return;
    }

    if (light_lock() != 0) {
        snprintf(reply, n, "ERR lighting busy");
        return;
    }
    int current = g_light_applied && strcmp(path, g_light_node) == 0 &&
                  node.st_rdev == g_light_rdev && node.st_ino == g_light_ino;
    light_state_t st = g_light_state;
    pthread_mutex_unlock(&g_light_mu);

    if (!current) {
        light_result_t result;
        if (light_submit(LIGHT_JOB_ATTACH, NULL, &result) != 0) {
            snprintf(reply, n, "ERR lighting busy");
            return;
        }
        if (result == LIGHT_RESULT_NOT_FOUND) {
            snprintf(reply, n, "ERR lighting controller not found");
            return;
        }
        if (result == LIGHT_RESULT_OPEN_FAILED) {
            snprintf(reply, n, "ERR lighting controller could not be opened");
            return;
        }
        if (result != LIGHT_RESULT_OK) {
            snprintf(reply, n, "ERR could not write the light frame");
            return;
        }
        if (light_lock() != 0) {
            snprintf(reply, n, "ERR lighting busy");
            return;
        }
        st = g_light_state;
        pthread_mutex_unlock(&g_light_mu);
    }

    char payload[PROTO_MAX_LINE];
    if (proto_format_light(payload, sizeof payload, &st) < 0) {
        snprintf(reply, n, "ERR light too long");
        return;
    }
    snprintf(reply, n, "OK light %s", payload);
}

static int pad_parse_unsigned(const char *arg, unsigned *out) {
    if (!arg || !out || *arg == '\0' || *arg == '-' || *arg == ' ' || *arg == '\t') return -1;
    errno = 0;
    char *end = NULL;
    unsigned long value = strtoul(arg, &end, 10);
    if (end == arg || *end != '\0' || errno == ERANGE || value > UINT_MAX) return -1;
    *out = (unsigned)value;
    return 0;
}

static int pad_parse_doubles(const char *arg, double out[4]) {
    if (!arg || !out) return -1;
    double parsed[4];
    const char *p = arg;

    for (int i = 0; i < 4; i++) {
        if (*p == '\0') return -1;
        errno = 0;
        char *end = NULL;
        parsed[i] = strtod(p, &end);
        if (end == p || errno == ERANGE) return -1;
        if (i < 3) {
            if (*end != ',') return -1;
            p = end + 1;
        } else if (*end != '\0') {
            return -1;
        }
    }

    memcpy(out, parsed, sizeof parsed);
    return 0;
}

static int pad_edit(const char *key, const char *value, pad_settings_t *st) {
    if (strcmp(key, "abxy_style") == 0) return light_policy_parse_int(value, &st->abxy_style);
    if (strcmp(key, "l1l2_swap") == 0) return light_policy_parse_int(value, &st->l1l2_swap);
    if (strcmp(key, "locked") == 0) return pad_parse_unsigned(value, &st->locked_mask);
    if (strcmp(key, "deadzone") == 0) return light_policy_parse_int(value, &st->deadzone);
    if (strcmp(key, "cal_scale") == 0) return pad_parse_doubles(value, st->cal_scale);
    if (strcmp(key, "cal_offset") == 0) return pad_parse_doubles(value, st->cal_offset);
    if (strcmp(key, "rapid_fire_hz") == 0) return light_policy_parse_int(value, &st->rapid_fire_hz);
    if (strcmp(key, "rapid_fire_mask") == 0) return pad_parse_unsigned(value, &st->rapid_fire_mask);
    if (strcmp(key, "mouse_mode") == 0) return light_policy_parse_int(value, &st->mouse_mode);
    return 1;
}

static void pad_close_mouse(void) {
    pthread_mutex_lock(&g_pad_mouse_mu);
    if (g_pad_mouse_fd >= 0) pad_mouse_close(g_pad_mouse_fd);
    g_pad_mouse_fd = -1;
    pthread_mutex_unlock(&g_pad_mouse_mu);
}

static int pad_mouse_frame(const struct input_event *events, int count, int *warned, int create);

static int pad_wake_init(void) {
    if (pipe(g_pad_wake_fds) != 0) return -1;
    for (int i = 0; i < 2; i++) {
        int flags = fcntl(g_pad_wake_fds[i], F_GETFL, 0);
        if (flags < 0 || fcntl(g_pad_wake_fds[i], F_SETFL, flags | O_NONBLOCK) != 0 ||
            fcntl(g_pad_wake_fds[i], F_SETFD, FD_CLOEXEC) != 0) {
            close(g_pad_wake_fds[0]);
            close(g_pad_wake_fds[1]);
            g_pad_wake_fds[0] = -1;
            g_pad_wake_fds[1] = -1;
            return -1;
        }
    }
    return 0;
}

/* Called with g_pad_mu held. A full pipe is already a pending wake-up. */
static void pad_request_neutral_locked(void) {
    g_pad_neutral_pending = 1;
    unsigned char byte = 1;
    ssize_t written;
    do {
        written = write(g_pad_wake_fds[1], &byte, 1);
    } while (written < 0 && errno == EINTR);
}

static void handle_pad_set(const char *key, const char *value, char *reply, size_t n) {
    pthread_mutex_lock(&g_pad_config_mu);
    pad_settings_t candidate;
    pthread_mutex_lock(&g_pad_mu);
    candidate = g_pad_settings;
    pthread_mutex_unlock(&g_pad_mu);

    int edited = pad_edit(key, value, &candidate);
    if (edited == 1) {
        snprintf(reply, n, "ERR unknown gamepad setting");
        pthread_mutex_unlock(&g_pad_config_mu);
        return;
    }
    if (edited != 0 || pad_policy_validate(&candidate) != 0) {
        snprintf(reply, n, "ERR invalid gamepad setting");
        pthread_mutex_unlock(&g_pad_config_mu);
        return;
    }
    if (pad_config_save(PAD_CONF_PATH, &candidate) != 0) {
        snprintf(reply, n, "ERR could not save gamepad config");
        pthread_mutex_unlock(&g_pad_config_mu);
        return;
    }

    pthread_mutex_lock(&g_pad_mu);
    g_pad_settings = candidate;
    pad_request_neutral_locked();
    pthread_mutex_unlock(&g_pad_mu);
    pthread_mutex_unlock(&g_pad_config_mu);
    if (candidate.mouse_mode) {
        int warned = 0;
        pad_mouse_frame(NULL, 0, &warned, 1);
    } else {
        pad_close_mouse();
    }
    snprintf(reply, n, "OK");
}

static void handle_pad_reset(char *reply, size_t n) {
    pad_settings_t defaults;
    pad_policy_defaults(&defaults);
    pthread_mutex_lock(&g_pad_config_mu);
    if (pad_config_save(PAD_CONF_PATH, &defaults) != 0) {
        snprintf(reply, n, "ERR could not save gamepad config");
        pthread_mutex_unlock(&g_pad_config_mu);
        return;
    }

    pthread_mutex_lock(&g_pad_mu);
    g_pad_settings = defaults;
    pad_request_neutral_locked();
    pthread_mutex_unlock(&g_pad_mu);
    pthread_mutex_unlock(&g_pad_config_mu);
    pad_close_mouse();
    snprintf(reply, n, "OK");
}

static const char *const keymap_button_names[] = {
    "btn_a", "btn_b", "btn_x", "btn_y", "btn_tl", "btn_tr",
    "btn_select", "btn_start", "btn_mode", "btn_thumbl", "btn_thumbr",
};

static int keymap_button_index(const char *name) {
    for (int i = 0; i < 11; i++) {
        if (strcmp(name, keymap_button_names[i]) == 0) return i;
    }
    return -1;
}

static int keymap_touch_probe(const keymap_table_t *table) {
    for (int panel = 0; panel < 2; panel++) {
        int needed = 0;
        for (int i = 0; i < 11; i++) {
            if (table->entry[i].kind == KEYMAP_TOUCH && table->entry[i].panel == panel) needed = 1;
        }
        if (!needed) continue;

        if (touch_probe(PAD_UINPUT_PATH) != 0) return panel;
    }
    return -1;
}

static void handle_keymap_set(const char *button, const char *text, char *reply, size_t n) {
    int index = keymap_button_index(button);
    if (index < 0) {
        snprintf(reply, n, "ERR unknown button");
        return;
    }

    keymap_action_t action;
    if (keymap_parse_action(text, &action) != 0) {
        snprintf(reply, n, "ERR invalid key mapping");
        return;
    }

    pthread_mutex_lock(&g_pad_config_mu);
    keymap_table_t candidate;
    pthread_mutex_lock(&g_pad_mu);
    candidate = g_keymap;
    pthread_mutex_unlock(&g_pad_mu);
    candidate.entry[index] = action;
    if (keymap_validate(&candidate) != 0) {
        snprintf(reply, n, "ERR invalid key mapping");
        pthread_mutex_unlock(&g_pad_config_mu);
        return;
    }

    int bad_panel = keymap_touch_probe(&candidate);
    if (bad_panel >= 0) {
        snprintf(reply, n, "ERR could not create the touch device for panel %d", bad_panel);
        pthread_mutex_unlock(&g_pad_config_mu);
        return;
    }
    if (keymap_config_save(KEYMAP_CONF_PATH, &candidate) != 0) {
        snprintf(reply, n, "ERR could not save key mapping");
        pthread_mutex_unlock(&g_pad_config_mu);
        return;
    }

    pthread_mutex_lock(&g_pad_mu);
    g_keymap = candidate;
    pad_request_neutral_locked();
    pthread_mutex_unlock(&g_pad_mu);
    pthread_mutex_unlock(&g_pad_config_mu);
    snprintf(reply, n, "OK");
}

static void handle_keymap_reset(char *reply, size_t n) {
    keymap_table_t defaults;
    keymap_policy_defaults(&defaults);
    pthread_mutex_lock(&g_pad_config_mu);
    if (keymap_config_save(KEYMAP_CONF_PATH, &defaults) != 0) {
        snprintf(reply, n, "ERR could not save key mapping");
        pthread_mutex_unlock(&g_pad_config_mu);
        return;
    }

    pthread_mutex_lock(&g_pad_mu);
    g_keymap = defaults;
    pad_request_neutral_locked();
    pthread_mutex_unlock(&g_pad_mu);
    pthread_mutex_unlock(&g_pad_config_mu);
    snprintf(reply, n, "OK");
}

static long pad_now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

typedef struct {
    int active;
    unsigned short physical_code;
    pad_action_t action;
    int down;                  /* the last frame written held the button down */
    pad_rapid_schedule_t schedule;
} pad_rapid_t;

/* What the pad thread remembers between events. It belongs to that thread. */
typedef struct {
    pad_rapid_t rapid[11];
    int mouse_warned;
    int pointer_x, pointer_y;  /* the left stick as the pointer sees it */
    int pointer_moving;
    long pointer_accum[2];     /* the sub-pixel remainder owed to each axis */
    long pointer_next_ms;
    int trigger_pressed[2];    /* ABS_Z then ABS_RZ, while each stands in for a bumper */
} pad_runtime_t;

/* One frame per output device. Each physical event produces at most one
 * event on one device, so a batch can never fill either. */
typedef struct {
    struct input_event events[PAD_READ_BATCH];
    int count;
} pad_out_t;

static void pad_out_add(pad_out_t *out, unsigned short type, unsigned short code, int value) {
    if (out->count >= PAD_READ_BATCH) return;
    struct input_event *event = &out->events[out->count++];
    memset(event, 0, sizeof *event);
    event->type = type;
    event->code = code;
    event->value = value;
}

static void pad_out_action(pad_out_t *pad, pad_out_t *mouse, const pad_action_t *action, int pressed) {
    /* A bumper traded for a trigger is written as the trigger's axis. */
    unsigned short type = action->code == ABS_Z || action->code == ABS_RZ ? EV_ABS : EV_KEY;
    pad_out_add(action->device == PAD_DEVICE_MOUSE ? mouse : pad, type, action->code,
                pressed ? action->press : action->release);
}

/* Writes one frame to the virtual mouse, creating the device first if it does
 * not exist and create is set. Everything that touches the mouse's descriptor
 * goes through here under one mutex, so a setting that turns mouse mode off
 * cannot close the device under a write in progress.
 *
 * A failure costs only the mouse: the device is closed and the next motion
 * tries again. It never ends the pad loop. */
static int pad_mouse_frame(const struct input_event *events, int count, int *warned, int create) {
    pthread_mutex_lock(&g_pad_mouse_mu);
    if (g_pad_mouse_fd < 0) {
        if (!create) {
            pthread_mutex_unlock(&g_pad_mouse_mu);
            return 0;
        }
        g_pad_mouse_fd = pad_mouse_open(PAD_UINPUT_PATH);
        if (g_pad_mouse_fd < 0) {
            pthread_mutex_unlock(&g_pad_mouse_mu);
            if (!*warned) {
                logmsg("could not create the gamepad pointer, retrying on motion");
                *warned = 1;
            }
            return -1;
        }
        *warned = 0;
    }

    struct input_event frame[PAD_READ_BATCH + 1];
    int failed = 0;
    if (count > 0) {
        memcpy(frame, events, (size_t)count * sizeof *events);
        memset(&frame[count], 0, sizeof frame[count]);
        frame[count].type = EV_SYN;
        frame[count].code = SYN_REPORT;
        failed = pad_mouse_emit_events(g_pad_mouse_fd, frame, count + 1) != 0;
    }
    pthread_mutex_unlock(&g_pad_mouse_mu);

    if (failed) {
        logmsg("could not move the gamepad pointer, retrying on motion");
        pad_close_mouse();
        return -1;
    }
    return 0;
}

/* Lifts both mouse buttons. Used where the virtual pad is driven to rest. */
static void pad_mouse_release(int *warned) {
    struct input_event lift[2];
    memset(lift, 0, sizeof lift);
    lift[0].type = EV_KEY;
    lift[0].code = BTN_LEFT;
    lift[1].type = EV_KEY;
    lift[1].code = BTN_RIGHT;
    pad_mouse_frame(lift, 2, warned, 0);
}

static int pad_emit_with_syn(pad_dev_t *dev, struct input_event *events, int count) {
    memset(&events[count], 0, sizeof events[count]);
    events[count].type = EV_SYN;
    events[count].code = SYN_REPORT;
    return pad_emit(dev, events, count + 1);
}

static int pad_flush(pad_dev_t *dev, pad_out_t *pad, pad_out_t *mouse, int *warned) {
    if (pad->count > 0 && pad_emit_with_syn(dev, pad->events, pad->count) != 0) return -1;
    if (mouse->count > 0) pad_mouse_frame(mouse->events, mouse->count, warned, 1);
    return 0;
}

static void pad_present(int present) {
    pthread_mutex_lock(&g_pad_mu);
    g_pad_present = present;
    pthread_mutex_unlock(&g_pad_mu);
}

static void pad_snapshot(pad_settings_t *out) {
    pthread_mutex_lock(&g_pad_mu);
    *out = g_pad_settings;
    pthread_mutex_unlock(&g_pad_mu);
}

static void keymap_snapshot(keymap_table_t *out) {
    pthread_mutex_lock(&g_pad_mu);
    *out = g_keymap;
    pthread_mutex_unlock(&g_pad_mu);
}

typedef struct {
    touch_dev_t touch[2];
    int slot_owner[2][10];
    int touch_active[11];
    int touch_panel[11];
    int touch_slot[11];
    int key_active[11];
    unsigned short key_code[11];
    unsigned char key_refs[KEY_MAX + 1];
    int keyboard_fd;
    unsigned short keyboard_keys[11]; /* the key set the keyboard was opened with */
    int keyboard_key_count;           /* 0 while no keyboard is open */
    int touch_warned[2];
    int keyboard_warned;
} pad_mapping_runtime_t;

static void pad_mapping_init(pad_mapping_runtime_t *runtime) {
    memset(runtime, 0, sizeof *runtime);
    runtime->keyboard_fd = -1;
    for (int panel = 0; panel < 2; panel++) {
        runtime->touch[panel].fd = -1;
        for (int slot = 0; slot < 10; slot++) runtime->slot_owner[panel][slot] = -1;
    }
}

static int pad_mapping_touch_release(pad_mapping_runtime_t *runtime, int bit) {
    int panel = runtime->touch_panel[bit];
    int slot = runtime->touch_slot[bit];
    int final = 1;
    for (int i = 0; i < 11; i++) {
        if (i != bit && runtime->touch_active[i] && runtime->touch_panel[i] == panel) {
            final = 0;
            break;
        }
    }

    struct input_event events[4];
    int count = 0;
    int result = final ? keymap_touch_up(slot, events, 4, &count)
                       : keymap_touch_up_partial(slot, events, 4, &count);
    if (result == 0) result = touch_emit(&runtime->touch[panel], events, count);
    runtime->slot_owner[panel][slot] = -1;
    runtime->touch_active[bit] = 0;
    return result;
}

static void pad_mapping_close_keyboard(pad_mapping_runtime_t *runtime);

static void pad_mapping_reset_keyboard(pad_mapping_runtime_t *runtime) {
    for (int i = 0; i < 11; i++) runtime->key_active[i] = 0;
    pad_mapping_close_keyboard(runtime);
}

static void pad_mapping_reset_touch(pad_mapping_runtime_t *runtime, int panel) {
    touch_close(&runtime->touch[panel]);
    for (int slot = 0; slot < 10; slot++) runtime->slot_owner[panel][slot] = -1;
    for (int i = 0; i < 11; i++) {
        if (runtime->touch_active[i] && runtime->touch_panel[i] == panel) {
            runtime->touch_active[i] = 0;
        }
    }
}

static int pad_mapping_release_all(pad_mapping_runtime_t *runtime) {
    int failed = 0;
    for (int i = 0; i < 11; i++) {
        if (runtime->touch_active[i]) {
            int panel = runtime->touch_panel[i];
            if (pad_mapping_touch_release(runtime, i) != 0) {
                pad_mapping_reset_touch(runtime, panel);
                failed = 1;
            }
        }
        if (runtime->key_active[i]) {
            unsigned short code = runtime->key_code[i];
            runtime->key_active[i] = 0;
            if (runtime->key_refs[code] > 0) runtime->key_refs[code]--;
            if (runtime->key_refs[code] == 0 &&
                (runtime->keyboard_fd < 0 ||
                 pad_keyboard_emit(runtime->keyboard_fd, code, 0) != 0)) {
                pad_mapping_reset_keyboard(runtime);
                failed = 1;
            }
        }
    }
    return failed ? -1 : 0;
}

static void pad_mapping_close_keyboard(pad_mapping_runtime_t *runtime) {
    if (runtime->keyboard_fd >= 0) pad_keyboard_close(runtime->keyboard_fd);
    runtime->keyboard_fd = -1;
    runtime->keyboard_warned = 0;
    runtime->keyboard_key_count = 0;
    memset(runtime->key_refs, 0, sizeof runtime->key_refs);
}

/* The keys the table maps onto, in button order and with repeats. */
static int pad_mapping_key_set(const keymap_table_t *table, unsigned short codes[11]) {
    int count = 0;
    for (int i = 0; i < 11; i++) {
        if (table->entry[i].kind == KEYMAP_KEY) codes[count++] = (unsigned short)table->entry[i].code;
    }
    return count;
}

static int key_list_has(const unsigned short *codes, int count, unsigned short code) {
    for (int i = 0; i < count; i++) {
        if (codes[i] == code) return 1;
    }
    return 0;
}

/* Whether two key sets name the same keys, whatever their order or how often
 * each one is named. */
static int pad_mapping_same_keys(const unsigned short *a, int a_count,
                                 const unsigned short *b, int b_count) {
    for (int i = 0; i < a_count; i++) {
        if (!key_list_has(b, b_count, a[i])) return 0;
    }
    for (int i = 0; i < b_count; i++) {
        if (!key_list_has(a, a_count, b[i])) return 0;
    }
    return 1;
}

/* Opens the keyboard with the keys the table maps onto. A failure is logged
 * once and leaves it closed: the next mapped key tries again, so it costs
 * that press and nothing else. */
static int pad_mapping_open_keyboard(pad_mapping_runtime_t *runtime, const keymap_table_t *table) {
    unsigned short codes[11];
    int count = pad_mapping_key_set(table, codes);
    runtime->keyboard_fd = pad_keyboard_open(PAD_UINPUT_PATH, codes, count);
    if (runtime->keyboard_fd < 0) {
        if (!runtime->keyboard_warned) {
            logmsg("could not create the mapped keyboard, retrying on a mapped key");
            runtime->keyboard_warned = 1;
        }
        return -1;
    }
    runtime->keyboard_warned = 0;
    memcpy(runtime->keyboard_keys, codes, (size_t)count * sizeof codes[0]);
    runtime->keyboard_key_count = count;
    return 0;
}

/* Opens one panel's touchscreen. A failure is handled as the keyboard's is. */
static int pad_mapping_open_touch(pad_mapping_runtime_t *runtime, int panel) {
    if (touch_open(&runtime->touch[panel], panel, PAD_UINPUT_PATH) != 0) {
        if (!runtime->touch_warned[panel]) {
            logmsg("could not create the touch device for panel %d, retrying on a mapped button", panel);
            runtime->touch_warned[panel] = 1;
        }
        return -1;
    }
    runtime->touch_warned[panel] = 0;
    return 0;
}

/* Brings the virtual devices in line with the table: the keyboard exists
 * while some button is mapped to a key, and a panel's touchscreen while some
 * button is mapped to a point on it. Each is made before the press that needs
 * it rather than by it. Measured on this device, a press spent creating its
 * own device is not delivered, so that press was lost every time: the first
 * after a mapping was accepted, the first after any gamepad setting changed,
 * and the first after every start with a mapping saved.
 *
 * Called by the pad thread at start and after every neutralisation, so
 * nothing is held when it runs. A keyboard is kept across a change that
 * leaves its key set as it was and rebuilt only when the set changes. */
static void pad_mapping_sync(pad_mapping_runtime_t *mapping, const keymap_table_t *table) {
    unsigned short codes[11];
    int count = pad_mapping_key_set(table, codes);

    if (count == 0) {
        pad_mapping_close_keyboard(mapping);
    } else if (mapping->keyboard_fd < 0) {
        pad_mapping_open_keyboard(mapping, table);
    } else if (!pad_mapping_same_keys(codes, count, mapping->keyboard_keys,
                                      mapping->keyboard_key_count)) {
        pad_mapping_close_keyboard(mapping);
        pad_mapping_open_keyboard(mapping, table);
    }

    for (int panel = 0; panel < 2; panel++) {
        int wanted = 0;
        for (int i = 0; i < 11; i++) {
            if (table->entry[i].kind == KEYMAP_TOUCH && table->entry[i].panel == panel) wanted = 1;
        }
        if (!wanted) {
            if (mapping->touch[panel].fd >= 0) pad_mapping_reset_touch(mapping, panel);
            mapping->touch_warned[panel] = 0;
        } else if (mapping->touch[panel].fd < 0) {
            pad_mapping_open_touch(mapping, panel);
        }
    }
}

static int pad_mapping_close(pad_mapping_runtime_t *runtime) {
    int failed = pad_mapping_release_all(runtime) != 0;
    for (int panel = 0; panel < 2; panel++) {
        touch_close(&runtime->touch[panel]);
        runtime->touch_warned[panel] = 0;
    }
    pad_mapping_close_keyboard(runtime);
    return failed ? -1 : 0;
}

static int pad_mapping_key(pad_mapping_runtime_t *runtime, const keymap_table_t *table,
                           int bit, int value) {
    if (value == 0 && !runtime->key_active[bit]) return 0;
    if (value != 0 && runtime->key_active[bit] && value != 2) return 0;

    /* Still made here when it could not be made earlier: this press is the
     * retry, and it costs nothing but itself. */
    if (runtime->keyboard_fd < 0 && pad_mapping_open_keyboard(runtime, table) != 0) return 0;

    if (value == 2 && !runtime->key_active[bit]) return 0;
    unsigned short code = value == 0 || value == 2 ? runtime->key_code[bit]
                                                   : (unsigned short)table->entry[bit].code;
    if (value == 2) {
        if (pad_keyboard_emit(runtime->keyboard_fd, code, value) != 0) {
            logmsg("mapped keyboard write failed, recreating it on a later mapped key");
            pad_mapping_reset_keyboard(runtime);
        }
        return 0;
    }

    if (value == 0) {
        runtime->key_active[bit] = 0;
        if (runtime->key_refs[code] > 0) runtime->key_refs[code]--;
        if (runtime->key_refs[code] > 0) return 0;
    } else if (runtime->key_refs[code] > 0) {
        runtime->key_refs[code]++;
        runtime->key_active[bit] = 1;
        runtime->key_code[bit] = code;
        return 0;
    }

    if (pad_keyboard_emit(runtime->keyboard_fd, code, value) != 0) {
        logmsg("mapped keyboard write failed, recreating it on a later mapped key");
        pad_mapping_reset_keyboard(runtime);
        return 0;
    }
    if (value != 0) {
        runtime->key_refs[code]++;
        runtime->key_active[bit] = 1;
    }
    runtime->key_code[bit] = code;
    return 0;
}

static int pad_mapping_touch(pad_mapping_runtime_t *runtime, const keymap_action_t *action,
                             int bit, int value) {
    if (value == 2) return 0;
    if (value != 0 && runtime->touch_active[bit]) return 0;

    if (value == 0) {
        if (!runtime->touch_active[bit]) return 0;
        int panel = runtime->touch_panel[bit];
        if (pad_mapping_touch_release(runtime, bit) != 0) {
            logmsg("touch device write failed on panel %d, recreating it on a later mapped button",
                   panel);
            pad_mapping_reset_touch(runtime, panel);
        }
        return 0;
    }

    int panel = action->panel;
    /* Made here when it could not be made earlier, as the keyboard is. */
    if (runtime->touch[panel].fd < 0 && pad_mapping_open_touch(runtime, panel) != 0) return 0;

    int slot = -1;
    for (int i = 0; i < 10; i++) {
        if (runtime->slot_owner[panel][i] < 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return 0;

    struct input_event events[7];
    int count = 0;
    if (keymap_touch_down(action, slot, events, 7, &count) != 0 ||
        touch_emit(&runtime->touch[panel], events, count) != 0) {
        logmsg("touch device write failed on panel %d, recreating it on a later mapped button",
               panel);
        pad_mapping_reset_touch(runtime, panel);
        return 0;
    }
    runtime->slot_owner[panel][slot] = bit;
    runtime->touch_active[bit] = 1;
    runtime->touch_panel[bit] = panel;
    runtime->touch_slot[bit] = slot;
    return 0;
}

/* Drives everything to rest after a setting or a mapping change: what the
 * mapping holds is released, the virtual pad takes a frame with every button
 * up and every axis at rest, and the virtual devices are brought in line
 * with the table as it now stands. Nothing is held when it returns. */
static int pad_neutralise(pad_dev_t *dev, pad_runtime_t *rt, pad_mapping_runtime_t *mapping,
                          const pad_settings_t *st, const keymap_table_t *keymap) {
    if (pad_mapping_release_all(mapping) != 0) {
        logmsg("could not release every mapped input cleanly");
    }
    struct input_event neutral[PAD_NEUTRAL_FRAME_EVENTS];
    int neutral_count = pad_policy_neutral_frame(neutral, PAD_NEUTRAL_FRAME_EVENTS);
    if (neutral_count < 0 || pad_emit(dev, neutral, neutral_count) != 0) return -1;
    pad_mapping_sync(mapping, keymap);
    int warned = rt->mouse_warned;
    memset(rt, 0, sizeof *rt);
    rt->mouse_warned = warned;
    if (st->mouse_mode) pad_mouse_release(&rt->mouse_warned);
    return 0;
}

static int pad_process_events(pad_dev_t *dev, const struct input_event *input, int count,
                              pad_runtime_t *rt, pad_mapping_runtime_t *mapping) {
    pad_settings_t st;
    keymap_table_t keymap;
    int pending;
    /* One reading for all three. A change that set the flag is in this
     * table, and the virtual devices are brought in line with the same table
     * the events below are mapped with. */
    pthread_mutex_lock(&g_pad_mu);
    st = g_pad_settings;
    keymap = g_keymap;
    pending = g_pad_neutral_pending;
    g_pad_neutral_pending = 0;
    pthread_mutex_unlock(&g_pad_mu);

    if (pending && pad_neutralise(dev, rt, mapping, &st, &keymap) != 0) return -1;

    if (!st.mouse_mode) {
        pad_close_mouse();
        rt->mouse_warned = 0;
    }

    pad_out_t pad, mouse;
    pad.count = 0;
    mouse.count = 0;
    long now = pad_now_ms();

    for (int i = 0; i < count; i++) {
        if (input[i].type == EV_SYN) continue;

        if (input[i].type == EV_KEY) {
            int bit = pad_button_bit(input[i].code);
            pad_action_t action;
            if (pad_policy_button_action(&st, input[i].code, &action) != 0) return -1;
            if (action.code == 0) {
                /* Suppressed. If rapid fire still had it down, lift it. */
                if (bit >= 0 && rt->rapid[bit].active) {
                    pad_out_action(&pad, &mouse, &rt->rapid[bit].action, 0);
                    rt->rapid[bit].active = 0;
                }
                continue;
            }

            if (bit >= 0) {
                const keymap_action_t *mapping_action = &keymap.entry[bit];
                /* A button with no mapping is itself, whatever other buttons
                 * are mapped to. */
                if (mapping_action->kind == KEYMAP_KEY) {
                    if (pad_mapping_key(mapping, &keymap, bit, input[i].value) != 0) return -1;
                    continue;
                }
                if (mapping_action->kind == KEYMAP_TOUCH) {
                    if (pad_mapping_touch(mapping, mapping_action, bit, input[i].value) != 0) return -1;
                    continue;
                }
                if (mapping_action->kind == KEYMAP_BUTTON) {
                    action = (pad_action_t){
                        .code = (unsigned short)mapping_action->code,
                        .press = 1,
                        .release = 0,
                        .device = PAD_DEVICE_PAD,
                    };
                }
            }

            if (bit >= 0 && pad_policy_rapid_enabled(&st, input[i].code)) {
                if (input[i].value == 2) continue;
                rt->rapid[bit].physical_code = input[i].code;
                rt->rapid[bit].action = action;
                rt->rapid[bit].active = input[i].value != 0;
                if (input[i].value != 0) {
                    /* The press goes out below, at once. The frames that tap
                     * it begin half a tap from now. */
                    rt->rapid[bit].down = 1;
                    pad_rapid_schedule_t *schedule = &rt->rapid[bit].schedule;
                    if (pad_policy_rapid_start(schedule, st.rapid_fire_hz, now) != 0) {
                        rt->rapid[bit].active = 0;
                    }
                }
            } else if (bit >= 0 && input[i].value == 0) {
                rt->rapid[bit].active = 0;
            }

            pad_out_action(&pad, &mouse, &action, input[i].value != 0);
            continue;
        }

        if (input[i].type == EV_ABS) {
            int value = 0, drop = 0;
            if (pad_policy_axis(&st, input[i].code, input[i].value, &value, &drop) != 0) return -1;
            if (drop) continue;

            /* A trigger traded for its bumper is a button now. It is never
             * forwarded as an axis, and it is swallowed while locked. */
            pad_action_t trigger;
            int traded = pad_policy_trigger_action(&st, input[i].code, &trigger);
            if (traded != 0) {
                int index = input[i].code == ABS_Z ? 0 : 1;
                int pressed = value >= PAD_TRIGGER_PRESSED;
                if (pressed != rt->trigger_pressed[index]) {
                    rt->trigger_pressed[index] = pressed;
                    if (trigger.code != 0) pad_out_add(&pad, EV_KEY, trigger.code, pressed);
                }
                continue;
            }

            if (st.mouse_mode && (input[i].code == ABS_X || input[i].code == ABS_Y)) {
                /* The stick is sampled by the pointer tick, not forwarded. */
                if (input[i].code == ABS_X) {
                    rt->pointer_x = value;
                } else {
                    rt->pointer_y = value;
                }
                int moving = pad_policy_pointer_active(&st, rt->pointer_x, rt->pointer_y);
                if (moving && !rt->pointer_moving) rt->pointer_next_ms = now;
                if (!moving) {
                    rt->pointer_accum[0] = 0;
                    rt->pointer_accum[1] = 0;
                }
                rt->pointer_moving = moving;
                continue;
            }

            if (st.mouse_mode && (input[i].code == ABS_HAT0X || input[i].code == ABS_HAT0Y)) {
                /* The D-pad scrolls: one notch per direction, nothing on release. */
                unsigned short rel = 0;
                int amount = 0;
                int wheeled = pad_policy_wheel(input[i].code, value, &rel, &amount);
                if (wheeled < 0) return -1;
                if (wheeled > 0) pad_out_add(&mouse, EV_REL, rel, amount);
                continue;
            }

            pad_out_add(&pad, EV_ABS, input[i].code, value);
            continue;
        }

        pad_out_add(&pad, input[i].type, input[i].code, input[i].value);
    }

    return pad_flush(dev, &pad, &mouse, &rt->mouse_warned);
}

static int pad_rapid_tick(pad_dev_t *dev, pad_runtime_t *rt) {
    pad_settings_t st;
    pad_snapshot(&st);
    long now = pad_now_ms();
    pad_out_t pad, mouse;
    pad.count = 0;
    mouse.count = 0;

    for (int i = 0; i < 11; i++) {
        if (!rt->rapid[i].active) continue;
        if ((st.locked_mask & (1u << i)) != 0 ||
            !pad_policy_rapid_enabled(&st, rt->rapid[i].physical_code)) {
            pad_out_action(&pad, &mouse, &rt->rapid[i].action, 0);
            rt->rapid[i].active = 0;
            continue;
        }
        if (rt->rapid[i].schedule.next_ms > now) continue;

        /* One frame per tick: lift on one, press on the next. Both in one
         * report is delivered as both events, but a reader that looks at
         * the button once a frame never finds it up. */
        rt->rapid[i].down = !rt->rapid[i].down;
        pad_out_action(&pad, &mouse, &rt->rapid[i].action, rt->rapid[i].down);
        if (pad_policy_rapid_advance(&rt->rapid[i].schedule, st.rapid_fire_hz, now) != 0) {
            rt->rapid[i].active = 0;
        }
    }

    if (pad.count == 0 && mouse.count == 0) return 0;
    return pad_flush(dev, &pad, &mouse, &rt->mouse_warned);
}

/* Moves the pointer while the left stick is held off centre. The stick is a
 * speed control: a deflection of so much moves the pointer so far per tick,
 * whether the stick itself is still changing or not. */
static int pad_pointer_tick(pad_runtime_t *rt) {
    if (!rt->pointer_moving) return 0;
    long now = pad_now_ms();
    if (rt->pointer_next_ms > now) return 0;

    pad_settings_t st;
    pad_snapshot(&st);
    if (!st.mouse_mode) {
        rt->pointer_moving = 0;
        return 0;
    }

    int dx = 0, dy = 0;
    if (pad_policy_pointer(&st, rt->pointer_x, rt->pointer_y, rt->pointer_accum, &dx, &dy) != 0) {
        return 0;
    }
    rt->pointer_next_ms += PAD_POINTER_TICK_MS;
    if (rt->pointer_next_ms <= now) rt->pointer_next_ms = now + PAD_POINTER_TICK_MS;
    if (dx == 0 && dy == 0) return 0;

    struct input_event frame[3];
    memset(frame, 0, sizeof frame);
    frame[0].type = EV_REL;
    frame[0].code = REL_X;
    frame[0].value = dx;
    frame[1].type = EV_REL;
    frame[1].code = REL_Y;
    frame[1].value = dy;
    pad_mouse_frame(frame, 2, &rt->mouse_warned, 1);
    return 0;
}

static int pad_poll_timeout(const pad_runtime_t *rt, long now) {
    long next = -1;
    for (int i = 0; i < 11; i++) {
        if (rt->rapid[i].active && (next < 0 || rt->rapid[i].schedule.next_ms < next)) {
            next = rt->rapid[i].schedule.next_ms;
        }
    }
    if (rt->pointer_moving && (next < 0 || rt->pointer_next_ms < next)) {
        next = rt->pointer_next_ms;
    }
    if (next < 0) return -1;
    if (next <= now) return 0;
    long wait = next - now;
    return wait > INT_MAX ? INT_MAX : (int)wait;
}

static void *pad_loop(void *arg) {
    (void)arg;
    int absence_logged = 0;

    for (;;) {
        pad_dev_t dev;
        if (pad_open(&dev, PAD_INPUT_ROOT, PAD_UINPUT_PATH) != 0) {
            pad_present(0);
            if (!absence_logged) {
                logmsg("no gamepad controller under %s, retrying every five seconds", PAD_INPUT_ROOT);
                absence_logged = 1;
            }
            sleep(PAD_RETRY_SECONDS);
            continue;
        }

        pad_present(1);
        if (absence_logged) {
            logmsg("gamepad controller found at %s", dev.physical_path);
        } else {
            logmsg("gamepad controller ready at %s", dev.physical_path);
        }
        absence_logged = 0;

        pad_runtime_t rt;
        memset(&rt, 0, sizeof rt);
        pad_mapping_runtime_t mapping;
        pad_mapping_init(&mapping);
        pad_settings_t st;
        pad_snapshot(&st);
        /* Saved as on at start, or still on after a controller came back:
         * have the pointer ready before the first movement. */
        if (st.mouse_mode) pad_mouse_frame(NULL, 0, &rt.mouse_warned, 1);
        /* And whatever a saved mapping needs, ready before the first press. */
        keymap_table_t keymap;
        keymap_snapshot(&keymap);
        pad_mapping_sync(&mapping, &keymap);

        for (;;) {
            if (pad_process_events(&dev, NULL, 0, &rt, &mapping) != 0) break;
            if (pad_rapid_tick(&dev, &rt) != 0) break;
            pad_pointer_tick(&rt);

            struct pollfd pfd[2];
            pfd[0].fd = dev.physical_fd;
            pfd[0].events = POLLIN;
            pfd[0].revents = 0;
            pfd[1].fd = g_pad_wake_fds[0];
            pfd[1].events = POLLIN;
            pfd[1].revents = 0;
            int ready = poll(pfd, 2, pad_poll_timeout(&rt, pad_now_ms()));
            if (ready < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (ready == 0) continue;

            if (pfd[1].revents & POLLIN) {
                unsigned char wake_bytes[64];
                while (read(g_pad_wake_fds[0], wake_bytes, sizeof wake_bytes) > 0) {}
            }
            if (pfd[0].revents & (POLLERR | POLLHUP | POLLNVAL)) break;
            if (!(pfd[0].revents & POLLIN)) continue;

            struct input_event input[PAD_READ_BATCH];
            int count = pad_read(&dev, input, PAD_READ_BATCH);
            if (count <= 0) break;
            if (pad_process_events(&dev, input, count, &rt, &mapping) != 0) break;
        }

        if (pad_mapping_close(&mapping) != 0) logmsg("could not release every mapped input cleanly");
        pad_close_mouse();
        pad_close(&dev);
        pad_present(0);
        absence_logged = 1;
        logmsg("gamepad controller lost, power-cycling the MCU");
        if (pad_mcu_power_cycle(PAD_MCU_ROOT) != 0) logmsg("gamepad MCU power cycle failed");
        sleep(PAD_RETRY_SECONDS);
    }
    return NULL;
}

/* 32 random bytes as 64 hex characters. Returns 0 on success, -1 if no
 * entropy could be had.
 *
 * Fails closed. A token derived from a clock and a pid is guessable, and this
 * token is the only thing standing between any local app and the fan. */
static int make_token(char *out, size_t n) {
    unsigned char raw[32];

    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        logmsg("could not open /dev/urandom (%s), refusing to serve the control channel",
               strerror(errno));
        return -1;
    }

    size_t got = 0;
    while (got < sizeof raw) {
        ssize_t r = read(fd, raw + got, sizeof raw - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) break;
        got += (size_t)r;
    }
    close(fd);

    if (got != sizeof raw) {
        logmsg("could not read entropy (%s), refusing to serve the control channel",
               strerror(errno));
        return -1;
    }

    for (size_t i = 0; i < sizeof raw && (2 * i + 2) < n; i++) {
        snprintf(out + 2 * i, 3, "%02x", raw[i]);
    }
    return 0;
}

/* Writes the conf as `name` inside `dir`.
 *
 * Root is writing into a directory the app controls, so nothing here may
 * resolve a path the app could have replaced. The directory is opened once
 * with O_NOFOLLOW and every operation goes through that descriptor; the
 * temporary file is created O_EXCL so a planted symlink is never reused; and
 * ownership and mode are set on the descriptor rather than on a path, so root
 * can never be tricked into chowning something else.
 *
 * Written to a temporary file and renamed so the app never reads a
 * half-written file while it polls once a second. */
static int write_conf_file(const char *dir, const char *name, uid_t uid, gid_t gid) {
    int dirfd = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dirfd < 0) {
        logmsg("could not open %s: %s", dir, strerror(errno));
        return -1;
    }

    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.tmp", name);

    /* Removes a planted symlink, not whatever it points at. */
    unlinkat(dirfd, tmp, 0);

    int fd = openat(dirfd, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        logmsg("could not create %s/%s: %s", dir, tmp, strerror(errno));
        close(dirfd);
        return -1;
    }

    int ok = dprintf(fd, "port=%d\ntoken=%s\n", g_port, g_token) > 0;

    if (fchown(fd, uid, gid) != 0) {
        logmsg("could not chown %s/%s: %s", dir, name, strerror(errno));
        ok = 0;
    }
    /* Readable only by the owner. The token is what stops another app from
     * connecting to the loopback socket and driving the fan, so it must never
     * be world-readable. */
    if (fchmod(fd, 0600) != 0) {
        logmsg("could not chmod %s/%s: %s", dir, name, strerror(errno));
        ok = 0;
    }
    close(fd);

    if (!ok || renameat(dirfd, tmp, dirfd, name) != 0) {
        logmsg("could not put %s/%s in place: %s", dir, name, strerror(errno));
        unlinkat(dirfd, tmp, 0);
        close(dirfd);
        return -1;
    }

    close(dirfd);
    return 0;
}

/* The app reads this to find the port and prove it is talking to us. Root
 * writes it into the app's own files directory and hands it over, so no other
 * app on the device can read it. */
static void write_app_conf(void) {
    /* A root-only copy, so the module can be exercised with nc and diagnosed
     * before the app is installed. */
    write_conf_file(STATE_DIR, "helper.conf", 0, 0);

    struct stat dir_st;
    if (stat(APP_DIR, &dir_st) != 0) return; /* the app is not installed yet */
    if (!S_ISDIR(dir_st.st_mode)) return;

    /* O_NOFOLLOW inside write_conf_file refuses this if the app replaced its
     * files directory with a symlink. */
    write_conf_file(APP_DIR "/files", "helper.conf", dir_st.st_uid, dir_st.st_gid);
}

/* Written to a temporary file and renamed, so the guard never reads a
 * half-written counter and mistakes it for a stall. */
static void write_heartbeat(unsigned long beat) {
    char tmp[640];
    snprintf(tmp, sizeof tmp, "%s.tmp", HEARTBEAT_PATH);

    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "%lu\n", beat);
    fclose(f);
    rename(tmp, HEARTBEAT_PATH);
}

/* Reads one newline-terminated line, giving up once deadline_ms has elapsed
 * in total rather than per read. Returns the length, 0 if the peer closed
 * cleanly, -1 on error or timeout.
 *
 * Reads in chunks rather than a byte at a time: byte-at-a-time turns every
 * byte into a syscall, which is what makes a slow-loris cheap for an
 * attacker. */
static ssize_t read_line(int fd, char *buf, size_t n, int deadline_ms) {
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);

    size_t used = 0;

    while (used + 1 < n) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        long elapsed = (now.tv_sec - start.tv_sec) * 1000 +
                       (now.tv_nsec - start.tv_nsec) / 1000000;
        if (elapsed >= deadline_ms) return -1;

        /* Shrink the socket timeout to whatever is left of the budget, so the
         * blocking recv cannot outlive the deadline. */
        int remaining = (int)(deadline_ms - elapsed);
        struct timeval tv = {remaining / 1000, (remaining % 1000) * 1000};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

        char chunk[256];
        ssize_t r = recv(fd, chunk, sizeof chunk, 0);
        if (r == 0) break;
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }

        for (ssize_t i = 0; i < r; i++) {
            char c = chunk[i];
            if (c == '\n') {
                buf[used] = '\0';
                return (ssize_t)used;
            }
            if (c == '\r') continue;
            if (used + 1 < n) buf[used++] = c;
        }
    }

    buf[used] = '\0';
    return (ssize_t)used;
}

/* Applies a candidate configuration only if it can be persisted, so a failed
 * save never leaves a change live that the client was told did not happen. */
static int commit_config(const fan_config_t *candidate) {
    if (config_save(CONF_PATH, candidate) != 0) return -1;

    pthread_mutex_lock(&g_mu);
    g_cfg = *candidate;
    pthread_mutex_unlock(&g_mu);
    return 0;
}

/* Returns 1 when the token was wrong, so the caller can back off. */
static int handle_request(const char *line, char *reply, size_t n) {
    proto_req_t req;
    if (proto_parse(line, &req) != 0) {
        snprintf(reply, n, "ERR malformed request");
        return 0;
    }
    if (!proto_token_ok(&req, g_token)) {
        snprintf(reply, n, "ERR bad token");
        return 1;
    }

    if (strcmp(req.cmd, "status") == 0) {
        proto_status_t st;
        pthread_mutex_lock(&g_mu);
        st = g_status;
        pthread_mutex_unlock(&g_mu);

        char payload[PROTO_MAX_LINE];
        if (proto_format_status(payload, sizeof payload, &st) < 0) {
            snprintf(reply, n, "ERR status too long");
            return 0;
        }
        snprintf(reply, n, "OK %s", payload);
        return 0;
    }

    if (strcmp(req.cmd, "set-mode") == 0) {
        fan_mode_t m;
        if (fan_policy_parse_mode(req.arg, &m) != 0) {
            snprintf(reply, n, "ERR unknown mode");
            return 0;
        }

        fan_config_t candidate;
        pthread_mutex_lock(&g_mu);
        candidate = g_cfg;
        pthread_mutex_unlock(&g_mu);
        candidate.mode = m;

        if (commit_config(&candidate) != 0) {
            snprintf(reply, n, "ERR could not save config");
            return 0;
        }
        snprintf(reply, n, "OK");
        return 0;
    }

    if (strcmp(req.cmd, "set-manual") == 0) {
        char *end = NULL;
        long v = strtol(req.arg, &end, 10);
        if (end == req.arg || *end != '\0' || v < 0 || v > FAN_DUTY_MAX) {
            snprintf(reply, n, "ERR duty must be 0 to %d", FAN_DUTY_MAX);
            return 0;
        }

        /* Setting a duty implies manual mode; otherwise the slider would
         * appear to work while the mode silently overrode it. */
        fan_config_t candidate;
        pthread_mutex_lock(&g_mu);
        candidate = g_cfg;
        pthread_mutex_unlock(&g_mu);
        candidate.mode = FAN_MODE_MANUAL;
        candidate.manual_duty = (int)v;

        if (commit_config(&candidate) != 0) {
            snprintf(reply, n, "ERR could not save config");
            return 0;
        }
        snprintf(reply, n, "OK");
        return 0;
    }

    if (strcmp(req.cmd, "perf") == 0) {
        proto_perf_t perf;
        perf_snapshot(&perf);

        char payload[PROTO_MAX_LINE];
        if (proto_format_perf(payload, sizeof payload, &perf) < 0) {
            snprintf(reply, n, "ERR perf too long");
            return 0;
        }
        snprintf(reply, n, "OK perf %s", payload);
        return 0;
    }

    if (strcmp(req.cmd, "set-perf-mode") == 0) {
        perf_mode_t mode;
        if (perf_policy_lookup(req.arg, &mode) != 0) {
            snprintf(reply, n, "ERR unknown performance mode");
            return 0;
        }

        int mode_index = -1;
        for (int i = 0; i < perf_policy_mode_count(); i++) {
            perf_mode_t candidate;
            if (perf_policy_mode_at(i, &candidate) == 0 &&
                strcmp(candidate.name, mode.name) == 0) {
                mode_index = i;
                break;
            }
        }

        long policy_khz[PERF_MAX_POLICIES];
        long gpu_hz = 0;
        char error[256];
        int power_save_status = -1;

        pthread_mutex_lock(&g_perf_mu);

        if (perf_apply_mode(&mode, policy_khz, &gpu_hz, &power_save_status,
                            error, sizeof error) != 0) {
            snprintf(reply, n, "ERR %s", error);
        } else {
            perf_record_result(mode_index, mode.power_save, power_save_status);
            if (perf_publish(policy_khz, gpu_hz) != 0) {
                snprintf(reply, n, "ERR performance mode applied but could not save restore target");
            } else if (perf_config_save(PERF_CONF_PATH, mode_index) != 0) {
                snprintf(reply, n, "ERR performance mode applied but could not save config");
            } else {
                snprintf(reply, n, "OK");
            }
        }

        pthread_mutex_unlock(&g_perf_mu);
        return 0;
    }

    if (strcmp(req.cmd, "power") == 0) {
        proto_power_t pw;
        power_snapshot(&pw);

        char payload[PROTO_MAX_LINE];
        if (proto_format_power(payload, sizeof payload, &pw) < 0) {
            snprintf(reply, n, "ERR power too long");
            return 0;
        }
        snprintf(reply, n, "OK %s", payload);
        return 0;
    }

    if (strcmp(req.cmd, "set-bypass") == 0) {
        int want = 0;
        if (power_policy_parse_bypass(req.arg, &want) != 0) {
            snprintf(reply, n, "ERR bypass must be 0 or 1");
            return 0;
        }

        /* Read the charger state here, immediately before the write, rather
         * than trusting what the 1 Hz loop last saw. Bypass with no charger
         * leaves the device with no power path, so a stale answer is not good
         * enough, and an unreadable one fails closed. */
        int charger_now = 0;
        if (power_charger_online(SUPPLY_ROOT, &charger_now) != 0) {
            snprintf(reply, n, "ERR charger state unknown, refusing bypass");
            return 0;
        }

        if (want == 1 && !power_policy_bypass_allowed(charger_now)) {
            snprintf(reply, n, "ERR no charger online, refusing bypass");
            return 0;
        }

        if (power_write_bypass(&g_power, want) != 0) {
            snprintf(reply, n, "ERR could not write bypass_mode");
            return 0;
        }

        /* The driver may clamp or reject, so report what it actually did. */
        int got = 0;
        if (power_read_bypass(&g_power, &got) != 0) {
            snprintf(reply, n, "ERR could not read bypass_mode back");
            return 0;
        }
        if (got != want) {
            snprintf(reply, n, "ERR bypass_mode is %d, wanted %d", got, want);
            return 0;
        }

        power_want_t persist;
        if (power_read_capacity(&g_power, &persist.max_capacity) != 0) {
            persist.max_capacity = POWER_CAPACITY_MAX;
        }
        persist.bypass = want;
        if (power_config_save(POWER_CONF_PATH, &persist) != 0) {
            snprintf(reply, n, "ERR bypass set but could not be saved");
            return 0;
        }

        snprintf(reply, n, "OK");
        return 0;
    }

    if (strcmp(req.cmd, "set-charge-limit") == 0) {
        int want = 0;
        if (power_policy_parse_capacity(req.arg, &want) != 0) {
            snprintf(reply, n, "ERR charge limit must be %d to %d", POWER_CAPACITY_MIN,
                     POWER_CAPACITY_MAX);
            return 0;
        }

        if (power_write_capacity(&g_power, want) != 0) {
            snprintf(reply, n, "ERR could not write max_capacity");
            return 0;
        }

        int got = 0;
        if (power_read_capacity(&g_power, &got) != 0) {
            snprintf(reply, n, "ERR could not read max_capacity back");
            return 0;
        }
        if (got != want) {
            snprintf(reply, n, "ERR max_capacity is %d, wanted %d", got, want);
            return 0;
        }

        power_want_t persist;
        if (power_read_bypass(&g_power, &persist.bypass) != 0) persist.bypass = 0;
        persist.max_capacity = want;
        if (power_config_save(POWER_CONF_PATH, &persist) != 0) {
            snprintf(reply, n, "ERR charge limit set but could not be saved");
            return 0;
        }

        snprintf(reply, n, "OK");
        return 0;
    }

    if (strcmp(req.cmd, "gamepad") == 0) {
        pad_settings_t st;
        int present;
        pthread_mutex_lock(&g_pad_mu);
        st = g_pad_settings;
        present = g_pad_present;
        pthread_mutex_unlock(&g_pad_mu);

        char payload[PROTO_MAX_LINE];
        if (proto_format_pad(payload, sizeof payload, &st, present) < 0) {
            snprintf(reply, n, "ERR gamepad status too long");
            return 0;
        }
        snprintf(reply, n, "OK gamepad %s", payload);
        return 0;
    }

    if (strcmp(req.cmd, "set-gamepad") == 0) {
        handle_pad_set(req.arg, req.arg2, reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "gamepad-reset") == 0) {
        handle_pad_reset(reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "keymap") == 0) {
        keymap_table_t table;
        pthread_mutex_lock(&g_pad_mu);
        table = g_keymap;
        pthread_mutex_unlock(&g_pad_mu);

        char payload[PROTO_MAX_LINE];
        if (proto_format_keymap(payload, sizeof payload, &table) < 0) {
            snprintf(reply, n, "ERR keymap status too long");
            return 0;
        }
        snprintf(reply, n, "OK keymap %s", payload);
        return 0;
    }

    if (strcmp(req.cmd, "set-keymap") == 0) {
        handle_keymap_set(req.arg, req.arg2, reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "keymap-reset") == 0) {
        handle_keymap_reset(reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "light") == 0) {
        handle_light_status(reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "set-light-power") == 0 ||
        strcmp(req.cmd, "set-light-brightness") == 0 ||
        strcmp(req.cmd, "set-light-color") == 0 ||
        strcmp(req.cmd, "set-light-effect") == 0) {
        handle_light_set(req.cmd, req.arg, reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "grant-overlay") == 0) {
        if (proto_valid_package(req.arg) != 0 ||
            overlay_policy_package_allowed(req.arg) != 0 ||
            overlay_grant(CMD_PATH, req.arg) != 0) {
            snprintf(reply, n, "ERR could not grant overlay");
        } else {
            snprintf(reply, n, "OK overlay granted");
        }
        return 0;
    }

    if (strcmp(req.cmd, "set-display-state") == 0) {
        int state = -1;
        int is_reset = 0;
        if (display_policy_parse(req.arg, &state, &is_reset) != 0) {
            snprintf(reply, n, "ERR invalid display state");
            return 0;
        }

        int result = is_reset ? display_reset_state(CMD_PATH)
                              : display_set_state(CMD_PATH, state);
        if (result != 0) {
            snprintf(reply, n, "ERR could not set the display state");
        } else {
            snprintf(reply, n, "OK");
        }
        return 0;
    }

    if (strcmp(req.cmd, "focus-display") == 0) {
        static pthread_mutex_t focus_mu = PTHREAD_MUTEX_INITIALIZER;
        static int focus_tx = 0;
        int display_id = -1;
        if (display_policy_parse_focus(req.arg, &display_id) != 0) {
            snprintf(reply, n, "ERR invalid display id");
            return 0;
        }

        pthread_mutex_lock(&focus_mu);
        int result = display_focus(SERVICE_PATH, ENV_PATH, APP_PROCESS_PATH,
                                   DISPLAY_FOCUS_JAR, display_id, &focus_tx);
        pthread_mutex_unlock(&focus_mu);
        if (result != 0) {
            snprintf(reply, n, "ERR could not focus display");
        } else {
            snprintf(reply, n, "OK focused %d", display_id);
        }
        return 0;
    }

    if (strcmp(req.cmd, "display-state") == 0) {
        int state = -1;
        char payload[PROTO_MAX_LINE];
        if (display_read_state(CMD_PATH, &state) != 0 ||
            proto_format_display_state(payload, sizeof payload, state) < 0) {
            snprintf(reply, n, "ERR could not read the display state");
        } else {
            snprintf(reply, n, "OK %s", payload);
        }
        return 0;
    }

    if (strcmp(req.cmd, "fusion-start") == 0) {
        fusion_start(req.arg, req.arg2, reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "fusion-touch") == 0) {
        fusion_touch(req.arg, reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "fusion-stop") == 0) {
        fusion_stop(reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "fusion-panels") == 0) {
        fusion_panels(req.arg, reply, n);
        return 0;
    }

    if (strcmp(req.cmd, "fusion-status") == 0) {
        fusion_status(reply, n);
        return 0;
    }

    snprintf(reply, n, "ERR unknown command");
    return 0;
}

/* True for the one request that starts a session. */
static int starts_fusion(const char *line) {
    proto_req_t req;
    if (proto_parse(line, &req) != 0) return 0;
    return strcmp(req.cmd, "fusion-start") == 0;
}

/* Waits for the client to close this connection. The socket keeps its
 * receive timeout, so a client that is merely quiet is not taken for one
 * that is gone: only end-of-file or an error ends this. Anything sent
 * after the one request is ignored. */
static void wait_for_close(int fd) {
    char scratch[256];
    for (;;) {
        ssize_t r = recv(fd, scratch, sizeof scratch, 0);
        if (r == 0) return;
        if (r < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            return;
        }
    }
}

static void *serve_connection(void *arg) {
    int fd = (int)(intptr_t)arg;

    /* A stuck client must never hold anything but its own thread. */
    struct timeval tv = {SOCKET_TIMEOUT_SEC, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    char line[PROTO_MAX_LINE + 2];
    if (read_line(fd, line, sizeof line, CONNECTION_DEADLINE_MS) > 0) {
        char reply[PROTO_MAX_LINE + 64];
        int bad = handle_request(line, reply, sizeof reply);

        /* Back off on repeated wrong tokens so the channel cannot be used to
         * grind at the secret. */
        pthread_mutex_lock(&g_conn_mu);
        if (bad) {
            g_bad_tokens++;
        } else {
            g_bad_tokens = 0;
        }
        int failures = g_bad_tokens;
        pthread_mutex_unlock(&g_conn_mu);

        if (failures > 3) sleep(failures > 10 ? 10 : failures);

        /* MSG_NOSIGNAL: a client that resets the connection must not be able
         * to kill this daemon, and with it the fan loop, with SIGPIPE. */
        size_t len = strlen(reply);
        reply[len] = '\n';
        send(fd, reply, len + 1, MSG_NOSIGNAL);

        /* A session belongs to the connection that started it. The app
         * holds this one open for as long as it wants the picture, so the
         * session ends when the app closes it or dies. Nothing more is
         * read from this connection: every other command arrives on its
         * own. */
        if (!bad && starts_fusion(line) && strncmp(reply, "OK", 2) == 0) {
            wait_for_close(fd);
            char ignored[PROTO_MAX_LINE + 64];
            fusion_stop(ignored, sizeof ignored);
        }
    }

    close(fd);

    pthread_mutex_lock(&g_conn_mu);
    g_connections--;
    pthread_mutex_unlock(&g_conn_mu);
    return NULL;
}

static void *serve(void *arg) {
    (void)arg;

    for (;;) {
        int fd = accept(g_listen_fd, NULL, NULL);
        if (fd < 0) {
            if (errno == EINTR) continue;
            logmsg("accept failed: %s", strerror(errno));
            sleep(1);
            continue;
        }

        /* One thread per connection, so a client that opens the socket and
         * never sends cannot jam the control channel for everyone else. */
        pthread_mutex_lock(&g_conn_mu);
        int too_many = g_connections >= MAX_CONNECTIONS;
        if (!too_many) g_connections++;
        pthread_mutex_unlock(&g_conn_mu);

        if (too_many) {
            close(fd);
            continue;
        }

        pthread_t th;
        if (pthread_create(&th, NULL, serve_connection, (void *)(intptr_t)fd) != 0) {
            logmsg("could not start a connection thread: %s", strerror(errno));
            close(fd);
            pthread_mutex_lock(&g_conn_mu);
            g_connections--;
            pthread_mutex_unlock(&g_conn_mu);
            continue;
        }
        pthread_detach(th);
    }
    return NULL;
}

static void loop(const thermal_set_t *set, const fan_dev_t *dev) {
    int current_duty = -1;
    int prev_perf_quiet = -1;
    fan_mode_t prev_fan_mode = FAN_MODE_AUTO;
    int stalled = 0;
    int warned_no_reading = 0;
    int write_failures = 0;
    int warned_write_failure = 0;
    int warned_charger_unknown = 0;
    int warned_bypass_off_failed = 0;
    unsigned long beat = 0;
    unsigned long n = 0;

    for (;;) {
        perf_retry_power_save();
        perf_maintain_tuning();

        /* Bypass routes power around the battery. If the charger goes away
         * while it is on, the device has no source, so turn it off rather
         * than wait for the user to notice. */
        int charger = 0;
        /* An unreadable charger state is treated as offline. Leaving the last
         * known value in place would keep bypass on through the one condition
         * that matters most. */
        int charger_known = power_charger_online(SUPPLY_ROOT, &charger) == 0;
        if (!charger_known) {
            charger = 0;
            if (!warned_charger_unknown) {
                logmsg("charger state unreadable, treating it as offline");
                warned_charger_unknown = 1;
            }
        } else {
            warned_charger_unknown = 0;
        }

        int bypass_now = 0;
        int bypass_known = power_read_bypass(&g_power, &bypass_now) == 0;

        if (power_policy_watch(charger_known, charger, bypass_known, bypass_now) ==
            POWER_WATCH_TURN_OFF) {
            /* This is the one write whose failure means the device has no
             * power path, so it is checked and read back rather than assumed.
             * The condition is re-evaluated every second, so a failure here
             * retries; the log line says which of the two happened. */
            int wrote = power_write_bypass(&g_power, 0) == 0;
            int after = 0;
            int confirmed = wrote && power_read_bypass(&g_power, &after) == 0 && after == 0;

            if (!confirmed) {
                if (!warned_bypass_off_failed) {
                    logmsg("could not turn bypass off, retrying");
                    warned_bypass_off_failed = 1;
                }
            } else {
                warned_bypass_off_failed = 0;
                logmsg("bypass turned off: no charger online");

                power_want_t persist;
                if (power_read_capacity(&g_power, &persist.max_capacity) != 0) {
                    persist.max_capacity = POWER_CAPACITY_MAX;
                }
                persist.bypass = 0;
                power_config_save(POWER_CONF_PATH, &persist);
            }
        }

        int hottest = 0;
        if (thermal_read_hottest(set, &hottest) != 0) {
            /* No sane reading this round. Hold the last duty rather than
             * dropping the fan to a guess, and do not advance the heartbeat:
             * the guard should take the fan rather than trust a stale duty. */
            if (!warned_no_reading) {
                logmsg("no sane thermal reading, holding duty");
                warned_no_reading = 1;
            }
            sleep(LOOP_SECONDS);
            continue;
        }
        warned_no_reading = 0;

        fan_config_t cfg;
        int perf_mode_idx = -1;
        pthread_mutex_lock(&g_mu);
        cfg = g_cfg;
        perf_mode_idx = g_perf_mode_index;
        pthread_mutex_unlock(&g_mu);

        perf_mode_t cur_perf_mode;
        int perf_quiet = (perf_policy_mode_at(perf_mode_idx, &cur_perf_mode) == 0 &&
                          cur_perf_mode.tuning == PERF_TUNING_QUIET);

        /* Drop hysteresis across fan/perf curve switches so switching into
         * Quiet mode turns the fans off immediately when below 58 C. */
        int hyst_duty = (prev_perf_quiet == perf_quiet && prev_fan_mode == cfg.mode)
                            ? current_duty
                            : -1;
        prev_perf_quiet = perf_quiet;
        prev_fan_mode = cfg.mode;

        int duty = fan_policy_duty_for_perf(&cfg, perf_quiet, hottest, hyst_duty);

        int rpm = -1;
        if (fan_read_rpm(dev, &rpm) != 0) rpm = -1;

        if (duty >= STALL_DUTY_THRESHOLD && rpm == 0) {
            stalled++;
            if (stalled >= STALL_FORCE_AFTER) duty = FAN_DUTY_MAX;
            if (stalled >= STALL_LOG_AFTER && (stalled % STALL_LOG_EVERY) == 0) {
                logmsg("FAN STALLED: duty %d, 0 rpm for %d seconds", duty, stalled);
            }
        } else {
            stalled = 0;
        }

        if (fan_write_duty(dev, duty) != 0) {
            write_failures++;
            if (!warned_write_failure) {
                logmsg("could not write duty %d to %s: %s", duty, dev->state_path,
                       strerror(errno));
                warned_write_failure = 1;
            }
            if (write_failures == WRITE_FAIL_HEARTBEAT_STOP) {
                logmsg("fan unwritable for %d seconds, releasing it to the guard",
                       WRITE_FAIL_HEARTBEAT_STOP);
            }
        } else {
            write_failures = 0;
            warned_write_failure = 0;
            current_duty = duty;
        }

        proto_status_t st;
        st.mode = cfg.mode;
        st.hottest_mc = hottest;
        st.duty = duty;
        st.rpm = rpm;
        /* -1 so the app sees what the temperature demands, not what
         * hysteresis happens to be holding. */
        st.floor = fan_policy_floor_for_perf(&cfg, perf_quiet, hottest, -1);
        st.manual_duty = cfg.manual_duty;

        pthread_mutex_lock(&g_mu);
        g_status = st;
        pthread_mutex_unlock(&g_mu);

        /* Only claim the fan while it can actually be driven. A daemon that
         * cannot write the node must let the guard have it. */
        if (write_failures < WRITE_FAIL_HEARTBEAT_STOP) {
            beat++;
            write_heartbeat(beat);
        }

        if ((n % APP_CONF_REFRESH_EVERY) == 0) write_app_conf();
        n++;

        sleep(LOOP_SECONDS);
    }
}

int main(void) {
    /* A client that resets the connection must not be able to kill this
     * daemon, and with it the fan loop, with SIGPIPE. */
    signal(SIGPIPE, SIG_IGN);

    /* Nothing this daemon creates should ever be more permissive than the
     * mode it asks for. */
    umask(0077);

    mkdir(STATE_DIR, 0755);

    /* Single instance. Two daemons writing the same fan node would fight, so
     * the second one steps aside rather than starting. */
    int lock_fd = open(LOCK_PATH, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lock_fd < 0) {
        logmsg("could not open %s: %s", LOCK_PATH, strerror(errno));
        return 1;
    }
    if (flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK) {
            /* Exit silently. The respawn loop relaunches every five seconds
             * whether or not a daemon is already running, so this path is hit
             * about twelve times a minute for as long as the device is up.
             * Logging it grew helper.log without bound and buried the lines
             * that matter. The design is documented in module/service.sh. */
            return 0;
        }
        logmsg("could not lock %s: %s", LOCK_PATH, strerror(errno));
        return 1;
    }

    fan_policy_default_config(&g_cfg);
    config_load(CONF_PATH, &g_cfg);

    /* Prove the hardware is there before advertising a socket. A client that
     * connects during startup would otherwise be served a zeroed status, and
     * a failed start would leave both conf files pointing at a socket that no
     * longer exists. */
    thermal_set_t set;
    if (thermal_discover(&set, THERMAL_ROOT) != 0 || set.count == 0) {
        logmsg("no cpu or gpu thermal zones under %s, exiting", THERMAL_ROOT);
        return 1;
    }
    if (set.truncated) {
        /* The hottest reading would silently ignore whatever is past the cap,
         * so the ladder would be deciding on a set that is short of what the
         * kernel exposes. */
        logmsg("thermal discovery stopped at %d zones: %s holds more",
               set.count, THERMAL_ROOT);
    }

    fan_dev_t dev;
    if (fan_open(&dev, HWMON_ROOT) != 0) {
        logmsg("no pwmfan at %s, exiting", HWMON_ROOT);
        return 1;
    }

    if (power_open(&g_power, BYPASS_ROOT) != 0) {
        logmsg("no bypass nodes under %s, exiting", BYPASS_ROOT);
        return 1;
    }

    if (perf_open(&g_perf, CPUFREQ_ROOT, GPU_ROOT) != 0) {
        logmsg("no performance frequency nodes under %s or %s, exiting", CPUFREQ_ROOT, GPU_ROOT);
        return 1;
    }

    /* Any fallback here must be the mode that caps nothing. Falling back to a
     * capped mode would mean a bad file, or an index this build does not have,
     * silently slows the device at every boot. */
    int perf_mode_index = -1;
    perf_mode_t perf_mode;
    for (int i = 0; i < perf_policy_mode_count(); i++) {
        perf_mode_t candidate;
        if (perf_policy_mode_at(i, &candidate) == 0 && candidate.cpu_percent == 100) {
            perf_mode = candidate;
            perf_mode_index = i;
            break;
        }
    }

    perf_config_load(PERF_CONF_PATH, &perf_mode_index);
    if (perf_mode_index < 0 || perf_policy_mode_at(perf_mode_index, &perf_mode) != 0) {
        logmsg("saved performance mode is invalid, using the uncapped mode");
        for (int i = 0; i < perf_policy_mode_count(); i++) {
            perf_mode_t candidate;
            if (perf_policy_mode_at(i, &candidate) == 0 && candidate.cpu_percent == 100) {
                perf_mode = candidate;
                perf_mode_index = i;
                break;
            }
        }
    }
    g_perf_mode_index = perf_mode_index;

    long perf_policy_khz[PERF_MAX_POLICIES];
    long perf_gpu_hz = 0;
    char perf_error[256];
    int perf_power_save_status = -1;
    if (perf_apply_mode(&perf_mode, perf_policy_khz, &perf_gpu_hz,
                        &perf_power_save_status, perf_error, sizeof perf_error) != 0) {
        logmsg("could not apply performance mode %s: %s", perf_mode.name, perf_error);
    } else {
        perf_record_result(perf_mode_index, perf_mode.power_save, perf_power_save_status);
        if (perf_publish(perf_policy_khz, perf_gpu_hz) != 0) {
            logmsg("could not publish the performance restore target");
        }
        logmsg("applied performance mode %s", perf_mode.name);
    }

    /* The driver resets both nodes to bypass=0 max_capacity=100 on every
     * boot, so the saved setting has to be re-applied or it is silently
     * lost. Bypass is only re-applied with a charger online: it routes power
     * around the battery, so re-applying it on a battery-only boot would
     * leave the device with no source. */
    int charger = 0;
    if (power_charger_online(SUPPLY_ROOT, &charger) != 0) charger = 0;

    power_want_t want;
    power_config_load(POWER_CONF_PATH, &want);

    if (power_write_capacity(&g_power, want.max_capacity) != 0) {
        logmsg("could not re-apply max_capacity %d", want.max_capacity);
    }
    if (want.bypass == 1) {
        if (power_policy_bypass_allowed(charger)) {
            if (power_write_bypass(&g_power, 1) != 0) {
                logmsg("could not re-apply bypass");
            } else {
                logmsg("re-applied bypass with a charger online");
            }
        } else {
            logmsg("saved bypass not re-applied: no charger online");
            want.bypass = 0;
            power_config_save(POWER_CONF_PATH, &want);
        }
    }

    /* Lighting is the one device this daemon can do without, so a missing
     * controller is logged once and carried past rather than exited on: the
     * fan and the power paths must keep running without it. The saved state
     * is applied here, so the lighting stays as the user last set it without
     * the app being opened. With nothing saved that is the switch frame with
     * the lights off.
     *
     * The worker starts first and this first send goes through it like every
     * other one: a controller that blocks on the very first write must not
     * hold this daemon's start-up, because the fan loop has not started yet. */
    pthread_t light_th;
    if (pthread_create(&light_th, NULL, light_worker, NULL) != 0) {
        logmsg("could not start the lighting worker, lighting writes will be refused");
    } else {
        /* Detached on purpose, and nothing ever joins it. The worker can be
         * inside a write that never returns, and a join on any exit path would
         * hang this daemon on it: a stuck controller must never stop the
         * daemon exiting, so process exit takes this thread with the rest. */
        pthread_detach(light_th);
        pthread_mutex_lock(&g_light_mu);
        g_light_worker_running = 1;
        pthread_mutex_unlock(&g_light_mu);
    }

    int light_discarded = 0;
    light_config_load_reporting(LIGHT_CONF_PATH, &g_light_state, &light_discarded);
    if (light_discarded) {
        logmsg("discarded %s: it is not a lighting state this helper wrote", LIGHT_CONF_PATH);
    }
    char light_probe[512];
    if (light_find(HIDRAW_ROOT, DEV_ROOT, light_probe, sizeof light_probe) != 0) {
        g_light_absent_at_start = 1;
        logmsg("no lighting controller under %s, carrying on without it", HIDRAW_ROOT);
    } else {
        light_result_t applied;
        if (light_submit(LIGHT_JOB_ATTACH, NULL, &applied) != 0 || applied != LIGHT_RESULT_OK) {
            logmsg("found the lighting controller but could not apply the saved lighting state");
        } else {
            logmsg("applied lighting state on=%d brightness=%d model=%d", g_light_state.on,
                   g_light_state.brightness, g_light_state.model);
        }
    }

    pad_config_load(PAD_CONF_PATH, &g_pad_settings);
    keymap_config_load(KEYMAP_CONF_PATH, &g_keymap);
    pthread_t pad_th;
    if (pad_wake_init() != 0) {
        logmsg("could not create the gamepad wake-up pipe, leaving the controller ungrabbed");
    } else if (pthread_create(&pad_th, NULL, pad_loop, NULL) != 0) {
        logmsg("could not start the gamepad thread, carrying on without it");
    }

    g_listen_fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (g_listen_fd < 0) {
        logmsg("socket failed: %s", strerror(errno));
        return 1;
    }

    int one = 1;
    setsockopt(g_listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* loopback only */
    addr.sin_port = htons(0);                      /* let the kernel choose */

    if (bind(g_listen_fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        logmsg("bind failed: %s", strerror(errno));
        return 1;
    }

    socklen_t len = sizeof addr;
    if (getsockname(g_listen_fd, (struct sockaddr *)&addr, &len) != 0) {
        logmsg("getsockname failed: %s", strerror(errno));
        return 1;
    }
    g_port = ntohs(addr.sin_port);

    if (listen(g_listen_fd, 8) != 0) {
        logmsg("listen failed: %s", strerror(errno));
        return 1;
    }

    if (make_token(g_token, sizeof g_token) != 0) return 1;
    write_app_conf();

    pthread_t th;
    if (pthread_create(&th, NULL, serve, NULL) != 0) {
        logmsg("could not start the socket thread: %s", strerror(errno));
        return 1;
    }

    logmsg("started, watching %d zones, fan at %s", set.count, dev.state_path);
    loop(&set, &dev); /* does not return */
    return 0;
}
