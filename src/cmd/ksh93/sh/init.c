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
*                 Harald van Dijk <harald@gigawatt.nl>                 *
*               K. Eugene Carlson <kvngncrlsn@gmail.com>               *
*                                                                      *
***********************************************************************/
/*
 *
 * Shell initialization
 *
 *   David Korn
 *   AT&T Labs
 *
 */

#include	"FEATURE/options"
#include	"defs.h"
#include	<pwd.h>
#include	<tmx.h>
#include	<tv.h>
#include	<regex.h>
#include	<math.h>
#include	<vmalloc.h>
#include	"variables.h"
#include	"path.h"
#include	"fault.h"
#include	"name.h"
#include	"edit.h"
#include	"jobs.h"
#include	"io.h"
#include	"shlex.h"
#include	"builtins.h"
#include	"FEATURE/time"
#include	"FEATURE/externs"
#include	"lexstates.h"
#include	"version.h"

#ifdef BUILD_DTKSH
#include <Dt/DtNlUtils.h>
#include <Dt/EnvControlP.h>
#include <X11/X.h>
#include <X11/Intrinsic.h>
#include <X11/IntrinsicP.h>
#include <X11/CoreP.h>
#include <X11/StringDefs.h>
#include <Xm/XmStrDefs.h>
#include <Xm/Xm.h>
#include <Xm/Protocols.h>
#include "dtksh.h"
#include "xmksh.h"
#include "dtkcmds.h"
#include "xmcvt.h"
#include "widget.h"
#include "extra.h"
#include "xmwidgets.h"
#include "msgs.h"
#endif /* BUILD_DTKSH */

#if _hdr_wctype
#include	<ast_wchar.h>
#include	<wctype.h>
#endif
#if !_typ_wctrans_t
#undef	wctrans_t
#define wctrans_t	sh_wctrans_t
typedef long wctrans_t;
#endif
#if !_lib_wctrans
#undef	wctrans
#define wctrans		sh_wctrans
static wctrans_t wctrans(const char *name)
{
	if(strcmp(name,e_tolower)==0)
		return 1;
	else if(strcmp(name,e_toupper)==0)
		return 2;
	return 0;
}
#endif
#if !_lib_towctrans
#undef	towctrans
#define towctrans	sh_towctrans
static int towctrans(int c, wctrans_t t)
{
#if _lib_towupper && _lib_towlower
	if(mbwide())
	{
		if(t==1 && iswupper((wint_t)c))
			c = (int)towlower((wint_t)c);
		else if(t==2 && iswlower((wint_t)c))
			c = (int)towupper((wint_t)c);
	}
	else
#endif
	if(t==1 && c >= 0 && c <= UCHAR_MAX && isupper((unsigned char)c))
		c = tolower((unsigned char)c);
	else if(t==2 && c >= 0 && c <= UCHAR_MAX && islower((unsigned char)c))
		c = toupper((unsigned char)c);
	return c;
}
#endif

char e_version[]	= "\n@(#)$Id: Version "
#if SHOPT_AUDIT
#define ATTRS		1
			"A"
#endif
#if SHOPT_BGX
#define ATTRS		1
			"J"
#endif
#if SHOPT_MULTIBYTE
#define ATTRS		1
			"M"
#endif
#if SHOPT_SCRIPTONLY
#define ATTRS		1
			"s"
#endif
#if ATTRS
			" "
#endif
			SH_RELEASE " $\0\n";

#define RANDMASK	0x7fff

#ifndef CHILD_MAX
#   define CHILD_MAX	(1*1024)
#endif
#ifndef CLK_TCK
#   define CLK_TCK	60
#endif /* CLK_TCK */

#ifndef environ
    extern char	**environ;
#endif

struct ifs
{
	Namfun_t	hdr;
	Namval_t	*ifsnp;
};

struct match
{
	Namfun_t	hdr;
	Vmalloc_t	*vm;
	const char	*v;
	char		*val;
	char		*rval[2];
	ssize_t		*match;
	char		*nodes;
	char		*names;
	size_t		msize;
	ptrdiff_t	vsize;
	ptrdiff_t	vlen;
	ssize_t		first;
	ssize_t		nmatch;
	int		index;
	int		lastsub[2];
};

typedef struct _init_
{
	struct ifs	IFS_init;
	Namfun_t	PATH_init;
	Namfun_t	FPATH_init;
	Namfun_t	CDPATH_init;
	Namfun_t	SHELL_init;
	Namfun_t	ENV_init;
#if SHOPT_VSH || SHOPT_ESH
	Namfun_t	VISUAL_init;
	Namfun_t	EDITOR_init;
#endif
	Namfun_t	HISTFILE_init;
	Namfun_t	HISTSIZE_init;
	Namfun_t	OPTINDEX_init;
	Namfun_t	SECONDS_init;
	struct rand	RAND_init;
	Namfun_t	LINENO_init;
	Namfun_t	L_ARG_init;
	Namfun_t	SH_VERSION_init;
	struct match	SH_MATCH_init;
	Namfun_t	SH_MATH_init;
	Namfun_t	LC_TYPE_init;
	Namfun_t	LC_TIME_init;
	Namfun_t	LC_NUM_init;
	Namfun_t	LC_COLL_init;
	Namfun_t	LC_MSG_init;
	Namfun_t	LC_ALL_init;
	Namfun_t	LANG_init;
} Init_t;

static int		lctype;
static size_t		nvars, ncmds;
static char		*env_init(void);
static void		env_import_attributes(char*);
static Init_t		*nv_init(void);
static const Namdisc_t	TRANS_disc;
#if SHOPT_STATS
static void		stat_init(void);
#endif

/*
 * Exception callback routine for stk(3) and sh_*alloc wrappers.
 */
static COLD noreturn void nomemory(size_t s)
{
	/* re-entry guard: errormsg() may itself allocate */
	if(sh.in_nomemory)
	{
		static const char msg[] = "\n*** ksh: no memory; exiting\n";
		write(2, msg, sizeof(msg)-1);
		_exit(128);
	}
	sh.in_nomemory = 1;
	errormsg(SH_DICT, ERROR_SYSTEM|ERROR_PANIC, "out of memory (needed %zu bytes)", s);
	/*
	 * errormsg() normally longjmps via sh_exit(), which resets
	 * sh.in_nomemory. If it returns anyway (e.g., if the top checkpoint
	 * has mode 0), then we *must* exit now; continuing is too unsafe.
	 */
	_exit(128);
}

/*
 * The following are wrapper functions for memory allocation.
 * These functions will error out if the allocation fails.
 */

RETURNS_NONNULL MALLOC_ATTR void *sh_malloc(size_t size)
{
	void *cp;
	cp = malloc(size);
	if(!cp)
		nomemory(size);
	return cp;
}

/*
 * Note that sh_realloc() callers MUST NOT update their recorded allocation
 * size until sh_realloc() has returned.
 */
RETURNS_NONNULL void *sh_realloc(void *ptr, size_t size)
{
	void *cp;
	cp = realloc(ptr, size);
	if(!cp)
	{
		/*
		 * Do not free ptr here; nomemory() longjmps out of the current
		 * scope, so the caller never gets to store a new pointer. If
		 * ptr is held in persistent state (a static variable or a
		 * state struct field), freeing it would leave a dangling
		 * pointer, risking use-after-free after the shell recovers.
		 *
		 * It's safe to leave the original allocation valid; realloc(3)
		 * guarantees it on failure.
		 */
		nomemory(size);
	}
	return cp;
}

RETURNS_NONNULL MALLOC_ATTR void *sh_calloc(size_t nmemb, size_t size)
{
	void *cp;
	cp = calloc(nmemb, size);
	if(!cp)
		nomemory(size);
	return cp;
}

NONNULL(1) RETURNS_NONNULL MALLOC_ATTR char *sh_strdup(const char *s)
{
	char *dup;
	dup = strdup(s);
	if(!dup)
		nomemory(strlen(s)+1);
	return dup;
}

NONNULL(1) RETURNS_NONNULL char *sh_struse(Sfio_t *iop)
{
	char *s;
	s = sfstruse(iop);
	if(!s)	/* failed to add 0 terminator */
		nomemory(1);
	return s;
}

NONNULL(1) RETURNS_NONNULL MALLOC_ATTR void *sh_memdup(const void *s, size_t n)
{
	void *dup;
	dup = memdup(s, n);
	if(!dup)
		nomemory(n);
	return dup;
}

char *sh_getcwd(void)
{
	char *cwd;
	cwd = getcwd(NULL, 0);
	if(!cwd && errno==ENOMEM)
		nomemory(PATH_MAX);
	return cwd;
}

#if SHOPT_VSH || SHOPT_ESH
/* Trap for VISUAL and EDITOR variables */
static void put_ed(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	const char *cp, *name=nv_name(np);
	uint64_t newopt=0;
	if(*name=='E' && nv_getval(sh_scoped(VISINOD)))
		goto done;
	if(!(cp=val) && (*name=='E' || !(cp=nv_getval(sh_scoped(EDITNOD)))))
		goto done;
	/* turn on vi or emacs option if editor name is either */
	cp = path_basename(cp);
#if SHOPT_VSH
	if(strcasestr(cp,"vi"))
		newopt=SH_VI;
#endif
#if SHOPT_VSH && SHOPT_ESH
	else
#endif
#if SHOPT_ESH
	     if(strstr(cp,"gmacs"))
		newopt=SH_GMACS;
	else if(strstr(cp,"macs"))
		newopt=SH_EMACS;
#endif
	if(newopt)
	{
#if SHOPT_VSH
		sh_offoption(SH_VI);
#endif
#if SHOPT_ESH
		sh_offoption(SH_EMACS);
		sh_offoption(SH_GMACS);
#endif
		sh_onoption(newopt);
	}
done:
	nv_putv(np, val, flags, fp);
}
#endif /* SHOPT_VSH || SHOPT_ESH */

/* Trap for HISTFILE and HISTSIZE variables */
static void put_history(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	void 	*histopen = sh.hist_ptr;
	char	*cp;
	if(val && histopen)
	{
		if(np==HISTFILE && (cp=nv_getval(np)) && strcmp(val,cp)==0)
			return;
		if(np==HISTSIZE && sh_arith(val)==nv_getnum(HISTSIZE))
			return;
		hist_close(sh.hist_ptr);
	}
	nv_putv(np, val, flags, fp);
	if(histopen)
	{
		if(val)
			sh_histinit();
		else
			hist_close(histopen);
	}
}

/* Trap for OPTIND */
static void put_optindex(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	sh.st.opterror = sh.st.optchar = 0;
	nv_putv(np, val, flags, fp);
	if(!val)
		nv_disc(np,fp,NV_POP);
}

static Sfdouble_t nget_optindex(Namval_t *np, Namfun_t *fp)
{
	int32_t *lp = np->nvalue;
	NOT_USED(fp);
	return (Sfdouble_t)*lp;
}

/* Trap for restricted variables FPATH, PATH, SHELL, ENV */
static void put_restricted(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	int	path_scoped = 0, fpath_scoped=0;
	char	*name = nv_name(np);
	if(!(flags&NV_RDONLY) && sh_isoption(SH_RESTRICTED))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_restricted,nv_name(np));
		UNREACHABLE();
	}
	if(np==PATHNOD	|| (path_scoped=(strcmp(name,PATHNOD->nvname)==0)))
	{
		/* Clear the hash table */
		nv_scan(sh_subtracktree(1),nv_rehash,NULL,NV_TAGGED,NV_TAGGED);
	}
	if(val && !(flags&NV_RDONLY) && np->nvalue && strcmp(val,np->nvalue)==0)
		 return;
	if(np==FPATHNOD	|| (fpath_scoped=(strcmp(name,FPATHNOD->nvname)==0)))
	{
		/* Discard the cached definitions of functions that were autoloaded from the old $FPATH */
		if(sh.fpathdict)
		{
			struct Ufunction *rp, *rpnext;
			for(rp = (struct Ufunction*)dtfirst(sh.fpathdict); rp; rp = rpnext)
			{
				rpnext = (struct Ufunction*)dtnext(sh.fpathdict,rp);
				if(rp->fdict)
					nv_delete(rp->np,rp->fdict,NV_NOFREE);
				rp->fdict = NULL;
			}
		}
	}
	nv_putv(np, val, flags, fp);
	/*
	 * A scoped copy of $PATH inherits the value of $PATH when it is unset,
	 * unless the scope itself is being cleaned up, a virtual subshell is
	 * being restored or the shell is reinitialising to run a script.
	 */
	if(path_scoped && !val && !(flags&NV_NOSCOPE) && !sh.nv_restore && !sh_isstate(SH_INIT))
		nv_clone(PATHNOD, np, 0);
	sh.universe = 0;
	if(sh.pathlist)
	{
		val = np->nvalue;
		if(np==PATHNOD || path_scoped)
			sh.pathlist = path_addpath((Pathcomp_t*)sh.pathlist,val,PATH_PATH);
		else if(np==FPATHNOD || fpath_scoped)
		{	/*
			 * Rebuild the path search list from $PATH. This drops the old
			 * $FPATH components, and path_addpath() adds the current ones.
			 */
			sh.pathlist = path_addpath((Pathcomp_t*)sh.pathlist,sh_scoped(PATHNOD)->nvalue,PATH_PATH);
			if(!val)
				return;
		}
		else
			return;
		if(!val && (flags&NV_NOSCOPE))
		{
			Namval_t *mp = dtsearch(sh.var_tree,np);
			if(mp && (val=nv_getval(mp)))
				nv_putval(mp,val,NV_RDONLY);
		}
	}
}

static void put_cdpath(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	nv_putv(np, val, flags, fp);
	if(!sh.cdpathlist)
		return;
	val = np->nvalue;
	sh.cdpathlist = path_addpath((Pathcomp_t*)sh.cdpathlist,val,PATH_CDPATH);
}

/* Trap for the LC_* and LANG variables */
static void put_lang(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	int type;
	char *name = nv_name(np);
	if(name==(LCALLNOD)->nvname)
		type = LC_ALL;
	else if(name==(LCTYPENOD)->nvname)
		type = LC_CTYPE;
	else if(name==(LCMSGNOD)->nvname)
		type = LC_MESSAGES;
	else if(name==(LCCOLLNOD)->nvname)
		type = LC_COLLATE;
	else if(name==(LCNUMNOD)->nvname)
		type = LC_NUMERIC;
	else if(name==(LCTIMENOD)->nvname)
		type = LC_TIME;
#ifdef LC_LANG
	else if(name==(LANGNOD)->nvname)
		type = LC_LANG;
#else
#define LC_LANG		LC_ALL
	else if(name==(LANGNOD)->nvname && (!(name=nv_getval(LCALLNOD)) || !*name))
		type = LC_LANG;
#endif
	else
		type= -1;
	if(type>=0 || type==LC_ALL || type==LC_NUMERIC || type==LC_LANG)
	{
		char*		r;
		ast.locale.set |= AST_LC_setenv;
		r = setlocale(type,val?val:"");
		ast.locale.set ^= AST_LC_setenv;
		if(!r && val)
		{
			if(!sh_isstate(SH_INIT) || !sh_isoption(SH_LOGIN_SHELL))
				errormsg(SH_DICT,0,e_badlocale,val);
			return;
		}
	}
	nv_putv(np, val, flags, fp);
#if _lib_localeconv
	if(type==LC_ALL || type==LC_NUMERIC || type==LC_LANG)
	{
		struct lconv *lp = localeconv();
		char *cp = lp->decimal_point;
		/* Multibyte radix points are not (yet?) supported */
		sh.radixpoint = strlen(cp)==1 ? *cp : '.';
	}
#endif
}

/* Trap for IFS assignment and invalidates state table */
static void put_ifs(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	struct ifs *ip = (struct ifs*)fp;
	ip->ifsnp = NULL;
	if(!val)
	{
		fp = nv_stack(np, NULL);
		if(fp && !(fp->namflags & NAMFUN_NOFREE))
		{
			free(fp);
			fp = NULL;
		}
	}
	if(val != np->nvalue)
		nv_putv(np, val, flags, fp);
	if(!val)
	{
		if(fp)
			fp->next = np->nvfun;
		np->nvfun = fp;
	}
}

/*
 * This is the lookup function for IFS
 * It keeps the sh.ifstable up to date
 */
static char* get_ifs(Namval_t *np, Namfun_t *fp)
{
	struct ifs *ip = (struct ifs*)fp;
	char *cp, *value;
	int c,n;
	value = nv_getv(np,fp);
	if(np!=ip->ifsnp)
	{
		ip->ifsnp = np;
		memset(sh.ifstable,0,(1<<CHAR_BIT));
		if(cp=value)
		{
			while(n = mbsize(cp), c = *(unsigned char*)cp++)
			{
				if(n>1)
				{
					cp += (n-1);
					sh.ifstable[c] = S_MBYTE;
					continue;
				}
				n = S_DELIM;
				/* Treat a repeated char as S_DELIM even if whitespace, unless --posix is on */
				if(c==*cp && !sh_isoption(SH_POSIX))
					cp++;
				else if(c=='\n')
					n = S_NL;
				else if(isspace((unsigned char)c))
					n = S_SPACE;
				sh.ifstable[c] = (char)n;
			}
		}
		else
		{
			sh.ifstable[' '] = sh.ifstable['\t'] = S_SPACE;
			sh.ifstable['\n'] = S_NL;
		}
		sh.ifstable[0] = S_EOF;
	}
	return value;
}

/*
 * these functions are used to get and set the SECONDS variable
 */
#define dtime(tp) ((double)((tp)->tv_sec)+1e-9*((double)((tp)->tv_nsec)))

static void put_seconds(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	double d;
	double *dp = np->nvalue;
	Tv_t tp;
	if(!val)
	{
		nvflag_t nofree = nv_isattr(np,NV_NOFREE);
		nv_putv(np, val, flags, fp);
		fp = nv_stack(np, NULL);
		if(fp && !(fp->namflags & NAMFUN_NOFREE))
			free(fp);
		if(nofree)
			free(dp);	/* nv_putv() will not free an NV_NOFREE value */
		return;
	}
	if(!dp)
	{
		nv_offattr(np,NV_NOFREE);	/* the new value is owned by this node */
		nv_setsize(np,3);
		nv_onattr(np,NV_DOUBLE);
		dp = np->nvalue = sh_malloc(sizeof(double));
	}
	nv_putv(np, val, flags, fp);
	dp = np->nvalue; /* update */
	d = *dp;
	tvgettime(&tp);
	*dp = dtime(&tp)-d;
}

static char* get_seconds(Namval_t *np, Namfun_t *fp)
{
	size_t places = nv_size(np);
	Tv_t tp;
	double d;
	double *dp = np->nvalue;
	double offset = dp ? *dp : 0;
	NOT_USED(fp);
	tvgettime(&tp);
	d = dtime(&tp)- offset;
	sfprintf(sh.strbuf,"%.*f",(int)places,d);
	return sh_struse(sh.strbuf);
}

static Sfdouble_t nget_seconds(Namval_t *np, Namfun_t *fp)
{
	Tv_t tp;
	double *dp = np->nvalue;
	double offset = dp ? *dp : 0;
	NOT_USED(fp);
	tvgettime(&tp);
	return dtime(&tp) - offset;
}

#if !_lib_rand_r
#undef RAND_MAX
#define RAND_MAX 0x7fffffff
#define rand_r _ksh_rand_r
/*
 * rand_r(3) fallback nicked from FreeBSD libc.
 * License: BSD 3-clause. See the COPYRIGHT file.
 * Not to be confused with actual randomness!
 *
 * Compute x = (7^5 * x) mod (2^31 - 1)
 * without overflowing 31 bits:
 *      (2^31 - 1) = 127773 * (7^5) + 2836
 * From "Random number generators: good ones are hard to find",
 * Park and Miller, Communications of the ACM, vol. 31, no. 10,
 * October 1988, p. 1195.
 */
static int rand_r(unsigned int *seed)
{
	long hi, lo, x;
	/* Transform to [1, 0x7ffffffe] range. */
	x = (*seed % 0x7ffffffe) + 1;
	hi = x / 127773;
	lo = x % 127773;
	x = 16807 * lo - 2836 * hi;
	if (x < 0)
		x += 0x7fffffff;
	/* Transform to [0, 0x7ffffffd] range. */
	x--;
	*seed = x;
	return x;
}
#endif /* !_lib_rand_r */

/*
 * These four functions are used to get and set the RANDOM variable
 */
static void put_rand(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	struct rand *rp = (struct rand*)fp;
	Sfdouble_t n;
	sh_save_rand_seed(rp, 0);
	if(!val)
	{
		fp = nv_stack(np, NULL);
		if(fp && !(fp->namflags & NAMFUN_NOFREE))
			free(fp);
		nv_unset(np,NV_RDONLY);
		return;
	}
	if(flags&NV_INTEGER)
		n = *(Sfdouble_t*)val;
	else
		n = sh_arith(val);
	rp->rand_seed = (unsigned int)n;
	rp->rand_last = -1;
	if(!np->nvalue)
		np->nvalue = &rp->rand_last;
}

/*
 * get random number in range of 0 - 2**15
 * never pick same number twice in a row
 */
static Sfdouble_t nget_rand(Namval_t *np, Namfun_t *fp)
{
	struct rand *rp = (struct rand*)fp;
	int32_t cur;
	int32_t *lp = np->nvalue;
	int32_t last = *lp;
	sh_save_rand_seed(rp, 1);
	do
#if RAND_MAX > (RANDMASK << 3)
		/* don't use lower bits when rand_r() generates large numbers */
		cur = (rand_r(&rp->rand_seed) >> 3) & RANDMASK;
#elif RAND_MAX > RANDMASK
		cur = rand_r(&rp->rand_seed) & RANDMASK;
#else
		cur = rand_r(&rp->rand_seed);
#endif
	while(cur==last);
	*lp = cur;
	return (Sfdouble_t)cur;
}

static char* get_rand(Namval_t *np, Namfun_t *fp)
{
	intmax_t n = (intmax_t)nget_rand(np,fp);
	return fmtint(n,1);
}

void sh_reseed_rand(struct rand *rp)
{
	Tv_t			tp;
	unsigned int		time;
	static unsigned int	seq;
	tvgettime(&tp);
	time = (unsigned int)fmod(dtime(&tp) * 10000.0, (double)UINT_MAX);
	rp->rand_seed = (unsigned int)sh.current_pid ^ time ^ ++seq;
	rp->rand_last = -1;
}

static const Namdisc_t RAND_disc	= { .dsize = sizeof(struct rand), .putval = put_rand, .getval = get_rand, .getnum = nget_rand };

void sh_invalidate_rand_seed(void)
{
	struct rand *rp = (struct rand*)nv_hasdisc(RANDNOD, &RAND_disc);
	if(rp)
		rp->rand_last = RAND_SEED_INVALIDATED;
}

/*
 * These three routines are for LINENO
 */
static Sfdouble_t nget_lineno(Namval_t *np, Namfun_t *fp)
{
	int d = 1;
	if(error_info.line >0)
		d = error_info.line;
	else if(error_info.context && error_info.context->line>0)
		d = error_info.context->line;
	NOT_USED(np);
	NOT_USED(fp);
	return (Sfdouble_t)d;
}

static void put_lineno(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	Sfdouble_t n;
	if(!val)
	{
		fp = nv_stack(np, NULL);
		if(fp && !(fp->namflags & NAMFUN_NOFREE))
			free(fp);
		nv_unset(np,NV_RDONLY);
		return;
	}
	if(flags&NV_INTEGER)
		n = *(Sfdouble_t*)val;
	else
		n = sh_arith(val);
	sh.st.firstline += (int)(nget_lineno(np,fp) + 1 - n);
}

static char* get_lineno(Namval_t *np, Namfun_t *fp)
{
	intmax_t n = (intmax_t)nget_lineno(np,fp);
	return fmtint(n,1);
}

static char* get_lastarg(Namval_t *np, Namfun_t *fp)
{
	char	*cp;
	NOT_USED(fp);
	if(sh_isstate(SH_INIT) && (cp=sh.lastarg) && *cp=='*')
	{
		int oerrno = errno;
		long long ll;
		pid_t pid;
		errno = 0;
		ll = strtoll(cp+1,&cp,10);
		pid = (pid_t)ll;
		if(pid && pid == ll && *cp=='*' && errno!=ERANGE)
			nv_putval(np,cp+1,0);
		errno = oerrno;
	}
	return sh.lastarg;
}

static void put_lastarg(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	NOT_USED(fp);
	if(flags&NV_INTEGER)
	{
		sfprintf(sh.strbuf,"%.*Lg",12,*((Sfdouble_t*)val));
		val = sh_struse(sh.strbuf);
	}
	if(val)
		val = sh_strdup(val);
	if(sh.lastarg && !nv_isattr(np,NV_NOFREE))
		free(sh.lastarg);
	else
		nv_offattr(np,NV_NOFREE);
	sh.lastarg = (char*)val;
	nv_offattr(np,NV_EXPORT);
	np->nvmeta = NULL;
}

static void match2d(struct match *mp)
{
	Namval_t	*np;
	ssize_t		i;
	Namarr_t	*ap;
	nv_disc(SH_MATCHNOD, &mp->hdr, NV_POP);
	if(mp->nodes)
	{
		np = nv_namptr(mp->nodes, 0);
		for(i=0; i < mp->nmatch; i++)
		{
			np->nvname = mp->names + 3 * i;
			if(i > 9)
			{
				*np->nvname = (char)('0' + i / 10);
				np->nvname[1] = (char)('0' + (i % 10));
			}
			else
				*np->nvname = (char)('0' + i);
			nv_putsub(np, NULL, 1, 0);
			nv_putsub(np, NULL, 0, 0);
			nv_putsub(SH_MATCHNOD, NULL, (int)i, 0);
			nv_arraychild(SH_MATCHNOD, np, 0);
			np = nv_namptr(np + 1, 0);
		}
	}
	if(ap = nv_arrayptr(SH_MATCHNOD))
		ap->nelem = (int)mp->nmatch;
}

/*
 * store the most recent value for use in .sh.match
 * treat .sh.match as a two dimensional array
 */
void sh_setmatch(const char *v, ptrdiff_t vsize, ssize_t nmatch, ssize_t match[], int index)
{
	Init_t		*ip = sh.init_context;
	struct match	*mp = &ip->SH_MATCH_init;
	unsigned int	savesub=sh.subshell;
	ptrdiff_t	i, n;
	Namarr_t	*ap = nv_arrayptr(SH_MATCHNOD);
	Namval_t	*np;
	if(sh.intrace)
		return;
	if(!mp->vm)
	{
		if(!(mp->vm = vmopen()))
			nomemory(sizeof(Vmalloc_t));
		mp->vm->options = VM_INIT;
		mp->vm->outofmemory = nomemory;
	}
	sh.subshell = 0;
	if(index<0)
	{
		if(mp->nodes)
		{
			np = nv_namptr(mp->nodes,0);
			if(mp->index==0)
				match2d(mp);
			for(i=0; i < mp->nmatch; i++)
			{
				long x;
				nv_disc(np,&mp->hdr,NV_LAST);
				nv_putsub(np,NULL,mp->index,0);
				for(x=mp->index; x >=0; x--)
				{
					n = i + x*mp->nmatch;
					if(mp->match[2*n+1]>mp->match[2*n])
						nv_putsub(np,Empty,(int)x,ARRAY_ADD);
				}
				if((ap=nv_arrayptr(np)) && array_elem(ap)==0)
				{
					nv_putsub(SH_MATCHNOD,NULL,(int)i,0);
					nv_unset(SH_MATCHNOD,NV_RDONLY);
				}
				np = nv_namptr(np+1,0);
			}
		}
		sh.subshell = savesub;
		return;
	}
	mp->index = index;
	if(index==0)
	{
		Namfun_t *fp, *next;
		if(mp->nodes)
		{
			size_t	nodesize = (size_t)mp->nmatch * (NV_MINSZ + sizeof(void*) + 3);
			np = nv_namptr(mp->nodes,0);
			for(i=0; i < mp->nmatch; i++)
			{
				if(np->nvfun && np->nvfun != &mp->hdr)
				{
					free(np->nvfun);
					np->nvfun = NULL;
				}
				/*
				 * Free a separately allocated element value, such as one
				 * transformed by typeset -u/-l. Values stored in the
				 * match node block itself are freed with it below.
				 */
				if(np->nvalue && np->nvalue != Empty && np->nvalue != AltEmpty
				&& !nv_isattr(np,NV_NOFREE)
				&& !((char*)np->nvalue >= (char*)mp->nodes && (char*)np->nvalue < (char*)mp->nodes + nodesize))
					free(np->nvalue);
				np->nvalue = NULL;
				np = nv_namptr(np+1,0);
			}
			nv_arrayfreevalues(SH_MATCHNOD, mp->nodes, (char*)mp->nodes + nodesize);
			vmfree(mp->vm, mp->nodes);
			mp->nodes = NULL;
		}
		mp->vlen = 0;
		/*
		 * Free character mapping disciplines discarded by the reset (e.g. one
		 * installed by typeset -u/-l on .sh.match). Other disciplines are
		 * managed by the shell or point into the array storage.
		 */
		for(fp = SH_MATCHNOD->nvfun; fp; fp = next)
		{
			next = fp->next;
			if(fp->disc == &TRANS_disc && !(fp->namflags & NAMFUN_NOFREE))
				free(fp);
		}
		/*
		 * Free a separately allocated value, such as one transformed by
		 * typeset -u/-l. For an indexed array, nvalue may point into the
		 * array discipline allocation, which must not be freed separately.
		 */
		if(SH_MATCHNOD->nvalue && SH_MATCHNOD->nvalue != Empty && SH_MATCHNOD->nvalue != AltEmpty
		&& !nv_isattr(SH_MATCHNOD,NV_NOFREE)
		&& !(ap && (char*)SH_MATCHNOD->nvalue >= (char*)ap
			&& (char*)SH_MATCHNOD->nvalue < (char*)ap + ap->hdr.dsize))
			free(SH_MATCHNOD->nvalue);
		if(ap)
			free(ap);
		SH_MATCHNOD->nvalue = NULL;
		SH_MATCHNOD->nvfun = NULL;
		if(!(mp->nmatch=nmatch) || !v)
		{
			sh.subshell = savesub;
			return;
		}
		mp->nodes = vmalloc(mp->vm, (size_t)mp->nmatch * (NV_MINSZ + sizeof(void*) + 3));
		mp->names = mp->nodes + (size_t)mp->nmatch*(NV_MINSZ+sizeof(void*));
		np = nv_namptr(mp->nodes,0);
		nv_disc(SH_MATCHNOD,&mp->hdr,NV_LAST);
		for(i=nmatch; --i>=0;)
		{
			if(match[2*i]>=0)
				nv_putsub(SH_MATCHNOD,Empty,(int)i,ARRAY_ADD);
		}
		mp->v = v;
		mp->first = match[0];
	}
	else
	{
		if(index==1)
			match2d(mp);
	}
	sh.subshell = savesub;
	if(mp->nmatch)
	{
		for(n=mp->first+(mp->v-v),vsize=0,i=0; i < 2*nmatch; i++)
		{
			if(match[i]>=0 && (match[i] - n) > vsize)
				vsize = match[i] -n;
		}
		index *= 2*mp->nmatch;
		i = (index+2*mp->nmatch)*(ptrdiff_t)sizeof(match[0]);
		if(i >= (ssize_t)mp->msize)
		{
			size_t newsize = 2*(size_t)i;
			mp->match = vmresize(mp->vm, mp->match, newsize);
			mp->msize = newsize;
		}
		if(vsize >= mp->vsize)
		{
			size_t newsize = mp->vsize ? 2 * (size_t)vsize : (size_t)vsize + 1;
			mp->val = vmresize(mp->vm, mp->val, newsize);
			mp->vsize = (ptrdiff_t)newsize;
		}
		memcpy(mp->match+index,match,(size_t)nmatch*2*sizeof(match[0]));
		for(i=0; i < 2*nmatch; i++)
		{
			if(match[i]>=0)
				mp->match[index+i] -= n;
		}
		while(i < 2*mp->nmatch)
			mp->match[index+i++] = -1;
		if(index==0)
			v+= mp->first;
		strlcpy(mp->val + mp->vlen, v, (size_t)(vsize - mp->vlen + 1));
		mp->vlen = vsize;
		mp->lastsub[0] = mp->lastsub[1] = -1;
	}
}

/*
 * Close the .sh.match Vmalloc region, freeing all its allocations.
 */
void sh_matchclose(void)
{
	Init_t		*ip = sh.init_context;
	struct match	*mp = &ip->SH_MATCH_init;
	if(mp->nodes)
	{
		Namval_t	*np = nv_namptr(mp->nodes, 0);
		ssize_t		i;
		/* free the array storage of each .sh.match[i] child node */
		for(i = 0; i < mp->nmatch; i++)
		{
			if(np->nvfun && np->nvfun != &mp->hdr)
				free(np->nvfun);
			np->nvfun = NULL;
			np = nv_namptr(np + 1, 0);
		}
		mp->nodes = NULL;
	}
	if(mp->vm)
	{
		vmclose(mp->vm);
		mp->vm = NULL;
	}
}

static char* get_match(Namval_t *np, Namfun_t *fp)
{
	struct match	*mp = (struct match*)fp;
	int		sub,sub2=0,i=!mp->index;
	ssize_t		n;
	char		*val;
	sub = nv_aindex(SH_MATCHNOD);
	if(sub<0)
		sub = 0;
	if(np!=SH_MATCHNOD)
		sub2 = nv_aindex(np);
	if(sub>=mp->nmatch)
		return NULL;
	if(sub2>0)
		sub += sub2*mp->nmatch;
	if(sub==mp->lastsub[!i])
		return mp->rval[!i];
	else if(sub==mp->lastsub[i])
		return mp->rval[i];
	n = (ssize_t)(mp->match[2*sub+1]-mp->match[2*sub]);
	if(n<=0)
		return mp->match[2*sub]<0?Empty:"";
	val = mp->val+mp->match[2*sub];
	if(mp->val[mp->match[2*sub+1]]==0)
		return val;
	mp->index = i;
	mp->rval[i] = vmresize_i(mp->vm, mp->rval[i], (size_t)n + 1, 0);
	mp->lastsub[i] = sub;
	memcpy(mp->rval[i],val,(size_t)n);
	mp->rval[i][n] = 0;
	return mp->rval[i];
}

static const Namdisc_t SH_MATCH_disc  = { .dsize = sizeof(struct match), .getval = get_match };

static char* get_version(Namval_t *np, Namfun_t *fp)
{
	return nv_getv(np,fp);
}

static Sfdouble_t nget_version(Namval_t *np, Namfun_t *fp)
{
	const char	*cp = e_version + sizeof e_version - 15;  /* version date */
	int		c;
	Sflong_t	t = 0;
	NOT_USED(np);
	NOT_USED(fp);
	while (c = *cp++)
		if (isdigit((unsigned char)c))
			t = 10 * t + c - '0';
	return (Sfdouble_t)t;
}

static const Namdisc_t SH_VERSION_disc	= { .getval = get_version, .getnum = nget_version };


static const Namdisc_t IFS_disc		= { .dsize = sizeof(struct ifs), .putval = put_ifs, .getval = get_ifs };

/* Invalidate IFS state table */
void sh_invalidate_ifs(void)
{
	Namval_t *np = sh_scoped(IFSNOD);
	if(np)
	{
		struct ifs *ip = (struct ifs*)nv_hasdisc(np, &IFS_disc);
		if(ip)
			ip->ifsnp = NULL;
	}
}

const Namdisc_t RESTRICTED_disc	= { .dsize = sizeof(Namfun_t), .putval = put_restricted };
static const Namdisc_t CDPATH_disc	= { .dsize = sizeof(Namfun_t), .putval = put_cdpath };
#if SHOPT_VSH || SHOPT_ESH
static const Namdisc_t EDITOR_disc	= { .dsize = sizeof(Namfun_t), .putval = put_ed };
#endif
static const Namdisc_t HISTFILE_disc	= { .dsize = sizeof(Namfun_t), .putval = put_history };
static const Namdisc_t OPTINDEX_disc	= { .dsize = sizeof(Namfun_t), .putval = put_optindex, .getnum = nget_optindex };
static const Namdisc_t SECONDS_disc	= { .dsize = sizeof(Namfun_t), .putval = put_seconds, .getval = get_seconds, .getnum = nget_seconds };
static const Namdisc_t LINENO_disc	= { .dsize = sizeof(Namfun_t), .putval = put_lineno, .getval = get_lineno, .getnum = nget_lineno };
static const Namdisc_t L_ARG_disc	= { .dsize = sizeof(Namfun_t), .putval = put_lastarg, .getval = get_lastarg };


#define MAX_MATH_ARGS	3

static char *name_math(Namval_t *np, Namfun_t *fp)
{
	NOT_USED(fp);
	sfprintf(sh.strbuf,".sh.math.%s",np->nvname);
	return sh_struse(sh.strbuf);
}

static const Namdisc_t	math_child_disc =
{
	.namef = name_math
};

static Namfun_t	 math_child_fun =
{
	.disc = &math_child_disc, .namflags = NAMFUN_NOFREE, .dsize = sizeof(Namfun_t)
};

static void math_init(void)
{
	Namval_t	*np;
	char		*name;
	size_t		i;
	sh.mathnodes = (char*)sh_calloc(1,MAX_MATH_ARGS*(NV_MINSZ+5));
	name = sh.mathnodes+MAX_MATH_ARGS*NV_MINSZ;
	for(i=0; i < MAX_MATH_ARGS; i++)
	{
		np = nv_namptr(sh.mathnodes,i);
		np->nvfun = &math_child_fun;
		memcpy(name,"arg",3);
		name[3] = (char)('1'+i);
		np->nvname = name;
		name+=5;
		nv_onattr(np,NV_MINIMAL|NV_NOFREE|NV_LDOUBLE|NV_RDONLY);
	}
}

static Namval_t *create_math(Namval_t *np,const char *name,nvflag_t flag,Namfun_t *fp)
{
	NOT_USED(np);
	NOT_USED(flag);
	if(!name)
		return SH_MATHNOD;
	if(name[0]!='a' || name[1]!='r' || name[2]!='g' || name[4] || !isdigit((unsigned char)name[3]) || (name[3]=='0' || (name[3]-'0')>MAX_MATH_ARGS))
		return NULL;
	fp->last = (char*)&name[4];
	return nv_namptr(sh.mathnodes,(size_t)(name[3]-'1'));
}

static char* get_math(Namval_t *np, Namfun_t *fp)
{
	Namval_t	*mp,fake;
	char		*val;
	int		first=0;
	NOT_USED(np);
	NOT_USED(fp);
	fake.nvname = ".sh.math.";
	mp = (Namval_t*)dtprev(sh.fun_tree,&fake);
	while(mp=(Namval_t*)dtnext(sh.fun_tree,mp))
	{
		if(strncmp(mp->nvname,".sh.math.",9))
			break;
		if(first++)
			sfputc(sh.strbuf,' ');
		sfputr(sh.strbuf,mp->nvname+9,-1);
	}
	val = sh_struse(sh.strbuf);
	return val;
}

static char *setdisc_any(Namval_t *np, const char *event, Namval_t *action, Namfun_t *fp)
{
	Namval_t	*mp,fake;
	char		*name;
	int		getname=0;
	ptrdiff_t	off=stktell(sh.stk);
	NOT_USED(fp);
	fake.nvname = nv_name(np);
	if(!event)
	{
		if(!action)
		{
			mp = (Namval_t*)dtprev(sh.fun_tree,&fake);
			return (char*)dtnext(sh.fun_tree,mp);
		}
		getname = 1;
	}
	sfputr(sh.stk,fake.nvname,'.');
	sfputr(sh.stk,event,0);
	name = stkptr(sh.stk,off);
	mp = nv_search(name, sh.fun_tree, action?NV_ADD:0);
	stkseek(sh.stk,off);
	if(getname)
		return mp ? (char*)dtnext(sh.fun_tree,mp) : NULL;
	if(action==np)
		action = mp;
	return action ? (char*)action : "";
}

static const Namdisc_t SH_MATH_disc  = { .getval = get_math, .setdisc = setdisc_any, .createf = create_math };

static const Namdisc_t LC_disc = { .dsize = sizeof(Namfun_t), .putval = put_lang };

/*
 * This function will get called whenever a configuration parameter changes
 */
static int newconf(const char *name, const char *path, const char *value)
{
	char *arg;
	NOT_USED(path);
	if(!name)
		setenviron(value);
	else if(strcmp(name,"UNIVERSE")==0 && strcmp(astconf(name,NULL,NULL),value))
	{
		sh.universe = 0;
		/* set directory in new universe */
		if(*(arg = path_pwd())=='/')
			chdir(arg);
		/* clear out old tracked alias */
		stkseek(sh.stk,0);
		sfputr(sh.stk,nv_getval(PATHNOD),0);
		nv_putval(PATHNOD,stkseek(sh.stk,0),NV_RDONLY);
	}
	return 1;
}

/*
 * return SH_TYPE_* bitmask for path
 * 0 for "not a shell"
 */
int sh_type(const char *path)
{
	const char*	s;
	int		t = 0;
	if (s = (const char*)strrchr(path, '/'))
	{
		if (*path == '-')
			t |= SH_TYPE_LOGIN;
		s++;
	}
	else
		s = path;
	if (*s == '-')
	{
		s++;
		t |= SH_TYPE_LOGIN;
	}
	for (;;)
	{
		if (!(t & SH_TYPE_KSH))
		{
			if (*s == 'k')
			{
				s++;
				t |= SH_TYPE_KSH;
				continue;
			}
		}
		if (!(t & SH_TYPE_RESTRICTED))
		{
			if (*s == 'r')
			{
				s++;
				t |= SH_TYPE_RESTRICTED;
				continue;
			}
		}
		break;
	}
#if _WINIX
	if (!(t & SH_TYPE_KSH) && *s == 's' && *(s+1) == 'h' && (!*(s+2) || *(s+2) == '.'))
#else
	if (!(t & SH_TYPE_KSH) && *s == 's' && *(s+1) == 'h' && !*(s+2))
#endif
		t |= SH_TYPE_POSIX;
	if (*s++ == 's' && (*s == 'h' || *s == 'u'))
	{
		s++;
		t |= SH_TYPE_SH;
		if ((t & SH_TYPE_KSH) && *s == '9' && *(s+1) == '3')
			s += 2;
#if _WINIX
		if (*s == '.' && *(s+1) == 'e' && *(s+2) == 'x' && *(s+3) == 'e')
			s += 4;
#endif
		if (!isalnum((unsigned char)*s))
			return t;
	}
	return t & ~(SH_TYPE_KSH|SH_TYPE_RESTRICTED);
}


/*
 * initialize the shell
 */
Shell_t *sh_init(int argc,char *argv[], Shinit_f userinit)
{
	int type = 0;
	char *save_envmarker;
	static char *login_files[2];
	sh_onstate(SH_INIT);
	/* truncate final " $\0\n" from e_version for ${.sh.version} output (it's there for what(1) or ident(1)) */
	e_version[sizeof e_version - 5] = '\0';
	sh.current_pid = sh.pid = getpid();
	sh.current_ppid = sh.ppid = getppid();
	sh.userid = getuid();
	sh.euserid = geteuid();
	sh.groupid = getgid();
	sh.egroupid = getegid();
	sh.lim.child_max = astconf_int(CONF_CHILD_MAX);
	sh.lim.clk_tck = (clock_t)astconf_long(CONF_CLK_TCK);
	if(sh.lim.child_max <= 0)
		sh.lim.child_max = CHILD_MAX;
	if(sh.lim.clk_tck <= 0)
		sh.lim.clk_tck = (clock_t)CLK_TCK;
	sh.ed_context = ed_open();
	error_info.id = path_basename(argv[0]);
	umask(sh.mask = umask(0));
	sh.mac_context = sh_macopen();
	sh.arg_context = sh_argopen();
	sh.lex_context = sh_lexopen(NULL,1);
	sh.strbuf = sfstropen();
	stkoverflow(sh.stk, nomemory);
	sfsetbuf(sh.strbuf,NULL,64);
	error_info.catalog = e_dict;
	/* initialize file descriptor states */
	if(!sh_iovalidfd(16))
	{
		errormsg(SH_DICT,ERROR_PANIC,"open files limit insufficient");
		UNREACHABLE();
	}
	/* initialize signal handling */
	sh_siginit();
	/* set up memory for name-value pairs */
	sh.init_context = nv_init();
	/* initialize shell type */
	if(argc>0)
	{
		type = sh_type(*argv);
		if(type&SH_TYPE_LOGIN)
			sh_onoption(SH_LOGIN_SHELL);
		if(type&SH_TYPE_POSIX)
		{
			sh_onoption(SH_POSIX);
			sh_onoption(SH_LETOCTAL);
		}
	}
	/* read the environment; don't import attributes yet, but save pointer to them */
	save_envmarker = env_init();
	/* increase SHLVL */
	sh.shlvl++;
	nv_putval(IFSNOD,(char*)e_sptbnl,NV_RDONLY);
	astconfdisc(newconf);
#if SHOPT_TIMEOUT
	sh.st.tmout = SHOPT_TIMEOUT;
#endif /* SHOPT_TIMEOUT */
	/* initialize jobs table */
	job_clear();
#if (SHOPT_ESH || SHOPT_VSH)
	sh_onoption(SH_MULTILINE);
#endif
	if(argc>0)
	{
		/* check for restricted shell */
		if(type&SH_TYPE_RESTRICTED)
			sh_onoption(SH_RESTRICTED);
		/* look for options */
		/* sh.st.dolc is $#	*/
		if((sh.st.dolc = sh_argopts(-argc,argv)) < 0)
		{
			sh.exitval = 2;
			sh_done(0);
		}
		opt_info.disc = NULL;
		sh.st.dolv = argv + (argc - 1) - sh.st.dolc;
		sh.st.dolv[0] = argv[0];
		if(sh.st.dolc < 1 && !sh_isoption(SH_CFLAG))
		{
			sh_onoption(SH_SFLAG);
			off_option(&sh.offoptions,SH_SFLAG);
		}
		if(!sh_isoption(SH_SFLAG) && sh.st.dolc >= 1)
		{
			sh.st.dolc--;
			sh.st.dolv++;
#if _WINIX
			{
				char*	name;
				name = sh.st.dolv[0];
				if(name[1]==':' && (name[2]=='/' || name[2]=='\\'))
				{
					char*	p;
					size_t	n;
					if((n = pathposix(name, NULL, 0)) > 0)
					{
						p = (char*)sh_malloc(++n);
						pathposix(name, p, n);
						name = p;
					}
					else
					{
						name[1] = name[0];
						name[0] = name[2] = '/';
					}
				}
			}
#endif /* _WINIX */
		}
	}
	/* initialize input/output streams */
	sh_ioinit();
	/* import variable attributes from environment */
	if(!sh_isoption(SH_POSIX))
		env_import_attributes(save_envmarker);
	/* set[ug]id scripts require the -p flag */
	if(sh.userid!=sh.euserid || sh.groupid!=sh.egroupid)
	{
#ifdef SHOPT_P_SUID
		/* require sh -p to run setuid and/or setgid */
		if(!sh_isoption(SH_PRIVILEGED) && sh.userid >= SHOPT_P_SUID)
		{
			setuid(sh.euserid=sh.userid);
			setgid(sh.egroupid=sh.groupid);
		}
		else
#endif /* SHOPT_P_SUID */
			sh_onoption(SH_PRIVILEGED);
	}
	else
		sh_offoption(SH_PRIVILEGED);
	/* shname for $0 in profiles and . scripts */
	sh.shname = sh_strdup(sh.st.dolv[0]);
	error_info.id = sh_strdup(sh.st.dolv[0]); /* error_info.id is $0 */
	sh.jmpbuffer = &sh.checkbase;
	sh_pushcontext(&sh.checkbase,SH_JMPSCRIPT);
	sh.st.self = &sh.global;
	sh.topscope = (Shscope_t*)sh.st.self;
	login_files[0] = (char*)e_profile;
	sh.login_files = login_files;
	sh.bltindata.version = SH_VERSION;
	sh.bltindata.shrun = sh_run;
	sh.bltindata.shtrap = sh_trap;
	sh.bltindata.shexit = sh_exit;
	sh.bltindata.shbltin = sh_addbuiltin;
	sh.bltindata.shgetenv = sh_getenv;
	sh.bltindata.shsetenv = sh_setenviron;
	astintercept(&sh.bltindata,1);
	if(sh.userinit=userinit)
		(*userinit)(&sh, 0);
	error_info.exit = sh_exit;
#ifdef BUILD_DTKSH
	{
		int *lockedFds = LockKshFileDescriptors();
		(void) XtSetLanguageProc((XtAppContext)NULL, (XtLanguageProc)NULL, (XtPointer)NULL);
		DtNlInitialize();
		_DtEnvControl(DT_ENV_SET);
		UnlockKshFileDescriptors(lockedFds);
		dtksh_init();
	}
#endif /* BUILD_DTKSH */
	sh_offstate(SH_INIT);
	return &sh;
}

/*
 * Close all the dictionaries on a viewpath
 */
static void freeup_tree(Dt_t *tree)
{
	Dt_t	*view;
	while(view = dtview(tree, NULL))
	{
		dtclose(tree);
		tree = view;
	}
	dtclose(tree);
}

/*
 * Return true if a node is part of the array of predefined nodes
 * initialized by sh_inittree(), which cannot be individually freed.
 * This applies to both variable and builtin nodes.
 *
 * Note that freeing the node itself is distinct from freeing its value,
 * so the NV_NOFREE attribute is irrelevant here.
 */
int nv_ispredef(Namval_t *np)
{
	return (sh.bltin_nodes && np >= sh.bltin_nodes && np < &sh.bltin_nodes[nvars])
	    || (sh.bltin_cmds && np >= sh.bltin_cmds && np < &sh.bltin_cmds[ncmds]);
}

#if SHOPT_STATS
struct Stats
{
	Namfun_t	hdr;
	char		*nodes;
	size_t		numnodes;
	size_t		current;
};

static Namval_t *create_stat(Namval_t *, const char *, nvflag_t, Namfun_t *);
static Namval_t *next_stat(Namval_t *, Dt_t *, Namfun_t *);
static struct Stats *stat_original;

/*
 * Unset .sh.stats. The statistics discipline is allocated and owned by the
 * shell and is marked NAMFUN_NOFREE, so nv_putv() would only pop it and
 * leave the block unreachable.
 *
 * A virtual subshell saves a clone of the discipline. Clones copy the node
 * block pointer of the original discipline, but the saved copy does not
 * refer to the clone itself, so a replaced clone can always be freed. The
 * original block must survive while the node is saved, as the saved copy's
 * node pointers refer into it; once nothing is saved, the original can be
 * freed as well.
 */
static void put_stat(Namval_t *np, const char *val, nvflag_t flags, Namfun_t *fp)
{
	nv_putv(np, val, flags, fp);
	if(!val && nv_disc(np, fp, NV_POP) == fp)
	{
		if(fp == (Namfun_t*)stat_original)
		{
			if(!nv_subsaved(np,0))
			{
				free(fp);
				stat_original = NULL;
			}
		}
		else
		{
			struct Stats *sp = (struct Stats*)fp;
			if(!nv_subsaved(np,0) && stat_original
			&& sp->nodes && (char*)sp->nodes - sizeof(struct Stats) == (char*)stat_original)
			{
				free(stat_original);
				stat_original = NULL;
			}
			free(fp);
		}
	}
}

static const Namdisc_t stat_disc =
{
	.putval = put_stat,
	.createf = create_stat,
	.nextf = next_stat
};
#endif

/*
 * Reinitialize before executing a script without a #! path.
 * This is done in a fork of the shell.
 */
void sh_reinit(void)
{
	Shopt_t opt = { 0 };
	Namval_t *np,*npnext;
	Dt_t	*dp;
	int	sig;
	sh_onstate(SH_INIT);
	sh_offstate(SH_FORKED);
	sh.last_root = NULL;
	sh.last_table = NULL;
	/* Reset shell options; inherit some */
	if(sh_isoption(SH_POSIX))
		on_option(&opt,SH_POSIX);
#if SHOPT_ESH
	if(sh_isoption(SH_EMACS))
		on_option(&opt,SH_EMACS);
	if(sh_isoption(SH_GMACS))
		on_option(&opt,SH_GMACS);
#endif
#if SHOPT_VSH
	if(sh_isoption(SH_VI))
		on_option(&opt,SH_VI);
#endif
	sh.options = opt;
	/* Reset here-document */
	sh_heredocs_close();
	/* Reset arguments */
	if(sh.arglist)
		sh_argreset(sh.arglist,NULL);
	/* Free the old shname, but keep sh.readscript valid if it uses it */
	{
		char *oldsh = sh.shname;
		sh.shname = error_info.id = sh_strdup(sh.st.dolv[0]);
		if(sh.readscript == oldsh)
			sh.readscript = sh.shname;
		free(oldsh);
	}
	/* Reset traps and signals */
	for(sig = 0; sig <= sh.sigmax; sig++)
	{
		char *trap = sh.st.trapcom[sig];
		if(trap && trap != Empty)
			free(trap);
		sh.st.trapcom[sig] = NULL;
	}
	for(sig = SH_DEBUGTRAP; sig >= 0; sig--)
	{
		free(sh.st.trap[sig]);
		sh.st.trap[sig] = NULL;
	}
	/* keep queued signals for the new script shell; do not discard them with the old traps */
	{
		sig_atomic_t save_sigcritical = sh.sigcritical;
		sh.sigcritical |= SH_SIGDEFER;
		sh_sigreset(0);
		sh.sigcritical = save_sigcritical;
	}
	free(sh.st.filename);	/* allocated by sh_main() or a previous sh_reinit() */
	sh.st.filename = sh_strdup(sh.lastarg);
	/*
	 * Free the old $_ value. env_init() below re-imports $_ but cannot free
	 * the old value, as it is imported with NV_NOFREE. Do not free it if it
	 * points to the static last-argument buffer.
	 */
	if(sh.lastarg && !nv_isattr(L_ARGNOD,NV_NOFREE))
		free(sh.lastarg);
	sh.lastarg = NULL;
	nv_offattr(L_ARGNOD,NV_NOFREE);
	nv_delete(NULL, NULL, 0);
	job.exitval = NULL;
	sh.inpipe = sh.outpipe = NULL;
	job_clear();
	job.in_critical = 0;
	/* update $$, $PPID */
	sh.ppid = sh.current_ppid;
	sh.pid = sh.current_pid;
#if SHOPT_NAMESPACE
	if(sh.namespace)
	{
		dp=nv_dict(sh.namespace);
		if(dp==sh.var_tree)
			sh.var_tree = dtview(dp,NULL);
		nv_unset(sh.namespace,NV_RDONLY);
		sh.namespace = NULL;
	}
#endif /* SHOPT_NAMESPACE */
	/* Delete aliases */
	for(np = dtfirst(sh.alias_tree); np; np = npnext)
	{
		if((dp = sh.alias_tree)->walk)
			dp = dp->walk;	/* the dictionary in which the item was found */
		npnext = (Namval_t*)dtnext(sh.alias_tree,np);
		nv_unset(np,NV_RDONLY);
		nv_delete(np,dp,0);
	}
	/* Delete hash table entries */
	for(np = dtfirst(sh.track_tree); np; np = npnext)
	{
		if((dp = sh.track_tree)->walk)
			dp = dp->walk;	/* the dictionary in which the item was found */
		npnext = (Namval_t*)dtnext(sh.track_tree,np);
		nv_unset(np,NV_RDONLY);
		nv_delete(np,dp,0);
	}
	/* .sh.match has allocated but empty elements; free its storage before .sh is unset */
	if(nv_isarray(SH_MATCHNOD))
		nv_putsub(SH_MATCHNOD,NULL,0,ARRAY_UNDEF);
	/*
	 * Unset all variables except .sh first: type instances must be released
	 * while their type definitions still exist, as they refer to member
	 * nodes stored in the type definition block.
	 */
	for(np = dtfirst(sh.var_tree); np; np = npnext)
	{
		npnext = (Namval_t*)dtnext(sh.var_tree,np);
		if(np==DOTSHNOD)
			continue;
		if(nv_isref(np))
			nv_unref(np);
		if(nv_isarray(np))
			nv_putsub(np,NULL,0,ARRAY_UNDEF);
		nv_unset(np,NV_RDONLY);			/* also clears NV_NOFREE attr, if any */
	}
	/* Release shallow type blocks and clear method function ownership */
	nv_preparetypes();
	/* Delete functions and built-ins. Note: fun_tree has a viewpath to bltin_tree */
	for(np = dtfirst(sh.fun_tree); np; np = npnext)
	{
		if((dp = sh.fun_tree)->walk)
			dp = dp->walk;	/* the dictionary in which the item was found */
		npnext = (Namval_t*)dtnext(sh.fun_tree,np);
		if(dp==sh.bltin_tree)
		{
			if(np->nvalue)
				sh_addbuiltin(nv_name(np), np->nvalue, pointerof(1));
		}
		else if(is_afunction(np))
		{
			nv_unset(np,NV_RDONLY);
			nv_delete(np,dp,NV_FUNCTION);
		}
		else if(!np->nvflag)
		{
			/* Invalidated node left over from unsetting a function in a subshell. */
			nv_delete(np,dp,0);
		}
	}
	/* Release the type definition blocks and delete their nodes */
	nv_freetypes();
	/* Now unset .sh, which closes the type dictionary */
	nv_unset(DOTSHNOD,NV_RDONLY);
	sh.typedict = NULL;
	/* Delete all variables in a separate pass; this avoids 'no parent' errors while
	 * unsetting variables or discipline functions with dot names like .foo.bar */
	for(np = dtfirst(sh.var_tree); np; np = npnext)
	{
		if((dp = sh.var_tree)->walk)
			dp = dp->walk;	/* the dictionary in which the item was found */
		npnext = (Namval_t*)dtnext(sh.var_tree,np);
		if(np->nvfun)
			nv_savedfree(np);	/* release disciplines left after unset */
		nv_delete(np,dp,0);
	}
	/* Reset state for subshells, environment, job control, function calls and file descriptors */
	sh.subshell = sh.realsubshell = sh.comsub = sh.curenv = sh.jobenv = sh.inuse_bits = sh.fn_depth = sh.dot_depth = 0;
	sh.funtrap = NULL;
	job.inited = 0;
	sh.envlist = NULL;
	sh.last_root = NULL;
	/* Free up the dictionary trees themselves */
	freeup_tree(sh.fun_tree); /* includes sh.bltin_tree */
	freeup_tree(sh.alias_tree);
	freeup_tree(sh.track_tree);
	freeup_tree(sh.var_tree);
	if(sh.funload_loopdetect_tree)
	{
		freeup_tree(sh.funload_loopdetect_tree);
		sh.funload_loopdetect_tree = NULL;
	}
#if SHOPT_STATS
	free(sh.stats);
#endif
	/* Re-init variables, functions and built-ins */
	free(sh.bltin_cmds);
	free(sh.bltin_nodes);
	free(sh.mathnodes);
	sh_matchclose();
	free(sh.init_context);
	sh.init_context = nv_init();
	/* Trigger verification and possible re-init of $PWD (via path_pwd called from env_init) */
	if(sh.pwd)
	{
		free(sh.pwd);
		sh.pwd = NULL;
	}
	/* Re-import the environment (re-exported in exscript()) */
	if(sh_isoption(SH_POSIX))
		env_init();
	else
		env_import_attributes(env_init());
	/* Increase SHLVL */
	sh.shlvl++;
	/* call user init function, if any */
	if(sh.userinit)
		(*sh.userinit)(&sh, 1);
	sh_offstate(SH_INIT);
}

/*
 * Return default discipline function tree pointer for variables that must
 * have their standard disciplines reset when redefined as local variables
 */
Namfun_t *nv_enforcedisc(Namval_t *np)
{
	Init_t *ip = sh.init_context;
	if(np==IFSNOD) return &ip->IFS_init.hdr;
	if(np==PATHNOD) return &ip->PATH_init;
	if(np==SHELLNOD) return &ip->SHELL_init;
	if(np==FPATHNOD) return &ip->FPATH_init;
	if(np==CDPNOD) return &ip->CDPATH_init;
	if(np==SECONDS) return &ip->SECONDS_init;
	if(np==ENVNOD) return &ip->ENV_init;
	/* locale */
	if(np==LCALLNOD) return &ip->LC_ALL_init;
	if(np==LCTYPENOD) return &ip->LC_TYPE_init;
	if(np==LCMSGNOD) return &ip->LC_MSG_init;
	if(np==LCCOLLNOD) return &ip->LC_COLL_init;
	if(np==LCNUMNOD) return &ip->LC_NUM_init;
	if(np==LCTIMENOD) return &ip->LC_TIME_init;
	if(np==LANGNOD) return &ip->LANG_init;
	return NULL;
}

static const char *shdiscnames[] = { "tilde", 0};

#if SHOPT_STATS
static Namval_t *next_stat(Namval_t *np, Dt_t *root,Namfun_t *fp)
{
	struct Stats *sp = (struct Stats*)fp;
	NOT_USED(np);
	if(!root)
		sp->current = 0;
	else if(++sp->current>=sp->numnodes)
		return NULL;
	return nv_namptr(sp->nodes,sp->current);
}

static Namval_t *create_stat(Namval_t *np,const char *name,nvflag_t flag,Namfun_t *fp)
{
	struct Stats		*sp = (struct Stats*)fp;
	const char		*cp=name;
	int			i=0;
	size_t			j;
	ptrdiff_t		n;
	Namval_t		*nq = NULL;
	NOT_USED(flag);
	if(!name)
		return SH_STATS;
	while((i=*cp++) && i != '=' && i != '+' && i!='[');
	n = (cp-1)-name;
	for(j=0; j < sp->numnodes; j++)
	{
		nq = nv_namptr(sp->nodes,j);
		if((n==0||strncmp(name,nq->nvname,(size_t)n)==0) && nq->nvname[n]==0)
			goto found;
	}
	nq = NULL;
found:
	if(nq)
	{
		fp->last = (char*)&name[n];
		sh.last_table = SH_STATS;
	}
	else
	{
		errormsg(SH_DICT,ERROR_exit(1),e_notelem,n,name,nv_name(np));
		UNREACHABLE();
	}
	return nq;
}

static char *name_stat(Namval_t *np, Namfun_t *fp)
{
	NOT_USED(fp);
	sfprintf(sh.strbuf,".sh.stats.%s",np->nvname);
	return sh_struse(sh.strbuf);
}

static const Namdisc_t stat_child_disc =
{
	.namef = name_stat
};

static Namfun_t stat_child_fun =
{
	.disc = &stat_child_disc, .namflags = NAMFUN_NOFREE, .dsize = sizeof(Namfun_t)
};

static void stat_init(void)
{
	size_t		i,nstat = STAT_SUBSHELL+1;
	size_t		extrasize = nstat*(sizeof(int)+NV_MINSZ);
	struct Stats	*sp;
	Namval_t	*np;
	if(stat_original)
	{
		free(stat_original);
		stat_original = NULL;
	}
	sp = sh_newof(0,struct Stats,1,extrasize);
	stat_original = sp;
	sp->numnodes = nstat;
	sp->nodes = (char*)(sp+1);
	sh.stats = (int*)sh_calloc(sizeof(int),nstat);
	for(i=0; i < nstat; i++)
	{
		np = nv_namptr(sp->nodes,i);
		np->nvfun = &stat_child_fun;
		np->nvname = (char*)shtab_stats[i].sh_name;
		nv_onattr(np,NV_RDONLY|NV_MINIMAL|NV_NOFREE|NV_INTEGER);
		nv_setsize(np,10);
		np->nvalue = &sh.stats[i];
	}
	sp->hdr.dsize = sizeof(struct Stats) + extrasize;
	sp->hdr.disc = &stat_disc;
	nv_stack(SH_STATS,&sp->hdr);
	sp->hdr.namflags = NAMFUN_NOFREE;
	nv_setvtree(SH_STATS);
}
#endif /* SHOPT_STATS */

/*
 * Initialize the shell name and alias table
 */
static Init_t *nv_init(void)
{
	Sfdouble_t d=0;
	Init_t *ip = sh_newof(0,Init_t,1,0);
	sh.var_base = sh.var_tree = sh_inittree(shtab_variables);
	SHLVL->nvalue = &sh.shlvl;
	ip->IFS_init.hdr.disc = &IFS_disc;
	ip->PATH_init.disc = &RESTRICTED_disc;
	ip->PATH_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->FPATH_init.disc = &RESTRICTED_disc;
	ip->FPATH_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->CDPATH_init.disc = &CDPATH_disc;
	ip->CDPATH_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->SHELL_init.disc = &RESTRICTED_disc;
	ip->SHELL_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->ENV_init.disc = &RESTRICTED_disc;
	ip->ENV_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
#if SHOPT_VSH || SHOPT_ESH
	ip->VISUAL_init.disc = &EDITOR_disc;
	ip->VISUAL_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->EDITOR_init.disc = &EDITOR_disc;
	ip->EDITOR_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
#endif
	ip->HISTFILE_init.disc = &HISTFILE_disc;
	ip->HISTFILE_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->HISTSIZE_init.disc = &HISTFILE_disc;
	ip->HISTSIZE_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->OPTINDEX_init.disc = &OPTINDEX_disc;
	ip->OPTINDEX_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->SECONDS_init.disc = &SECONDS_disc;
	ip->SECONDS_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->RAND_init.hdr.disc = &RAND_disc;
	ip->RAND_init.hdr.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->SH_MATCH_init.hdr.disc = &SH_MATCH_disc;
	ip->SH_MATCH_init.hdr.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->SH_MATH_init.disc = &SH_MATH_disc;
	ip->SH_MATH_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->SH_VERSION_init.disc = &SH_VERSION_disc;
	ip->SH_VERSION_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->LINENO_init.disc = &LINENO_disc;
	ip->LINENO_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->L_ARG_init.disc = &L_ARG_disc;
	ip->L_ARG_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->LC_TYPE_init.disc = &LC_disc;
	ip->LC_TYPE_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->LC_TIME_init.disc = &LC_disc;
	ip->LC_TIME_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->LC_NUM_init.disc = &LC_disc;
	ip->LC_NUM_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->LC_COLL_init.disc = &LC_disc;
	ip->LC_COLL_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->LC_MSG_init.disc = &LC_disc;
	ip->LC_MSG_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->LC_ALL_init.disc = &LC_disc;
	ip->LC_ALL_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	ip->LANG_init.disc = &LC_disc;
	ip->LANG_init.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	nv_stack(IFSNOD, &ip->IFS_init.hdr);
	ip->IFS_init.hdr.namflags = NAMFUN_NOFREE|NAMFUN_PREDEF;
	nv_stack(PATHNOD, &ip->PATH_init);
	nv_stack(FPATHNOD, &ip->FPATH_init);
	nv_stack(CDPNOD, &ip->CDPATH_init);
	nv_stack(SHELLNOD, &ip->SHELL_init);
	nv_stack(ENVNOD, &ip->ENV_init);
#if SHOPT_VSH || SHOPT_ESH
	nv_stack(VISINOD, &ip->VISUAL_init);
	nv_stack(EDITNOD, &ip->EDITOR_init);
#endif
	nv_stack(HISTFILE, &ip->HISTFILE_init);
	nv_stack(HISTSIZE, &ip->HISTSIZE_init);
	nv_stack(OPTINDNOD, &ip->OPTINDEX_init);
	nv_stack(SECONDS, &ip->SECONDS_init);
	nv_stack(L_ARGNOD, &ip->L_ARG_init);
	nv_putval(SECONDS, (char*)&d, NV_DOUBLE);
	nv_stack(RANDNOD, &ip->RAND_init.hdr);
	nv_putval(RANDNOD, (char*)&d, NV_DOUBLE);
	sh_invalidate_rand_seed();
	nv_stack(LINENO, &ip->LINENO_init);
	SH_MATCHNOD->nvfun =  &ip->SH_MATCH_init.hdr;
	nv_putsub(SH_MATCHNOD,NULL,10,0);
	nv_stack(SH_MATHNOD, &ip->SH_MATH_init);
	nv_stack(SH_VERSIONNOD, &ip->SH_VERSION_init);
	nv_stack(LCTYPENOD, &ip->LC_TYPE_init);
	nv_stack(LCALLNOD, &ip->LC_ALL_init);
	nv_stack(LCMSGNOD, &ip->LC_MSG_init);
	nv_stack(LCCOLLNOD, &ip->LC_COLL_init);
	nv_stack(LCNUMNOD, &ip->LC_NUM_init);
	nv_stack(LCTIMENOD, &ip->LC_TIME_init);
	nv_stack(LANGNOD, &ip->LANG_init);
	PPIDNOD->nvalue = &sh.ppid;
	SH_PIDNOD->nvalue = &sh.current_pid;
	SH_PPIDNOD->nvalue = &sh.current_ppid;
	SH_SUBSHELLNOD->nvalue = &sh.realsubshell;
	TMOUTNOD->nvalue = &sh.st.tmout;
	MCHKNOD->nvalue = &sh_mailchk;
	OPTINDNOD->nvalue = &sh.st.optindex;
	SH_LEVELNOD->nvalue = &sh.level;
	sh.alias_tree = dtopen(&_Nvdisc,Dtoset);
	sh.track_tree = dtopen(&_Nvdisc,Dtset);
	sh.bltin_tree = sh_inittree((const struct shtable2*)shtab_builtins);
	sh.fun_base = sh.fun_tree = dtopen(&_Nvdisc,Dtoset);
	dtview(sh.fun_tree,sh.bltin_tree);
	nv_mount(DOTSHNOD, "type", sh.typedict=dtopen(&_Nvdisc,Dtoset));
	nv_adddisc(DOTSHNOD, shdiscnames, NULL);
	DOTSHNOD->nvalue = Empty;
	nv_onattr(DOTSHNOD,NV_RDONLY);
	SH_LINENO->nvalue = &sh.st.lineno;
	/* init KSH_VERSION as a nameref to .sh.version */
	{
		struct Namref *nrp;
		VERSIONNOD->nvalue = nrp = sh_newof(0,struct Namref,1,0);
	        nrp->np = SH_VERSIONNOD;
	        nrp->root = nv_dict(DOTSHNOD);
	        nrp->table = DOTSHNOD;
		nv_onattr(VERSIONNOD,NV_REF);
	}
	math_init();
#if SHOPT_STATS
	stat_init();
#endif
	return ip;
}

/*
 * initialize name-value pairs
 */
Dt_t *sh_inittree(const struct shtable2 *name_vals)
{
	Namval_t *np;
	const struct shtable2 *tp;
	size_t n = 0;
	Dt_t *treep;
	Dt_t *base_treep, *dict = NULL;
	for(tp=name_vals;*tp->sh_name;tp++)
		n++;
	np = (Namval_t*)sh_calloc(n,sizeof(Namval_t));
	if(name_vals==shtab_variables)
	{
		sh.bltin_nodes = np;
		nvars = n;
	}
	else if(name_vals==(const struct shtable2*)shtab_builtins)
	{
		sh.bltin_cmds = np;
		ncmds = n;
	}
	base_treep = treep = dtopen(&_Nvdisc,Dtoset);
	for(tp=name_vals;*tp->sh_name;tp++,np++)
	{
		if((np->nvname = (char*)strrchr(tp->sh_name,'.')) && np->nvname!=((char*)tp->sh_name))
			np->nvname++;
		else
		{
			np->nvname = (char*)tp->sh_name;
			treep = base_treep;
		}
		np->nvmeta = NULL;
		if(name_vals==(const struct shtable2*)shtab_builtins)
			np->nvalue = ((struct shtable3*)tp)->sh_value;
		else
			np->nvalue = (void*)tp->sh_value;
		nv_setattr(np,tp->sh_number);
		if(nv_isattr(np,NV_TABLE))
			nv_mount(np,NULL,dict=dtopen(&_Nvdisc,Dtoset));
		if(nv_isattr(np,NV_INTEGER))
			nv_setsize(np,10);
		else
			nv_setsize(np,0);
		dtinsert(treep,np);
		if(nv_istable(np))
			treep = dict;
	}
	return treep;
}

/* for env_init: performance-optimized check for "LANG=" || "LC_ALL=" || "LC_CTYPE=" */
static inline int is_ctype_var(char *cp)
{
	return cp[0]=='L' &&
		((cp[1]=='A' && cp[2]=='N' && cp[3]=='G' && cp[4]=='=') ||
		 (cp[1]=='C' && cp[2]=='_' &&
		  ((cp[3]=='A' && cp[4]=='L' && cp[5]=='L' && cp[6]=='=') ||
		   (cp[3]=='C' && cp[4]=='T' && cp[5]=='Y' && cp[6]=='P' && cp[7]=='E' && cp[8]=='='))));
}

/* for env_init: import one env var */
static void import1var(char *cp, size_t *save_env_n_ptr)
{
	size_t	n;
	if(nv_open(cp,sh.var_tree,NV_EXPORT|NV_IDENT|NV_ASSIGN|NV_NOFAIL))
		return;
	/*
	 * The shell assignment via nv_open() failed, so we cannot import this
	 * env var (invalid name); save it for sh_envgen() to pass it on to
	 * child processes. Re-do this after forking, as the locale may change.
	 */
	n = *save_env_n_ptr + 1;
	sh.save_env = sh_realloc(sh.save_env, n * sizeof(char*));
	sh.save_env[n - 1] = cp;
	*save_env_n_ptr = n;
}

/*
 * read in the process environment and set up name-value pairs
 * skip over items that are not name-value pairs
 *
 * Returns pointer to A__z env var from which to import attributes, or 0.
 */
static char *env_init(void)
{
	char		*cp;
	char		**ep=environ;
	char		*next = 0;	/* pointer to A__z env var */
	size_t		save_env_n = 0;
	if(ep)
	{
		/* Import LC_ALL/LANG/LC_CTYPE first; the check for valid varname depends on the locale being set. */
		while(cp = *ep++)
			if(is_ctype_var(cp))
				import1var(cp, &save_env_n);
		ep = environ;
		while(cp = *ep++)
		{
			/* The magic A__z env var is an invention of ksh88. See e_envmarker[]. */
			if(*cp=='A' && cp[1]=='_' && cp[2]=='_' && cp[3]=='z' && cp[4]=='=')
				next = cp + 4;
			else if(is_ctype_var(cp) || strncmp(cp,"KSH_VERSION=",12)==0)
				continue;
			import1var(cp, &save_env_n);
		}
	}
	if(save_env_n==0 && sh.save_env)
	{
		free(sh.save_env);
		sh.save_env = NULL;
	}
	sh.save_env_n = save_env_n;
	path_pwd();
	if((cp = nv_getval(SHELLNOD)) && (sh_type(cp)&SH_TYPE_RESTRICTED))
		sh_onoption(SH_RESTRICTED); /* restricted shell */
	if(!ENVNOD->nvalue)
	{
		sfprintf(sh.strbuf,"%s/.kshrc",nv_getval(HOME));
		nv_putval(ENVNOD,sh_struse(sh.strbuf),NV_RDONLY);
	}
	return next;
}

/*
 * Import variable attributes from magic A__z env var pointed to by 'next'.
 * If next == 0, this function does nothing.
 */
static void env_import_attributes(char *next)
{
	char		*cp;
	Namval_t	*np;
	while(cp=next)
	{
		if(next = strchr(++cp,'='))
			*next = 0;
		np = nv_search(cp+2,sh.var_tree,NV_ADD);
		if(np!=SHLVL && nv_isattr(np,NV_EXPORT))
		{
			nvflag_t flag = *(unsigned char*)cp-' ';
			ssize_t size = *(unsigned char*)(cp+1)-' ';
			if((flag&NV_INTEGER) && size==0)
			{
				/* check for floating */
				char *dp, *val = nv_getval(np);
				strtol(val,&dp,10);
				if(*dp==sh.radixpoint || *dp=='e' || *dp=='E')
				{
					char *lp;
					flag |= NV_DOUBLE;
					if(*dp==sh.radixpoint)
					{
						strtol(dp+1,&lp,10);
						if(*lp)
							dp = lp;
					}
					if(*dp && *dp!=sh.radixpoint)
					{
						flag |= NV_EXPNOTE;
						size = dp-val;
					}
					else
						size = (ssize_t)strlen(dp);
					size--;
				}
			}
			flag &= ~NV_RDONLY;	/* refuse to import readonly attribute */
			if(!flag)
				continue;
			nv_newattr(np,flag|NV_EXPORT,size);
		}
	}
	return;
}

/*
 * libshell compatibility functions
 * (libshell programs do not get the macros)
 */
#define BYPASS_MACRO

uint64_t sh_isoption BYPASS_MACRO (uint64_t opt)
{
	return sh_isoption(opt);
}

uint64_t sh_onoption BYPASS_MACRO (uint64_t opt)
{
	return sh_onoption(opt);
}

uint64_t sh_offoption BYPASS_MACRO (uint64_t opt)
{
	return sh_offoption(opt);
}

void	sh_sigcheck BYPASS_MACRO (void)
{
	sh_sigcheck();
}

/*
 * This code is for character mapped variables with wctrans()
 */
struct Mapchar
{
	Namfun_t	hdr;
	const char	*name;
	wctrans_t	trans;
	int		lctype;
};

static void put_trans(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	struct Mapchar *mp = (struct Mapchar*)fp;
	int c;
	ptrdiff_t offset = stktell(sh.stk), off = offset;
	if(val)
	{
		if(mp->lctype!=lctype)
		{
			mp->lctype = lctype;
			mp->trans = wctrans(mp->name);
		}
		if(!mp->trans || (flags&NV_INTEGER))
			goto skip;
		while(c = mbchar(val))
		{
			c = (int)towctrans((wint_t)c,mp->trans);
			stkseek(sh.stk,off+c);
			stkseek(sh.stk,off);
			c  = mbconv(stkptr(sh.stk,off),c);
			off += c;
			stkseek(sh.stk,off);
		}
		sfputc(sh.stk,0);
		val = stkptr(sh.stk,offset);
	}
	else
	{
		nv_putv(np,val,flags,fp);
		nv_disc(np,fp,NV_POP);
		if(!(fp->namflags & NAMFUN_NOFREE))
			free(fp);
		stkseek(sh.stk,offset);
		return;
	}
skip:
	nv_putv(np,val,flags,fp);
	stkseek(sh.stk,offset);
}

static const Namdisc_t TRANS_disc      = {  .dsize = sizeof(struct Mapchar), .putval = put_trans };

Namfun_t	*nv_mapchar(Namval_t *np,const char *name)
{
	wctrans_t	trans = name?wctrans(name):0;
	struct Mapchar	*mp = NULL;
	int		low;
	size_t		n=0;
	if(np)
		mp = (struct Mapchar*)nv_hasdisc(np,&TRANS_disc);
	if(!name)
		return mp ? (Namfun_t*)mp->name : NULL;
	if(!trans)
		return NULL;
	if(!np)
		return ((Namfun_t*)1);  /* non-dereferenceable non-NULL result to use as boolean true */
	if((low=strcmp(name,e_tolower)) && strcmp(name,e_toupper))
		n += strlen(name)+1;
	if(mp)
	{
		if(strcmp(name,mp->name)==0)
			return &mp->hdr;
		nv_disc(np,&mp->hdr,NV_POP);
		if(!(mp->hdr.namflags & NAMFUN_NOFREE))
			free(mp);
	}
	mp = sh_newof(0,struct Mapchar,1,n);
	mp->trans = trans;
	mp->lctype = lctype;
	if(low==0)
		mp->name = e_tolower;
	else if(n==0)
		mp->name = e_toupper;
	else
	{
		mp->name = (char*)(mp+1);
		strcpy((char*)mp->name,name);
	}
	mp->hdr.disc =  &TRANS_disc;
	return &mp->hdr;
}
