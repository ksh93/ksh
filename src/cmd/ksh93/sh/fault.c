/***********************************************************************
*                                                                      *
*               This software is part of the ast package               *
*          Copyright (c) 1982-2014 AT&T Intellectual Property          *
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
*                                                                      *
***********************************************************************/
/*
 * Fault handling routines
 *
 *   David Korn
 *   AT&T Labs
 *
 */

#include	"FEATURE/options"
#include	"defs.h"
#include	<fcin.h>
#include	"io.h"
#include	"history.h"
#include	"shlex.h"
#include	"variables.h"
#include	"jobs.h"
#include	"path.h"
#include	"builtins.h"
#include	"ulimit.h"

#define abortsig(sig)	(sig==SIGABRT || sig==SIGBUS || sig==SIGILL || sig==SIGSEGV)

static char	indone;

#define SIGQSIZE		SH_TRAP
static volatile sig_atomic_t	sigq[SIGQSIZE];
static volatile sig_atomic_t	sigqhead, sigqtail;
static volatile sig_atomic_t	sigqpend[SIGQSIZE];
static volatile sig_atomic_t	sigprocessing;

static void	sh_fault_action(int);

/*
 * Record a signal in the queue. Must be async-signal-safe: it's called
 * from the signal handler and from normal context (e.g. sh_subshell()).
 */
void sh_sigqueue(int sig)
{
	int next;
	if (sig <= 0 || sig >= SIGQSIZE)
		return;
	sh.trapnote |= SH_SIGPENDING;
	if (sigqpend[sig])
		return;
	next = ((int)sigqtail+1) % SIGQSIZE;
	if (next != (int)sigqhead)
	{
		sigq[sigqtail] = sig;
		sigqtail = next;
	}
	sigqpend[sig] = 1;
}

/*
 * Discard any signal that is still queued for processing. This is used in
 * a child process that is forked from a virtual subshell: a queued signal
 * was delivered to the parent process before the fork, so the parent will
 * run its action once it has left the subshell. If this child ran it too,
 * it would be terminated and the rest of the subshell's output would be
 * lost; see sigdefer_subshell().
 */
void sh_sigdiscard(void)
{
	int sig;
	sh.trapnote &= ~SH_SIGPENDING;
	sigqhead = sigqtail = 0;
	/* avoid memset below; not compatible with volatile access */
	for (sig = 1; sig < SIGQSIZE; sig++)
		sigqpend[sig] = 0;
}

/*
 * Return nonzero if a caller trap table in the sh.funtrap chain has a
 * non-empty trap for signal <sig>. Those tables can be used by ksh function
 * and subshell scopes to check the traps the caller has set, even after
 * resetting the traps in their own scope.
 */
static int sigcallertrap(int sig)
{
	struct funtrap	*fp;
	char		*trap;
	for (fp = sh.funtrap; fp; fp = fp->prev)
		if (fp->trapcom && sig < fp->max && (trap = fp->trapcom[sig]))
			return *trap != 0;
	return 0;
}

/*
 * A signal trapped in the environment that started a subshell must not
 * interrupt that subshell; the virtual subshell must terminate before the
 * parent's trap action is executed, otherwise its result or a discipline
 * function's value can be lost. Neither a ksh function nor a subshell
 * inherits the caller's traps, so also check the caller trap tables in the
 * sh.funtrap chain. Leave the signal queued until sh_subshell() exits.
 */
static int sigdefer_subshell(int sig)
{
	char	*trap;
	if (sig <= 0 || sig >= SH_TRAP || !sh.subshell)
		return 0;
	/*
	 * A shared-state ${ ...; } subshell does not reset the traps it
	 * inherits, so its current trap table is still the caller's.
	 */
	if(sh.subshare && sh.st.trapcom && (trap = sh.st.trapcom[sig]))
		return *trap != 0;
	/* this subshell reset the traps it inherited; look in its caller's table(s) */
	return sigcallertrap(sig);
}

/*
 * Return nonzero if the libcmd built-in that is currently running asked
 * to be notified of signals (Shbltin_t.notify, set by cmdinit(3) for
 * ERROR_NOTIFY) and signal <sig> would interrupt it. These built-ins
 * simply poll the Shbltin_t.sigset flag via the sh_checksig() macro, so
 * the sigset flag must be set from the isgnal handler.
 *
 * Assumes: sig > 0 && sig < SIGQSIZE
 */
static int siginterrupt_builtin(int sig)
{
	char	*trap;
	int	flag;
	if (!sh.bltinfun)
		return 0;
	/* Ctrl+C interrupts the built-in even if SIGINT is trapped */
	if (sig==SIGINT && !sh_isstate(SH_FORKED))
		return 1;
	if (sh.st.trapcom && (trap = sh.st.trapcom[sig]) && *trap)
		return 0;
	if (!sh.sigflag || sig > sh.sigmax)
		return 0;
	flag = sh.sigflag[sig] & ~SH_SIGOFF;
	return !(flag & (SH_SIGIGNORE | SH_SIGDONE));
}

/*
 * Return nonzero if signal <sig> has to be held back until the running
 * notified built-in terminates, so that its trap action does not run inside it.
 *
 * Assumes: sig > 0 && sig < SIGQSIZE
 */
static int sigdefer_builtin(int sig)
{
	char	*trap;
	if (!sh.bltinfun || sh.bltinfun==b_wait || sh.bltinfun==b_read)
		return 0;
	/*
	 * Built-ins initialised with ERROR_NOTIFY poll Shbltin_t.sigset, which the
	 * handler sets directly; defer the queued signal until the built-in terminates.
	 */
	if (siginterrupt_builtin(sig))
		return sh.bltindata.notify != 0;
	return sh.st.trapcom && (trap = sh.st.trapcom[sig]) && *trap;
}

/*
 * sh_fault is the main signal handler for almost all signals in ksh.
 * Record a signal for later processing. For asynchronous signal safety,
 * only plain sig_atomic_t stores and reads are performed here, except
 * for fatal signals and SIGFPE where processing it here is inevitable.
 */
void	sh_fault(int sig)
{
	int save_errno = errno;
	int fatal = abortsig(sig);
	if (fatal && !(sh.sigflag && sh.st.trapcom && sig < SH_TRAP && sh.st.trapcom[sig]))
	{
		/*
		 * A fatal signal must not be deferred indefinitely. Since there is no
		 * trap, restore the default disposition and let the kernel terminate
		 * the shell as it normally would; this also preserves a useful core dump.
		 */
		signal(sig,SIG_DFL);
		kill(sh.current_pid, sig);
		goto done;
	}
	if (fatal || sig==SIGFPE)
	{
		/*
		 * If there is a trap for a fatal signal, it has to run now, safe or not.
		 * For SIGFPE we must always make sh_fault_action longjmp out of the condition.
		 * The instructions generating these synchronous faults are retried as soon as
		 * this handler returns, so deferring them would put the shell in an infinite loop.
		 */
		sigprocessing = 1;
		sh_fault_action(sig);
		sigprocessing = 0;
		goto done;
	}
	if (sig > 0 && sig < SIGQSIZE)
	{
		if (siginterrupt_builtin(sig))
			sh.bltindata.sigset = 1;
		if ((sh.sigcritical & SH_SIGDEFER) && sh.sigflag && !(sh.sigflag[sig]&SH_SIGIGNORE))
			sh.sigcritical |= SH_SIGDEFERHIT;
		sh_sigqueue(sig);
	}
done:
	/*
	 * Always restore errno, because this code is run during signal handling which may interrupt loops like:
	 *	while((fd = open(path, flags, mode)) < 0)
	 *		if(errno!=EINTR)
	 *			<throw error>;
	 * otherwise that may fail if a signal is caught between the open() call and the errno!=EINTR check.
	 */
	errno = save_errno;
}

/*
 * Process signals recorded by sh_fault(). This runs in normal (non-signal)
 * context, so it is safe to call the heavyweight machinery below.
 *
 * Assumes: sh.trapnote & SH_SIGPENDING
 */
void sh_sigprocess(void)
{
	int sig, save_errno;
	if (sigprocessing || (sh.sigcritical & SH_SIGDEFER))
		return;
	/* consume the flag before processing; a new signal makes it sticky */
	sigprocessing = 1;
	sh.trapnote &= ~SH_SIGPENDING;
	while (!(sh.sigcritical & SH_SIGDEFER))
	{
		if (sigqhead != sigqtail)
		{
			sig = (int)sigq[sigqhead];
			sigqhead = (sigqhead+1) % SIGQSIZE;
		}
		else
		{
			for (sig = 1; sig < SIGQSIZE; sig++)
				if (sigqpend[sig])
					break;
			if (sig >= SIGQSIZE)
				break;
		}
		if (sigdefer_builtin(sig) || sigdefer_subshell(sig))
		{
			sh.trapnote |= SH_SIGPENDING;
			break;
		}
		sigqpend[sig] = 0;
		save_errno = errno;
		sh_fault_action(sig);
		errno = save_errno;
	}
	/* a trap action may have entered a critical region */
	if (sh.sigcritical & SH_SIGDEFER)
		sh.trapnote |= SH_SIGPENDING;
	sigprocessing = 0;
}

/*
 * The old sh_fault signal handler. This is now only called from normal context
 * (sh_sigprocess), except for fatal signals handled by new sh_fault() and for
 * SIGFPE, which are synchronous and would be retried if the handler returned.
 */
static void sh_fault_action(int sig)
{
	int 		flag=0;
	char		*trap;
	struct checkpt	*pp = (struct checkpt*)sh.jmplist;
	int		action=0;
#ifdef SIGWINCH
	if(sig==SIGWINCH)
		sh_winsize(0);
#endif  /* SIGWINCH */
	trap = sh.st.trapcom[sig];
	if(sig==SIGALRM && sh.bltinfun==b_sleep)
	{
		if(trap && *trap)
		{
			sh.trapnote |= SH_SIGTRAP;
			sh.sigflag[sig] |= SH_SIGTRAP;
		}
		goto done;
	}
	if(sh.subshell && !sh.subshare && trap && sig!=SIGINT && sig!=SIGQUIT
#ifdef SIGWINCH
	&& sig!=SIGWINCH
#endif
	&& sig!=SIGCONT)
	{
		sh.exitval = SH_EXITSIG|sig;
		sh_subfork();
		sh.exitval = 0;
		goto done;
	}
	/* handle ignored signals */
	if(trap && *trap==0)
		goto done;
	flag = sh.sigflag[sig]&~SH_SIGOFF;
	if(!trap)
	{
		if(flag&SH_SIGIGNORE)
		{
			if(sh.subshell)
				sh.ignsig = (unsigned char)sig;
			sigrelease(sig);
			goto done;
		}
		if(flag&SH_SIGDONE)
		{
			if((flag&SH_SIGINTERACTIVE) && sh_isstate(SH_INTERACTIVE) && !sh_isstate(SH_FORKED))
			{
				/* check for TERM signal between fork/exec */
				if(sig==SIGTERM && job.in_critical)
					sh.trapnote |= SH_SIGTERM;
				goto done;
			}
			sh.lastsig = (unsigned char)sig;
			sigrelease(sig);
			if(pp->mode != SH_JMPSUB)
			{
				/*
				 * A trap condition that the current scope does not catch terminates that scope (a ksh
				 * function terminates) and is passed on to the caller, which runs its own trap for
				 * it (see sh_funscope()). This applies to an interactive shell as well, but only
				 * if a caller trap table really holds a trap for this signal; otherwise the shell
				 * itself must execute the default signal action, which for most signals is 'exit'.
				 */
				if(pp->mode < SH_JMPSUB && (!sh_isstate(SH_INTERACTIVE) || (sh.fn_depth && sigcallertrap(sig))))
					pp->mode = sh.subshell?SH_JMPSUB:SH_JMPFUN;
				else
					pp->mode = SH_JMPEXIT;
			}
			if(sh.subshell)
				sh_exit(SH_EXITSIG);
			if(abortsig(sig))
				sh_done(sig);
			/* mark signal and continue */
			sh.trapnote |= SH_SIGSET;
			if(sig <= sh.sigmax)
				sh.sigflag[sig] |= SH_SIGSET;
			goto done;
		}
	}
	/* make sure ^Z is handled correctly after interrupt */
	if(sig==SIGINT && sh_isstate(SH_INTERACTIVE))
		signal(SIGTSTP, sh.sigflag[SIGTSTP]&SH_SIGOFF ? SIG_IGN : sh_fault);
	errno = 0;
	if(pp->mode==SH_JMPCMD || (pp->mode==1 && sh.bltinfun) && !(flag&SH_SIGIGNORE))
		sh.lastsig = (unsigned char)sig;
	if(trap)
	{
		/*
		 * propagate signal to foreground group
		 */
		if(sig==SIGHUP && job.curpgid)
			killpg(job.curpgid,SIGHUP);
		flag = SH_SIGTRAP;
	}
	else
	{
		sh.lastsig = (unsigned char)sig;
		flag = SH_SIGSET;
		if(sig==SIGTSTP && pp->mode==SH_JMPCMD)
		{
			if(sh_isstate(SH_STOPOK))
			{
				sh.trapnote |= SH_SIGTSTP;
				sigrelease(sig);
				sh_exit(SH_EXITSIG);
			}
			goto done;
		}
	}
#ifdef ERROR_NOTIFY
	if((error_info.flags&ERROR_NOTIFY) && sh.bltinfun)
		action = (*sh.bltinfun)(-sig,NULL,NULL);
	if(action>0)
		goto done;
#endif
	if(sh.bltinfun && sh.bltindata.notify)
	{
		/* fallback sigset for any signal that was already queued before the built-in started */
		sh.bltindata.sigset = 1;
		goto done;
	}
	sh.trapnote |= flag;
	if(sig <= sh.sigmax)
		sh.sigflag[sig] |= flag;
	if(pp->mode==SH_JMPCMD && sh_isstate(SH_STOPOK))
	{
		if(action<0)
			goto done;
		sigrelease(sig);
		sh_exit(SH_EXITSIG);
	}
done:
	/*
	 * Do not return on SIGFPE because, at least on x86_64, we risk the faulty arithmetic operation
	 * being retried, causing the shell to freeze in an infinite loop of SIGFPE and sh_fault calls.
	 * Instead, execute the trap (if any) and, if it returns here, then throw an error and longjmp.
	 */
	if(sig==SIGFPE)
	{
		sh.sigflag[sig] &= ~SH_SIGTRAP;
		if(trap)
			sh_trap(trap,0);
		sigrelease(sig);
		pp->mode = SH_JMPERREXIT;
		errormsg(SH_DICT,ERROR_PANIC,"arithmetic fault");
		UNREACHABLE();
	}
	return;
}

/*
 * Get window size and update LINES and COLUMNS.
 * If the number of columns changed, flags a window size change in sh.winch.
 */
void	sh_winsize(int keep_env)
{
	int		lines, columns;
	int32_t		i;
	char		*lastc, base = 10;
	/*
	 * Get terminal window size.
	 */
	astwinsize(2,&lines,&columns);
	/*
	 * When called from main(), override with values inherited from environment until SIGWINCH.
	 * This enables the idiom  COLUMNS=72 ksh -c 'some formatting command'  to control columns.
	 */
	if (keep_env)
	{
		int oerrno = errno;
		long long tmp;
		errno = 0;
		if (!nv_isnull(LINES) && (tmp = strtonll(nv_getval(LINES),&lastc,&base,0)) && !*lastc && tmp >= 0 && tmp <= USHRT_MAX && errno != ERANGE)
			lines = (int)tmp;
		errno = 0;
		if (!nv_isnull(COLUMNS) && (tmp = strtonll(nv_getval(COLUMNS),&lastc,&base,0)) && !*lastc && tmp >= 0 && tmp <= USHRT_MAX && errno != ERANGE)
			columns = (int)tmp;
		errno = oerrno;
	}
	if (lines < 0 || lines > USHRT_MAX)
		lines = 0;
	if (columns < 0 || columns > USHRT_MAX)
		columns = 0;
	/*
	 * Update LINES and COLUMNS only when the values changed; this makes
	 * LINES.set and COLUMNS.set shell discipline functions more useful.
	 */
	if (lines && (lines != sh.lines || nv_isnull(LINES)) && (i = lines))
	{
		nv_putval(LINES, (char*)&i, NV_INT32|NV_RDONLY);
		sh.lines = lines;
	}
	if (columns && (columns != sh.columns || nv_isnull(COLUMNS)) && (i = columns))
	{
		nv_putval(COLUMNS, (char*)&i, NV_INT32|NV_RDONLY);
		sh.columns = columns;
		if (!keep_env)
			sh.winch = 1;
	}
}

/*
 * initialize signal handling
 */
void sh_siginit(void)
{
	int sig, n;
	const struct shtable2	*tp = shtab_signals;
	sig_begin();
	/* find the largest signal number in the table */
#if defined(SIGRTMIN) && defined(SIGRTMAX)
	if ((n = SIGRTMIN) > 0 && (sig = SIGRTMAX) > n && sig < SH_TRAP)
	{
		sh.sigruntime[SH_SIGRTMIN] = (unsigned char)n;
		sh.sigruntime[SH_SIGRTMAX] = (unsigned char)sig;
	}
#endif /* SIGRTMIN && SIGRTMAX */
	n = SIGTERM;
	while(*tp->sh_name)
	{
		sig = (tp->sh_number&((1<<SH_SIGBITS)-1));
		if (!(sig-- & SH_TRAP))
		{
			if ((tp->sh_number>>SH_SIGBITS) & SH_SIGRUNTIME)
				sig = sh.sigruntime[sig];
			if(sig>n && sig<SH_TRAP)
				n = sig;
		}
		tp++;
	}
	sh.sigmax = n++;
	sh.st.trapcom = (char**)sh_calloc((size_t)n,sizeof(char*));
	sh.sigflag = (unsigned char*)sh_calloc((size_t)n,1);
	sh.sigmsg = (char**)sh_calloc((size_t)n,sizeof(char*));
	for(tp=shtab_signals; sig=(int)tp->sh_number; tp++)
	{
		n = (sig>>SH_SIGBITS);
		if((sig &= ((1<<SH_SIGBITS)-1)) > (sh.sigmax+1))
			continue;
		sig--;
		if(n&SH_SIGRUNTIME)
			sig = sh.sigruntime[sig];
		if(sig>=0)
		{
			sh.sigflag[sig] = (unsigned char)n;
			if(*tp->sh_name)
				sh.sigmsg[sig] = (char*)tp->sh_value;
		}
	}
}

/*
 * Turn on trap handler for signal <sig>
 */
void	sh_sigtrap(int sig)
{
	int flag;
	void (*fun)(int);
	sh.st.otrapcom = NULL;
	if(sig==0)
		sh_sigdone();
	else if(!((flag=sh.sigflag[sig])&(SH_SIGFAULT|SH_SIGOFF)))
	{
		/* don't set signal if already set or off by parent */
		if((fun=signal(sig,sh_fault))==SIG_IGN)
		{
			signal(sig,SIG_IGN);
			flag |= SH_SIGOFF;
		}
		else
		{
			flag |= SH_SIGFAULT;
			if(sig==SIGALRM && fun!=SIG_DFL && fun!=sh_fault)
				signal(sig,fun);
		}
		flag &= ~(SH_SIGSET|SH_SIGTRAP);
		sh.sigflag[sig] = (unsigned char)flag;
	}
}

/*
 * set signal handler so sh_done is called for all caught signals
 */
void	sh_sigdone(void)
{
	int 	flag, sig = sh.sigmax;
	sh.sigflag[0] |= SH_SIGFAULT;
	for(sig=sh.sigmax; sig>0; sig--)
	{
		flag = sh.sigflag[sig];
		if((flag&(SH_SIGDONE|SH_SIGIGNORE|SH_SIGINTERACTIVE)) && !(flag&(SH_SIGFAULT|SH_SIGOFF)))
			sh_sigtrap(sig);
	}
}

/*
 * Restore to default signals
 * Free the trap strings if mode is non-zero
 * If mode>1 then ignored traps cause signal to be ignored
 * If mode==-1 we're entering a new function scope in sh_funscope()
 */
void	sh_sigreset(int mode)
{
	char	*trap;
	int 	flag, sig=sh.st.trapmax;
	/* do not reset sh.st.trapdontexec in a new ksh function scope as parent traps will still be active */
	if(mode < 0)
		mode = 0;
	else
		sh.st.trapdontexec = 0;
	while(sig-- > 0)
	{
		if(trap=sh.st.trapcom[sig])
		{
			flag  = sh.sigflag[sig]&~(SH_SIGTRAP|SH_SIGSET);
			if(*trap)
			{
				if(mode)
					free(trap);
				sh.st.trapcom[sig] = NULL;
			}
			else if(sig && mode>1)
			{
				if(sig!=SIGCHLD)
					signal(sig,SIG_IGN);
				flag &= ~SH_SIGFAULT;
				flag |= SH_SIGOFF;
			}
			sh.sigflag[sig] = (unsigned char)flag;
		}
	}
	for(sig=SH_DEBUGTRAP; sig>=0; sig--)
	{
		if(trap=sh.st.trap[sig])
		{
			if(mode)
				free(trap);
			sh.st.trap[sig] = NULL;
		}
	}
	if(sh.st.trapcom[0] && sh.st.trapcom[0] != Empty)
		free(sh.st.trapcom[0]);
	sh.st.trapcom[0] = NULL;
	if(mode)
		sh.st.trapmax = 0;
	/* Mode 2 is used in forked children, which must discard inherited signals. */
	if (mode == 2 || !(sh.sigcritical & SH_SIGDEFER))
	{
		sh.trapnote=0;
		/* reset the signal queue */
		sigqhead = sigqtail = 0;
		/* avoid memset below; not compatible with volatile access */
		for (sig = 1; sig < SIGQSIZE; sig++)
			sigqpend[sig] = 0;
	}
	else
	{	/*
		 * A critical region is active. Keep the queued signals for
		 * sh_sigcheck() after the region is disarmed; only clear trap state.
		 */
		sh.trapnote &= SH_SIGPENDING;
	}
}

/*
 * free up trap if set and restore signal handler if modified
 */
void	sh_sigclear(int sig)
{
	int flag = sh.sigflag[sig];
	const int index = sig / 8;
	const uint8_t sigbit = (uint8_t)(1 << sig % 8);
	char *trap;
	sh.st.otrapcom = NULL;
	if(!(flag&SH_SIGFAULT))
		return;
	flag &= ~(SH_SIGTRAP|SH_SIGSET);
	if(trap=sh.st.trapcom[sig])
	{
		if(trap != Empty && !(sh.st.trapnofree[index] & sigbit))
			free(trap);
		sh.st.trapcom[sig] = NULL;
	}
	sh.sigflag[sig] = (unsigned char)flag;
}

/*
 * check for traps
 */
void	sh_chktrap(void)
{
	int	sig=sh.st.trapmax;
	char	*trap;
	if(sh.trapnote & SH_SIGPENDING)
		sh_sigprocess();
	if(sh.trapnote&SH_SIGALRM)
		sh_timetraps();
	/* execute errexit trap first (also within trap actions) */
	if(sh_isstate(SH_ERREXIT) && sh.exitval)
	{
		sig_atomic_t	sav_trapnote = sh.trapnote & SH_SIGTRAPBITS;
		sh.trapnote &= ~SH_SIGSET;
		if(sh.st.trap[SH_ERRTRAP])
		{
			/* sh_trap() may longjmp out of here, so copy the ERR trap action to the AST stack and free it first */
			trap = stkcopy(sh.stk, sh.st.trap[SH_ERRTRAP]);
			free(sh.st.trap[SH_ERRTRAP]);
			sh.st.trap[SH_ERRTRAP] = NULL;
			sh_trap(trap,0);
			/* no longjmp occurred, so restore it onto the heap */
			sh.st.trap[SH_ERRTRAP] = sh_strdup(trap);
		}
		sh.trapnote = (sh.trapnote & SH_SIGPENDING) | sav_trapnote;
		if(sh_isoption(SH_ERREXIT))
		{
			struct checkpt	*pp = (struct checkpt*)sh.jmplist;
			pp->mode = SH_JMPEXIT;
			/*
			 * In a trap action, don't let the enclosing trap
			 * restore its pre-trap status over this failure.
			 */
			if(sh.intrap)
				sh.intrap_exit_n = 1;
			sh_exit(sh.exitval);
		}
	}
	/*
	 * Defer signal traps arriving during a trap action until it completes, except in the EXIT
	 * trap run by sh_done(), where a nested signal trap would otherwise be lost at shell exit.
	 */
	if(sh.intrap && !indone)
		return;
	if(!(sh.trapnote & SH_SIGTRAPBITS))
		sig = 0;
	sh.trapnote &= ~SH_SIGTRAP;
#if SHOPT_BGX
	if((sh.sigflag[SIGCHLD]&SH_SIGTRAP) && sh.st.trapcom[SIGCHLD])
		job_chldtrap(1);
#endif /* SHOPT_BGX */
	while(--sig>=0)
	{
#if SHOPT_BGX
		if(sig==SIGCHLD)
			continue;
#endif /* SHOPT_BGX */
		if(sh.sigflag[sig]&SH_SIGTRAP)
		{
			sh.sigflag[sig] &= ~SH_SIGTRAP;
			if(trap=sh.st.trapcom[sig])
			{
				sh_trap(trap,0);
				/* If we're in a PS2 prompt, then we just parsed and executed a trap in the middle of parsing
				 * another command, so the lexer state is overwritten. Escape to avoid crashing the lexer. */
				if(sh.nextprompt == 2)
				{
					fcclose();				/* force lexer to abort partial command */
					sh.nextprompt = 1;			/* next display prompt is PS1 */
					sh.lastsig = (unsigned char)sig;	/* make sh_exit() set $? to signal exit status */
					sh_exit(SH_EXITSIG);			/* start a new command line */
				}
			}
		}
	}
}


/*
 * parse and execute the given trap string, stream or tree depending on mode
 * mode==0 for string, mode==1 for stream, mode==2 for parse tree
 * The return value is the exit status of the trap action.
 */
int sh_trap(const char *trap, int mode)
{
	int	jmpval, savxit = sh.exitval, savxit_return;
	int	was_history = sh_isstate(SH_HISTORY);
	int	was_verbose = sh_isstate(SH_VERBOSE);
	char	was_no_trapdontexec = !sh.st.trapdontexec;
	char	save_chldexitsig = sh.chldexitsig;
	ptrdiff_t staktop = stktell(sh.stk);
	void	*savptr = stkfreeze(sh.stk,0);
	struct	checkpt buff;
	Fcin_t	savefc;
	fcsave(&savefc);
	sh_offstate(SH_HISTORY);
	sh_offstate(SH_VERBOSE);
	sh.intrap++;
	/* disable last-command exec optimisation so the caller gets to complete execution */
	if(was_no_trapdontexec)
		sh.st.trapdontexec = 's';  /* special value for direct sh_trap() call */
	sh_pushcontext(&buff,SH_JMPTRAP);
	if(!was_no_trapdontexec)
	{
		errorpush(&buff.err,0);
		error_info.id = "(trap)";
	}
	jmpval = sigsetjmp(buff.buff,0);
	if(jmpval == 0)
	{
		if(mode==2)
			sh_exec((Shnode_t*)trap,sh_isstate(SH_ERREXIT));
		else
		{
			Sfio_t *sp;
			if(mode)
				sp = (Sfio_t*)trap;
			else
				sp = sfopen(NULL,trap,"s");
			sh_eval(sp,0);
		}
	}
	/*
	 * Convert an exit longjmp to a trap return only in the
	 * outermost trap frame; nested frames must let it
	 * propagate so enclosing trap actions unwind too.
	 */
	else if(indone && sh.intrap==1)
	{
		if(jmpval==SH_JMPSCRIPT)
			indone=0;
		else
			jmpval=SH_JMPTRAP;
	}
	sh_popcontext(&buff);
	/* re-allow last-command exec optimisation unless the command we executed set a trap */
	if(was_no_trapdontexec && sh.st.trapdontexec=='s')
		sh.st.trapdontexec = 0;
	sh.intrap--;
	sfsync(sh.outpool);
	savxit_return = sh.exitval;
	if(sh.intrap_exit_n && jmpval)
	{
		/*
		 * 'exit n' here overrides restoring the pre-trap status,
		 * unless the trap completed normally (contained in a
		 * subshell). Clear the flag only when unwinding outermost.
		 */
		if(!sh.intrap)
			sh.intrap_exit_n = 0;
	}
	else
	{
		sh.intrap_exit_n = 0;
		if(!(sh.exitval & SH_EXITSIG) || sh.chldexitsig)
		{
			/*
			 * Restore the pre-trap status after a normal trap action; keep
			 * the signal status if interrupted by a signal to the shell
			 * itself, so it terminates. Child signal statuses still restore.
			 */
			sh.exitval = savxit;
		}
	}
	stkset(sh.stk,savptr,staktop);
	fcrestore(&savefc);
	if(was_history)
		sh_onstate(SH_HISTORY);
	if(was_verbose)
		sh_onstate(SH_VERBOSE);
	sh.chldexitsig = save_chldexitsig;
	exitset();
	if(jmpval>SH_JMPTRAP && (((struct checkpt*)sh.jmpbuffer)->prev || ((struct checkpt*)sh.jmpbuffer)->mode==SH_JMPSCRIPT))
	{
		/*
		 * An exit unwinding through this trap action must
		 * not let enclosing trap frames restore their
		 * pre-trap status.
		 */
		if(jmpval==SH_JMPEXIT && sh.intrap)
			sh.intrap_exit_n = 1;
		siglongjmp(*sh.jmplist,jmpval);
	}
	return savxit_return;
}

/*
 * exit the current scope and jump to an earlier one based on pp->mode
 */
void sh_exit(int xno)
{
	struct checkpt	*pp = (struct checkpt*)sh.jmplist;
	int		sig=0;
	Sfio_t		*pool;
	/* POSIX requires exit status >= 2 for error in 'test'/'[' */
	if(xno==1 && sh.bltinfun==b_test)
		sh.exitval = 2;
	else
		sh.exitval = xno;
	if(xno==SH_EXITSIG)
		sh.exitval |= (sig=sh.lastsig);
	sh.savexit = sh.exitval; /* update $? */
	sh_offstate(SH_EXEC);
	if((sh.trapnote&SH_SIGTSTP) && job.jobcontrol)
	{
		/* ^Z detected by the shell */
		sh.trapnote &= SH_SIGPENDING;
		sh.sigflag[SIGTSTP] = 0;
		if(!sh.subshell && sh_isstate(SH_MONITOR) && !sh_isstate(SH_STOPOK))
			return;
		if(sh_isstate(SH_TIMING))
			return;
		/* Handles ^Z for shell builtins, subshells, and functs */
		sh.lastsig = 0;
		sh_onstate(SH_MONITOR);
		sh_offstate(SH_STOPOK);
		sh.trapnote &= SH_SIGPENDING;
		sh.forked = 1;
		if(sh_isstate(SH_INTERACTIVE) && (sig=sh_fork(0,NULL)))
		{
			job.curpgid = 0;
			job.parent = (pid_t)-1;
			job_wait(sig);
			sh.forked = 0;
			job.parent = 0;
			sh.sigflag[SIGTSTP] = 0;
			/* wait for child to stop */
			sh.exitval = (SH_EXITSIG|SIGTSTP);
			/* return to prompt mode */
			pp->mode = SH_JMPERREXIT;
		}
		else
		{
			if(sh.subshell && !sh.subshare)
				sh_subfork();
			/* script or child process; put to sleep */
			sh_offstate(SH_STOPOK);
			sh_offstate(SH_MONITOR);
			sh.sigflag[SIGTSTP] = 0;
			/* stop child job */
			killpg(job.curpgid,SIGTSTP);
			/* child resumes */
			job_clear();
			sh.exitval = (xno&SH_EXITMASK);
			return;
		}
	}
	/* unlock output pool */
	sh_offstate(SH_NOTRACK);
	if(!(pool=sfpool(NULL,sh.outpool,SFIO_WRITE)))
		pool = sh.outpool; /* can't happen? */
	sfclrlock(pool);
	if(sh.lastsig==SIGPIPE)
		sfpurge(pool);
	sfclrlock(sfstdin);
	if(!pp)
		sh_done(sig);
	sh.arithrecursion = 0;
	sh.intrace = 0;
	sh.prefix = NULL;
	sh.mktype = NULL;
	sh.invoc_local = 0;
	sh.tilde_block = 0;
	sh.funtrap = NULL;
	if(job.in_critical)
		job_unlock();
	if(pp->mode == SH_JMPSCRIPT && !pp->prev)
		sh_done(sig);
	if(pp->mode)
	{
		sigprocessing = 0;
		sh.in_nomemory = 0;	/* allow a future nomemory() to longjmp again */
		siglongjmp(pp->buff,pp->mode);
	}
}

static void array_notify(Namval_t *np, void *data)
{
	Namarr_t	*ap = nv_arrayptr(np);
	NOT_USED(data);
	if(ap && (ap->fun || ap->table))
		nv_unset(np,NV_RDONLY);
}

/*
 * This is the exit routine for the shell
 */
noreturn void sh_done(int sig)
{
	char *t;
	int savxit = sh.exitval;
	unsigned char savlastsig = sh.lastsig;
	sh.trapnote = 0;
	indone=1;
	if(sig)
		savxit = SH_EXITSIG|sig;
	if(sh.userinit)
		(*sh.userinit)(&sh, -1);
	if(t=sh.st.trapcom[0])
	{
		sh.st.trapcom[0] = NULL; /* should free but not long */
		sh_trap(t,0);
		savxit = sh.exitval;
	}
	else
	{
		/* avoid recursive call for set -e */
		sh_offstate(SH_ERREXIT);
		sh_chktrap();
	}
	sh.last_root = NULL;
	sh.last_table = NULL;
	nv_deferredfree();
	/* Free all array storage, including indexed and nested array tables. */
	{
		unsigned int subshell = sh.subshell;
		char nv_restore = sh.nv_restore;
		sh.nv_restore = 2;	/* suppress unset discipline functions and defer table frees */
		sh.subshell = 0;	/* free tables that a virtual subshell would preserve */
		nv_scan(sh.var_tree,array_notify,NULL,NV_ARRAY,NV_ARRAY);
		sh.last_root = NULL;
		sh.last_table = NULL;
		nv_deferredfree();
		sh.subshell = subshell;
		sh.nv_restore = nv_restore;
	}
	sh_freeup();
	sh_builtin_freeup();
	if(mbwide() && sh_editor_active())
		tty_cooked(-1);
	if((sh_isoption(SH_INTERACTIVE) && sh_isoption(SH_LOGIN_SHELL)) || (!sh_isoption(SH_INTERACTIVE) && (sig==SIGHUP)))
		job_walk(sfstderr, job_hup, SIGHUP, NULL);
	job_close();
	sfsync((Sfio_t*)sfstdin);
	sfsync((Sfio_t*)sh.outpool);
	sfsync((Sfio_t*)sfstdout);
	if((sh.chldexitsig && sh.realsubshell) || (savxit&SH_EXITSIG && (savxit&SH_EXITMASK) == savlastsig))
		sig = savxit&SH_EXITMASK;
	if(sig)
	{
		/* generate fault termination code */
		if(RLIMIT_CORE!=RLIMIT_UNKNOWN)
		{
#if _lib_getrlimit
			struct rlimit rlp;
			getrlimit(RLIMIT_CORE,&rlp);
			rlp.rlim_cur = 0;
			setrlimit(RLIMIT_CORE,&rlp);
#else
			vlimit(RLIMIT_CORE,0);
#endif
		}
		signal(sig,SIG_DFL);
		sigrelease(sig);
		kill(sh.current_pid,sig);
		pause();
	}
#if SHOPT_KIA
	if(sh_isoption(SH_NOEXEC))
		kiaclose((Lex_t*)sh.lex_context);
#endif /* SHOPT_KIA */
	sh_matchclose();
	/* Exit with portable 8-bit status (128 + signum) if last child process exits due to signal */
	if(sh.chldexitsig)
		savxit = savxit & ~SH_EXITSIG | 0200;
	exit(savxit&SH_EXITMASK);
}
