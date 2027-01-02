/*
 * telnet.c — optional Telnetty TCP client (ESC_BUILD_TELNET).
 *
 * Host-pumped, single-threaded. Not linked into the ImGui demo (that
 * keeps its own Telnetty TU for the async net_* backends).
 */
#define _POSIX_C_SOURCE 200809L
#define ESC_BUILDING 1
#define TELNETTY_IMPLEMENTATION
#define TELNETTY_OPTIONS_IMPLEMENTATION
#ifdef ESC_HAVE_ZLIB
#define TELNETTY_HAVE_ZLIB 1
#define TELNETTY_COMPRESSION_IMPLEMENTATION
#endif

#include "escapade/escapade_telnet.h"

#include "telnetty_core.h"
#include "telnetty_options.h"
#ifdef ESC_HAVE_ZLIB
#include "telnetty_compression.h"
#endif

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

struct esc_telnet_session {
    int fd;
    telnetty_context_t *tn;
    esc_terminal *feed;
    char ttype[65];
    bool dead, naws_enabled, naws_pending;
    uint16_t naws_cols, naws_rows;
};

void esc_telnet_opts_default(esc_telnet_opts *out) {
    if (!out)
        return;
    out->host = NULL;
    out->port = 23;
    out->terminal_type = "xterm-256color";
    out->enable_naws = true;
    out->enable_mccp2 = false;
}

static bool drain_out(esc_telnet_session *s) {
    telnetty_buffer_t *out;
    if (!s || !s->tn || s->fd < 0)
        return false;
    out = telnetty_get_output_buffer(s->tn);
    if (!out || out->length == 0)
        return true;
    {
        const uint8_t *p = out->data;
        size_t rem = out->length;
        while (rem > 0) {
            ssize_t w = send(s->fd, p, rem, MSG_NOSIGNAL);
            if (w > 0) {
                p += (size_t)w;
                rem -= (size_t)w;
                continue;
            }
            if (w < 0 && errno == EINTR)
                continue;
            if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                break;
            s->dead = true;
            return false;
        }
        if (rem == 0)
            telnetty_flush(s->tn);
        else if (p != out->data) {
            memmove(out->data, p, rem);
            out->length = rem;
            out->offset = 0;
        }
    }
    return true;
}

static void on_telnet_event(telnetty_context_t *ctx, telnetty_event_type_t kind,
                            const telnetty_event_data_union_t *ev, void *user) {
    esc_telnet_session *s = (esc_telnet_session *)user;
    (void)ctx;
    if (!s)
        return;
    if (kind == TELNETTY_EVENT_DATA && ev && ev->data.data && ev->data.length > 0 && s->feed)
        esc_terminal_write(s->feed, ev->data.data, ev->data.length);
    if (kind == TELNETTY_EVENT_SB && ev && ev->sub.option == TELNETTY_TELOPT_TTYPE &&
        ev->sub.data && ev->sub.length >= 1 && ev->sub.data[0] == 1 && s->ttype[0]) {
        uint8_t payload[66];
        size_t n = strlen(s->ttype);
        payload[0] = 0; /* IS */
        if (n > 64)
            n = 64;
        memcpy(payload + 1, s->ttype, n);
        telnetty_send_subnegotiation(s->tn, TELNETTY_TELOPT_TTYPE, payload, n + 1);
    }
}

static int dial_blocking(const char *host, uint16_t port) {
    char portstr[8];
    struct addrinfo hints;
    struct addrinfo *res = NULL, *rp;
    int fd = -1;
    if (!host || port == 0)
        return -1;
    snprintf(portstr, sizeof portstr, "%u", (unsigned)port);
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, portstr, &hints, &res) != 0)
        return -1;
    for (rp = res; rp; rp = rp->ai_next) {
        int one = 1;
        fd = (int)socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0) {
            setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
            setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

esc_telnet_session *esc_telnet_open(const esc_telnet_opts *opts) {
    esc_telnet_session *s;
    int flags;
    const char *ttype;
    if (!opts || !opts->host || opts->port == 0)
        return NULL;
    if (opts->enable_mccp2) {
#ifndef ESC_HAVE_ZLIB
        return NULL;
#endif
    }
    s = (esc_telnet_session *)calloc(1, sizeof *s);
    if (!s)
        return NULL;
    s->fd = dial_blocking(opts->host, opts->port);
    if (s->fd < 0) {
        free(s);
        return NULL;
    }
    flags = fcntl(s->fd, F_GETFL, 0);
    if (flags >= 0)
        fcntl(s->fd, F_SETFL, flags | O_NONBLOCK);
    ttype = opts->terminal_type && opts->terminal_type[0] ? opts->terminal_type : "xterm-256color";
    strncpy(s->ttype, ttype, sizeof s->ttype - 1);
    s->tn = telnetty_create(on_telnet_event, s);
    if (!s->tn) {
        close(s->fd);
        free(s);
        return NULL;
    }
    s->naws_enabled = opts->enable_naws;
    if (s->naws_enabled &&
        (telnetty_set_option_support(s->tn, TELNETTY_TELOPT_NAWS, 1, 0) ||
         telnetty_send_option(s->tn, TELNETTY_WILL, TELNETTY_TELOPT_NAWS))) {
        esc_telnet_close(s);
        return NULL;
    }
    telnetty_enable_ttype(s->tn, 64);
#ifdef ESC_HAVE_ZLIB
    if (opts->enable_mccp2 && telnetty_enable_mccp2(s->tn, 6) != 0) {
        telnetty_destroy(s->tn);
        close(s->fd);
        free(s);
        return NULL;
    }
#endif
    (void)drain_out(s);
    return s;
}

void esc_telnet_close(esc_telnet_session *s) {
    if (!s)
        return;
    if (s->tn)
        telnetty_destroy(s->tn);
    if (s->fd >= 0)
        close(s->fd);
    free(s);
}

static void send_pending_naws(esc_telnet_session *s) {
    if (!s->naws_pending || s->dead ||
        telnetty_get_option_state(s->tn, TELNETTY_TELOPT_NAWS, true) != TELNETTY_Q_YES)
        return;
    if (telnetty_send_window_size(s->tn, s->naws_cols, s->naws_rows) == 0)
        s->naws_pending = false;
}

bool esc_telnet_pump(esc_telnet_session *s, esc_terminal *term) {
    uint8_t buf[8192];
    struct pollfd pfd;
    int nready;
    if (!s || s->dead || s->fd < 0)
        return false;
    s->feed = term;
    pfd.fd = s->fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    nready = poll(&pfd, 1, 0);
    if (nready < 0) {
        if (errno == EINTR) {
            s->feed = NULL;
            return !s->dead;
        }
        s->dead = true;
        s->feed = NULL;
        return false;
    }
    if (nready > 0 && (pfd.revents & POLLIN)) {
        for (;;) {
            ssize_t n = recv(s->fd, buf, sizeof buf, 0);
            if (n > 0) {
                telnetty_process(s->tn, buf, (size_t)n);
                continue;
            }
            if (n == 0) {
                s->dead = true;
                break;
            }
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            s->dead = true;
            break;
        }
    }
    if (pfd.revents & (POLLHUP | POLLERR | POLLNVAL))
        s->dead = true;
    send_pending_naws(s);
    (void)drain_out(s);
    s->feed = NULL;
    return !s->dead;
}

void esc_telnet_notify_resize(esc_telnet_session *s, int32_t cols, int32_t rows) {
    if (!s || s->dead || !s->tn)
        return;
    if (cols < 1)
        cols = 1;
    if (rows < 1)
        rows = 1;
    if (cols > 65535)
        cols = 65535;
    if (rows > 65535)
        rows = 65535;
    if (!s->naws_enabled) return;
    s->naws_cols = (uint16_t)cols;
    s->naws_rows = (uint16_t)rows;
    s->naws_pending = true;
    send_pending_naws(s);
    (void)drain_out(s);
}

void esc_telnet_send(esc_telnet_session *s, const uint8_t *data, size_t len) {
    if (!s || s->dead || !s->tn || !data || len == 0)
        return;
    telnetty_send(s->tn, data, len);
    (void)drain_out(s);
}
