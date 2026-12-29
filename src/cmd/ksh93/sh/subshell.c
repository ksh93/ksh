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
*            Johnothan King <johnothanking@protonmail.com>             *
*         hyenias <58673227+hyenias@users.noreply.github.com>          *
*             dnewhall <dnewhall@users.noreply.github.com>             *
*                                                                      *
***********************************************************************/
/*
 *   Create and manage subshells avoiding forks when possible
 *
 *   David Korn
 *   AT&T Labs
 *
 */

#include	"FEATURE/options"
#include	"defs.h"
#include	<ls.h>
#include	"io.h"
#include	"fault.h"
#include	"shnodes.h"
#include	"shlex.h"
#include	"jobs.h"
#include	"variables.h"
#include	"path.h"
#include	"FEATURE/poll"

#ifndef PIPE_BUF
#   define PIPE_BUF	512
#endif

struct Link
{
	struct Link	*next;
	Namval_t	*child;
	Dt_t		*dict;
	Namval_t	*node;
};

/*
 * Pending pipe carrying the standard output of a child process that was
 * forked from within a command substitution. The parent process copies the
 * pipe's output into the comsub's output buffer or temp file. It blocks
 * until the pipe is disconnected (i.e., all writers have closed it).
 */
struct Comsubpipe
{
	struct Comsubpipe *next;
	pid_t		pid;	/* process ID of the child that writes to the pipe */
	int		rfd;	/* read end of the pipe */
};

/*
 * The following structure is used for command substitution and (...)
 */
static struct subshell
{
	struct subshell	*prev;		/* previous subshell data */
	struct subshell	*pipe;		/* subshell where output goes to pipe on fork */
	struct Link	*svar;		/* save shell variable table */
	Dt_t		*sfun;		/* function scope for subshell */
	Dt_t		*strack;	/* tracked alias scope for subshell */
	Dt_t		*sfaldt;	/* subshell function autoload loop detection tree */
	Pathcomp_t	*pathlist;	/* for PATH variable */
	Shopt_t		options;	/* save shell options */
	pid_t		subpid;		/* child process ID */
	int		comsubtmp;	/* set if comsub output is a real temp file */
	Sfio_t*		saveout;	/* saved standard output */
	char		*pwd;		/* present working directory */
	void		*jobs;		/* save job info */
	struct Comsubpipe *cpipes;	/* pending command substitution output pipes */
	dev_t		comsubdev;	/* device of the comsub output temp file */
	ino_t		comsubino;	/* inode of the comsub output temp file */
	mode_t		mask;		/* saved umask */
	int		tmpfd;		/* saved tmp file descriptor */
	int		pipefd;		/* read fd if pipe is created */
	int		fdsaved;	/* bit mask for saved file descriptors */
	int		topfd;		/* sh.topfd at subshell entry */
	int		sig;		/* signal for $$ */
	pid_t		bckpid;
	pid_t		cpid;
	int		coutpipe;
	int		cpipe;
	uint32_t	srand_upper_bound;  /* parent shell's upper bound for $SRANDOM */
	int		pwdfd;              /* parent shell's file descriptor for PWD */
	int		rand_last;          /* last random number from $RANDOM in parent shell */
	unsigned short	rand_seed[3];       /* parent shell $RANDOM seed */
	char		rand_state;         /* 0 means sp->rand_seed hasn't been set, 1 is the opposite */
	char		jobcontrol;
	char		subshare;
	char		comsub;
	char		intrap_exit_n;
	uint8_t		fdstatus;
#if !_lib_openat
	char		pwdclose;
#endif /* !_lib_openat */
} *subshell_data;

static unsigned int subenv;


/*
 * This routine will turn the sftmp() file into a real temporary file
 */
void	sh_subtmpfile(void)
{
	if(sfset(sfstdout,0,0)&SFIO_STRING)
	{
		int fd;
		struct checkpt	*pp = (struct checkpt*)sh.jmplist;
		struct subshell *sp = subshell_data->pipe;
		/* save file descriptor 1 if open */
		if((sp->tmpfd = fd = sh_fcntl(1,F_dupfd_cloexec,10)) >= 0)
		{
			if(F_dupfd_cloexec == F_DUPFD)
				sh_fcntl(fd,F_SETFD,FD_CLOEXEC);
			ast_close(1);
		}
		else if(errno!=EBADF)
		{
			errormsg(SH_DICT,ERROR_system(1),e_toomany);
			UNREACHABLE();
		}
		/* popping a discipline forces a /tmp file create */
		sfdisc(sfstdout,SFIO_POPDISC);
		if((fd=sffileno(sfstdout))<0)
		{
			errormsg(SH_DICT,ERROR_SYSTEM|ERROR_PANIC,"could not create temp file");
			UNREACHABLE();
		}
		sh.fdstatus[fd] = IOREAD|IOWRITE;
		sfsync(sfstdout);
		if(fd==1)
			fcntl(1,F_SETFD,0);
		else
		{
			sfsetfd(sfstdout,1);
			sh.fdstatus[1] = sh.fdstatus[fd];
			sh.fdstatus[fd] = IOCLOSE;
		}
		/*
		 * The output file is also written by child processes, each using
		 * their own buffering. Make every write append atomically to the
		 * current end of file, so that no output overwrites other output.
		 */
		fcntl(1,F_SETFL,fcntl(1,F_GETFL)|O_APPEND);
		sh_iostream(1,0);
		sfset(sfstdout,SFIO_SHARE|SFIO_PUBLIC,1);
		sfpool(sfstdout,sh.outpool,SFIO_WRITE);
		if(pp && pp->olist  && pp->olist->strm == sfstdout)
			pp->olist->strm = NULL;
		/*
		 * Remember which file standard output now refers to, so that we can tell
		 * whether standard output still is the command substitution's output file
		 * (and has not been redirected in the meantime).
		 */
		if(sp && sp->pipe==sp)
		{
			struct stat st;
			if(fstat(1,&st)==0)
			{
				sp->comsubtmp = 1;
				sp->comsubdev = st.st_dev;
				sp->comsubino = st.st_ino;
			}
		}
	}
}


/**** The sh_comsub* and comsub* functions implement a blocking pipe mechanism for command substitutions ****/

/*
 * If the current process is executing a command substitution,
 * return a pointer to its subshell structure, otherwise NULL.
 */
static inline struct subshell *comsubdata(void)
{
	struct subshell *sp = subshell_data;
	if(!sh.comsub || !sp || !(sp = sp->pipe))
		return NULL;
	/* a command substitution is the subshell whose pipe points to itself */
	return sp->pipe==sp ? sp : NULL;
}

/*
 * Return nonzero if standard output has not been redirected away from
 * the command substitution's output capture buffer or temporary file.
 */
static inline int comsubstdout(struct subshell *sp)
{
	struct stat st;
	if(sffileno(sfstdout) < 0)
		return !sp->comsubtmp && (sfset(sfstdout,0,0) & SFIO_STRING);
	if(!sp->comsubtmp || sffileno(sfstdout) != 1 || !(sh.fdstatus[1]&IOWRITE) || fstat(1,&st) < 0)
		return 0;
	return st.st_dev==sp->comsubdev && st.st_ino==sp->comsubino;
}

/*
 * If <sp> is the active standard output stream of a command substitution,
 * return its subshell data pointer, else NULL.
 */
void *sh_comsubout(Sfio_t *sp)
{
	struct subshell *csp = comsubdata();
	return (csp && sp == sfstdout && comsubstdout(csp)) ? csp : NULL;
}

/*
 * Return nonzero if file descriptor <fd> refers to the same file as the
 * command substitution's captured output, i.e., if it has been redirected
 * to standard output. File descriptors that the shell does not know to be
 * open for writing are ignored.
 */
static inline int comsubstdoutfd(struct subshell *sp, int fd)
{
	struct stat st;
	if(!sp->comsubtmp || fd<0 || fd>=sh.lim.open_max || fd==1 || !(sh.fdstatus[fd]&IOWRITE))
		return 0;
	/* disregard internally tracked file descriptor copies (user redirections never set these) */
	if(sh.fdptrs[fd])
		return 0;
	return fstat(fd,&st)==0 && st.st_dev==sp->comsubdev && st.st_ino==sp->comsubino;
}

/*
 * Copy the output that is currently available on the pipe <rfd> to
 * the command substitution's output buffer/temp file. Returns 1 if
 * the pipe is disconnected (i.e. the last writer has closed it).
 */
int sh_comsubpiperead(int rfd)
{
	char buff[SFIO_BUFSIZE];
	ssize_t n;
	while((n = read(rfd,buff,sizeof(buff))) > 0)
		sfwrite(sfstdout,buff,(size_t)n);
	return n == 0;
}

/*
 * Collect the output of any pending pipe that has been disconnected without
 * blocking, and close it. This stops file descriptors accumulating when a
 * command substitution starts many child processes.
 */
static void comsubpipescavenge(struct subshell *sp)
{
	struct Comsubpipe **cpipes_p = &sp->cpipes, *cpipe;
	while(*cpipes_p)
	{
		cpipe = *cpipes_p;
		if(sh_comsubpiperead(cpipe->rfd))
		{
			/* the pipe is disconnected */
			*cpipes_p = cpipe->next;
			sh_close(cpipe->rfd);
			free(cpipe);
			continue;
		}
		cpipes_p = &cpipe->next;
	}
}

/*
 * Create a pipe <pv> carrying output for command substitution <sp>.
 */
static void comsubpipenew(struct subshell *sp, int pv[2])
{
	comsubpipescavenge(sp);
	sh_pipe(pv,1);
	/*
	 * Move the read end to a safe file descriptor. sh_pipe() may have allocated it
	 * on a locally closed file descriptor, which would be closed again (and reused)
	 * when that redirection is restored, leaving the registered read end dangling.
	 */
	pv[0] = sh_iomovefd(pv[0],sh_iosafefd(10));
	if(fcntl(pv[0],F_SETFL,O_NONBLOCK) < 0)
	{
		sh_close(pv[0]);
		sh_close(pv[1]);
		errormsg(SH_DICT,ERROR_system(1),e_pipe);
		UNREACHABLE();
	}
}

/*
 * Prepare to fork a child process whose standard output is to be captured
 * by the command substitution that this process is executing. Creates a
 * pipe <pv>; the child's standard output must be connected to pv[1], and
 * the comsub process reads pv[0] when it is time to collect the child's
 * output. Returns 1 if a pipe was created, 0 otherwise.
 */
int sh_comsubpipe(int pv[2])
{
	struct subshell *sp = comsubdata();
	if(!sp || !comsubstdout(sp))
		return 0;
	comsubpipenew(sp,pv);
	return 1;
}

/*
 * Redirect every file descriptor that is redirected to standard output, i.e.,
 * that refers to the command substitution's output temp file, to the write end
 * <wfd> of a command substitution output pipe. This ensures that its output is
 * captured in proper order with the rest of the command substitution's output.
 *
 * If <save> is nonzero, the original file descriptors are saved with
 * sh_iosave() so that sh_iorestore() can restore them in the command
 * substitution process itself afterwards; the value that sh.topfd had
 * before saving is returned for this purpose.
 *
 * Returns -1 if this is not a command substitution process.
 */
int sh_comsubpipestdout(int wfd, int save)
{
	struct subshell *sp = comsubdata();
	int fd, indx = sh.topfd, dupfd, clexec;
	if(!sp)
		return -1;
	for(fd = 0; fd < sh.lim.open_max; fd++)
	{
		if(!comsubstdoutfd(sp,fd) || (dupfd = sh_fcntl(wfd,F_DUPFD,10)) < 0)
			continue;
		clexec = sh.fdstatus[fd] & IOCLEX;
		if(save)
			sh_iosave(fd,indx,NULL);
		sh_iorenumber(dupfd,fd);
		/* sh_iorenumber() clears the close-on-exec flag; preserve it */
		if(clexec)
			sh_fcntl(fd,F_SETFD,FD_CLOEXEC);
	}
	return indx;
}

/*
 * Register the read end of a command substitution output pipe for process
 * <pid>, so that its output can be collected later.
 */
void sh_comsubpipeadd(pid_t pid, int rfd)
{
	struct Comsubpipe *cpipe;
	struct subshell *sp = comsubdata();
	if(!sp)
	{
		sh_close(rfd);
		return;
	}
	cpipe = sh_malloc(sizeof(struct Comsubpipe));
	cpipe->pid = pid;
	cpipe->rfd = rfd;
	cpipe->next = sp->cpipes;
	sp->cpipes = cpipe;
}

/*
 * Called in the parent process after the child has been forked, to register
 * the read end of the command substitution output pipe <pv> for process <pid>.
 */
void sh_comsubpipeparent(pid_t pid, int pv[2])
{
	sh_close(pv[1]);	/* the child has its own copy */
	sh_comsubpipeadd(pid,pv[0]);
}

/*
 * Called in the forked child process to connect standard output
 * to the write end of the command substitution output pipe <pv>.
 * No extra file descriptors are exposed to the child.
 */
void sh_comsubpipechild(int pv[2])
{
	sh_close(pv[0]);
	sh_close(1);  /* close existing stdout to free the Sfio stream */
	if(ast_dup2(pv[1],1) < 0)
	{
		errormsg(SH_DICT,ERROR_SYSTEM|ERROR_PANIC,e_pipestdout);
		UNREACHABLE();
	}
	/* standard output is now a pipe, not the comsub's string stream or temp file */
	sh.fdstatus[1] = IONOSEEK|IOWRITE;
	sh_iostream(1,0);
	/*
	 * Any other file descriptors that are redirected to standard output must be
	 * connected to the pipe as well, so that their output is captured and
	 * properly ordered. The redirection is permanent in this child process.
	 */
	sh_comsubpipestdout(pv[1],0);
	sh_close(pv[1]);
}

/*
 * Collect the output of the pipe <cpipe> into the command substitution's
 * output buffer or temp file. If <pid> is zero, this blocks until the pipe
 * is disconnected, i.e. until all writers (including background children)
 * have closed it.
 *
 * If <pid> is nonzero, stop collecting as soon as that process has finished,
 * and leave the pipe pending.
 *
 * Returns 1 if the pipe is disconnected (so the caller must close it).
 */
static inline int comsubpipecollect(struct Comsubpipe *cpipe, pid_t pid)
{
#if _lib_poll
	struct pollfd pfd;
#endif /* _lib_poll */
	while(1)
	{
		if(sh_comsubpiperead(cpipe->rfd))
			return 1;
		if(pid && (job_isdone(pid) || job.savesig))
			return 0;
		/* wait for more output, disconnection, or a signal such as SIGCHLD */
#if _lib_poll
		pfd.fd = cpipe->rfd;
		pfd.events = POLLIN;
		if(poll(&pfd,1,100) < 0 && errno != EINTR)
			return 0;
#else
		sh_delay(.001,1);
#endif /* _lib_poll */
	}
}

/*
 * Collect the output of the comsub output pipes into the comsub's output
 * buffer or temporary file. If <pid> is nonzero, only collect the pipe(s)
 * for that process, and leave anything that remains after that process has
 * finished pending; if zero, collect all pending pipes, blocking until they
 * are disconnected.
 */
void sh_comsubpipedrain(pid_t pid)
{
	struct subshell *sp = comsubdata();
	struct Comsubpipe **cpipes_p, *cpipe;
	if(!sp || !sp->cpipes || !comsubstdout(sp))
		return;
	comsubpipescavenge(sp);
	cpipes_p = &sp->cpipes;
	while(*cpipes_p)
	{
		cpipe = *cpipes_p;
		if(pid && cpipe->pid!=pid)
		{
			cpipes_p = &cpipe->next;
			continue;
		}
		if(!comsubpipecollect(cpipe,pid))
		{
			cpipes_p = &cpipe->next;
			continue;
		}
		*cpipes_p = cpipe->next;
		sh_close(cpipe->rfd);
		free(cpipe);
	}
}

/*
 * Discard and close any remaining command substitution output pipes.
 */
static inline void comsubpipeclose(struct subshell *sp)
{
	struct Comsubpipe *cpipe, *next;
	for(cpipe = sp->cpipes; cpipe; cpipe = next)
	{
		next = cpipe->next;
		sh_close(cpipe->rfd);
		free(cpipe);
	}
	sp->cpipes = NULL;
}

/**** End of functions for a blocking pipe mechanism for command substitutions ****/


/*
 * Return nonzero if <path> refers to the command substitution's output
 * temp file. This can happen via a path such as /dev/stderr when standard
 * error is redirected to standard output within the command substitution.
 */
int sh_is_subtmpfile(const char *path)
{
	struct subshell *sp = comsubdata();
	struct stat st;
	int fd, r;
	if (!sp || !sp->comsubtmp)
		return 0;
	if (stat(path,&st) < 0)
		return 0;
	if (st.st_dev == sp->comsubdev && st.st_ino == sp->comsubino)
		return 1;
	/*
	 * Some /dev/fd implementations (macOS, DragonFly BSD) do not report
	 * the target file's identity via stat(), so open the path and use
	 * fstat() instead. O_NONBLOCK avoids blocking on a FIFO.
	 */
	if (!(S_ISREG(st.st_mode) || S_ISCHR(st.st_mode)) || (fd = open(path,O_WRONLY|O_APPEND|O_NONBLOCK)) < 0)
		return 0;
	r = fstat(fd,&st)==0 && st.st_dev==sp->comsubdev && st.st_ino==sp->comsubino;
	close(fd);
	return r;
}

/*
 * Return true if <val> is the value of a saved copy or live node in the
 * inherited subshell chain, other than <cur>.
 */
static int saved_used(struct subshell *sp, struct Link *cur, void *val)
{
	struct subshell	*xp;
	struct Link	*lp;
	for(xp = sp; xp; xp = xp->prev)
	{
		for(lp = xp->svar; lp; lp = lp->next)
		{
			Namval_t *np = (Namval_t*)&lp->dict;
			if(lp != cur && (np->nvalue == val || lp->node->nvalue == val))
				return 1;
		}
	}
	return 0;
}

/*
 * Release a saved variable copy that a forked child will never restore.
 */
static void free_saved(struct subshell *sp, struct Link *lp)
{
	Namval_t	*np = (Namval_t*)&lp->dict;	/* saved copy */
	Namval_t	*mp = lp->node;			/* live node */
	if(np->nvalue && np->nvalue != Empty && np->nvalue != AltEmpty)
	{
		if(np->nvalue == mp->nvalue && !nv_isattr(np, NV_NOFREE))
			nv_offattr(mp, NV_NOFREE);	/* the live node owns it now */
		else if(!nv_isarray(np) && !nv_isvtree(np) && !nv_isref(np)
		&& !nv_isattr(np, NV_NOFREE) && !saved_used(sp, lp, np->nvalue))
			free(np->nvalue);
	}
	nv_savedfree(np);	/* cloned array/compound value disciplines */
	free(lp);
}

static Namval_t *node_parent(Namval_t*);
static int scope_owns(Dt_t*, Namval_t*);
static int node_is_live(Namval_t*);
static void free_orphan_node(Namval_t*);
static int node_is_saved(Namval_t*);

static void dead_add(Namval_t ***deadp, size_t *ndeadp, size_t *maxp, Namval_t *mp)
{
	if(*ndeadp >= *maxp)
	{
		size_t newmax = *maxp ? 2 * *maxp : 16;
		*deadp = sh_realloc(*deadp, newmax * sizeof(**deadp));
		*maxp = newmax;
	}
	(*deadp)[(*ndeadp)++] = mp;
}

/*
 * Discard the state of a virtual subshell, and its parents (if any), after
 * it forks into a real one, or (via sh_subdiscard()) after the shell forks
 * to be reinitialised. Such state will never be restored, so release their
 * saved variables, path list and directory.
 *
 * If <free_orphans> is nonzero, also free live variable nodes that are no
 * longer reachable from the variable tree and were kept alive only by a
 * saved-variable link. This is needed when the fork is immediately followed
 * by sh_reinit(), which only frees variables in the variable tree.
 */
static void subshell_discard(int free_orphans)
{
	struct subshell	*sp;
	struct Link	*lp;
	Namval_t	**dead = NULL;
	size_t		ndead = 0, maxdead = 0, i;
	for(sp = subshell_data; sp; sp = sp->prev)
	{
		if(sp->pathlist)
		{
			path_delete(sp->pathlist);
			sp->pathlist = NULL;
		}
		free(sp->pwd);
		sp->pwd = NULL;
		while((lp = sp->svar))
		{
			sp->svar = lp->next;
			if(free_orphans)
			{
				Namval_t *mp, *mpnext;
				dead_add(&dead, &ndead, &maxdead, lp->node);
				for(mp = lp->child; mp; mp = mpnext)
				{
					mpnext = *((Namval_t**)mp);
					dead_add(&dead, &ndead, &maxdead, mp);
				}
			}
			free_saved(sp, lp);
		}
	}
	subshell_data = NULL;
	for(i = 0; i < ndead; i++)
	{
		Namval_t *mp = dead[i];
		size_t j;
		for(j = 0; j < i; j++)
			if(dead[j] == mp)
				break;
		if(j < i || node_is_live(mp))
			continue;
		free_orphan_node(mp);
	}
	free(dead);
}

/* Return true if <trap> is still referenced by the active trap tables. */
static int active_trap_ptr(const char *trap)
{
	int	sig;
	for(sig = 0; sig <= sh.sigmax; sig++)
		if(sh.st.trapcom[sig] == trap)
			return 1;
	for(sig = SH_DEBUGTRAP; sig >= 0; sig--)
		if(sh.st.trap[sig] == trap)
			return 1;
	return 0;
}

/* Discard inherited virtual subshell state before reinitialising for a script without #! */
void sh_subdiscard(void)
{
	struct funtrap	*fp;
	char		*trap;
	int		sig;
	/*
	 * The saved trap actions of the scopes being discarded will never be
	 * restored in this process, so free them as well, except for pointers
	 * that are still referenced by the active trap tables (empty traps are
	 * shared with enclosing scopes) as those are freed by sh_reinit().
	 * Clear each entry as otrapcom may point to the same array.
	 */
	for(fp = sh.funtrap; fp; fp = fp->prev)
	{
		if(!fp->trapcom)
			continue;
		for(sig = 0; sig < fp->max; sig++)
		{
			trap = fp->trapcom[sig];
			if(trap && trap != Empty && !active_trap_ptr(trap))
				free(trap);
			fp->trapcom[sig] = NULL;
		}
	}
	if(sh.st.otrap)
	{
		for(sig = SH_DEBUGTRAP; sig >= 0; sig--)
		{
			trap = sh.st.otrap[sig];
			if(trap && trap != Empty && !active_trap_ptr(trap))
				free(trap);
			sh.st.otrap[sig] = NULL;
		}
		sh.st.otrap = NULL;
	}
	sh.st.otrapcom = NULL;
	sh.funtrap = NULL;
	subshell_discard(1);
}

/*
 * Return true if dictionary <root> or one of its views directly contains <np>.
 */
static int dict_chain_owns(Dt_t *root, Namval_t *np)
{
	Dt_t	*d;
	for(d = root; d; d = d->view)
		if((*d->meth->searchf)(d,np,DT_SEARCH)==np)
			return 1;
	return 0;
}

/*
 * Return true if <np> belongs to an enclosing scope, either directly or as an
 * array element or compound member of a variable in that scope.
 */
static int scope_owns(Dt_t *parent, Namval_t *np)
{
	Namval_t	*mp;
	int		depth;
	for(depth = 0; depth < 64; depth++)
	{
		if(nv_ispredef(np) || dict_chain_owns(parent,np))
			return 1;
		if(!(mp=node_parent(np)))
			return 0;
		np = mp;
	}
	return 0;
}

/*
 * Return true if <target> is an entry in <root>, one of its view
 * dictionaries, or a nested array/namespace table of an entry.
 */
static int dict_deep_owns(Dt_t *root, Namval_t *target, int depth)
{
	Dt_t		*d;
	Namval_t	*np, *next, *mp;
	Namarr_t	*ap;
	if(depth > 32)
		return 0;
	for(d = root; d; d = d->view)
	{
		for(np = (Namval_t*)(*d->meth->searchf)(d,NULL,DT_FIRST); np; np = next)
		{
			next = (Namval_t*)(*d->meth->searchf)(d,np,DT_NEXT);
			if(np == target)
				return 1;
			if(nv_istable(np) && dict_deep_owns(nv_dict(np),target,depth+1))
				return 1;
			if(nv_isarray(np) && (ap=nv_arrayptr(np)) && ap->table)
				for(mp = (Namval_t*)dtfirst(ap->table); mp; mp = (Namval_t*)dtnext(ap->table,mp))
					if(mp == target)
						return 1;
		}
	}
	return 0;
}

/*
 * Return true if <np> is still reachable from any live variable tree, either
 * directly or as an array element or compound member of a live variable.
 */
static int node_is_live(Namval_t *np)
{
	Namval_t		*mp;
	struct sh_scoped	*sc;
#if SHOPT_NAMESPACE
	Dt_t			*ns = sh.namespace ? nv_dict(sh.namespace) : NULL;
#endif
	int			depth;
	if(nv_isarray(np) || nv_isvtree(np) || nv_istable(np))
		return 1;
	for(depth = 0; depth < 64; depth++)
	{
		if(nv_ispredef(np) || np->nvmeta || dict_chain_owns(sh.var_tree,np) || dict_chain_owns(sh.var_base,np)
		|| dict_chain_owns(sh.alias_tree,np) || dict_chain_owns(sh.fun_tree,np) || dict_chain_owns(sh.track_tree,np))
			return 1;
#if SHOPT_NAMESPACE
		if(ns && dict_chain_owns(ns,np))
			return 1;
#endif
		for(sc = &sh.st; sc; sc = sc->prevst)
			if(sc->save_tree && dict_chain_owns((Dt_t*)sc->save_tree,np))
				return 1;
		if(dict_deep_owns(sh.var_tree,np,0) || dict_deep_owns(sh.var_base,np,0))
			return 1;
		if(!(mp=node_parent(np)))
			return 0;
		np = mp;
	}
	return 0;
}

/*
 * Free a live variable node that was kept alive only by a saved-variable link.
 */
static void free_orphan_node(Namval_t *mp)
{
	char		nv_restore = sh.nv_restore;
	if(nv_ispredef(mp))
		return;
	sh.nv_restore = 1;
	sh_subclearref(mp);
	nv_unset(mp,NV_RDONLY);
	if(mp->nvfun)
		nv_savedfree(mp);
	if(!nv_ispredef(mp))
		free(mp);
	sh.nv_restore = nv_restore;
}

/*
 * Return true if <np> is still the live node of any saved-variable link.
 */
static int node_is_saved(Namval_t *np)
{
	struct subshell	*sp;
	struct Link	*lp;
	for(sp = subshell_data; sp; sp = sp->prev)
		for(lp = sp->svar; lp; lp = lp->next)
			if(lp->node==np)
				return 1;
	return 0;
}

/*
 * Called after the variable scope <root> has been emptied in a virtual
 * subshell, with <parent> as its enclosing scope.
 *
 * Saved variables belonging to <root> were destroyed with that scope, so
 * discard their saved copies instead of leaving links for nv_restore() to
 * restore into a freed dictionary, and free any live nodes that were kept
 * alive only by those links. Saved variables belonging to an enclosing scope
 * are kept, but their link's destination dictionary is updated to <parent>.
 */
void sh_subscopeclose(Dt_t *root, Dt_t *parent)
{
	struct subshell	*sp;
	struct Link	**lpp, *lp;
	Namval_t	**dead = NULL;
	size_t		ndead = 0, maxdead = 0, i;
	for(sp = subshell_data; sp; sp = sp->prev)
	{
		for(lpp = &sp->svar; (lp = *lpp); )
		{
			if(lp->dict != root)
			{
				lpp = &lp->next;
				continue;
			}
			if(scope_owns(parent,lp->node) && !lp->child)
			{
				lp->dict = parent;
				lpp = &lp->next;
				continue;
			}
			*lpp = lp->next;
			dead_add(&dead, &ndead, &maxdead, lp->node);
			if(lp->child)
			{
				Namval_t *mp, *mpnext;
				for(mp = lp->child; mp; mp = mpnext)
				{
					mpnext = *((Namval_t**)mp);
					dead_add(&dead, &ndead, &maxdead, mp);
				}
			}
			free_saved(sp,lp);
		}
	}
	for(i = 0; i < ndead; i++)
	{
		Namval_t *mp = dead[i];
		size_t j;
		for(j = 0; j < i; j++)
			if(dead[j] == mp)
				break;
		if(j < i || node_is_saved(mp) || scope_owns(parent,mp))
			continue;
		free_orphan_node(mp);
	}
	free(dead);
}

/*
 * This routine creates a temp file if necessary, then forks a virtual subshell into a real subshell.
 * The parent routine longjmps back to sh_subshell()
 * The child continues possibly with its standard output replaced by temp file
 */
void sh_subfork(void)
{
	struct subshell *sp = subshell_data;
	unsigned int curenv = sh.curenv;
	pid_t pid;
	int csp = 0, cspv[2];
	struct subshell *csp_sp = comsubdata();
	char *trap = sh.st.trapcom[0];
	if(trap)
		trap = sh_strdup(trap);
	/* see whether inside $(...) */
	if(sp->pipe)
	{
		sh_subtmpfile();
		/*
		 * The child's standard output must go through a pipe so we can wait
		 * for it. This is also needed if the comsub's output capture stream
		 * is currently saved by a local stdout redirection that will be
		 * restored after the current command in the child.
		 */
		if(csp_sp && (comsubstdout(csp_sp) || sh_comsubsaved(csp_sp)))
		{
			comsubpipenew(csp_sp,cspv);
			csp = 1;
		}
	}
	sh.curenv = 0;
	if(pid = sh_fork(F_SUBFORK,NULL))
	{
		sh.curenv = curenv;
		/* this is the parent part of the fork */
		if(csp)
			sh_comsubpipeparent(pid,cspv);
		if(sp->subpid==0)
			sp->subpid = pid;
		if(trap)
			free(trap);
		siglongjmp(*sh.jmplist,SH_JMPSUB);
	}
	else
	{
		/* this is the child part of the fork */
		if(csp)
		{
			if(comsubstdout(csp_sp))
				sh_comsubpipechild(cspv);
			else
				sh_iocomsubpipe(csp_sp,cspv);
		}
		/*
		 * In a virtual subshell, $RANDOM is not reseeded until it's used, so if that
		 * hasn't happened yet, invalidate the seed. This allows sh_save_rand_seed()
		 * to reseed $RANDOM later.
		 */
		if(!sp->rand_state)
			sh_invalidate_rand_seed();
		/*
		 * This process is now a real subshell and will never restore the variables
		 * saved by sh_assignok(). Clear the NV_NOFREE attribute from values that
		 * were only marked as shared with a saved copy; otherwise those values
		 * would leak when this process exits. The checks mirror nv_restore().
		 */
		{
			struct subshell	*xp;
			struct Link	*lp;
			Namval_t	*mp, *np;
			for(xp=sp; xp; xp=xp->prev)
			{
				for(lp=xp->svar; lp; lp=lp->next)
				{
					mp = lp->node;
					np = (Namval_t*)&lp->dict;
					if(!mp->nvname)
						continue;
					if(np->nvalue==Empty)
					{
						if(mp->nvalue && mp->nvalue!=Empty)
							nv_offattr(mp,NV_NOFREE);
					}
					else if(!nv_isarray(mp) && !nv_isvtree(mp) && mp->nvalue && np->nvalue
						&& mp->nvalue!=np->nvalue && np->nvmeta && nv_isarray((Namval_t*)np->nvmeta))
						nv_offattr(mp,NV_NOFREE);	/* array element's value was replaced */
				}
			}
		}
		subshell_discard(1);
		sh.subshell = 0;
		/* sh.comsub is deliberately *not* reset here; a forked command substitution is still a command substitution */
		sp->subpid=0;
		/*
		 * Restore the EXIT trap action saved above. Any action inherited
		 * from the parent is no longer needed in this process; free it as
		 * it would otherwise be leaked. Empty is static.
		 */
		if(sh.st.trapcom[0] && sh.st.trapcom[0] != Empty)
			free(sh.st.trapcom[0]);
		sh.st.trapcom[0] = trap;
		/* sh_fork() increases ${.sh.subshell} but we forked an existing virtual subshell, so undo */
		sh.realsubshell--;
	}
}

/*
 * Return a saved subshell copy of <np> that is a non-empty array, else
 * any saved array copy, else <np> itself.
 */
Namval_t *sh_subsavedarray(Namval_t *np)
{
	struct subshell	*sp;
	struct Link	*lp;
	Namval_t	*mp, *found = NULL;
	for(sp = subshell_data; sp; sp = sp->prev)
		for(lp = sp->svar; lp; lp = lp->next)
		{
			if(lp->node != np)
				continue;
			mp = (Namval_t*)&lp->dict;
			if(nv_arrayptr(mp))
			{
				if(array_elem(nv_arrayptr(mp)))
					return mp;
				if(!found)
					found = mp;
			}
		}
	return found ? found : np;
}

/*
 * Clear the parent pointer of any saved variable copy that refers to <np>,
 * which is about to be freed; the pointer would otherwise dangle.
 */
void sh_subclearref(Namval_t *np)
{
	struct subshell	*sp;
	struct Link	*lp;
	for(sp = subshell_data; sp; sp = sp->prev)
	{
		for(lp = sp->svar; lp; lp = lp->next)
		{
			if(((Namval_t*)&lp->dict)->nvmeta == np)
				((Namval_t*)&lp->dict)->nvmeta = NULL;
			if(lp->node->nvmeta == np)
				lp->node->nvmeta = NULL;
		}
	}
}

int nv_subsaved(Namval_t *np, nvflag_t flags)
{
	struct subshell	*sp;
	struct Link	*lp, *lpprev;
	for(sp = subshell_data; sp; sp=sp->prev)
	{
		lpprev = NULL;
		for(lp=sp->svar; lp; lpprev=lp, lp=lp->next)
		{
			if(lp->node==np)
			{
				if(flags&NV_TABLE)
				{
					if(lpprev)
						lpprev->next = lp->next;
					else
						sp->svar = lp->next;
					sh_subclearref(np);
					free_saved(sp, lp);
					free(np);
				}
				return 1;
			}
		}
	}
	return 0;
}

/*
 * Return true if <np> was created in the current virtual subshell: its saved
 * copy there then has the Empty value marker that sh_assignok() sets for a
 * new node and no value discipline. Such a node does not exist in the parent,
 * so its saved copy does not need to be restored and may be discarded.
 */
int sh_issavednew(Namval_t *np)
{
	struct subshell	*sp = subshell_data;
	struct Link	*lp;
	if(sp)
		for(lp = sp->svar; lp; lp = lp->next)
			if(lp->node==np)
				return ((Namval_t*)&lp->dict)->nvalue==Empty && !((Namval_t*)&lp->dict)->nvfun;
	return 0;
}

/*
 * Return true if the array node <np> was created in the current virtual
 * subshell: its saved copy there then has the Empty value marker. Unlike
 * sh_issavednew(), this ignores value disciplines, as an array node carries
 * an array discipline.
 */
int sh_issavednewarray(Namval_t *np)
{
	struct subshell	*sp = subshell_data;
	struct Link	*lp;
	if(sp)
		for(lp = sp->svar; lp; lp = lp->next)
			if(lp->node==np)
				return ((Namval_t*)&lp->dict)->nvalue==Empty;
	return 0;
}

/*
 * Save the current $RANDOM seed and state, then reseed $RANDOM.
 */
void sh_save_rand_seed(struct rand *rp, int reseed)
{
	struct subshell	*sp = subshell_data;
	if(!sh.subshare && sp && !sp->rand_state)
	{
		memcpy(sp->rand_seed, rp->rand_seed, sizeof sp->rand_seed);
		sp->rand_last = rp->rand_last;
		sp->rand_state = 1;
		if(reseed)
			sh_reseed_rand(rp);
	}
	else if(reseed && rp->rand_last == RAND_SEED_INVALIDATED)
		sh_reseed_rand(rp);
}

/*
 * Return the node containing <np> as an array element, compound member or
 * type instance member, or NULL if <np> is a top-level variable.
 */
static Namval_t *node_parent(Namval_t *np)
{
	Namval_t	*mp = (Namval_t*)np->nvmeta;
	if(mp && mp!=np && (nv_isarray(mp) || nv_isvtree(mp)))
		return mp;
	mp = nv_typeparent(np);
	if(mp && mp!=np)
		return mp;
	return NULL;
}

/*
 * Return 1 if <np> is a member of the type instance <mp>, possibly via one or
 * more nested compound members; that is, if <np> is stored in the value data
 * that <mp> owns.
 */
static int is_member(Namval_t *np, Namval_t *mp)
{
	Namval_t	*tp;
	while((tp = nv_typeparent(np)) && tp != np)
	{
		if(tp == mp)
			return 1;
		np = tp;
	}
	return 0;
}

/*
 * Return the dictionary in the current scope view chain that directly owns
 * node <np>, or NULL if it is not a direct dictionary entry (e.g. an array
 * element or compound member).
 */
static Dt_t *owning_dict(Dt_t *root, Namval_t *np)
{
	Dt_t			*d;
	struct sh_scoped	*sc;
	for(d = root; d; d = d->view)
		if((*d->meth->searchf)(d,np,DT_SEARCH)==np)
			return d;
	/*
	 * A nameref may refer to a variable in a caller's local scope, which
	 * is not in the current scope's view chain.
	 */
	for(sc = &sh.st; sc; sc = sc->prevst)
	{
		for(d = sc->save_tree; d; d = d->view)
			if((*d->meth->searchf)(d,np,DT_SEARCH)==np)
				return d;
	}
	return NULL;
}

/*
 * Low level implementation helper for sh_assignok()
 */
static void assignok_impl(Namval_t *np,int add,Dt_t *home)
{
	Namval_t		*mp;
	struct Link		*lp;
	struct subshell		*sp = subshell_data;
	Dt_t			*dp = home;
	Namval_t		*mpnext;
	Namarr_t		*ap;
	unsigned int		save;
	/*
	 * Recursive calls for array elements bypass the check in sh_assignok().
	 * Element nodes of .sh.match have nvmeta pointing to SH_MATCHNOD, whose
	 * node block sh_setmatch() frees and reallocates.
	 */
	if(np->nvmeta==SH_MATCHNOD)
		return;
	/*
	 * A type instance is not saved in a subshell scope if one of its members has
	 * already been saved there; the member's value is then restored on its own.
	 */
	if(add && nv_typeparent(np)==np)
		for(lp=sp->svar; lp; lp=lp->next)
			if(is_member(lp->node,np))
				return;
	/*
	 * An indexed array that is being unset or moved in a virtual subshell
	 * (add == 0) must be moved as a whole, so fall through in that case.
	 */
	if((ap=nv_arrayptr(np)) && (add || array_assoc(ap)) && (mp=nv_opensub(np)))
	{
		Dt_t	*last_root = sh.last_root;
		Namval_t *last_table = sh.last_table;
		sh.last_root = ap->table;
		assignok_impl(mp,add,home);
		sh.last_root = last_root;
		sh.last_table = last_table;
		if(!add || array_assoc(ap))
			return;
	}
	for(lp=sp->svar; lp;lp = lp->next)
	{
		if(lp->node==np)
			return;
	}
	/* first two pointers use linkage from np */
	lp = (struct Link*)sh_malloc(sizeof(*np)+2*sizeof(void*));
	memset(lp,0, sizeof(*mp)+2*sizeof(void*));
	lp->node = np;
	if(!add &&  nv_isvtree(np))
	{
		Namval_t	fake;
		Dt_t		*walk, *root=sh.var_tree;
		char		*name = nv_name(np);
		size_t		len = strlen(name);
		fake.nvname = name;
		mpnext = dtnext(root,&fake);
		dp = root->walk?root->walk:root;
		while(mp=mpnext)
		{
			walk = root->walk?root->walk:root;
			mpnext = dtnext(root,mp);
			if(strncmp(name,mp->nvname,len) || mp->nvname[len]!='.')
				break;
			nv_delete(mp,walk,NV_NOFREE);
			*((Namval_t**)mp) = lp->child;
			lp->child = mp;
		}
	}
	lp->dict = dp;
	mp = (Namval_t*)&lp->dict;
	lp->next = subshell_data->svar;
	subshell_data->svar = lp;
	save = sh.subshell;
	sh.subshell = 0;
	mp->nvname = np->nvname;
	/* Copy value pointers for variables whose values are pointers into the static scope, sh.st */
	if((char*)np->nvalue >= (char*)&sh.st && (char*)np->nvalue < (char*)&sh.st + sizeof(struct sh_scoped))
		mp->nvalue = np->nvalue;
	if(nv_isattr(np,NV_NOFREE))
		nv_onattr(mp,NV_IDENT);
	nv_clone(np,mp,(add?(nv_isnull(np)?0:NV_NOFREE)|NV_ARRAY:NV_MOVE));
	sh.subshell = save;
}

/*
 * This routine will make a copy of the given node in the
 * layer created by the most recent virtual subshell if the
 * node hasn't already been copied.
 *
 * add == 0:    Move the node pointer from the parent shell to the current virtual subshell.
 * add == 1:    Create a copy of the node pointer in the current virtual subshell.
 */
void sh_assignok(Namval_t *np,int add)
{
	Dt_t		*home;
	Namval_t	*mp, *parent;
	int		depth;
	/*
	 * Don't create a scope during virtual subshell cleanup (see nv_restore()) or if this is a subshare.
	 * Also, ${.sh.level} (SH_LEVELNOD) is handled specially and is not scoped in virtual subshells.
	 * The element nodes of .sh.match are also excluded: sh_setmatch() frees and reallocates their node block.
	 */
	if(sh.nv_restore || sh.subshare || np==SH_LEVELNOD || np->nvmeta==SH_MATCHNOD)
		return;
	home = owning_dict(sh.var_tree,np);
	for(mp = np, depth = 0; !home && depth < 64; depth++)
	{
		if(!(parent=node_parent(mp)) || parent==np)
			break;
		home = owning_dict(sh.var_tree,parent);
		mp = parent;
	}
	assignok_impl(np, add, home ? home : sh.var_tree);
}

/*
 * Helper for nv_restore() to restore a variable with a default discipline.
 * These need to be restored via nv_putval() so their disciplines restore state.
 *
 * mp: variable to restore into
 * np: copy to restore from (was saved by sh_assignok())
 */
static inline void restore_specialvar(Namval_t *mp, Namval_t *np)
{
	void *val;
	nvflag_t np_flags = np->nvflag;
	int mp_freeable = !nv_isattr(mp, NV_NOFREE);
	if (np_flags & NV_INTEGER)
	{
		if ((np_flags & NV_DOUBLE) == NV_DOUBLE)
		{
			/* Use the value returned by the discipline, e.g. for SECONDS */
			Sfdouble_t ld = nv_getnum(np);
			if ((np_flags & NV_LONG) && sizeof(double) < sizeof(Sfdouble_t))
			{
				val = sh_malloc(sizeof(Sfdouble_t));
				*((Sfdouble_t*)val) = ld;
			}
			else
			{
				val = sh_malloc(sizeof(double));
				*((double*)val) = (double)ld;
			}
		}
		else
		{
			/* Copy integer bits directly to avoid loss of precision */
			size_t size;
			if (np_flags & NV_LONG)
				size = sizeof(Sflong_t);
			else if (np_flags & NV_SHORT)
				size = sizeof(int16_t);
			else
				size = sizeof(int32_t);
			val = sh_malloc(size);
			if (np->nvalue && np->nvalue != Empty && np->nvalue != AltEmpty)
				memcpy(val, np->nvalue, size);
			else
				memset(val, 0, size);
		}
	}
	else
		val = nv_getval(np);
	nv_putval(mp, val, NV_RDONLY|NV_NOFREE|np_flags);
	/*
	 * Passing NV_NOFREE to nv_putval: (1) avoids creating a new copy
	 * of val; (2) sets NV_NOFREE in the node. We only want (1) here.
	 */
	if (mp_freeable)
		nv_offattr(mp, NV_NOFREE);
	/*
	 * Some disciplines may still create a newly allocated value.
	 */
	if (np->nvalue != mp->nvalue && !nv_isattr(np, NV_NOFREE))
		free(np->nvalue);
}

/*
 * Free a scalar value that is about to be overwritten or released.
 * A minimal node normally stores its value in a parent compound's data
 * block, which must not be freed separately; but a member of a type
 * instance may hold a separately allocated value, which must be freed.
 */
static inline void free_scalarvalue(Namval_t *n)
{
	Namval_t *tp = nv_typeparent(n);
	if (n->nvalue && !nv_isvtree(n) && !nv_isref(n) && !nv_arrayptr(n) && !nv_isattr(n,NV_NOFREE)
	&& (!nv_isattr(n,NV_MINIMAL) || (tp && tp!=n && !nv_istypeval(n,n->nvalue))))
	{
		if (n->nvalue!=Empty && n->nvalue!=AltEmpty)
			free(n->nvalue);
		n->nvalue = NULL;
	}
}

static inline void free_disciplines(Namval_t *n)
{
	Namfun_t *nf, *next;
	/* note: freeing disciplines breaks the checks in free_scalarvalue() */
	for (nf = n->nvfun; nf; nf = next)
	{
		next = nf->next;
		if (!(nf->namflags & NAMFUN_NOFREE))
			free(nf);
	}
}

/*
 * Return the number of disciplines on the list <fp>
 */
static inline size_t count_disciplines(Namfun_t *fp)
{
	size_t n = 0;
	while (fp)
		n++, fp = fp->next;
	return n;
}

/*
 * Free the discipline functions that were created within a virtual subshell
 * and return the resulting head of <mp>'s discipline list.
 *
 * New disciplines are pushed onto the head of a variable's discipline list, so
 * the ones created in the subshell precede the <keep> disciplines that were
 * already on the list when the subshell started. Those are not necessarily the
 * same objects, because sh_assignok() clones them into the saved copy of the
 * variable, so <saved> points at that clone list to avoid freeing a saved
 * discipline by mistake.
 */
static Namfun_t *free_subshell_disciplines(Namval_t *mp, Namfun_t *saved, size_t keep)
{
	Namfun_t	*fp, *next, *sp;
	size_t		n, total;
	if ((total = count_disciplines(mp->nvfun)) <= keep)
		return mp->nvfun;
	for (n = total - keep, fp = mp->nvfun; n && fp; n--)
	{
		for (sp = saved; sp && sp!=fp; sp = sp->next)
			;
		if (sp == fp)
			break;  /* the saved disciplines start here, so stop */
		next = fp->next;
		if (!(fp->namflags & NAMFUN_NOFREE))
			free(fp);
		mp->nvfun = fp = next;
	}
	return mp->nvfun;
}

/*
 * Return true if <np> is still on the subshell's saved-variable list. Used to
 * make sure a parent array node has not already been freed during restore.
 */
static int is_saved(struct subshell *sp, Namval_t *np)
{
	struct Link *lp;
	for(lp=sp->svar; lp; lp=lp->next)
		if(lp->node==np)
			return 1;
	return 0;
}

/*
 * During a subshell restore, compound member nodes that were restored from a
 * saved copy must not be unset again when their containing array or compound
 * variable is torn down; the restored value is owned by the parent shell.
 */
static Namval_t	**protectlist;
static size_t	nprotect, maxprotect;

static void protect_add(Namval_t *np)
{
	if(nprotect >= maxprotect)
	{
		protectlist = sh_realloc(protectlist, (maxprotect+512) * sizeof(Namval_t *));
		maxprotect += 512;
	}
	protectlist[nprotect++] = np;
}

static void protect_clear(void)
{
	free(protectlist);
	protectlist = NULL;
	nprotect = maxprotect = 0;
}

int sh_isprotected(Namval_t *np)
{
	size_t i;
	for(i=0; i<nprotect; i++)
		if(protectlist[i]==np)
			return 1;
	return 0;
}

/*
 * restore the variables
 */
static void nv_restore(struct subshell *sp)
{
	struct Link	*lp, *lq;
	Namval_t	*mp, *np;
	Namval_t	*mpnext;
	Namfun_t	*fp;
	nvflag_t	flags;
	int		discard, orphan, newvar;
	Namarr_t	*map;
	protect_clear();
	sh.nv_restore = 1;
	for(lp=sp->svar; lp; lp=lq)
	{
		np = (Namval_t*)&lp->dict;
		lq = lp->next;
		mp = lp->node;
		if(!mp->nvname)
			continue;
		flags = 0;
		if(nv_isattr(mp,NV_MINIMAL) && !nv_isattr(np,NV_EXPORT))
			flags |= NV_MINIMAL;
		if(nv_isarray(mp))
		{
			Namarr_t	*ap;
			nv_putsub(mp,NULL,0,ARRAY_SCAN);
			/*
			 * nv_putsub() clears ARRAY_SCAN again when the scan finds no
			 * elements, but array_putval() -- which nv_unset() calls below to
			 * free the array -- only frees an array that is flagged as fully
			 * scanned, so the array would be leaked. An array without elements
			 * is fully scanned by definition, so flag it as such.
			 */
			if ((ap = nv_arrayptr(mp)) && array_elem(ap)==0)
				ap->flags |= ARRAY_SCAN;
		}
		discard = 0;
		orphan = 0;
		/*
		 * An empty saved copy means the variable is new in this subshell.
		 */
		newvar = (!np->nvalue && !np->nvflag && !np->nvfun && !np->nvmeta);
		if(np->nvalue==Empty)
		{
			if(nv_isnull(mp) && !nv_isvtree(np))
			{
				sh_subclearref(mp);
				free(mp);
				goto skip;
			}
			if(mp->nvalue && mp->nvalue!=Empty)
				nv_offattr(mp,NV_NOFREE);
			if(!nv_isarray(np) && !nv_isvtree(np))
			{
				discard = 1;	/* variable was unset before the subshell */
				/*
				 * A compound array element node that was removed from its
				 * parent while the subshell had a saved copy is orphaned:
				 * nv_delete() could not free it, and the parent no longer
				 * references it. Free it after unsetting.
				 */
				if(mp->nvalue==Empty && np->nvmeta && is_saved(sp,(Namval_t*)np->nvmeta)
				&& nv_isarray((Namval_t*)np->nvmeta)
				&& (map=nv_arrayptr((Namval_t*)np->nvmeta)) && map->table
				&& !array_assoc(map) && !nv_arraycontains((Namval_t*)np->nvmeta,mp))
					orphan = 1;
			}
		}
		else if(!np->nvalue && !nv_isarray(np) && !nv_isvtree(np))
		{
			/* array, compound or scalar was created in the subshell */
			if(nv_isarray(mp) || nv_isvtree(mp))
				discard = 1;
			else if(!np->nvfun && mp->nvalue && mp->nvalue!=Empty)
				discard = 1;
			else if(!mp->nvalue && !mp->nvfun && np->nvmeta && is_saved(sp,(Namval_t*)np->nvmeta)
			&& nv_isarray((Namval_t*)np->nvmeta)
			&& (map=nv_arrayptr((Namval_t*)np->nvmeta)) && map->table
			&& !array_assoc(map) && !nv_arraycontains((Namval_t*)np->nvmeta,mp))
				orphan = 1;	/* removed from its parent array in the subshell */
		}
		else if(!nv_isarray(mp) && !nv_isvtree(mp) && mp->nvalue && np->nvalue && mp->nvalue!=np->nvalue
		&& np->nvmeta && nv_isarray((Namval_t*)np->nvmeta))
			nv_offattr(mp,NV_NOFREE);	/* array element's value was replaced */
		fp = mp->nvfun;  /* save the pre-restore parent scope disciplines list */
		if(discard)
		{
			/* data created in the subshell is private: let the table frees be deferred */
			sh.nv_restore = 2;
			nv_unset(mp,NV_RDONLY|NV_CLONE);
			sh.nv_restore = 1;
		}
		else
			nv_unset(mp,NV_RDONLY|NV_CLONE);
		if(nv_isarray(np))
		{
			nv_clone(np,mp,NV_MOVE);
			nv_arrayclrfree(mp);
			goto skip;
		}
		if(orphan)
		{
			nv_offattr(mp,NV_NOFREE);
			if(!nv_ispredef(mp) && !mp->nvfun)
			{
				sh_subclearref(mp);
				free(mp);
			}
			goto skip;
		}
		nv_setsize(mp,nv_size(np));
		if(!(flags&NV_MINIMAL))
			mp->nvmeta = np->nvmeta;
		/*
		 * Free leftover disciplines and scalar values from subshell variables
		 * with shell discipline functions. Note that nv_unset() above does not
		 * run the unset discipline during virtual subshell cleanup, so any
		 * discipline created within the subshell is still on <mp>'s list here.
		 */
		if(!(fp && mp->nvfun==fp && np->nvfun && np->nvfun!=fp))
		{
			if (mp->nvfun)
			{
				if (np->nvfun)
					free_subshell_disciplines(mp, np->nvfun, count_disciplines(np->nvfun));
				else
				{
					if (mp->nvalue != np->nvalue)
						free_scalarvalue(mp);
					free_disciplines(mp);
				}
			}
			mp->nvfun = np->nvfun;
			fp = NULL;  /* Avoid duplicate freeing below */
		}
		else
		{
			/*
			 * The subshell redefined a discipline function instead of adding
			 * one, so <fp> is still the parent's own struct vardisc rather than
			 * one made in the subshell. Its definitions do refer to the subshell's
			 * functions now, so copy back the ones that sh_assignok() saved in
			 * <np> when the subshell started. The saved copy is freed below.
			 */
			nv_restore_disc(mp,np);
		}
		if(nv_isattr(np,NV_IDENT))
		{
			nv_offattr(np,NV_IDENT);
			flags |= NV_NOFREE;
		}
		mp->nvflag = np->nvflag|(flags&NV_MINIMAL);
		if(nv_enforcedisc(mp))
			restore_specialvar(mp, np);
		else
		{
			if(fp && mp->nvalue!=np->nvalue)
				free_scalarvalue(mp);
			mp->nvalue = np->nvalue;
		}
		if(strchr(mp->nvname,'['))
			protect_add(mp);	/* compound array member; do not free its restored value below */
		if(fp)
			free_disciplines(np);
		np->nvfun = NULL;
		if(nv_isattr(mp,NV_EXPORT))
		{
			char *name = nv_name(mp);
			env_change();
			if(strcmp(name,"_AST_FEATURES")==0)
				astconf(NULL, NULL, NULL);
		}
		else if(nv_isattr(np,NV_EXPORT))
			env_change();
		nv_onattr(mp,flags);
		/*
		 * Reattach an associative array element that was unset in the subshell
		 * and whose array was then saved; its saved table lacks the element.
		 */
		if(!newvar && mp->nvmeta && nv_isarray((Namval_t*)mp->nvmeta)
		&& (map=nv_arrayptr((Namval_t*)mp->nvmeta)) && map->table && array_assoc(map))
		{
			Namval_t *xp = (Namval_t*)dtsearch(map->table,mp);
			if(!xp)
			{
				dtinsert(map->table,mp);
				if(!nv_isattr(mp,NV_NOCOUNT))
					map->nelem++;
			}
			else if(xp!=mp && nv_isnull(xp) && !nv_isnull(mp) && !is_saved(sp,xp))
			{
				/* replace a null node left behind by a subscript lookup */
				nv_delete(xp,map->table,0);
				dtinsert(map->table,mp);
				if(!nv_isattr(mp,NV_NOCOUNT))
					map->nelem++;
			}
		}
		if(newvar && !nv_ispredef(mp) && strchr(mp->nvname,'['))
		{
			/*
			 * Remove this subshell's compound array member nodes (e.g.
			 * 'a[1].x'), as their husks would shadow a later element of the
			 * same name. Plain variables may still be nameref targets.
			 */
			Dt_t *base = dtview(sh.var_tree,NULL);
			if(dtsearch(sh.var_tree,mp)==mp)
			{
				sp->svar = lq;	/* so nv_delete() does not see it as saved */
				nv_delete(mp,sh.var_tree,0);
			}
			dtview(sh.var_tree,base);
		}
	skip:
		for(mp=lp->child; mp; mp=mpnext)
		{
			mpnext = *((Namval_t**)mp);
			dtinsert(lp->dict,mp);
		}
		free(lp);
		sp->svar = lq;
	}
	protect_clear();
	sh.nv_restore = 0;
}

/*
 * Return pointer to tracked alias tree (a.k.a. hash table, i.e. cached $PATH search results).
 * Create new one if in a subshell and one doesn't exist and 'create' is non-zero.
 */
Dt_t *sh_subtracktree(int create)
{
	struct subshell *sp = subshell_data;
	if(create && sh.subshell && !sh.subshare)
	{
		if(sp && !sp->strack)
		{
			sp->strack = dtopen(&_Nvdisc,Dtset);
			dtview(sp->strack,sh.track_tree);
			sh.track_tree = sp->strack;
		}
	}
	return sh.track_tree;
}

/*
 * return pointer to function tree
 * create new one if in a subshell and one doesn't exist and create is non-zero
 */
Dt_t *sh_subfuntree(int create)
{
	struct subshell *sp = subshell_data;
	if(create && sh.subshell && !sh.subshare)
	{
		if(sp && !sp->sfun)
		{
			sp->sfun = dtopen(&_Nvdisc,Dtoset);
			dtview(sp->sfun,sh.fun_tree);
			sh.fun_tree = sp->sfun;
		}
	}
	return sh.fun_tree;
}

/*
 * Return pointer to the function autoload loop detection tree.
 * Create new one if in a subshell and one doesn't exist and 'create' is non-zero.
 */
Dt_t *sh_subloopdetecttree(int create)
{
	struct subshell *sp = subshell_data;
	if(!sh.funload_loopdetect_tree)
		sh.funload_loopdetect_tree = dtopen(&_Nvdisc,Dtoset);
	if(create && sh.subshell && !sh.subshare)
	{
		if(sp && !sp->sfaldt)
		{
			sp->sfaldt = dtopen(&_Nvdisc,Dtoset);
			dtview(sp->sfaldt, sh.funload_loopdetect_tree);
			sh.funload_loopdetect_tree = sp->sfaldt;
		}
	}
	return sh.funload_loopdetect_tree;
}

int sh_subsavefd(int fd)
{
	struct subshell *sp = subshell_data;
	int old=0;
	if(sh.subshell && (!sh.subshare || fd==1))
	{
		old = !(sp->fdsaved&(1<<fd));
		sp->fdsaved |= (1<<fd);
	}
	return old;
}

/*
 * Return sh.topfd as it was at the entry of the current subshell.
 */
int sh_subtopfd(void)
{
	return subshell_data ? subshell_data->topfd : 0;
}

void sh_subjobcheck(pid_t pid)
{
	struct subshell *sp = subshell_data;
	while(sp)
	{
		if(sp->cpid==pid)
		{
			if(sp->coutpipe > -1)
				sh_close(sp->coutpipe);
			if(sp->cpipe > -1)
				sh_close(sp->cpipe);
			sp->coutpipe = sp->cpipe = -1;
			return;
		}
		sp = sp->prev;
	}
}

#if _lib_openat

/*
 * Set the file descriptor for the current shell's PWD without wiping
 * out the stored file descriptor for the parent shell's PWD.
 */
void sh_pwdupdate(int fd)
{
	struct subshell *sp = subshell_data;
	if(!(sh.subshell && !sh.subshare && sh.pwdfd == sp->pwdfd) && sh.pwdfd > 0)
		sh_close(sh.pwdfd);
	sh.pwdfd = fd;
}

/*
 * Check if the parent shell has a valid PWD fd to return to.
 * Only for use by cd inside of virtual subshells.
 */
int sh_validate_subpwdfd(void)
{
	struct subshell *sp = subshell_data;
	return sp->pwdfd > 0;
}

#endif /* _lib_openat */

/*
 * Close all prior file descriptors for the subshell PWDs no longer in use.
 * This is always called after forking to avoid leaking unused file descriptors
 * to the child processes.
 */
void sh_clear_subshell_pwdfd(void)
{
	struct subshell *sp = subshell_data;
#if _lib_openat
	int prevfd = sh.pwdfd;
	while(sp)
	{
		if(sp->pwdfd > -1 && sp->pwdfd != prevfd)
		{
			sh_close(sp->pwdfd);
			prevfd = sp->pwdfd;
		}
		sp = sp->prev;
	}
#else
	while(sp)
	{
		if(sp->pwdclose)
		{
			sh_close(sp->pwdfd);
			sp->pwdclose = 0;
			sp->pwdfd = -1;
		}
		sp = sp->prev;
	}
#endif /* _lib_openat */
}

/*
 * Run command tree <t> in a virtual subshell
 * If comsub is not null, then output will be placed in temp file (or buffer)
 * If comsub is not null, the return value will be a stream consisting of
 * output of command <t>.  Otherwise, NULL will be returned.
 */
Sfio_t *sh_subshell(Shnode_t *t, int flags, char comsub)
{
	struct subshell sub_data;
	struct subshell *sp = &sub_data;
	int n, jmpval;
	volatile int fatalerror = 0, saveerrno = 0;
	int argcnt;
	unsigned int savecurenv = sh.curenv;
	int savejobpgid = job.curpgid;
	int *saveexitval = job.exitval;
	char **savsig = NULL;
	size_t nsig = 0;
	struct funtrap *save_funtrap = sh.funtrap;
	struct funtrap sub_trap;
	Sfio_t *volatile iop = NULL;
	char *volatile exittrap = NULL;
	struct checkpt checkpoint;
	struct sh_scoped savst;
	struct dolnod   *argsav = NULL;
	sfsync(sh.outpool);
	memset((char*)sp, 0, sizeof(*sp));
	sp->options = sh.options;
	sp->subshare = sh.subshare;
	sp->comsub = sh.comsub;
	sp->intrap_exit_n = sh.intrap_exit_n;
	sh.intrap_exit_n = 0;
	sp->pwdfd = -1;	/* pwdfd should not be initialized to stdin */
	sp->topfd = sh.topfd;
	sh_sigcheck();
	/* arm critical signal region */
	sh.sigcritical |= SH_SIGDEFER;
	if(sh.curenv==0)
	{
		subshell_data = NULL;
		subenv = 0;
	}
	sh.curenv = ++subenv;
	savst = sh.st;
	sh.subshell++;		/* increase level of virtual subshells */
	sh.realsubshell++;	/* increase ${.sh.subshell} */
	sp->prev = subshell_data;
	subshell_data = sp;
	if(argsav = sh_arguse())
		argcnt = argsav->dolrefcnt;
	sp->jobs = job_subsave();
	/* make sure initialization has occurred */
	if(!sh.pathlist)
	{
		sh.pathinit = 1;
		path_get(e_dot);
		sh.pathinit = 0;
	}
#if !_lib_openat
	if(!sh.pwd)
		path_pwd();
#endif /* !_lib_openat */
	sp->bckpid = sh.bckpid;
	if(comsub)
		sh_stats(STAT_COMSUB);
	else
		job.curpgid = 0;
	sh.subshare = comsub==2;
	if(!sh.subshare)
		sp->pathlist = path_dup((Pathcomp_t*)sh.pathlist);
	if(comsub)
		sh.comsub = comsub;
	if(!sh.subshare)
	{
		char *save_debugtrap = NULL;
#if _lib_openat
		sp->pwd = sh_strdup(sh.pwd);
		sp->pwdfd = sh.pwdfd;
#else
		struct subshell *xp;
		for(xp=sp->prev; xp; xp=xp->prev)
		{
			if(xp->pwdfd>0 && xp->pwd && strcmp(xp->pwd,sh.pwd)==0)
			{
				sp->pwdfd = xp->pwdfd;
				break;
			}
		}
		if(sp->pwdfd<0)
		{
			n = sh_open(e_dot,O_SEARCH|O_cloexec);
			if(n>=0)
			{
				sp->pwdfd = n;
				if(n<10)
				{
					sp->pwdfd = sh_fcntl(n,F_dupfd_cloexec,10);
					sh_close(n);
				}
				if(sp->pwdfd>0)
				{
					if(!(sh.fdstatus[sp->pwdfd]&IOCLEX))
						sh_fcntl(sp->pwdfd,F_SETFD,FD_CLOEXEC);
					sp->pwdclose = 1;
				}
			}
		}
		sp->pwd = (sh.pwd?sh_strdup(sh.pwd):0);
#endif /* _lib_openat */
		sp->mask = sh.mask;
		sh_stats(STAT_SUBSHELL);
		sp->cpid = sh.cpid;
		sp->coutpipe = sh.coutpipe;
		sp->cpipe = sh.cpipe[1];
		sh.cpid = 0;
		/* save trap table */
		memset(sh.st.trapnofree, 0xFF, sizeof sh.st.trapnofree);
		sh.st.otrap = savst.trap;
		if((nsig = sh.st.trapmax * sizeof(char**)) > 0)
			savsig = sh.st.otrapcom = memcpy(stkalloc(sh.stk, nsig), sh.st.trapcom, nsig);
		else
			sh.st.otrapcom = NULL;
		if(sh_isoption(SH_FUNCTRACE) && sh.st.trap[SH_DEBUGTRAP] && *sh.st.trap[SH_DEBUGTRAP])
			save_debugtrap = sh_strdup(sh.st.trap[SH_DEBUGTRAP]);
		/*
		 * The traps of the environment that started this subshell are reset
		 * below, so record its trap table in the sh.funtrap chain. This
		 * allows sh_sigprocess() to defer a signal trapped by the caller
		 * until this subshell has exited, instead of letting it interrupt
		 * the subshell and lose its output; see sigdefer_subshell() in
		 * fault.c. Applies to a ( ... ) subshell as well as to a command
		 * substitution, which is the same kind of virtual subshell.
		 */
		sub_trap.trapcom = savsig;
		sub_trap.max = savst.trapmax;
		sub_trap.prev = save_funtrap;
		sh.funtrap = &sub_trap;
		sh_sigreset(0);
		if(save_debugtrap)
			sh.st.trap[SH_DEBUGTRAP] = save_debugtrap;
		/* save upper bound for $SRANDOM */
		sp->srand_upper_bound = sh.srand_upper_bound;
	}
	sh_pushcontext(&checkpoint,SH_JMPSUB);
	jmpval = sigsetjmp(checkpoint.buff,0);
	if(jmpval==0)
	{
		if(comsub)
		{
			/* disable job control */
			sh.spid = 0;
			sp->jobcontrol = job.jobcontrol;
			job.jobcontrol=0;
			sh_offstate(SH_MONITOR);
			sp->pipe = sp;
			/* save sfstdout and status */
			sp->saveout = sfswap(sfstdout,NULL);
			sp->fdstatus = sh.fdstatus[1];
			sp->tmpfd = -1;
			sp->pipefd = -1;
			/* use sftmp() file for standard output */
			if(!(iop = sftmp(PIPE_BUF)))
			{
				sfswap(sp->saveout,sfstdout);
				errormsg(SH_DICT,ERROR_system(1),e_tmpcreate);
				UNREACHABLE();
			}
			sfswap(iop,sfstdout);
			sfset(sfstdout,SFIO_READ,0);
			sh.fdstatus[1] = IOWRITE;
		}
		else if(sp->prev)
			sp->pipe = sp->prev->pipe;
		flags |= sh_state(SH_NOFORK);
		/* execute the subshell only if no actionable signal arrived while deferred */
		if(!(sh.sigcritical & SH_SIGDEFERHIT))
		{
#if !_lib_openat
			if(sp->pwdfd < 0 && !sh.subshare)	/* if we couldn't get a file descriptor to our PWD ... */
				sh_subfork();			/* ...we have to fork, as we cannot fchdir back to it. */
#endif /* !_lib_openat */
			/* Virtual subshells are not safe to suspend (^Z, SIGTSTP) in the interactive main shell. */
			if(sh_isstate(SH_INTERACTIVE))
			{
				sh_offstate(SH_INTERACTIVE);
				sh_offstate(SH_TTYWAIT);
				if(comsub)
					sigblock(SIGTSTP);
				else
					sh_subfork();
			}
			/* On scripts with -m on, we must fork any non-comsub subshell invoked from the main
			 * shell in order for it to start and lead a new process group (via _sh_fork()).  */
			else if(sh_isstate(SH_MONITOR))
				sh_subfork();
			/* disarm critical signal region */
			sh.sigcritical = 0;
			/* Execute the subshell tree */
			sh_exec(t,flags);
		}
	}
	/* re-arm critical signal region */
	sh.sigcritical |= SH_SIGDEFER;
	if(comsub!=2 && jmpval!=SH_JMPSUB && sh.st.trapcom[0] && sh.subshell)
	{
		/* trap on EXIT not handled by child */
		exittrap = sh.st.trapcom[0];
		sh.st.trapcom[0] = NULL;	/* prevent recursion */
		sh_trap(exittrap,0);
		sh.sigcritical |= SH_SIGDEFER;
	}
	/* free the EXIT trap action outside of the block above; sh_trap() may longjmp back to the sigsetjmp further up */
	if(exittrap)
	{
		if(exittrap != Empty)
			free(exittrap);
		exittrap = NULL;
	}
	if(sh.subshell==0)	/* we must have forked with sh_subfork(); this is the child process */
	{
		subshell_discard(0);
		sh_popcontext(&checkpoint);
		/* disarm critical signal region */
		sh.sigcritical = 0;
		if(jmpval==SH_JMPSCRIPT)
			siglongjmp(*sh.jmplist,jmpval);
		sh.exitval &= SH_EXITMASK;
		if(sh.chldexitsig)
			sh.exitval |= SH_EXITSIG;
		sh_done(0);
	}
	nv_restore(sp);
	/*
	 * Restore persistent redirections before using standard output, so a
	 * command substitution's captured stdout stream is restored first.
	 */
	if(sh.topfd != checkpoint.topfd)
		sh_iorestore(checkpoint.topfd|IOSUBSHELL,jmpval);
	if(comsub)
	{
		if(savst.states & sh_state(SH_INTERACTIVE))
			sigrelease(SIGTSTP);
		/* re-enable job control */
		job.jobcontrol = sp->jobcontrol;
		if(savst.states & sh_state(SH_MONITOR))
			sh_onstate(SH_MONITOR);
		if(sp->pipefd>=0)
		{
			/* sftmp() file has been returned into pipe */
			iop = sh_iostream(sp->pipefd,0);
			sfclose(sfstdout);
		}
		else
		{
			/*
			 * Collect the output of any child processes that are still
			 * connected to a pipe. This blocks until they have all
			 * disconnected from the pipe, so no output is lost.
			 */
			sh_comsubpipedrain(0);
			/*
			 * Wait for any remaining foreground child process.
			 */
			if(sh.spid)
			{
				int e = sh.exitval;
				char c = sh.chldexitsig;
				job_wait(sh.spid);
				sh.exitval = e, sh.chldexitsig = c;
				if(sh.pipepid==sh.spid)
					sh.spid = 0;
				sh.pipepid = 0;
			}
			/* move tmp file to iop and restore sfstdout */
			iop = sfswap(sfstdout,NULL);
			if(!iop)
			{
				/* maybe locked try again */
				sfclrlock(sfstdout);
				iop = sfswap(sfstdout,NULL);
			}
			if(iop && sffileno(iop)==1)
			{
				int fd = sfsetfd_cloexec(iop,sh_iosafefd(3));
				if(fd<0)
				{
					sh.toomany = 1;
					((struct checkpt*)sh.jmplist)->mode = SH_JMPERREXIT;
					errormsg(SH_DICT,ERROR_system(1),e_toomany);
					UNREACHABLE();
				}
				if(fd >= sh.lim.open_max)
					sh_iovalidfd(fd);
				sh.sftable[fd] = iop;
				sh.fdstatus[fd] = (sh.fdstatus[1]|IOCLEX);
				sh.fdstatus[1] = IOCLOSE;
			}
			sfset(iop,SFIO_READ,1);
		}
		if(sp->saveout)
		{
			sfswap(sp->saveout,sfstdout);
			sp->saveout = NULL;
		}
		else
			sfstdout = &_Sfstdout;
		/* check if standard output was preserved */
		if(sp->tmpfd>=0)
		{
			ast_close(1);
			if (fcntl(sp->tmpfd,F_DUPFD,1) != 1)
			{
				saveerrno = errno;
				fatalerror = 1;
			}
			sh_close(sp->tmpfd);
			sp->tmpfd = -1;
		}
		sh.fdstatus[1] = sp->fdstatus;
		comsubpipeclose(sp);
	}
	if(!sh.subshare)
	{
		path_delete((Pathcomp_t*)sh.pathlist);
		sh.pathlist = sp->pathlist;
		sp->pathlist = NULL;
	}
	if(sp->jobs)
	{
		void *jobs = sp->jobs;
		/*
		 * Clear the pointer before restoring.  job_subrestore() may call
		 * job_unlock(), which can reap a deferred child signal and then
		 * longjmp out via sh_sigcheck().  If that happened before this
		 * pointer was cleared, a later cleanup would restore (and free)
		 * the same saved job again.
		 */
		sp->jobs = NULL;
		job_subrestore(jobs);
	}
	sh.curenv = sh.jobenv = savecurenv;
	job.curpgid = savejobpgid;
	job.exitval = saveexitval;
	sh.bckpid = sp->bckpid;
	if(!sh.subshare)	/* restore environment if saved */
	{
		struct rand *rp;
		sh.options = sp->options;
		/* Clean up subshell hash table. */
		if(sp->strack)
		{
			Namval_t *np, *next_np;
			char save_nv_restore = sh.nv_restore;
			/* Detach this scope from the unified view. */
			sh.track_tree = dtview(sp->strack,NULL);
			/* Free all elements of the subshell hash table. */
			sh.nv_restore = 1;	/* do not create a new scope during cleanup */
			for(np = (Namval_t*)dtfirst(sp->strack); np; np = next_np)
			{
				next_np = (Namval_t*)dtnext(sp->strack,np);
				nv_unset(np,NV_RDONLY);	/* also decrements the path component's refcount */
				nv_delete(np,sp->strack,0);
			}
			sh.nv_restore = save_nv_restore;
			/* Close and free the table itself. */
			dtclose(sp->strack);
			sp->strack = NULL;
		}
		/* Clean up subshell function table. */
		if(sp->sfun)
		{
			Namval_t *np, *next_np;
			char save_nv_restore = sh.nv_restore;
			/* Detach this scope from the unified view. */
			sh.fun_tree = dtview(sp->sfun,NULL);
			/* Free all elements of the subshell function table. */
			sh.nv_restore = 1;	/* do not create a new scope during cleanup */
			for(np = (Namval_t*)dtfirst(sp->sfun); np; np = next_np)
			{
				struct Ufunction *rq = np->nvalue;
				next_np = (Namval_t*)dtnext(sp->sfun,np);
				if(!rq)
				{
					/* Dummy node created by unall() to mask parent shell function. */
					nv_delete(np,sp->sfun,0);
					continue;
				}
				nv_onattr(np,NV_FUNCTION);  /* in case invalidated by unall() */
				if(rq->fname && sh.fpathdict && nv_search(rq->fname,sh.fpathdict,0))
				{
					/* Autoloaded function. It must not be freed. */
					rq->fdict = NULL;
					nv_delete(np,sp->sfun,NV_FUNCTION|NV_NOFREE);
				}
				else
				{
					nv_unset(np,NV_RDONLY);
					nv_delete(np,sp->sfun,NV_FUNCTION);
				}
			}
			sh.nv_restore = save_nv_restore;
			if(sh.last_root==sp->sfun)
				sh.last_root = NULL;
			dtclose(sp->sfun);
			sp->sfun = NULL;
		}
		/* Clean up subshell autoload loop detection tree. */
		if(sp->sfaldt)
		{
			sh.funload_loopdetect_tree = dtview(sp->sfaldt,NULL);
			dtclose(sp->sfaldt);
			sp->sfaldt = NULL;
		}
		n = sh.st.trapmax-savst.trapmax;
		sh_sigreset(1);
		if(n>0)
			memset(&sh.st.trapcom[savst.trapmax],0,(size_t)n*sizeof(char*));
		sh.st = savst;
		sh.st.otrap = NULL;
		sh.funtrap = save_funtrap;
		if(nsig)
			memcpy(sh.st.trapcom, savsig, nsig);
		sh.options = sp->options;
#if _lib_openat
		if(sh.pwdfd != sp->pwdfd)
		{
			/*
			 * Restore the parent shell's present working directory.
			 * Note: cd will always fork if sp->pwdfd is -1 (after calling sh_validate_subpwdfd()),
			 * which only occurs when a subshell is started with sh.pwdfd == -1. As such, in this
			 * if block sp->pwdfd is always > 0 (whilst sh.pwdfd is guaranteed to differ, and
			 * might not be valid).
			 */
			if(fchdir(sp->pwdfd) < 0)
			{
				/* Couldn't fchdir back; close the fd and cope with the error */
				sh_close(sp->pwdfd);
				saveerrno = errno;
				fatalerror = 2;
			}
			else if(sp->pwd && strcmp(sp->pwd,sh.pwd))
				path_newdir(sh.pathlist);
			if(fatalerror != 2)
				sh_pwdupdate(sp->pwdfd);
		}
#else
		/* restore the present working directory */
#if __QNX__
		/* workaround: on QNX 6.5.0, fchdir back to /dev fails with ENOSYS */
		if(sp->pwdfd > 0 && fchdir(sp->pwdfd) < 0 && !(errno==ENOSYS && chdir(sp->pwd)==0))
#else
		if(sp->pwdfd > 0 && fchdir(sp->pwdfd) < 0)
#endif /* __QNX__ */
		{
			saveerrno = errno;
			fatalerror = 2;
		}
		else if(sp->pwd && strcmp(sp->pwd,sh.pwd))
			path_newdir(sh.pathlist);
		if(sp->pwdclose)
			sh_close(sp->pwdfd);
#endif /* _lib_openat */
		free(sh.pwd);
		sh.pwd = sp->pwd;
		if(sp->mask!=sh.mask)
			umask(sh.mask=sp->mask);
		if(sh.coutpipe!=sp->coutpipe)
		{
			sh_close(sh.coutpipe);
			sh_close(sh.cpipe[1]);
		}
		sh.cpid = sp->cpid;
		sh.cpipe[1] = sp->cpipe;
		sh.coutpipe = sp->coutpipe;
		/* restore $RANDOM seed and state */
		rp = (struct rand*)RANDNOD->nvfun;
		if(sp->rand_state)
		{
			memcpy(rp->rand_seed, sp->rand_seed, sizeof rp->rand_seed);
			rp->rand_last = sp->rand_last;
		}
		/* restore $SRANDOM upper bound */
		sh.srand_upper_bound = sp->srand_upper_bound;
		/* Real subshells have their exit status truncated to 8 bits by the kernel.
		 * Since virtual subshells should be indistinguishable, do the same here. */
		sh.exitval &= SH_EXITMASK;
		if(sh.chldexitsig)
			sh.exitval |= SH_EXITSIG;
	}
	sh.subshare = sp->subshare;
	sh.subshell--;			/* decrease level of virtual subshells */
	sh.realsubshell--;		/* decrease ${.sh.subshell} */
	subshell_data = sp->prev;
	sh_popcontext(&checkpoint);
	sh.intrap_exit_n = sp->intrap_exit_n;
	if(!argsav  ||  argsav->dolrefcnt==argcnt)
		sh_argfree(argsav);
	/* disarm critical signal region */
	sh.sigcritical = 0;
	if(sp->sig)
	{
		if(sp->prev)
			sp->prev->sig = sp->sig;
		else
		{
			kill(sh.current_pid,sp->sig);
			sh_chktrap();
		}
	}
	/*
	 * Clear stale trap state *before* processing queued signals, otherwise we have a race
	 * condition: a trap set for a signal queued during cleanup would be cleared immediately.
	 */
	sh.trapnote &= SH_SIGPENDING;	/* clear stale trap state */
	/* process queued signals, but do not exit here: a signal marked for a caller scope must not abort output collection */
	if(sh.trapnote & SH_SIGPENDING)
		sh_sigprocess();
	if(sp->subpid)
		job_wait(sp->subpid);
	sh.comsub = sp->comsub;
	if(comsub && iop && sp->pipefd<0)
		sfseek(iop,0,SEEK_SET);
	if(sh.trapnote & SH_SIGTRAPBITS)
		sh_chktrap();
	if(sh.exitval > SH_EXITSIG)
	{
		int sig = sh.exitval&SH_EXITMASK;
		if(sig==SIGINT || sig== SIGQUIT)
			kill(sh.current_pid,sig);
	}
	if(fatalerror)
	{
		((struct checkpt*)sh.jmplist)->mode = SH_JMPERREXIT;
		switch(fatalerror)
		{
			case 1:
				sh.toomany = 1;
				errno = saveerrno;
				errormsg(SH_DICT,ERROR_SYSTEM|ERROR_PANIC,e_redirect);
				UNREACHABLE();
			case 2:
				/* reinit PWD as it will be wrong */
				free(sh.pwd);
				sh.pwd = NULL;
				path_pwd();
				errno = saveerrno;
				errormsg(SH_DICT,ERROR_SYSTEM|ERROR_PANIC,"Failed to restore PWD upon exiting subshell");
				UNREACHABLE();
			default:
				errormsg(SH_DICT,ERROR_SYSTEM|ERROR_PANIC,"Subshell error %d",fatalerror);
				UNREACHABLE();
		}
	}
	if(sh.ignsig)
		kill(sh.current_pid,sh.ignsig);
	if(jmpval==SH_JMPSUB && sh.lastsig)
	{
		/*
		 * If a ksh function scope reset the traps, defer
		 * the signal until sh_funscope() has restored them.
		 */
		if (sh.fn_depth && !sh.st.trapcom[sh.lastsig])
			sh_sigqueue(sh.lastsig);
		else
			kill(sh.current_pid,sh.lastsig);
	}
	if(jmpval && sh.toomany)
		siglongjmp(*sh.jmplist,jmpval);
	/*
	 * Free array/compound tables that were orphaned when the subshell's data was
	 * discarded. This cannot be done during nv_restore() as the restore may still
	 * reference the tables; at this point the subshell's commands have completed.
	 */
	nv_deferredfree();
	return iop;
}
