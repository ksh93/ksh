########################################################################
#                                                                      #
#               This software is part of the ast package               #
#          Copyright (c) 1982-2012 AT&T Intellectual Property          #
#          Copyright (c) 2020-2026 Contributors to ksh 93u+m           #
#                      and is licensed under the                       #
#                 Eclipse Public License, Version 2.0                  #
#                                                                      #
#                A copy of the License is available at                 #
#      https://www.eclipse.org/org/documents/epl-2.0/EPL-2.0.html      #
#         (with md5 checksum 84283fa8859daf213bdda5a9f8d1be1d)         #
#                                                                      #
#                  David Korn <dgk@research.att.com>                   #
#                  Martijn Dekker <martijn@inlv.org>                   #
#            Johnothan King <johnothanking@protonmail.com>             #
#                Govind Kamat <govind_kamat@yahoo.com>                 #
#               K. Eugene Carlson <kvngncrlsn@gmail.com>               #
#                      Phi <phi.debian@gmail.com>                      #
#                   Spenser Truex <truex@equwal.com>                   #
#                                                                      #
########################################################################

unset _FUNCTION_ENCLOSE
. "${SHTESTS_COMMON:-${0%/*}/_common}"
SETUP_TESTS

# These are tests for the interactive shell, run in a pseudoterminal utility
# called 'pty', which allows for scripting interactive sessions and which is
# installed in arch/*/bin while building.
#
# Hints for writing correct and robust pty tests:
#
# - Read the manual by running: arch/*/bin/pty --man
# - Temporarily passing --debug=1 to a tst function call (as in:
#   tst --debug=1 $LINENO <<"!") is extremely helpful to see what output is
#   actually produced; make sure all of it is read back and verified in the
#   correct order.
# - Use a global delay (d) of 50ms; this works best with parallel testing.
#   (Done with --delay=50 in the pty invocation itself; use d to override)
# - Start all tests with an L (label) command for clear failure diagnostics.
# - The trickiest part of the tests is avoiding typeahead in the pty
#   dialogue. Strictly following the points below should help with this:
#   * Peek (p) for *all* the prompts before typing (w).
#   * No need to backslash-escape regex characters in 'w' and 'c' strings;
#     only C-style escapes like \n, plus \E and \cn, are converted there,
#     so only the backslash itself needs escaping. The 'p' (peek) command
#     takes literal text so no escaping is needed at all. However, the
#     readback check commands 'r' and 'u' take a full extended regular
#     expression (ERE) with additional processing of C-style escapes.
#   * Read back (r) *all* the typed command lines after each write (w) to
#     avoid synchronisation problems. A partial regex is fine here, it's
#     just for syncing.
#	> The command line that is read back is what would be physically
#	  displayed on the terminal at the end of the write (including the
#	  preceding prompt); this is relevant when writes move the cursor and
#	  insert or delete characters.
#	> If the write leaves the terminal cursor somewhere other than one
#	  past the end of the line, then only the typing echo that is to the
#	  left of the cursor is read back.
#   * Consistently use \r?\n$ (optional CR, mandatory LF) for the
#     end-of-line anchor in readback (r) regexes.
#   * Read back and verify *all* the output in correct order (r), including
#     error messages and any other expected output.
#   * Unless there is a good reason, avoid 'u' commands, which skip arbitrary
#     output until something matches and can therefore miss failures.
#   * Before reading the results of a signal, sleep extra (s 100), as signal
#     processing is prone to being delayed under high system load. For example,
#     this applies when sending SIGTSTP (^Z) and then reading back a line
#     matching (Stopped|Suspended).
# - Doing all the above correctly should usually remove the need to sleep for
#   extra delays (s), though there are exceptions to that.
# - Do not globally set the locale; these tests must pass for all locales.
#   Tests specific to UTF-8 locales can be skipped when not in a UTF-8 locale:
#	[[ ${LC_ALL:-${LC_CTYPE:-${LANG:-}}} =~ [Uu][Tt][Ff]-?8 ]] && ...
# - The tests type ^H to erase and ^X to kill, so the terminal that pty creates
#   for them needs those characters set. They are passed to pty with the --tty
#   option, which runs stty(1) on the pty itself, so the settings of the real
#   terminal (if any) are left alone and do not affect the tests.

JOBMAX=32  # max number of parallel tests

((!SHOPT_SCRIPTONLY)) || { warning "interactive shell was compiled out -- tests skipped"; exit 0; }
whence -q pty || { warning "pty command not found -- tests skipped"; exit 0; }
case $(uname -s) in
AIX | Darwin | DragonFly | FreeBSD | Linux | NetBSD | MidnightBSD | OpenBSD )
	;;
* )	warning "pty not confirmed to work correctly on this system -- tests skipped"
	exit 0 ;;
esac

enum -i bool=(false true)
typeset -i bgtests=0 fgtests=0 i
bintrue=$(PATH=${DEFPATH:-$(getconf PATH)}; whence -p true)

x=$( "$SHELL" 2>&1 <<- \EOF
		trap 'exit 0' EXIT
		bintrue=$(PATH=${DEFPATH:-$(getconf PATH)}; whence -p true)
		set -o monitor
		{
			eval $'command set -o vi 2>/dev/null\npty $bintrue'
		} < /dev/null & pid=$!
		jobs
		kill $$
	EOF
)
[[ $x == *Stop* ]] && err_exit "monitor mode enabled incorrectly causes job to stop (got $(printf %q "$x"))"

bool xtrace
if	[[ -o xtrace ]]
then	debug=--debug=1
	xtrace=true
else	debug=
	xtrace=false
fi

function tst
{
	bool noparallel=$xtrace
	while	[[ $1 == -* ]]
	do	case $1 in
		--)	shift
			break
			;;
		--debug)
			typeset debug=--debug=1
			;;
		--debug=*)
			typeset debug=$1
			;;
		--noparallel)
			noparallel=true
			;;
		-*)
			print -r "$0: tst: $1: unknown option" >&2
			exit $(((++Errors) < 125 ? Errors : 125))
		esac
		shift
	done
	# a 4 second read timeout (--timeout=4000) is needed to avoid intermittent failures under high system load
	if	((noparallel))
	then	((fgtests++))
		export HISTFILE=$tmp/pty_history_fg_$fgtests
		{
			print $1  # lineno
			pty $debug --dialogue --no-inherit-size --messages='/dev/fd/1' --delay=50 --timeout=4000 \
				--tty='erase ^H kill ^X' "$SHELL"
		} | chk
	else	((bgtests++))
		export HISTFILE=$tmp/pty_history_bg_$bgtests
		{
			print $1  # lineno
			pty $debug --dialogue --no-inherit-size --messages='/dev/fd/1' --delay=50 --timeout=4000 \
				--tty='erase ^H kill ^X' "$SHELL" &
		} >pty_$bgtests.out
	fi
}

function chk
{
	typeset -i lineno offset
	typeset text

	read lineno
	while	read -r text
	do	if	[[ $text == *debug* ]]
		then	print -u2 -r -- "$text"
		else	case $text in
			line\ +([[:digit:]]):*)
				# no L command in test, so no label in diagnostic
				offset=${text/line +([[:digit:]]):*/\1}
				err\_exit "$lineno" "${text/line $offset:/line $(( lineno + offset)):}"
				;;
			*)
				offset=${text/*: line +([[:digit:]]):*/\1}
				err\_exit "$lineno" "${text/: line $offset:/: line $(( lineno + offset)):}"
				;;
			esac
		fi
	done
}

# VISUAL, or if that is not set, EDITOR, automatically sets vi, gmacs or emacs mode if
# its value matches *[Vv][Ii]*, *gmacs* or *macs*, respectively. See put_ed() in init.c.
unset EDITOR
if	((SHOPT_VSH))
then	export VISUAL=vi
elif	((SHOPT_ESH))
then	export VISUAL=emacs
else	unset VISUAL
fi
export PS1=':test-!: ' PS2='> ' PS4=': ' ENV=/./dev/null EXINIT= TERM=dumb

if	! pty $bintrue < /dev/null
then	warning "pty command hangs on $bintrue -- tests skipped"
	exit 0
fi

# ksh invokes tput(1) to get terminal escape sequences necessary for multiline editing.
# If tput is not available, tests requiring multiline editing would fail.
typeset -si multiline
command -pv tput >/dev/null
if	! let "multiline = ! $?"
then	warning "tput(1) not available on default path; tests that require multiline editing are skipped"
fi

# ensure this script waits until all background jobs finish before exiting;
# otherwise shtests may fail to rm -rf the temp dir as jobs still write in it.
trap 'wait' EXIT

# ====== start of pty tests ======

tst $LINENO <<"!"
L POSIX sh 026(C)

# If the User Portability Utilities Option is supported:  When the
# POSIX locale is specified and a background job is suspended by a
# SIGTSTP signal then the <state> field in the output message is set to
# Stopped, Suspended, Stopped(SIGTSTP) or Suspended(SIGTSTP).

t 5000
I ^\r?\n$
p :test-1:
w sleep 60 &
u [[:digit:]]\r?\n$
p :test-2:
# A signal sent to a just-forked background job can be blocked or ignored
# until the child has finished setting itself up. To avoid intermittent
# failures under high system load, keep signalling it until it is actually
# stopped. We can tell this by the output of the 'jobs' command as it
# reports the process state the shell has reaped. We must run it in a
# subshell, as here on the left-hand side of a pipeline, otherwise 'jobs'
# would consume the job state change notification that is being tested.
# The shell only reports a job state change when it prints a prompt, which
# it does when this command line is finished.
#     NOTE: The following command line must not contain the words 'Stopped'
# or 'Suspended': its own terminal echo would then be matched by the 'u'
# below, which would incorrectly succeed even if the shell never reported
# the job state change. So search for the stems 'Stop' and 'Suspend', which
# still match either wording of the message.
w until (jobs) >jobs$$ && [[ $(<jobs$$) =~ (Stop|Suspend) ]]; do kill -TSTP $!; sleep 0.1; done
r done\r?\n$
s 100
u (Stopped|Suspended)
p :test-3:
w kill -KILL $!
w wait
s 100
u (Killed|Done)
!

tst $LINENO <<"!"
L POSIX sh 028(C)

# If the User Portability Utilities Option is supported:  When the
# POSIX locale is specified and a background job is suspended by a
# SIGTTIN signal then the <state> field in the output message is set to
# Stopped(SIGTTIN) or Suspended(SIGTTIN).

t 5000
I ^\r?\n$
p :test-1:
w sleep 60 &
u [[:digit:]]\r?\n$
p :test-2:
# See the comment in the POSIX sh 026(C) test above.
w until (jobs) >jobs$$ && [[ $(<jobs$$) =~ (Stop|Suspend) ]]; do kill -TTIN $!; sleep 0.1; done
r done\r?\n$
s 100
u (Stopped|Suspended) \(SIGTTIN\)
p :test-3:
w kill -KILL $!
w wait
s 100
u (Killed|Done)
!

tst $LINENO <<"!"
L POSIX sh 029(C)

# If the User Portability Utilities Option is supported:  When the
# POSIX locale is specified and a background job is suspended by a
# SIGTTOU signal then the <state> field in the output message is set to
# Stopped(SIGTTOU) or Suspended(SIGTTOU).

t 5000
I ^\r?\n$
p :test-1:
w sleep 60 &
u [[:digit:]]\r?\n$
p :test-2:
# See the comment in the POSIX sh 026(C) test above.
w until (jobs) >jobs$$ && [[ $(<jobs$$) =~ (Stop|Suspend) ]]; do kill -TTOU $!; sleep 0.1; done
r done\r?\n$
s 100
u (Stopped|Suspended) \(SIGTTOU\)
p :test-3:
w kill -KILL $!
w wait
s 100
u (Killed|Done)
!

mkfifo testfifo464 && tst $LINENO <<"!"
L suspend a blocked write to a FIFO
# https://github.com/ksh93/ksh/issues/464

t 5000
p :test-1:

# enclose the background job in another subshell to avoid job control output
w ( (sleep .1; echo BLOCKED) & ); echo >testfifo464
r echo >testfifo464\r?\n$

# The >testfifo464 output redirection will block in open(2) until something
# opens the FIFO for reading. Instead of sleeping some arbitrary time (which
# carries a risk of intermittent timing-related failures), read back the
# 'BLOCKED' marker that the shell writes from a quick background job shortly
# after that open(2).
s 100
r ^BLOCKED\r?\n$

# untrapped SIGTSTP (Ctrl+Z) should be ineffective here and just print ^Z
c \cZ
r \^Z

# Ctrl+C should interrupt it and trigger an error message
c \cC
s 100
u testfifo464: cannot create \[.*\]\r?\n$
p :test-2:
w echo ok
r echo ok\r?\n$
r ^ok\r?\n$
!

tst $LINENO <<"!"
L loss of here-doc in loaded function after interrupting a here-doc
# https://github.com/ksh93/ksh/issues/978

t 5000
p :test-1:
w function fn { cat <<EOF
r function fn \{ cat <<EOF\r?\n$
p >
w this is a test
r this is a test\r?\n$
p >
w EOF
r EOF\r?\n$
p >
w echo 'HERE-DOC LOST'
r echo 'HERE-DOC LOST'\r?\n$
p >
w }
r ^> \}\r?\n$
p :test-2:
w sleep 3
r sleep 3\r?\n$
s 40
c \cC
p ^C:test-3:
w fn
r fn\r?\n$
r ^this is a test\r?\n$
r ^HERE-DOC LOST\r?\n$
!

tst $LINENO <<"!"
L notify job state changes

# 'set -b' should immediately notify the user about job state changes.

t 5000
p :test-1:
w set -b; sleep .2 &
r set -b; sleep .2 &\r?\n$
u ^\[1\][[:blank:]]+[[:digit:]]+\r?\n$
s 100
u Done
!

tst $LINENO <<"!"
L POSIX sh 091(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in insert mode an entered
# character other than <newline>, erase, interrupt, kill, control-V,
# control-W, backslash \ (followed by erase or kill), end-of-file and
# <ESC> is inserted in the current command line.

p :test-1:
c echo h
c ell
w o
r echo hello\r?\n$
r ^hello\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L POSIX sh 093(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  After termination of a previous
# command, sh is entered in insert mode.

p :test-1:
w echo hello\E
# the ESC moves the cursor one to the left, so the command line's last 'o' is not read back
r echo hell\r?\n$
r ^hello\r?\n$
p :test-2:
c echo goo
c dby
w e
r echo goodbye\r?\n$
r ^goodbye\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L POSIX sh 094(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in insert mode an <ESC>
# switches sh into command mode.

p :test-1:
c echo he
c \E
c a
w llo
r echo hello\r?\n$
r ^hello\r?\n$
!

tst $LINENO <<"!"
L POSIX sh 096(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in command mode the
# interrupt character causes sh to terminate command line editing on
# the current command line, re-issue the prompt on the next line of the
# terminal and to reset the command history so that the command that
# was interrupted is not entered in the history.

I ^\r?\n$
p :test-1:
w echo first
p :test-2:
w stty intr ^C
p :test-3:
c echo bad\E
s 40
c \cC
w echo scrambled
p :test-4:
w history
u echo first
r stty intr \^C
r echo
r history
!

tst $LINENO <<"!"
L POSIX sh 097(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in insert mode a <newline>
# causes the current command line to be executed.

p :test-1:
c echo ok\n
u ^ok\r?\n$
!

tst $LINENO <<"!"
L POSIX sh 099(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in insert mode the interrupt
# character causes sh to terminate command line editing on the current
# command line, re-issue the prompt on the next line of the terminal
# and to reset the command history so that the command that was
# interrupted is not entered in the history.

I ^\r?\n$
p :test-1:
w echo first
u ^first
p :test-2:
w stty intr ^C
r
p :test-3:
c echo bad\cC
w echo last
p :test-4:
w history
u echo first
r stty intr \^C
r echo last
r history
!

tst $LINENO <<"!"
L POSIX sh 100(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in insert mode the kill
# character clears all the characters from the input line.

t 10000
p :test-1:
w stty kill ^X
p :test-2:
c echo bad\cX
w echo ok
u ^ok\r?\n$
!

((SHOPT_VSH || SHOPT_ESH)) && tst $LINENO <<"!"
L POSIX sh 101(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in insert mode a control-V
# causes the next character to be inserted even in the case that the
# character is a special insert mode character.
# Testing Requirements: The assertion must be tested with at least the
# following set of characters: <newline>, erase, interrupt, kill,
# control-V, control-W, end-of-file, backslash \ (followed by erase or
# kill) and <ESC>.

t 10000
p :test-1:
w stty erase ^H intr ^C kill ^X
p :test-2:
w echo erase=:\cV\cH:
u ^erase=:\r?\n$
p :test-3:
w echo kill=:\cV\cX:
u ^kill=:\cX:\r?\n$
p :test-4:
w echo control-V=:\cV\cV:
u ^control-V=:\cV:\r?\n$
p :test-5:
w echo control-W:\cV\cW:
u ^control-W:\cW:\r?\n$
p :test-6:
w echo EOF=:\cV\cD:
u ^EOF=:\004:\r?\n$
p :test-7:
w echo backslash-erase=:\\\cH:
u ^backslash-erase=:\r?\n$
p :test-8:
w echo backslash-kill=:\\\cX:
u ^backslash-kill=:\cX:\r?\n$
p :test-9:
w echo ESC=:\cV\E:
u ^ESC=:\E:\r?\n$
p :test-10:
w echo interrupt=:\cV\cC:
u ^interrupt=:\cC:\r?\n$
!

tst $LINENO <<"!"
L POSIX sh 104(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in insert mode an
# end-of-file at the beginning of an input line is interpreted as the
# end of input.

p :test-1:
w trap 'echo done >&2' EXIT
p :test-2:
s 100
c \cD
u ^done\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L POSIX sh 111(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in command mode, # inserts
# the character # at the beginning of the command line and causes the
# line to be treated as a comment and the line is entered in the
# command history.

p :test-1:
c echo save\E
s 40
c #
p :test-2:
w history
u #echo save
r history
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L POSIX sh 251(C)

# If the User Portability Utilities Option is supported and shell
# command line editing is supported:  When in command mode, then the
# command N repeats the most recent / or ? command, reversing the
# direction of the search.

p :test-1:
w echo repeat-1
u ^repeat-1\r?\n$
p :test-2:
w echo repeat-2
u ^repeat-2\r?\n$
p :test-3:
s 100
c \E
s 40
w /rep
u echo repeat-2
c n
r echo repeat-1
c N
r echo repeat-2
w dd
p :test-3:
w echo repeat-3
u ^repeat-3\r?\n$
p :test-4:
s 100
c \E
s 40
w ?rep
r echo repeat-2
c N
r echo repeat-1
c n
r echo repeat-2
c n
r echo repeat-3
!

# This test freezes the 'less' pager on OpenBSD, which is not a ksh bug.
: <<\disabled
whence -q less &&
TERM=vt100 tst $LINENO <<"!"
L process/terminal group exercise

w m=yes; while true; do echo $m-$m; done | less
u :$|:\E|lines
c \cZ
r Stopped
w fg
u yes-yes
!
disabled

# Test file name completion in vi mode
if((SHOPT_VSH)) && mkdir "/tmp/fakehome_$$" 2>/dev/null; then
# NOTE: here-doc delimiter not quoted; expansions in effect and extra backslash-escaping needed
tst $LINENO <<!
L vi mode file name completion

# Completing a file name in vi mode that contains '~' and has a
# base name the same length as the home directory's parent directory
# shouldn't fail.

p :test-1:
w set -o vi; HOME=/tmp/fakehome_$$; touch ~/testfile_$$
r \\r?\\n\$
p :test-2:
c echo ~/tes
w \\t
u ^/tmp/fakehome_$$/testfile_$$\\r?\\n\$
p :test-3:
w rm -rf /tmp/fakehome_$$
# ensure rm fully executes before hanging up
r rm -rf /tmp/fakehome_$$\\r?\\n\$
p :test-4:
!
fi # SHOPT_VSH

VISUAL='' tst $LINENO <<"!"
L raw Bourne mode literal tab characters

# If vi mode is compiled in, raw mode is handled by ed_viread() in vi.c (even
# though vi mode is off); it expands tab characters to spaces on the command
# line. Otherwise, it is handled by ed_read() in edit.c, which does not expand
# tab characters. See slowread() in io.c.

p :test-1:
w set +o emacs 2>/dev/null
p :test-2:
w true /de\tv/nu\tl\tl
r true (/de\tv/nu\tl\tl|/de       v/nu    l       l)\r?\n$
p :test-3:
!

VISUAL='' tst $LINENO <<"!"
L raw Bourne mode backslash handling

# The escaping backslash feature should be disabled in the raw Bourne mode.
# This is tested with both erase and kill characters.

p :test-1:
w set +o emacs 2>/dev/null
p :test-2:
w stty erase ^H kill ^X
p :test-3:
w true string\\\\\cH\cH
r true string\r?\n$
p :test-4:
w true incorrect\\\cXtrue correct
r true correct\r?\n$
!

set --
((SHOPT_VSH)) && set -- "$@" vi
((SHOPT_ESH)) && set -- "$@" emacs gmacs
for mode do
# NOTE: here-doc delimiter not quoted; expansions in effect and extra backslash-escaping needed
VISUAL=$mode tst $LINENO <<!
L escaping backslashes in $mode mode

# Backslashes should only be escaped if the previous input was a backslash.
# Other backslashes stored in the input buffer should be erased normally.

p :test-1:
w stty erase ^H
r stty erase \^H\r?\n$
p :test-2:
c true string\\\\\\\\
c \\cH
c \\cH
w \\cH
r true string\\r?\\n\$
!
done

tst $LINENO <<"!"
L race condition while launching external commands

# Test for bug in ksh binaries that use posix_spawn() while job control is active.
# See discussion at: https://github.com/ksh93/ksh/issues/79
#
# The 'r /dev/null' tests are deliberately not anchored as Android/Termux ls(1) insists
# on inserting colouring escape sequences regardless of the TERM or LS_COLORS env vars.

p :test-1:
w printf '%s\\n' 1 2 3 4 5 | while read; do ls /dev/null; done
r printf '%s\\n' 1 2 3 4 5 | while read; do ls /dev/null; done\r?\n$
r /dev/null
r /dev/null
r /dev/null
r /dev/null
r /dev/null
p :test-2:
!

((SHOPT_ESH)) && [[ -o ?backslashctrl ]] && tst $LINENO <<"!"
L nobackslashctrl in emacs

p :test-1:
w set -o emacs --nobackslashctrl

# --nobackslashctrl shouldn't be ignored by reverse search
p :test-2:
w \cR\\\cH\cH
r ^:test-2: \r?\n$
!

((SHOPT_ESH)) && tst $LINENO <<"!"
L emacs backslash escaping

p :test-1:
w set -o emacs

# Test for too many backslash deletions in reverse-search mode
p :test-2:
w \cRset\\\\\\\\\cH\cH\cH\cH\cH
r set -o emacs$

# \ should escape the interrupt character (usually Ctrl+C)
w true \\\cC
r true \^C
!

((SHOPT_VSH)) && touch vi_completion_A_file vi_completion_B_file && tst $LINENO <<"!"
L vi filename completion menu

p :test-1:
c ls vi_co
c \t
c \t
r ls vi_completion\r?\n$
r ^1) vi_completion_A_file\r?\n$
r ^2) vi_completion_B_file\r?\n$
w 2\t
r ls vi_completion_B_file \r?\n$
r ^vi_completion_B_file\r?\n$

# 93v- bug: tab completion writes past input buffer
# https://github.com/ksh93/ksh/issues/195

# ...reproducer 1
p :test-2:
c ls vi_compl
c \t
c \t
r ls vi_completion\r?\n$
r ^1) vi_completion_A_file\r?\n$
r ^2) vi_completion_B_file\r?\n$
c a
w B_file
r ls vi_completion_B_file\r?\n$
r ^vi_completion_B_file\r?\n$

# ...reproducer 2
p :test-3:
c \r
c ls vi_comple
c \t
c \t
u ls vi_completion\r?\n$
r ^1) vi_completion_A_file\r?\n$
r ^2) vi_completion_B_file\r?\n$
c 0$a
w A_file
r ls vi_completion_A_file\r?\n$
r ^vi_completion_A_file\r?\n$
!

tst $LINENO <<"!"
L syntax error added to history file

# https://github.com/ksh93/ksh/issues/209

p :test-1:
w do something
u : syntax error: `do' unexpected\r?\n$
p :test-2:
w fc -lN1
s 10
r fc -lN1\r?\n$
s 10
r [[:blank:]]do something\r?\n$
!

tst $LINENO <<"!"
L value of $? after the shell uses a variable with a discipline function

p :test-1:
w PS1.get() { true; }; PS2.get() { true; }; false
r PS1\.get\(\) \{ true; \}; PS2\.get\(\) \{ true; \}; false\r?\n$
p :test-2:
w echo "Exit status is: $?"
r echo "Exit status is: \$\?"\r?\n$
r ^Exit status is: 1\r?\n$
p :test-3:
w LINES.set() { return 13; }
r LINES.set\(\) \{ return 13; \}\r?\n$
p :test-4:
w echo "Exit status is: $?"
r echo "Exit status is: \$\?"\r?\n$
r ^Exit status is: 0\r?\n$

# It's worth noting that the test below will always fail in ksh93u+ and ksh2020,
# even when $PS2 lacks a discipline function (see https://github.com/ksh93/ksh/issues/117).
# After that bug was fixed the test below could still fail if PS2.get() existed.
p :test-5:
w false
r false
p :test-6:
w (
r \(
p >
w exit
r exit
p >
w )
r )
p :test-7:
w echo "Exit status is: $?"
r echo "Exit status is: \$\?"\r?\n$
r ^Exit status is: 1\r?\n$
!

((SHOPT_ESH)) && ((SHOPT_VSH)) && tst $LINENO <<"!"
L crash after switching from emacs to vi mode

# In ksh93r using the vi 'r' command after switching from emacs mode could
# trigger a memory fault: https://bugzilla.opensuse.org/show_bug.cgi?id=179917

p :test-1:
w exec "$SHELL" -o emacs
r exec "\$SHELL" -o emacs\r?\n$
p :test-2:
w set -o vi
r set -o vi\r?\n$
p :test-3:
c \Erri
w echo Success
r echo Success\r?\n$
r ^Success\r?\n$
!

((SHOPT_VSH || SHOPT_ESH)) && tst $LINENO <<"!"
L value of $? after tilde expansion in tab completion

# Make sure that a .sh.tilde.set discipline function
# cannot influence the exit status.

p :test-1:
w .sh.tilde.set() { true; }
r \r?\n$
p :test-2:
w HOME=/tmp
r \r?\n$
p :test-3:
c false ~
w \t
u false /tmp
p :test-4:
w echo "Exit status is: $?"
r \r?\n$
u Exit status is: 1
p :test-5:
w (exit 42)
r \r?\n$
p :test-6:
c echo $? ~
w \t
r \r?\n$
u 42 /tmp
!

((SHOPT_MULTIBYTE && (SHOPT_VSH || SHOPT_ESH))) &&
[[ ${LC_ALL:-${LC_CTYPE:-${LANG:-}}} =~ [Uu][Tt][Ff]-?8 ]] &&
touch $'XXX\xc3\xa1' $'XXX\xc3\xab' &&
tst $LINENO <<"!"
L autocomplete should not fill partial multibyte characters
# https://github.com/ksh93/ksh/issues/223

p :test-1:
w : XX\t
r : XXX\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L Using b, B, w and W commands in vi mode
# https://github.com/att/ast/issues/1467

p :test-1:
w set -o vi
r set -o vi\r?\n$
p :test-2:
w echo asdf\EbwBWa
r echo asdf\r?\n$
r ^asdf\r?\n$
!

((SHOPT_ESH)) && mkdir -p emacstest/123abc && VISUAL=emacs tst $LINENO <<"!"
L autocomplete stops numeric input
# https://github.com/ksh93/ksh/issues/198

p :test-1:
c cd emacste
c \t
w 123abc
u cd emacstest/123abc\r?\n$
!

# The /./ prefix keeps the system-wide /etc/ksh.kshrc, if any, from being
# executed first; it could print prompts or otherwise interfere with the test.
echo '((' >$tmp/synerror
ENV=/./$tmp/synerror tst $LINENO <<"!"
L syntax error in profile causes exit on startup
# https://github.com/ksh93/ksh/issues/281

r /synerror: syntax error: `\(' unmatched\r?\n$
p :test-1:
w echo ok
r echo ok\r?\n$
r ^ok\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L split on quoted whitespace when extracting words from command history
# https://github.com/ksh93/ksh/pull/291

p :test-1:
w true ls One\\ "Two Three"$'Four Five'.mp3
r true ls One\\ "Two Three"\$'Four Five'\.mp3\r?\n$
p :test-2:
w :\E_
u : One\\ "Two Three"\$'Four Five'\.mp3\r?\n$
!

# needs non-dumb terminal for multiline editing
((multiline && SHOPT_VSH)) && TERM=vt100 tst $LINENO <<"!"
L crash when entering comment into history file (vi mode)
# https://github.com/att/ast/issues/798

p :test-1:
c foo \E#
r #foo\r?\n$
p :test-2:
w hist -lnN 1
r hist -lnN 1\r?\n$
r [[:blank:]]#foo\r?\n$
r [[:blank:]]hist -lnN 1\r?\n$
!

((SHOPT_VSH || SHOPT_ESH)) && tst $LINENO <<"!"
L tab completion while expanding ${.sh.*} variables
# https://github.com/att/ast/issues/1461
# also tests $'...' string: https://github.com/ksh93/ksh/issues/462

p :test-1:
c test \$'foo\\'bar' \$\{.sh.level
s 50
w \t
s 50
r test \$'foo\\'bar' \$\{.sh.level\}\r?\n$
!

((SHOPT_VSH || SHOPT_ESH)) && tst $LINENO <<"!"
L tab completion executes command substitutions
# https://github.com/ksh93/ksh/issues/268
# https://github.com/ksh93/ksh/issues/462#issuecomment-1038482307

p :test-1:
c $(echo true)
w \t
r \$\(echo true\)\r?\n$
p :test-2:
c `echo true`
w \t
r `echo true`\r?\n$
p :test-3:
c '`/dev
w \t
r '`/dev[[:blank:]]*\r?\n$
# escape from PS2 prompt with Ctrl+C
r ^> $
c \cC
p :test-4:
c '$(/dev
w \t
r '\$\(/dev[[:blank:]]*\r?\n$
r ^> $
c \cC
p :test-5:
c $'`/dev
w \t
r \$'`/dev[[:blank:]]*\r?\n$
!

# needs non-dumb terminal for multiline editing
((multiline && SHOPT_ESH)) && VISUAL=emacs TERM=vt100 tst $LINENO <<"!"
L emacs: keys with repeat parameters repeat extra steps
# https://github.com/ksh93/ksh/issues/292

p :test-1:
c : foo bar delete add
w \1\6\6\E3\Ed
r :  add\r?\n$
p :test-2:
c : foo bar delete add
w \E3\Eh
r : foo \r?\n$
p :test-3:
c : test_string
w \1\6\6\E3\E[3~
r : t_string\r?\n$
p :test-4:
c : test_string
w \1\E6\E[C\4
r : teststring\r?\n$
!

tst $LINENO <<"!"
L crash with KEYBD trap after entering multi-line command substitution
# https://www.mail-archive.com/ast-users@lists.research.att.com/msg00313.html

p :test-1:
w trap : KEYBD
w : $(
w true); echo "Exit status is $?"
u Exit status is 0
!

tst $LINENO <<"!"
L assigning an array to .sh.edtext within a KEYBD trap
# https://github.com/ksh93/ksh/issues/1058

p :test-1:
w trap '.sh.edtext=(x)' KEYBD
r KEYBD\r?\n$
p :test-2:
w echo ok
r echo ok\r?\n$
r ^ok\r?\n$
!

tst $LINENO <<"!"
L interrupted PS2 discipline function
# https://github.com/ksh93/ksh/issues/347

p :test-1:
w PS2.get() { trap --bad-option 2>/dev/null; .sh.value="NOT REACHED"; }
p :test-2:
w echo \$\(
w echo one \\
w two three
w echo end
w \)
u ^one two three end\r?\n$
!

((SHOPT_VSH || SHOPT_ESH)) && tst $LINENO <<"!"
L tab completion of '.' and '..'
# https://github.com/ksh93/ksh/issues/372

# typing '.' followed by two tabs should show a menu that includes "number) ../"
p :test-1:
c : .
c \t
w \t
u ) \.\./\r?\n$

# typing '..' followed by a tab should complete to '../' (as it is
# known that there are no files starting with '..' in the test PWD)
p :test-2:
c : ..
w \t
u : \.\./\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L Ctrl+C with SIGINT ignored
# https://github.com/ksh93/ksh/issues/343
# Fix improved on 2024-02-12.
# Note: without emacs, the Ctrl+C should be echoed as ^C.

# SIGINT ignored by child
p :test-1:
w PS1=':child-!: ' "$SHELL"
p :child-2:
w trap '' INT
r trap '' INT\r?\n$
p :child-3:
w : lorem\cCipsum
r : lorem\^Cipsum\r?\n$
w exit

# SIGINT ignored by parent
p :test-5:
w (trap '' INT; ENV=/./dev/null PS1=':child-!: ' "$SHELL")
p :child-6:
w : lorem\cCipsum
r : lorem\^Cipsum\r?\n$
w exit

# SIGINT ignored by parent, trapped in child
p :test-8:
w (trap '' INT; ENV=/./dev/null PS1=':child-!: ' "$SHELL")
p :child-9:
w trap 'echo test' INT
r trap 'echo test' INT\r?\n$
p :child-10:
w : lorem\cCipsum
r : lorem\^Cipsum\r?\n$
w exit
!

touch "$tmp/foo bar"
# needs non-dumb terminal for multiline editing
# NOTE: here-doc delimiter not quoted; expansions in effect and extra backslash-escaping needed
((multiline && (SHOPT_VSH || SHOPT_ESH))) && TERM=vt100 tst $LINENO <<!
L tab completion with space in string and -o noglob on
# https://github.com/ksh93/ksh/pull/413
# Amended to test that completion keeps working after -o noglob

p :test-1:
w set -o noglob
r \\r?\\n\$
p :test-2:
# NOTE: the following line must end in a space
c echo $tmp/foo\\\\ 
w \\t
r echo $tmp/foo\\\\ bar \\r?\\n$
r ^$tmp/foo bar\\r?\\n$
!

((SHOPT_HISTEXPAND)) && tst $LINENO <<"!"
L history expansion of an out-of-range event

p :test-1:
w set -H
r set -H\r?\n$
p :test-2:
w echo "!99"
r !99
r : !99: event not found\r?\n$
!

tst $LINENO <<"!"
L --notify does not report all simultaneously terminated jobs

p :test-1:
w set -b; sleep .1 & sleep .1 & sleep .1 &
u Done
u Done
u Done
!

tst $LINENO <<"!"
L --notify does not report a job that terminates immediately

p :test-1:
w set -b; true&
r set -b; true\&\r?\n$
u Done
!

((SHOPT_HISTEXPAND)) && tst $LINENO <<"!"
L history expansion: history comment character stops line from being processed
# https://github.com/ksh93/ksh/issues/513

p :test-1:
w set -H
p :test-2:
w true ${#v} !non_existent
u : !non_existent: event not found
w histchars='!^@'
p :test-3:
w true \\@ !non_existent
u : !non_existent: event not found
p :test-3:
w echo @ !non_existent
u @ !non_existent\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L reverse search isn't canceled after an interrupt in vi mode

p :test-1:
w echo WRONG
r echo WRONG\r?\n$
r ^WRONG\r?\n$
p :test-2:
w print CORREC
r print CORREC\r?\n$
r ^CORREC\r?\n$
p :test-3:
w echo foo
r echo foo\r?\n$
r ^foo\r?\n$
p :test-4:
w sleep 0
r sleep 0\r?\n$
p :test-5:
c e
c \E
c [A[A
c \cC
r :test-5:
c \E
c [A[A[A
c $
c a
w T
r print CORRECT\r?\n$
r ^CORRECT\r?\n$
!

((SHOPT_ESH)) && VISUAL=emacs tst $LINENO <<"!"
L failure to start new reverse search in emacs mode
# https://github.com/ksh93/ksh/commit/b5e52703

p :test-1:
w echo WRON
r echo WRON\r?\n$
r ^WRON\r?\n$
p :test-2:
w print CORREC
r print CORREC\r?\n$
r ^CORREC\r?\n$
p :test-3:
c e
c \E[A
w G
r echo WRONG\r?\n$
r ^WRONG\r?\n$
p :test-4:
c p
c \E[A
w T
r print CORRECT\r?\n$
r ^CORRECT\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L backwards reverse search in vi mode

p :test-1:
w print bar
r print bar\r?\n$
r ^bar\r?\n$
p :test-2:
w print foo
r print foo\r?\n$
r ^foo\r?\n$
p :test-3:
w echo WRONG
r echo WRONG\r?\n$
r ^WRONG\r?\n$
p :test-4:
w print Correc
r print Correc\r?\n$
r ^Correc\r?\n$
p :test-5:
c p
c \E
c [A[A[A[B[B
c $
c a
w t
r print Correct\r?\n$
r ^Correct\r?\n$
!

((SHOPT_ESH)) && VISUAL=emacs tst $LINENO <<"!"
L backwards reverse search in emacs mode

p :test-1:
w print bar
r print bar\r?\n$
r ^bar\r?\n$
p :test-2:
w print foo
r print foo\r?\n$
r ^foo\r?\n$
p :test-3:
w echo WRONG
r echo WRONG\r?\n$
r ^WRONG\r?\n$
p :test-4:
w print Correc
r print Correc\r?\n$
r ^Correc\r?\n$
p :test-5:
c p
c \E[A\E[A\E[A\E[B\E[B
w t
r print Correct\r?\n$
r ^Correct\r?\n$
!

# needs non-dumb terminal for multiline editing
((multiline && SHOPT_ESH)) && mkdir -p fullcomplete/foe && VISUAL=emacs TERM=vt100 tst $LINENO <<"!"
L full-word completion in emacs mode
# https://github.com/ksh93/ksh/pull/580

p :test-1:
c true fullcomplete/foi
w \cb\t
r true fullcomplete/foi\r?\n
p :test-2:
c true fullcomplete/foi
w \cb\E=
r true fullcomplete/foi\r?\n
p :test-3:
c true fullcomplete/foi
w \cb\E*
r true fullcomplete/foi\r?\n
!

# needs non-dumb terminal for multiline editing
((multiline && SHOPT_VSH)) && mkdir -p fullcomplete/fov && VISUAL=vi TERM=vt100 tst $LINENO <<"!"
L full-word completion in vi mode
# https://github.com/ksh93/ksh/pull/580

p :test-1:
c true fullcomplete/foi
w \Eh\\a
r true fullcomplete/foi\r?\n
p :test-2:
c true fullcomplete/foi
w \Eh=a
r true fullcomplete/foi\r?\n
p :test-3:
c true fullcomplete/foi
w \Eh*a
r true fullcomplete/foi\r?\n
!

((SHOPT_VSH && SHOPT_MULTIBYTE)) &&
[[ ${LC_ALL:-${LC_CTYPE:-${LANG:-}}} =~ [Uu][Tt][Ff]-?8 ]] &&
mkdir -p vitest/aあb && TERM=vt100 tst $LINENO <<"!"
L vi completion from wide produces corrupt characters
# https://github.com/ksh93/ksh/issues/571

p :test-1:
w cd vitest/aあ\t
r cd vitest/aあb/\r?\n$
!

((SHOPT_HISTEXPAND && (SHOPT_VSH || SHOPT_ESH))) &&
mkdir -p 'chrtest/aa#b' && tst $LINENO <<"!"
L tab-completing with first histchar

p :test-1:
w histchars='#^!'
r \r?\n$
p :test-2:
w set +o histexpand
r \r?\n$
p :test-3:
c ls chrtest/a
w \t
r ls chrtest/aa#b/\r?\n$
p :test-4:
w set -o histexpand
r \r?\n$
p :test-5:
c ls chrtest/a
w \t
r ls chrtest/aa\\#b/\r?\n$
p :test-6:
w unset histchars
!

((SHOPT_HISTEXPAND && (SHOPT_VSH || SHOPT_ESH))) &&
mkdir -p 'chrtest2/@a@b' && tst $LINENO <<"!"
L tab-completing with third histchar

p :test-1:
w histchars='!^@'
r \r?\n$
p :test-2:
w cd chrtest2
r \r?\n$
p :test-3:
w set +o histexpand
r \r?\n$
p :test-4:
# NOTE: the following line must end in a space
c ls 
w \t
r ls @a@b/\r?\n$
p :test-5:
w set -o histexpand
r \r?\n$
p :test-6:
# NOTE: the following line must end in a space
c ls 
w \t
r ls \\@a@b/\r?\n$
!

((SHOPT_VSH || SHOPT_ESH)) &&
mkdir -p 'chrtest3/~ab' && tst $LINENO <<"!"
L tab-completing with escaped ~

p :test-1:
w cd chrtest3; .sh.tilde.get() { print -n WRONG_TILDE_EXPANSION >&2; };
r \r?\n$
p :test-2:
c ls \\~
w \t
r ls \\~ab/\r?\n$
p :test-3:
c ls '~
w \t
r ls \\~ab/\r?\n$
p :test-4:
c ls "~
w \t
r ls \\~ab/\r?\n$
p :test-5:
c ls $'~
w \t
r ls \\~ab/\r?\n$
!

((SHOPT_VSH || SHOPT_ESH)) &&
chmod +x cmd_complete_me >cmd_complete_me &&
PATH=.:$PATH tst $LINENO <<"!"
L command completion after init and after TERM change
# https://github.com/ksh93/ksh/issues/642

p :test-1:
c cmd_complet
w \t
r cmd_complete_me \r?\n$
# also try after TERM change
p :test-2:
w TERM=ansi
r \r?\n$
p :test-3:
c cmd_complet
w \t
r cmd_complete_me \r?\n$
!

((SHOPT_VSH || SHOPT_ESH)) &&
echo "function _ksh_93u_m_cmdcomplete_test_ { echo RUN; }" > _ksh_93u_m_cmdcomplete_test_ &&
FPATH=$PWD tst $LINENO <<"!"
L function and builtin completion when a function is undefined
# https://github.com/ksh93/ksh/issues/650

p :test-1:
w _ksh_93u_m_cmdcomplete_test_; autoload _a_nonexistent_function_
u ^RUN\r?\n$
p :test-2:
c _ksh_93u_m_cmdcompl
w \t
r :test-2: _ksh_93u_m_cmdcomplete_test_ \r?\n$
!

tst $LINENO <<"!"
L terminate interactive shell using the kill built-in

p :test-1:
w PS1=':child-!: ' "$SHELL"
p :child-2:
w kill -s HUP \$\$
r kill -s HUP \$\$\r?\n$
r ^Hangup\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L 'read -s' reads from history file on first go

p :test-1:
w "$SHELL" -o vi -c 'read -s "foo?:prompt: "'
p :prompt:
c \Ek
r ^:prompt: "\$SHELL" -o vi -c 'read -s "foo\?:prompt: "'$
!

tst $LINENO <<"!"
L crash when attempting to cancel a heredoc in an interactive shell
# https://github.com/ksh93/ksh/pull/721

p :test-1:
w "$SHELL"
p :test-2:
w cat << EOS
p >
w \cD
p :test-3:
w print Exit status $?
u ^Exit status 0\r?\n$
!

cat >issue346.sh <<"EOF"
PS1.get() {; printf '$ '; trap --invalid-flag 2>/dev/null; }
PS2.get() {; printf '> '; trap --invalid-flag 2>/dev/null; }
.sh.tilde.set() {
	case ${.sh.value} in
	'~ret') .sh.value='Exit status is' ;;
	esac
	trap --invalid-flag 2>/dev/null
}
EOF
tst $LINENO << "!"
L crash when discipline functions exit with an error
# https://github.com/ksh93/ksh/issues/346

p :test-1:
w "$SHELL"
r "\$SHELL"\r?\n$
p :test-2:
w . ./issue346.sh
r \. \./issue346\.sh\r?\n$
p $ :test-3:
w echo ~
r echo ~\r?\n$
# HOME should be set to the temp dir defined in shtests, which contains at least this component
r /ksh93\.shtests\.
p $ :test-4:
w echo ~ret
r echo ~ret\r?\n$
r ^Exit status is\r?\n$
p $ :test-5:
w echo ~
r echo ~\r?\n$
# HOME should be set to the temp dir defined in shtests, which contains at least this component
r /ksh93\.shtests\.
p $ :test-6:
w echo ~ret $?
r echo ~ret \$\?\r?\n$
r ^Exit status is 0\r?\n$
!

((multiline && (SHOPT_VSH || SHOPT_ESH))) && TERM=vt100 tst $LINENO <<"!"
L crash when TERM is undefined
# https://github.com/ksh93/ksh/issues/722

p :test-1:
w unset TERM
r unset TERM\r?\n$
p :test-2:
w "$SHELL"
r "\$SHELL"\r?\n$
p :test-3:
w print Exit status $?
r print Exit status \$\?\r?\n$
r ^Exit status 0\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L 'k' skips over history entries starting with whitespace
# https://github.com/ksh93/ksh/issues/799

p :test-1:
w   true
p :test-2:
c \Ek
r :test-2:   true
!

((SHOPT_ESH)) && VISUAL=emacs tst $LINENO <<"!"
L emacs: repeat count sticks after ESC commands
# a bug introduced on 2020-09-17 and fixed on 2024-12-21

# The 'P' command sets an automatic 'p' before every 'w', delaying writing until a match is read.
p :test-1:
w false bad rigt wrong
r false bad rigt wrong\r?\n$
# Insert 'print '; recall 3rd word 'rigt' (ESC 3 ESC _); cursor back one position (^B); insert 'h'.
# (With the bug, the repeat count of 3 sticks and ^B goes back 3 positions, resulting in 'rhigt'.)
p :test-2:
w print \E3\E_\cBh
# pty(1) doesn't read back the echo of the final 't' because it is not to the left of the cursor
r print righ\r?\n$
r ^right\r?\n$
!

bintrue=$bintrue tst $LINENO << "!"
L crash after E2BIG due to failed tcpgrp restoration

t 10000
p :test-1:
w integer savpid=$$
r \r?\n$
p :test-2:
w "$SHELL"
r \r?\n$
p :test-3:
w "$bintrue" "$(awk -v ORS= 'BEGIN { for(i=0;i<1000000;i++) print "xx"; }')"
r \r?\n$
p :test-4:
w ((savpid==$$)); print $?
u ^1\r?\n$
!

tst $LINENO <<"!"
L getopts aborts execution of command line
# https://github.com/ksh93/ksh/issues/978#issuecomment-4306610198

p :test-1:
w function fn { while getopts x o; do :; done; }; fn --help; echo OK/CONTINUED/1
u ^OK/CONTINUED/1\r?\n$
p :test-2:
w set -- --help; OPTIND=1; while getopts x o; do :; done; echo OK/CONTINUED/2
u ^OK/CONTINUED/2\r?\n$
!

tst $LINENO <<"!"
L suspend a pipeline whose last element reads from it
# https://github.com/ksh93/ksh/issues/750

p :test-1:
# The first element reports when it has started, so that the Ctrl+Z is sure
# to be delivered to the pipeline and not to the shell still starting it.
w { print READY >&2; sleep 10; } | read v
r \| read v\r?\n$
r ^READY\r?\n$
c \cZ
# A stopped foreground job is reported before the next prompt is displayed,
# so read the notification first and only then peek the prompt. Typing
# anything before that is unreliable: the shell may not have reclaimed the
# terminal yet, and typeahead is then liable to be thrown away.
s 100
u (Stopped|Suspended)
p :test-2:
w { print READY >&2; sleep 10; } | read var
r \| read var\r?\n$
r ^READY\r?\n$
c \cZ
s 100
u (Stopped|Suspended)
p :test-3:
w echo OK
r echo OK\r?\n$
r ^OK\r?\n$
!

tst $LINENO <<"!"
L suspend two consecutive pipelines
# https://github.com/ksh93/ksh/issues/750

p :test-1:
# Report startup so the Ctrl+Z cannot arrive before the pipeline is running.
w { print READY >&2; sleep 10; } | sleep 20
r \| sleep 20\r?\n$
r ^READY\r?\n$
c \cZ
# See the comment in the test above.
s 100
u (Stopped|Suspended)
p :test-2:
w { print READY >&2; sleep 10; } | sleep 20
r \| sleep 20\r?\n$
r ^READY\r?\n$
c \cZ
s 100
u (Stopped|Suspended)
p :test-3:
w echo OK
r echo OK\r?\n$
r ^OK\r?\n$
!

((SHOPT_VSH)) && tst $LINENO <<"!"
L prompt width with CSI intermediate bytes

p :test-1:
w COLUMNS=20 PS1=$':child\\E[ q\\E[6 q: ' "$SHELL" +o multiline
p :child
c : abcdefg
w
r ^:child.*: : abcdefg\r?\n$
!

((SHOPT_MULTIBYTE && SHOPT_ESH)) &&
[[ ${LC_ALL:-${LC_CTYPE:-${LANG:-}}} =~ [Uu][Tt][Ff]-?8 ]] &&
VISUAL=emacs tst $LINENO << "!"
L emacs mode not aware of multibyte spaces
# https://github.com/ksh93/ksh/pull/1037

p :test-1:
w echo foo　baz\Eb\Edbar
u ^foo　bar\r?\n$
!

((SHOPT_MULTIBYTE && SHOPT_VSH)) &&
[[ ${LC_ALL:-${LC_CTYPE:-${LANG:-}}} =~ [Uu][Tt][Ff]-?8 ]] &&
VISUAL=vi tst $LINENO << "!"
L vi mode not aware of multibyte spaces
# https://github.com/ksh93/ksh/pull/1037

p :test-1:
w echo bar　uux\Ebiq
u ^bar　quux\r?\n$
!

tst $LINENO <<"!"
L pattern redirection from a pipe with a prompt discipline function

p :test-1:
# the 'return' command below longjmps, which is essential to trigger the infinite recursion bug
w ulimit --cpu 2 2>/dev/null; function prompt.get { .sh.value=':x-!:'; return; }; PS1='$prompt '
r PS1=
p :x-2:
w print -r -- hello | cat <#hello; print "GOOD"
r llo; print "GOOD"
r ^hello\r?\n$
r ^GOOD\r?\n$
p :x-3:
w print OK
r print OK
r ^OK\r?\n$
!

tst $LINENO <<"!"
L pattern redirection on terminal input with a built-in command
# On a terminal, the shell searches the input as it is typed, and the command
# reads the matching record and the rest of the input from the terminal one
# record at a time, just as it would read them from a pipe. Afterwards, the
# shell keeps reading its own commands from the terminal. Terminal echo is
# turned off so that the typed records do not show up as output.

p :test-1:
w stty -echo
r stty -echo
p :test-2:
w /opt/ast/bin/cat <#MATCH
w een
w twee
w MATCH
r MATCH
w drie
r drie
w vier
r vier
c \cD
p :test-3:
w print OK
r OK
!

tst $LINENO <<"!"
L pattern redirection on terminal input with an external command
# The same with an external command. Identical behaviour expected.

p :test-1:
w stty -echo
r stty -echo
p :test-2:
w command -x cat <#MATCH
w een
w twee
w MATCH
r MATCH
w drie
r drie
w vier
r vier
c \cD
p :test-3:
w print OK
r OK
!

((multiline && SHOPT_ESH)) && VISUAL=emacs TERM=vt100 tst $LINENO <<"!"
L up arrow breaks with long history entry
# https://github.com/ksh93/ksh/issues/864

p :test-1:
w echo Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt ut labore et dolore magna aliqua.
r magna aliqua.\r?\n$
r ^Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt ut labore et dolore magna aliqua.\r?\n$
p :test-2:
w echo Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt ut labore et dolore magna
r dolore magna\r?\n$
r ^Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt ut labore et dolore magna\r?\n$
p :test-3:
w echo Lor\E[A \E[A
r magna aliqua.\r?\n$
r ^Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt ut labore et dolore magna aliqua.\r?\n$
p :test-4:
w echo Final prompt.
r echo Final prompt.\r?\n$
r ^Final prompt.\r?\n$
!

((SHOPT_ESH && SHOPT_MULTIBYTE)) && [[ ${LC_ALL:-${LC_CTYPE:-${LANG:-}}} =~ [Uu][Tt][Ff]-?8 ]] &&
VISUAL=emacs tst $LINENO <<"!"
L KEYBD trap with a long multibyte line
# https://github.com/ksh93/ksh/issues/864

# Do not type the long line: pty(1) does not read the terminal output while
# writing, and the terminal input buffer is small (1024 bytes on macOS), so
# input beyond that is silently discarded and the shell then waits forever
# for the rest of the line. Instead, let the KEYBD trap replace each typed
# 'x' with a chunk of multibyte characters, so the long line is built up
# inside the shell: 20 x 40 characters = 1600 UTF-8 bytes. That is well over
# the old MAXLINE limit (1024 bytes) into which keytrap() used to convert
# the entire line, so the old code overflows its stack buffer.
p :test-1:
w trap 'if [[ ${.sh.edchar} == x ]]; then .sh.edchar=éééééééééééééééééééééééééééééééééééééééé; fi' KEYBD
r KEYBD\r?\n$
p :test-2:
w xxxxxxxxxxxxxxxxxxxx
r ééééééééé\r?\n$
r éééééééééééééééééééééé: file name too long\r?\n$
p :test-3:
w print OK
r print OK\r?\n$
r ^OK\r?\n$
!

((SHOPT_VSH && SHOPT_MULTIBYTE)) && [[ ${LC_ALL:-${LC_CTYPE:-${LANG:-}}} =~ [Uu][Tt][Ff]-?8 ]] &&
VISUAL=vi tst $LINENO <<"!"
L vi history search with a long multibyte line
# https://github.com/ksh93/ksh/issues/864

# The line must be shorter than the old SEARCHSIZE (80) limit to make
# vi copy it into the search buffer on ESC + Up-arrow, while its UTF-8
# form is longer than that buffer.
p :test-1:
w PATH=/dev/null
r PATH=/dev/null\r?\n$
p :test-2:
# The 60 characters below are 180 bytes.
c ほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほほ
c \E
c \E[A
c \r
# no \r?\n$ anchor on reading back the terminal echo here; it may end in a split multibyte character
r ほほほほほほ
r ほほほほほほ: not found\r?\n$
p :test-3:
w print OK
r print OK\r?\n$
r ^OK\r?\n$
!

((SHOPT_ESH)) &&
VISUAL=emacs tst $LINENO <<"!"
L very long command name
# https://github.com/ksh93/ksh/issues/864

# A command line larger than the history file stream buffer (HIST_BSIZE,
# 4096 bytes) is written directly to the file rather than through the
# buffer. It must still be completed and registered in the history index,
# or it cannot be recalled. Do not type the 4000+ characters: the
# terminal input buffer is small (see the KEYBD test above). Instead,
# let the KEYBD trap expand each typed '@' into a 42-character chunk.
# 16 typed characters + 100 x 42 makes a 4216-character line.
p :test-1:
w print NOTLONG
r print NOTLONG\r?\n$
r ^NOTLONG\r?\n$
p :test-2:
w trap 'if [[ ${.sh.edchar} == @ ]]; then .sh.edchar=xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx; fi' KEYBD
r KEYBD\r?\n$
p :test-3:
w print LONGDONE #@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@
r xxxxxx\r?\n$
r ^LONGDONE\r?\n$
p :test-4:
c \cP
c \cM
r xxxxxx\r?\n$
r ^LONGDONE\r?\n$
p :test-5:
w print OK
r print OK\r?\n$
r ^OK\r?\n$
!

# ======
# Test pty as a replacement for previous usage of script(1) wrappers.
# Its operands are assembled into a command line and executed with the
# pseudoterminal as its standard input, output and error.
# The standard input of pty is redirected to /dev/null so that the test
# does not depend on whether the test suite was started from a terminal.
got=$(pty "$SHELL" -c 'test -t 0 && test -t 1 && test -t 2 && echo terminal OK' </dev/null)
e=$?
exp=$'terminal OK'
[[ e -eq 0 && $got == "$exp" ]] || err_exit "pty shell command: pseudoterminal not detected as terminal" \
		"(expected status 0 and $(printf %q "$exp"), got status $e and $(printf %q "$got"))"
pty "$SHELL" -c 'exit 7' </dev/null
e=$?
((e == 7)) || err_exit "pty: shell exit 7: expected exit status 7, got $e"
# The command's terminal turns each newline into CR LF. If pty's own standard
# output is not a terminal, or is one that does not turn newlines into CR LF
# itself, then pty must not pass those carriage returns on: the output should
# have UNIX-style LF line endings, not DOS/Windows-style CR LF ones.
got=$(pty printf 'line one\nline two\n' </dev/null)
exp=$'line one\nline two'
[[ $got == "$exp" ]] || err_exit "pty: carriage returns in line endings passed on" \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
# A carriage return that is not part of a line ending must be kept, also when
# it is the last byte of the output.
got=$(pty printf 'a\rb\n' </dev/null)
exp=$'a\rb'
[[ $got == "$exp" ]] || err_exit 'pty: carriage return not part of a line ending' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
got=$(pty printf 'x\r' </dev/null)
exp=$'x\r'
[[ $got == "$exp" ]] || err_exit 'pty: trailing carriage return' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
got=$(pty printf 'x\r\n\r\r\n\r\n\nX' </dev/null)
exp=$'x\r\n\r\r\n\r\n\nX'
[[ $got == "$exp" ]] || err_exit 'pty: explicit \r and/or \n' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
tst $LINENO <<"!"
L shell signal message not redirected by a command's own stderr redirect

# In an interactive shell, the shell's message for a child killed by a signal
# is printed by job_wait() using standard error's Sfio stream. A standard error
# redirection associated directly with the command must neither capture that
# message nor swallow it.
p :test-1:
w "$SHELL" -c 'kill -s KILL $$' 2>sig.out
r 2>sig.out\r?\n$
s 100
r ^Killed\r?\n$
p :test-2:
w "$SHELL" -c 'kill -s KILL $$' 2>&1
r 2>&1\r?\n$
s 100
r ^Killed\r?\n$
p :test-3:
w "$SHELL" -c 'kill -s KILL $$' 2>;sig2.out
r 2>;sig2.out\r?\n$
s 100
r ^Killed\r?\n$
!

tst $LINENO <<"!"
L trap signal at interactive prompt
# A signal trapped while the shell is waiting for input must run its trap
# before the next prompt is displayed.

p :test-1:
w trap 'echo OK' USR1
r trap 'echo OK' USR1\r?\n$
p :test-2:
w kill -s USR1 $$
r kill -s USR1 \$\$\r?\n$
s 100
r ^OK\r?\n$
p :test-3:
!

tst $LINENO <<"!"
L trap signal during prompt discipline command substitution
# A prompt discipline function resets traps in its function scope. Signals
# arriving while its command substitution is running must be passed to the
# caller after the caller's trap table has been restored, and must not prevent
# the discipline from setting its value.

p :test-1:
w function GITBRANCH.get { .sh.value=\${ sleep .1; echo branch; }; }
r function GITBRANCH.get .*\r?\n$
p :test-2:
w PS1=':test-!:[\${GITBRANCH}]# '
r PS1=':test-!:\[\$\{GITBRANCH\}\]# '\r?\n$
p :test-3:[branch]#
w trap 'echo TRAPPED' USR1
r trap 'echo TRAPPED' USR1\r?\n$
p :test-4:[branch]#
w (sleep 1; for((i=0;i<4;i++));do kill -s USR1 $$;done) &
r .*for.*USR1.*\r?\n$
r \[1\].*\r?\n$
s 100
r TRAPPED\r?\n$
r TRAPPED\r?\n$
p :test-5:[branch]#
w echo still live
r echo still live\r?\n$
r ^still live\r?\n$
p :test-6:[branch]#
!

tst $LINENO <<"!"
L trap signal during nested prompt discipline command substitution
# A prompt discipline can call another discipline function. Signals arriving
# in the inner command substitution must still be deferred for the outermost
# caller trap, or the inner function's empty caller trap table hides it.

p :test-1:
w function BRANCH.get { .sh.value=\${ sleep .1; echo nested; }; }
r function BRANCH.get .*\r?\n$
p :test-2:
w function GITBRANCH.get { .sh.value=\${ echo \${BRANCH}; }; }
r function GITBRANCH.get .*\r?\n$
p :test-3:
w PS1=':test-!:[\${GITBRANCH}]# '
r PS1=':test-!:\[\$\{GITBRANCH\}\]# '\r?\n$
p :test-4:[nested]#
w trap 'echo TRAPPED' USR1
r trap 'echo TRAPPED' USR1\r?\n$
p :test-5:[nested]#
w (sleep 1; for((i=0;i<4;i++));do kill -s USR1 $$;done) &
r .*for.*USR1.*\r?\n$
r \[1\].*\r?\n$
s 100
r TRAPPED\r?\n$
r TRAPPED\r?\n$
# this last 'p' must be kept; it's where the bug shows up (":test-6:[]# ")
p :test-6:[nested]#
!

tst $LINENO <<"!"
L ksh function sending signal to caller with trap
# sh.1: "A trap condition that is not caught or ignored by the function
# causes the function to terminate and the condition to be passed on to
# the caller."

p :test-1:
w trap 'echo TRAPPED' USR1
r ^:test-1: trap 'echo TRAPPED' USR1\r?\n$
p :test-2:
w function f { echo begin_fn; kill -USR1 $$; echo end_fn; }
r ^:test-2: function f \{ echo begin_fn; kill -USR1 \$\$; echo end_fn; \}\r?\n$
p :test-3:
w echo begin_main; f; echo end_main
r ^:test-3: echo begin_main; f; echo end_main\r?\n$
r begin_main
r begin_fn
r TRAPPED
r end_main
p :test-4:
!

tst $LINENO <<"!"
L ksh function receiving signal from another process with trap set in caller
# sh.1: "A trap condition that is not caught or ignored by the function
# causes the function to terminate and the condition to be passed on to
# the caller."

p :test-1:
w trap 'echo TRAPPED' USR1
r ^:test-1: trap 'echo TRAPPED' USR1\r?\n$
p :test-2:
w function f { echo begin_fn; sleep .5; echo end_fn; }
r ^:test-2: function f \{ echo begin_fn; sleep \.5; echo end_fn; \}\r?\n$
p :test-3:
w (sleep .25; kill -s USR1 $$) & echo begin_main; f; echo end_main
r ^:test-3: \(sleep \.25; kill -s USR1 \$\$\) & echo begin_main; f; echo end_main\r?\n$
r ^\[[[:digit:]]+\]
r begin_main
r begin_fn
r TRAPPED
r end_main
p :test-4:
!

# A built-in from libcmd must react to Ctrl+C like an external command does:
# the built-in is interrupted, a trap set for SIGINT runs, and the rest of the
# command line is only discarded if no trap is set.
(builtin tail) 2>/dev/null && tst $LINENO <<"!"
L a Ctrl+C interrupts a libcmd built-in and runs a SIGINT trap

p :test-1:
w builtin tail
r builtin tail\r?\n$
p :test-2:
w trap 'print TRAPPED' INT
r trap 'print TRAPPED' INT\r?\n$
p :test-3:
w tail -f /dev/null; print after
r tail -f /dev/null; print after\r?\n$
s 100
c \cC
s 100
r \^CTRAPPED\r?\n$
r after\r?\n$
p :test-4:
w trap - INT
r trap - INT\r?\n$
p :test-5:
w tail -f /dev/null; print after
r tail -f /dev/null; print after\r?\n$
s 100
c \cC
s 100
p ^C:test-6:
w print CORRECT
r ^\^C:test-6: print CORRECT\r?\n$
r CORRECT\r?\n$
p :test-7:
!

# A prompt shown by a libcmd built-in must be interruptible with Ctrl+C
(builtin rm) 2>/dev/null && tst $LINENO <<"!"
L a Ctrl+C interrupts a libcmd built-in prompt

p :test-1:
w builtin rm
r builtin rm\r?\n$
p :test-2:
w print foo > rmtest
r print foo > rmtest\r?\n$
p :test-3:
w rm -i rmtest; print after
r rm -i rmtest; print after\r?\n$
r remove rmtest\? $
c \cC
s 100
p ^C:test-4:
w [[ -e rmtest ]] && print EXISTS
r \[\[ -e rmtest \]\] && print EXISTS\r?\n$
r EXISTS\r?\n$
p :test-5:
w trap 'print TRAPPED' INT
r trap 'print TRAPPED' INT\r?\n$
p :test-6:
w rm -i rmtest; print after
r rm -i rmtest; print after\r?\n$
r remove rmtest\? $
c \cC
s 100
r \^C?TRAPPED\r?\n$
r after\r?\n$
p :test-7:
!

tst $LINENO <<"!"
L pipeline with builtin command in block redirected to standard error

p :test-1:
w { echo x | read; } 2>/dev/null
r ^:test-1: \{ echo x | read; \} 2>/dev/null\r?\n$
p :test-2:
w echo still live
r ^:test-2: echo still live\r?\n$
r ^still live\r?\n$
!

tst $LINENO <<"!"
L monitor mode re-enabled in subshell

p :test-1:
# the ':' commands defeat last-command optimisation for subshell and script
w print $'set -m\\n(\\ncommand -xp true\\nset -m\\ncommand -xp true\\n:\\n)\\n:' >hangscript
r .*hangscript\r?\n$
p :test-2:
w "$SHELL" hangscript; echo SCRIPT_DONE
r .*hangscript.*\r?\n$
r SCRIPT_DONE\r?\n$
p :test-3:
!

((SHOPT_ESH)) && VISUAL=emacs TERM=vt100 tst $LINENO <<"!"
L prompt width with escape sequences and non-printing control characters
# https://github.com/ksh93/ksh/issues/1075

p :test-1:
w COLUMNS=40 PS1=$':x: \\001\\001\\E[38:2::111:0:254m\\001foo\\E[0m\\001' "$SHELL" +o multiline
p :x:
w echo 1234567890123456789012345678901234567890
r ^:x: ...\[38:2::111:0:254m.foo.\[0m.*5678901234567890\r?\n$
r ^1234567890123456789012345678901234567890\r?\n$
p :x:
!

if	UNIX95=1 ps -o tpgid= -o pgid= -p $$ >/dev/null 2>&1
then	tst $LINENO <<"!"
L foreground pipeline keeps terminal control until all its processes finish
# https://github.com/ksh93/ksh/issues/672
# A command in a pipeline that is not the last element must still be in control
# of the terminal when it finishes after the last element has exited; otherwise
# (e.g.) 'sudo' cannot restore terminal settings such as ECHO.

p :test-1:
w f() { sleep .2;ps -o tpgid= -o pgid= -p ${.sh.pid}>t;}
r f\(\) \{ sleep .2;ps -o tpgid= -o pgid= -p \$\{\.sh\.pid\}>t;\}
p :test-2:
w { echo hi; f; } | head -1
r \{ echo hi; f; \} \| head -1\r?\n$
r hi\r?\n$
p :test-3:
w read a b <t; (( a == b )) && echo OK || echo BAD
r read a b <t; \(\( a == b \)\) && echo OK \|\| echo BAD\r?\n$
r OK\r?\n$
p :test-4:
w unset -f f; rm -f t
r unset -f f; rm -f t\r?\n$
p :test-5:
!
else	warning "'ps' does not support required -o tpgid/-o pgid options -- test skipped"
fi

# With --no-inherit-size (passed by tst() above), the pseudoterminal pty
# creates must have a fixed size, independent of pty's own terminal and
# of COLUMNS/LINES in the environment. Export wrong values here so the
# child shell would inherit them if pty passed them on, and check in the
# child that its size is the fixed 24x80. Parent terminal size leaking
# in cannot be tested here (there is no terminal in the test harness),
# but the same fixed-size assertions catch it when run manually from a
# terminal of a different size.
export COLUMNS=114 LINES=99
tst $LINENO <<"!"
L pty pseudoterminal size is fixed and independent of parent terminal

p :test-1:
w stty size
r stty size\r?\n$
r ^24 80\r?\n$
p :test-2:
w echo $COLUMNS $LINES
r COLUMNS \$LINES\r?\n$
r ^80 24\r?\n$
p :test-3:
!
unset COLUMNS LINES

# ^^^^^^ ADD NEW TESTS ABOVE THIS LINE ^^^^^^

# Check results of parallel tests
trap - EXIT
wait
for ((i=1; i<=bgtests; i++))
do	chk < pty_$i.out
done

# ======
END_TESTS
