#ifndef VIBEOS_HTTP_CODEC_H
#define VIBEOS_HTTP_CODEC_H
#include "net.h"
int web_codec_available(void);
const char *web_decode(struct web_response *response);
#endif
