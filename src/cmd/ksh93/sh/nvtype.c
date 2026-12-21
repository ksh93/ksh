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
/*
 * David Korn
 * AT&T Labs
 *
 */
#include	"FEATURE/options"
#include	"defs.h"
#include	"io.h"
#include	"variables.h"
#include	"builtins.h"

static const char sh_opttype[] =
"[-1c?\n@(#)$Id: type (ksh 93u+m) 2026-08-13 $\n]"
"[--catalog?" SH_DICT "]"
"[+NAME?\f?\f - set the type of variables to \b\f?\f\b]"
"[+DESCRIPTION?\b\f?\f\b sets the type on each of the variables specified "
	"by \aname\a to \b\f?\f\b. If \b=\b\avalue\a is specified, "
	"the variable \aname\a is set to \avalue\a before the variable "
	"is converted to \b\f?\f\b.]"
"[+?If no \aname\as are specified then the names and values of all "
	"variables of this type are written to standard output.]"
"[+?\b\f?\f\b is built in to the shell as a declaration command so that "
	"field splitting and pathname expansion are not performed on "
	"the arguments. Tilde expansion occurs on \avalue\a.]"
"[r?Enables readonly. Once enabled, the value cannot be changed or unset.]"
"[a]:?[type?Indexed array. Each \aname\a is converted to an indexed "
	"array of type \b\f?\f\b. If a variable already exists, the current "
	"value will become index \b0\b. If \b[\b\atype\a\b]]\b is "
	"specified, each subscript is interpreted as a value of enumeration "
	"type \atype\a.]"
"[A?Associative array. Each \aname\a is converted to an associative "
	"array of type \b\f?\f\b. If a variable already exists, the current "
	"value will become subscript \b0\b.]"
"[h]:[string?Used within a type definition to provide a help string  "
	"for variable \aname\a. Otherwise, it is ignored.]"
"[S?Used with a type definition to indicate that the variable is shared by "
	"each instance of the type. When used inside a function defined "
	"with the \bfunction\b reserved word, the specified variables "
	"will have function static scope. Otherwise, the variable is "
	"unset prior to processing the assignment list.]"
"[+DETAILS]\ftypes\f"
"\n"
"\n[name[=value]...]\n"
"\n"
"[+EXIT STATUS?]{"
	"[+0?Successful completion.]"
	"[+>0?An error occurred.]"
"}"

"[+SEE ALSO?\fother\f \breadonly\b(1), \btypeset\b(1)]"
;

typedef struct Namtype Namtype_t;
typedef struct Namchld
{
	Namfun_t	fun;
	Namtype_t 	*ptype;
	Namtype_t 	*ttype;
} Namchld_t;

struct Namtype
{
	Namfun_t	fun;
	Namval_t	*np;
	Namval_t	*parent;
	Namval_t	*bp;
	Namval_t	*cp;
#if SHOPT_NAMESPACE
	Namval_t	*nsp;
#endif /* SHOPT_NAMESPACE */
	char		*nodes;
	char		*data;
	Namchld_t	childfun;
	char		**names;
	size_t		dsize;
	ssize_t		strsize;
	ssize_t		numnodes;
	size_t		ndisc;
	size_t		nref;
	size_t		current;
};

static void put_type(Namval_t*, const char*, nvflag_t, Namfun_t*);
static Namval_t* create_type(Namval_t*, const char*, nvflag_t, Namfun_t*);
static Namfun_t* clone_type(Namval_t*, Namval_t*, nvflag_t, Namfun_t*);
static Namval_t* next_type(Namval_t*, Dt_t*, Namfun_t*);

/* Type definition nodes being released by sh_reinit() */
static Namval_t	**typefree_list;
static char	*typefree_dict;
static size_t	typefree_num;
static size_t	typefree_max;

const Namdisc_t TYPE_disc =
{
	.dsize = sizeof(Namtype_t),
	.putval = put_type,
	.createf = create_type,
	.clonef = clone_type,
	.nextf = next_type,
};

size_t nv_datasize(Namval_t *np, size_t *offset)
{
	size_t s=0, a=0;
	if(nv_isattr(np,NV_INTEGER))
	{
		if(nv_isattr(np,NV_DOUBLE)==NV_DOUBLE)
		{
			if(nv_isattr(np, NV_LONG))
			{
				a = nv_alignof(Sfdouble_t);
				s = sizeof(Sfdouble_t);
			}
			else if(nv_isattr(np, NV_SHORT))
			{
				a = nv_alignof(float);
				s = sizeof(float);
			}
			else
			{
				a = nv_alignof(double);
				s = sizeof(double);
			}
		}
		else
		{
			if(nv_isattr(np, NV_LONG))
			{
				a = nv_alignof(Sflong_t);
				s = sizeof(Sflong_t);
			}
			else if(nv_isattr(np, NV_SHORT))
			{
				a = nv_alignof(int16_t);
				s = sizeof(int16_t);
			}
			else
			{
				a = nv_alignof(int32_t);
				s = sizeof(int32_t);
			}
		}
	}
	else if(nv_isattr(np, NV_BINARY) || nv_isattr(np,NV_LJUST|NV_RJUST|NV_ZFILL))
		s = nv_size(np);
	else
	{
		a = nv_alignof(pointer);
		s = nv_size(np);
	}
	if(a>1 && offset)
		*offset = a*((*offset +a-1)/a);
	return s;
}

static char *name_chtype(Namval_t *np, Namfun_t *fp)
{
	Namchld_t	*pp = (Namchld_t*)fp;
	char		*cp, *sub;
	Namval_t	*tp = sh.last_table;
	Namval_t	*nq = pp->ptype->np;
	Namarr_t	*ap;
	if(nv_isattr(np,NV_REF|NV_TAGGED)==(NV_REF|NV_TAGGED))
		sh.last_table = NULL;
	cp = nv_name(nq);
	if((ap = nv_arrayptr(nq)) && !(ap->flags&ARRAY_UNDEF) && (sub= nv_getsub(nq)))
		sfprintf(sh.strbuf,"%s[%s].%s",cp,sub,np->nvname);
	else
		sfprintf(sh.strbuf,"%s.%s",cp,np->nvname);
#if SHOPT_FIXEDARRAY
	if((ap=nv_arrayptr(np)) && ap->fixed)
		nv_arrfixed(np,sh.strbuf,1,NULL);
#endif /* SHOPT_FIXEDARRAY */
	sh.last_table = tp;
	return sh_struse(sh.strbuf);
}

static void put_chtype(Namval_t* np, const char* val, nvflag_t flag, Namfun_t* fp)
{
	if(!val && nv_isattr(np,NV_REF))
		return;
	if(val && !flag && sh.mktype)
	{
		/* preserve the NV_NOFREE attribute to prevent a potential use after free */
		unsigned short save_nofree = nv_isattr(np,NV_NOFREE);
		nv_putv(np,val,flag,fp);
		nv_onattr(np,save_nofree);
	}
	else
		nv_putv(np,val,flag,fp);
	if(!val)
	{
		Namchld_t	*pp = (Namchld_t*)fp;
		size_t		dsize=0,offset = (size_t)((char*)np-(char*)pp->ptype);
		Namval_t	*mp = (Namval_t*)((char*)pp->ttype+offset);
		dsize = nv_datasize(mp,&dsize);
		if((char*)mp->nvalue >= pp->ttype->data && (char*)mp->nvalue < (char*)pp+pp->ttype->fun.dsize)
		{
			np->nvalue = pp->ptype->data + ((char*)mp->nvalue - pp->ptype->data);
			if(np->nvalue != mp->nvalue)
				memcpy(np->nvalue,mp->nvalue,dsize);
		}
		else if(!nv_isarray(mp) && mp->nvalue)
		{
			np->nvalue = mp->nvalue;
			nv_onattr(np,NV_NOFREE);
		}
		np->nvsize = mp->nvsize;
		np->nvflag = mp->nvflag&~NV_RDONLY;
	}
}

static Namfun_t *clone_chtype(Namval_t* np, Namval_t *mp, nvflag_t flags, Namfun_t *fp)
{
	NOT_USED(np);
	NOT_USED(mp);
	if(flags&NV_NODISC)
		return NULL;
	return nv_clone_disc(fp,flags);
}

static const Namdisc_t chtype_disc =
{
	.dsize = sizeof(Namchld_t),
	.putval = put_chtype,
	.clonef = clone_chtype,
	.namef = name_chtype
};

static Namval_t *findref(void *nodes, size_t n)
{
	Namval_t	*tp,*np = nv_namptr(nodes,n);
	char		*name = np->nvname;
	size_t		i=n;
	ptrdiff_t	len= strrchr(name,'.')-name;
	Namtype_t	*pp;
	while(--i>0)
	{
		np = nv_namptr(nodes,i);
		if(np->nvname[len]==0)
		{
			tp = nv_type(np);
			pp = (Namtype_t*)nv_hasdisc(tp,&TYPE_disc);
			return nv_namptr(pp->nodes,n-i-1);
		}
	}
	return NULL;
}

static int fixnode(Namtype_t *dp, Namtype_t *pp, size_t i, struct Namref *nrp,nvflag_t flag)
{
	Namval_t	*nq = nv_namptr(dp->nodes,i);
	Namfun_t	*fp;
	if(fp=nv_hasdisc(nq,&chtype_disc))
		nv_disc(nq, fp, NV_POP);
	if(nv_isattr(nq,NV_REF))
	{
		struct Namref *nrp2;
		nq->nvalue = nrp2 = nrp++;
		nv_setsize(nq,0);
		if(strchr(nq->nvname,'.'))
			nrp2->np = findref(dp->nodes,i);
		else
			nrp2->np = nv_namptr(pp->childfun.ttype->nodes,i);
		nrp2->root = sh.last_root;
		nrp2->table = pp->np;
		nq->nvflag = NV_REF|NV_NOFREE|NV_MINIMAL;
		return 1;
	}
	if(nq->nvalue || nq->nvfun)
	{
		const char *data = nq->nvalue;
		if(nq->nvfun)
		{
			Namval_t *np = nv_namptr(pp->nodes,i);
			if(nv_isarray(nq))
				nq->nvalue = NULL;
			nq->nvfun = NULL;
			if(nv_isarray(nq) && ((flag&NV_IARRAY) || nv_type(np)))
				clone_all_disc(np,nq,flag&~NV_TYPE);
			else
				clone_all_disc(np,nq,flag);
			if(fp)
				nv_disc(np, fp, NV_LAST);
		}
		if(data >=  pp->data && data < (char*)pp +pp->fun.dsize)
			nq->nvalue = dp->data + (data-pp->data);
		else if(!nq->nvfun && pp->childfun.ttype!=pp->childfun.ptype)
		{
			Namval_t *nr = nv_namptr(pp->childfun.ttype->nodes,i);
			if(nr->nvalue != nq->nvalue)
			{
				size_t sz;
				if(sz=nv_size(nq))
				{
					void *vp = nq->nvalue;
					nq->nvalue = sh_malloc(sz);
					memcpy(nq->nvalue,vp,sz);
				}
				else
					nq->nvalue = sh_strdup(nq->nvalue);
				nv_offattr(nq,NV_NOFREE);
			}
		}
		else if(nq->nvalue==AltEmpty)
			nq->nvalue = Empty;
		else if(nq->nvalue==Empty)
			nv_offattr(nq,NV_NOFREE);
	}
	if(fp)
		nv_disc(nq, &dp->childfun.fun, NV_LAST);
	return 0;
}

static Namfun_t *clone_type(Namval_t* np, Namval_t *mp, nvflag_t flags, Namfun_t *fp)
{
	Namtype_t		*dp, *pp=(Namtype_t*)fp;
	ssize_t			i;
	Namval_t		*nq, *nr;
	size_t			size = fp->dsize;
	ptrdiff_t		offset=stktell(sh.stk);
	char			*cp;
	Dt_t			*root = sh.last_root;
	Namval_t		*last_table = sh.last_table;
	struct Namref		*nrp = NULL;
	Namarr_t		*ap;
	if(flags&NV_MOVE)
	{
		pp->np = mp;
		pp->childfun.ptype = pp;
		return fp;
	}
	if(flags&NV_TYPE)
		return nv_clone_disc(fp,flags);
	if(size==0 && (!fp->disc || (size=fp->disc->dsize)==0))
		size = sizeof(Namfun_t);
	dp = (Namtype_t*)sh_malloc(size+pp->nref*sizeof(struct Namref));
	if(pp->nref)
	{
		nrp = (struct Namref*)((char*)dp + size);
		memset(nrp,0,pp->nref*sizeof(struct Namref));
	}
	memcpy(dp,pp,size);
	dp->parent = mp;
	dp->fun.namflags = (flags&NV_RDONLY ? NAMFUN_NOFREE : 0);
	dp->np = mp;
	dp->childfun.ptype = dp;
	dp->nodes = (char*)(dp+1);
	dp->data = (char*)dp + (pp->data - (char*)pp);
	for(i=dp->numnodes; --i >= 0; )
	{
		nq = nv_namptr(dp->nodes,(size_t)i);
		if(fixnode(dp,pp,(size_t)i,nrp,NV_TYPE|(flags&NV_IARRAY)))
		{
			nrp++;
			nq = ((struct Namref*)nq->nvalue)->np;
		}
		if(flags==(NV_NOFREE|NV_ARRAY))
			continue;
		if(nq->nvalue || !nv_isvtree(nq) || nv_isattr(nq,NV_RDONLY))
		{
			char	save_namflags;
			/* see if default value has been overwritten */
			if(!mp->nvname)
				continue;
			sh.last_table = last_table;
			if(pp->strsize<0)
				cp = nv_name(np);
			else
				cp = nv_name(mp);
			sfputr(sh.stk,cp,'.');
			sfputr(sh.stk,nq->nvname,0);
			root = nv_dict(mp);
			save_namflags = fp->namflags;
			fp->namflags |= NAMFUN_NOFREE;
			nr = nv_create(stkptr(sh.stk,offset),root,NV_VARNAME|NV_NOADD,fp);
			fp->namflags = save_namflags;
			stkseek(sh.stk,offset);
			if(nr)
			{
				if(nv_isattr(nq,NV_RDONLY) && (nq->nvalue || nv_isattr(nq,NV_INTEGER)))
				{
					errormsg(SH_DICT,ERROR_exit(1),e_readonly, nq->nvname);
					UNREACHABLE();
				}
				if(nv_isref(nq))
					nq = nv_refnode(nq);
				if((size = nv_datasize(nr,NULL)) && size==nv_datasize(nq,NULL))
					memcpy(nq->nvalue,nr->nvalue,size);
				else if(ap=nv_arrayptr(nr))
				{
					nv_putsub(nr,NULL,0,ARRAY_SCAN|ARRAY_NOSCOPE);
					do
					{
						if(array_assoc(ap))
							cp = (char*)((*ap->fun)(nr,NULL,NV_ANAME));
						else
							cp = nv_getsub(nr);
						nv_putsub(nq,cp,0,ARRAY_ADD|ARRAY_NOSCOPE);
						if(array_assoc(ap))
						{
							Namval_t *mr = (Namval_t*)((*ap->fun)(nr,NULL,NV_ACURRENT));
							Namval_t *mq = (Namval_t*)((*ap->fun)(nq,NULL,NV_ACURRENT));
							nv_clone(mr,mq,NV_MOVE);
							ap->nelem--;
							nv_delete(mr,ap->table,0);
						}
						else
						{
							cp = nv_getval(nr);
							nv_putval(nq,cp,0);
						}
					}
					while(nv_nextsub(nr));
				}
				else
					nv_putval(nq,nv_getval(nr),NV_RDONLY);
				if(sh.mktype)
					nv_addnode(nr,1);
				if(pp->strsize<0)
					continue;
				nv_unset(nr,0);
				if(!nv_isattr(nr,NV_MINIMAL))
					nv_delete(nr,sh.last_root,0);
			}
			else if(nv_isattr(nq,NV_RDONLY) && !nq->nvalue && !nv_isattr(nq,NV_INTEGER))
			{
				errormsg(SH_DICT,ERROR_exit(1),e_required,nq->nvname,nv_name(mp));
				UNREACHABLE();
			}
		}
	}
	if(nv_isattr(mp,NV_BINARY))
		mp->nvalue = dp->data;
	if(pp->strsize<0)
		dp->strsize = -pp->strsize;
	return &dp->fun;
}


/*
 * return Namval_t* corresponding to child <name> in <np>
 */
static Namval_t *create_type(Namval_t *np,const char *name,nvflag_t flag,Namfun_t *fp)
{
	Namtype_t		*dp = (Namtype_t*)fp;
	const char		*cp=name;
	int			c;
	size_t			n, i=0;
	Namval_t		*nq = NULL;
	NOT_USED(flag);
	if(!name)
		return dp->parent;
	while((c=*cp++) && c != '=' && c != '+' && c!='[');
	n = (size_t)((cp-1) - name);
	if(dp->numnodes && dp->strsize<0)
	{
		char *base =  (char*)np-(NV_MINSZ-sizeof(Dtlink_t));
		size_t m=strlen(np->nvname);
		while((nq=nv_namptr(base,++i)) && strncmp(nq->nvname,np->nvname,m)==0)
		{
			if(nq->nvname[m]=='.' && strncmp(name,&nq->nvname[m+1],n)==0 && nq->nvname[m+n+1]==0)
				goto found;
		}
		nq = NULL;
	}
	else for(i=0; i < (size_t)dp->numnodes; i++)
	{
		nq = nv_namptr(dp->nodes,i);
		if((n==0||strncmp(name,nq->nvname,n)==0) && nq->nvname[n]==0)
		{
			while(nv_isref(nq))
				nq = ((struct Namref*)nq->nvalue)->np;
			goto found;
		}
	}
	nq = NULL;
found:
	if(nq)
	{
		fp->last = (char*)&name[n];
		sh.last_table = dp->parent;
	}
	else
	{
		if(name[n]!='=') for(i=0; i < dp->ndisc; i++)
		{
			if((strncmp(name,dp->names[i],n)==0) && dp->names[i][n]==0)
				return nq;
		}
		errormsg(SH_DICT,ERROR_exit(1),e_notelem,n,name,nv_name(np));
		UNREACHABLE();
	}
	return nq;
}

/*
 * Return true if <val> is stored inside the type instance block <tp>.
 */
static int type_blockval(Namtype_t *tp, const void *val)
{
	return (const char*)val >= (char*)tp && (const char*)val < (char*)tp + tp->fun.dsize;
}

/*
 * Return true if <val> is the value of a member node of the template that
 * <tp> was cloned from. Such values are shared and must not be freed.
 */
static int type_intemplate(Namtype_t *tp, const void *val)
{
	Namtype_t	*tmpl = tp->childfun.ttype;
	size_t		i;
	if(!tmpl || tmpl==tp)
		return 0;
	for(i=0; i < (size_t)tmpl->numnodes; i++)
		if(nv_namptr(tmpl->nodes,i)->nvalue==val)
			return 1;
	return 0;
}

static void put_type(Namval_t* np, const char* val, nvflag_t flag, Namfun_t* fp)
{
	Namval_t	*nq;
	if(val && (nq=nv_open(val,sh.var_tree,NV_VARNAME|NV_ARRAY|NV_NOADD|NV_NOFAIL)))
	{
		Namfun_t  *pp;
		if((pp=nv_hasdisc(nq,fp->disc)) && pp->type==fp->type)
		{
			if(!nq->nvmeta)
				flag |= NV_EXPORT;
			nv_unset(np, flag);
			nv_clone(nq,np,NV_IARRAY);
			return;
		}
	}
	nv_putv(np,val,flag,fp);
	if(!val)
	{
		Namtype_t	*dp = (Namtype_t*)fp;
		Namarr_t	*ap;
		size_t		i;
		if(nv_isarray(np) && (ap=nv_arrayptr(np)) && ap->nelem>0)
			return;
		for(i=0; i < (size_t)dp->numnodes; i++)
		{
			nq = nv_namptr(dp->nodes,i);
			if(ap=nv_arrayptr(nq))
				ap->flags |= ARRAY_UNDEF;
			if(nv_hasdisc(nq,&TYPE_disc))
				nv_savedfree(nq);	/* shallow-cloned type instance */
			else
			{
				/*
				 * A string assigned while a type definition was being
				 * built may be marked NV_NOFREE by put_chtype() to protect
				 * shared values. If it is neither inside the block nor
				 * shared with the template, the member owns it; free it, as
				 * nv_unset() will not free an NV_NOFREE value.
				 */
				if(nq->nvalue && !nv_isref(nq) && !nv_isarray(nq) && !nv_isvtree(nq)
				&& nq->nvalue!=Empty && nq->nvalue!=AltEmpty
				&& !type_blockval(dp,nq->nvalue) && !type_intemplate(dp,nq->nvalue))
				{
					free(nq->nvalue);
					nq->nvalue = NULL;
				}
				nv_unset(nq,flag|NV_TYPE|nv_isattr(nq,NV_RDONLY));
			}
		}
		nv_disc(np,fp,NV_POP);
		if(!(fp->namflags & NAMFUN_NOFREE))
			free(fp);
	}
}

static Namval_t *next_type(Namval_t* np, Dt_t *root,Namfun_t *fp)
{
	Namtype_t	*dp = (Namtype_t*)fp;
	if(!root)
	{
		Namarr_t	*ap = nv_arrayptr(np);
		if(ap && (ap->flags&ARRAY_UNDEF))
			nv_putsub(np,NULL,0,ARRAY_SCAN);
		dp->current = 0;
	}
	else if((ssize_t)++dp->current>=dp->numnodes)
		return NULL;
	return nv_namptr(dp->nodes,dp->current);
}

static Namfun_t *clone_inttype(Namval_t* np, Namval_t *mp, nvflag_t flags, Namfun_t *fp)
{
	Namfun_t	*pp = (Namfun_t*)sh_malloc(fp->dsize);
	NOT_USED(flags);
	memcpy(pp, fp, fp->dsize);
	fp->namflags &= ~NAMFUN_NOFREE;
	if(nv_isattr(mp,NV_NOFREE) && mp->nvalue)
		memcpy(mp->nvalue, np->nvalue, fp->dsize - sizeof(*fp));
	else
		mp->nvalue = (char*)(fp+1);
	if(!nv_isattr(mp,NV_MINIMAL))
		mp->nvmeta = NULL;
	nv_offattr(mp,NV_RDONLY);
	return pp;
}

static int typeinfo(Opt_t* op, Sfio_t *out, const char *str, Optdisc_t *ofp)
{
	char		*cp,**help,buffer[256];
	Namtype_t	*dp;
	Namval_t	*np,*nq,*tp;
	int		j;
	size_t		i, len;
	ptrdiff_t	offset=stktell(sh.stk);
	Sfio_t		*sp;
	NOT_USED(op);
	np = *(Namval_t**)(ofp+1);
	sfputr(sh.stk,NV_CLASS,'.');
	sfputr(sh.stk,np->nvname,0);
	np = nv_open(cp=stkptr(sh.stk,offset), sh.var_tree, NV_NOADD|NV_VARNAME);
	stkseek(sh.stk,offset);
	if(!np)
		return -1;
	if(!(dp=(Namtype_t*)nv_hasdisc(np,&TYPE_disc)))
	{
		Namfun_t *fp;
		for(fp=np->nvfun;fp;fp=fp->next)
		{
			if(fp->disc && fp->disc->clonef==clone_inttype)
				break;
		}
		if(!fp)
			return -1;
		if(strcmp(str,"other")==0)
			return 0;
		tp = fp->type;
		nv_offattr(np,NV_RDONLY);
		fp->type = NULL;
		if(np->nvmeta)
			sfprintf(out,"[+?\b%s\b is a %s.]\n", tp->nvname, (char*)np->nvmeta);
		cp = (char*)out->_next;
		sfprintf(out,"[+?\b%s\b is a %n ", tp->nvname, &j);
		nv_attribute(np,out,NULL, 1);
		if(cp[j+1]=='i')
			cp[j-1]='n';
		fp->type = tp;
		nv_onattr(np,NV_RDONLY);
		sfprintf(out," with default value \b%s\b.]",nv_getval(np));
		return 0;
	}
	if(strcmp(str,"other")==0)
	{
		Nambfun_t	*bp;
		if(bp=(Nambfun_t*)nv_hasdisc(np,nv_discfun(NV_DCADD)))
		{
			for(i=0; i < (size_t)bp->num; i++)
			{
				if(nv_isattr(bp->bltins[i],NV_OPTGET))
					sfprintf(out,"\b%s.%s\b(3), ",np->nvname,bp->bnames[i]);
			}
		}
		return 0;
	}
	help = &dp->names[dp->ndisc];
	sp = sfnew(NULL,buffer,sizeof(buffer),-1,SFIO_STRING|SFIO_WRITE);
	sfprintf(out,"[+?\b%s\b defines the following fields:]{\n",np->nvname);
	for(i=0; i < (size_t)dp->numnodes; i++)
	{
		nq = nv_namptr(dp->nodes,i);
		if(tp=nv_type(nq))
		{
			sfprintf(out,"\t[+%s?%s.\n",nq->nvname,tp->nvname);
			len = strlen(nq->nvname);
			while((cp=nv_namptr(dp->nodes,i+1)->nvname) && strncmp(cp,nq->nvname,len)==0 && cp[len]=='.')
				i++;
		}
		else
		{
			sfseek(sp,0, SEEK_SET);
			nv_attribute(nq,sp,NULL,1);
			cp = NULL;
			if(!nv_isattr(nq,NV_REF))
				cp = sh_fmtq(nv_getval(nq));
			sfputc(sp,0);
			for(len=strlen(buffer); len>0 && buffer[len-1]==' '; len--);
			buffer[len] = 0;
			if(cp)
				sfprintf(out,"\t[+%s?%s, default value is %s.\n",nq->nvname,*buffer?buffer:"string",cp);
			else
				sfprintf(out,"\t[+%s?%s.\n",nq->nvname,*buffer?buffer:"string");
		}
		if(help[i])
			sfprintf(out,"  %s.",help[i]);
		sfputc(out,']');
	}
	sfprintf(out,"}\n");
	if(dp->ndisc>0)
	{
		ptrdiff_t savstak;
		stkseek(sh.stk,offset);
		sfputr(sh.stk,NV_CLASS,'.');
		sfputr(sh.stk,np->nvname,'.');
		savstak = stktell(sh.stk);
		sfprintf(out,"[+?\b%s\b defines the following discipline functions:]{\n",np->nvname);
		for(i=0; i < dp->ndisc; i++)
		{
			sfputr(sh.stk,dp->names[i],0);
			cp = NULL;
			if((nq = nv_search(stkptr(sh.stk,offset),sh.fun_tree,0)) && nq->nvalue)
				cp = ((struct Ufunction*)nq->nvalue)->help;
			if(nq && nv_isattr(nq,NV_STATICF))
				sfprintf(out,"\t[+%s?:static:%s]\n",dp->names[i],cp?cp:Empty);
			else
				sfprintf(out,"\t[+%s?%s]\n",dp->names[i],cp?cp:Empty);
			if(cp)
				sfputc(out,'.');
			stkseek(sh.stk,savstak);
		}
		sfprintf(out,"}\n");
	}
	stkseek(sh.stk,offset);
	sfclose(sp);
	return 0;
}

static int std_disc(Namval_t *mp, Namtype_t *pp, const char **badname)
{
	const char		*sp, *cp = strrchr(mp->nvname,'.');
	const char		**argv;
	size_t			i;
	Namval_t		*np = NULL, *nq;
	if(cp)
		cp++;
	else
		cp = mp->nvname;
	if(strcmp(cp,"create")==0)
	{
		if(pp)
			pp->cp = mp;
		return 0;
	}
	for(argv=nv_discnames; sp=*argv; argv++)
	{
		if(strcmp(cp,sp)==0)
		{
			if(!pp)
				return 1;
			goto found;
		}
	}
	return 0;
found:
	if(strncmp(sp=mp->nvname,NV_CLASS,sizeof(NV_CLASS)-1)==0)
		sp += sizeof(NV_CLASS);
	sp += strlen(pp->fun.type->nvname)+1;
	if(sp == cp)
		np = pp->fun.type;
	else for(i=1; i < (size_t)pp->numnodes; i++)
	{
		nq = nv_namptr(pp->nodes,i);
		if(strncmp(nq->nvname, sp, (size_t)(cp-sp-1))==0)
		{
			np = nq;
			break;
		}
	}
	nv_onattr(mp,NV_NOFREE);
	if(!np)
	{
		if(badname)
			*badname = sp;
		return -1;
	}
	if(!nv_setdisc(np, cp, mp, (Namfun_t*)np))
		abort();
	return 1;
}


void nv_addtype(Namval_t *np, const char *optstr, Optdisc_t *op, size_t optsz)
{
	Namdecl_t	*cp = sh_newof(NULL,Namdecl_t,1,optsz);
	Optdisc_t	*dp = (Optdisc_t*)(cp+1);
	Namval_t	*bp;
	char		*name;
	Dt_t		*save_root = sh.last_root;
	Namval_t	*save_table = sh.last_table;
	if(optstr)
		cp->optstring = optstr;
	else
		cp->optstring = sh_opttype;
	memcpy(dp,op, optsz);
	cp->optinfof = dp;
	cp->tp = np;
	if(name=strrchr(np->nvname,'.'))
		name++;
	else
		name = np->nvname;
#if SHOPT_NAMESPACE
	if(bp=(Namval_t*)sh.namespace)
	{
		Namtype_t *tp = (Namtype_t*)nv_hasdisc(np, &TYPE_disc);
		if(tp)
			tp->nsp = bp;
		if(!sh.strbuf2)
			sh.strbuf2 = sfstropen();
		sfprintf(sh.strbuf2,".%s.%s",nv_name(bp)+1,name);
		name = sh_struse(sh.strbuf2);
	}
#endif /* SHOPT_NAMESPACE */
	if((bp=nv_search(name,sh.fun_tree,NV_NOSCOPE)) && !bp->nvalue)
		nv_delete(bp,sh.fun_tree,0);
	bp = sh_addbuiltin(name, funptr(SYSTYPESET), cp);
	if(bp)
	{
		nv_onattr(bp,NV_OWNCTX);
		nv_onattr(bp,nv_isattr(SYSTYPESET,NV_PUBLIC));
	}
	nv_onattr(np, NV_RDONLY);
	/* Registering the type command searches other trees and leaves
	 * sh.last_root pointing at one of them; restore the caller's. */
	sh.last_root = save_root;
	sh.last_table = save_table;
}

void nv_newtype(Namval_t *mp)
{
	struct	{
	    Optdisc_t	opt;
	    Namval_t	*np;
	} optdisc = {
		.opt = { .infof = typeinfo },
		.np = mp
	};
	nv_addtype(mp,sh_opttype, &optdisc.opt, sizeof(optdisc));
}

/*
 * This function creates a type out of the <numnodes> nodes in the
 * array <nodes>.  The first node is the name for the type
 */
Namval_t *nv_mktype(Namval_t **nodes, int numnodes)
{
	Namval_t	*mp=nodes[0], *bp=NULL, *np, *nq, **mnodes=nodes;
	size_t		nref=0,iref=0,inherit=0,nd=0;
	size_t		size=sizeof(NV_DATA),offset=0,m,dsize=0,j,k;
	ssize_t		i, nnodes;
	ptrdiff_t	n;
	char		*name = NULL, *cp, *sp, **help;
	Namtype_t	*pp, *qp = NULL, *dp, *tp;
	Dt_t		*root = nv_dict(mp);
	struct Namref	*nrp = NULL;
	Namfun_t	*fp;
	m = strlen(mp->nvname)+1;
	if(numnodes < 2)
	{
		cp = nodes[0]->nvname;
		nv_unset(nodes[0],NV_RDONLY);
		free(nodes);
		errormsg(SH_DICT,ERROR_exit(1),e_badtypedef,cp);
		UNREACHABLE();
	}
	n=(ptrdiff_t)strlen(nodes[1]->nvname);
	for(nnodes=1,i=1; i <numnodes; i++)
	{
		np=nodes[i];
		if(is_afunction(np))
		{
			if(!std_disc(np, NULL, NULL))
			{
				size += strlen(np->nvname+m)+1;
				if(strncmp(np->nvname,NV_CLASS,sizeof(NV_CLASS)-1)==0)
					size -= sizeof(NV_CLASS);
				nd++;
			}
			continue;
		}
		if(nv_isattr(np,NV_REF))
			iref++;
		if(np->nvmeta)
			size += strlen(np->nvmeta) + 1;
		if(strcmp(&np->nvname[m],NV_DATA)==0 && !nv_type(np))
			continue;
		if(qp)
		{	/* delete duplicates */
			for(j=0; j < (size_t)qp->numnodes;j++)
			{
				nq = nv_namptr(qp->nodes,j);
				if(strcmp(nq->nvname,&np->nvname[m])==0)
					break;
			}
			if(j < (size_t)qp->numnodes)
				continue;
		}
		nnodes++;
		if(name && strncmp(&name[m],&np->nvname[m],(size_t)n)==0 && np->nvname[m+(size_t)n]=='.')
			offset -= sizeof(char*);
		dsize = nv_datasize(np,&offset);
		if(!nv_isarray(np) && (dp=(Namtype_t*)nv_hasdisc(np, &TYPE_disc)))
		{
			nnodes += dp->numnodes;
			if((n=dp->strsize)<0)
				n = -n;
			iref = nref += dp->nref;
			if(np->nvname[m]=='_' && np->nvname[m+1]==0 && (bp=nv_type(np)))
			{
				qp = dp;
				nd = dp->ndisc;
				nnodes = dp->numnodes;
				offset = 0;
				dsize = nv_size(np);
				size += (size_t)n;
			}
			else
				size += (size_t)n + (size_t)dp->numnodes*(strlen(&np->nvname[m])+1);
			n = (ptrdiff_t)strlen(np->nvname);
			while((i+1) < numnodes && (cp=nodes[i+1]->nvname) && strncmp(cp,np->nvname,(size_t)n)==0 && cp[n]=='.')
				i++;
		}
		else if(nv_isattr(np,NV_REF))
			nref++;
		offset += (dsize?dsize:4);
		n = (ptrdiff_t)(strlen(name=np->nvname)-m+1);
		size += (size_t)n;
	}
	offset = roundof(offset,sizeof(char*));
	nv_setsize(mp,offset);
	k = roundof(sizeof(Namtype_t),sizeof(Sfdouble_t)) - sizeof(Namtype_t);
	pp = sh_newof(NULL, Namtype_t, 1, (size_t)nnodes*NV_MINSZ + offset + size + ((size_t)nnodes+nd)*sizeof(char*) + (size_t)iref*sizeof(struct Namref)+k);
	pp->fun.dsize = sizeof(Namtype_t)+(size_t)nnodes*NV_MINSZ +offset+k;
	pp->fun.type = mp;
	pp->parent = nv_lastdict();
	pp->np = mp;
	pp->bp = bp;
	pp->childfun.fun.disc = &chtype_disc;
	pp->childfun.fun.namflags = NAMFUN_NOFREE;
	pp->childfun.ttype = pp;
	pp->childfun.ptype = pp;
	pp->fun.disc = &TYPE_disc;
	pp->nodes = (char*)(pp+1);
	pp->numnodes = nnodes;
	pp->data = pp->nodes + (size_t)nnodes*NV_MINSZ +k;
	pp->dsize = offset;
	nrp = (struct Namref*)(pp->data+offset);
	pp->names = (char**)(nrp+iref);
	help = &pp->names[nd];
	pp->strsize = (ssize_t)size;
	cp = (char*)&pp->names[nd+(size_t)nnodes];
	if(qp)
		mnodes = sh_newof(NULL, Namval_t*, nd+1, 0);
	nd = 0;
	nq = nv_namptr(pp->nodes,0);
	nq->nvname = cp;
	nv_onattr(nq,NV_MINIMAL);
	cp = strcopy(cp,NV_DATA);
	*cp++ = 0;
	for(name=NULL, offset=0, k=i=1; i < numnodes; i++)
	{
		np=nodes[i];
		if(is_afunction(np))
		{
			int	r;
			sp = np->nvname+m;
			if(strncmp(np->nvname,NV_CLASS,sizeof(NV_CLASS)-1)==0)
				sp += sizeof(NV_CLASS);
			if((r = std_disc(np, pp, (const char**)&sp)) < 0)
			{
				/* release the partial type block and definition state before erroring out */
				free(pp);
				if(mnodes != nodes)
					free(mnodes);
				free(nodes);
				errormsg(SH_DICT,ERROR_exit(1),"%s: cannot set discipline for undeclared type member",sp);
				UNREACHABLE();
			}
			if(!r)
			{
				/* see if discipline already defined */
				for(j=0; j<nd; j++)
				{
					if(strcmp(sp,pp->names[j])==0)
					{
						mnodes[j] = nodes[i];
						break;
					}
				}
				if(j>=nd)
				{
					pp->names[nd] = cp;
					mnodes[nd++] = nodes[i];
					cp = strcopy(cp,sp);
					*cp++ = 0;
				}
				nv_onattr(mnodes[j],NV_NOFREE);
			}
			continue;
		}
		if(inherit)
		{
			for(j=0; j < k ; j++)
			{
				nq = nv_namptr(pp->nodes,j);
				if(strcmp(nq->nvname,&np->nvname[m])==0)
					break;
			}
			if(j < k)
			{
				sp = nv_getval(np);
				if(!nv_isvtree(np) && sp)
					nv_putval(nq,sp,0);
				goto skip;
			}
		}
		if(strcmp(&np->nvname[m],NV_DATA)==0 && !nv_type(np))
		{
			char *val=nv_getval(np);
			nq = nv_namptr(pp->nodes,0);
			nq->nvfun = NULL;
			nv_putval(nq,(val?val:NULL),nv_isattr(np,~(NV_MINIMAL|NV_EXPORT|NV_ARRAY)));
			nq->nvflag = np->nvflag|NV_NOFREE|NV_MINIMAL;
			goto skip;
		}
		if(qp)
		{
			Nambfun_t	*bfp;
			dp = (Namtype_t*)nv_hasdisc(nv_type(np), &TYPE_disc);
			memcpy(pp->nodes,dp->nodes,(size_t)dp->numnodes*NV_MINSZ);
			offset = nv_size(np);
			memcpy(pp->data,dp->data,offset);
			for(k=0;k < (size_t)dp->numnodes; k++)
			{
				Namval_t *nr = nv_namptr(qp->nodes,k);
				nq = nv_namptr(pp->nodes,k);
				if(fixnode(pp,dp,k,nrp,0))
				{
					nrp++;
					nq = ((struct Namref*)nq->nvalue)->np;
				}
				if(!nv_isattr(nr,NV_REF) && !nv_hasdisc(nr,&TYPE_disc))
				{
					if(nr->nvsize)
						memcpy(nq->nvalue, nr->nvalue, size = nv_datasize(nr,NULL));
					else
					{
						nq->nvalue = nr->nvalue;
						nv_onattr(nq,NV_NOFREE);
					}
				}
			}
			if(bfp=(Nambfun_t*)nv_hasdisc(np,nv_discfun(NV_DCADD)))
			{
				for(j=0; j < (size_t)bfp->num; j++)
				{
					pp->names[nd++] = (char*)bfp->bnames[j];
					mnodes[j] = bfp->bltins[j];
				}
			}
			qp = NULL;
			inherit=1;
			goto skip;
		}
		nq = nv_namptr(pp->nodes,k);
		if(np->nvmeta)
		{
			/* need to save the string pointer */
			char cc;
			nv_offattr(np,NV_EXPORT);
			help[k] = cp;
			cp = strcopy(cp,np->nvmeta);
			cc = *help[k];
			if(islower((unsigned char)cc))
				*help[k] = (char)toupper((unsigned char)cc);
			*cp++ = 0;
			if(nv_isattr(np,NV_OWNHELP))
			{
				free(np->nvmeta);
				nv_offattr(np,NV_OWNHELP);
			}
			np->nvmeta = NULL;
		}
		nq->nvname = cp;
		if(name && strncmp(name,&np->nvname[m],(size_t)n)==0 && np->nvname[m+(size_t)n]=='.')
			offset -= sizeof(char*);
		dsize = nv_datasize(np,&offset);
		cp = strcopy(name=cp, &np->nvname[m]);
		n = cp-name;
		*cp++ = 0;
		nq->nvsize = np->nvsize;
		nq->nvflag = (np->nvflag&~NV_EXPORT)|NV_NOFREE|NV_MINIMAL;
		if(dp = (Namtype_t*)nv_hasdisc(np, &TYPE_disc))
		{
			size_t r,kfirst=k;
			char *cname = &np->nvname[m];
			/*
			 * If field is a type, mark the type by setting
			 * strsize<0.  This changes create_type()
			 */
			clone_all_disc(np,nq,NV_RDONLY);
			if(nv_isarray(np))
			{
				nv_disc(nq, &pp->childfun.fun, NV_LAST);
				k++;
				goto skip;
			}
			if(fp=nv_hasdisc(nq,&chtype_disc))
				nv_disc(nq, &pp->childfun.fun, NV_LAST);
			if(tp = (Namtype_t*)nv_hasdisc(nq, &TYPE_disc))
				tp->strsize = -tp->strsize;
			for(r=0; r < (size_t)dp->numnodes; r++)
			{
				Namval_t *nr = nv_namptr(dp->nodes,r);
				nq = nv_namptr(pp->nodes,++k);
				nq->nvname = cp;
				dsize = nv_datasize(nr,&offset);
				nq->nvflag = nr->nvflag;
				if(nr->nvalue)
				{
					Namchld_t *xp = (Namchld_t*)nv_hasdisc(nr,&chtype_disc);
					if(xp && (char*)nr->nvalue >= xp->ptype->data && (char*)nr->nvalue < xp->ptype->data + xp->ptype->fun.dsize)
					{
						nq->nvalue = pp->data + offset;
						memcpy(nq->nvalue, nr->nvalue, dsize);
						nv_onattr(nq,NV_NOFREE);
					}
					else
						nq->nvalue = sh_strdup(nr->nvalue);
					nv_disc(nq, &pp->childfun.fun, NV_LAST);
				}
				nq->nvsize = nr->nvsize;
				offset += dsize;
				if(*cname!='_' || cname[1])
				{
					cp = strcopy(cp,cname);
					*cp++ = '.';
				}
				cp = strcopy(cp,nr->nvname);
				*cp++ = 0;
			}
			while((i+1) < numnodes && (cname=&nodes[i+1]->nvname[m]) && strncmp(cname,&np->nvname[m],(size_t)n)==0 && cname[n]=='.')
			{
				j=kfirst;
				nv_unset(np,0);
				nv_delete(np,root,0);
				np = nodes[++i];
				while(j < k)
				{
					nq = nv_namptr(pp->nodes,++j);
					if(strcmp(nq->nvname,cname)==0)
					{
						if((char*)nq->nvalue >= pp->data && (char*)nq->nvalue < (char*)pp->names)
							memcpy(nq->nvalue, np->nvalue, nv_datasize(np,NULL));
						break;
					}
				}
			}
		}
		else
		{
			Namarr_t *ap;
			uint32_t nvflags = nv_isattr(np,NV_NOFREE);
			if(nvflags==0 && (ap=nv_arrayptr(np)) && !ap->fun)
				nvflags = 1;
			nq->nvfun = np->nvfun;
			np->nvfun = NULL;
			nv_disc(nq, &pp->childfun.fun, NV_LAST);
			if(nq->nvfun)
			{
				for(fp=nq->nvfun; fp; fp = fp->next)
					fp->namflags |= NAMFUN_NOFREE;
			}
			nq->nvalue = np->nvalue;
			if(dsize  && (np->nvalue || !nv_isarray(np)))
			{
				nq->nvalue = pp->data + offset;
				sp = np->nvalue;
				if(sp)
					memcpy(nq->nvalue, sp, dsize);
				else if(nv_isattr(np,NV_LJUST|NV_RJUST))
					memset(nq->nvalue, ' ', dsize);
				if(!nvflags)
					free(np->nvalue);
			}
			if(!nq->nvalue && nq->nvfun == &pp->childfun.fun)
			{
				if(nv_isattr(np,NV_ARRAY|NV_NOFREE)==(NV_ARRAY|NV_NOFREE))
					nq->nvalue = AltEmpty;
				else
					nq->nvalue = Empty;
			}
			np->nvalue = NULL;
			offset += (dsize?dsize:4);
		}
		k++;
	skip:
		if(!nv_isnull(np))
			nv_unset(np,0);
		if(np->nvfun)
		{
			Namfun_t	**fpp = &np->nvfun;
			/* release owned type instance blocks including their member disciplines and values */
			while((fp = *fpp))
			{
				if(fp->disc == &TYPE_disc && !(fp->namflags & NAMFUN_NOFREE))
				{
					*fpp = fp->next;
					nv_savedfree_type(fp);
				}
				else
					fpp = &fp->next;
			}
			nv_savedfree(np);	/* disciplines left on a temporary definition node */
		}
		nv_delete(np,root,0);
	}
	pp->ndisc = nd;
	pp->nref = nref;
	if(k>1)
	{
		nv_setsize(mp,offset);
		mp->nvalue = pp->data;
		nv_onattr(mp,NV_NOFREE|NV_BINARY|NV_RAW);
	}
	else if(!mp->nvalue)
		mp->nvalue = Empty;
	nv_onattr(mp,NV_TAGGED);
	nv_disc(mp, &pp->fun, NV_LAST);
	if(nd>0)
	{
		pp->names[nd] = NULL;
		nv_adddisc(mp, (const char**)pp->names, mnodes);
	}
	if(mnodes!=nodes)
		free(mnodes);
	nv_newtype(mp);
	/* Creating the type searches other trees and leaves sh.last_root
	 * pointing at one of them; reset it to the variable tree so that
	 * later expansions such as ${!prefix*} search the right tree. */
	sh.last_root = sh.var_tree;
	sh.last_table = NULL;
	return mp;
}

Namval_t *nv_mkinttype(char *name, size_t size, int sign, const char *help, Namdisc_t *ep)
{
	Namval_t	*mp;
	Namfun_t	*fp;
	Namdisc_t	*dp;
	size_t		offset=(size_t)stktell(sh.stk);
	sfputr(sh.stk,NV_CLASS,'.');
	sfputr(sh.stk,name,0);
	mp = nv_open(stkptr(sh.stk,offset), sh.var_tree, NV_VARNAME);
	stkseek(sh.stk,(ptrdiff_t)offset);
	offset = size + sizeof(Namdisc_t);
	fp = sh_newof(NULL, Namfun_t, 1, offset);
	fp->type = mp;
	fp->namflags |= NAMFUN_NOFREE;
	fp->dsize = sizeof(Namfun_t)+size;
	dp = (Namdisc_t*)(fp+1);
	if(ep)
		*dp = *ep;
	dp->clonef =  clone_inttype;
	fp->disc = dp;
	mp->nvalue = (char*)(fp+1) + sizeof(Namdisc_t);
	nv_setsize(mp,10);
	mp->nvmeta = (void*)help;
	nv_onattr(mp,NV_NOFREE|NV_RDONLY|NV_INTEGER|NV_EXPORT);
	if(size==16)
		nv_onattr(mp,NV_INT16);
	else if(size==64)
		nv_onattr(mp,NV_INT64);
	if(!sign)
		nv_onattr(mp,NV_UNSIGN);
	nv_disc(mp, fp, NV_LAST);
	nv_newtype(mp);
	return mp;
}

void nv_typename(Namval_t *tp, Sfio_t *out)
{
	char *v,*cp;
	Namtype_t	*dp;
	cp = nv_name(tp);
	if(v=strrchr(cp,'.'))
		cp = v+1;
	if((dp = (Namtype_t*)nv_hasdisc(tp,&TYPE_disc)) && dp->bp)
	{
		nv_typename(dp->bp,out);
		sfprintf(out,"%s.%s",sh_struse(out),cp);
	}
	else
		sfputr(out,cp,-1);
}

Namval_t *nv_type(Namval_t *np)
{
	Namfun_t  *fp;
	if(nv_isattr(np,NV_BLTIN|BLT_DCL)==(NV_BLTIN|BLT_DCL))
	{
		Namdecl_t *ntp = (Namdecl_t*)nv_context(np);
		return ntp?ntp->tp:NULL;
	}
	for(fp=np->nvfun; fp; fp=fp->next)
	{
		if(fp->type)
			return fp->type;
		if(fp->disc && fp->disc->typef && (np= (*fp->disc->typef)(np,fp)))
			return np;
	}
	return NULL;
}

/*
 * call any and all create functions
 */
static void type_init(Namval_t *np)
{
	size_t 		i;
	Namtype_t	*dp, *pp=(Namtype_t*)nv_hasdisc(np,&TYPE_disc);
	Namval_t	*nq;
	if(!pp)
		return;
	for(i=0; i < (size_t)pp->numnodes; i++)
	{
		nq = nv_namptr(pp->nodes,i);
		if((dp=(Namtype_t*)nv_hasdisc(nq,&TYPE_disc)) && dp->cp)
			sh_fun(dp->cp,nq, NULL);
	}
	if(pp->cp)
		sh_fun(pp->cp, np, NULL);
}

/*
 * This function turns variable <np> to the type <tp>
 */
int nv_settype(Namval_t* np, Namval_t *tp, nvflag_t flags)
{
	int		isnull = nv_isnull(np);
	nvflag_t	rdonly = nv_isattr(np,NV_RDONLY);
	char		*val = NULL;
	Namarr_t	*ap = NULL;
	int		nelem = 0;
	Namval_t	*tq;
	if(nv_type(np)==tp)
		return 0;
	if(nv_isarray(np) && (tq=nv_type(np)))
	{
		if(tp==tq)
			return 0;
		errormsg(SH_DICT,ERROR_exit(1),e_redef,nv_name(np));
		UNREACHABLE();
	}
	if(sh.subshell && !sh.subshare)
		sh_subfork();
	if((ap=nv_arrayptr(np)) && ap->nelem>0)
	{
		nv_putsub(np,NULL,0,ARRAY_SCAN);
		ap->hdr.type = tp;
		do
		{
			nv_arraysettype(np, tp, nv_getsub(np),flags);
		}
		while(nv_nextsub(np));
	}
	else if(ap || nv_isarray(np))
	{
		flags &= ~NV_APPEND;
		if(!ap)
		{
			nv_putsub(np,"0",0,ARRAY_FILL);
			ap = nv_arrayptr(np);
			nelem = 1;
			nv_arraysettype(np,tp,"0",flags);
		}
	}
	else
	{
		/* non-typeset -T type */
		if(isnull)
			flags &= ~NV_APPEND;
		else if(!nv_isvtree(np))
		{
			val = stkcopy(sh.stk, nv_getval(np));
			if(!(flags&NV_APPEND))
				nv_unset(np, NV_RDONLY);
		}
		else if(np->nvalue && np->nvalue!=Empty && np->nvalue!=AltEmpty && !nv_isattr(np,NV_NOFREE))
		{
			/* nv_clone() overwrites the old instance value; free it first */
			free(np->nvalue);
			np->nvalue = NULL;
		}
		if(!nv_clone(tp,np,flags|NV_NOFREE))
			return 0;
	}
	if(ap)
	{
		char save_namflags;
		nv_disc(np,&ap->hdr,NV_POP);
		np->nvalue = NULL;
		nv_clone(tp,np,flags|NV_NOFREE);
		if(np->nvalue && np->nvalue != Empty && !nv_isattr(np,NV_NOFREE))
			free(np->nvalue);
		np->nvalue = NULL;
		save_namflags = ap->hdr.namflags;
		ap->hdr.namflags &= ~NAMFUN_NOFREE;
		ap->hdr.type = tp;
		nv_disc(np, &ap->hdr, NV_FIRST);
		ap->hdr.namflags = save_namflags;
		nv_onattr(np,NV_ARRAY);
		if(nelem)
		{
			ap->nelem++;
			nv_putsub(np,"0",0,0);
			nv_unset(np,NV_RDONLY|NV_TYPE);
			ap->nelem--;
		}
	}
	type_init(np);
	if(!rdonly)
		nv_offattr(np,NV_RDONLY);
	if(val)
		nv_putval(np,val,NV_RDONLY);
	return 0;
}

static void write_indent(Sfio_t *out,char *str,ssize_t n,size_t indent)
{
	int	c, first=1;
	char	*cp = str;
	while(n-- && (c = *str++))
	{
		if(c=='\n')
		{
			if(!first)
				sfnputc(out,'\t',indent);
			first = 0;
			sfwrite(out,cp,(size_t)(str-cp));
			cp = str;
		}
	}
	if(cp > str)
	{
		sfnputc(out,'\t',indent);
		sfwrite(out,cp,(size_t)(str-cp));
	}
}

int	sh_outtype(Sfio_t *out)
{
	Namval_t	node,*mp,*tp;
	Dt_t		*dp;
	char		*cp,*sp,*xp,nvtype[sizeof(NV_CLASS)];
	Sfio_t		*iop=0;
	ptrdiff_t	n=0;
	size_t		indent = 0;
	if(cp=sh.prefix)
	{
		indent=1;
		while(*cp)
		{
			if(*cp++ =='.')
				indent++;
		}
		n = cp-sh.prefix+1;
	}
	strcpy(nvtype,NV_CLASS);
	if(!(mp = nv_open(nvtype, sh.var_base,NV_NOADD|NV_VARNAME)))
		return 0;
	memcpy(&node,L_ARGNOD,sizeof(node));
	L_ARGNOD->nvfun = NULL;
	L_ARGNOD->nvalue = NULL;
	dp  = 	nv_dict(mp);
	if(indent==0)
	for(tp = (Namval_t*)dtfirst(dp); tp; tp = (Namval_t*)dtnext(dp,tp))
	{
		/* skip over enums */
		if(tp->nvfun && !nv_isvtree(tp))
			continue;
		if(!nv_search(tp->nvname,sh.bltin_tree,0))
			continue;
		sfprintf(out,"typeset -T %s\n",tp->nvname);
	}
	for(tp = (Namval_t*)dtfirst(dp); tp; tp = (Namval_t*)dtnext(dp,tp))
	{
		if(nv_isnull(tp) || !nv_isvtree(tp))
			continue;
		if(indent && (strncmp(tp->nvname,sh.prefix,(size_t)n-1) || tp->nvname[n-1]!='.' || strchr(tp->nvname+n,'.')))
			continue;
		nv_settype(L_ARGNOD,tp,0);
		if(indent)
			sfnputc(out,'\t',indent);
		sfprintf(out,"typeset -T %s=",tp->nvname+n);
		sh.last_table = NULL;
		cp = nv_getval(L_ARGNOD);
		if(indent)
			write_indent(out,cp,(ssize_t)strlen(cp)-1,indent);
		else
			sfprintf(out,"%.*s",strlen(cp)-1,cp);
		nv_unset(L_ARGNOD,NV_RDONLY);
		for(sp=NULL; sp=nv_setdisc(tp,NULL,(Namval_t*)sp,(Namfun_t*)tp);)
		{
			struct Ufunction *rp;
			mp = (Namval_t*)nv_setdisc(tp,sp,tp,(Namfun_t*)tp);
			if(!mp || mp==tp)
				continue;
			if(cp=strrchr(mp->nvname,'.'))
				cp++;
			else
				cp = mp->nvname;
			if(indent)
				sfnputc(out,'\t',indent);
			if(nv_isattr(mp,NV_FPOSIX))
				sfprintf(out,"\t%s()",cp);
			else
				sfprintf(out,"\tfunction %s",cp);
			xp = 0;
			rp = mp->nvalue;
			if(rp && rp->hoffset >= 0)
			{
				if(nv_isattr(mp,NV_FTMP))
					iop = sh.heredocs;
				else if(xp = rp->fname)
					iop = sfopen(iop,xp,"r");
				else if(sh.hist_ptr)
					iop = sh.hist_ptr->histfp;
				if(iop && sfseek(iop,(Sfoff_t)rp->hoffset,SEEK_SET)>=0)
					sfmove(iop,out, (Sfoff_t)nv_size(mp), -1);
				else
					sfputc(iop,'\n');
				if(xp)
					sfclose(iop);
				if(nv_isattr(mp,NV_STATICF|NV_TAGGED))
				{
					if(indent)
						sfnputc(out,'\t',indent);
					sfwrite(out,"\ttypeset -f",11);
					if(nv_isattr(mp,NV_STATICF))
						sfputc(out,'S');
					if(nv_isattr(mp,NV_TAGGED))
						sfputc(out,'t');
					if(rp->help)
						sfprintf(out,"h '%s'",rp->help);
					sfprintf(out," %s\n",cp);
				}
				iop = 0;
			}
		}
		if(indent)
			sfnputc(out,'\t',indent);
		sfwrite(out,")\n",2);
	}
	dtdelete(sh.var_base,L_ARGNOD);
	memcpy(L_ARGNOD,&node,sizeof(node));
	dtinsert(sh.var_base,L_ARGNOD);
	return 0;
}

/*
 * Return true if <val> is stored inside the type instance block of <np>,
 * or inside that block's template. Such values are owned by the type block
 * and must not be freed separately.
 */
int nv_istypeval(Namval_t *np, const void *val)
{
	Namfun_t	*fp;
	Namchld_t	*cp;
	Namtype_t	*tp;
	if((fp=nv_hasdisc(np,&TYPE_disc)))
	{
		tp = (Namtype_t*)fp;
		if((const char*)val >= (char*)tp && (const char*)val < (char*)tp + tp->fun.dsize)
			return 1;
	}
	if((cp=(Namchld_t*)nv_hasdisc(np,&chtype_disc)))
	{
		if((tp=cp->ptype) && (const char*)val >= (char*)tp && (const char*)val < (char*)tp + tp->fun.dsize)
			return 1;
		if((tp=cp->ttype) && (const char*)val >= (char*)tp && (const char*)val < (char*)tp + tp->fun.dsize)
			return 1;
	}
	return 0;
}

/*
 * Return true if <val> is the value of a member node of another type
 * definition block. A derived type definition may share string values with
 * the type definition it was copied from, in which case only the owner may
 * free them.
 */
static int type_sharedval(Namtype_t *tp, const void *val)
{
	Namval_t	*mp;
	Namtype_t	*dp;
	size_t		i, j;
	if(typefree_list)
	{
		for(i=0; i < typefree_num; i++)
		{
			Namfun_t *fp;
			if(!(mp=typefree_list[i]) || !(fp=nv_hasdisc(mp,&TYPE_disc)))
				continue;
			dp = (Namtype_t*)fp;
			if(dp==tp)
				continue;
			for(j=0; j < (size_t)dp->numnodes; j++)
				if(nv_namptr(dp->nodes,j)->nvalue==val)
					return 1;
		}
		return 0;
	}
	for(mp=(Namval_t*)dtfirst(sh.typedict); mp; mp=(Namval_t*)dtnext(sh.typedict,mp))
	{
		Namfun_t *fp;
		if(!(fp=nv_hasdisc(mp,&TYPE_disc)))
			continue;
		dp = (Namtype_t*)fp;
		if(dp==tp)
			continue;
		for(i=0; i < (size_t)dp->numnodes; i++)
			if(nv_namptr(dp->nodes,i)->nvalue==val)
				return 1;
	}
	return 0;
}

/*
 * Release a shallow type block that a type definition cloned for a member of
 * another type. Its member values are shared with the template block, but
 * its own allocation and the disciplines and duplicated values created by
 * fixnode() are owned.
 */
static void free_shallowtype(Namtype_t *tp)
{
	size_t		i;
	for(i=0; i < (size_t)tp->numnodes; i++)
	{
		Namval_t	*nq = nv_namptr(tp->nodes,i);
		Namfun_t	*dp, *next, *td;
		if((td=nv_hasdisc(nq,&TYPE_disc)) && (td->namflags & NAMFUN_NOFREE))
		{
			/* nested shallow type block */
			nv_disc(nq,td,NV_POP);
			free_shallowtype((Namtype_t*)td);
			nq->nvalue = NULL;
			continue;
		}
		for(dp=nq->nvfun; dp; dp=next)
		{
			next = dp->next;
			if(dp != &tp->childfun.fun && !(dp->namflags & NAMFUN_NOFREE))
				free(dp);
		}
		nq->nvfun = NULL;
		if(nq->nvalue && !nv_isref(nq) && !nv_isarray(nq) && !nv_isvtree(nq)
		&& nq->nvalue!=Empty && nq->nvalue!=AltEmpty
		&& !type_blockval(tp,nq->nvalue) && !type_intemplate(tp,nq->nvalue))
			free(nq->nvalue);
		nq->nvalue = NULL;
	}
	free(tp);
}

/*
 * Release shallow type blocks that a type definition cloned for members of
 * another type. This must run for all type definitions before any definition
 * block is freed, as the shallow blocks refer to their template blocks.
 */
static void free_shallow(Namval_t *np)
{
	Namfun_t	*fp;
	Namtype_t	*tp;
	size_t		i;
	if(!(fp=nv_hasdisc(np,&TYPE_disc)))
		return;
	tp = (Namtype_t*)fp;
	for(i=0; i < (size_t)tp->numnodes; i++)
	{
		Namval_t	*nq = nv_namptr(tp->nodes,i);
		Namfun_t	*td;
		if((td=nv_hasdisc(nq,&TYPE_disc)) && (td->namflags & NAMFUN_NOFREE))
		{
			Namfun_t *dp;
			nv_disc(nq,td,NV_POP);
			/*
			 * The remaining disciplines were cloned for this definition and
			 * are owned here even though they are marked NAMFUN_NOFREE.
			 * Keep the containing block's embedded childfun discipline.
			 */
			for(dp=nq->nvfun; dp; dp=dp->next)
				if(dp != &tp->childfun.fun)
					dp->namflags &= ~NAMFUN_NOFREE;
			nv_savedfree(nq);
			free_shallowtype((Namtype_t*)td);
			nq->nvalue = NULL;
		}
	}
}

/*
 * Release a type definition node when reinitialising the shell. The type
 * definition block owns the default values and the value disciplines of its
 * member nodes, but these are marked NAMFUN_NOFREE/NV_NOFREE because they
 * are shared with type instances. Free them explicitly, taking care not to
 * free values that are part of the block allocation or that are shared with
 * another type definition block.
 */
static void free_type(Namval_t *np)
{
	Namfun_t	*fp, *next, *dp;
	Namtype_t	*tp;
	size_t		i;
	if(!(fp=nv_hasdisc(np,&TYPE_disc)))
	{
		/* not a regular type definition, e.g. an enum type */
		nv_unset(np,NV_RDONLY);
	}
	else
	{
		tp = (Namtype_t*)fp;
		nv_disc(np,fp,NV_POP);
		for(i=0; i < (size_t)tp->numnodes; i++)
		{
			Namval_t	*nq = nv_namptr(tp->nodes,i);
			Namfun_t	*td;
			Namarr_t	*ap;
			if((td=nv_hasdisc(nq,&TYPE_disc)) && (td->namflags & NAMFUN_NOFREE))
			{
				/* shallow clone; released by free_shallow() beforehand */
				nv_savedfree(nq);
				continue;
			}
			if(ap=nv_arrayptr(nq))
			{
				ap->flags |= ARRAY_UNDEF;
				nv_offattr(nq,NV_NOFREE);
			}
			if(!nv_isarray(nq) && !nv_isref(nq) && nq->nvalue && nq->nvalue!=Empty && nq->nvalue!=AltEmpty
			    && !type_blockval(tp,nq->nvalue) && !type_sharedval(tp,nq->nvalue))
			{
				free(nq->nvalue);
				nq->nvalue = NULL;
			}
			for(dp=nq->nvfun; dp; dp=dp->next)
				if(dp != &tp->childfun.fun)
					dp->namflags &= ~NAMFUN_NOFREE;
			if(nq->nvfun || nq->nvalue)
				nv_unset(nq,NV_TYPE|NV_RDONLY);
		}
		free(fp);
	}
	for(fp=np->nvfun; fp; fp=next)
	{
		next = fp->next;
		if(!(fp->namflags & NAMFUN_NOFREE))
			free(fp);
	}
	np->nvfun = NULL;
	nv_unset(np,NV_RDONLY);
}

/*
 * Clear the NV_NOFREE attribute of the method function nodes of a type
 * definition and its member nodes, so that the function values are freed
 * when the function nodes are deleted.
 */
void clear_method_free(Namval_t *np)
{
	Namtype_t	*tp;
	size_t		i;
	if((tp=(Namtype_t*)nv_hasdisc(np,&TYPE_disc)))
		for(i=0; i < (size_t)tp->numnodes; i++)
			nv_cleardiscfree(nv_namptr(tp->nodes,i));
	nv_cleardiscfree(np);
}

static Namval_t *typebase(Namval_t *np)
{
	Namfun_t	*fp;
	return (fp=nv_hasdisc(np,&TYPE_disc)) ? ((Namtype_t*)fp)->bp : NULL;
}

static void collect_type(Namval_t *np, int isdict)
{
	Namfun_t	*fp;
	size_t		i;
	if(!np)
		return;
	for(i=0; i < typefree_num; i++)
	{
		if(typefree_list[i]==np)
		{
			if(isdict)
				typefree_dict[i] = 1;
			return;
		}
	}
	if(typefree_num==typefree_max)
	{
		typefree_list = sh_realloc(typefree_list, (typefree_max+512)*sizeof(*typefree_list));
		typefree_dict = sh_realloc(typefree_dict, typefree_max+512);
		typefree_max += 512;
	}
	typefree_list[typefree_num] = np;
	typefree_dict[typefree_num] = (char)isdict;
	typefree_num++;
	if((fp=nv_hasdisc(np,&TYPE_disc)))
		collect_type(((Namtype_t*)fp)->bp, 0);
}

/*
 * Release shallow type blocks and clear method function ownership for all
 * type definitions, including detached base definitions retained by a
 * redefined type.
 */
void nv_preparetypes(void)
{
	Namval_t	*np;
	Dt_t		*dp = sh.typedict;
	size_t		i;
	if(!dp)
		return;
	for(np=(Namval_t*)dtfirst(dp); np; np=(Namval_t*)dtnext(dp,np))
		collect_type(np, 1);
	for(i=0; i < typefree_num; i++)
		free_shallow(typefree_list[i]);
	for(i=0; i < typefree_num; i++)
		clear_method_free(typefree_list[i]);
}

/*
 * Release all type definition blocks, freeing derived types before the base
 * types whose blocks they refer to, and delete detached base definitions.
 */
void nv_freetypes(void)
{
	size_t		i, j, left = typefree_num;
	while(left)
	{
		Namval_t	*np = NULL;
		size_t		idx = 0;
		for(i=0; i < typefree_num; i++)
		{
			if(!typefree_list[i])
				continue;
			for(j=0; j < typefree_num; j++)
				if(i!=j && typefree_list[j] && typebase(typefree_list[j])==typefree_list[i])
					break;
			if(j==typefree_num)
			{
				np = typefree_list[i];
				idx = i;
				break;
			}
		}
		if(!np)
		{
			/* break an inheritance cycle (should not happen) */
			for(i=0; i < typefree_num; i++)
				if((np=typefree_list[i]))
				{
					idx = i;
					break;
				}
		}
		if(typefree_dict[idx])
		{
			typefree_list[idx] = NULL;
			left--;
			free_type(np);
			nv_delete(np, sh.typedict, 0);
		}
		else
		{
			typefree_list[idx] = NULL;
			left--;
			free_type(np);
			if(!nv_ispredef(np))
				free(np);
		}
	}
	free(typefree_list);
	free(typefree_dict);
	typefree_list = NULL;
	typefree_dict = NULL;
	typefree_num = typefree_max = 0;
}

/*
 * Free the member value disciplines of an owned type instance block that is
 * being released. These nodes are not reachable from the instance node, so
 * freeing the block itself would leave their disciplines and values behind.
 */
void nv_savedfree_type(Namfun_t *fp)
{
	Namtype_t	*tp = (Namtype_t*)fp;
	size_t		i;
	for(i=0; i < (size_t)tp->numnodes; i++)
	{
		Namval_t	*nq = nv_namptr(tp->nodes,i);
		Namfun_t	*td;
		if((td=nv_hasdisc(nq,&TYPE_disc)) && (td->namflags & NAMFUN_NOFREE))
			nv_savedfree(nq);	/* shared shallow clone */
		else if(nq->nvfun || nq->nvalue)
		{
			if(nv_isarray(nq))
				nv_putsub(nq,NULL,0,ARRAY_UNDEF);
			nv_unset(nq, NV_TYPE|NV_RDONLY);
		}
	}
	free(fp);
}

Namval_t *nv_typeparent(Namval_t *np)
{
	Namchld_t *fp;
	Namtype_t *tp;
	if(fp = (Namchld_t*)nv_hasdisc(np,&chtype_disc))
		return fp->ptype->parent;
	if(tp = (Namtype_t*)nv_hasdisc(np,&TYPE_disc))
		return tp->parent;
	return NULL;
}
