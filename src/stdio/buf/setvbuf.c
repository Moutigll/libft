/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Moutig <moutig-tan@proton.me>
 *
 * This file is part of hajlibc.
 * See LICENSE for the full license text.
 */

/**
 * @file setvbuf.c
 * @brief Set the buffering mode of a stream.
 * @Created: 2026/11/22 20:53:00 by Moutig
 * @Updated: 2026/11/29 18:20:54 by Moutig
 *
 * setvbuf() sets the buffering mode and, optionally, the buffer
 * itself. It must be called after fopen and before any I/O; a
 * second call returns EINVAL (POSIX leaves it undefined; glibc
 * accepts it, hajlibc rejects it). The F_SVB flag records the
 * first call and is cleared by freopen.
 *
 * The buffer can be:
 *   - NULL: stdio allocates one (or uses no buffer for _IONBF)
 *   - provided by the caller: stdio uses it, does not free it. Its
 *     first HAJ_UNGET bytes are the pushback area of ungetc, the
 *     rest is the buffer; a size of HAJ_UNGET or less is rejected
 *     with EINVAL (musl's rule)
 *
 * The new buffer is allocated before the old one is freed, so a
 * malloc failure leaves the stream untouched.
 *
 * _IONBF turns the stream unbuffered: every fwrite / fread goes
 * through the backend. The buffer (if any) is freed and the stream
 * keeps its pushback area in f->ungetArea.
 *
 * _IOFBF and _IOLBF set the mode; the buffer is used as given.
 * For _IOLBF, lbf is set to '\n' so that fwrite flushes on
 * newline.
 */

#include "../internal/stdioImpl.h"

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>

int	setvbuf(FILE *f, char *buf, int mode, size_t size)
{
	unsigned char	*newBuf;
	size_t			newSize;
	unsigned		newFlags;

	if (f == NULL || (mode != _IOFBF && mode != _IOLBF && mode != _IONBF)
		|| (mode != _IONBF && buf != NULL && size <= HAJ_UNGET))
	{
		errno = EINVAL;
		return (-1);
	}
	__haj_lockFile(f);
	if (f->flags & F_SVB)
	{
		__haj_unlockFile(f);
		errno = EINVAL;
		return (-1);
	}
	newBuf = NULL;
	newSize = 0;
	newFlags = F_SVB;
	if (mode == _IONBF)
		newFlags |= F_UNBUF;
	else if (buf != NULL)
	{
		newBuf = (unsigned char *)buf + HAJ_UNGET;
		newSize = size - HAJ_UNGET;
	}
	else
	{
		newSize = (size == 0) ? BUFSIZ : size;
		newBuf = NULL;
		if (newSize <= SIZE_MAX - HAJ_UNGET)
			newBuf = malloc(HAJ_UNGET + newSize);
		if (newBuf == NULL)
		{
			__haj_unlockFile(f);
			errno = ENOMEM;
			return (-1);
		}
		newBuf += HAJ_UNGET;
		newFlags |= F_MYBUF;
	}
	if (mode == _IOLBF)
		newFlags |= F_LBF;
	/*
	 * Free the old buffer if stdio allocated it. Without a new one
	 * (_IONBF), the stream falls back on its ungetArea.
	 */
	__haj_freeBuf(f);
	f->flags &= ~(F_LBF | F_UNBUF | F_SVB);
	f->flags |= newFlags;
	f->lbf = (mode == _IOLBF) ? '\n' : -1;
	if (newBuf != NULL)
	{
		f->buf = newBuf;
		f->bufSize = newSize;
	}
	__haj_resetWindows(f);
	__haj_unlockFile(f);
	return (0);
}
