#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <time.h>

static volatile sig_atomic_t stop = 0;
static void on_sig(int s) { (void)s; stop = 1; }

int main(int argc, char **argv) {
    const char *path = (argc > 1) ? argv[1] : "/dev/socket/logdw";
    int secs = (argc > 2) ? atoi(argv[2]) : 6;

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGALRM, on_sig);

    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) { perror("socket"); return 1; }

    struct sockaddr_un sun;
    memset(&sun, 0, sizeof(sun));
    sun.sun_family = AF_UNIX;
    strncpy(sun.sun_path, path, sizeof(sun.sun_path) - 1);
    unlink(path);
    if (bind(fd, (struct sockaddr *)&sun, sizeof(sun)) < 0) {
        perror("bind");
        close(fd);
        return 1;
    }
    chmod(path, 0666);
    alarm((unsigned)secs);

    uint8_t buf[8192];
    int n_total = 0;
    while (!stop) {
        ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);
        if (n <= 12) continue;
        buf[n] = 0;
        /* Android logdw header: uint8_t log_id, uint16_t tid, realtime(8), uint8_t prio, tag\0, msg\0 */
        int log_id = buf[0];
        int off = 11;
        if (off >= n) continue;
        int prio = buf[off++];
        const char *tag = (const char *)(buf + off);
        size_t tlen = strnlen(tag, (size_t)(n - off));
        const char *msg = tag + tlen + 1;
        if ((msg - (const char *)buf) >= n) continue;
        /* Print non-empty lines */
        n_total++;
        printf("[id=%d p=%d] %s: ", log_id, prio, tag);
        for (const uint8_t *p = (const uint8_t *)msg; p < buf + n && *p; p++) {
            putchar((*p >= 32 && *p < 127) ? *p : ' ');
        }
        putchar('\n');
        fflush(stdout);
    }
    unlink(path);
    close(fd);
    fprintf(stderr, "Captured %d log packets.\n", n_total);
    return 0;
}
