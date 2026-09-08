#ifndef VIBEOS_DOOM_RUNTIME_H
#define VIBEOS_DOOM_RUNTIME_H
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

typedef long ssize_t;
typedef unsigned mode_t;
typedef long off_t;
typedef long time_t;
typedef struct DoomFile FILE;
extern FILE *stdin, *stdout, *stderr;
extern int errno;
#define ENOENT 2
#define EIO 5
#define ENOMEM 12
#define EACCES 13
#define EINVAL 22
#define EISDIR 21
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define F_OK 0
#define R_OK 4
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 64
#define O_TRUNC 512
#define PATH_MAX 256
#define PRIx64 "llx"
#define PRIu64 "llu"
#define assert(expr) ((expr) ? (void)0 : doom_assert_fail(#expr, __FILE__, __LINE__))

void doom_assert_fail(const char *, const char *, int) __attribute__((noreturn));
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *memchr(const void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
char *strcat(char *, const char *);
char *strncat(char *, const char *, size_t);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
int strcasecmp(const char *, const char *);
int strncasecmp(const char *, const char *, size_t);
char *strchr(const char *, int);
char *strrchr(const char *, int);
char *strstr(const char *, const char *);
char *strdup(const char *);
char *strerror(int);
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
int abs(int);
int atoi(const char *);
long strtol(const char *, char **, int);
unsigned long strtoul(const char *, char **, int);
double atof(const char *);
int rand(void);
void srand(unsigned);
char *getenv(const char *);
int system(const char *);
void exit(int) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));
int atexit(void (*)(void));
void qsort(void *, size_t, size_t, int (*)(const void *, const void *));
int isspace(int);
int isdigit(int);
int isalpha(int);
int isalnum(int);
int isprint(int);
int isupper(int);
int islower(int);
int toupper(int);
int tolower(int);
FILE *fopen(const char *, const char *);
int fclose(FILE *);
size_t fread(void *, size_t, size_t, FILE *);
size_t fwrite(const void *, size_t, size_t, FILE *);
int fseek(FILE *, long, int);
long ftell(FILE *);
int fflush(FILE *);
int feof(FILE *);
int ferror(FILE *);
int fgetc(FILE *);
int getc(FILE *);
int getchar(void);
int fputc(int, FILE *);
int putc(int, FILE *);
int putchar(int);
int puts(const char *);
int fputs(const char *, FILE *);
char *fgets(char *, int, FILE *);
int printf(const char *, ...);
int fprintf(FILE *, const char *, ...);
int vprintf(const char *, va_list);
int vfprintf(FILE *, const char *, va_list);
int snprintf(char *, size_t, const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list);
int sprintf(char *, const char *, ...);
int sscanf(const char *, const char *, ...);
int fscanf(FILE *, const char *, ...);
int remove(const char *);
int rename(const char *, const char *);
int mkdir(const char *, mode_t);
int access(const char *, int);
int fileno(FILE *);
int isatty(int);
int usleep(unsigned);
int getpid(void);
double fabs(double);
double atan(double);
void doom_runtime_init(void);
void doom_runtime_escape(int) __attribute__((noreturn));
int doom_runtime_has_wad(void);
const char *doom_runtime_wad_name(void);
#endif
