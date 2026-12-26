/* Freestanding services for the GPL DOOM engine. No host operating system. */
#include "runtime.h"
#include "platform.h"

int errno;
void *memcpy(void *d, const void *s, size_t n)
{
    void *r = d;
    __asm__ volatile("cld; rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
void *memset(void *d, int c, size_t n)
{
    void *r = d;
    __asm__ volatile("cld; rep stosb" : "+D"(d), "+c"(n) : "a"((unsigned char)c) : "memory");
    return r;
}
void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    if (a > b && a < b + n)
    {
        while (n)
        {
            --n;
            a[n] = b[n];
        }
        return d;
    }
    return memcpy(d, s, n);
}
void *memchr(const void *p, int c, size_t n)
{
    const unsigned char *s = p;
    while (n--)
    {
        if (*s == (unsigned char)c)
            return (void *)s;
        s++;
    }
    return NULL;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    while (n--)
    {
        if (*x != *y)
            return *x - *y;
        x++;
        y++;
    }
    return 0;
}
size_t strlen(const char *s)
{
    const char *p = s;
    while (*p)
        p++;
    return p - s;
}
char *strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}
char *strncpy(char *d, const char *s, size_t n)
{
    char *r = d;
    while (n && *s)
    {
        *d++ = *s++;
        n--;
    }
    while (n--)
        *d++ = 0;
    return r;
}
char *strcat(char *d, const char *s)
{
    strcpy(d + strlen(d), s);
    return d;
}
char *strncat(char *d, const char *s, size_t n)
{
    char *p = d + strlen(d);
    while (n-- && *s)
        *p++ = *s++;
    *p = 0;
    return d;
}
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
    {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n)
{
    while (n && *a && *a == *b)
    {
        a++;
        b++;
        n--;
    }
    return n ? (unsigned char)*a - (unsigned char)*b : 0;
}
int tolower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}
int toupper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}
int strcasecmp(const char *a, const char *b)
{
    while (*a && tolower(*a) == tolower(*b))
    {
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}
int strncasecmp(const char *a, const char *b, size_t n)
{
    while (n && *a && tolower(*a) == tolower(*b))
    {
        a++;
        b++;
        n--;
    }
    return n ? tolower((unsigned char)*a) - tolower((unsigned char)*b) : 0;
}
char *strchr(const char *s, int c)
{
    do
    {
        if (*s == (char)c)
            return (char *)s;
    } while (*s++);
    return NULL;
}
char *strrchr(const char *s, int c)
{
    const char *r = NULL;
    do
    {
        if (*s == (char)c)
            r = s;
    } while (*s++);
    return (char *)r;
}
char *strstr(const char *s, const char *n)
{
    size_t len = strlen(n);
    do
    {
        if (!strncmp(s, n, len))
            return (char *)s;
    } while (*s++);
    return NULL;
}
char *strerror(int e)
{
    (void)e;
    return "DOOM storage error";
}
int isspace(int c)
{
    return c == ' ' || (c >= 9 && c <= 13);
}
int isdigit(int c)
{
    return c >= '0' && c <= '9';
}
int islower(int c)
{
    return c >= 'a' && c <= 'z';
}
int isupper(int c)
{
    return c >= 'A' && c <= 'Z';
}
int isalpha(int c)
{
    return islower(c) || isupper(c);
}
int isalnum(int c)
{
    return isalpha(c) || isdigit(c);
}
int isprint(int c)
{
    return c >= 32 && c < 127;
}
int abs(int n)
{
    return n < 0 ? -n : n;
}

/* Coalescing allocator. DOOM owns this reserved 64 MiB physical memory range. */
typedef struct Block
{
    unsigned size, available;
    struct Block *next, *prev;
} Block;
static Block *heap;
static unsigned heap_used;
unsigned doom_heap_used(void)
{
    return heap_used;
}
void *malloc(size_t n)
{
    Block *b;
    if (!n)
        n = 1;
    if (n > DOOM_HEAP_SIZE - 32)
        return NULL;
    n = (n + 15) & ~15u;
    for (b = heap; b; b = b->next)
    {
        if (!b->available || b->size < n)
            continue;
        if (b->size >= n + sizeof(Block) + 16)
        {
            Block *next = (Block *)((char *)(b + 1) + n);
            next->size = b->size - n - sizeof(Block);
            next->available = 1;
            next->next = b->next;
            next->prev = b;
            if (next->next)
                next->next->prev = next;
            b->next = next;
            b->size = n;
        }
        b->available = 0;
        heap_used += b->size;
        return b + 1;
    }
    errno = ENOMEM;
    return NULL;
}
void free(void *p)
{
    Block *b;
    if (!p)
        return;
    b = (Block *)p - 1;
    if (b->available)
        return;
    heap_used -= b->size;
    b->available = 1;
    if (b->next && b->next->available)
    {
        Block *n = b->next;
        b->size += sizeof(Block) + n->size;
        b->next = n->next;
        if (b->next)
            b->next->prev = b;
    }
    if (b->prev && b->prev->available)
    {
        Block *v = b->prev;
        v->size += sizeof(Block) + b->size;
        v->next = b->next;
        if (v->next)
            v->next->prev = v;
    }
}
void *calloc(size_t n, size_t s)
{
    void *p;
    if (s && n > UINT_MAX / s)
        return NULL;
    p = malloc(n * s);
    if (p)
        memset(p, 0, n * s);
    return p;
}
void *realloc(void *p, size_t n)
{
    void *q;
    Block *b;
    if (!p)
        return malloc(n);
    if (!n)
    {
        free(p);
        return NULL;
    }
    b = (Block *)p - 1;
    if (b->size >= n)
        return p;
    q = malloc(n);
    if (q)
    {
        memcpy(q, p, b->size);
        free(p);
    }
    return q;
}
char *strdup(const char *s)
{
    char *p = malloc(strlen(s) + 1);
    if (p)
        strcpy(p, s);
    return p;
}
unsigned long strtoul(const char *s, char **end, int base)
{
    const char *start = s;
    unsigned long v = 0;
    int neg = 0, any = 0;
    while (isspace(*s))
        s++;
    if (*s == '-' || *s == '+')
        neg = *s++ == '-';
    if ((base == 0 || base == 16) && s[0] == '0' && tolower(s[1]) == 'x')
    {
        base = 16;
        s += 2;
    }
    if (!base)
        base = *s == '0' ? 8 : 10;
    while (*s)
    {
        int d = isdigit(*s) ? *s - '0' : tolower(*s) - 'a' + 10;
        if (d < 0 || d >= base)
            break;
        v = v * base + d;
        s++;
        any = 1;
    }
    if (end)
        *end = (char *)(any ? s : start);
    return neg ? 0 - v : v;
}
long strtol(const char *s, char **e, int b)
{
    return (long)strtoul(s, e, b);
}
int atoi(const char *s)
{
    return (int)strtol(s, NULL, 10);
}
double atof(const char *s)
{
    double v = 0, p = .1;
    int sign = 1;
    while (isspace(*s))
        s++;
    if (*s == '-')
    {
        sign = -1;
        s++;
    }
    else if (*s == '+')
        s++;
    while (isdigit(*s))
        v = v * 10 + *s++ - '0';
    if (*s == '.')
    {
        s++;
        while (isdigit(*s))
        {
            v += (*s++ - '0') * p;
            p *= .1;
        }
    }
    return v * sign;
}
static unsigned random_state = 1;
int rand(void)
{
    random_state = random_state * 1103515245u + 12345;
    return (random_state >> 16) & 32767;
}
void srand(unsigned s)
{
    random_state = s;
}
char *getenv(const char *name)
{
    (void)name;
    return NULL;
}
int system(const char *s)
{
    (void)s;
    return -1;
}
int atexit(void (*f)(void))
{
    (void)f;
    return 0;
}
void exit(int n)
{
    doom_runtime_escape(n);
}
void abort(void)
{
    doom_runtime_escape(-1);
}
void doom_assert_fail(const char *expr, const char *file, int line)
{
    printf("Assertion %s at %s:%d\n", expr, file, line);
    abort();
}
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    unsigned char *b = base;
    size_t gap, i, j, k;
    for (gap = n / 2; gap; gap /= 2)
        for (i = gap; i < n; i++)
            for (j = i; j >= gap && cmp(b + (j - gap) * size, b + j * size) > 0; j -= gap)
                for (k = 0; k < size; k++)
                {
                    unsigned char t = b[(j - gap) * size + k];
                    b[(j - gap) * size + k] = b[j * size + k];
                    b[j * size + k] = t;
                }
}
double fabs(double x)
{
    return x < 0 ? -x : x;
}
double atan(double x)
{
    double r;
    __asm__("fldl %1; fld1; fpatan; fstpl %0" : "=m"(r) : "m"(x) : "st");
    return r;
}

/* Read-only IWAD plus a persistent 16-slot save/config store on the boot disk. */
#define SAVE_COUNT 16
#define SAVE_SECTORS 512u
#define SAVE_CAPACITY (SAVE_SECTORS * 512u)
struct SaveEntry
{
    unsigned used, size;
    char name[56];
};
static struct SaveEntry saves[SAVE_COUNT];
static unsigned char *save_buffers[SAVE_COUNT];
static unsigned wad_size, wad_lba;
#define WAD_CACHE_SECTORS 16u
static unsigned cached_wad_sector, cached_wad_count;
static unsigned char wad_cache[WAD_CACHE_SECTORS * 512];
static char wad_name[32];
struct DoomFile
{
    unsigned used, kind, pos, size, slot, writable, error;
};
static FILE handles[24], std_handles[3];
FILE *stdin = &std_handles[0], *stdout = &std_handles[1], *stderr = &std_handles[2];
static unsigned char disk_sector[512];
static const char *basename_of(const char *s)
{
    const char *p = strrchr(s, '/');
    return p ? p + 1 : s;
}
int doom_runtime_has_wad(void)
{
    return wad_size != 0;
}
const char *doom_runtime_wad_name(void)
{
    return wad_name;
}
static int sync_directory(void)
{
    unsigned char header[512];
    memset(header, 0, 512);
    memcpy(header, "VIBESAV1", 8);
    if (!doom_platform_write_sector(DOOM_SAVE_LBA, header))
        return 0;
    return doom_platform_write_sector(DOOM_SAVE_LBA + 1, saves) &&
           doom_platform_write_sector(DOOM_SAVE_LBA + 2, (char *)saves + 512);
}
void doom_runtime_init(void)
{
    unsigned i;
    cached_wad_count = 0;
    heap = (Block *)DOOM_HEAP_START;
    heap->size = DOOM_HEAP_SIZE - sizeof(Block);
    heap->available = 1;
    heap->prev = heap->next = NULL;
    heap_used = 0;
    for (i = 0; i < 3; i++)
    {
        std_handles[i].used = 1;
        std_handles[i].kind = 3;
    }
    if (doom_platform_read_sector(DOOM_WAD_HEADER_LBA, disk_sector) &&
        !memcmp(disk_sector, "VIBEWAD1", 8))
    {
        unsigned *v = (unsigned *)disk_sector;
        wad_size = v[2];
        wad_lba = v[3];
        memcpy(wad_name, disk_sector + 16, 31);
        wad_name[31] = 0;
        if (wad_size < 12 || wad_size > 64u * 1024 * 1024 || wad_lba != DOOM_WAD_DATA_LBA ||
            !doom_platform_read_sector(wad_lba, disk_sector) || memcmp(disk_sector, "IWAD", 4))
            wad_size = 0;
    }
    if (doom_platform_read_sector(DOOM_SAVE_LBA, disk_sector) &&
        !memcmp(disk_sector, "VIBESAV1", 8))
    {
        if (!doom_platform_read_sector(DOOM_SAVE_LBA + 1, saves) ||
            !doom_platform_read_sector(DOOM_SAVE_LBA + 2, (char *)saves + 512))
            memset(saves, 0, sizeof(saves));
        for (i = 0; i < SAVE_COUNT; i++)
            if (saves[i].used != 1 || saves[i].size > SAVE_CAPACITY ||
                !memchr(saves[i].name, 0, 56))
                memset(&saves[i], 0, sizeof(saves[i]));
    }
}
static int load_save(unsigned slot)
{
    unsigned off;
    if (save_buffers[slot])
        return 1;
    save_buffers[slot] = calloc(1, SAVE_CAPACITY);
    if (!save_buffers[slot])
        return 0;
    for (off = 0; off < saves[slot].size; off += 512)
        if (!doom_platform_read_sector(DOOM_SAVE_LBA + 3 + slot * SAVE_SECTORS + off / 512,
                                       save_buffers[slot] + off))
        {
            free(save_buffers[slot]);
            save_buffers[slot] = NULL;
            return 0;
        }
    return 1;
}
FILE *fopen(const char *path, const char *mode)
{
    unsigned i, slot = SAVE_COUNT;
    int writing = strchr(mode, 'w') || strchr(mode, 'a');
    FILE *f = NULL;
    const char *name = basename_of(path);
    for (i = 0; i < 24; i++)
        if (!handles[i].used)
        {
            f = &handles[i];
            break;
        }
    if (!f)
        return NULL;
    memset(f, 0, sizeof(*f));
    if (wad_size && !strcasecmp(name, wad_name) && !writing)
    {
        f->used = 1;
        f->kind = 1;
        f->size = wad_size;
        return f;
    }
    for (i = 0; i < SAVE_COUNT; i++)
        if (saves[i].used && !strcmp(name, saves[i].name))
        {
            slot = i;
            break;
        }
    if (slot == SAVE_COUNT && writing)
        for (i = 0; i < SAVE_COUNT; i++)
            if (!saves[i].used)
            {
                slot = i;
                memset(&saves[i], 0, sizeof(saves[i]));
                saves[i].used = 1;
                strncpy(saves[i].name, name, 55);
                break;
            }
    if (slot == SAVE_COUNT)
    {
        errno = ENOENT;
        return NULL;
    }
    if (!load_save(slot))
    {
        errno = EIO;
        return NULL;
    }
    if (strchr(mode, 'w'))
        saves[slot].size = 0;
    f->used = 1;
    f->kind = 2;
    f->slot = slot;
    f->size = saves[slot].size;
    f->writable = writing;
    f->pos = strchr(mode, 'a') ? f->size : 0;
    return f;
}
int fflush(FILE *f)
{
    unsigned off;
    if (!f || f->kind != 2 || !f->writable)
        return 0;
    saves[f->slot].size = f->size;
    for (off = 0; off < f->size; off += 512)
        if (!doom_platform_write_sector(DOOM_SAVE_LBA + 3 + f->slot * SAVE_SECTORS + off / 512,
                                        save_buffers[f->slot] + off))
        {
            f->error = 1;
            return EOF;
        }
    if (!sync_directory())
    {
        f->error = 1;
        return EOF;
    }
    return 0;
}
int fclose(FILE *f)
{
    int r;
    if (!f)
        return EOF;
    r = fflush(f);
    if (f->kind != 3)
        f->used = 0;
    return r;
}
size_t fread(void *ptr, size_t size, size_t n, FILE *f)
{
    unsigned want, done = 0;
    unsigned char *out = ptr;
    if (!f || !size || n > UINT_MAX / size)
        return 0;
    want = size * n;
    if (f->pos >= f->size)
        return 0;
    if (want > f->size - f->pos)
        want = f->size - f->pos;
    while (done < want)
    {
        unsigned count = want - done;
        if (f->kind == 1)
        {
            unsigned sector = f->pos / 512;
            if (sector < cached_wad_sector || sector - cached_wad_sector >= cached_wad_count)
            {
                unsigned sectors = (wad_size + 511) / 512 - sector;
                if (sectors > WAD_CACHE_SECTORS) sectors = WAD_CACHE_SECTORS;
                cached_wad_count = 0;
                if (!doom_platform_read_sectors(wad_lba + sector, sectors, wad_cache))
                {
                    f->error = 1;
                    break;
                }
                cached_wad_sector = sector;
                cached_wad_count = sectors;
            }
            unsigned off = f->pos - cached_wad_sector * 512;
            unsigned available = cached_wad_count * 512 - off;
            if (count > available) count = available;
            memcpy(out + done, wad_cache + off, count);
        }
        else if (f->kind == 2)
            memcpy(out + done, save_buffers[f->slot] + f->pos, count);
        else
            break;
        f->pos += count;
        done += count;
    }
    return done / size;
}
size_t fwrite(const void *ptr, size_t size, size_t n, FILE *f)
{
    unsigned want;
    if (!f || !size || n > UINT_MAX / size)
        return 0;
    want = size * n;
    if (f->kind == 3)
    {
        const char *s = ptr;
        while (want--)
        {
            char b[2] = {*s++, 0};
            doom_platform_log(b);
        }
        return n;
    }
    if (f->kind != 2 || !f->writable)
        return 0;
    if (f->pos > SAVE_CAPACITY || want > SAVE_CAPACITY - f->pos)
    {
        f->error = 1;
        return 0;
    }
    memcpy(save_buffers[f->slot] + f->pos, ptr, want);
    f->pos += want;
    if (f->pos > f->size)
        f->size = f->pos;
    return n;
}
int fseek(FILE *f, long off, int whence)
{
    long pos;
    if (!f)
        return -1;
    pos = whence == SEEK_SET   ? off
          : whence == SEEK_CUR ? (long)f->pos + off
          : whence == SEEK_END ? (long)f->size + off
                               : -1;
    if (pos < 0)
        return -1;
    f->pos = (unsigned)pos;
    return 0;
}
long ftell(FILE *f)
{
    return f ? (long)f->pos : -1;
}
int feof(FILE *f)
{
    return !f || f->pos >= f->size;
}
int ferror(FILE *f)
{
    return !f || f->error;
}
int fgetc(FILE *f)
{
    unsigned char c;
    return fread(&c, 1, 1, f) == 1 ? c : EOF;
}
int getc(FILE *f)
{
    return fgetc(f);
}
int getchar(void)
{
    return EOF;
}
int fputc(int c, FILE *f)
{
    unsigned char b = c;
    return fwrite(&b, 1, 1, f) == 1 ? b : EOF;
}
int putc(int c, FILE *f)
{
    return fputc(c, f);
}
int putchar(int c)
{
    return fputc(c, stdout);
}
int fputs(const char *s, FILE *f)
{
    size_t n = strlen(s);
    return fwrite(s, 1, n, f) == n ? 0 : EOF;
}
int puts(const char *s)
{
    fputs(s, stdout);
    return putchar('\n');
}
char *fgets(char *s, int n, FILE *f)
{
    int i = 0, c;
    if (n < 1)
        return NULL;
    while (i < n - 1 && (c = fgetc(f)) != EOF)
    {
        s[i++] = c;
        if (c == '\n')
            break;
    }
    s[i] = 0;
    return i ? s : NULL;
}
int remove(const char *path)
{
    unsigned i;
    const char *name = basename_of(path);
    for (i = 0; i < SAVE_COUNT; i++)
        if (saves[i].used && !strcmp(name, saves[i].name))
        {
            memset(&saves[i], 0, sizeof(saves[i]));
            free(save_buffers[i]);
            save_buffers[i] = NULL;
            return sync_directory() ? 0 : -1;
        }
    return -1;
}
int rename(const char *from, const char *to)
{
    unsigned i;
    for (i = 0; i < SAVE_COUNT; i++)
        if (saves[i].used && !strcmp(basename_of(from), saves[i].name))
        {
            strncpy(saves[i].name, basename_of(to), 55);
            saves[i].name[55] = 0;
            return sync_directory() ? 0 : -1;
        }
    return -1;
}
int mkdir(const char *s, mode_t m)
{
    (void)s;
    (void)m;
    return 0;
}
int access(const char *s, int m)
{
    FILE *f;
    (void)m;
    f = fopen(s, "r");
    if (!f)
        return -1;
    fclose(f);
    return 0;
}
int fileno(FILE *f)
{
    return f == stderr ? 2 : f == stdout ? 1 : 0;
}
int isatty(int f)
{
    return f >= 0 && f < 3;
}
int getpid(void)
{
    return 1;
}
int usleep(unsigned n)
{
    unsigned start = doom_platform_ticks_ms();
    while (doom_platform_ticks_ms() - start < n / 1000)
        doom_platform_pump();
    return 0;
}

/* Bounded printf implementation: integers, strings, pointers and config floats. */
static void emit(char *out, size_t cap, size_t *count, char c)
{
    if (*count + 1 < cap)
        out[*count] = c;
    (*count)++;
}
int vsnprintf(char *out, size_t cap, const char *fmt, va_list ap)
{
    size_t count = 0;
    while (*fmt)
    {
        int left = 0, zero = 0, width = 0, precision = -1, lng = 0, negative = 0, base = 10,
            upper = 0;
        char temp[96];
        const char *s = temp;
        unsigned len = 0;
        unsigned long value;
        if (*fmt != '%')
        {
            emit(out, cap, &count, *fmt++);
            continue;
        }
        fmt++;
        if (*fmt == '%')
        {
            emit(out, cap, &count, *fmt++);
            continue;
        }
        while (*fmt == '-' || *fmt == '0' || *fmt == '+' || *fmt == ' ' || *fmt == '#')
        {
            if (*fmt == '-')
                left = 1;
            if (*fmt == '0')
                zero = 1;
            fmt++;
        }
        if (*fmt == '*')
        {
            width = va_arg(ap, int);
            fmt++;
        }
        else
            while (isdigit(*fmt))
                width = width * 10 + *fmt++ - '0';
        if (*fmt == '.')
        {
            fmt++;
            precision = 0;
            if (*fmt == '*')
            {
                precision = va_arg(ap, int);
                fmt++;
            }
            else
                while (isdigit(*fmt))
                    precision = precision * 10 + *fmt++ - '0';
        }
        while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z')
        {
            if (*fmt == 'l')
                lng++;
            fmt++;
        }
        switch (*fmt)
        {
        case 's':
            s = va_arg(ap, const char *);
            if (!s)
                s = "(null)";
            len = strlen(s);
            if (precision >= 0 && len > (unsigned)precision)
                len = precision;
            break;
        case 'c':
            temp[0] = (char)va_arg(ap, int);
            len = 1;
            break;
        case 'f':
        case 'g':
        {
            double d = va_arg(ap, double);
            unsigned whole, i, p = precision >= 0 ? (unsigned)precision : 6;
            char rev[24];
            if (d < 0)
            {
                negative = 1;
                d = -d;
            }
            whole = (unsigned)d;
            i = 0;
            do
            {
                rev[i++] = '0' + whole % 10;
                whole /= 10;
            } while (whole);
            if (negative)
                temp[len++] = '-';
            while (i)
                temp[len++] = rev[--i];
            if (p)
            {
                temp[len++] = '.';
                d -= (unsigned)d;
                if (p > 9)
                    p = 9;
                while (p--)
                {
                    d *= 10;
                    whole = (unsigned)d;
                    temp[len++] = '0' + whole;
                    d -= whole;
                }
            }
            break;
        }
        case 'd':
        case 'i':
        {
            long v = lng ? va_arg(ap, long) : va_arg(ap, int);
            negative = v < 0;
            value = negative ? 0u - (unsigned long)v : (unsigned long)v;
            goto number;
        }
        case 'x':
        case 'X':
        case 'p':
            base = 16;
            upper = *fmt == 'X';
            value = *fmt == 'p' ? (unsigned long)va_arg(ap, void *)
                    : lng       ? va_arg(ap, unsigned long)
                                : va_arg(ap, unsigned);
            goto number;
        case 'o':
            base = 8; /* fall through */
        case 'u':
            value = lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
        number:
            {
                char rev[96];
                unsigned i = 0;
                do
                {
                    unsigned digit = value % base;
                    rev[i++] = digit < 10 ? '0' + digit : (upper ? 'A' : 'a') + digit - 10;
                    value /= base;
                } while (value);
                if (negative)
                    temp[len++] = '-';
                while (precision > (int)i && i < 80)
                    rev[i++] = '0';
                while (i)
                    temp[len++] = rev[--i];
                break;
            }
        default:
            temp[0] = *fmt ? *fmt : '?';
            len = 1;
            break;
        }
        if (*fmt)
            fmt++;
        if (!left && zero && negative && s == temp && len)
        {
            emit(out, cap, &count, '-');
            s++;
            len--;
            width--;
        }
        if (!left)
        {
            while (width > (int)len)
            {
                emit(out, cap, &count, zero ? '0' : ' ');
                width--;
            }
        }
        for (unsigned i = 0; i < len; i++)
            emit(out, cap, &count, s[i]);
        if (left)
        {
            while (width-- > (int)len)
                emit(out, cap, &count, ' ');
        }
    }
    if (cap)
        out[count < cap ? count : cap - 1] = 0;
    return (int)count;
}
int snprintf(char *out, size_t n, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(out, n, fmt, ap);
    va_end(ap);
    return r;
}
int sprintf(char *out, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(out, UINT_MAX, fmt, ap);
    va_end(ap);
    return r;
}
int vfprintf(FILE *f, const char *fmt, va_list ap)
{
    char out[2048];
    int n = vsnprintf(out, sizeof(out), fmt, ap);
    fwrite(out, 1, n < (int)sizeof(out) ? n : sizeof(out) - 1, f);
    return n;
}
int fprintf(FILE *f, const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vfprintf(f, fmt, ap);
    va_end(ap);
    return n;
}
int vprintf(const char *fmt, va_list ap)
{
    return vfprintf(stdout, fmt, ap);
}
int printf(const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vprintf(fmt, ap);
    va_end(ap);
    return n;
}
static int scan(const char *s, const char *fmt, va_list ap)
{
    int count = 0;
    while (*fmt)
    {
        int width = 0;
        if (isspace(*fmt))
        {
            while (isspace(*s))
                s++;
            fmt++;
            continue;
        }
        if (*fmt != '%')
        {
            if (*s++ != *fmt++)
                break;
            continue;
        }
        fmt++;
        while (isdigit(*fmt))
            width = width * 10 + *fmt++ - '0';
        if (!width)
            width = INT_MAX;
        if (*fmt == 's')
        {
            char *d = va_arg(ap, char *);
            while (isspace(*s))
                s++;
            if (!*s)
                break;
            while (*s && !isspace(*s) && width--)
                *d++ = *s++;
            *d = 0;
            count++;
            fmt++;
        }
        else if (*fmt == '[')
        {
            char *d = va_arg(ap, char *);
            int invert = 0;
            const char *set;
            fmt++;
            if (*fmt == '^')
            {
                invert = 1;
                fmt++;
            }
            set = fmt;
            while (*fmt && *fmt != ']')
                fmt++;
            while (*s && width--)
            {
                const char *p;
                int found = 0;
                for (p = set; p < fmt; p++)
                    if (*p == *s)
                        found = 1;
                if (found == invert)
                    break;
                *d++ = *s++;
            }
            *d = 0;
            if (*fmt)
                fmt++;
            count++;
        }
        else if (strchr("diouxX", *fmt))
        {
            char *end;
            int b = *fmt == 'x' || *fmt == 'X' ? 16 : *fmt == 'o' ? 8 : *fmt == 'i' ? 0 : 10;
            long v = strtol(s, &end, b);
            if (end == s)
                break;
            *va_arg(ap, int *) = (int)v;
            s = end;
            fmt++;
            count++;
        }
        else
            break;
    }
    return count;
}
int sscanf(const char *s, const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = scan(s, fmt, ap);
    va_end(ap);
    return n;
}
int fscanf(FILE *f, const char *fmt, ...)
{
    char line[512];
    va_list ap;
    int n;
    if (!fgets(line, sizeof(line), f))
        return EOF;
    va_start(ap, fmt);
    n = scan(line, fmt, ap);
    va_end(ap);
    return n;
}

/* Compiler helper needed by the engine's fixed point division on i386. */
unsigned long long __udivdi3(unsigned long long numerator, unsigned long long denominator)
{
    unsigned long long quotient = 0, remainder = 0;
    int bit;
    if (!denominator)
        abort();
    /* Most renderer calls divide a 48-bit fixed point value by a 32-bit
       denominator, with a 32-bit result. Use i386 DIV directly in that case. */
    if (denominator <= UINT_MAX && (unsigned)(numerator >> 32) < denominator)
    {
        unsigned low = (unsigned)numerator, high = (unsigned)(numerator >> 32);
        unsigned divisor = (unsigned)denominator;
        __asm__("divl %2" : "+a"(low), "+d"(high) : "rm"(divisor));
        return low;
    }
    for (bit = 63; bit >= 0; bit--)
    {
        unsigned carry = (unsigned)(remainder >> 63);
        remainder = (remainder << 1) | ((numerator >> bit) & 1);
        if (carry || remainder >= denominator)
        {
            remainder -= denominator;
            quotient |= 1ULL << bit;
        }
    }
    return quotient;
}
long long __divdi3(long long numerator, long long denominator)
{
    unsigned long long n = (unsigned long long)numerator, d = (unsigned long long)denominator, q;
    int negative = (numerator < 0) != (denominator < 0);
    if (numerator < 0)
        n = 0 - n;
    if (denominator < 0)
        d = 0 - d;
    q = __udivdi3(n, d);
    return (long long)(negative ? 0 - q : q);
}
