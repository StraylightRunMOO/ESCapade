/*
 * escapade_telnet.h — optional Telnetty TCP client helpers.
 *
 * Built only when ESC_BUILD_TELNET=ON (native Unix default). The terminal
 * core stays transport-agnostic; link ESCapade::telnet for these symbols.
 * Sessions are single-threaded: serialize every call on the creating thread.
 * WASM builds omit this header.
 */
#ifndef ESCAPADE_TELNET_H
#define ESCAPADE_TELNET_H

#include "escapade.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct esc_telnet_session esc_telnet_session;

typedef struct {
    const char* host;
    uint16_t    port;
    const char* terminal_type;   /* default "xterm-256color" */
    bool        enable_naws;
    bool        enable_mccp2;
} esc_telnet_opts;

ESC_API void esc_telnet_opts_default(esc_telnet_opts *out);

ESC_API esc_telnet_session* esc_telnet_open(const esc_telnet_opts* opts);
ESC_API void               esc_telnet_close(esc_telnet_session* s);

/* Pumps the socket once: reads bytes, dispatches IAC, forwards application
 * data into the attached terminal via esc_terminal_write. Returns false on
 * connection close or fatal error. */
ESC_API bool esc_telnet_pump(esc_telnet_session* s, esc_terminal* term);

/* Called when the user resizes the host window — emits a NAWS subneg. */
ESC_API void esc_telnet_notify_resize(esc_telnet_session* s,
                                          int32_t cols, int32_t rows);

/* Forwards keystrokes to the remote side. */
ESC_API void esc_telnet_send(esc_telnet_session* s,
                                 const uint8_t* data, size_t len);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ESCAPADE_TELNET_H */
