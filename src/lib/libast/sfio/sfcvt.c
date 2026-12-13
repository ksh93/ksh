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
*         hyenias <58673227+hyenias@users.noreply.github.com>          *
*            Johnothan King <johnothanking@protonmail.com>             *
*                  Manuel Einfalt <m-einfalt@gmx.de>                   *
*                                                                      *
***********************************************************************/
#include	"sfhdr.h"

/*	Convert a floating point value to ASCII.
**
**	Written by Kiem-Phong Vo and Glenn Fowler (SFFMT_AFORMAT)
*/

static char		*lc_inf = "inf", *uc_inf = "INF";
static char		*lc_nan = "nan", *uc_nan = "NAN";
static char		*Zero = "0";
#define SFIO_INF	((_Sfi = 3), strlcpy(buf, (format & SFFMT_UPPER) ? uc_inf : lc_inf, size), buf)
#define SFIO_NAN	((_Sfi = 3), strlcpy(buf, (format & SFFMT_UPPER) ? uc_nan : lc_nan, size), buf)
#define SFIO_ZERO	((_Sfi = 1), strlcpy(buf, Zero, size), buf)

#if defined(__ia64__) && defined(signbit)
# if defined __GNUC__ && __GNUC__ >= 4
#  define __signbitl(f)			__builtin_signbitl(f)
# else
#  if _lib_copysignl
#    define __signbitl(f)	(int)(copysignl(1.0,(f))<0.0)
#  endif
# endif
#endif

#if !_lib_signbit
#if !_ast_fltmax_double
static int neg0ld(Sfdouble_t f)
{
	Sfdouble_t	z = 0;
	z = -z;
	return !memcmp(&f, &z, sizeof(f));
}
#endif
static int neg0d(double f)
{
	double		z = 0;
	z = -z;
	return !memcmp(&f, &z, sizeof(f));
}
#endif

#define DECBASE		1000000000			/* decimal bignum base		*/
#define DECMAX		((LDBL_MAX_10_EXP*5/2+64)/9+8)	/* decimal limbs		*/

/*
 * Exact decimal conversion: dp gets the digits of positive finite f, most
 * significant first and zero padded to n_digit; *decpt gets the number of
 * digits to the left of the point. Return the count, plus one rounding digit.
 */

static Sflong_t sfdec(Sfdouble_t f, char* dp, int n_digit, ptrdiff_t format, int lim, int* decpt)
{
	uint32_t	dec[DECMAX];			/* decimal expansion		*/
	uint32_t	m[(LDBL_MANT_DIG+31)/32];	/* integer mantissa		*/
	uint32_t	u;
	uint64_t	c;
	char		dig[9];
	int		d, e, i, j, k, nd, nl;
	Sflong_t	n;

	/*
	 * Unpack the value. frexpl() splits f into a fraction times a power of
	 * two. Scaling the fraction by 2 to the power of LDBL_MANT_DIG (the
	 * number of bits of precision in a long double) turns it into a whole
	 * number (mantissa, a.k.a. significand) M, so the value is now exactly
	 * M multiplied by 2^e.
	 */

	f = frexpl(f, &e);
	f = ldexpl(f, LDBL_MANT_DIG);			/* integral mantissa		*/
	e -= LDBL_MANT_DIG;				/* f = mantissa * 2^e		*/

	/*
	 * Split the mantissa into 32-bit limbs (m[]): the same number, just cut
	 * into machine-sized pieces.
	 */

	for(i = (int)elementsof(m) - 1; i >= 0; i--)
	{	j = 32 * i;
		u = (uint32_t)ldexpl(f, -j);
		m[i] = u;
		f -= ldexpl((Sfdouble_t)u, j);
	}

	/*
	 * Convert the mantissa to base 10^9 using a school-style "shift and
	 * add": dec = dec * 2^32 + next limb. The result lives in dec[], where
	 * each limb is a number from 0 to 999,999,999. This is exactly nine
	 * decimal digits, which makes printing trivial and avoids dividing
	 * huge numbers by 10. This is pure integer arithmetic, so it is exact.
	 */

	for(nl = (int)elementsof(m); nl > 0 && m[nl-1] == 0; nl--)
		;
	dec[0] = 0;
	nd = 1;
	for(i = nl - 1; i >= 0; i--)
	{	/* dec = dec * 2^32 + m[i] */
		c = m[i];
		for(j = 0; j < nd; j++)
		{	c += (uint64_t)dec[j] << 32;
			dec[j] = (uint32_t)(c % DECBASE);
			c /= DECBASE;
		}
		while(c > 0)
		{	dec[nd++] = (uint32_t)(c % DECBASE);
			c /= DECBASE;
		}
	}

	/*
	 * Apply the exponent. If e >= 0, multiply repeatedly by 2 (up to 2^29
	 * at a time). If e < 0, use the identity 2^e == 5^(-e) * 10^e: multiply
	 * by 5 (up to 5^12 at a time) and remember that the decimal point must
	 * then move |e| places left. That trick is why the code multiplies by
	 * 5 in the negative-exponent branch. The chunk sizes (29 and 12) are
	 * chosen so that one limb (under 10^9) times one chunk still fits
	 * comfortably in 64 bits, so the machine can multiply limb by limb
	 * with a carry, like long multiplication on paper, with no overflow.
	 */

	if(e >= 0)
	{	/* dec *= 2^e */
		while(e > 0)
		{	k = e > 29 ? 29 : e;
			c = 0;
			for(j = 0; j < nd; j++)
			{	c += (uint64_t)dec[j] << k;
				dec[j] = (uint32_t)(c % DECBASE);
				c /= DECBASE;
			}
			while(c > 0)
			{	dec[nd++] = (uint32_t)(c % DECBASE);
				c /= DECBASE;
			}
			e -= k;
		}
	}
	else
	{	/* dec *= 5^(-e); the value is dec * 10^e */
		for(k = -e; k > 0; k -= d)
		{	d = k > 12 ? 12 : k;
			for(u = 1, i = d; i > 0; i--)
				u *= 5;
			c = 0;
			for(j = 0; j < nd; j++)
			{	c += (uint64_t)dec[j] * u;
				dec[j] = (uint32_t)(c % DECBASE);
				c /= DECBASE;
			}
			while(c > 0)
			{	dec[nd++] = (uint32_t)(c % DECBASE);
				c /= DECBASE;
			}
		}
	}

	/*
	 * Count the digits. The most significant (i.e., top) limb may hold
	 * fewer than nine digits, so count those first, then add nine for each
	 * lower limb. That gives the number of digits to the left of the
	 * decimal point (*decpt), adjusted by e in the negative case.
	 */

	for(k = 1, u = dec[nd-1]; u >= 10; u /= 10)
		k++;
	*decpt = 9 * (nd - 1) + k;
	if(e < 0)
		*decpt += e;

	/*
	 * Decide how many digits are needed: enough for the integer part, plus
	 * one extra "guard" digit for later rounding, plus the precision
	 * wanted by the caller. The total is capped to stop it overrunning the
	 * caller's buffer.
	 */

	n = ((format & SFFMT_EFORMAT) || *decpt <= 0) ? 1 : *decpt + 1;
	if(n_digit > 0)
		n += n_digit;
	if(n > lim)
		n = lim;
	if(n < 1)
		n = 1;

	/*
	 * Produce the formatted digits outpput. Walk the limbs from most
	 * significant to least, formatting each as nine characters in dig[],
	 * skipping the leading zeros of the top limb, and pad with '0' if the
	 * number had fewer significant digits than requested (e.g., 2^50 is
	 * exactly 1125899906842624, followed by as many zeros as the precision
	 * asks for).
	 */

	for(i = 0, j = nd - 1; j >= 0 && i < n; j--)
	{	/* translate the digits */
		for(u = dec[j], d = 8; d >= 0; d--)
		{	dig[d] = (char)('0' + u % 10);
			u /= 10;
		}
		for(d = j == nd - 1 ? 9 - k : 0; d < 9 && i < n; d++)
			dp[i++] = dig[d];
	}
	while(i < n)
		dp[i++] = '0';

	/*
	 * Return the digit count including the guard digit. That extra digit
	 * is not printed; it exists so the caller can round the last displayed
	 * digit correctly (ksh rounds half-up).
	 */

	return n;
}


char* _sfcvt(void*	vp,		/* pointer to value to convert	*/
	     char*	buf,		/* conversion goes here		*/
	     size_t	size,		/* size of buf			*/
	     ptrdiff_t	n_digit,	/* number of digits wanted	*/
	     int*	decpt,		/* to return decimal point	*/
	     int*	sign,		/* to return sign		*/
	     ptrdiff_t*	len,		/* return string length		*/
	     ptrdiff_t format)		/* conversion format		*/
{
	char			*sp;
	Sflong_t		n;
	char			*ep, *b, *endsp, *t;
	int			dect, x;
	_ast_flt_unsigned_max_t	m;

	static char		lx[] = "0123456789abcdef";
	static char		ux[] = "0123456789ABCDEF";

	*sign = *decpt = 0;

#if !_ast_fltmax_double
	if(format&SFFMT_LDOUBLE)
	{	Sfdouble_t	f = *(Sfdouble_t*)vp;

		if (isnan(f))
		{
#if _lib_signbit && _nan_signbit_inverted
			if (!signbit(f))
#elif _lib_signbit
			if (signbit(f))
#else
			if (f < 0)
#endif
				*sign = 1;
			return SFIO_NAN;
		}
		if (n = isinf(f))
		{
#if _lib_signbit
			if (signbit(f))
#else
			if (n < 0 || f < 0)
#endif
				*sign = 1;
			return SFIO_INF;
		}

#if _lib_signbit
		if (signbit(f))
#else
		if (f < 0.0 || f == 0.0 && neg0ld(f))
#endif
		{	f = -f;
			*sign = 1;
		}

		if(f < LDBL_MIN)
			return SFIO_ZERO;
		if(f > LDBL_MAX)
			return SFIO_INF;

		if(format & SFFMT_AFORMAT)
		{	Sfdouble_t	g;
			b = sp = buf;
			ep = (format & SFFMT_UPPER) ? ux : lx;
			if(n_digit <= 0 || (size_t)n_digit >= (size - 9))
				n_digit = (ptrdiff_t)size - 9;
			endsp = sp + n_digit + 1;

			g = frexpl(f, &x);
			*decpt = x;
			f = ldexpl(g, 8 * sizeof(m) - 3);

			for (;;)
			{	m = f;
				x = 8 * sizeof(m);
				while ((x -= 4) >= 0)
				{	*sp++ = ep[(m >> x) & 0xf];
					if (sp >= endsp)
						goto around;
				}
				f -= m;
				f = ldexpl(f, 8 * sizeof(m));
			}
		}

		/* exact decimal conversion of the significand */
		if(n_digit > 0 && (size_t)n_digit > size - 1)
			n_digit = (ptrdiff_t)(size - 1);
		n = sfdec(f, buf, (int)n_digit, format, (int)(size - 2), &dect);
		*decpt = dect;
		if(*decpt >= SFIO_IDIGITS)
			return SFIO_INF;

		b = buf;
		sp = ep = buf + n;
		endsp = buf + (size - 2);
	} else
#endif
	{	double	f = *(double*)vp;

		if(isnan(f))
		{
#if _lib_signbit && _nan_signbit_inverted
			if (!signbit(f))
#elif _lib_signbit
			if (signbit(f))
#else
			if (f < 0)
#endif
				*sign = 1;
			return SFIO_NAN;
		}
		if (n = isinf(f))
		{
#if _lib_signbit
			if (signbit(f))
#else
			if (n < 0 || f < 0)
#endif
				*sign = 1;
			return SFIO_INF;
		}

#if _lib_signbit
		if (signbit(f))
#else
		if (f < 0.0 || f == 0.0 && neg0d(f))
#endif
		{	f = -f;
			*sign = 1;
		}

		if(f < DBL_MIN)
			return SFIO_ZERO;
		if(f > DBL_MAX)
			return SFIO_INF;

		if(format & SFFMT_AFORMAT)
		{	double		g;
			b = sp = buf;
			ep = (format & SFFMT_UPPER) ? ux : lx;
			if(n_digit <= 0 || (size_t)n_digit >= (size - 9))
				n_digit = (ptrdiff_t)size - 9;
			endsp = sp + n_digit + 1;

			g = frexp(f, &x);
			*decpt = x;
			f = ldexp(g, 8 * sizeof(m) - 3);

			for (;;)
			{	m = f;
				x = 8 * sizeof(m);
				while ((x -= 4) >= 0)
				{	*sp++ = ep[(m >> x) & 0xf];
					if (sp >= endsp)
						goto around;
				}
				f -= m;
				f = ldexp(f, 8 * sizeof(m));
			}
		}
		/* exact decimal conversion of the significand */
		if(n_digit > 0 && (size_t)n_digit > size - 1)
			n_digit = (ptrdiff_t)(size - 1);
		n = sfdec((Sfdouble_t)f, buf, (int)n_digit, format, (int)(size - 2), &dect);
		*decpt = dect;
		if(*decpt >= SFIO_IDIGITS)
			return SFIO_INF;

		b = buf;
		sp = ep = buf + n;
		endsp = buf + (size - 2);
	}

	if(ep <= b)
		ep = b+1;
	else if(ep < endsp)
	{	/* round the last digit */
		if (!(format&SFFMT_EFORMAT) && *decpt < 0)
		{	if((sp += *decpt-1) < b)
			{	/* the rounding digit is an implicit zero */
				goto done;
			}
		}
		else
			--sp;
		*sp += 5;
		while(*sp > '9')
		{	if(sp > b)
			{	*sp = '0';
				*--sp += 1;
			}
			else
			{	/* next power of 10 and at beginning */
				*sp = '1';
				*decpt += 1;
				if(!(format&SFFMT_EFORMAT))
				{	/* add one more 0 for %f precision */
					if (sp != &ep[-1])
					{	/* prevents overwriting the previous 1 with 0 */
						ep[-1] = '0';
					}
					ep += 1;
				}
				break;
			}
		}
	}

 done:
	*--ep = '\0';
	if(len)
		*len = ep - b;
	return b;
 around:
	if (((m >> x) & 0xf) >= 8)
	{	t = sp - 1;
		for (;;)
		{	if (--t <= b)
			{	(*decpt)++;
				break;
			}
			switch (*t)
			{
			case 'f':
			case 'F':
				*t = '0';
				continue;
			case '9':
				*t = ep[10];
				break;
			default:
				(*t)++;
				break;
			}
			break;
		}
	}
	ep = sp + 1;
	goto done;
}
