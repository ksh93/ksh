/***********************************************************************
*                                                                      *
*               This software is part of the ast package               *
*          Copyright (c) 1982-2012 AT&T Intellectual Property          *
*          Copyright (c) 2020-2026 Contributors to ksh 93u+m           *
*                      and is licensed under the                       *
*                 Eclipse Public License, Version 2.0                  *
*                                                                      *
*                A copy of the License is available at                 *
*      https://www.eclipse.org/org/documents/epl-2.0/EPL-2.0.html      *
*         (with md5 checksum 84283fa8859daf213bdda5a9f8d1be1d)         *
*                                                                      *
*                  David Korn <dgk@research.att.com>                   *
*                  Martijn Dekker <martijn@inlv.org>                   *
*          atheik <14833674+atheik@users.noreply.github.com>           *
*            Johnothan King <johnothanking@protonmail.com>             *
*               K. Eugene Carlson <kvngncrlsn@gmail.com>               *
*                                                                      *
***********************************************************************/

/*
 * Input/output file processing
 *
 *   David Korn
 *   AT&T Labs
 *
 */

#include	"FEATURE/options"
#include	"defs.h"
#include	<fcin.h>
#include	<sfdisc.h>
#include	<ls.h>
#include	<stdarg.h>
#include	<regex.h>
#include	"variables.h"
#include	"path.h"
#include	"io.h"
#include	"jobs.h"
#include	"shlex.h"
#include	"shnodes.h"
#include	"history.h"
#include	"edit.h"
#include	"timeout.h"
#include	"FEATURE/externs"
#include	"FEATURE/poll"
#include	"FEATURE/bugs"

#ifdef	FNDELAY
#   ifdef EAGAIN
#	if EAGAIN!=EWOULDBLOCK
#	    undef EAGAIN
#	    define EAGAIN       EWOULDBLOCK
#	endif
#   else
#	define EAGAIN   EWOULDBLOCK
#   endif /* EAGAIN */
#   ifndef O_NONBLOCK
#	define O_NONBLOCK	FNDELAY
#   endif /* !O_NONBLOCK */
#endif	/* FNDELAY */

#ifndef O_SERVICE
#   define O_SERVICE	O_NOCTTY
#endif

#ifndef ERROR_PIPE
#ifdef ECONNRESET
#define ERROR_PIPE(e)	((e)==EPIPE||(e)==ECONNRESET||(e)==EIO)
#else
#define ERROR_PIPE(e)	((e)==EPIPE||(e)==EIO)
#endif
#endif

#define RW_ALL	(S_IRUSR|S_IRGRP|S_IROTH|S_IWUSR|S_IWGRP|S_IWOTH)

static void	*timeout;
static int	(*fdnotify)(int,int);

#if defined(_lib_socket) && defined(_sys_socket) && defined(_hdr_netinet_in)
#   include <sys/socket.h>
#   include <netdb.h>
#   include <netinet/in.h>
#   ifndef SOCK_CLOEXEC
#      define SOCK_CLOEXEC 0
#   endif
#   if !defined(htons) && !_lib_htons
#      define htons(x)	(x)
#   endif
#   if !defined(htonl) && !_lib_htonl
#      define htonl(x)	(x)
#   endif

#if !_lib_getaddrinfo

#undef	EAI_SYSTEM

#define EAI_SYSTEM		1

#undef	addrinfo
#undef	getaddrinfo
#undef	freeaddrinfo

#define addrinfo		local_addrinfo
#define getaddrinfo		local_getaddrinfo
#define freeaddrinfo		local_freeaddrinfo

struct addrinfo
{
	int			ai_flags;
	int			ai_family;
	int			ai_socktype;
	int			ai_protocol;
	socklen_t		ai_addrlen;
	struct sockaddr*	ai_addr;
	struct addrinfo*	ai_next;
};

static int
getaddrinfo(const char *restrict node,
	const char *restrict service,
	const struct addrinfo *restrict hint,
	struct addrinfo **restrict addr)
{
	unsigned long	    	ip_addr = 0;
	unsigned short	    	ip_port = 0;
	struct addrinfo*	ap;
	struct hostent*		hp;
	struct sockaddr_in*	ip;
	char*			prot;
	long			n;

	if (!(hp = gethostbyname(node)) || hp->h_addrtype!=AF_INET || hp->h_length>sizeof(struct in_addr))
	{
		errno = EADDRNOTAVAIL;
		return EAI_SYSTEM;
	}
	ip_addr = (unsigned long)((struct in_addr*)hp->h_addr)->s_addr;
	errno = 0;
	if ((n = strtol(service, &prot, 10)) > 0 && n <= USHRT_MAX && !*prot && errno != ERANGE)
		ip_port = htons((unsigned short)n);
	else
	{
		struct servent*	sp;
		const char*	protocol = 0;

		if (hint)
			switch (hint->ai_socktype)
			{
			case SOCK_STREAM:
				switch (hint->ai_protocol)
				{
				case 0:
					protocol = "tcp";
					break;
#ifdef IPPROTO_SCTP
				case IPPROTO_SCTP:
					protocol = "sctp";
					break;
#endif
				}
				break;
			case SOCK_DGRAM:
				protocol = "udp";
				break;
			}
		if (!protocol)
		{
			errno =  EPROTONOSUPPORT;
			return 1;
		}
		if (sp = getservbyname(service, protocol))
			ip_port = sp->s_port;
	}
	if (!ip_port)
	{
		errno = EADDRNOTAVAIL;
		return EAI_SYSTEM;
	}
	ap = sh_newof(0, struct addrinfo, 1, sizeof(struct sockaddr_in));
	if (hint)
		*ap = *hint;
	ap->ai_family = hp->h_addrtype;
	ap->ai_addrlen 	= sizeof(struct sockaddr_in);
	ap->ai_addr = (struct sockaddr *)(ap+1);
	ip = (struct sockaddr_in *)ap->ai_addr;
	ip->sin_family = AF_INET;
	ip->sin_port = ip_port;
	ip->sin_addr.s_addr = ip_addr;
	*addr = ap;
	return 0;
}

static void
freeaddrinfo(struct addrinfo* ap)
{
	if (ap)
		free(ap);
}

#endif /* !_lib_getaddrinfo */

static int	onintr(struct addrinfo*);

/*
 * return <protocol>/<host>/<service> fd
 * If called with flags==O_NONBLOCK return 1 if protocol is supported
 */
static int
inetopen(const char* path, int flags)
{
	char			*s, *t, *tofree;
	int			fd;
	int			oerrno;
	struct addrinfo		hint = { .ai_family = PF_UNSPEC };
	struct addrinfo*	addr;
	struct addrinfo*	p;
	int			server = !!(flags&O_SERVICE);

	switch (path[0])
	{
#ifdef IPPROTO_SCTP
	case 's':
		if (path[1]!='c' || path[2]!='t' || path[3]!='p' || path[4]!='/')
		{
			errno = ENOTDIR;
			return -1;
		}
		hint.ai_socktype = SOCK_STREAM;
		hint.ai_protocol = IPPROTO_SCTP;
		path += 5;
		break;
#endif
	case 't':
		if (path[1]!='c' || path[2]!='p' || path[3]!='/')
		{
			errno = ENOTDIR;
			return -1;
		}
		hint.ai_socktype = SOCK_STREAM;
		path += 4;
		break;
	case 'u':
		if (path[1]!='d' || path[2]!='p' || path[3]!='/')
		{
			errno = ENOTDIR;
			return -1;
		}
		hint.ai_socktype = SOCK_DGRAM;
		path += 4;
		break;
	default:
		errno = ENOTDIR;
		return -1;
	}
	if(flags==O_NONBLOCK)
		return 1;
	tofree = s = sh_strdup(path);
	if (t = strchr(s, '/'))
	{
		*t++ = 0;
		if (streq(s, "local"))
			s = "localhost";
		else
			t = (char*)path + (t - s);	/* POSIX requires getaddrinfo()'s arguments not overlap */
		fd = getaddrinfo(s, t, &hint, &addr);
	}
	else
		fd = -1;
	free(tofree);
	if (fd)
	{
		if (fd != EAI_SYSTEM)
			errno = ENOTDIR;
		return -1;
	}
	oerrno = errno;
	errno = 0;
	fd = -1;
	for (p = addr; p; p = p->ai_next)
	{
		/*
		 * some APIs don't take the hint
		 */

		if (!p->ai_protocol)
			p->ai_protocol = hint.ai_protocol;
		if (!p->ai_socktype)
			p->ai_socktype = hint.ai_socktype;
		if (flags & O_cloexec)
			p->ai_socktype |= SOCK_CLOEXEC;
		while ((fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol)) >= 0)
		{
			if (server && !bind(fd, p->ai_addr, p->ai_addrlen) && !listen(fd, 5) || !server && !connect(fd, p->ai_addr, p->ai_addrlen))
				goto done;
			ast_close(fd);
			fd = -1;
			if (errno != EINTR)
				break;
			if (onintr(addr))
				goto done;
		}
	}
 done:
	freeaddrinfo(addr);
	if (fd >= 0)
		errno = oerrno;
	return fd;
}

#else

#undef	O_SERVICE

#endif

struct fdsave
{
	int	orig_fd;	/* original file descriptor */
	int	save_fd;	/* saved file descriptor */
	int	subshell;	/* saved for subshell */
#if SHOPT_SPAWN
	char	restored;	/* set if the file descriptor was already restored */
#endif  /* SHOPT_SPAWN */
	char	*tname;		/* name used with >; */
	void	*comsub;	/* comsub whose output capture is saved, if any */
	char	comsubpipe;	/* restore as comsub pipe instead */
};

static int  	subexcept(Sfio_t*, int, void*, Sfdisc_t*);
static int  	eval_exceptf(Sfio_t*, int, void*, Sfdisc_t*);
static int  	slowexcept(Sfio_t*, int, void*, Sfdisc_t*);
static int	pipeexcept(Sfio_t*, int, void*, Sfdisc_t*);
static ssize_t	piperead(Sfio_t*, void*, size_t, Sfdisc_t*);
static ssize_t	scriptpiperead(Sfio_t*, void*, size_t, Sfdisc_t*);
static ssize_t	slowread(Sfio_t*, void*, size_t, Sfdisc_t*);
static ssize_t	subread(Sfio_t*, void*, size_t, Sfdisc_t*);
static ssize_t	tee_write(Sfio_t*,const void*,size_t,Sfdisc_t*);
static int	io_prompt(Sfio_t*,int);
static int	io_heredoc(struct ionod*, const char*, int);
static void	sftrack(Sfio_t*,int,void*);
static const Sfdisc_t eval_disc = { .exceptf = eval_exceptf };
static Sfdisc_t tee_disc = { .writef = tee_write };
static Sfio_t	*subopen(Sfio_t*, off_t, Sfoff_t);
static const Sfdisc_t sub_disc = { .readf = subread, .exceptf = subexcept };

struct subfile
{
	Sfdisc_t	disc;
	Sfio_t		*oldsp;
	off_t		offset;
	Sfoff_t		size;
	Sfoff_t		left;
};

struct Eof
{
	Namfun_t	hdr;
	int		fd;
};

static Sfdouble_t nget_cur_eof(Namval_t* np, Namfun_t *fp)
{
	struct Eof *ep = (struct Eof*)fp;
	Sfoff_t end, cur =lseek(ep->fd, 0, SEEK_CUR);
	if(*np->nvname=='C')
	        return (Sfdouble_t)cur;
	if(cur<0)
		return (Sfdouble_t)-1;
	end =lseek(ep->fd, 0, SEEK_END);
	lseek(ep->fd, 0, SEEK_CUR);
	return (Sfdouble_t)end;
}

static const Namdisc_t EOF_disc	= { .dsize = sizeof(struct Eof), .getnum = nget_cur_eof};

#define MATCH_BUFF	(64*1024)
struct Match
{
	Sfoff_t	offset;
	char	*base;
};

static struct fdsave	*filemap;
static size_t		filemapsize;

/* detached here-doc stream snapshot kept by a forked child; see sh_heredocs_forkchild() */
static int		heredocs_snap_fd = -1;
static Sfoff_t		heredocs_snap_extent;
static Sfoff_t		heredocs_snap_pos;

#define PSEUDOFD	(SHRT_MAX)

/*
 * Return nonzero if file descriptor <fd> has a local (non-subshell)
 * redirection save entry in the current subshell.
 */
static int io_localsaved(int fd)
{
	int i;
	for(i = sh.topfd - 1; i >= sh_subtopfd(); i--)
		if(filemap[i].orig_fd == fd && !filemap[i].subshell)
			return 1;
	return 0;
}

/* ======== input output and file copying ======== */

int  sh_iovalidfd(int fd)
{
	Sfio_t		**sftable = sh.sftable;
	int		n, **fdptrs = sh.fdptrs;
	uint8_t		*fdstatus = sh.fdstatus;
	long		max;
	if(fd<0)
		return 0;
	if(fd < sh.lim.open_max)
		return 1;
	max = astconf_long(CONF_OPEN_MAX);
	if(max > INT_MAX)
		max = INT_MAX;
	if(fd >= max)
	{
		errno = EBADF;
		return 0;
	}
	n = (fd+16)&~0xf;
	if(n > max)
		n = (int)max;
	max = sh.lim.open_max;
	sh.sftable = sh_calloc((size_t)(n + 1) * (sizeof(int*) + sizeof(Sfio_t*) + sizeof(uint8_t)), 1);
	if(max)
		memcpy(sh.sftable,sftable,(size_t)max*sizeof(Sfio_t*));
	sh.fdptrs = (int**)(&sh.sftable[n]);
	if(max)
		memcpy(sh.fdptrs,fdptrs,(size_t)max*sizeof(int*));
	sh.fdstatus = (uint8_t*)(&sh.fdptrs[n]);
	if(max)
		memcpy(sh.fdstatus,fdstatus,(size_t)max);
	if(sftable)
		free(sftable);
	sh.lim.open_max = n;
	return 1;
}

/*
 * Return the lowest numbered fd that is equal to or greater than
 * the requested 'min_fd' and which is not currently in use.
 */
int  sh_iosafefd(int min_fd)
{
	int	fd;
	while(1)
	{
		if(fcntl(min_fd, F_GETFD) == -1)
		{
			for(fd = 0; fd < sh.topfd; fd++)
			{
				if (filemap[fd].save_fd == min_fd || filemap[fd].orig_fd == min_fd)
					break;
			}
			if(fd == sh.topfd)
				break;
		}
		min_fd++;
	}
	return min_fd;
}

/*
 * Check if a file descriptor is in use by the shell's internal machinery
 * (e.g., saved redirections from filemap[].save_fd; the coprocess file
 * descriptors in sh.cpipe[] and sh.coutpipe). Note that sh.fdptrs is not
 * set by user redirections.
 */
int  sh_inuse(int fd)
{
	return fd < sh.lim.open_max && sh.fdptrs[fd];
}

void sh_ioinit(void)
{
	filemapsize = 8;
	filemap = (struct fdsave*)sh_malloc(filemapsize*sizeof(struct fdsave));
	sh.sftable[0] = sfstdin;
	sh.sftable[1] = sfstdout;
	sh.sftable[2] = sfstderr;
	sfnotify(sftrack);
	/* init standard input (0) stream, in script mode if a script will be read from it */
	sh_iostream(0, sh_isoption(SH_SFLAG) && !sh.comdiv);
	/* init standard output (1) stream */
	sh_iostream(1,0);
	/* all write streams are in the same pool and share outbuff */
	sh.outpool = sfopen(NULL,NULL,"sw");  /* pool identifier */
	sh.outbuff = (char*)sh_malloc(IOBSIZE+4);
	sh.errbuff = (char*)sh_malloc(IOBSIZE/4);
	sfsetbuf(sfstderr,sh.errbuff,IOBSIZE/4);
	sfsetbuf(sfstdout,sh.outbuff,IOBSIZE);
	sfpool(sfstdout,sh.outpool,SFIO_WRITE);
	sfpool(sfstderr,sh.outpool,SFIO_WRITE);
	sfset(sfstdout,SFIO_LINE,0);
	sfset(sfstderr,SFIO_LINE,0);
	sfset(sfstdin,SFIO_SHARE|SFIO_PUBLIC,1);
}

/*
 *  Handle output stream exceptions
 */
static int outexcept(Sfio_t *iop,int type,void *data,Sfdisc_t *handle)
{
	static int	active = 0;
	if(type==SFIO_DPOP || type==SFIO_FINAL)
		free(handle);
	else if(type==SFIO_WRITE && (*(ssize_t*)data)<0 && sffileno(iop)!=2)
		switch (errno)
		{
		case EINTR:
		case EPIPE:
#ifdef ECONNRESET
		case ECONNRESET:
#endif
#ifdef ESHUTDOWN
		case ESHUTDOWN:
#endif
			break;
		default:
			if(!active)
			{
				int mode = ((struct checkpt*)sh.jmplist)->mode;
				int save = errno;
				active = 1;
				((struct checkpt*)sh.jmplist)->mode = 0;
				sfpurge(iop);
				sfpool(iop,NULL,SFIO_WRITE);
				errno = save;
				/*
				 * Note: UNREACHABLE() is avoided here because this errormsg() call will return.
				 * The ERROR_system flag causes sh_exit() to be called, but if sh.jmplist->mode
				 * is 0 (see above), then sh_exit() neither exits nor longjmps. See fault.c.
				 */
				errormsg(SH_DICT,ERROR_system(1),e_badwrite,sffileno(iop));
				active = 0;
				((struct checkpt*)sh.jmplist)->mode = mode;
				sh_exit(1);
			}
			return -1;
		}
	return 0;
}

/*
 * create or initialize a stream corresponding to descriptor <fd>
 * a buffer with room for a sentinel is allocated for a read stream.
 * A discipline is inserted when read stream is a tty or a pipe
 * For output streams, the buffer is set to sh.output and put into
 * the sh.outpool synchronization pool
 */
Sfio_t *sh_iostream(int fd, int read_script)
{
	Sfio_t *iop;
	ssize_t filesize;
	uint8_t status;
	unsigned short flags = SFIO_WRITE;
	char *bp;
	Sfdisc_t *dp;
	size_t iobsize = IOBSIZE;
	char scriptpipe = 0;
	if (read_script && fd < sh.lim.open_max && (sh.fdstatus[fd] & IOSCRIPT))
		return sh.sftable[fd];  /* already done */
	status = sh_iocheckfd(fd, read_script ? &filesize : NULL);
	if (read_script && (status & IOTTY))
		read_script = 0;
	if(status==IOCLOSE)
	{
		switch(fd)
		{
		    case 0:
			return sfstdin;
		    case 1:
			return sfstdout;
		    case 2:
			return sfstderr;
		}
		return NULL;
	}
	if(status&IOREAD)
	{
		if (read_script)
		{
			if (!(status & IONOSEEK) && filesize != 0)
			{
				/* seekable script input: buffer the entire script */
				if (filesize < 0)
				{
					/* fstat() failed in sh_iocheckfd */
					error(ERROR_SYSTEM|ERROR_PANIC, "sh_iostream: fstat(%d) failed", fd);
					UNREACHABLE();
				}
				iobsize = (size_t)filesize;
			}
			else
			{
				/* for non-seekable script input, stop individual lines crossing buffer
				 * boundaries: read one line at a time, allowing for very long lines */
				scriptpipe = 1;
				iobsize = 2097152;
			}
		}
		bp = sh_calloc(1, iobsize + 1);
		flags |= SFIO_READ;
		if(!(status&IOWRITE))
			flags &= ~SFIO_WRITE;
	}
	else
		bp = sh.outbuff;
	if(status&IODUP)
		flags |= SFIO_SHARE|SFIO_PUBLIC;
	if((iop = sh.sftable[fd]) && sffileno(iop)>=0)
	{
		if(status&IOTTY)
			sfset(iop,SFIO_LINE|SFIO_WCWIDTH,1);
		sfsetbuf(iop, bp, iobsize);
	}
	else if(!(iop=sfnew((fd<=2?iop:NULL),bp,iobsize,fd,flags)))
		return NULL;
	dp = sh_newof(0,Sfdisc_t,1,0);
	if(status&IOREAD)
	{
		sfset(iop,SFIO_MALLOC,1);
		if(!(status&IOWRITE))
			sfset(iop,SFIO_IOCHECK,1);
		dp->exceptf = slowexcept;
		if(status&IOTTY)
			dp->readf = slowread;
		else if(status&IONOSEEK || scriptpipe)
		{
			dp->readf = scriptpipe ? scriptpiperead : piperead;
			sfset(iop, SFIO_IOINTR,1);
		}
		else
			dp->readf = NULL;
		dp->seekf = NULL;
		dp->writef = NULL;
	}
	else
	{
		if((status&(IONOSEEK|IOTTY)) == IONOSEEK)
			dp->exceptf = pipeexcept;
		else
			dp->exceptf = outexcept;
		sfpool(iop,sh.outpool,SFIO_WRITE);
	}
	sfdisc(iop,dp);
	sh.sftable[fd] = iop;
	if(read_script)
		sh.fdstatus[fd] |= IOSCRIPT;
	else
		sh.fdstatus[fd] &= ~IOSCRIPT;
	return iop;
}

/*
 * preserve the file descriptor or stream by moving it
 */
static void io_preserve(Sfio_t *sp, int f2)
{
	int fd;
	if(sp)
		fd = sfsetfd(sp,10);
	else
		fd = sh_fcntl(f2,F_DUPFD,10);
	if(f2==sh.infd)
		sh.infd = fd;
	if(fd<0)
	{
		sh.toomany = 1;
		((struct checkpt*)sh.jmplist)->mode = SH_JMPERREXIT;
		errormsg(SH_DICT,ERROR_system(1),e_toomany);
		UNREACHABLE();
	}
	if(f2 >= sh.lim.open_max)
		sh_iovalidfd(f2);
	if(sh.fdptrs[fd]=sh.fdptrs[f2])
	{
		if(f2==job.fd)
			job.fd=fd;
		*sh.fdptrs[fd] = fd;
		sh.fdptrs[f2] = NULL;
	}
	sh.sftable[fd] = sp;
	sh.fdstatus[fd] = sh.fdstatus[f2];
	if(fcntl(f2,F_GETFD,0)&1)
		sh_fcntl(fd,F_SETFD,FD_CLOEXEC);
	sh.sftable[f2] = NULL;
}

/*
 * Given a file descriptor <f1>, move it to a file descriptor number <f2>
 * If <f2> is needed move it, otherwise it is closed first.
 * The original stream <f1> is closed.
 * The new file descriptor <f2> is returned.
 */
int sh_iorenumber(int f1,int f2)
{
	Sfio_t *sp = sh.sftable[f2];
	if(f1!=f2)
	{
		/* see whether file descriptor is in use */
		if(sh_inuse(f2) || (f2>2 && sp))
		{
			if(!(sh.inuse_bits&(1<<f2)))
				io_preserve(sp,f2);
			sp = NULL;
		}
		else if(f2==0)
			sh.st.ioset = 1;
		sh_close(f2);
		if(f2<=2 && sp)
		{
			Sfio_t *spnew = sh_iostream(f1,0);
			sh.fdstatus[f2] = (sh.fdstatus[f1]&~IOCLEX);
			sfsetfd(spnew,f2);
			sfswap(spnew,sp);
			sfset(sp,SFIO_SHARE|SFIO_PUBLIC,1);
		}
		else
		{
			sh.fdstatus[f2] = (sh.fdstatus[f1]&~IOCLEX);
			if((f2 = sh_fcntl(f1,F_DUPFD, f2)) < 0)
			{
				errormsg(SH_DICT,ERROR_system(1),e_file+4);
				UNREACHABLE();
			}
			else if(f2 <= 2)
				sh_iostream(f2,0);
		}
		if(sp)
			sh.sftable[f1] = NULL;
		if(sh.fdstatus[f1]!=IOCLOSE)
			sh_close(f1);
	}
	else if(sp)
	{
		sfsetfd(sp,f2);
		if(f2<=2)
			sfset(sp,SFIO_SHARE|SFIO_PUBLIC,1);
	}
	if(f2>=sh.lim.open_max)
		sh_iovalidfd(f2);
	return f2;
}

/*
 * close a file descriptor and update stream table and attributes
 */
int sh_close(int fd)
{
	Sfio_t *sp;
	int r = 0;
	if(fd<0)
	{
		errno = EBADF;
		return -1;
	}
	if(fd >= sh.lim.open_max)
		sh_iovalidfd(fd);
	if(!(sp=sh.sftable[fd]) || sfclose(sp) < 0)
	{
		if(fdnotify)
			(*fdnotify)(fd,SH_FDCLOSE);
		r = ast_close(fd);
	}
	if(fd>2)
		sh.sftable[fd] = NULL;
	sh.fdstatus[fd] = IOCLOSE;
	if(sh.fdptrs[fd])
		*sh.fdptrs[fd] = -1;
	sh.fdptrs[fd] = NULL;
	if(fd < 10)
		sh.inuse_bits &= ~(1<<fd);
	return r;
}

#ifdef O_SERVICE

static int
onintr(struct addrinfo* addr)
{
	if (sh.trapnote & SH_SIGPENDING)
		sh_sigprocess();
	if (sh.trapnote&SH_SIGSET)
	{
		freeaddrinfo(addr);
		sh_exit(SH_EXITSIG);
		return -1;
	}
	if (sh.trapnote & SH_SIGTRAPBITS)
		sh_chktrap();
	return 0;
}

#endif

/*
 * Mimic open(2) with checks for pseudo /dev/ files.
 */
int sh_open(const char *path, int flags, ...)
{
	Sfio_t		*sp;
	int		fd = -1;
	mode_t		mode;
	uint8_t		fdmode;
	char		*e;
	va_list		ap;
	va_start(ap, flags);
	mode = (flags & O_CREAT) ? (mode_t)va_arg(ap, int) : 0;
	va_end(ap);
	errno = 0;
	if(path==NULL)
	{
		errno = EFAULT;
		return -1;
	}
	if(*path==0)
	{
		errno = ENOENT;
		return -1;
	}
	if (path[0]=='/' && path[1]=='d' && path[2]=='e' && path[3]=='v' && path[4]=='/')
	{
		switch (path[5])
		{
		case 'f':
			if (path[6]=='d' && path[7]=='/')
			{
				if(flags==O_NONBLOCK)
					return 1;
				errno = 0;
				fd = strtoi(path+8, &e, 10);
				if (*e || errno==ERANGE)
					fd = -1;
			}
			break;
		case 's':
			if (path[6]=='t' && path[7]=='d')
				switch (path[8])
				{
				case 'e':
					if (path[9]=='r' && path[10]=='r' && !path[11])
						fd = 2;
					break;
				case 'i':
					if (path[9]=='n' && !path[10])
						fd = 0;
					break;
				case 'o':
					if (path[9]=='u' && path[10]=='t' && !path[11])
						fd = 1;
					break;
				}
		}
#ifdef O_SERVICE
		if (fd < 0)
		{
			if ((fd = inetopen(path+5, flags)) < 0 && errno != ENOTDIR)
				return -1;
			if(flags==O_NONBLOCK)
				return fd>=0;
			if (fd >= 0)
				goto ok;
		}
		if(flags==O_NONBLOCK)
			return 0;
#endif
	}
	if (fd >= 0)
	{
		int nfd= -1;
		if (flags & O_CREAT)
		{
			struct stat st;
			if (stat(path,&st) >=0)
				nfd = open(path,flags,st.st_mode);
		}
		else
			nfd = open(path,flags);
		if(nfd>=0)
		{
			fd = nfd;
			goto ok;
		}
		if((fdmode=sh_iocheckfd(fd,NULL))==IOCLOSE)
			return -1;
		flags &= O_ACCMODE;
		if(!(fdmode&IOWRITE) && ((flags==O_WRONLY) || (flags==O_RDWR)))
			return -1;
		if(!(fdmode&IOREAD) && ((flags==O_RDONLY) || (flags==O_RDWR)))
			return -1;
		if((fd=dup(fd))<0)
			return -1;
	}
	else
	{
#if _kernelbug_fifo_open_eintr
		sigset_t	mask, oldmask;
		int		blocked = 0;
		int		want_block = 0;
		int		save_errno = 0;
		/*
		 * Block SIGCHLD while opening a file that may block (a FIFO). On some kernels its handler
		 * can incorrectly interrupt the open after the FIFO rendezvous completed in the kernel,
		 * discarding the file descriptor and returning EINTR. A retry may then block for a peer
		 * that has already terminated. Blocking SIGCHLD makes the open(2) complete normally.
		 * O_NONBLOCK and O_RDWR opens cannot block on a FIFO, so they need no protection.
		 */
		if(!(flags & O_NONBLOCK) && (flags & O_ACCMODE) != O_RDWR)
		{
			sigemptyset(&mask);
			sigaddset(&mask,SIGCHLD);
			if(sigprocmask(SIG_BLOCK,&mask,&oldmask) == 0)
				want_block = blocked = 1;
		}
		while(1)
		{
			fd = open(path, flags, mode);
			if(fd >= 0)
				break;
			save_errno = errno;
			if(save_errno != EINTR)
				break;
			if(blocked)
			{
				/*
				 * Restore the original mask before processing signals, so that a
				 * longjmp out of signal processing cannot leak the blocked mask.
				 */
				sigprocmask(SIG_SETMASK,&oldmask,NULL);
				blocked = 0;
			}
			if(sh.trapnote & SH_SIGPENDING)
				sh_sigprocess();
			errno = save_errno;
			if(sh.trapnote & SH_SIGTRAPBITS)
				break;
			if(want_block)
			{
				if(sigprocmask(SIG_BLOCK,&mask,&oldmask) == 0)
					blocked = 1;
				else
					want_block = 0;
			}
		}
		if(blocked)
			sigprocmask(SIG_SETMASK,&oldmask,NULL);
		if(fd < 0)
		{
			errno = save_errno;
			return -1;
		}
#else
		while((fd = open(path, flags, mode)) < 0)
		{
			if(errno==EINTR && (sh.trapnote & SH_SIGPENDING))
				sh_sigprocess();
			if(errno!=EINTR || (sh.trapnote & SH_SIGTRAPBITS))
				return -1;
		}
#endif /* _kernelbug_fifo_open_eintr */
	}
 ok:
	flags &= O_ACCMODE;
	if(flags==O_WRONLY)
		fdmode = IOWRITE;
	else if(flags==O_RDWR)
		fdmode = (IOREAD|IOWRITE);
	else
		fdmode = IOREAD;
	if(fd >= sh.lim.open_max)
		sh_iovalidfd(fd);
	if((sp = sh.sftable[fd]) && (sfset(sp,0,0) & SFIO_STRING))
	{
		int n;
		int dupflag = (flags&O_cloexec) ? F_dupfd_cloexec : F_DUPFD;
		if((n = fcntl(fd,dupflag,10)) >= 10)
		{
			ast_close(fd);
			fd = n;
			if((flags&O_cloexec) && F_dupfd_cloexec == F_DUPFD)
				fcntl(fd,F_SETFD,FD_CLOEXEC);
		}
	}
	if(flags&O_cloexec)
		fdmode |= IOCLEX;
	sh.fdstatus[fd] = fdmode;
	return fd;
}

/*
 * Open a file for reading
 * On failure, print message.
 */
int sh_chkopen(const char *name)
{
	int fd = sh_open(name,O_RDONLY,0);
	if(fd < 0)
	{
		errormsg(SH_DICT,ERROR_system(1),e_open,name);
		UNREACHABLE();
	}
	return fd;
}

/*
 * move open file descriptor to a number >= minfd
 */
int sh_iomovefd(int fdold, int minfd)
{
	int fdnew, dupflags;
	if(fdold >= sh.lim.open_max)
		sh_iovalidfd(fdold);
	if(fdold<0 || fdold>=minfd)
		return fdold;
	if(sh.fdstatus[fdold]&IOCLEX)
		dupflags = F_dupfd_cloexec;
	else
		dupflags = F_DUPFD;
	fdnew = sh_iomovefd(fcntl(fdold,dupflags,minfd),minfd);
	if((sh.fdstatus[fdold]&IOCLEX) && F_dupfd_cloexec == F_DUPFD)
		fcntl(fdnew,F_SETFD,FD_CLOEXEC);
	sh.fdstatus[fdnew] = sh.fdstatus[fdold];
	ast_close(fdold);
	sh.fdstatus[fdold] = IOCLOSE;
	return fdnew;
}

#if !_lib_pipe2 || !O_cloexec
#    define pipe2(a,b)	pipe(a)
#endif
/*
 * create a pipe and print message on failure
 */
int	sh_pipe(int pv[], int cloexec)
{
	int fd[2];
	uint8_t fdcloexec = 0;
	if(pipe2(fd,cloexec?O_cloexec:0)<0 || (pv[0]=fd[0])<0 || (pv[1]=fd[1])<0)
	{
		errormsg(SH_DICT,ERROR_system(1),e_pipe);
		UNREACHABLE();
	}
	if(cloexec)
		fdcloexec = IOCLEX;
#if !_lib_pipe2 || !O_cloexec
	if(pv[0]>2 && cloexec)
		fcntl(pv[0],F_SETFD,FD_CLOEXEC);
	if(pv[1]>2 && cloexec)
		fcntl(pv[1],F_SETFD,FD_CLOEXEC);
#endif
	sh.fdstatus[pv[0]] = IONOSEEK|IOREAD|fdcloexec;
	sh.fdstatus[pv[1]] = IONOSEEK|IOWRITE|fdcloexec;
	if(pv[0]<=2)
		pv[0] = sh_iomovefd(pv[0],3);
	if(pv[1]<=2)
		pv[1] = sh_iomovefd(pv[1],3);
	sh_subsavefd(pv[0]);
	sh_subsavefd(pv[1]);
	return 0;
}

/*
 * Plumbing for <# pattern-matching redirections over Unix pipes
 */

static struct _pat_redir_over_pipe_
{
	Sfio_t		*patstream;	/* stream holding input for the next non-shell command */
	int		patfd;		/* its file descriptor */
	Sfdisc_t	*patdisc;	/* the seekable discipline pushed onto it */
	char		*pathead;	/* part of the matching record read before the current buffer */
	size_t		patheadlen;	/* its length */
} *pat_redir;

static inline void pat_redir_init(void)
{
	if(pat_redir)
		return;
	pat_redir = sh_calloc(1, sizeof(struct _pat_redir_over_pipe_));
	pat_redir->patfd = -1;
}

static void pat_redir_free(void)
{
	if(!pat_redir)
		return;
	if(pat_redir->pathead)
		free(pat_redir->pathead);
	free(pat_redir);
	pat_redir = NULL;
}

/*
 * Match an input line against the given <# pattern
 */
static size_t pat_line(const regex_t* rp, const char *buff, size_t n)
{
	const char *cp=buff, *sp;
	while(n>0)
	{
		sp = cp;
		while(n>0 && *cp!='\n')
		{
			cp++;
			n--;
		}
		if(n>0)
		{
			/* include the terminating newline */
			cp++;
			n--;
		}
		if(regnexec(rp,sp,(size_t)(cp-sp), 0, NULL, 0)==0)
			return (size_t)(sp-buff);
	}
	return (size_t)(cp-buff);
}

/*
 * How much input to skip over before throwing away the discipline's shadow
 * copy of it. Without this, skipping infinite input that does not match
 * would keep writing that copy to a temporary file until the disk is full.
 */
#define PAT_SHADOW_MAX	(256*1024)

/*
 * How far back the start of a matching record can be restored by seeking. A seek
 * that the stream's buffer can serve is cheap and leaves the stream position
 * correct; a longer one has to be served by the sfdcseekable() discipline, whose
 * copy makes the reported position unreliable afterwards. A record that starts
 * further back is passed on to a command separately instead (see pat_save()).
 */
#define PAT_RESTORE_MAX	(IOBSIZE/2)

/*
 * Write <n> bytes from <buff> to file descriptor <fd>, ignoring interrupts.
 * Returns -1 if the data could not be written.
 */
static int pat_write(int fd, const char *buff, size_t n)
{
	ssize_t	w;
	while(n > 0)
	{
		if((w = write(fd, buff, n)) < 0)
		{
			if(errno==EINTR)
				continue;
			return -1;
		}
		buff += w;
		n -= (size_t)w;
	}
	return 0;
}

/*
 * Hand the input that a <#pattern redirection positioned over to an external
 * command or a built-in flagged with BLT_NOSFIO. As those commands can't
 * access the shell's Sfio streams, they read the file descriptor itself, so
 * they don't see the data that the shell has read from it and is holding in
 * the stream buffer.
 *
 * A pipe cannot be rewound, so data that has been read from it cannot be put
 * back, but the command must still see it. Collect it, pass it together with
 * the rest of the input to a helper process, which writes it to a new pipe and
 * then copies the rest of the input to that pipe. The new pipe becomes the
 * input.
 *
 * This keeps the input streaming: no matter how much input follows, the shell
 * holds no more than it has already read ahead, and nothing is written to the
 * file system. Forking the helper process is the only way to do this, as a pipe
 * cannot be rewound and only another process can pass on the rest of the input
 * while the command reads it.
 */
static void pat_handoff(Sfio_t *sp)
{
	char		*buf = NULL, *cp;
	char		rbuf[SFIO_BUFSIZE];
	size_t		buflen = 0, n;
	Sfoff_t		cur, end;
	int		fd = sffileno(sp), pv[2];
	pid_t		pid;
	/*
	 * Collect the data that has been read from the input but not consumed: what is
	 * still sitting in the stream's buffer, and what the sfdcseekable discipline
	 * has read from the input beyond that. This has to be taken from the stream
	 * rather than from a copy of what was read ahead when the match was found,
	 * because a shell built-in may have read part of that in the meantime, and the
	 * rest would then be served twice.
	 */
	if((cp = sfreserve(sp, 0, SFIO_LOCKR)))
	{
		n = (size_t)sfvalue(sp);
		if(n)
		{
			buf = sh_malloc(n);
			memcpy(buf, cp, n);
			buflen = n;
		}
		sfread(sp, cp, n);
	}
	if((cur = sfseek(sp, 0, SEEK_CUR)) >= 0 && lseek(fd, 0, SEEK_CUR) < 0)
	{
		/*
		 * The input is a pipe, so the read-ahead is held by the sfdcseekable
		 * discipline instead of by the stream's buffer. Copy what it has read
		 * from the input beyond the data that has been consumed (at most one
		 * buffer's worth) so that it can be passed on as well.
		 */
		if((end = sfseek(sp, 0, SEEK_END)) > cur && sfseek(sp, cur, SEEK_SET)==cur
		&& (cp = sfreserve(sp, end - cur, SFIO_LOCKR)))
		{
			n = (size_t)sfvalue(sp);
			if(n)
			{
				buf = sh_realloc(buf, buflen + n);
				memcpy(buf + buflen, cp, n);
				buflen += n;
			}
			sfread(sp, cp, n);
		}
	}
	if(pipe(pv) < 0)
		goto err;
	sh.fdstatus[pv[0]] = IOREAD|IONOSEEK;
	sh.fdstatus[pv[1]] = IOWRITE|IONOSEEK;
	if((pid = fork()) < 0)
	{
		sh_close(pv[0]);
		sh_close(pv[1]);
		goto err;
	}
	if(pid==0)
	{
		ssize_t		r;
		int		i;
		/*
		 * This is the child (the helper process). It needs nothing but the input and
		 * the new pipe. Close everything else to avoid, e.g., keeping the write end
		 * of a pipeline's next pipe open after the command has finished. (Let's not
		 * bother updating the shell's FD bookkeeping in this short-lived helper.)
		 */
		signal(SIGPIPE, SIG_DFL);  /* the helper should terminate reliably when parent closes the pipe */
		for(i = 0; i < sh.lim.open_max; i++)
			if(i!=fd && i!=pv[1] && sh.fdstatus[i]!=IOCLOSE)
				ast_close(i);
		/* The start of the matching record may have been read before the stream. */
		if((!pat_redir || pat_redir->patheadlen==0
			|| pat_write(pv[1], pat_redir->pathead, pat_redir->patheadlen)==0)
		&& (buflen==0 || pat_write(pv[1], buf, buflen)==0))
		{
			pid_t	fg;
			int	joined = 0;
			for(;;)
			{
				if((r = read(fd, rbuf, sizeof(rbuf))) < 0)
				{
					if(errno==EINTR)
						continue;
					/*
					 * If the command runs in its own process group, join the terminal process group
					 * so that this helper can read the terminal for as long as the command runs.
					 * The shell reassumes control of the terminal once the command has finished.
					 */
					if(errno==EIO && !joined && (fg = tcgetpgrp(fd)) > 0
					&& fg != getpgrp() && setpgid(0, fg) == 0)
					{
						joined = 1;
						continue;
					}
					break;
				}
				if(r==0 || pat_write(pv[1], rbuf, (size_t)r) < 0)
					break;
			}
		}
		_exit(0);
	}
	/* Make the new pipe the input. */
	sh_close(pv[1]);
	if(pv[0]!=fd)
	{
		ast_dup2(pv[0], fd);
		if(sh.fdstatus[fd] & IOCLEX)
		{
			/* dup2 clears the close-on-exec flag; restore it */
			fcntl(fd,F_SETFD,FD_CLOEXEC);
			sh.fdstatus[pv[0]] |= IOCLEX;
		}
		sh.fdstatus[fd] = sh.fdstatus[pv[0]];
		sh_close(pv[0]);
	}
	if(buf)
		free(buf);
	/* The input is unseekable again, so discard the sfdcseekable discipline. */
	if(!(sh.fdstatus[fd]&IOTTY))
		sfdisc(sp, SFIO_POPDISC);
	return;
  err:
	if(buf)
		free(buf);
	pat_redir_free();
	errormsg(SH_DICT,ERROR_system(1),"<#: cannot pass on input");
	UNREACHABLE();
}

/*
 * Save the start of a matching record that was read before the buffer it
 * ended in, so that pat_handoff() can pass it on to an external command or
 * non-Sfio built-in. Unlike the rest of the read-ahead, that part is no
 * longer in the stream, so it has to be kept in memory.
 */
static void pat_save(const char *head, size_t headlen)
{
	pat_redir_init();
	if(pat_redir->pathead)
		free(pat_redir->pathead);
	pat_redir->patheadlen = headlen;
	pat_redir->pathead = sh_malloc(headlen ? headlen : 1);
	if(headlen)
		memcpy(pat_redir->pathead, head, headlen);
}

/*
 * Position the unseekable stream <sp> at the first record that matches <rp>.
 * Return 1 if a record matched, 0 if the input ended before that.
 *
 * A pipe cannot be rewound, but everything before the matching record must be
 * consumed while that record and the rest of the input must remain available
 * to the reader. Push the sfdcseekable() discipline onto the stream; it keeps
 * a copy of the data read from the file descriptor so that the stream cannot
 * serve the same data twice and so that data that was read ahead of the match
 * stays available. The discipline also makes the read go through the stream's
 * own discipline, which is needed to read reliably from a pipe.
 *
 * A shell built-in that uses Sfio reads the input through the stream, so it
 * sees the data held by the discipline. External commands and non-Sfio
 * built-ins read the file descriptor itself and cannot see the Sfio stream;
 * sh_pat_handoff() deals with that when the command is about to be executed.
 */
static int pat_scan(Sfio_t *sp, regex_t *rp, unsigned int flags)
{
	char	*cp, *end, *line = NULL;
	size_t	len = 0, max = 0, pos, part, n, consumed = 0;
	int	matched = 0;
	int	s = PIPE_BUF > SFIO_BUFSIZE ? SFIO_BUFSIZE : PIPE_BUF;
	int	tty = sh.fdstatus[sffileno(sp)] & IOTTY;
	if(!tty && sfdcseekable(sp) < 0)
	{
		pat_redir_free();
		errormsg(SH_DICT,ERROR_system(1),"<#: cannot make input seekable");
		UNREACHABLE();
	}
	for(;;)
	{
		if(!tty && consumed >= PAT_SHADOW_MAX)
		{
			/*
			 * The data passed over so far is not needed any more. The discipline
			 * has copied it into a temporary stream, which is only held to be
			 * able to serve the data that the shell has not consumed yet. Replace
			 * the discipline to throw that copy away, so that skipping a long
			 * input that does not (or does not yet) match cannot fill up the file
			 * system. This also keeps the input seekable from here on.
			 */
			sfdisc(sp, SFIO_POPDISC);
			if(sfdcseekable(sp) < 0)
			{
				pat_redir_free();
				errormsg(SH_DICT,ERROR_system(1),"<#: cannot make input seekable");
				UNREACHABLE();
			}
			consumed = 0;
		}
		/*
		 * Read a block at a time. On a terminal, do not wait for a block to fill up (no
		 * negative <s>): a terminal delivers input one line at a time, so waiting for a
		 * full buffer would keep the search from matching an interactively typed line.
		 * In all other cases, fill the block.
		 */
		if(!(cp = sfreserve(sp, tty ? s : -s, SFIO_LOCKR)) && !(cp = sfreserve(sp, SFIO_UNBOUND, SFIO_LOCKR)))
			break;
		n = (size_t)sfvalue(sp);
		for(pos = 0; pos < n; pos += part)
		{
			/*
			 * Assemble the current record, which may span several buffers.
			 * Do not test a record before its end has been read.
			 */
			end = memchr(cp+pos, '\n', n-pos);
			part = end ? (size_t)(end - (cp+pos)) + 1 : n - pos;
			if(len + part > max)
			{
				size_t newmax = 2 * (len + part);
				line = sh_realloc(line, newmax);
				max = newmax;
			}
			memcpy(line+len, cp+pos, part);
			len += part;
			if(!end)
				break;
			if(!pat_line(rp, line, len))
			{
				matched = 1;
				break;
			}
			if(flags&IOCOPY)
				sfwrite(sfstdout, line, len);
			len = 0;
		}
		if(matched)
		{
			size_t	head = len - part;
			int	restored = 0;
			/* release the reserve, consuming everything before the match */
			sfread(sp, cp, pos);
			/*
			 * If the start of the record was read before this block, it has already been
			 * consumed from the stream. Seek back to it, so that the whole record is available
			 * to whatever reads the stream next. If it cannot be restored, then the pat_save()
			 * call keeps the start of the record aside for pat_handoff() to pass on.
			 */
			if(head && !tty && head <= PAT_RESTORE_MAX)
				restored = sfseek(sp, -(Sfoff_t)head, SEEK_CUR) >= 0;
			pat_save(line, restored ? 0 : head);
			break;
		}
		/* consume the data before the match, so that the reader gets it */
		sfread(sp, cp, n);
		consumed += n;
	}
	if(!matched && len)
	{
		/* The input ended in the middle of a record (no final newline). Test this, too. */
		if(!pat_line(rp, line, len))
		{
			/* Matched; the record has been consumed, but the input has reached EOF. */
			matched = 1;
			pat_save(line, len);
		}
		else if(flags&IOCOPY)
			sfwrite(sfstdout, line, len);
	}
	if(matched)
	{
		pat_redir_init();
		pat_redir->patstream = sp;
		pat_redir->patfd = sffileno(sp);
		pat_redir->patdisc = sfdisc(sp, (Sfdisc_t*)sp);
	}
	if(line)
		free(line);
	return matched;
}

/*
 * Called just before executing any command other than a Sfio built-in.
 * If the input was positioned by a <#pattern redirection on a non-seekable stream,
 * then the matching record and the rest of the input are held by the shell's stream,
 * where that command cannot see them. Pass them on.
 */
void sh_pat_handoff(void)
{
	Sfio_t	*sp;
	int	fd;
	if(!pat_redir)
		return;
	sp = pat_redir->patstream;
	fd = pat_redir->patfd;
	if(fd >= 0 && sh.sftable[fd]==sp && sffileno(sp)==fd && sfdisc(sp, (Sfdisc_t*)sp)==pat_redir->patdisc)
		pat_handoff(sp);
	pat_redir_free();
}

static int io_patseek(regex_t *rp, Sfio_t* sp, unsigned int flags)
{
	int	fd = sffileno(sp);
	short	save_prompt = sh.nextprompt;
	sh.nextprompt = 0;
	if(sh.fdstatus[fd]&IONOSEEK)
		pat_scan(sp, rp, flags);
	else
	{
		char	*cp;
		int	s = PIPE_BUF > SFIO_BUFSIZE ? SFIO_BUFSIZE : PIPE_BUF;
		int	was_share = 0;
		size_t	m, n, chunk;
		/*
		 * Seekable input: read a buffer at a time until a record matches the
		 * pattern, then seek back to the start of that record.
		 */
		if(fd==0)
			was_share = sfset(sp,SFIO_SHARE,1);
		while((cp=sfreserve(sp, -s, SFIO_LOCKR)) || (cp=sfreserve(sp,SFIO_UNBOUND, SFIO_LOCKR)))
		{
			m = chunk = n = (size_t)sfvalue(sp);
			while(n>0 && cp[n-1]!='\n')
				n--;
			if(n)
				m = n;
			m = pat_line(rp,cp,m);
			if(m && (flags&IOCOPY))
				sfwrite(sfstdout,cp,m);
			sfread(sp,cp,m);
			if(m < (n ? n : chunk))
				break;
		}
		if(fd==0 && !(was_share&SFIO_SHARE))
			sfset(sp, SFIO_SHARE,0);
	}
	sh.nextprompt = save_prompt;
	return 0;
}

static Sfoff_t	file_offset(int fn, char *fname)
{
	Sfio_t		*sp = sh.sftable[fn];
	char		*cp;
	Sfoff_t		off;
	Namval_t	*mp = nv_open("EOF",sh.var_tree,0);
	Namval_t	*pp = nv_open("CUR",sh.var_tree,0);
	struct Eof	endf = {
		.fd = fn,
		.hdr = {
			.disc = &EOF_disc,
			.namflags = NAMFUN_NOFREE
		}
	};
	if(mp)
		nv_stack(mp, &endf.hdr);
	if(pp)
		nv_stack(pp, &endf.hdr);
	if(sp)
		sfsync(sp);
	off = sh_strnum(fname, &cp, 0);
	if(mp)
		nv_stack(mp, NULL);
	if(pp)
		nv_stack(pp, NULL);
	return *cp ? (Sfoff_t)-1 : off;
}

/*
 * close a pipe
 */
void sh_pclose(int pv[])
{
	if(pv[0]>=2)
		sh_close(pv[0]);
	if(pv[1]>=2)
		sh_close(pv[1]);
	pv[0] = pv[1] = -1;
}

static char *io_usename(char *name, int *perm, int fno, int mode)
{
	struct stat	statb;
	char		*tname, *sp, *ep, path[PATH_MAX+1];
	int		fd,r;
	ssize_t		rl;
	if(mode==0)
	{
		if((fd = sh_open(name,O_RDONLY,0)) >= 0)
		{
			r = fstat(fd,&statb);
			sh_close(fd);
			if(r)
				return NULL;
			if(!S_ISREG(statb.st_mode))
				return NULL;
			/*
			 * Renaming the temporary file over the target may replace even a read-only
			 * file (rename needs only directory write permission). Refuse to do this.
			 */
			if(sh_access(name,W_OK) != 0)
				return NULL;
			*perm = statb.st_mode&(RW_ALL|(S_IXUSR|S_IXGRP|S_IXOTH));
		}
		else if(fd < 0  && errno!=ENOENT)
			return NULL;
	}
	while((rl=readlink(name, path, PATH_MAX)) >0)
	{
		name=path;
		name[rl] = 0;
	}
	stkseek(sh.stk,1);
	sfputr(sh.stk,name,0);
	pathcanon(stkptr(sh.stk,1),PATH_PHYSICAL);
	sp = ep = stkptr(sh.stk,1);
	if(ep = strrchr(sp,'/'))
	{
		memmove(stkptr(sh.stk,0),sp,(size_t)(++ep-sp));
		stkseek(sh.stk,ep-sp);
	}
	else
	{
		ep = sp;
		stkseek(sh.stk,0);
	}
	sfprintf(sh.stk, ".<#%jd_%d{;.tmp", (Sflong_t)sh.current_pid, fno);
	tname = stkfreeze(sh.stk,1);
	switch(mode)
	{
	    case 1:
		rename(tname,name);
		break;
	    default:
		unlink(tname);
		break;
	}
	return tname;
}

/*
 * I/O redirection
 * flag = 0: normal redirection; file descriptors are restored when command terminates
 * flag = 1: redirections persist
 * flag = 2: redirections persist, but file descriptors > 2 are closed when executing an external command
 * flag = 3: just open file and return; for use when called from $( < ...)
 * flag = SH_SHOWME for trace only
 */
int	sh_redirect(struct ionod *iop, int flag)
{
	Sfoff_t off;
	char *fname;
	int fd = -1;
	unsigned int iof;
	const char *message = e_open;
	int o_mode;		/* mode flag for open */
	static char io_op[7];	/* used for -x trace info */
	int trunc=0, clexec=0, fn, traceon=0, dupflags;
	int pfd = -1;		/* file descriptor for a process substitution that uses /dev/fd */
	int indx = sh.topfd, perm = -1;
	char *tname = NULL, *after = "", *trace = sh.st.trap[SH_DEBUGTRAP];
	Namval_t *np = NULL;

	if(flag==2 && !sh_isoption(SH_POSIX))
	{
		clexec = 1;
		dupflags = F_dupfd_cloexec;
	}
	else
		dupflags = F_DUPFD;
	if(iop)
		traceon = sh_trace(NULL,0);
	for(; iop; iop = iop->ionxt)
	{
		iof = iop->iofile;
		fn = (iof & IOUFD);
		if(flag!=3 && sh.redir0 && fn==0 && !(iof&IOMOV))
			sh.redir0 = 2;
		io_op[0] = '0'+(iof&IOUFD);
		if(iof&IOPUT)
		{
			io_op[1] = '>';
			o_mode = O_WRONLY|O_CREAT;
		}
		else
		{
			io_op[1] = '<';
			o_mode = O_RDONLY|O_NONBLOCK;
		}
		io_op[2] = 0;
		io_op[3] = 0;
		io_op[4] = 0;
		fname = iop->ioname;
		if(!(iof&IORAW))
		{
			if(iof&IOLSEEK)
			{
				size_t len = strlen(iop->ioname) + 1;
				struct argnod *ap = stkalloc(sh.stk, ARGVAL + len);
				ap->argflag = ARG_MAC;
				memcpy(ap->argval, iop->ioname, len);
				fname=sh_macpat(ap,(iof&IOARITH)?ARG_ARITH:ARG_EXP);
			}
			else if(!(iof&IOPROCSUB))
			{
				/* a process substitution in a redirection filename must hand
				 * its pipe descriptor to the caller instead of deferring the close */
				sh.procssub_pfd = flag==SH_SHOWME ? NULL : &pfd;
				fname=sh_mactrim(fname,(!sh_isoption(SH_NOGLOB)&&sh_isoption(SH_INTERACTIVE))?2:0);
				sh.procssub_pfd = NULL;
			}
		}
		if((iof&IOPROCSUB) && !(iof&IOLSEEK))
		{
			/* handle process substitution passed to redirection */
			struct argnod *ap = stkalloc(sh.stk, ARGVAL);
			if(iof&IOPUT)
				ap->argflag = ARG_RAW;
			else if(sh.subshell)
				sh_subtmpfile();
			ap->argchn.ap = (struct argnod*)fname;
			ap = sh_argprocsub(ap, flag==SH_SHOWME ? NULL : &pfd);
			fname = ap->argval;
		}
		errno = 0;
		np = NULL;
		if(iop->iovname)
		{
			np = nv_open(iop->iovname,sh.var_tree,NV_VARNAME);
			if(nv_isattr(np,NV_RDONLY))
			{
				errormsg(SH_DICT,ERROR_exit(1),e_readonly, nv_name(np));
				UNREACHABLE();
			}
			io_op[0] = '}';
			if((iof&IOLSEEK) || ((iof&IOMOV) && *fname=='-'))
				fn = nv_getnum(np);
		}
		if(fn>=sh.lim.open_max && !sh_iovalidfd(fn))
		{
			errormsg(SH_DICT,ERROR_system(1),e_file+4);
			UNREACHABLE();
		}
		if(iof&IOLSEEK)
		{
			io_op[2] = '#';
			if(iof&IOARITH)
			{
				strcpy(&io_op[3]," ((");
				after = "))";
			}
			else if(iof&IOCOPY)
				io_op[3] = '#';
			goto traceit;
		}
		if(*fname || (iof&(IODOC|IOSTRG))==(IODOC|IOSTRG))
		{
			if(iof&IODOC)
			{
				if(traceon)
					sfputr(sfstderr,io_op,'<');
				fd = io_heredoc(iop,fname,traceon);
				if(traceon && (flag==SH_SHOWME))
					sh_close(fd);
				fname = NULL;
			}
			else if(iof&IOMOV)
			{
				int dupfd,toclose= -1;
				io_op[2] = '&';
				if((fd=fname[0])>='0' && fd<='9')
				{
					char *number = fname;
					errno = 0;
					dupfd = strtoi(fname,&number,10);
					if(*number=='-')
					{
						toclose = dupfd;
						number++;
					}
					if(*number || errno==ERANGE || !sh_iovalidfd(dupfd) || dupfd > IOUFD)
					{
						message = e_file;
						goto fail;
					}
					if(sh.subshell && dupfd==1)
					{
						if(sh.subshell)
							sh_subtmpfile();
						dupfd = sffileno(sfstdout);
					}
					else if(flag!=3 && sh.sftable[dupfd])
						sfsync(sh.sftable[dupfd]);
				}
				else if(fd=='-' && fname[1]==0)
				{
					fd= -1;
					goto traceit;
				}
				else if(fd=='p' && fname[1]==0)
				{
					if(iof&IOPUT)
						dupfd = sh.coutpipe;
					else
						dupfd = sh.cpipe[0];
					if(flag)
						toclose = dupfd;
				}
				else
				{
					message = e_file;
					goto fail;
				}
				if(flag==SH_SHOWME)
					goto traceit;
				if((fd=sh_fcntl(dupfd,F_DUPFD,3))<0)
					goto fail;
				if(fd>= sh.lim.open_max)
					sh_iovalidfd(fd);
				sh_iocheckfd(dupfd,NULL);
				sh.fdstatus[fd] = (sh.fdstatus[dupfd]&~IOCLEX);
				if(toclose<0 && sh.fdstatus[fd]&IOREAD)
					sh.fdstatus[fd] |= IODUP;
				else if(flag!=3 && dupfd==sh.cpipe[0])
					sh_pclose(sh.cpipe);
				else if(flag!=3 && toclose>=0)
				{
					if(flag==0)
						sh_iosave(toclose,indx,NULL); /* save file descriptor */
					sh_close(toclose);
				}
			}
			else if(iof&IORDW)
			{
				if(sh_isoption(SH_RESTRICTED))
				{
					errormsg(SH_DICT,ERROR_exit(1),e_restricted,fname);
					UNREACHABLE();
				}
				io_op[2] = '>';
				o_mode = O_RDWR|O_CREAT;
				if(iof&IOREWRITE)
					trunc = io_op[2] = ';';
				goto openit;
			}
			else if(!(iof&IOPUT))
			{
				if(flag==SH_SHOWME)
					goto traceit;
				fd=sh_chkopen(fname);
			}
			else if(sh_isoption(SH_RESTRICTED))
			{
				errormsg(SH_DICT,ERROR_exit(1),e_restricted,fname);
				UNREACHABLE();
			}
			else
			{
				if(iof&IOAPP)
				{
					io_op[2] = '>';
					o_mode |= O_APPEND;
				}
				else if((iof&IOREWRITE) && flag!=3 && (flag==0 || flag==1 || sh_subsavefd(fn)))
				{
					io_op[2] = ';';
					o_mode |= O_TRUNC;
					if(tname = io_usename(fname,&perm,fn,0))
						o_mode |= O_EXCL;
				}
				else if(fname && sh_is_subtmpfile(fname))
				{	/*
					 * This is the current command substitution's temp capture file. Other processes
					 * may already have written to it, so append instead of truncating to avoid losing
					 * their output. This also prevents processes from overwriting each other's data
					 * if two or more of them write to the capture file at the same time.
					 */
					o_mode |= O_APPEND;
				}
				else
				{
					o_mode |= O_TRUNC;
					if(iof&IOCLOB)
						io_op[2] = '|';
					else if(sh_isoption(SH_NOCLOBBER))
					{
						struct stat sb;
						if(stat(fname,&sb)>=0)
						{
							if(S_ISREG(sb.st_mode))
							{
								errno = EEXIST;
								errormsg(SH_DICT,ERROR_system(1),e_exists,fname);
								UNREACHABLE();
							}
						}
						else
							o_mode |= O_EXCL;
					}
				}
			openit:
				if(flag!=SH_SHOWME)
				{
					if((fd=sh_open(tname?tname:fname,o_mode,RW_ALL)) <0)
					{
						errormsg(SH_DICT,ERROR_system(1),((o_mode&O_CREAT)?e_create:e_open),fname);
						UNREACHABLE();
					}
					if(perm>0)
						fchmod(fd,(mode_t)perm);
				}
			}
			if(pfd >= 0)
			{
				/* the process substitution's /dev/fd/N path has been opened above; drop our copy */
				sh_close(pfd);
				pfd = -1;
			}
		traceit:
			if(traceon && fname)
			{
				if(np)
					sfprintf(sfstderr,"{%s",nv_name(np));
				sfprintf(sfstderr,"%s %s%s%c",io_op,fname,after,iop->ionxt?' ':'\n');
			}
			if(flag==SH_SHOWME)
				continue;
			if(trace && fname)
			{
				char *argv[7], **av=argv;
				av[3] = io_op;
				av[4] = fname;
				av[5] = NULL;
				av[6] = NULL;
				if(iof&IOARITH)
					av[5] = after;
				if(np)
				{
					av[0] = "{";
					av[1] = nv_name(np);
					av[2] = "}";
				}
				else
					av +=3;
				sh_debug(trace,NULL,NULL,av,ARG_NOGLOB);
			}
			if(iof&IOLSEEK)
			{
				Sfio_t *sp = sh.sftable[fn];
				uint8_t fdstatus = sh.fdstatus[fn];
				int r = 0;
				if(!(fdstatus&(IOSEEK|IONOSEEK)))
					fdstatus = sh_iocheckfd(fn,NULL);
				sfsprintf(io_op,sizeof(io_op),"%d\0",fn);
				if(fdstatus==IOCLOSE)
				{
					fname = io_op;
					message = e_file;
					goto fail;
				}
				if(iof&IOARITH)
				{
					if(fdstatus&IONOSEEK)
					{
						fname = io_op;
						message = e_notseek;
						goto fail;
					}
					message = e_badseek;
					if((off = file_offset(fn,fname))<0)
						goto fail;
					if(sp)
					{
						off=sfseek(sp, off, SEEK_SET);
						sfsync(sp);
					}
					else
						off=lseek(fn, off, SEEK_SET);
					if(off<0)
						r = -1;
				}
				else
				{
					regex_t *rp;
					if(!(fdstatus&IOREAD))
					{
						message = e_noread;
						goto fail;
					}
					if(!(rp = regcache(fname, REG_SHELL|REG_NOSUB|REG_NEWLINE|REG_AUGMENTED|REG_FIRST|REG_LEFT|REG_RIGHT, &r)))
					{
						message = e_badpattern;
						goto fail;
					}
					if(!sp)
						sp = sh_iostream(fn,0);
					if(fn<=2 && flag==0 && (fdstatus&IOTTY) && sh_isstate(SH_INTERACTIVE))
					{
						/*
						 * On an interactive shell's terminal, the input is passed on to the
						 * command through a pipe (see sh_pat_handoff()), so save the file
						 * descriptor and its stream to be restored after the command.
						 */
						sh_iosave(fn, indx, NULL);
						if(sfsetfd(sp, fn) < 0)
							sp = sh_iostream(fn,0);
					}
					r=io_patseek(rp,sp,iof);
					if(sp && flag==3)
					{
						/* close stream but not fn */
						sfsetfd(sp,-1);
						sfclose(sp);
					}
				}
				if(r<0)
					goto fail;
				if(flag==3)
					return fn;
				continue;
			}
			if(!np && flag!=3)
			{
				int new_fd;
				if(flag==0 || tname || (flag==1 && fn==1 && (sh.fdstatus[fn]&IONOSEEK) && sh.outpipepid == sh.current_pid))
				{
					if(fd==fn)
					{
						if((new_fd=sh_fcntl(fd,dupflags,10)) > 0)
						{
							fd = new_fd;
							sh_close(fn);
						}
					}
					sh_iosave(fn,indx,tname?fname:(trunc?Empty:NULL));
				}
				else if(!io_localsaved(fn) && sh_subsavefd(fn))
				{
					if(fd==fn)
					{
						if((new_fd=sh_fcntl(fd,dupflags,10)) > 0)
						{
							fd = new_fd;
							sh_close(fn);
						}
					}
					sh_iosave(fn,indx|IOSUBSHELL,tname?fname:NULL);
				}
			}
			if(flag==3)
				return sh_iomovefd(fd,3);  /* ensure FD > 2 to make $(<file) work with std{in,out,err} closed */
			if(fd<0)
			{
				if(sh_inuse(fn) || (fn && fn==sh.infd))
				{
					if(fn>9 || !(sh.inuse_bits&(1<<fn)))
						io_preserve(sh.sftable[fn],fn);
				}
				sh_close(fn);
			}
			if(fd>=0)
			{
				if(np)
				{
					int32_t v;
					fn = fd;
					if(fd<10)
					{
						if((fn=sh_fcntl(fd,dupflags,10)) < 0)
							goto fail;
						if(fn>=sh.lim.open_max && !sh_iovalidfd(fn))
							goto fail;
						if(flag!=2 || sh.subshell)
							sh_iosave(fn,indx|0x10000,tname?fname:(trunc?Empty:NULL));
						sh.fdstatus[fn] = sh.fdstatus[fd];
						sh_close(fd);
						fd = fn;
					}
					nv_unset(np,0);
					nv_onattr(np,NV_INT32);
					v = fn;
					nv_putval(np,(char*)&v, NV_INT32);
					sh_iocheckfd(fd,NULL);
				}
				else
				{
					fd = sh_iorenumber(sh_iomovefd(fd,3),fn);
					if(fn>2 && fn<10)
						sh.inuse_bits |= (1<<fn);
				}
			}
			if(fd>2 && clexec && !(sh.fdstatus[fd]&IOCLEX))
				sh_fcntl(fd,F_SETFD,FD_CLOEXEC);
		}
		else
			goto fail;
	}
	return indx;
fail:
	errormsg(SH_DICT,ERROR_system(1),message,fname);
	UNREACHABLE();
}
/*
 * A file-backed here-doc stream is inherited by forked children while its
 * kernel file position is shared, corrupting concurrent use by parent and
 * background jobs. Detach it, keeping a snapshot for sh_heredocs_ensure().
 */
void sh_heredocs_forkchild(void)
{
	Sfio_t	*sp = sh.heredocs;
	int	fd, snapfd;
	if(!sp || (fd = sffileno(sp)) < 0)
		return;	/* a memory-only stream is already private to each process */
	if((snapfd = sh_fcntl(fd, F_dupfd_cloexec, 10)) < 0)
		return;
#if F_dupfd_cloexec == F_DUPFD
	sh_fcntl(snapfd, F_SETFD, FD_CLOEXEC);
#endif
	heredocs_snap_extent = sfsize(sp);
	heredocs_snap_pos = sftell(sp);
	heredocs_snap_fd = snapfd;
	sh.heredocs = NULL;
	/*
	 * Close the original stream; the snapshot dup FD now keeps the file in this child.
	 *
	 * sh_fork() already synced the stream in the parent before forking (sfsync(NULL) syncs all),
	 * so we can mow safely call sfclose here in the child; the sfsync(f) in sfclose is a no-op.
	 */
	sfclose(sp);
}

/*
 * Read a snapshot chunk at an explicit offset: probed pread(2)
 * where available, else seek+read for this one-off snapshot copy.
 */
static ssize_t heredocs_snapread(void *buf, size_t size, Sfoff_t off)
{
#if _lib_pread
	return pread(heredocs_snap_fd, buf, size, (off_t)off);
#else
	if(lseek(heredocs_snap_fd, (off_t)off, SEEK_SET) != (off_t)off)
		return -1;
	return read(heredocs_snap_fd, buf, size);
#endif
}

/*
 * Return this process's current private here-docs stream,
 * recreating it from the child's snapshot first if needed.
 */
Sfio_t *sh_heredocs_ensure(void)
{
	Sfio_t	*sp;
	char	*buf;
	Sfoff_t	off = 0, left;
	ssize_t	n;
	if(sh.heredocs || heredocs_snap_fd < 0)
		return sh.heredocs;
	if(!(sp = sftmp(0)))
		return NULL;
	sh.heredocs = sp;
	sfset(sp, SFIO_SHARE, 1);	/* its descriptor is inherited by children */
	buf = sh_malloc(SFIO_BUFSIZE);
	for(left = heredocs_snap_extent; left > 0; left -= n)
	{
		do {
			n = heredocs_snapread(buf, left > SFIO_BUFSIZE ? SFIO_BUFSIZE : (size_t)left, off);
		} while(n < 0 && errno == EINTR);
		if(n <= 0 || sfwrite(sp, buf, (size_t)n) != n)
			break;
		off += n;
	}
	free(buf);
	sh_close(heredocs_snap_fd);
	heredocs_snap_fd = -1;
	sfseek(sp, heredocs_snap_pos, SEEK_SET);
	return sp;
}

/*
 * Close the heredocs stream and/or the snapshot descriptor.
 */
void sh_heredocs_close(void)
{
	if(sh.heredocs)
	{
		sfclose(sh.heredocs);
		sh.heredocs = NULL;
	}
	if(heredocs_snap_fd >= 0)
	{
		sh_close(heredocs_snap_fd);
		heredocs_snap_fd = -1;
	}
}

/*
 * Create a tmp file for the here-document
 */
static int io_heredoc(struct ionod *iop, const char *name, int traceon)
{
	Sfio_t		*infile = NULL, *outfile, *tmp;
	int		fd;
	Sfoff_t		off;
	if(!(iop->iofile&IOSTRG) && (iop->iosize==0 || !sh_heredocs_ensure()))
		return sh_open(e_devnull,O_RDONLY);
	/* create an unnamed temporary file */
	if(!(outfile=sftmp(0)))
	{
		errormsg(SH_DICT,ERROR_system(1),e_tmpcreate);
		UNREACHABLE();
	}
	if(iop->iofile&IOSTRG)
	{
		if(traceon)
			sfprintf(sfstderr,"< %s\n",name);
		sfputr(outfile,name,'\n');
	}
	else
	{
		/* the stream is private to this process (see sh_heredocs_forkchild()), so no locking is needed */
		int	fno = sffileno(sh.heredocs);
		off = sftell(sh.heredocs);
		infile = subopen(sh.heredocs,iop->iooffset,iop->iosize);
		if(traceon)
		{
			char *cp = sh_fmtq(iop->iodelim);
			fd = (*cp=='$' || *cp=='\'')?' ':'\\';
			sfprintf(sfstderr," %c%s\n",fd,cp);
			sfdisc(outfile,&tee_disc);
		}
		tmp = outfile;
		if(fno>=0 && !(iop->iofile&IOQUOTE))
			tmp = sftmp(iop->iosize<(ssize_t)IOBSIZE?(size_t)iop->iosize:0);
		if(fno>=0 || (iop->iofile&IOQUOTE))
		{
			/* This is a quoted here-document, not expansion */
			sfmove(infile,tmp,SFIO_UNBOUND,-1);
			sfclose(infile);
			if(sffileno(tmp)>0)
			{
				sfsetbuf(tmp,sh_malloc(IOBSIZE+1),IOBSIZE);
				sfset(tmp,SFIO_MALLOC,1);
			}
			sfseek(sh.heredocs,off,SEEK_SET);
			sfseek(tmp,0,SEEK_SET);
			infile = tmp;
		}
		if(!(iop->iofile&IOQUOTE))
		{
			sh_machere(infile,outfile,iop->ioname);
			if(infile)
				sfclose(infile);
		}
	}
	/* close stream outfile, but save file descriptor */
	fd = sffileno(outfile);
	sfsetfd(outfile,-1);
	sfclose(outfile);
	if(traceon && !(iop->iofile&IOSTRG))
		sfputr(sfstderr,iop->ioname,'\n');
	lseek(fd,0,SEEK_SET);
	sh.fdstatus[fd] = IOREAD;
	return fd;
}

/*
 * This write discipline also writes the output on standard error
 * This is used when tracing here-documents
 */
static ssize_t tee_write(Sfio_t *iop,const void *buff,size_t n,Sfdisc_t *unused)
{
	NOT_USED(unused);
	sfwrite(sfstderr,buff,n);
	return write(sffileno(iop),buff,n);
}

/*
 * copy file <origfd> into a save place
 * The saved file is set close-on-exec
 * if <origfd> < 0, then -origfd is saved, but not duped so that it
 *   will be closed with sh_iorestore.
 */
void sh_iosave(int origfd, int oldtop, char *name)
{
	int savefd;
	int flag = (oldtop&(IOSUBSHELL|IOPICKFD));
	void *comsub = (origfd == 1) ? sh_comsubout(sh.sftable[1]) : NULL;
	oldtop &= ~(IOSUBSHELL|IOPICKFD);
	/* see if already saved, only save once */
	for(savefd=sh.topfd; --savefd>=oldtop; )
	{
		if(filemap[savefd].orig_fd == origfd)
			return;
	}
	/* make sure table is large enough */
	if(sh.topfd >= (ssize_t)filemapsize)
	{
		char 	*cp, *oldptr = (char*)filemap;
		char 	*oldend = (char*)&filemap[filemapsize];
		long	moved;
		filemap = (struct fdsave*)sh_realloc(filemap,(filemapsize+8)*sizeof(struct fdsave));
		filemapsize += 8;
		if(moved = (char*)filemap - oldptr)
		{
			for(savefd=sh.lim.open_max; --savefd>=0; )
			{
				cp = (char*)sh.fdptrs[savefd];
				if(cp >= oldptr && cp < oldend)
					sh.fdptrs[savefd] = (int*)(cp+moved);
			}
		}
	}
	if(origfd <0)
	{
		/* for process substitution using /dev/fd */
		savefd = origfd;
		origfd = -origfd;
	}
	else if(flag&IOPICKFD)
		savefd = -1;
	else
	{
		if((savefd = sh_fcntl(origfd, F_dupfd_cloexec, 10)) < 0 && errno!=EBADF)
		{
			sh.toomany=1;
			((struct checkpt*)sh.jmplist)->mode = SH_JMPERREXIT;
			errormsg(SH_DICT,ERROR_system(1),e_toomany);
			UNREACHABLE();
		}
	}
	filemap[sh.topfd].tname = name;
	filemap[sh.topfd].subshell = (flag&IOSUBSHELL);
	filemap[sh.topfd].orig_fd = origfd;
	filemap[sh.topfd].comsub = comsub;
	filemap[sh.topfd].comsubpipe = 0;
#if SHOPT_SPAWN
	filemap[sh.topfd].restored = 0;
#endif  /* SHOPT_SPAWN */
	filemap[sh.topfd++].save_fd = savefd;
	if(savefd >=0)
	{
		Sfio_t* sp = sh.sftable[origfd];
		/* make saved file close-on-exec */
		if(F_dupfd_cloexec == F_DUPFD)
			sh_fcntl(savefd,F_SETFD,FD_CLOEXEC);
		if(origfd==job.fd)
			job.fd = savefd;
		sh.fdstatus[savefd] = sh.fdstatus[origfd];
		sh.fdptrs[savefd] = &filemap[sh.topfd-1].save_fd;
		if(!(sh.sftable[savefd]=sp))
			return;
		sfsync(sp);
		if(origfd <=2)
		{
			/* copy standard stream to new stream */
			sp = sfswap(sp,NULL);
			sh.sftable[savefd] = sp;
		}
		else
			sh.sftable[origfd] = NULL;
	}
}

/*
 * Return nonzero if command substitution <comsub>'s output capture stream is
 * saved in a local (non-subshell) redirection entry, i.e., it will be restored
 * when the currently active command finishes.
 */
int sh_comsubsaved(void *comsub)
{
	int fd;
	for(fd = sh.topfd - 1; fd >= 0; fd--)
		if(filemap[fd].comsub == comsub && !filemap[fd].subshell)
			return 1;
	return 0;
}

/*
 * In a forked command substitution child, replace the saved local stdout
 * redirection entry (which holds the comsub's output capture stream) with
 * pipe write end <pv[1]>, so sh_iorestore() connects standard output to the
 * pipe when restoring that redirection.
 */
void sh_iocomsubpipe(void *comsub, int pv[2])
{
	int fd, savefd;
	Sfio_t *sp;
	for(fd = sh.topfd - 1; fd >= 0; fd--)
		if(filemap[fd].comsub == comsub && !filemap[fd].subshell)
			break;
	sh_close(pv[0]);
	if(fd < 0)
	{
		sh_close(pv[1]);
		errormsg(SH_DICT,ERROR_SYSTEM|ERROR_PANIC,"could not find saved command substitution stdout");
		UNREACHABLE();
	}
	if((savefd = filemap[fd].save_fd) >= 0)
	{
		sp = sh.sftable[savefd];
		sh.sftable[savefd] = NULL;
		if(sp)
		{
			sfpurge(sp);
			if(sffileno(sp) >= 0)
				sfsetfd(sp,-1);
			sfclose(sp);
		}
		sh_close(savefd);
	}
	filemap[fd].save_fd = pv[1];
	filemap[fd].comsubpipe = 1;
	sh.fdstatus[pv[1]] = IONOSEEK|IOWRITE;
}

/*
 *  close all saved file descriptors
 */
void	sh_iounsave(void)
{
	int fd, savefd, newfd;
	for(newfd=fd=0; fd < sh.topfd; fd++)
	{
		if((savefd = filemap[fd].save_fd)< 0)
			filemap[newfd++] = filemap[fd];
		else
		{
			sh.sftable[savefd] = NULL;
			sh_close(savefd);
		}
	}
	sh.topfd = newfd;
}

/*
 *  restore saved file descriptors from <last> on
 */
void	sh_iorestore(int last, int jmpval)
{
	int origfd, savefd, fd;
	int flag = (last&IOSUBSHELL);
	last &= ~IOSUBSHELL;
	for (fd = sh.topfd - 1; fd >= last; fd--)
	{
#if SHOPT_SPAWN
		if(filemap[fd].restored)
			continue;	/* standard error was restored by sh_iorestore_stderr() */
#endif /* SHOPT_SPAWN */
		if(!flag && filemap[fd].subshell)
			continue;
		if(jmpval==SH_JMPSCRIPT)
		{
			if ((savefd = filemap[fd].save_fd) >= 0)
			{
				sh.sftable[savefd] = NULL;
				sh_close(savefd);
			}
			continue;
		}
		origfd = filemap[fd].orig_fd;
		if(origfd<0)
		{
			/* this should never happen */
			savefd = filemap[fd].save_fd;
			sh.sftable[savefd] = NULL;
			sh_close(savefd);
			return;
		}
		if(filemap[fd].comsubpipe && (savefd = filemap[fd].save_fd) >= 0)
		{
			sh_iorenumber(savefd,origfd);
			continue;
		}
		if(filemap[fd].tname == Empty && sh.exitval==0)
		{
			sfsync(NULL);
			ftruncate(origfd,lseek(origfd,0,SEEK_CUR));
		}
		else if(filemap[fd].tname)
			io_usename(filemap[fd].tname,NULL,origfd,sh.exitval?2:1);
		sh_close(origfd);
		if ((savefd = filemap[fd].save_fd) >= 0)
		{
			sh_fcntl(savefd, F_DUPFD, origfd);
			if(savefd==job.fd)
				job.fd=origfd;
			/* F_DUPFD unsets close-on-exec; restore it */
			if(sh.fdstatus[savefd]&IOCLEX)
				sh_fcntl(origfd,F_SETFD,FD_CLOEXEC);
			if(origfd<=2)
			{
				sfswap(sh.sftable[savefd],sh.sftable[origfd]);
				if(origfd==0)
					sh.st.ioset = 0;
			}
			else
				sh.sftable[origfd] = sh.sftable[savefd];
			sh.sftable[savefd] = NULL;
			sh_close(savefd);
		}
		else
			sh.fdstatus[origfd] = IOCLOSE;
	}
	if(!flag)
	{
		/* keep file descriptors for subshell restore */
		for (fd = last ; fd < sh.topfd; fd++)
		{
			if(filemap[fd].subshell)
				filemap[last++] = filemap[fd];
		}
	}
	if(last < sh.topfd)
		sh.topfd = last;
}

#if SHOPT_SPAWN
/*
 * Restore standard error to the state it had before the command's own
 * redirections were applied since <last>, so that job_wait()'s messages,
 * such as those reporting that the command was terminated by a signal, are
 * not subject to them while job_wait() is running. Like sh_iorestore(),
 * this restores the standard error stream and its attributes, not just the
 * file descriptor. It marks the entry so that sh_iorestore() skips it.
 */
void	sh_iorestore_stderr(int last)
{
	int	fd, savefd;
	for (fd = sh.topfd - 1; fd >= last; fd--)
	{
		if (filemap[fd].orig_fd != 2)
			continue;
		if ((savefd = filemap[fd].save_fd) < 0)
			return;
		sfsync(sfstderr);
		if (filemap[fd].tname && filemap[fd].tname != Empty)
		{
			/*
			 * A '>;' temporary file can only be finalised once the command's
			 * exit status is known, so leave this entry for sh_iorestore().
			 * Accept the inevitable cost of restoring the FD a second time.
			 */
			ast_close(2);			/* avoid sh_close() here; the Sfio stream must survive for now */
			fcntl(savefd, F_DUPFD, 2);	/* sh_fcntl() redundant here; sh_iorestore() will update FD bookkeeping */
			return;
		}
		/* do a full restore of FD 2 */
		sh_close(2);
		if (sh_fcntl(savefd, F_DUPFD, 2) < 0)
			return;
		if (savefd == job.fd)
			job.fd = 2;
		if (sh.fdstatus[savefd] & IOCLEX)
			sh_fcntl(2, F_SETFD, FD_CLOEXEC);
		sfswap(sh.sftable[savefd], sh.sftable[2]);
		sh.sftable[savefd] = NULL;
		sh_close(savefd);
		/* mark as restored so the next sh_iorestore() call will skip this FD */
		filemap[fd].restored = 1;
		return;
	}
}
#endif /* SHOPT_SPAWN */

/*
 * returns access information on open file <fd>
 * returns -1 for failure, 0 for success
 * <mode> is the same as for access()
 */
int sh_ioaccess(int fd,int mode)
{
	uint8_t flags;
	if(mode==X_OK)
		return -1;
	if((flags=sh_iocheckfd(fd,NULL))!=IOCLOSE)
	{
		if(mode==F_OK)
			return 0;
		if(mode==R_OK && (flags&IOREAD))
			return 0;
		if(mode==W_OK && (flags&IOWRITE))
			return 0;
	}
	return -1;
}

/*
 *  Handle interrupts for slow streams
 */
static int slowexcept(Sfio_t *iop,int type,void *data,Sfdisc_t *handle)
{
	int	fno, m;
	ssize_t	n;
	if(type==SFIO_DPOP || type==SFIO_FINAL)
		free(handle);
	if(type==SFIO_WRITE && ERROR_PIPE(errno))
	{
		sfpurge(iop);
		return -1;
	}
	if(type!=SFIO_READ)
		return 0;
	/*
	 * EOF (data == 0): errno is meaningless; a stale EAGAIN/EINTR from
	 * an unrelated call must not be taken as a transient read failure.
	 */
	if(data && *(ssize_t*)data == 0)
		return 0;
	if(sh.trapnote & SH_SIGPENDING)
		sh_sigprocess();
	if((sh.trapnote&(SH_SIGSET|SH_SIGTRAP)) && errno!=EIO && errno!=ENXIO)
		errno = EINTR;
	fno = sffileno(iop);
	if((n=sfvalue(iop))<=0)
	{
#ifndef FNDELAY
#   ifdef O_NDELAY
		if(errno==0 && (m=fcntl(fno,F_GETFL,0))&O_NDELAY)
		{
			m &= ~O_NDELAY;
			fcntl(fno, F_SETFL, m);
			return 1;
		}
#   endif /* O_NDELAY */
#endif /* !FNDELAY */
#ifdef O_NONBLOCK
		if(errno==EAGAIN)
		{
			m = fcntl(fno,F_GETFL,0);
			m &= ~O_NONBLOCK;
			fcntl(fno, F_SETFL, m);
			return 1;
		}
#endif /* O_NONBLOCK */
		if(errno!=EINTR)
			return 0;
		else if(sh.bltinfun && (sh.trapnote&SH_SIGTRAP) && sh.lastsig)
			return -1;
		m=1;
		sh_onstate(SH_TTYWAIT);
	}
	else
		m = 0;
	if(sh.bltinfun && sh.bltindata.sigset)
		return -1;
	errno = 0;
	if(sh.trapnote&SH_SIGSET)
	{
		if(isatty(fno))
			sfputc(sfstderr,'\n');
		sh_exit(SH_EXITSIG);
	}
	if(sh.trapnote&SH_SIGTRAP)
		sh_chktrap();
	return m;
}

/*
 * called when slowread times out
 */
static void time_grace(void *handle)
{
	NOT_USED(handle);
	timeout = NULL;
	if(sh_isstate(SH_GRACE))
	{
		sh_offstate(SH_GRACE);
		if(!sh_isstate(SH_INTERACTIVE))
			return;
		((struct checkpt*)sh.jmplist)->mode = SH_JMPEXIT;
		errormsg(SH_DICT,2,e_timeout);
		sh.trapnote |= SH_SIGSET;
		return;
	}
	errormsg(SH_DICT,0,e_timewarn);
	sh_onstate(SH_GRACE);
	sigrelease(SIGALRM);
	sh.trapnote |= SH_SIGTRAP;
}

/*
 * Read whatever input is available from a non-seekable file descriptor such as
 * a pipe or a terminal, without waiting for a record delimiter. Used by the
 * read built-in for the -n and -N options, which must return as soon as any
 * input has been read. Unlike ed_read(), do not read a whole record, as that
 * would block until the delimiter (usually a newline) arrives.
 */
static ssize_t pipereadavail(int fd, void *buff, size_t size)
{
	Shwait_f waitevent = sh.waitevent;
	ssize_t ret = -1;
	sh.waitevent = NULL;
	errno = EINTR;
	while(ret < 0 && errno == EINTR)
	{
		if(sh.trapnote & SH_SIGPENDING)
			sh_sigprocess();
		if(sh.trapnote&(SH_SIGSET|SH_SIGTRAP))
			break;
		errno = 0;
		if(!waitevent || (ret = (*waitevent)(fd,-1L,0)) >= 0)
			ret = read(fd,buff,size);
	}
	sh.waitevent = waitevent;
	return ret;
}

static ssize_t piperead(Sfio_t *iop,void *buff,size_t size,Sfdisc_t *handle)
{
	int fd = sffileno(iop);
	ssize_t ret;
	if(sh.trapnote & SH_SIGPENDING)
		sh_sigprocess();
	if(job.waitsafe && job.savesig)
	{
		job_lock();
		job_unlock();
	}
	if(sh.trapnote & SH_SIGTRAPBITS)
	{
		errno = EINTR;
		return -1;
	}
	if(sh_isstate(SH_INTERACTIVE) && fd==0 && io_prompt(iop,sh.nextprompt)<0 && errno==EIO)
		return 0;
	sh_onstate(SH_TTYWAIT);
	if(sh.readavail)
		ret = pipereadavail(fd,buff,size);
	else
		ret = sfrd(iop,buff,size,handle);
	sh_offstate(SH_TTYWAIT);
	return ret;
}
/*
 * This is the read discipline that is applied to slow devices
 * This routine takes care of prompting for input
 */
static ssize_t slowread(Sfio_t *iop,void *buff,size_t size,Sfdisc_t *handle)
{
	int	(*readf)(void*, int, char*, int, int);
	int	n, fno;
	ssize_t	rsize, reedit = 0;
	NOT_USED(handle);
#if SHOPT_ESH
	if(sh_isoption(SH_EMACS) || sh_isoption(SH_GMACS))
		readf = ed_emacsread;
	else
#endif	/* SHOPT_ESH */
#if SHOPT_VSH
	/* vi handles the no-editor mode as well */
	readf = ed_viread;
#else
	readf = ed_read;
#endif	/* SHOPT_VSH */
	if(sh.trapnote & SH_SIGPENDING)
		sh_sigprocess();
	if(sh.trapnote & SH_SIGTRAPBITS)
	{
		errno = EINTR;
		return -1;
	}
	fno = sffileno(iop);
#ifdef O_NONBLOCK
	if((n=fcntl(fno,F_GETFL,0))!=-1 && n&O_NONBLOCK)
	{
		n &= ~O_NONBLOCK;
		fcntl(fno, F_SETFL, n);
	}
#endif /* O_NONBLOCK */
	while(1)
	{
#if SHOPT_ESH || SHOPT_VSH
		/*
		 * Switch to raw mode before displaying the prompt so that input
		 * typed immediately after the prompt is not processed and echoed
		 * by the terminal driver in canonical mode.
		 */
		if(readf != ed_read)
			tty_raw(ERRIO,0);
#endif
		if(io_prompt(iop,sh.nextprompt)<0 && errno==EIO)
		{
#if SHOPT_ESH || SHOPT_VSH
			tty_cooked(ERRIO);
#endif
			return 0;
		}
		if(sh.timeout)
			timeout = sh_timeradd((Sfulong_t)(sh_isstate(SH_GRACE)?1000UL*TGRACE:1000UL*(unsigned)sh.timeout),0,time_grace,&sh);
		rsize = (*readf)(sh.ed_context, fno, (char*)buff, (int)size, (int)reedit);
		if(timeout)
			sh_timerdel(timeout);
		timeout = NULL;
#if SHOPT_HISTEXPAND
		if(rsize > 0 && *(char*)buff != '\n' && sh.nextprompt==1 && sh_isoption(SH_HISTEXPAND))
		{
			char *xp;
			int r;
			((char*)buff)[rsize] = '\0';
			r = hist_expand(buff, &xp);
			if(r == HIST_PRINT && xp)
			{
				/* !event:p -- print history expansion without executing */
				sfputr(sfstderr, xp, -1);
				continue;
			}
			if((r & (HIST_EVENT|HIST_PRINT)) && !(r & HIST_ERROR) && xp)
			{
				strlcpy(buff, xp, size);
				rsize = (ssize_t)strlen(buff);
#if SHOPT_ESH || SHOPT_VSH
				if(!sh_isoption(SH_HISTVERIFY) || readf==ed_read)
#endif /* SHOPT_ESH || SHOPT_VSH */
				{
					sfputr(sfstderr, xp, -1);
					break;
				}
				reedit = rsize - 1;
				continue;
			}
#if SHOPT_ESH || SHOPT_VSH
			if((r & HIST_ERROR) && sh_isoption(SH_HISTREEDIT))
			{
				reedit  = rsize - 1;
				continue;
			}
#endif /* SHOPT_ESH || SHOPT_VSH */
			if(r & (HIST_ERROR|HIST_PRINT))
			{
				*(char*)buff = '\n';
				rsize = 1;
			}
		}
#endif /* SHOPT_HISTEXPAND */
		break;
	}
	return rsize;
}

/*
 * This is the read discipline that is applied to scripts that are read line by
 * line from a non-seekable, non-tty file, such as a pipe. In this mode, the
 * buffer will only contain one line at a time. However, individual lines may
 * be read in chunks (e.g. on macOS, 8KiB chunks if reading from a socketpair).
 *
 * Returns the length of the line read, including the terminating '\n' (if any).
 */
static ssize_t scriptpiperead(Sfio_t *iop, void *buff, size_t buffsize, Sfdisc_t *handle)
{
	ssize_t	ibuffsize = (ssize_t)buffsize, chunksize;
	char	*ibuff = buff, at_eol;
	NOT_USED(handle);
	/* Read up to one 'record' (line) without timeout, without
	 * peeking, allowing input in chunks until the buffer is full.
	 * Note: sfpkrd returns 0 for end of file, < 0 for error. */
	do {
		chunksize = sfpkrd(sffileno(iop), ibuff, (size_t)ibuffsize, '\n', -1L, -1);
		if (chunksize < 0)
			return -1;
		at_eol = chunksize==0 || ibuff[chunksize - 1]=='\n';
		ibuff += chunksize;
		ibuffsize -= chunksize;
	} while (!at_eol && ibuffsize > 0);
	/* Don't allow a line to cross buffer boundaries. */
	if (!at_eol)
	{
		errormsg(SH_DICT, ERROR_exit(0), "input line %d too long", sh.inlineno);
		errno = ERANGE;
		return -1;
	}
	return (ssize_t)(ibuff - (char*)buff);
}

/*
 * check and return the attributes for a file descriptor
 *
 * for seekable files, optionally store the file size obtained with fstat in *filesize_p
 */
uint8_t sh_iocheckfd(int fd, ssize_t *filesize_p)
{
	struct stat	statb;
	uint8_t		n;
	int		fstatresult = -2;
	if((n=sh.fdstatus[fd])&IOCLOSE)
		goto bail;
	if(!(n&(IOREAD|IOWRITE)))
	{
		int	flags;
		if((flags=fcntl(fd,F_GETFL,0)) < 0)
		{
			n = IOCLOSE;
			goto bail;
		}
		if((flags&O_ACCMODE)!=O_WRONLY)
			n |= IOREAD;
		if((flags&O_ACCMODE)!=O_RDONLY)
			n |= IOWRITE;
	}
	if(!(n&(IOSEEK|IONOSEEK)))
	{
		if(tty_check(fd))
			n |= IOTTY|IONOSEEK;
		else if((fstatresult = fstat(fd,&statb)) < 0)
			goto bail;
		else if(lseek(fd,0,SEEK_CUR)<0)
		{
			n |= IONOSEEK;
#ifdef S_ISSOCK
			if(S_ISSOCK(statb.st_mode))
				n |= IOREAD|IOWRITE;
#endif /* S_ISSOCK */
		}
		else if(S_ISFIFO(statb.st_mode)
#ifdef S_ISSOCK
			|| S_ISSOCK(statb.st_mode)
#endif /* S_ISSOCK */
		)
			n |= IONOSEEK;
		else
			n |= IOSEEK;
	}
	if(fd==0)
		n &= ~IOWRITE;
	else if(fd==1 || fd==2)
		n &= ~IOREAD;
	if (filesize_p && fstatresult < -1)
		fstatresult = fstat(fd,&statb);
bail:
	if (filesize_p)
		*filesize_p = fstatresult >= 0 ? (ssize_t)statb.st_size : -1;
	return sh.fdstatus[fd] = n;
}

/*
 * Display prompt PS<flag> on standard error
 */
static int	io_prompt(Sfio_t *iop,int flag)
{
	char *cp;
	char buff[1];
	char *endprompt;
	static short cmdno;
	int sfflags;
	if(flag<3 && !sh_isstate(SH_INTERACTIVE))
		flag = 0;
	if(flag==2 && sfpkrd(sffileno(iop),buff,1,'\n',0,1) >= 0)
		flag = 0;
	if(flag==0)
		return sfsync(sfstderr);
	sfflags = sfset(sfstderr,SFIO_SHARE|SFIO_PUBLIC|SFIO_READ,0);
	if(!(sh.prompt=(char*)sfreserve(sfstderr,0,0)))
		sh.prompt = "";
	switch(flag)
	{
		case 1:
		{
			int c;
			sh_lexopen(sh.lex_context, 0);   /* reset lexer state */
			cp = sh_mactry(nv_getval(sh_scoped(PS1NOD)));
			sh.exitval = 0;  /* avoid sending a signal on termination */
			for(;c= *cp;cp++)
			{
				if(c==HIST_CHAR)
				{
					/* look at next character */
					c = *++cp;
					/* print out line number if not !! */
					if(c!= HIST_CHAR)
						sfprintf(sfstderr,"%d", sh.hist_ptr?(int)sh.hist_ptr->histind:++cmdno);
					if(c==0)
						break;
				}
				sfputc(sfstderr,c);
			}
			break;
		}
		case 2:
		{
			/* PS2 prompt. Save stack state to avoid corrupting command substitutions
			 * in case we're executing a PS2.get discipline function at parse time. */
			ptrdiff_t  savestacktop  = stktell(sh.stk);
			void       *savestackptr = stkfreeze(sh.stk,0);
			if (cp = nv_getval(sh_scoped(PS2NOD)))
				sfputr(sfstderr,cp,-1);
			/* Restore the stack. (If nv_getval ran a PS2.get discipline, this may free the space cp points to.) */
			stkset(sh.stk, savestackptr, savestacktop);
			break;
		}
		case 3:
			if (cp = nv_getval(sh_scoped(PS3NOD)))
				sfputr(sfstderr,cp,-1);
			break;
	}
	if(*sh.prompt && (endprompt=(char*)sfreserve(sfstderr,0,0)))
		*endprompt = 0;
	sfset(sfstderr,sfflags&SFIO_READ|SFIO_SHARE|SFIO_PUBLIC,1);
	return sfsync(sfstderr);
}

/*
 * This discipline is inserted on write pipes to prevent SIGPIPE
 * from causing an infinite loop
 */
static int pipeexcept(Sfio_t* iop, int mode, void *data, Sfdisc_t* handle)
{
	NOT_USED(data);
	if(mode==SFIO_DPOP || mode==SFIO_FINAL)
		free(handle);
	else if(mode==SFIO_WRITE && ERROR_PIPE(errno))
	{
		sfpurge(iop);
		return -1;
	}
	return 0;
}

/*
 * keep track of each stream that is opened and closed
 */
static void	sftrack(Sfio_t* sp, int flag, void* data)
{
	int fd = sffileno(sp);
	struct checkpt *pp;
	int mode;
	int newfd = (int)integralof(data);
	if(flag==SFIO_SETFD || flag==SFIO_CLOSING)
	{
		if(newfd<0)
			flag = SFIO_CLOSING;
		if(fdnotify)
			(*fdnotify)(sffileno(sp),flag==SFIO_CLOSING?-1:newfd);
	}
#ifdef DEBUG
	if(flag==SFIO_READ || flag==SFIO_WRITE)
	{
		char *z = fmtint(sh.current_pid,0);
		write(ERRIO,z,strlen(z));
		write(ERRIO,": ",2);
		write(ERRIO,"attempt to ",11);
		if(flag==SFIO_READ)
			write(ERRIO,"read from",9);
		else
			write(ERRIO,"write to",8);
		write(ERRIO," locked stream\n",15);
		return;
	}
#endif
	if(fd<0 || fd==PSEUDOFD || (fd>=sh.lim.open_max && !sh_iovalidfd(fd)))
		return;
	if(sh_isstate(SH_NOTRACK))
		return;
	mode = sfset(sp,0,0);
	if(sp==sh.heredocs && fd < 10 && flag==SFIO_SETFD)
		fd = sfsetfd_cloexec(sp,10);
	if(sp==sh.heredocs && flag==SFIO_SETFD)
		sfset(sp,SFIO_SHARE,1);	/* a string stream may have just become a shared file */
	if(fd < 3)
		return;
	if(flag==SFIO_NEW)
	{
		if(!sh.sftable[fd] && (sh.fdstatus[fd]==IOCLOSE || sh.fdstatus[fd]==IOHIST))
		{
			uint8_t fdstatus = (mode&SFIO_WRITE)?IOWRITE:0;
			sh.sftable[fd] = sp;
			if(mode&SFIO_READ)
				fdstatus |= IOREAD;
			if(sh.fdstatus[fd]==IOHIST)
				fdstatus |= IOCLEX;  /* the file descriptor has the close-on-exec bit */
			sh.fdstatus[fd] = fdstatus;
			sh_iostream(fd,0);
		}
		if((pp=(struct checkpt*)sh.jmplist) && pp->mode==SH_JMPCMD)
		{
			struct openlist *item;
			/*
			 * record open file descriptors so they can
			 * be closed in case a longjmp prevents
			 * built-ins from cleanup
			 */
			item = sh_malloc(sizeof(struct openlist));
			item->strm = sp;
			item->next = pp->olist;
			pp->olist = item;
		}
		if(fdnotify)
			(*fdnotify)(-1,sffileno(sp));
	}
	else if(flag==SFIO_CLOSING || (flag==SFIO_SETFD  && newfd<=2))
	{
		sh.sftable[fd] = NULL;
		sh.fdstatus[fd]=IOCLOSE;
		if(pp=(struct checkpt*)sh.jmplist)
		{
			struct openlist *item;
			for(item=pp->olist; item; item=item->next)
			{
				if(item->strm == sp)
				{
					item->strm = NULL;
					break;
				}
			}
		}
	}
}

struct eval
{
	Sfdisc_t	disc;
	char		**argv;
	char		addspace;
};

/*
 * Create a stream consisting of a space separated argv[] list
 */
Sfio_t *sh_sfeval(char *argv[])
{
	Sfio_t *iop;
	char *cp;
	if(argv[1])
		cp = "";
	else
		cp = argv[0];
	iop = sfopen(NULL,(char*)cp,"s");
	if(argv[1])
	{
		struct eval *ep;
		ep = sh_malloc(sizeof(struct eval));
		ep->disc = eval_disc;
		ep->argv = argv;
		ep->addspace  = 0;
		sfdisc(iop,&ep->disc);
	}
	return iop;
}

/*
 * This code gets called whenever an end of string is found with eval
 */
static int eval_exceptf(Sfio_t *iop,int type, void *data, Sfdisc_t *handle)
{
	struct eval *ep = (struct eval*)handle;
	char	*cp;
	size_t	len;
	NOT_USED(data);
	/* no more to do */
	if(type!=SFIO_READ || !(cp = ep->argv[0]))
	{
		if(type==SFIO_CLOSING)
			sfdisc(iop,SFIO_POPDISC);
		else if(ep && (type==SFIO_DPOP || type==SFIO_FINAL))
			free(ep);
		return 0;
	}

	if(!ep->addspace)
	{
		/* get the length of this string */
		len = strlen(cp);
		/* move to next string */
		ep->argv++;
	}
	else /* insert space between arguments */
	{
		len = 1;
		cp = " ";
	}
	/* insert the new string */
	sfsetbuf(iop,cp,len);
	ep->addspace = !ep->addspace;
	return 1;
}

/*
 * This routine returns a stream pointer to a segment of length <size> from
 * the stream <sp> starting at offset <offset>
 * The stream can be read with the normal stream operations
 */
static Sfio_t *subopen(Sfio_t* sp, off_t offset, Sfoff_t size)
{
	struct subfile *disp;
	if(sfseek(sp,offset,SEEK_SET) <0)
		return NULL;
	disp = (struct subfile*)sh_malloc(sizeof(struct subfile)+IOBSIZE+1);
	disp->disc = sub_disc;
	disp->oldsp = sp;
	disp->offset = offset;
	disp->size = disp->left = size;
	sp = sfnew(NULL,(char*)(disp+1),IOBSIZE,PSEUDOFD,SFIO_READ);
	sfdisc(sp,&disp->disc);
	return sp;
}

/*
 * read function for subfile discipline
 */
static ssize_t subread(Sfio_t* sp,void* buff,size_t size,Sfdisc_t* handle)
{
	struct subfile *disp = (struct subfile*)handle;
	ssize_t	n;
	NOT_USED(sp);
	sfseek(disp->oldsp,disp->offset,SEEK_SET);
	if(disp->left == 0)
		return 0;
	if(size > (size_t)disp->left)
		size = (size_t)disp->left;
	disp->left -= (Sfoff_t)size;
	n = sfread(disp->oldsp,buff,(size_t)size);
	if(size>0)
		disp->offset += (off_t)size;
	return n;
}

/*
 * exception handler for subfile discipline
 */
static int subexcept(Sfio_t* sp,int mode, void *data, Sfdisc_t* handle)
{
	struct subfile *disp = (struct subfile*)handle;
	NOT_USED(data);
	if(mode==SFIO_CLOSING)
	{
		sfdisc(sp,SFIO_POPDISC);
		sfsetfd(sp,-1);
		return 0;
	}
	else if(disp && (mode==SFIO_DPOP || mode==SFIO_FINAL))
	{
		free(disp);
		return 0;
	}
	else if (mode==SFIO_ATEXIT)
	{
		sfdisc(sp, SFIO_POPDISC);
		return 0;
	}
	else if(mode==SFIO_READ)
		return 0;
	return -1;
}

#define LBLSIZ	3	/* size of label field and interfield spacing */
/*
 * print a list of arguments in columns
 */
void	sh_menu(Sfio_t *outfile,int argn,char *argv[])
{
	int i,j;
	char **arg;
	int nrow, ncol=1, ndigits=1;
	int wsize = ed_window();
	size_t fldsize;
	nrow = 2 * (sh.lines / 3) + 1;	/* number of rows before going to multi-columns */
	for(i=argn;i >= 10;i /= 10)
		ndigits++;
	if(argn < nrow)
	{
		nrow = argn;
		goto skip;
	}
	i = 0;
	for(arg=argv; *arg;arg++)
		if ((j = (int)sh_strwidth(*arg)) > i)
			i = j;
	i += (ndigits+LBLSIZ);
	if(i < wsize)
		ncol = wsize/i;
	if(argn <= nrow*ncol)
		ncol = 1 + (argn-1)/nrow;
	nrow = 1 + (argn-1)/ncol;
skip:
	fldsize = (size_t)((wsize/ncol)-(ndigits+LBLSIZ));
	for(i=0;i<nrow;i++)
	{
		if(sh.trapnote&SH_SIGSET)
			return;
		j = i;
		while(1)
		{
			arg = argv+j;
			sfprintf(outfile,"%*d) %s",ndigits,j+1,*arg);
			j += nrow;
			if(j >= argn)
				break;
			sfnputc(outfile, ' ', fldsize - sh_strwidth(*arg));
		}
		sfputc(outfile,'\n');
	}
}

#undef read
/*
 * shell version of read() for user added builtins
 */
ssize_t sh_read(int fd, void* buff, size_t n)
{
	Sfio_t *sp;
	if(sp=sh.sftable[fd])
		return sfread(sp,buff,n);
	else
		return read(fd,buff,n);
}

#undef write
/*
 * shell version of write() for user added builtins
 */
ssize_t sh_write(int fd, const void* buff, size_t n)
{
	Sfio_t *sp;
	if(sp=sh.sftable[fd])
		return sfwrite(sp,buff,n);
	else
		return write(fd,buff,n);
}

#undef lseek
/*
 * shell version of lseek() for user added builtins
 */
off_t sh_seek(int fd, off_t offset, int whence)
{
	Sfio_t *sp;
	if((sp=sh.sftable[fd]) && (sfset(sp,0,0)&(SFIO_READ|SFIO_WRITE)))
		return sfseek(sp,offset,whence);
	else
		return lseek(fd,offset,whence);
}

#undef dup
int sh_dup(int old)
{
	int fd = dup(old);
	if(fd>=0)
	{
		if(sh.fdstatus[old] == IOCLOSE)
			sh.fdstatus[old] = 0;
		sh.fdstatus[fd] = (sh.fdstatus[old]&~IOCLEX);
		if(fdnotify)
			(*fdnotify)(old,fd);
	}
	return fd;
}

#undef fcntl
int sh_fcntl(int fd, int op, ...)
{
	int newfd, arg;
	va_list		ap;
	va_start(ap, op);
	arg =  va_arg(ap, int) ;
	va_end(ap);
	newfd = fcntl(fd,op,arg);
	if(newfd>=0) switch(op)
	{
	    case F_DUPFD:
#if F_dupfd_cloexec != F_DUPFD
	    case F_dupfd_cloexec:
#endif
		if(sh.fdstatus[fd] == IOCLOSE)
			sh.fdstatus[fd] = 0;
		if(newfd>=sh.lim.open_max)
			sh_iovalidfd(newfd);
#if F_dupfd_cloexec != F_DUPFD
		if(op==F_DUPFD)
			sh.fdstatus[newfd] = (sh.fdstatus[fd]&~IOCLEX);
		else
			sh.fdstatus[newfd] = (sh.fdstatus[fd]|IOCLEX);
#else
		sh.fdstatus[newfd] = (sh.fdstatus[fd]&~IOCLEX);
#endif
		if(fdnotify)
			(*fdnotify)(fd,newfd);
		break;
	    case F_SETFD:
		if(sh.fdstatus[fd] == IOCLOSE)
			sh.fdstatus[fd] = 0;
		if(arg&FD_CLOEXEC)
			sh.fdstatus[fd] |= IOCLEX;
		else
			sh.fdstatus[fd] &= ~IOCLEX;
	}
	return newfd;
}

#undef umask
mode_t	sh_umask(mode_t m)
{
	sh.mask = m;
	return umask(m);
}

/*
 * give file descriptor <fd> and <mode>, return an iostream pointer
 * <mode> must be SFIO_READ or SFIO_WRITE
 * <fd> must be a non-negative number ofr SH_IOCOPROCESS or SH_IOHISTFILE.
 * returns NULL on failure and may set errno.
 */
Sfio_t *sh_iogetiop(int fd, int mode)
{
	uint8_t n;
	Sfio_t *iop = NULL;
	if(mode!=SFIO_READ && mode!=SFIO_WRITE)
	{
		errno = EINVAL;
		return iop;
	}
	switch(fd)
	{
	    case SH_IOHISTFILE:
		if(!sh_histinit())
			return iop;
		fd = sffileno(sh.hist_ptr->histfp);
		break;
	    case SH_IOCOPROCESS:
		if(mode==SFIO_WRITE)
			fd = sh.coutpipe;
		else
			fd = sh.cpipe[0];
		break;
	    default:
		if(fd<0 || !sh_iovalidfd(fd))
			fd = -1;
	}
	if(fd<0)
	{
		errno = EBADF;
		return iop;
	}
	if(!(n=sh.fdstatus[fd]))
		n = sh_iocheckfd(fd,NULL);
	if(mode==SFIO_WRITE && !(n&IOWRITE))
		return iop;
	if(mode==SFIO_READ && !(n&IOREAD))
		return iop;
	if(!(iop = sh.sftable[fd]))
		iop=sh_iostream(fd,0);
	return iop;
}

typedef int (*Notify_f)(int,int);

Notify_f    sh_fdnotify(Notify_f notify)
{
	Notify_f old;
	old = fdnotify;
	fdnotify = notify;
	return old;
}

Sfio_t	*sh_fd2sfio(int fd)
{
	uint8_t status;
	Sfio_t *sp = sh.sftable[fd];
	if(!sp  && (status = sh_iocheckfd(fd,NULL))!=IOCLOSE)
	{
		unsigned short flags=0;
		if(status&IOREAD)
			flags |= SFIO_READ;
		if(status&IOWRITE)
			flags |= SFIO_WRITE;
		sp = sfnew(NULL, NULL, (size_t)-1, fd,flags);
		sh.sftable[fd] = sp;
	}
	return sp;
}

/*
 * Open a script
 */
Sfio_t *sh_pathopen(const char *cp)
{
	int n;
	if((n=path_open(cp,path_get(cp))) < 0)
		n = path_open(cp,NULL);
	if(n < 0)
	{
		errormsg(SH_DICT,ERROR_system(1),e_open,cp);
		UNREACHABLE();
	}
	/* buffer the stream in script mode */
	return sh_iostream(n,1);
}

int sh_isdevfd(const char *fd)
{
	if(!fd || strncmp(fd,"/dev/fd/",8) || fd[8]==0)
		return 0;
	for ( fd=&fd[8] ; *fd != '\0' ; fd++ )
	{
		if (*fd < '0' || *fd > '9')
			return 0;
	}
	return 1;
}

#undef fchdir
int sh_fchdir(int fd)
{
	int r,err=errno;
	while((r=fchdir(fd))<0 && errno==EINTR)
		errno = err;
	return r;
}

#undef chdir
int sh_chdir(const char* dir)
{
	int r,err=errno;
	while((r=chdir(dir))<0 && errno==EINTR)
		errno = err;
	return r;
}
