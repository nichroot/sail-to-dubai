#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>

#ifndef AF_QIPCRTR
#define AF_QIPCRTR 42
#endif
#define QRTR_PORT_CTRL       0xfffffffeU
#define QRTR_TYPE_NEW_SERVER 4
#define QRTR_TYPE_NEW_LOOKUP 10

#define QMI_SVC_WDS          0x01
#define WDS_START_NETWORK    0x0020
#define WDS_STOP_NETWORK     0x0021
#define WDS_GET_CURR_SETTING 0x002D
#define WDS_SET_IP_FAMILY    0x004D
#define WDS_BIND_MUX_PORT    0x00A2

struct sockaddr_qrtr {
    sa_family_t sq_family;
    uint32_t sq_node;
    uint32_t sq_port;
};
struct qrtr_ctrl_pkt {
    uint32_t cmd;
    struct {
        uint32_t service;
        uint32_t instance;
        uint32_t node;
        uint32_t port;
    } server;
} __attribute__((packed));

static void put_u16(uint8_t *p, uint16_t v) { p[0]=v&0xff; p[1]=(v>>8)&0xff; }
static void put_u32(uint8_t *p, uint32_t v) { p[0]=v&0xff; p[1]=(v>>8)&0xff; p[2]=(v>>16)&0xff; p[3]=(v>>24)&0xff; }
static uint16_t get_u16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1]<<8); }
static uint32_t get_u32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24); }

static int add_tlv(uint8_t *buf, int off, uint8_t type, const void *val, uint16_t len) {
    buf[off] = type;
    put_u16(buf + off + 1, len);
    if (len) memcpy(buf + off + 3, val, len);
    return off + 3 + len;
}

static int qrtr_lookup(int fd, uint32_t svc, uint32_t *out_node, uint32_t *out_port) {
    struct sockaddr_qrtr sq = {0};
    socklen_t sl = sizeof(sq);
    if (getsockname(fd, (struct sockaddr*)&sq, &sl) < 0 || sq.sq_family != AF_QIPCRTR) {
        sq.sq_family = AF_QIPCRTR;
        sq.sq_node = 1;
    }
    sq.sq_port = QRTR_PORT_CTRL;
    struct qrtr_ctrl_pkt pkt = {0};
    pkt.cmd = QRTR_TYPE_NEW_LOOKUP;
    pkt.server.service = svc;
    if (sendto(fd, &pkt, sizeof(pkt), 0, (struct sockaddr*)&sq, sizeof(sq)) < 0) return -1;
    uint8_t buf[256];
    for (int i = 0; i < 32; i++) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) break;
        if (n >= (ssize_t)sizeof(struct qrtr_ctrl_pkt)) {
            struct qrtr_ctrl_pkt *r = (struct qrtr_ctrl_pkt*)buf;
            if (r->cmd == QRTR_TYPE_NEW_SERVER && r->server.service == svc && r->server.port != 0) {
                *out_node = r->server.node;
                *out_port = r->server.port;
                return 0;
            }
        }
    }
    return -1;
}

static uint16_t g_txn = 1;

static int qmi_txn(int fd, uint32_t node, uint32_t port, uint16_t msg_id,
                   const uint8_t *tlvs, uint16_t tlv_len, uint8_t *resp, int respsz) {
    uint8_t pkt[2048];
    uint16_t txn = g_txn++;
    pkt[0] = 0x00;
    put_u16(pkt+1, txn);
    put_u16(pkt+3, msg_id);
    put_u16(pkt+5, tlv_len);
    if (tlv_len) memcpy(pkt+7, tlvs, tlv_len);
    struct sockaddr_qrtr dst = { .sq_family = AF_QIPCRTR, .sq_node = node, .sq_port = port };
    if (sendto(fd, pkt, 7 + tlv_len, 0, (struct sockaddr*)&dst, sizeof(dst)) < 0) {
        perror("qmi sendto");
        return -1;
    }
    for (int i = 0; i < 40; i++) {
        ssize_t n = recv(fd, resp, (size_t)respsz, 0);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            perror("qmi recv");
            return -1;
        }
        if (n >= 7 && resp[0] == 0x02 && get_u16(resp+1) == txn && get_u16(resp+3) == msg_id) {
            return (int)n;
        }
    }
    fprintf(stderr, "timeout waiting for msg 0x%04x\n", msg_id);
    return -1;
}

static int find_tlv(const uint8_t *buf, int len, uint8_t type, const uint8_t **out_val, uint16_t *out_len) {
    int p = 7;
    while (p + 3 <= len) {
        uint8_t t = buf[p];
        uint16_t l = get_u16(buf+p+1);
        if (p + 3 + l > len) break;
        if (t == type) {
            *out_val = buf + p + 3;
            *out_len = l;
            return 0;
        }
        p += 3 + l;
    }
    return -1;
}

static int check_result(const char *label, const uint8_t *resp, int len) {
    const uint8_t *v; uint16_t l;
    if (find_tlv(resp, len, 0x02, &v, &l) == 0 && l >= 4) {
        uint16_t res = get_u16(v);
        uint16_t err = get_u16(v+2);
        printf("%s: result=%u err=0x%04x\n", label, res, err);
        return (res == 0) ? 0 : (int)err;
    }
    printf("%s: no result TLV (len=%d)\n", label, len);
    return -1;
}

static void print_ip6(const char *label, const uint8_t *v, uint16_t l, int has_prefix) {
    char s[INET6_ADDRSTRLEN];
    if (has_prefix && l >= 17) {
        inet_ntop(AF_INET6, v, s, sizeof(s));
        printf("%s=%s/%u\n", label, s, v[16]);
    } else if (!has_prefix && l >= 16) {
        inet_ntop(AF_INET6, v, s, sizeof(s));
        printf("%s=%s\n", label, s);
    }
}

static volatile sig_atomic_t g_stop = 0;
static void on_sig(int s) { (void)s; g_stop = 1; }

int main(int argc, char **argv) {
    const char *apn = (argc > 1) ? argv[1] : "jionet";
    uint8_t mux_id = (argc > 2) ? (uint8_t)atoi(argv[2]) : 5; /* rmnet_data4 */
    int hold_sec = (argc > 3) ? atoi(argv[3]) : 0;
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    int fd = socket(AF_QIPCRTR, SOCK_DGRAM, 0);
    if (fd < 0) { perror("socket AF_QIPCRTR"); return 1; }
    struct timeval tv = { .tv_sec = 0, .tv_usec = 500000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    uint32_t node = 0, port = 0;
    if (qrtr_lookup(fd, QMI_SVC_WDS, &node, &port) < 0) {
        fprintf(stderr, "WDS lookup failed\n");
        return 1;
    }
    printf("WDS: node=%u port=%u mux=%u apn=%s\n", node, port, mux_id, apn);

    uint8_t tlvs[512], resp[2048];
    int tlen, rlen;

    /* 1. Bind Mux Data Port (ep_type=4 EMBEDDED, iface_id=1, mux_id=5) */
    uint8_t ep[8];
    put_u32(ep, 4);      /* EMBEDDED (IPA) */
    put_u32(ep + 4, 1);  /* iface_id = 1 */
    tlen = 0;
    tlen = add_tlv(tlvs, tlen, 0x10, ep, 8);
    tlen = add_tlv(tlvs, tlen, 0x11, &mux_id, 1);
    rlen = qmi_txn(fd, node, port, WDS_BIND_MUX_PORT, tlvs, (uint16_t)tlen, resp, sizeof(resp));
    if (rlen > 0) check_result("BIND_MUX_PORT", resp, rlen);

    /* 2. Set IP Family Preference = 6 (IPv6) */
    uint8_t fam = 6;
    tlen = add_tlv(tlvs, 0, 0x01, &fam, 1);
    rlen = qmi_txn(fd, node, port, WDS_SET_IP_FAMILY, tlvs, (uint16_t)tlen, resp, sizeof(resp));
    if (rlen > 0) check_result("SET_IP_FAMILY", resp, rlen);

    /* 3. Start Network Interface */
    tlen = 0;
    tlen = add_tlv(tlvs, tlen, 0x14, apn, (uint16_t)strlen(apn));
    tlen = add_tlv(tlvs, tlen, 0x19, &fam, 1);
    rlen = qmi_txn(fd, node, port, WDS_START_NETWORK, tlvs, (uint16_t)tlen, resp, sizeof(resp));
    if (rlen <= 0) return 1;
    int rc = check_result("START_NETWORK", resp, rlen);
    const uint8_t *v; uint16_t l;
    uint32_t handle = 0;
    if (find_tlv(resp, rlen, 0x01, &v, &l) == 0 && l >= 4) {
        handle = get_u32(v);
        printf("HANDLE=0x%08x\n", handle);
    }
    if (find_tlv(resp, rlen, 0x10, &v, &l) == 0 && l >= 2)
        printf("CALL_END_REASON=%u\n", get_u16(v));
    if (find_tlv(resp, rlen, 0x11, &v, &l) == 0 && l >= 4)
        printf("VERBOSE_REASON type=%u code=%u\n", get_u16(v), get_u16(v+2));
    if (rc != 0) return 2;

    /* 4. Get Current Settings */
    uint8_t mask[4];
    put_u32(mask, 0x00010310U | 0x00000800U | 0x00000400U | 0x00002000U | 0x00004000U | 0x00008000U);
    tlen = add_tlv(tlvs, 0, 0x10, mask, 4);
    rlen = qmi_txn(fd, node, port, WDS_GET_CURR_SETTING, tlvs, (uint16_t)tlen, resp, sizeof(resp));
    if (rlen > 0) {
        check_result("GET_SETTINGS", resp, rlen);
        if (find_tlv(resp, rlen, 0x25, &v, &l) == 0) print_ip6("IPV6_ADDR", v, l, 1);
        if (find_tlv(resp, rlen, 0x26, &v, &l) == 0) print_ip6("IPV6_GW", v, l, 1);
        if (find_tlv(resp, rlen, 0x27, &v, &l) == 0) print_ip6("IPV6_DNS1", v, l, 0);
        if (find_tlv(resp, rlen, 0x28, &v, &l) == 0) print_ip6("IPV6_DNS2", v, l, 0);
        if (find_tlv(resp, rlen, 0x29, &v, &l) == 0 && l >= 4) printf("MTU=%u\n", get_u32(v));
    }
    fflush(stdout);

    if (hold_sec < 0) {
        printf("Holding call until SIGTERM...\n");
        fflush(stdout);
        while (!g_stop) pause();
    } else if (hold_sec > 0) {
        printf("Holding call for %d seconds...\n", hold_sec);
        fflush(stdout);
        for (int i = 0; i < hold_sec && !g_stop; i++) sleep(1);
    }

    /* Stop Network Interface cleanly */
    if (handle) {
        uint8_t hbuf[4];
        put_u32(hbuf, handle);
        tlen = add_tlv(tlvs, 0, 0x01, hbuf, 4);
        rlen = qmi_txn(fd, node, port, WDS_STOP_NETWORK, tlvs, (uint16_t)tlen, resp, sizeof(resp));
        if (rlen > 0) check_result("STOP_NETWORK", resp, rlen);
    }
    close(fd);
    return 0;
}
