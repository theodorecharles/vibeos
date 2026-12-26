#ifndef VIBEOS_DOCUMENT_H
#define VIBEOS_DOCUMENT_H
#include "net.h"
#define WEB_LINKS 128
#define WEB_FORMS 6
struct reader_form {
    unsigned start, end;
    char action[WEB_URL_MAX], name[48], value[128], hidden[192];
    int supported, has_text;
};
struct reader_link { unsigned start, end; char target[WEB_URL_MAX]; };
struct reader_document {
    char text[WEB_DATA_MAX + 1];
    unsigned size;
    int count, forms;
    struct reader_form form[WEB_FORMS];
    struct reader_link links[WEB_LINKS];
};
extern struct reader_document document;
void reader_parse(const unsigned char *source, unsigned size, int html);
int reader_address(const char *input, char out[WEB_URL_MAX]);
int reader_form_url(const char *base, const struct reader_form *form, const char *value, char out[WEB_URL_MAX]);
int reader_search_url(const char *query, char out[WEB_URL_MAX]);
int reader_resolve(const char *base, const char *relative, char out[WEB_URL_MAX]);
#endif
