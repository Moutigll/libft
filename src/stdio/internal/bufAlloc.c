/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Moutig <moutig-tan@proton.me>
 *
 * This file is part of hajlibc.
 * See LICENSE for the full license text.
 */

/**
 * @file bufAlloc.c
 * @brief Allocate and free the read/write buffer of a stream.
 * @Created: 2026/11/22 03:45:47 by Moutig
 * @Updated: 2026/11/29 18:20:02 by Moutig
 *
 * Shared by fopen, fdopen and freopen: picks the buffer size from
 * st_blksize when fstat succeeds, falls back to BUFSIZ, and falls
 * back to no buffer if malloc fails (the stream then behaves as
 * unbuffered instead of the open failing).
 *
 * Every allocation holds HAJ_UNGET pushback bytes for ungetc in
 * front of the buffer: f->buf points after them. A stream without
 * buffer uses f->ungetArea instead, so f->buf - HAJ_UNGET is always
 * valid.
 *
 * The buffer is marked F_MYBUF when it is allocated here, so that
 * __haj_freeBuf (fclose, setvbuf) knows it must free it. A
 * pre-existing buffer is left untouched: freopen reuses the buffer
 * across calls.
 */

#include "stdioImpl.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

void	__haj_allocBuf(struct FILE *f)
{
	struct stat		st;
	size_t			size;
	unsigned char	*mem;

	if (f->bufSize != 0)
		return ;
	size = BUFSIZ;
	if (fstat(f->fd, &st) == 0 && st.st_blksize > 0)
		size = (size_t)st.st_blksize;
	mem = malloc(HAJ_UNGET + size);
	if (mem == NULL)
	{
		__haj_noBuf(f);
		return ;
	}
	f->buf = mem + HAJ_UNGET;
	f->bufSize = size;
	f->flags |= F_MYBUF;
}

void	__haj_freeBuf(struct FILE *f)
{
	if (f->flags & F_MYBUF)
		free(f->buf - HAJ_UNGET);
	f->flags &= ~F_MYBUF;
	__haj_noBuf(f);
}
