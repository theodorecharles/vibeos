#ifndef VIBEOS_TLS_H
#define VIBEOS_TLS_H
#include <bearssl.h>
extern br_ssl_client_context tls_client;
const char *tls_start(const char *hostname);
const char *tls_error(void);
#endif
