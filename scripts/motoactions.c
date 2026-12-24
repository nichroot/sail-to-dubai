#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Motorola Edge 30 (dubai) ADSP virtual gesture sensors (0.000 mA, WAKE_UP | SPECIAL_REPORTING_MODE) */
#define HANDLE_CHOPCHOP  65638  /* com.motorola.sensor.chopchop        (type 65546 / 0x1000a) */
#define HANDLE_CAMGEST   65578  /* com.motorola.sensor.camera_activate (type 65540 / 0x10004) */

#define TYPE_CHOPCHOP    65546
#define TYPE_CAMGEST     65540

#define LOG_PATH "/run/motoactions.log"

typedef void (*process_sample_fn)(void *self, const void *event);
typedef void *(*instance_fn)(void);
typedef int (*set_active_fn)(void *self, int handle, uint8_t active);

static process_sample_fn orig_process_sample = NULL;
static void *g_mgr = NULL;
static set_active_fn g_set_active = NULL;

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

static void log_msg(const char *msg) {
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        char buf[256];
        int n = snprintf(buf, sizeof(buf), "[%llu] %s\n", (unsigned long long)now_ms(), msg);
        if (n > 0) (void)write(fd, buf, (size_t)n);
        close(fd);
    }
}

static void buzz(int ms) {
    int fd = open("/sys/class/leds/vibrator/duration", O_WRONLY);
    if (fd >= 0) {
        char b[16];
        int n = snprintf(b, sizeof(b), "%d\n", ms);
        (void)write(fd, b, (size_t)n);
        close(fd);
    }
    fd = open("/sys/class/leds/vibrator/activate", O_WRONLY);
    if (fd >= 0) {
        (void)write(fd, "1\n", 2);
        close(fd);
    }
}

static void run_as_user(const char *cmd) {
    pid_t pid = fork();
    if (pid == 0) {
        unsetenv("LD_PRELOAD");
        setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/run/user/100000/dbus/user_bus_socket", 1);
        setenv("XDG_RUNTIME_DIR", "/run/user/100000", 1);
        setenv("WAYLAND_DISPLAY", "../../display/wayland-0", 1);
        setenv("HOME", "/home/defaultuser", 1);
        if (setgid(100000) != 0 || setuid(100000) != 0) {
            _exit(127);
        }
        int logfd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (logfd >= 0) {
            dup2(logfd, 1);
            dup2(logfd, 2);
            close(logfd);
        }
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
}

static void *action_thread(void *arg) {
    int what = (int)(intptr_t)arg;
    if (what == HANDLE_CHOPCHOP) {
        log_msg("CHOPCHOP -> toggling flashlight");
        buzz(40);
        run_as_user("/usr/bin/dbus-send --session --print-reply --dest=org.sailfish.flashlight.provider /org/sailfish/flashlight/provider org.sailfish.flashlight.provider.toggleFlashlight");
    } else if (what == HANDLE_CAMGEST) {
        log_msg("CAMGEST -> waking screen & launching camera");
        buzz(60);
        int rc = system("env -u LD_PRELOAD /usr/bin/dbus-send --system --dest=com.nokia.mce /com/nokia/mce/request com.nokia.mce.request.req_display_state_on >/dev/null 2>&1");
        (void)rc;
        run_as_user("/usr/bin/invoker --type=silica-qt5 -- /usr/bin/jolla-camera");
    }
    /* Re-arm special-trigger sensor in case HAL auto-disables after firing */
    sleep(1);
    if (g_mgr && g_set_active) {
        g_set_active(g_mgr, what, 1);
    }
    return NULL;
}

static void spawn_action(int handle) {
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_create(&t, &a, action_thread, (void *)(intptr_t)handle);
    pthread_attr_destroy(&a);
}

static uint64_t last_chop = 0;
static uint64_t last_cam = 0;

/* Hook HybrisManager::processSample(sensors_event_t const&) */
void _ZN13HybrisManager13processSampleERK15sensors_event_t(void *self, const void *event) {
    if (!orig_process_sample) {
        orig_process_sample = (process_sample_fn)dlsym(RTLD_NEXT, "_ZN13HybrisManager13processSampleERK15sensors_event_t");
    }
    if (event) {
        /* Read handle/type at offsets 8 & 12 (HIDL Event) and 4 & 8 (legacy sensors_event_t) */
        const int32_t *w = (const int32_t *)event;
        int32_t h_hidl = w[2], t_hidl = w[3];
        int32_t h_leg  = w[1], t_leg  = w[2];

        uint64_t t = now_ms();
        if (h_hidl == HANDLE_CHOPCHOP || t_hidl == TYPE_CHOPCHOP ||
            h_leg  == HANDLE_CHOPCHOP || t_leg  == TYPE_CHOPCHOP) {
            if (t - last_chop > 800) {
                last_chop = t;
                spawn_action(HANDLE_CHOPCHOP);
            }
            return; /* don't spam sensorfwd adaptors with unknown Moto trigger */
        }
        if (h_hidl == HANDLE_CAMGEST || t_hidl == TYPE_CAMGEST ||
            h_leg  == HANDLE_CAMGEST || t_leg  == TYPE_CAMGEST) {
            if (t - last_cam > 1500) {
                last_cam = t;
                spawn_action(HANDLE_CAMGEST);
            }
            return;
        }
    }
    if (orig_process_sample) {
        orig_process_sample(self, event);
    }
}

static void *arm_thread(void *arg) {
    (void)arg;
    /* Wait for sensorfwd to finish connecting to ISensors@2.0 and loading sensor list */
    sleep(4);
    instance_fn inst = (instance_fn)dlsym(RTLD_DEFAULT, "_ZN13HybrisManager8instanceEv");
    g_set_active = (set_active_fn)dlsym(RTLD_DEFAULT, "_ZN13HybrisManager9setActiveEib");
    if (!inst || !g_set_active) {
        log_msg("ERROR: could not resolve HybrisManager symbols");
        return NULL;
    }
    g_mgr = inst();
    if (!g_mgr) {
        log_msg("ERROR: HybrisManager::instance() returned NULL");
        return NULL;
    }
    int r1 = g_set_active(g_mgr, HANDLE_CHOPCHOP, 1);
    int r2 = g_set_active(g_mgr, HANDLE_CAMGEST, 1);
    char buf[128];
    snprintf(buf, sizeof(buf), "ARMED: chopchop(%d) rc=%d, camgest(%d) rc=%d",
             HANDLE_CHOPCHOP, r1, HANDLE_CAMGEST, r2);
    log_msg(buf);
    return NULL;
}

__attribute__((constructor))
static void motoactions_init(void) {
    /* Only run inside sensorfwd */
    char exe[64] = {0};
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n <= 0 || !strstr(exe, "sensorfwd")) return;

    log_msg("libmotoactions loaded inside sensorfwd");
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_create(&t, &a, arm_thread, NULL);
    pthread_attr_destroy(&a);
}
