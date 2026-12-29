#ifndef CCLASH_ANDROID_CALLBACK_H
#define CCLASH_ANDROID_CALLBACK_H

#include <stdlib.h>

// cclash_protect_fn is called for every outbound socket fd to exempt it from VPN routing.
// Returns non-zero on success, 0 on failure.
typedef int (*cclash_protect_fn)(int fd);

// cclash_pkg_resolver_fn resolves the Android package name owning a connection tuple.
// Returns a newly allocated NUL-terminated UTF-8 string (freed by Go via free()), or NULL.
typedef char* (*cclash_pkg_resolver_fn)(
    int protocol,
    const char* src_ip,
    int src_port,
    const char* dst_ip,
    int dst_port,
    int uid
);

static inline int cclash_call_protect(cclash_protect_fn fn, int fd) {
    if (fn == NULL) {
        return 1;
    }
    return fn(fd);
}

static inline char* cclash_call_pkg_resolver(
    cclash_pkg_resolver_fn fn,
    int protocol,
    const char* src_ip,
    int src_port,
    const char* dst_ip,
    int dst_port,
    int uid
) {
    if (fn == NULL) {
        return NULL;
    }
    return fn(protocol, src_ip, src_port, dst_ip, dst_port, uid);
}

#endif
