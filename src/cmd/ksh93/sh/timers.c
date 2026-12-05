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
*                                                                      *
***********************************************************************/

#include	"FEATURE/options"
#include	<ast.h>
#include	<sig.h>
#include	<error.h>
#include	<tv.h>
#include	"fault.h"
#include	"defs.h"
#include	"FEATURE/time"

typedef struct _timer
{
	Sfdouble_t	wakeup;
	Sfdouble_t	incr;
	struct _timer	*next;
	void 		(*action)(void*);
	void		*handle;
} Timer_t;

#define IN_ADDTIMEOUT	1
#define IN_SIGALRM	2
#define DEFER_SIGALRM	4
#define SIGALRM_CALL	8

static Timer_t *tptop, *tpmin, *tpfree;
/*
 * State flags shared with sigalrm(). Must be volatile: sh_timeradd() relies
 * on the handler seeing IN_ADDTIMEOUT so that it defers, and the handler's
 * DEFER_SIGALRM must not be lost when sh_timeradd() clears its own bit.
 */
static volatile sig_atomic_t time_state;

static Sfdouble_t getnow(void)
{
	Sfdouble_t now;
	Tv_t tp;
	tvgettime(&tp);
	now = tp.tv_sec + 1.e-6*(tp.tv_nsec/1000);
	return now+.001;
}

/*
 * set an alarm for <t> seconds
 * t==0 to disable alarm
 */
static Sfdouble_t setalarm(Sfdouble_t t)
{
#if _lib_timer_create
	/*
	 * POSIX timer_settime(2) version.
	 * Resistant to system clock changes due to CLOCK_MONOTONIC.
	 *
	 * ...except on Oracle Solaris which only allows CLOCK_MONOTONIC
	 * for root and specially privileged processes. :-/
	 */
	static timer_t timer;
	static pid_t created;
	struct itimerspec tnew = { 0 }, told;
	/* POSIX timers are not inherited by forked child processes, so must be created again */
	if(created && created != sh.current_pid)
		created = 0;
	if(!t)
	{
		if(created)
		{
			timer_delete(timer);
			created = 0;
		}
		return 0;
	}
	if(!created)
	{
		struct sigevent sev = { 0 };
		sev.sigev_notify = SIGEV_SIGNAL;
		sev.sigev_signo = SIGALRM;
		if(timer_create(CLOCK_MONOTONIC,&sev,&timer) < 0)
			if(timer_create(CLOCK_REALTIME,&sev,&timer) < 0)
				goto error_out;
		created = sh.current_pid;
	}
	tnew.it_value.tv_sec = t;
	tnew.it_value.tv_nsec = 1.e9 * (t - (Sfdouble_t)tnew.it_value.tv_sec);
	/* Minimum delay: 1ms */
	if(tnew.it_value.tv_sec==0 && tnew.it_value.tv_nsec < 1000000L)
		tnew.it_value.tv_nsec = 1000000L;
	if(timer_settime(timer,0,&tnew,&told) < 0)
		goto error_out;
	return told.it_value.tv_sec + 1.e-9 * told.it_value.tv_nsec;
#elif _lib_setitimer
	/*
	 * setitimer(2) fallback. POSIX no longer specifies this function
	 * as of Issue 8 (2024). Not resistant to system clock changes.
	 */
	struct itimerval tnew, told;
	tnew.it_value.tv_sec = t;
	tnew.it_value.tv_usec = 1.e6*(t- (Sfdouble_t)tnew.it_value.tv_sec);
	/* Minimum delay: 1ms */
	if(t && tnew.it_value.tv_sec==0 && tnew.it_value.tv_usec<1000)
		tnew.it_value.tv_usec = 1000;
	tnew.it_interval.tv_sec = 0;
	tnew.it_interval.tv_usec = 0;
	if(setitimer(ITIMER_REAL,&tnew,&told) < 0)
		goto error_out;
	return told.it_value.tv_sec + 1.e-6 * told.it_value.tv_usec;
#else
	/*
	 * Fall back to one-second granularity.
	 */
	unsigned seconds = (unsigned)t;
	if(t && seconds<1)
		seconds=1;
	return (Sfdouble_t)alarm(seconds);
#endif
error_out:
	errormsg(SH_DICT,ERROR_system(1),e_alarm);
	UNREACHABLE();
}

/* signal handler for alarm call */
static void sigalrm(int sig)
{
	Timer_t *tp, *tplast, *tpold, *tpnext;
	Sfdouble_t now;
	static Sfdouble_t left;
	NOT_USED(sig);
	left = 0;
	if(time_state&SIGALRM_CALL)
		time_state &= ~SIGALRM_CALL;
	else if(alarm(0))
		sh_fault(SIGALRM);
	if(time_state)
	{
		if(time_state&IN_ADDTIMEOUT)
			time_state |= DEFER_SIGALRM;
		errno = EINTR;
		return;
	}
	time_state |= IN_SIGALRM;
	sigrelease(SIGALRM);
	while(1)
	{
		now = getnow();
		tpold = tpmin = NULL;
		for(tplast=NULL,tp=tptop; tp; tp=tpnext)
		{
			tpnext = tp->next;
			if(tp->action)
			{
				if(tp->wakeup <=now)
				{
					if(!tpold || tpold->wakeup>tp->wakeup)
						tpold = tp;
				}
				else
				{
					if(!tpmin || tpmin->wakeup>tp->wakeup)
						tpmin=tp;
				}
				tplast = tp;
			}
			else
			{
				if(tplast)
					tplast->next = tp->next;
				else
					tptop = tp->next;
				tp->next = tpfree;
				tpfree = tp;
			}
		}
		if((tp=tpold) && tp->incr)
		{
			while((tp->wakeup += tp->incr) <= now);
			if(!tpmin || tpmin->wakeup>tp->wakeup)
				tpmin=tp;
		}
		if(tpmin && (left==0 || (tp && tpmin->wakeup < (now+left))))
		{
			if(left==0)
				signal(SIGALRM,sigalrm);
			left = setalarm(tpmin->wakeup-now);
			if(left && (now+left) < tpmin->wakeup)
				setalarm(left);
			else
				left=tpmin->wakeup-now;
		}
		if(tp)
		{
			void	(*action)(void*);
			action = tp->action;
			if(!tp->incr)
				tp->action = NULL;
			errno = EINTR;
			time_state &= ~IN_SIGALRM;
			(*action)(tp->handle);
			time_state |= IN_SIGALRM;
		}
		else
			break;
	}
	if(!tpmin)
		signal(SIGALRM,(sh.sigflag[SIGALRM]&SH_SIGFAULT)?sh_fault:SIG_DFL);
	time_state &= ~IN_SIGALRM;
	errno = EINTR;
}

static void oldalrm(void *handle)
{
	Handler_t fn = *(Handler_t*)handle;
	free(handle);
	(*fn)(SIGALRM);
}

void *sh_timeradd(Sfulong_t msec,int flags,void (*action)(void*),void *handle)
{
	Timer_t *tp;
	Sfdouble_t t;
	Handler_t fn;
	t = ((Sfdouble_t)msec)/1000.;
	if(t<=0 || !action)
		return NULL;
	if(tp=tpfree)
		tpfree = tp->next;
	else
		tp = (Timer_t*)sh_malloc(sizeof(Timer_t));
	tp->wakeup = getnow() + t;
	tp->incr = (flags?t:0);
	tp->action = action;
	tp->handle = handle;
	time_state |= IN_ADDTIMEOUT;
	tp->next = tptop;
	tptop = tp;
	if(!tpmin || tp->wakeup < tpmin->wakeup)
	{
		tpmin = tp;
		fn = (Handler_t)signal(SIGALRM,sigalrm);
		if((t= setalarm(t))>0 && fn  && fn!=(Handler_t)sigalrm)
		{
			Handler_t *hp = (Handler_t*)sh_malloc(sizeof(Handler_t));
			*hp = fn;
			sh_timeradd((Sfulong_t)(1000*t), 0, oldalrm, hp);
		}
		tp = tptop;
	}
	else if(tpmin && !tpmin->action)
		time_state |= DEFER_SIGALRM;
	time_state &= ~IN_ADDTIMEOUT;
	if(time_state&DEFER_SIGALRM)
	{
		time_state=SIGALRM_CALL;
		sigalrm(SIGALRM);
		if(tp!=tptop)
			tp = NULL;
	}
	return tp;
}

/*
 * delete timer <tp>.  If <tp> is NULL, all timers are deleted
 */
void	sh_timerdel(void *handle)
{
	Timer_t *tp = (Timer_t*)handle;
	if(tp)
		tp->action = NULL;
	else
	{
		for(tp=tptop; tp; tp=tp->next)
			tp->action = NULL;
		if(tpmin)
		{
			tpmin = NULL;
			setalarm((Sfdouble_t)0);
		}
		signal(SIGALRM,(sh.sigflag[SIGALRM]&SH_SIGFAULT)?sh_fault:SIG_DFL);
	}
}
