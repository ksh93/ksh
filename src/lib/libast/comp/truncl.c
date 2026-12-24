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
 * truncl() implementation
 */

#include <ast.h>

#include "FEATURE/float"

#if !_lib_truncl

#undef	truncl

extern long double
truncl(long double x)
{
	long double	r;

	if (x != x)
		return x;
	if (x - x != 0.0L)
		return x;		/* x is infinite */
	if (x == 0.0L)
		return x;
	r = x - fmodl(x, 1.0L);
	if (r == 0.0L && x < 0.0L)
		return -0.0L;
	return r;
}

#else
NoN(truncl)
#endif /* !_lib_truncl */
