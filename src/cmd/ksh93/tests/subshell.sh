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

typeset -F SECONDS  # for fractional seconds in PS4

builtin getconf 2> /dev/null
bincat=$(PATH=$(getconf PATH) whence -p cat)
binecho=$(PATH=$(getconf PATH) whence -p echo)
# make an external 'sleep' command that supports fractional seconds
binsleep=$tmp/.sleep.sh  # hide to exclude from simple wildcard expansion
cat >"$binsleep" <<EOF
#!$SHELL
sleep "\$@"
EOF
chmod +x "$binsleep"

# ======
# The following tests are run in parallel because they are slow; they are checked at the end
# note: Errors is known to be 0 upon invoking these

typeset -a parallel=( )  # array of PIDs

(
	# Command substitutions lost output from child processes that are not waited for
	# https://github.com/ksh93/ksh/issues/124
	typeset -F3 startsec diff
	for fork in ':' 'ulimit -c 0'
	do
		case $fork in
		:)	forkmsg='' ;;
		*)	forkmsg='forked ' ;;
		esac

		got=$(echo "<$( $fork; ( (sleep .05; echo after) & ); echo now)>")
		exp=$'<now\nafter>'
		[[ $got == "$exp" ]] || err_exit "${forkmsg}command substitution output from non-waited-for child" \
			"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

		# Original reproducer from the issue: the output of a background child of a
		# foreground process must follow the command substitution's own later output
		got=$(echo "<$( $fork; "$SHELL" -c '(sleep .05; echo after) &'; echo now)>")
		exp=$'<now\nafter>'
		[[ $got == "$exp" ]] || err_exit "${forkmsg}command substitution output from background child" \
			"of foreground process" \
			"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

		# A persistent redirection of any other file descriptor to standard output
		# must not stop this fix from working: such file descriptors must be
		# connected to the pipe as well (re: sh_comsubpipe())
		got=$(echo "<$( $fork; set +x; exec 2>&1; "$SHELL" -c '(sleep .05; echo after) &'; echo now)>")
		exp=$'<now\nafter>'
		[[ $got == "$exp" ]] || err_exit "${forkmsg}command substitution output from background child" \
			"with stderr redirected to stdout" \
			"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

		# File descriptor 2 is not special: any file descriptor redirected to
		# standard output must be treated the same way.
		got=$(echo "<$( $fork; { "$SHELL" -c '(sleep .05; echo after) >&5 &'; } 5>&1; echo now)>")
		exp=$'<now\nafter>'
		[[ $got == "$exp" ]] || err_exit "${forkmsg}command substitution output from background child" \
			"with fd 5 redirected to stdout" \
			"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

		# And it must all keep working with 'eval', too.
		got=$(echo "<$( $fork; eval '"$SHELL" -c '\''(sleep .05; echo after) >&7 &'\' 7>&1; echo now)>")
		exp=$'<now\nafter>'
		[[ $got == "$exp" ]] || err_exit "${forkmsg}command substitution output from eval'ed background child" \
			"with fd 7 redirected to stdout" \
			"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

		# A command's own redirections must not be able to pick up the shell's
		# internal file descriptors, such as the command substitution's output
		# pipe, which is open in the command substitution process while a child
		# process is spawned: a redirection to an unopened file descriptor must
		# fail, just as it would outside a command substitution
		got=$(echo "<$( $fork; exec 3>&1 2>/dev/null
			for fd in 4 5 6 7 8 9
			do	"$SHELL" -c 'echo hi' 2>&$fd || echo fail
			done )>")
		exp=$'<fail\nfail\nfail\nfail\nfail\nfail>'
		[[ $got == "$exp" ]] || err_exit "${forkmsg}command substitution exposes its internal output pipe to command redirections" \
			"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

		# ...but the command substitution's own output to such a file descriptor
		# must not be reordered or moved, and the redirection must be restored
		got=$(echo "<$( $fork; set +x; exec 2>&1; "$SHELL" -c 'echo err >&2'; echo out; echo last >&2)>")
		exp=$'<err\nout\nlast>'
		[[ $got == "$exp" ]] || err_exit "${forkmsg}command substitution output order with stderr redirected to stdout" \
			"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

		# Nesting exercise
		got=$(echo "<$( $fork; ( (sleep .05; got=$(echo "<$( $fork; ( (sleep .05;
			got=$(echo "<$( $fork; ( (sleep .05; echo after) & ); echo now)>");
			echo "$got"; echo after) & ); echo now)>"); echo "$got"; echo after) & ); echo now)>")
		exp=$'<now\n<now\n<now\nafter>\nafter>\nafter>'
		[[ $got == "$exp" ]] || err_exit "nested ${forkmsg}command substitutions output from non-waited-for children" \
			"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

		# The order should be reversed if the child processes /is/ waited for
		got=$(echo "<$( $fork; ( (sleep .05; echo not_after) & wait ); echo now)>")
		exp=$'<not_after\nnow>'
		[[ $got == "$exp" ]] || err_exit "${forkmsg}command substitution output from waited-for child" \
			"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

		# Test persistent redirection inside command substitution
		got=$("$SHELL" -c \
			"{ sleep .25; kill -KILL \$\$; } & x=$( $fork; redirect 3>&1; echo hi); print -r -- \"\$x\"; kill \$!" 2>&1)
		[[ e=$? -eq 0 && $got == hi ]] \
			|| err_exit "${forkmsg}command substitution containing a persistent stdout redirection" \
				"(expected status 0 and 'hi'," \
				"got status $e$(let 'e>128' && print -n /SIG && kill -l "$e") and $(printf %q "$got"))"

		# The comsub should stop blocking when the child closes its standard output.
		# The children's sleep durations are much longer than the thresholds
		# below, so that child startup time under load fits within the
		# thresholds while wrongly waiting for a child would exceed them by far.
		startsec=SECONDS
		: $( $fork; (redirect >&-; sleep 5) & )
		(( (diff = SECONDS - startsec) < 2 )) \
			|| err_exit "${forkmsg}comsub fails to unblock when subshell child closes stdout" \
				"(took ${diff}s)"
		startsec=SECONDS
		: $( $fork; ("$SHELL" -c 'redirect >&-; sleep 5') & )
		(( (diff = SECONDS - startsec) < 2 )) \
			|| err_exit "${forkmsg}comsub fails to unblock when non-subshell child closes stdout" \
				"(took ${diff}s)"
		# ...or when the child redirects its standard output
		startsec=SECONDS
		: $( $fork; (redirect >/dev/null; sleep 5) & )
		(( (diff = SECONDS - startsec) < 2 )) \
			|| err_exit "${forkmsg}comsub fails to unblock when subshell child closes stdout" \
				"(took ${diff}s)"
		startsec=SECONDS
		: $( $fork; ("$SHELL" -c 'redirect >/dev/null; sleep 5') & )
		(( (diff = SECONDS - startsec) < 2 )) \
			|| err_exit "${forkmsg}comsub fails to unblock when non-subshell child closes stdout" \
				"(took ${diff}s)"
		# ...but *not* when the child redirects its standard output back to itself
		startsec=SECONDS
		: $( $fork; (redirect 3>&1; redirect 1>&3; sleep 1) & )
		(( (diff = SECONDS - startsec) >= .5 )) \
			|| err_exit "${forkmsg}comsub fails to block when subshell child redirects stdout to itself" \
				"(took ${diff}s)"
		startsec=SECONDS
		: $( $fork; ("$SHELL" -c 'redirect 3>&1; redirect 1>&3; sleep 1') & )
		(( (diff = SECONDS - startsec) >= .5 )) \
			|| err_exit "${forkmsg}comsub fails to block when non-subshell child redirects stdout to itself" \
				"(took ${diff}s)"
	done
	exit "$Errors"
) &
parallel+=( $! )

# ======
z=()
z.foo=( [one]=hello [two]=(x=3 y=4) [three]=hi)
z.bar[0]=hello
z.bar[2]=world
z.bar[1]=(x=4 y=5)
val='(
	typeset -a bar=(
		[0]=hello
		[2]=world
		[1]=(
			x=4
			y=5
		)
	)
	typeset -A foo=(
		[one]=hello
		[three]=hi
		[two]=(
			x=3
			y=4
		)
	)
)'
[[ $z == "$val" ]] || err_exit 'compound variable with mixed arrays not working'
z.bar[1]=yesyes
[[ ${z.bar[1]} == yesyes ]] || err_exit 'reassign of indexed array compound variable fails'
z.bar[1]=(x=12 y=5)
[[ ${z.bar[1]} == $'(\n\tx=12\n\ty=5\n)' ]] || err_exit 'reassign array simple to compound variable fails'
eval val="$z"
(
	z.foo[three]=good
	[[ ${z.foo[three]} == good ]]
) || err_exit 'associative array assignment in subshell not working'
[[ $z == "$val" ]] || err_exit 'compound variable changes after associative array assignment'
eval val="$z"
(
	z.foo[two]=ok
	[[ ${z.foo[two]} == ok ]] || exit 101
	z.bar[1]=yes
	[[ ${z.bar[1]} == yes ]] || exit 102
)
case $? in
0)	;;
101)	err_exit 'associative array assignment to compound variable in subshell not working' ;;
102)	err_exit 'indexed array assignment to compound variable in subshell not working' ;;
*)	err_exit 'assignment to compound variable in subshell fails' ;;
esac
[[ $z == "$val" ]] || err_exit 'compound variable changes after associative array assignment'

x=(
	foo=( qqq=abc rrr=def)
	bar=( zzz=no rst=fed)
)
eval val="$x"
(
	unset x.foo
	[[ ${x.foo.qqq} ]] && exit 101
	x.foo=good
	[[ ${x.foo} == good ]] || exit 102
)
case $? in
0)	;;
101)	err_exit 'x.foo.qqq should be unset' ;;
102)	err_exit 'x.foo should be good' ;;
*)	err_exit "x.foo fails" ;;
esac
[[ $x == "$val" ]] || err_exit 'compound variable changes after unset leaves'
unset l
(
	l=( a=1 b="BE" )
)
[[ ${l+foo} != foo ]] || err_exit 'l should be unset'

TEST_notfound=notfound
while	whence $TEST_notfound >/dev/null 2>&1
do	TEST_notfound=notfound-$RANDOM
done

for exp in 65535 65536
do	got=$($SHELL -c 'x=$(printf "%.*c" '$exp' x); print ${#x}' 2>&1)
	[[ $got == $exp ]] || err_exit "large command substitution failed -- expected $exp, got $got"
done

integer BS=1024 nb=64 ss=60 bs no
for bs in $BS 1
do	$SHELL -c '
		{
			sleep '$ss'
			kill -KILL $$
		} &
		set -- $(printf %.'$(($BS*$nb))'c x | dd bs='$bs')
		print ${#1}
		kill $!
	' > $tmp/sub 2>/dev/null
	no=$(<$tmp/sub)
	(( no == (BS * nb) )) || err_exit "shell hangs on command substitution output size >= $BS*$nb with write size $bs -- expected $((BS*nb)), got ${no:-0}"
done
# this time with redirection on the trailing command
for bs in $BS 1
do	$SHELL -c '
		{
			sleep 2
			sleep '$ss'
			kill -KILL $$
		} &
		set -- $(printf %.'$(($BS*$nb))'c x | dd bs='$bs' 2>/dev/null)
		print ${#1}
		kill $!
	' > $tmp/sub 2>/dev/null
	no=$(<$tmp/sub)
	(( no == (BS * nb) )) || err_exit "shell hangs on command substitution output size >= $BS*$nb with write size $bs and trailing redirection -- expected $((BS*nb)), got ${no:-0}"
done

# exercise command substitution trailing newline logic w.r.t. pipe vs. tmp file io

set -- \
	'post-line print'								\
	'$TEST_unset; ($TEST_fork; print 1); print'					\
	1										\
	'pre-line print'								\
	'$TEST_unset; ($TEST_fork; print); print 1'					\
	$'\n1'										\
	'multiple pre-line print'							\
	'$TEST_unset; ($TEST_fork; print); print; ($TEST_fork; print 1); print'		\
	$'\n\n1'									\
	'multiple post-line print'							\
	'$TEST_unset; ($TEST_fork; print 1); print; ($TEST_fork; print); print'		\
	1										\
	'intermediate print'								\
	'$TEST_unset; ($TEST_fork; print 1); print; ($TEST_fork; print 2); print'	\
	$'1\n\n2'									\
	'simple variable'								\
	'$TEST_unset; ($TEST_fork; l=2; print "$l"); print $l'				\
	2										\
	'compound variable'								\
	'$TEST_unset; ($TEST_fork; l=(a=2 b="BE"); print "$l"); print $l'		\
	$'(\n\ta=2\n\tb=BE\n)'								\

export TEST_fork TEST_unset

while	(( $# >= 3 ))
do	txt=$1
	cmd=$2
	exp=$3
	shift 3
	for TEST_unset in '' 'unset var'
	do	for TEST_fork in '' 'ulimit -c 0'
		do	for TEST_shell in "eval" "$SHELL -c"
			do	if	! got=$($TEST_shell "$cmd")
				then	err_exit "${TEST_shell/*-c/\$SHELL -c} ${TEST_unset:+unset }${TEST_fork:+fork }$txt print failed"
				elif	[[ "$got" != "$exp" ]]
				then	EXP=$(printf %q "$exp")
					GOT=$(printf %q "$got")
					err_exit "${TEST_shell/*-c/\$SHELL -c} ${TEST_unset:+unset }${TEST_fork:+fork }$txt command substitution failed -- expected $EXP, got $GOT"
				fi
			done
		done
	done
done

r=$( ($SHELL -c '
	{
		sleep 32
		kill -KILL $$
	} &
	for v in $(set | sed "s/=.*//")
	do	command unset $v
	done
	typeset -Z5 I
	for ((I = 0; I < 1024; I++))
	do	eval A$I=1234567890
	done
	a=$(set 2>&1)
	print ok
	kill -KILL $!
') 2>/dev/null)
[[ $r == ok ]] || err_exit "large subshell command substitution hangs"

for TEST_command in '' $TEST_notfound
do	for TEST_exec in '' 'exec'
	do	for TEST_fork in '' 'ulimit -c 0;'
		do	for TEST_redirect in '' '>/dev/null'
			do	for TEST_substitute in '' ': $'
				do

	TEST_test="$TEST_substitute($TEST_fork $TEST_exec $TEST_command $TEST_redirect)"
	[[ $TEST_test == '('*([[:space:]])')' ]] && continue
	r=$($SHELL -c '
		{
			sleep 2
			kill -KILL $$
		} &
		{ '"$TEST_test"'; } 2>/dev/null
		kill $!
		print ok
		')
	[[ $r == ok ]] || err_exit "shell hangs on $TEST_test"

				done
			done
		done
	done
done

$SHELL -c '( autoload xxxxx);print -n' ||  err_exit 'autoloaded functions in subshells can cause failure'
foo=$($SHELL  <<- ++EOF++
	(trap 'print bar' EXIT;print -n foo)
	++EOF++
)
[[ $foo == foobar ]] || err_exit 'trap on exit when last commands is subshell is not triggered'

if	(ulimit -n 1024) 2>/dev/null
then	err=$(
		ulimit -n 1024
		$SHELL  2>&1  <<- \EOF
			date=$(whence -p date)
			function foo
			{
				x=$( $date > /dev/null 2>&1 ;:)
			}
			# consume almost all fds to push the test to the fd limit #
			integer max=$(ulimit --nofile)
			(( max -= 6 ))
			for ((i=20; i < max; i++))
			do	exec {i}>&1
			done
			for ((i=0; i < 20; i++))
			do	y=$(foo)
			done
		EOF
	) || {
		err=${err%%$'\n'*}
		err=${err#*:}
		err=${err##[[:space:]]}
		err_exit "nested command substitution with redirections failed -- $err"
	}
else	warning "can't set ulimit; skipping test for nested command substitution with redirections"
fi

exp=0
$SHELL -c $'
	function foobar
	{
		print "hello world"
	}
	[[ $(getopts \'[+?X\ffoobar\fX]\' v --man 2>&1) == *"Xhello worldX"* ]]
	exit '$exp$'
'
got=$?
[[ $got == $exp ]] || err_exit "getopts --man runtime callout with nonzero exit terminates shell -- expected '$exp', got '$got'"
exp=ok
got=$($SHELL -c $'
	function foobar
	{
		print "hello world"
	}
	[[ $(getopts \'[+?X\ffoobar\fX]\' v --man 2>&1) == *"Xhello worldX"* ]]
	print '$exp$'
')
[[ $got == $exp ]] || err_exit "getopts --man runtime callout with nonzero exit terminates shell -- expected '$exp', got '$got'"

# command substitution variations #
set -- \
	'$('			')'		\
	'${ '			'; }'		\
	'$(ulimit -c 0; '	')'		\
	'$( ('			') )'		\
	'${ ('			'); }'		\
	'`'			'`'		\
	'`('			')`'		\
	'`ulimit -c 0; '	'`'		\
	# end of table #
exp=ok
testcase[1]='
	if	%sexpr "NOMATCH" : ".*Z" >/dev/null%s
	then	print error
	else	print ok
	fi
	exit %s
'
testcase[2]='
	function bar
	{
		pipeout=%1$sprintf Ok | tr O o%2$s
		print $pipeout
		return 0
	}
	foo=%1$sbar%2$s || foo="exit status $?"
	print $foo
	exit %3$s
'
while	(( $# >= 2 ))
do	for ((TEST=1; TEST<=${#testcase[@]}; TEST++))
	do	body=${testcase[TEST]}
		for code in 0 2
		do	got=${ printf "$body" "$1" "$2" "$code" | $SHELL 2>&1 }
			status=$?
			if	(( status != code ))
			then	err_exit "test $TEST '$1...$2 exit $code' failed -- exit status $status, expected $code"
			elif	[[ $got != $exp ]]
			then	err_exit "test $TEST '$1...$2 exit $code' failed -- got '$got', expected '$exp'"
			fi
		done
	done
	shift 2
done

# Regression introduced in 93v- beta; let's make sure not to backport it to 93u+m
# Ref.: https://github.com/att/ast/issues/478
expect='foo=bar'
actual=$(
	bin_echo=${ whence -p echo; } || bin_echo=echo
	foo=$(print `"$bin_echo" bar`) # should print nothing
	print foo=$foo                 # should print "foo=bar"
)
[[ $actual == "$expect" ]] \
|| err_exit 'Backticks nested in $( ) result in misdirected output' \
	"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"

# the next tests loop on all combinations of
#	{ SUB CAT INS TST APP } X { file-sizes }
# where the file size starts at 1Ki and doubles up to and including 1Mi
#
# the tests and timeouts are done in async subshells to prevent
# the test harness from hanging
if builtin cat 2> /dev/null; then
	SUB=(
		( BEG='$( '	END=' )'	)
		( BEG='${ '	END='; }'	)
	)
	CAT=(  cat  $bincat  )
	INS=(  ""  "builtin cat; "  "builtin -d cat $bincat; "  ": > /dev/null; "  )
	APP=(  ""  "; :"  )
	TST=(
		( CMD='print foo | $cat'			EXP=3		)
		( CMD='$cat < $tmp/lin'						)
		( CMD='cat $tmp/lin | $cat'					)
		( CMD='read v < $tmp/buf; print $v'		LIM=4*1024	)
		( CMD='cat $tmp/buf | read v; print $v'		LIM=4*1024	)
	)

	if	cat /dev/fd/3 3</dev/null >/dev/null 2>&1 || whence mkfifo > /dev/null
	then	T=${#TST[@]}
		TST[T].CMD='$cat <(print foo)'
		TST[T].EXP=3
	fi

	# prime the two data files to 512 bytes each
	# $tmp/lin has newlines every 16 bytes and $tmp/buf has no newlines
	# the outer loop doubles the file size at top

	buf=$'1234567890abcdef'
	lin=$'\n1234567890abcde'
	for ((i=0; i<5; i++))
	do	buf=$buf$buf
		lin=$lin$lin
	done
	print -n "$buf" > $tmp/buf
	print -n "$lin" > $tmp/lin

	unset SKIP
	for ((n=1024; n<=1024*1024; n*=2))
	do	cat $tmp/buf $tmp/buf > $tmp/tmp
		mv $tmp/tmp $tmp/buf
		cat $tmp/lin $tmp/lin > $tmp/tmp
		mv $tmp/tmp $tmp/lin
		for ((S=0; S<${#SUB[@]}; S++))
		do	for ((C=0; C<${#CAT[@]}; C++))
			do	cat=${CAT[C]}
				for ((I=0; I<${#INS[@]}; I++))
				do	for ((A=0; A<${#APP[@]}; A++))
					do	for ((T=0; T<${#TST[@]}; T++))
						do	#undent...#

	if	[[ ! ${SKIP[S][C][I][A][T]} ]]
	then	eval "{ x=${SUB[S].BEG}${INS[I]}${TST[T].CMD}${APP[A]}${SUB[S].END}; print \${#x}; } >\$tmp/out &"
		m=$!
		{ sleep 4; kill -9 $m; } &
		k=$!
		wait $m
		h=$?
		kill -9 $k
		{ wait $k; } 2>/dev/null  # suppress 'wait: $pid: Killed'
		got=$(<$tmp/out)
		if	[[ ! $got ]] && (( h ))
		then	got=HUNG
		fi
		if	[[ ${TST[T].EXP} ]]
		then	exp=${TST[T].EXP}
		else	exp=$n
		fi
		if	[[ $got != $exp ]]
		then	# on failure skip similar tests on larger files sizes #
			SKIP[S][C][I][A][T]=1
			siz=$(printf $'%#i' $exp)
			cmd=${TST[T].CMD//\$cat/$cat}
			cmd=${cmd//\$tmp\/buf/$siz.buf}
			cmd=${cmd//\$tmp\/lin/$siz.lin}
			err_exit "'x=${SUB[S].BEG}${INS[I]}${cmd}${APP[A]}${SUB[S].END} && print \${#x}' failed -- expected '$exp', got '$got'"
		elif	[[ ${TST[T].EXP} ]] || (( TST[T].LIM >= n ))
		then	SKIP[S][C][I][A][T]=1
		fi
	fi

							#...indent#
						done
					done
				done
			done
		done
	done
fi

# specifics -- there's more?

{
	cmd='{ exec 5>/dev/null; print "$(set +x; eval ls -d . 2>&1 1>&5)"; } >$tmp/out &'
	eval $cmd
	m=$!
	{ sleep 4; kill -9 $m; } &
	k=$!
	wait $m
	h=$?
	kill -9 $k
	wait $k
	got=$(<$tmp/out)
} 2>/dev/null
exp=''
if	[[ ! $got ]] && (( h ))
then	got=HUNG
fi
if	[[ $got != $exp ]]
then	err_exit "eval '$cmd' failed -- expected '$exp', got '$got'"
fi

float t1=$SECONDS

$SHELL -c '( "$1" 5 </dev/null >/dev/null 2>&1 & );exit 0' x "$binsleep" | cat
(( (SECONDS-t1) > 4 )) && err_exit '/bin/sleep& in subshell hanging'
((t1=SECONDS))

$SHELL -c '( sleep 5 </dev/null >/dev/null 2>&1 & );exit 0' | cat
(( (SECONDS-t1) > 4 )) && err_exit 'sleep& in subshell hanging'

exp=HOME=$HOME
( HOME=/bin/sh )
got=$(env | grep ^HOME=)
[[ $got == "$exp" ]] ||  err_exit "( HOME=/bin/sh ) cleanup failed -- expected '$exp', got '$got'"

cmd='echo $((case x in x)echo ok;esac);:)'
exp=ok
got=$($SHELL -c "$cmd" 2>&1)
[[ $got == "$exp" ]] ||  err_exit "'$cmd' failed -- expected '$exp', got '$got'"

cmd='eval '\''for i in 1 2; do eval "\"\$binecho\" x"; done'\'
exp=$'x\nx'
got=$(export binecho; $SHELL -c "$cmd")
if	[[ $got != "$exp" ]]
then	EXP=$(printf %q "$exp")
	GOT=$(printf %q "$got")
	err_exit "'$cmd' failed -- expected $EXP, got $GOT"
fi

("$SHELL" -c '
	sleep 20 & pid=$!
	{
		x=$( ( "$SHELL" -c "integer i; for((i=1;i<=60000;i++)); do print \$i; done" ) )
		kill -9 $pid
	} &
	wait $pid
') 2> /dev/null
(( $? )) ||  err_exit 'nested command substitution with large output hangs'

(.sh.foo=foobar)
[[ ${.sh.foo} == foobar ]] && err_exit '.sh subvariables in subshells remain set'
[[ $(export bincat; $SHELL -c 'print 1 | : "$("$bincat" <("$bincat"))"') ]] && err_exit 'process substitution not working correctly in subshells'

# config hang bug
integer i
for ((i=1; i < 1000; i++))
do	typeset foo$i=$i
done
{
    : $( (ac_space=' '; set | grep ac_space) 2>&1)
} < /dev/null | cat > /dev/null &
sleep  1.5
if	kill -KILL $! 2> /dev/null
then	err_exit 'process timed out with hung comsub'
fi
wait $! 2> /dev/null
(( $? > 128 )) && err_exit 'incorrect exit status with comsub'

$SHELL 2> /dev/null -c '[[ ${ print foo },${ print bar } == foo,bar ]]' || err_exit  '${ print foo },${ print bar } not working'
$SHELL 2> /dev/null -c '[[ ${ print foo; },${ print bar } == foo,bar ]]' || err_exit  '${ print foo; },${ print bar } not working'

src=$'true 2>&1\n: $(true | true)\n: $(true | true)\n: $(true | true)\n'$(whence -p true)
exp=ok
got=$( $SHELL -c "(eval '$src'); echo $exp" )
[[ $got == "$exp" ]] || err_exit 'subshell eval of pipeline clobbers stdout'

x=$( { time $SHELL -c date >| /dev/null;} 2>&1)
[[ $x == *real*user*sys* ]] || err_exit 'time { ...;} 2>&1 in $(...) fails'

x=$($SHELL -c '( function fx { export X=123;  } ; fx; ); echo $X')
[[ $x == 123 ]] && err_exit 'global variables set within functions inside a subshell can leave side effects in parent shell'

date=$(whence -p date)
err() { return $1; }
( err 12 ) & pid=$!
: $( $date)
wait $pid
exit_status=$?
[[ $exit_status == 12 ]] || err_exit "exit status from subshells not being preserved (expected 12, got $exit_status)"

if	cat /dev/fd/3 3</dev/null >/dev/null 2>&1 || whence mkfifo > /dev/null
then	x="$(sed 's/^/Hello /' <(print "Fred" | sort))"
	[[ $x == 'Hello Fred' ]] || err_exit  "process substitution of pipeline in command substitution not working"
fi

{
$SHELL <<- \EOF
	function foo
	{
		integer i
		print -u2 foobar
		for	((i=0; i < 8000; i++))
		do	print abcdefghijk
		done
		print -u2 done
	}
	out=$(eval "foo | cat" 2>&1)
	print "${#out}" >out
EOF
} & pid=$!
(sleep 4; kill -s KILL "$pid" 2>/dev/null) &	# another bg job to kill frozen test job
{ wait "$pid"; } 2>/dev/null			# get job's exit status, suppressing signal messages
if	((!(e = $?)))
then	[[ $(<out) == '96011' ]] || err_exit "\${#out} is $(printf %q "$(<out)"), should be 96011"
else	err_exit "process has hung (got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"
fi
kill "$!" 2>/dev/null				# kill sleep process

{
x=$( $SHELL  <<- \EOF
	function func1 { typeset IFS; : $(func2); print END ;}
	function func2 { IFS="BAR"; }
	func1
	func1
EOF
)
} 2> /dev/null
[[ $x == $'END\nEND' ]] || err_exit 'bug in save/restore of IFS in subshell'

true=$(whence -p true)
date=$(whence -p date)
tmpf=$tmp/foo
function fun1
{
	$true
	cd - >/dev/null 2>&1
	print -u2 -- "$($date) SUCCESS"
}

print -n $(fun1 2> $tmpf)
[[  $(< $tmpf) == *SUCCESS ]] || err_exit 'standard error output lost with command substitution'


tmpfile=$tmp/foo
cat > $tmpfile <<-\EOF
	$SHELL -c 'function g { IFS= ;};function f { typeset IFS;(g);: $V;};f;f'
	EOF
$SHELL 2> /dev/null "$tmpfile" || err_exit 'IFS in subshell causes core dump'

unset i
# WARNING: do not use 'test -e' to check if /dev/fd is functional (too many shells
# break it by failing to test for the physical existence of /dev/fd/9 in the FS)
if	ls -d /dev/fd/9 9<&0 >/dev/null 2>&1
then	integer i
	for ((i=11; i < 29; i++))
	do	if	! [[ -r /dev/fd/$i || -w /dev/fd/$i ]]
		then	a=$($SHELL -c "[[ -r /dev/fd/$i || -w /dev/fd/$i ]]")
			(( $? )) || err_exit "file descriptor $i not close-on-exec"
		fi
	done
fi

trap USR1 USR1
trap ERR ERR
[[ $(trap -p USR1) == USR1 ]] || err_exit 'trap -p USR1 in subshell not working'
[[ $(trap -p ERR) == ERR ]] || err_exit 'trap -p ERR in subshell not working'
[[ $(trap -p) == *USR* ]] || err_exit 'trap -p in subshell does not contain USR'
[[ $(trap -p) == *ERR* ]] || err_exit 'trap -p in subshell does not contain ERR'
trap - USR1 ERR

( builtin getconf 2> /dev/null && PATH=$(getconf PATH)
dot=$(cat <<-EOF
		$(ls -d .)
	EOF
) ) &
pid=$!
# Poll for completion: a fixed .1s is not enough for several external
# commands under heavy load, but a genuine hang still exceeds 10s.
integer tries=0
while	kill -0 "$pid" 2> /dev/null && ((tries++ < 100))
do	sleep .1
done
if	kill -0 "$pid" 2> /dev/null
then	kill "$pid" 2> /dev/null
	err_exit  'command substitution containing here-doc with command substitution fails'
fi
wait "$pid" 2> /dev/null
unset tries pid

printf=$(whence -p printf)
[[ $( { trap "echo foobar" EXIT; ( $printf ""); } & wait) == foobar ]] || err_exit  'exit trap not being invoked'

$SHELL 2> /dev/null -c '( PATH=/bin; set -o restricted) ; exit 0'  || err_exit 'restoring PATH when a subshell enables restricted exits not working'

$SHELL <<- \EOF
	print > /dev/null  $( ( dd if=/dev/zero bs=1 count=1 2>/dev/null | ( wc -c) 3>&1 ) 3>&1) &
	pid=$!
	sleep .2
	kill -9 $! 2> /dev/null && err_exit '/dev/zero in command substitution hangs'
	wait $!
EOF

for f in /dev/stdout /dev/fd/1
do	if	"${ whence -p test; }" -e "$f"
	then	$SHELL -c "x=\$(command -p tee $f </dev/null 2>/dev/null)" || err_exit "$f in command substitution fails"
	fi
done

# ======
# Unsetting or redefining functions within subshells

# ...function can be unset in subshell

func() { echo mainfunction; }
(unset -f func; typeset -f func >/dev/null 2>&1) && err_exit 'function fails to be unset in subshell'
v=$(unset -f func; typeset -f func >/dev/null 2>&1) && err_exit 'function fails to be unset in comsub'
v=${ unset -f func 2>&1; } && ! typeset -f func >/dev/null 2>&1 || err_exit 'function unset fails to survive ${ ...; }'

# ...function can be redefined in subshell
func() { echo mainfunction; }
(func() { echo sub; }; [[ ${ func; } == sub ]]) || err_exit 'function fails to be redefined in subshell'
v=$(func() { echo sub; }; func) && [[ $v == sub ]] || err_exit 'function fails to be redefined in comsub'
v=${ { func() { echo sub; }; } 2>&1; } && [[ $(PATH=/dev/null func) == sub ]] \
	|| err_exit 'function redefine fails to survive ${ ...; }'

# ...some more fun from Stéphane Chazelas: https://github.com/att/ast/issues/73#issuecomment-384178095
a=$tmp/morefun.sh
cat >| "$a" <<EOF
true() { echo WRONG; }
(true() { echo ok; } && true && unset -f true && true) || false
# the extra '|| false' avoids optimising out the subshell
EOF
v=$("$SHELL" "$a") && [[ $v == ok ]] || err_exit 'fail: more fun 1'
v=$("$SHELL" -c "$(cat "$a")") && [[ $v == ok ]] || err_exit 'fail: more fun 2'
v=$("$SHELL" -c 'eval "$(cat "$1")"' x "$a") && [[ $v == ok ]] || err_exit "fail: more fun 3"
v=$("$SHELL" -c '. "$1"' x "$a") && [[ $v == ok ]] || err_exit "fail: more fun 4"

# ...multiple levels of subshell
func() { echo mainfunction; }
v=$(
	set +x
	(
		func() { echo sub1; }
		(
			func() { echo sub2; }
			(
				func() { echo sub3; }
				func
				PATH=/dev/null
				dummy=${ dummy=${ dummy=${ dummy=${ unset -f func; }; }; }; };  # test subshare within subshell
				func 2>/dev/null
				(($? == 127)) && echo ok_nonexistent || echo fail_zombie
			)
			func
		)
		func
	) 2>&1
	func 2>&1
)
expect=$'sub3\nok_nonexistent\nsub2\nsub1\nmainfunction'
[[ $v == "$expect" ]] \
|| err_exit "multi-level subshell function failure (expected $(printf %q "$expect"), got $(printf %q "$v"))"

# ... https://github.com/ksh93/ksh/issues/228
fail() {
	echo 'Failure'
}
exp=Success
got=$(
	foo() { true; }			# Define function before forking
	ulimit -t unlimited 2>/dev/null	# Fork the subshell
	unset -f fail
	PATH=/dev/null fail 2>/dev/null || echo "$exp"
)
[[ $got == "$exp" ]] || err_exit 'unset -f fails in forked subshells if a function is defined before forking' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# function set in subshell, unset in subshell of that subshell
exp='*: f: not found'
got=$( f() { echo WRONG; }; ( unset -f f; PATH=/dev/null/none f 2>&1 ) )
[[ $got == $exp ]] || err_exit 'unset -f fails in sub-subshell on function set in subshell' \
	"(expected match of $(printf %q "$exp"), got $(printf %q "$got"))"

# Functions unset in a subshell shouldn't be detected by type (whence -v)
# https://github.com/ksh93/ksh/pull/287
notafunc() {
	echo 'Failure'
}
exp=Success
got=$(unset -f notafunc; type notafunc 2>/dev/null || echo Success)
[[ $got == "$exp" ]] || err_exit "type/whence -v finds function in virtual subshell after it's unset with 'unset -f'" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Unsetting or redefining aliases within subshells

# ...alias can be unset in subshell

alias al="echo 'mainalias'"

(unalias al; alias al 2>/dev/null) && err_exit 'alias fails to be unset in subshell'

v=$(unalias al; alias al 2>/dev/null) && err_exit 'alias fails to be unset in comsub'

[[ $(eval 'al') == 'mainalias' ]] || err_exit 'main alias fails to survive unset in subshell(s)'

v=${ eval 'al'; unalias al 2>&1; } && [[ $v == 'mainalias' ]] && ! alias al 2>/dev/null \
|| err_exit 'main shell alias wrongly survives unset within ${ ...; }'

# ...alias can be redefined in subshell

alias al="echo 'mainalias'"

(alias al='echo sub'; [[ $(eval 'al') == sub ]]) || err_exit 'alias fails to be redefined in subshell'

v=$(alias al='echo sub'; eval 'al') && [[ $v == sub ]] || err_exit 'alias fails to be redefined in comsub'

[[ $(eval 'al') == 'mainalias' ]] || err_exit 'main alias fails to survive redefinition in subshell(s)'

v=${ eval 'al'; alias al='echo subshare'; } && [[ $v == 'mainalias' && $(eval 'al') == subshare ]] \
|| err_exit 'alias redefinition fails to survive ${ ...; }'

# Resetting a subshell's hash table should not affect the parent shell
check_hash_table()
{
	[[ -n ${ hash; } ]] || err_\exit $1 "resetting the hash table in a subshell affects the parent shell's hash table"
	# Ensure the hash table isn't empty before the next test is run
	hash -r chmod
}
(hash -r); check_hash_table $LINENO					# err_exit (count me)
(PATH="$PATH"); check_hash_table $LINENO				# err_exit (count me)
(unset PATH); check_hash_table $LINENO					# err_exit (count me)
(nameref PATH_TWO=PATH; unset PATH_TWO); check_hash_table $LINENO	# err_exit (count me)

# Adding a utility to a subshell's hash table should not affect the parent shell
hash -r
(hash ls)
[[ -z ${ hash; } ]] || err_exit "changes to a subshell's hash table affect the parent shell"

# Running a command in a subshell should not affect the parent shell's hash table
hash -r
(ls /dev/null >/dev/null)
[[ -z ${ hash; } ]] || err_exit "command run in subshell added to parent shell's hash table"

# ======
# Variables set in functions inside of a virtual subshell should not affect the
# outside environment. This regression test must be run as a separate script.
got=$("$SHELL" -c '
c=0
function set_ac { a=1; c=1; }
function set_abc { ( set_ac ; b=1 ) }
set_abc
echo "a=$a b=$b c=$c"
')
exp='a= b= c=0'
[[ $got == "$exp" ]] || err_exit 'variables set in subshells are not confined to the subshell' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
got=$("$SHELL" -c '
	PATH=/dev/null/1
	(
		echo "DEBUG ${.sh.pid}"
		PATH=/dev/null/2
		readonly PATH
		echo "DEBUG ${.sh.pid}"
	)
	[[ $PATH == /dev/null/1 ]] && echo "DEBUG ${.sh.pid}" || echo "DEBUG -1 == wrong"
	: extra command to disable "-c" exec optimization
' 2>&1) \
&& awk '/^DEBUG/ { pid[NR] = $2; }  END { exit !(pid[1] == pid[2] && pid[2] == pid[3]); }' <<<"$got" \
|| err_exit "setting PATH to a readonly value in a subshell either fails or forks (got $(printf %q "$got"))"

# ======
# Test command substitution with external command in here-document
# https://github.com/ksh93/ksh/issues/104
expect=$'/dev/null\n/dev/null'
actual=$(
	cat <<-EOF
		$(ls /dev/null)
		`ls /dev/null`
	EOF
)
[[ $actual == "$expect" ]] || err_exit 'Command substitution in here-document fails' \
	"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"

# ...and in pipeline (rhbz#994251)
expect=/dev/null
actual=$(cat /dev/null | "$binecho" `ls /dev/null`)
[[ $actual == "$expect" ]] || err_exit 'Command substitution in pipeline fails (1)' \
	"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"

# ...and in pipeline again (rhbz#1036802: standard error was misdirected)
expect=$'END2\naaa\nEND1\nEND3'
actual=$(export bincat binecho; "$SHELL" 2>&1 -c \
	'function foo
	{
		"$binecho" hello >/dev/null 2>&1
		"$binecho" aaa | "$bincat"
		echo END1
		echo END2 >&2
	}
	echo "$(foo)" >&2
	echo END3 >&2
	exit')
[[ $actual == "$expect" ]] || err_exit 'Command substitution in pipeline fails (2)' \
	"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"

# ======
# Crash in job handling code when running backtick-style command substitutions (rhbz#825520)
# The regression sometimes doesn't just crash, but freezes hard, so requires special handling.
if((!SHOPT_SCRIPTONLY));then
cat >$tmp/backtick_crash.ksh <<'EOF'
binfalse=$(whence -p false) || exit
for ((i=0; i<250; i++))
do	test -z `"$binfalse" | "$binfalse" | /dev/null/nothing`
done
EOF
"$SHELL" -i "$tmp/backtick_crash.ksh" 2>/dev/null &	# run test as bg job
test_pid=$!
(sleep 40; kill -s KILL "$test_pid" 2>/dev/null) &	# another bg job to kill frozen test job
sleep_pid=$!
{ wait "$test_pid"; } 2>/dev/null			# get job's exit status, suppressing signal messages
((!(e = $?))) || err_exit "backtick comsub crash/freeze (got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"
kill "$sleep_pid" 2>/dev/null
fi # !SHOPT_SCRIPTONLY

# ======
# Backtick command substitution hangs when filling out pipe buffer (rhbz#1062296)
"$SHELL" -c 'HANG=`dd if=/dev/zero bs=1k count=117 2>/dev/null`' &
test_pid=$!
(sleep 2; kill -s KILL "$test_pid" 2>/dev/null) &
sleep_pid=$!
{ wait "$test_pid"; } 2>/dev/null
((!(e = $?))) || err_exit "backtick comsub hang (got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"
kill "$sleep_pid" 2>/dev/null

# Backtick command substitution with pipe hangs when filling out pipe buffer (rhbz#1138751)
"$SHELL" -c 'HANG=`dd if=/dev/zero bs=1k count=117 2>/dev/null | cat`' &
test_pid=$!
(sleep 2; kill -s KILL "$test_pid" 2>/dev/null) &
sleep_pid=$!
{ wait "$test_pid"; } 2>/dev/null
((!(e = $?))) || err_exit "backtick comsub with pipe hangs (got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"
kill "$sleep_pid" 2>/dev/null

# ======
# https://bugzilla.redhat.com/1116072

expect='return-value'
function get_value
{
	/dev/null/foo 2>/dev/null	# trigger part 1: external command (even nonexistent)
	exec 3>&-			# trigger part 2: close file descriptor 3
	print return-value		# with the bug, the comsub won't output this
}
actual=$(get_value)
[[ $actual == "$expect" ]] || err_exit "\$(Comsub) failed to return output (expected '$expect', got '$actual')"
actual=${ get_value; }
[[ $actual == "$expect" ]] || err_exit "\${ Comsub; } failed to return output (expected '$expect', got '$actual')"
actual=`get_value`
[[ $actual == "$expect" ]] || err_exit "\`Comsub\` failed to return output (expected '$expect', got '$actual')"

# more tests from https://github.com/att/ast/commit/710342926e6bce2c895833bf2a79a8711fdaa471
tmpfile=$tmp/1116072.dummy
touch "$tmpfile"
exp='return value'
function get_value
{
	case=$1
	(( case >= 1 )) && exec 3< $tmpfile
	(( case >= 2 )) && exec 4< $tmpfile
	(( case >= 3 )) && exec 6< $tmpfile
	# To trigger the bug we have to spawn an external command.
	$(whence -p true)
	(( case >= 1 )) && exec 3<&-
	(( case >= 2 )) && exec 4<&-
	(( case >= 3 )) && exec 6<&-
	print "$exp"
}
got=$(get_value 0)
[[ $got == "$exp" ]] || err_exit "failed to capture subshell output when closing fd: case 0"
got=$(get_value 1)
[[ $got == "$exp" ]] || err_exit "failed to capture subshell output when closing fd: case 1"
got=$(get_value 2)
[[ $got == "$exp" ]] || err_exit "failed to capture subshell output when closing fd: case 2"
got=$(get_value 3)
[[ $got == "$exp" ]] || err_exit "failed to capture subshell output when closing fd: case 3"

# ======
# https://bugzilla.redhat.com/1117404

cat >$tmp/crash_rhbz1117404.ksh <<-'EOF'
	trap "" HUP			# trigger part 1: signal ignored in main shell
	for((i=0; i<2500; i++))
	do	(trap ": foo" HUP)	# trigger part 2: any trap (empty or not) on same signal in subshell
	done
EOF
got=$( { "$SHELL" "$tmp/crash_rhbz1117404.ksh"; } 2>&1)
((!(e = $?))) || err_exit 'crash while handling subshell trap' \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

# ======
# Segmentation fault when using cd in a subshell, when current directory cannot be determined
# https://github.com/ksh93/ksh/issues/153
mkdir "$tmp/deleted"
cd "$tmp/deleted"
tmp=$tmp "$SHELL" -c 'cd /; rmdir "$tmp/deleted"'

exp="subPWD: ${PWD%/deleted}"$'\n'"mainPWD: $PWD"
got=$(set +x; { "$SHELL" -c '(subshfn() { bad; }; cd ..; echo "subPWD: $PWD"); typeset -f subshfn; echo "mainPWD: $PWD"'; } 2>&1)
[[ $got == "$exp" ]] || err_exit "subshell state not restored after 'cd ..' from deleted PWD" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

exp="PWD=$PWD"
got=$(set +x; { "$SHELL" -c '(cd /; (cd /)); print -r -- "PWD=$PWD"'; } 2>&1)
((!(e = $?))) && [[ $got == "$exp" ]] || err_exit 'failed to restore nonexistent PWD on exiting a virtual subshell' \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"
mkdir "$tmp/recreated"
cd "$tmp/recreated"
tmp=$tmp "$SHELL" -c 'cd /; rmdir "$tmp/recreated"; mkdir "$tmp/recreated"'
exp="PWD=$PWD"
got=$(set +x; { "$SHELL" -c '(cd /); print -r -- "PWD=$PWD"'; } 2>&1)
((!(e = $?))) && [[ $got == "$exp" ]] || err_exit 'failed to restore re-created PWD on exiting a virtual subshell' \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"
cd "$tmp"

# ======
# Before 93u+m 2021-02-17, the state of ${ shared-state command substitutions; } leaked out of parent virtual subshells.
# https://github.com/ksh93/ksh/issues/143

v=main
d=${ v=shared; }
[[ $v == shared ]] || err_exit "shared comsub in main shell wrongly scoped"

v=main
(d=${ v=shared; }; [[ $v == shared ]]) || err_exit "shared comsub in subshell wrongly scoped (1)"
[[ $v == main ]] || err_exit "shared comsub leaks out of subshell (1)"

v=main
(v=sub; d=${ v=shared; }; [[ $v == shared ]]) || err_exit "shared comsub in subshell wrongly scoped (2)"
[[ $v == main ]] || err_exit "shared comsub leaks out of subshell (2)"

v=main
(v=sub; (d=${ v=shared; }); [[ $v == sub ]]) || err_exit "shared comsub leaks out of nested subshell"
[[ $v == main ]] || err_exit "shared comsub leaks out of subshell (3)"

v=main
(d=${ d=${ v=shared; }; }; [[ $v == shared ]]) || err_exit "nested shared comsub in subshell wrongly scoped (1)"
[[ $v == main ]] || err_exit "shared comsub leaks out of subshell (4)"

v=main
(v=sub; d=${ d=${ v=shared; }; }; [[ $v == shared ]]) || err_exit "nested shared comsub in subshell wrongly scoped (2)"
[[ $v == main ]] || err_exit "shared comsub leaks out of subshell (5)"

v=main
( (d=${ v=shared; }; [[ $v == shared ]]) ) || err_exit "shared comsub in nested subshell wrongly scoped (1)"
[[ $v == main ]] || err_exit "shared comsub leaks out of subshell (6)"

v=main
(v=sub; (d=${ v=shared; }; [[ $v == shared ]]) ) || err_exit "shared comsub in nested subshell wrongly scoped (2)"
[[ $v == main ]] || err_exit "shared comsub leaks out of subshell (7)"

# ...multiple levels of subshell
v=main
got=$(
	(
		v=sub1
		(
			v=sub2
			(
				v=sub3
				echo $v
				dummy=${ dummy=${ dummy=${ dummy=${ unset v; }; }; }; };  # test subshare within subshell
				[[ -n $v || -v v ]] && echo fail_zombie || echo ok_nonexistent
			)
			echo $v
		)
		echo $v
	)
	echo $v
)
exp=$'sub3\nok_nonexistent\nsub2\nsub1\nmain'
[[ $got == "$exp" ]] || err_exit "multi-level subshell function failure" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# After the memory leak patch for rhbz#982142, this minor regression was introduced:
# if a backtick command substitution expanded an alias, an extra space was inserted.
exp='word'
alias a='print -n wo\'
got=$(eval 'echo "`a`rd"')
unalias a
[[ $got == "$exp" ]] || err_exit 'backtick comsub with alias:' \
	"expected $(printf %q "$exp"), got $(printf %q "$got")"

# ======
# Redirecting standard output for a single command should not cause a subshare to fork
exp='good'
got='bad'
dummy=${ : >&2; got='good'; }
[[ $got == "$exp" ]] || err_exit 'subshare stopped sharing state after command that redirects stdout' \
	"(expected '$exp', got '$got')"

# ======
unset d x
exp='end 1'
got=$(d=${ true & x=1; echo end; }; echo $d $x)
[[ $got == "$exp" ]] || err_exit 'subshare forks when running background job' \
	"(expected '$exp', got '$got')"

# ======
# An EXIT trap set in a virtual subshell nested in a shared-state command
# substitution must still run if the subshell forks.
exp='S'
got=$( { x=${ ( trap 'print S >&2' EXIT; : >&2 ) ; }; } 2>&1 )
[[ $got == "$exp" ]] || err_exit 'EXIT trap not run in forked subshell inside subshare' \
	"(expected '$exp', got '$got')"
unset x

# ======
# https://github.com/ksh93/ksh/issues/289
if	(ulimit -t 1) 2>/dev/null
then	got=$(ulimit -t unlimited 2>/dev/null; (dummy=${ ulimit -t 1; }); ulimit -t)
	[[ $got == 1 ]] && err_exit "'ulimit' command run in subshare leaks out of parent virtual subshell"
	got=$(_AST_FEATURES="TEST_TMP_VAR - $$" "$SHELL" -c '(d=${ builtin getconf;}); getconf TEST_TMP_VAR' 2>&1)
	[[ $got == $$ ]] && err_exit "'builtin' command run in subshare leaks out of parent virtual subshell"
	got=$(ulimit -t unlimited 2>/dev/null; (dummy=${ exec true; }); echo ok)
	[[ $got == ok ]] || err_exit "'exec' command run in subshare disregards parent virtual subshell"
else	warning "can't set ulimit; skipping test for 'exec' command run in subshare disregarding parent virtual subshell"
fi

# ======
# https://github.com/ksh93/ksh/pull/294#discussion_r624627501
exp='this should be run once'
$SHELL -c '( ( : & ) ); echo "this should be run once"' >r624627501.out
sleep .01
got=$(<r624627501.out)
[[ $got == "$exp" ]] || err_exit 'background job optimization within virtual subshell causes program flow corruption' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# https://github.com/ksh93/ksh/issues/305
sleep 2 & spid=$!
for ((i=1; i<2048; i++))
do	print $i
done | (		# trigger 1: read from pipe
	foo=`: &`	# trigger 2: bg job in backtick comsub
	while read -r line
	do	:
	done
	kill $spid
) &
tpid=$!
wait $spid 2>/dev/null
if	((! $?))
then	kill -9 $tpid
	err_exit 'read hangs after background job in backtick command sub'
fi

# https://github.com/ksh93/ksh/issues/316
sleep 2 & spid=$!
(
	for ((i=1; i<=2048; i++))
	do	eval "z$i="
	done
	eval 'v=`set 2>&1`'
	kill $spid
) &
tpid=$!
wait $spid 2>/dev/null
if	((! $?))
then	kill -9 $tpid
	err_exit 'backtick command substitution hangs on reproducer from issue 316'
fi

# ======
# Virtual subshells should clip $? to 8 bits, as real subshells get that enforced by the kernel.
# (Note: 'ulimit' will reliably fork a virtual subshell into a real one.)
e1=$( (f() { return 267; }; f); echo $? )
e2=$( (ulimit -t unlimited 2>/dev/null; f() { return 267; }; f); echo $? )
((e1==11 && e2==11)) || err_exit "exit status of virtual ($e1) and real ($e2) subshell should both be clipped to 8 bits (11)"

# ======
# Regression test backported from ksh93v- 2014-04-15 for
# a nonexistent command at the end of a pipeline in ``
"$SHELL" -c 'while((SECONDS<3)); do test -z `/bin/false | /bin/false | /bin/doesnotexist`; done; :' 2> /dev/null || \
	err_exit 'nonexistent last command in pipeline causes `` command substitution to fail'

# Regression test backported from ksh93v- 2013-07-19 for the
# effects of .sh.value on shared-state command substitutions.
function foo
{
	.sh.value=bam
}
got=${ foo; }
[[ $got ]] && err_exit "setting .sh.value in a function affects shared-state command substitution output when it shouldn't print anything" \
	"(got $(printf %q "$got"))"

# Regression test from ksh93v- 2012-11-21 for testing nested
# command substitutions with a 2>&1 redirection.
fun()
{
	echo=$(whence -p echo)
	foo=` $echo foo`
	print -n stdout=$foo
	print -u2 stderr=$foo
}
[[ `set +x; fun 2>&1` == 'stdout=foostderr=foo' ]] || err_exit 'nested command substitution with 2>&1 not working'

# Various regression tests from ksh93v- 2012-10-04 and 2012-10-24
$SHELL > /dev/null -c 'echo $(for x in whatever; do case y in *) true;; esac; done)' || err_exit 'syntax error with case in command substitution'

print 'print OK' | got=$("$SHELL")
exp=OK
[[ $got == $exp ]] || err_exit '$() command substitution not waiting for process completion' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

print 'print OK' | out=$( "$SHELL" 2>&1 )
got="${out}$?"
exp=OK0
[[ $got == $exp ]] || err_exit "capturing output from ksh when piped doesn't work correctly" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# A virtual subshell should trim its exit status to 8 bits just like a real subshell, but if
# its last command was killed by a signal then that should still be reflected in the 9th bit.
sig=USR1
exp=$((${ kill -l "$sig"; }|0x100))
{ (:; "$SHELL" -c "kill -s $sig \$\$"); } 2>/dev/null
let "(got=$?)==exp" || err_exit "command killed by signal in virtual subshell: expected status $exp, got status $got"
{ (ulimit -t unlimited; "$SHELL" -c "kill -s $sig \$\$"); } 2>/dev/null
let "(got=$?)==exp" || err_exit "command killed by signal in real subshell: expected status $exp, got status $got"
{ (trap : EXIT; "$SHELL" -c "kill -s $sig \$\$"); } 2>/dev/null
let "(got=$?)==exp" || err_exit "command killed by signal in virtual subshell with trap: expected status $exp, got status $got"
{ (ulimit -t unlimited; trap : EXIT; "$SHELL" -c "kill -s $sig \$\$"); } 2>/dev/null
let "(got=$?)==exp" || err_exit "command killed by signal in real subshell with trap: expected status $exp, got status $got"
(:; exit "$exp")
let "(got=$?)==(exp&0xFF)" || err_exit "fake signal exit from virtual subshell: expected status $((exp&0xFF)), got status $got"
(ulimit -t unlimited 2>/dev/null; exit "$exp")
let "(got=$?)==(exp&0xFF)" || err_exit "fake signal exit from real subshell: expected status $((exp&0xFF)), got status $got"

# ======
got=$(set +x; { "$SHELL" -c 'trap "echo OK" TERM; (kill -s TERM $$)'; } 2>&1)
exp=OK
[[ $got == "$exp" ]] || err_exit 'trap ignored when signalled from a subshell that is the last command' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# if this fails with empty output, sh_subtmpfile() is not getting called where it should be
exp='some output'
{ got=$(eval 'print -r -- "$exp" | "$bincat"'); } >/dev/null
[[ $got == "$exp" ]] || err_exit 'command substitution did not catch output' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Command substitution hangs when redirecting standard output in combination with other redirections
# Bug introduced in 93u+m/1.0.0-beta.2
"$SHELL" -c '{ v=$(redirect 2>&1 1>&9); } 9>&1' &
test_pid=$!
(sleep 2; kill -s KILL "$test_pid" 2>/dev/null) &
sleep_pid=$!
{ wait "$test_pid"; } 2>/dev/null
((!(e = $?))) || err_exit "comsub hangs on redirecting stdout & more" \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"
kill "$sleep_pid" 2>/dev/null

# ======
unset x
exp=$'1\nx= 2'
got=$(
	((.sh.version <= 20210430)) && ulimit -c 0  # fork to stop 'exec' from ending whole script (see commit 88a1f3d6)
	echo 1
	( x=${ sh() { echo BADFUN; }; foo=BADOUTPUT exec sh -c 'echo $foo'; echo BADEXEC; } )
	echo x=$x 2
)
[[ $got == "$exp" ]] || err_exit "incorrect result from 'exec' in subshare in subshell" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# return from a function in a pipe within a comsub could incorrectly trigger signal (race condition)
# bug introduced on 2022-07-02
exp='exited 9'
got=$("$SHELL" -c 'x=$(fn(){ return 9; };echo ok|fn); echo exited $?' 2>&1)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit "regression involving SIGPIPE in subshell" \
	"(expected status 0 and $(printf %q "$exp"), got status $e and $(printf %q "$got"))"
# a status > 255 is trimmed to 8 bits when exiting a subshell (comsub included)
got=$("$SHELL" -c 'x=$(fn(){ return 265; };echo ok|fn); echo exited $?' 2>&1)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit "regression involving SIGPIPE in subshell" \
	"(expected status 0 and $(printf %q "$exp"), got status $e and $(printf %q "$got"))"

# ======
# The saved file descriptors for the PWD of virtual subshells is leaked
# when forking the subshell or executing a script. (The regression test
# uses cd in a virtual subshell to trigger the bug in 93u+m and a redirect
# command to expose it in 93u+.)
if	(ulimit -n 14 && ulimit -t unlimited) 2>/dev/null
then	nam1=$tmp/fdleaka.$SRANDOM
	nam2=$tmp/fdleakb.$SRANDOM
	dir1=$tmp/dir1.$SRANDOM
	dir2=$tmp/dir2.$SRANDOM
	dir3=$tmp/dir3.$SRANDOM
	dir4=$tmp/dir4.$SRANDOM
	dir5=$tmp/dir5.$SRANDOM
	dir6=$tmp/dir6.$SRANDOM
	dir7=$tmp/dir7.$SRANDOM
	mkdir "$dir1" "$dir2" "$dir3" "$dir4" "$dir5" "$dir6" "$dir7"
	exp=ok
	got=$(set +x; "$SHELL" -c "
	(cd '$dir1'; (cd '$dir2'; (cd '$dir3'; (cd '$dir4'; (cd '$dir5'; (cd '$dir6'; (cd '$dir7'
		echo 'ulimit -n 14 && (cd /; redirect 2>&1) && true' >'$nam1'
		echo '#/bin/sh' >'$nam2'
		cat '$nam1' >>'$nam2'
		chmod +x '$nam1' '$nam2'
		'$nam1'
		'$nam2'
		(ulimit -t unlimited; . '$nam1')
	)))))))
	echo ok" 2>&1)
	[[ $exp == $got ]] || err_exit "PWD file descriptors made in virtual subshells leak out of subshells" \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
else	warning "can't set ulimit; skipping test for PWD file descriptors leaking out of virtual subshells"
fi

# ======
# Command substitution loses stdout after nested function redirects stdout to /dev/null
# https://github.com/ksh93/ksh/issues/951

got=$(
	function echo_devnull {
		echo "DEVNULL" >/dev/null
	}
	function func {
		echo_devnull >&2
		echo "FUNC"
	}
	OUT=$(func)
	echo "OUT: ${OUT}"
)
exp='OUT: FUNC'
[[ $got == "$exp" ]] || err_exit "bug 951 test 1a (expected $(printf %q "$exp"), got $(printf %q "$got"))"

got=$(
	function echo_devnull {
		echo "DEVNULL" >/dev/null
	}
	function func {
		echo_devnull >&2
		echo "FUNC"
	}
	OUT=${ func; }
	echo "OUT: ${OUT}"
)
exp='OUT: FUNC'
[[ $got == "$exp" ]] || err_exit "bug 951 test 1b (expected $(printf %q "$exp"), got $(printf %q "$got"))"

got=$(
	function echo_devnull {
		ulimit -c 0
	}
	function func {
		echo_devnull >&2
		echo "FUNC"
	}
	OUT=$(func)
	echo "OUT: ${OUT}"
)
exp='OUT: FUNC'
[[ $got == "$exp" ]] || err_exit "bug 951 test 2a (expected $(printf %q "$exp"), got $(printf %q "$got"))"

got=$(
	function echo_devnull {
		ulimit -c 0
	}
	function func {
		echo_devnull >&2
		echo "FUNC"
	}
	OUT=${ func; }
	echo "OUT: ${OUT}"
)
exp='OUT: FUNC'
[[ $got == "$exp" ]] || err_exit "bug 951 test 2b (expected $(printf %q "$exp"), got $(printf %q "$got"))"

got=$(
	OUT=$(ulimit -c 0 >&2; echo OK)
	echo "OUT: ${OUT}"
)
exp='OUT: OK'
[[ $got == "$exp" ]] || err_exit "bug 951 test 3 (expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# A shared-state substitution that reassigns IFS must not leave the enclosing
# macro expansion with a dangling mp->ifsp pointer (ASan use-after-free).
# https://github.com/ksh93/ksh/issues/1024
got=${	IFS=:
	v='a:b:c'
	set -- $v
	print -r -- "$1|$2|$3"
}
exp='a|b|c'
[[ $got == "$exp" ]] || err_exit "subshare reassigning IFS (expected $(printf %q "$exp"), got $(printf %q "$got"))"

# IFS changed by the subshare must persist afterwards (shared state).
unset IFS
v='a:b'
${ IFS=:; }
set -- $v
[[ $1 == a && $2 == b ]] || err_exit "subshare IFS assignment did not persist (1=$(printf %q "$1") 2=$(printf %q "$2"))"

# A regular command substitution still runs in a subshell: IFS must be restored.
unset IFS
v='a:b'
x=$(IFS=:; :)
set -- $v
[[ $1 == 'a:b' && $# == 1 ]] || err_exit "command substitution failed to restore IFS (1=$(printf %q "$1") \$#=$#)"

# ======
# A compound assignment to a type instance, or to an element of a type array,
# must not survive a virtual subshell.
exp=$'scalar: 2 3\nelem1: 4 5\nelem2: 6 7'
got=$(set +x; { "$SHELL" -c '
	typeset -T T=(integer x=1; integer y=2)
	T scalar
	scalar=(x=2; y=3)
	T arr[3]
	arr[1]=(x=4; y=5)
	arr[2]=(x=6; y=7)
	( scalar=(x=7; y=8); arr[1]=(x=8; y=9); arr[2].x=9 )
	print "scalar: ${scalar.x} ${scalar.y}"
	print "elem1: ${arr[1].x} ${arr[1].y}"
	print "elem2: ${arr[2].x} ${arr[2].y}"
'; } 2>&1)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit "type instance assignment in a virtual subshell" \
	"(expected status 0 and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e" ) and $(printf %q "$got"))"


# ======
# Unsetting a local associative array whose element is an indexed array of
# compound values must not leave a dangling element pointer (ASan UAF).
# https://github.com/ksh93/ksh/issues/518
got=$(
	function f
	{
		typeset -A a
		a[x]=((n=1) (n=2))
		print -r -- "${a[x][0].n}|${a[x][1].n}"
	}
	f
)
exp='1|2'
[[ $got == "$exp" ]] || err_exit "unsetting nested array in virtual subshell (expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# $(</dev/null) contained within a parent virtual subshell
# shouldn't cause the subshell to cease printing output.
unset i
exp=yyy
got=$(
	for i in a b c
	do	read A
		print -n "$A"
		STDERR=$(</dev/null)
	done <<< $'y\ny\ny\n'
)
[[ $got == $exp ]] || err_exit '$(</dev/null) in a subshell causes failure' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# $(<&-) is not a real redirection and must not close stdin in a subshell.
got=$(
	for i in a b c
	do	read A
		print -n "$A"
		X=$(<&-)
	done <<< $'y\ny\ny\n'
)
[[ $got == $exp ]] || err_exit '$(<&-) in a subshell closes standard input' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# A command substitution with an I/O redirection must not mark a file
# descriptor as saved in a virtual subshell, or persistent redirections
# in that subshell will no longer be restored when it exits.
got=$(
	printf 'one\ntwo\n' > "$tmp/in"
	exec 0<<< $'one\ntwo\n'
	(
		X=$(0>;"$tmp/out")
		exec < "$tmp/in"
		read B
	)
	read A
	print -r -- "$A"
)
exp=one
[[ $got == $exp ]] || err_exit '$(0>;file) prevents restoration of subshell stdin' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset i A B X

# ======
# Permanent standard output redirections in command substitutions must
# preserve output captured before the redirection and must not hang.
exp=before
got=$(print before; exec >"$tmp/comsub-exec.out"; print after)
[[ $got == "$exp" && $(<"$tmp/comsub-exec.out") == after ]] \
	|| err_exit "'exec >file' in command substitution loses output" \
	"(expected '$exp' and 'after', got $(printf %q "$got") and $(printf %q "$(<"$tmp/comsub-exec.out")"))"
got=$(print before; redirect >"$tmp/comsub-redirect.out"; print after)
[[ $got == "$exp" && $(<"$tmp/comsub-redirect.out") == after ]] \
	|| err_exit "'redirect >file' in command substitution loses output" \
	"(expected '$exp' and 'after', got $(printf %q "$got") and $(printf %q "$(<"$tmp/comsub-redirect.out")"))"
got=$(
	v=${ print before; exec >"$tmp/comsub-shared-exec.out"; print after; }
	print -r -- "$v"
)
[[ $got == "$exp" && $(<"$tmp/comsub-shared-exec.out") == after ]] \
	|| err_exit "'exec >file' in shared-state command substitution loses output or redirects parent stdout" \
	"(expected '$exp' and 'after', got $(printf %q "$got") and $(printf %q "$(<"$tmp/comsub-shared-exec.out")"))"
got=$(
	v=${ print before; redirect >"$tmp/comsub-shared-redirect.out"; print after; }
	print -r -- "$v"
)
[[ $got == "$exp" && $(<"$tmp/comsub-shared-redirect.out") == after ]] \
	|| err_exit "'redirect >file' in shared-state command substitution loses output or redirects parent stdout" \
	"(expected '$exp' and 'after', got $(printf %q "$got") and $(printf %q "$(<"$tmp/comsub-shared-redirect.out")"))"

# As of 2026-12-24, redirecting stdout inside a command substitution should work without forking the subshell.
got=$(
	before=${.sh.pid}
	print x >/dev/null
	{ print y; } >/dev/null
	print -r -- "$before ${.sh.pid}"
)
pid1=${got% *}
pid2=${got#* }
[[ $pid1 == "$pid2" ]] || err_exit "stdout redirection in command substitution causes a fork" \
	"(expected same .sh.pid, got '$pid1' and '$pid2')"
unset pid1 pid2

# ====== ADD NEW TESTS ABOVE THIS LINE ======
# checks tests run in parallel (see top)
for pid in "${parallel[@]}"
do	wait "$pid" || ((Errors += $?))
done

# ======
END_TESTS
