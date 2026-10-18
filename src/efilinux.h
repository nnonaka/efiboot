/*
 * Linux/x86-64 boot support.
 */

#ifndef _EFILINUX_H
#define _EFILINUX_H

bool	exec_linux_probe(const char *);
int	exec_linux(const char *, const char *);

/* src/linux_tramp.S */
void	linux_tramp(void *, void *) __dead;

#endif /* !_EFILINUX_H */
