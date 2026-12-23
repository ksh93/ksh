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
*                                                                      *
***********************************************************************/

/*
 * D. G. Korn
 * AT&T Labs
 *
 * arithmetic expression evaluator
 *
 * this version compiles the expression onto a stack
 *	 and has a separate executor
 */

#include	"FEATURE/options"
#include	"streval.h"
#include	<ctype.h>
#include	<error.h>
#include	"FEATURE/externs"

#ifndef ERROR_dictionary
#   define ERROR_dictionary(s)	(s)
#endif
#ifndef SH_DICT
#   define SH_DICT	"libshell"
#endif

#define MAXLEVEL	1024
#define SMALL_STACK	12

/*
 * The following are used with tokenbits() macro
 */
#define T_OP		0x3f		/* mask for operator number */
#define T_BINARY	0x40		/* binary operators */
#define T_NOFLOAT	0x80		/* non floating point operator */
#define A_LVALUE	(2*MAXPREC+2)

#define pow2size(x)		((x)<=2?2:(x)<=4?4:(x)<=8?8:(x)<=16?16:(x)<=32?32:64)
#define round(x,size)		(((x)+(size)-1)&~((size)-1))
#define stkpush(stk,v,val,type)	((((v)->offset=round(stktell(stk),pow2size(sizeof(type)))),\
				stkseek(stk,(v)->offset+(ssize_t)sizeof(type)), \
				*((type*)stkptr(stk,(v)->offset)) = (val)),(v)->offset)
#define roundptr(ep,cp,type)	(((unsigned char*)(ep))+round(cp-((unsigned char*)(ep)),pow2size(sizeof(type))))

struct vars				/* vars stacked per invocation */
{
	const char	*expr;		/* current expression */
	const char	*nextchr;	/* next char in current expression */
	const char	*errchr; 	/* next char after error	*/
	const char	*errstr;	/* error string			*/
	ptrdiff_t	offset;		/* offset for pushchr macro	*/
	ptrdiff_t	staksize;	/* current stack size needed	*/
	ptrdiff_t	stakmaxsize;	/* maximum stack size needed	*/
	int		flags;		/* ARITH_* bit flags		*/
	int		infun;		/* incremented by comma inside function	*/
	Sfdouble_t	(*convert)(const char**,struct lval*,int,Sfdouble_t);
	struct lval	errmsg;	 	/* error message text		*/
	unsigned int	paren;	 	/* parenthesis level		*/
};

typedef Sfdouble_t (*Math_f)(Sfdouble_t,...);
typedef Sfdouble_t (*Math_1f_f)(Sfdouble_t);
typedef int	   (*Math_1i_f)(Sfdouble_t);
typedef Sfdouble_t (*Math_2f_f)(Sfdouble_t,Sfdouble_t);
typedef Sfdouble_t (*Math_2f_i)(Sfdouble_t,int);
typedef int        (*Math_2i_f)(Sfdouble_t,Sfdouble_t);
typedef Sfdouble_t (*Math_3f_f)(Sfdouble_t,Sfdouble_t,Sfdouble_t);
typedef int        (*Math_3i_f)(Sfdouble_t,Sfdouble_t,Sfdouble_t);

#define getchr(vp)	(*(unsigned char*)((vp)->nextchr++))
#define peekchr(vp)	(*(unsigned char*)((vp)->nextchr))
#define ungetchr(vp)	((vp)->nextchr--)

/*
 * convert ASCII char to math expression token
 */
#define getop(c)	(((c) >= ((ssize_t)sizeof(strval_states)))? \
				((c)=='|'?A_OR:((c)=='^'?A_XOR:((c)=='~'?A_TILDE:A_REG))):\
				strval_states[(c)])

#define seterror(v,msg)		_seterror(v,ERROR_dictionary(msg))
#define ERROR(vp,msg)		return seterror((vp),msg)

/*
 * set error message string and return 0
 */
static COLD int _seterror(struct vars *vp,const char *msg)
{
	if(!vp->errmsg.value)
		vp->errmsg.value = (char*)msg;
	vp->errchr = vp->nextchr;
	vp->nextchr = "";
	return 0;
}

static COLD noreturn void arith_error(const char *message,const char *expr)
{
	errormsg(SH_DICT, ERROR_exit(1), message, expr);
	UNREACHABLE();
}

#if _ast_no_um2fm
static Sfdouble_t U2F(Sfulong_t u)
{
	Sflong_t	s = u;
	Sfdouble_t	f;

	if (s >= 0)
		return s;
	s = u / 2;
	f = s;
	f *= 2;
	if (u & 1)
		f++;
	return f;
}
#else
#define U2F(x)		x
#endif

/*
 * Safely cast a float f to an unsigned integer. Casting a float to an unsigned integer is undefined
 * behaviour if it is negative (and the real-world behaviour in fact differs between x86_64 and ARM
 * architectures). So, if f is negative, we invert the sign using the unary minus, do the typecast on
 * that, and then do another unary minus operation -- at which point we're performing a unary minus on
 * a positive unsigned integer value, which is well-defined behaviour in C and yields a positive
 * wrapped-around unsigned integer value, which is fine to typecast back to a float type.
 */
static inline Sfulong_t F2U(Sfdouble_t f)
{
	return f < 0 ? -((Sfulong_t)-f) : (Sfulong_t)f;
}

/*
 * Convert an integer-valued Sfdouble_t to its 64-bit unsigned
 * representation, wrapping modulo 2**64 if necessary. Unlike a direct
 * float-to-integer cast, this is well defined for all finite values.
 * Note that -LDBL_LLONG_MIN (2**63) and twice that (2**64) are exact even
 * on platforms where Sfdouble_t is double and LDBL_LLONG_MAX rounds up.
 */
#define LDBL_LLONG_LIMIT	(-LDBL_LLONG_MIN)
#define LDBL_ULLONG_LIMIT	(2 * LDBL_LLONG_LIMIT)

static inline Sfulong_t F2U_mod(Sfdouble_t f)
{
	Sfulong_t	u;
	if(!isfinite(f))
		return 0;
	if(f < 0)
	{
		f = -f;
		if(f >= LDBL_ULLONG_LIMIT)
			f = fmodl(f, LDBL_ULLONG_LIMIT);
		u = (Sfulong_t)f;
		return -u;
	}
	if(f >= LDBL_ULLONG_LIMIT)
		f = fmodl(f, LDBL_ULLONG_LIMIT);
	return (Sfulong_t)f;
}

/*
 * Return the integer type flag for a value: 2 if it is outside the
 * signed range (or was already marked unsigned), otherwise 0.
 */
static inline int int_type(Sfdouble_t f, int type)
{
	if(type == 2 || f < LDBL_LLONG_MIN || f >= LDBL_LLONG_LIMIT)
		return 2;
	return 0;
}

/*
 * Merge the type flags of the operands of a binary operation.
 */
static inline int type_merge(int a, int b)
{
	if(a == 1 || b == 1)
		return 1;
	if(a == 2 || b == 2)
		return 2;
	return 0;
}

Sfdouble_t	arith_exec(Arith_t *ep)
{
	Sfdouble_t	num=0,*dp,*sp;
	unsigned char	*cp = ep->code;
	ptrdiff_t	c;
	int		type=0;
	char		*tp;
	Sfdouble_t	small_stack[SMALL_STACK+1],arg[9];
	const char	*ptr = "";
	char		*lastval=NULL;
	int		lastsub=0;
	Math_f		fun;
	struct lval	node = {
		.flags = ep->flags,
		.expr = ep->expr,
		.elen = ep->elen
	};
	if(sh.arithrecursion++ >= MAXLEVEL)
	{
		arith_error(e_recursive,ep->expr);
		UNREACHABLE();
	}
	if(ep->staksize < SMALL_STACK)
		sp = small_stack;
	else
		sp = stkalloc(sh.stk,(size_t)ep->staksize*(sizeof(Sfdouble_t)+1));
	tp = (char*)(sp+ep->staksize);
	tp--,sp--;
	while(c = *cp++)
	{
		if(c&T_NOFLOAT)
		{
			if(type==1 || ((c&T_BINARY) && (c&T_OP)!=A_MOD  && tp[-1]==1))
				arith_error(e_incompatible,ep->expr);
		}
		switch(c&T_OP)
		{
		    case A_JMP: case A_JMPZ: case A_JMPNZ:
			c &= T_OP;
			cp = roundptr(ep,cp,ptrdiff_t);
			if((c==A_JMPZ && num) || (c==A_JMPNZ &&!num))
				cp += sizeof(ptrdiff_t);
			else
				cp = (unsigned char*)ep + *((ptrdiff_t*)cp);
			continue;
		    case A_NOTNOT:
			num = (num!=0);
			type=0;
			break;
		    case A_PLUSPLUS:
			node.nosub = -1;
			(*ep->fun)(&ptr,&node,ASSIGN,num+1);
			break;
		    case A_MINUSMINUS:
			node.nosub = -1;
			(*ep->fun)(&ptr,&node,ASSIGN,num-1);
			break;
		    case A_INCR:
			num = num+1;
			node.nosub = -1;
			num = (*ep->fun)(&ptr,&node,ASSIGN,num);
			break;
		    case A_DECR:
			num = num-1;
			node.nosub = -1;
			num = (*ep->fun)(&ptr,&node,ASSIGN,num);
			break;
		    case A_SWAP:
			num = sp[-1];
			sp[-1] = *sp;
			type = tp[-1];
			tp[-1] = *tp;
			break;
		    case A_POP:
			sp--;
			continue;
		    case A_ASSIGNOP1:
			node.flags |= ARITH_ASSIGNOP;
			/* FALLTHROUGH */
		    case A_PUSHV:
			cp = roundptr(ep,cp,Sfdouble_t*);
			dp = *((Sfdouble_t**)cp);
			cp += sizeof(Sfdouble_t*);
			c = *(ptrdiff_t*)cp;
			cp += sizeof(ptrdiff_t);
			lastval = node.value = (char*)dp;
			if(node.sub_idx = c)
				lastval = NULL;
			node.isfloat=0;
			node.level = sh.arithrecursion;
			node.nosub = 0;
			num = (*ep->fun)(&ptr,&node,VALUE,num);
			if(node.flags & ARITH_ASSIGNOP)
			{
				lastsub = node.nosub;
				node.nosub = 0;
				node.flags &= ~ARITH_ASSIGNOP;
			}
			if(node.value != (char*)dp)
				arith_error(node.value,ptr);
			*++sp = num;
			type = node.isfloat;
			/*
			 * Values outside the signed range but within the unsigned
			 * range get type 2. Use exact exclusive bounds again: on
			 * platforms where Sfdouble_t is double, LDBL_LLONG_MAX
			 * rounds up to 2**63, but -LDBL_LLONG_MIN is exact.
			 */
			if(type == 1 || !isfinite(num) || num < LDBL_LLONG_MIN
				|| num >= LDBL_ULLONG_LIMIT || truncl(num) != num)
				type = 1;
			else if(num >= LDBL_LLONG_LIMIT)
				type = 2;
			else
				type = 0;
			*++tp = (char)type;
			c = 0;
			break;
		    case A_ENUM:
			node.isenum = 1;
			continue;
		    case A_ASSIGNOP:
			node.nosub = lastsub;
			/* FALLTHROUGH */
		    case A_STORE:
			cp = roundptr(ep,cp,Sfdouble_t*);
			dp = *((Sfdouble_t**)cp);
			cp += sizeof(Sfdouble_t*);
			c = *(ptrdiff_t*)cp;
			if(c<0)
				c = 0;
			cp += sizeof(ptrdiff_t);
			node.value = (char*)dp;
			node.sub_idx = c;
			if(lastval)
				node.isenum = 1;
			node.enum_p = NULL;
			num = (*ep->fun)(&ptr,&node,ASSIGN,num);
			if(lastval && node.enum_p)
			{
				Sfdouble_t r;
				node.sub_idx = 0;
				node.value = lastval;
				r =  (*ep->fun)(&ptr,&node,VALUE,num);
				if(r!=num)
				{
					node.sub_idx = c;
					node.value = (char*)dp;
					num = (*ep->fun)(&ptr,&node,ASSIGN,r);
				}

			}
			lastval = NULL;
			c=0;
			break;
		    case A_PUSHF:
			cp = roundptr(ep,cp,Math_f);
			*++sp = (Sfdouble_t)(cp-ep->code);
			cp += sizeof(Math_f);
			*++tp = (char)*cp++;
			continue;
		    case A_PUSHN:
			cp = roundptr(ep,cp,Sfdouble_t);
			num = *((Sfdouble_t*)cp);
			cp += sizeof(Sfdouble_t);
			*++sp = num;
			type = (int)*cp++;
			*++tp = (char)type;
			break;
		    case A_NOT:
			type=0;
			num = !num;
			break;
		    case A_UMINUS:
			num = -num;
			break;
		    case A_TILDE:
			if(type == 2 || num < LDBL_LLONG_MIN || num >= LDBL_LLONG_LIMIT)
			{
				num = U2F(~F2U_mod(num));
				type = int_type(num, 0);
			}
			else
			{
				num = ~((Sflong_t)num);
				type = 0;
			}
			break;
		    case A_PLUS:
			num += sp[-1];
			break;
		    case A_MINUS:
			num = sp[-1] - num;
			break;
		    case A_TIMES:
			num *= sp[-1];
			break;
		    case A_POW:
			num = pow(sp[-1],num);
			break;
		    case A_MOD:
			if(F2U(num)==0)
				arith_error(e_divzero,ep->expr);
			/* -LDBL_LLONG_MIN is exact (2**63) even where LDBL_LLONG_MAX rounds to it */
			if(type==2 || tp[-1]==2 ||
				((sp[-1] >= -LDBL_LLONG_MIN || num >= -LDBL_LLONG_MIN) && sp[-1] >= 0 && num >= 0))
				num = U2F(F2U(sp[-1]) % F2U(num));
			else if(sp[-1] < LDBL_LLONG_MIN || sp[-1] >= -LDBL_LLONG_MIN ||
				num < LDBL_LLONG_MIN || num >= -LDBL_LLONG_MIN)
			{
				/* compute with unsigned magnitudes to avoid loss of precision */
				Sfulong_t	ux = sp[-1] < 0 ? F2U(-sp[-1]) : F2U(sp[-1]);
				Sfulong_t	uy = num < 0 ? F2U(-num) : F2U(num);
				Sfulong_t	r = ux % uy;
				int		neg = sp[-1] < 0;
				num = U2F(r);
				if(r && neg)
					num = -num;
			}
			else
			{
				Sflong_t x = (Sflong_t)sp[-1];
				Sflong_t y = (Sflong_t)num;
				/* avoid SIGFPE on x86_64 upon LLONG_MIN % -1 */
				num = (x==LLONG_MIN && y==-1) ? 0 : (Sfdouble_t)(x % y);
			}
			break;
		    case A_DIV:
			if(type==1 || tp[-1]==1)
			{
				num = sp[-1]/num;
				type = 1;
			}
			else if(F2U(num)==0)
				arith_error(e_divzero,ep->expr);
			else if(type==2 || tp[-1]==2 || sp[-1] >= -LDBL_LLONG_MIN ||
				sp[-1] < LDBL_LLONG_MIN || num >= -LDBL_LLONG_MIN || num < LDBL_LLONG_MIN)
			{
				/* compute with unsigned magnitudes to avoid overflow (UB) and loss of precision */
				Sfulong_t	ux = sp[-1] < 0 ? F2U(-sp[-1]) : F2U(sp[-1]);
				Sfulong_t	uy = num < 0 ? F2U(-num) : F2U(num);
				Sfulong_t	q = ux / uy;
				int		neg = (sp[-1] < 0) != (num < 0);
				num = U2F(q);
				if(q && neg)
					num = -num;
			}
			else
			{
				Sflong_t x = (Sflong_t)sp[-1];
				Sflong_t y = (Sflong_t)num;
				/* avoid SIGFPE on x86_64 upon (Sfdouble_t)(-LLONG_MIN / -1) */
				if(x==LLONG_MIN && y==-1)
					num = LDBL_LLONG_LIMIT;
				else
					num = (Sfdouble_t)(x / y);
			}
			break;
		    case A_LSHIFT:
		    case A_RSHIFT:
		    {
			if(isnan(num) || num < 0 || num >= CHAR_BIT*sizeof(Sfulong_t))
			{
				num = 0;
				type = 0;
			}
			else
			{
				unsigned int shift = (unsigned int)num;
				if(type == 2 || tp[-1] == 2 || sp[-1] < LDBL_LLONG_MIN || sp[-1] >= LDBL_LLONG_LIMIT)
				{
					if((c & T_OP) == A_LSHIFT)
						num = U2F(F2U_mod(sp[-1]) << shift);
					else
						num = U2F(F2U_mod(sp[-1]) >> shift);
					type = int_type(num, 0);
				}
				else
				{
					if((c & T_OP) == A_LSHIFT)
						num = (Sflong_t)((Sfulong_t)(Sflong_t)sp[-1] << shift);
					else
						num = (Sflong_t)sp[-1] >> shift;
					type = 0;
				}
			}
			break;
		    }
		    case A_XOR:
		    case A_OR:
		    case A_AND:
			if(type == 2 || tp[-1] == 2 || sp[-1] < LDBL_LLONG_MIN || sp[-1] >= LDBL_LLONG_LIMIT
				|| num < LDBL_LLONG_MIN || num >= LDBL_LLONG_LIMIT)
			{
				Sfulong_t x = F2U_mod(sp[-1]);
				Sfulong_t y = F2U_mod(num);
				Sfulong_t r;
				if((c & T_OP) == A_XOR)
					r = x ^ y;
				else if((c & T_OP) == A_OR)
					r = x | y;
				else
					r = x & y;
				num = U2F(r);
				type = int_type(num, 0);
			}
			else
			{
				if((c & T_OP) == A_XOR)
					num = (Sflong_t)sp[-1] ^ (Sflong_t)num;
				else if((c & T_OP) == A_OR)
					num = (Sflong_t)sp[-1] | (Sflong_t)num;
				else
					num = (Sflong_t)sp[-1] & (Sflong_t)num;
				type = 0;
			}
			break;
		    case A_EQ:
			num = (sp[-1]==num);
			type=0;
			break;
		    case A_NEQ:
			num = (sp[-1]!=num);
			type=0;
			break;
		    case A_LE:
			num = (sp[-1]<=num);
			type=0;
			break;
		    case A_GE:
			num = (sp[-1]>=num);
			type=0;
			break;
		    case A_GT:
			num = (sp[-1]>num);
			type=0;
			break;
		    case A_LT:
			num = (sp[-1]<num);
			type=0;
			break;
		    case A_CALL1F:
			sp--,tp--;
			fun = *((Math_f*)(ep->code+(int)(*sp)));
			type = *tp;
			if(c&T_BINARY)
			{
				c &= ~T_BINARY;
				arg[0] = num;
				arg[1] = 0;
				num = sh_mathfun(fun,1,arg);
				break;
			}
			num = (*((Math_1f_f)fun))(num);
			break;
		    case A_CALL1I:
			sp--,tp--;
			fun = *((Math_f*)(ep->code+(int)(*sp)));
			type = *tp;
			num = (*((Math_1i_f)fun))(num);
			break;
		    case A_CALL2F:
			sp-=2,tp-=2;
			fun = *((Math_f*)(ep->code+(int)(*sp)));
			type = *tp;
			if(c&T_BINARY)
			{
				c &= ~T_BINARY;
				arg[0] = sp[1];
				arg[1] = num;
				arg[2] = 0;
				num = sh_mathfun(fun,2,arg);
				break;
			}
			if(c&T_NOFLOAT)
				num = (*((Math_2f_i)fun))(sp[1],(int)num);
			else
				num = (*((Math_2f_f)fun))(sp[1],num);
			break;
		    case A_CALL2I:
			sp-=2,tp-=2;
			fun = *((Math_f*)(ep->code+(int)(*sp)));
			type = *tp;
			num = (*((Math_2i_f)fun))(sp[1],num);
			break;
		    case A_CALL3F:
			sp-=3,tp-=3;
			fun = *((Math_f*)(ep->code+(int)(*sp)));
			type = *tp;
			if(c&T_BINARY)
			{
				c &= ~T_BINARY;
				arg[0] = sp[1];
				arg[1] = sp[2];
				arg[2] = num;
				arg[3] = 0;
				num = sh_mathfun(fun,3,arg);
				break;
			}
			num = (*((Math_3f_f)fun))(sp[1],sp[2],num);
			break;
		}
		if(c)
			lastval = NULL;
		if(c&T_BINARY)
		{
			node.enum_p = NULL;
			sp--,tp--;
			type = type_merge(type, *tp);
		}
		*sp = num;
		*tp = (char)type;
	}
	if(sh.arithrecursion>0)
		sh.arithrecursion--;
	if(type==0 && !num)
		num = 0;
	return num;
}

/*
 * This returns operator tokens or A_REG or A_NUM
 */
static int gettok(struct vars *vp)
{
	int c,op;
	vp->errchr = vp->nextchr;
	while(1)
	{
		c = getchr(vp);
		switch(op=getop(c))
		{
		    case 0:
			vp->errchr = vp->nextchr;
			continue;
		    case A_EOF:
			vp->nextchr--;
			break;
		    case A_COMMA:
			if(sh.radixpoint==',' && (c=peekchr(vp))>='0' && c<='9')
			{
				op = A_DIG;
				goto keep;
			}
			break;
		    case A_DOT:
			if((c=peekchr(vp))>='0' && c<='9')
				op = A_DIG;
			else
				op = A_REG;
			/* FALLTHROUGH */
		    case A_DIG: case A_REG: case A_LIT:
		    keep:
			ungetchr(vp);
			break;
		    case A_QUEST:
			if(peekchr(vp)==':')
			{
				getchr(vp);
				op = A_QCOLON;
			}
			break;
		    case A_LT:	case A_GT:
			if(peekchr(vp)==c)
			{
				getchr(vp);
				op -= 2;
				break;
			}
			/* FALLTHROUGH */
		    case A_NOT:	case A_COLON:
			c = '=';
			/* FALLTHROUGH */
		    case A_ASSIGN:
		    case A_TIMES:
		    case A_PLUS:	case A_MINUS:
		    case A_OR:	case A_AND:
			if(peekchr(vp)==c)
			{
				getchr(vp);
				op--;
			}
		}
		return op;
	}
}

/*
 * evaluate a subexpression with precedence
 */
static int expr(struct vars *vp,int precedence)
{
	int		c, op;
	int		invalid,wasop=0;
	struct lval	lvalue,assignop;
	const char	*pos;
	Sfdouble_t	d;

	lvalue.value = NULL;
	lvalue.nargs = 0;
	lvalue.fun = NULL;
	assignop.sub_idx = 0;  /* silence gcc warning */
again:
	op = gettok(vp);
	c = 2*MAXPREC+1;
	switch(op)
	{
	    case A_PLUS:
		goto again;
	    case A_EOF:
		if(precedence>2)
			ERROR(vp,e_moretokens);
		return 1;
	    case A_MINUS:
		op =  A_UMINUS;
		goto common;
	    case A_NOT:
		goto common;
	    case A_MINUSMINUS:
		c = A_LVALUE;
		op = A_DECR|T_NOFLOAT;
		goto common;
	    case A_PLUSPLUS:
		c = A_LVALUE;
		op = A_INCR|T_NOFLOAT;
		/* FALLTHROUGH */
	    case A_TILDE:
		op |= T_NOFLOAT;
	    common:
		if(!expr(vp,c))
			return 0;
		sfputc(sh.stk,op);
		break;
	    default:
		vp->nextchr = vp->errchr;
		wasop = 1;
	}
	invalid = wasop;
	while(1)
	{
		assignop.value = NULL;
		op = gettok(vp);
		if(op==A_DIG || op==A_REG || op==A_LIT)
		{
			if(!wasop)
				ERROR(vp,e_synbad);
			goto number;
		}
		if(wasop++ && op!=A_LPAR)
			ERROR(vp,e_synbad);
		/* check for assignment operation */
		if(peekchr(vp)== '=' && !(strval_precedence[op]&NOASSIGN))
		{
			if((!lvalue.value || precedence > 3))
				ERROR(vp,e_notlvalue);
			if(precedence==3)
				precedence = 2;
			assignop = lvalue;
			getchr(vp);
			c = 3;
		}
		else
		{
			c = (strval_precedence[op]&PRECMASK);
			if(c==MAXPREC || op==A_POW)
				c++;
			c *= 2;
		}
		/* from here on c is the new precedence level */
		if(lvalue.value && (op!=A_ASSIGN))
		{
			if(vp->staksize++>=vp->stakmaxsize)
				vp->stakmaxsize = vp->staksize;
			if(op==A_EQ || op==A_NEQ)
				sfputc(sh.stk,A_ENUM);
			sfputc(sh.stk,assignop.value?A_ASSIGNOP1:A_PUSHV);
			stkpush(sh.stk,vp,lvalue.value,char*);
			if(lvalue.sub_idx < 0)
				lvalue.sub_idx = 0;
			stkpush(sh.stk,vp,lvalue.sub_idx,ptrdiff_t);
			if(vp->nextchr==NULL)
				ERROR(vp,e_number);
			if(!(strval_precedence[op]&SEQPOINT))
				lvalue.value = NULL;
			invalid = 0;
		}
		else if(precedence==A_LVALUE)
			ERROR(vp,e_notlvalue);
		if(invalid && op>A_ASSIGN)
			ERROR(vp,e_synbad);
		if(precedence >= c)
			goto done;
		if(strval_precedence[op]&RASSOC)
			c--;
		if((c < (2*MAXPREC+1)) && !(strval_precedence[op]&SEQPOINT))
		{
			wasop = 0;
			if(!expr(vp,c))
				return 0;
		}
		switch(op)
		{
		case A_RPAR:
			if(!vp->paren)
				ERROR(vp,e_paren);
			if(invalid)
				ERROR(vp,e_synbad);
			goto done;

		case A_COMMA:
			wasop = 0;
			if(vp->infun)
				vp->infun++;
			else
			{
				sfputc(sh.stk,A_POP);
				vp->staksize--;
			}
			if(!expr(vp,c))
			{
				stkseek(sh.stk,stktell(sh.stk)-1);
				return 0;
			}
			lvalue.value = NULL;
			break;

		case A_LPAR:
		{
			int		infun = vp->infun;
			int		userfun = 0;
			Sfdouble_t	(*fun)(Sfdouble_t, ...);
			short		nargs = lvalue.nargs;
			if(nargs<0)
				nargs = nargs * -1;
			fun = lvalue.fun;
			lvalue.fun = NULL;
			if(fun)
			{
				if(vp->staksize++>=vp->stakmaxsize)
					vp->stakmaxsize = vp->staksize;
				vp->infun=1;
				if(lvalue.nargs < 0)
					userfun = T_BINARY;
				else if(lvalue.nargs & 040)
					userfun = T_NOFLOAT;
				sfputc(sh.stk,A_PUSHF);
				stkpush(sh.stk,vp,fun,Math_f);
				sfputc(sh.stk,1);
			}
			else
				vp->infun = 0;
			if(!invalid)
				ERROR(vp,e_synbad);
			vp->paren++;
			if(!expr(vp,1))
				return 0;
			vp->paren--;
			if(fun)
			{
				short x = (nargs & 010) ? 2 : -1;
				nargs &= 7;
				if(vp->infun != nargs)
					ERROR(vp,e_argcount);
				if((vp->staksize+=nargs)>=vp->stakmaxsize)
					vp->stakmaxsize = vp->staksize+nargs;
				sfputc(sh.stk,A_CALL1F+userfun+nargs+x);
				vp->staksize -= nargs;
			}
			vp->infun = infun;
			if (gettok(vp) != A_RPAR)
				ERROR(vp,e_paren);
			wasop = 0;
			break;
		}

		case A_PLUSPLUS:
		case A_MINUSMINUS:
			wasop=0;
			op |= T_NOFLOAT;
			/* FALLTHROUGH */
		case A_ASSIGN:
			if(!lvalue.value)
				ERROR(vp,e_notlvalue);
			if(op==A_ASSIGN)
			{
				sfputc(sh.stk,A_STORE);
				stkpush(sh.stk,vp,lvalue.value,char*);
				stkpush(sh.stk,vp,lvalue.sub_idx,ptrdiff_t);
				vp->staksize--;
			}
			else
				sfputc(sh.stk,op);
			lvalue.value = NULL;
			break;

		case A_QUEST:
		{
			ptrdiff_t offset1,offset2;
			sfputc(sh.stk,A_JMPZ);
			offset1 = stkpush(sh.stk,vp,0,ptrdiff_t);
			sfputc(sh.stk,A_POP);
			if(!expr(vp,1))
				return 0;
			if(gettok(vp)!=A_COLON)
				ERROR(vp,e_questcolon);
			sfputc(sh.stk,A_JMP);
			offset2 = stkpush(sh.stk,vp,0,ptrdiff_t);
			*((ptrdiff_t*)stkptr(sh.stk,offset1)) = (ptrdiff_t)stktell(sh.stk);
			sfputc(sh.stk,A_POP);
			if(!expr(vp,3))
				return 0;
			*((ptrdiff_t*)stkptr(sh.stk,offset2)) = (ptrdiff_t)stktell(sh.stk);
			lvalue.value = NULL;
			wasop = 0;
			break;
		}

		case A_COLON:
			ERROR(vp,e_badcolon);
			break;

		case A_QCOLON:
		case A_ANDAND:
		case A_OROR:
		{
			ptrdiff_t offset;
			if(op==A_ANDAND)
				op = A_JMPZ;
			else
				op = A_JMPNZ;
			sfputc(sh.stk,op);
			offset = stkpush(sh.stk,vp,0,ptrdiff_t);
			sfputc(sh.stk,A_POP);
			if(!expr(vp,c))
				return 0;
			*((ptrdiff_t*)stkptr(sh.stk,offset)) = stktell(sh.stk);
			if(op!=A_QCOLON)
				sfputc(sh.stk,A_NOTNOT);
			lvalue.value = NULL;
			wasop=0;
			break;
		}
		case A_AND:	case A_OR:	case A_XOR:	case A_LSHIFT:
		case A_RSHIFT:	case A_MOD:
			op |= T_NOFLOAT;
			/* FALLTHROUGH */
		case A_PLUS:	case A_MINUS:	case A_TIMES:	case A_DIV:
		case A_EQ:	case A_NEQ:	case A_LT:	case A_LE:
		case A_GT:	case A_GE:	case A_POW:
			sfputc(sh.stk,op|T_BINARY);
			vp->staksize--;
			break;
		case A_NOT: case A_TILDE:
		default:
			ERROR(vp,e_synbad);
		number:
			wasop = 0;
			if(*vp->nextchr=='L' && vp->nextchr[1]=='\'')
			{
				vp->nextchr++;
				op = A_LIT;
			}
			pos = vp->nextchr;
			lvalue.isfloat = 0;
			lvalue.expr = vp->expr;
			lvalue.flags = vp->flags;
			if(op==A_LIT)
			{
				/* character constants */
				if(pos[1]=='\\' && pos[2]=='\'' && pos[3]!='\'')
				{
					d = '\\';
					vp->nextchr +=2;
				}
				else
					d = chresc(pos+1,(char**)&vp->nextchr);
				/* POSIX allows the trailing ' to be optional */
				if(*vp->nextchr=='\'')
					vp->nextchr++;
			}
			else
				d = (*vp->convert)(&vp->nextchr, &lvalue, LOOKUP, 0);
			if (vp->nextchr == pos)
			{
				if(vp->errmsg.value = lvalue.value)
					vp->errstr = pos;
				ERROR(vp,op==A_LIT?e_charconst:e_synbad);
			}
			if(op==A_DIG || op==A_LIT)
			{
				sfputc(sh.stk,A_PUSHN);
				if(vp->staksize++>=vp->stakmaxsize)
					vp->stakmaxsize = vp->staksize;
				stkpush(sh.stk,vp,d,Sfdouble_t);
				sfputc(sh.stk,lvalue.isfloat);
			}
			/* check for function call */
			if(lvalue.fun)
				continue;
			break;
		}
		invalid = 0;
		if(assignop.value)
		{
			if(vp->staksize++>=vp->stakmaxsize)
				vp->stakmaxsize = vp->staksize;
			if(assignop.sub_idx < 0)
				assignop.sub_idx = 0;
			sfputc(sh.stk,c&1?A_ASSIGNOP:A_STORE);
			stkpush(sh.stk,vp,assignop.value,char*);
			stkpush(sh.stk,vp,assignop.sub_idx,ptrdiff_t);
		}
	}
 done:
	vp->nextchr = vp->errchr;
	return 1;
}

Arith_t *arith_compile(const char *string,char **last,Sfdouble_t(*fun)(const char**,struct lval*,int,Sfdouble_t),int flags)
{
	Arith_t *ep;
	ptrdiff_t offset;
	int nounset = sh_isoption(SH_NOUNSET);
	struct vars cur = {
		.expr = string,
		.nextchr = string,
		.convert = fun,
		.flags = flags,
		.errmsg = { .flags = flags }
	};
	stkseek(sh.stk,(ssize_t)sizeof(Arith_t));
	/*
	 * Compiling must not trigger nounset errors for variables that are only referenced
	 * now and evaluated later, such as in a function definition that is only being read.
	 */
	if(nounset)
		sh_offoption(SH_NOUNSET);
	if(!expr(&cur,0) && cur.errmsg.value)
	{
		if(cur.errstr)
			string = cur.errstr;
		if((*fun)( &string , &cur.errmsg, MESSAGE, 0) < 0)
		{
			stkseek(sh.stk,0);
			*last = (char*)Empty;
			if(nounset)
				sh_onoption(SH_NOUNSET);
			return NULL;
		}
		cur.nextchr = cur.errchr;
	}
	sfputc(sh.stk,0);
	offset = stktell(sh.stk);
	ep = stkfreeze(sh.stk,0);
	ep->expr = string;
	ep->elen = strlen(string);
	ep->code = (unsigned char*)(ep+1);
	ep->fun = fun;
	ep->flags = flags;
	ep->size = offset - (ssize_t)sizeof(Arith_t);
	ep->staksize = cur.stakmaxsize+1;
	if(last)
		*last = (char*)(cur.nextchr);
	if(nounset)
		sh_onoption(SH_NOUNSET);
	return ep;
}

/*
 * evaluate an arithmetic expression in s
 *
 * (Sfdouble_t)(*convert)(char** end, struct lval* string, int type, Sfdouble_t value)
 *     is a user supplied conversion routine that is called when unknown
 *     chars are encountered.
 * *end points to the part to be converted and must be adjusted by convert to
 * point to the next non-converted character; if typ is MESSAGE then string
 * points to an error message string
 *
 * NOTE: (*convert)() may call arith_strval()
 */
Sfdouble_t arith_strval(const char *s, char **end, Sfdouble_t(*convert)(const char**,struct lval*,int,Sfdouble_t))
{
	Arith_t *ep;
	Sfdouble_t d;
	char *sp = NULL;
	ptrdiff_t offset;
	if(offset=stktell(sh.stk))
		sp = stkfreeze(sh.stk,1);
	ep = arith_compile(s,end,convert,0);
	ep->flags = 0;
	d = arith_exec(ep);
	stkset(sh.stk,sp?sp:(char*)ep,offset);
	return d;
}

#if _mem_name__exception
#undef	_mem_name_exception
#define _mem_name_exception	1
#undef	exception
#define exception		_exception
#undef	matherr
#endif

#if _mem_name_exception

#undef	error

#ifndef DOMAIN
#define DOMAIN			_DOMAIN
#endif
#ifndef OVERFLOW
#define OVERFLOW		_OVERFLOW
#endif
#ifndef SING
#define SING			_SING
#endif

    extern int matherr(struct exception *ep)
    {
	const char *message;
	switch(ep->type)
	{
#ifdef DOMAIN
	    case DOMAIN:
		message = ERROR_dictionary(e_domain);
		break;
#endif
#ifdef OVERFLOW
	    case OVERFLOW:
		message = ERROR_dictionary(e_overflow);
		break;
#endif
#ifdef SING
	    case SING:
		message = ERROR_dictionary(e_singularity);
		break;
#endif
	    default:
		return 1;
	}
	errormsg(SH_DICT,ERROR_exit(1),message,ep->name);
	UNREACHABLE();
    }

#endif /* _mem_name_exception */
