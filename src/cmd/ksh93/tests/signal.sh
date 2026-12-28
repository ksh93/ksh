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
#                                                                      #
########################################################################

. "${SHTESTS_COMMON:-${0%/*}/_common}"
SETUP_TESTS

# These tests leave SIG[] as a cache of available signals that is used by other tests
unset n s t
typeset -A SIG
for s in $(kill -l)
do	if	! n=$(kill -l $s 2>/dev/null)
	then	err_exit "'kill -l $s' failed"
	elif	! t=$(kill -l $n 2>/dev/null)
	then	err_exit "'kill -l $n' failed"
	elif	[[ $s == ?(SIG)$t ]]
	then	SIG[${s#SIG}]=1
	elif	! m=$(kill -l $t 2>/dev/null)
	then	err_exit "'kill -l $t' failed"
	elif	[[ $m != $n ]]
	then	err_exit "'kill -l $s' => $n, 'kill -l $n' => $t, kill -l $t => $m -- expected $n"
	fi
done

# ======
# The following tests are run in parallel because they are slow; they are checked at the end
# note: Errors is known to be 0 upon invoking these

typeset -a parallel=( )  # array of PIDs

(
	# begin standalone SIGINT test generation

	cat > tst <<-'EOF'
	# shell trap tests
	#
	#    tst  control script that calls tst-1, must be run by ksh
	#  tst-1  calls tst-2
	#  tst-2  calls tst-3
	#  tst-3  defaults or handles and discards/propagates SIGINT
	#
	# initial -v option lists script entry and SIGINT delivery
	#
	# three test options
	#
	#     d call next script directly, otherwise via $SHELL -c
	#     t trap, echo, and kill self on SIGINT, otherwise x or SIGINT default if no x
	#     x trap, echo on SIGINT, and tst-3 exit 0, tst-2 exit, otherwise SIGINT default
	#     z trap, echo on SIGINT, and tst-3 exit 0, tst-2 exit 0, otherwise SIGINT default
	#
	# Usage: tst [-v] [-options] shell-to-test ...

	# "trap + sig" is an unadvertised extension for this test
	# if run from nmake SIGINT is set to SIG_IGN
	# this call sets it back to SIG_DFL
	# semantics w.r.t. function scope must be worked out before
	# making it public
	trap + INT

	set -o monitor

	function gen
	{
		typeset o t x d
		for x in - x z
		do	case $x in
			[$1])	for t in - t
				do	case $t in
					[$1])	for d in - d
						do	case $d in
							[$1])	o="$o $x$t$d"
							esac
						done
					esac
				done
			esac
		done
		echo '' $o
	}

	case $1 in
	-v)	v=v; shift ;;
	-*v*)	v=v ;;
	*)	v= ;;
	esac
	case $1 in
	*' '*)	o=$1; shift ;;
	-*)	o=$(gen $1); shift ;;
	*)	o=$(gen -txd) ;;
	esac
	case $# in
	0)	set ksh bash ksh88 pdksh ash zsh ;;
	esac
	for f in $o
	do	case $# in
		1)	;;
		*)	echo ;;
		esac
		for sh
		do	if	$sh -c 'exit 0' > /dev/null 2>&1
			then	case $# in
				1)	printf '%3s ' "$f" ;;
				*)	printf '%16s %3s ' "$sh" "$f" ;;
				esac
				$sh tst-1 $v$f $sh > tst.out &
				wait
				echo $(cat tst.out)
			fi
		done
	done
	case $# in
	1)	;;
	*)	echo ;;
	esac
	EOF

	cat > tst-1 <<-'EOF'
	exec 2>/dev/null
	rm -f tst-3.ready
	case $1 in
	*v*)	echo 1-main ;;
	esac
	{
		typeset -i i
		# wait up to 10 seconds for tst-3 to be ready to receive SIGINT
		for ((i=0; i<200; i++))
		do	[[ -e tst-3.ready ]] && break
			sleep .05
		done
		case $1 in
		*v*)	echo "SIGINT" ;;
		esac
		kill -s INT 0
	} &
	case $1 in
	*t*)	trap '
			echo 1-intr
			trap - INT
			# omitting the self kill exposes shells that deliver
			# the SIGINT trap but exit 0 for -xt
			# kill -s INT $$
		' INT
		;;
	esac
	case $1 in
	*d*)	tst-2 $1 $2; status=$? ;;
	*)	$2 -c "tst-2 $1 $2"; status=$? ;;
	esac
	printf '1-%04d\n' $status
	sleep .2
	rm -f tst-3.ready
	EOF

	cat > tst-2 <<-'EOF'
	case $1 in
	*z*)	trap '
			echo 2-intr
			exit 0
		' INT
		;;
	*x*)	trap '
			echo 2-intr
			exit
		' INT
		;;
	*t*)	trap '
			echo 2-intr
			trap - INT
			kill -s INT $$
		' INT
		;;
	esac
	case $1 in
	*v*)	echo 2-main ;;
	esac
	case $1 in
	*d*)	tst-3 $1 $2; status=$? ;;
	*)	$2 -c "tst-3 $1 $2"; status=$? ;;
	esac
	printf '2-%04d\n' $status
	EOF

	cat > tst-3 <<-'EOF'
	case $1 in
	*[xz]*)	trap '
			sleep .2
			echo 3-intr
			exit 0
		' INT
		;;
	*)	trap '
			sleep .2
			echo 3-intr
			trap - INT
			kill -s INT $$
		' INT
		;;
	esac
	case $1 in
	*v*)	echo 3-main ;;
	esac
	# tell tst-1 we're ready to receive SIGINT
	: > tst-3.ready
	sleep .5
	printf '3-%04d\n' $?
	EOF
	chmod +x tst tst-?

	# end standalone test generation

	PATH=.:$PATH
	tst "$SHELL" > SIGINT_tst.out

	typeset -A exp
	exp[---]="3-intr"
	exp[--d]="3-intr"
	exp[-t-]="3-intr 2-intr 1-intr 1-0258"
	exp[-td]="3-intr 2-intr 1-intr 1-0258"
	exp[x--]="3-intr 2-intr"
	exp[x-d]="3-intr 2-intr"
	exp[xt-]="3-intr 2-intr 1-intr 1-0000"
	exp[xtd]="3-intr 2-intr 1-intr 1-0000"
	exp[z--]="3-intr 2-intr 1-0000"
	exp[z-d]="3-intr 2-intr 1-0000"
	exp[zt-]="3-intr 2-intr 1-intr 1-0000"
	exp[ztd]="3-intr 2-intr 1-intr 1-0000"
	while	read ops out
	do	[[ $out == "${exp[$ops]}" ]] || err_exit "interrupt $ops test failed --" \
			"expected '${exp[$ops]}', got '$out'"
	done < SIGINT_tst.out
	exit "$Errors"
) &
parallel+=( $! )

(
	yes() for ((;;)); do print y; done
	export bindate=$(command -vx date)
	for exp in TERM VTALRM PIPE
	do	if	[[ ${SIG[$exp]} ]]
		then	{ "$SHELL" <<-EOF
				parentready=ready.$exp.\$\$
				foo() { return 0; }
				trap foo EXIT
				{
					typeset -i t=0
					while	[[ ! -e \$parentready && t++ -lt 30 ]]
					do	sleep .1
					done
					[[ -e \$parentready ]] || exit
					kill -$exp \$\$
					sleep 4
					kill -KILL \$\$ 2>/dev/nll
				} &
				yes |
				while read yes
				do	("\$bindate"; sleep .1)
					: >\$parentready
				done > /dev/null
			EOF
			} 2>/dev/null
			e=$?
			got=$(let "e>128" && kill -l "$e")
			[[ $got == "$exp" ]] || err_exit "kill -$exp \$\$ failed, got exit status $e${got:+/SIG$got}"
		fi
	done
) &
parallel+=( $! )

# Test for 'trap - INT' backported from ksh93v- 2013-07-27
(
	SECONDS=0
	(trap - INT; exec sleep 2) & sleep .5; kill -sINT $!
	wait $!
	(( SECONDS >= 1.8)) || err_exit "'trap - INT' causing trap to not be ignored"
	exit "$Errors"
) &
parallel+=( $! )

# Exit status, output and timing tests
(
	tmpf=$tmp/$sig${.sh.pid}
	SECONDS=0
	"$SHELL" 2>/dev/null -c 'sleep 2 && kill $$ & trap "print done; exit 3" EXIT; (sleep 5); print finished' > $tmpf
	e=$?
	[[ $e == 3 ]] || err_exit "exit status failed -- expected 3, got $e"
	x=$(<$tmpf)
	[[ $x == done ]] || err_exit "output failed -- expected 'done', got '$x'"
	(( SECONDS > 3.5 )) && err_exit "took $SECONDS seconds, expected around 2"
	exit "$Errors"
) &
parallel+=( $! )
(
	tmpf=$tmp/$sig${.sh.pid}
	SECONDS=0
	"$SHELL" 2>/dev/null -c 'sleep 2 && kill $$ & trap "print done; exit 3" EXIT; sleep 5; print finished' > $tmpf
	e=$?
	[[ $e == 3 ]] || err_exit "exit status failed -- expected 3, got $e"
	x=$(<$tmpf)
	[[ $x == done ]] || err_exit "output failed -- expected 'done', got '$x'"
	(( SECONDS > 3.5 )) && err_exit "took $SECONDS seconds, expected around 2"
	exit "$Errors"
) &
parallel+=( $! )
(
	tmpf=$tmp/$sig${.sh.pid}
	SECONDS=0
	{ "$SHELL" 2>/dev/null -c 'sleep 2 && kill $$ & trap "print done; exit 3" EXIT; (sleep 5); print finished' > $tmpf ;} 2>/dev/null
	e=$?
	[[ $e == 3 ]] || err_exit "exit status failed -- expected 3, got $e"
	x=$(<$tmpf)
	[[ $x == done ]] || err_exit "output failed -- expected 'done', got '$x'"
	(( SECONDS > 3.5 )) && err_exit "took $SECONDS seconds, expected around 2"
	exit "$Errors"
) &
parallel+=( $! )
(
	tmpf=$tmp/$sig${.sh.pid}
	SECONDS=0
	{ "$SHELL" 2>/dev/null -c 'sleep 2 && kill $$ & trap "print done; exit 3" EXIT; sleep 5; print finished' > $tmpf ;} 2>/dev/null
	e=$?
	[[ $e == 3 ]] || err_exit "exit status failed -- expected 3, got $e"
	x=$(<$tmpf)
	[[ $x == done ]] || err_exit "output failed -- expected 'done', got '$x'"
	(( SECONDS > 3.5 )) && err_exit "took $SECONDS seconds, expected around 2"
	exit "$Errors"
) &
parallel+=( $! )
(
	SECONDS=0
	x=$("$SHELL" 2>/dev/null -c 'sleep 2 && kill $$ & trap "print done; exit 3" EXIT; (sleep 5); print finished')
	e=$?
	[[ $e == 3 ]] || err_exit "exit status failed -- expected 3, got $e"
	[[ $x == done ]] || err_exit "output failed -- expected 'done', got '$x'"
	(( SECONDS > 3.5 )) && err_exit "took $SECONDS seconds, expected around 2"
	exit "$Errors"
) &
parallel+=( $! )
(
	SECONDS=0
	x=$("$SHELL" 2>/dev/null -c 'sleep 2 && kill $$ & trap "print done; exit 3" EXIT; sleep 5; print finished')
	e=$?
	[[ $e == 3 ]] || err_exit "exit status failed -- expected 3, got $e"
	[[ $x == done ]] || err_exit "output failed -- expected 'done', got '$x'"
	(( SECONDS > 3.5 )) && err_exit "took $SECONDS seconds, expected around 2"
	exit "$Errors"
) &
parallel+=( $! )

# regular builtins such as sleep(1) should defer trapped signals like their external command equivalents do
(
	typeset -F3 s=SECONDS
	(
		trap : USR2
		(
			sleep .1
			kill -s USR2 "${.sh.ppid}"
		) &
		sleep 1
	)
	(( SECONDS - s >= 1.0 )) || err_exit "sleep builtin fails to defer trapped signal"
	exit "$Errors"
) &
parallel+=( $! )

# ...but of course the -s option (stop sleeping if a signal is received) should continue to work
(
	typeset -F3 s=SECONDS
	(
		trap : USR2
		(
			sleep .1
			kill -s USR2 "${.sh.ppid}"
		) &
		sleep -s 1
	)
	(( SECONDS - s < 1.0 )) || err_exit "'sleep -s' incorrectly defers trapped signal"
	exit "$Errors"
) &
parallel+=( $! )

# SIGCHLD
(
	got=$(
		trap 'print -n got_child' CHLD
		sleep 2 &
		for	((i=0; i < 4; i++))
		do 	sleep .75
			print -n "$i"
		done
	)
	exp='01got_child23'
	[[ $got == "$exp" ]] || err_exit 'SIGCHLD not working' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
	exit "$Errors"
) &
parallel+=( $! )

# ======
(
	: disabling xtrace for this test
	set +x --pipefail
	{
		$SHELL 2> out2 <<- \EOF
			g=false
			trap 'print -u2 PIPED; $g && exit 0;g=true' PIPE
			while :
			do 	print hello
			done
		EOF
	} | {
		# use this read loop instead of head >/dev/null to avoid a race condition due to buffering
		typeset -i i
		for ((i=0; i<10; i++))
		do	read -r
		done
	}
) &
cop=$!
{ sleep 4; kill $cop; } 2>/dev/null &
spy=$!
if	wait $cop 2>/dev/null
then	: ok :
else	# 'wait $cop' will have passed on the nonzero exit status from the background job into $?
	e=$?
	err_exit "pipe with --pipefail PIPE trap hangs or produced an error" \
		"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"
fi
kill $spy 2>/dev/null
exp=$'PIPED\nPIPED'
[[ $(<out2) == "$exp" ]] || err_exit 'SIGPIPE output on standard error is not correct' \
	"(expected $(printf %q "$exp"), got $(printf %q "$(<out2)"))"
rm -f out2

# ======

if	[[ ${SIG[USR1]} ]]
then	float s
	exp=SIGUSR1
	: >out
	trap 'echo SIGUSR1 >out' USR1

	s=SECONDS
	got=$(LC_ALL=C $SHELL -c '
		trap "print SIGUSR1 ; exit 0" USR1
		(trap "" USR1 ; exec kill -USR1 $$ & sleep .5)
		print done')
	[[ $got == "$exp" ]] || err_exit 'subshell ignoring signal does not send signal to parent' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
	(( (SECONDS-s) < .4 )) && err_exit 'parent does not wait for child to complete before handling signal'

	(trap '' USR1; kill -USR1 $$)
	got=$(<out)
	[[ $got == "$exp" ]] || err_exit 'subshell ignoring signal does not send signal to parent [simple case]' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

	s=SECONDS
	got=$(LC_ALL=C $SHELL -c '
		trap "print SIGUSR1 ; exit 0" USR1
		(trap "exit" USR1 ; exec kill -USR1 $$ & sleep .5)
		print done')
	[[ $got == "$exp" ]] || err_exit 'subshell catching signal does not send signal to parent' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
	(( SECONDS-s < .4 )) && err_exit 'parent completes early'

	(trap 'echo wrong' USR1; kill -USR1 $$)
	got=$(<out)
	[[ $got == "$exp" ]] || err_exit 'subshell catching signal does not send signal to parent [simple case]' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

	trap - USR1
	unset s
fi


# The test for SIGBUS trap handling below is incompatible with ASan or UBSan
# because these implement their own SIGBUS handler independently of ksh.
# Also, Android does not allow ignoring SIGBUS.
if ! ((SHELL_ASAN || SHELL_UBSAN)) && ! [[ $HOSTTYPE == android.* ]]; then
	trap '' SIGBUS
	got=$("$SHELL" -c 'trap date SIGBUS; trap -p SIGBUS')
	[[ "$got" ]] && err_exit 'SIGBUS should not have a trap' \
		"(got $(printf %q "$got"))"
	trap -- - SIGBUS
fi

{
    x=$(
    $SHELL   <<- \++EOF
	timeout()
	{
		trap 'trap - TERM; return' TERM
		( sleep $1; kill -TERM $$ ) >/dev/null 2>&1 &
		sleep .3
	}
	timeout .1
	print ok
++EOF
    )
} 2> /dev/null
[[ $x == ok ]] || err_exit 'return without arguments in trap not preserving exit status'

x=$(
    $SHELL  <<- \++EOF
	set -o pipefail
	foobar()
	{
		for ((i=0; i < 10000; i++))
		do	print abcdefghijklmnopqrstuvwxyz
		done | head > /dev/null
	}
	foobar
	print ok
	++EOF
)
[[ $x == ok ]] || err_exit 'SIGPIPE exit status causes PIPE signal to be propagated'

x=$(
    $SHELL <<- \EOF
	trap "print GNAW" URG
	print 1
	( sleep .1 ; kill -URG $$ ; sleep .1 ; print S1 ; )
	print 2
EOF
)
[[ $x == $'1\nS1\nGNAW\n2' ]] || err_exit 'signal ignored in subshell not propagated to parent'

for sig in TERM ${SIG[RTMIN]:+RTMIN}
do	{
	"$SHELL" <<-EOF
		trap : $sig
		for ((i=0 ; i < 3 ; i++))
		do	sleep .1
			kill -s $sig \$\$ 2> /dev/null
		done &
		wait
	EOF
	} 2> /dev/null
	[[ $? == 0 ]] && err_exit "wait interrupted by caught SIG$sig should have non-zero exit status"
	{
	"$SHELL" <<-EOF
		for ((i=0 ; i < 3 ; i++))
		do	sleep .1
			kill -s $sig \$\$ 2> /dev/null
		done &
		wait
	EOF
	} 2> /dev/null
	[[ $(kill -l $?) == $sig ]] || err_exit "wait interrupted by SIG$sig not caught should exit with the value of that signal+256"
done

# ======
# A trapped signal interrupting 'read' or 'wait' runs the trap action
# and gives exit status 256+signum (not a generic 1, and must not
# leave the read blocked waiting for input that never arrives).
got=$($SHELL <<-\EOF
	trap "print TRAPPED" TERM
	(sleep .1; for ((i=0; i < 40; i++)); do kill -s TERM $$ 2> /dev/null || break; sleep .05; done) &
	wait
	print "wait=$?"
	EOF
)
exp=$((256 + $(kill -l TERM)))
[[ $got == *TRAPPED* && $got == *"wait=$exp"* ]] || err_exit 'wait interrupted by trapped signal not working' \
	"(expected TRAPPED and wait=$exp, got $(printf %q "$got"))"
got=$($SHELL <<-\EOF
	trap "print TRAPPED" USR1
	cat |&
	pid=$!
	(sleep .2; kill -USR1 $$) &
	read -p x
	print "read=$?"
	kill $pid 2> /dev/null
	EOF
)
exp=$((256 + $(kill -l USR1)))
[[ $got == *TRAPPED* && $got == *"read=$exp"* ]] || err_exit 'read interrupted by trapped signal not working' \
	"(expected TRAPPED and read=$exp, got $(printf %q "$got"))"

# sh.1: "A trap condition that is not caught or ignored by the function causes
# the function to terminate and the condition to be passed on to the caller."
function b
{
	sleep .3
	endb=1
}

function a
{
	trap 'endc=1' TERM
	b
	enda=1
}

{ sleep .1;kill -s TERM $$;}&
unset enda endb endc
a
[[ $endb ]] &&  err_exit 'TERM signal did not kill function b'
[[ $enda == 1 ]] || err_exit 'TERM signal killed function a'
[[ $endc == 1 ]] || err_exit 'TERM trap not triggered in function a'

# ======
# Exit status checks

# Verify that 'exit x' for x > 256 does not make the shell send a signal to itself
"$SHELL" -c 'exit $((256+9))'
let "$? == 256+9" && err_exit 'exit with status > 256 makes shell kill itself'

# Verify that the shell does not kill itself after detecting that a child process is killed by a signal,
# and that a signal still causes the exit status to be set to a value > 128
cat >"$tmp/sigtest.sh" <<\EOF
echo begin
"$1" -c 'kill -9 "$$"'
# this extra comment disables an exec optimization
EOF
expect=$'^begin\n/.*/sigtest.sh: line 2: [1-9][0-9]*: (Killed|Kill Thread)\n[1-9][0-9]{1,2}$'
actual=$(export LANG=C; "$SHELL" -c '"$1" "$2" "$1"; echo "$?"' x "$SHELL" "$tmp/sigtest.sh" 2>&1)
if	! [[ $actual =~ $expect ]]
then	[[ $actual == *Kill*Kill* ]] && msg='ksh killed itself' || msg='unexpected output'
	err_exit "$msg after child process signal (expected match to $(printf %q "$expect"); got $(printf %q "$actual"))"
fi
let "${actual##*$'\n'} > 128" || err_exit "child process signal did not cause exit status > 128" \
	"(got ${actual##*$'\n'})"

# ======
# Killing a non-existent job shouldn't cause a segfault.
# https://github.com/ksh93/ksh/issues/34
for c in % + -
do	got=$( { "$SHELL" -c "kill %$c"; } 2>&1 )
	[[ $? == 1 ]] || err_exit "'kill' doesn't handle a non-existent job correctly when passed '%$c'" \
		"(got $(printf %q "$got"))"
done

# ======
# SIGINFO should be supported by the kill builtin on platforms that have it.
if "$(whence -p kill)" -INFO $$ 2> /dev/null
then
	got=$(kill -INFO $$ 2>&1) || err_exit "kill builtin cannot send SIGINFO to processes when passed '-INFO'" \
		"(got $(printf %q "$got"))"
	got=$(kill -s INFO $$ 2>&1) || err_exit "kill builtin cannot send SIGINFO to processes when passed '-s INFO'" \
		"(got $(printf %q "$got"))"
fi

# ======
# Due to an off-by-one error, the last signal in 'kill -l' output wasn't treated properly and could crash.

sig=$(kill -l | tail -n 1)
exp="OK: $sig"

got=$(export sig; "$SHELL" -c '
	trap "print '\''OK: $sig'\''" "$sig"
	(kill -s "$sig" "$$")
	trap - "$sig"
' 2>&1)
((!(e = $?))) && [[ $got == "$exp" ]] || err_exit "failed to handle SIG$sig from subshell" \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

got=$(export sig; "$SHELL" -c '
	function tryTrap
	{
		kill -s "$1" "$$"
	}
	trap "print '\''OK: $sig'\''" "$sig"
	tryTrap "$sig"
	trap - "$sig"
' 2>&1)
((!(e = $?))) && [[ $got == "$exp" ]] || err_exit "failed to handle SIG$sig from ksh function" \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

# ======
# ksh-style functions didn't handle signals other than SIGINT and SIGQUIT (rhbz#1454804)
exp="HUP INT PIPE QUIT TERM USR1 USR2"
got=$(export exp; "$SHELL" -c '
	function tryTrap
	{
		kill -s "$1" "$$"
	}
	for sig in $exp			# split
	do	trap "print -n '\''$sig '\''" "$sig"
		tryTrap "$sig"
		trap - "$sig"
	done
' 2>&1)
got=${got% }	# rm final space
((!(e = $?))) && [[ $got == "$exp" ]] || err_exit "ksh function ignores global signal traps" \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

# ======
# Signal incorrectly issued when function returns with status > 256 and EXIT trap is active
# https://github.com/ksh93/ksh/issues/364
signum=${ kill -l SEGV; }
cat > exit267 <<-EOF  # unquoted delimiter; expansion active
	trap 'echo OK \$?' EXIT  # This trap triggers the crash
	function foo { return $((signum+256)); }
	foo
EOF
exp="OK $((signum+256))"
got=$( set +x; { "$SHELL" exit267; } 2>&1 )
(( (e=$?)==signum )) && [[ $got == "$exp" ]] || err_exit "'return' with status > 256:" \
	"(expected status $signum and $(printf %q "$exp"), got status $e and $(printf %q "$got"))"

cat > bar <<-'EOF'
	trap : EXIT
	function foo { "$SHELL" -c 'kill -s SEGV $$'; }
	foo 2> /dev/null
	echo OK
EOF
exp="OK"
got=$( set +x; { "$SHELL" bar; } 2>&1 )
(( (e=$?)==0 )) && [[ $got == "$exp" ]] || err_exit "segfaulting child process:" \
	"(expected status 0 and $(printf %q "$exp"), got status $e and $(printf %q "$got"))"

# ======
# A script that SIGINTs only itself (not the process group) should not cause the parent script to be interrupted
trap '' INT  # workaround for old ksh -- ignore SIGINT or the entire test suite gets interrupted
exp='258, continuing'
got=$("$SHELL" -c 'trap + INT; "$SHELL" -c '\''kill -s INT $$'\''; echo "$?, continuing"')
((!(e = $?))) && [[ $got == "$exp" ]] || err_exit "child process interrupting itself interrupts parent" \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"
trap - INT

# ======
# Ancient SIGCONT nonsense present as early as ksh88:
# the 'kill' built-in sent SIGCONT along with every non-SIGCONT signal issued!
set -- kill
case $(command -x kill --version 2>&1) in
*'AT&T Research'*)
	# reject -- old ksh builtin as external command, sends spurious SIGCONT (on OmniOS, maybe other illumos)
	;;
*)	set -- "$@" $(command -x -v kill)
	;;
esac
for sig in TERM HUP INT USR1
do	for cmd
	do	got=$("$SHELL" -c "trap 'echo \"SIGCONT (!!)\"' CONT; trap 'echo SIG$sig' $sig; $cmd -s $sig \$\$")
		[[ e=$? -eq 0 && $got == "SIG$sig" ]] || err_exit "CONT+$sig trap, SIG$sig issued using '$cmd':" \
			"expected status 0, SIG$sig;" \
			"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"
	done
done

# ======
# Unsetting the trap and resending the signal from within the trap action should terminate the shell
{ got=$("$SHELL" -c '
	trap "print -n B; trap - USR2; kill -s USR2 "$$"; print -n C" USR2
	print -n A
	kill -s USR2 "$$"
	print -n D
' 2>&1); } 2>/dev/null
e=$?
exp_e=$(( $(kill -l USR2) + 256 ))
exp='AB'
[[ e -eq exp_e && $got == "$exp" ]] || err_exit 'unset trap and reset signal from within trap action' \
	"(expected status $exp_e$( ((exp_e>128)) && print -n /SIG && kill -l "$exp_e") and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e") and $(printf %q "$got"))"

# Unsetting the trap and resending the signal from a POSIX function called by the trap action should terminate the shell
{ got=$("$SHELL" -c '
	fn() {
		print -n C
		trap - USR2
		kill -s USR2 "$$"
		print -n D
	}
	trap "print -n B; fn; print -n E" USR2
	print -n A
	kill -s USR2 "$$"
	print -n F
' 2>&1); } 2>/dev/null
e=$?
exp_e=$(( $(kill -l USR2) + 256 ))
exp='ABC'
[[ e -eq exp_e && $got == "$exp" ]] || err_exit 'unset trap and reset signal from POSIX function called by trap action' \
	"(expected status $exp_e$( ((exp_e>128)) && print -n /SIG && kill -l "$exp_e") and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e") and $(printf %q "$got"))"

# Unsetting the trap and resending the signal from a ksh function called by the trap action should terminate only the function
{ got=$("$SHELL" -c '
	function fn {
		print -n C
		trap - USR2
		kill -s USR2 "$$"
		print -n D
	}
	trap "print -n B; fn; print -n E" USR2
	print -n A
	kill -s USR2 "$$"
	print -n F
' 2>&1); } 2>/dev/null
e=$?
exp_e=0
exp='ABCEF'
[[ e -eq exp_e && $got == "$exp" ]] || err_exit 'unset trap and reset signal from ksh function called by trap action' \
	"(expected status $exp_e$( ((exp_e>128)) && print -n /SIG && kill -l "$exp_e") and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e") and $(printf %q "$got"))"

# ======
# A trapped signal must not be handled inside a command substitution; doing
# so can cause the trap action's effects or the comsub's result to be lost.
got=$("$SHELL" -c '
	trap "((n++))" USR1
	x=$(kill -s USR1 $$; sleep .1; print value)
	print "x=$x n=$n"
' 2>&1)
exp='x=value n=1'
[[ $got == "$exp" ]] || err_exit 'trap signal handled inside command substitution' \
       "(expected $(printf %q "$exp"), got $(printf %q "$got"))"
got=$("$SHELL" -c '
	trap "((n++))" USR1
	x=${ kill -s USR1 $$; sleep .1; print value; }
	print "x=$x n=$n"
' 2>&1)
exp='x=value n=1'
[[ $got == "$exp" ]] || err_exit 'trap signal handled inside shared-state command substitution' \
       "(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# An ignored signal must not make a shared-state command substitution fork,
# as that would stop it sharing state.
unset w
trap '' USR1
x=${ kill -s USR1 $$; w=shared; print value; }
trap - USR1
exp='x=value w=shared'
got="x=$x w=${w-unset}"
[[ $got == "$exp" ]] || err_exit 'ignored signal makes shared-state command substitution fork' \
       "(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset w x

# A ksh function scope resets traps, so a signal trapped by the caller must
# still be deferred for a command substitution run by a discipline function;
# otherwise the trap discards the discipline's .sh.value.
got=$("$SHELL" -c '
	trap "((n++))" USR1
	function var.get { .sh.value=$(kill -s USR1 $$; sleep .1; print value); }
	y=$var
	print "y=$y n=$n"
' 2>&1)
exp='y=value n=1'
[[ $got == "$exp" ]] || err_exit 'trap signal discards discipline command substitution value' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
got=$("$SHELL" -c '
	trap "((n++))" USR1
	function var.get { .sh.value=${ kill -s USR1 $$; sleep .1; print value; }; }
	y=$var
	print "y=$y n=$n"
' 2>&1)
exp='y=value n=1'
[[ $got == "$exp" ]] || err_exit 'trap signal discards discipline shared-state command substitution value' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# A command substitution may turn into a real forked subshell at any point;
# 'ulimit -c 0' forces the fork. The forked child must not run the trap action
# that the parent still has queued, or its remaining output would be lost.
got=$("$SHELL" -c '
	trap "((n++))" USR1
	x=$(kill -s USR1 $$; ulimit -c 0; print value)
	print "x=$x n=$n"
' 2>&1)
exp='x=value n=1'
[[ $got == "$exp" ]] || err_exit 'trap signal loses the output of a forked command substitution' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# The same applies to a subshell that is not a command substitution: a signal
# trapped by the caller must not interrupt it, so the whole subshell runs and
# the caller's trap action runs afterwards.
got=$("$SHELL" -c '
	trap "((n++))" USR1
	(print one; kill -s USR1 $$; print two)
	print "n=$n"
' 2>&1)
exp='one
two
n=1'
[[ $got == "$exp" ]] || err_exit 'trap signal interrupts a subshell' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# A trapped signal arriving while a trap action runs is deferred until
# the action completes, then delivered (ksh 93v- semantics): this holds
# for a different signal, and for a resend of the same signal (which
# re-runs its trap action after the current one).
got=$("$SHELL" -c '
	trap "print foo; kill -s USR2 $$; print bar" USR1
	trap "print USR2" USR2
	kill -s USR1 $$
	print after
' 2>&1)
exp=$'foo\nbar\nUSR2\nafter'
[[ $got == "$exp" ]] || err_exit 'different-signal trap during trap action not deferred until trap action completes' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
got=$("$SHELL" -c '
	n=0
	trap "((n++)); print handler\$n; ((n<2)) && kill -s USR1 $$; print end\$n" USR1
	kill -s USR1 $$
	print after$n
' 2>&1)
exp=$'handler1\nend1\nhandler2\nend2\nafter2'
[[ $got == "$exp" ]] || err_exit 'same-signal resend during trap action not deferred until trap action completes' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# A signal sent to a child just before it execs must not be lost at execve().
# First two forms exec via a forked child; the third signals the spawnveg grandchild.
sleepbin=$(PATH=${DEFPATH:-$(getconf PATH)}; whence -p sleep 2>/dev/null)
if [[ $sleepbin ]]
then	typeset -i i lost
	trap : TERM
	lost=0
	for ((i=0; i<50; i++))
	do	(exec "$sleepbin" 1) &
		pid=$!
		kill -TERM "$pid"
		wait "$pid" 2>/dev/null
		st=$?
		((st==0 && lost++))
	done
	trap - TERM
	((lost==0)) || err_exit "SIGTERM lost at execve in $lost/50 subshell exec children"
	trap : TERM
	lost=0
	for ((i=0; i<50; i++))
	do	"$sleepbin" 1 &
		pid=$!
		kill -TERM "$pid"
		wait "$pid" 2>/dev/null
		st=$?
		((st==0 && lost++))
	done
	trap - TERM
	((lost==0)) || err_exit "SIGTERM lost at execve in $lost/50 background children"
	# Foreground form (spawnveg): signal the grandchild as soon as it appears.
	if [[ $HOSTTYPE == linux.* || $HOSTTYPE == android.* ]] && [[ -d /proc/self/task ]]
	then	typeset -i j tried
		lost=0
		tried=0
		outf=$tmp/execve-term.$$.out
		for ((i=0; i<25; i++))
		do	"$SHELL" -c 'trap : TERM; "$1" 2; print "st=$?"' x "$sleepbin" > "$outf" 2>/dev/null &
			pid=$!
			gpid=
			for ((j=0; j<20000; j++))
			do	[[ -d /proc/$pid/task ]] || break
				set -- $(< /proc/$pid/task/$pid/children 2>/dev/null)
				if (( $# >= 1 ))
				then	gpid=$1
					break
				fi
			done
			if [[ -n $gpid ]]
			then	((tried++))
				kill -TERM $gpid 2>/dev/null
			fi
			wait "$pid" 2>/dev/null
			if [[ $gpid && $(< "$outf") == "st=0" ]]
			then	((lost++))
			fi
		done
		((lost==0)) || err_exit "SIGTERM lost at execve in $lost/$tried foreground spawned children"
		unset j tried outf
	fi
	unset i lost
fi

# ====== ADD NEW TESTS ABOVE THIS LINE ======
# checks tests run in parallel (see top)
for pid in "${parallel[@]}"
do	wait "$pid" || ((Errors += $?))
done

# ======
END_TESTS
