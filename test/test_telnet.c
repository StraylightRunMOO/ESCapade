/*
 * test_telnet.c — loopback coverage for the optional POSIX Telnetty helper.
 * Built only when ESC_BUILD_TELNET=ON.
 */
#define _POSIX_C_SOURCE 200809L
#include "test_framework.h"
#include "escapade/escapade.h"
#include "escapade/escapade_telnet.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static void telnet_nap(void) {
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 1000000L;
    nanosleep(&ts, NULL);
}

typedef struct {
    int listen_fd;
    uint16_t port;
    const uint8_t *reply;
    size_t reply_len;
    uint8_t got[256];
    size_t got_len;
    int accepted;
} telnet_peer;

static void *telnet_peer_main(void *arg) {
    telnet_peer *p = (telnet_peer *)arg;
    struct sockaddr_in addr;
    socklen_t alen = sizeof addr;
    int fd = accept(p->listen_fd, (struct sockaddr *)&addr, &alen);
    if (fd < 0)
        return NULL;
    p->accepted = 1;
    if (p->reply && p->reply_len)
        (void)send(fd, p->reply, p->reply_len, 0);
    for (;;) {
        uint8_t buf[64];
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n <= 0)
            break;
        if (p->got_len + (size_t)n > sizeof p->got)
            n = (ssize_t)(sizeof p->got - p->got_len);
        if (n > 0) {
            memcpy(p->got + p->got_len, buf, (size_t)n);
            p->got_len += (size_t)n;
        }
    }
    close(fd);
    return NULL;
}

static int telnet_listen(telnet_peer *p) {
    struct sockaddr_in addr;
    socklen_t alen = sizeof addr;
    int one = 1;
    p->listen_fd = (int)socket(AF_INET, SOCK_STREAM, 0);
    if (p->listen_fd < 0)
        return -1;
    setsockopt(p->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    if (inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) != 1) {
        close(p->listen_fd);
        return -1;
    }
    addr.sin_port = 0;
    if (bind(p->listen_fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close(p->listen_fd);
        return -1;
    }
    if (listen(p->listen_fd, 1) != 0) {
        close(p->listen_fd);
        return -1;
    }
    if (getsockname(p->listen_fd, (struct sockaddr *)&addr, &alen) != 0) {
        close(p->listen_fd);
        return -1;
    }
    p->port = ntohs(addr.sin_port);
    return 0;
}

ESC_TEST(telnet, opts_default) {
    esc_telnet_opts o;
    memset(&o, 0x5a, sizeof o);
    esc_telnet_opts_default(&o);
    ASSERT_TRUE(o.host == NULL);
    ASSERT_EQ_INT(o.port, 23);
    ASSERT_STR_EQ(o.terminal_type, "xterm-256color");
    ASSERT_TRUE(o.enable_naws);
    ASSERT_FALSE(o.enable_mccp2);
}

ESC_TEST(telnet, open_rejects_null_host) {
    esc_telnet_opts o;
    esc_telnet_opts_default(&o);
    ASSERT_TRUE(esc_telnet_open(&o) == NULL);
    o.host = "127.0.0.1";
    o.port = 0;
    ASSERT_TRUE(esc_telnet_open(&o) == NULL);
}

ESC_TEST(telnet, loopback_feeds_terminal) {
    telnet_peer peer;
    pthread_t thr;
    esc_telnet_opts o;
    esc_telnet_session *s;
    esc_terminal *t;
    const uint8_t hello[] = {255, 253, 31, 'H', 'E', 'L', 'L', 'O'};
    int spins;
    memset(&peer, 0, sizeof peer);
    peer.reply = hello;
    peer.reply_len = sizeof hello;
    ASSERT_EQ_INT(telnet_listen(&peer), 0);
    ASSERT_EQ_INT(pthread_create(&thr, NULL, telnet_peer_main, &peer), 0);

    esc_telnet_opts_default(&o);
    o.host = "127.0.0.1";
    o.port = peer.port;
    o.enable_naws = true;
    s = esc_telnet_open(&o);
    ASSERT_TRUE(s != NULL);
    t = esc_terminal_create(NULL);
    ASSERT_TRUE(t != NULL);
    esc_telnet_notify_resize(s, 80, 24);
    for (spins = 0; spins < 200; ++spins) {
        (void)esc_telnet_pump(s, t);
        if (esc_terminal_cell_at(t, 0, 0)->codepoint == (uint32_t)'H')
            break;
        telnet_nap();
    }
    ASSERT_EQ_INT(esc_terminal_cell_at(t, 0, 0)->codepoint, (uint32_t)'H');
    ASSERT_EQ_INT(esc_terminal_cell_at(t, 0, 4)->codepoint, (uint32_t)'O');
    esc_telnet_send(s, (const uint8_t *)"ping", 4);
    esc_telnet_close(s);
    pthread_join(thr, NULL);
    close(peer.listen_fd);
    ASSERT_TRUE(peer.got_len >= 4);
    static const uint8_t naws[] = {255, 250, 31, 0, 80, 0, 24, 255, 240};
    bool saw_naws = false;
    for (size_t i = 0; i + sizeof naws <= peer.got_len; ++i) {
        if (memcmp(peer.got + i, naws, sizeof naws) == 0) {
            saw_naws = true;
            break;
        }
    }
    ASSERT_TRUE(saw_naws);
    esc_terminal_destroy(t);
}

ESC_TEST(telnet, ttype_is_answers_send) {
    /* IAC SB TTYPE SEND IAC SE, then printable marker. */
    static const uint8_t pkt[] = {255, 250, 24, 1, 255, 240, 'Z'};
    telnet_peer peer;
    pthread_t thr;
    esc_telnet_opts o;
    esc_telnet_session *s;
    esc_terminal *t;
    int spins;
    int saw_is = 0;
    size_t i;
    memset(&peer, 0, sizeof peer);
    peer.reply = pkt;
    peer.reply_len = sizeof pkt;
    ASSERT_EQ_INT(telnet_listen(&peer), 0);
    ASSERT_EQ_INT(pthread_create(&thr, NULL, telnet_peer_main, &peer), 0);

    esc_telnet_opts_default(&o);
    o.host = "127.0.0.1";
    o.port = peer.port;
    o.terminal_type = "xterm-256color";
    s = esc_telnet_open(&o);
    ASSERT_TRUE(s != NULL);
    t = esc_terminal_create(NULL);
    for (spins = 0; spins < 200; ++spins) {
        (void)esc_telnet_pump(s, t);
        if (esc_terminal_cell_at(t, 0, 0)->codepoint == (uint32_t)'Z')
            break;
        telnet_nap();
    }
    ASSERT_EQ_INT(esc_terminal_cell_at(t, 0, 0)->codepoint, (uint32_t)'Z');
    esc_telnet_close(s);
    pthread_join(thr, NULL);
    close(peer.listen_fd);
    for (i = 0; i + 3 < peer.got_len; ++i) {
        if (peer.got[i] == 255 && peer.got[i + 1] == 250 && peer.got[i + 2] == 24 &&
            peer.got[i + 3] == 0) {
            saw_is = 1;
            break;
        }
    }
    ASSERT_TRUE(saw_is);
    esc_terminal_destroy(t);
}
