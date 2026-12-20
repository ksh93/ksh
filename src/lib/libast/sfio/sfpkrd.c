/***********************************************************************
*                                                                      *
*               This software is part of the ast package               *
*          Copyright (c) 1985-2012 AT&T Intellectual Property          *
*          Copyright (c) 2020-2026 Contributors to ksh 93u+m           *
*                      and is licensed under the                       *
*                 Eclipse Public License, Version 2.0                  *
*                                                                      *
*                A copy of the License is available at                 *
*      https://www.eclipse.org/org/documents/epl-2.0/EPL-2.0.html      *
*         (with md5 checksum 84283fa8859daf213bdda5a9f8d1be1d)         *
*                                                                      *
*                 Glenn Fowler <gsf@research.att.com>                  *
*                  David Korn <dgk@research.att.com>                   *
*                   Phong Vo <kpv@research.att.com>                    *
*                  Martijn Dekker <martijn@inlv.org>                   *
*            Johnothan King <johnothanking@protonmail.com>             *
*                                                                      *
***********************************************************************/
#include	"sfhdr.h"

/*
 * The preferred method is POSIX recv(2) with MSG_PEEK, which is detected as 'socket_peek'.
 * On Solaris/illumos (__sun), _stream_peek and _lib_select are needed, as _socket_peek doesn't work correctly.
 * On at least macOS and Linux, sfpkrd() runs significantly faster if we disable these. However,
 * ed_read() still needs to use select to intercept SIGWINCH, so if the last argument given
 # to sfpkrd is '2' select is always used when available.
 */
#if _socket_peek && !__sun
#undef _stream_peek
#endif

#if __APPLE__ && !_socket_peek
#error The socket_peek feature is required. (Hey Apple, revert your src__lib__libast__features__lib.diff patch; it caused multiple regressions, and the hanging bug it fixed is now fixed correctly. See <https://github.com/ksh93/ksh/issues/118>.)
#endif

/*	Read/Peek a record from an unseekable device
**
**	Written by Kiem-Phong Vo.
*/

#define STREAM_PEEK	001
#define SOCKET_PEEK	002

/* tell sfrd() that a read hit end-of-file, even if data was returned too */
#define PKRDEOF()	do { if(_Sfpkrd) _Sfpkrd->bits |= SFIO_PKRDEOF; } while(0)

ssize_t sfpkrd(int	fd,	/* file descriptor */
	       void*	argbuf,	/* buffer to read data */
	       size_t	n,	/* buffer size */
	       int	rc,	/* record character */
	       long	tm,	/* time-out */
	       int	action)	/* >0: peeking, if rc>=0, get action records,
				   <0: no peeking, if rc>=0, get action records,
				   =0: no peeking, if rc>=0, must get a single record
				   =2: same as >0, but always use select(2)
				*/
{
	ssize_t		r, q;
	int		ntry, t;
	char		*buf = (char*)argbuf, *endbuf;

	if(rc < 0 && tm < 0 && action <= 0)
	{	r = read(fd,buf,n);
		if(r == 0)
			PKRDEOF();
		return r;
	}

	t = (action > 0 || rc >= 0) ? (STREAM_PEEK|SOCKET_PEEK) : 0;
#if !_stream_peek
	t &= ~STREAM_PEEK;
#endif
#if !_socket_peek
	t &= ~SOCKET_PEEK;
#endif
#if _socket_peek && defined(S_ISSOCK)
	/* recv(MSG_PEEK) only works on sockets; do not use the select()+peek
	 * path on FIFOs/pipes, where it can hang waiting for data/EOF. */
	if(t & SOCKET_PEEK)
	{
		struct stat	st;

		if(fstat(fd, &st) < 0 || !S_ISSOCK(st.st_mode))
			t &= ~SOCKET_PEEK;
	}
#endif

	for(ntry = 0; ntry < 2; ++ntry)
	{
		r = -1;
#if _stream_peek
		if((t&STREAM_PEEK) && (ntry == 1 || tm < 0) )
		{	struct strpeek	pbuf;
			pbuf.flags = 0;
			pbuf.ctlbuf.maxlen = -1;
			pbuf.ctlbuf.len = 0;
			pbuf.ctlbuf.buf = NULL;
			pbuf.databuf.maxlen = (int)n;
			pbuf.databuf.buf = buf;
			pbuf.databuf.len = 0;

			if((r = ioctl(fd,I_PEEK,&pbuf)) < 0)
			{	if(errno == EINTR)
					return -1;
				t &= ~STREAM_PEEK;
			}
			else
			{	t &= ~SOCKET_PEEK;
				if(r > 0 && (r = pbuf.databuf.len) <= 0)
				{	if(action <= 0)	/* read past eof */
					{	r = read(fd,buf,1);
						if(r == 0)
							PKRDEOF();
					}
					return r;
				}
				if(r == 0)
					r = -1;
				else if(r > 0)
					break;
			}
		}
#endif /* _stream_peek */

		if(ntry == 1)
			break;

		/* use select to see if data is present */
		while(tm >= 0 || action > 0 ||
			/* block until there is data before peeking again */
			((t&STREAM_PEEK) && rc >= 0) ||
			/* let select be interrupted instead of recv which autoresumes */
			(t&SOCKET_PEEK) )
		{	r = -2;
#if _lib_select
			if(r == -2
#if !__sun /* select(2) is always used on Solaris; on other OSes use it when socket peek is active, to avoid busy-looping on recv(2) EAGAIN */
				&& (action == 2 || (t & SOCKET_PEEK))
#endif
				)
			{	fd_set		rd;
				struct timeval	tmb, *tmp;
				FD_ZERO(&rd);
				FD_SET(fd,&rd);
				if(tm < 0)
					tmp = NULL;
				else
				{	tmp = &tmb;
					tmb.tv_sec = tm/SECOND;
					tmb.tv_usec = (tm%SECOND)*SECOND;
				}
				r = select(fd+1,&rd,NULL,NULL,tmp);
				if(r < 0)
				{	if(errno == EINTR)
						return -1;
					else if(errno == EAGAIN)
					{	errno = 0;
						continue;
					}
					else	r = -2;
				}
				else	r = FD_ISSET(fd,&rd) ? 1 : -1;
			}
#endif /*_lib_select*/
			if(r == -2)
			{
			}

			if(r > 0)		/* there is data now */
			{	if(action <= 0 && rc < 0)
					return read(fd,buf,n);
				else	r = -1;
			}
			else if(tm >= 0)	/* timeout exceeded */
				return -1;
			else	r = -1;
			break;
		}

#if _socket_peek
		if(t&SOCKET_PEEK)
		{
			while((t&SOCKET_PEEK) && (r = recv(fd,(char*)buf,n,MSG_PEEK)) < 0)
			{	if(errno == EINTR)
					return -1;
				else if(errno == EAGAIN)
					errno = 0;
				else	t &= ~SOCKET_PEEK;
			}
			if(r >= 0)
			{	t &= ~STREAM_PEEK;
				if(r > 0)
					break;
				else	/* read past eof */
				{	if(action <= 0)
					{	r = read(fd,buf,1);
						if(r == 0)
							PKRDEOF();
					}
					return r;
				}
			}
		}
#endif
	}

	if(r < 0)
	{	if(tm >= 0 || action > 0)
			return -1;
		else /* get here means: tm < 0 && action <= 0 && rc >= 0 */
		{	/* number of records read at a time */
			if((action = action ? -action : 1) > (int)n)
				action = (int)n;
			r = 0;
			while((q = read(fd,buf,(size_t)action)) > 0)
			{	r += q;
				for(endbuf = buf+q; buf < endbuf;)
					if(*buf++ == rc)
						action -= 1;
				if(action == 0 || ((int)n-(int)r) < action)
					break;
			}
			if(q == 0)
				PKRDEOF();
			return r == 0 ? q : r;
		}
	}

	/* successful peek, find the record end */
	if(rc >= 0)
	{	char*	sp;

		t = action == 0 ? 1 : action < 0 ? -action : action;
		for(endbuf = (sp = buf)+r; sp < endbuf; )
			if(*sp++ == rc)
				if((t -= 1) == 0)
					break;
		r = sp - buf;
	}

	/* advance */
	if(action <= 0)
	{	r = read(fd,buf,(size_t)r);
		if(r == 0)
			PKRDEOF();
	}

	return r;
}
