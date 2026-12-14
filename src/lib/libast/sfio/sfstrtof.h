/***********************************************************************
*                                                                      *
*               This software is part of the ast package               *
*          Copyright (c) 1985-2011 AT&T Intellectual Property          *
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
*            Johnothan King <johnothanking@protonmail.com>             *
*                                                                      *
***********************************************************************/
/*
 * AT&T Research
 * Glenn Fowler & Phong Vo
 *
 * common header and implementation for
 *
 *	strtof		strtod		strtold		_sfdscan
 *	strntof		strntod		strntold
 *
 * define these macros to instantiate an implementation:
 *
 *	S2F_function	the function name
 *	S2F_static	<0:export =0:extern >0:static
 *	S2F_type	0:float 1:double 2:long.double
 *	S2F_qualifier	1 for optional [fFlL] qualifier suffix
 *	S2F_size	1 for interface with size_t second arg
 *	S2F_scan	1 for alternate interface with these arguments:
 *				void* handle
 *				int (*getchar)(void* handle, int flag)
 *			exactly one extra (*getchar)() is done, i.e.,
 *			the caller must do the pushback
 *				flag==0		get next char
 *				flag==1		no number seen
 *			return 0 on error or EOF
 */

#include "sfhdr.h"

/*
 * the default is _sfdscan for standalone sfio compatibility
 */

#if !defined(S2F_function)
#define S2F_function	_sfdscan
#define S2F_static	1
#define S2F_type	2
#define S2F_scan	1
#ifndef elementsof
#define elementsof(a)	(sizeof(a)/sizeof(a[0]))
#endif
#endif

#if S2F_type == 2 && _ast_fltmax_double
#undef	S2F_type
#define S2F_type	1
#endif

#if S2F_type == 0
#define S2F_number	float
#define S2F_ldexp	ldexp
#define S2F_mant_dig	FLT_MANT_DIG
#define S2F_min		(FLT_MIN)
#define S2F_max		(FLT_MAX)
#define S2F_exp_10_min	(FLT_MIN_10_EXP)
#define S2F_exp_10_max	(FLT_MAX_10_EXP)
#define S2F_exp_2_min	(FLT_MIN_EXP)
#define S2F_exp_2_max	(FLT_MAX_EXP)
#endif
#if S2F_type == 1
#define S2F_number	double
#define S2F_ldexp	ldexp
#define S2F_mant_dig	DBL_MANT_DIG
#define S2F_min		(DBL_MIN)
#define S2F_max		(DBL_MAX)
#define S2F_exp_10_min	(DBL_MIN_10_EXP)
#define S2F_exp_10_max	(DBL_MAX_10_EXP)
#define S2F_exp_2_min	(DBL_MIN_EXP)
#define S2F_exp_2_max	(DBL_MAX_EXP)
#endif
#if S2F_type == 2
#define S2F_number	long double
#define S2F_ldexp	ldexpl
#define S2F_mant_dig	LDBL_MANT_DIG
#define S2F_min		(LDBL_MIN)
#define S2F_max		(LDBL_MAX)
#define S2F_exp_10_min	(LDBL_MIN_10_EXP)
#define S2F_exp_10_max	(LDBL_MAX_10_EXP)
#define S2F_exp_2_min	(LDBL_MIN_EXP)
#define S2F_exp_2_max	(LDBL_MAX_EXP)
#endif

#if -S2F_exp_10_min < S2F_exp_10_max
#define S2F_exp_10_abs	(-S2F_exp_10_min)
#else
#define S2F_exp_10_abs	S2F_exp_10_max
#endif

/*
 * Maximum number of significant decimal digits that can ever affect a
 * correctly rounded result. A value exactly halfway between two adjacent
 * binary floating point numbers always has a finite decimal expansion: it is
 * an odd integer divided by a power of two, and dividing by 2^n is the same
 * as multiplying by 5^n and then moving the decimal point n places left. So
 * the expansion has roughly 0.7 * n significant digits, where n is at most
 * -S2F_exp_2_min + S2F_mant_dig. Retaining that many digits ensures that a
 * nonzero digit dropped after them can only matter if the retained digits
 * are exactly at such a midpoint; the digit loop records that case in the
 * "sticky" flag, which then rounds the value up.
 *
 * S2F_parts is the number of 19-digit chunks needed to hold that many digits.
 * S2F_bits is a generous upper bound, in bits, for the big integers used
 * below, with plenty of room left for the shifts.
 */

#define S2F_max_digits	(((-S2F_exp_2_min + S2F_mant_dig + 2) * 7) / 10 + 16)
#define S2F_parts	((S2F_max_digits + 18) / 19)
#define S2F_bits	(((S2F_max_digits + 32 + S2F_exp_10_abs + S2F_mant_dig) * 24) / 10 + S2F_mant_dig + 128)
#define S2F_limbs	((S2F_bits + 31) / 32 + 4)

#define S2F_batch	_ast_flt_unsigned_max_t

#ifndef ERANGE
#define ERANGE		EINVAL
#endif

#undef	ERR		/* who co-opted this namespace? */

#if S2F_scan

typedef int (*S2F_get_f)(void*, int);

#define ERR(e)
#define GET(p)		(*get)(p,0)
#define NON(p)		(*get)(p,1)
#define PUT(p)
#define REV(p,t,b)
#define SET(p,t,b)

#else

#define ERR(e)		(errno=(e))
#define NON(p)

#if S2F_size
#define GET(p)		(((p)<(z))?(*p++):(back=0))
#define PUT(p)		(end?(*end=(char*)p-back):NULL)
#define REV(p,t,b)	(p=t,back=b)
#define SET(p,t,b)	(t=p,b=back)
#else
#define GET(p)		(*p++)
#define PUT(p)		(end?(*end=(char*)p-1):NULL)
#define REV(p,t,b)	(p=t)
#define SET(p,t,b)	(t=p)
#endif

#endif

typedef struct S2F_part_s
{
	S2F_batch	batch;
	int		digits;
} S2F_part_t;

/*
 * Arbitrary precision unsigned integers, used to convert the decimal
 * significand exactly. A number is stored as an array of 32-bit "limbs" in
 * little-endian order: limb[0] holds the least significant 32 bits, limb[1]
 * the next 32 bits, and so on, and len is the number of limbs in use. It is
 * the same idea as writing the number in base 4294967296 instead of base 10.
 * Only the operations needed for one conversion are implemented: multiply or
 * add a small value, shift left, compare and divide. The division produces
 * the quotient bits one at a time by repeated compare-and-subtract, which is
 * acceptable because the quotient needs at most S2F_mant_dig + 1 bits.
 *
 * The quotient has its own small fixed-size type: four 32-bit limbs (128
 * bits) are always enough, as even a 64-bit long double mantissa needs only
 * 65 bits.
 */

typedef struct S2F_big_s
{
	int		len;
	uint32_t	limb[S2F_limbs];
} S2F_big_t;

typedef struct S2F_quad_s
{
	uint32_t	limb[4];
} S2F_quad_t;

/*
 * Return the number of significant bits of a: the position of its highest
 * set bit plus one. The result is zero for the number zero.
 */

static int
S2F_bigbits(S2F_big_t* a)
{
	int		i = a->len;
	uint32_t	w;
	int		b = 0;

	if (i <= 0)
		return 0;
	w = a->limb[--i];
	while (w)
	{
		b++;
		w >>= 1;
	}
	return i * 32 + b;
}

/*
 * Set a to the small value v, which must fit in a 64-bit unsigned integer.
 */

static void
S2F_bigset(S2F_big_t* a, uintmax_t v)
{
	a->len = 0;
	while (v)
	{
		a->limb[a->len++] = (uint32_t)v;
		v >>= 32;
	}
}

/*
 * Multiply a by the small value m in place, propagating the carry from one
 * limb to the next, just like long multiplication by a single digit.
 */

static void
S2F_bigmul(S2F_big_t* a, uint32_t m)
{
	int		i;
	uintmax_t	c = 0;
	uintmax_t	t;

	for (i = 0; i < a->len; i++)
	{
		t = (uintmax_t)a->limb[i] * m + c;
		a->limb[i] = (uint32_t)t;
		c = t >> 32;
	}
	if (c)
		a->limb[a->len++] = (uint32_t)c;
}

/*
 * Add the small value v to a in place, again propagating the carry.
 */

static void
S2F_bigadd(S2F_big_t* a, uintmax_t v)
{
	uint32_t	w[2];
	int		k;
	int		i;
	uintmax_t	c = 0;
	uintmax_t	t;

	w[0] = (uint32_t)v;
	w[1] = (uint32_t)(v >> 32);
	k = w[1] ? 2 : (w[0] ? 1 : 0);
	for (i = 0; i < k || c; i++)
	{
		t = (uintmax_t)(i < a->len ? a->limb[i] : 0) + (i < 2 ? w[i] : 0) + c;
		if (i < a->len)
			a->limb[i] = (uint32_t)t;
		else
			a->limb[a->len++] = (uint32_t)t;
		c = t >> 32;
	}
}

/*
 * Return the 32-bit word at bit position 32*i of b shifted left by k bits,
 * without modifying b. This is used to compare and subtract b << k one
 * word at a time instead of materialising the shifted value.
 */

static uint32_t
S2F_bigword(S2F_big_t* b, int i, int k)
{
	int		s = k >> 5;
	int		r = k & 31;
	int		j = i - s;
	uint32_t	w = 0;

	if (j >= 0 && j < b->len)
		w = b->limb[j];
	if (r)
	{
		w <<= r;
		if (j > 0 && j - 1 < b->len)
			w |= b->limb[j-1] >> (32 - r);
	}
	return w;
}

/*
 * Compare a with b shifted left by k bits. Return -1, 0 or 1 if a is less
 * than, equal to or greater than b << k.
 */

static int
S2F_bigcmp(S2F_big_t* a, S2F_big_t* b, int k)
{
	int		i;
	int		la = S2F_bigbits(a);
	int		lb = b->len ? S2F_bigbits(b) + k : 0;
	uint32_t	w;
	uint32_t	v;

	if (la != lb)
		return la < lb ? -1 : 1;
	for (i = (lb + 31) / 32 - 1; i >= 0; i--)
	{
		w = S2F_bigword(b, i, k);
		v = i < a->len ? a->limb[i] : 0;
		if (v != w)
			return v < w ? -1 : 1;
	}
	return 0;
}

/*
 * Subtract b << k from a in place. The caller has already checked that a is
 * not smaller than b << k, so the result is never negative.
 */

static void
S2F_bigsub(S2F_big_t* a, S2F_big_t* b, int k)
{
	int		n = (b->len ? S2F_bigbits(b) + k + 31 : 0) / 32 + 1;
	int		i;
	intmax_t	borrow = 0;
	intmax_t	t;

	if (a->len < n)
	{
		memset(&a->limb[a->len], 0, (size_t)(n - a->len) * sizeof(a->limb[0]));
		a->len = n;
	}
	for (i = 0; i < a->len; i++)
	{
		t = (intmax_t)a->limb[i] - S2F_bigword(b, i, k) - borrow;
		if (t < 0)
		{
			t += ((intmax_t)1 << 32);
			borrow = 1;
		}
		else
			borrow = 0;
		a->limb[i] = (uint32_t)t;
	}
	while (a->len > 0 && a->limb[a->len-1] == 0)
		a->len--;
}

/*
 * Shift a left by k bits in place.
 */

static void
S2F_bigshl(S2F_big_t* a, int k)
{
	int		s = k >> 5;
	int		r = k & 31;
	int		i;
	uint32_t	c;
	uint32_t	x;

	if (!a->len)
		return;
	if (r)
	{
		c = 0;
		for (i = 0; i < a->len; i++)
		{
			x = a->limb[i];
			a->limb[i] = (x << r) | c;
			c = x >> (32 - r);
		}
		if (c)
			a->limb[a->len++] = c;
	}
	if (s)
	{
		for (i = a->len - 1; i >= 0; i--)
			a->limb[i+s] = a->limb[i];
		memset(a->limb, 0, (size_t)s * sizeof(a->limb[0]));
		a->len += s;
	}
}

/*
 * Divide a by b. The quotient is stored in q and the remainder is left in a.
 * The quotient must fit in q (at most 128 bits). For each possible quotient
 * bit from the highest downwards, subtract b << bit if it fits, which sets
 * that quotient bit; this is binary long division.
 */

static void
S2F_bigdiv(S2F_big_t* a, S2F_big_t* b, S2F_quad_t* q)
{
	int		k = S2F_bigbits(a) - S2F_bigbits(b);

	q->limb[0] = q->limb[1] = q->limb[2] = q->limb[3] = 0;
	for (; k >= 0; k--)
	{
		if (S2F_bigcmp(a, b, k) >= 0)
		{
			S2F_bigsub(a, b, k);
			q->limb[k >> 5] |= (uint32_t)1 << (k & 31);
		}
	}
}

/*
 * Quotient helpers: test for an odd value, add one, shift right by one, test
 * for an exact power of two, and convert to floating point.
 */

static inline int
S2F_qodd(S2F_quad_t* q)
{
	return q->limb[0] & 1;
}

static inline void
S2F_qinc(S2F_quad_t* q)
{
	int		i;

	for (i = 0; i < 4; i++)
		if (++q->limb[i])
			break;
}

static inline void
S2F_qshr(S2F_quad_t* q)
{
	int		i;

	for (i = 0; i < 3; i++)
		q->limb[i] = (q->limb[i] >> 1) | (q->limb[i+1] << 31);
	q->limb[3] >>= 1;
}

static inline int
S2F_qpow2(S2F_quad_t* q, int k)
{
	int		i;

	for (i = 0; i < 4; i++)
		if (q->limb[i] != (i == (k >> 5) ? (uint32_t)1 << (k & 31) : 0))
			return 0;
	return 1;
}

static inline S2F_number
S2F_qvalue(S2F_quad_t* q)
{
	S2F_number	v = 0;
	int		i;

	for (i = 3; i >= 0; i--)
		v = S2F_ldexp(v, 32) + q->limb[i];
	return v;
}

/*
 * Convert the decimal significand stored in parts[] with decimal exponent
 * edec to a floating point value, rounding to nearest with ties to even.
 * sticky is nonzero if digits had to be discarded that were not all zero.
 * The result is the magnitude; the caller applies the sign.
 *
 * The value is D * 10^edec, where D is the integer formed by all the digits
 * kept in parts[]. Since 10^edec is 5^edec * 2^edec, that is the same as
 * (D * 5^edec) * 2^edec, and a negative edec turns the power of five into a
 * division. So the value can be written as num / den * 2^edec. The rest of
 * the function finds the binary exponent, uses integer division to obtain
 * exactly S2F_mant_dig significant bits of the quotient, and rounds those
 * bits to the nearest representable value.
 */

static S2F_number
S2F_decimal(S2F_part_t* parts, int part, intmax_t edec, int sticky)
{
	S2F_big_t	num;
	S2F_big_t	den;
	S2F_quad_t	q;
	S2F_number	v;
	intmax_t	k;
	int		i;
	int		ndig;
	int		b;
	int		s;
	int		c;
	int		d;

	/*
	 * Build the integer D from the digit chunks. Each chunk holds up to 19
	 * digits, and its 'digits' field records how many digit characters had
	 * been seen when the chunk was stored. The difference between two
	 * consecutive fields is the number of digits in the later chunk, so
	 * multiplying D by ten that many times moves the digits already
	 * collected left to make room, and adding the chunk appends its digits.
	 */

	S2F_bigset(&num, parts[0].batch);
	for (ndig = 0, k = (intmax_t)parts[0].batch; k; ndig++)
		k /= 10;
	ndig += parts[part-1].digits - parts[0].digits;
	for (i = 1; i < part; i++)
	{
		d = parts[i].digits - parts[i-1].digits;
		while (d-- > 0)
			S2F_bigmul(&num, 10);
		S2F_bigadd(&num, parts[i].batch);
	}

	/*
	 * ndig is the number of decimal digits of D, needed for the range
	 * checks below.
	 *
	 * Reject values that are certainly out of range before building the
	 * huge powers of five. The decimal exponent of the value is
	 * edec + ndig - 1 (for example, 123 * 10^-5 is 0.00123, exponent -3).
	 * If that is above the largest exponent the type can hold, the result
	 * can only be infinity. If even the highest possible digit position
	 * is below the smallest exponent minus the mantissa precision, the
	 * value can only round to zero, which is a range error. Both tests are
	 * very conservative; the exact rounding below decides borderline cases.
	 */

	if (edec + ndig - 1 > (intmax_t)S2F_exp_10_max)
	{
		ERR(ERANGE);
		return INFINITY;
	}
	if (edec + ndig <= (intmax_t)S2F_exp_10_min - S2F_mant_dig)
	{
		ERR(ERANGE);
		return 0;
	}

	/*
	 * Turn the value into num / den * 2^edec. If edec is positive, the
	 * numerator is multiplied by 5^edec; if edec is negative, the
	 * denominator is multiplied by 5^(-edec) instead. Multiplying 13
	 * digits at a time keeps the inner loop short: 5^13 fits in 32 bits.
	 */

	S2F_bigset(&den, 1);
	k = edec;
	if (k >= 0)
	{
		while (k >= 13)
		{
			S2F_bigmul(&num, 1220703125);	/* 5^13 */
			k -= 13;
		}
		while (k-- > 0)
			S2F_bigmul(&num, 5);
	}
	else
	{
		k = -k;
		while (k >= 13)
		{
			S2F_bigmul(&den, 1220703125);
			k -= 13;
		}
		while (k-- > 0)
			S2F_bigmul(&den, 5);
	}

	/*
	 * Find b, the binary exponent of the value, such that the value lies
	 * between 2^b and 2^(b+1). The difference between the bit lengths of
	 * num and den gives a first estimate, because the value is num / den
	 * scaled by 2^edec. The estimate can be one too high, so compare num
	 * with den shifted by the difference: if num is smaller, b is one less.
	 */

	b = S2F_bigbits(&num) - S2F_bigbits(&den) + (int)edec;
	k = (intmax_t)b - edec;
	if (k >= 0)
		c = S2F_bigcmp(&num, &den, (int)k);
	else
		c = -S2F_bigcmp(&den, &num, (int)-k);
	if (c < 0)
		b--;

	/*
	 * Make the quotient an integer with S2F_mant_dig bits. We want the
	 * value to be q * 2^k, so k is b - (S2F_mant_dig - 1): that puts the
	 * top bit of the value at the top of q and gives q exactly the
	 * precision of the type. For very small values k is clamped to the
	 * smallest exponent the type supports, so q gets fewer bits; that is
	 * the subnormal case. Since the value is num / den * 2^edec, shift num
	 * left by edec - k when that is positive, or den when it is negative,
	 * so that q = num / den is an integer. The division also leaves the
	 * remainder in num.
	 */

	k = b - (S2F_mant_dig - 1);
	if (k < (intmax_t)S2F_exp_2_min - S2F_mant_dig)
		k = (intmax_t)S2F_exp_2_min - S2F_mant_dig;
	s = (int)(edec - k);
	if (s >= 0)
		S2F_bigshl(&num, s);
	else
		S2F_bigshl(&den, -s);
	S2F_bigdiv(&num, &den, &q);

	/*
	 * Round to nearest. Doubling the remainder and comparing it with the
	 * denominator tells us whether the exact value is above or below the
	 * halfway point between q and q + 1. If it is above, round up. If it
	 * is exactly halfway, round to even: round up only if q is odd, or if
	 * digits were discarded after the kept ones (sticky), which makes the
	 * true value slightly larger than halfway. If rounding up carries into
	 * a new top bit, so q becomes 2^S2F_mant_dig, shift q right and bump the
	 * exponent.
	 */

	S2F_bigshl(&num, 1);
	c = S2F_bigcmp(&num, &den, 0);
	if (c > 0 || (c == 0 && (sticky || S2F_qodd(&q))))
		S2F_qinc(&q);
	if (S2F_qpow2(&q, S2F_mant_dig))
	{
		S2F_qshr(&q);
		k++;
	}

	/*
	 * q * 2^k is now the correctly rounded value. Converting q to
	 * floating point and scaling it by 2^k is exact, because q has no more
	 * bits than the type's precision. If k is above the largest exponent
	 * the type can represent, the value overflowed. Values below the
	 * smallest normal number are flushed to zero with a range error.
	 */

	if (k > (intmax_t)S2F_exp_2_max - S2F_mant_dig)
	{
		ERR(ERANGE);
		return INFINITY;
	}
	v = S2F_ldexp(S2F_qvalue(&q), (int)k);
	if (v < S2F_min)
	{
		ERR(ERANGE);
		return 0;
	}
	return v;
}

#if S2F_static > 0
static
#elif S2F_static < 0 || !defined(S2F_static)
extern
#endif
S2F_number
#if S2F_scan
S2F_function(void* s, S2F_get_f get)
#elif S2F_size
S2F_function(const char* str, size_t size, char** end)
#else
S2F_function(const char* str, char** end)
#endif
{
#if !S2F_scan
	uchar*		s = (uchar*)str;
#if S2F_size
	uchar*		z = s + size;
	int		back = 1;
	int		b;
#endif
	uchar*		t;
#endif
	S2F_batch	n;
	int		c;
	int		digits;
	int		m;
	uchar*		cv;
	int		negative;
	int		enegative;
	int		fraction;
	int		decimal = 0;
	int		thousand = 0;
	int		part = 0;
	int		back_part = 0;
	int		back_lastkept = 0;
	int		back_firstsig = -1;
	int		back_sticky = 0;
	int		firstsig = -1;
	int		lastkept = 0;
	int		sticky = 0;
	S2F_batch	back_n = 0;
	S2F_number	v;
	S2F_part_t	parts[S2F_parts];

	/*
	 * radix char and thousands separator are locale specific
	 */

	SFSETLOCALE(&decimal, &thousand);
	SFCVINIT();

	/*
	 * skip initial blanks
	 */

	do c = GET(s); while (isspace((unsigned char)c));
	SET(s, t, b);

	/*
	 * get the sign
	 */

	if ((negative = (c == '-')) || c == '+')
		c = GET(s);

	/*
	 * drop leading 0's
	 */

	digits = 0;
	fraction = -1;
	if (c == '0')
	{
		c = GET(s);
		if (c == 'x' || c == 'X')
		{
			/*
			 * hex floating point -- easy
			 */

			cv = _Sfcv36;
			v = 0;
			for (;;)
			{
				c = GET(s);
				if ((part = cv[c]) < 16)
				{
					digits++;
					v *= 16;
					v += part;
				}
				else if (c == decimal)
				{
					decimal = -1;
					fraction = digits;
				}
				else
					break;
			}
			m = 0;
			if (c == 'p' || c == 'P')
			{
				c = GET(s);
				if ((enegative = c == '-') || c == '+')
					c = GET(s);
				while (c >= '0' && c <= '9')
				{
					m = (m << 3) + (m << 1) + (c - '0');
					c = GET(s);
				}
				if (enegative)
					m = -m;
			}

#if S2F_qualifier

			/*
			 * consume the optional suffix
			 */

			switch (c)
			{
			case 'f':
			case 'F':
			case 'l':
			case 'L':
				c = GET(s);
				break;
			}
#endif
			PUT(s);
			if (v == 0)
				return negative ? -v : v;
			if (fraction >= 0)
				m -= 4 * (digits - fraction);
			if (m < S2F_exp_2_min)
			{
				if ((m -= S2F_exp_2_min) < S2F_exp_2_min)
				{
					ERR(ERANGE);
					return 0;
				}
				v = S2F_ldexp(v, S2F_exp_2_min);
			}
			else if (m > S2F_exp_2_max)
			{
				ERR(ERANGE);
				return negative ? -INFINITY : INFINITY;
			}
			v = S2F_ldexp(v, m);
			goto check;
		}
		while (c == '0')
			c = GET(s);
	}
	else if (c == decimal)
	{
		decimal = -1;
		fraction = 0;
		for (;;)
		{
			c = GET(s);
			if (c != '0')
				break;
			digits++;
		}
	}
	else if (c == 'i' || c == 'I')
	{
		if ((c = GET(s)) != 'n' && c != 'N' ||
		    (c = GET(s)) != 'f' && c != 'F')
		{
			REV(s, t, b);
			PUT(s);
			return 0;
		}
		c = GET(s);
		SET(s, t, b);
		if (((c)          == 'i' || c == 'I') &&
		    ((c = GET(s)) == 'n' || c == 'N') &&
		    ((c = GET(s)) == 'i' || c == 'I') &&
		    ((c = GET(s)) == 't' || c == 'T') &&
		    ((c = GET(s)) == 'y' || c == 'Y'))
		{
			c = GET(s);
			SET(s, t, b);
		}
		REV(s, t, b);
		PUT(s);
		return negative ? -INFINITY : INFINITY;
	}
	else if (c == 'n' || c == 'N')
	{
		if ((c = GET(s)) != 'a' && c != 'A' ||
		    (c = GET(s)) != 'n' && c != 'N')
		{
			REV(s, t, b);
			PUT(s);
			return 0;
		}
		do c = GET(s); while (c && !isspace((unsigned char)c));
		PUT(s);
		return negative ? -NAN : NAN;
	}
	else if (c < '1' || c > '9')
	{
		REV(s, t, b);
		PUT(s);
		NON(s);
		return 0;
	}

	/*
	 * consume the integral and fractional parts
	 */

	n = 0;
	m = 0;
	for (;;)
	{
		if (c >= '0' && c <= '9')
		{
			digits++;
			if (c != '0' && firstsig < 0)
				firstsig = digits;
			/*
			 * Only S2F_max_digits significant digits can affect the
			 * result; see the comment at its definition. If there is
			 * no more room, remember only whether a nonzero digit was
			 * dropped: the rounding code needs to know whether the
			 * true value is a little larger than the digits kept.
			 */

			if (part >= (int)elementsof(parts) ||
			    (firstsig > 0 && digits - firstsig >= S2F_max_digits))
			{
				if (c != '0')
					sticky = 1;
			}
			else
			{
				lastkept = digits;
				n = (n << 3) + (n << 1) + (S2F_batch)(c - '0');
				if (n >= ((~((S2F_batch)0)) / 10))
				{
					parts[part].batch = n;
					n = 0;
					parts[part].digits = lastkept;
					part++;
				}
			}
		}
		else if (m && (digits - m) != 3)
			break;
		else if (c == decimal)
		{
			decimal = -1;
			thousand = -1;
			m = 0;
			fraction = digits;
		}
		else if (c != thousand || (c == thousand && decimal == -1))
			break;
		else if (!(m = digits))
		{
			SET(s, t, b);
			break;
		}
		else
		{
			SET(s, t, b);
			back_n = n;
			back_part = part;
			back_lastkept = lastkept;
			back_firstsig = firstsig;
			back_sticky = sticky;
		}
		c = GET(s);
	}
	if (m && (digits - m) != 3)
	{
		REV(s, t, b);
		n = back_n;
		part = back_part;
		lastkept = back_lastkept;
		firstsig = back_firstsig;
		sticky = back_sticky;
	}

	/*
	 * don't forget the last part
	 */

	if (n && part < (int)elementsof(parts))
	{
		parts[part].batch = n;
		parts[part].digits = lastkept;
		part++;
	}

	/*
	 * consume the exponent
	 */

	if (fraction >= 0)
		digits = fraction;
	if (c == 'e' || c == 'E')
	{
		c = GET(s);
		if ((enegative = (c == '-')) || c == '+')
			c = GET(s);
		/*
		 * Parse the exponent. Only its magnitude matters, and it only
		 * needs to be large enough to be recognised as out of range,
		 * so stop counting at a hundred million: that prevents n and
		 * the int arithmetic on digits from overflowing.
		 */

		n = 0;
		while (c >= '0' && c <= '9')
		{
			if (n < 100000000)
				n = (n << 3) + (n << 1) + (S2F_batch)(c - '0');
			c = GET(s);
		}
		if (enegative)
			digits -= (int)n;
		else
			digits += (int)n;
	}

#if S2F_qualifier

	/*
	 * consume the optional suffix
	 */

	switch (c)
	{
	case 'f':
	case 'F':
	case 'l':
	case 'L':
		c = GET(s);
		break;
	}
#endif
	PUT(s);

	/*
	 * convert the decimal significand exactly and round it correctly
	 */

	if (!part)
		v = 0;
	else
		v = S2F_decimal(parts, part, (intmax_t)digits - parts[part-1].digits, sticky);
	goto done;

	/*
	 * check the range
	 */

 check:
	if (v < S2F_min)
	{
		ERR(ERANGE);
		v = 0;
	}
	else if (v > S2F_max)
	{
		ERR(ERANGE);
		v = INFINITY;
	}

	/*
	 * done
	 */

 done:
	return negative ? -v : v;
}
