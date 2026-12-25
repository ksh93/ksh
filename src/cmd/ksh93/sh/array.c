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
 * Array processing routines
 *
 *   David Korn
 *   AT&T Labs
 *   dgk@research.att.com
 *
 */

#include	"FEATURE/options"
#include	"defs.h"
#include	"name.h"
#include	<ast_release.h>

#if _AST_release
#define NDEBUG
#endif
#include	<assert.h>

#define NUMSIZE	11
#define is_associative(ap)	array_assoc((Namarr_t*)(ap))
#define array_setbit(cp, n, b)	(cp[n] |= (b))
#define array_clrbit(cp, n, b)	(cp[n] &= ~(b))
#define array_isbit(cp, n, b)	(cp[n] & (b))
#define NV_CHILD		NV_EXPORT
#define ARRAY_CHILD		1
#define ARRAY_NOFREE		2

/*
 * Tables that become unreachable when a virtual subshell is discarded may still
 * be referenced by the enclosing parse or expansion until that completes. They
 * are put on this list and freed at a safe point with nv_deferredfree().
 */
struct Deferred
{
	struct Deferred	*next;
	Dt_t		*table;
};
static struct Deferred	*deferred;
static void array_scanprep(Namval_t*);
static const Namdisc_t	array_disc;

void nv_deferfree(Dt_t *table)
{
	struct Deferred *dp = sh_malloc(sizeof(*dp));
	dp->table = table;
	dp->next = deferred;
	deferred = dp;
}

/*
 * Free owned value disciplines left on a node after nv_unset(), e.g., a
 * compound tree discipline or a cloned shell variable discipline. Leave the
 * array discipline alone; its storage is torn down separately.
 */
static void free_vdisc(Namval_t *np)
{
	Namfun_t *ap = nv_hasdisc(np,&array_disc);
	Namfun_t **fpp, *fp;
	for(fpp = &np->nvfun; (fp = *fpp); )
	{
		if(fp == ap || (fp->namflags & NAMFUN_NOFREE))
			fpp = &fp->next;
		else
		{
			*fpp = fp->next;
			free(fp);
		}
	}
}

/*
 * Tear down and free an array value discipline left attached to a node that
 * is being discarded together with its saved copy. Unlike nv_delete(), the
 * discard path cannot rely on that function to free the array storage, so
 * do the equivalent teardown here before releasing the discipline.
 */
void nv_freearray(Namval_t *np)
{
	Namfun_t *fp;
	Namarr_t *ap;
	if((fp = nv_hasdisc(np,&array_disc)))
	{
		ap = (Namarr_t*)fp;
		if(nv_isarray(np) && array_assoc(ap))
		{
			while(nv_associative(np,NULL,NV_ANEXT))
				nv_associative(np,NULL,NV_ADELETE);
			nv_associative(np,NULL,NV_AFREE);
		}
		if(nv_disc(np,fp,NV_POP)==fp && !(fp->namflags & NAMFUN_NOFREE))
			free(fp);
	}
}

static void free_deferred_table(Dt_t *table)
{
	Namval_t *mp;
	while((mp = (Namval_t*)dtfirst(table)))
	{
		array_scanprep(mp);
		nv_unset(mp,NV_RDONLY);
		free_vdisc(mp);
		nv_delete(mp,table,0);
	}
	dtclose(table);
}

/*
 * Free the value disciplines of a saved subshell copy that will never be
 * restored. Associative array element nodes are private clones whose values
 * are shared with the live array, so mark them no-free before unsetting.
 */
void nv_savedfree(Namval_t *np)
{
	Namarr_t	*ap = (nv_isarray(np) ? nv_arrayptr(np) : NULL);
	Namfun_t	*fp, *next;
	if(ap && ap->table)
	{
		Namval_t *mp;
		while((mp = (Namval_t*)dtfirst(ap->table)))
		{
			if(array_assoc(ap))
			{
				nv_onattr(mp,NV_NOFREE);
				nv_unset(mp,NV_RDONLY);
				free_vdisc(mp);
			}
			else
				nv_savedfree(mp);	/* private element clone */
			nv_delete(mp,ap->table,0);
		}
		dtclose(ap->table);
		ap->table = NULL;
	}
	for(fp = np->nvfun; fp; fp = next)
	{
		next = fp->next;
		if(fp != (Namfun_t*)ap && !(fp->namflags & NAMFUN_NOFREE))
			free(fp);
	}
	if(ap)
		free(ap);
	np->nvfun = NULL;
	nv_offattr(np,NV_ARRAY);
}

void nv_deferredfree(void)
{
	struct Deferred *dp;
	unsigned int subshell;
	char nv_restore;
	if(!deferred)
		return;
	subshell = sh.subshell;
	nv_restore = sh.nv_restore;
	sh.subshell = 0;
	sh.nv_restore = 1;	/* suppress unset disciplines while freeing */
	while((dp = deferred))
	{
		deferred = dp->next;
		free_deferred_table(dp->table);
		free(dp);
	}
	sh.subshell = subshell;
	sh.nv_restore = nv_restore;
}

struct index_array
{
	Namarr_t        header;
	void		*xp;		/* if set, subscripts will be converted */
	ssize_t		cur;    	/* index of current element */
	ssize_t		maxi;   	/* maximum index for array */
	unsigned char	*bits;		/* bit array for child subscripts */
	void		*val[];		/* array of value holders */
};

struct assoc_array
{
	Namarr_t	header;
	Namval_t	*pos;
	Namval_t	*nextpos;
	Namval_t	*cur;
};

/*
 * Return the number of elements actually stored in an indexed array.
 */
int nv_arraycount(Namval_t *np)
{
	Namarr_t		*ap = nv_arrayptr(np);
	struct index_array	*aq;
	Namval_t		*mp;
	ssize_t			i;
	int			n = 0;
	if(!ap || is_associative(ap))
		return -1;
	if(ap->table)
	{
		for(mp=(Namval_t*)dtfirst(ap->table); mp; mp=(Namval_t*)dtnext(ap->table,mp))
			n++;
		return n;
	}
	aq = (struct index_array*)ap;
	for(i=0; i<aq->maxi; i++)
		if(aq->val[i])
			n++;
	return n;
}

#if SHOPT_FIXEDARRAY
   struct fixed_array
   {
	unsigned char	level;
	unsigned char	ptr;
	size_t		ndim;
	size_t		dim;
	size_t		size;
	ssize_t		nelem;
	ssize_t		curi;
	ssize_t		*max;
	ssize_t		*incr;
	ssize_t		*cur;
	char		*data;
   };
#  define array_fixed_data(ap)	((ap)?((struct fixed_array*)((ap)->fixed))->data:NULL)
   static void array_fixed_setdata(Namval_t*,Namarr_t*,struct fixed_array*);
#endif /* SHOPT_FIXEDARRAY */

static Namarr_t *array_scope(Namarr_t *ap, nvflag_t flags)
{
	Namarr_t *aq;
#if SHOPT_FIXEDARRAY
	struct fixed_array *fp;
#endif /* SHOPT_FIXEDARRAY */
	struct index_array *ar;
	size_t size = ap->hdr.dsize;
	if(size==0)
		size = ap->hdr.disc->dsize;
	aq = sh_newof(NULL,Namarr_t,1,size-sizeof(Namarr_t));
	memcpy(aq,ap,size);
	aq->hdr.namflags &= ~NAMFUN_NOFREE;
	aq->hdr.namflags |= (flags&NV_RDONLY) ? NAMFUN_NOFREE : 0;
	if(is_associative(aq))
	{
		aq->scope = dtopen(&_Nvdisc,Dtoset);
		dtview((Dt_t*)aq->scope,aq->table);
		aq->table = (Dt_t*)aq->scope;
		return aq;
	}
#if SHOPT_FIXEDARRAY
	else if(fp = (struct fixed_array*)ap->fixed)
	{
		aq->scope = ap;
		fp = (struct fixed_array*)(aq+1);
		aq->fixed = fp;
		fp->max = (ssize_t*)(fp+1);
		fp->incr = fp->max+fp->ndim;
		fp->cur = fp->incr+fp->ndim;
		return aq;
	}
#endif /* SHOPT_FIXEDARRAY */
	aq->scope = ap;
	ar = (struct index_array*)aq;
	memset(ar->val, 0, (size_t)ar->maxi*sizeof(char*));
	ar->bits =  (unsigned char*)&ar->val[ar->maxi];
	return aq;
}

static int array_unscope(Namval_t *np,Namarr_t *ap)
{
	Namfun_t *fp;
	if(!ap->scope)
		return 0;
	if(is_associative(ap))
		(*ap->fun)(np, NULL, NV_AFREE);
	if((fp = nv_disc(np,(Namfun_t*)ap,NV_POP)) && !(fp->namflags & NAMFUN_NOFREE))
		free(fp);
	nv_delete(np,NULL,0);
	return 1;
}

static void array_syncsub(Namarr_t *ap, Namarr_t *aq)
{
	((struct index_array*)ap)->cur = ((struct index_array*)aq)->cur;
}

static int array_covered(struct index_array *ap)
{
	struct index_array *aq = (struct index_array*)ap->header.scope;
	if(!ap->header.fun && aq)
#if SHOPT_FIXEDARRAY
		return (ap->header.fixed || ((ap->cur<aq->maxi) && aq->val[ap->cur]));
#else
		return ((ap->cur<aq->maxi) && aq->val[ap->cur]);
#endif /* SHOPT_FIXEDARRAY */
	return 0;
}

/*
 * replace discipline with new one
 */
static void array_setptr(Namval_t *np, struct index_array *old, struct index_array *new)
{
	Namfun_t **fp = &np->nvfun;
	while(*fp && *fp!= &old->header.hdr)
		fp = &((*fp)->next);
	if(!*fp)
		abort();
	new->header.hdr.next = (*fp)->next;
	*fp = &new->header.hdr;
}

/*
 *   Calculate the amount of space to be allocated to hold an
 *   indexed array into which <maxi> is a legal index.  The number of
 *   elements that will actually fit into the array (> <maxi>
 *   but <= ARRAY_MAX) is returned.
 *
 */
static ssize_t arsize(struct index_array *ap, ssize_t maxi)
{
	uintmax_t m = (uintmax_t)maxi, am;
	if (ap && m < 2 * (am = (uintmax_t)ap->maxi))
		m = 2 * am;
	m = roundof(m, (uintmax_t)ARRAY_INCR);
	return (ssize_t)(m > ARRAY_MAX ? ARRAY_MAX : m);
}

static struct index_array *array_grow(Namval_t*, struct index_array*,ssize_t);

/* return index of highest element of an array */
ssize_t array_maxindex(Namval_t *np)
{
	struct index_array *ap = (struct index_array*)nv_arrayptr(np);
	ssize_t i = ap->maxi;
	if(is_associative(ap))
		return -1;
	while(i>0 && !ap->val[--i]);
	return i+1;
}

static void **array_getup(Namval_t *np, Namarr_t *arp, int update)
{
	struct index_array *ap = (struct index_array*)arp;
	void **vpp;	/* pointer to value pointer */
#if SHOPT_FIXEDARRAY
	struct fixed_array *fp;
#endif /* SHOPT_FIXEDARRAY */
	nvflag_t nofree=0;
	if(!arp)
		return &np->nvalue;
	if(is_associative(ap))
	{
		Namval_t	*mp;
		mp = (Namval_t*)((*arp->fun)(np,NULL,NV_ACURRENT));
		if(mp)
		{
			nofree = nv_isattr(mp,NV_NOFREE);
			vpp = &mp->nvalue;
		}
		else
			return (*arp->fun)(np,NULL,0);
	}
#if SHOPT_FIXEDARRAY
	else if(fp = (struct fixed_array*)arp->fixed)
	{
		if(!fp->data)
			array_fixed_setdata(np,arp,fp);
		vpp = &np->nvalue;
		if(fp->ptr)
			*vpp = *(((char**)fp->data) + fp->curi);
		else
			*vpp = fp->data + fp->size * (size_t)fp->curi;
	}
#endif /* SHOPT_FIXEDARRAY */
	else
	{
		if(ap->cur >= ap->maxi)
		{
			errormsg(SH_DICT,ERROR_exit(1),e_subscript,nv_name(np));
			UNREACHABLE();
		}
		vpp = &(ap->val[ap->cur]);
		nofree = array_isbit(ap->bits,ap->cur,ARRAY_NOFREE);
	}
	if(update)
	{
		if(nofree)
			nv_onattr(np,NV_NOFREE);
		else
			nv_offattr(np,NV_NOFREE);
	}
	return vpp;
}

int nv_arrayisset(Namval_t *np, Namarr_t *arp)
{
	struct index_array *ap = (struct index_array*)arp;
	void *vp; /* value pointer */
	if(is_associative(ap))
		return (np = nv_opensub(np)) && !nv_isnull(np);
	if(ap->cur >= ap->maxi)
		return 0;
	vp = ap->val[ap->cur];
	if(vp==Empty)
	{
		Namfun_t *fp = &arp->hdr;
		for(fp=fp->next; fp; fp = fp->next)
		{
			if(fp->disc && (fp->disc->getnum || fp->disc->getval))
				return 1;
		}
	}
	return vp && vp!=Empty;
}

/*
 * Get the value pointer for an array.
 * Delete space as necessary if flag is ARRAY_DELETE
 * After the lookup is done the last @ or * subscript is incremented
 */
/*
 * Return true if an array's subscript table contains no compound variables.
 * Freeing a table with compound members in a virtual subshell is unsafe, as
 * those members may still be shared with the parent environment.
 */
static int array_simple_table(Namarr_t *ap)
{
	Namval_t *mp;
	if(!ap->table)
		return 1;
	for(mp=(Namval_t*)dtfirst(ap->table); mp; mp=(Namval_t*)dtnext(ap->table,mp))
		if(nv_isvtree(mp))
			return 0;
	return 1;
}

/*
 * Clear the ARRAY_NOFREE attribute from all elements of an indexed array.
 */
void nv_arrayclrfree(Namval_t *np)
{
	Namarr_t	*ap = nv_arrayptr(np);
	struct index_array *aq = (struct index_array*)ap;
	ssize_t		i;
	if(ap && !is_associative(ap) && !ap->fixed)
		for(i=0; i<aq->maxi; i++)
			array_clrbit(aq->bits,i,ARRAY_NOFREE);
}

/*
 * Free the values stored in the element slots of an indexed array, without
 * freeing the element table itself.
 *
 * Slots flagged ARRAY_CHILD hold element node pointers, and slots flagged
 * ARRAY_NOFREE hold borrowed values; both are left alone. Values pointing
 * into the [lo,hi) range (for example a vmalloc'd block owned by the caller)
 * are also left alone.
 */
void nv_arrayfreevalues(Namval_t *np, const char *lo, const char *hi)
{
	Namarr_t	*ap = nv_arrayptr(np);
	struct index_array *aq;
	ssize_t		i;
	if(!ap || is_associative(ap) || ap->fixed)
		return;
	aq = (struct index_array*)ap;
	for(i=0; i<aq->maxi; i++)
	{
		char *vp = (char*)aq->val[i];
		if(vp && vp!=Empty && vp!=AltEmpty
		&& !array_isbit(aq->bits,i,ARRAY_CHILD)
		&& !array_isbit(aq->bits,i,ARRAY_NOFREE)
		&& !(lo && vp >= lo && vp < hi))
			free(vp);
		if(!array_isbit(aq->bits,i,ARRAY_CHILD))
			aq->val[i] = NULL;
	}
}

int nv_arraycontains(Namval_t *pp, Namval_t *mp)
{
	Namarr_t *ap = nv_arrayptr(pp);
	struct index_array *aq = (struct index_array*)ap;
	ssize_t i;
	if(!ap || is_associative(ap))
		return 1;	/* do not claim absence for associative arrays */
	if(ap->table && nv_search(nv_name(mp),ap->table,0)==mp)
		return 1;
	for(i=0; i<aq->maxi; i++)
		if(aq->val[i]==(void*)mp)
			return 1;
	return 0;
}

/*
 * Prepare an array for a full unset by starting a scan. array_putval() only
 * frees elements and subscript tables for arrays flagged as fully scanned.
 */
static void array_scanprep(Namval_t *np)
{
	Namarr_t *ap;
	if(nv_isarray(np))
	{
		nv_putsub(np,NULL,0,ARRAY_SCAN);
		if((ap=nv_arrayptr(np)) && array_elem(ap)==0)
			ap->flags |= ARRAY_SCAN;
	}
}

/*
 * Free the subscript table of an indexed array that has no elements left.
 * A scoped table in a virtual subshell may belong to the parent environment,
 * in which case it must be left alone.
 */
static void array_free_table(Namarr_t *ap)
{
	if(!ap->table)
		return;
	if(sh.nv_restore>1)
	{
		/* subshell-created array is being discarded; free the table later */
		nv_deferfree(ap->table);
	}
	else if(!sh.subshell || sh.subshare || (!ap->scope && array_simple_table(ap)))
	{
		/*
		 * A non-scoped array in a virtual subshell is a private copy, so its
		 * table can be freed. A scoped array's table belongs to the parent
		 * environment and must be left.
		 */
		free_deferred_table(ap->table);
	}
	else if(sh.nv_restore && !ap->scope)
	{
		/*
		 * The parent array is being restored from its saved copy, which
		 * replaces this table. Its compound members may be shared, so free
		 * only the table structure.
		 */
		dtclose(ap->table);
	}
	else
		return;
	ap->table = NULL;
}

static Namval_t *array_find(Namval_t *np,Namarr_t *arp, nvflag_t flag)
{
	struct index_array	*ap = (struct index_array*)arp;
	void			**vpp;	/* pointer to value pointer */
	Namval_t		*mp;
	int			wasundef;
#if SHOPT_FIXEDARRAY
	struct fixed_array	*fp=(struct fixed_array*)(arp->fixed);
#endif /* SHOPT_FIXEDARRAY */
	if(flag&ARRAY_LOOKUP)
		ap->header.flags &= ~ARRAY_NOSCOPE;
	else
		ap->header.flags |= ARRAY_NOSCOPE;
	if(wasundef = ap->header.flags&ARRAY_UNDEF)
	{
		ap->header.flags &= ~ARRAY_UNDEF;
		/* delete array is the same as delete array[@] */
		if(flag&ARRAY_DELETE)
		{
#if SHOPT_FIXEDARRAY
			nv_putsub(np, NULL, 0, ARRAY_SCAN|ARRAY_NOSCOPE|(ap->header.fixed?(ARRAY_UNDEF|ARRAY_FIXED):0));
#else
			nv_putsub(np, NULL, 0, ARRAY_SCAN|ARRAY_NOSCOPE);
#endif /* SHOPT_FIXEDARRAY */
			ap->header.flags |= ARRAY_SCAN;
		}
		else /* same as array[0] */
		{
			if(is_associative(ap))
				(*ap->header.fun)(np,"0",flag==ARRAY_ASSIGN?NV_AADD:0);
#if SHOPT_FIXEDARRAY
			else if(fp)
			{
				ssize_t n=(ssize_t)fp->ndim;
				fp->curi = 0;
				while(--n>=0)
					fp->cur[n] = 0;
			}
#endif /* SHOPT_FIXEDARRAY */
			else
				ap->cur = 0;
		}
	}
	if(is_associative(ap))
	{
		mp = (Namval_t*)((*arp->fun)(np,NULL,NV_ACURRENT));
		if(!mp)
			vpp = (void**)&mp;
		else if(nv_isarray(mp))
		{
			if(wasundef)
				nv_putsub(mp,NULL,0,ARRAY_UNDEF);
			return mp;
		}
		else
		{
			vpp = &mp->nvalue;
			if(nv_isvtree(mp))
			{
				if(!*vpp && flag==ARRAY_ASSIGN)
				{
					nv_arraychild(np,mp,0);
					ap->header.nelem++;
				}
				return mp;
			}
			else if(!*vpp && flag==ARRAY_DELETE)
				return mp;	/* also delete a null current element */
		}
	}
#if SHOPT_FIXEDARRAY
	else if(fp)
	{
		char	*data = array_fixed_data((Namarr_t*)ap->header.scope);
		if(flag==ARRAY_ASSIGN && data==fp->data)
		{
			if(data)
			{
				fp->data = (char*)sh_malloc((size_t)fp->nelem*fp->size);
				memcpy(fp->data,data,(size_t)fp->nelem*fp->size);
			}
			else
				array_fixed_setdata(np,&ap->header,fp);
		}
		if(fp->ptr)
		{
			if(!fp->data)
				array_fixed_setdata(np,&ap->header,fp);
			np->nvalue = *(((char**)fp->data)+fp->curi);
		}
		else
			np->nvalue = fp->data+fp->size*(size_t)fp->curi;
		return np;
	}
#endif /* SHOPT_FIXEDARRAY */
	else
	{
		if(!(ap->header.flags&ARRAY_SCAN) && ap->cur >= ap->maxi)
			ap = array_grow(np, ap, ap->cur);
		if(ap->cur>=ap->maxi)
		{
			errormsg(SH_DICT,ERROR_exit(1),e_subscript,nv_name(np));
			UNREACHABLE();
		}
		vpp = &(ap->val[ap->cur]);
		/*
		 * Do not lazily create a type instance while a subshell is
		 * being discarded or the shell is exiting (sh.nvrestore > 1)
		 */
		if((!*vpp || *vpp==Empty) && nv_type(np) && nv_isvtree(np) && sh.nv_restore<=1)
		{
			char *cp;
			if(!ap->header.table)
				ap->header.table = dtopen(&_Nvdisc,Dtoset);
			sfprintf(sh.strbuf,"%jd",(intmax_t)ap->cur);
			cp = sh_struse(sh.strbuf);
			mp = nv_search(cp, ap->header.table, NV_ADD);
			mp->nvmeta = np;
			nv_arraychild(np,mp,0);
		}
		if(*vpp && array_isbit(ap->bits,ap->cur,ARRAY_CHILD))
		{
			if(wasundef && nv_isarray((Namval_t*)*vpp))
				nv_putsub(*vpp,NULL,0,ARRAY_UNDEF);
			return *vpp;
		}
	}
	np->nvalue = *vpp;
	if(!*vpp)
	{
			char *xp = nv_setdisc(np,"get",np,(Namfun_t*)np);
		if(flag!=ARRAY_ASSIGN)
			return xp && xp != (char*)np ? np : NULL;
		if(!array_covered(ap))
			ap->header.nelem++;
	}
	return np;
}

/*
 * for 'typeset -T' types
 */
int nv_arraysettype(Namval_t *np, Namval_t *tp, const char *sub, nvflag_t flags)
{
	Namval_t	*nq;
	Namarr_t	*ap = nv_arrayptr(np);
	sh.last_table = NULL;
	if(!ap->table)
		ap->table = dtopen(&_Nvdisc,Dtoset);
	if(nq = nv_search(sub, ap->table, NV_ADD))
	{
		char	*saved_value = NULL;
		char	*oldvalue = NULL;
		struct index_array *aq = (struct index_array*)ap;
		if(!nq->nvfun && nq->nvalue && *((char*)nq->nvalue)==0)
			nv_unset(nq,NV_RDONLY);
		/*
		 * Storing the child node in the array replaces a plain scalar value
		 * that is owned by the array, if there is one; remember it so it can
		 * be freed after it has been copied into the new type instance.
		 */
		if(!is_associative(ap) && aq->cur < aq->maxi
		&& !array_isbit(aq->bits,aq->cur,ARRAY_CHILD|ARRAY_NOFREE))
			oldvalue = aq->val[aq->cur];
		else if(is_associative(ap) && !nq->nvfun && nq->nvalue
		&& !nv_isattr(nq,NV_NOFREE) && nq->nvalue!=Empty && nq->nvalue!=AltEmpty)
			oldvalue = nq->nvalue;
		nv_arraychild(np,nq,0);
		if(!nv_isattr(tp,NV_BINARY))
			saved_value = nv_getval(np);
		if(!nv_clone(tp,nq,flags|NV_NOFREE))
			return 0;
		if(!nv_isattr(np,NV_RDONLY))
			nv_offattr(nq,NV_RDONLY);
		if(saved_value)
		{
			/*
			 * nv_putval() exits on an invalid value, so release the replaced
			 * scalar value first. If the value to be validated is that same
			 * allocation, preserve it on the AST stack, where it is freed on
			 * exit, for the validation and error message.
			 */
			if(saved_value==(char*)oldvalue)
				saved_value = stkcopy(sh.stk,saved_value);
			if(nq->nvalue==oldvalue)
				nq->nvalue = NULL;
			if(oldvalue && oldvalue!=Empty && oldvalue!=AltEmpty)
			{
				free(oldvalue);
				oldvalue = NULL;
			}
			nv_putval(nq,saved_value,0);
		}
		if(oldvalue && oldvalue!=Empty && oldvalue!=AltEmpty)
			free(oldvalue);
		ap->flags |= ARRAY_SCAN;
		return 1;
	}
	return 0;
}


static Namfun_t *array_clone(Namval_t *np, Namval_t *mp, nvflag_t flags, Namfun_t *fp)
{
	Namarr_t		*ap = (Namarr_t*)fp;
	Namval_t		*nq, *mq;
	char			*name, *sub=NULL;
	Namfun_t		*save_mp_nvfun;
	int			skipped=0;
	int			flag;
	int			nelem;
	Dt_t			*otable=ap->table;
	struct index_array	*aq = (struct index_array*)ap, *ar;
	if(flags&NV_MOVE)
	{
		if((flags&NV_COMVAR) && nv_putsub(np,NULL,0,ARRAY_SCAN))
		{
			do
			{
				if(nq=nv_opensub(np))
					nq->nvmeta = mp;
			}
			while(nv_nextsub(np));
		}
		return fp;
	}
	nelem = ap->nelem;
	flag = ap->flags;
	if(flag&ARRAY_NOCLONE)
		return NULL;
	if((flags&NV_TYPE) && !ap->scope)
	{
		ap = array_scope(ap,flags);
		return &ap->hdr;
	}
#if SHOPT_FIXEDARRAY
	if(ap->fixed)
	{
		struct fixed_array	*ofp = (struct fixed_array*)ap->fixed;
		struct fixed_array	*nfp;
		Namarr_t		*nap;
		ssize_t			i;
		size_t			nbytes;
		nap = (Namarr_t*)nv_clone_disc(fp,0);
		nfp = (struct fixed_array*)(nap+1);
		nap->fixed = nfp;
		nfp->max = (ssize_t*)(nfp+1);
		nfp->incr = nfp->max + ofp->ndim;
		nfp->cur = nfp->incr + ofp->ndim;
		memcpy(nfp->max, ofp->max, ofp->ndim * sizeof(ssize_t));
		memcpy(nfp->incr, ofp->incr, ofp->ndim * sizeof(ssize_t));
		memcpy(nfp->cur, ofp->cur, ofp->ndim * sizeof(ssize_t));
		nfp->data = NULL;
		if(ofp->data && (nbytes = (size_t)ofp->nelem * ofp->size))
		{
			nfp->data = sh_malloc(nbytes);
			if(ofp->ptr)
			{
				char **src = (char**)ofp->data, **dst = (char**)nfp->data;
				for(i = 0; i < ofp->nelem; i++)
				{
					if(src[i] && src[i]!=Empty && src[i]!=AltEmpty)
						dst[i] = sh_strdup(src[i]);
					else
						dst[i] = src[i];
				}
			}
			else
				memcpy(nfp->data, ofp->data, nbytes);
		}
		mp->nvflag &= NV_MINIMAL;
		mp->nvflag |= (np->nvflag&~(NV_MINIMAL|NV_NOFREE));
		return &nap->hdr;
	}
#endif /* SHOPT_FIXEDARRAY */
	/* the discipline list belongs to clone_all_disc(); see the comment there */
	save_mp_nvfun = mp->nvfun;
	ap = (Namarr_t*)nv_clone_disc(fp,0);
	if(flags&NV_COMVAR)
	{
		ap->scope = NULL;
		ap->nelem = 0;
		ap->flags = 0;
		sh.prev_table = sh.last_table;
		sh.prev_root = sh.last_root;
	}
	if(ap->table)
	{
		ap->table = dtopen(&_Nvdisc,Dtoset);
		if(ap->scope && !(flags&NV_COMVAR))
		{
			ap->scope = ap->table;
			dtview(ap->table, otable->view);
		}
	}
	mp->nvfun = (Namfun_t*)ap;
	mp->nvflag &= NV_MINIMAL;
	mp->nvflag |= (np->nvflag&~(NV_MINIMAL|NV_NOFREE));
	if(!(flag&(ARRAY_SCAN|ARRAY_UNDEF)) && (sub=nv_getsub(np)))
		sub = sh_strdup(sub);
	ar = (struct index_array*)ap;
	if(!is_associative(ap))
		ar->bits = (unsigned char*)&ar->val[ar->maxi];
	if(!nv_putsub(np,NULL,0,ARRAY_SCAN|((flags&NV_COMVAR)?0:ARRAY_NOSCOPE)))
	{
		if(ap->fun)
			(*ap->fun)(np,(char*)np,0);
		skipped=1;
		goto skip;
	}
	do
	{
		name = nv_getsub(np);
		nq = nv_opensub(np);
		if(nq && (nv_isarray(nq) || ((flags&NV_COMVAR) && nv_isvtree(nq))))
		{
			nv_putsub(mp,name,0,ARRAY_ADD|ARRAY_NOSCOPE);
			if((mq = ap->table ? nv_search(name,ap->table,NV_ADD) : NULL))
			{
				mq->nvalue = NULL;
				if(!is_associative(ap))
					ar->val[ar->cur] = mq;
				nv_clone(nq,mq,flags);
			}
		}
		else if((flags&NV_ARRAY) && (flags&NV_NOFREE) && !is_associative(ap) && nq && nv_isvtree(nq))
		{
			/*
			 * Share the compound element node instead of creating a
			 * redundant clone table node, and keep it until the restore.
			 */
			ar->cur = aq->cur;
			ar->val[ar->cur] = nq;
			array_setbit(ar->bits,ar->cur,ARRAY_CHILD);
			array_setbit(aq->bits,aq->cur,ARRAY_NOFREE);
			if(ap->table)
			{
				/* a node can only be linked into one dictionary at a time */
				if(otable && dtsearch(otable,nq)==nq)
					dtdelete(otable,nq);
				dtinsert(ap->table,nq);
			}
		}
		else
		{
			nv_putsub(mp,name,0,ARRAY_ADD|ARRAY_NOSCOPE);
			mq = ap->table ? nv_search(name,ap->table,NV_ADD) : NULL;
			if(flags&NV_ARRAY)
			{
				if((flags&NV_NOFREE) && !is_associative(ap))
					array_setbit(aq->bits,aq->cur,ARRAY_NOFREE);
				else if(nq && (flags&NV_NOFREE) && mq)
				{
					if(nv_isvtree(nq))
						nv_clone(nq,mq,flags);	/* copy compound value discipline */
					else
						mq->nvalue = nq->nvalue;
					nv_onattr(nq,NV_NOFREE);
				}
			}
			else if(nv_isattr(np,NV_INTEGER))
			{
				Sfdouble_t d= nv_getnum(np);
				if(!is_associative(ap))
					ar->val[ar->cur] = NULL;
				nv_putval(mp,(char*)&d,NV_LDOUBLE);
			}
			else
			{
				if(!is_associative(ap))
					ar->val[ar->cur] = NULL;
				nv_putval(mp,nv_getval(np),NV_RDONLY);
			}
		}
		aq->header.flags |= ARRAY_NOSCOPE;
	}
	while(nv_nextsub(np));
skip:
	if(sub)
	{
		if(!skipped)
			nv_putsub(np,sub,0,0);
		free(sub);
	}
	mp->nvfun = save_mp_nvfun;
	aq->header.flags = ap->flags = flag;
	aq->header.nelem = ap->nelem = nelem;
	return &ap->hdr;
}

/*
 * Restore the current element of an array after an unset or assignment that
 * may have walked the tree and reset it.
 */
static void array_restorecur(Namarr_t *ap, ssize_t cur, Namval_t *acur)
{
	if(is_associative(ap))
		((struct assoc_array*)ap)->cur = acur;
	else
		((struct index_array*)ap)->cur = cur;
}

static char *array_getval(Namval_t *np, Namfun_t *disc)
{
	Namarr_t *aq,*ap = (Namarr_t*)disc;
	Namval_t *mp;
	char	  *cp = NULL;
	if((mp=array_find(np,ap,ARRAY_LOOKUP))!=np)
	{
		if(!mp && !is_associative(ap) && (aq=(Namarr_t*)ap->scope))
		{
			array_syncsub(aq,ap);
			if((mp=array_find(np,aq,ARRAY_LOOKUP))==np)
				return nv_getv(np,&aq->hdr);
		}
		if(mp)
		{
			cp = nv_getval(mp);
			nv_offattr(mp,NV_EXPORT);
		}
		return cp;
	}
	return nv_getv(np,&ap->hdr);
}

static Sfdouble_t array_getnum(Namval_t *np, Namfun_t *disc)
{
	Namarr_t *aq,*ap = (Namarr_t*)disc;
	Namval_t *mp;
	if((mp=array_find(np,ap,ARRAY_LOOKUP))!=np)
	{
		if(!mp && !is_associative(ap) && (aq=(Namarr_t*)ap->scope))
		{
			array_syncsub(aq,ap);
			if((mp=array_find(np,aq,ARRAY_LOOKUP))==np)
				return nv_getn(np,&aq->hdr);
		}
		return mp ? nv_getnum(mp) : 0;
	}
	return nv_getn(np,&ap->hdr);
}

static void array_putval(Namval_t *np, const char *string, nvflag_t flags, Namfun_t *dp)
{
	Namarr_t	*ap = (Namarr_t*)dp;
	void		**vpp;	/* pointer to value pointer */
	Namval_t	*mp;
	struct index_array *aq = (struct index_array*)ap;
	ssize_t		cur;	/* subscript of the current element */
	Namval_t	*acur;	/* current element of an associative array */
	nvflag_t	scan,nofree = nv_isattr(np,NV_NOFREE);
#if SHOPT_FIXEDARRAY
	struct fixed_array	*fp;
#endif /* SHOPT_FIXEDARRAY */
	if(!string && is_associative(ap) && sh.nv_restore)
	{
		/*
		 * Fully unsetting an associative array must also free elements whose
		 * value is null: a subscript scan (NV_ANEXT) skips those, which would
		 * leave the table and its elements behind.
		 */
		(*ap->fun)(np,NULL,NV_AFREE);
		nv_offattr(np,NV_ARRAY);
		goto done;
	}
	/* An array without elements is fully scanned by definition */
	if(!string && !is_associative(ap) && array_elem(ap)==0)
		ap->flags |= ARRAY_SCAN;
	do
	{
		int xfree = (ap->fixed||is_associative(ap))?0:array_isbit(aq->bits,aq->cur,ARRAY_NOFREE);
		mp = array_find(np,ap,string?ARRAY_ASSIGN:ARRAY_DELETE);
		scan = ap->flags&ARRAY_SCAN;
		if(is_associative(ap))
		{
			cur = 0;
			acur = ((struct assoc_array*)ap)->cur;
		}
		else
		{
			cur = aq->cur;
			acur = NULL;
		}
		if(mp && mp!=np)
		{
			if(!is_associative(ap) && string && !(flags&NV_APPEND) && !nv_type(np) && nv_isvtree(mp) && !(ap->flags&ARRAY_TREE))
			{
				if(!nv_isattr(np,NV_NOFREE))
					nv_unset(mp,flags&NV_RDONLY);
				array_restorecur(ap,cur,acur);
				array_clrbit(aq->bits,aq->cur,ARRAY_CHILD);
				aq->val[aq->cur] = NULL;
				if(!nv_isattr(mp,NV_NOFREE))
					nv_delete(mp,ap->table,0);
				goto skip;
			}
			if(!xfree)
				nv_putval(mp, string, flags);
			array_restorecur(ap,cur,acur);	/* the above may have walked the tree */
			if(string)
			{
				if(ap->hdr.type && ap->hdr.type!=nv_type(mp))
					nv_arraysettype(np,ap->hdr.type,nv_getsub(np),0);
				continue;
			}
			ap->flags |= scan;
		}
		if(!string)
		{
			if(mp)
			{
				if(is_associative(ap))
				{
					(*ap->fun)(np,NULL,NV_ADELETE);
					np->nvalue = NULL;
				}
				else
				{
					if(mp!=np)
					{
						array_restorecur(ap,cur,acur);
						array_clrbit(aq->bits,aq->cur,ARRAY_CHILD);
						aq->val[aq->cur] = NULL;
						if(!xfree)
						{
							/*
							 * A nested indexed array's own storage is not freed by
							 * nv_delete(), so unset it first, with a full scan.
							 */
							Namarr_t *cp;
							if(nv_isarray(mp) && (cp=nv_arrayptr(mp)) && !array_assoc(cp) && !cp->scope)
							{
								array_scanprep(mp);
								nv_unset(mp,NV_RDONLY);
								if((cp=nv_arrayptr(mp)) && !array_assoc(cp))
								{
									/* stale element count; force the array container to be freed */
									cp->nelem = 0;
									cp->flags |= ARRAY_SCAN;
									nv_unset(mp,NV_RDONLY);
								}
							}
							nv_savedfree(mp);
							nv_delete(mp,ap->table,NV_TABLE);
						}
						array_restorecur(ap,cur,acur);
					}
					if(!array_covered((struct index_array*)ap))
					{
						if(array_elem(ap))
							ap->nelem--;
					}
#if SHOPT_FIXEDARRAY
					else if(fp=(struct fixed_array*)ap->fixed)
					{
						char *data = array_fixed_data((Namarr_t*)ap->scope);
						size_t n = fp->size*(size_t)fp->curi;
						if(data)
						{
							memcpy(fp->data+n,data+n,fp->size);
							continue;
						}
					}
#endif /* SHOPT_FIXEDARRAY */
				}
			}
			if(array_elem(ap)==0 && (ap->flags&ARRAY_SCAN))
			{
				if(is_associative(ap))
				{
					/*
					 * A scan can end while NV_ANEXT() has left the scope
					 * pointing at the parent and the private scope table in
					 * ap->table. Restore the normal state before freeing.
					 */
					if((ap->flags&ARRAY_NOSCOPE) && ap->scope && (Dt_t*)ap->scope!=ap->table
					&& !dtvnext(ap->table))
					{
						ap->table->view = (Dt_t*)ap->scope;
						ap->scope = ap->table;
					}
					(*ap->fun)(np, NULL, NV_AFREE);
				}
				else
					array_free_table(ap);
				nv_offattr(np,NV_ARRAY);
			}
			if(!mp || mp!=np || is_associative(ap))
				continue;
		}
	skip:
		array_restorecur(ap,cur,acur);
		/* prevent empty string from being deleted */
		vpp = array_getup(np,ap,!nofree);
		if(*vpp == Empty)
			*vpp = NULL;
#if SHOPT_FIXEDARRAY
		if(nv_isarray(np) && !ap->fixed)
#else
		if(nv_isarray(np))
#endif /* SHOPT_FIXEDARRAY */
			np->nvalue = vpp;
		nv_putv(np,string,flags,&ap->hdr);
		if(nofree && !*vpp)
			*vpp = Empty;
#if SHOPT_FIXEDARRAY
		if(fp = (struct fixed_array*)ap->fixed)
		{
			if(fp->ptr)
			{
				char **cp = (char**)fp->data;
				cp[fp->curi] = (char*)(np->nvalue?np->nvalue:Empty);
			}
		}
		else
#endif /* SHOPT_FIXEDARRAY */
		if(!is_associative(ap))
		{
			array_restorecur(ap,cur,acur);	/* a discipline may have walked the tree */
			if(string)
				array_clrbit(aq->bits,aq->cur,ARRAY_NOFREE);
			else if(mp==np)
				aq->val[aq->cur] = NULL;
		}
		if(string && ap->hdr.type && nv_isvtree(np))
			nv_arraysettype(np,ap->hdr.type,nv_getsub(np),0);
	}
	while(!string && nv_nextsub(np));
done:
	if(ap)
		ap->flags &= ~ARRAY_NOSCOPE;
	/*
	 * A fully scanned type member array may have lost ARRAY_SCAN before
	 * its last element was counted as removed. Clear NV_ARRAY here so the
	 * array storage is released below.
	 */
	if(!string && (flags&(NV_TYPE|NV_NOSCOPE)) && ap && !is_associative(ap) && array_elem(ap)==0)
	{
		/* the scan may have ended before ARRAY_SCAN could free the table */
		array_free_table(ap);
		nv_offattr(np,NV_ARRAY);
	}
	/*
	 * Do not restore NV_NOFREE if a string assignment allocated a new value:
	 * that value is owned by the array and must be freed on unset. nv_putval()
	 * clears the attribute when it allocates. Keep it if the value was stored
	 * as a pointer (NV_NOFREE flag) or is not a string (stored inline).
	 */
	if(nofree && (!string || nv_isattr(np,NV_NOFREE)))
		nv_onattr(np,NV_NOFREE);
	else
		nv_offattr(np,NV_NOFREE);
	if(!string && !nv_isattr(np,NV_ARRAY))
	{
		Namfun_t *nfp;
#if SHOPT_FIXEDARRAY
		char	*data = array_fixed_data((Namarr_t*)ap->scope);
		fp = (struct fixed_array*)ap->fixed;
		if(fp && (!ap->scope || data!=fp->data))
		{
			if(fp->ptr)
			{
				ssize_t n = fp->nelem;
				char **cp = (char**)fp->data;
				while(n-->0)
				{
					if(cp && *cp!=Empty && *cp!=AltEmpty)
						free(*cp);
					cp++;
				}
			}
			free(fp->data);
			if(data)
				fp->data = data;
		}
		else
#endif /* SHOPT_FIXEDARRAY */
		if(!is_associative(ap) && aq->xp)
		{
			nv_unset(nv_namptr(aq->xp,0),NV_RDONLY);
			free(aq->xp);
		}
		if((nfp = nv_disc(np,(Namfun_t*)ap,NV_POP)) && !(nfp->namflags & NAMFUN_NOFREE))
		{
			ap = NULL;
			free(nfp);
		}
		if(!nv_isunset(np))
		{
			nv_onattr(np,NV_NOFREE);
			nv_unset(np,flags);
		}
		else
			nv_offattr(np,NV_NOFREE);
		/* a discarded element node may still hold disciplines, such as a
		 * tree discipline cloned for a nested array; release them */
		if(np->nvfun)
			nv_savedfree(np);
		if(np->nvalue==Empty)
			np->nvalue = NULL;
	}
	if(!string && (flags&NV_TYPE) && ap)
		array_unscope(np,ap);
}

static const Namdisc_t array_disc =
{
	.dsize = sizeof(Namarr_t),
	.putval = array_putval,
	.getval = array_getval,
	.getnum = array_getnum,
	.clonef = array_clone
};

static void array_copytree(Namval_t *np, Namval_t *mp)
{
	Namfun_t	*fp = nv_disc(np,NULL,NV_POP);
	nv_offattr(np,NV_ARRAY);
	nv_clone(np,mp,0);
	if(np->nvalue && !nv_isattr(np,NV_NOFREE))
		free(np->nvalue);
	np->nvalue = &mp->nvalue;
	fp->namflags &= ~NAMFUN_NOFREE;
	nv_disc(np,(Namfun_t*)fp, NV_FIRST);
	fp->namflags |= NAMFUN_NOFREE;
	nv_onattr(np,NV_ARRAY);
	mp->nvmeta = np;
}

/*
 *        Increase the size of the indexed array of elements in <arp>
 *        so that <maxi> is a legal index.  If <arp> is 0, an array
 *        of the required size is allocated.  A pointer to the
 *        allocated Namarr_t structure is returned.
 *        <maxi> becomes the current index of the array.
 */
static struct index_array *array_grow(Namval_t *np, struct index_array *arp,ssize_t maxi)
{
	struct index_array *ap;
	ssize_t i, newsize;
	intmax_t nslots = (intmax_t)maxi + 1;
	/* reject invalid subscripts before any arithmetic can overflow */
	if(maxi < 0 || maxi > ARRAY_MAX || nslots > (intmax_t)SSIZE_MAX)
	{
		errormsg(SH_DICT,ERROR_exit(1),e_subscript,fmtint((intmax_t)maxi,1));
		UNREACHABLE();
	}
	newsize = arsize(arp,(ssize_t)nslots);
	if((size_t)newsize > (SIZE_MAX-sizeof(struct index_array))/(sizeof(void*)+1))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_subscript,fmtint((intmax_t)maxi,1));
		UNREACHABLE();
	}
	i = newsize * (ssize_t)sizeof(void*) + newsize;
	ap = sh_malloc(sizeof(struct index_array) + (size_t)i);
	memset(ap,0,sizeof(*ap)+(size_t)i);
	ap->maxi = newsize;
	ap->cur = maxi;
	ap->bits =  (unsigned char*)&ap->val[newsize];
	memset(ap->bits, 0, (size_t)newsize);
	if(arp)
	{
		ap->header = arp->header;
		ap->header.hdr.dsize = sizeof(*ap) + (size_t)i;
		for(i=0;i < arp->maxi;i++)
		{
			ap->bits[i] = arp->bits[i];
			ap->val[i] = arp->val[i];
		}
		memcpy(ap->bits, arp->bits, (size_t)arp->maxi);
		array_setptr(np,arp,ap);
		free(arp);
	}
	else
	{
		int flags = 0;
		Namval_t *mp = NULL;
		ap->header.hdr.dsize = sizeof(*ap) + (size_t)i;
		i = 0;
		ap->header.fun = NULL;
		if((nv_isnull(np)||np->nvalue==Empty) && nv_isattr(np,NV_NOFREE))
		{
			flags = ARRAY_TREE;
			nv_offattr(np,NV_NOFREE);
		}
		if(np->nvalue==Empty)
			np->nvalue = NULL;
		if(nv_hasdisc(np,&array_disc) || (nv_type(np) && nv_isvtree(np)))
		{
			ap->header.table = dtopen(&_Nvdisc,Dtoset);
			mp = nv_search("0", ap->header.table,NV_ADD);
			if(mp && nv_isnull(mp))
			{
				Namfun_t *fp;
				ap->val[0] = mp;
				array_setbit(ap->bits,0,ARRAY_CHILD);
				for(fp=np->nvfun; fp && !fp->disc->readf; fp=fp->next);
				if(fp && fp->disc && fp->disc->readf)
					(*fp->disc->readf)(mp,NULL,0,fp);
				i++;
			}
		}
		else if(ap->val[0] = np->nvalue)
		{
			i++;
			/* the scalar value was moved into element 0, so translate its NV_NOFREE bit to ARRAY_NOFREE */
			if(nv_isattr(np,NV_NOFREE))
				array_setbit(ap->bits,0,ARRAY_NOFREE);
			nv_offattr(np,NV_NOFREE);
		}
		else if(nv_isattr(np,NV_INTEGER) && !nv_isnull(np) && maxi>0)
			i++;	/* for subscript 0, nv_putsub() counts the element itself */
		ap->header.nelem = (int)i;
		ap->header.flags = flags;
		ap->header.hdr.disc = &array_disc;
		nv_disc(np,(Namfun_t*)ap, NV_FIRST);
		nv_onattr(np,NV_ARRAY);
		if(mp)
		{
			array_copytree(np,mp);
			ap->header.hdr.namflags &= ~NAMFUN_NOFREE;
		}
	}
	for(;i < newsize;i++)
		ap->val[i] = NULL;
	return ap;
}

int nv_atypeindex(Namval_t *np, const char *tname)
{
	Namval_t	*tp;
	size_t		n = strlen(tname)-1;
	sfprintf(sh.strbuf,"%s.%.*s",NV_CLASS,n,tname);
	tp = nv_open(sh_struse(sh.strbuf), sh.var_tree, NV_NOADD|NV_VARNAME|NV_NOFAIL);
	if(tp)
	{
		struct index_array *ap = (struct index_array*)nv_arrayptr(np);
		if(!nv_hasdisc(tp,&ENUM_disc))
		{
			errormsg(SH_DICT,ERROR_exit(1),e_notenum,tp->nvname);
			UNREACHABLE();
		}
		if(!ap)
			ap = array_grow(np,ap,1);
		ap->xp = sh_calloc(NV_MINSZ,1);
		np = nv_namptr(ap->xp,0);
		np->nvname = tp->nvname;
		nv_onattr(np,NV_MINIMAL);
		nv_clone(tp,np,NV_NOFREE);
		nv_offattr(np,NV_RDONLY);
		return 1;
	}
	errormsg(SH_DICT,ERROR_exit(1),e_unknowntype, n,tname);
	UNREACHABLE();
}

Namarr_t *nv_arrayptr(Namval_t *np)
{
	if(nv_isattr(np,NV_ARRAY))
		return (Namarr_t*)nv_hasdisc(np, &array_disc);
	return NULL;
}

/*
 * Verify that argument is an indexed array and convert to associative,
 * freeing relevant storage
 */
static Namarr_t *nv_changearray(Namval_t *np, void *(*fun)(Namval_t*,const char*,nvflag_t))
{
	Namarr_t *ap;
	char numbuff[NUMSIZE+1];
	int dot, digit, n;
	void **vpp;	/* pointer to value pointer */
	struct index_array *save_ap;
	char *string_index=&numbuff[NUMSIZE];
	numbuff[NUMSIZE]='\0';

	if(!fun || !(ap = nv_arrayptr(np)) || is_associative(ap))
		return NULL;

	nv_stack(np,&ap->hdr);
	save_ap = (struct index_array*)nv_stack(np,NULL);
	ap = (Namarr_t*)((*fun)(np, NULL, NV_AINIT));
	ap->nelem = 0;
	ap->flags = 0;
	ap->fun = fun;
	nv_onattr(np,NV_ARRAY);

	for(dot = 0; dot < save_ap->maxi; dot++)
	{
		if(save_ap->val[dot])
		{
			if ((digit = dot)== 0)
				*--string_index = '0';
			else while( n = digit )
			{
				digit /= 10;
				*--string_index = (char)('0' + (n-10*digit));
			}
			if(array_isbit(save_ap->bits,dot,ARRAY_CHILD))
			{
				/*
				 * Move a nested array or compound element node to the
				 * associative array's table instead of copying its node
				 * pointer into the element's scalar value.
				 */
				Namval_t *mp = (Namval_t*)save_ap->val[dot];
				if(save_ap->header.table)
					dtdelete(save_ap->header.table, mp);
				mp->nvmeta = np;
				dtinsert(ap->table, mp);
				ap->nelem++;
			}
			else
			{
				nv_putsub(np, string_index, 0, ARRAY_ADD);
				vpp = (void**)((*ap->fun)(np,NULL,0));
				*vpp = save_ap->val[dot];
				if(array_isbit(save_ap->bits,dot,ARRAY_NOFREE))
				{
					Namval_t *mp = (Namval_t*)((*ap->fun)(np,NULL,NV_ACURRENT));
					nv_onattr(mp,NV_NOFREE);
				}
			}
			save_ap->val[dot] = NULL;
		}
		string_index = &numbuff[NUMSIZE];
	}
	if(save_ap->header.table)
		dtclose(save_ap->header.table);
	free(save_ap);
	return ap;
}

/*
 * set the associative array processing method for node <np> to <fun>
 * The array pointer is returned if successful.
 */
Namarr_t *nv_setarray(Namval_t *np, void *(*fun)(Namval_t*,const char*,nvflag_t))
{
	Namarr_t	*ap;
	char		*value = NULL;
	Namfun_t	*fp;
	int		flags = 0;
	if(fun && (ap = nv_arrayptr(np)))
	{
		/*
		 * if it's already an indexed array, convert to
		 * associative structure
		 */
		if(!is_associative(ap))
			ap = nv_changearray(np, fun);
		return ap;
	}
	if(nv_isnull(np) && nv_isattr(np,NV_NOFREE))
	{
		flags = ARRAY_TREE;
		nv_offattr(np,NV_NOFREE);
	}
	if(!(fp=nv_isvtree(np)))
		value = nv_getval(np);
	if(fun && !ap && (ap = (Namarr_t*)((*fun)(np, NULL, NV_AINIT))))
	{
		/* check for preexisting initialization and save */
		ap->flags = flags;
		ap->fun = fun;
		nv_onattr(np,NV_ARRAY);
		if(fp || (value && value!=Empty))
		{
			nv_putsub(np, "0", 0, ARRAY_ADD);
			if(value)
			{
				/* nv_putval() may clear the node's NV_NOFREE attribute, so save it first */
				nvflag_t oldnofree = nv_isattr(np,NV_NOFREE);
				void *oldvalue = np->nvalue;
				nv_putval(np, value, 0);
				if(oldvalue && oldvalue!=Empty && oldvalue!=AltEmpty && !oldnofree)
					free(oldvalue);
			}
			else
			{
				Namval_t *mp = (Namval_t*)((*fun)(np,NULL,NV_ACURRENT));
				array_copytree(np,mp);
			}
		}
		return ap;
	}
	return NULL;
}

/*
 * move parent subscript into child
 */
Namval_t *nv_arraychild(Namval_t *np, Namval_t *nq, int c)
{
	Namfun_t		*fp;
	Namarr_t		*ap = nv_arrayptr(np);
	void			**vpp;	/* pointer to value pointer */
	void			*oldvalue;
	void			*scalar;
	Namval_t		*tp;
	int			drop = (c > 0xFF);	/* replace the element and discard its scalar value */
	if(!nq)
		return ap ? array_find(np,ap, ARRAY_LOOKUP) : NULL;
	if(drop)
		c = 0;
	if(!ap)
	{
		nv_putsub(np, NULL, 0, ARRAY_FILL);
		ap = nv_arrayptr(np);
	}
	if(!(vpp = array_getup(np,ap,0)))
		return NULL;
	oldvalue = np->nvalue;
	scalar = *vpp;
	np->nvalue = scalar;
	if((tp=nv_type(np)) || c)
	{
		/* Release any old nested array value before replacing the node. */
		if(nv_isarray(nq))
		{
			array_scanprep(nq);
			nv_unset(nq,NV_RDONLY);
		}
		ap->flags |= ARRAY_NOCLONE;
		nq->nvmeta = np;
		if(c=='t')
			nv_clone(tp,nq, 0);
		else
			nv_clone(np, nq, NV_NODISC);
		nv_offattr(nq,NV_ARRAY);
		ap->flags &= ~ARRAY_NOCLONE;
	}
	np->nvalue = oldvalue;
	nq->nvmeta = np;
	if((fp=nq->nvfun) && fp->disc && fp->disc->setdisc && (fp = nv_disc(nq,fp,NV_POP)) && !(fp->namflags & NAMFUN_NOFREE))
		free(fp);
	if(!ap->fun)
	{
		struct index_array *aq = (struct index_array*)ap;
		int waschild = array_isbit(aq->bits,aq->cur,ARRAY_CHILD);
		array_setbit(aq->bits,aq->cur,ARRAY_CHILD);
		if(c=='.' && !nq->nvalue)
			ap->nelem++;
		*vpp = nq;
		if(c=='.' && nq->nvalue == scalar)
			nq->nvalue = NULL;
		/* a scalar value replaced by an array or compound child is no longer needed */
		if((drop || c=='.') && !waschild && scalar && scalar!=Empty && scalar!=AltEmpty && scalar!=nq->nvalue)
			free(scalar);
	}
	if(c=='.')
		nv_setvtree(nq);
	return nq;
}

/*
 * This routine sets subscript of <np> to the next element, if any.
 * The return value is zero, if there are no more elements
 * Otherwise, 1 is returned.
 */
int nv_nextsub(Namval_t *np)
{
	struct index_array	*ap = (struct index_array*)nv_arrayptr(np);
	size_t			dot;
	struct index_array	*aq = NULL, *ar = NULL;
#if SHOPT_FIXEDARRAY
	struct fixed_array	*fp;
#endif /* SHOPT_FIXEDARRAY */
	if(!ap || !(ap->header.flags&ARRAY_SCAN))
		return 0;
	if(is_associative(ap))
	{
		if((*ap->header.fun)(np,NULL,NV_ANEXT))
			return 1;
		ap->header.flags &= ~(ARRAY_SCAN|ARRAY_NOCHILD);
		return 0;
	}
#if SHOPT_FIXEDARRAY
	else if(fp = (struct fixed_array*)ap->header.fixed)
	{
		if(ap->header.flags&ARRAY_FIXED)
		{
			while(++fp->curi < fp->nelem)
			{
				nv_putsub(np,NULL,(int)fp->curi,ARRAY_FIXED|ARRAY_SCAN);
				if(fp->ptr && *(((char**)fp->data)+fp->curi))
					return 1;
			}
			ap->header.flags &= ~ARRAY_FIXED;
			return 0;
		}
		dot = fp->dim;
		if((fp->cur[dot]+1) < fp->max[dot])
		{
			fp->cur[dot]++;
			for(fp->curi=0,dot=0; dot < fp->ndim; dot++)
				fp->curi +=  fp->incr[dot]*fp->cur[dot];
			return 1;
		}
		if(fp->level)
		{
			dot= --fp->dim;
			while((dot+1) < fp->ndim)
				fp->cur[++dot] = 0;
			fp->level--;
			fp->curi = 0;
		}
		else
		ap->header.flags &= ~(ARRAY_SCAN|ARRAY_NOCHILD);
		return 0;
	}
#endif /* SHOPT_FIXEDARRAY */
	if(!(ap->header.flags&ARRAY_NOSCOPE))
		ar = (struct index_array*)ap->header.scope;
	for(dot=(size_t)ap->cur+1; dot < (size_t)ap->maxi; dot++)
	{
		aq = ap;
		if(!ap->val[dot] && !(ap->header.flags&ARRAY_NOSCOPE))
		{
			if(!(aq=ar) || dot>=(size_t)aq->maxi)
				continue;
		}
		if(aq->val[dot]==Empty && array_elem(&aq->header) < nv_aimax(np)+1)
		{
			ap->cur = (ssize_t)dot;
			if(nv_getval(np)==Empty)
				continue;
		}
		if(aq->val[dot])
		{
			ap->cur = (ssize_t)dot;
			if(array_isbit(aq->bits, dot,ARRAY_CHILD))
			{
				Namval_t *mp = aq->val[dot];
				if((aq->header.flags&ARRAY_NOCHILD) && nv_isvtree(mp) && !mp->nvfun->dsize)
					continue;
				if(nv_isarray(mp))
					nv_putsub(mp,NULL,0,ARRAY_SCAN);
			}
			return 1;
		}
	}
	ap->header.flags &= ~(ARRAY_SCAN|ARRAY_NOCHILD);
	ap->cur = 0;
	return 0;
}

/*
 * Set an array subscript for node <np> given the subscript <sp>
 * An array is created if necessary.
 * <size> is the subscript.
 * <flags> may contain zero or more symbolic constants (bit flags)
 *    ARRAY_SCAN, ARRAY_UNDEF, ARRAY_ADD
 * The node pointer is returned which can be NULL if <np> is
 * not already an array and the ARRAY_ADD bit of <flags> is not set.
 * ARRAY_FILL sets the specified subscript to the empty string when
 * ARRAY_ADD is specified and there is no value, or sets all
 * the elements up to the number specified if ARRAY_ADD is not specified
 */
Namval_t *nv_putsub(Namval_t *np,char *sp,int size,int flags)
{
	struct index_array *ap = (struct index_array*)nv_arrayptr(np);
#if SHOPT_FIXEDARRAY
	struct fixed_array	*fp;
	if(!ap || (!ap->header.fixed && !ap->header.fun))
#else
	if(!ap || !ap->header.fun)
#endif /* SHOPT_FIXEDARRAY */
	{
		intmax_t sub = size;
		if(sp && sp!=Empty)
		{
			char *dp = NULL;
			Sfdouble_t num = 0;
			int arith = 0;
			if(ap && ap->xp)
			{
				/* if sp is either the empty string or all digits, dp will point to the terminating 0 byte */
				dp = sp;
				while (*dp >= '0' && *dp <= '9')
					dp++;
			}
			if(dp && !(*sp != '\0' && *dp == '\0'))
			{
				/* all-digits array subscript */
				Namval_t *mp = nv_namptr(ap->xp,0);
				nv_putval(mp, sp,0);
				num = nv_getnum(mp);
			}
			else
			{
				Dt_t *root = sh.last_root;
				num = sh_arith((char*)sp);
				arith = 1;
				sh.nv_putsub_already_called_sh_arith = 1;  /* tell nv_create() to avoid double arith eval */
				sh.last_root = root;
			}
			/*
			 * To avoid potential UB, check the range before converting to integer.
			 * A negative value is only valid as an offset from the end of the array.
			 */
			if(!(num >= -(Sfdouble_t)ARRAY_MAX-1 && num <= (Sfdouble_t)ARRAY_MAX))
			{
				errormsg(SH_DICT,ERROR_exit(1),e_subscript, nv_name(np));
				UNREACHABLE();
			}
			sub = (intmax_t)num;
			if(arith)
				sh.nv_putsub_idx = (int)sub;
		}
		if(sub < 0 && ap)
			sub += array_maxindex(np);
		if(sub < 0 || sub > ARRAY_MAX)
		{
			errormsg(SH_DICT,ERROR_exit(1),e_subscript, nv_name(np));
			UNREACHABLE();
		}
		size = (int)sub;
		if(!ap || size>=ap->maxi)
		{
			if(size==0 && !(flags&ARRAY_FILL))
				return NULL;
			if(sh.subshell)
				sh_assignok(np,1);
			ap = array_grow(np, ap,size);
		}
		ap->header.flags &= ~ARRAY_UNDEF;
		ap->header.flags |= (flags&(ARRAY_SCAN|ARRAY_NOCHILD|ARRAY_UNDEF|ARRAY_NOSCOPE));
		ap->cur = size;
		if((flags&ARRAY_SCAN) && (ap->cur--,!nv_nextsub(np)))
			np = NULL;
		if(flags&(ARRAY_FILL|ARRAY_ADD))
		{
			if(!(flags&ARRAY_ADD))
			{
				ssize_t n;
				if(flags&ARRAY_SETSUB)
				{
					for(n=0; n <= ap->maxi; n++)
						ap->val[n] = NULL;
					ap->header.nelem = 0;
				}
				for(n=0; n <= size; n++)
				{
					if(!ap->val[n])
					{
						ap->val[n] = Empty;
						if(!array_covered(ap))
							ap->header.nelem++;
					}
				}
			}
			else if(!(sp = ap->val[size]) || sp==Empty)
			{
				if(sh.subshell)
					sh_assignok(np,1);
				if(ap->header.flags&ARRAY_TREE)
				{
					char *cp;
					Namval_t *mp;
					if(!ap->header.table)
						ap->header.table = dtopen(&_Nvdisc,Dtoset);
					sfprintf(sh.strbuf,"%jd",(intmax_t)ap->cur);
					cp = sh_struse(sh.strbuf);
					mp = nv_search(cp, ap->header.table, NV_ADD);
					mp->nvmeta = np;
					nv_arraychild(np,mp,0);
					nv_setvtree(mp);
				}
				else if(!sh.cond_expan)
					ap->val[size] = Empty;
				if(!sp && !array_covered(ap))
					ap->header.nelem++;
			}
		}
		else if(!(flags&ARRAY_SCAN))
		{
			ap->header.flags &= ~ARRAY_SCAN;
			if(array_isbit(ap->bits,size,ARRAY_CHILD))
				nv_putsub(ap->val[size],NULL,0,ARRAY_UNDEF);
			if(sp && !(flags&ARRAY_ADD) && !ap->val[size])
				np = NULL;
		}
		return (Namval_t*)np;
	}
#if SHOPT_FIXEDARRAY
	if(fp=(struct fixed_array*)ap->header.fixed)
	{
		if(!fp->data)
			return np;
		if(flags&ARRAY_UNDEF)
		{
			fp->dim = 0;
			fp->curi = 0;
			for(size=(int)fp->ndim;--size>=0;)
				fp->cur[size] = 0;
			if(flags&ARRAY_FIXED)
			{
				flags &= ~ARRAY_UNDEF;
				ap->header.nelem = (int)fp->nelem;
				ap->header.flags |= ARRAY_FIXED;
			}
			else
				ap->header.nelem = (int)fp->max[0];
		}
		else if(flags&ARRAY_FIXED)
		{
			fp->curi = size;
			for(fp->dim=0;size>0 && fp->dim<fp->ndim; fp->dim++)
			{
				fp->cur[fp->dim] = size/fp->incr[fp->dim];
				size -= fp->incr[fp->dim]*fp->cur[fp->dim];
			}
			while(fp->dim < fp->ndim)
				fp->cur[fp->dim++] = 0;
			fp->dim = (size_t)ap->header.nelem;
			ap->header.flags |= ARRAY_FIXED;
		}
		else if(fp->dim< fp->ndim)
		{
			if(size >= fp->max[fp->dim] || (size < 0))
			{
				errormsg(SH_DICT,ERROR_exit(1),e_subscript, nv_name(np));
				UNREACHABLE();
			}
			fp->curi += (size-fp->cur[fp->dim])*fp->incr[fp->dim];
			fp->cur[fp->dim] = size;
		}
	}
#endif /* SHOPT_FIXEDARRAY */
	ap->header.flags &= ~ARRAY_UNDEF;
	if(!(flags&ARRAY_FILL))
		ap->header.flags &= ~ARRAY_SCAN;
	ap->header.flags |= (flags&(ARRAY_SCAN|ARRAY_NOCHILD|ARRAY_UNDEF|ARRAY_NOSCOPE));
#if SHOPT_FIXEDARRAY
	if(fp)
		return np;
	else
#endif /* SHOPT_FIXEDARRAY */
	if(sp)
	{
		if(flags&ARRAY_SETSUB)
		{
			(*ap->header.fun)(np, sp, NV_ASETSUB);
			return np;
		}
		(*ap->header.fun)(np, sp, (flags&ARRAY_ADD)?NV_AADD:0);
		if(!(flags&(ARRAY_SCAN|ARRAY_ADD)) && !(*ap->header.fun)(np,NULL,NV_ACURRENT))
			np = NULL;
	}
	else if(flags&ARRAY_SCAN)
		(*ap->header.fun)(np,(char*)np,0);
	else if(flags&ARRAY_UNDEF)
		(*ap->header.fun)(np, "",0);
	if((flags&ARRAY_SCAN) && !nv_nextsub(np))
		np = NULL;
	return np;
}

#if SHOPT_FIXEDARRAY
ssize_t nv_arrfixed(Namval_t *np, Sfio_t *out, int flag, char *dim)
{
	Namarr_t		*ap =  nv_arrayptr(np);
	struct fixed_array	*fp = (struct fixed_array*)ap->fixed;
	size_t			n;
	if(flag)
	{
		if(out)
		{
			for(n=0; n < fp->dim; n++)
				sfprintf(out,"[%jd]",(intmax_t)fp->cur[n]);
		}
		if(dim)
			*dim = (char)fp->dim;
		return fp->curi;
	}
	if(out)
	{
		for(n=0; n < fp->ndim; n++)
			sfprintf(out,"[%jd]",(intmax_t)fp->max[n]);
	}
	fp->dim = 0;
	return fp->curi;
}

static void array_fixed_setdata(Namval_t *np,Namarr_t* ap,struct fixed_array* fp)
{
	ssize_t i_n;
	int n = ap->nelem;
	ap->nelem = 1;
	fp->size = fp->ptr?sizeof(void*):nv_datasize(np,NULL);
	ap->nelem = n;
	fp->data = (char*)sh_calloc((size_t)fp->nelem,fp->size);
	if(fp->ptr)
	{
		char **cp = (char**)fp->data;
		for(i_n=fp->nelem; i_n-->0;)
			*cp++ = Empty;
	}
}

static int array_fixed_init(Namval_t *np, char *sub, char *cp)
{
	Namarr_t		*ap;
	struct fixed_array	*fp;
	ssize_t			n=1,sz;
	char			*ep=cp;
	while(*ep=='[')
	{
		ep = nv_endsubscript(np,ep,0);
		n++;
	}
	if(*ep)
		return 0;
	sz = (ssize_t)sizeof(struct fixed_array)+ 3*n*(ssize_t)sizeof(ssize_t);
	ap = sh_newof(NULL,Namarr_t,1,(size_t)sz);
	ap->hdr.disc = &array_disc;
	ap->hdr.dsize = sizeof(Namarr_t)+(size_t)sz;
	ap->hdr.namflags &= ~NAMFUN_NOFREE;
	fp = (struct fixed_array*)(ap+1);
	ap->fixed = fp;
	fp->ndim = (size_t)n;
	fp->max = (ssize_t*)(fp+1);
	fp->incr = fp->max+n;
	fp->cur = fp->incr+n;
	fp->max[0] = (ssize_t)sh_arith((char*)sub);
	for(n=1,ep=cp;*ep=='['; ep=cp)
	{
		cp = nv_endsubscript(np,ep,0);
		cp[-1]=0;
		fp->max[n++] = sz = (ssize_t)sh_arith((char*)ep+1);
		if(sz<0)
		{
			free(ap);
			errormsg(SH_DICT,ERROR_exit(1),e_subscript, nv_name(np));
			UNREACHABLE();
		}
		cp[-1] = ']';
	}
	nv_disc(np,(Namfun_t*)ap, NV_FIRST);
	fp->ptr = !np->nvsize;
	nv_onattr(np,NV_ARRAY|(fp->ptr?0:NV_NOFREE));
	fp->incr[n=(ssize_t)fp->ndim-1] = 1;
	for(sz=1; --n>=0;)
		sz = fp->incr[n] = sz*fp->max[n+1];
	fp->nelem = sz*fp->max[0];
	ap->nelem = (int)fp->max[0];
	return 1;
}

static char *array_fixed(Namval_t *np, char *sub, char *cp)
{
	Namarr_t		*ap = nv_arrayptr(np);
	struct fixed_array	*fp = (struct fixed_array*)ap->fixed;
	char			*ep;
	ssize_t			size,n=0,sz;
	if(!fp->data)
		array_fixed_setdata(np,ap,fp);
	ap->flags &= ~ARRAY_UNDEF;
	if(ap->flags&ARRAY_FIXED)
	{
		ap->flags &= ~ARRAY_FIXED;
		n = (ssize_t)fp->dim;
		sz = fp->curi;
		if(*sub==0)
			goto skip;
	}
	else
		fp->curi = 0;
	size = (ssize_t)sh_arith((char*)sub);
	fp->cur[n] = size;
	if(size >= fp->max[n] || (size < 0))
	{
		errormsg(SH_DICT,ERROR_exit(1),e_subscript, nv_name(np));
		UNREACHABLE();
	}
	*cp++ = ']';
	sz = fp->curi + fp->cur[n]*fp->incr[n];
	for(n++,ep=cp;*ep=='['; ep=cp,n++)
	{
		if(n >= (ssize_t)fp->ndim)
		{
			errormsg(SH_DICT,ERROR_exit(1),e_subscript, nv_name(np));
			UNREACHABLE();
		}
		cp = nv_endsubscript(np,ep,0);
		cp[-1]=0;
		size = (ssize_t)sh_arith((char*)ep+1);
		if(size >= fp->max[n] || (size < 0))
		{
			errormsg(SH_DICT,ERROR_exit(1),e_subscript, nv_name(np));
			UNREACHABLE();
		}
		fp->cur[n] = size;
		cp[-1] = ']';
		sz += fp->cur[n]*fp->incr[n];
	}
skip:
	fp->dim = (size_t)n;
	ap->nelem = (int)fp->max[n];
	while(n < (ssize_t)fp->ndim)
		fp->cur[n++] = 0;
	fp->curi = sz;
	return cp-1;
}
#endif /* SHOPT_FIXEDARRAY */

/*
 * process an array subscript for node <np> given the subscript <cp>
 * returns pointer to character after the subscript
 */
char *nv_endsubscript(Namval_t *np, char *cp, nvflag_t mode)
{
	int quoted=0;
	char c;
	ptrdiff_t count=1;
	char *sp = cp+1;
	assert(*cp=='[');
	/* first find matching ']' */
	while(count>0 && (c= *++cp))
	{
		if(c=='\\')
		{
			quoted=1;
			cp++;
		}
		else if(c=='[')
			count++;
		else if(c==']')
			count--;
	}
	*cp = 0;
	if(quoted)
	{
		/* strip escape characters */
		count = stktell(sh.stk);
		sfwrite(sh.stk,sp,1+(size_t)(cp-sp));
		sh_trim(sp=stkptr(sh.stk,count));
	}
	if(mode && np)
	{
		Namarr_t *ap = nv_arrayptr(np);
		/* Block an attempt to alter a readonly array via subscript assignment or by appending the array.
		   However instances of type variables must be allowed. This exception is observed when np->nvflag
		   has NV_BINARY and NV_LJUST set besides NV_RDONLY and NV_ARRAY. */
		if(nv_isattr(np,NV_RDONLY) && nv_isattr(np,NV_ARRAY) && mode&NV_ASSIGN && np->nvflag&(NV_BINARY|NV_LJUST)^(NV_BINARY|NV_LJUST))
		{
			errormsg(SH_DICT,ERROR_exit(1),e_readonly,nv_name(np));
			UNREACHABLE();
		}
#if SHOPT_FIXEDARRAY
		if((mode&NV_FARRAY) && !nv_isarray(np))
		{
			if(array_fixed_init(np,sp,cp+1))
			{
				*cp++ = c;
				return strchr(cp,0);
			}
		}
#endif /* SHOPT_FIXEDARRAY */
		if((mode&NV_ASSIGN) && (cp[1]=='=' || cp[1]=='+'))
			mode |= NV_ADD;
		else if(ap && cp[1]=='.' && (mode&NV_FARRAY))
			mode |= NV_ADD;
#if SHOPT_FIXEDARRAY
		if(ap && ap->fixed)
			cp = array_fixed(np,sp,cp);
		else
#endif /* SHOPT_FIXEDARRAY */
		nv_putsub(np, sp, 0, ((mode&NV_ADD)?ARRAY_ADD:0)|(cp[1]&&(mode&NV_ADD)?ARRAY_FILL:mode&ARRAY_FILL));
	}
	if(quoted)
		stkseek(sh.stk,count);
	*cp++ = c;
	return cp;
}


Namval_t *nv_opensub(Namval_t* np)
{
	struct index_array *ap = (struct index_array*)nv_arrayptr(np);
#if SHOPT_FIXEDARRAY
	struct fixed_array *fp;
#endif /* SHOPT_FIXEDARRAY */
	if(ap)
	{
		if(is_associative(ap))
			return (Namval_t*)((*ap->header.fun)(np,NULL,NV_ACURRENT));
#if SHOPT_FIXEDARRAY
		else if(!(fp=(struct fixed_array*)ap->header.fixed) && array_isbit(ap->bits,ap->cur,ARRAY_CHILD))
#else
		else if(array_isbit(ap->bits,ap->cur,ARRAY_CHILD))
#endif /* SHOPT_FIXEDARRAY */
		{
			return ap->val[ap->cur];
		}
#if SHOPT_FIXEDARRAY
		else if(fp)
		{
			size_t n = fp->dim;
			if((fp->dim+1) < fp->ndim)
			{
				fp->dim++;
				if(ap->header.flags&ARRAY_SCAN)
				{
					while(++n < fp->ndim)
						fp->cur[n] = 0;
					fp->level++;
				}
				return np;
			}
		}
#endif /* SHOPT_FIXEDARRAY */
	}
	return NULL;
}

char	*nv_getsub(Namval_t* np)
{
	static char numbuff[NUMSIZE+1];
	struct index_array *ap;
	ssize_t dot, n;
	char *cp = &numbuff[NUMSIZE];
	if(!np || !(ap = (struct index_array*)nv_arrayptr(np)))
		return NULL;
	if(is_associative(ap))
		return (char*)((*ap->header.fun)(np,NULL,NV_ANAME));
#if SHOPT_FIXEDARRAY
	if(ap->header.fixed)
	{
		ssize_t sub = ((struct fixed_array*)ap->header.fixed)->curi;
		if(sub==0)
			*--cp = '0';
		else while(n=sub)
		{
			sub /= 10;
			*--cp = (char)('0' + (n-10*sub));
		}
		return cp;
	}
#endif /* SHOPT_FIXEDARRAY */
	if(ap->xp)
	{	/* enum subscript */
		np = nv_namptr(ap->xp,0);
		if(!np->nvalue)
			np->nvalue = sh_malloc(sizeof(uint16_t));
		*((uint16_t*)np->nvalue) = (uint16_t)ap->cur;
		return nv_getval(np);
	}
	if((dot = ap->cur)==0)
		*--cp = '0';
	else while(n=dot)
	{
		dot /= 10;
		*--cp = (char)('0' + (n-10*dot));
	}
	return cp;
}

/*
 * If <np> is an indexed array node, the current subscript index
 * returned, otherwise returns -1
 */
int nv_aindex(Namval_t* np)
{
	Namarr_t *ap = nv_arrayptr(np);
	if(!ap)
		return 0;
	else if(is_associative(ap))
		return -1;
#if SHOPT_FIXEDARRAY
	else if(ap->fixed)
		return -1;
#endif /* SHOPT_FIXEDARRAY */
	return (int)((struct index_array*)(ap))->cur;
}

ssize_t nv_aimax(Namval_t* np)
{
	struct index_array *ap = (struct index_array*)nv_arrayptr(np);
	ssize_t sub = -1;
#if SHOPT_FIXEDARRAY
	if(!ap || is_associative(&ap->header) || ap->header.fixed)
#else
	if(!ap || is_associative(&ap->header))
#endif /* SHOPT_FIXEDARRAY */
		return -1;
	sub = ap->maxi;
	while(--sub>0 && !ap->val[sub]);
	return sub;
}

/*
 *  This is the default implementation for associative arrays
 */
void *nv_associative(Namval_t *np,const char *sp,nvflag_t mode)
{
	struct assoc_array *ap = (struct assoc_array*)nv_arrayptr(np);
	Namarr_t *dp;
	nvflag_t type;
	switch(mode)
	{
	    case NV_AINIT:
		ap = (struct assoc_array*)sh_calloc(1,sizeof(struct assoc_array));
		ap->header.table = dtopen(&_Nvdisc,Dtoset);
		ap->cur = NULL;
		ap->pos = NULL;
		ap->header.hdr.disc = &array_disc;
		nv_disc(np,(Namfun_t*)ap, NV_FIRST);
		ap->header.hdr.dsize = sizeof(struct assoc_array);
		ap->header.hdr.namflags &= ~NAMFUN_NOFREE;
		return ap;
	    case NV_ADELETE:
		if(ap->cur)
		{
			nvflag_t	delflags = 0;
			if(!nv_isattr(ap->cur,NV_NOCOUNT)
			&& (!ap->header.scope || (Dt_t*)ap->header.scope==ap->header.table || !nv_search(ap->cur->nvname,(Dt_t*)ap->header.scope,0)))
				ap->header.nelem--;
			/*
			 * A nested indexed array's own storage is not freed by
			 * nv_delete(), so unset it first, with a full scan.
			 */
			if(nv_isarray(ap->cur) && (dp=nv_arrayptr(ap->cur)) && !array_assoc(dp) && !dp->scope)
				array_scanprep(ap->cur);
			/*
			 * An element created in the current virtual subshell does not
			 * exist in the parent, so its saved copy does not need to be
			 * restored. Discard it and free the live node. Clear NV_NOFREE
			 * too so the element's scalar value is freed; an empty saved
			 * copy cannot own that value.
			 */
			if(sh.subshell && !sh.subshare && sh_issavednew(ap->cur))
			{
				delflags = NV_TABLE;
				nv_offattr(ap->cur,NV_NOFREE);
			}
			nv_unset(ap->cur,NV_RDONLY);
			free_vdisc(ap->cur);
			if(delflags)
				nv_freearray(ap->cur);
			nv_delete(ap->cur,ap->header.table,delflags);
			ap->cur = NULL;
		}
		return ap;
	    case NV_AFREE:
		ap->pos = NULL;
		if(ap->header.scope)
		{
			Dt_t *scopetable;
			if((Dt_t*)ap->header.scope==ap->header.table)
			{
				scopetable = ap->header.table;
				ap->header.table = dtview(scopetable,NULL);
			}
			else
			{
				/*
				 * A scan can end while NV_ANEXT() has temporarily pointed
				 * the scope at the parent table and left the private scope
				 * in ap->header.table. Free the private scope, not the
				 * parent.
				 */
				scopetable = ap->header.table;
				ap->header.table = (Dt_t*)ap->header.scope;
				dtview(scopetable,NULL);
			}
			ap->header.scope = NULL;
			if(sh.subshell && !sh.subshare)
				nv_deferfree(scopetable);	/* subshell-owned; free at a safe point */
			else
				free_deferred_table(scopetable);
		}
		else
		{
			/* Delete and free all remaining elements; dtclose() below does not free them. */
			if(ap->header.table)
			{
				if(sh.nv_restore>1)
					nv_deferfree(ap->header.table);
				else
				{
					Namval_t	*mp;
					int		newarray = sh.subshell && !sh.subshare && sh_issavednewarray(np);
					while((mp = (Namval_t*)dtfirst(ap->header.table)))
					{
						/*
						 * The whole array is being freed, so any saved copy of
						 * an element is unnecessary: the parent array's own saved
						 * copy (if any) restores it, and any element link would
						 * otherwise keep the node alive after its table is gone.
						 */
						if(sh.subshell && !sh.subshare && newarray && sh_issavednew(mp))
							nv_offattr(mp,NV_NOFREE);
						/*
						 * A nested indexed array's own storage is not freed by
						 * nv_delete(), so unset it first, with a full scan.
						 */
						if(nv_isarray(mp) && (dp=nv_arrayptr(mp)) && !array_assoc(dp) && !dp->scope)
							array_scanprep(mp);
						nv_unset(mp,NV_RDONLY);
						free_vdisc(mp);
						nv_freearray(mp);
						nv_delete(mp,ap->header.table,NV_TABLE);
					}
					ap->header.nelem = 0;
					dtclose(ap->header.table);
				}
				ap->header.table = NULL;
			}
		}
		return ap;
	    case NV_ANEXT:
		if(!ap->pos)
		{
			if((ap->header.flags&ARRAY_NOSCOPE) && ap->header.scope && dtvnext(ap->header.table))
			{
				ap->header.scope = dtvnext(ap->header.table);
				ap->header.table->view = NULL;
			}
			if(!(ap->pos=ap->cur))
				ap->pos = (Namval_t*)dtfirst(ap->header.table);
		}
		else
			ap->pos = ap->nextpos;
		for(;ap->cur=ap->pos; ap->pos=ap->nextpos)
		{
			ap->nextpos = (Namval_t*)dtnext(ap->header.table,ap->pos);
			if(!nv_isnull(ap->cur))
			{
				if((ap->header.flags&ARRAY_NOCHILD) && nv_isattr(ap->cur,NV_CHILD))
					continue;
				return ap;
			}
		}
		if((ap->header.flags&ARRAY_NOSCOPE) && ap->header.scope && !dtvnext(ap->header.table))
		{
			ap->header.table->view = (Dt_t*)ap->header.scope;
			ap->header.scope = ap->header.table;
		}
		return NULL;
	    case NV_ASETSUB:
		ap->cur = (Namval_t*)sp;
		return ap->cur;
	    case NV_ACURRENT:
		if(ap->cur)
			ap->cur->nvmeta = np;
		return ap->cur;
	    case NV_ANAME:
		if(ap->cur)
		{
			if(!sh.instance && nv_isnull(ap->cur))
				return NULL;
			return ap->cur->nvname;
		}
		return NULL;
	    default:
		if(sp)
		{
			Namval_t *mp = NULL;
			ap->cur = NULL;
			if(sp==(char*)np)
				return NULL;
			type = nv_isattr(np,NV_PUBLIC&~(NV_ARRAY|NV_CHILD|NV_MINIMAL));
			if(mode)
				mode = NV_ADD|NV_NOSCOPE;
			else if(ap->header.flags&ARRAY_NOSCOPE)
				mode = NV_NOSCOPE;
			if(*sp==0 && sh_isoption(SH_XTRACE) && (mode&NV_ADD))
				errormsg(SH_DICT,ERROR_warn(0),"adding empty subscript");
			if(sh.subshell && (mp=nv_search(sp,ap->header.table,0)) && nv_isnull(mp))
				ap->cur = mp;
			if((mp || (mp=nv_search(sp,ap->header.table,mode))) && nv_isnull(mp) && (mode&NV_ADD))
			{
				nv_onattr(mp,type);
				mp->nvmeta = np;
				if((mode&NV_ADD) && nv_type(np))
					nv_arraychild(np,mp,0);
				if(sh.subshell)
					sh_assignok(np,1);
				/*
				 * For enum types (NV_UINT16 with discipline ENUM_disc), nelem should not
				 * increase or 'unset' will fail to completely unset such an array.
				 */
				if((!ap->header.scope || !nv_search(sp,dtvnext(ap->header.table),0))
				&& !(type==NV_UINT16 && nv_hasdisc(np, &ENUM_disc)))
				{
					ap->header.nelem++;
					nv_offattr(mp,NV_NOCOUNT);
				}
				if(nv_isnull(mp))
				{
					if(ap->header.flags&ARRAY_TREE)
						nv_setvtree(mp);
					if(!sh.cond_expan)
						mp->nvalue = Empty;
				}
			}
			else if(ap->header.flags&ARRAY_SCAN)
			{
				Namval_t fake;
				fake.nvname = (char*)sp;
				ap->pos = mp = (Namval_t*)dtprev(ap->header.table,&fake);
				ap->nextpos = (Namval_t*)dtnext(ap->header.table,mp);
			}
			else if(!mp && *sp && mode==0)
			{
				/* a lookup creates an uncounted placeholder element */
				mp = nv_search(sp,ap->header.table,NV_ADD|NV_NOSCOPE);
				nv_onattr(mp,NV_NOCOUNT);
			}
			np = mp;
			if(ap->pos && ap->pos==np)
				ap->header.flags |= ARRAY_SCAN;
			else if(!(ap->header.flags&ARRAY_SCAN))
				ap->pos = NULL;
			ap->cur = np;
		}
		if(ap->cur)
			return &ap->cur->nvalue;
		else
			return &ap->cur;
	}
}

/*
 * Assign values to an array
 */
void nv_setvec(Namval_t *np,int append,int argc,char *argv[])
{
	ssize_t arg0=0;
	struct index_array *ap=NULL,*aq;
	if(nv_isarray(np))
	{
		ap = (struct index_array*)nv_arrayptr(np);
		if(ap && is_associative(ap))
		{
			errormsg(SH_DICT,ERROR_exit(1),"cannot append indexed array to associative array %s",nv_name(np));
			UNREACHABLE();
		}
	}
	if(append)
	{
		if(ap)
		{
			if(!(aq = (struct index_array*)ap->header.scope))
				aq = ap;
			arg0 = ap->maxi;
			while(--arg0>0 && !ap->val[arg0] && !aq->val[arg0]);
			arg0++;
		}
		else
		{
			nv_offattr(np,NV_ARRAY);
			if(!nv_isnull(np) && np->nvalue!=Empty)
				arg0=1;
		}
	}
	while(--argc >= 0)
	{
		nv_putsub(np,NULL,(int)(argc+arg0),ARRAY_FILL|ARRAY_ADD);
		nv_putval(np,argv[argc],0);
	}
}
