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
*            Michael T. Veach <michael.t.veach@att.att.com>            *
*                  David Korn <dgk@research.att.com>                   *
*          Matthijs N. Melchior <matthijs.n.melchior@att.com>          *
*                  Martijn Dekker <martijn@inlv.org>                   *
*            Johnothan King <johnothanking@protonmail.com>             *
*               K. Eugene Carlson <kvngncrlsn@gmail.com>               *
*                                                                      *
***********************************************************************/
/* Original version by Michael T. Veach
 * Adapted for ksh by David Korn */
/* EMACS_MODES: c tabstop=4

One line screen editor for any program

*/


/*	The following is provided by:
 *
 *			Matthijs N. Melchior
 *			AT&T Network Systems International
 *			APT Nederland
 *			HV BZ335 x2962
 *			hvlpb!mmelchio
 *
 *	-  A ^N as first history related command after the prompt will move
 *	   to the next command relative to the last known history position.
 *	   It will not start at the position where the last command was entered
 *	   as is done by the ^P command.  Every history related command will
 *	   set both the current and last position.  Executing a command will
 *	   only set the current position.
 *
 *	-  Successive kill and delete commands will accumulate their data
 *	   in the kill buffer, by appending or prepending as appropriate.
 *	   This mode will be reset by any command not adding something to the
 *	   kill buffer.
 *
 *	-  Some enhancements:
 *		- argument for a macro is passed to its replacement
 *		- ^X^H command to find out about history position (debugging)
 *		- ^X^D command to show any debugging info
 */

#include	"FEATURE/options"
#include	<ast.h>
#include	<ast_wchar.h>

#if SHOPT_ESH

#include	"defs.h"
#include	"io.h"
#include	"history.h"
#include	"edit.h"
#include	"terminal.h"
#if SHOPT_MULTIBYTE && _hdr_wctype
#    include	<wctype.h>
#endif /* SHOPT_MULTIBYTE && _hdr_wctype */
#include	<ast_release.h>

#undef putchar
#define putchar(ed,c)	ed_putchar(ed,c)
#define beep()		ed_ringbell()

#if SHOPT_MULTIBYTE
#   define gencpy(a,b)	ed_gencpy(a,b)
#   define genncpy(a,b,n)	ed_genncpy(a,b,n)
#   define genlen(str)	ed_genlen(str)
    static int	_isword(int);
#   define  isword(c)	_isword(out[c])
#   if _lib_iswdigit
#      define digit(c)	iswdigit((wint_t)(c))
#   else
#      define digit(c)	((c&~STRIP)==0 && isdigit((unsigned char)c))
#   endif

#else
#   define gencpy(a,b)	strcopy((char*)(a),(char*)(b))
#   define genncpy(a,b,n)	strncopy((char*)(a),(char*)(b),n)
#   define genlen(str)	strlen(str)
#   define isword(c)	(isalnum((unsigned char)out[c]) || (out[c]=='_'))
#   define digit(c)	isdigit((unsigned char)c)
#endif /* SHOPT_MULTIBYTE */

typedef struct _emacs_
{
	genchar *screen;	/* pointer to window buffer */
	genchar *cursor;	/* Cursor in real screen */
	int 	mark;
	int 	in_mult;
	char	cr_ok;
	char	CntrlO;
	char	overflow;	/* Screen overflow flag set */
	char	scvalid;	/* Screen is up to date */
	char	lastdraw;	/* last update type */
	char	ehist;		/* hist handling required */
	enum
	{
		CRT=0,	/* Crt terminal */
		PAPER	/* Paper terminal */
	} terminal;
	Histloc_t _location;
	int	offset;		/* Screen offset */
	int	prevdirection;
	Edit_t	*ed;	/* pointer to edit data */
} Emacs_t;

#define editb		(*ep->ed)
#define eol		editb.e_eol
#define cur		editb.e_cur
#define hline		editb.e_hline
#define hloff		editb.e_hloff
#define hismin		editb.e_hismin
#define usrkill		editb.e_kill
#define usrlnext	editb.e_lnext
#define usreof		editb.e_eof
#define usrerase	editb.e_erase
#define crallowed	editb.e_crlf
#define Prompt		editb.e_prompt
#define plen		editb.e_plen
#define kstack		editb.e_killbuf
#define lstring		editb.e_search
#define lookahead	editb.e_lookahead
#define env		editb.e_env
#define histlines	editb.e_hismax
#define w_size		editb.e_wsize
#define drawbuff	editb.e_inbuf
#define killing		editb.e_mode
#define location	ep->_location

#define KILLCHAR	UKILL
#define ERASECHAR	UERASE
#define EOFCHAR		UEOF
#define LNEXTCHAR	ULNEXT
#define DELETE		0177	/* ASCII */

/**********************
A large lookahead helps when the user is inserting
characters in the middle of the line.
************************/


typedef enum
{
	FIRST,		/* First time through for logical line, prompt on screen */
	REFRESH,	/* Redraw entire screen */
	APPEND,		/* Append char before cursor to screen */
	UPDATE,		/* Update the screen as need be */
	FINAL		/* Update screen even if pending look ahead */
} Draw_t;

static void draw(Emacs_t*,Draw_t);
static int escape(Emacs_t*,genchar*, int);
static void search(Emacs_t*,genchar*,int);
static void setcursor(Emacs_t*,int, int);
static void show_info(Emacs_t*,const char*);
static void xcommands(Emacs_t*,int);
static int blankline(Emacs_t*, genchar*, int);

int ed_emacsread(void *context, int fd,char *buff,int scend, int reedit)
{
	Edit_t *ed = (Edit_t*)context;
	int c;
	int i;
	int r = -1;  /* return code */
	genchar *out;
	int count;
	Emacs_t *ep = ed->e_emacs;
	int adjust,oadjust;
	int vt220_save_repeat = 0;
	char backslash;
	genchar *kptr;
	char prompt[PRSIZE];
	genchar Screen[MAXLINE];
	/* Set raw mode */
	if(tty_raw(ERRIO,0) < 0)
		return reedit ? reedit : ed_read(context, fd, buff, scend, 0);
	/* Initialize some things */
	memset(Screen,0,sizeof(Screen));
	if(!ep)
	{
		ep = ed->e_emacs = sh_newof(0,Emacs_t,1,0);
		ep->ed = ed;
		ep->prevdirection =  1;
		location.hist_command =  -5;
	}
	Prompt = prompt;
	ep->screen = Screen;
	ep->lastdraw = FINAL;
	ep->ehist = 0;
	ed_setup(ep->ed,fd,reedit);
#if !SHOPT_MULTIBYTE
	out = (genchar*)buff;
#else
	out = (genchar*)roundof((uintptr_t)buff,sizeof(genchar));
	if(reedit)
		ed_internal(buff,out);
#endif /* SHOPT_MULTIBYTE */
	if(!kstack)
	{
		kstack = (genchar*)sh_malloc(CHARSIZE*MAXLINE);
		kstack[0] = '\0';
	}
	drawbuff = out;
	if (location.hist_command == -5)		/* to be initialized */
	{
		kstack[0] = '\0';		/* also clear kstack... */
		location.hist_command = hline;
		location.hist_line = hloff;
	}
	if (location.hist_command <= hismin)	/* don't start below minimum */
	{
		location.hist_command = hismin + 1;
		location.hist_line = 0;
	}
	ep->in_mult = hloff;			/* save pos in last command */
	/* Handle user interrupt, user quit, or EOF */
	i = sigsetjmp(env,0);
	if (i !=0)
	{
		if(ep->ed->e_multiline)
		{
			cur = eol;
			draw(ep,FINAL);
			ed_flush(ep->ed);
		}
		tty_cooked(ERRIO);
		if (i == UEOF)
			r = 0;	/* EOF */
		goto done;
	}
	out[reedit] = 0;
	if(scend+plen > (MAXLINE-2))
		scend = (MAXLINE-2)-plen;
	ep->mark = 0;
	cur = eol;
	draw(ep,reedit?REFRESH:FIRST);
	adjust = -1;
	backslash = 0;
	if (ep->CntrlO)
		ed_ungetchar(ep->ed,cntl('N'));
	ep->CntrlO = 0;
	while ((c = ed_getchar(ep->ed,backslash)) != (-1))
	{
		if (backslash)
		{
			if(c!='\\')
				backslash = 0;
			if (c==usrerase||c==usrkill||(!sh_isprint(c) &&
				(c!='\r'&&c!='\n')))
			{
				/* accept a backslashed character */
				cur--;
				out[cur++] = (genchar)c;
				out[eol] = '\0';
				draw(ep,APPEND);
				continue;
			}
		}
		if (c == usrkill)
			c = KILLCHAR ;
		else if (c == usrerase)
			c = ERASECHAR ;
		else if (c == usrlnext)
			c = LNEXTCHAR ;
		else if ((c == usreof)&&(eol == 0))
			c = EOFCHAR;
		if (--killing <= 0)	/* reset killing flag */
			killing = 0;
		oadjust = count = adjust;
		if(count<0)
			count = 1;
		if(vt220_save_repeat>0)
		{
			count = vt220_save_repeat;
			vt220_save_repeat = 0;
		}
		adjust = -1;
		i = cur;
		if(c!='\t' && c!=ESC && !digit(c))
			ep->ed->e_tabcount = 0;
		switch(c)
		{
		case LNEXTCHAR:
			c = ed_getchar(ep->ed,2);
			goto do_default_processing;
		case cntl('V'):
			show_info(ep,fmtident(e_version));
			continue;
		case '\0':
			ep->mark = i;
			continue;
		case cntl('X'):
			xcommands(ep,count);
			continue;
		case EOFCHAR:
			ed_flush(ep->ed);
			tty_cooked(ERRIO);
			r = 0;
			goto done;
		case '\t':
			if(cur>0  && sh.nextprompt)
			{
				if(ep->ed->e_tabcount==0)
				{
					ep->ed->e_tabcount=1;
					ed_ungetchar(ep->ed,ESC);
					goto do_escape;
				}
				else if(ep->ed->e_tabcount==1)
				{
					ed_ungetchar(ep->ed,'=');
					goto do_escape;
				}
				ep->ed->e_tabcount = 0;
			}
			if(sh.nextprompt)
			{
				beep();
				continue;
			}
			/* FALLTHROUGH */
		do_default_processing:
		default:
			/* ordinary typing: insert one character */
			if ((eol+1) >= (scend)) /* will not fit on line */
			{
				beep();
				lookahead = 0;
				if (!ep->scvalid)
					draw(ep,UPDATE);
				continue;
			}
			for(i= ++eol; i>cur; i--)
				out[i] = out[i-1];
			backslash = (c == '\\' && !sh_isoption(SH_NOBACKSLCTRL));
			out[cur++] = (genchar)c;
			draw(ep,APPEND);
			continue;
		case cntl('Y') :
			{
				c = (int)genlen(kstack);
				if ((c + eol) > scend)
				{
					beep();
					continue;
				}
				ep->mark = i;
				for(i=eol;i>=cur;i--)
					out[c+i] = out[i];
				kptr=kstack;
				while (i = *kptr++)
					out[cur++] = (genchar)i;
				draw(ep,UPDATE);
				eol = (int)genlen(out);
				continue;
			}
		case '\n':
		case '\r':
			c = '\n';
			goto process;

		case DELETE:	/* delete char 0x7f */
		case '\b':	/* backspace, ^h */
		case ERASECHAR :
			if (count > i)
				count = i;
			kptr = &kstack[count];	/* move old contents here */
			if (killing)		/* prepend to killbuf */
			{
				c = (int)(genlen(kstack) + CHARSIZE); /* include '\0' */
				while(c--)	/* copy stuff */
					kptr[c] = kstack[c];
			}
			else
				*kptr = 0;	/* this is end of data */
			killing = 2;		/* we are killing */
			i -= count;
			eol -= count;
			genncpy(kstack,out+i,(size_t)(cur-i));
			gencpy(out+i,out+cur);
			ep->mark = i;
			goto update;
		case cntl('W') :
			++killing;		/* keep killing flag */
			if (ep->mark > eol )
				ep->mark = eol;
			if (ep->mark == i)
				continue;
			if (ep->mark > i)
			{
				adjust = ep->mark - i;
				ed_ungetchar(ep->ed,cntl('D'));
				continue;
			}
			adjust = i - ep->mark;
			ed_ungetchar(ep->ed,usrerase);
			continue;
		case cntl('D') :
			ep->mark = i;
			if (killing)
				kptr = &kstack[genlen(kstack)];	/* append here */
			else
				kptr = kstack;
			killing = 2;			/* we are now killing */
			while ((count--)&&(eol>0)&&(i<eol))
			{
				*kptr++ = out[i];
				eol--;
				while(1)
				{
					if ((out[i] = out[(i+1)])==0)
						break;
					i++;
				}
				i = cur;
			}
			*kptr = '\0';
			goto update;
		case cntl('C') :
		case cntl('F') :
		{
			int cntlC = (c==cntl('C'));
			while (count-- && eol>i)
			{
				if (cntlC)
				{
					c = out[i];
#if SHOPT_MULTIBYTE
					if((c&~STRIP)==0 && islower((unsigned char)c))
#else
					if(islower((unsigned char)c))
#endif /* SHOPT_MULTIBYTE */
					{
						c += 'A' - 'a';
						out[i] = (genchar)c;
					}
				}
				i++;
			}
			goto update;
		}
		case cntl(']') :
			c = ed_getchar(ep->ed,1);
			if ((count == 0) || (count > eol))
			{
				beep();
				continue;
			}
			if (out[i])
				i++;
			while (i < eol)
			{
				if (out[i] == c && --count==0)
					goto update;
				i++;
			}
			i = 0;
			while (i < cur)
			{
				if (out[i] == c && --count==0)
					break;
				i++;
			};

update:
			cur = i;
			draw(ep,UPDATE);
			continue;

		case cntl('B') :
			if (count > i)
				count = i;
			i -= count;
			goto update;
		case cntl('T') :
			if ((sh_isoption(SH_EMACS))&& (eol!=i))
				i++;
			if (i >= 2)
			{
				c = out[i - 1];
				out[i-1] = out[i-2];
				out[i-2] = (genchar)c;
			}
			else
			{
				if(sh_isoption(SH_EMACS))
					i--;
				beep();
				continue;
			}
			goto update;
		case cntl('A') :
			i = 0;
			goto update;
		case cntl('E') :
			i = eol;
			goto update;
		case cntl('U') :
			adjust = 4*count;
			continue;
		case KILLCHAR :
			cur = 0;
			oadjust = -1;
			/* FALLTHROUGH */
		case cntl('K') :
			if(oadjust >= 0)
			{
				killing = 2;		/* set killing signal */
				ep->mark = count;
				ed_ungetchar(ep->ed,cntl('W'));
				continue;
			}
			i = cur;
			eol = i;
			ep->mark = i;
			if (killing)			/* append to kill buffer */
				gencpy(&kstack[genlen(kstack)], &out[i]);
			else
				gencpy(kstack,&out[i]);
			killing = 2;			/* set killing signal */
			out[i] = 0;
			draw(ep,UPDATE);
			if (c == KILLCHAR)
			{
				if (ep->terminal == PAPER)
				{
					putchar(ep->ed,'\n');
					ed_putstring(ep->ed,Prompt);
				}
				c = ed_getchar(ep->ed,0);
				if (c != usrkill)
				{
					ed_ungetchar(ep->ed,c);
					continue;
				}
				if (ep->terminal == PAPER)
					ep->terminal = CRT;
				else
				{
					ep->terminal = PAPER;
					putchar(ep->ed,'\n');
					ed_putstring(ep->ed,Prompt);
				}
			}
			continue;
		case cntl('L'):
			putchar(ep->ed,'\n');
			draw(ep,REFRESH);
			continue;
		case ESC :
			vt220_save_repeat = oadjust;
		do_escape:
			adjust = escape(ep,out,oadjust);
			if(adjust > -2)
				vt220_save_repeat = 0;
			if(adjust < -1)
				adjust = -1;
			continue;
		case cntl('R') :
			search(ep,out,count);
			goto drawline;
		case cntl('P') :
#if SHOPT_EDPREDICT
			if(ep->ed->hlist)
			{
				if(ep->ed->hoff == 0)
				{
					beep();
					continue;
				}
				ep->ed->hoff--;
				goto hupdate;
			}
#endif /* SHOPT_EDPREDICT */
			if (count <= hloff)
				hloff -= count;
			else
			{
				hline -= count - hloff;
				hloff = 0;
			}
			if (hline <= hismin)
			{
				hline = hismin+1;
				beep();
				continue;
			}
			goto common;

		case cntl('O') :
			location.hist_command = hline;
			location.hist_line = hloff;
			ep->CntrlO = 1;
			c = '\n';
			goto process;
		case cntl('N') :
#if SHOPT_EDPREDICT
			if(ep->ed->hlist)
			{
				if(ep->ed->hoff >= ep->ed->hmax)
				{
					beep();
					continue;
				}
				ep->ed->hoff++;
			 hupdate:
				ed_histlist(ep->ed,*ep->ed->hlist!=0);
				draw(ep,REFRESH);
				continue;
			}
#endif /* SHOPT_EDPREDICT */
			hline = location.hist_command;	/* start at saved position */
			hloff = location.hist_line;
			location = hist_locate(sh.hist_ptr,hline,hloff,count);
			if (location.hist_command > histlines)
			{
				beep();
				location.hist_command = histlines;
				location.hist_line = ep->in_mult;
			}
			hline = location.hist_command;
			hloff = location.hist_line;
		common:
			location.hist_command = hline;	/* save current position */
			location.hist_line = hloff;
			cur = 0;
			draw(ep,UPDATE);
			hist_copy((char*)out,MAXLINE, hline,hloff);
#if SHOPT_MULTIBYTE
			ed_internal((char*)(out),out);
#endif /* SHOPT_MULTIBYTE */
		drawline:
			eol = (int)genlen(out);
			cur = eol;
			draw(ep,UPDATE);
			/* skip blank lines when going up/down in history */
			if(c==cntl('N') && hline != histlines && blankline(ep,out,0))
				ed_ungetchar(ep->ed,cntl('N'));
			else if(c==cntl('P') && hline != hismin && blankline(ep,out,0))
				ed_ungetchar(ep->ed,cntl('P'));
			continue;
		}
	}
process:
	if (c == (-1))
	{
		lookahead = 0;
		beep();
		*out = '\0';
	}
	/* ep->ehist: do not print the literal hist command after ^X^E. */
	if (!ep->ehist)
		draw(ep,FINAL);
	else
		ep->ehist = 0;
	tty_cooked(ERRIO);
	if(ed->e_nlist)
		ed->e_nlist = 0;
	stkset(sh.stk,ed->e_stkptr,ed->e_stkoff);
	if(c == '\n')
	{
		out[eol++] = '\n';
		out[eol] = '\0';
		putchar(ep->ed,'\n');
		ed_flush(ep->ed);
	}
#if SHOPT_MULTIBYTE
	ed_external(out,buff);
#endif /* SHOPT_MULTIBYTE */
	i = (int)strlen(buff);
	if (i)
		r = i;
done:
	/* avoid leaving invalid pointers to destroyed automatic variables */
	Prompt = NULL;
	drawbuff = ep->screen = ep->cursor = NULL;
	return r;
}

static void show_info(Emacs_t *ep,const char *str)
{
	genchar *out = drawbuff;
	int c;
	genchar string[MAXLINE];
	int sav_cur = cur;
	/* save current line */
	genncpy(string,out,sizeof(string)/sizeof(*string));
	*out = 0;
	cur = 0;
#if SHOPT_MULTIBYTE
	ed_internal(str,out);
#else
	gencpy(out,str);
#endif	/* SHOPT_MULTIBYTE */
	draw(ep,UPDATE);
	c = ed_getchar(ep->ed,0);
	if(c!=' ')
		ed_ungetchar(ep->ed,c);
	/* restore line */
	cur = sav_cur;
	genncpy(out,string,sizeof(string)/sizeof(*string));
	draw(ep,UPDATE);
}

static int escape(Emacs_t* ep,genchar *out,int count)
{
	int i,value;
	int digit,ch,c,d,savecur;
	digit = 0;
	value = 0;
	while ((i=ed_getchar(ep->ed,0)),digit(i))
	{
		value *= 10;
		value += (i - '0');
		digit = 1;
	}
	if (digit)
	{
		ed_ungetchar(ep->ed,i) ;
		++killing;		/* don't modify killing signal */
		return value;
	}
	value = count;
	if(value<0)
		value = 1;
	switch(ch=i)
	{
		case cntl('V'):
			show_info(ep,fmtident(e_version));
			return -1;
		case ' ':
			ep->mark = cur;
			return -1;

		case '+':		/* M-+ = append next kill */
			killing = 2;
			return -1;	/* no argument for next command */

		case 'p':	/* M-p == ^W^Y (copy stack == kill & yank) */
			ed_ungetchar(ep->ed,cntl('Y'));
			ed_ungetchar(ep->ed,cntl('W'));
			killing = 0;	/* start fresh */
			return -1;

		case 'l':	/* M-l == lowercase */
		case 'd':	/* M-d == delete word */
		case 'c':	/* M-c == uppercase */
		case 'f':	/* M-f == move cursor forward one word */
		forward:
		{
			i = cur;
			while(value-- && i<eol)
			{
				while ((out[i])&&(!isword(i)))
					i++;
				while ((out[i])&&(isword(i)))
					i++;
			}
			if(ch=='l')
			{
				value = i-cur;
				while (value-- > 0)
				{
					i = out[cur];
#if SHOPT_MULTIBYTE
					if((i&~STRIP)==0 && isupper((unsigned char)i))
#else
					if(isupper((unsigned char)i))
#endif /* SHOPT_MULTIBYTE */
					{
						i += 'a' - 'A';
						out[cur] = (genchar)i;
					}
					cur++;
				}
				draw(ep,UPDATE);
				return -1;
			}

			else if(ch=='f')
				goto update;
			else if(ch=='c')
			{
				ed_ungetchar(ep->ed,cntl('C'));
				return i-cur;
			}
			else
			{
				if (i-cur)
				{
					ed_ungetchar(ep->ed,cntl('D'));
					++killing;	/* keep killing signal */
					return i-cur;
				}
				beep();
				return -1;
			}
		}

		case 'b':	/* M-b == go backward one word */
		case DELETE :
		case '\b':
		case 'h':	/* M-h == delete the previous word */
		backward:
		{
			i = cur;
			while(value-- && i>0)
			{
				i--;
				while ((i>0)&&(!isword(i)))
					i--;
				while ((i>0)&&(isword(i-1)))
					i--;
			}
			if(ch=='b')
				goto update;
			else
			{
				ed_ungetchar(ep->ed,usrerase);
				++killing;
				return cur-i;
			}
		}

		case '>':
			ed_ungetchar(ep->ed,cntl('N'));
			if (ep->in_mult)
			{
				location.hist_command = histlines;
				location.hist_line = ep->in_mult - 1;
			}
			else
			{
				location.hist_command = histlines - 1;
				location.hist_line = 0;
			}
			return 0;

		case '<':
			ed_ungetchar(ep->ed,cntl('P'));
			hloff = 0;
			hline = hismin + 1;
			return 0;

		case '#':
			ed_ungetchar(ep->ed,'\n');
			ed_ungetchar(ep->ed,(out[0]=='#')?cntl('D'):'#');
			ed_ungetchar(ep->ed,cntl('A'));
			return -1;
		case '_' :
		case '.' :
		{
			genchar name[MAXLINE];
			char buf[MAXLINE];
			char *ptr;
			ptr = hist_word(buf,MAXLINE,(count?count:-1));
			if(ptr==NULL)
			{
				beep();
				break;
			}
			if ((eol - cur) >= (ssize_t)sizeof(name))
			{
				beep();
				return -1;
			}
			ep->mark = cur;
			gencpy(name,&out[cur]);
			while(*ptr)
			{
				out[cur++] = *ptr++;
				eol++;
			}
			gencpy(&out[cur],name);
			draw(ep,UPDATE);
			return -1;
		}

#if SHOPT_EDPREDICT
		case '\n':  case '\t':
			if(!ep->ed->hlist)
			{
				beep();
				break;
			}
			if(ch=='\n')
				ed_ungetchar(ep->ed,'\n');
#endif /* SHOPT_EDPREDICT */
			/* FALLTHROUGH */
		/* file name expansion */
		case ESC :
#if SHOPT_EDPREDICT
			if(ep->ed->hlist)
			{
				value += ep->ed->hoff;
				if(value > ep->ed->nhlist)
					beep();
				else
				{
					value = histlines - ep->ed->hlist[value-1]->index;
					ed_histlist(ep->ed,0);
					ed_ungetchar(ep->ed,cntl('P'));
					return(value);
				}
			}
#endif /* SHOPT_EDPREDICT */
			i = '\\';	/* filename completion */
			/* FALLTHROUGH */
		case '*':		/* filename expansion */
		case '=':	/* escape = - list all matching file names */
		{
			if(cur<1 || blankline(ep,out,1))
			{
				beep();
				return -1;
			}
			savecur = cur;
			while(isword(cur))
				cur++;
			ch = i;
			if(i=='\\' && out[cur-1]=='/')
				i = '=';
			if(ed_expand(ep->ed,(char*)out,&cur,&eol,ch,count) < 0)
			{
				cur = savecur;
				if(ep->ed->e_tabcount==1)
				{
					ep->ed->e_tabcount=2;
					ed_ungetchar(ep->ed,'\t');
					return -1;
				}
				beep();
			}
			else if(i=='=' || (i=='\\' && out[cur-1]=='/'))
			{
				if(ch == '=' && count == -1 && ep->ed->e_nlist > 1)
					cur = savecur;
				draw(ep,REFRESH);
				if(count>0 || i=='\\')
					ep->ed->e_tabcount=0;
				else
				{
					i=ed_getchar(ep->ed,0);
					ed_ungetchar(ep->ed,i);
					if(digit(i))
						ed_ungetchar(ep->ed,ESC);
				}
			}
			else
			{
				if(i=='\\' && cur>ep->mark && (out[cur-1]=='/' || out[cur-1]==' '))
					ep->ed->e_tabcount=0;
				draw(ep,UPDATE);
			}
			return -1;
		}

		/* search back for character */
		case cntl(']'):	/* feature not in book */
		{
			int chr = ed_getchar(ep->ed,1);
			if ((value == 0) || (value > eol))
			{
				beep();
				return -1;
			}
			i = cur;
			if (i > 0)
				i--;
			while (i >= 0)
			{
				if (out[i] == chr && --value==0)
					goto update;
				i--;
			}
			i = eol;
			while (i > cur)
			{
				if (out[i] == chr && --value==0)
					break;
				i--;
			};

		}
		update:
			cur = i;
			draw(ep,UPDATE);
			return -1;
		case cntl('L'): /* clear screen */
		{
			Shopt_t	o = sh.options;
			sigblock(SIGINT);
			sh_offoption(SH_RESTRICTED);
			sh_offoption(SH_VERBOSE);
			sh_offoption(SH_XTRACE);
			sh_trap("\\command -p tput clear 2>/dev/null",0);
			sh.options = o;
			sigrelease(SIGINT);
			draw(ep,REFRESH);
			return -1;
		}
		case '[':	/* feature not in book */
		case 'O':	/* after running top <ESC>O instead of <ESC>[ */
			switch(i=ed_getchar(ep->ed,1))
			{
			    case 'A':
				/* VT220 up arrow */
#if SHOPT_EDPREDICT
				if(!ep->ed->hlist && cur>0 && eol==cur && (cur<(MAXLINE-2) || ep->prevdirection == -2))
#else
				if(cur>0 && eol==cur && (cur<(MAXLINE-2) || ep->prevdirection == -2))
#endif /* SHOPT_EDPREDICT */
				{
					/* perform a reverse search based on the current command line */
					if(ep->lastdraw==APPEND)
					{
						out[cur] = 0;
						gencpy((genchar*)lstring+1,out);
#if SHOPT_MULTIBYTE
						ed_external((genchar*)lstring+1,lstring+1);
#endif /* SHOPT_MULTIBYTE */
						*lstring = '^';
						ep->prevdirection = -2;
					}
					if(*lstring)
					{
						ed_ungetchar(ep->ed,'\r');
						ed_ungetchar(ep->ed,cntl('R'));
						return -2;
					}
				}
				*lstring = 0;
				ed_ungetchar(ep->ed,cntl('P'));
				return -2;
			    case 'B':
				/* VT220 down arrow */
				ed_ungetchar(ep->ed,cntl('N'));
				return -2;
			    case 'C':
				/* VT220 right arrow */
				ed_ungetchar(ep->ed,cntl('F'));
				return -2;
			    case 'D':
				/* VT220 left arrow */
				ed_ungetchar(ep->ed,cntl('B'));
				return -2;
			    case 'H':
				/* VT220 Home key */
				ed_ungetchar(ep->ed,cntl('A'));
				return -2;
			    case 'F':
			    case 'Y':
				/* VT220 End key */
				ed_ungetchar(ep->ed,cntl('E'));
				return -2;
			    case '1':
			    case '7':
				/*
				 * ed_getchar() can only be run once on each character
				 * and shouldn't be used on non-existent characters.
				 */
				ch = ed_getchar(ep->ed,1);
				if(ch == '~')
				{ /* Home key */
					ed_ungetchar(ep->ed,cntl('A'));
					return -2;
				}
				else if(i == '1' && ch == ';')
				{
					c = ed_getchar(ep->ed,1);
					if(c == '3' || c == '5' || c == '9') /* 3 == Alt, 5 == Ctrl, 9 == iTerm2 Alt */
					{
						d = ed_getchar(ep->ed,1);
						switch(d)
						{
						    case 'D': /* Ctrl/Alt-Left arrow (go back one word) */
							ch = 'b';
							goto backward;
						    case 'C': /* Ctrl/Alt-Right arrow (go forward one word) */
							ch = 'f';
							goto forward;
						}
						ed_ungetchar(ep->ed,d);
					}
					ed_ungetchar(ep->ed,c);
				}
				ed_ungetchar(ep->ed,ch);
				ed_ungetchar(ep->ed,i);
				return -2;
			    case '2': /* Insert key */
				ch = ed_getchar(ep->ed,1);
				if(ch == '~')
				{
					ed_ungetchar(ep->ed, cntl('V'));
					return -2;
				}
				ed_ungetchar(ep->ed,ch);
				ed_ungetchar(ep->ed,i);
				return -2;
			    case '3':
				ch = ed_getchar(ep->ed,1);
				if(ch == '~')
				{	/*
					 * VT220 forward-delete key.
					 * Since ERASECHAR and EOFCHAR are usually both mapped to ^D, we
					 * should only issue ERASECHAR if there is something to delete,
					 * otherwise forward-delete on empty line will terminate the shell.
					 */
					if(cur < eol)
						ed_ungetchar(ep->ed,ERASECHAR);
					return -2;
				}
				else if(ch == ';')
				{
					c = ed_getchar(ep->ed,1);
					if(c == '5')
					{
						d = ed_getchar(ep->ed,1);
						if(d == '~')
						{
							/* Ctrl-Delete (delete next word) */
							ch = 'd';
							goto forward;
						}
						ed_ungetchar(ep->ed,d);
					}
					ed_ungetchar(ep->ed,c);
				}
				ed_ungetchar(ep->ed,ch);
				ed_ungetchar(ep->ed,i);
				return -2;
			    case '5':  /* Haiku terminal Ctrl-Arrow key */
				ch = ed_getchar(ep->ed,1);
				switch(ch)
				{
				    case 'D': /* Ctrl-Left arrow (go back one word) */
					ch = 'b';
					goto backward;
				    case 'C': /* Ctrl-Right arrow (go forward one word) */
					ch = 'f';
					goto forward;
				}
				ed_ungetchar(ep->ed,ch);
				ed_ungetchar(ep->ed,i);
				return -2;
			    case '4':
			    case '8': /* rxvt */
				ch = ed_getchar(ep->ed,1);
				if(ch == '~')
				{
					/* End key */
					ed_ungetchar(ep->ed,cntl('E'));
					return -2;
				}
				ed_ungetchar(ep->ed,ch);
				/* FALLTHROUGH */
			    default:
				ed_ungetchar(ep->ed,i);
			}
			i = '_';
			/* FALLTHROUGH */

		default:
			/* look for user defined macro definitions */
			if(ed_macro(ep->ed,i))
				return count;	/* pass argument to macro */
			beep();
			/* FALLTHROUGH */
	}
	return -1;
}


/*
 * This routine process all commands starting with ^X
 */

static void xcommands(Emacs_t *ep,int count)
{
	int i = ed_getchar(ep->ed,0);
	NOT_USED(count);
	switch(i)
	{
		case cntl('X'):	/* exchange dot and mark */
			if (ep->mark > eol)
				ep->mark = eol;
			i = ep->mark;
			ep->mark = cur;
			cur = i;
			draw(ep,UPDATE);
			return;

		case cntl('E'):	/* invoke emacs on current command */
			if(eol>=0 && sh.hist_ptr)
			{
				if(blankline(ep,drawbuff,1))
				{
					cur = 0;
					eol = 1;
					drawbuff[cur] = '\n';
					drawbuff[eol] = '\0';
				}
				else
				{
					drawbuff[eol] = '\n';
					drawbuff[eol+1] = '\0';
				}
			}
			/* If hist_eof is not used here, activity in a
			 * separate session could result in the wrong
			 * line being edited. */
			if(hline == histlines && sh.hist_ptr)
			{
				hist_eof(sh.hist_ptr);
				histlines = sh.hist_ptr->histind;
				hline = histlines;
				if(histlines >= sh.hist_ptr->histsize)
					hist_flush(sh.hist_ptr);
			}
			/* Do not print the literal hist command. */
			ep->ehist = 1;
			if(ed_fulledit(ep->ed)==-1)
			{
				ep->ehist = 0;
				beep();
			}
			else
			{
#if SHOPT_MULTIBYTE
				ed_internal((char*)drawbuff,drawbuff);
#endif /* SHOPT_MULTIBYTE */
				ed_ungetchar(ep->ed,'\n');
			}
			return;

		case cntl('H'):		/* ^X^H show history info */
			{
				char hbuf[MAXLINE];

				strcpy(hbuf, "Current command ");
				strcat(hbuf, fmtint(hline,0));
				if (hloff)
				{
					strcat(hbuf, " (line ");
					strcat(hbuf, fmtint(hloff+1,0));
					strcat(hbuf, ")");
				}
				if ((hline != location.hist_command) ||
				    (hloff != location.hist_line))
				{
					strcat(hbuf, "; Previous command ");
					strcat(hbuf, fmtint(location.hist_command,0));
					if (location.hist_line)
					{
						strcat(hbuf, " (line ");
						strcat(hbuf, fmtint(location.hist_line+1,0));
						strcat(hbuf, ")");
					}
				}
				show_info(ep,hbuf);
				return;
			}

#if !_AST_release			/* debugging, modify as required */
		case cntl('D'):		/* ^X^D show debugging info */
			{
				char debugbuf[MAXLINE];

				strcpy(debugbuf, "count=");
				strcat(debugbuf, fmtint(count,0));
				strcat(debugbuf, " eol=");
				strcat(debugbuf, fmtint(eol,0));
				strcat(debugbuf, " cur=");
				strcat(debugbuf, fmtint(cur,0));
				strcat(debugbuf, " crallowed=");
				strcat(debugbuf, fmtint(crallowed,0));
				strcat(debugbuf, " plen=");
				strcat(debugbuf, fmtint(plen,0));
				strcat(debugbuf, " w_size=");
				strcat(debugbuf, fmtint(w_size,0));

				show_info(ep,debugbuf);
				return;
			}
#endif /* debugging code */

		default:
			beep();
			return;
	}
}


/*
 * This function is used to perform reverse searches.
 */

static void search(Emacs_t* ep,genchar *out,int direction)
{
	int i,sl;
	genchar str_buff[MAXLINE];
	genchar *string = drawbuff;
	/* save current line */
	int sav_cur = cur;
	genncpy(str_buff,string,sizeof(str_buff)/sizeof(*str_buff));
	string[0] = '^';
	string[1] = 'R';
	string[2] = ':';
	string[3] = ' ';
	string[4] = '\0';
	sl = 4;
	cur = sl;
	draw(ep,UPDATE);
	while ((i = ed_getchar(ep->ed,1))&&(i != '\r')&&(i != '\n'))
	{
		if(sl >= MAXLINE-3)
		{
			/* search string longer than the maximum line length: ignore it */
			beep();
			continue;
		}
		if (i==usrerase || i==DELETE || i=='\b' || i==ERASECHAR)
		{
			if (sl > 4)
			{
				string[--sl] = '\0';
				cur = sl;
				draw(ep,UPDATE);
			}
			else
				goto restore;
			continue;
		}
		if(i == ep->ed->e_intr || i == cntl('G'))  /* end reverse search */
			goto restore;
		if (i==usrkill)
		{
			beep();
			goto restore;
		}
		if (!sh_isoption(SH_NOBACKSLCTRL))
		{
			while (i == '\\')
			{
				/*
				 * Append the backslash to the command line, then escape
				 * the next control character. Repeat the loop if the
				 * next input is another backslash (otherwise every
				 * second backslash is skipped).
				 */
				string[sl++] = '\\';
				string[sl] = '\0';
				cur = sl;
				draw(ep,APPEND);
				i = ed_getchar(ep->ed,1);

				/* Backslashes don't affect newlines */
				if (i == '\n' || i == '\r')
					goto skip;
				else if (i == usrerase || !sh_isprint(i))
					string[--sl] = '\0';
			}
		}
		string[sl++] = (genchar)i;
		string[sl] = '\0';
		cur = sl;
		draw(ep,APPEND);
	}
	skip:
	i = (int)genlen(string);
	if(ep->prevdirection == -2 && i!=4 || direction!=1)
		ep->prevdirection = -1;
	if (direction < 1)
	{
		ep->prevdirection = -ep->prevdirection;
		direction = 1;
	}
	else
		direction = -1;
	if (i != 4)
	{
#if SHOPT_MULTIBYTE
		ed_external(string,(char*)string);
#endif /* SHOPT_MULTIBYTE */
		strncopy(lstring,((char*)string)+4,MAXEXTLINE-1);
		lstring[MAXEXTLINE-1] = 0;
		ep->prevdirection = direction;
	}
	else
		direction = ep->prevdirection ;
	location = hist_find(sh.hist_ptr,(char*)lstring,hline,1,direction);
	i = location.hist_command;
	if(i>0)
	{
		hline = i;
		hloff = location.hist_line = 0;	/* display first line of multi line command */
		hist_copy((char*)out,MAXLINE, hline,hloff);
#if SHOPT_MULTIBYTE
		ed_internal((char*)out,out);
#endif /* SHOPT_MULTIBYTE */
		return;
	}
	if (i < 0)
	{
		beep();
		location.hist_command = hline;
		location.hist_line = hloff;
	}
restore:
	genncpy(string,str_buff,sizeof(str_buff)/sizeof(*str_buff));
	cur = sav_cur;
	return;
}


/* Adjust screen to agree with inputs: logical line and cursor */
/* If 'first' assume screen is blank */
/* Prompt is always kept on the screen */

static void draw(Emacs_t *ep,Draw_t option)
{
#define NORMAL ' '
#define LOWER  '<'
#define BOTH   '*'
#define UPPER  '>'

	genchar *sptr;			/* Pointer within screen */
	genchar nscreen[2*MAXLINE];	/* New entire screen */
	genchar *ncursor;		/* New cursor */
	genchar *nptr;			/* Pointer to New screen */
	char  longline;			/* Line overflow */
	genchar *logcursor;
	genchar *nscend;		/* end of logical screen */
	int i;

	nptr = nscreen;
	sptr = drawbuff;
	logcursor = sptr + cur;
	longline = NORMAL;
	ep->lastdraw = (char)option;

	if (option == FIRST || option == REFRESH)
	{
		ep->overflow = NORMAL;
		ep->cursor = ep->screen;
		ep->ed->e_pcur = 0;
		ep->offset = 0;
		ep->cr_ok = crallowed;
		if (option == FIRST)
		{
			ep->scvalid = 1;
			return;
		}
		*ep->cursor = '\0';
		ed_putstring(ep->ed,Prompt);	/* start with prompt */
	}

	/*********************
	 Do not update screen if pending characters
	**********************/

	if ((lookahead)&&(option != FINAL))
	{
		ep->scvalid = 0; /* Screen is out of date, APPEND will not work */
		return;
	}

	/***************************************
	If in append mode, cursor at end of line, screen up to date,
	the previous character was a 'normal' character,
	and the window has room for another character,
	then output the character and adjust the screen only.
	*****************************************/

	if(logcursor > drawbuff)
		i = *(logcursor-1);	/* last character inserted */
	else
		i = 0;
#if SHOPT_EDPREDICT
	if(option==FINAL)
	{
		if(ep->ed->hlist)
			ed_histlist(ep->ed,0);
	}
	else if((option==UPDATE||option==APPEND) && drawbuff[0]=='#' && cur>1 && cur==eol && drawbuff[cur-1]!='*')
	{
		int		n;
		drawbuff[cur+1]=0;
#   if SHOPT_MULTIBYTE
		ed_external(drawbuff,(char*)drawbuff);
#   endif /* SHOPT_MULTIBYTE */
		n = ed_histgen(ep->ed,(char*)drawbuff);
#   if SHOPT_MULTIBYTE
		ed_internal((char*)drawbuff,drawbuff);
#   endif /* SHOPT_MULTIBYTE */
		if(ep->ed->hlist)
		{
			ed_histlist(ep->ed,n);
			ed_putstring(ep->ed,Prompt);
			ed_setcursor(ep->ed,ep->screen,0,ep->cursor-ep->screen, 0);
		}
		else
			ed_ringbell();

		}
#endif /* SHOPT_EDPREDICT */

	if ((option == APPEND)&&(ep->scvalid)&&(*logcursor == '\0')&&
	    sh_isprint(i)&&((ep->cursor-ep->screen)<(w_size-1)))
	{
		putchar(ep->ed,i);
		*ep->cursor++ = (genchar)i;
		*ep->cursor = '\0';
		ep->ed->e_pcur = ep->ed->e_peol = (int)(ep->cursor - ep->screen);
		return;
	}

	/* copy the line */
	ncursor = nptr + ed_virt_to_phys(ep->ed,sptr,nptr,cur,0,0);
	nptr += genlen(nptr);
	sptr += genlen(sptr);
	nscend = nptr - 1;
	if(sptr == logcursor)
		ncursor = nptr;

	/*********************
	 Does ncursor appear on the screen?
	 If not, adjust the screen offset so it does.
	**********************/

	i = (int)(ncursor - nscreen);
	if ((ep->offset && i<=ep->offset)||(i >= (ep->offset+w_size)))
	{
		/* Center the cursor on the screen */
		ep->offset = i - (w_size>>1);
		if (--ep->offset < 0)
			ep->offset = 0;
	}

	/*********************
	 Is the range of screen[0] through screen[w_size] up-to-date
	 with nscreen[offset] through nscreen[offset+w_size] ?
	 If not, update as need be.
	***********************/

	nptr = &nscreen[ep->offset];
	sptr = ep->screen;
	i = w_size;
	while (i-- > 0)
	{
		if (*nptr == '\0')
		{
			*(nptr + 1) = '\0';
			*nptr = ' ';
		}
		if (*sptr == '\0')
		{
			*(sptr + 1) = '\0';
			*sptr = ' ';
		}
		if (*nptr == *sptr)
		{
			nptr++;
			sptr++;
			continue;
		}
		setcursor(ep,(int)(sptr-ep->screen),*nptr);
		*sptr++ = *nptr++;
#if SHOPT_MULTIBYTE
		while(*nptr==MARKER)
		{
			if(*sptr=='\0')
				*(sptr + 1) = '\0';
			*sptr++ = *nptr++;
			i--;
			ep->cursor++;
		}
#endif /* SHOPT_MULTIBYTE */
	}
	if(ep->ed->e_multiline && option == REFRESH)
		ed_setcursor(ep->ed, ep->screen, ep->ed->e_peol, ep->ed->e_peol, -1);

	/******************

	Screen overflow checks

	********************/

	if (nscend >= &nscreen[ep->offset+w_size])
	{
		if (ep->offset > 0)
			longline = BOTH;
		else
			longline = UPPER;
	}
	else
	{
		if (ep->offset > 0)
			longline = LOWER;
	}

	/* Update screen overflow indicator if need be */

	if (longline != ep->overflow)
	{
		setcursor(ep,w_size,longline);
		ep->overflow = longline;
	}
	i = (int)((ncursor-nscreen) - ep->offset);
	setcursor(ep,i,0);
	if(option==FINAL && ep->ed->e_multiline)
		setcursor(ep,(int)(nscend+1-nscreen),0);
	ep->scvalid = 1;
	return;
}

/*
 * Print the prompt and force a total refresh.
 * This is used from edit.c for redrawing the command line upon SIGWINCH.
 */

void emacs_redraw(void *vp)
{
	Emacs_t	*ep = (Emacs_t*)vp;
	draw(ep, REFRESH);
	ed_flush(ep->ed);
}

/*
 * put the cursor to the <newp> position within screen buffer
 * if <c> is non-zero then output this character
 * cursor is set to reflect the change
 */

static void setcursor(Emacs_t *ep,int newp,int c)
{
	int oldp = (int)(ep->cursor - ep->screen);
	newp  = ed_setcursor(ep->ed, ep->screen, oldp, newp, 0);
	if(c)
	{
		putchar(ep->ed,c);
		newp++;
	}
	ep->cursor = ep->screen+newp;
	ep->ed->e_pcur = newp;
	return;
}

#if SHOPT_MULTIBYTE
static int _isword(int c)
{
#if _lib_iswalnum
	return iswalnum((wint_t)c) || c=='_';
#else
	return (c&~STRIP) || isalnum((unsigned char)c) || c=='_';
#endif
}
#endif /* SHOPT_MULTIBYTE */

/*
 * determine if the command line is blank (empty or all whitespace)
 */
static int blankline(Emacs_t *ep, genchar *out, int uptocursor)
{
	int x;
	ep->mark = cur;
	for(x=0; uptocursor ? (x < cur) : (x <= eol); x++)
		if(!sh_isspace(out[x]))
			return 0;
	return 1;
}

#else
NoN(emacs)
#endif /* SHOPT_ESH */
