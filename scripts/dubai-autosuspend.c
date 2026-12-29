/*
 * Event-driven zero-fork autosuspend daemon for Motorola Edge 30 (dubai).
 * Replaces polling shell script (dubai-autosuspend.sh) — kernel has
 * CONFIG_PM_AUTOSLEEP unset.
 *
 * - Sleeps indefinitely in poll() on system D-Bus while screen is ON,
 *   charger is connected, or a voice call is active (0% CPU, 0 wakeups).
 * - Waits 10s after screen-off + unplugged + no call before writing "mem"
 *   to /sys/power/state; cancels immediately on screen-on, charger, or call.
 * - Re-suspends in 250ms after a clean background wake while screen stays off
 *   (backs off on EBUSY so an active wakelock never causes a hot spin).
 * - Sets `iw dev wlan0 set power_save on` only when wlan0 operstate is "up".
 */
#define _GNU_SOURCE
#include <dbus/dbus.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

#define LOG_PATH "/run/dubai-autosuspend.log"
#define LOG_MAX_BYTES 65536
#define LOG_KEEP_BYTES 16384
#define SCREEN_OFF_DELAY_MS 10000
#define FAST_RESUSPEND_MS 1500
#define BUSY_BASE_MS 2000
#define BUSY_MAX_MS 10000

static volatile sig_atomic_t g_stop = 0;

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static void log_msg(const char *fmt, ...) {
    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
        int fd = open(LOG_PATH, O_RDONLY);
        if (fd >= 0) {
            off_t off = st.st_size - LOG_KEEP_BYTES;
            if (off < 0) off = 0;
            char *buf = malloc((size_t)(st.st_size - off));
            if (buf && lseek(fd, off, SEEK_SET) == off) {
                ssize_t n = read(fd, buf, (size_t)(st.st_size - off));
                close(fd);
                if (n > 0) {
                    char *nl = memchr(buf, '\n', (size_t)n);
                    const char *start = nl ? nl + 1 : buf;
                    size_t len = (size_t)(buf + n - start);
                    int out = open(LOG_PATH ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
                    if (out >= 0) {
                        (void)write(out, start, len);
                        close(out);
                        rename(LOG_PATH ".tmp", LOG_PATH);
                    }
                }
            } else {
                close(fd);
            }
            free(buf);
        }
    }

    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;

    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char line[512];
    int p = snprintf(line, sizeof(line), "[%02d:%02d:%02d] ",
                     tm.tm_hour, tm.tm_min, tm.tm_sec);
    if (p < 0) p = 0;

    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + p, sizeof(line) - (size_t)p - 1, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    size_t total = (size_t)p + (size_t)m;
    if (total >= sizeof(line) - 1) total = sizeof(line) - 2;
    line[total++] = '\n';
    (void)write(fd, line, total);
    close(fd);
}

static bool read_file_trim(const char *path, char *buf, size_t sz) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    ssize_t n = read(fd, buf, sz - 1);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) {
        buf[--n] = '\0';
    }
    return true;
}

static bool usb_unplugged(void) {
    char buf[64];
    if (!read_file_trim("/sys/class/power_supply/battery/status", buf, sizeof(buf))) {
        return false;
    }
    if (strcmp(buf, "Discharging") != 0) {
        return false;
    }
    static const char *const online_paths[] = {
        "/sys/class/power_supply/usb/online",
        "/sys/class/power_supply/pc_port/online",
        "/sys/class/power_supply/wireless/online",
    };
    for (size_t i = 0; i < sizeof(online_paths) / sizeof(online_paths[0]); i++) {
        if (read_file_trim(online_paths[i], buf, sizeof(buf)) && strcmp(buf, "1") == 0) {
            return false;
        }
    }
    return true;
}

static bool panel_bl_off(void) {
    char buf[32];
    if (!read_file_trim("/sys/class/backlight/panel0-backlight/bl_power", buf, sizeof(buf))) {
        return true;
    }
    return strcmp(buf, "4") == 0;
}

static void enable_deep_mem_sleep(void) {
    int fd = open("/sys/power/mem_sleep", O_WRONLY);
    if (fd < 0) return;
    if (write(fd, "deep", 4) == 4) {
        log_msg("mem_sleep set to deep");
    } else {
        log_msg("WARN: failed to set mem_sleep=deep (errno=%d)", errno);
    }
    close(fd);
}

static void ensure_wlan_powersave(void) {
    char buf[32];
    if (!read_file_trim("/sys/class/net/wlan0/operstate", buf, sizeof(buf))) {
        return;
    }
    if (strcmp(buf, "up") != 0) {
        return;
    }
    char *argv[] = {"/usr/sbin/iw", "dev", "wlan0", "set", "power_save", "on", NULL};
    pid_t pid;
    if (posix_spawn(&pid, "/usr/sbin/iw", NULL, NULL, argv, environ) == 0) {
        int st;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    }
}

static bool query_display_off(DBusConnection *conn) {
    DBusMessage *msg = dbus_message_new_method_call(
        "com.nokia.mce", "/com/nokia/mce/request",
        "com.nokia.mce.request", "get_display_status");
    if (!msg) return false;
    DBusError err;
    dbus_error_init(&err);
    DBusMessage *reply = dbus_connection_send_with_reply_and_block(conn, msg, 2000, &err);
    dbus_message_unref(msg);
    if (!reply) {
        dbus_error_free(&err);
        return false;
    }
    const char *st = NULL;
    bool off = false;
    if (dbus_message_get_args(reply, &err, DBUS_TYPE_STRING, &st, DBUS_TYPE_INVALID) && st) {
        off = (strcmp(st, "off") == 0);
    }
    dbus_error_free(&err);
    dbus_message_unref(reply);
    return off;
}

static bool modem_has_call(DBusConnection *conn, const char *path) {
    DBusMessage *msg = dbus_message_new_method_call(
        "org.ofono", path, "org.ofono.VoiceCallManager", "GetCalls");
    if (!msg) return false;
    DBusError err;
    dbus_error_init(&err);
    DBusMessage *reply = dbus_connection_send_with_reply_and_block(conn, msg, 1500, &err);
    dbus_message_unref(msg);
    if (!reply) {
        dbus_error_free(&err);
        return false;
    }
    bool has = false;
    DBusMessageIter iter, arr;
    if (dbus_message_iter_init(reply, &iter) &&
        dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&iter, &arr);
        if (dbus_message_iter_get_arg_type(&arr) != DBUS_TYPE_INVALID) {
            has = true;
        }
    }
    dbus_message_unref(reply);
    return has;
}

static bool any_active_call(DBusConnection *conn) {
    return modem_has_call(conn, "/ril_0") || modem_has_call(conn, "/ril_1");
}

static int enter_suspend(void) {
    int fd = open("/sys/power/state", O_WRONLY);
    if (fd < 0) return -errno;
    ssize_t n = write(fd, "mem", 3);
    int saved = (n == 3) ? 0 : (errno ? errno : EIO);
    close(fd);
    return -saved;
}

static void drain_dbus(DBusConnection *conn, bool *display_off, bool *charger_event, bool *call_event) {
    dbus_connection_read_write(conn, 0);
    DBusMessage *m;
    while ((m = dbus_connection_pop_message(conn)) != NULL) {
        if (dbus_message_is_signal(m, "com.nokia.mce.signal", "display_status_ind")) {
            const char *st = NULL;
            if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &st, DBUS_TYPE_INVALID) && st) {
                *display_off = (strcmp(st, "off") == 0);
            }
        } else if (dbus_message_is_signal(m, "com.nokia.mce.signal", "charger_state_ind") ||
                   dbus_message_is_signal(m, "com.nokia.mce.signal", "usb_cable_state_ind")) {
            *charger_event = true;
        } else if (dbus_message_is_signal(m, "org.ofono.VoiceCallManager", "CallAdded") ||
                   dbus_message_is_signal(m, "org.ofono.VoiceCallManager", "CallRemoved")) {
            *call_event = true;
        }
        dbus_message_unref(m);
    }
}

static void wait_dbus_ms(DBusConnection *conn, int timeout_ms) {
    dbus_connection_flush(conn);
    int fd = -1;
    if (!dbus_connection_get_unix_fd(conn, &fd) || fd < 0) {
        if (timeout_ms > 0) {
            struct timespec ts = {timeout_ms / 1000, (timeout_ms % 1000) * 1000000L};
            nanosleep(&ts, NULL);
        }
        return;
    }
    struct pollfd pfd = {.fd = fd, .events = POLLIN, .revents = 0};
    (void)poll(&pfd, 1, timeout_ms);
}

int main(void) {
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    DBusError err;
    dbus_error_init(&err);
    DBusConnection *conn = dbus_bus_get(DBUS_BUS_SYSTEM, &err);
    if (!conn || dbus_error_is_set(&err)) {
        log_msg("FATAL: dbus_bus_get failed: %s", err.message ? err.message : "unknown");
        dbus_error_free(&err);
        return 1;
    }
    dbus_connection_set_exit_on_disconnect(conn, FALSE);

    static const char *const rules[] = {
        "type='signal',interface='com.nokia.mce.signal',member='display_status_ind'",
        "type='signal',interface='com.nokia.mce.signal',member='charger_state_ind'",
        "type='signal',interface='com.nokia.mce.signal',member='usb_cable_state_ind'",
        "type='signal',interface='org.ofono.VoiceCallManager',member='CallAdded'",
        "type='signal',interface='org.ofono.VoiceCallManager',member='CallRemoved'",
    };
    for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
        dbus_bus_add_match(conn, rules[i], &err);
        if (dbus_error_is_set(&err)) {
            log_msg("WARN: add_match failed: %s", err.message);
            dbus_error_free(&err);
            dbus_error_init(&err);
        }
    }
    dbus_connection_flush(conn);

    bool display_off = query_display_off(conn);
    bool fast_resuspend = false;
    bool counting = false;
    int64_t suspend_at_ms = 0;
    int consec_busy = 0;

    enable_deep_mem_sleep();
    log_msg("dubai-autosuspend (C event-driven, deep, 1.5s fast-resuspend) started, display_off=%d",
            display_off ? 1 : 0);

    while (!g_stop && dbus_connection_get_is_connected(conn)) {
        bool charger_event = false;
        bool call_event = false;
        drain_dbus(conn, &display_off, &charger_event, &call_event);
        (void)charger_event;
        (void)call_event;

        if (!display_off || !usb_unplugged()) {
            counting = false;
            fast_resuspend = false;
            consec_busy = 0;
            wait_dbus_ms(conn, -1);
            continue;
        }

        if (any_active_call(conn)) {
            counting = false;
            fast_resuspend = false;
            consec_busy = 0;
            wait_dbus_ms(conn, -1);
            continue;
        }

        int64_t now = now_ms();
        if (!counting) {
            counting = true;
            int delay = fast_resuspend ? FAST_RESUSPEND_MS : SCREEN_OFF_DELAY_MS;
            if (consec_busy > 0) {
                delay = BUSY_BASE_MS * consec_busy;
                if (delay > BUSY_MAX_MS) delay = BUSY_MAX_MS;
            }
            suspend_at_ms = now + delay;
        }

        if (now < suspend_at_ms) {
            int rem = (int)(suspend_at_ms - now);
            wait_dbus_ms(conn, rem);
            continue;
        }

        /* Final live check immediately before entering suspend */
        if (!query_display_off(conn) || !panel_bl_off() || !usb_unplugged() || any_active_call(conn)) {
            display_off = query_display_off(conn);
            counting = false;
            fast_resuspend = false;
            consec_busy = 0;
            continue;
        }

        ensure_wlan_powersave();
        log_msg("entering suspend");
        int rc = enter_suspend();
        log_msg("wake rc=%d", -rc);

        counting = false;
        drain_dbus(conn, &display_off, &charger_event, &call_event);
        display_off = query_display_off(conn);

        if (rc == 0 && display_off && panel_bl_off() && usb_unplugged() && !any_active_call(conn)) {
            fast_resuspend = true;
            consec_busy = 0;
        } else if (rc != 0 && display_off && panel_bl_off() && usb_unplugged() && !any_active_call(conn)) {
            fast_resuspend = true;
            if (consec_busy < 5) consec_busy++;
        } else {
            fast_resuspend = false;
            consec_busy = 0;
        }
    }

    log_msg("dubai-autosuspend exiting");
    dbus_connection_unref(conn);
    return 0;
}
