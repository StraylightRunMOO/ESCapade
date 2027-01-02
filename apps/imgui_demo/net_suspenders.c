/* One dedicated owner for the native Telnetty codec and Suspenders runtime.
 * The GUI only publishes input + resize commands under the mutex. Socket
 * reads and writes use separate, pinned coroutines; the stable Telnetty
 * drain view remains owned by the writer across suspension. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "memento.h"
#define SUSPENDERS_IMPLEMENTATION
#include "suspenders.h"
#define TELNETTY_IMPLEMENTATION
#define TELNETTY_OPTIONS_IMPLEMENTATION
#include "net.h"
#include "telnetty_core.h"
#include "telnetty_options.h"
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    ESC_INPUT_CAP = 1024 * 1024,
    ESC_WIRE_CAP = TELNETTY_MAX_BUFFER_SIZE,
    ESC_WIRE_RESERVE = 8 * 1024,
    ESC_INPUT_CHUNK = 16 * 1024,
    ESC_PUMP_MS = 1
};
#define ESC_DIAL_TIMEOUT_NS UINT64_C(10000000000)
#define ESC_WRITE_TIMEOUT_NS UINT64_C(15000000000)

struct net_session {
    suspenders_hose_t socket;
    pthread_t thread;
    pthread_mutex_t lock;
    _Atomic bool stop;
    uint8_t *pending;
    size_t pending_head, pending_len;
    uint32_t pending_size;
    bool resize_pending;
    telnetty_context_t *telnet;
    net_on_bytes_fn callback;
    void *user;
    char uri[300];
    /* Owner-thread only. Clear coroutine pointers before returning so
     * the host never cancels a completed/freed coroutine. */
    suspenders_cr_t *reader, *writer;
    bool connected;
};

static pthread_mutex_t esc_runtime_lock = PTHREAD_MUTEX_INITIALIZER;
static bool esc_runtime_active;

static void esc_net_event(telnetty_context_t *ctx, telnetty_event_type_t kind,
                          const telnetty_event_data_union_t *ev, void *user) {
    (void)ctx;
    net_session *s = user;
    if (kind == TELNETTY_EVENT_DATA && ev && s->callback)
        s->callback(ev->data.data, ev->data.length, s->user);
}

static void esc_net_reader(void *arg) {
    net_session *s = arg;
    if (!atomic_load(&s->stop) &&
        suspenders_hose_dial_dl(&s->socket, s->uri,
                              suspenders_now_ns() + ESC_DIAL_TIMEOUT_NS)) {
        s->connected = true;
        /* Client side of NAWS: offer WILL, accept DO; never use the
         * server-side telnetty_enable_naws() helper (which sends DO). */
        if (telnetty_set_option_support(s->telnet, TELNETTY_TELOPT_NAWS, 1, 0) ||
            telnetty_send_option(s->telnet, TELNETTY_WILL, TELNETTY_TELOPT_NAWS))
            atomic_store(&s->stop, true);
        uint8_t bytes[8192];
        while (!atomic_load(&s->stop)) {
            ssize_t n = suspenders_hose_read(&s->socket, bytes, sizeof bytes);
            if (n <= 0)
                break;
            /* No input replay on parser failure: TELNET is stateful. */
            if (telnetty_process(s->telnet, bytes, (size_t)n) != n ||
                telnetty_output_failed(s->telnet))
                break;
        }
    }
    s->reader = NULL;
    atomic_store(&s->stop, true);
}

static void esc_net_writer(void *arg) {
    net_session *s = arg;
    /* One active drain coroutine. Acknowledge only positive write_some
     * prefixes, reacquiring the current view after each acknowledgement. */
    while (!atomic_load(&s->stop)) {
        telnetty_output_view_t view;
        int acquired = telnetty_output_acquire(s->telnet, &view);
        if (!acquired)
            break;
        if (acquired < 0) {
            atomic_store(&s->stop, true);
            break;
        }
        ssize_t n = suspenders_hose_write_some_dl(&s->socket, view.data, view.length,
                           suspenders_now_ns() + ESC_WRITE_TIMEOUT_NS);
        if (n <= 0 || (size_t)n > view.length ||
            telnetty_output_consume(s->telnet, &view, (size_t)n)) {
            atomic_store(&s->stop, true);
            break;
        }
        /* Only the owner can mutate the codec. Give the reader and host
         * pump a chance even if the socket accepts writes immediately. */
        suspenders_yield();
    }
    s->writer = NULL;
}

/* A bounded prefix is admitted atomically by the codec. WOULD_BLOCK leaves
 * the application ring untouched. The mutex never spans a yielding call. */
static void esc_net_admit(net_session *s) {
    pthread_mutex_lock(&s->lock);
    if (s->pending_len) {
        size_t n = s->pending_len;
        size_t contiguous = ESC_INPUT_CAP - s->pending_head;
        if (n > contiguous) n = contiguous;
        if (n > ESC_INPUT_CHUNK) n = ESC_INPUT_CHUNK;
        telnetty_output_result_t r =
            telnetty_output_send(s->telnet, s->pending + s->pending_head, n);
        if (r.status == TELNETTY_OUTPUT_OK) {
            s->pending_head = (s->pending_head + n) % ESC_INPUT_CAP;
            s->pending_len -= n;
        } else if (r.status != TELNETTY_OUTPUT_WOULD_BLOCK) {
            atomic_store(&s->stop, true);
        }
    }
    if (s->resize_pending &&
        telnetty_get_option_state(s->telnet, TELNETTY_TELOPT_NAWS, true) == TELNETTY_Q_YES) {
        uint32_t size = s->pending_size;
        uint8_t payload[4] = {(uint8_t)(size >> 24), (uint8_t)(size >> 16),
                              (uint8_t)(size >> 8), (uint8_t)size};
        telnetty_output_result_t r = telnetty_output_send_sb(
            s->telnet, TELNETTY_TELOPT_NAWS, payload, sizeof payload, TELNETTY_OUTPUT_PROTOCOL);
        if (r.status == TELNETTY_OUTPUT_OK)
            s->resize_pending = false;
        else if (r.status != TELNETTY_OUTPUT_WOULD_BLOCK)
            atomic_store(&s->stop, true);
    }
    pthread_mutex_unlock(&s->lock);
}

static void *esc_net_worker(void *arg) {
    net_session *s = arg;
    /* Suspenders now reports initialization errors and falls back to poll
     * on hosts without usable io_uring. No private scheduler patch/probe. */
    if (suspenders_init(1, 128) != SUSPENDERS_OK)
        goto closed;
    suspenders_hose_init(&s->socket, NULL);
    if (telnetty_output_enable(s->telnet, ESC_WIRE_CAP, ESC_INPUT_CHUNK) ||
        telnetty_output_flow_configure(s->telnet, ESC_WIRE_RESERVE,
                                      ESC_WIRE_CAP - ESC_WIRE_RESERVE,
                                      ESC_WIRE_CAP / 2, NULL, NULL) ||
        telnetty_output_set_stall_timeout(s->telnet, 15000))
        goto shutdown_runtime;
    s->reader = suspenders_spawn_local(esc_net_reader, s, SUSPENDERS_QOS_HIGH);
    if (!s->reader)
        goto shutdown_runtime;
    bool cancel_sent = false;
    while (s->reader || s->writer) {
        if (!atomic_load(&s->stop) && s->connected) {
            telnetty_tick(s->telnet, suspenders_now_ns() / UINT64_C(1000000));
            if (telnetty_output_failed(s->telnet))
                atomic_store(&s->stop, true);
            else {
                esc_net_admit(s);
                if (!atomic_load(&s->stop) && !s->writer &&
                    telnetty_output_pending(s->telnet)) {
                    s->writer = suspenders_spawn_local(esc_net_writer, s, SUSPENDERS_QOS_NORMAL);
                    if (!s->writer)
                        atomic_store(&s->stop, true);
                }
            }
        }
        if (atomic_load(&s->stop) && !cancel_sent) {
            cancel_sent = true;
            if (s->reader) (void)suspenders_cancel(s->reader);
            if (s->writer) (void)suspenders_cancel(s->writer);
            if (s->connected) (void)suspenders_hose_shutdown(&s->socket, SHUT_RDWR);
        }
        (void)suspenders_pump(ESC_PUMP_MS);
    }
shutdown_runtime:
    /* Neither borrower remains before the socket is closed. Shutdown
     * reclaims runtime-owned coroutine and scheduler storage. */
    suspenders_hose_close(&s->socket);
    suspenders_shutdown();
closed:
    atomic_store(&s->stop, true);
    if (s->callback)
        s->callback(NULL, 0, s->user);
    return NULL;
}

net_session *net_open(const char *uri, net_on_bytes_fn cb, void *user) {
    if (!uri || strncmp(uri, "tcp://", 6))
        return NULL;
    const char *colon = strrchr(uri + 6, ':');
    if (!colon || colon == uri + 6 || !colon[1])
        return NULL;
    char *end = NULL;
    errno = 0;
    unsigned long port = strtoul(colon + 1, &end, 10);
    if (errno || !end || *end || !port || port > 65535)
        return NULL;
    pthread_mutex_lock(&esc_runtime_lock);
    if (esc_runtime_active) {
        pthread_mutex_unlock(&esc_runtime_lock);
        return NULL;
    }
    char host[256];
    size_t len = (size_t)(colon - (uri + 6));
    if (len >= sizeof host) {
        pthread_mutex_unlock(&esc_runtime_lock);
        return NULL;
    }
    memcpy(host, uri + 6, len);
    host[len] = 0;
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICSERV;
    if (getaddrinfo(host, colon + 1, &hints, &res)) {
        pthread_mutex_unlock(&esc_runtime_lock);
        return NULL;
    }
    char address[INET_ADDRSTRLEN];
    bool resolved = res && res->ai_addrlen >= sizeof(struct sockaddr_in) &&
                    inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr,
                              address, sizeof address) != NULL;
    if (res) freeaddrinfo(res);
    if (!resolved) {
        pthread_mutex_unlock(&esc_runtime_lock);
        return NULL;
    }
    net_session *s = calloc(1, sizeof *s);
    if (!s) {
        pthread_mutex_unlock(&esc_runtime_lock);
        return NULL;
    }
    atomic_init(&s->stop, false);
    snprintf(s->uri, sizeof s->uri, "tcp://%s:%lu", address, port);
    s->callback = cb;
    s->user = user;
    s->pending = malloc(ESC_INPUT_CAP);
    if (!s->pending || pthread_mutex_init(&s->lock, NULL)) {
        free(s->pending);
        free(s);
        pthread_mutex_unlock(&esc_runtime_lock);
        return NULL;
    }
    s->telnet = telnetty_create(esc_net_event, s);
    if (!s->telnet || pthread_create(&s->thread, NULL, esc_net_worker, s)) {
        if (s->telnet)
            telnetty_destroy(s->telnet);
        pthread_mutex_destroy(&s->lock);
        free(s->pending);
        free(s);
        s = NULL;
    }
    if (s)
        esc_runtime_active = true;
    pthread_mutex_unlock(&esc_runtime_lock);
    return s;
}

void net_send(net_session *s, const uint8_t *data, size_t len) {
    if (!s || !data || !len || atomic_load(&s->stop))
        return;
    pthread_mutex_lock(&s->lock);
    if (!atomic_load(&s->stop)) {
        if (len > ESC_INPUT_CAP - s->pending_len) {
            /* The legacy void API cannot report a partial admission.
             * Fail the session rather than silently discard keystrokes. */
            atomic_store(&s->stop, true);
        } else {
            size_t tail = (s->pending_head + s->pending_len) % ESC_INPUT_CAP;
            size_t first = ESC_INPUT_CAP - tail;
            if (first > len) first = len;
            memcpy(s->pending + tail, data, first);
            memcpy(s->pending, data + first, len - first);
            s->pending_len += len;
        }
    }
    pthread_mutex_unlock(&s->lock);
}

void net_resize(net_session *s, uint16_t cols, uint16_t rows) {
    if (s && !atomic_load(&s->stop)) {
        pthread_mutex_lock(&s->lock);
        s->pending_size = ((uint32_t)cols << 16) | rows;
        s->resize_pending = true;
        pthread_mutex_unlock(&s->lock);
    }
}

void net_close(net_session *s) {
    if (!s)
        return;
    atomic_store(&s->stop, true);
    pthread_join(s->thread, NULL);
    telnetty_destroy(s->telnet);
    free(s->pending);
    pthread_mutex_destroy(&s->lock);
    free(s);
    pthread_mutex_lock(&esc_runtime_lock);
    esc_runtime_active = false;
    pthread_mutex_unlock(&esc_runtime_lock);
}

const char *net_backend_name(void) { return "suspenders"; }
void net_pump(void) {}

