/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Moutig <moutig-tan@proton.me>
 *
 * This file is part of hajlibc.
 * See LICENSE for the full license text.
 */

/**
 * @file stdioImpl.h
 * @brief Internal FILE structure, flags and private helpers.
 * @Created: 2026/11/21 20:26:40 by Moutig
 * @Updated: 2026/11/29 18:20:50 by Moutig
 *
 * Defines the concrete layout of struct FILE (opaque to user code),
 * the F_* state flags, and the __haj_* prototypes shared by the stdio
 * implementation. This header is private: it must only be included
 * from src/stdio/ and from the stdio tests, never from public headers.
 *
 * Architecture: a single FILE carries function pointers for the
 * read / write / seek / close backends, so that files, strings,
 * memory streams and popen pipes all share the same printf/scanf
 * engine.
 */

#ifndef _STDIO_IMPL_H
# define _STDIO_IMPL_H

# include <stddef.h>
# include <stdint.h>
# include <errno.h>
# include <sys/types.h>

/* ----- FILE state flags ----- */

/** End-of-file indicator (sticky until clearerr / rewind / fseek / ungetc). */
# define F_EOF		0x0001u

/** Error indicator (sticky until clearerr / rewind). */
# define F_ERR		0x0002u

/** Read is forbidden on this stream (opened write-only). */
# define F_NORD		0x0004u

/** Write is forbidden on this stream (opened read-only). */
# define F_NOWR		0x0008u

/** Append mode: every write goes to the end of the file. */
# define F_APP		0x0010u

/** Line-buffered: flush when lbf is written. */
# define F_LBF		0x0020u

/** Unbuffered: write through on every call (stderr). */
# define F_UNBUF	0x0040u

/** Standard stream (stdin/stdout/stderr): not closed by exit(). */
# define F_PERM		0x0080u

/** The buffer was allocated by stdio and must be freed on fclose. */
# define F_MYBUF	0x0100u

/** setvbuf() has already been called: a second call fails with EINVAL. */
# define F_SVB		0x0200u


/* ----- Pushback area ----- */

/**
 * @brief Bytes reserved in front of every buffer for ungetc.
 *
 * C11 and POSIX only guarantee one ungetc; 8 is musl's value and
 * leaves room for scanf. Every stream has HAJ_UNGET usable bytes
 * before f->buf: in the allocation of a stdio buffer, at the start
 * of a caller buffer (setvbuf), in the static buffers of stdin and
 * stdout, or in f->ungetArea when the stream has no buffer. So
 * f->buf is never NULL and f->buf - HAJ_UNGET is always valid.
 */
# define HAJ_UNGET	8


/* ----- struct FILE ----- */

/**
 * @brief Concrete stream object (opaque to user code).
 *
 * All stdio functions go through this structure. The read/write/seek/
 * close function pointers select the backend (fd, string, memory,
 * pipe), so the printf/scanf engines are written once.
 *
 * Windows: at most one is open at a time, the other has all its
 * pointers NULL.
 *
 * | State                                    | rpos / rend | wbase / wpos / wend         |
 * |------------------------------------------|-------------|-----------------------------|
 * | neutral (open, seek, setvbuf, fflush)    | NULL        | NULL                        |
 * | read                                     | in buf      | NULL                        |
 * | write                                    | NULL        | buf, ..., buf + bufSize     |
 *
 * So wpos != wbase means pending writes, rpos != NULL means read
 * mode, and a fast path such as (rpos < rend) or (wpos < wend)
 * fails on a closed window and falls into the slow path, which
 * switches the mode (__haj_toRead / __haj_toWrite).
 */
struct FILE
{
	unsigned		flags;	/* 4 bytes to store all bools needed with masks */
	int				fd;		/* Underlying file descriptor, or -1 for memory streams. */
	int				mode;	/* Orientation: 0 = undefined, -1 = byte, 1 = wide (fwide). */
	int				lbf;	/* Line-buffered terminator: '\n' if F_LBF, EOF otherwise. */
	/** Backend-private state (memstream, popen pid, ...). */
	void			*cookie;
	/** Global open-file list links. */
	struct FILE		*prev, *next;

	/* Read window: next byte to read, end of valid data (NULL: closed). */
	unsigned char	*rpos, *rend;
	/* Write window: next byte to write, base and end of buffer (NULL: closed). */
	unsigned char	*wpos, *wbase, *wend;

	unsigned char	*buf;		/* Backing buffer, HAJ_UNGET bytes after its start (never NULL). */
	size_t			bufSize;	/* Usable size of buf, in bytes (0: unbuffered). */
	/** Pushback area of a stream without buffer: buf = ungetArea + HAJ_UNGET. */
	unsigned char	ungetArea[HAJ_UNGET];

	/** Backend: read up to n bytes, return count or (size_t)-1. */
	size_t			(*read)		(struct FILE *, unsigned char *, size_t);
	/** Backend: write up to n bytes, return count or (size_t)-1. */
	size_t			(*write)	(struct FILE *, const unsigned char *, size_t);
	/** Backend: seek to offset, return new position or (off_t)-1. */
	off_t			(*seek)		(struct FILE *, off_t, int);
	/** Backend: close the stream, return 0 or -1. */
	int				(*close)	(struct FILE *);

	/* Threads */
	volatile int	lock;		/* Recursive lock: 0 = free, otherwise owner tid. */
	int				lockCount;	/* Recursion count for the owner tid. */

	/** Child pid for popen streams, 0 otherwise. */
	pid_t			popenPid;
};


/* ----- Internal helpers ----- */

/**
 * @brief Set to 1 by pthread_create() the first time a thread is spawned.
 *
 * While 0, the inline __haj_lockFile / __haj_unlockFile wrappers are
 * no-ops: a single-threaded program never pays the futex cost.
 */
extern volatile int __haj_stdioThreaded;


/* ----- Per-FILE recursive lock (lock.c) ----- */

/**
 * @brief Acquire the recursive lock of @p f (always, even before
 *        the first thread). Used by flockfile.
 * @param f Stream to lock.
 */
void	__haj_lockFileSlow(struct FILE *f);

/**
 * @brief Try to acquire the recursive lock of @p f without blocking
 *        (always, even before the first thread). Used by ftrylockfile.
 *
 * Does not touch errno.
 *
 * @param f Stream to lock.
 * @return 0 on success (lock held by the caller), -1 if another
 *         thread owns it.
 */
int		__haj_tryLockFileSlow(struct FILE *f);

/**
 * @brief Release one level of the recursive lock of @p f. Ignored
 *        if the caller does not own it. Used by funlockfile.
 * @param f Stream to unlock.
 */
void	__haj_unlockFileSlow(struct FILE *f);

/**
 * @brief Non-zero once the process has spawned a thread.
 * @return The value of __haj_stdioThreaded (acquire load).
 */
__HAJ_INLINE
static int	__haj_stdioIsThreaded(void)
{
	return (__atomic_load_n(&__haj_stdioThreaded, __ATOMIC_ACQUIRE));
}

/**
 * @brief Acquire the lock of @p f; no-op (inline, no call) while the
 *        process is single-threaded.
 * @param f Stream to lock.
 */
__HAJ_INLINE
static void	__haj_lockFile(struct FILE *f)
{
	if (__haj_stdioIsThreaded())
		__haj_lockFileSlow(f);
}

/**
 * @brief Try to acquire the lock of @p f; always succeeds while the
 *        process is single-threaded. Does not touch errno.
 * @param f Stream to lock.
 * @return 0 on success, -1 if another thread owns it.
 */
__HAJ_INLINE
static int	__haj_tryLockFile(struct FILE *f)
{
	if (!__haj_stdioIsThreaded())
		return (0);
	return (__haj_tryLockFileSlow(f));
}

/**
 * @brief Release one level of the lock of @p f; no-op while the
 *        process is single-threaded.
 * @param f Stream to unlock.
 */
__HAJ_INLINE
static void	__haj_unlockFile(struct FILE *f)
{
	if (__haj_stdioIsThreaded())
		__haj_unlockFileSlow(f);
}

/**
 * @brief Fix the lock of @p f in a fork child.
 *
 * A lock owned by the forking thread (@p parentTid) is handed to
 * @p childTid with its recursion count; a lock owned by any other
 * thread (gone in the child) is cleared.
 *
 * @param f         Stream.
 * @param parentTid tid of the thread that called fork().
 * @param childTid  tid of the child's only thread.
 */
void	__haj_lockFileAfterFork(struct FILE *f, int parentTid, int childTid);


/* ----- Global open-file list ----- */

/**
 * @brief Add @p f to the global open-file list.
 *
 * Insertion is at the head, O(1). The caller must have initialised
 * f->prev and f->next to NULL; the function does not check, because
 * a stream can only be added once.
 *
 * @param f Stream to register.
 */
void	__haj_oflAdd(struct FILE *f);

/**
 * @brief Remove @p f from the global open-file list.
 * @param f Stream to unregister.
 */
void	__haj_oflRemove(struct FILE *f);

/**
 * @brief Lock the global open-file list.
 */
void	__haj_oflLock(void);

/**
 * @brief Unlock the global open-file list.
 */
void	__haj_oflUnlock(void);

/**
 * @brief Visit every open stream.
 *
 * The callback is called with the list locked. If @p trylock is non-zero,
 * the per-FILE lock is taken with a trylock and the callback is skipped
 * if it fails (used by fflush(NULL) and exit to avoid deadlocks).
 *
 * @param cb      Callback invoked for each stream.
 * @param arg     Opaque argument forwarded to @p cb.
 * @param trylock Non-zero to use a trylock on the per-FILE lock.
 */
void	__haj_oflForeach(void (*cb)(struct FILE *, void *), void *arg, int trylock);

/**
 * @brief Reset the open-file list lock and the lock of every listed
 *        stream in a fork child (see __haj_lockFileAfterFork).
 *
 * Must only be called in the child, while it has a single thread.
 *
 * @param parentTid tid of the thread that called fork().
 * @param childTid  tid of the child's only thread.
 */
void	__haj_oflAfterFork(int parentTid, int childTid);


/* ----- Mode switching ----- */

/**
 * @brief Switch @p f to read mode.
 *
 * Flushes the pending bytes [wbase, wpos) through the write backend
 * and closes the write window. The read window is left as it is:
 * still open in read mode, opened by the next refill otherwise.
 *
 * @param f Stream to switch (must not be NULL).
 * @return 0 on success, -1 on error (errno set, F_ERR set on f).
 */
int		__haj_toRead(struct FILE *f);

/**
 * @brief Switch @p f to write mode.
 *
 * If the stream was in read mode (there are unread bytes in
 * [rpos, rend)), repositions the descriptor back to the logical
 * position and closes the read window. Then opens the write window
 * if it is closed (__haj_openWrite). The append flag is left
 * untouched: the fd backend opens with O_APPEND, so every write(2)
 * goes to the end.
 *
 * @param f Stream to switch (must not be NULL).
 * @return 0 on success, -1 on error (errno set, F_ERR set on f).
 */
int		__haj_toWrite(struct FILE *f);


/* ----- fd backend (fdBackend.c) ----- */

/**
 * @brief Read backend over a file descriptor.
 * @param f   Stream.
 * @param buf Destination buffer.
 * @param n   Maximum number of bytes to read.
 * @return Number of bytes read, 0 on EOF, (size_t)-1 on error.
 */
size_t	__haj_fdRead(struct FILE *f, unsigned char *buf, size_t n);

/**
 * @brief Write backend over a file descriptor.
 * @param f   Stream.
 * @param buf Source buffer.
 * @param n   Number of bytes to write.
 * @return Number of bytes written, or (size_t)-1 on error.
 */
size_t	__haj_fdWrite(struct FILE *f, const unsigned char *buf, size_t n);

/**
 * @brief Seek backend over a file descriptor.
 * @param f      Stream.
 * @param off    Offset.
 * @param whence SEEK_SET / SEEK_CUR / SEEK_END.
 * @return New position, or (off_t)-1 on error.
 */
off_t	__haj_fdSeek(struct FILE *f, off_t off, int whence);

/**
 * @brief Close backend over a file descriptor.
 * @param f Stream.
 * @return 0 on success, -1 on error.
 */
int		__haj_fdClose(struct FILE *f);


/* ----- Mode-string translation ----- */

/**
 * @brief Translate a fopen() mode string to open() flags and FILE flags.
 * @param mode    Mode string ("r", "w+", "ab", "wx", "r+e", ...).
 * @param oflags  Output: O_* flags for open(2).
 * @param fdflags Output: initial F_NORD / F_NOWR flags.
 * @return 0 on success, -1 on invalid mode (errno = EINVAL).
 */
int		__haj_modeToFlags(const char *mode, int *oflags, int *fdflags);

/* ----- Buffer management ----- */

/**
 * @brief Allocate the read/write buffer of @p f.
 *
 * Does nothing if @p f already has a buffer (bufSize != 0). The
 * allocation holds HAJ_UNGET pushback bytes, then the buffer: on
 * success, f->buf points after them, f->bufSize is the usable size
 * and F_MYBUF is set. On malloc failure the stream falls back on
 * f->ungetArea with bufSize 0, which makes it unbuffered.
 *
 * @param f Stream to equip (must not be NULL).
 */
void	__haj_allocBuf(struct FILE *f);

/**
 * @brief Free the buffer of @p f if stdio allocated it (F_MYBUF),
 *        then fall back on f->ungetArea with bufSize 0.
 *
 * The only place that frees a stream buffer: the allocation starts
 * HAJ_UNGET bytes before f->buf.
 *
 * @param f Stream (locked by the caller).
 */
void	__haj_freeBuf(struct FILE *f);

/**
 * @brief Make @p f bufferless: f->buf on f->ungetArea, bufSize 0.
 *        Does not free anything (see __haj_freeBuf).
 * @param f Stream.
 */
__HAJ_INLINE
static void	__haj_noBuf(struct FILE *f)
{
	f->buf = f->ungetArea + HAJ_UNGET;
	f->bufSize = 0;
}


/* ----- Read / write windows (window.c) ----- */

/**
 * @brief Write the pending bytes [wbase, wpos) through the backend
 *        and close the write window.
 *
 * On success the write window is closed (wbase, wpos and wend are
 * NULL), even when there was no pending byte. On failure it stays
 * open with its bytes still pending.
 *
 * @param f Stream (locked by the caller).
 * @return 0 on success, -1 on error (F_ERR set by the backend).
 */
int		__haj_flushWrites(struct FILE *f);

/**
 * @brief Discard the unread bytes [rpos, rend).
 *
 * Moves the descriptor back over them when the backend can seek
 * (ESPIPE is ignored), then closes the read window (rpos and rend
 * are NULL).
 *
 * @param f Stream (locked by the caller).
 * @return 0 on success, -1 on error (F_ERR set).
 */
int		__haj_dropRead(struct FILE *f);

/**
 * @brief Sync @p f with its descriptor: __haj_flushWrites, then
 *        __haj_dropRead. Used by fflush and exit.
 * @param f Stream (locked by the caller).
 * @return 0 on success, -1 on error (F_ERR set).
 */
__HAJ_INLINE
static int	__haj_syncFile(struct FILE *f)
{
	if (__haj_flushWrites(f) < 0)
		return (-1);
	return (__haj_dropRead(f));
}


/**
 * @brief Close both windows (neutral state), without flushing.
 * @param f Stream.
 */
__HAJ_INLINE
static void __haj_resetWindows(struct FILE *f)
{
	f->rpos = NULL;
	f->rend = NULL;
	f->wbase = NULL;
	f->wpos = NULL;
	f->wend = NULL;
}

/**
 * @brief Open the write window over the whole buffer.
 *
 * The read window must be closed. Unbuffered (bufSize == 0), the
 * window is empty (wpos == wend): every byte takes the slow path.
 *
 * @param f Stream (locked by the caller).
 */
__HAJ_INLINE
static void __haj_openWrite(struct FILE *f)
{
	f->wbase = f->buf;
	f->wpos = f->buf;
	f->wend = f->buf + f->bufSize;
}


/* ----- fd streams (fdFile.c) ----- */

/**
 * @brief Attach @p f to @p fd: fd backend, buffer, windows, and
 *        line buffering on a terminal.
 *
 * The permission flags (F_NORD / F_NOWR / F_APP) are left to the
 * caller.
 *
 * @param f  Stream.
 * @param fd Open file descriptor.
 */
void	__haj_fdInit(struct FILE *f, int fd);

/**
 * @brief Allocate a FILE over @p fd and register it in the open-file
 *        list.
 *
 * @param fd      Open file descriptor (not closed on failure).
 * @param fdflags Initial FILE flags from __haj_modeToFlags.
 * @return The new stream, or NULL if malloc failed.
 */
struct FILE	*__haj_newFdFile(int fd, int fdflags);


/* ----- Block I/O size check ----- */

/**
 * @brief Compute size * nmemb for fread / fwrite, failing on overflow.
 *
 * @param f     Stream (F_ERR set on overflow).
 * @param size  Element size (non-zero).
 * @param nmemb Element count.
 * @param out   Output: total byte count.
 * @return 0 on success, -1 on overflow (errno = EOVERFLOW).
 */
__HAJ_INLINE
static int	__haj_blockSize(struct FILE *f, size_t size,
	size_t nmemb, size_t *out)
{
	if (nmemb > SIZE_MAX / size)
	{
		errno = EOVERFLOW;
		f->flags |= F_ERR;
		return (-1);
	}
	*out = size * nmemb;
	return (0);
}

#endif /* _STDIO_IMPL_H */
