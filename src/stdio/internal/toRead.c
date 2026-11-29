/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Moutig <moutig-tan@proton.me>
 *
 * This file is part of hajlibc.
 * See LICENSE for the full license text.
 */

/**
 * @file toRead.c
 * @brief Switch a stream to read mode.
 * @Created: 2026/11/21 23:44:37 by Moutig
 * @Updated: 2026/11/29 16:36:25 by Moutig
 *
 * POSIX requires a stream opened for update ("r+", "w+", "a+") to
 * alternate between read and write, with an fflush or a file
 * positioning call in between. __haj_toRead centralises the
 * switch: it flushes the pending writes and closes the write
 * window. It does not open the read window: the refill does, when
 * it puts bytes in the buffer. A stream opened write-only (F_NORD)
 * fails with EBADF and F_ERR set.
 *
 * No seek is needed after the flush: the descriptor is already at
 * the logical position, right after the bytes just written.
 *
 * The function is called by fread / fgetc / fgets / getline /
 * scanf just before they touch the read buffer.
 */

#include "stdioImpl.h"
#include <errno.h>
#include <stdio.h>

int	__haj_toRead(struct FILE *f)
{
	if (f->flags & F_NORD)
	{
		f->flags |= F_ERR;
		errno = EBADF;
		return (-1);
	}
	return (__haj_flushWrites(f));
}
