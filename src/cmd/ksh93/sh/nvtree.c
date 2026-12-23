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
 * code for tree nodes and name walking
 *
 *   David Korn
 *   AT&T Labs
 *
 */

#include	"FEATURE/options"
#include	"defs.h"
#include	"name.h"
#include	"argnod.h"
#include	"lexstates.h"

struct nvdir
{
	Dt_t		*root;
	Namval_t	*hp;
	Namval_t	*table;
	Namval_t	*otable;
	Namval_t	*(*nextnode)(Namval_t*,Dt_t*,Namfun_t*);
	Namfun_t	*fun;
	struct nvdir	*prev;
	size_t		len;
	char		*data;
};

int		nv_indent;
char *nv_getvtree(Namval_t*, Namfun_t *);
static void put_tree(Namval_t*, const char*, nvflag_t,Namfun_t*);
static char *walk_tree(Namval_t*, Namval_t*, nvflag_t);

static int read_tree(Namval_t* np, Sfio_t *iop, int n, Namfun_t *dp)
{
	Sfio_t	*sp;
	int	c;
	NOT_USED(dp);
	if(n>=0)
		return -1;
	while((c = sfgetc(iop)) && isblank(c));
	sfungetc(iop,c);
	sfputr(sh.strbuf,nv_name(np),'=');
	sp = sfopen(NULL,sh_struse(sh.strbuf),"s");
	sfstack(iop,sp);
	c=sh_eval(iop,SH_READEVAL);
	return c;
}

static Namval_t *create_tree(Namval_t *np,const char *name,nvflag_t flag,Namfun_t *dp)
{
	Namfun_t *fp=dp;
	fp->dsize = 0;
	while(fp=fp->next)
	{
		if(fp->disc && fp->disc->createf)
		{
			if(np=(*fp->disc->createf)(np,name,flag,fp))
				dp->last = fp->last;
			return np;
		}
	}
	return (flag&NV_NOADD) ? NULL : np;
}

static Namfun_t *clone_tree(Namval_t *np, Namval_t *mp, nvflag_t flags, Namfun_t *fp)
{
	Namfun_t	*dp;
	if ((flags&NV_MOVE) && (nv_type(np) || !(flags&NV_COMVAR)))
		return fp;
	dp = nv_clone_disc(fp,flags);
	if((flags&NV_COMVAR) && !(flags&NV_RAW))
	{
		Namfun_t	*tp;
		walk_tree(np,mp,flags);
		/* discard a tree discipline that walk_tree() added to <mp> */
		while((tp = nv_hasdisc(mp,fp->disc)) && tp!=fp && tp!=dp)
		{
			nv_disc(mp,tp,NV_POP);
			if(!(tp->namflags & NAMFUN_NOFREE))
				free(tp);
		}
		if((flags&NV_MOVE) && !(fp->namflags & NAMFUN_NOFREE))
			free(fp);
	}
	else if((flags&NV_MOVE) && !(fp->namflags & NAMFUN_NOFREE))
		free(fp);
	return dp;
}

static const Namdisc_t treedisc =
{
	.putval = put_tree,
	.getval = nv_getvtree,
	.createf = create_tree,
	.clonef = clone_tree,
	.readf = read_tree
};

static char *nextdot(const char *str)
{
	char *cp;
	int c;
	if(*str=='.')
		str++;
	for(cp=(char*)str;c= *cp; cp++)
	{
		if(c=='[')
		{
			cp = nv_endsubscript(NULL,(char*)cp,0);
			return *cp=='.'?cp:NULL;
		}
		if(c=='.')
			return cp;
	}
	return NULL;
}

static  Namfun_t *nextdisc(Namval_t *np)
{
	Namfun_t *fp;
	if(nv_isref(np))
		return NULL;
	for(fp=np->nvfun;fp;fp=fp->next)
	{
		if(fp && fp->disc && fp->disc->nextf)
			return fp;
	}
	return NULL;
}

void *nv_diropen(Namval_t *np, const char *name, int in_walk_tree)
{
	char *next, *last;
	int c;
	size_t len = strlen(name);
	struct nvdir *save, *dp;
	Namval_t *nq = NULL, fake;
	Namfun_t *nfp = NULL;
	dp = sh_calloc(1, sizeof(struct nvdir) + len + 1);
	dp->data = (char*)(dp+1);
	if(name[len-1]=='*' || name[len-1]=='@')
		len -= 1;
	name = memcpy(dp->data,name,len);
	dp->data[len] = 0;
	dp->len = len;
	dp->root = sh.last_root?sh.last_root:sh.var_tree;
	while(1)
	{
		/* Ignore a stale sh.last_table left over from searching another
		 * tree (e.g. .sh.type after 'typeset -T'): it would make
		 * nv_name() qualify the names found here with a wrong prefix. */
		if(sh.last_table && !in_walk_tree && nv_dict(sh.last_table)!=dp->root)
			sh.last_table = NULL;
		dp->table = sh.last_table;
		sh.last_table = NULL;
		if(*(last=(char*)name)==0)
			break;
		if(!(next=nextdot(last)))
			break;
		*next = 0;
		np = nv_open(name, dp->root, NV_NOFAIL);
		*next = '.';
		if(!np || !nv_istable(np))
			break;
		dp->root = nv_dict(np);
		name = next+1;
	}
	if(*name)
	{
		fake.nvname = (char*)name;
		if(dp->hp = (Namval_t*)dtprev(dp->root,&fake))
		{
			char *cp = nv_name(dp->hp);
			len = strlen(cp);
			if(strncmp(name,cp,len) || name[len]!='[')
				dp->hp = (Namval_t*)dtnext(dp->root,dp->hp);
			else
			{
				np = dp->hp;
				last = NULL;
			}
		}
		else
			dp->hp = (Namval_t*)dtfirst(dp->root);
	}
	else
		dp->hp = (Namval_t*)dtfirst(dp->root);
	while(1)
	{
		if(!last)
			next = NULL;
		else if(next= nextdot(last))
		{
			c = *next;
			*next = 0;
		}
		if(!np)
		{
			if(nfp && nfp->disc && nfp->disc->createf)
			{
				np =  (*nfp->disc->createf)(nq,last,0,nfp);
				if(*nfp->last == '[')
				{
					nv_endsubscript(np,nfp->last,NV_NOADD);
					if(nq = nv_opensub(np))
						np = nq;
				}
			}
			else
				np = nv_search(last,dp->root,0);
		}
		if(next)
			*next = (char)c;
		if(in_walk_tree && np==dp->hp && !next)
			dp->hp = (Namval_t*)dtnext(dp->root,dp->hp);
		if(np && ((nfp=nextdisc(np)) || nv_istable(np)))
		{
			save = sh_malloc(sizeof(struct nvdir));
			*save = *dp;
			dp->prev = save;
			if(nv_istable(np))
				dp->root = nv_dict(np);
			else
				dp->root = (Dt_t*)np;
			if(nfp)
			{
				dp->nextnode = nfp->disc->nextf;
				dp->table = np;
				dp->otable = sh.last_table;
				dp->fun = nfp;
				dp->hp = (*dp->nextnode)(np,NULL,nfp);
			}
			else
				dp->nextnode = NULL;
		}
		else
			break;
		if(!next || next[1]==0)
			break;
		last = next+1;
		nq = np;
		np = NULL;
	}
	return dp;
}


static Namval_t *nextnode(struct nvdir *dp)
{
	if(dp->nextnode)
		return (*dp->nextnode)(dp->hp,dp->root,dp->fun);
	if(dp->len && strncmp(dp->data, dp->hp->nvname, dp->len))
		return NULL;
	return (Namval_t*)dtnext(dp->root,dp->hp);
}

char *nv_dirnext(void *dir)
{
	struct nvdir *save, *dp = (struct nvdir*)dir;
	Namval_t *np, *last_table;
	char *cp;
	Namfun_t *nfp;
	Namval_t *nq;
	while(1)
	{
		while(np=dp->hp)
		{
			if(nv_isarray(np))
				nv_putsub(np,NULL, 0, ARRAY_UNDEF);
			dp->hp = nextnode(dp);
			if(nv_isnull(np) && !nv_isarray(np) && !nv_isattr(np,NV_INTEGER))
				continue;
			last_table = sh.last_table;
			sh.last_table = dp->table;
			cp = nv_name(np);
			if(dp->nextnode && !dp->hp && (nq = (Namval_t*)dp->table))
			{
				Namarr_t  *ap = nv_arrayptr(nq);
				if(ap && (ap->flags&ARRAY_SCAN) && nv_nextsub(nq))
					dp->hp = (*dp->nextnode)(np,NULL,dp->fun);
			}
			sh.last_table = last_table;
			if(!dp->len || strncmp(cp,dp->data,dp->len)==0)
			{
				if((nfp=nextdisc(np)) && (nfp->disc->getval||nfp->disc->getnum) && nv_isvtree(np) && strcmp(cp,dp->data))
					nfp = NULL;
				if(nfp || nv_istable(np))
				{
					Dt_t *root;
					size_t len;
					if(nv_istable(np))
						root = nv_dict(np);
					else
						root = (Dt_t*)np;
					/* check for recursive walk */
					for(save=dp; save;  save=save->prev)
					{
						if(save->root==root)
							break;
					}
					if(save)
						return cp;
					len = strlen(cp);
					save = sh_malloc(sizeof(struct nvdir) + len + 1);
					*save = *dp;
					dp->prev = save;
					dp->root = root;
					dp->len = len-1;
					dp->data = (char*)(save+1);
					memcpy(dp->data,cp,len+1);
					if(nfp && np->nvfun)
					{
						dp->nextnode = nfp->disc->nextf;
						dp->otable = dp->table;
						dp->table = np;
						dp->fun = nfp;
						dp->hp = (*dp->nextnode)(np,NULL,nfp);
					}
					else
						dp->nextnode = NULL;
				}
				return cp;
			}
		}
		if(!(save=dp->prev))
			break;
		*dp = *save;
		free(save);
	}
	return NULL;
}

void nv_dirclose(void *dir)
{
	struct nvdir *dp = (struct nvdir*)dir;
	if(dp->prev)
		nv_dirclose(dp->prev);
	free(dir);
}

/*
 * Discard a nested directory level pushed by the last nv_dirnext() call.
 * Used by walk_tree() when it moves and deletes a node whose children were
 * queued for traversal.
 */
static void dir_skipnested(void *dir)
{
	struct nvdir *dp = (struct nvdir*)dir;
	if(dp->prev && dp->data == (char*)(dp->prev + 1))
	{
		struct nvdir *save = dp->prev;
		*dp = *save;
		free(save);
	}
}

static void outtype(Namval_t *np, Namfun_t *fp, Sfio_t* out, const char *prefix)
{
	char *type = NULL;
	Namval_t *tp = fp->type;
	if(!tp && fp->disc && fp->disc->typef)
		tp = (*fp->disc->typef)(np,fp);
	for(fp=fp->next;fp;fp=fp->next)
	{
		if(fp->type || (fp->disc && fp->disc->typef &&(*fp->disc->typef)(np,fp)))
		{
			outtype(np,fp,out,prefix);
			break;
		}
	}
	if(prefix && *prefix=='t')
		type = "-T";
	else if(!prefix)
		type = "type";
	if(type)
	{
		char *cp=tp->nvname;
		if(cp=strrchr(cp,'.'))
			cp++;
		else
			cp = tp->nvname;
		sfprintf(out,"%s %s ",type,cp);
	}
}

/*
 * print the attributes of name value pair give by <np>
 */
void nv_attribute(Namval_t *np,Sfio_t *out,char *prefix,int noname)
{
	const Shtable_t *tp;
	char *cp;
	nvflag_t val,mask,attr;
	char *ip = NULL;
	Namfun_t *fp = NULL;
	Namval_t *typep = NULL;
#if SHOPT_FIXEDARRAY
	int fixed=0;
#endif /* SHOPT_FIXEDARRAY */
	for(fp=np->nvfun;fp;fp=fp->next)
	{
		if((typep=fp->type) || (fp->disc && fp->disc->typef && (typep=(*fp->disc->typef)(np,fp))))
			break;
	}
	if(np==typep)
	{
		fp = NULL;
		typep = NULL;
	}
	if(!fp  && !nv_isattr(np,~(NV_MINIMAL|NV_NOFREE)))
	{
		if(prefix && *prefix)
		{
			if(nv_isvtree(np))
				sfprintf(out,"%s -C ",prefix);
			else if((!np->nvalue||np->nvalue==Empty) && nv_isattr(np,~NV_NOFREE)==NV_MINIMAL && strcmp(np->nvname,"_"))
				sfputr(out,prefix,' ');
		}
		return;
	}

	if ((attr=nv_isattr(np,~NV_NOFREE)) || fp)
	{
		if((attr&(NV_NOPRINT|NV_INTEGER))==NV_NOPRINT)
			attr &= ~NV_NOPRINT;
		if(!attr && !fp)
			return;
		if(fp)
		{
			prefix = Empty;
			attr &= NV_RDONLY|NV_ARRAY;
			if(nv_isattr(np,NV_REF|NV_TAGGED)==(NV_REF|NV_TAGGED))
				attr |= (NV_REF|NV_TAGGED);
			if(typep)
			{
				char *str = typep->nvname;
				if(str = strrchr(str,'.'))
					str++;
				else
					str = typep->nvname;
				sfputr(out,str,' ');
				fp = NULL;
			}
		}
		else if(prefix && *prefix)
			sfputr(out,prefix,' ');
		for(tp = shtab_attributes; *tp->sh_name;tp++)
		{
			val = tp->sh_number;
			mask = val;
			if(fp && (val&NV_INTEGER))
				break;
			/*
			 * the following test is needed to prevent variables
			 * with E attribute from being given the F
			 * attribute as well
			*/
			if(val==NV_DOUBLE && (attr&(NV_EXPNOTE|NV_HEXFLOAT)))
				continue;
			if(val&NV_INTEGER)
				mask |= NV_DOUBLE;
			else if(val&NV_HOST)
				mask = NV_HOST;
			if((attr&mask)==val)
			{
				if(val==NV_ARRAY)
				{
					Namarr_t *ap = nv_arrayptr(np);
					char **xp = NULL;
					if(ap && array_assoc(ap))
					{
						if(tp->sh_name[1]!='A')
							continue;
					}
					else if(tp->sh_name[1]=='A')
						continue;
					if((ap && (ap->flags&ARRAY_TREE)) || (!ap && nv_isattr(np,NV_NOFREE)))
					{
						if(prefix && *prefix)
							sfwrite(out,"-C ",3);
					}
#if SHOPT_FIXEDARRAY
					if(ap && ap->fixed)
						fixed++;
					else
#endif /* SHOPT_FIXEDARRAY */
					if(ap && !array_assoc(ap) && (xp=(char**)(ap+1)) && *xp)
						ip = nv_namptr(*xp,0)->nvname;
				}
				if(val==NV_UTOL || val==NV_LTOU)
				{
					if((cp = (char*)nv_mapchar(np,NULL)) && strcmp(cp,tp->sh_name+2))
					{
						sfprintf(out,"-M %s ",cp);
						continue;
					}
				}
				if(prefix)
				{
					if(*tp->sh_name=='-')
						sfprintf(out,"%.2s ",tp->sh_name);
					if(ip)
					{
						sfprintf(out,"'[%s]' ",ip);
						ip = NULL;
					}
				}
				else
					sfputr(out,tp->sh_name+2,' ');
		                if ((val&(NV_LJUST|NV_RJUST|NV_ZFILL)) && !(val&NV_INTEGER) && val!=NV_HOST)
					sfprintf(out,"%zu ",nv_size(np));
				if(val==(NV_REF|NV_TAGGED))
					attr &= ~(NV_REF|NV_TAGGED);
			}
		        if(val==NV_INTEGER && nv_isattr(np,NV_INTEGER))
			{
				if(nv_size(np) != 10)
				{
					if(nv_isattr(np, NV_DOUBLE)== NV_DOUBLE)
						cp = "precision";
					else
						cp = "base";
					if(!prefix)
						sfputr(out,cp,' ');
					sfprintf(out,"%zu ",nv_size(np));
				}
				break;
			}
		}
		if(fp)
			outtype(np,fp,out,prefix);
		if(noname)
			return;
#if SHOPT_FIXEDARRAY
		if(fixed)
		{
			sfprintf(out,"%s",nv_name(np));
			nv_arrfixed(np,out,0,NULL);
			sfputc(out,';');
		}
#endif /* SHOPT_FIXEDARRAY */
		sfputr(out,nv_name(np),'\n');
	}
}

struct Walk
{
	Sfio_t		*out;
	Dt_t		*root;
	nvflag_t	noscope;
	int		indent;
	int		nofollow;
	int		array;
	nvflag_t	flags;
};

void nv_outnode(Namval_t *np, Sfio_t* out, int indent, int special)
{
	char		*fmtq,*ep,*xp;
	Namval_t	*mp;
	Namarr_t	*ap = nv_arrayptr(np);
	int		scan=0,tabs=0,c,more,associative = 0;
	int		saveI = nv_indent;
	nv_indent = indent;
	if(ap)
	{
		sfputc(out,'(');
		if(array_elem(ap)==0)
			return;
		if(!(ap->flags&ARRAY_SCAN))
			nv_putsub(np,NULL,0,ARRAY_SCAN);
		if(indent>=0)
		{
			sfputc(out,'\n');
			tabs=1;
		}
		if(!(associative =(array_assoc(ap)!=NULL)))
		{
			if(array_elem(ap) < nv_aimax(np)+1)
				associative=1;
		}
	}
	mp = nv_opensub(np);
	while(1)
	{
		if(mp && special && nv_isvtree(mp) && !nv_isarray(mp))
		{
			if(!nv_nextsub(np))
				break;
			mp = nv_opensub(np);
			continue;
		}
		if(tabs)
		{
			nv_indent = ++indent;
			sfnputc(out,'\t',(size_t)nv_indent);
		}
		tabs=0;
		if(associative||special)
		{
			Namarr_t *aq;
			if(mp && (aq=nv_arrayptr(mp)) && !aq->fun && array_elem(aq) < nv_aimax(mp)+1)
				sfwrite(out,"typeset -a ",11);
			if(!(fmtq = nv_getsub(np)))
				break;
			sfprintf(out,"[%s]",sh_fmtq(fmtq));
			sfputc(out,'=');
		}
		if(ap && !array_assoc(ap))
			scan = ap->flags&ARRAY_SCAN;
		if(mp && nv_isarray(mp) && (nv_arrayptr(mp) || !nv_isvtree(mp)))
		{
			if(nv_arrayptr(mp) || nv_isvtree(mp))
				nv_outnode(mp, out, indent, 0);
			else
			{
				sfputc(out,'(');
				if(indent>0)
					sfputc(out,'\n');
			}
			if(indent>0)
				sfnputc(out,'\t',(size_t)indent);
			sfputc(out,')');
			sfputc(out,indent>=0?'\n':' ');
			if(ap && !array_assoc(ap))
				ap->flags |= scan;
			more = nv_nextsub(np);
			goto skip;
		}
		if(mp && nv_isvtree(mp))
			nv_onattr(mp,NV_TABLE);
		ep = nv_getval(mp?mp:np);
		if(ep==Empty && !(ap && ap->fixed))
			ep = NULL;
		xp = NULL;
		if(!ap && nv_isattr(np,NV_INTEGER|NV_LJUST)==NV_LJUST)
		{
			xp = ep+nv_size(np);
			while(--xp>ep && *xp==' ');
			if(xp>ep || *xp!=' ')
				xp++;
			if(xp < (ep+nv_size(np)))
				*xp = 0;
			else
				xp = NULL;
		}
		if(mp && nv_isvtree(mp))
			fmtq = ep;
		else if(!(fmtq = sh_fmtq(ep)))
			fmtq = "";
		else if(!associative && (ep=strchr(fmtq,'=')))
		{
			char *qp = strchr(fmtq,'\'');
			if(!qp || qp>ep)
			{
				sfwrite(out,fmtq,(size_t)(ep-fmtq));
				sfputc(out,'\\');
				fmtq = ep;
			}
		}
		if(ap && !array_assoc(ap))
			ap->flags |= scan;
		more = nv_nextsub(np);
		c = '\n';
		if(indent<0)
		{
			c = indent < -1?-1:';';
			if(ap)
				c = more?' ':-1;
		}
		sfputr(out,fmtq,c);
		if(xp)
			*xp = ' ';
	skip:
		if(!more)
			break;
		mp = nv_opensub(np);
		if(indent>0 && !(mp && special && nv_isvtree(mp)))
			sfnputc(out,'\t',(size_t)indent);
	}
	nv_indent = saveI;
}

static void outval(char *name, const char *vname, struct Walk *wp)
{
	Namval_t *np, *nq = NULL, *last_table = sh.last_table;
	Namfun_t *fp;
	int isarray=0, special=0;
	nvflag_t mode=0;
	Dt_t *root = wp->root?wp->root:sh.var_base;
	if(*name!='.' || vname[strlen(vname)-1]==']')
		mode = NV_ARRAY;
	if(!(np=nv_open(vname,root,mode|NV_VARNAME|NV_NOADD|NV_NOFAIL|wp->noscope)))
	{
		sh.last_table = last_table;
		return;
	}
	if(!wp->out)
		sh.last_table = last_table;
	fp = nv_hasdisc(np,&treedisc);
	if(*name=='.')
	{
		if(nv_isattr(np,NV_BINARY))
			return;
		if(fp && np->nvalue && np->nvalue!=Empty)
		{
			nv_local = 1;
			fp = NULL;
		}
		if(fp)
			return;
		if(nv_isarray(np))
			return;
	}
	if(!special && fp && !nv_isarray(np))
	{
		Namfun_t *xp;
		if(!wp->out)
		{
			/*
			 * While restoring a virtual subshell, do not unset a compound
			 * member whose restored value is owned by the parent shell.
			 */
			if(sh.nv_restore && sh_isprotected(np))
			{
				sh.last_table = last_table;
				return;
			}
			/* release the tree discipline, then unset the remaining disciplines normally */
			if((fp = nv_disc(np,fp,NV_POP)) && !(fp->namflags & NAMFUN_NOFREE))
				free(fp);
			nv_unset(np,NV_RDONLY);
			return;
		}
		for(xp=fp->next; xp; xp = xp->next)
		{
			if(xp->disc && (xp->disc->getval || xp->disc->getnum))
				break;
		}
		if(!xp)
			return;
	}
	if(nv_isnull(np) && !nv_isarray(np) && !nv_isattr(np,NV_INTEGER))
		return;
	if(special || (nv_isarray(np) && nv_arrayptr(np)))
	{
		isarray=1;
		if(array_elem(nv_arrayptr(np))==0)
			isarray=2;
		else
			nq = nv_putsub(np,NULL,0,ARRAY_SCAN|(wp->out?ARRAY_NOCHILD:0));
	}
	if(!wp->out)
	{
		/*
		 * While restoring a virtual subshell, do not unset a compound member
		 * whose restored value is owned by the parent shell.
		 */
		if(sh.nv_restore && sh_isprotected(np))
		{
			sh.last_table = last_table;
			return;
		}
		nv_unset(np,NV_RDONLY);
		/*
		 * Delete the node from the tree and free np, unless we're unsetting
		 * variables in sh_reinit(). Do not clear wp->root: walk_tree() may
		 * still need it to resolve the remaining compound members.
		 */
		if(!sh_isstate(SH_INIT))
		{
			int keeproot = sh.subshell || sh.nv_restore || wp->flags!=NV_RDONLY || nv_isattr(np,NV_MINIMAL|NV_NOFREE);
			nv_delete(np, keeproot ? NULL : wp->root, nv_isattr(np,NV_MINIMAL) ? NV_NOFREE : 0);
		}
		return;
	}
	if(isarray==1 && !nq)
	{
		sfputc(wp->out,'(');
		if(wp->indent>=0)
			sfputc(wp->out,'\n');
		return;
	}
	if(isarray==0 && nv_isarray(np) && (nv_isnull(np)||np->nvalue==Empty))  /* empty array */
		isarray = 2;
	special |= wp->nofollow;
	if(!wp->array && wp->indent>0)
		sfnputc(wp->out,'\t',(size_t)wp->indent);
	if(!special)
	{
		if(*name!='.')
		{
#if SHOPT_FIXEDARRAY
			Namarr_t *ap;
#endif
			nv_attribute(np,wp->out,"typeset",'=');
#if SHOPT_FIXEDARRAY
			if((ap=nv_arrayptr(np)) && ap->fixed)
			{
				sfprintf(wp->out,"%s",name);
				nv_arrfixed(np,wp->out,0,NULL);
				sfputc(wp->out,';');
			}
#endif
		}
		nv_outname(wp->out,name,-1);
		if((np->nvalue && np->nvalue!=Empty) || nv_isattr(np,~(NV_MINIMAL|NV_NOFREE)) || nv_isvtree(np))
			sfputc(wp->out,(isarray==2?(wp->indent>=0?'\n':';'):'='));
		if(isarray==2)
			return;
	}
	fp = np->nvfun;
	if(*name=='.' && !isarray)
		np->nvfun = NULL;
	nv_outnode(np, wp->out, wp->indent, special);
	if(*name=='.' && !isarray)
		np->nvfun = fp;
	if(isarray && !special)
	{
		if(wp->indent>0)
		{
			sfnputc(wp->out,'\t',(size_t)wp->indent);
			sfwrite(wp->out,")\n",2);
		}
		else
			sfwrite(wp->out,");",2);
	}
}

/*
 * format initialization list given a list of assignments <argp>
 */
static char **genvalue(char **argv, const char *prefix, ptrdiff_t n, struct Walk *wp)
{
	char *cp,*nextcp,*arg;
	Sfio_t *outfile = wp->out;
	size_t m,l;
	ptrdiff_t r;
	if(n==0)
		m = strlen(prefix);
	else if(cp=nextdot(prefix))
		m = (size_t)(cp-prefix);
	else
		m = strlen(prefix)-1;
	m++;
	if(outfile && !wp->array)
	{
		sfputc(outfile,'(');
		if(wp->indent>=0)
		{
			wp->indent++;
			sfputc(outfile,'\n');
		}
	}
	for(; arg= *argv; argv++)
	{
		cp = arg + n;
		if(n==0 && cp[m-1]!='.')
			continue;
		if(n && cp[m-1]==0)
			break;
		if(n==0 || strncmp(arg,prefix-n,m+(size_t)n)==0)
		{
			cp +=m;
			r = 0;
			if(*cp=='.')
				cp++,r++;
			if(wp->indent < 0 && argv[1]==NULL)
				wp->indent--;
			if(nextcp=nextdot(cp))
			{
				if(outfile)
				{
					Namval_t *np,*tp;
					*nextcp = 0;
					np=nv_open(arg,wp->root,NV_VARNAME|NV_NOADD|NV_NOFAIL|wp->noscope);
					if(!np || (nv_isarray(np) && (!(tp=nv_opensub(np)) || !nv_isvtree(tp))))
					{
						*nextcp = '.';
						continue;
					}
					if(wp->indent>=0)
						sfnputc(outfile,'\t',(size_t)wp->indent);
					if(*cp!='[' && (tp = nv_type(np)))
					{
						char *sp;
						if(sp = strrchr(tp->nvname,'.'))
							sp++;
						else
							sp = tp->nvname;
						sfputr(outfile,sp,' ');
					}
					nv_outname(outfile,cp,nextcp-cp);
					sfputc(outfile,'=');
					*nextcp = '.';
				}
				else
				{
					outval(cp,arg,wp);
					continue;
				}
				argv = genvalue(argv,cp,n+(ptrdiff_t)m+r,wp);
				if(wp->indent>=0)
					sfputc(outfile,'\n');
				if(*argv)
					continue;
				break;
			}
			else if(outfile && !wp->nofollow && argv[1] && strncmp(arg,argv[1],l=strlen(arg))==0 && argv[1][l]=='[')
			{
				int	k = 1;
				Namarr_t *ap = NULL;
				Namval_t *np = nv_open(arg,wp->root,NV_VARNAME|NV_NOADD|wp->noscope);
				if(!np)
					continue;
				if((wp->array = nv_isarray(np)) && (ap=nv_arrayptr(np)))
					k = array_elem(ap);
				if(wp->indent>0)
					sfnputc(outfile,'\t',(size_t)wp->indent);
				nv_attribute(np,outfile,"typeset",1);
				sfputr(outfile,arg+m+r+(n?n:0),(k?'=':'\n'));
				if(!k)
				{
					wp->array=0;
					continue;
				}
				wp->nofollow=1;
				argv = genvalue(argv,cp,cp-arg,wp);
				sfputc(outfile,wp->indent<0?';':'\n');
			}
			else if(outfile && *cp=='[' && cp[-1]!='.')
			{
				/* skip multidimensional arrays */
				if(*nv_endsubscript(NULL,cp,0)=='[')
					continue;
				if(wp->indent>0)
					sfnputc(outfile,'\t',(size_t)wp->indent);
				if(cp[-1]=='.')
					cp--;
				sfputr(outfile,cp,'=');
				if(*cp=='.')
					cp++;
				argv = genvalue(++argv,cp,cp-arg,wp);
				sfputc(outfile,wp->indent>0?'\n':';');
			}
			else
			{
				outval(cp,arg,wp);
				if(wp->array)
				{
					if(wp->indent>=0)
						wp->indent++;
					else
						sfputc(outfile,' ');
					wp->array = 0;
				}
			}
		}
		else
			break;
		wp->nofollow = 0;
	}
	wp->array = 0;
	if(outfile)
	{
		char c = prefix[m-1];
		cp = (char*)prefix;
		if(c=='.')
			cp[m-1] = 0;
		outval((char*)e_dot,prefix-n,wp);
		if(c=='.')
			cp[m-1] = c;
		if(wp->indent>0)
			sfnputc(outfile,'\t',(size_t)--wp->indent);
		sfputc(outfile,')');
	}
	return --argv;
}

/*
 * walk the virtual tree and print or delete name-value pairs
 */
static char *walk_tree(Namval_t *np, Namval_t *xp, nvflag_t flags)
{
	static Sfio_t *out;
	struct Walk walk;
	Sfio_t *outfile;
	Sfoff_t	off = 0;
	size_t len;
	ptrdiff_t savtop = stktell(sh.stk);
	void *savptr = stkfreeze(sh.stk,0);
	struct checkpt chk;
	int jmpval;
	struct argnod *ap = NULL;
	struct argnod *arglist = NULL;
	char *name,*cp, **argv;
	char *subscript = NULL;
	void *volatile dir = NULL;
	int n = 0;
	nvflag_t noscope=(flags&NV_NOSCOPE);
	Namarr_t *arp = nv_arrayptr(np);
	Dt_t *save_tree = sh.var_tree, *last_root = NULL;
	Dt_t *save_root = sh.last_root;
	Namval_t *save_table = sh.last_table;
	Namval_t *mp = NULL;
	char *xpname = xp?stkcopy(sh.stk,nv_name(xp)):NULL;
	/*
	 * genvalue() may throw a shell error and longjmp. Catch it to restore
	 * the variable tree and stack state before propagating the error.
	 */
	sh_pushcontext(&chk,1);
	jmpval = sigsetjmp(chk.buff,0);
	if(jmpval)
	{
		if(dir)
			nv_dirclose(dir);
		sh.var_tree = save_tree;
		sh.last_root = save_root;
		sh.last_table = save_table;
		stkset(sh.stk,savptr,savtop);
		sh_popcontext(&chk);
		siglongjmp(*sh.jmplist,jmpval);
	}
	if(xp)
	{
		/*
		 * The destination root for clone targets, captured before
		 * last_root is switched to the source scope below.
		 */
		if(!(last_root = sh.last_root))
			last_root = sh.var_tree;
		sh.last_root = sh.prev_root;
		sh.last_table = sh.prev_table;
	}
	if(sh.last_table)
		sh.last_root = nv_dict(sh.last_table);
	if(sh.last_root)
		sh.var_tree = sh.last_root;
	sfputr(sh.stk,nv_name(np),-1);
	if(arp && !(arp->flags&ARRAY_SCAN) && (subscript = nv_getsub(np)))
	{
		mp = nv_opensub(np);
		sfprintf(sh.stk,"[%s].",nv_subesc(subscript));
	}
	else if(*stkptr(sh.stk,stktell(sh.stk)-1) == ']')
		mp = np;
	name = stkfreeze(sh.stk,1);
	/*
	 * Strip a namespace prefix (e.g. '.sp1' from '.sp1.c') when the
	 * current table is that namespace: the walk below searches the
	 * namespace's dictionary, whose names have no such prefix.
	 */
	if(sh.last_table && !nv_type(sh.last_table))
	{
		Namval_t *lt = sh.last_table;
		char *nsp = nv_name(lt);
		size_t nlen = strlen(nsp);
		sh.last_table = lt;
		if(strncmp(name,nsp,nlen)==0 && name[nlen]=='.')
			name += nlen+1;
	}
	len = strlen(name);
	sh.last_root = NULL;
	dir = nv_diropen(mp,name,1);
	walk.root = sh.last_root?sh.last_root:sh.var_tree;
	if(subscript)
		name[strlen(name)-1] = 0;
	while(cp = nv_dirnext(dir))
	{
		if(cp[len]!='.')
			continue;
		if(xp)
		{
			Dt_t		*dp = sh.var_tree;
			Namval_t	*nq, *mq;
			if(strlen(cp)<=len)
				continue;
			nq = nv_open(cp,walk.root,NV_VARNAME|NV_NOADD|NV_NOFAIL);
			if(!nq && (flags&NV_MOVE))
				nq = nv_search(cp,walk.root,NV_NOADD);
			stkseek(sh.stk,0);
			sfputr(sh.stk,xpname,-1);
			sfputr(sh.stk,cp+len,0);
			sh.var_tree = save_tree;
			mq = nv_open(stkptr(sh.stk,0),last_root,NV_VARNAME|NV_NOFAIL);
			sh.var_tree = dp;
			if(nq && mq)
			{
				nv_clone(nq,mq,flags|NV_RAW);
				if(flags&NV_MOVE)
				{
					nv_delete(nq,walk.root,0);
					dir_skipnested(dir);
				}
			}
			continue;
		}
		stkseek(sh.stk,ARGVAL);
		sfputr(sh.stk,cp,-1);
		ap = stkfreeze(sh.stk,1);
		ap->argflag = ARG_RAW;
		ap->argchn.ap = arglist;
		n++;
		arglist = ap;
	}
	nv_dirclose(dir);
	dir = NULL;
	if(xp)
	{
		sh.var_tree = save_tree;
		sh.last_root = save_root;
		sh.last_table = save_table;
		sh_popcontext(&chk);
		return NULL;
	}
	argv = stkalloc(sh.stk,(size_t)(n+1)*sizeof(char*));
	argv += n;
	*argv = NULL;
	for(; ap; ap=ap->argchn.ap)
		*--argv = ap->argval;
	if(flags&1)
		outfile = NULL;
	else if(!(outfile=out))
		outfile = out =  sfnew(NULL,NULL,(size_t)-1,-1,SFIO_WRITE|SFIO_STRING);
	else if(flags&NV_TABLE)
		off = sftell(outfile);
	else
		sfseek(outfile,0L,SEEK_SET);
	walk.out = outfile;
	walk.indent = (flags&NV_EXPORT)?-1:nv_indent;
	walk.nofollow = 0;
	walk.noscope = noscope;
	walk.array = 0;
	walk.flags = flags;
	genvalue(argv,name,0,&walk);
	stkset(sh.stk,savptr,savtop);
	sh.var_tree = save_tree;
	sh.last_root = save_root;
	sh.last_table = save_table;
	sh_popcontext(&chk);
	if(!outfile)
		return NULL;
	sfputc(out,0);
	sfseek(out,off,SEEK_SET);
	return (char*)out->_data+off;
}

Namfun_t *nv_isvtree(Namval_t *np)
{
	if(np)
		return nv_hasdisc(np,&treedisc);
	return NULL;
}

/*
 * get discipline for compound initializations
 */
char *nv_getvtree(Namval_t *np, Namfun_t *fp)
{
	nvflag_t flags=0;
	size_t dsize=fp?fp->dsize:0;
	for(; fp && fp->next; fp=fp->next)
	{
		if(fp->next->disc && (fp->next->disc->getnum || fp->next->disc->getval))
			return nv_getv(np,fp);
	}
	if(nv_isattr(np,NV_BINARY) &&  !nv_isattr(np,NV_RAW))
		return nv_getv(np,fp);
	if(nv_isattr(np,NV_ARRAY) && !nv_type(np) && nv_arraychild(np,NULL,0)==np)
		return nv_getv(np,fp);
	if(flags = nv_isattr(np,NV_EXPORT))
		nv_offattr(np,NV_EXPORT);
	if(flags |= nv_isattr(np,NV_TABLE))
		nv_offattr(np,NV_TABLE);
	if(dsize && (flags&NV_EXPORT))
		return "()";
	return walk_tree(np,NULL,flags);
}

/*
 * put discipline for compound initializations
 */
static void put_tree(Namval_t *np, const char *val, nvflag_t flags,Namfun_t *fp)
{
	struct Namarray *ap;
	int nleft = 0;
	if(!val && !fp->next && nv_isattr(np,NV_NOFREE))
		return;
	if(!nv_isattr(np,(NV_INTEGER|NV_BINARY)))
	{
		Namval_t	*last_table = sh.last_table;
		Dt_t		*last_root = sh.last_root;
		Namval_t 	*mp = val?nv_open(val,sh.var_tree,NV_VARNAME|NV_NOADD|NV_ARRAY|NV_NOFAIL):NULL;
		if(mp && nv_isvtree(mp))
		{
			sh.prev_table = sh.last_table;
			sh.prev_root = sh.last_root;
			sh.last_table = last_table;
			sh.last_root = last_root;
			if(!(flags&NV_APPEND))
				walk_tree(np,NULL,(flags&NV_NOSCOPE)|1);
			nv_clone(mp,np,NV_COMVAR);
			return;
		}
		walk_tree(np,NULL,(flags&NV_NOSCOPE)|1);
	}
	nv_putv(np, val, flags,fp);
	if(val && nv_isattr(np,(NV_INTEGER|NV_BINARY)))
		return;
	if(!val && !np->nvfun)
		return;
	if(ap= nv_arrayptr(np))
		nleft = array_elem(ap);
	if(nleft==0)
	{
		fp = nv_stack(np,fp);
		if(fp = nv_stack(np,NULL))
			free(fp);
	}
}

/*
 * Insert discipline to cause $x to print current tree
 */
void nv_setvtree(Namval_t *np)
{
	Namfun_t *nfp;
	if(sh.subshell)
		sh_assignok(np,1);
	if(nv_hasdisc(np, &treedisc))
		return;
	nfp = sh_newof(NULL,Namfun_t,1,0);
	nfp->disc = &treedisc;
	nfp->dsize = sizeof(Namfun_t);
	nv_stack(np, nfp);
}
