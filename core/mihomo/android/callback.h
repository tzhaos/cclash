#ifndef CCLASH_ANDROID_CALLBACK_H
#define CCLASH_ANDROID_CALLBACK_H

#include <stdlib.h>

int cclash_call_protect(int fd);
// Returns a newly allocated package name, freed by the Go caller.
char* cclash_call_pkg_resolver(int protocol, const char* src_ip, int src_port,
                               const char* dst_ip, int dst_port, int uid);

#endif
