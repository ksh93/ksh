/***********************************************************************
*                                                                      *
*              This file is part of the ksh 93u+m package              *
*             Copyright (c) 2026 Contributors to ksh 93u+m             *
*                      and is licensed under the                       *
*                   Eclipse Public License, Version 2.0                *
*                                                                      *
*                A copy of the License is available at                 *
*      https://www.eclipse.org/org/documents/epl-2.0/EPL-2.0.html      *
*         (with md5 checksum 84283fa8859daf213bdda5a9f8d1be1d)         *
*                                                                      *
*                  Martijn Dekker <martijn@inlv.org>                   *
*                                                                      *
***********************************************************************/
/*
 * fmodl() implementation
 */

#include <ast.h>

#include "FEATURE/float"

#if !_lib_fmodl

#ifndef LDBL_MAX_EXP
#define LDBL_MAX_EXP	DBL_MAX_EXP
#endif

/*
 * Multiply f by 2**n using ldexpl() in bounded steps, so that the
 * fallback ldexpl() is not asked to scale by more than its table holds.
 */

static long double
scale2(long double f, int n)
{
	int	k;

	while (n > 0)
	{
		k = n > LDBL_MAX_EXP / 2 ? LDBL_MAX_EXP / 2 : n;
		f = ldexpl(f, k);
		n -= k;
	}
	return f;
}

#undef	fmodl

extern long double
fmodl(long double x, long double y)
{
	int		ex;
	int		ey;
	long double	ax;
	long double	ay;
	long double	d;

	if (x != x)
		return x;			/* x is not a number (NaN) */
	if (y != y)
		return y;			/* y is not a number (NaN) */
	if (x - x != 0.0L)
		return x - x;			/* x is infinite */
	if (y - y != 0.0L)
		return x;			/* y is infinite */
	if (y == 0.0L)
		return (x / y) - (x / y);	/* return NaN (Inf - Inf) */
	ax = x < 0.0L ? -x : x;
	ay = y < 0.0L ? -y : y;
	if (ax < ay)
		return x;
	frexpl(ay, &ey);
	for (;;)
	{
		if (ax < ay)
			break;
		frexpl(ax, &ex);
		d = scale2(ay, ex - ey);
		if (d > ax)
			d *= 0.5L;
		ax -= d;
		if (ax == 0.0L)
			return x < 0.0L ? -0.0L : 0.0L;
	}
	return x < 0.0L ? -ax : ax;
}

#else
NoN(fmodl)
#endif /* !_lib_fmodl */
