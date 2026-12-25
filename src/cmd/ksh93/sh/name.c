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
*                  Alexander Moch <mail@alexmoch.com>                  *
*                                                                      *
***********************************************************************/
/*
 * AT&T Labs
 *
 */

#define putenv	___putenv

#include	"FEATURE/options"
#include	"defs.h"
#include	"variables.h"
#include	"path.h"
#include	"lexstates.h"
#include	"timeout.h"
#include	"FEATURE/externs"
#include	"streval.h"
#include	"national.h"

#define ATTR_TO_EXPORT	(NV_UTOL|NV_LTOU|NV_RJUST|NV_LJUST|NV_ZFILL|NV_INTEGER)
#define NVCACHE		8	/* must be a power of 2 */
static char	*savesub = NULL;
static Namval_t	NullNode;
static Dt_t	*Refdict;
static Dtdisc_t	_Refdisc =
{
	.key = offsetof(struct Namref,np),
	.size = sizeof(struct Namval_t*),
	.link = sizeof(struct Namref)
};

static void	attstore(Namval_t*,void*);
static void	pushnam(Namval_t*,void*);
static char	*staknam(Namval_t*, char*);
static void	rightjust(char*, size_t, char);
static char	*lastdot(char*, int);

/*
 * The first two fields must correspond with those in 'struct adata' in nvdisc.c and 'struct tdata' in typeset.c
 * (those fields are used via a type conversion in scanfilter() in name.c)
 */
struct adata
{
	Namval_t	*tp;
	char		*mapname;
	char		**argnam;
	size_t		attsize;
	char		*attval;
};

/* for a 'typeset -T' type */
struct sh_type
{
	void		*previous;
	Namval_t	**nodes;
	Namval_t	*rp;
	void		*save_L_ARGNOD;
	short		numnodes;
	short		maxnodes;
};

#if NVCACHE
    struct Namcache
    {
	struct Cache_entry
	{
		Dt_t		*root;
		Dt_t		*last_root;
		char		*name;
		Namval_t	*np;
		Namval_t	*last_table;
		Namval_t	*namespace;
		nvflag_t	flags;
		size_t		size;
		size_t		len;
	} entries[NVCACHE];
	short		index;
	short		ok;
    };
    static struct Namcache nvcache;
#endif

char		nv_local = 0;
static void(*nullscan)(Namval_t*,void*);

/* ========	name value pair routines	======== */

#include	"shnodes.h"
#include	"builtins.h"

static char *getbuf(size_t len)
{
	static char *buf;
	static size_t buflen;
	if(buflen < len)
	{
		buf = sh_realloc(buf, len);
		buflen = len;
	}
	return buf;
}

/*
 * output variable name in format for re-input
 */
void nv_outname(Sfio_t *out, char *name, ptrdiff_t len)
{
	const char *cp=name, *sp;
	int c;
	ptrdiff_t offset = stktell(sh.stk);
	while(sp= strchr(cp,'['))
	{
		if(len>0 && cp+len <= sp)
			break;
		sfwrite(out,cp,(size_t)(++sp-cp));
		stkseek(sh.stk,offset);
		while(c= *sp++)
		{
			if(c==']')
				break;
			else if(c=='\\')
			{
				if(*sp=='[' || *sp==']' || *sp=='\\')
					c = *sp++;
			}
			sfputc(sh.stk,c);
		}
		sfputc(sh.stk,0);
		sfputr(out,sh_fmtq(stkptr(sh.stk,offset)),-1);
		if(len>0)
		{
			sfputc(out,']');
			return;
		}
		cp = sp-1;
	}
	if(*cp)
	{
		if(len>0)
			sfwrite(out,cp,(size_t)len);
		else
			sfputr(out,cp,-1);
	}
	stkseek(sh.stk,offset);
}

/*
 * for 'typeset -T' types
 */
Namval_t *nv_addnode(Namval_t* np, int remove)
{
	struct sh_type	*sp = (struct sh_type*)sh.mktype;
	size_t		i;
	char		*name = NULL;
	if(sp->numnodes==0 && !nv_isnull(np) && sh.last_table)
	{
		/* could be a redefine */
		Dt_t *root = nv_dict(sh.last_table);
		sp->rp = np;
		nv_delete(np,root,NV_NOFREE);
		np = nv_search(sp->rp->nvname,root,NV_ADD);
		/* save $_, minus Cdt linkage (nvlink), i.e., starting from nvname */
		sp->save_L_ARGNOD = stkalloc(sh.stk, sizeof(Namval_t)-offsetof(Namval_t,nvname));
		memcpy(sp->save_L_ARGNOD, &L_ARGNOD->nvname, sizeof(Namval_t)-offsetof(Namval_t,nvname));
	}
	if(sp->numnodes && strncmp(np->nvname,NV_CLASS,sizeof(NV_CLASS)-1))
	{
		name = (sp->nodes[0])->nvname;
		i = strlen(name);
		if(strncmp(np->nvname,name,i))
			return np;
	}
	if(sp->rp && sp->numnodes)
	{
		/* check for a redefine */
		if(name && np->nvname[i]=='.' && np->nvname[i+1]=='_' && np->nvname[i+2]==0)
			sp->rp = NULL;
		else
		{
			Dt_t *root = nv_dict(sh.last_table);
			char *errname;
			errname = stkcopy(sh.stk, sp->nodes[0]->nvname);
			nv_delete(sp->nodes[0],root,0);
			dtinsert(root,sp->rp);
			/* restore $_ state saved in previous sh_addnode call */
			memcpy(&L_ARGNOD->nvname, sp->save_L_ARGNOD, sizeof(Namval_t)-offsetof(Namval_t,nvname));
			free(sp->nodes);
			sp->nodes = NULL;
			errormsg(SH_DICT,ERROR_exit(1),e_redef,errname);
			UNREACHABLE();
		}
	}
	for(i=0; i < (size_t)sp->numnodes; i++)
	{
		if(np == sp->nodes[i])
		{
			if(remove)
			{
				while(++i < (size_t)sp->numnodes)
					sp->nodes[i-1] = sp->nodes[i];
				sp->numnodes--;
			}
			return np;
		}
	}
	if(remove)
		return np;
	if(sp->numnodes==sp->maxnodes)
	{
		sp->nodes = (Namval_t**)sh_realloc(sp->nodes,sizeof(Namval_t*)*(size_t)(sp->maxnodes+20));
		sp->maxnodes += 20;
	}
	sp->nodes[sp->numnodes++] = np;
	return np;
}

/*
 * Return a copy of the array assignment word list <arg> in which the
 * subscripts of the elements to be assigned are offset by <off>, or NULL if
 * the list is not in the form produced by the parser for an array value.
 * The parse tree is not modifiedd.
 *
 * The parser numbers the words of an array value sequentially from zero,
 * either as "[n]=value" for a plain value or, for a compound or nested array
 * value, with the subscript in the for node (fornam) of the word. This is
 * used to append such a list to a non-empty indexed array: the words must be
 * assigned to the subscripts following the last element.
 */
static struct argnod *shift_words(struct argnod *arg, ssize_t off)
{
	struct argnod *first = NULL, **last = &first;
	ssize_t n = 0;
	while(arg)
	{
		struct argnod *nq;
		if(*arg->argval==0 && arg->argchn.ap && !(arg->argflag&ARG_EXP))
		{
			/* compound or nested array value: subscript in the for node */
			struct fornod *fp = (struct fornod*)arg->argchn.ap;
			struct fornod *fq = stkalloc(sh.stk,sizeof(struct fornod));
			*fq = *fp;
			sfprintf(sh.stk,"[%jd]",(intmax_t)(off+n));
			fq->fornam = stkfreeze(sh.stk,1);
			nq = stkalloc(sh.stk,sizeof(struct argnod));
			*nq = *arg;
			nq->argchn.ap = (struct argnod*)fq;
		}
		else
		{
			/* plain value: subscript is the "[n]=" prefix of the word */
			char *ep, *val;
			size_t len;
			char base = 10;
			if(*arg->argval!='[' || strtonll(arg->argval+1,&ep,&base,-1)!=n || *ep!=']' || ep[1]!='=')
				return NULL;
			sfprintf(sh.stk,"[%jd]=%s",(intmax_t)(off+n),ep+2);
			val = stkfreeze(sh.stk,1);
			len = strlen(val) + 1;
			nq = stkalloc(sh.stk,sizeof(struct argnod)+len);
			*nq = *arg;
			memcpy(nq->argval,val,len);
		}
		nq->argnxt.ap = NULL;
		*last = nq;
		last = &nq->argnxt.ap;
		arg = arg->argnxt.ap;
		n++;
	}
	return first;
}

/*
 * Return non-zero if the assignment word list <arg> contains a compound or
 * multidimensional array value, which has no value string of its own and so
 * cannot be expanded as an ordinary word.
 */
static int has_compound_word(struct argnod *arg)
{
	for(; arg; arg=arg->argnxt.ap)
		if(*arg->argval==0 && arg->argchn.ap && !(arg->argflag&ARG_EXP))
			return 1;
	return 0;
}

/*
 * Perform parameter assignment for a linked list of parameters
 * <flags> contains attributes for the parameters
 */
Namval_t **nv_setlist(struct argnod *arg,nvflag_t flags, Namval_t *typ)
{
	char		*cp;
	Namval_t	*np, *mp;
	Namval_t	**nodelist = NULL, **nlp = NULL;
	struct argnod	*aq;
	char		*eqp;
	char		*trap=sh.st.trap[SH_DEBUGTRAP];
	char		*prefix = sh.prefix;
	int		traceon = (sh_isoption(SH_XTRACE)!=0);
	nvflag_t	array = (flags&(NV_ARRAY|NV_IARRAY));
	Namarr_t	*ap;
	Namval_t	node;
	struct Namref	nr;
	nvflag_t	maketype = flags&NV_TYPE;  /* make a 'typeset -T' type definition command */
	struct sh_type	shtp;
	Dt_t		*vartree, *save_vartree = NULL;
#if SHOPT_NAMESPACE
	Namval_t	*save_namespace = NULL;
#endif
	if(flags&NV_GLOBAL)
	{
		save_vartree = sh.var_tree;
		sh.var_tree = sh.var_base;
#if SHOPT_NAMESPACE
		save_namespace = sh.namespace;
		sh.namespace = NULL;
#endif
	}
	if(maketype)
	{
		shtp.previous = sh.mktype;
		sh.mktype=&shtp;
		shtp.numnodes=0;
		shtp.maxnodes = 20;
		shtp.rp = NULL;
		shtp.nodes = (Namval_t**)sh_malloc((size_t)shtp.maxnodes*sizeof(Namval_t*));
	}
#if SHOPT_NAMESPACE
	if(sh.namespace && nv_dict(sh.namespace)==sh.var_tree)
		flags |= NV_NOSCOPE;
#endif /* SHOPT_NAMESPACE */
	flags &= ~(NV_TYPE|NV_ARRAY|NV_IARRAY);
	if(sh.prefix)
	{
		flags &= ~(NV_IDENT|NV_EXPORT);
		flags |= NV_VARNAME;
	}
	else
		sh.prefix_root = sh.first_root = NULL;
	vartree = sh.prefix_root ? sh.prefix_root : sh.var_tree;
	{
		/* Remember the nodes assigned to subscripted names, so that
		 * a declaration command (typeset & friends) can reuse them
		 * instead of opening the names again and evaluating the
		 * subscripts a second time. Only subscripted names need
		 * this; the list is in assignment order. */
		struct argnod *ap2;
		int n = 0;
		for(ap2=arg; ap2; ap2=ap2->argnxt.ap)
			n++;
		nlp = nodelist = (Namval_t**)stkalloc(sh.stk,(size_t)(n+1)*sizeof(Namval_t*));
	}
	for(;arg; arg=arg->argnxt.ap)
	{
		sh.used_pos = 0;
		if(arg->argflag&ARG_MAC)
		{
			sh.prefix = NULL;
			cp = sh_mactrim(arg->argval,(flags&NV_NOREF)?-3:-1);
			sh.prefix = prefix;
		}
		else
		{
			stkseek(sh.stk,0);
			if(*arg->argval==0 && arg->argchn.ap && !(arg->argflag&~(ARG_APPEND|ARG_QUOTED|ARG_MESSAGE|ARG_ARRAY)))
			{
				nvflag_t flag = (NV_VARNAME|NV_ARRAY|NV_ASSIGN);
				ssize_t sub=0;
				struct fornod *fp=(struct fornod*)arg->argchn.ap;
				Shnode_t *tp=fp->fortre;
				flag |= (flags&(NV_NOSCOPE|NV_STATIC|NV_FARRAY));
				if(arg->argflag&ARG_ARRAY)
					array |= NV_IARRAY;
				if(arg->argflag&ARG_QUOTED)
					cp = sh_mactrim(fp->fornam,-1);
				else
					cp = fp->fornam;
				/* Do not allow 'typeset -T' to override special built-ins -- however, exclude
				 * previously created type commands from this search as that is handled elsewhere. */
				if(maketype && (np=nv_search(cp,sh.bltin_tree,0)) && nv_isattr(np,BLT_SPC) && !nv_search(cp,sh.typedict,0))
				{
					/* release the pending type definition state before erroring out */
					free(shtp.nodes);
					sh.mktype = shtp.previous;
					errormsg(SH_DICT,ERROR_exit(1),"%s:%s",cp,is_spcbuiltin);
					UNREACHABLE();
				}
				error_info.line = fp->fortyp-sh.st.firstline;
				if(!array && tp->tre.tretyp!=TLST && tp->com.comset && !tp->com.comarg.ap && tp->com.comset->argval[0]==0 && tp->com.comset->argval[1]=='[')
					array |= (tp->com.comset->argflag&ARG_MESSAGE)?NV_IARRAY:NV_ARRAY;
				if(prefix && tp->com.comset && *cp=='[')
				{
					sh.prefix = NULL;
					np = nv_open(prefix,sh.last_root,flag);
					sh.prefix = prefix;
					if(np)
					{
						if(nv_isvtree(np) && !nv_isarray(np))
						{
							sfputc(sh.stk,'.');
							sfputr(sh.stk,cp,-1);
							cp = stkfreeze(sh.stk,1);
						}
					}
				}
				/* For correct nested assignments, create the node either in sh.prefix_root or
				 * in sh.var_tree, as previously determined and stored in the vartree variable. */
				np = nv_open(cp,vartree,flag|NV_ASSIGN);
				if(nlp)
				{
					char *eqp2 = strchr(cp,'=');
					if(memchr(cp,'[',eqp2 ? (size_t)(eqp2-cp) : strlen(cp)))
						*nlp++ = np;
				}
				/* An array of a type with no elements yet counts index 0
				 * as covered, so nv_aimax() returns 0 for it; appending
				 * must still start at index 0, not 1. */
				if((arg->argflag&ARG_APPEND) && nv_isarray(np) && nv_aimax(np)>=0 && (ap=nv_arrayptr(np)) && array_elem(ap)>0)
					sub = nv_aimax(np)+1;
				if ( (arg->argflag & ARG_APPEND) &&
				     (tp->tre.tretyp & COMMSK)==TCOM &&
				     tp->com.comset &&
				     !has_compound_word(tp->com.comset) &&
				     !nv_isvtree(np) &&
				     ( ( (ap = nv_arrayptr(np)) &&
				         !ap->fun &&
				         !nv_opensub(np)
				       ) ||
				       ( !ap &&
					 nv_isarray(np) &&
					 tp->com.comarg.ap &&
					 ! ( (mp = nv_search(tp->com.comarg.ap->argval,sh.fun_tree,0)) &&
				             nv_isattr(mp,BLT_DCL)
				           )
				       )
				     )
				   )
				{
					if(tp->com.comarg.ap)
					{
						struct argnod *arp = tp->com.comset;
						while(arp->argnxt.ap)
							arp = arp->argnxt.ap;
						arp->argnxt.ap = tp->com.comarg.ap;
					}
					tp->com.comarg.ap = tp->com.comset;
					tp->com.comset = NULL;
					tp->com.comtyp = COMSCAN;
				}
				if(nv_isattr(np,NV_RDONLY) && np->nvfun && !(flags&NV_RDONLY))
				{
					errormsg(SH_DICT,ERROR_exit(1),e_readonly, nv_name(np));
					UNREACHABLE();
				}
				if(nv_isattr(np,NV_NOFREE) && nv_isnull(np))
					nv_offattr(np,NV_NOFREE);
				if(nv_istable(np))
					nv_unset(np,0);
				if(typ && !array  && (!sh.prefix || nv_isnull(np) || nv_isarray(np)))
				{
					if(!(nv_isnull(np)) && !nv_isarray(np))
						nv_unset(np,0);
					 nv_settype(np,typ,0);
				}
				if((flags&NV_STATIC) && !nv_isattr(np,NV_EXPORT) && !nv_isnull(np))
					goto check_type;
				ap=nv_arrayptr(np);
#if SHOPT_FIXEDARRAY
				if(ap && ap->fixed)
					flags |= NV_FARRAY;
#endif /* SHOPT_FIXEDARRAY */
				if(array && (!ap || !ap->hdr.type))
				{
#if SHOPT_FIXEDARRAY
					if(!(arg->argflag&ARG_APPEND) && (!ap || !ap->fixed))
#else
					if(!(arg->argflag&ARG_APPEND))
#endif /* SHOPT_FIXEDARRAY */
						nv_unset(np,NV_EXPORT);
					if(array&NV_ARRAY)
					{
						if(!((arg->argflag&ARG_APPEND) && nv_isarray(np)))
							nv_setarray(np,nv_associative);
						if(typ)
							nv_settype(np,typ,0);
					}
					else
					{
						nv_onattr(np,NV_ARRAY);
					}
				}
				if(array && tp->tre.tretyp!=TLST && !tp->com.comset && !tp->com.comarg.ap)
					goto check_type;
				/* check for array assignment */
				if(tp->tre.tretyp!=TLST && tp->com.comarg.ap && !tp->com.comset && ((array&NV_IARRAY) || !((mp=tp->com.comnamp) && nv_isattr(mp,BLT_DCL))))
				{
					int argc;
					Dt_t	*last_root = sh.last_root;
					char **argv = sh_argbuild(&argc,&tp->com,0);
					sh.last_root = last_root;
					if(sh.mktype && sh.dot_depth==0 && np==((struct sh_type*)sh.mktype)->nodes[0])
					{
						struct sh_type *sp = sh.mktype;
						sh.mktype = NULL;
						free(sp->nodes);
						sp->nodes = NULL;
						errormsg(SH_DICT,ERROR_exit(1),"%s: not a known type name",argv[0]);
						UNREACHABLE();
					}
					if(!(arg->argflag&ARG_APPEND))
					{
#if SHOPT_FIXEDARRAY
						if(!nv_isarray(np) || ((ap=nv_arrayptr(np)) && !ap->fixed && ap->nelem))
#else
						if(!nv_isarray(np) || ((ap=nv_arrayptr(np)) && ap->nelem))
#endif /* SHOPT_FIXEDARRAY */
						{
							if(ap)
								ap->flags |= ARRAY_UNDEF;
							nv_unset(np,NV_EXPORT);
						}
					}
					nv_setvec(np,(arg->argflag&ARG_APPEND),argc,argv);
					/*
					 * An empty array assignment (argc==0, e.g. from an empty
					 * array expansion) creates no elements; still mark the
					 * target as an array so it displays as an empty array.
					 */
					nv_onattr(np,NV_ARRAY);
					if(traceon || trap)
					{
						int n = -1;
						char *name = nv_name(np);
						if(arg->argflag&ARG_APPEND)
							n = '+';
						if(trap)
							sh_debug(trap,name,NULL,argv,(arg->argflag&ARG_APPEND)|ARG_ASSIGN);
						if(traceon)
						{
							sh_trace(NULL,0);
							sfputr(sfstderr,name,n);
							sfwrite(sfstderr,"=( ",3);
							while(cp= *argv++)
								sfputr(sfstderr,sh_fmtq(cp),' ');
							sfwrite(sfstderr,")\n",2);
						}
					}
					goto check_type;
				}
				if((tp->tre.tretyp&COMMSK)==TFUN)
					goto skip;
				if(tp->tre.tretyp==0 && !tp->com.comset && !tp->com.comarg.dp)
				{
					if(!(arg->argflag&ARG_APPEND))
					{
						if(ap && array_elem(ap)>0)
						{
							nv_putsub(np, NULL, 0, ARRAY_SCAN);
							if(!ap->fun && !(ap->flags&ARRAY_TREE) && !np->nvfun->next && !nv_type(np))
							{
								nvflag_t nvflag = np->nvflag;
								size_t nvsize = np->nvsize;
								nv_unset(np,NV_EXPORT);
								np->nvflag = nvflag;
								np->nvsize = nvsize;
							}
							else
							{
								ap->nelem++;
								while(1)
								{
									ap->flags &= ~ARRAY_SCAN;
									nv_unset(np,NV_EXPORT);
									ap->flags |= ARRAY_SCAN;
									if(!nv_nextsub(np))
										break;
								}
								ap->nelem--;
							}
						}
						else if(nv_isattr(np,NV_BINARY|NV_NOFREE|NV_RAW)!=(NV_BINARY|NV_NOFREE|NV_RAW) && !nv_isarray(np))
							nv_unset(np,NV_EXPORT);
					}
					goto skip;
				}
				if(tp->tre.tretyp==TLST || !tp->com.comset || tp->com.comset->argval[0]!='[')
				{
					if(tp->tre.tretyp!=TLST && !tp->com.comnamp && tp->com.comset && tp->com.comset->argval[0]==0 && tp->com.comset->argchn.ap)
					{
						struct argnod *comset = tp->com.comset;
						if(prefix || np)
							cp = stkcopy(sh.stk,nv_name(np));
						sh.prefix = cp;
						if(comset->argval[1]=='[')
						{
							if(!(array&NV_IARRAY) && !(comset->argflag&ARG_MESSAGE)
							&& !((arg->argflag&ARG_APPEND) && nv_isarray(np)))
								nv_setarray(np,nv_associative);
						}
						/* When appending, assign the values to the
						 * subscripts following the last element. */
						if(sub > 0)
						{
							struct argnod *arp = shift_words(comset,sub);
							if(arp)
								comset = arp;
						}
						/* For correct nested assignments, propagate sh.first_root into
						 * the recursive nv_setlist() call, so its 'vartree' variable
						 * becomes the parent's tree instead of the default sh.var_tree. */
						sh.prefix_root = sh.first_root;
						nv_setlist(comset,flags&~NV_STATIC,NULL);
						sh.prefix = prefix;
						if(tp->com.comset->argval[1]!='[')
							 nv_setvtree(np);
						goto check_type;
					}
					if(*cp!='.' && *cp!='[' && strchr(cp,'['))
					{
						cp = stkcopy(sh.stk,nv_name(np));
						if(!(arg->argflag&ARG_APPEND))
							flag &= ~NV_ARRAY;
						if(sh.prefix_root = sh.first_root)
							vartree = sh.prefix_root;
						np = nv_open(cp,vartree,flag);
					}
					if(arg->argflag&ARG_APPEND)
					{
						if(nv_isarray(np))
						{
							if((sub=nv_aimax(np)) < 0  && nv_arrayptr(np))
							{
								errormsg(SH_DICT,ERROR_exit(1),e_badappend,nv_name(np));
								UNREACHABLE();
							}
							/* Empty typed arrays count index 0 as
							 * covered (nv_aimax() returns 0); appending
							 * still starts at index 0. */
							if(sub>0 || ((ap=nv_arrayptr(np)) && array_elem(ap)>0))
								sub++;
						}
						if(!nv_isnull(np) && np->nvalue!=Empty && !nv_isvtree(np))
							sub=1;
					}
					else if(((np->nvalue && np->nvalue!=Empty)||nv_isvtree(np)|| nv_arrayptr(np)) && !nv_type(np))
					{
						int was_assoc_array = ap && ap->fun;
						nv_unset(np,NV_EXPORT);  /* this can free ap */
						if(was_assoc_array)
							 nv_setarray(np,nv_associative);
					}
				}
				else
				{
					if(!(arg->argflag&ARG_APPEND))
						nv_unset(np,NV_EXPORT);
					if(!(array&NV_IARRAY) && !nv_isarray(np))
						nv_setarray(np,nv_associative);
				}
			skip:
				if(sub>0)
				{
					if((arg->argflag&ARG_APPEND)
					&& tp->com.comset && tp->com.comset->argval[0]=='['
					&& has_compound_word(tp->com.comset)
					&& (aq = shift_words(tp->com.comset,sub)))
					{
						/*
						 * Appending an array value list that contains a compound or
						 * nested array value. Assign the values at the subscripts
						 * following the last element of the array.
						 */
						Shnode_t *tq = stkalloc(sh.stk,sizeof(struct comnod));
						memcpy(tq,tp,sizeof(struct comnod));
						tq->com.comset = aq;
						tp = tq;
						sh.prefix = stkcopy(sh.stk,prefix?nv_name(np):cp);
					}
					else
					{
						sfprintf(sh.stk,"%s[%jd]",prefix?nv_name(np):cp,(intmax_t)sub);
						sh.prefix = stkfreeze(sh.stk,1);
						nv_putsub(np,NULL,(int)sub,ARRAY_ADD|ARRAY_FILL);
					}
				}
				else if(prefix)
					sh.prefix = stkcopy(sh.stk,nv_name(np));
				else
					sh.prefix = cp;
				sh.last_table = NULL;
				if(sh.prefix)
				{
					if(*sh.prefix=='_' && sh.prefix[1]=='.' && nv_isref(L_ARGNOD))
					{
						struct Namref *nrp = L_ARGNOD->nvalue;
						sfprintf(sh.stk,"%s%s",nv_name(nrp->np),sh.prefix+1);
						sh.prefix = stkfreeze(sh.stk,1);
					}
					memset(&nr,0,sizeof(nr));
					memcpy(&node,L_ARGNOD,sizeof(node));
					L_ARGNOD->nvalue = &nr;
					nr.np = np;
					nr.root = sh.last_root;
					nr.table = sh.last_table;
					L_ARGNOD->nvflag = NV_REF|NV_NOFREE;
					L_ARGNOD->nvfun = NULL;
				}
				sh_exec(tp,sh_isstate(SH_ERREXIT));
				if(sh.prefix)
				{
					L_ARGNOD->nvalue = node.nvalue;
					L_ARGNOD->nvflag = node.nvflag;
					L_ARGNOD->nvfun = node.nvfun;
				}
				sh.prefix = prefix;
				if(nv_isarray(np) && (mp=nv_opensub(np)))
					np = mp;
				while(tp->tre.tretyp==TLST)
				{
					if(!tp->lst.lstlef || !tp->lst.lstlef->tre.tretyp==TCOM || tp->lst.lstlef->com.comarg.ap || tp->lst.lstlef->com.comset && tp->lst.lstlef->com.comset->argval[0]!='[')
						break;
					tp = tp->lst.lstrit;

				}
				if(!nv_isarray(np) && !typ && (tp->com.comarg.ap || !tp->com.comset || tp->com.comset->argval[0]!='['))
				{
					nv_setvtree(np);
					if(tp->com.comarg.ap || tp->com.comset)
						np->nvfun->dsize = 0;
				}
				goto check_type;
			}
			cp = arg->argval;
			mp = NULL;
		}
		/*
		 * Check if parent scope attributes need to be copied to the
		 * temporary local scope of an assignment preceding a command.
		 * https://github.com/ksh93/ksh/issues/465
		 */
		if((flags&(NV_EXPORT|NV_NOSCOPE))==(NV_EXPORT|NV_NOSCOPE) && dtvnext(vartree) && (eqp = strchr(cp,'=')))
		{
			*eqp = '\0';
			if((np = nv_search(cp,dtvnext(vartree),0)) && np->nvflag)
			{
				Namfun_t *fp;
				mp = nv_search(cp,vartree,NV_ADD|NV_NOSCOPE);
				mp->nvname = np->nvname;  /* put_lang() (init.c) compares nvname pointers */
				mp->nvflag = np->nvflag;
				mp->nvsize = np->nvsize;
				if (fp = nv_enforcedisc(np))
					nv_stack(mp, fp);
			}
			*eqp = '=';
		}
		/*
		 * Perform the assignment
		 */
		np = nv_open(cp,vartree,flags);
		if(nlp)
		{
			char *eqp2 = strchr(cp,'=');
			if(memchr(cp,'[',eqp2 ? (size_t)(eqp2-cp) : strlen(cp)))
				*nlp++ = np;
		}
		if(!np->nvfun && (flags&NV_NOREF))
		{
			if(sh.used_pos)
				nv_onattr(np,NV_PARAM);
			else
				nv_offattr(np,NV_PARAM);
		}
		if(traceon || trap)
		{
			char *sp=cp;
			char *name=nv_name(np);
			char *sub = NULL;
			int append = 0;
			if(nv_isarray(np))
				sub = savesub;
			if(cp=lastdot(sp,'='))
			{
				if(cp[-1]=='+')
					append = ARG_APPEND;
				cp++;
			}
			if(traceon)
			{
				sh_trace(NULL,0);
				nv_outname(sfstderr,name,-1);
				if(sub)
					sfprintf(sfstderr,"[%s]",sh_fmtq(sub));
				if(cp)
				{
					if(append)
						sfputc(sfstderr,'+');
					sfprintf(sfstderr,"=%s\n",sh_fmtq(cp));
				}
			}
			if(trap)
			{
					char *av[2];
					av[0] = cp;
					av[1] = NULL;
					sh_debug(trap,name,sub,av,append);
			}
		}
	check_type:
		if(maketype)
		{
			nv_open(shtp.nodes[0]->nvname,sh.var_tree,NV_ASSIGN|NV_VARNAME|NV_NOADD|NV_NOFAIL);
			np = nv_mktype(shtp.nodes,shtp.numnodes);
			free(shtp.nodes);
			sh.mktype = shtp.previous;
			maketype = 0;
			sh.prefix = NULL;
			if(nr.np == np)
			{
				L_ARGNOD->nvalue = node.nvalue;
				L_ARGNOD->nvflag = node.nvflag;
				L_ARGNOD->nvfun = node.nvfun;
			}
		}
		/* continue loop */
	}
	if(flags&NV_GLOBAL)
	{
		sh.var_tree = save_vartree;
#if SHOPT_NAMESPACE
		sh.namespace = save_namespace;
#endif
	}
	if(nlp)
		*nlp = 0;
	return nodelist;
}

/*
 * copy the subscript onto the stack
 */
static void stak_subscript(const char *sub, int last)
{
	int c;
	sfputc(sh.stk,'[');
	while(c= *sub++)
	{
		if(c=='[' || c==']' || c=='\\')
			sfputc(sh.stk,'\\');
		sfputc(sh.stk,c);
	}
	sfputc(sh.stk,last);
}

/*
 * construct a new name from a prefix and base name on the stack
 */
static char *copystack(const char *prefix, const char *name, const char *sub)
{
	ptrdiff_t last=0,offset = stktell(sh.stk);
	if(prefix)
	{
		sfputr(sh.stk,prefix,-1);
		if(*stkptr(sh.stk,stktell(sh.stk)-1)=='.')
			stkseek(sh.stk,stktell(sh.stk)-1);
		if(*name=='.' && name[1]=='[')
			last = stktell(sh.stk)+2;
		if(*name!='['  && *name!='.' && *name!='=' && *name!='+')
			sfputc(sh.stk,'.');
		if(*name=='.' && (name[1]=='=' || name[1]==0))
			sfputc(sh.stk,'.');
	}
	if(last)
	{
		sfputr(sh.stk,name,-1);
		if(sh_checkid(stkptr(sh.stk,last),NULL))
			stkseek(sh.stk,stktell(sh.stk)-2);
	}
	if(sub)
		stak_subscript(sub,']');
	if(!last)
		sfputr(sh.stk,name,-1);
	sfputc(sh.stk,0);
	return stkptr(sh.stk,offset);
}

/*
 * grow this stack string <name> by <n> bytes and move from cp-1 to end
 * right by <n>.  Returns beginning of string on the stack
 */
static char *stack_extend(const char *cname, char *cp, ptrdiff_t n)
{
	char *name = (char*)cname;
	ptrdiff_t offset = name - stkptr(sh.stk,0);
	ptrdiff_t m = cp-name;
	stkseek(sh.stk,offset + (ptrdiff_t)strlen(name)+n+1);
	name = stkptr(sh.stk,offset);
	cp =  name + m;
	m = (ptrdiff_t)strlen(cp)+1;
	while(m-->0)
		cp[n+m]=cp[m];
	return (char*)name;
}

Namval_t *nv_create(const char *name,  Dt_t *root, nvflag_t flags, Namfun_t *dp)
{
	char			*sub=NULL, *cp=(char*)name, *sp, *xp;
	int			c;
	Namval_t		*np=NULL, *nq=NULL;
	Namfun_t		*fp=NULL;
	nvflag_t		mode, add=0, nofree=0, noscope=(flags&NV_NOSCOPE);
	int			isref,top=0,level=0;
	ptrdiff_t		copy=0;
	Namarr_t		*ap;
	if(root==sh.var_tree)
	{
		if(dtvnext(root))
			top = 1;
		else
			flags &= ~NV_NOSCOPE;
	}
	if(!dp->disc)
		copy = dp->namflags & NAMFUN_NOFREE;
	if(*cp=='.')
		cp++;
	while(1)
	{
		switch(c = *(unsigned char*)(sp = cp))
		{
		    case '[':
			if(flags&NV_NOARRAY)
			{
				dp->last = cp;
				return np;
			}
			cp = nv_endsubscript(NULL,sp,0);
			if(sp==name || sp[-1]=='.')
				c = *(sp = cp);
			goto skip;
		    case '.':
			if(flags&NV_IDENT)
				return NULL;
			if(root==sh.var_tree)
				flags &= ~NV_EXPORT;
			if(!copy && !(flags&NV_NOREF))
			{
				ptrdiff_t z = sp-name;
				copy = cp-name;
				dp->namflags |= NAMFUN_NOFREE;
				name = copystack(NULL, name,NULL);
				cp = (char*)name+copy;
				sp = (char*)name+z;
				c = '.';
			}
			/* FALLTHROUGH */
		skip:
		    case '+':
		    case '=':
			*sp = 0;
			/* FALLTHROUGH */
		    case 0:
			isref = 0;
			dp->last = cp;
			mode =  (c=='.' || (flags&NV_NOADD))?add:NV_ADD;
			if(level++ || ((flags&NV_NOSCOPE) && c!='.'))
				mode |= NV_NOSCOPE;
			np = NULL;
			if(top)
			{
				struct Ufunction *rp;
				Namval_t *mp;
				if((rp=sh.st.real_fun) && !rp->sdict && (flags&NV_STATIC))
				{
					Dt_t *dq = dtview(sh.var_tree,NULL);
					rp->sdict = dtopen(&_Nvdisc,Dtoset);
					dtview(rp->sdict,dq);
					dtview(sh.var_tree,rp->sdict);
				}
				if(mp = nv_search(name,sh.var_tree,0))
				{
#if SHOPT_NAMESPACE
					if(sh.var_tree->walk==sh.var_base || (sh.var_tree->walk!=sh.var_tree && sh.namespace &&  nv_dict(sh.namespace)==sh.var_tree->walk))
#else
					if(sh.var_tree->walk==sh.var_base)
#endif /* SHOPT_NAMESPACE */
					{
#if SHOPT_NAMESPACE
						if(!(nq = nv_search((char*)mp,sh.var_base,NV_REF)))
#endif /* SHOPT_NAMESPACE */
						nq = mp;
						sh.last_root = sh.var_tree->walk;
						if((flags&NV_NOSCOPE) && *cp!='.')
						{
							if(mode==0)
								root = sh.var_tree->walk;
							else
							{
								nv_delete(mp,NULL,NV_NOFREE);
								mp = NULL;
							}
						}
						np = mp;
					}
					else if(!sh.invoc_local)
					{
						if(sh.var_tree->walk)
							root = sh.var_tree->walk;
						flags |= NV_NOSCOPE;
						noscope = 1;
						np = mp;
					}
				}
				if(rp && rp->sdict && (flags&NV_STATIC))
				{
					root = rp->sdict;
					if(np && sh.var_tree->walk==sh.var_tree)
					{
						nv_unset(np,0);
						nv_delete(np,sh.var_tree,0);
						np = NULL;
					}
					if(!np || sh.var_tree->walk!=root)
						np =  nv_search(name,root,NV_NOSCOPE|NV_ADD);
				}
			}
#if SHOPT_NAMESPACE
			/*
			 * Exclude sh.var_base from being redirected to the namespace dictionary; walk_tree()
			 * would try to look up compound members there, but they're stored in sh.var_base.
			 */
			if(!np && !noscope && *name!='.' && sh.namespace && root==sh.var_tree && root!=sh.var_base)
				root = nv_dict(sh.namespace);
#endif /* SHOPT_NAMESPACE */
			if(np ||  (np = nv_search(name,root,mode)))
			{
				isref = nv_isref(np);
				sh.openmatch = root->walk?root->walk:root;
				if(top)
				{
					if(nq==np)
					{
						flags &= ~NV_NOSCOPE;
						root = sh.last_root;
					}
					else if(nq)
					{
						if(nv_isnull(np) && c!='.')
						{
							Namfun_t *fq = nv_enforcedisc(nq);
							if (fq)
								nv_stack(np,fq);
							if (fq || nq==OPTINDNOD)
							{
								np->nvname = nq->nvname;
#if SHOPT_NAMESPACE
								if(sh.namespace && nv_dict(sh.namespace)==sh.var_tree && nv_isattr(nq,NV_EXPORT))
									nv_onattr(np,NV_EXPORT);
#endif /* SHOPT_NAMESPACE */
								if(nq==OPTINDNOD)
								{
									np->nvfun = nq->nvfun;
									np->nvalue = &sh.st.optindex;
									nv_onattr(np,NV_INTEGER|NV_NOFREE);
								}
							}
						}
						flags |= NV_NOSCOPE;
					}
				}
				else if(add && nv_isnull(np) && c=='.' && cp[1]!='.')
					nv_setvtree(np);
#if SHOPT_NAMESPACE
				if(sh.namespace && root==nv_dict(sh.namespace))
				{
					flags |= NV_NOSCOPE;
					sh.last_table = sh.namespace;
				}
#endif /* SHOPT_NAMESPACE */
			}
			if(c)
				*sp = (char)c;
			top = 0;
			if(isref)
			{
#if SHOPT_FIXEDARRAY
				ssize_t n=0;
				int dim;
#endif /* SHOPT_FIXEDARRAY */
#if NVCACHE
				nvcache.ok = 0;
#endif
				if(nv_isattr(np,NV_NOOPTIMIZE) || c=='.') /* don't optimize */
					nv_setoptimize(NULL);
				else if((flags&NV_NOREF) && (c!='[' && *cp!='.'))
				{
					if(c && !(flags&NV_NOADD))
						nv_unref(np);
					return np;
				}
				/* Fully dereference a chain of namerefs */
				while(nv_isref(np) && np->nvalue)
				{
					root = nv_reftree(np);
					sh.last_root = root;
					sh.last_table = nv_reftable(np);
					sub = nv_refsub(np);
#if SHOPT_FIXEDARRAY
					n = nv_refindex(np);
					dim = nv_refdimen(np);
#endif /* SHOPT_FIXEDARRAY */
					np = nv_refnode(np);
#if SHOPT_FIXEDARRAY
					if(n)
					{
						ap = nv_arrayptr(np);
						ap->nelem = dim;
						nv_putsub(np,NULL,(int)(n&~ARRAY_FIXED),(n&ARRAY_FIXED)?ARRAY_FIXED:0);
					}
					else
#endif /* SHOPT_FIXEDARRAY */
					if(sub && c!='.')
						nv_putsub(np,sub,0,0);
					flags |= NV_NOSCOPE;
					noscope = 1;
				}
				/* Save the first/main root so nv_setlist() can recover the assigned-to node's function scope */
				sh.first_root = root;
				if(nv_isref(np))
				{
					/* At this point, it is known that np is an unset nameref */
					if(c=='[' || c=='.' || !(flags&NV_ASSIGN))
					{
						/* unsetref[foo]=bar or unsetref.foo=bar or $unsetref: error */
						errormsg(SH_DICT,ERROR_exit(1),e_noref,nv_name(np));
						UNREACHABLE();
					}
					else if(c==0)
					{
						/* unsetref=(...) or unsetref+=(...): remove -n attribute */
						errormsg(SH_DICT,ERROR_warn(0),e_rmref,nv_name(np));
						nv_offattr(np,NV_REF);
					}
				}
				if(sub && c==0)
				{
					if(flags&NV_ARRAY)
					{
						ap = nv_arrayptr(np);
						nq = nv_opensub(np);
						if((flags&NV_ASSIGN) && (!nq || nv_isnull(nq)))
							ap->nelem++;
						if(!nq)
							goto addsub;
						else
							np = nq;
					}
					return np;
				}
				if(np==nq)
					flags &= ~(noscope?0:NV_NOSCOPE);
#if SHOPT_FIXEDARRAY
				else if(c || n)
#else
				else if(c)
#endif /* SHOPT_FIXEDARRAY */
				{
#if SHOPT_FIXEDARRAY
					static char null[1] = "";
#endif /* SHOPT_FIXEDARRAY */
					ptrdiff_t z = (cp-sp);
					/*
					 * Eliminate a namespace prefix from the copied name when the current
					 * table is that namespace (but not for types); the copied name is used
					 * to build the full name for further subscript/member lookup in that
					 * namespace's dictionary. The namespace name is copied first because
					 * both nv_name() calls may return sh.strbuf contents.
					 */
					{
						char *xp = NULL;
						size_t xlen = 0;
						if(sh.last_table && !nv_type(sh.last_table))
						{
							Namval_t *lt = sh.last_table;
							xp = sh_strdup(nv_name(lt));
							sh.last_table = lt;
							xlen = strlen(xp);
						}
						cp = nv_name(np);
						if(xp && strncmp(cp,xp,xlen)==0 && cp[xlen]=='.')
							cp += xlen+1;
						free(xp);
					}
					copy = (ptrdiff_t)strlen(cp);
					dp->namflags |= NAMFUN_NOFREE;
#if SHOPT_FIXEDARRAY
					if(*sp==0)
						name = cp;
					else
#endif /* SHOPT_FIXEDARRAY */
						name = copystack(cp,sp,sub);
					sp = (char*)name + copy;
					cp = sp+z;
					c = *sp;
					if(!noscope)
						flags &= ~NV_NOSCOPE;
#if SHOPT_FIXEDARRAY
					if(c==0)
						nv_endsubscript(np,null,NV_ADD);
#endif /* SHOPT_FIXEDARRAY */
				}
				flags |= NV_NOREF;
				if(*cp==0 &&  nv_isnull(np) && !nv_isarray(np))
					nofree = NV_NOFREE;
			}
			sh.last_root = root;
			if(*cp && cp[1]=='.')
				cp++;
			if(c=='.' && (cp[1]==0 ||  cp[1]=='=' || cp[1]=='+'))
			{
				nv_local = 1;
				if(np)
					nv_onattr(np,nofree);
				return np;
			}
			if(cp[-1]=='.')
				cp--;
			do
			{
#if SHOPT_FIXEDARRAY
				int fixed;
#endif /* SHOPT_FIXEDARRAY */
				if(!np)
				{
					if(!nq && !sh.namref_root && *sp=='[' && *cp==0 && cp[-1]==']')
					{
						/*
						 * for backward compatibility
						 * evaluate subscript for
						 * possible side effects
						 */
						cp[-1] = 0;
						sh_arith(sp+1);
						cp[-1] = ']';
					}
					return np;
				}
#if SHOPT_FIXEDARRAY
				fixed = 0;
				if((ap=nv_arrayptr(np)) && ap->fixed)
					fixed = 1;
#endif /* SHOPT_FIXEDARRAY */
				if(c=='[' || (c=='.' && nv_isarray(np)))
				{
					nvflag_t nvflags = 0;
					int idx = -2;  /* later on we need to know if nv_aindex returned 0, so this must be negative */
					sh.nv_putsub_already_called_sh_arith = 0;
					sub = NULL;
					mode &= ~NV_NOSCOPE;
					if(c=='[')
					{
#if SHOPT_FIXEDARRAY
						ap = nv_arrayptr(np);
#endif /* SHOPT_FIXEDARRAY */
						nvflags = mode|nv_isarray(np);
						if(!mode && (flags&NV_ARRAY) && ((c=sp[1])=='*' || c=='@') && sp[2]==']')
						{
							/* not implemented yet */
							dp->last = cp;
							return np;
						}
#if SHOPT_FIXEDARRAY
						if(fixed)
							flags |= NV_FARRAY;
						else
#endif /* SHOPT_FIXEDARRAY */
						if((nvflags&NV_ADD)&&(flags&NV_ARRAY))
							nvflags |= ARRAY_FILL;
						if(flags&NV_ASSIGN)
							nvflags |= NV_ADD;
						cp = nv_endsubscript(np,sp,nvflags|(flags&(NV_ASSIGN|NV_FARRAY)));
#if SHOPT_FIXEDARRAY
						flags &= ~NV_FARRAY;
						if(fixed)
							flags &= ~NV_ARRAY;
#endif /* SHOPT_FIXEDARRAY */
					}
					else
					{
						cp = sp;
						/* a dot on an array is equivalent to subscript 0 */
						if(flags&NV_ASSIGN)
							nv_putsub(np, "0", 0, ARRAY_ADD|ARRAY_FILL);
						else
							nv_putsub(np, "0", 0, 0);
					}

					if((c = *cp)=='.'
					|| (c=='[' && nv_isarray(np))
					|| (nvflags&ARRAY_FILL)
					|| ((
#if SHOPT_FIXEDARRAY
					     ap ||
#endif
					           (flags&NV_ASSIGN)) && (flags&NV_ARRAY)))
					{
						ptrdiff_t m = cp-sp;
						size_t len;
						char *subesc;
						sub = m?nv_getsub(np):NULL;
						if(sub)
							subesc = nv_subesc(sub);
						else
						{
							if(m && !(nvflags&NV_ADD))
								return NULL;
							subesc = sub = "0";
						}
						len = strlen(subesc)+2;
						if(!copy)
						{
							copy = cp-name;
							dp->namflags |= NAMFUN_NOFREE;
							name = copystack(NULL, name,NULL);
							cp = (char*)name+copy;
							sp = cp-m;
						}
						if((ssize_t)len <= m)
						{
							memcpy(sp+1,subesc,len-2);
							sp[len-1] = ']';
							if((ssize_t)len < m)
							{
								char *dq = sp+len;
								while(*dq++=*cp++);
								cp = sp+len;
							}
						}
						else
						{
							ptrdiff_t r = (ptrdiff_t)len-m;
							m = sp-name;
							name = stack_extend(name, cp-1, r);
							sp = (char*)name + m;
							*sp = '[';
							memcpy(sp+1,subesc,len-2);
							sp[len-1] = ']';
							cp = sp+len;
						}
					}
					else if(c==0 && mode && (idx=nv_aindex(np))>0)
						nv_putsub(np,NULL,idx,0);
#if SHOPT_FIXEDARRAY
					else if((nvflags==0 || idx==0) && !fixed && (c==0 || (c=='[' && !nv_isarray(np))))
#else
					else if((nvflags==0 || idx==0) && (c==0 || (c=='[' && !nv_isarray(np))))
#endif /* SHOPT_FIXEDARRAY */
					{
						/* subscript must be 0 */
						/* avoid double arithmetic evaluation */
						if(sh.nv_putsub_already_called_sh_arith)
							idx = sh.nv_putsub_idx;
						else
						{
							cp[-1] = 0;
							idx = sh_arith(sp+1);
							cp[-1] = ']';
						}
						if(idx)
							return NULL;
						if(nv_isarray(np))
							nv_putsub(np,"0",0,ARRAY_FILL);
						if(c)
							sp = cp;
					}
					dp->last = cp;
					if(nv_isarray(np) && (c=='[' || c=='.' || (flags&NV_ARRAY)))
					{
					addsub:
						sp = cp;
						if(!(nq = nv_opensub(np)))
						{
							Namarr_t *aq = nv_arrayptr(np);
							if(!sub && (flags&NV_NOADD))
								return NULL;
							nvflags = mode|((flags&NV_NOADD)?0:NV_ADD);
							if(!aq && (nvflags&NV_ADD))
							{
								nv_putsub(np,sub,0,ARRAY_FILL);
								aq = nv_arrayptr(np);
							}
							if(nvflags && aq && !aq->table)
								aq->table = dtopen(&_Nvdisc,Dtoset);
							if(aq && aq->table && (nq=nv_search(sub,aq->table,nvflags)))
								nq->nvmeta = np;
							if(nq && nv_isnull(nq))
							{
								/* 0x100 tells nv_arraychild() the replaced scalar value is discarded */
								int discard = (c == 0 && (flags&(NV_ARRAY|NV_ASSIGN)) == (NV_ARRAY|NV_ASSIGN));
								nq = nv_arraychild(np, nq, c ? c : (discard ? 0x100 : 0));
							}
						}
						if(nq)
						{
							if(c=='.')
							{
								if(nv_arrayptr(nq))
								{
									if(flags&NV_NOADD)
										return NULL;
									errormsg(SH_DICT,ERROR_exit(1),e_notcompound,nv_name(nq));
									UNREACHABLE();
								}
								if(!nv_isvtree(nq))
								{
									if(flags&NV_NOADD)
										return NULL;
									nv_setvtree(nq);
								}
							}
							nv_onattr(np,nofree);
							nofree = 0;
							np = nq;
						}
						else if(strncmp(cp,"[0]",3))
							return nq;
						else
						{
							/* ignore [0]  */
							dp->last = cp += 3;
							c = *cp;
						}
					}
				}
#if SHOPT_FIXEDARRAY
				else if(nv_isarray(np) && (!fixed || cp[-1]!=']'))
#else
				else if(nv_isarray(np))
#endif /* SHOPT_FIXEDARRAY */
				{
					if(c==0 && (flags&NV_MOVE))
						return np;
					nv_putsub(np,NULL,0,ARRAY_UNDEF);
				}
				nv_onattr(np,nofree);
				nofree = 0;
				if(c=='.' && (fp=np->nvfun))
				{
					for(; fp; fp=fp->next)
					{
						if(fp->disc && fp->disc->createf)
							break;
					}
					if(fp)
					{
						if((nq = (*fp->disc->createf)(np,cp+1,flags,fp)) == np)
						{
							add = NV_ADD;
							sh.last_table = NULL;
							break;
						}
						else if(np=nq)
						{
							if((c = *(sp=cp=dp->last=fp->last))==0)
							{
								if(nv_isarray(np) && sp[-1]!=']')
									nv_putsub(np,NULL,0,ARRAY_UNDEF);
								return np;
							}
						}
					}
				}
			}
			while(c=='[');
			if(c!='.' || cp[1]=='.')
				return np;
			cp++;
			break;
		    default:
			dp->last = cp;
			if((c = mbchar(cp)) && !isaletter(c))
				return np;
			while(xp=cp, c=mbchar(cp), isaname(c));
			cp = xp;
		}
	}
	UNREACHABLE();
}

/*
 * delete the node <np> from the dictionary <root> and clear from the cache
 * if <root> is NULL, only the cache is cleared
 * if flags does not contain NV_NOFREE, the node is freed
 * if flags contains NV_REF, does not set NullNode to avoid defeating nameref loop detection
 * if np==0 && !root && flags==0, delete the Refdict dictionary
 */
void nv_delete(Namval_t* np, Dt_t *root, nvflag_t flags)
{
#if NVCACHE
	int			c;
	struct Cache_entry	*xp;
	for(c=0,xp=nvcache.entries ; c < NVCACHE; xp= &nvcache.entries[++c])
	{
		if(xp->np==np)
			xp->root = NULL;
	}
#endif
	if(!np && !root && flags==0)
	{
		if(Refdict)
			dtclose(Refdict);
		Refdict = NULL;
		return;
	}
	if(root || !(flags&NV_NOFREE))
	{
		if(!(flags&NV_FUNCTION) && Refdict)
		{
			Namval_t **key = &np;
			struct Namref *rp;
			while(rp = (struct Namref*)dtmatch(Refdict,key))
			{
				if(rp->sub)
					free(rp->sub);
				rp->sub = NULL;
				rp = dtremove(Refdict,rp);
				if(rp && !(flags&NV_REF))
					rp->np = &NullNode;
			}
		}
	}
	if(root)
	{
		if(dtdelete(root,np))
		{
			if(!(flags&NV_NOFREE) && ((flags&NV_FUNCTION) || !nv_subsaved(np,flags&NV_TABLE)))
			{
				Namarr_t *ap;
				if(nv_isarray(np) && np->nvfun && (ap=nv_arrayptr(np)) && array_assoc(ap))
				{
					/* free associative array from memory */
					while(nv_associative(np,NULL,NV_ANEXT))
						nv_associative(np,NULL,NV_ADELETE);
					nv_associative(np,NULL,NV_AFREE);
					free(np->nvfun);
				}
				if(nv_isarray(np) || nv_isvtree(np))
					sh_subclearref(np);
				if(!nv_ispredef(np))
					free(np);
			}
		}
	}
}

/*
 * Put <arg> into associative memory.
 * If <flags> & NV_ARRAY then follow array to next subscript
 * If <flags> & NV_NOARRAY then subscript is not allowed
 * If <flags> & NV_NOSCOPE then use the current scope only
 * If <flags> & NV_ASSIGN then assignment is allowed
 * If <flags> & NV_IDENT then name must be an identifier
 * If <flags> & NV_VARNAME then name must be a valid variable name
 * If <flags> & NV_NOADD then node will not be added if not found
 * If <flags> & NV_NOREF then don't follow reference
 * If <flags> & NV_NOFAIL then don't generate an error message on failure
 * If <flags> & NV_STATIC then unset before an assignment
 * If <flags> & NV_UNATTR then unset attributes before assignment
 * SH_INIT is only set while initializing the environment
 */
Namval_t *nv_open(const char *name, Dt_t *root, nvflag_t flags)
{
	char			*cp=(char*)name;
	ssize_t			c;
	Namval_t		*np = NULL;
	Namfun_t		fun = { 0 };
	nvflag_t		append = 0;
	const char		*msg = e_varname;
	char			*fname = NULL;
	ptrdiff_t		offset = stktell(sh.stk);
	Dt_t			*funroot = NULL;
#if NVCACHE
	struct Cache_entry	*xp;
#endif
	sh_stats(STAT_NVOPEN);
	sh.openmatch = NULL;
	sh.last_table = NULL;
	if(!root)
		root = sh.var_tree;
	sh.last_root = root;
	if(root==sh.fun_tree)
	{
		flags |= NV_NOREF;
		msg = e_badfun;
		if(strchr(name,'.'))
		{
			name = cp = copystack(NULL,name,NULL);
			fname = strrchr(cp,'.');
			*fname = 0;
			fun.namflags |= NAMFUN_NOFREE;
			flags &= ~NV_IDENT;
			funroot = root;
			root = sh.var_tree;
		}
	}
	else if(!(flags&(NV_IDENT|NV_VARNAME|NV_ASSIGN)))
	{
		nvflag_t mode = ((flags&NV_NOADD)?0:NV_ADD);
		if(flags&NV_NOSCOPE)
			mode |= NV_NOSCOPE;
		np = nv_search(name,root,mode);
		if(np && !(flags&NV_REF))
		{
			while(nv_isref(np))
			{
				sh.last_table = nv_reftable(np);
				np = nv_refnode(np);
			}
		}
		return np;
	}
	else if(sh.prefix && (flags&NV_ASSIGN))
	{
		name = cp = copystack(sh.prefix,name,NULL);
		fun.namflags |= NAMFUN_NOFREE;
	}
	c = *(unsigned char*)cp;
	if(root==sh.alias_tree)
	{
		msg = e_aliname;
		while((c= *(unsigned char*)cp++) && (c!='=') && (c!='/') &&
			(c>=0x200 || !(c=sh_lexstates[ST_NORM][c]) || c==S_EPAT || c==S_COLON));
		if(c= *--cp)
			*cp = 0;
		np = nv_search(name, root, (flags&NV_NOADD)?0:NV_ADD);
		if(c)
			*cp = (char)c;
		goto skip;
	}
	else if(flags&NV_IDENT)
		msg = e_ident;
	else if(c=='.')
	{
		c = *++cp;
		flags |= NV_NOREF;
		if(root==sh.var_tree)
			root = sh.var_base;
		sh.last_table = NULL;
	}
	if(c=(ssize_t)!isaletter((wchar_t)c))
		goto skip;
#if NVCACHE
	for(c=0,xp=nvcache.entries ; c < NVCACHE; xp= &nvcache.entries[++c])
	{
		if(xp->root!=root)
			continue;
		if(xp->namespace==sh.namespace && (flags&(NV_ARRAY|NV_NOSCOPE))==xp->flags && strncmp(xp->name,name,xp->len)==0 && (name[xp->len]==0 || name[xp->len]=='=' || name[xp->len]=='+'))
		{
			sh_stats(STAT_NVHITS);
			np = xp->np;
			cp = (char*)name+xp->len;
			if(nv_isarray(np) && !(flags&NV_MOVE))
				 nv_putsub(np,NULL,0,ARRAY_UNDEF);
			sh.last_table = xp->last_table;
			sh.last_root = xp->last_root;
			goto nocache;
		}
	}
	nvcache.ok = 1;
#endif
	np = nv_create(name, root, flags, &fun);
	cp = fun.last;
#if NVCACHE
	if(np && nvcache.ok && cp[-1]!=']')
	{
		xp = &nvcache.entries[nvcache.index];
		if(*cp)
		{
			const char *sp = strchr(name,*cp);
			if(!sp)
				goto nocache;
			xp->len = (size_t)(sp-name);
		}
		else
			xp->len = strlen(name);
		c = (ssize_t)roundof(xp->len+1,32U);
		if((size_t)c > xp->size)
		{
			xp->name = sh_realloc(xp->name, (size_t)c);
			xp->size = (size_t)c;
		}
		memcpy(xp->name,name,xp->len);
		xp->name[xp->len] = 0;
		xp->root = root;
		xp->np = np;
		xp->namespace = sh.namespace;
		xp->last_table = sh.last_table;
		xp->last_root = sh.last_root;
		xp->flags = (flags&(NV_ARRAY|NV_NOSCOPE));
		nvcache.index = (nvcache.index+1)&(NVCACHE-1);
	}
nocache:
	nvcache.ok = 0;
#endif
	if(fname)
	{
		nvflag_t f = (flags&NV_NOSCOPE)|((flags&NV_NOADD)?0:NV_ADD);
		*fname = '.';
		np = nv_search(name, funroot, f);
		*fname = 0;
	}
	else
	{
		if(*cp=='.' && cp[1]=='.')
		{
			append |= NV_NODISC;
			cp+=2;
		}
		if(*cp=='+' && cp[1]=='=')
		{
			append |= NV_APPEND;
			cp++;
		}
	}
	c = *cp;
skip:
	if(np && sh.mktype)
		np = nv_addnode(np,0);
	if(c=='=' && np && (flags&NV_ASSIGN))
	{
		cp++;
		if(sh_isstate(SH_INIT))
			nv_putval(np, cp, NV_RDONLY);
		else
		{
			char *sub = NULL, *prefix = sh.prefix;
			Namval_t *mp;
			Namarr_t *ap;
			int isref;
			nvflag_t f;
			sh.prefix = NULL;
			if((flags&NV_STATIC) && !sh.mktype)
			{
				if(!nv_isnull(np))
				{
					sh.prefix = prefix;
					return np;
				}
			}
			isref = nv_isref(np);
#if SHOPT_FIXEDARRAY
			if(sh_isoption(SH_XTRACE) && (ap=nv_arrayptr(np)) && !ap->fixed)
#else
			if(sh_isoption(SH_XTRACE) && nv_isarray(np))
#endif /* SHOPT_FIXEDARRAY */
				sub = nv_getsub(np);
			f = msg==e_aliname? 0: (append | (flags&NV_EXPORT));
			if(isref)
				nv_offattr(np,NV_REF);
			if(!append && (flags&NV_UNATTR))
			{
				if(!np->nvfun)
					nv_unset(np,NV_EXPORT);
			}
			if(flags&NV_MOVE)
			{
				if(ap=nv_arrayptr(np))
				{
					if(mp=nv_opensub(np))
						np = mp;
					else if(!array_assoc(ap) && (mp = nv_open(cp,sh.var_tree,NV_NOFAIL|NV_VARNAME|NV_NOARRAY|NV_NOADD)) && nv_isvtree(np))
					{
						ap->flags |= ARRAY_TREE;
						nv_putsub(np,NULL,nv_aindex(np),ARRAY_ADD);
						np = nv_opensub(np);
						ap->flags &= ~ARRAY_TREE;
						ap->nelem -= 1;
					}
				}
				nv_unset(np,NV_EXPORT);
				/*
				 * For typed/compound destinations, storing the source name raw avoids nv_putval()
				 * expanding it to the source value through the discipline. Plain destinations
				 * keep the nv_putval() below, which also creates a missing array element.
				 */
				if(nv_isvtree(np) || nv_type(np) || nv_isattr(np,NV_INTEGER))
					np->nvalue = strdup(cp);
				else
					nv_putval(np, cp, f);
			}
			else
				nv_putval(np, cp, f);
			if(isref)
			{
				if(nv_search((char*)np,sh.var_base,NV_REF))
					sh.last_root = sh.var_base;
				nv_setref(np,NULL,NV_VARNAME);
			}
			savesub = sub;
			sh.prefix = prefix;
		}
		nv_onattr(np, flags&~(NV_ATTRIBUTES|NV_OPENMASK));
	}
	else if(c)
	{
		if(flags&NV_NOFAIL)
			return NULL;
		if(c=='.')
			msg = e_noparent;
		else if(c=='[')
			msg = e_noarray;
		errormsg(SH_DICT,ERROR_exit(1),msg,name);
		UNREACHABLE();
	}
	if(fun.namflags & NAMFUN_NOFREE)
		stkseek(sh.stk,offset);
	return np;
}

static ptrdiff_t ja_size(char*, ptrdiff_t, int);
static void ja_restore(void);
static char *savep;
static char savechars[8+1];

/*
 * Convert an Sfdouble_t to its 64-bit unsigned integer representation,
 * truncating toward zero and wrapping modulo 2**64. This avoids undefined
 * float-to-integer casts for negative, fractional or out-of-range values.
 */
static Sfulong_t d2u64(Sfdouble_t d)
{
	Sfulong_t	u;
	if(!isfinite(d))
		return 0;
	if(d < 0)
	{
		d = -d;
		if(d >= LDBL_ULLONG_LIMIT)
			d = fmodl(d, LDBL_ULLONG_LIMIT);
		u = (Sfulong_t)d;
		return -u;
	}
	if(d >= LDBL_ULLONG_LIMIT)
		d = fmodl(d, LDBL_ULLONG_LIMIT);
	return (Sfulong_t)d;
}

/*
 * Parse a string that consists entirely of an integer literal into its
 * 64-bit unsigned bit pattern. Return 1 on success, 0 to fall back to
 * arithmetic evaluation (for expressions, variables, floats, etc.).
 */
static int str2u64(const char *sp, Sfulong_t *up)
{
	char		*end, *uend;
	char		base = 0;
	const char	*p = sp;
	long long	r;
	int		oerrno = errno;
	/* let sh_arith() handle leading zeros, which may be octal or decimal */
	while(isspace((unsigned char)*p))
		p++;
	if(*p == '+' || *p == '-')
		p++;
	if(*p == '0' && p[1])
		return 0;
	errno = 0;
	r = strtonll(sp, &end, &base, -1);
	if(end != sp && *end == '\0' && !errno)
	{
		*up = (Sfulong_t)r;
		errno = oerrno;
		return 1;
	}
	if(end != sp && *end == '\0' && r == LLONG_MAX && errno == ERANGE)
	{
		/* positive decimal in (LLONG_MAX, ULLONG_MAX] */
		errno = 0;
		*up = strtoull(sp, &uend, 10);
		if(!errno && uend == end)
		{
			errno = oerrno;
			return 1;
		}
	}
	errno = oerrno;
	return 0;
}

/*
 * Convert a numeric string to a 64-bit unsigned bit pattern. Simple integer
 * literals are parsed exactly; other strings are evaluated arithmetically.
 */
static Sfulong_t str2u64val(const char *sp)
{
	Sfulong_t	u;
	return str2u64(sp, &u) ? u : d2u64(sh_arith(sp));
}

/*
 * Put value <sp> into name-value node <np>.
 * If <np> is an array, then the element given by the
 *   current index is assigned to.
 * If <flags> contains NV_RDONLY, readonly attribute is ignored.
 * If <flags> contains NV_INTEGER, sp is a pointer to a number.
 * If <flags> contains NV_NOFREE, previous value is freed, and <sp>
 * becomes value of node and <flags> becomes attributes.
 */
void nv_putval(Namval_t *np, const char *sp, nvflag_t flags)
{
	void		**vpp;	/* pointer to value pointer */
	size_t		size = 0;
	int		was_local = nv_local;
	int		noreuse = 0;	/* do not reuse (realloc) the old value buffer */
#if SHOPT_FIXEDARRAY
	Namarr_t	*ap;
#endif /* SHOPT_FIXEDARRAY */
	/*
	 * When we are in an invocation-local scope and we are using the
	 * += operator, clone the variable from the previous scope.
	 */
	if(sh.invoc_local && (flags&NV_APPEND) && nv_isnull(np))
	{
		Namval_t *mp = nv_search(np->nvname,sh.var_tree->view,0);
		if(mp)
			nv_clone(mp,np,0);
	}
	/* Don't alter readonly variables */
	if(!(flags&NV_RDONLY) && nv_isattr(np,NV_RDONLY))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_readonly, nv_name(np));
		UNREACHABLE();
	}
	/* Create a local scope when inside of a virtual subshell */
	nv_setoptimize(NULL);
	if(sh.subshell && !nv_local && !(flags&NV_RDONLY))
		sh_assignok(np,1);
	/* Export the variable if 'set -o allexport' is enabled */
	if(sh_isoption(SH_ALLEXPORT))
	{
		flags |= NV_EXPORT;
		nv_onattr(np,NV_EXPORT);
	}
	if(np->nvfun && np->nvfun->disc && !(flags&NV_NODISC) && !nv_isref(np))
	{
		/* This function contains disc */
		if(!nv_local)
		{
			nv_local=1;
			nv_putv(np,sp,flags,np->nvfun);
			if(sp && ((flags&NV_EXPORT) || nv_isattr(np,NV_EXPORT)))
				env_change();
			return;
		}
		/* called from disc, assign the actual value */
	}
	flags &= ~NV_NODISC;
	nv_local=0;
	if(flags&(NV_NOREF|NV_NOFREE))
	{
		if(np->nvalue && np->nvalue!=sp && !nv_isattr(np,NV_NOFREE))
			free(np->nvalue);
		np->nvalue = (void*)sp;
		nv_setattr(np,(flags&~NV_RDONLY)|NV_NOFREE);
		return;
	}
#if SHOPT_FIXEDARRAY
	if(np->nvalue && nv_isarray(np) && (ap=nv_arrayptr(np)) && !ap->fixed)
#else
	if(np->nvalue && nv_isarray(np) && nv_arrayptr(np))
#endif /* SHOPT_FIXEDARRAY */
		vpp = np->nvalue;
	else
		vpp = &np->nvalue;
	if(*vpp==Empty)
		*vpp = NULL;
	if(nv_isattr(np,NV_INTEGER))
	{
		if(!sp)
		{
			/* Clearing the value must release numeric storage, not allocate zeroed storage */
			if(*vpp && *vpp!=Empty && *vpp!=AltEmpty && !nv_isattr(np,NV_NOFREE))
				free(*vpp);
			*vpp = NULL;
			if(!was_local && ((flags&NV_EXPORT) || nv_isattr(np,NV_EXPORT)))
				env_change();
			return;
		}
		/*
		 * A new numeric value may be allocated below. NV_NOFREE only
		 * applies to the old value, so clear it before allocating.
		 */
		if(!*vpp)
			nv_offattr(np,NV_NOFREE);
		if(nv_isattr(np, NV_DOUBLE) == NV_DOUBLE)
		{
			if(nv_isattr(np, NV_LONG) && sizeof(double)<sizeof(Sfdouble_t))
			{
				Sfdouble_t ld, old=0;
				if(flags&NV_INTEGER)
				{
					if(flags&NV_LONG)
						ld = *((Sfdouble_t*)sp);
					else if(flags&NV_SHORT)
						ld = *((float*)sp);
					else
						ld = *((double*)sp);
				}
				else if(sp)
					ld = sh_arith(sp);
				if(!*vpp)
					*vpp = sh_malloc(sizeof(Sfdouble_t));
				else if(flags&NV_APPEND)
					old = *(Sfdouble_t*)*vpp;
				*(Sfdouble_t*)*vpp = old ? ld+old : ld;
			}
			else
			{
				double d,od=0;
				if(flags&NV_INTEGER)
				{
					if(flags&NV_LONG)
						d = (double)(*(Sfdouble_t*)sp);
					else if(flags&NV_SHORT)
						d = (double)(*(float*)sp);
					else
						d = *(double*)sp;
				}
				else if(sp)
					d = sh_arith(sp);
				if(!*vpp)
					*vpp = sh_malloc(sizeof(double));
				else if(flags&NV_APPEND)
					od = *(double*)*vpp;
				*(double*)*vpp = od ? d+od : d;
			}
		}
		else
		{
			if(nv_isattr(np, NV_LONG) && sizeof(int32_t)<sizeof(Sflong_t))
			{
				if(nv_isattr(np, NV_UNSIGN))
				{
					Sfulong_t ul=0, oul=0;
					if(flags&NV_INTEGER)
					{
						if((flags&NV_DOUBLE) == NV_DOUBLE)
						{
							Sfdouble_t d;
							if(flags&NV_LONG)
								d = *((Sfdouble_t*)sp);
							else if(flags&NV_SHORT)
								d = *((float*)sp);
							else
								d = *((double*)sp);
							ul = d2u64(d);
						}
						else if(flags&NV_LONG)
							ul = *((Sfulong_t*)sp);
						else if(flags&NV_SHORT)
							ul = *((uint16_t*)sp);
						else
							ul = *((uint32_t*)sp);
					}
					else if(sp)
						ul = str2u64val(sp);
					if(!*vpp)
						*vpp = sh_malloc(sizeof(Sfulong_t));
					else if(flags&NV_APPEND)
						oul = *(Sfulong_t*)*vpp;
					*(Sfulong_t*)*vpp = ul + oul;
				}
				else
				{
					Sflong_t ll=0, oll=0;
					if(flags&NV_INTEGER)
					{
						if((flags&NV_DOUBLE) == NV_DOUBLE)
						{
							Sfdouble_t d;
							if(flags&NV_LONG)
								d = *((Sfdouble_t*)sp);
							else if(flags&NV_SHORT)
								d = *((float*)sp);
							else
								d = *((double*)sp);
							ll = (Sflong_t)d2u64(d);
						}
						else if(flags&NV_LONG)
							ll = *((Sflong_t*)sp);
						else if(flags&NV_SHORT)
							ll = *((int16_t*)sp);
						else
							ll = *((int32_t*)sp);
					}
					else if(sp)
						ll = (Sflong_t)str2u64val(sp);
					if(!*vpp)
						*vpp = sh_malloc(sizeof(Sflong_t));
					else if(flags&NV_APPEND)
						oll = *(Sflong_t*)*vpp;
					*(Sflong_t*)*vpp = (Sflong_t)((Sfulong_t)ll + (Sfulong_t)oll);
				}
			}
			else
			{
				Sfulong_t u=0;
				if(flags&NV_INTEGER)
				{
					if((flags&NV_DOUBLE) == NV_DOUBLE)
					{
						Sfdouble_t d;
						if(flags&NV_LONG)
							d = *((Sfdouble_t*)sp);
						else if(flags&NV_SHORT)
							d = *((float*)sp);
						else
							d = *((double*)sp);
						u = d2u64(d);
					}
					else if(nv_isattr(np,NV_UNSIGN))
					{
						if(flags&NV_LONG)
							u = *((Sfulong_t*)sp);
						else if(flags&NV_SHORT)
							u = *((uint16_t*)sp);
						else
							u = *((uint32_t*)sp);
					}
					else
					{
						if(flags&NV_LONG)
							u = (Sfulong_t)*((Sflong_t*)sp);
						else if(flags&NV_SHORT)
							u = (Sfulong_t)*((int16_t*)sp);
						else
							u = (Sfulong_t)*((int32_t*)sp);
					}
				}
				else if(sp)
					u = str2u64val(sp);
				if(nv_size(np) <= 1)
					nv_setsize(np,10);
				if(nv_isattr(np,NV_SHORT))
				{
					uint16_t us=0;
					if(!*vpp)
						*vpp = sh_malloc(sizeof(int16_t));
					else if(flags&NV_APPEND)
						us = *(uint16_t*)*vpp;
					*(uint16_t*)*vpp = (uint16_t)(us + (uint16_t)u);
				}
				else
				{
					uint32_t ul=0;
					if(!*vpp)
						*vpp = sh_malloc(sizeof(int32_t));
					else if(flags&NV_APPEND)
						ul = *(uint32_t*)*vpp;
					*(uint32_t*)*vpp = ul + (uint32_t)u;
				}
			}
		}
	}
	else
	{
		void *tofree = NULL;
		ptrdiff_t offset = 0;
		char buff[PATH_MAX];
		if(flags&NV_INTEGER)
		{
			if((flags&NV_DOUBLE)==NV_DOUBLE)
			{
				if(flags&NV_LONG)
					sfprintf(sh.strbuf,"%.*Lg",LDBL_DIG,*((Sfdouble_t*)sp));
				else
					sfprintf(sh.strbuf,"%.*g",DBL_DIG,*((double*)sp));
			}
			else if(flags&NV_UNSIGN)
			{
				if(flags&NV_LONG)
					sfprintf(sh.strbuf,"%I*lu",sizeof(Sfulong_t),*((Sfulong_t*)sp));
				else
					sfprintf(sh.strbuf,"%lu",(unsigned long)((flags&NV_SHORT)?*((uint16_t*)sp):*((uint32_t*)sp)));
			}
			else
			{
				if(flags&NV_LONG)
					sfprintf(sh.strbuf,"%I*ld",sizeof(Sflong_t),*((Sflong_t*)sp));
				else
					sfprintf(sh.strbuf,"%ld",(long)((flags&NV_SHORT)?*((int16_t*)sp):*((int32_t*)sp)));
			}
			sp = sh_struse(sh.strbuf);
		}
		if(nv_isattr(np, NV_HOST|NV_INTEGER)==NV_HOST && sp)
		{
			/*
			 * return the host file name given the UNIX name
			 */
			memset(buff,0,sizeof buff);
			pathnative(sp,buff,sizeof(buff));
			if(buff[1]==':' && buff[2]=='/')
			{
				buff[2] = '\\';
				if(*buff>='A' &&  *buff<='Z')
					*buff += 'a'-'A';
			}
			sp = buff;
		}
		else if((nv_isattr(np, NV_RJUST|NV_ZFILL|NV_LJUST)) && sp)
		{
			for( ; *sp == ' ' || *sp == '\t'; sp++)
				;
			if((nv_isattr(np,NV_ZFILL)) && (nv_isattr(np,NV_LJUST)))
				for( ; *sp == '0'; sp++)
					;
			size = nv_size(np);
			if(size)
				size = (size_t)ja_size((char*)sp,(ptrdiff_t)size,nv_isattr(np,NV_RJUST|NV_ZFILL));
		}
		if(!*vpp || *(char*)*vpp==0)
			flags &= ~NV_APPEND;
		if(!nv_isattr(np, NV_NOFREE))
		{
			/* delay free in case <sp> points into free region */
			tofree = *vpp;
		}
		if(nv_isattr(np,NV_LJUST|NV_RJUST) && nv_isattr(np,NV_LJUST|NV_RJUST)!=(NV_LJUST|NV_RJUST))
			noreuse = 1;
		if(!sp)
			*vpp = NULL;
		else
		{
			char *cp = NULL;	/* pointer to new string */
			size_t dot;		/* attribute or type length; defaults to string length */
			size_t append = 0;	/* offset for appending */
			if(sp==*vpp && !(flags&NV_APPEND))
				return;
			dot = strlen(sp);
			if(nv_isattr(np,NV_BINARY))
			{
				size_t oldsize = (flags&NV_APPEND)?nv_size(np):0;
				if(flags&NV_RAW)
				{
					if(tofree)
					{
						free(tofree);
						nv_offattr(np,NV_NOFREE);
					}
					*vpp = (void*)sp;
					return;
				}
				size = 0;
				if(nv_isattr(np,NV_ZFILL))
					size = nv_size(np);
				if(size==0)
					size = oldsize + (3*dot/4);
				cp = (char*)sh_malloc(size+1);
				*cp = 0;
				nv_offattr(np,NV_NOFREE);
				if(oldsize)
					memcpy(cp,*vpp,oldsize);
				*vpp = cp;
				if(size <= oldsize)
				{
					nv_setsize(np,size);
					if(tofree && tofree!=Empty && tofree!=AltEmpty)
						free(tofree);
					return;
				}
				dot = (size_t)base64decode(sp,dot, NULL, cp+oldsize, size-oldsize,NULL);
				dot += oldsize;
				if(!nv_isattr(np,NV_ZFILL) || nv_size(np)==0)
					nv_setsize(np,dot);
				else if(nv_isattr(np,NV_ZFILL) && (size>dot))
					memset(&cp[dot],0,size-dot);
				if(tofree && tofree!=Empty && tofree!=AltEmpty)
					free(tofree);
				return;
			}
			else
			{
				if(size==0 && nv_isattr(np,NV_HOST)!=NV_HOST &&nv_isattr(np,NV_LJUST|NV_RJUST|NV_ZFILL))
				{
					nv_setsize(np,size=dot);
					tofree = *vpp;
				}
				else if(size > dot)
					dot = size;
				else if(nv_isattr(np,NV_LJUST|NV_RJUST)==NV_LJUST && dot>size)
					dot = size;
				if(flags&NV_APPEND)
				{
					if(dot==0)
						return;
					append = strlen(*vpp);
					if(!tofree || size)
					{
						offset = stktell(sh.stk);
						sfputr(sh.stk,*vpp,-1);
						sfputr(sh.stk,sp,0);
						sp = stkptr(sh.stk,offset);
						dot += append;
						append = 0;
					}
					else
					{
						flags &= ~NV_APPEND;
					}
				}
			}
			if(size==0 || tofree || dot || !(cp = *vpp))
			{
				if(dot==0 && !nv_isattr(np,NV_LJUST|NV_RJUST))
				{
					cp = AltEmpty;
					nv_onattr(np,NV_NOFREE);
				}
				else
				{
					if(!noreuse && tofree && tofree!=Empty && tofree!=AltEmpty)
					{
						cp = (char*)sh_realloc(tofree, dot+append+1);
						tofree = NULL;
					}
					else
						cp = (char*)sh_malloc(dot+append+1);
					cp[dot+append] = 0;
					nv_offattr(np,NV_NOFREE);
				}
			}
			if(dot)
			{
				char c = cp[dot+append];
				strncpy(cp+append, sp, dot+1);
				cp[dot+append] = c;
			}
			*vpp = cp;
			if(nv_isattr(np, NV_RJUST) && nv_isattr(np, NV_ZFILL))
				rightjust(cp,size,'0');
			else if(nv_isattr(np, NV_LJUST|NV_RJUST)==NV_RJUST)
				rightjust(cp,size,' ');
			else if(nv_isattr(np, NV_LJUST|NV_RJUST)==NV_LJUST)
			{
				char *dp;
				dp = strlen (cp) + cp;
				cp = cp+size;
				for (; dp < cp; *dp++ = ' ');
			 }
			/* restore original string */
			if(savep)
				ja_restore();
		}
		if(flags&NV_APPEND)
			stkseek(sh.stk,offset);
		if(tofree && tofree!=Empty && tofree!=AltEmpty)
			free(tofree);
	}
	if(!was_local && ((flags&NV_EXPORT) || nv_isattr(np,NV_EXPORT)))
		env_change();
	return;
}

/*
 *
 *   Right-justify <str> so that it contains no more than
 *   <size> characters.  If <str> contains fewer than <size>
 *   characters, left-pad with <fill>.  Trailing blanks
 *   in <str> will be ignored.
 *
 *   If the leftmost digit in <str> is not a digit, <fill>
 *   will default to a blank.
 */
static void rightjust(char *str, size_t size, char fill)
{
	char *cp,*sp;
	size_t n = strlen(str);

	/* ignore trailing blanks */
	for(cp=str+n;n && *--cp == ' ';n--);
	if (n == size)
		return;
	if(n > size)
	{
		*(str+n) = 0;
		for (sp = str, cp = str+n-size; sp <= str+size; *sp++ = *cp++);
		return;
	}
	else *(sp = str+size) = 0;
	if (n == 0)
	{
		while (sp > str)
			*--sp = ' ';
		return;
	}
	while(n)
	{
		n--;
		sp--;
		*sp = *cp--;
	}
	if(!isdigit((unsigned char)*str))
		fill = ' ';
	while(sp>str)
		*--sp = fill;
	return;
}

/*
 * Handle left and right justified fields for multibyte characters.
 * Given physical size, return a logical size that reflects the screen width.
 * Multi-width characters are replaced by spaces if they cross the boundary.
 * <type> is non-zero for right-justified fields.
 */

static ptrdiff_t ja_size(char *str,ptrdiff_t size,int type)
{
	char *cp = str, *oldcp = str;
	ptrdiff_t c = 0, n = size, oldn = size;
	while(*cp)
	{
		ptrdiff_t outsize;
		wchar_t w;
		oldn = n;
		w = mbchar(cp);
		if((outsize = mbwidth(w)) <0)
			outsize = 0;
		size -= outsize;
		c = cp-oldcp;
		n += c-outsize;
		oldcp = cp;
		if(size<=0 && type==0)
			break;
	}
	/* check for right justified fields that need truncating */
	if(size <0)
	{
		if(type==0)
		{
			/* left justified and character crosses field boundary */
			n = oldn;
			/* save boundary char and replace with spaces */
			size = c;
			savechars[size] = 0;
			while(size--)
			{
				savechars[size] = cp[size];
				cp[size] = ' ';
			}
			savep = cp;
		}
		size = -size;
		if(type)
			n -= (ja_size(str,size,0)-size);
	}
	return n;
}

static void ja_restore(void)
{
	char *cp = savechars;
	while(*cp)
		*savep++ = *cp++;
	savep = NULL;
}

static char *staknam(Namval_t *np, char *value)
{
	char *p,*q;
	q = stkalloc(sh.stk,strlen(nv_name(np))+(value?strlen(value):0)+2);
	p=strcopy(q,nv_name(np));
	*p++ = '=';
	strcpy(p,value);
	return q;
}

/*
 * put the name and attribute into value of attributes variable
 */
static void attstore(Namval_t *np, void *data)
{
	nvflag_t flag = np->nvflag;
	struct adata *ap = (struct adata*)data;
	ap->tp = 0;
	if(!(flag&NV_EXPORT) || (flag&NV_FUNCT))
		return;
	if((flag&(NV_UTOL|NV_LTOU|NV_INTEGER)) == (NV_UTOL|NV_LTOU))
	{
		data = (void*)nv_mapchar(np,0);
		if(data && strcmp(data,e_tolower) && strcmp(data,e_toupper))
			return;
	}
	flag &= ATTR_TO_EXPORT;
	*ap->attval++ = '=';
	if((flag&NV_DOUBLE) == NV_DOUBLE)
	{
		/* export doubles as integers for ksh88 compatibility */
		*ap->attval++ = ' ' + (char)(NV_INTEGER|(flag&~(NV_DOUBLE|NV_EXPNOTE)));
		*ap->attval = ' ';
	}
	else
	{
		*ap->attval++ = ' ' + (char)flag;
		if(flag&NV_INTEGER)
			*ap->attval = ' ' + (char)nv_size(np);
		else
			*ap->attval = ' ';
	}
	ap->attval = strcopy(++ap->attval,nv_name(np));
}

/*
 * Called from sh_envgen() to push an individual variable to export
 */
static void pushnam(Namval_t *np, void *data)
{
	char *value;
	struct adata *ap = (struct adata*)data;
	if(strchr(np->nvname,'.'))
		return;
	ap->tp = NULL;
	if(value=nv_getval(np))
		*ap->argnam++ = staknam(np,value);
	if(!sh_isoption(SH_POSIX) && nv_isattr(np,ATTR_TO_EXPORT))
		ap->attsize += (strlen(nv_name(np))+4);
}

/*
 * Generate the environment list for the child.
 */
char **sh_envgen(void)
{
	char **er;
	int namec;
	char *cp;
	struct adata data;
	size_t i;
	data.tp = NULL;
	data.mapname = NULL;
	/* L_ARGNOD gets generated automatically as full path name of command */
	nv_offattr(L_ARGNOD,NV_EXPORT);
	data.attsize = 6;
	namec = nv_scan(sh.var_tree,nullscan,NULL,NV_EXPORT,NV_EXPORT);
	namec += sh.save_env_n;
	er = stkalloc(sh.stk,(size_t)(namec+4)*sizeof(char*));
	data.argnam = (er+=2) + sh.save_env_n;
	/* Copy any saved non-importable env vars from the array created by import1var() in init.c */
	for (i = 0; i < sh.save_env_n; i++)
	{
		size_t sz = strlen(sh.save_env[i]) + 1;
		char *cp = stkalloc(sh.stk, sz);
		memcpy(cp, sh.save_env[i], sz);
		er[i] = cp;
	}
	/* Add exported vars */
	nv_scan(sh.var_tree, pushnam,&data,NV_EXPORT, NV_EXPORT);
	*data.argnam = (char*)stkalloc(sh.stk,data.attsize);
	/* Export variable attributes into env var named by e_envmarker, unless POSIX mode is on */
	cp = data.attval = strcopy(*data.argnam,e_envmarker);
	if(!sh_isoption(SH_POSIX))
		nv_scan(sh.var_tree, attstore,&data,0,ATTR_TO_EXPORT);
	*data.attval = 0;
	if(cp!=data.attval)
		data.argnam++;
	*data.argnam = NULL;
	return er;
}

struct scan
{
	void    (*scanfn)(Namval_t*, void*);
	nvflag_t scanmask;
	nvflag_t scanflags;
	int     scancount;
	void    *scandata;
};

static int scanfilter(Namval_t *np, struct scan *sp)
{
	nvflag_t k=np->nvflag;
	struct adata *tp = (struct adata*)sp->scandata;
	char	*cp;
	if(!is_abuiltin(np) && tp && tp->tp && nv_type(np)!=tp->tp)
		return 0;
	if(sp->scanmask==NV_TABLE && nv_isvtree(np))
		k = NV_TABLE;
	if(sp->scanmask?(k&sp->scanmask)==sp->scanflags:(!sp->scanflags || (k&sp->scanflags)))
	{
		if(tp && tp->mapname)
		{
			if(sp->scanflags==NV_FUNCTION || sp->scanflags==(NV_NOFREE|NV_BINARY|NV_RAW))
			{
				size_t n = strlen(tp->mapname);
				if(strncmp(np->nvname,tp->mapname,n) || np->nvname[n]!='.' || strchr(&np->nvname[n+1],'.'))
					return 0;
			}
			else if((sp->scanflags==NV_UTOL||sp->scanflags==NV_LTOU) && (cp=(char*)nv_mapchar(np,NULL)) && strcmp(cp,tp->mapname))
				return 0;
		}
		if(!np->nvalue && !np->nvfun && !nv_isattr(np,~NV_DEFAULT))
			return 0;
		if(sp->scanfn)
		{
			if(nv_isarray(np))
				nv_putsub(np,NULL,0,0);
			(*sp->scanfn)(np,sp->scandata);
		}
		sp->scancount++;
	}
	return 0;
}

/*
 * Handler function to invalidate a path name binding in the hash table
 */
void nv_rehash(Namval_t *np,void *data)
{
	NOT_USED(data);
	if(sh.subshell)
	{
		/* invalidate subshell node; if none exists, add a dummy */
		np = nv_search(nv_name(np),sh.track_tree,NV_ADD|NV_NOSCOPE);
	}
	nv_onattr(np,NV_NOALIAS);
}

/*
 * Walk through the name-value pairs
 * if <mask> is non-zero, then only nodes with (nvflags&mask)==flags
 *	are visited
 * If <mask> is zero, and <flags> non-zero, then nodes with one or
 *	more of <flags> is visited
 * If <mask> and <flags> are zero, then all nodes are visited
 */
int nv_scan(Dt_t *root, void (*fn)(Namval_t*,void*), void *data,nvflag_t mask, nvflag_t flags)
{
	Namval_t *np;
	Dt_t *base = NULL;
	struct scan sdata = {
		.scanmask = mask,
		.scanflags = flags&~NV_NOSCOPE,
		.scanfn = fn,
		.scandata = data
	};
	if(flags&NV_NOSCOPE)
		base = dtview((Dt_t*)root,NULL);
	for(np=(Namval_t*)dtfirst(root);np; np=(Namval_t*)dtnext(root,np))
		scanfilter(np, &sdata);
	if(base)
		dtview((Dt_t*)root,base);
	return sdata.scancount;
}

/*
 * create a new environment scope
 */
void sh_scope(struct argnod *envlist, int fun)
{
	Dt_t		*newscope, *newroot=sh.var_base;
	struct Ufunction	*rp;
#if SHOPT_NAMESPACE
	if(sh.namespace && nv_dict(sh.namespace)->view == sh.var_base)
		newroot = nv_dict(sh.namespace);
#endif /* SHOPT_NAMESPACE */
	newscope = dtopen(&_Nvdisc,Dtoset);
	if(envlist)
	{
		dtview(newscope,(Dt_t*)sh.var_tree);
		sh.var_tree = newscope;
		nv_setlist(envlist,NV_EXPORT|NV_NOSCOPE|NV_IDENT|NV_ASSIGN,NULL);
		if(!fun)
			return;
		sh.var_tree = dtview(newscope,NULL);
	}
	if((rp=sh.st.real_fun)  && rp->sdict)
	{
		dtview(rp->sdict,newroot);
		newroot = rp->sdict;
	}
	dtview(newscope,(Dt_t*)newroot);
	sh.var_tree = newscope;
}

static void table_unset(Dt_t *root, nvflag_t flags, Dt_t *oroot)
{
	Namval_t *np,*nq, *npnext;
	for(np=(Namval_t*)dtfirst(root);np;np=npnext)
	{
		if(nq=dtsearch(oroot,np))
		{
			if(nv_enforcedisc(nq))
			{
				unsigned int subshell = sh.subshell;
				sh.subshell = 0;
				if(nv_isattr(nq, NV_INTEGER))
				{
					Sfdouble_t d = nv_getnum(nq);
					nv_putval(nq,(char*)&d,NV_LDOUBLE);
				}
				else
					nv_putval(nq, nv_getval(nq), NV_RDONLY);
				sh.subshell = subshell;
				np->nvfun = NULL;
			}
			if(nv_isattr(nq,NV_EXPORT))
				env_change();
		}
		sh.last_root = root;
		sh.last_table = NULL;
		if(nv_isvtree(np))
		{
			size_t len = strlen(np->nvname);
			npnext = (Namval_t*)dtnext(root,np);
			while((nq=npnext) && strncmp(np->nvname,nq->nvname,len)==0 && nq->nvname[len]=='.')
			{
				if(nv_arrayptr(nq))
					nv_putsub(nq,NULL,0,ARRAY_SCAN);
				nv_unset(nq,flags);
				npnext = (Namval_t*)dtnext(root,nq);
				if(nq->nvfun)
					nv_savedfree(nq);
				nv_delete(nq,root,NV_TABLE);
			}
		}
		npnext = (Namval_t*)dtnext(root,np);
		if(nv_arrayptr(np))
			nv_putsub(np,NULL,0,ARRAY_SCAN);
		nv_unset(np,flags);
		if(np->nvfun)
			nv_savedfree(np);
		nv_delete(np,root,NV_TABLE);
	}
}

/*
 *   Set the value of <np> to NULL, and nullify any attributes
 *   that <np> may have had.  Free any freeable space occupied
 *   by the value of <np>.  If <np> denotes an array member, it
 *   will retain its attributes.
 *   <flags> can contain NV_RDONLY to override the readonly attribute
 *	being cleared.
 *   <flags> can contain NV_EXPORT to preserve nvmeta.
 */
void nv_unset(Namval_t *np, nvflag_t flags)
{
	void		**vpp;	/* pointer to value pointer */
#if SHOPT_FIXEDARRAY
	Namarr_t	*ap;
#endif /* SHOPT_FIXEDARRAY */
	if(np==SH_LEVELNOD)
		return;
	if(!(flags&NV_RDONLY) && nv_isattr(np,NV_RDONLY))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_readonly, nv_name(np));
		UNREACHABLE();
	}
	if(is_afunction(np) && np->nvalue)
	{
		struct Ufunction *rp = np->nvalue;
		struct slnod *slp = np->nvmeta;
		if(rp->running)
		{
			rp->running |= 1;
			return;
		}
		if(slp && !nv_isattr(np,NV_NOFREE))
		{
			/* free function definition */
			char *name=nv_name(np),*cp= strrchr(name,'.');
			if(cp)
			{
				Namval_t *npv;
				*cp = 0;
				npv = nv_open(name,sh.var_tree,NV_NOARRAY|NV_VARNAME|NV_NOADD|NV_NOFAIL);
				*cp++ = '.';
				if(npv && npv!=sh.namespace)
				{
					/*
					 * Only remove the discipline if this function is the one
					 * installed: the shell may have restored the parent's own
					 * discipline on <npv> already, as nv_restore() runs before
					 * the subshell's functions are freed.
					 */
					if((Namval_t*)nv_setdisc(npv,cp,npv,(Namfun_t*)npv)==np)
						nv_setdisc(npv,cp,NULL,(Namfun_t*)npv);
				}
			}
			if(rp->fname && sh.fpathdict)
				dtremove(sh.fpathdict, rp);
			if(rp->sdict)
			{
				Namval_t *mp, *nq;
				for(mp=(Namval_t*)dtfirst(rp->sdict);mp;mp=nq)
				{
					nq = dtnext(rp->sdict,mp);
					nv_unset(mp,NV_RDONLY);
					nv_delete(mp,rp->sdict,0);
				}
				dtclose(rp->sdict);
			}
			/* release the function's references to its body and nested stacks */
			sh_funstaks(slp->slchild,-2);
			if(slp->slptr)
				stkclose(slp->slptr);
			free(rp->help);
			rp->help = NULL;
			free(np->nvalue);
			np->nvalue = NULL;
		}
		goto done;
	}
	if(sh.subshell)
		sh_assignok(np,0);
	nv_offattr(np,NV_NODISC);
	if(np->nvfun && !nv_isref(np))
	{
		/* This function contains disc */
		if(!nv_local)
		{
			nv_local=1;
			nv_putv(np,NULL,flags,np->nvfun);
			nv_local=0;
			return;
		}
		/* called from disc, assign the actual value */
		nv_local=0;
	}
#if SHOPT_FIXEDARRAY
	if(np->nvalue && nv_isarray(np) && (ap=nv_arrayptr(np)) && !ap->fixed)
#else
	if(np->nvalue && nv_isarray(np) && nv_arrayptr(np))
#endif /* SHOPT_FIXEDARRAY */
		vpp = np->nvalue;
	else if(nv_isref(np) && !nv_isattr(np,NV_EXPORT|NV_MINIMAL) && np->nvalue)
	{
		struct Namref *nrp = np->nvalue;
		if(nrp->root && Refdict)
			dtremove(Refdict,nrp);
		if(nrp->sub)
			free(nrp->sub);
		free(nrp);
		np->nvalue = NULL;
		vpp = NULL;
	}
	else
		vpp = &np->nvalue;
	if(vpp && *vpp)
	{
		if(*vpp!=Empty && *vpp!=AltEmpty && !nv_isattr(np,NV_NOFREE))
			free(*vpp);
		*vpp = NULL;
	}
done:
	if(!nv_isarray(np) || !nv_arrayptr(np))
	{
		nv_setsize(np,0);
		if(!nv_isattr(np,NV_MINIMAL) || nv_isattr(np,NV_EXPORT))
		{
			if(nv_isattr(np,NV_EXPORT) && !strchr(np->nvname,'['))
				env_change();
			if(!(flags&NV_EXPORT) ||  nv_isattr(np,NV_EXPORT))
			{
				if(nv_isattr(np,NV_OWNHELP))
					free(np->nvmeta);
				np->nvmeta = NULL;
			}
			nv_setattr(np,0);
		}
		else
		{
			nv_setattr(np,NV_MINIMAL);
			nv_delete(np,NULL,0);
		}
	}
}

/*
 * return the node pointer in the highest level scope
 */
Namval_t *sh_scoped(Namval_t *np)
{
	if(!dtvnext(sh.var_tree))
		return np;
	return dtsearch(sh.var_tree,np);
}

#if SHOPT_OPTIMIZE
struct optimize
{
	Namfun_t	hdr;
	char		**ptr;
	struct optimize	*next;
	Namval_t	*np;
};

static struct optimize *opt_free;

static void optimize_clear(Namval_t* np, Namfun_t *fp)
{
	struct optimize *op = (struct optimize*)fp;
	nv_stack(np,fp);
	nv_stack(np,NULL);
	for(;op && op->np==np; op=op->next)
	{
		if(op->ptr)
		{
			*op->ptr = NULL;
			op->ptr = NULL;
		}
	}
}

void nv_optimize_clear(Namval_t *np)
{
	Namfun_t *fp;
	for(fp = np->nvfun; fp; fp = fp->next)
	{
		if(fp->disc == &OPTIMIZE_disc)
		{
			optimize_clear(np,fp);
			return;
		}
	}
}

static void put_optimize(Namval_t* np,const char *val,nvflag_t flags,Namfun_t *fp)
{
	nv_putv(np,val,flags,fp);
	optimize_clear(np,fp);
}

static Namfun_t *clone_optimize(Namval_t* np, Namval_t *mp, nvflag_t flags, Namfun_t *fp)
{
	NOT_USED(np);
	NOT_USED(mp);
	NOT_USED(flags);
	NOT_USED(fp);
	return NULL;
}

const Namdisc_t OPTIMIZE_disc  = { .dsize = sizeof(struct optimize), .putval = put_optimize, .clonef = clone_optimize };

void nv_optimize(Namval_t *np)
{
	Namfun_t *fp;
	struct optimize *op, *xp = NULL;
	if(nv_getoptimize())
	{
		if(np==SH_LINENO)
		{
			nv_setoptimize(NULL);
			return;
		}
		for(fp=np->nvfun; fp; fp = fp->next)
		{
			if(fp->disc && (fp->disc->getnum || fp->disc->getval))
			{
				nv_setoptimize(NULL);
				return;
			}
			if(fp->disc == &OPTIMIZE_disc)
				xp = (struct optimize*)fp;
		}
		if(xp && xp->ptr==nv_getoptimize())
			return;
		if(xp && xp->next)
		{
			struct optimize *xpn;
			for(xpn = xp->next; xpn; xpn = xpn->next)
				if(xpn->ptr == nv_getoptimize() && xpn->np == np)
					return;
		}
		if(op = opt_free)
			opt_free = op->next;
		else
			op=(struct optimize*)sh_calloc(1,sizeof(struct optimize));
		op->ptr = nv_getoptimize();
		op->np = np;
		if(xp)
		{
			op->hdr.disc = NULL;
			op->next = xp->next;
			xp->next = op;
		}
		else
		{
			op->hdr.disc = &OPTIMIZE_disc;
			op->next = (struct optimize*)sh.optlist;
			sh.optlist = op;
			nv_stack(np,&op->hdr);
		}
	}
}

void sh_optclear(void *old)
{
	struct optimize *op,*opnext;
	for(op=(struct optimize*)sh.optlist; op; op = opnext)
	{
		opnext = op->next;
		if(op->ptr && op->hdr.disc)
		{
			nv_stack(op->np,&op->hdr);
			nv_stack(op->np,NULL);
		}
		op->next = opt_free;
		opt_free = op;
	}
	sh.optlist = old;
}

#endif /* SHOPT_OPTIMIZE */

/*
 *   Return a pointer to a character string that denotes the value
 *   of <np>.  If <np> refers to an array,  return a pointer to
 *   the value associated with the current index.
 *
 *   If the value of <np> is an integer, the string returned will
 *   be overwritten by the next call to nv_getval.
 *
 *   If <np> has no value, 0 is returned.
 */
char *nv_getval(Namval_t *np)
{
	void *vp = np->nvalue;	/* value pointer */
	size_t n;
	if(!nv_local && nv_getoptimize())
		nv_optimize(np);
	if((!np->nvfun || !np->nvfun->disc) && !nv_isattr(np,NV_ARRAY|NV_INTEGER|NV_FUNCT|NV_REF))
		goto done;
	if(nv_isref(np))
	{
		char *sub;
		if(!vp)
			return NULL;
		sh.last_table = nv_reftable(np);
		sub=nv_refsub(np);
		np = nv_refnode(np);
		if(sub)
		{
			sfprintf(sh.strbuf,"%s[%s]",nv_name(np),sub);
			return sh_struse(sh.strbuf);
		}
		return nv_name(np);
	}
	if(np->nvfun && np->nvfun->disc)
	{
		if(!nv_local)
		{
			nv_local=1;
			return nv_getv(np, np->nvfun);
		}
		nv_local=0;
		/* A compound variable has no scalar value to fall back on; walk its tree. */
		if(nv_isvtree(np) && !nv_isarray(np) && !nv_isattr(np,NV_BINARY))
			return nv_getvtree(np,NULL);
	}
	if(nv_isattr(np,NV_INTEGER))
	{
		Sflong_t  ll;
		Sfulong_t ul;
		size_t base;
		if(!vp)
			return "0";
		if(nv_isattr(np,NV_DOUBLE)==NV_DOUBLE)
		{
			char *format;
			if(nv_isattr(np,NV_LONG) && sizeof(double)<sizeof(Sfdouble_t))
			{
				Sfdouble_t ld = *(Sfdouble_t*)vp;
				if(nv_isattr(np,NV_EXPNOTE))
					format = "%.*Lg";
				else if(nv_isattr(np,NV_HEXFLOAT))
					format = "%.*La";
				else
					format = "%.*Lf";
				sfprintf(sh.strbuf,format,(int)nv_size(np),ld);
			}
			else
			{
				double d = *(double*)vp;
				if(nv_isattr(np,NV_EXPNOTE))
					format = "%.*g";
				else if(nv_isattr(np,NV_HEXFLOAT))
					format = "%.*a";
				else
					format = "%.*f";
				sfprintf(sh.strbuf,format,(int)nv_size(np),d);
			}
			return sh_struse(sh.strbuf);
		}
		else if(nv_isattr(np,NV_UNSIGN))
		{
			if(nv_isattr(np,NV_LONG))
				ul = *(Sfulong_t*)vp;
			else if(nv_isattr(np,NV_SHORT))
				ul = *(uint16_t*)vp;
			else
				ul = *(uint32_t*)vp;
		}
		else if(nv_isattr(np,NV_LONG))
			ll = *(Sflong_t*)vp;
		else if(nv_isattr(np,NV_SHORT))
			ll = *(int16_t*)vp;
		else
			ll = *(int32_t*)vp;
		base = nv_size(np);
		if(base==10)
			return nv_isattr(np,NV_UNSIGN) ? fmtint((intmax_t)ul, 1) : fmtint(ll, 0);
		/* render a possibly signed non-base-10 integer with its base# prefix */
		if(nv_isattr(np,NV_UNSIGN))
			sfprintf(sh.strbuf, "%#..*I*u", (int)base, sizeof ul, ul);
		else
			sfprintf(sh.strbuf, "%#..*I*d", (int)base, sizeof ll, ll);
		return sh_struse(sh.strbuf);
	}
done:
	/*
	 * if NV_RAW flag is on, return pointer to binary data
	 * otherwise, base64 encode the data and return this string
	 */
	if(vp && nv_isattr(np,NV_BINARY) && !nv_isattr(np,NV_RAW))
	{
		char *cp;
		char *ep;
		size_t size = nv_size(np), insize=(4*size)/3+size/45+8;
		base64encode(vp, size, NULL, cp=getbuf(insize), insize, (void**)&ep);
		*ep = 0;
		return cp;
	}
	if(!nv_isattr(np,NV_LJUST|NV_RJUST) && (n = nv_size(np)) && vp && ((char*)vp)[n])
	{
		char *cp = getbuf(n + 1);
		memcpy(cp,vp,n);
		cp[n]=0;
		return cp;
	}
	return vp;
}

Sfdouble_t nv_getnum(Namval_t *np)
{
	void *vp;	/* value pointer */
	Sfdouble_t r=0;
	char *str;
	if(!nv_local && nv_getoptimize())
		nv_optimize(np);
	if(nv_istable(np))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_number,nv_name(np));
		UNREACHABLE();
	}
	if(np->nvfun && np->nvfun->disc)
	{
		if(!nv_local)
		{
			nv_local=1;
			return nv_getn(np, np->nvfun);
		}
		nv_local=0;
	}
	if(nv_isref(np))
	{
		str = nv_refsub(np);
		np = nv_refnode(np);
		if(str)
			nv_putsub(np,str,0,0);
	}
	if(nv_isattr(np,NV_INTEGER))
	{
		vp = np->nvalue;
		if(!vp || vp==Empty)
			r = 0;
		else if(nv_isattr(np, NV_DOUBLE)==NV_DOUBLE)
		{
			if(nv_isattr(np, NV_LONG))
				r = *(Sfdouble_t*)vp;
			else
				r = *(double*)vp;
		}
		else if(nv_isattr(np, NV_UNSIGN))
		{
			if(nv_isattr(np, NV_LONG))
				r = *(Sfulong_t*)vp;
			else if(nv_isattr(np, NV_SHORT))
				r = *(uint16_t*)vp;
			else
				r = *(uint32_t*)vp;
		}
		else
		{
			if(nv_isattr(np, NV_LONG))
				r = *(Sflong_t*)vp;
			else if(nv_isattr(np, NV_SHORT))
				r = *(int16_t*)vp;
			else
				r = *(int32_t*)vp;
		}
	}
	else if((str=nv_getval(np)) && *str!=0)
		r = sh_arith(str);
	return r;
}

/*
 *   Give <np> the attributes <newatts,> and change its current
 *   value to conform to <newatts>.  The <size> of left and right
 *   justified fields may be given.
 */
void nv_newattr(Namval_t *np, nvflag_t newatts, ssize_t size)
{
	char *sp;
	char *cp = NULL;
	nvflag_t n, oldatts;
	Namval_t *mp = NULL;
	Namarr_t *ap = NULL;
	int trans;
	size_t oldsize;
	Namfun_t *fp= (newatts&NV_NODISC)?np->nvfun:NULL;
	char *prefix = sh.prefix;
	newatts &= ~NV_NODISC;

	/* check for restrictions */
	if(sh_isoption(SH_RESTRICTED) && ((sp=nv_name(np))==nv_name(PATHNOD) || sp==nv_name(SHELLNOD) || sp==nv_name(ENVNOD) || sp==nv_name(FPATHNOD)))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_restricted,nv_name(np));
		UNREACHABLE();
	}
	/* handle attributes that do not change data separately */
	n = np->nvflag;
	trans = !(n&NV_INTEGER) && (n&(NV_LTOU|NV_UTOL)); /* transcode to lower or upper case */
	if(((n^newatts)&NV_EXPORT)) /* EXPORT attribute has been toggled */
	{
		/* record changes to the environment */
		if(n&NV_EXPORT)
		{
			/* EXPORT exists on old attributes therefore not on new */
			nv_offattr(np,NV_EXPORT);
			env_change();
		}
		else
		{
			/* EXPORT is now turned on for new attributes */
			nv_onattr(np,NV_EXPORT);
			env_change();
		}
		if((n^newatts)==NV_EXPORT && !trans)
			/* Only EXPORT attribute has changed and thus all work has been done. */
			return;
	}
	oldsize = nv_size(np);
	if((size==(ssize_t)oldsize|| (n&NV_INTEGER)) && !trans && ((n^newatts)&~NV_NOCHANGE)==0)
	{
		if(size>0)
			np->nvsize = (size_t)size;
		else if(size==NV_FLTSIZEZERO)
			np->nvsize = 0;
		nv_offattr(np, ~NV_NOFREE);
		nv_onattr(np, newatts&~(NV_OPENMASK));
		return;
	}
	if(size==NV_FLTSIZEZERO)
		size = 0;
	/* for an array, change all the elements */
	if((ap=nv_arrayptr(np)) && ap->nelem>0)
		nv_putsub(np,NULL,0,ARRAY_SCAN);
	oldsize = nv_size(np);
	oldatts = np->nvflag;
	if(fp)
		np->nvfun = NULL;
	if(ap) /* add element to prevent array deletion */
	{
		ap->nelem++;
#if SHOPT_FIXEDARRAY
		if(ap->fixed)
		{
			nv_setsize(np,(size_t)size);
			np->nvflag &= NV_ARRAY;
			np->nvflag |= newatts&~(NV_OPENMASK);
			goto skip;
		}
#endif /* SHOPT_FIXEDARRAY */
	}
	do
	{
		nv_setsize(np,oldsize);
		np->nvflag = oldatts;
		if (sp = nv_getval(np))
		{
			size_t len;
			if(nv_isattr(np,NV_ZFILL) && *sp=='0')
			{
				while(*sp=='0') sp++;	/* skip initial zeros */
				if(!*sp) sp--;		/* if number was 0, leave one zero */
			}
			len = strlen(sp);
			cp = (char*)sh_malloc(((ssize_t)len >= size ? len : (size_t)size) + 1);
			strcpy(cp, sp);
			if(sp && (mp=nv_opensub(np)))
			{
				/*
				 * Do not alter nested arrays or compound variables; the
				 * parent array's attributes do not apply to their values.
				 */
				if(trans && (nv_isarray(mp) || nv_isvtree(mp)))
				{
					free(cp);
					cp = NULL;
					continue;
				}
				if(trans)
				{
					char *ov = mp->nvalue;
					int owned = ov && ov!=Empty && ov!=AltEmpty && !nv_isattr(mp,NV_NOFREE);
					nv_disc(np, &ap->hdr,NV_POP);
					nv_clone(np,mp,0);
					nv_disc(np, &ap->hdr,NV_FIRST);
					nv_offattr(mp,NV_ARRAY);
					/* nv_clone() duplicated the value; free the replaced buffer */
					if(owned)
					{
						if(np->nvalue==ov)
							np->nvalue = mp->nvalue;
						if(ov!=mp->nvalue)
							free(ov);
					}
				}
				nv_newattr(mp,newatts&~NV_ARRAY,size);
			}
			if(!mp)
			{
				if(ap)
					ap->flags &= ~ARRAY_SCAN;
				if(!trans)
					nv_unset(np,NV_RDONLY|NV_EXPORT);
				if(ap)
					ap->flags |= ARRAY_SCAN;
			}
			if(size==0 && !(newatts&NV_INTEGER) && (newatts&NV_HOST)!=NV_HOST && (newatts&(NV_LJUST|NV_RJUST|NV_ZFILL)))
			{	/*
				 * Calculate the default terminal width for -L, -R, -Z if no numeric option-argument was given.
				 * Note: we count terminal positions, not characters (double-width adds 2, control char adds 0)
				 */
				size = (ssize_t)sh_strwidth(cp);
			}
		}
		else if(!trans)
			nv_unset(np,NV_EXPORT);
		nv_setsize(np,(size_t)size);
		np->nvflag &= (NV_ARRAY|NV_NOFREE);
		np->nvflag |= newatts&~(NV_OPENMASK);
		if(cp)
		{
			if(!mp)
				nv_putval (np, cp, NV_RDONLY);
			free(cp);
			cp = NULL;
		}
	}
	while(ap && nv_nextsub(np));
#if SHOPT_FIXEDARRAY
skip:
#endif /* SHOPT_FIXEDARRAY */
	if(fp)
		np->nvfun = fp;
	if(ap)
		ap->nelem--;
	sh.prefix = prefix;
	return;
}

static inline char *oldgetenv(const char *string)
{
	char c0,c1;
	const char *cp, *sp;
	char **av = environ;
	if(!string || (c0= *string)==0)
		return NULL;
	if((c1=*++string)==0)
		c1= '=';
	while(cp = *av++)
	{
		if(cp[0]!=c0 || cp[1]!=c1)
			continue;
		sp = string;
		while(*sp && *sp++ == *++cp);
		if(*sp==0 && *++cp=='=')
			return (char*)(cp+1);
	}
	return NULL;
}

/*
 * This version of getenv uses the nval(3) storage to access environment values
 */
char *sh_getenv(const char *name)
{
	Namval_t *np, *savns;
	char *cp, *savpr;
	/* do not read from nval(3) storage before or during initialization */
	if(!sh.var_tree || sh_isstate(SH_INIT))
		return oldgetenv(name);
	/* deactivate a possible namespace or compound assignment */
	savns = sh.namespace, savpr = sh.prefix;
	sh.namespace = NULL, sh.prefix = NULL;
	if((np = nv_search(name,sh.var_tree,0)) && nv_isattr(np,NV_EXPORT))
		cp = nv_getval(np);
	else
		cp = NULL;
	sh.namespace = savns, sh.prefix = savpr;
	return cp;
}

/*
 * Some dynamic linkers will make this file see the libc getenv(),
 * so sh_getenv() is used for the astintercept() callback.  Plain
 * getenv() is provided for static links.
 */
char *getenv(const char *name)
{
	return sh_getenv(name);
}

#undef putenv
/*
 * This version of putenv uses the nval(3) storage to assign environment values
 */
int putenv(const char *name)
{
	Namval_t *np;
	if(name)
	{
		Namval_t *savns = sh.namespace;
		char *savpr = sh.prefix;
		/* deactivate a possible namespace or compound assignment */
		sh.namespace = NULL, sh.prefix = NULL;
		np = nv_open(name,sh.var_tree,NV_EXPORT|NV_IDENT|NV_NOARRAY|NV_ASSIGN);
		if(!strchr(name,'='))
			nv_unset(np,0);
		sh.namespace = savns, sh.prefix = savpr;
	}
	return 0;
}

/*
 * Override libast setenviron().
 */
char* sh_setenviron(const char *name)
{
	Namval_t *np;
	if(name)
	{
		Namval_t *savns = sh.namespace;
		char *savpr = sh.prefix;
		/* deactivate a possible namespace or compound assignment */
		sh.namespace = NULL, sh.prefix = NULL;
		np = nv_open(name,sh.var_tree,NV_EXPORT|NV_IDENT|NV_NOARRAY|NV_ASSIGN);
		sh.namespace = savns, sh.prefix = savpr;
		if(strchr(name,'='))
			return nv_getval(np);
		nv_unset(np,0);
	}
	return "";
}

/*
 * Same linker dance as with getenv() above.
 */
char* setenviron(const char *name)
{
	return sh_setenviron(name);
}

/*
 * normalize <cp> and return pointer to subscript if any
 * if <eq> is specified, return pointer to first = not in a subscript
 */
static char *lastdot(char *cp, int eq)
{
	char *ep = NULL;
	int c;
	if(eq)
		cp++;
	while(c= mbchar(cp))
	{
		if(c=='[')
		{
			if(*cp==']')
				cp++;
			else
				cp = nv_endsubscript(NULL,(ep=cp)-1,0);
		}
		else if(c=='.')
		{
			if(*cp=='[')
			{
				cp = nv_endsubscript(NULL,ep=cp,0);
				if((ep=sh_checkid(ep+1,cp)) < cp)
					cp=strcpy(ep,cp);
			}
			ep = NULL;
		}
		else if(eq && c == '=')
			return cp-1;
	}
	return eq?NULL:ep;
}

int nv_rename(Namval_t *np, nvflag_t flags)
{
	Namval_t		*mp = NULL, *nr = NULL;
	char			*cp;
	int			arraynp=0,arraynr,owncp=0;
	int			index= -1;
	Namval_t		*last_table = sh.last_table;
	Dt_t			*last_root = sh.last_root;
	Dt_t			*hp = NULL;
	void			*nvmeta = NULL;
	char			*prefix = sh.prefix;
	Namarr_t		*ap;
	if(nv_isattr(np,NV_PARAM) && sh.st.prevst)
	{
		if(!(hp=(Dt_t*)sh.st.prevst->save_tree))
			hp = dtvnext(sh.var_tree);
	}
	if(!nv_isattr(np,NV_MINIMAL))
		nvmeta = np->nvmeta;
	if(nvmeta || (cp = nv_name(np)) && nv_isarray(np) && cp[strlen(cp)-1] == ']')
		arraynp = 1;
	if(!(flags&NV_MOVE) && !(cp=nv_getval(np)))
		return 0;
	if(!(flags&NV_MOVE) && lastdot(cp,0) && nv_isattr(np,NV_MINIMAL))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_varname,nv_name(np));
		UNREACHABLE();
	}
	if(!(flags&NV_MOVE))
		arraynr = cp[strlen(cp)-1] == ']';
	if(nv_isarray(np) && !(mp=nv_opensub(np)))
		index=nv_aindex(np);
	if(flags&NV_MOVE)
	{
		Namval_t *tp = mp ? mp : np;
		/*
		 * For typed/compound/integer destinations, nv_open() stored the source name raw; so steal it without going
		 * through nv_getval(), which would expand it through any discipline on the destination node. In other
		 * cases, nv_open() assigned it with nv_putval(), so read it back the usual way and leave it owned by np.
		 */
		if(nv_isvtree(tp) || nv_type(tp) || nv_isattr(tp,NV_INTEGER))
		{
			if(!(cp = (char*)tp->nvalue))
			{
				errormsg(SH_DICT,ERROR_exit(1),e_varname,"");
				UNREACHABLE();
			}
			tp->nvalue = NULL;
			owncp = 1;
		}
		else if(!(cp = nv_getval(np)))
		{
			errormsg(SH_DICT,ERROR_exit(1),e_varname,"");
			UNREACHABLE();
		}
		if(lastdot(cp,0) && nv_isattr(np,NV_MINIMAL))
		{
			errormsg(SH_DICT,ERROR_exit(1),e_varname,nv_name(np));
			UNREACHABLE();
		}
		arraynr = cp[strlen(cp)-1] == ']';
	}
	sh.prefix = NULL;
	if(!hp)
		hp = sh.var_tree;
	if(!(nr = nv_open(cp, hp, flags|NV_ARRAY|NV_NOSCOPE|NV_NOADD|NV_NOFAIL)))
	{
#if SHOPT_NAMESPACE
		if(sh.namespace)
			hp = nv_dict(sh.namespace);
		else
#endif /* SHOPT_NAMESPACE */
		hp = sh.var_base;
	}
	else if(sh.last_root)
		hp = sh.last_root;
	if(!nr)
		nr= nv_open(cp, hp, flags|NV_NOREF|((flags&NV_MOVE)?0:NV_NOFAIL));
	sh.prefix = prefix;
	if(!nr)
	{
		if(owncp)
			free(cp);
		if(!nv_isvtree(np))
			nv_unset(np,0);
		return 0;
	}
	if(!mp && index>=0 && nv_isvtree(nr))
	{
		char *oldval = cp;
		sfprintf(sh.strbuf,"%s[%jd]",nv_name(np),(intmax_t)index);
		/* create a virtual node */
		if(mp = nv_open(sh_struse(sh.strbuf),sh.var_tree,NV_VARNAME|NV_ADD|NV_ARRAY))
		{
			/*
			 * The new node replaces the element's scalar value.
			 * Free that value unless the new node inherited it.
			 */
			if(oldval && oldval!=Empty && oldval!=AltEmpty && mp->nvalue!=oldval && !(flags&NV_MOVE))
				free(oldval);
			mp->nvmeta = nvmeta = np;
		}
	}
	if(flags&NV_MOVE)
	{
		if(owncp && (!mp || mp->nvalue!=cp))
			free(cp);
		cp = NULL;
	}
	if(mp)
	{
		nvmeta = np;
		np = mp;
	}
	if(nr==np)
	{
		if(index<0)
			return 0;
		if(cp = nv_getval(np))
			cp = sh_strdup(cp);
	}
	nv_unset(np,NV_EXPORT);
	if(nr==np)
	{
		nv_putsub(np,NULL,index,0);
		nv_putval(np,cp,0);
		free(cp);
		return 1;
	}
	sh.prev_table = sh.last_table;
	sh.prev_root = sh.last_root;
	sh.last_table = last_table;
	sh.last_root = last_root;
	if(flags&NV_MOVE)
	{
		if(arraynp && !nv_isattr(np,NV_MINIMAL) && (mp = np->nvmeta) && (ap = nv_arrayptr(mp)) && !ap->fun
		&& nv_arraycount(mp) > ap->nelem)
			ap->nelem++;
	}
	if((nv_arrayptr(nr) && !arraynr) || nv_isvtree(nr))
	{
		if(ap=nv_arrayptr(np))
		{
			if(!ap->table)
				ap->table = dtopen(&_Nvdisc,Dtoset);
			if(ap->table)
				mp = nv_search(nv_getsub(np),ap->table,NV_ADD);
			nv_arraychild(np,mp,0);
			nvmeta = np;
		}
		else
			mp = np;
		if(nr==SH_MATCHNOD)
		{
			Sfio_t *iop;
			Dt_t *save_root = sh.var_tree;
			int trace = sh_isoption(SH_XTRACE);
			sfprintf(sh.strbuf,"typeset -a %s=",nv_name(mp));
			nv_outnode(nr,sh.strbuf,-1,0);
			sfwrite(sh.strbuf,")\n",2);
			cp = sh_struse(sh.strbuf);
			iop = sfopen(NULL,cp,"s");
			if(trace)
				sh_offoption(SH_XTRACE);
			sh.var_tree = last_root;
			sh_eval(iop,SH_READEVAL);
			sh.var_tree = save_root;
			if(trace)
				sh_onoption(SH_XTRACE);
			if(flags&NV_MOVE)
				sh_setmatch(NULL,0,0,NULL,0);
		}
		else
			nv_clone(nr,mp,(flags&NV_MOVE)|NV_COMVAR);
		mp->nvmeta = nvmeta;
		if(flags&NV_MOVE)
		{
			if(arraynr && !nv_isattr(nr,NV_MINIMAL) && (mp = nr->nvmeta) && (ap = nv_arrayptr(mp)))
			{
				nv_putsub(mp,nr->nvname,0,0);
				nv_unset(mp,0);
			}
			nv_delete(nr,NULL,NV_NOFREE);
		}
	}
	else
	{
		nv_putval(np,nv_getval(nr),0);
		if(flags&NV_MOVE)
		{
			if(!nv_isattr(nr,NV_MINIMAL|NV_NOCOUNT) && (mp = nr->nvmeta) && (ap = nv_arrayptr(mp)))
				ap->nelem--;
			nv_unset(nr,0);
		}
	}
	return 1;
}

/*
 * Create a reference node from <np> to $np in dictionary <hp>
 */
void nv_setref(Namval_t *np, Dt_t *hp, nvflag_t flags)
{
	Namval_t	*nq = NULL, *nr = NULL;
	char		*ep, *cp;
	Dt_t		*root = sh.last_root, *hpnext = NULL;
	Namarr_t	*ap = NULL;
	Dt_t		*openmatch;
	struct Namref	*nrp;
	if(nv_isref(np))
		return;
	if(nv_isarray(np))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_badref,nv_name(np));
		UNREACHABLE();
	}
	if(!(cp=nv_getval(np)))
	{
		nv_unset(np,0);
		nv_onattr(np,NV_REF);
		return;
	}
	if((ep = lastdot(cp,0)) && nv_isattr(np,NV_MINIMAL))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_badref,nv_name(np));
		UNREACHABLE();
	}
	if(hp)
		hpnext = dtvnext(hp);
	/*
	 * While probing the target, resolve variables in any subscript
	 * (e.g. the 'i' in 'ar[i++]') in the nameref's scope root, not
	 * the current scope; see arith.c LOOKUP.
	 */
	sh.namref_root = hp;
	if((nr=nv_open(cp, hp?hp:sh.var_tree, flags|NV_NOSCOPE|NV_NOADD|NV_NOFAIL)))
		nq = nr;
	else if(hpnext && dtvnext(hpnext)==sh.var_base && (nr=nv_open(cp,hpnext,flags|NV_NOSCOPE|NV_NOADD|NV_NOFAIL)))
		nq = nr;
	else if((openmatch=sh.openmatch) && hpnext==sh.var_base && (nr=nv_open(cp,hpnext,flags|NV_NOSCOPE|NV_NOADD|NV_NOFAIL)))
		nq = nr;
	if(nq)
		hp = sh.last_root;
	else
	{
		char *xp;
		/*
		 * The full target name was not found in the caller's scope (e.g. a compound subvariable that does not
		 * exist yet, when the caller has static variables). If the parent exists there as a compound variable,
		 * open the full name there without NV_NOADD so the subvariable can be created on assignment.
		 */
		if(hp && (xp = strchr(cp,'.')))
		{
			*xp = 0;
			nr = nv_open(cp,hp,flags|NV_NOSCOPE|NV_NOADD|NV_NOFAIL);
			*xp = '.';
			if(nr && nv_isvtree(nr) && (nr = nv_open(cp,hp,flags|NV_NOSCOPE|NV_NOFAIL)))
				nq = nr;
			else
				nr = 0;
		}
		hp = hp?(openmatch?openmatch:sh.var_base):sh.var_tree;
	}
	if(nr==np)
	{
		if(sh.namespace && nv_dict(sh.namespace)==hp)
		{
			errormsg(SH_DICT,ERROR_exit(1),e_selfref,nv_name(np));
			UNREACHABLE();
		}
		/* bind to earlier scope, or add to global scope */
		if(!(hp=dtvnext(hp)) || (nq=nv_search((char*)np,hp,NV_ADD|NV_REF))==np)
		{
			errormsg(SH_DICT,ERROR_exit(1),e_selfref,nv_name(np));
			UNREACHABLE();
		}
		if(nv_isarray(nq))
			nv_putsub(nq,NULL,0,ARRAY_UNDEF);
	}
#if SHOPT_FIXEDARRAY
	if(nq && ep && nv_isarray(nq) && !((ap=nv_arrayptr(nq)) && ap->fixed) && !nv_getsub(nq))
#else
	if(nq && ep && nv_isarray(nq) && !nv_getsub(nq))
#endif /* SHOPT_FIXEDARRAY */
	{
		if(!nv_arrayptr(nq))
		{
			nv_putsub(nq,"1",0,ARRAY_FILL);
			nv_unset(nq,NV_RDONLY);
		}
		nv_endsubscript(nq,ep-1,NV_ARRAY);
	}
	if(!nr)
	{
		sh.last_root = NULL;
		nr= nq = nv_open(cp, hp, flags);
		if(sh.last_root)
			hp = sh.last_root;
	}
	sh.namref_root = NULL;
	if(sh.last_root == sh.var_tree && root!=sh.var_tree)
	{
		nv_unset(np,NV_RDONLY);
		nv_onattr(np,NV_REF);
		errormsg(SH_DICT,ERROR_exit(1),e_globalref,nv_name(np));
		UNREACHABLE();
	}
	sh.instance = 1;
	if(nq && !ep && (ap=nv_arrayptr(nq)) && !(ap->flags&(ARRAY_UNDEF|ARRAY_SCAN)))
		ep =  nv_getsub(nq);
#if SHOPT_FIXEDARRAY
	if(ep && !(ap && ap->fixed))
#else
	if(ep)
#endif /* SHOPT_FIXEDARRAY */
	{
		/* cause subscript evaluation and return result */
		if(nv_isarray(nq))
			ep = nv_getsub(nq);
		else
		{
			size_t n;
			ep[n=strlen(ep)-1] = 0;
			nv_putsub(nr, ep, 0, ARRAY_FILL);
			ep[n] = ']';
			if(nq = nv_opensub(nr))
				ep = NULL;
			else
				ep = nv_getsub(nq=nr);
		}
	}
	sh.instance = 0;
	sh.last_root = root;
	nv_unset(np,0);
	nv_delete(np,NULL,NV_REF);
	nrp = np->nvalue = sh_newof(0,struct Namref,1,sizeof(Dtlink_t));
	nrp->np = nq;
	nrp->root = hp;
	if(ep)
	{
#if SHOPT_FIXEDARRAY
		if(ap && ap->fixed)
			nrp->curi = ARRAY_FIXED|nv_arrfixed(nq,NULL,1,&nrp->dim);
		else
#endif /* SHOPT_FIXEDARRAY */
			nrp->sub = sh_strdup(ep);
	}
	nrp->table = sh.last_table;
	nv_onattr(np,NV_REF|NV_NOFREE);
	if(!Refdict)
	{
		NullNode.nvname = ".deleted";
		NullNode.nvflag = NV_RDONLY;
		Refdict = dtopen(&_Refdisc,Dtobag);
	}
	dtinsert(Refdict,nrp);
}

/*
 * get the scope corresponding to <index>
 * whence uses the same values as lseek()
 */
Shscope_t *sh_getscope(int index, int whence)
{
	struct sh_scoped *sp, *topmost;
	if(whence==SEEK_CUR)
		sp = &sh.st;
	else
	{
		if ((struct sh_scoped*)sh.topscope != sh.st.self)
			topmost = (struct sh_scoped*)sh.topscope;
		else
			topmost = &(sh.st);
		sp = topmost;
		if(whence==SEEK_SET)
		{
			int n =0;
			while(sp = sp->prevst)
				n++;
			index = n - index;
			sp = topmost;
		}
	}
	if(index < 0)
		return NULL;
	while(index-- && (sp = sp->prevst));
	return (Shscope_t*)sp;
}

/*
 * make <scoped> the top scope and return previous scope
 */
Shscope_t *sh_setscope(Shscope_t *scope)
{
	Shscope_t *old = (Shscope_t*)sh.st.self;
	struct slnod *staklist = sh.st.staklist;
	*sh.st.self = sh.st;
	sh.st = *((struct sh_scoped*)scope);
	sh.st.staklist = staklist;	/* parse state, not scope state */
	sh.var_tree = scope->var_tree;
	SH_PATHNAMENOD->nvalue = sh.st.filename;
	SH_FUNNAMENOD->nvalue = sh.st.funname;
	error_info.id = scope->cmdname;
	return old;
}

void sh_unscope(void)
{
	Dt_t *root = sh.var_tree;
	Dt_t *dp = dtview(root,NULL);
	if(dp)
	{
		char nv_restore = sh.nv_restore;
		sh.nv_restore = 1;	/* do not create new saved variables while closing this scope */
		table_unset(root,NV_RDONLY|NV_NOSCOPE,dp);
		sh_subscopeclose(root,dp);
		sh.nv_restore = nv_restore;
		if(sh.st.real_fun && dp==sh.st.real_fun->sdict)
		{
			dp = dtview(dp,NULL);
			sh.st.real_fun->sdict->view = dp;
		}
		sh.var_tree=dp;
		dtclose(root);
		sh.last_root = NULL;
		sh.last_table = NULL;
	}
}

/*
 * The inverse of creating a reference node
 */
void nv_unref(Namval_t *np)
{
	struct Namref *nrp = np->nvalue;
	Namval_t *nq;
	if(!nv_isref(np))
		return;
	nv_offattr(np,NV_NOFREE|NV_REF);
	if(!nrp)
		return;
	nq = nv_refnode(np);
	if(nrp->sub)
		free(nrp->sub);
	if(Refdict)
		dtremove(Refdict,nrp);
	free(nrp);
	/*
	 * When removing the nameref attribute, the value of the resulting normal variable becomes
	 * a copy of the target variable name, unless we're reinitialising a fork of the shell.
	 */
	np->nvalue = sh_isstate(SH_INIT) ? NULL : sh_strdup(nv_name(nq));
	nv_optimize_clear(nq);
}

/*
 * Backslash-escape any '[', ']' and '\\' characters in <sub>. The result
 * returned is not freeable. If escaping was applied, nv_subesc returns a
 * copy stored in a short-lived buffer, otherwise it returns the original.
 *
 * This is intended for associative array subscripts, which are arbitrary
 * strings, so '[' and ']' are not special within them and escaping is the
 * only way to unambiguously tell these apart from the subscript delimiters
 * and from multidimensional subscripts or components of compound variables.
 */
char *nv_subesc(const char *sub)
{
	size_t n = 1;
	const char *cp;
	char *sp, *xp;
	int esc = 0;
	/* count length and determine the need to escape at all */
	for(cp = sub; *cp; cp++) switch(*cp)
	{
		case '[':
		case ']':
		case '\\':
			esc = 1;
			n++;
			/* FALLTHROUGH */
		default:
			n++;
	}
	if(!esc)
		return (char*)sub;
	/* store an escaped copy in a temp buffer */
	xp = sp = fmtbuf(n);
	for(cp = sub; *cp; cp++) switch(*cp)
	{
		case '[':
		case ']':
		case '\\':
			*xp++ = '\\';
			/* FALLTHROUGH */
		default:
			*xp++ = *cp;
	}
	*xp = 0;
	return sp;
}

/*
 * Return the full canonical name of the variable <np>.
 */
char *nv_name(Namval_t *np)
{
	Namval_t *table;
	Namfun_t *fp;
#if SHOPT_FIXEDARRAY
	Namarr_t *ap = NULL;
#endif /* SHOPT_FIXEDARRAY */
	char *cp;
	if(is_abuiltin(np) || is_afunction(np))
	{
#if SHOPT_NAMESPACE
		if(sh.namespace && is_afunction(np))
		{
			char *name = nv_name(sh.namespace);
			size_t n = strlen(name);
			if(strncmp(np->nvname,name,n)==0 && np->nvname[n]=='.')
				return np->nvname+n+1;
		}
#endif /* SHOPT_NAMESPACE */
		return np->nvname;
	}
	if(!np->nvname)
		goto skip;
#if SHOPT_FIXEDARRAY
	ap = nv_arrayptr(np);
#endif /* SHOPT_FIXEDARRAY */
	if(!nv_isattr(np,NV_MINIMAL|NV_EXPORT) && np->nvmeta)
	{
		Namval_t *nq = sh.last_table, *mp = np->nvmeta;
		if(np==sh.last_table)
			sh.last_table = NULL;
		if(nv_isarray(mp))
			sfprintf(sh.strbuf,"%s[%s]",nv_name(mp),nv_subesc(np->nvname));
		else
			sfprintf(sh.strbuf,"%s.%s",nv_name(mp),np->nvname);
		sh.last_table = nq;
		return sh_struse(sh.strbuf);
	}
	if(nv_istable(np))
		sh.last_table = nv_parent(np);
	else if(!nv_isref(np))
	{
	skip:
		for(fp= np->nvfun ; fp; fp=fp->next)
		if(fp->disc && fp->disc->namef)
		{
			if(np==sh.last_table)
				sh.last_table = NULL;
			return (*fp->disc->namef)(np,fp);
		}
	}
	if(!(table=sh.last_table) || np->nvname && *np->nvname=='.' || table==sh.namespace || np==table)
	{
#if SHOPT_FIXEDARRAY
		if(!ap || !ap->fixed || (ap->flags&ARRAY_UNDEF))
			return np->nvname;
		table = NULL;
#else
		return np->nvname;
#endif /* SHOPT_FIXEDARRAY */
	}
	if(table)
	{
		cp = nv_name(table);
		sfprintf(sh.strbuf,"%s.%s",cp,np->nvname);
	}
	else
		sfprintf(sh.strbuf,"%s",np->nvname);
#if SHOPT_FIXEDARRAY
	if(ap && ap->fixed)
		nv_arrfixed(np,sh.strbuf,1,NULL);
#endif /* SHOPT_FIXEDARRAY */
	return sh_struse(sh.strbuf);
}

Namval_t *nv_lastdict(void)
{
	return sh.last_table;
}

/*
 * libshell compatibility functions
 */
#define BYPASS_MACRO

void *nv_context BYPASS_MACRO (Namval_t *np)
{
	return nv_context(np);
}

int nv_isnull BYPASS_MACRO (Namval_t *np)
{
	return nv_isnull(np);
}

size_t nv_setsize BYPASS_MACRO (Namval_t *np, size_t size)
{
	size_t oldsize = nv_size(np);
	if(size!=(size_t)-1)
		np->nvsize = size;
	return oldsize;
}
