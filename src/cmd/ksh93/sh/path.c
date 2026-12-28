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
*               Anuradha Weeraman <anuradha@debian.org>                *
*                                                                      *
***********************************************************************/
/*
 * David Korn
 * AT&T Labs
 *
 */

#include	"FEATURE/options"
#include	"defs.h"
#include	<fcin.h>
#include	<ls.h>
#include	<nval.h>
#include	"variables.h"
#include	"path.h"
#include	"io.h"
#include	"jobs.h"
#include	"history.h"
#include	"test.h"
#if SHOPT_DYNAMIC
#include	<dlldefs.h>
#endif

#define RW_ALL	(S_IRUSR|S_IRGRP|S_IROTH|S_IWUSR|S_IWGRP|S_IWOTH)
#define LIBCMD	"cmd"


static int		canexecute(char*,int);
static void		funload(int,const char*);
static noreturn void 	exscript(char*, char*[]);
static int		checkdotpaths(Pathcomp_t*,Pathcomp_t*,Pathcomp_t*,ptrdiff_t);
static void		checkdup(Pathcomp_t*);
static Pathcomp_t	*defpath(void);

static const char *std_path(void)
{
	static const char *defpath;		/* default path that finds standard utilities */
	if(!defpath)
	{
		if(!(defpath = astconf("PATH",NULL,NULL)))
			abort();
		defpath = sh_strdup(defpath);   /* the value returned by astconf() is short-lived */
	}
	return defpath;
}

static int ondefpath(const char *name)
{
	const char *cp = std_path();
	if(cp)
	{
		const char *sp;
		while(*cp)
		{
			for(sp=name; *sp && (*cp == *sp); sp++,cp++);
			if(*sp==0 && (*cp==0 || *cp==':'))
				return 1;
			while(*cp && *cp++!=':');
		}
	}
	return 0;
}

/*
 * execve() wrapper: block all signals, reset sh_fault-caught signals to
 * SIG_DFL, process queued signals, restore the mask, then exec. Prevents
 * a signal queued after the last sh_sigcheck() from being lost at exec.
 */
static int path_execve(const char *path, char *const argv[], char *const envp[])
{
	struct sigaction action, saved[SH_TRAP];
	sigset_t allmask, changed, emptymask, oldmask;
	int sig, r, err, ran_trap = 0;

	sigemptyset(&changed);
	sigemptyset(&emptymask);
	memset(&action, 0, sizeof(action));
	action.sa_handler = SIG_DFL;
	sigemptyset(&action.sa_mask);
	sigfillset(&allmask);
	for (;;)
	{
		/* act on queued signals with original dispositions intact; run a queued trap once */
		if (sh.trapnote & SH_SIGPENDING)
			sh_sigprocess();
		if (sh.trapnote & SH_SIGSET)
			sh_exit(SH_EXITSIG);
		if (!ran_trap && (sh.trapnote & SH_SIGTRAPBITS))
		{
			ran_trap = 1;
			sh_chktrap();
			continue;
		}
		sigprocmask(SIG_BLOCK, &allmask, &oldmask);
		for (sig = 1; sig <= sh.sigmax && sig < SH_TRAP; sig++)
		{
			if (sigaction(sig, NULL, &saved[sig]) == 0 &&
			    saved[sig].sa_handler == sh_fault &&
			    sigaction(sig, &action, NULL) == 0)
				sigaddset(&changed, sig);
		}
		if (sh.trapnote & SH_SIGPENDING)
			sh_sigprocess();
		if (sh.trapnote & SH_SIGSET)
		{
			/* restore dispositions and mask before sh_exit() longjmps out */
			for (sig = 1; sig <= sh.sigmax && sig < SH_TRAP; sig++)
				if (sigismember(&changed, sig))
					sigaction(sig, &saved[sig], NULL);
			sigprocmask(SIG_SETMASK, &oldmask, NULL);
			sh_exit(SH_EXITSIG);
			/* sh_exit() returned (interactive SIGTSTP): start over */
			sigemptyset(&changed);
			continue;
		}
		if (sh.trapnote & SH_SIGPENDING)
		{
			/* a signal is deferred for a subshell or built-in; do not lose it at exec */
			for (sig = 1; sig <= sh.sigmax && sig < SH_TRAP; sig++)
				if (sigismember(&changed, sig))
					sigaction(sig, &saved[sig], NULL);
			sigprocmask(SIG_SETMASK, &oldmask, NULL);
			errno = EINTR;
			return -1;
		}
		if (!ran_trap && (sh.trapnote & SH_SIGTRAPBITS))
		{
			/* a trapped signal arrived while blocked: restore, run its trap, retry */
			ran_trap = 1;
			for (sig = 1; sig <= sh.sigmax && sig < SH_TRAP; sig++)
				if (sigismember(&changed, sig))
					sigaction(sig, &saved[sig], NULL);
			sigprocmask(SIG_SETMASK, &oldmask, NULL);
			sigemptyset(&changed);
			sh_chktrap();
			continue;
		}
		break;
	}
	/* exec with all signals unblocked: do not leak shell-internal blocks into the new program */
	sigprocmask(SIG_SETMASK, &emptymask, NULL);
	r = execve(path, argv, envp);
	err = errno;
	if (r < 0)
	{
		sigprocmask(SIG_BLOCK, &allmask, NULL);
		for (sig = 1; sig <= sh.sigmax && sig < SH_TRAP; sig++)
			if (sigismember(&changed, sig))
				sigaction(sig, &saved[sig], NULL);
		sigprocmask(SIG_SETMASK, &oldmask, NULL);
	}
	errno = err;
	return r;
}

static pid_t _spawnveg(const char *path, char* const argv[], char* const envp[], pid_t pgid)
{
	pid_t pid;
	while(1)
	{
		sh_stats(STAT_SPAWN);
		pid = spawnveg(path,argv,envp,pgid,job.jobcontrol?job.fd:-1);
		if(pid>=0 || errno!=EAGAIN)
			break;
	}
	if(pid<0 && job.jobcontrol)
		tcsetpgrp(job.fd,sh.pid);  /* if spawnveg set tcpgrp, we must restore it ourselves */
	return pid;
}

/*
 * POSIX: "The number of bytes available for the new process' combined argument and environment lists is {ARG_MAX}. It
 * is implementation-defined whether null terminators, pointers, and/or any alignment bytes are included in this total."
 * https://pubs.opengroup.org/onlinepubs/9699919799/functions/exec.html
 * So, operating systems are free to consume ARG_MAX space in whatever bizarre way they want, and may even come up with
 * more innovative ways to waste buffer space in future. In command_xargs() below, we assume that null terminators are
 * included in the total, because why wouldn't they be? Then we allow for the possibility of adding a certain number of
 * extra bytes per argument to account for pointers and whatnot. We start off from the value that was determined by the
 * _arg_extrabytes test in features/externs, but path_spawn() will increase arg_extra and retry if E2BIG still occurs.
 */
static unsigned arg_extra = _arg_extrabytes;

/*
 * For some reason, DragonFly BSD returns EFAULT instead of E2BIG or
 * ENAMETOOLONG from execve(2) for oversized argument lists or overlong
 * path names.
 *
 * On Android, execve(2) returns ENOENT instead of ENAMETOOLONG for an
 * overlong path name component, while stat(2) correctly returns
 * ENAMETOOLONG, so use stat(2) to distinguish the two.
 */
static inline int exec_errno(const char *path, int err)
{
#if __DragonFly__
	if(err == EFAULT)
		err = strlen(path) >= PATH_MAX ? ENAMETOOLONG : E2BIG;
#elif __ANDROID_API__
	if(err == ENOENT)
	{
		struct stat statb;
		if(stat(path,&statb) < 0 && errno == ENAMETOOLONG)
			err = ENAMETOOLONG;
	}
#else
	NOT_USED(path);
#endif
	return err;
}
/*
 * used with command -x to run the command in multiple passes
 * spawn is non-zero when invoked via spawn
 * the exitval is set to the maximum for each execution
 */
static pid_t command_xargs(const char *path, char *argv[],char *const envp[], int spawn)
{
	char *cp, **av, **xv;
	char **avlast = &argv[sh.xargmax], **saveargs = NULL;
	char *const *ev;
	ssize_t size, left;
	size_t nlast=1,n;
	int exitval=0;
	pid_t pid;
	if(sh.xargmin < 0)
		abort();
	/* get env/args buffer size (may change dynamically on Linux) */
	if((size = (ssize_t)astconf_long(CONF_ARG_MAX)) < 0)
		size = 131072;
	/* leave fairly generous space for the environment */
	for(ev=envp; cp= *ev; ev++)
	{
		n = strlen(cp) + 1 + arg_extra;
		size -= n + n / 2;
	}
	/* subtract lengths of leading and trailing static arguments */
	for(av=argv; (cp= *av) && av< &argv[sh.xargmin]; av++)
		size -= strlen(cp) + 1 + arg_extra;
	for(av=avlast; cp= *av; av++,nlast++)
		size -= strlen(cp) + 1 + arg_extra;
	size -= 2 + 2 * arg_extra;  /* final null env and arg elements */
	if(size < 2048)
	{
		errno = E2BIG;
		return -2;
	}
	av =  &argv[sh.xargmin];
	if(!spawn)
		job_clear();
	sh.exitval = 0;
	while(av<avlast)
	{
		/* for each argument, account for terminating zero and possible extra bytes */
		for(xv=av,left=size; left>0 && av<avlast;)
			left -= strlen(*av++) + 1 + arg_extra;
		/* leave at least two for last */
		if(left<0 && (avlast-av)<2)
			av--;
		if(xv==&argv[sh.xargmin])
		{
			n = nlast*sizeof(char*);
			saveargs = (char**)sh_malloc(n);
			memcpy(saveargs,av,n);
			memcpy(av,avlast,n);
		}
		else
		{
			for(n=(size_t)sh.xargmin; xv < av; xv++)
				argv[n++] = *xv;
			for(xv=avlast; cp=  *xv; xv++)
				argv[n++] = cp;
			argv[n] = NULL;
		}
		if(saveargs || av<avlast || (exitval && !spawn))
		{
			if((pid=_spawnveg(path,argv,envp,0)) < 0)
			{
				errno = exec_errno(path, errno);
				if(saveargs)
				{
					memcpy(av,saveargs,n);
					free(saveargs);
				}
				return -1;
			}
			job_post(pid,0);
			job_wait(pid);
			if(sh.chldexitsig)
				break;
			if(sh.exitval>exitval)
				exitval = sh.exitval;
			if(saveargs)
			{
				memcpy(av,saveargs,n);
				free(saveargs);
				saveargs = NULL;
			}
		}
		else if(spawn)
		{
			sh.xargexit = exitval;
			return _spawnveg(path,argv,envp,spawn>>1);
		}
		else
		{
			pid = path_execve(path,argv,envp);
			errno = exec_errno(path, errno);
			return pid;
		}
	}
	if(!spawn)
		exit(exitval);
	return -1;
}

/*
 * make sure PWD is set up correctly
 * Return the present working directory
 * Invokes getcwd() if necessary
 * Sets the PWD variable to this value
 */
char *path_pwd(void)
{
	char *cp;
	char tofree = 0;
	Namval_t *pwdnod;
	/* Don't bother if PWD already set */
	if(sh.pwd)
	{
		if(*sh.pwd=='/')
			return sh.pwd;
		free(sh.pwd);
	}
	/* First see if PWD variable is correct */
	pwdnod = sh_scoped(PWDNOD);
	cp = nv_getval(pwdnod);
	if(!(cp && *cp=='/' && test_inode(cp,e_dot)))
	{
		/* Check if $HOME is a path to the PWD; this ensures $PWD == $HOME
		   at login, even if $HOME is a path that contains symlinks */
		cp = nv_getval(sh_scoped(HOME));
		if(!(cp && *cp=='/' && test_inode(cp,e_dot)))
		{
			/* Get physical PWD (no symlinks) using getcwd(3) */
			cp = sh_getcwd();
			if(cp)
				tofree++;
		}
		/* Store in PWD variable */
		if(cp)
		{
			if(sh.subshell)
				sh_assignok(pwdnod,1);
			nv_putval(pwdnod,cp,NV_RDONLY);
		}
	}
	nv_onattr(pwdnod,NV_EXPORT);
	/* Neither obtained the pwd nor can fall back to sane-ish $PWD: fall back to "." */
	if(!cp)
		cp = nv_getval(pwdnod);
	if(!cp || *cp!='/')
		nv_putval(pwdnod,cp=(char*)e_dot,NV_RDONLY);
	/* Set shell PWD */
	if(!tofree)
		cp = sh_strdup(cp);
	sh.pwd = cp;
#if _lib_openat
	/* Set sh.pwdfd */
	sh_pwdupdate(sh_diropenat(AT_FDCWD,cp));
#endif /* _lib_openat */
	return sh.pwd;
}

/*
 * delete current Pathcomp_t structure
 */
void  path_delete(Pathcomp_t *first)
{
	Pathcomp_t *pp = first, *old = NULL, *ppnext;
	while(pp)
	{
		ppnext = pp->next;
		if(--pp->refcount<=0)
		{
			if(pp->lib)
				free(pp->lib);
			if(pp->bbuf)
				free(pp->bbuf);
			free(pp);
			if(old)
				old->next = ppnext;
		}
		else
			old = pp;
		pp = ppnext;
	}
}

/*
 * returns library variable from .paths
 * The value might be returned on the stack overwriting path
 */
static char *dotpaths_lib(Pathcomp_t *pp, char *path)
{
	char *last = strrchr(path,'/');
	int r;
	struct stat statb;
	if(last)
		*last = 0;
	else
		path = (char*)e_dot;
	r = stat(path,&statb);
	if(last)
		*last = '/';
	if(r>=0)
	{
		Pathcomp_t pcomp;
		char save[8];
		for( ;pp; pp=pp->next)
		{
			checkdup(pp);
			if(pp->ino==statb.st_ino && pp->dev==statb.st_dev && pp->mtime==statb.st_mtime)
				return pp->lib;
		}
		pcomp.len = 0;
		if(last)
			pcomp.len = (size_t)(last-path);
		memcpy(save, stkptr(sh.stk,PATH_OFFSET+pcomp.len),sizeof(save));
		if(checkdotpaths(NULL,NULL,&pcomp,PATH_OFFSET))
			return stkfreeze(sh.stk,1);
		memcpy(stkptr(sh.stk,PATH_OFFSET+pcomp.len),save,sizeof(save));
	}
	return NULL;
}

/*
 * check for duplicate directories on PATH
 */
static void checkdup(Pathcomp_t *pp)
{
	char		*name = pp->name;
	Pathcomp_t	*oldpp,*first;
	int		flag=0;
	struct stat	statb;
	if(stat(name,&statb)<0 || !S_ISDIR(statb.st_mode))
	{
		pp->flags |= PATH_SKIP;
		pp->dev = *name=='/';
		return;
	}
	pp->mtime = statb.st_mtime;
	pp->ino = statb.st_ino;
	pp->dev = statb.st_dev;
	if(*name=='/' && ondefpath(name))
		flag = PATH_STD_DIR;
	first = (pp->flags&PATH_CDPATH)?(Pathcomp_t*)sh.cdpathlist:path_get(Empty);
	for(oldpp=first; oldpp && oldpp!=pp; oldpp=oldpp->next)
	{
		/* Only skip duplicates within the same search list ($PATH or $FPATH) */
		if(pp->ino==oldpp->ino && pp->dev==oldpp->dev && pp->mtime==oldpp->mtime
		&& (oldpp->flags & pp->flags & (PATH_PATH|PATH_FPATH)) == (pp->flags & (PATH_PATH|PATH_FPATH)))
		{
			flag |= PATH_SKIP;
			break;
		}
	}
	pp->flags |= flag;
	if(((pp->flags&(PATH_PATH|PATH_SKIP))==PATH_PATH))
	{
		ptrdiff_t offset = stktell(sh.stk);
		sfputr(sh.stk,name,0);
		checkdotpaths(first,NULL,pp,offset);
		stkseek(sh.stk,offset);
	}
}

/*
 * write the next path to search on the current stack
 * if last is given, all paths that come before <last> are skipped
 * the next pathcomp is returned.
 */
Pathcomp_t *path_nextcomp(Pathcomp_t *pp, const char *name, Pathcomp_t *last)
{
	Pathcomp_t	*ppnext;
	stkseek(sh.stk,PATH_OFFSET);
	if(*name=='/')
		pp = NULL;
	else
	{
		for(;pp && pp!=last;pp=ppnext)
		{
			ppnext = pp->next;
			if(!pp->dev && !pp->ino)
				checkdup(pp);
			if(pp->flags&PATH_SKIP)
				return ppnext;
			if(!last || *pp->name!='/')
				break;
		}
		if(!pp)		/* this should not happen */
			pp = last;
	}
	if(pp && (pp->name[0]!='.' || pp->name[1]))
	{
		if(*pp->name!='/')
		{
			sfputr(sh.stk,path_pwd(),-1);
			if(*stkptr(sh.stk,stktell(sh.stk)-1)!='/')
				sfputc(sh.stk,'/');
		}
		sfwrite(sh.stk,pp->name,pp->len);
		if(pp->name[pp->len-1]!='/')
			sfputc(sh.stk,'/');
	}
	sfputr(sh.stk,name,0);
	while(pp && pp!=last && (pp=pp->next))
	{
		if(!(pp->flags&PATH_SKIP))
			return pp;
	}
	return NULL;
}

static Pathcomp_t *defpath(void)
{
	static Pathcomp_t *dp;
	if (!dp)
		dp = path_addpath(NULL, std_path(), PATH_PATH);
	return dp;
}

static void pathinit(void)
{
	const char *val;
	Pathcomp_t *pp;
	if(val=sh_scoped((PATHNOD))->nvalue)
		sh.pathlist = pp = path_addpath((Pathcomp_t*)sh.pathlist,val,PATH_PATH);
	else
	{
		pp = defpath();
		sh.pathlist = path_dup(pp);
	}
	if(val=sh_scoped((FPATHNOD))->nvalue)
		pp = path_addpath((Pathcomp_t*)sh.pathlist,val,PATH_FPATH);
}

/*
 * returns that pathlist to search
 */
Pathcomp_t *path_get(const char *name)
{
	Pathcomp_t *pp = NULL;
	if(*name && strchr(name,'/'))
		return NULL;
	if(!sh_isstate(SH_DEFPATH))
	{
		if(!sh.pathlist)
			pathinit();
		pp = (Pathcomp_t*)sh.pathlist;
	}
	if(!pp && (!(sh_scoped(PATHNOD)->nvalue)) || sh_isstate(SH_DEFPATH))
		pp = defpath();
	return pp;
}

/*
 * open file corresponding to name using path give by <pp>
 */
static int	opentype(const char *name, Pathcomp_t *pp, int fun)
{
	int fd= -1;
	struct stat statb;
	Pathcomp_t *nextpp;
	if(!pp && !sh.pathlist)
		pathinit();
	if(!fun && strchr(name,'/'))
	{
		if(sh_isoption(SH_RESTRICTED))
		{
			errormsg(SH_DICT,ERROR_exit(1),e_restricted,name);
			UNREACHABLE();
		}
	}
	nextpp = pp;
	do
	{
		pp = nextpp;
		nextpp = path_nextcomp(pp,name,NULL);
		if(pp && (pp->flags&PATH_SKIP))
			continue;
		if(fun && (!pp || !(pp->flags&PATH_FPATH)))
			continue;
		if((fd = sh_open(path_relative(stkptr(sh.stk,PATH_OFFSET)),O_RDONLY|O_cloexec,0)) >= 0)
		{
			if(fstat(fd,&statb)<0 || S_ISDIR(statb.st_mode))
			{
				errno = EISDIR;
				sh_close(fd);
				fd = -1;
			}
		}
	}
	while(fd<0 && nextpp);
	if(fd>=0 && (fd = sh_iomovefd(fd,10)) > 0 && !(sh.fdstatus[fd]&IOCLEX))
		sh_fcntl(fd,F_SETFD,FD_CLOEXEC);
	return fd;
}

/*
 * open file corresponding to name using path give by <pp>
 */
int	path_open(const char *name, Pathcomp_t *pp)
{
	return opentype(name,pp,0);
}

/*
 * given a pathname return the base name
 */
char	*path_basename(const char *name)
{
	const char *start = name;
	while (*name)
		if ((*name++ == '/') && *name)	/* don't trim trailing / */
			start = name;
	return ((char*)start);
}

char *path_fullname(const char *name)
{
	size_t len=strlen(name)+1,dirlen=0;
	char *path,*pwd;
	if(*name!='/')
	{
		pwd = path_pwd();
		dirlen = strlen(pwd)+1;
	}
	path = (char*)sh_malloc(len+dirlen);
	if(dirlen)
	{
		memcpy(path,pwd,dirlen);
		path[dirlen-1] = '/';
	}
	memcpy(&path[dirlen],name,len);
	pathcanon(path,0);
	return path;
}

/*
 * load functions from file <fno>
 */
static void funload(int fno, const char *name)
{
	char		*pname, *oldname = sh.st.filename;
	Namval_t	*np_loopdetect;
	Dt_t		*loopdetect_tree;
	struct Ufunction *rp,*rpfirst;
	int		savestates = sh_getstate(), savelineno = sh.inlineno;
	char		oldload = sh.funload;
	Sfio_t		*volatile iop = NULL;
	char		*volatile errorname = NULL;
	int		jmpval;
	struct checkpt	checkpoint;
	pname = path_fullname(stkptr(sh.stk,PATH_OFFSET));
	if(sh.fpathdict && (rp = dtmatch(sh.fpathdict,pname)))
	{
		Dt_t	*funtree = sh_subfuntree(1);
		while(1)
		{
			rpfirst = dtprev(sh.fpathdict,rp);
			if(!rpfirst || strcmp(pname,rpfirst->fname))
				break;
			rp = rpfirst;
		}
		do
		{
			Namval_t *np;
			if((np = dtsearch(funtree,rp->np)) && is_afunction(np))
			{
				Dt_t	*base;
				int	placeholder;
				if(np->nvalue)
					((struct Ufunction*)np->nvalue)->fdict = NULL;
				/*
				 * A node without a definition that is present in the
				 * current function tree itself is a placeholder made
				 * by path_search() for this autoload. It is about to
				 * be replaced by the cached function node, so free it.
				 * Any other node (the cached node itself, or a function
				 * found in a parent scope) must not be freed.
				 */
				base = dtview(funtree,NULL);
				placeholder = np != rp->np && !np->nvalue && dtsearch(funtree,np);
				dtview(funtree,base);
				nv_delete(np,funtree,placeholder ? 0 : NV_NOFREE);
			}
			dtinsert(funtree,rp->np);
			rp->fdict = funtree;
		}
		while((rp=dtnext(sh.fpathdict,rp)) && strcmp(pname,rp->fname)==0);
		sh_close(fno);
		free(pname);
		return;
	}
	loopdetect_tree = sh_subloopdetecttree(1);
	if(nv_search(pname,loopdetect_tree,0))
	{
		/* errormsg does not return; use a stack copy so pname can be freed */
		char *loopname = stkcopy(sh.stk,pname);
		sh_close(fno);
		free(pname);
		errormsg(SH_DICT,ERROR_exit(ERROR_NOEXEC),"autoload loop: %s in %s",name,loopname);
		UNREACHABLE();
	}
	np_loopdetect = nv_search(pname,loopdetect_tree,NV_ADD|NV_NOSCOPE);
	sh_onstate(SH_NOALIAS);
	sh.readscript = (char*)name;
	sh.st.filename = pname;
	sh.funload = 1;
	sh.inlineno = 1;
	error_info.line = 0;
	/* sh_eval may longjmp if the script throws an error; to restore
	 * state, we must include this function in the longjmp chain */
	sh_pushcontext(&checkpoint,1);
	jmpval = sigsetjmp(checkpoint.buff,0);
	if(!jmpval)
	{
		Namval_t *np;
		/* run the function script, telling sh_iostream to buffer it in script mode */
		if (iop = sh_iostream(fno,1))
			sh_eval((Sfio_t*)iop,SH_FUNEVAL);
		/* check if the expected function was loaded */
#if SHOPT_NAMESPACE
		if(sh.namespace)
			np = sh_fsearch(name,0);
		else
#endif /* SHOPT_NAMESPACE */
			np = nv_search(name,sh.fun_tree,0);
		if(!np || !np->nvalue)
			errorname = stkcopy(sh.stk,sh.st.filename);
	}
	/* restore state */
	sh_close(fno);
	sh.readscript = NULL;
	free(pname);
	sh.funload = oldload;
	sh.inlineno = savelineno;
	sh.st.filename = oldname;
	sh_setstate(savestates);
	nv_delete(np_loopdetect,loopdetect_tree,0);
	/* continue the longjmp chain if the shell thew an error */
	sh_popcontext(&checkpoint);
	if(jmpval)
		siglongjmp(*sh.jmplist,jmpval);
	/* check for autoload errors */
	if(!iop)
	{
		error(ERROR_SYSTEM|2, "autoload: internal error: failed to open stream");
		UNREACHABLE();
	}
	if(errorname)
	{
		errormsg(SH_DICT,ERROR_exit(ERROR_NOEXEC),e_funload,name,errorname);
		UNREACHABLE();
	}
}

/*
 * do a path search and track alias if requested
 *
 * If flag is 0, or if name not found, then try autoloading function and return 1 if successful.
 * If flag is >=1, do a regular path search. If it yields an autoloadable function, load it.
 * If flag is 2 or 3, never autoload a function but return 1 if name found on FPATH.
 * If flag is 3, no tracked alias will be set (IOW, the result won't be cached in the hash table).
 * If oldpp is not NULL, it will contain a pointer to the path component
 *    where it was found.
 *
 * path_search() returns 1/true if:
 * - the given absolute path was found executable
 * - the given name is a function or non-path-bound builtin, and a path search found nothing external
 * - the given name matched an autoloadable function on FPATH
 *
 * path_search() returns 0/false if:
 * - the given relative path was found executable; the PWD is prefixed to make it absolute
 * - a tracked alias (a.k.a. hash table entry) was found and used
 * - the given name was found on PATH as an executable command or path-bound builtin (irrespective of
 *   whether it exists as a function or normal builtin); its full path is written on the stack, except
 *   if the matching $PATH entry is '.' or empty, the simple name is written without prefixing the PWD
 * - nothing executable was found
 */
int	path_search(const char *name,Pathcomp_t **oldpp, int flag)
{
	int fno;
	Pathcomp_t *pp = NULL;
	if(name && strchr(name,'/'))
	{
		char *pwd;
		stkseek(sh.stk,PATH_OFFSET);
		sfputr(sh.stk,name,0);
		if(canexecute(stkptr(sh.stk,PATH_OFFSET),0)<0)
		{
			*stkptr(sh.stk,PATH_OFFSET) = 0;
			return 0;
		}
		if(*name=='/')
			return 1;
		stkseek(sh.stk,PATH_OFFSET);
		pwd = path_pwd();
		if(pwd[1])		/* if pwd=="/", avoid starting with "//" */
			sfputr(sh.stk,pwd,-1);
		sfputc(sh.stk,'/');
		sfputr(sh.stk,name,0);
		return 0;
	}
	if(!sh_isstate(SH_DEFPATH) && !sh.pathlist)
		pathinit();
	if(flag)
	{
		Namval_t *np;
		/*
		 * See if we can use a tracked alias.
		 */
		if((flag==1 || !(flag & 1)) && (np = path_gettrackedalias(name)))
		{
			pp = np->nvalue;
			stkseek(sh.stk,PATH_OFFSET);
			path_nextcomp(pp,name,pp);
			/*
			 * For a regular PATH search (flag==1), the cached path may have become invalid.
			 * In that case, fall back to the full PATH search below and update the tracked alias.
			 * For other flags, the search is only used to obtain information (whence, 'command -v')
			 * and the tracked alias is used unconditionally; this is historic ksh behaviour.
			 */
			if(!(flag & 1) || canexecute(stkptr(sh.stk,PATH_OFFSET),0)>=0)
			{
				if(oldpp)
					*oldpp = pp;
				sfputc(sh.stk,0);
				return 0;
			}
			stkseek(sh.stk,PATH_OFFSET);
		}
		pp = path_absolute(name,oldpp?*oldpp:NULL,flag);
		if(oldpp)
			*oldpp = pp;
		if(!pp && (np=nv_search(name,sh.fun_tree,0)) && np->nvalue)
			return 1;
		if(!pp)
			*stkptr(sh.stk,PATH_OFFSET) = 0;
	}
	if(flag==0 || !pp || (pp->flags&PATH_FPATH))
	{
		if(!pp && !sh_isstate(SH_DEFPATH))
			pp = sh.pathlist;
		if(pp && strlen(name)<256 && strmatch(name,e_alphanum) && (fno=opentype(name,pp,1))>=0)
		{
			if(flag >= 2)
			{
				sh_close(fno);
				return 1;
			}
			funload(fno,name);
			return 1;
		}
		*stkptr(sh.stk,PATH_OFFSET) = 0;
		return 0;
	}
	else if(pp && *name!='/' && flag<3)
		path_settrackedalias(name,pp);
	return 0;
}

/*
 * do a path search and find the full pathname of file name
 *
 * If flag >= 2, do not autoload functions (cf. path_search()).
 */
Pathcomp_t *path_absolute(const char *name, Pathcomp_t *pp, int flag)
{
	int		f,isfun;
	int		noexec=0;
	Pathcomp_t	*oldpp;
	Namval_t	*np;
	char		*cp;
#if SHOPT_DYNAMIC
	char		*bp;
#endif
	sh.path_err = ENOENT;
	if(!pp && !(pp=path_get(Empty)))
		return NULL;
	sh.path_err = 0;
	while(1)
	{
		sh_sigcheck();
		sh.bltin_dir = NULL;
		/* In this loop, oldpp is the current pointer.
		   pp is the next pointer. */
		while(oldpp=pp)
		{
			pp = path_nextcomp(pp,name,NULL);
			if(!(oldpp->flags&PATH_SKIP))
				break;
		}
		if(!oldpp)
		{
			sh.path_err = ENOENT;
			return NULL;
		}
		isfun = (oldpp->flags&PATH_FPATH) && !sh_isstate(SH_EXEC) && !sh_isstate(SH_XARG);
		if(!isfun && !sh_isstate(SH_EXEC) && !sh_isstate(SH_XARG))
		{
#if SHOPT_DYNAMIC
			Shbltin_f addr;
			ptrdiff_t n;
#endif
			/* Handle default path-bound builtins */
			if(*stkptr(sh.stk,PATH_OFFSET)=='/' && nv_search(stkptr(sh.stk,PATH_OFFSET),sh.bltin_tree,0))
				return oldpp;
#if SHOPT_DYNAMIC
			/* Load builtins from dynamic libraries */
			n = stktell(sh.stk);
			sfputr(sh.stk,"b_",-1);
			sfputr(sh.stk,name,0);
			if((addr = sh_getlib(stkptr(sh.stk,n), oldpp)) &&
			   (np = sh_addbuiltin(stkptr(sh.stk,PATH_OFFSET),addr,NULL)) &&
			   nv_isattr(np,NV_BLTINOPT))
			{
				sh.bltin_dir = NULL;
				return oldpp;
			}
			stkseek(sh.stk,n);
			while(bp = oldpp->blib)
			{
				char *fp;
				void *dll;
				ptrdiff_t m;
				if(fp = strchr(bp, ':'))
				{
					*fp++ = 0;
					oldpp->blib = fp;
					fp = NULL;
				}
				else
				{
					fp = oldpp->bbuf;
					oldpp->blib = oldpp->bbuf = NULL;
				}
				n = stktell(sh.stk);
				sfputr(sh.stk,"b_",-1);
				sfputr(sh.stk,name,0);
				m = stktell(sh.stk);
				sh.bltin_dir = oldpp->name;
				if(*bp!='/')
					sfputr(sh.stk,oldpp->name,'/');
				sfputr(sh.stk,bp,0);
				if(cp = strrchr(stkptr(sh.stk,m),'/'))
					cp++;
				else
					cp = stkptr(sh.stk,m);
				if(!strcmp(cp,LIBCMD) &&
				   (addr=(Shbltin_f)dlllook(NULL,stkptr(sh.stk,n))) &&
				   (np = sh_addbuiltin(stkptr(sh.stk,PATH_OFFSET),addr,NULL)) &&
				   nv_isattr(np,NV_BLTINOPT))
				{
				found:
					if(fp)
						free(fp);
					sh.bltin_dir = NULL;
					return oldpp;
				}
				if (dll = dllplugin(SH_ID, stkptr(sh.stk,m), NULL, SH_PLUGIN_VERSION, NULL, RTLD_LAZY, NULL, 0))
					sh_addlib(dll,stkptr(sh.stk,m),oldpp);
				if(dll &&
				   (addr=(Shbltin_f)dlllook(dll,stkptr(sh.stk,n))) &&
				   (!(np = sh_addbuiltin(stkptr(sh.stk,PATH_OFFSET),NULL,NULL)) || funptr(np)!=addr) &&
				   (np = sh_addbuiltin(stkptr(sh.stk,PATH_OFFSET),addr,NULL)))
				{
					np->nvmeta = dll;
					goto found;
				}
				if(*stkptr(sh.stk,PATH_OFFSET)=='/' && nv_search(stkptr(sh.stk,PATH_OFFSET),sh.bltin_tree,0))
					goto found;
				if(fp)
					free(fp);
				stkseek(sh.stk,n);
			}
#endif /* SHOPT_DYNAMIC */
		}
		sh.bltin_dir = NULL;
		sh_stats(STAT_PATHS);
		f = canexecute(stkptr(sh.stk,PATH_OFFSET),isfun);
		if(isfun && f>=0 && (cp = (char*)strrchr(name,'.')))
		{
			*cp = 0;
			if(nv_open(name,sh_subfuntree(1),NV_NOARRAY|NV_IDENT|NV_NOSCOPE))
			{
				sh_close(f);
				f = -1;
			}
			*cp = '.';
		}
		if(isfun && f>=0)
		{
			if(flag < 2)
			{
				nv_onattr(nv_open(name,sh_subfuntree(1),NV_NOARRAY|NV_IDENT|NV_NOSCOPE),NV_LTOU|NV_FUNCTION);
				funload(f,name);
			}
			sh_close(f);
			return NULL;
		}
		else if(f>=0 && (oldpp->flags & PATH_STD_DIR))
		{
			ptrdiff_t n = stktell(sh.stk);
			sfputr(sh.stk,"/bin/",-1);
			sfputr(sh.stk,name,0);
			np = nv_search(stkptr(sh.stk,n),sh.bltin_tree,0);
			stkseek(sh.stk,n);
			if(np)
			{
				nvflag_t save_nvflag = np->nvflag;
				np = sh_addbuiltin(stkptr(sh.stk,PATH_OFFSET),funptr(np),nv_context(np));
				np->nvflag = save_nvflag;
			}
		}
		if(f<0 && errno!=ENOENT)
			noexec = errno;
		if(!pp || f>=0)
			break;
	}
	if(f<0)
	{
		sh.path_err = (noexec?noexec:ENOENT);
		return NULL;
	}
	sfputc(sh.stk,0);
	return oldpp;
}

/*
 * returns 0 if path can execute
 * sets exec_err if file is found but can't be executable
 */
#undef S_IXALL
#ifdef S_IXUSR
#   define S_IXALL	(S_IXUSR|S_IXGRP|S_IXOTH)
#else
#   ifdef S_IEXEC
#	define S_IXALL	(S_IEXEC|(S_IEXEC>>3)|(S_IEXEC>>6))
#   else
#	define S_IXALL	0111
#   endif /*S_EXEC */
#endif /* S_IXUSR */

static int canexecute(char *path, int isfun)
{
	struct stat statb;
	int fd=0;
	path = path_relative(path);
	if(isfun)
	{
		if((fd=sh_open(path,O_RDONLY|O_cloexec,0))<0 || fstat(fd,&statb)<0)
			goto err;
	}
	else if(stat(path,&statb) < 0)
	{
#if _WINIX
		/* check for .exe or .bat suffix */
		char *cp;
		if(errno==ENOENT && (!(cp=strrchr(path,'.')) || strlen(cp)>4 || strchr(cp,'/')))
		{
			ptrdiff_t offset = stktell(sh.stk)-1;
			stkseek(sh.stk,offset);
			sfputr(sh.stk,".bat",0);
			path = stkptr(sh.stk,PATH_OFFSET);
			if(stat(path,&statb) < 0)
			{
				if(errno!=ENOENT)
					goto err;
				memcpy(stkptr(sh.stk,offset),".sh",4);
				if(stat(path,&statb) < 0)
					goto err;
			}
		}
		else
#endif /* _WINIX */
		goto err;
	}
	errno = EPERM;
	if(S_ISDIR(statb.st_mode))
		errno = EISDIR;
	else if((statb.st_mode&S_IXALL)==S_IXALL || sh_access(path,X_OK)>=0)
		return fd;
err:
	if(isfun && fd>=0)
		sh_close(fd);
	return -1;
}

/*
 * Return path relative to present working directory
 */
char *path_relative(const char* file)
{
	const char *pwd;
	const char *fp = file;
	/* can't relpath when sh.pwd not set */
	if(!(pwd=sh.pwd))
		return (char*)fp;
	while(*pwd==*fp)
	{
		if(*pwd++==0)
			return (char*)e_dot;
		fp++;
	}
	if(*pwd==0 && *fp == '/')
	{
		while(*++fp=='/');
		if(*fp)
			return (char*)fp;
		return (char*)e_dot;
	}
	return (char*)file;
}

noreturn void path_exec(const char *arg0,char *argv[],struct argnod *local)
{
	char **envp;
	const char *opath;
	Pathcomp_t *libpath, *pp=NULL;
	Namval_t *np;
	int slash=0, not_executable=0;
	pid_t spawnpid;
	nv_setlist(local,NV_EXPORT|NV_IDENT|NV_ASSIGN,NULL);
	envp = sh_envgen();
	if(strchr(arg0,'/'))
	{
		slash=1;
		/* name containing / not allowed for restricted shell */
		if(sh_isoption(SH_RESTRICTED))
		{
			errormsg(SH_DICT,ERROR_exit(1),e_restricted,arg0);
			UNREACHABLE();
		}
	}
	sh.path_err= ENOENT;
	sfsync(NULL);
	sh_timerdel(NULL);
	if(!slash)
	{
		/* if a tracked alias is available, try that path first */
		if((np = path_gettrackedalias(arg0)) && np->nvalue)
		{
			libpath = np->nvalue;
			path_nextcomp(libpath,arg0,libpath);
			opath = (char*)stkfreeze(sh.stk,1) + PATH_OFFSET;
			if(sh.subshell)
				sh_subtmpfile();
			spawnpid = path_spawn(opath,argv,envp,libpath,0);
			if(spawnpid == -1)
			{
				if(sh.path_err == E2BIG)
					goto handle_error; /* args list too long: no use trying other paths */
				if(sh.path_err != ENOENT)
					not_executable = sh.path_err;
			}
		}
		pp = path_get(arg0);
	}
	/* find first path that has a library component */
	while(pp && (pp->flags&PATH_SKIP))
		pp = pp->next;
	if(pp || slash) do
	{
		sh_sigcheck();
		if(libpath=pp)
		{
			pp = path_nextcomp(pp,arg0,NULL);
			opath = (char*)stkfreeze(sh.stk,1) + PATH_OFFSET;
		}
		else
			opath = arg0;
		if(sh.subshell)
			sh_subtmpfile();
		spawnpid = path_spawn(opath,argv,envp,libpath,0);
		if(spawnpid == -1)
		{
			if(sh.path_err == E2BIG)
				break;
			if(sh.path_err != ENOENT)
			{
				/*
				 * A command was found but it couldn't be executed.
				 * POSIX specifies that the shell should continue to search for the
				 * command in PATH and return 126 only when it can't find an executable
				 * file in other elements of PATH.
				 */
				not_executable = sh.path_err;
			}
		}
		while(pp && (pp->flags&PATH_FPATH))
			pp = path_nextcomp(pp,arg0,NULL);
	}
	while(pp);
handle_error:
	if(sh_isstate(SH_EXEC) && sh_isstate(SH_INTERACTIVE))
	{
		/*
		 * An error just occurred and the shell cannot exit because it's
		 * interactive. Reincrement SHLVL and turn off the SH_EXEC state.
		 */
		sh.shlvl++;
		sh_offstate(SH_EXEC);
	}
	else
	{
		/* Force an exit */
		((struct checkpt*)sh.jmplist)->mode = SH_JMPEXIT;
	}
	errno = not_executable ? not_executable : sh.path_err;
	switch(errno)
	{
	    /* the first two cases return exit status 127 (the command wasn't in the PATH) */
	    case ENOENT:
		errormsg(SH_DICT,ERROR_exit(ERROR_NOENT),e_found,arg0);
		UNREACHABLE();
	    case ENAMETOOLONG:
		errormsg(SH_DICT,ERROR_exit(ERROR_NOENT),e_toolong,arg0);
		UNREACHABLE();
	    /* other cases return exit status 126 (the command was found, but wasn't executable) */
	    default:
		errormsg(SH_DICT,ERROR_system(ERROR_NOEXEC),e_exec,arg0);
		UNREACHABLE();
	}
}

pid_t path_spawn(const char *opath,char **argv, char **envp, Pathcomp_t *libpath, int spawn)
{
	char		*path;
	char		**xp = NULL, *xval, *libenv = (libpath?libpath->lib:NULL);
	Namval_t*	np;
	char		*s, *v;
	int		r;
	ptrdiff_t	n;
	ssize_t		pidsize=0;
	pid_t		pid= -1;
	if(!sh_isstate(SH_EXEC) && nv_search(opath,sh.bltin_tree,0))
	{
		/* Found a path-bound built-in. Since this was not caught earlier in sh_exec(), it must
		   have been found on a temporarily assigned PATH, as with 'PATH=/opt/ast/bin:$PATH cat'.
		   Now that that local PATH assignment is in effect, we can just sh_run() the built-in. */
		int argc = 0;
		while(argv[argc])
			argc++;
		sh_run(argc,argv);
		if(!spawn)
			sh_done(0);
		errno = 0;
		return -2;  /* treat like failure to spawn in sh_ntfork() except for the error message */
	}
	/* if <#pattern positioned a non-seekable input, pass the remaining input on to the command */
	sh_pat_handoff();
	/* leave room for inserting _= pathname in environment */
	envp--;
	/* save original pathname */
	stkseek(sh.stk,PATH_OFFSET);
	pidsize = sfprintf(sh.stk, "*%jd*", (Sflong_t)(spawn ? sh.current_pid : sh.current_ppid));
	sfputr(sh.stk,opath,-1);
	opath = (char*)stkfreeze(sh.stk,1) + PATH_OFFSET + pidsize;
	np = path_gettrackedalias(argv[0]);
	while(libpath && !libpath->lib)
		libpath=libpath->next;
	if(libpath && (!np || nv_size(np)>0))
	{
		/* check for symlink and use symlink name */
		char buff[PATH_MAX+1];
		char save[PATH_MAX+1];
		ptrdiff_t rlen;
		size_t slen;
		stkseek(sh.stk,PATH_OFFSET);
		sfputr(sh.stk,opath,0);
		path = stkptr(sh.stk,PATH_OFFSET);
		while((rlen=readlink(path,buff,PATH_MAX))>0)
		{
			buff[rlen] = 0;
			rlen = PATH_OFFSET;
			slen = 0;
			if((v=strrchr(path,'/')) && *buff!='/')
			{
				if(buff[0]=='.' && buff[1]=='.' && (slen = strlen(path) + 1) <= PATH_MAX)
					memcpy(save, path, slen);
				else
					slen = 0;
				rlen += (v+1-path);
			}
			stkseek(sh.stk,rlen);
			sfputr(sh.stk,buff,0);
			path = stkptr(sh.stk,PATH_OFFSET);
			if(v && buff[0]=='.' && buff[1]=='.')
			{
				pathcanon(path, 0);
				if(slen && access(path,X_OK))
				{
					memcpy(path, save, slen);
					break;
				}
			}
			if(libenv = dotpaths_lib(libpath,path))
				break;
		}
		stkseek(sh.stk,0);
	}
	/* end of: ^^^ save original pathname */
	if(libenv && (v = strchr(libenv,'=')))
	{
		n = (v - libenv);
		*v = 0;
		np = nv_open(libenv,sh.var_tree,0);
		*v = '=';
		s = nv_getval(np);
		sfputr(sh.stk,libenv,-1);
		if(s)
		{
			sfputc(sh.stk,':');
			sfputr(sh.stk,s,-1);
		}
		v = stkfreeze(sh.stk,1);
		r = 1;
		xp = envp + 1;
		while (s = *xp++)
		{
			if (strneq(s, v, (size_t)n) && s[n] == '=')
			{
				xval = *--xp;
				*xp = v;
				r = 0;
				break;
			}
		}
		if (r)
		{
			*envp-- = v;
			xp = NULL;
		}
	}
	if(!opath)
		opath = stkptr(sh.stk,PATH_OFFSET);
	envp[0] =  (char*)opath-(PATH_OFFSET+pidsize);
	envp[0][0] =  '_';
	envp[0][1] =  '=';
	sfsync(sfstderr);
	sh_sigcheck();
	path = path_relative(opath);
#ifdef SHELLMAGIC
	if(*path!='/' && path!=opath)
	{
		/*
		 * The following code is because execv(foo,) and execv(./foo,)
		 * may not yield the same results
		 */
		char *sp = (char*)sh_malloc(strlen(path)+3);
		sp[0] = '.';
		sp[1] = '/';
		strcpy(sp+2,path);
		path = sp;
	}
#endif /* SHELLMAGIC */
#if __CYGWIN__
	/*
	 * On Cygwin, execve(2) happily executes shell scripts without a #! path with bash (which violates POSIX).
	 * However, ksh relies on execve(2) executing binaries or #! only, as it uses an ENOEXEC failure to decide
	 * whether to fork and execute a #!-less shell script with a reinitialized copy of itself via exscript() below.
	 * So, simulate that failure if the file is not a Windows executable or a script with a #! path.
	 */
	if((n = sh_open(opath,O_RDONLY,0)) >= 0)
	{
		uint16_t mz;
		r = !(read(n,&mz,2)==2 && (mz==0x5A4D || mz==0x2123));  /* "MZ" or "#!" */
		sh_close(n);
	}
	else
		r = 0;
	if(r)
	{
		pid = -1;
		errno = ENOEXEC;
	}
	else
#endif
	if(spawn)
		pid = _spawnveg(opath, &argv[0], envp, spawn>>1);
	else
		pid = path_execve(opath, &argv[0], envp);
	if(xp)
		*xp = xval;
#ifdef SHELLMAGIC
	if(*path=='.' && path!=opath)
	{
		free(path);
		path = path_relative(opath);
	}
#endif /* SHELLMAGIC */
	if(pid>0)
		return pid;
	errno = exec_errno(opath, errno);
	switch(sh.path_err = errno)
	{
	    case EISDIR:
		return -1;
	    case ENOEXEC:
#if _execve_dir_enoexec
		/* on Android, execve(3) sets errno to ENOEXEC instead of EACCES when trying to execute a directory */
		{
			struct stat statb;
			if(stat(path,&statb)>=0 && S_ISDIR(statb.st_mode))
			{
				errno = sh.path_err = EISDIR;
				return -1;
			}
		}
#endif /* _execve_dir_enoexec */
		/*
		 * A script without #! -- it starts here. Summary of events:
		 * fork; exscript; longjmp back to sh_main; sh_reinit; exfile
		 */
		if(spawn)
		{
			sigset_t oldmask;
			sh_forkblock(&oldmask);
			do
			{
				if((pid=fork())>0)
				{
					sh_forkunblock(&oldmask);
					return pid;
				}
			}
			while(_sh_fork(pid,0,NULL) < 0);
			((struct checkpt*)sh.jmplist)->mode = SH_JMPEXIT;
		}
		exscript(path,argv);
		UNREACHABLE();
	    case EACCES:
	    {
		struct stat statb;
		if(stat(path,&statb)>=0)
		{
			if(S_ISDIR(statb.st_mode))
				errno = EISDIR;
#ifdef S_ISSOCK
			if(S_ISSOCK(statb.st_mode))
			{
				exscript(path,argv);
				UNREACHABLE();
			}
#endif
		}
	    }
	    /* FALLTHROUGH */
	    case ENAMETOOLONG:
	    /* FALLTHROUGH */
	    case EPERM:
		sh.path_err = errno;
		return -1;
	    case E2BIG:
		if(sh_isstate(SH_XARG))
		{
			/*
			 * command -x: built-in xargs. If the argument list doesn't fit and there is more
			 * than one argument, then retry to allow for extra space consumed per argument.
			 */
			while((pid = command_xargs(opath,&argv[0],envp,spawn)) == -1
			&& arg_extra < 8*sizeof(char*) && errno==E2BIG && argv[1])
				arg_extra += sizeof(char*);
			if(pid > 0)
				return pid;
			/* error: reset */
			arg_extra = _arg_extrabytes;
		}
		/* FALLTHROUGH */
	    default:
		sh.path_err = errno;
		return -1;
	}
	UNREACHABLE();
}

/*
 * File is executable but not machine code.
 * Assume file is a shell script and execute it.
 */
static noreturn void exscript(char *path,char *argv[])
{
	Sfio_t *sp;
	path = path_relative(path);
	sh_subdiscard();	/* inherited virtual subshell state will never be restored */
	sh.comdiv = NULL;
	sh.bckpid = 0;
	sh.st.ioset=0;
	/* clean up any cooperating processes */
	if(sh.cpipe[0] > -1)
		sh_pclose(sh.cpipe);
	if(sh.cpid && sh.outpipe && *sh.outpipe > -1)
	{
		sh_close(*sh.outpipe);
		*sh.outpipe = -1;
	}
	sh.cpid = 0;
	if(sp=fcfile())
		while(sfstack(sp,SFIO_POPSTACK));
	job_clear();
	if(sh.infd>0 && (sh.fdstatus[sh.infd]&IOCLEX))
		sh_close(sh.infd);
	sh_setstate(sh_state(SH_FORKED));
	sfsync(sfstderr);
	if((sh.infd = sh_open(path,O_RDONLY,0)) < 0)
	{
		errormsg(SH_DICT,ERROR_system(ERROR_NOEXEC),e_exec,path);
		UNREACHABLE();
	}
	sh.infd = sh_iomovefd(sh.infd,10);
	sh.arglist = sh_argcreate(argv);
	if(sh.lastarg && !nv_isattr(L_ARGNOD,NV_NOFREE))
		free(sh.lastarg);
	nv_offattr(L_ARGNOD,NV_NOFREE);
	sh.lastarg = sh_strdup(path);
	/* save name of calling command */
	sh.readscript = error_info.id;
	/* close history file if name has changed */
	if(sh.hist_ptr && (path=nv_getval(HISTFILE)) && strcmp(path,sh.hist_ptr->histname))
	{
		hist_close(sh.hist_ptr);
		HISTCUR->nvalue = NULL;
	}
	sh_offstate(SH_FORKED);
	if(sh.sigflag[SIGCHLD]==SH_SIGOFF)
		sh.sigflag[SIGCHLD] = SH_SIGFAULT;
	/*
	 * Export -x vars to new environment now, before longjmp & removing any local scope.
	 * Since sh_envgen() puts it all on the stack, create a stack to preserve 'environ'.
	 */
	{
		static Stk_t	*envstk;
		Stk_t		*savstk = sh.stk;
		/* if one script executes another, sh_envgen may need to read from the old envstk, so both need to exist */
		sh.stk = stkopen(STK_SMALL);
		environ = sh_envgen();
		if (envstk)
			stkclose(envstk);
		stkfreeze(envstk = sh.stk, 0);
		sh.stk = savstk;
	}
	/*
	 * Longjmp with SH_JMPSCRIPT triggers a chain of longjmps to restore state as appropriate,
	 * ending up back in sh_main() which then calls sh_reinit() and executes the script.
	 */
	siglongjmp(*sh.jmplist,SH_JMPSCRIPT);
	UNREACHABLE();  /* silence warning on Haiku */
}

/*
 * add a path component to the path search list and eliminate duplicates
 * and non-existing absolute paths.
 */
static Pathcomp_t *path_addcomp(Pathcomp_t *first, Pathcomp_t *old,const char *name, uint16_t flag)
{
	Pathcomp_t *pp, *oldpp;
	ptrdiff_t offset=stktell(sh.stk);
	size_t len;
	if(!(flag&PATH_BFPATH))
	{
		const char *cp = name;
		while(*cp && *cp!=':')
			sfputc(sh.stk,*cp++);
		len = (size_t)(stktell(sh.stk)-offset);
		sfputc(sh.stk,0);
		stkseek(sh.stk,offset);
		name = (const char*)stkptr(sh.stk,offset);
	}
	else
		len = strlen(name);
	for(pp=first; pp; pp=pp->next)
	{
		if(len == pp->len && strncmp(name,pp->name,len)==0)
		{
			pp->flags |= flag;
			return first;
		}
	}
	for(pp=first, oldpp=NULL; pp; oldpp=pp, pp=pp->next);
	pp = sh_newof(NULL,Pathcomp_t,1,len+1);
	pp->refcount = 1;
	memcpy((char*)(pp+1),name,len+1);
	pp->name = (char*)(pp+1);
	pp->len = len;
	if(oldpp)
		oldpp->next = pp;
	else
		first = pp;
	pp->flags = flag;
	if(!sh_isstate(SH_EXEC) && strcmp(name,SH_CMDLIB_DIR)==0)
	{
		pp->dev = 1;
		pp->blib = pp->bbuf = sh_malloc(sizeof(LIBCMD));
		strcpy(pp->blib,LIBCMD);
		return first;
	}
	if((old||sh.pathinit) &&  ((flag&(PATH_PATH|PATH_SKIP))==PATH_PATH))
		checkdotpaths(first,old,pp,offset);
	return first;
}

/*
 * This function checks for the .paths file in directory in <pp>
 * it assumes that the directory is on the stack at <offset>
 */
static int checkdotpaths(Pathcomp_t *first, Pathcomp_t* old,Pathcomp_t *pp, ptrdiff_t offset)
{
	struct stat statb;
	int fd;
	ssize_t n;
	ptrdiff_t m;
	size_t k, l;
	char *sp,*cp,*ep;
	stkseek(sh.stk,offset+(ptrdiff_t)pp->len);
	if(pp->len==1 && *stkptr(sh.stk,offset)=='/')
		stkseek(sh.stk,offset);
	sfputr(sh.stk,"/.paths",0);
	if((fd=open(stkptr(sh.stk,offset),O_RDONLY))>=0)
	{
		fstat(fd,&statb);
		if(!S_ISREG(statb.st_mode))
		{
			/* .paths cannot be a directory */
			ast_close(fd);
			return 0;
		}
		l = (size_t)statb.st_size;
		stkseek(sh.stk,offset+(ptrdiff_t)pp->len+(ptrdiff_t)l+2);
		sp = stkptr(sh.stk,offset+(ssize_t)pp->len);
		*sp++ = '/';
		n=read(fd,cp=sp,l);
		sp[n] = 0;
		ast_close(fd);
		for(ep=NULL; n--; cp++)
		{
			if(*cp=='=')
			{
				ep = cp+1;
				continue;
			}
			else if(*cp!='\r' &&  *cp!='\n')
				continue;
			if(*sp=='#' || sp==cp)
			{
				sp = cp+1;
				continue;
			}
			*cp = 0;
			m = ep ? (ep-sp) : 0;
			if(m==0 || m==6 && strncmp(sp,"FPATH=",(size_t)m)==0)
			{
				if(first)
				{
					char *ptr = stkptr(sh.stk,offset+(ssize_t)pp->len+1);
					if(ep)
						memmove(ptr,ep,strlen(ep)+1);
					path_addcomp(first,old,stkptr(sh.stk,offset),PATH_FPATH|PATH_BFPATH);
				}
			}
			else if(m==11 && strncmp(sp,"PLUGIN_LIB=",(size_t)m)==0)
			{
				if(pp->bbuf)
					free(pp->bbuf);
				pp->blib = pp->bbuf = sh_strdup(ep);
			}
			else if(m)
			{
				pp->lib = (char*)sh_malloc((size_t)(cp-sp)+pp->len+2);
				memcpy(pp->lib,sp,(size_t)m);
				memcpy(&pp->lib[m],stkptr(sh.stk,offset),pp->len);
				pp->lib[k=(size_t)m+pp->len] = '/';
				strcpy(&pp->lib[k+1],ep);
				pathcanon(&pp->lib[m],0);
				if(!first)
				{
					stkseek(sh.stk,0);
					sfputr(sh.stk,pp->lib,-1);
					free(pp->lib);
					return 1;
				}
			}
			sp = cp+1;
			ep = NULL;
		}
	}
	return 0;
}


Pathcomp_t *path_addpath(Pathcomp_t *first, const char *path,uint16_t type)
{
	const char *cp;
	Pathcomp_t *old = NULL;
	ptrdiff_t offset = stktell(sh.stk);
	char *savptr = NULL;
	if(!path && type!=PATH_PATH)
		return first;
	if(type!=PATH_FPATH)
	{
		old = first;
		first = NULL;
	}
	if(offset)
		savptr = stkfreeze(sh.stk,0);
	if(path) while(*(cp=path))
	{
		if(*cp==':')
		{
			if(type!=PATH_FPATH)
				first = path_addcomp(first,old,e_dot,type);
			while(*++path == ':');
		}
		else
		{
			int c;
			while(*path && *path!=':')
				path++;
			c = *path++;
			first = path_addcomp(first,old,cp,type);
			if(c==0)
				break;
			if(*path==0)
				path--;
		}
	}
	if(old)
	{
		if(!first && !path)
			first = path_dup(defpath());
		if(cp=(sh_scoped(FPATHNOD))->nvalue)
			first = path_addpath((Pathcomp_t*)first,cp,PATH_FPATH);
		path_delete(old);
	}
	if(offset)
	{
		if(!savptr)
			abort();
		stkset(sh.stk,savptr,offset);
	}
	else
		stkseek(sh.stk,0);
	return first;
}

/*
 * duplicate the path give by <first> by incremented reference counts
 */
Pathcomp_t *path_dup(Pathcomp_t *first)
{
	Pathcomp_t *pp=first;
	while(pp)
	{
		pp->refcount++;
		pp = pp->next;
	}
	return first;
}

/*
 * called whenever the directory is changed
 */
void path_newdir(Pathcomp_t *first)
{
	Pathcomp_t *pp=first, *next, *pq;
	struct stat statb;
	for(pp=first; pp; pp=pp->next)
	{
		pp->flags &= ~PATH_SKIP;
		if(*pp->name=='/')
			continue;
		/* delete .paths component */
		if((next=pp->next) && (next->flags&PATH_BFPATH))
		{
			pp->next = next->next;
			if(--next->refcount<=0)
				free(next);
		}
		if(stat(pp->name,&statb)<0 || !S_ISDIR(statb.st_mode))
		{
			pp->dev = 0;
			pp->ino = 0;
			continue;
		}
		pp->dev = statb.st_dev;
		pp->ino = statb.st_ino;
		pp->mtime = statb.st_mtime;
		for(pq=first;pq!=pp;pq=pq->next)
		{
			if(pp->ino==pq->ino && pp->dev==pq->dev
			&& (pq->flags & pp->flags & (PATH_PATH|PATH_FPATH)) == (pp->flags & (PATH_PATH|PATH_FPATH)))
				pp->flags |= PATH_SKIP;
		}
		for(pq=pp;pq=pq->next;)
		{
			if(pp->ino==pq->ino && pp->dev==pq->dev
			&& (pp->flags & pq->flags & (PATH_PATH|PATH_FPATH)) == (pq->flags & (PATH_PATH|PATH_FPATH)))
				pq->flags |= PATH_SKIP;
		}
		if((pp->flags&(PATH_PATH|PATH_SKIP))==PATH_PATH)
		{
			/* try to insert .paths component */
			ptrdiff_t offset = stktell(sh.stk);
			sfputr(sh.stk,pp->name,0);
			stkseek(sh.stk,offset);
			next = pp->next;
			pp->next = NULL;
			checkdotpaths(first,NULL,pp,offset);
			if(pp->next)
				pp = pp->next;
			pp->next = next;
		}
	}
}

Pathcomp_t *path_dirfind(Pathcomp_t *first,const char *name,int c)
{
	Pathcomp_t *pp=first;
	while(pp)
	{
		if(strncmp(name,pp->name,pp->len)==0 && name[pp->len]==c)
			return pp;
		pp = pp->next;
	}
	return NULL;
}

/*
 * get discipline for tracked alias
 */
static char *talias_get(Namval_t *np, Namfun_t *nvp)
{
	Pathcomp_t *pp = np->nvalue;
	char *ptr;
	NOT_USED(nvp);
	if(!pp)
		return NULL;
	sh.last_table = NULL;
	path_nextcomp(pp,nv_name(np),pp);
	ptr = stkfreeze(sh.stk,0);
	return ptr+PATH_OFFSET;
}

static void talias_put(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	if(!val && np->nvalue)
	{
		Pathcomp_t *pp = np->nvalue;
		if(--pp->refcount<=0)
		{
			if(pp->lib)
				free(pp->lib);
			if(pp->bbuf)
				free(pp->bbuf);
			free(pp);
		}
	}
	nv_putv(np,val,flags,fp);
}

static const Namdisc_t talias_disc   = { .putval = talias_put, .getval = talias_get };
static Namfun_t  talias_init = { .disc = &talias_disc, .namflags = NAMFUN_NOFREE };

/*
 * find or create tracked alias node named <name> and set it to value <pp>
 */
void path_settrackedalias(const char *name, Pathcomp_t *pp)
{
	Namval_t *np;
	if(sh_isstate(SH_DEFPATH) || sh_isstate(SH_XARG))
		return;
	if(!(np = nv_search(name,sh_subtracktree(1),NV_ADD|NV_NOSCOPE)))
		return;
	if(pp)
	{
		struct stat statb;
		char *sp;
		Pathcomp_t *old;
		nv_offattr(np,NV_NOPRINT);
		nv_stack(np,&talias_init);
		old = np->nvalue;
		if (old && (--old->refcount <= 0))
			free(old);
		np->nvalue = pp;
		pp->refcount++;
		nv_setattr(np,NV_TAGGED|NV_NOFREE);
		path_nextcomp(pp,name,pp);
		sp = stkptr(sh.stk,PATH_OFFSET);
		if(sp && lstat(sp,&statb)>=0 && S_ISLNK(statb.st_mode))
			nv_setsize(np,(size_t)statb.st_size+1);
		else
			nv_setsize(np,0);
	}
	else
		nv_unset(np,0);
}

/*
 * return a valid tracked alias if one exists and should currently be used
 */
Namval_t *path_gettrackedalias(const char *name)
{
	Namval_t *np;
	if(!sh_isstate(SH_DEFPATH)
	&& !sh_isstate(SH_XARG)
	&& (np=nv_search(name,sh.track_tree,0))
	&& !nv_isattr(np,NV_NOALIAS)
	&& np->nvalue)
		return np;
	return NULL;
}

/*
 * Return 1 if any FPATH directories are to be searched,
 * i.e., if a given name could be an autoloadable function.
 */
int path_hasfpath(void)
{
	Pathcomp_t *pp;
	if(sh_scoped(FPATHNOD)->nvalue)
		return 1;
	/* also check for pathname components from a .paths file found in a PATH directory */
	for(pp=(Pathcomp_t*)sh.pathlist; pp; pp=pp->next)
		if(pp->flags&PATH_FPATH)
			return 1;
	return 0;
}
