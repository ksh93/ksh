########################################################################
#                                                                      #
#               This software is part of the ast package               #
#          Copyright (c) 1982-2011 AT&T Intellectual Property          #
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
#                                                                      #
########################################################################

. "${SHTESTS_COMMON:-${0%/*}/_common}"
SETUP_TESTS

# flag Android/Termux execve(3) breakage killing 'exec -a'
typeset -i execve_ignores_argv0
[[ $( (exec -a foo true) 2>&1 ) == *'not supported'* ]]
if	((execve_ignores_argv0 = ! $?))
then	warning "execve(3) broken on this system; tests involving 'exec -a' are skipped"
fi

function abspath
{
	base=$(basename $SHELL)
	cd "${SHELL%/$base}"
	newdir=$(pwd)
	cd ~-
	print -r "$newdir/$base"
}
# test for proper exit of shell
if ((!execve_ignores_argv0)) && builtin getconf 2>/dev/null; then
	export ABSHELL=$(abspath)
	print exit 0 >.profile
	"$ABSHELL" <<!
	HOME=\$PWD \
	PATH=\$PATH \
	SHELL=\$ABSSHELL \
	$(
		v=$(getconf LIBPATH)
		for v in ${v//,/ }
		do	v=${v#*:}
			v=${v%%:*}
			eval [[ \$$v ]] && eval print -n \" \"\$v=\"\$$v\"
		done
	) \
	ASAN_OPTIONS=\$ASAN_OPTIONS \
	LD_LIBRARY_PATH=\$LD_LIBRARY_PATH \
	LIBPATH=\$LIBPATH \
	SHLIB_PATH=\$SHLIB_PATH \
	LIBRARY_PATH=\$LIBRARY_PATH \
	exec -c -a -ksh "\$ABSHELL" -c "exit 1" 1>/dev/null 2>&1
!
	status=$?
	if	[[ -o noprivileged && $status != 0 ]]
	then	err_exit 'exit in .profile is ignored'
	elif	[[ -o privileged && $status == 0 ]]
	then	err_exit 'privileged .profile not ignored'
	fi
fi
if	[[ $(trap 'code=$?; echo $code; trap 0; exit $code' 0; exit 123) != 123 ]]
then	err_exit 'exit not setting $?'
fi
cat > run.sh <<- "EOF"
	trap 'code=$?; echo $code; trap 0; exit $code' 0
	( trap 0; exit 123 )
EOF
if	[[ $($SHELL ./run.sh) != 123 ]]
then	err_exit 'subshell trap on exit overwrites parent trap'
fi
cd /
cd ~- || err_exit "cd back failed"
if builtin getconf 2> /dev/null; then
	$SHELL -c 'builtin -f cmd getconf; getconf --"?-version"; exit 0' >/dev/null 2>&1 || err_exit 'ksh plugin exit failed -- was ksh built with CCFLAGS+=$(CC.EXPORT.DYNAMIC)?'
fi

# ======
# Verify the 'exit' command behaves as expected

got=$($SHELL -c 'exit' 2>&1)
status=$?
exp=0
[[ -z $got ]] || err_exit 'bare exit' \
	"(got $(printf %q "$got"))"
[[ $exp == $status ]] || err_exit 'bare exit' \
	"(expected '$exp', got '$status')"

got=$($SHELL -c 'exit 0' 2>&1)
status=$?
exp=0
[[ -z $got ]] || err_exit 'exit 0' \
	"(got $(printf %q "$got"))"
[[ $exp == $status ]] || err_exit 'exit 0' \
	"(expected '$exp', got '$status')"

got=$($SHELL -c 'exit 1' 2>&1)
status=$?
exp=1
[[ -z $got ]] || err_exit 'exit 1' \
	"(got $(printf %q "$got"))"
[[ $exp == $status ]] || err_exit 'exit 1' \
	"(expected '$exp', got '$status')"

got=$($SHELL -c 'function e37 { return 37; } ; e37' 2>&1)
status=$?
exp=37
[[ -z $got ]] || err_exit 'exit 37' \
	"(got $(printf %q "$got"))"
[[ $exp == $status ]] || err_exit 'exit 37' \
	"(expected '$exp', got '$status')"

got=$($SHELL -c 'exit -1' 2>&1)
status=$?
exp=255
[[ -z $got ]] || err_exit 'exit -1' \
	"(got $(printf %q "$got"))"
[[ $exp == $status ]] || err_exit 'exit -1' \
	"(expected '$exp', got '$status')"

got=$($SHELL -c 'exit -2' 2>&1)
status=$?
exp=254
[[ -z $got ]] || err_exit 'exit -2' \
	"(got $(printf %q "$got"))"
[[ $exp == $status ]] || err_exit 'exit -2' \
	"(expected '$exp', got '$status')"

$SHELL +E -i 2>/dev/null <<- \!
	false
	exit
!
status=$?
exp=1
[[ $exp == $status ]] || err_exit 'bare exit after false' \
	"(expected '$exp', got '$status')"

# ======
# Exit behaviour for commands, expansions and assignments
# https://pubs.opengroup.org/onlinepubs/9699919799/utilities/V3_chap02.html#tag_18_08_01

builtin -s | while read cmd
do
	[[ $cmd == : ]] && continue  # ':' never errors out
	("$cmd" --badoption; true) 2>/dev/null \
	&& err_exit "Special built-in utility error does not cause shell to exit ($cmd)"
	(command "$cmd" --badoption; true) 2>/dev/null \
	|| err_exit "Error in special built-in utility prefixed by 'command' causes shell to exit ($cmd)"
done

(command shift 10; true) 2>/dev/null \
|| err_exit "Regular built-in utility error causes shell to exit"

(readonly foo=bar; foo=baz; true) 2>/dev/null \
&& err_exit "Variable assignment error does not cause shell to exit"

(command true ${foo@bar}; true) 2>/dev/null \
&& err_exit "Expansion error does not cause shell to exit"

(/dev/null/nonexistent; true) 2>/dev/null \
|| err_exit "Command not found causes shell to exit"

# Exit behaviour for redirections

(>/dev/null/nonexistent; true) 2>/dev/null \
|| err_exit 'Error in lone redirection causes shell to exit'

(: >/dev/null/nonexistent; true) 2>/dev/null \
&& err_exit 'Redirection error with special built-in utility does not cause shell to exit'

(false >/dev/null/nonexistent; true) 2>/dev/null \
|| err_exit 'Redirection error with regular built-in utility causes shell to exit'

binfalse=$(PATH=${DEFPATH:-$(getconf PATH)}; whence -p false)
("$binfalse" >/dev/null/nonexistent; true) 2>/dev/null \
|| err_exit 'Redirection error with external command causes shell to exit'

(/dev/null/nonexistent >/dev/null/nonexistent; true) 2>/dev/null \
|| err_exit 'Redirection error with nonexistent command causes shell to exit'

(foo=bar >/dev/null/nonexistent; true) 2>/dev/null \
|| err_exit 'Redirection error with variable assignment causes shell to exit'

({ false; }; >/dev/null/nonexistent; true) 2>/dev/null \
|| err_exit 'Redirection error with compound command causes shell to exit'

# https://github.com/ksh93/ksh/issues/310
(fn() { false; }; fn >/dev/null/nonexistent; true) 2>/dev/null \
|| err_exit 'Redirection error with function execution causes shell to exit'

# ======
# Backported regression test from ksh93v- 2014-09-29 for the
# exit status of functions in command substitutions.
foo() {
  print -r foo | read
  return 1
}
o1=$(foo "foo")
status=$?
exp=1
((exp == status)) ||  err_exit 'function which fails inside of a command substitution returns wrong exit status' \
	"(expected '$exp', got '$status')"

# Backported test from ksh93v- 2014-07-21 for the exit status
# of subshells with a failing command without pipefail enabled.
x=$({ sleep .1; false;} | true)
status=$?
exp=0
(( exp == status )) || err_exit 'without pipefail, non-zero exit in pipeline causes command substitution to fail' \
	"(expected '$exp', got '$status')"

# ======
# trap/signal exit status tests

unset exp got
typeset -i exp got
sig=TERM

exp=$((${ kill -l "$sig";}+256))
{ "$SHELL" -c "trap : EXIT; kill -s $sig \$$; exit 42"; } 2>/dev/null
(((got=$?)==exp)) || err_exit "SIG$sig exit status with EXIT trap failed (got $got, expected $exp)"

exp=123
"$SHELL" -c "trap 'exit 123' EXIT; kill -s $sig \$$; exit 42"
(((got=$?)==exp)) || err_exit "SIG$sig exit status with EXIT trap failed (got $got, expected $exp)"

exp=42
"$SHELL" -c "trap : $sig; kill -s $sig \$$; exit 42"
(((got=$?)==exp)) || err_exit "exit status with $sig trap failed (got $got, expected $exp)"

exp=123
"$SHELL" -c "trap 'exit 123' $sig; kill -s $sig \$$; exit 42"
(((got=$?)==exp)) || err_exit "exit status with $sig trap failed (got $got, expected $exp)"

unset exp got sig

# ======
# trap status tests

exp=0
(trap 'false; exit' EXIT; true; exit)
let "(got=$?)==exp" || err_exit "pre-trap exit status not preserved (got $got, expected $exp)"

exp=1
(trap 'true; exit' EXIT; false; exit)
let "(got=$?)==exp" || err_exit "pre-trap exit status not preserved (got $got, expected $exp)"

exp=7
(trap 'false; exit 7' EXIT; exit 9)
let "(got=$?)==exp" || err_exit "explicit exit status in trap not honoured (got $got, expected $exp)"

exp=9
(trap 'false; exit' EXIT; exit 9)
let "(got=$?)==exp" || err_exit "explicit exit status outside trap not honoured (got $got, expected $exp)"

# An 'exit n' contained in a subshell inside a trap action must not
# leak into $? after the trap action: $? shall be restored to its
# pre-trap value. And a signal trap triggered from the EXIT trap
# action must run nested (not be discarded at exit), with its own
# 'exit' governing the shell's final exit status.
got=$("$SHELL" -c "trap '(exit 3) && echo BUG' INT; kill -s INT \$\$; echo after=\$?" 2>/dev/null)
[[ $got == after=0 ]] || err_exit "subshell 'exit n' in trap leaked into pre-trap status (got $(printf %q "$got"))"

got=$("$SHELL" -c "trap '(exit 3); echo in-exit-trap' EXIT; exit 5" 2>/dev/null)
exp=$?
[[ $got == in-exit-trap && $exp == 5 ]] || err_exit "subshell 'exit n' in EXIT trap leaked (got $(printf %q "$got"), status $exp)"

"$SHELL" -c "trap exit INT; trap 'true; kill -s INT \$\$' EXIT; false" 2>/dev/null
exp=$?
[[ $exp == 0 ]] || err_exit "bare exit in signal trap nested in EXIT trap ignored (got $exp, expected 0)"

got=$("$SHELL" -c "trap 'echo INT-TRAP' INT; trap 'echo EXIT-START; kill -s INT \$\$; echo EXIT-END' EXIT; exit 5" 2>/dev/null)
[[ $got == $'EXIT-START\nINT-TRAP\nEXIT-END' ]] || err_exit "signal trap during EXIT trap not run nested (got $(printf %q "$got"))"

# 'set -e' is enforced inside trap actions: a failing command there
# runs the ERR trap, if set, and exits with the failing status,
# without the pre-trap status being restored over it.
got=$("$SHELL" -c 'set -e; trap "false; echo BUG" USR1; kill -s USR1 $$' 2>/dev/null)
exp=$?
[[ -z $got && $exp == 1 ]] || err_exit "'set -e' ignored in trap action (got $(printf %q "$got"), status $exp, expected 1)"

got=$("$SHELL" -c 'set -e; trap "false; echo BUG" USR1; if kill -s USR1 $$; then :; fi; echo end' 2>/dev/null)
exp=$?
[[ -z $got && $exp == 1 ]] || err_exit "'set -e' ignored in trap action from tested context (got $(printf %q "$got"), status $exp, expected 1)"

"$SHELL" -c 'set -e; trap "false; echo BUG" EXIT; exit 5' 2>/dev/null
exp=$?
[[ $exp == 1 ]] || err_exit "'set -e' in EXIT trap not honoured (got $exp, expected 1)"

cat >errtrap.sh <<'EOF'
set -e
trap 'trap "echo ERR-TRAP" ERR; false; echo after' USR1
kill -s USR1 $$
EOF
got=$("$SHELL" errtrap.sh 2>/dev/null)
exp=$?
[[ $got == ERR-TRAP && $exp == 1 ]] || err_exit "ERR trap in trap action not run on failure (got $(printf %q "$got"), status $exp, expected 1)"

# An empty EXIT trap set in a KornShell function or subshell must not crash.
# Run each case in a separate shell so a crash does not abort this script.
got=$("$SHELL" -c 'function f { trap "" EXIT; }; f; echo ok' 2>&1)
[[ $got == ok ]] || err_exit "empty EXIT trap set in a function (expected ok, got $got)"
got=$("$SHELL" -c '(trap "" EXIT); echo ok' 2>&1)
[[ $got == ok ]] || err_exit "empty EXIT trap set in a subshell (expected ok, got $got)"
got=$("$SHELL" -c 'v=$(trap "" EXIT; trap); echo ok' 2>&1)
[[ $got == ok ]] || err_exit "empty EXIT trap set in a command substitution (expected ok, got $got)"

# https://github.com/ksh93/ksh/issues/1006
got=$("$SHELL" 2>&1 -c 'unset nounset; set -o nounset -o errexit; trap "echo \$?" EXIT;
	[[ -n $nounset ]] || echo Wot?' && echo "Clean." || echo "Exit code $?")
exp=$': nounset: parameter not set\n1\nExit code 1'
[[ $got == *"$exp" ]] || err_exit "value of \$ in EXIT trap (expected match of *$(printf %q "$exp"), got $(printf %q "$got"))"

# ======
END_TESTS
