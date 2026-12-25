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
#         hyenias <58673227+hyenias@users.noreply.github.com>          #
#                  Lev Kujawski <int21h@mailbox.org>                   #
#                      Phi <phi.debian@gmail.com>                      #
#                  Alexander Moch <mail@alexmoch.com>                  #
#                                                                      #
########################################################################

. "${SHTESTS_COMMON:-${0%/*}/_common}"
SETUP_TESTS
((!.sh.level))||err_exit ".sh.level should be 0 after dot script, is ${.sh.level}"

# ======
# The following tests are run in parallel because they are slow; they are checked at the end

# setting TMOUT in a virtual subshell removes its special meaning
# https://github.com/ksh93/ksh/issues/782
# Use our own pty(1) to get a pseudo-tty in case the system doesn't have a tty configured
pty "$SHELL" -c '
	typeset -F s=SECONDS
	"$SHELL" -c "TMOUT=2; (TMOUT=3); TMOUT=1; read v" </dev/tty
	((SECONDS < s + 2))
' &
parallel_1=$!

# TMOUT applies to 'read' from a non-terminal
# https://github.com/ksh93/ksh/issues/783
(
	typeset -F s=SECONDS
	"$SHELL" -c 'TMOUT=1; { sleep 1.1; print; } | read a'
	(($? == 0 || SECONDS > s + 1.05))
) &
parallel_2=$!

# ======
[[ ${.sh.version} == "$KSH_VERSION" ]] || err_exit '.sh.version != KSH_VERSION'
unset ss
[[ ${@ss} ]] && err_exit '${@ss} should be empty string when ss is unset'
[[ ${!ss} == ss ]] ||  err_exit '${!ss} should be ss when ss is unset'
[[ ${#ss} == 0 ]] ||  err_exit '${#ss} should be 0 when ss is unset'

# RANDOM
if	(( RANDOM==RANDOM || $RANDOM==$RANDOM ))
then	err_exit RANDOM variable not working
fi
# When the $RANDOM variable is used in a forked subshell, it shouldn't
# use the same pseudorandom seed as the main shell.
# https://github.com/ksh93/ksh/issues/285
# These tests sometimes fail as duplicate numbers can occur randomly, so try up to $N times.
integer N=5 i rand1 rand2
RANDOM=123
function rand_print {
	ulimit -t unlimited 2> /dev/null
	print $RANDOM
}
for((i=0; i<N; i++))
do	rand1=$(rand_print)
	rand2=$(rand_print)
	((rand1 != rand2)) && break
done
(( rand1 == rand2 )) && err_exit "Test 1: \$RANDOM seed in subshell doesn't change" \
	"(both results are $rand1)"
# Make sure we're actually using a different pseudorandom seed
for((i=0; i<N; i++))
do	rand1=$(
		ulimit -t unlimited 2> /dev/null
		test $RANDOM
		print $RANDOM
	)
	rand2=${ print $RANDOM ;}
	((rand1 != rand2)) && break
done
(( rand1 == rand2 )) && err_exit "Test 2: \$RANDOM seed in subshell doesn't change" \
	"(both results are $rand1)"
# $RANDOM should be reseeded when the final command is inside of a subshell
for((i=0; i<N; i++))
do	rand1=$("$SHELL" -c 'RANDOM=1; (echo $RANDOM)')
	rand2=$("$SHELL" -c 'RANDOM=1; (echo $RANDOM)')
	((rand1 != rand2)) && break
done
(( rand1 == rand2 )) && err_exit "Test 3: \$RANDOM seed in subshell doesn't change" \
	"(both results are $rand1)"
# $RANDOM should be reseeded for the ( simple_command & ) optimization
# (which was removed on 2022-06-13, but let's keep the test)
for((i=0; i<N; i++))
do	( echo $RANDOM & ) >|r1
	( echo $RANDOM & ) >|r2
	integer giveup=0
	trap '((giveup++))' USR1
	(sleep 2; kill -s USR1 $$) &
	while	[[ ! -s r1 || ! -s r2 ]]
	do	((giveup)) && break
	done
	if	((giveup))
	then	err_exit 'Test 4: ( echo $RANDOM & ) does not write output'
	fi
	kill $! 2>/dev/null
	trap - USR1
	unset giveup
	[[ $(<r1) != "$(<r2)" ]] && break
done
[[ $(<r1) == "$(<r2)" ]] && err_exit "Test 4: \$RANDOM seed in ( simple_command & ) doesn't change" \
	"(both results are $(printf %q "$(<r1)"))"
# Virtual subshells should not influence the parent shell's RANDOM sequence
RANDOM=456
exp="$RANDOM $RANDOM $RANDOM $RANDOM $RANDOM"
RANDOM=456
got=
for((i=0; i<5; i++))
do	: $( : $RANDOM $RANDOM $RANDOM )
	got+=${got:+ }$RANDOM
done
[[ $got == "$exp" ]] || err_exit 'Using $RANDOM in subshell influences reproducible sequence in parent environment' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
# Forking a subshell shouldn't throw away the $RANDOM seed in the main shell
exp=$(ulimit -t unlimited 2> /dev/null; RANDOM=123; echo $RANDOM)
RANDOM=123
(ulimit -t unlimited 2> /dev/null; true)
got=${ echo $RANDOM ;}
[[ $got == "$exp" ]] || err_exit "Forking a subshell resets the parent shell's \$RANDOM seed" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
# Similarly, forking a subshell shouldn't throw away a seed
# previously set inside of the subshell
exp=$(ulimit -t unlimited 2> /dev/null; RANDOM=789; echo $RANDOM)
got=$(RANDOM=789; ulimit -t unlimited 2> /dev/null; echo $RANDOM)
[[ $got == "$exp" ]] || err_exit "Forking a subshell resets the subshell's \$RANDOM seed" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset N i rand1 rand2

# Running an external command or background job should not influence the sequence
exp=$(RANDOM=1; print $RANDOM; print $RANDOM)
got=$(RANDOM=1; print $RANDOM; /dev/null/x 2>/dev/null; print $RANDOM)
[[ $got == "$exp" ]] || err_exit "External command influences reproducible $RANDOM sequence" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
got=$(RANDOM=1; print $RANDOM; :& print $RANDOM)
[[ $got == "$exp" ]] || err_exit "Background job influences reproducible $RANDOM sequence" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# Seeding with an arithmetic expression should be identical to seeding using a shell assignment
RANDOM=12345; exp="$RANDOM $RANDOM $RANDOM $RANDOM"
let "RANDOM = 12345"; got="$RANDOM $RANDOM $RANDOM $RANDOM"
[[ $got == "$exp" ]] || err_exit "Seeding RANDOM using arithmetic expression fails" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# SECONDS
float secElapsed=0.0 secSleep=0.001
let SECONDS=$secElapsed
sleep $secSleep
secElapsed=SECONDS
if	(( secElapsed < secSleep ))
then	err_exit "slept ${secElapsed} seconds instead of ${secSleep}: " \
		 "either 'sleep' or \$SECONDS not working"
fi
unset -v secElapsed secSleep
# _
set abc def
if	[[ $_ != def ]]
then	err_exit _ variable not working
fi
# PWD
if	[[ !  $PWD -ef . ]]
then	err_exit PWD variable failed, not equivalent to .
fi
# PPID
exp=$$
got=${ $SHELL -c 'print $PPID'; }
[[ $got == $$ ]] || err_exit "PPID variable failed in -c script -- expected '$exp', got '$got'"
print 'print $PPID' >ppid.sh
chmod +x ppid.sh
./ppid.sh >|out
got=$(<out)
[[ $got == $$ ]] || err_exit "PPID variable failed in script without #! -- expected '$exp', got '$got'"
print -r "#!$SHELL"$'\nprint $PPID' >|ppid.sh
./ppid.sh >|out
got=$(<out)
[[ $got == $$ ]] || err_exit "PPID variable failed in script with #! -- expected '$exp', got '$got'"
# OLDPWD
old=$PWD
cd /
if	[[ $OLDPWD != $old ]]
then	err_exit "OLDPWD variable failed -- expected '$old', got '$OLDPWD'"
fi
cd "$old" || err_exit cd failed
# REPLY
read <<-!
	foobar
	!
if	[[ $REPLY != foobar ]]
then	err_exit REPLY variable not working
fi
integer save=$LINENO
# LINENO
LINENO=10
#
#  These lines intentionally left blank
#
if	(( LINENO != 13))
then	err_exit LINENO variable not working
fi
LINENO=save+10
IFS=:
x=a::b::c
if	[[ $x != a::b::c ]]
then	err_exit "word splitting on constants"
fi
set -- $x
if	[[ $# != 5 ]]
then	err_exit ":: doesn't separate null arguments "
fi
set x
if	x$1=0 2> /dev/null
then	err_exit "x\$1=value treated as an assignment"
fi
# check for attributes across subshells
typeset -i x=3
y=1/0
if	( x=y ) 2> /dev/null
then	err_exit "attributes not passed to subshells"
fi
unset x
function x.set
{
	nameref foo=${.sh.name}.save
	foo=${.sh.value}
	.sh.value=$0
}
x=bar
if	[[ $x != x.set ]]
then	err_exit 'x.set does not override assignment'
fi
x.get()
{
	nameref foo=${.sh.name}.save
	.sh.value=$foo
}

if	[[ $x != bar ]]
then	err_exit 'x.get does not work correctly'
fi
typeset +n foo
unset foo
foo=bar
(
	unset foo
	set +u
	if	[[ $foo != '' ]]
	then	err_exit '$foo not null after unset in subsehll'
	fi
)
if	[[ $foo != bar ]]
then	err_exit 'unset foo in subshell produces side effect '
fi
unset foo
if	[[ $( { : ${foo?hi there} ; } 2>&1) != *'hi there' ]]
then	err_exit '${foo?hi there} with foo unset does not print hi there on 2'
fi
x=$0
set foobar
if	[[ ${@:0} != "$x foobar" ]]
then	err_exit '${@:0} not expanding correctly'
fi
set --
if	[[ ${*:0:1} != "$0" ]]
then	err_exit '${@:0} not expanding correctly'
fi
ACCESS=0
function COUNT.set
{
	(( ACCESS++ ))
}
COUNT=0
(( COUNT++ ))
if	(( COUNT != 1 || ACCESS!=2 ))
then	err_exit " set discipline failure COUNT=$COUNT ACCESS=$ACCESS"
fi

save_LANG=$LANG
LANG=C > /dev/null 2>&1
if	[[ $LANG != C ]]
then	err_exit "C locale not working"
fi
LANG=$save_LANG
if	[[ $LANG != "$save_LANG" ]]
then	err_exit "$save_LANG locale not working"
fi

unset -n foo
foo=junk
function foo.get
{
	.sh.value=stuff
	unset -f foo.get
}
if	[[ $foo != stuff ]]
then	err_exit "foo.get discipline not working"
fi
if	[[ $foo != junk ]]
then	err_exit "foo.get discipline not working after unset"
fi
# special variables
set -- 1 2 3 4 5 6 7 8 9 10
sleep 1000 &
if	[[ $(print -r -- ${#10}) != 2 ]]
then	err_exit '${#10}, where ${10}=10 not working'
fi
for i in @ '*' ! '#' - '?' '$'
do	false
	eval foo='$'$i bar='$'{$i}
	if	[[ ${foo} != "${bar}" ]]
	then	err_exit "\$$i not equal to \${$i}"
	fi
	command eval bar='$'{$i%?} 2> /dev/null || err_exit "\${$i%?} gives syntax error"
	if	[[ $i != [@*] && ${foo%?} != "$bar"  ]]
	then	err_exit "\${$i%?} not correct"
	fi
	command eval bar='$'{$i#?} 2> /dev/null || err_exit "\${$i#?} gives syntax error"
	if	[[ $i != [@*] && ${foo#?} != "$bar"  ]]
	then	err_exit "\${$i#?} not correct"
	fi
	command eval foo='$'{$i} bar='$'{#$i} || err_exit "\${#$i} gives syntax error"
	if	[[ $i != @([@*]) && ${#foo} != "$bar" ]]
	then	err_exit "\${#$i} not correct"
	fi
done
kill -s 0 $! || err_exit '$! does not point to latest asynchronous process'
kill $!
unset x
cd /dev || exit
CDPATH=/
x=$(cd ${tmp#/})
if	[[ $x != $tmp ]]
then	err_exit 'CDPATH does not display new directory'
fi
CDPATH=/:
x=$(cd ${tmp%/*}; cd ${tmp##*/})
if	[[ $x ]]
then	err_exit 'CDPATH displays new directory when not used'
fi
x=$(cd ${tmp#/})
if	[[ $x != $tmp ]]
then	err_exit "CDPATH ${tmp#/} does not display new directory"
fi
unset CDPATH
cd "${tmp#/}" >/dev/null 2>&1 && err_exit "CDPATH not deactivated after unset"
cd "$tmp" || exit

if	"$SHELL" -c 'TMOUT=100; (TMOUT=20); (( TMOUT != 100 ))'
then	err_exit 'setting TMOUT in subshell affects parent'
fi

unset y
function setdisc # var
{
	eval function $1.get'
	{
		.sh.value=good
	}
	'
}
y=bad
setdisc y
if	[[ $y != good ]]
then	err_exit 'setdisc function not working'
fi
integer x=$LINENO
: $'\
'
if	(( LINENO != x+3  ))
then	err_exit '\<newline> gets linenumber count wrong'
fi
set --
set -- "${@-}"
if	(( $# !=1 ))
then	err_exit	'"${@-}" not expanding to null string'
fi
for i in : % + / 3b '**' '***' '@@' '{' '[' '}' !!  '*a' '$foo'
do	(eval : \${"$i"} 2> /dev/null) && err_exit "\${$i} not a syntax error"
done

# ___ begin: IFS tests ___

unset IFS
( IFS='  ' ; read -r a b c <<-!
	x  y z
	!
	if	[[ $b ]]
	then	err_exit 'IFS="  " not causing adjacent space to be null string'
	fi
)
read -r a b c <<-!
x  y z
!
if	[[ $b != y ]]
then	err_exit 'IFS not restored after subshell'
fi

# The next part generates 3428 IFS set/read tests.

unset IFS x
function split
{
	i=$1 s=$2 r=$3
	IFS=': '
	set -- $i
	IFS=' '
	g="[$#]"
	while	:
	do	case $# in
		0)	break ;;
		esac
		g="$g($1)"
		shift
	done
	case "$g" in
	"$s")	;;
	*)	err_exit "IFS=': '; set -- '$i'; expected '$s' got '$g'" ;;
	esac
	print "$i" | IFS=": " read arg rem; g="($arg)($rem)"
	case "$g" in
	"$r")	;;
	*)	err_exit "IFS=': '; read '$i'; expected '$r' got '$g'" ;;
	esac
}
for str in 	\
	'-'	\
	'a'	\
	'- -'	\
	'- a'	\
	'a -'	\
	'a b'	\
	'- - -'	\
	'- - a'	\
	'- a -'	\
	'- a b'	\
	'a - -'	\
	'a - b'	\
	'a b -'	\
	'a b c'
do
	IFS=' '
	set x $str
	shift
	case $# in
	0)	continue ;;
	esac
	f1=$1
	case $f1 in
	'-')	f1='' ;;
	esac
	shift
	case $# in
	0)	for d0 in '' ' '
		do
			for d1 in '' ' ' ':' ' :' ': ' ' : '
			do
				case $f1$d1 in
				'')	split "$d0$f1$d1" "[0]" "()()" ;;
				' ')	;;
				*)	split "$d0$f1$d1" "[1]($f1)" "($f1)()" ;;
				esac
			done
		done
		continue
		;;
	esac
	f2=$1
	case $f2 in
	'-')	f2='' ;;
	esac
	shift
	case $# in
	0)	for d0 in '' ' '
		do
			for d1 in ' ' ':' ' :' ': ' ' : '
			do
				case ' ' in
				$f1$d1|$d1$f2)	continue ;;
				esac
				for d2 in '' ' ' ':' ' :' ': ' ' : '
				do
					case $f2$d2 in
					'')	split "$d0$f1$d1$f2$d2" "[1]($f1)" "($f1)()" ;;
					' ')	;;
					*)	split "$d0$f1$d1$f2$d2" "[2]($f1)($f2)" "($f1)($f2)" ;;
					esac
				done
			done
		done
		continue
		;;
	esac
	f3=$1
	case $f3 in
	'-')	f3='' ;;
	esac
	shift
	case $# in
	0)	for d0 in '' ' '
		do
			for d1 in ':' ' :' ': ' ' : '
			do
				case ' ' in
				$f1$d1|$d1$f2)	continue ;;
				esac
				for d2 in ' ' ':' ' :' ': ' ' : '
				do
					case $f2$d2 in
					' ')	continue ;;
					esac
					case ' ' in
					$f2$d2|$d2$f3)	continue ;;
					esac
					for d3 in '' ' ' ':' ' :' ': ' ' : '
					do
						case $f3$d3 in
						'')	split "$d0$f1$d1$f2$d2$f3$d3" "[2]($f1)($f2)" "($f1)($f2)" ;;
						' ')	;;
						*)	x=$f2$d2$f3$d3
							x=${x#' '}
							x=${x%' '}
							split "$d0$f1$d1$f2$d2$f3$d3" "[3]($f1)($f2)($f3)" "($f1)($x)"
							;;
						esac
					done
				done
			done
		done
		continue
		;;
	esac
done

# BUG_KUNSETIFS: Unsetting IFS fails to activate default default field splitting if two conditions are met:
IFS=''		# condition 1: no split in main shell
: ${foo-}	# at least one expansion is also needed to trigger this
(		# condition 2: subshell (non-forked)
	unset IFS
	v="one two three"
	set -- $v
	let "$# == 3"	# without bug, should be 3
) || err_exit 'IFS fails to be unset in subshell (BUG_KUNSETIFS)'

# Test known BUG_KUNSETIFS workaround (assign to IFS before unset)
IFS= v=
: ${v:=a$'\n'bc$'\t'def\ gh}
case $(unset IFS; set -- $v; print $#) in
4 | 1)	# test if the workaround works whether we've got the bug or not
	v=$(IFS=foobar; unset IFS; set -- $v; print $#)
	[[ $v == 4 ]] || err_exit "BUG_KUNSETIFS workaround fails (expected 4, got $v)" ;;
*)	err_exit 'BUG_KUNSETIFS detection failed'
esac

# Multi-byte characters should work with $IFS
if [[ ${LC_ALL:-${LC_CTYPE:-${LANG:-}}} =~ [Uu][Tt][Ff]-?8 ]]	# The multi-byte tests are pointless without UTF-8
then
	# Test the following characters:
	# Lowercase accented e  (two bytes)
	# Roman sestertius sign (four bytes)
	for delim in é 𐆘; do
		IFS=$delim
		set : :
		expect=:$delim:
		actual=$*
		[[ $actual == "$expect" ]] || err_exit "IFS failed with multi-byte character $delim" \
			"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"

		read -r first second third <<< "one${delim}two${delim}three"
		[[ $first == one ]] || err_exit "IFS failed with multi-byte character $delim (expected one, got $first)"
		[[ $second == two ]] || err_exit "IFS failed with multi-byte character $delim (expected two, got $second)"
		[[ $third == three ]] || err_exit "IFS failed with multi-byte character $delim (expected three, got $three)"

		# Ensure subshells don't get corrupted when IFS becomes a multi-byte character
		IFS=$' \t\n'
		expect=$(printf ":$delim:\\ntrap -- 'echo end' EXIT\\nend")
		actual=$(set : :; IFS=$delim; echo "$*"; trap "echo end" EXIT; trap)
		[[ $actual == "$expect" ]] || err_exit "IFS in subshell failed with multi-byte character $delim" \
			"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"
	done

	# Multibyte characters with the same initial byte shouldn't be parsed as the same
	# character if they are different. The regression test below tests two characters
	# with the same initial byte (0xC2).
	IFS='£'  # £ = C2 A3
	v='abc§def ghi§jkl'  # § = C2 A7 (same initial byte)
	set -- $v
	v="${#},${1-},${2-},${3-}"
	[[ $v == '1,abc§def ghi§jkl,,' ]] || err_exit "IFS treats £ (C2 A3) and § (C2 A7) as the same character"
fi

# Ensure fallback to first byte if IFS doesn't start with a valid multibyte character
# (however, this test should pass regardless of the locale)
IFS=$'\x[A0]a'
set : :
expect=$':\x[A0]:'
actual=$*
[[ $actual == "$expect" ]] || err_exit "IFS failed with invalid multi-byte character" \
	"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"

# Backported test from ksh93v- 2013-06-28 for 'unset IFS'
unset IFS
[[ ${IFS+abc} ]] && err_exit "testing for unset IFS not working"

# ^^^ end: IFS tests ^^^
# restore default split:
unset IFS

if	[[ $( (print ${12345:?}) 2>&1) != *12345* ]]
then	err_exit 'incorrect error message with ${12345?}'
fi
unset foobar
if	[[ $( (print ${foobar:?}) 2>&1) != *foobar* ]]
then	err_exit 'incorrect error message with ${foobar?}'
fi
unset bar
if	[[ $( (print ${bar:?bam}) 2>&1) != *bar*bam* ]]
then	err_exit 'incorrect error message with ${foobar?}'
fi
{ $SHELL -c '
function foo
{
	typeset SECONDS=0
	sleep 0.002
	print $SECONDS
}
x=$(foo)
(( x >= 0.002 && x < 1 ))
'
} 2> /dev/null   || err_exit 'SECONDS not working in function'
cat > $tmp/script <<-\!
	posixfun()
	{
	 	unset x
	 	nameref x=$1
	 	print  -r -- "$x"
	}
	function fun
	{
	 	nameref x=$1
	 	print  -r -- "$x"
	}
	if	[[ $1 ]]
	then	file=${.sh.file}
	else	print -r -- "${.sh.file}"
	fi
!
chmod +x $tmp/script
. $tmp/script  1
[[ $file == $tmp/script ]] || err_exit ".sh.file not working for dot scripts"
[[ $($SHELL $tmp/script) == $tmp/script ]] || err_exit ".sh.file not working for scripts"
[[ $(posixfun .sh.file) == $tmp/script ]] || err_exit ".sh.file not working for POSIX functions"
[[ $(fun .sh.file) == $tmp/script ]] || err_exit ".sh.file not working for functions"
[[ $(posixfun .sh.fun) == posixfun ]] || err_exit ".sh.fun not working for POSIX functions"
[[ $(fun .sh.fun) == fun ]] || err_exit ".sh.fun not working for functions"
[[ $(posixfun .sh.subshell) == 1 ]] || err_exit ".sh.subshell not working for POSIX functions"
[[ $(fun .sh.subshell) == 1 ]] || err_exit ".sh.subshell not working for functions"
(
    [[ $(posixfun .sh.subshell) == 2 ]]  || err_exit ".sh.subshell not working for POSIX functions in subshells"
    [[ $(fun .sh.subshell) == 2 ]]  || err_exit ".sh.subshell not working for functions in subshells"
    (( .sh.subshell == 1 )) || err_exit ".sh.subshell not working in a subshell"
)
(
	TIMEFORMAT='this is a test'
	[[ $(set +x; { { time :;} 2>&1;}) == "$TIMEFORMAT" ]]
) || err_exit 'TIMEFORMAT not working'
alias _test_alias=true
: ${.sh.version}
[[ $(alias _test_alias) == *.sh.* ]] && err_exit '.sh. prefixed to alias name'
: ${.sh.version}
[[ $(whence rm) == *.sh.* ]] && err_exit '.sh. prefixed to tracked alias name'
: ${.sh.version}
[[ $(cd /bin;env | grep PWD=) == *.sh.* ]] && err_exit '.sh. prefixed to PWD'
# unset discipline bug fix
dave=dave
function dave.unset
{
    unset dave
}
unset dave
[[ $(typeset +f) == *dave.* ]] && err_exit 'unset discipline not removed'

# ======

x=$(
	dave=dave
	function dave.unset
	{
		print dave.unset
	}
)
[[ -n $x ]] && err_exit "unset discipline wrongly called upon subshell completion (got '$x')"

x=$(
	v="still set"
	v.unset()
	{
		print UNSET
	}
	ulimit -c 0
	print "$v"
)
[[ $x == 'still set' ]] || err_exit "incorrect behaviour of unset discipline in forked subshell (got $(printf %q "$x"))"

echo 'echo ok' >script
v.unset() { echo UNSET; }
v=1
./script >out
{ unset v; } >/dev/null
got=$(<out)
[[ $got = ok ]]  || err_exit "incorrect behaviour of unset discipline when running #!-less script (got $(printf %q "$got"))"

# ======

print 'print ${VAR}' > $tmp/script
unset VAR
VAR=new $tmp/script > $tmp/out
got=$(<$tmp/out)
[[ $got == new ]] || err_exit "previously unset environment variable not passed to script, expected 'new', got '$got'"
[[ ! $VAR ]] || err_exit "previously unset environment variable set after script, expected '', got '$VAR'"
unset VAR
VAR=old
VAR=new $tmp/script > $tmp/out
got=$(<$tmp/out)
[[ $got == new ]] || err_exit "environment variable covering local variable not passed to script, expected 'new', got '$got'"
[[ $VAR == old ]] || err_exit "previously set local variable changed after script, expected 'old', got '$VAR'"
unset VAR
export VAR=old
VAR=new $tmp/script > $tmp/out
got=$(<$tmp/out)
[[ $got == new ]] || err_exit "environment variable covering environment variable not passed to script, expected 'new', got '$got'"
[[ $VAR == old ]] || err_exit "previously set environment variable changed after script, expected 'old', got '$VAR'"

(
	unset dave
	function  dave.append
	{
		.sh.value+=$dave
		dave=
	}
	dave=foo; dave+=bar
	[[ $dave == barfoo ]] || exit 2
) 2> /dev/null
case $? in
0)	 ;;
1)	 err_exit 'append discipline not implemented';;
*)	 err_exit 'append discipline not working';;
esac
.sh.foobar=hello
{
	function .sh.foobar.get
	{
		.sh.value=world
	}
} 2> /dev/null || err_exit "cannot add get discipline to .sh.foobar"
[[ ${.sh.foobar} == world ]]  || err_exit 'get discipline for .sh.foobar not working'

[[ -o xtrace ]] && opt_x=-x || opt_x=+x
x='a|b'
IFS='|'
set -- $x
[[ $2 == b ]] || err_exit '$2 should be b after set'
exec 3>&2 2> /dev/null
set -x
( IFS= ) 2> /dev/null
set "$opt_x"
exec 2>&3-
set -- $x
[[ $2 == b ]] || err_exit '$2 should be b after subshell'

: & pid=$!
( : & )
[[ $pid == $! ]] || err_exit '$! value not preserved across subshells'

# ======
# BUG_KBGPID: $! was not updated under certain conditions
pid=$!
{ : & } >&2
[[ $pid == $! ]] && err_exit '$! value not updated after bg job in braces+redir'

pid=$!
{ : |& } >&2
[[ $pid == $! ]] && err_exit '$! value not updated after co-process in braces+redir'

# ======
unset foo
typeset -A foo
function foo.set
{
	case ${.sh.subscript} in
	bar)	if	((.sh.value > 1 ))
		then	.sh.value=5
			foo[barrier_hit]=yes
		fi
		;;
	barrier_hit)
		if	[[ ${.sh.value} == yes ]]
		then	foo[barrier_not_hit]=no
		else	foo[barrier_not_hit]=yes
		fi
		;;
	esac
}
foo[barrier_hit]=no
foo[bar]=1
(( foo[bar] == 1 )) || err_exit 'foo[bar] should be 1'
[[ ${foo[barrier_hit]} == no ]] || err_exit 'foo[barrier_hit] should be no'
[[ ${foo[barrier_not_hit]} == yes ]] || err_exit 'foo[barrier_not_hit] should be yes'
foo[barrier_hit]=no
foo[bar]=2
(( foo[bar] == 5 )) || err_exit 'foo[bar] should be 5'
[[ ${foo[barrier_hit]} == yes ]] || err_exit 'foo[barrier_hit] should be yes'
[[ ${foo[barrier_not_hit]} == no ]] || err_exit 'foo[barrier_not_hit] should be no'
unset x
typeset -i x
function x.set
{
	typeset sub=${.sh.subscript}
	(( sub > 0 )) && (( x[sub-1]= x[sub-1] + .sh.value ))
}
x[0]=0 x[1]=1 x[2]=2 x[3]=3
[[ ${x[@]} == '12 8 5 3' ]] || err_exit 'set discipline for indexed array not working correctly'
float seconds
((SECONDS=3*4))
seconds=SECONDS
(( seconds < 12 || seconds > 12.1 )) &&  err_exit "SECONDS is $seconds and should be close to 12"
unset a
function a.set
{
	print -r -- "${.sh.name}=${.sh.value}"
}
[[ $(a=1) == a=1 ]] || err_exit 'set discipline not working in subshell assignment'
[[ $(a=1 :) == a=1 ]] || err_exit 'set discipline not working in subshell command'

[[ ${.sh.subshell} == 0 ]] || err_exit '${.sh.subshell} should be 0'
(
	[[ ${.sh.subshell} == 1 ]] || err_exit '${.sh.subshell} should be 1'
	(
		[[ ${.sh.subshell} == 2 ]] || err_exit '${.sh.subshell} should be 2'
		exit $Errors
	)
)
Errors=$?	# ensure error count survives subshell

actual=$(
	{
		(
			echo ${.sh.subshell} | cat	# left element of pipe should increase ${.sh.subshell}
			echo ${.sh.subshell}
			ulimit -t unlimited 2>/dev/null	# fork
			echo ${.sh.subshell}		# should be same after forking existing virtual subshell
		)
		echo ${.sh.subshell}			# a background job should also increase ${.sh.subshell}
	} & wait "$!"
	echo ${.sh.subshell}
)
expect=$'4\n3\n3\n2\n1'
[[ $actual == "$expect" ]] || err_exit "\${.sh.subshell} failure (expected $(printf %q "$expect"), got $(printf %q "$actual"))"

# ${.sh.subshell} should increment when the final command is inside of a subshell
exp=1
got=$($SHELL -c '(echo ${.sh.subshell})')
[[ $exp == $got ]] || err_exit '${.sh.subshell} fails to increment when the final command is inside of a subshell' \
	"(expected '$exp', got '$got')"

unset IFS
if	((SHOPT_BRACEPAT)) && command set -o braceexpand
then	set -- {1..32768}
else	set -- $(awk 'BEGIN { for(i=1;i<=32768;i++) print i; }')
fi
(( $# == 32768 )) || err_exit "\$# failed -- expected 32768, got $#"
set --

unset r v x
(
	x=foo
	for v in EDITOR VISUAL OPTIND CDPATH FPATH PATH ENV RANDOM SECONDS _ LINENO
	do	nameref r=$v
		unset $v
		if	( $SHELL -c "unset $v; : \$$v" ) 2>/dev/null
		then	[[ $r ]] && err_exit "unset $v failed -- expected '', got '$r'"
			r=$x
			[[ $r == $x ]] || err_exit "$v=$x failed -- expected '$x', got '$r'"
		else	err_exit "unset $v; : \$$v failed"
		fi
	done
	exit $Errors
)
Errors=$?  # ensure error count survives subshell
(
	# $x must be an unknown locale.
	for x in x x.b@d xx_XX xx_XX.b@d
	do	errmsg=$(set +x; { LANG=$x; } 2>&1)
		[[ -n $errmsg ]] && break
	done
	if	[[ -z $errmsg ]]
	then	warning "C library does not seem to verify locales: skipping LC_* tests"
		exit $Errors
	fi

	for v in LC_ALL LC_CTYPE LC_MESSAGES LC_COLLATE LC_NUMERIC LC_TIME
	do	nameref r=$v
		unset $v
		[[ $r ]] && err_exit "unset $v failed -- expected '', got '$r'"
		d=$($SHELL -c "$v=$x" 2>&1)
		[[ $d ]] || err_exit "$v=$x failed -- expected locale diagnostic"
		{ g=$( r=$x; print -- $r ); } 2>/dev/null
		[[ $g == '' ]] || err_exit "$v=$x failed -- expected '', got '$g'"
		{ g=$( r=C; r=$x; print -- $r ); } 2>/dev/null
		[[ $g == 'C' ]] || err_exit "$v=C; $v=$x failed -- expected 'C', got '$g'"
	done
	exit $Errors
)
Errors=$?  # ensure error count survives subshell

print print -n zzz > zzz
chmod +x zzz
exp='aaazzz'
got=$($SHELL -c 'unset SHLVL; print -n aaa; ./zzz' 2>&1) >/dev/null 2>&1
[[ $got == "$exp" ]] || err_exit "unset SHLVL causes script failure -- expected '$exp', got '$got'"

mkdir glean
for cmd in date ok
do	exp="$cmd ok"
	rm -f $cmd
	print print $exp > glean/$cmd
	chmod +x glean/$cmd
	got=$(set +x; CDPATH=:.. $SHELL -c "command -p date > /dev/null; cd glean && ./$cmd" 2>&1)
	[[ $got == "$exp" ]] || err_exit "cd with CDPATH after PATH change failed -- expected '$exp', got '$got'"
done

v=LC_CTYPE
unset $v
[[ -v $v ]] && err_exit "unset $v; [[ -v $v ]] failed"
eval $v=C
[[ -v $v ]] || err_exit "$v=C; [[ -v $v ]] failed"

cmd='set --nounset; unset foo; : ${!foo*}'
$SHELL -c "$cmd" 2>/dev/null || err_exit "'$cmd' exit status $?, expected 0"

SHLVL=1
level=$($SHELL -c $'$SHELL -c \'print -r "$SHLVL"\'')
[[ $level  == 3 ]]  || err_exit "SHLVL should be 3 not $level"
echo 'print -r "$SHLVL"' >script
chmod +x script
level=$($SHELL -c '$SHELL ./script')
[[ $level == 3 ]] || err_exit "SHLVL should be 3 not $level"

[[ $($SHELL -c '{ x=1; : ${x.};print ok;}' 2> /dev/null) == ok ]] || err_exit '${x.} where x is a simple variable causes shell to abort'

$SHELL -c 'unset .sh' 2> /dev/null
[[ $? == 1 ]] || err_exit 'unset .sh should return 1'

#'

# ======
# ${var+set} within a loop.
_test_isset() { eval "
	$1=initial_value
	function _$1_test {
		typeset $1	# make local and initially unset
		for i in 1 2 3 4 5; do
			case \${$1+s} in
			( s )	print -n 'S'; unset -v $1 ;;
			( '' )	print -n 'U'; $1='' ;;
			esac
		done
	}
	_$1_test
	[[ -n \${$1+s} && \${$1} == initial_value ]] || exit
	for i in 1 2 3 4 5; do
		case \${$1+s} in
		( s )	print -n 's'; unset -v $1 ;;
		( '' )	print -n 'u'; $1='' ;;
		esac
	done
"; }
expect='USUSUsusus'
actual=$(_test_isset var)
[[ "$actual" = "$expect" ]] || err_exit "\${var+s} expansion fails in loops (expected '$expect', got '$actual')"
actual=$(_test_isset IFS)
[[ "$actual" = "$expect" ]] || err_exit "\${IFS+s} expansion fails in loops (expected '$expect', got '$actual')"

got=$(
	unset -v var
	for i in 1 2 3 4 5; do
		case ${var+s} in
		( s )   print -n S; unset -v var;;
		( '' )  print -n U; var.get() { : ; };;
		esac
	done
)
exp='USUSU'
[[ $got == "$exp" ]] || err_exit "loop variants optimizer vs. discipline function (expected '$exp', got '$got')"

# [[ -v var ]] within a loop.
_test_v() { eval "
	$1=initial_value
	function _$1_test {
		typeset $1	# make local and initially unset
		for i in 1 2 3 4 5; do
			if	[[ -v $1 ]]
			then	print -n 'S'; unset -v $1
			else	print -n 'U'; $1=''
			fi
		done
	}
	_$1_test
	[[ -v $1 && \${$1} == initial_value ]] || exit
	for i in 1 2 3 4 5; do
		if	[[ -v $1 ]]
		then	print -n 's'; unset -v $1
		else	print -n 'u'; $1=''
		fi
	done
"; }
expect='USUSUsusus'
actual=$(_test_v var)
[[ "$actual" = "$expect" ]] || err_exit "[[ -v var ]] command fails in loops (expected '$expect', got '$actual')"
actual=$(_test_v IFS)
[[ "$actual" = "$expect" ]] || err_exit "[[ -v IFS ]] command fails in loops (expected '$expect', got '$actual')"

# ======
# Verify that importing untrusted environment variables does not allow evaluating
# arbitrary expressions, but does recognize all integer literals recognized by ksh.

expect=8
actual=$(env SHLVL='7' "$SHELL" -c 'echo $SHLVL')
[[ $actual == $expect ]] || err_exit "decimal int literal not recognized (expected '$expect', got '$actual')"

expect=14
actual=$(env SHLVL='013' "$SHELL" -c 'echo $SHLVL')
[[ $actual == $expect ]] || err_exit "leading zeros int literal not recognized (expected '$expect', got '$actual')"

expect=4
actual=$(env SHLVL='2#11' "$SHELL" -c 'echo $SHLVL')
[[ $actual == $expect ]] || err_exit "base#value int literal not recognized (expected '$expect', got '$actual')"

expect=12
actual=$(env SHLVL='16#B' "$SHELL" -c 'echo $SHLVL')
[[ $actual == $expect ]] || err_exit "base#value int literal not recognized (expected '$expect', got '$actual')"

expect=1
actual=$(env SHLVL="2#11+x[\$(env echo Exploited vuln CVE-2019-14868 >&2)0]" "$SHELL" -c 'echo $SHLVL' 2>&1)
[[ $actual == $expect ]] || err_exit "expression allowed on env var import (expected '$expect', got '$actual')"

# ======
# Check unset, attribute and cleanup/restore behavior of special variables.

# ... to avoid forgetting to keep this script synched with shtab_variables[], read from the source
set -- $(
	srcdir=${SHTESTS_COMMON%/tests/*}
	redirect < $srcdir/data/variables.c || exit
	# skip lines until finding shtab_variables struct
	while	read -r line || exit
	do	[[ $line == *" shtab_variables[] =" ]] && break
	done
	read -r line
	[[ $line == '{' ]] || exit
	# read variable names until '};'
	IFS=\"
	while	read -r first varname junk
	do	[[ $first == '};' ]] && exit
		[[ -z $junk || $junk == *[![:alpha:]]NV_RDONLY[![:alpha:]]* ]] && continue
		[[ -n $varname && $varname != '.sh' ]] && print -r -- "$varname"
	done
)
(($# >= 64)) || err_exit "could not read shtab_variables[]; adjust test script ($# items read)"

# ... unset
$SHELL -c '
	errors=0
	unset -v "$@" || let errors++
	for var
	do	if	[[ $var != "_" ]] &&	# only makes sense that $_ is immediately set again
			{ [[ -v $var ]] || eval "[[ -n \${$var+s} ]]"; }
		then	echo "	$0: special variable $var still set" >&2
			let errors++
		elif	eval "[[ -n \${$var} ]]"
		then	echo "	$0: special variable $var has value, though unset" >&2
			let errors++
		fi
	done
	exit $((errors + 1))	# a possible erroneous asynchronous fork would cause exit status 0
' unset_test "$@"
(((e = $?) == 1)) || err_exit "Failure in unsetting one or more special variables" \
	"(exit status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"

# ... unset in virtual subshell inside of nested function
$SHELL -c '
	errors=0
	fun1()
	{
		fun2()
		{
			(
				unset -v "$@" || let errors++
				for var
				do	if	[[ $var != "_" ]] &&	# only makes sense that $_ is immediately set again
						{ [[ -v $var ]] || eval "[[ -n \${$var+s} ]]"; }
					then	echo "	$0: special variable $var still set" >&2
						let errors++
					elif	eval "[[ -n \${$var} ]]"
					then	echo "	$0: special variable $var has value, though unset" >&2
						let errors++
					fi
				done
				exit $errors
			) || errors=$?
		}
		fun2 "$@"
	}
	fun1 "$@"
	exit $((errors + 1))	# a possible erroneous asynchronous fork would cause exit status 0
' unset_subsh_fun_test "$@"
(((e = $?) == 1)) || err_exit "Unset of special variable(s) in a virtual subshell within a nested function fails" \
	"(exit status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"

# ... readonly in subshell
$SHELL -c '
	errors=0
	(
		readonly "$@"
		for var
		do	if	(eval "$var=") 2>/dev/null
			then	echo "	$0: special variable $var not made readonly in subshell" >&2
				let errors++
			fi
		done
		exit $errors
	) || errors=$?
	for var
	do	if	! (eval "$var=")
		then	echo "	$0: special variable $var still readonly outside subshell" >&2
			let errors++
		fi
	done
	exit $((errors + 1))	# a possible erroneous asynchronous fork would cause exit status 0
' readonly_test "$@"
(((e = $?) == 1)) || err_exit "Failure in making one or more special variables readonly in a subshell" \
	"(exit status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"

# ... subshell leak test
$SHELL -c '
	errors=0
	for var
	do	if	eval "($var=bug); [[ \${$var} == bug ]]" 2>/dev/null
		then	echo "	$0: special variable $var leaks out of subshell" >&2
			let errors++
		fi
	done
	exit $((errors + 1))
' subshell_leak_test "$@"
(((e = $?) == 1)) || err_exit "One or more special variables leak out of a subshell" \
	"(exit status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"

# ... upper/lowercase test
$SHELL -c '
	typeset -u upper
	typeset -l lower
	errors=0
	PS1=/dev/null/test_my_case_too
	PS2=$PS1 PS3=$PS1 PS4=$PS1 OPTARG=$PS1 IFS=$PS1 FPATH=$PS1 FIGNORE=$PS1
	for var
	do	case $var in
		RANDOM | SRANDOM | HISTCMD | _ | SECONDS | LINENO | JOBMAX | .sh.stats | .sh.match)
			# these are expected to fail below as their values change; just test against crashing
			typeset -u "$var"
			typeset -l "$var"
			continue ;;
		esac
		nameref val=$var
		upper=$val
		lower=$val
		typeset -u "$var"
		if	[[ $val != "$upper" ]]
		then	echo "	$0: typeset -u does not work on special variable $var" \
				"(expected $(printf %q "$upper"), got $(printf %q "$val"))" >&2
			let errors++
		fi
		typeset -l "$var"
		if	[[ $val != "$lower" ]]
		then	echo "	$0: typeset -l does not work on special variable $var" \
				"(expected $(printf %q "$lower"), got $(printf %q "$val"))" >&2
			let errors++
		fi
	done
	exit $((errors + 1))
' changecase_test "$@"
(((e = $?) == 1)) || err_exit "typeset -l/-u doesn't work on special variables" \
	"(exit status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"

# ... unset followed by launching a forked subshell
$SHELL -c '
	errors=0
	unset -v "$@" || let errors++
	(
		ulimit -t unlimited 2>/dev/null
		for var do
			[[ $var == _ ]] && continue	# only makes sense that $_ is immediately set again
			[[ -v $var ]] && let errors++
		done
		exit $((errors + 1))
	)
	exit $?
' unset_to_fork_test "$@"
(((e = $?) == 1)) || err_exit "Failure in unsetting one or more special variables followed by launching forked subshell" \
	"(exit status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"

# ======
# ${.sh.pid} should be the forked subshell's PID
(
	ulimit -t unlimited 2>/dev/null  # fork the subshell
	[[ ${.sh.pid} == $$ ]]
) && err_exit "\${.sh.pid} is the same as \$$ (both are $$)"

# ${.sh.pid} should be the PID of the running job
echo ${.sh.pid} > "$tmp/jobpid" &
wait "$!"
[[ $(<$tmp/jobpid) == $! ]] || err_exit "\${.sh.pid} is not set to a job's PID (expected $!, got $(<$tmp/jobpid))"

# ${.sh.pid} should be the same as $$ in the parent shell
[[ $$ == ${.sh.pid} ]] || err_exit "\${.sh.pid} and \$$ differ in the parent shell (expected $$, got ${.sh.pid})"

# ======
# Parentheses after the '-', '+', '=', and '?' expansion operators were causing syntax errors.
# Check both the unset variable case and the set variable case for each set of symbols.

unset -v foo
for op in - :- = :=
do	for word in '(word)' 'w(or)d' '(wor)d' 'w(ord)' 'w(ord' 'wor)d'
	do	exp=$(set +x; eval "echo \${foo${op}${word}}" 2>&1)
		if	[[ $exp != "$word" ]]
		then	err_exit "\${foo${op}${word}} when foo is not set: expected \"$word\", got \"$exp\""
		fi
	done
done

foo=some_value
for op in - :- = := \? :\?
do	for word in '(word)' 'w(or)d' '(wor)d' 'w(ord)' 'w(ord' 'wor)d'
	do	exp=$(set +x; eval "echo \${foo${op}${word}}" 2>&1)
		if	[[ $exp != "$foo" ]]
		then	err_exit "\${foo${op}${word}} when foo is set: expected \"$foo\", got \"$exp\""
		fi
	done
done

unset -v foo
for op in + :+
do	for word in '(word)' 'w(or)d' '(wor)d' 'w(ord)' 'w(ord' 'wor)d'
	do	exp=$(set +x; eval "echo \${foo${op}${word}}" 2>&1)
		if	[[ $exp != "" ]]
		then	err_exit "\${foo${op}${word}} when foo is not set: expected null, got \"$exp\""
		fi
	done
done

unset -v foo
for op in \? :\?
do	for word in '(word)' 'w(or)d' '(wor)d' 'w(ord)' 'w(ord' 'wor)d'
	do	exp=$(set +x; eval "echo \${foo${op}${word}}" 2>&1)
		if	[[ $exp != *": foo: $word" ]]
		then	err_exit "\${foo${op}${word}} when foo is not set: expected *\": foo: $word\", got \"$exp\""
		fi
	done
done

# Same again for positional parameters (minus the conditional assignment operators).
# https://github.com/ksh93/ksh/issues/907

set -- some_value  # $1 is set, $2 is unset

for op in - :-
do	for word in '(word)' 'w(or)d' '(wor)d' 'w(ord)' 'w(ord' 'wor)d'
	do	got=$(set +x; eval "echo \${2${op}${word}}" 2>&1)
		if	[[ $got != "$word" ]]
		then	err_exit "\${2${op}${word}} when PP 2 is not set: expected \"$word\", got \"$got\""
		fi
	done
done

for op in - :- \? :\?
do	for word in '(word)' 'w(or)d' '(wor)d' 'w(ord)' 'w(ord' 'wor)d'
	do	got=$(set +x; eval "echo \${1${op}${word}}" 2>&1)
		if	[[ $got != "$1" ]]
		then	err_exit "\${1${op}${word}} when PP 1 is set: expected \"$1\", got \"$got\""
		fi
	done
done

for op in + :+
do	for word in '(word)' 'w(or)d' '(wor)d' 'w(ord)' 'w(ord' 'wor)d'
	do	got=$(set +x; eval "echo \${2${op}${word}}" 2>&1)
		if	[[ $got != "" ]]
		then	err_exit "\${2${op}${word}} when PP 2 is not set: expected null, got \"$got\""
		fi
	done
done

for op in \? :\?
do	for word in '(word)' 'w(or)d' '(wor)d' 'w(ord)' 'w(ord' 'wor)d'
	do	got=$(set +x; eval "echo \${2${op}${word}}" 2>&1)
		if	[[ $got != *": 2: $word" ]]
		then	err_exit "\${2${op}${word}} when PP 2 is not set: expected *\": 2: $word\", got \"$got\""
		fi
	done
done

set --

# ======
# A quoted empty word in ${var:-''} etc. must substitute an explicit empty field,
# which field splitting retains instead of removing it.
# https://github.com/ksh93/ksh/issues/1083

unset -v foo
set -- abc ${foo:-''}
[[ $# -eq 2 && -z $2 ]] || err_exit "\${foo:-''} with foo unset should generate an empty 2nd field, not $*"

set -- abc ${foo-''}
[[ $# -eq 2 && -z $2 ]] || err_exit "\${foo-''} with foo unset should generate an empty 2nd field, not $*"

set -- abc ${foo:-""}
[[ $# -eq 2 && -z $2 ]] || err_exit "\${foo:-\"\"} with foo unset should generate an empty 2nd field, not $*"

foo=some_value
set -- abc ${foo:+''}
[[ $# -eq 2 && -z $2 ]] || err_exit "\${foo:+''} with foo set should generate an empty 2nd field, not $*"

set -- abc ${foo+''}
[[ $# -eq 2 && -z $2 ]] || err_exit "\${foo+''} with foo set should generate an empty 2nd field, not $*"

got=$(printf '[%s]' abc ${foo:+''})
[[ $got == '[abc][]' ]] || err_exit "printf with \${foo:+''}: expected '[abc][]', got '$got'"

# Unquoted empty words are still removed; the := operator does not retain an empty field.
unset -v foo
set -- abc ${foo:-}
[[ $# -eq 1 ]] || err_exit "\${foo:-} with foo unset should not generate an empty field, got $*"

set -- abc ${foo:+}
[[ $# -eq 1 ]] || err_exit "\${foo:+} with foo unset should not generate a field, got $*"

set -- abc ${foo:=}
[[ $# -eq 1 ]] || err_exit "\${foo:=} with foo unset should not generate an empty field, got $*"

# ======
# https://bugzilla.redhat.com/1147645
case $'\n'$(env 'BASH_FUNC_a%%=() { echo test; }' "$SHELL" -c set) in
*$'\nBASH_FUNC_a%%='* )
	err_exit 'ksh imports environment variables with invalid names' ;;
esac

# ======
# Autoloading a function caused $LINENO to be off by the # of lines in the function definition file.
# https://github.com/ksh93/ksh/issues/116

cd "$tmp" || exit 128

cat >lineno_autoload <<'EOF'
echo "begin: main script \$LINENO == $LINENO"
function main_script_fn
{
	lineno_autoload_fn
	(: ${bad\subst\in\main_script_fn\on\line\5})
}
main_script_fn
(eval 'syntax error(')
(: ${bad\subst\in\main\script\on\line\9})
echo "end: main script \$LINENO == $LINENO"
EOF

cat >lineno_autoload_fn <<'EOF'
function lineno_autoload_fn
{
	echo "Hi, I'm a function! On line 3, my \$LINENO is $LINENO"
	(: ${bad\subst\in\function\on\line\4})
	(eval 'syntax error(')
	echo "Hi, I'm still a function! On line 6, my \$LINENO is $LINENO"
}
echo "In definition file, outside function: \$LINENO on line 8 is $LINENO"
: ${bad\subst\in\def\file\on\line\9}
EOF

exp="begin: main script \$LINENO == 1
In definition file, outside function: \$LINENO on line 8 is 8
./lineno_autoload[7]: main_script_fn: line 9: \${bad\subst\in\def\file\on\line\9}: bad substitution
Hi, I'm a function! On line 3, my \$LINENO is 3
./lineno_autoload[7]: main_script_fn[4]: lineno_autoload_fn: line 4: \${bad\subst\in\function\on\line\4}: bad substitution
./lineno_autoload[7]: main_script_fn[4]: lineno_autoload_fn[5]: eval: syntax error at line 1: \`(' unexpected
Hi, I'm still a function! On line 6, my \$LINENO is 6
./lineno_autoload[7]: main_script_fn: line 5: \${bad\subst\in\main_script_fn\on\line\5}: bad substitution
./lineno_autoload[8]: eval: syntax error at line 1: \`(' unexpected
./lineno_autoload: line 9: \${bad\subst\in\main\script\on\line\9}: bad substitution
end: main script \$LINENO == 10"

got=$(set +x; FPATH=$tmp "$SHELL" ./lineno_autoload 2>&1)
[[ $got == "$exp" ]] || err_exit 'Regression in $LINENO and/or error messages.' \
	$'Diff follows:\n'"$(diff -u <(print -r -- "$exp") <(print -r -- "$got") | sed $'s/^/\t| /')"

# ======
# Before 2021-02-26, the DEBUG trap corrupted ${.sh.fun}
unset .sh.fun
got=$(some_func() { :; }; trap some_func DEBUG; trap - DEBUG; print -r "${.sh.fun}")
[[ -z $got ]] || err_exit "\${.sh.fun} leaks out of DEBUG trap (got $(printf %q "$got"))"

# =====
# Before 2021-03-06, ${foo=bar} and ${foo:=bar} did not work if `foo` had a numeric type
# https://github.com/ksh93/ksh/issues/157
# https://github.com/ksh93/ksh/pull/211#issuecomment-792336825

unset a b
typeset -i a
b=3+39
got=${a=b}
[[ $got == 42 ]] || err_exit "\${a=b}: expansion not working for integer type (expected '42', got '$got')"
[[ $a == 42 ]] || err_exit "\${a=b}: a was not assigned the correct integer value (expected '42', got '$a')"

unset a b
typeset -si a
b=3+39
got=${a=b}
[[ $got == 42 ]] || err_exit "\${a=b}: expansion not working for short integer type (expected '42', got '$got')"
[[ $a == 42 ]] || err_exit "\${a=b}: a was not assigned the correct short integer value (expected '42', got '$a')"

unset a b
typeset -F a
b=3.75+38.25
got=${a=b}
exp=42.0000000000
[[ $got == "$exp" ]] || err_exit "\${a=b}: expansion not working for float type (expected '$exp', got '$got')"
[[ $a == "$exp" ]] || err_exit "\${a=b}: a was not assigned the correct float value (expected '$exp', got '$a')"

unset a b
typeset -i a
b=3+39
got=${a:=b}
[[ $got == 42 ]] || err_exit "\${a:=b}: expansion not working for integer type (expected '42', got '$got')"
[[ $a == 42 ]] || err_exit "\${a:=b}: a was not assigned the correct integer value (expected '42', got '$a')"

unset a b
typeset -si a
b=3+39
got=${a:=b}
[[ $got == 42 ]] || err_exit "\${a:=b}: expansion not working for short integer type (expected '42', got '$got')"
[[ $a == 42 ]] || err_exit "\${a:=b}: a was not assigned the correct short integer value (expected '42', got '$a')"

unset a b
typeset -F a
b=3.75+38.25
got=${a:=b}
exp=42.0000000000
[[ $got == "$exp" ]] || err_exit "\${a:=b}: expansion not working for float type (expected '$exp', got '$got')"
[[ $a == "$exp" ]] || err_exit "\${a:=b}: a was not assigned the correct float value (expected '$exp', got '$a')"

# ======
# ${!FOO@} and ${!FOO*} expansions did not include FOO itself
# https://github.com/ksh93/ksh/issues/183
# https://github.com/ksh93/ksh/issues/875
unset foo "${!foo@}"
exp='foo foobar fool'
got=$(IFS=/; foo=bar foobar=fbar fool=pity; print -r -- "${!foo@}")
[[ $got == "$exp" ]] || err_exit "\${!foo@}: expected $(printf %q "$exp"), got $(printf %q "$got")"
exp='foo/foobar/fool'
got=$(IFS=/; foo=bar foobar=fbar fool=pity; print -r -- "${!foo*}")
[[ $got == "$exp" ]] || err_exit "\${!foo*}: expected $(printf %q "$exp"), got $(printf %q "$got")"
exp=3
got=$(IFS=/; foo=bar foobar=fbar fool=pity; print -r -- "${#foo@}")
[[ $got == "$exp" ]] || err_exit "\${#foo@}: expected $(printf %q "$exp"), got $(printf %q "$got")"
got=$(IFS=/; foo=bar foobar=fbar fool=pity; print -r -- "${#foo*}")
[[ $got == "$exp" ]] || err_exit "\${#foo*}: expected $(printf %q "$exp"), got $(printf %q "$got")"
unset a "${!a@}"
exp="a.a a.aa a.ac"
got=$(a=1 a.a=2 a.b=3 a.c=4 a.aa=5 a.ac=6; echo "${!a.a*}")
[[ $got == "$exp" ]] || err_exit "\${!a.*}: expected $(printf %q "$exp"), got $(printf %q "$got")"
exp=3
got=$(a=1 a.a=2 a.b=3 a.c=4 a.aa=5 a.ac=6; echo "${#a.a*}")
[[ $got == "$exp" ]] || err_exit "\${#a.*}: expected $(printf %q "$exp"), got $(printf %q "$got")"
got=${!a*}
[[ -z "$got" ]] || err_exit "a tree: subshell leak (got '$got')"

# ======
# In ksh93v- ${.sh.subshell} is unset by the $PS4 prompt
# https://github.com/att/ast/issues/1092
exp='0'
got="$($SHELL -c 'PS4="${.sh.subshell}"; echo ${.sh.subshell}')"
[[ "$exp" == "$got" ]] || err_exit "\${.sh.subshell} is wrongly unset in the \$PS4 prompt" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Corruption of SECONDS on leaving virtual subshell
# https://github.com/ksh93/ksh/issues/253#issuecomment-815191052
osec=$SECONDS
(SECONDS=20)
nsec=$SECONDS
if	((nsec<osec || nsec>osec+0.1))
then	err_exit "SECONDS corrupted after leaving virtual subshell (expected $osec, got $nsec)"
fi

# Corruption of LINENO on leaving virtual subshell
lineno_subshell=$tmp/lineno_subshell.sh
cat >| "$lineno_subshell" << 'EOF'
(
	unset LINENO
	:
)
echo $LINENO
EOF
exp=5
got=$($SHELL "$lineno_subshell")
[[ $exp == $got ]] || err_exit "LINENO corrupted after leaving virtual subshell (expected $exp, got $got)"

# Integer attributes of special variables must be restored exactly on leaving
# a virtual subshell, without converting through Sfdouble_t.
typeset -uli ENV=18446744073709551614
(ENV=7)
[[ $ENV == 18446744073709551614 ]] || err_exit "unsigned long integer special variable corrupted after subshell (got $ENV)"
typeset -li ENV=9223372036854774807
(ENV=7)
[[ $ENV == 9223372036854774807 ]] || err_exit "signed long integer special variable corrupted after subshell (got $ENV)"
unset ENV

# ======
# Check if ${.sh.file} is set to correct value after sourcing a file
# https://github.com/att/ast/issues/472
cat > $tmp/foo.sh <<EOF
echo "foo"
EOF
. $tmp/foo.sh > /dev/null
[[ ${.sh.file} == $0 ]] || err_exit "\${.sh.file} is not set to the correct value after sourcing a file"

# ======
# SHLVL should be decreased before exec'ing a program
exp=$((SHLVL+1))$'\n'$((SHLVL+2))$'\n'$((SHLVL+1))
got=$("$SHELL" -c 'echo $SHLVL; "$SHELL" -c "echo \$SHLVL"; exec "$SHELL" -c "echo \$SHLVL"')
[[ $got == "$exp" ]] || err_exit "SHLVL not increased correctly" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# The += operator should not free variables outside of its
# scope when used in an invocation-local assignment.
exp='baz_foo
baz'
got=$("$SHELL" -c $'foo=baz; foo+=_foo "$SHELL" -c \'print $foo\'; print $foo')
[[ $exp == "$got" ]] || err_exit "using the += operator for invocation-local assignments changes variables outside of the invocation-local scope" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Crash when setting attribute after getn (numeric get) discipline
# https://github.com/ksh93/ksh/issues/435#issuecomment-1148813866
got=$("$SHELL" -c 'foo.getn() { .sh.value=2.3*4.5; }; typeset -F2 foo; typeset -p foo' 2>&1)
exp='typeset -F 2 foo=10.35'
[[ $got == "$exp" ]] || err_exit "Setting attribute after setting getn discipline fails" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# As of 2022-07-12, the current scope is restored after changing .sh.level in a DEBUG trap
exp=$'a: 2 CHILD\nb: 1 PARENT\nc: 2 CHILD\nd: 1 PARENT'
function leveltest
{
	typeset scope=PARENT
	function f
	{
		typeset scope=CHILD
		print "a: ${.sh.level} $scope"
		trap 'let ".sh.level=$1"; print "b: ${.sh.level} $scope"' DEBUG
		trap - DEBUG
		print "c: ${.sh.level} $scope"
	}
	f "${.sh.level}"
	print "d: ${.sh.level} $scope"
}
got=$(ulimit -t unlimited 2>/dev/null; set +x; redirect 2>&1; leveltest)
((!(e = $?))) && [[ $got == "$exp" ]] || err_exit "DEBUG trap does not restore scope after execution" \
	"(expected status 0 and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e") and $(printf %q "$got"))"
unset -f leveltest

cat >dotlevel <<\EOF
echo ${.sh.level}
trap '.sh.level=${.sh.level}; echo ${.sh.level}' DEBUG
trap - DEBUG
EOF
got=$(trap "echo ${.sh.level}" DEBUG; trap - DEBUG; . ./dotlevel)
exp=$'0\n1\n1'
[[ $got == "$exp" ]] || err_exit '${.sh.level} in dot script not correct' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# setting a .sh.value or .sh.level discipline makes no sense, but should be an error, not crash the shell
for v in .sh.value .sh.level
do
	for d in get set append
	do
		exp=": $v.$d: invalid discipline function"
		got=$(set +x; { "$SHELL" -c "$v.$d() { .sh.value=foo; }; $v=13; $v+=13; : \${$v}"; } 2>&1)
		(((e = $?)==1)) && [[ $got == *"$exp" ]] || err_exit "attempt to set $v.get discipline does not fail gracefully" \
			"(expected status 1 and match of *$(printf %q "$exp")," \
			"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e") and $(printf %q "$got"))"
	done
done

# ======
var1.get() { .sh.value=one; : $var2; }
var2.get() { .sh.value=two; }
got=$var1
unset var1 var2
[[ $got == one ]] || err_exit ".sh.value not restored after second .get discipline call (got $(printf %q "$got"))"

# ======
# TODO: this is known to fail with a .get or .getn discipline function
for disc in set append unset
do
	for type in i F E
	do
		got=$(eval "
			typeset -$type x
			function x.$disc { :; }
			x[0]=0
			unset x
			typeset -p x
		")
		[[ -z $got ]] || err_exit "-$type array with .$disc discipline fails to be unset (got $(printf %q "$got"))"
	done
done

# ======
# A regression introduced in ksh93u+ 2012-04-23 caused LINENO to have
# the wrong value after parsing a multi-line compound assignment.
# https://github.com/ksh93/ksh/issues/484
exp=3
got=$("$SHELL" <<-\EOF
	x=(typeset -a x=(
	                [1]=))
	echo $LINENO
	EOF
)
((exp == got)) || err_exit 'LINENO is wrong after a multi-line compound assignment' \
	"(expected $exp, got $(printf %q "$got"))"

# ======
# The += operator shouldn't copy variables outside of a function's scope
# https://github.com/ksh93/ksh/issues/533
unset v foo bar
v=outside
function f {
	typeset v
	print -n "$v"
	v+="inside"
	print "$v"
}
function foo {
	echo $bar
}
function bar {
	bar=bar_
	bar+=foo foo
	bar+=foo "$SHELL" -c 'echo $bar'
	bar+=foo
	echo $bar
}
exp='inside
bar_foo
bar_foo
bar_foo'
got=$(f && bar)
[[ $exp == "$got" ]] || err_exit "+= operator used in function copies variable from outside of the function's scope" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

unset var
function three {
	:
}
function two {
	var+='wrong ' sh -c 'true'
	var+='wrong ' true
	var+='wrong ' three
	echo $var
}
function one {
	var=one_ two
}
exp=one_
got=$(one)
[[ $exp == "$got" ]] || err_exit "+= operator in a nested function appends variable in the wrong scope" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# https://github.com/ksh93/ksh/issues/543
got=$("$SHELL" -c $':\nLINENO=$LINENO true\nprint "Line 3 is $LINENO"')
exp='Line 3 is 3'
[[ $got == "$exp" ]] || err_exit "LINENO is wrong after being set in an invocation-local scope" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# https://github.com/ksh93/ksh/issues/545
got=$({ "$SHELL" -uc $'a=A; function a.get { : $z; }\necho $a'; } 2>&1)
let "(e=$?)==0" || err_exit "unset variable access in discipline function" \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"
got=$("$SHELL" -uc $'a=A; function a.get { : $z; }\necho $a x $a y' 2>/dev/null); e=$?
exp='A x A y'
[[ e -eq 0 && $got == "$exp" ]] || err_exit "unset variable access in discipline function (multiple args)" \
	"(expected status 0 and $(printf %q "$exp"), got status $e$( ((e>128)) && print -n /SIG && kill -l "$e") and $(printf %q "$got"))"

# ======
# https://github.com/ksh93/ksh/issues/553
unset NOTSET
IFS=' '
set -- ${NOTSET:-echo -e foo}
IFS=/
got=$#,$*
exp=3,echo/-e/foo
[[ $got == "$exp" ]] || err_exit "Field-split fallback string containing dash (1)" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
IFS=' '
set -- ${NOTSET:-a b c xxx-xxx d e f}
IFS=/
got=$#,$*
exp=7,a/b/c/xxx-xxx/d/e/f
[[ $got == "$exp" ]] || err_exit "Field-split fallback string containing dash (2)" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
IFS=' '
set -- ${NOTSET:-[a - b]}
IFS=/
got=$#,$*
exp=3,[a/-/b]
[[ $got == "$exp" ]] || err_exit "Field-split fallback string containing brackets and a dash" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
IFS=$' \t\n'  # restore default

# ======
# 'read' mistakenly parsed assignment-arguments instead of variable names
# https://github.com/ksh93/ksh/issues/606#issuecomment-1474858962
exp=': read: foo=bar: invalid variable name'
got=$(set +x; { read foo=bar; } <<<baz 2>&1)
[[ e=$? -eq 1 && $got == *"$exp" ]] || err_exit 'read foo=bar' \
	"(expected status 1, *$(printf %q "$exp"); got status $e, $(printf %q "$got"))"

# ======
# Corruption of $_ causing crash when running subshell + discipline functions + shared-state comsub
# https://github.com/ksh93/ksh/issues/616
exp=$'OK1\nOK2'
got=$(set +x; { "$SHELL" -c '
	foo.get()
	{
		.sh.value=foo;
	}
	bar.get()
	{
		.sh.value=${ echo foo; }
	}
	: OK1
	(
		: $bar
		: $foo
	)
	echo "$_"
	: OK2
	echo "$_"
';} 2>&1)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit '$_ corruption' \
	"(expected status 0, $(printf %q "$exp");" \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

# ======
got=${ typeset -p SRANDOM; }
exp='typeset -u -i SRANDOM='
[[ $got == "$exp"* ]] || err_exit "SRANDOM is the wrong type" \
	"(expected match of $(printf %q "$exp")*, got $(printf %q "$got"))"

case ${SRANDOM+s},${SRANDOM-} in
, )	err_exit "SRANDOM not set" ;;
s, | s,*[!0123456789]* )
	err_exit "SRANDOM has an invalid value"  ;;
s,* )	case $SRANDOM,$SRANDOM,$SRANDOM,$SRANDOM in
	"$SRANDOM,$SRANDOM,$SRANDOM,$SRANDOM" )
		err_exit "SRANDOM not working" ;;
	esac ;;
esac

typeset -ui i=0 got=0 bound=100
SRANDOM=bound
for ((i=0; i<bound; i++))
do	if	let "got = SRANDOM, got >= bound"
	then	err_exit "SRANDOM upper bound not working ($got >= $bound)"
		break
	fi
done
env "SRANDOM=$bound" "$SHELL" -c 'typeset -i i
	for ((i=0; i<100; i++))
	do	print $SRANDOM
	done' |
while	read i
do	((got = i>=bound)) && break
done
((got)) || err_exit "SRANDOM upper bound inherited from environment"
# SRANDOM upper bound leaks out of virtual subshells
for i in 0 10000; do
	(SRANDOM=$i)
	for ((i=0; i<bound; i++))
	do	if	let "got = SRANDOM, got >= bound"
		then	err_exit "SRANDOM upper bound leaks out of virtual subshells ($got >= $bound)"
			break
		fi
	done
done
unset i got bound
SRANDOM=0

# ======
# https://github.com/ksh93/ksh/issues/435
"$SHELL" <<\EOF >/dev/null 2>&1
unset nonexistent_var
foo=nonexistent_var
foo.getn() { :; }
foo.get() { :; }
unset -f foo.getn
trap 'echo $((foo))' EXIT   # throw the echo $((foo)) 'unset parameter' error twice
echo $((foo))
EOF
(((e=$?)==1)) || err_exit "getn/get discipline crash" \
	"(expected status 1, got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"

# ======
# exec after unset SHLVL
# https://github.com/ksh93/ksh/issues/788
{ "$SHELL" -c 'unset SHLVL; exec true'; } 2>/dev/null
(((e=$?)==0)) || err_exit "crash after unsetting SHLVL" \
	"(expected status 0, got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"

# ======
# TODO: fix to support > 4 year digits well before the year 10,000 :)
got=$((.sh.version))
exp='^[[:digit:]]{8}$'
[[ $got =~ $exp ]] || err_exit '$((.sh.version)) does not yield YYYYMMDD digits' \
	"(expected match of ERE $exp, got '$got')"

# ======
# As of 93u+m/1.1, $RANDOM uses nrand48(3) which should use the same pseudorandom
# generator on all systems, producing a known sequence for a given seed value.
case ${.sh.version} in
*93u+m/1.0.*)
	;;
*93u+m/*)
	RANDOM=123
	exp='24979 26943 1328 1988 6255 23944 24547 11971 6923 8339'
	got="$RANDOM $RANDOM $RANDOM $RANDOM $RANDOM $RANDOM $RANDOM $RANDOM $RANDOM $RANDOM"
	[[ $got == "$exp" ]] || err_exit "RANDOM does not seem to use the expected pseudorandom generator" \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
	;;
esac

# ======
# https://github.com/ksh93/ksh/issues/861
unset i
typeset -i i
for ((i=0; i<10000; i++))
do	echo "readonly this_is_very_long_variable_name_number_$i=1"
done >issue861.sh
chmod +x issue861.sh
got=$(./issue861.sh 2>&1)
[[ e=$? -eq 0 && -z $got ]] || err_exit "variable name length corrupted when reading across buffer boundary" \
	"(got status $e, $(printf %q "$got"))"
unset i

# ======

# Problem: the global discipline function kept applying to the local variable
# for certain special variables. This was a design problem with nv_cover() in
# init.c which copied the nvfun pointer, i.e., the entire discipline function
# tree. (Note: nv_cover() is now renamed to nv_enforcedisc().)
# Here we can only test nv_enforcedisc() variables without value constraints.

exp=$'in main: MainShellValue\nin pathlocal: LocalValue'
for v in IFS PATH SHELL FPATH CDPATH ENV
do	got=$(ulimit -c 0 2>/dev/null; eval "
		function pathlocal
		{
			typeset $v=LocalValue
			print -r -- \"in pathlocal: \$$v\"
		}
		function $v.get
		{
			.sh.value=MainShellValue
		}
		print -r -- \"in main: \$$v\"
		pathlocal
	")
	[[ $got == "$exp" ]] || err_exit "$v discipline not scoped properly" \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
done

# ======
# Another bug Nathan Mills found by fuzzing ksh
got=$( { "$SHELL" -c '(.sh[0]=); exit'; } 2>&1)
[[ e=$? -eq 1 && $got == *read\ only* ]] || err_exit "attempt to assign to .sh array in subshell" \
	"(expected status 1 and match of *'read only'*," \
	"got status $e$( ((e>128)) && print /SIG$(kill -l $e) ) and $(printf %q "$got"))"

# ..and another one
got=$( { "$SHELL" -c ': ${44444444444444444444444444444444}'; } 2>&1)
[[ e=$? -eq 1 && $got == *'out of range'* ]] || err_exit "positional parameter with too-large number" \
	"(expected status 1 and match of *'out of range'*," \
	"got status $e$( ((e>128)) && print /SIG$(kill -l $e) ) and $(printf %q "$got"))"

# ======
# https://github.com/ksh93/ksh/pull/1017
# Environment variables with invalid names cannot be imported as shell
# variables, but must still be passed on to every child process, not just
# the first few. sh_envgen() used to repoint the saved pointers to these at
# stack memory that was reused shortly afterwards, so they silently vanished
# from the environment of later child processes (and could crash the shell).
exp=6
got=$(env 'BAD-NAME=ok' "$SHELL" -c 'i=0; while ((++i<=6)); do env; done' 2>&1 | grep -c '^BAD-NAME=ok$')
[[ $got == "$exp" ]] || err_exit 'env var with invalid name not passed on to all child processes' \
	"(expected $exp, got $got)"

# ======
# Unset predefined variables with default values were not reinitialised when executing a script without a #! path
print -r "for var do
	[[ -v \$var ]] || print -r \"\err_exit $((LINENO+1)) 'predefined variable \$var not reinitialised in executed script'\"
done" >unset_execute_test
chmod +x unset_execute_test
{ errors=$("$SHELL" -c 'unset "$@"; ./unset_execute_test "$@"' unset_execute_test \
	PS2 IFS PWD SHELL MAILCHECK RANDOM SRANDOM ENV FCEDIT PS3 PPID _ TMOUT SECONDS LINENO OPTIND PS4 KSH_VERSION \
	.sh.version .sh.file .sh.subshell .sh.lineno .sh.math .sh.pid .sh.ppid); } 2>/dev/null
[[ e=$? -eq 0 ]] || err_exit "unset_execute_test crashes (got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"
eval "$errors"

# $_ as a nameref must not crash or leak when the shell reinitialises to
# execute a script without a #! path (see sh_reinit() in init.c)
cat > reinit_nameref_test <<'EOF'
print script-ok
EOF
chmod +x reinit_nameref_test
got=$("$SHELL" -c 'typeset -n _=target; target=hello; ./reinit_nameref_test' 2>&1); e=$?
rm -f reinit_nameref_test
exp='script-ok'
[[ e -eq 0 && $got == "$exp" ]] || err_exit 'nameref $_ on executing a script without a #! path' \
	"(expected status 0 and output $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e") and output $(printf %q "$got"))"

# ======
# A subshell that redefines a discipline function on a variable must not take
# the parent's own definition of it along when the subshell exits.
got=$("$SHELL" -c '
	var.get() { .sh.value=main; }
	print $var
	(
		var.get() { .sh.value=sub; }
		print $var
	)
	print $var
')
exp=$'main\nsub\nmain'
[[ $got == "$exp" ]] || err_exit "subshell redefining a discipline function loses the parent's" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# .sh.level scoping in DEBUG trap
# A, B, C, D, E should all print LOCAL5
exp='A: LOCAL5
d1a: 4 LOCAL3
d1b: 4 LOCAL3
B: LOCAL5
d2a: 2 LOCAL1
d2b: 2 LOCAL1
C: LOCAL5
d3a: 5 LOCAL5
d3b: 5 LOCAL5
D: LOCAL5
d4a: 3 LOCAL3
d4b: 3 LOCAL3
E: LOCAL5
g: GLOBAL'
got=$(set +x; { "$SHELL" -c '
	scope=GLOBAL
	function dummy { :; }
	function f1 { typeset scope=LOCAL1; f2; }
	f2() { f3; }
	function f3 { typeset scope=LOCAL3; f4; }
	f4() { f5; }
	function f5 {
		typeset scope=LOCAL5
		echo A: $scope
		trap '\''.sh.level=4; echo d1a: ${.sh.level} $scope; . dummy; echo d1b: ${.sh.level} $scope'\'' DEBUG
		trap - DEBUG
		echo B: $scope
		trap '\''.sh.level=2; echo d2a: ${.sh.level} $scope; . dummy; echo d2b: ${.sh.level} $scope'\'' DEBUG
		trap - DEBUG
		echo C: $scope
		trap '\''.sh.level=5; echo d3a: ${.sh.level} $scope; . dummy; echo d3b: ${.sh.level} $scope'\'' DEBUG
		trap - DEBUG
		echo D: $scope
		trap '\''.sh.level=3; echo d4a: ${.sh.level} $scope; . dummy; echo d4b: ${.sh.level} $scope'\'' DEBUG
		trap - DEBUG
		echo E: $scope
	}
	f1
	echo g: $scope
'; } 2>&1)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit '.sh.level scoping in DEBUG trap' \
	"(expected status 0 and output $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e") and output $(printf %q "$got"))"

# ======
# PWD should be verified on init
got=$(PWD=/dev/null/some/nonsense "$SHELL" -c 'print -r -- "$PWD"')
exp=$(pwd -P)
[[ $got == "$exp" ]] || err_exit "PWD not verified on init" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# A get discipline function's return value is copied onto the macro stack; do
# not free the stack frame holding it when the stack has grown (ASan UAF).
# https://github.com/ksh93/ksh/issues/518
disc_test.get()
{
	.sh.value=01234567890123456789012345678901234567890123456789
}
_long=
for ((i = 0; i < 82; i++))
do	_long+=0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
	got=${_long}${disc_test}
	(( ${#got} == ${#_long} + 50 )) || err_exit "get discipline value lost in expansion (expected ${#_long} + 50 bytes, got ${#got})"
done
unset -f disc_test.get
unset disc_test _long

# ======
# Invalid nested ${...} in parameter names used to cause bogus syntax errors
# such as "`!' unexpected" or "`}' unexpected".
# https://github.com/ksh93/ksh/issues/920
got=$( set +x; eval 'echo ${${v}}' 2>&1 )
e=$?
exp='*: ${${v}}: bad substitution'
[[ e -eq 1 && $got == $exp ]] || err_exit 'invalid nested parameter expansion' \
	"(expected status 1 and match of $(printf %q "$exp"), got status $e and $(printf %q "$got"))"

for s in '${{}' '${{}}' '${{v}}'
do	got=$( set +x; eval "echo $s" 2>&1 )
	e=$?
	exp="*: $s: bad substitution"
	[[ e -eq 1 && $got == $exp ]] || err_exit "invalid parameter expansion $s" \
		"(expected status 1 and match of $(printf %q "$exp"), got status $e and $(printf %q "$got"))"
done

got=$( set +x; eval 'echo ${{' 2>&1 )
e=$?
exp='*: syntax error at line *: `{'\'' unmatched'
[[ e -eq 3 && $got == $exp ]] || err_exit 'unmatched brace in parameter expansion' \
	"(expected status 3 and match of $(printf %q "$exp"), got status $e and $(printf %q "$got"))"

# ====== ADD NEW TESTS ABOVE THIS LINE ======
# checks for tests run in parallel (see top)
wait "$parallel_1" || err_exit 'setting TMOUT in a virtual subshell removes its special meaning'
wait "$parallel_2" || err_exit "TMOUT applies to 'read' from a non-terminal"

# ======
END_TESTS
