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
*                  Lev Kujawski <int21h@mailbox.org>                   *
*                                                                      *
***********************************************************************/
/*
 * sleep [-s] duration
 *
 *   David Korn
 *   AT&T Labs
 *
 */

#include	"FEATURE/options"
#include	"defs.h"
#include	<tmx.h>
#include	<ast_float.h>
#include	"builtins.h"
#include	"FEATURE/time"
#include	"FEATURE/poll"

static int	run_traps;

#if __APPLE__ && __MACH__
/*
 * Bug in macOS: if sleep is invoked from the interactive command line and then suspended (^Z),
 * the forked ksh process freezes in the nanosleep(2) or pause(2) function in libsystem_c.dylib.
 * As a workaround, make it impossible to suspend sleep in that case, by ignoring SIGTSTP.
 */
#define WORKAROUND_START()	do { \
	if (sh_isstate(SH_INTERACTIVE)) \
		signal(SIGTSTP,SIG_IGN); \
} while(0)
#define WORKAROUND_END()	do { \
	if (sh_isstate(SH_INTERACTIVE) && !(sh.sigflag[SIGTSTP] & SH_SIGOFF)) \
		signal(SIGTSTP,sh_fault); \
} while(0)
#else
#define	WORKAROUND_START()	do { } while(0)
#define WORKAROUND_END()	do { } while(0)
#endif /* __APPLE__ && __MACH__ */

int	b_sleep(int argc,char *argv[],Shbltin_t *context)
{
	char *cp;
	Sfdouble_t d=0;
	int sflag=0;
	char *last;
	NOT_USED(context);
	if(!(sh.sigflag[SIGALRM]&(SH_SIGFAULT|SH_SIGOFF)))
		sh_sigtrap(SIGALRM);
	while((argc = optget(argv,sh_optsleep))) switch(argc)
	{
		case 's':
			sflag=1;
			break;
		case ':':
			errormsg(SH_DICT,2, "%s", opt_info.arg);
			break;
		case '?':
			return optselfdoc();
	}
	if(error_info.errors)
	{
		errormsg(SH_DICT, ERROR_usage(2), "%s", optusage(NULL));
		UNREACHABLE();
	}
	argv += opt_info.index;
	if(cp = *argv)
	{
		d = strtold(cp, &last);
		if(isnan(d))
			last = cp;  /* trigger error */
		if(*last)
		{
			Time_t now,ns;
			char* pp;
			now = TMX_NOW;
			ns = 0;
			if(*cp == 'P' || *cp == 'p')
				ns = tmxdate(cp, &last, now);
			else if(*last=='.' && sh.radixpoint!='.' && d==(unsigned long)d)
			{
				*(pp=last) = sh.radixpoint;
				if(!strchr(cp,'.'))
					d = strtold(cp,&last);
				*pp = '.';
				if(*last==0)
					goto skip;
			}
			else if(*last!='.' && *last!=sh.radixpoint)
			{
				if(pp = sfprints("exact %s", cp))
					ns = tmxdate(pp, &last, now);
				if(*last && (pp = sfprints("p%s", cp)))
					ns = tmxdate(pp, &last, now);
			}
			if(*last)
			{
				errormsg(SH_DICT,ERROR_exit(1),e_number,*argv);
				UNREACHABLE();
			}
			d = ns - now;
			d /= TMX_RESOLUTION;
		}
skip:
		if(argv[1])
		{
			errormsg(SH_DICT,ERROR_exit(1),e_oneoperand);
			UNREACHABLE();
		}
	}
	else if(!sflag)
	{
		errormsg(SH_DICT,ERROR_exit(1),e_oneoperand);
		UNREACHABLE();
	}
	if(sflag && d==0)
		d = INFINITY;  /* 'sleep -s' waits until a signal is sent */
	run_traps = 1;
	sh_delay(d,sflag);
	run_traps = 0;
	return 0;
}

/*
 * Delay execution for time <t>.
 * If sflag==1, stop sleeping when any signal is received
 * (such as SIGWINCH in an interactive shell).
 */
void sh_delay(Sfdouble_t t, int sflag)
{
	const int infinity = isinf(t);
	uint32_t n;
	Tv_t ts, tx;
	if (!infinity)
	{
		if(t > UINT_MAX || t < 0)
		{
			errormsg(SH_DICT,ERROR_exit(1),t<0?e_negative_flt:e_outofrange_flt,sizeof(t),t);
			UNREACHABLE();
		}
		n = (uint32_t)t;
		ts.tv_sec = n;
		ts.tv_nsec = 1000000000 * (t - (Sfdouble_t)n);
	}
	sflag = !!sflag;  /* guarantee 0 or 1 */
	while(1)
	{
		int r;
		int	sliced = 0;
		int	pending;
		/* to avoid a potential hang, check signals before sleeping */
		if ((sh.trapnote & SH_SIGTRAP) || sflag == 2)
			return;
		if (sflag == 1 && (sh.trapnote & SH_SIGPENDING))
			sflag = 2;	/* a signal arrived since the last slice; stop after processing it below */
		sh_sigcheck();
		if ((sh.trapnote & SH_SIGTRAP) || sflag == 2)
			return;
		if (run_traps && (sh.trapnote & SH_SIGTRAPBITS))
			sh_chktrap();
		if (run_traps && (sh.trapnote & SH_SIGALRM))
			sh_timetraps();
		WORKAROUND_START();
		if (infinity)
		{
			sigset_t mask, oldmask;
			/*
			 * Block all signals and re-check before waiting with
			 * sigsuspend(), so that a signal arriving between the
			 * check above and the wait is not lost, which would
			 * leave pause() sleeping until the next signal arrives.
			 * sigsuspend() atomically restores the saved mask.
			 */
			sigfillset(&mask);
			sigprocmask(SIG_BLOCK,&mask,&oldmask);
			if ((sh.trapnote & (SH_SIGTRAP|SH_SIGPENDING)) || sflag == 2)
				r = -1;	/* a signal already arrived; do not wait */
			else
				r = sigsuspend(&oldmask);
			sigprocmask(SIG_SETMASK,&oldmask,NULL);
		}
		else
		{
			Tv_t slice = ts;
			/*
			 * 'sleep -s' finite: sleep in slices of at most .1s so a
			 * signal arriving before a slice is not lost until the
			 * full duration expires; plain sleep is not sliced.
			 */
			if (sflag == 1 && (slice.tv_sec > 0 || slice.tv_nsec > 100000000))
			{
				sliced = 1;
				slice.tv_sec = 0;
				slice.tv_nsec = 100000000;
			}
			r = tvsleep(&slice, &tx);
			if (r == 0 && sliced)
			{
				/* the whole slice elapsed; subtract it from the remainder */
				if (ts.tv_nsec < 100000000)
				{
					ts.tv_nsec += 1000000000;
					ts.tv_sec--;
				}
				ts.tv_nsec -= 100000000;
			}
			else
				ts = tx;
		}
		WORKAROUND_END();
		if (r >= 0 && !sliced)
			return;
		pending = (sh.trapnote & SH_SIGPENDING);
		sh_sigcheck();
		/*
		 * Any signal pending at a slice boundary is the wakeup, even
		 * one needing no trap action (e.g. SIGCONT sets no trap bits).
		 */
		if (sflag == 1 && (r < 0 || pending || (sh.trapnote & (SH_SIGTRAP|SH_SIGPENDING))))
			sflag = 2;
	}
}
