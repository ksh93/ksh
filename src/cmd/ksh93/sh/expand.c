/***********************************************************************
*                                                                      *
*               This software is part of the ast package               *
*          Copyright (c) 1982-2011 AT&T Intellectual Property          *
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
*               K. Eugene Carlson <kvngncrlsn@gmail.com>               *
*                                                                      *
***********************************************************************/
/*
 *	File name expansion
 *
 *	David Korn
 *	AT&T Labs
 *
 */

#include	"FEATURE/options"
#include	"defs.h"
#include	"variables.h"
#include	"test.h"
#include	<glob.h>
#include	<ls.h>
#include	<ast_dir.h>
#include	"io.h"
#include	"path.h"

#define argbegin	argnxt.cp
static	const char	*sufstr;
static	size_t		suflen;
static	size_t		scantree(Dt_t*,const char*, struct argnod**);


/*
 * This routine builds a list of files that match a given pathname
 * A leading . must match explicitly
 */

#ifndef GLOB_AUGMENTED
#   define GLOB_AUGMENTED	0
#endif

static char *nextdir(glob_t *gp, char *dir)
{
	Pathcomp_t *pp = (Pathcomp_t*)gp->gl_handle;
	if(!dir)
		pp = path_get(Empty);
	else
		pp = pp->next;
	gp->gl_handle = pp;
	if(pp)
		return pp->name;
	return NULL;
}

size_t path_expand(const char *pattern, struct argnod **arghead, int musttrim)
{
	glob_t gdata = { 0 };
	struct argnod *ap;
	glob_t *gp = &gdata;
	int flags;
	size_t extra = 0;
	sh_stats(STAT_GLOBS);
	flags = GLOB_GROUP|GLOB_AUGMENTED|GLOB_NOCHECK|GLOB_NOSORT|GLOB_STACK|GLOB_LIST|GLOB_DISC;
	if(sh_isoption(SH_MARKDIRS))
		flags |= GLOB_MARK;
	if(sh_isoption(SH_GLOBSTARS))
		flags |= GLOB_STARSTAR;
#if SHOPT_GLOBCASEDET
	if(sh_isoption(SH_GLOBCASEDET))
		flags |= GLOB_DCASE;
#endif
	if(sh_isstate(SH_COMPLETE))	/* command completion */
	{
		extra += scantree(sh.alias_tree,pattern,arghead);
		extra += scantree(sh.fun_tree,pattern,arghead);
		gp->gl_nextdir = nextdir;
		flags |= GLOB_COMPLETE;
		flags &= ~GLOB_NOCHECK;
	}
	if(sh_isstate(SH_FCOMPLETE))	/* file name completion */
		flags |= GLOB_FCOMPLETE;
	gp->gl_fignore = nv_getval(sh_scoped(FIGNORENOD));
	if(suflen)
		gp->gl_suffix = sufstr;
	gp->gl_intr = &sh.trapnote;
	suflen = 0;
	/*
	 * If we expanded an unquoted variable/comsub containing a pattern, that pattern
	 * will have shell-special characters backslash-escaped for correct expansion of
	 * the value. However, the pattern must be trimmed of those escapes before
	 * resolving it, while keeping the escapes if the pattern doesn't resolve.
	 */
	if(musttrim)
	{
		char *trimmedpat;
		sfputr(sh.strbuf,pattern,-1);
		trimmedpat = sh_struse(sh.strbuf);
		sh_trim(trimmedpat);
		glob(trimmedpat,flags,NULL,gp);
		/*
		 * If there is only one result and it is identical to the trimmed pattern, then the pattern didn't
		 * resolve, and we now need to replace it with the untrimmed pattern to avoid regressions with the
		 * expansion of unquoted variables. (Note: globlist_t (glob.h) is binary compatible with struct
		 * argnod (argnod.h); thus, gl_path and argval have the same offset (ARGVAL) in the struct.)
		 */
		if((ap = (struct argnod*)gp->gl_list) && !ap->argnxt.ap && strcmp(ap->argval,trimmedpat)==0)
		{
			gp->gl_list = stkalloc(sh.stk,ARGVAL+strlen(pattern)+1);
			memcpy(gp->gl_list,ap,ARGVAL);  /* copy fields *before* argval/gl_path */
			strcpy(gp->gl_list->gl_path,pattern);
		}
	}
	else
		glob(pattern,flags,NULL,gp);
	sh_sigcheck();
	for(ap= (struct argnod*)gp->gl_list; ap; ap = ap->argnxt.ap)
	{
		ap->argchn.ap = ap->argnxt.ap;
		if(!ap->argnxt.ap)
			ap->argchn.ap = *arghead;
	}
	if(gp->gl_list)
		*arghead = (struct argnod*)gp->gl_list;
	/*
	 * The glob_t lives on the stack and GLOB_DISC leaves the compiled
	 * FIGNORE regexes in place, so release them; globfree() does not free
	 * the match list, which is allocated on the shell stack.
	 */
	globfree(gp);
	return gp->gl_pathc+extra;
}

/*
 * scan tree and add each name that matches the given pattern
 */
static size_t scantree(Dt_t *tree, const char *pattern, struct argnod **arghead)
{
	Namval_t *np;
	struct argnod *ap;
	size_t nmatch=0;
	char *cp;
	for(np=(Namval_t*)dtfirst(tree); np; np=(Namval_t*)dtnext(tree,np))
	{
		if(nv_isnull(np))
			continue;
		if(strmatch(cp=nv_name(np),pattern))
		{
			stkseek(sh.stk,ARGVAL);
			sfputr(sh.stk,cp,-1);
			ap = stkfreeze(sh.stk,1);
			ap->argbegin = NULL;
			ap->argchn.ap = *arghead;
			ap->argflag = ARG_RAW|ARG_MAKE;
			*arghead = ap;
			nmatch++;
		}
	}
	return nmatch;
}

/*
 * file name completion
 * Generate the list of files found by adding a suffix to end of name
 * The number of matches is returned
 */
size_t path_complete(const char *restrict name,const char *restrict suffix, struct argnod **arghead)
{
	sufstr = suffix;
	suflen = strlen(suffix);
	return path_expand(name,arghead,0);
}

#if SHOPT_BRACEPAT

static int checkfmt(Sfio_t* sp, void* vp, Sffmt_t* fp)
{
	NOT_USED(sp);
	NOT_USED(vp);
	NOT_USED(fp);
	return -1;
}

/*
 * Return 1 if ~(...) pattern options indicate a pattern type that is
 * syntactically incompatible with brace expansion because it uses braces
 * for its own purposes (e.g., bounds in regular expressions).
 * Return 0 if not.
 * Return -1 if pat is not a ~(...) pattern or no relevant options are given.
 * Do the minimum parsing of the option syntax necessary to determine this.
 *
 * NOTE: cp is expected to point to the character *after* the '~'.
 */
static int must_disallow_bracepat(char *cp, int withbackslash)
{
	int32_t incompat = 0;
	char change = 0, shellpat = 0, minus = 0, c;
	if ((withbackslash && *cp++ != '\\') || *cp++ != '(')
		return -1;
	while ((c = *cp++) && c != ':' && c != ')') switch (c)
	{
		case 'A':  /* augmented regular expression (AST) */
		case 'B':  /* basic regular expression */
		case 'E':  /* extended regular expression */
		case 'F':  /* fixed pattern */
		case 'G':  /* basic regular expression */
		case 'L':  /* fixed pattern */
		case 'P':  /* Perl regular expression */
		case 'V':  /* System V regular expression */
		case 'X':  /* augmented regular expression (AST) */
			if (!minus)
			{
				incompat |= 1 << c - 'A';
				shellpat = 0;
			}
			else
				incompat &= ~(1 << c - 'A');
			change = 1;
			break;
		case 'K':  /* ksh glob pattern */
		case 'S':  /* sh glob pattern */
			shellpat = !minus;
			change = 1;
			break;
		case '-':  /* disable the following options */
			minus = 1;
			break;
		case '+':  /* enable the following options */
			minus = 0;
			break;
	}
	return change ? (c && incompat && !shellpat) : -1;
}

ssize_t path_generate(struct argnod *todo, struct argnod **arghead, int musttrim)
/*@
	assume todo!=0;
	return count satisfying count>=1;
@*/
{
	char *cp;
	ssize_t brace;
	int nobracepat = 0;
	struct argnod *ap;
	struct argnod *top = NULL;
	struct argnod *apin;
	char *pat = NULL, *rescan;
	char *format = "%d";
	int format_flags = 0;
	char comma, range=0;
	ssize_t first = 0, last = 0, incr = 0, count = 0;
	char tmp[32], end[1];
	todo->argchn.ap = NULL;
again:
	apin = ap = todo;
	todo = ap->argchn.ap;
	cp = ap->argval;
	range = comma = brace = 0;
	/* first search for {...,...} */
	while(1) switch(*cp++)
	{
		case '{':
			if(!nobracepat && brace++==0)
				pat = cp;
			break;
		case '}':
			if(!nobracepat && --brace>0)
				break;
			if(brace==0 && comma && *cp!='(')
				goto endloop1;
			comma = brace = 0;
			break;
		case '.':
			if(brace==1 && *cp=='.')
			{
				char *endc;
				incr = 1;
				if(isdigit((unsigned char)*pat) || *pat=='+' || *pat=='-')
				{
					first = (ssize_t)strtol(pat,&endc,0);
					if(endc==(cp-1))
					{
						last = (ssize_t)strtol(cp+1,&endc,0);
						if(*endc=='.' && endc[1]=='.')
							incr = (ssize_t)strtol(endc+2,&endc,0);
						else if(last<first)
							incr = -1;
						if(incr)
						{
							if(*endc=='%')
							{
								Sffmt_t	fmt = {
									.version = SFIO_VERSION,
									.form = endc,
									.extf = checkfmt
								};
								sfprintf(sfstdout, "%!", &fmt);
								if(!(fmt.flags&(SFFMT_LLONG|SFFMT_LDOUBLE)))
									switch (fmt.fmt)
									{
									case 'c':
									case 'd':
									case 'i':
									case 'o':
									case 'u':
									case 'x':
									case 'X':
										format = endc;
										format_flags = fmt.flags;
										endc = fmt.form;
										break;
									}
							}
							else
							{
								format = "%d";
								format_flags = 0;
							}
							if(*endc=='}')
							{
								cp = endc+1;
								range = 2;
								goto endloop1;
							}
						}
					}
				}
				else if((cp[2]=='}' || cp[2]=='.' && cp[3]=='.') && ((*pat>='a'  && *pat<='z' && cp[1]>='a' && cp[1]<='z') || (*pat>='A'  && *pat<='Z' && cp[1]>='A' && cp[1]<='Z')))
				{
					first = *pat;
					last = cp[1];
					cp += 2;
					if(*cp=='.')
					{
						incr = (ssize_t)strtol(cp+2,&endc,0);
						cp = endc;
					}
					else if(first>last)
						incr = -1;
					if(incr && *cp=='}')
					{
						cp++;
						range = 1;
						goto endloop1;
					}
				}
				cp++;
			}
			break;
		case ',':
			if(brace==1)
				comma = 1;
			break;
		case '\\':
			cp++;
			break;
		case '~':
			if(!brace)
			{
				int r = must_disallow_bracepat(cp,musttrim);
				if(r>=0)
					nobracepat = r;
			}
			break;
		case 0:
			/* insert on stack */
			ap->argchn.ap = top;
			top = ap;
			if(todo)
				goto again;
			for(; ap; ap=apin)
			{
				apin = ap->argchn.ap;
				if(!sh_isoption(SH_NOGLOB) || sh_isstate(SH_COMPLETE) || sh_isstate(SH_FCOMPLETE))
					brace = (ssize_t)path_expand(ap->argval,arghead,musttrim);
				else
				{
					ap->argchn.ap = *arghead;
					*arghead = ap;
					brace=1;
				}
				if(brace)
				{
					count += brace;
					(*arghead)->argflag |= ARG_MAKE;
				}
			}
			return count;
	}
endloop1:
	rescan = cp;
	if(!pat)
		abort();
	cp = pat-1;
	*cp = 0;
	while(1)
	{
		brace = 0;
		if(range)
		{
			if(range==1)
			{
				pat[0] = (char)first;
				cp = &pat[1];
			}
			else
			{
				*(rescan - 1) = 0;
				if(format_flags & SFFMT_LONG)
					sfsprintf(tmp,sizeof(tmp),format,(long)first);
				else if(format_flags & SFFMT_TFLAG)
					sfsprintf(tmp,sizeof(tmp),format,(ptrdiff_t)first);
				else if(format_flags & SFFMT_ZFLAG)
					sfsprintf(tmp,sizeof(tmp),format,(size_t)first);
				else if(format_flags & (SFFMT_JFLAG|SFFMT_IFLAG))
					sfsprintf(tmp,sizeof(tmp),format,(Sflong_t)first);
				else
					sfsprintf(tmp,sizeof(tmp),format,(int)first);
				pat = tmp;
				*(rescan - 1) = '}';
				*(cp = end) = 0;
			}
			if(incr > 0)
			{
				if(first > last || (size_t)incr > (size_t)last - (size_t)first)
					*cp = '}';
				else
					first += incr;
			}
			else
			{
				/*
				 * 0 is excluded by the range parser, so we know incr < 0. Now compare the
				 * positive step magnitude |incr| against the unsigned distance first - last.
				 *	The C standard defines conversion from a negative signed integer to an
				 * unsigned type as reduction modulo 2^N, where N is the number of bits in the
				 * unsigned type (in this case, size_t): in everyday terms, wraparound.
				 * Therefore, for a negative incr:
				 *	(size_t)incr == 2^N - |incr|
				 * from which follows:
				 *	(size_t)0 - (size_t)incr == 0 - (2^N - |incr|) mod 2^N == |incr|
				 * In other words, for incr = -k, the cast (size_t)incr wraps around to 2^N - k,
				 * and subtracting that from 0 wraps around once more to k == |incr|.
				 */
				const size_t step = (size_t)0 - (size_t)incr;
				if(first < last || step > (size_t)first - (size_t)last)
					*cp = '}';
				else
					first += incr;
			}
		}
		/* generate each pattern and put on the todo list */
		else while(1) switch(*++cp)
		{
			case '\\':
				cp++;
				break;
			case '{':
				brace++;
				break;
			case ',':
				if(brace==0)
					goto endloop2;
				break;
			case '}':
				if(--brace<0)
					goto endloop2;
		}
	endloop2:
		brace = *cp;
		*cp = 0;
		sh_sigcheck();
		ap = stkseek(sh.stk,ARGVAL);
		ap->argflag = ARG_RAW;
		ap->argchn.ap = todo;
		sfputr(sh.stk,apin->argval,-1);
		sfputr(sh.stk,pat,-1);
		sfputr(sh.stk,rescan,-1);
		todo = ap = stkfreeze(sh.stk,1);
		if(brace == '}')
			break;
		if(!range)
			pat = cp+1;
	}
	goto again;
}

#endif /* SHOPT_BRACEPAT */
