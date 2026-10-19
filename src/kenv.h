/*
 * The kernel environment: src/kenv.c.
 */

#ifndef _EFIBOOT_KENV_H
#define _EFIBOOT_KENV_H

void		kenv_set(const char *, const char *, const char *);
void		kenv_setn(const char *, size_t, const char *, size_t,
		    const char *);
const char	*kenv_get(const char *);
bool		kenv_unset(const char *);
size_t		kenv_emit(char *, size_t);

void		command_set(char *);
void		command_unset(char *);
void		command_show(char *);

#endif /* !_EFIBOOT_KENV_H */
