#ifndef _EFIBOOT_LUA_STRING_H
#define _EFIBOOT_LUA_STRING_H

#include <sys/types.h>

/*
 * This tree keeps these in <lib/libkern/libkern.h>, which also declares
 * printf() and a good deal else that a Lua translation unit has no business
 * seeing.  The prototypes are standard, so declare them and have done.
 */
void	*memcpy(void *, const void *, size_t);
void	*memmove(void *, const void *, size_t);
void	*memset(void *, int, size_t);
int	 memcmp(const void *, const void *, size_t);
void	*memchr(const void *, int, size_t);

size_t	 strlen(const char *);
char	*strcpy(char *, const char *);
char	*strncpy(char *, const char *, size_t);
char	*strcat(char *, const char *);
int	 strcmp(const char *, const char *);
int	 strncmp(const char *, const char *, size_t);
char	*strchr(const char *, int);
char	*strrchr(const char *, int);
char	*strpbrk(const char *, const char *);
char	*strstr(const char *, const char *);
size_t	 strspn(const char *, const char *);
size_t	 strcspn(const char *, const char *);
char	*strerror(int);

/*
 * lstrlib.c uses strcoll for string comparison.  There is no locale here,
 * so it is strcmp.
 */
#define strcoll(a, b)	strcmp((a), (b))

#endif
