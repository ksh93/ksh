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

# Some systems (at least Android) don't allow inheriting stdout in closed state.
# Disable the tests that rely on this on these systems.
sh -c 'exec 3>&1' 1>&- 2>/dev/null
typeset -si can_close_stdout=$?

unset HISTFILE

# ======
# The following tests are run in parallel because they are slow; they are checked at the end
# note: Errors is known to be 0 upon invoking these

typeset -a parallel=( )  # array of PIDs

(
	(
		print -n 'prompt1: '
		sleep .5
		print line2
		sleep .5
		print -n 'prompt2: '
		sleep .5
	) | {
		read -t1 -n 1000 line1
		read -t1 -n 1000 line2
		read -t1 -n 1000 line3
		read -t1 -n 1000 line4
	}
	[[ $? == 0 ]]			&& err_exit 'should have timed out'
	[[ $line1 == 'prompt1: ' ]] 	|| err_exit "line1 should be 'prompt1: '"
	[[ $line2 == line2 ]]		|| err_exit "line2 should be line2"
	[[ $line3 == 'prompt2: ' ]]	|| err_exit "line3 should be 'prompt2: '"
	[[ ! $line4 ]]			|| err_exit "line4 should be empty"
	exit "$Errors"
) &
parallel+=( $! )

(
	unset y
	read -n1 y <<-!
	abc
	!
	if	[[ $y != a ]]
	then	err_exit  'read -n1 not working'
	fi
	unset a
	{ read -N3 a; read -N1 b; } <<-!
	abcdefg
	!
	[[ $a == abc ]] || err_exit 'read -N3 here-document not working'
	[[ $b == d ]] || err_exit 'read -N1 here-document not working'
	read -n3 a <<-!
	abcdefg
	!
	[[ $a == abc ]] || err_exit 'read -n3 here-document not working'
	(print -n a; sleep 1; print -n bcde) | { read -N3 a; read -N1 b;}
	[[ $a == abc ]] || err_exit 'read -N3 from pipe not working'
	[[ $b == d ]] || err_exit 'read -N1 from pipe not working'
	(print -n a; sleep 1; print -n bcde) 2>/dev/null |read -n3 a
	[[ $a == a ]] || err_exit 'read -n3 from pipe not working'
	exit "$Errors"
) &
parallel+=( $! )

(
	if	mkfifo "$tmp/fifo$$" 2> /dev/null
	then
		(print -n a; sleep 1; print -n bcde) > $tmp/fifo$$ &
		{
		read -u5 -n3 -t2 a || err_exit 'read -n3 from fifo timed out'
		read -u5 -n1 -t2 b || err_exit 'read -n1 from fifo timed out'
		} 5< $tmp/fifo$$
		exp=a
		got=$a
		[[ $got == "$exp" ]] || err_exit "read -n3 from fifo failed -- expected '$exp', got '$got'"
		exp=b
		got=$b
		[[ $got == "$exp" ]] || err_exit "read -n1 from fifo failed -- expected '$exp', got '$got'"
		rm -f "$tmp/fifo$$"
		wait

		mkfifo "$tmp/fifo$$" 2> /dev/null
		(print -n a; sleep 1; print -n bcde) > $tmp/fifo$$ &
		{
		read -u5 -N3 -t2 a || err_exit 'read -N3 from fifo timed out'
		read -u5 -N1 -t2 b || err_exit 'read -N1 from fifo timed out'
		} 5< $tmp/fifo$$
		exp=abc
		got=$a
		[[ $got == "$exp" ]] || err_exit "read -N3 from fifo failed -- expected '$exp', got '$got'"
		exp=d
		got=$b
		[[ $got == "$exp" ]] || err_exit "read -N1 from fifo failed -- expected '$exp', got '$got'"
		wait
	else	warning "mkfifo failed; cannot test read -[nN] from FIFO"
	fi
	exit "$Errors"
) &
parallel+=( $! )

(
	if	(export LC_ALL=C.UTF-8; c=$'\342\202\254'; [[ ${#c} == 1 ]]) 2>/dev/null
	then	lc_utf8=C.UTF-8
	else	lc_utf8=''
	fi

	integer i
	typeset -a e o=(-n2 -N2)
	set -- \
		'a'	'bcd'	'a bcd'	'ab cd' \
		'ab'	'cd'	'ab cd'	'ab cd' \
		'abc'	'd'	'ab cd'	'ab cd' \
		'abcd'	''	'ab cd'	'ab cd'
	while	(( $# >= 3 ))
	do	a=$1
		b=$2
		e[0]=$3
		e[1]=$4
		shift 4
		for ((i = 0; i < 2; i++))
		do	for lc_all in C $lc_utf8
			do	g=$(LC_ALL=$lc_all $SHELL -c "{ print -n '$a'; sleep .05; print -n '$b'; sleep .05; } | { read ${o[i]} a; print -n \$a; read a; print -n \ \$a; }")
				[[ $g == "${e[i]}" ]] || err_exit "LC_ALL=$lc_all read ${o[i]} from pipe '$a $b' failed -- expected '${e[i]}', got '$g'"
			done
		done
	done

	if	[[ $lc_utf8 ]]
	then	export LC_ALL=$lc_utf8
		typeset -a c=( '' 'A' $'\303\274' $'\342\202\254' )
		integer i w
		typeset o
		if	(( ${#c[2]} == 1 && ${#c[3]} == 1 ))
		then	for i in 1 2 3
			do	for o in n N
				do	for w in 1 2 3
					do	print -nr "${c[w]}" | read -${o}${i} g
						if	[[ $o == N ]] && (( i > 1 ))
						then	e=''
						else	e=${c[w]}
						fi
						[[ $g == "$e" ]] || err_exit "read -${o}${i} failed for '${c[w]}' -- expected '$e', got '$g'"
					done
				done
			done
		fi
	fi

	exit "$Errors"
) &
parallel+=( $! )

# ======

function fun
{
	while  redirect 3>&1
	do	break
	done 2>   /dev/null
	print -u3 good
}
print 'read -r a; print -r -u$1 -- "$a"' > $tmp/mycat
chmod 755 $tmp/mycat
for ((i=3; i < 10; i++))
do
	eval "a=\$(print foo | $tmp/mycat" $i $i'>&1 > /dev/null |cat)' 2> /dev/null
	[[ $a == foo ]] || err_exit "bad file descriptor $i in comsub script"
done
exec 3> /dev/null
[[ $(fun) == good ]] || err_exit 'file 3 closed before subshell completes'
exec 3>&-
print foo > file1
print bar >> file1
if	[[ $(<file1) != $'foo\nbar' ]]
then	err_exit 'append (>>) not working'
fi
set -o noclobber
exec 3<> file1
read -u3 line
exp=foo
if	[[ $line != $exp ]]
then	err_exit "read on <> fd failed -- expected '$exp', got '$line'"
fi
if	( 4> file1 ) 2> /dev/null
then	err_exit 'noclobber not causing exclusive open'
fi
set +o noclobber

FDFS=(
	( dir=/proc/self/fd	semantics='open'	)
	( dir=/proc/$$/fd	semantics='open'	)
	( dir=/dev/fd		semantics='open|dup'	)
	( dir=/dev/fd		semantics='dup'	)
)
for ((fdfs=0; fdfs<${#FDFS[@]}-1; fdfs++))
do	[[ -e ${FDFS[fdfs].dir} ]] && { command : > ${FDFS[fdfs].dir}/1; } 2>/dev/null >&2 && break
done

exec 3<> file1
if	redirect 4< ${FDFS[fdfs].dir}/3
then	read -u3 got
	read -u4 got
	exp='foo|bar'
	case $got in
	foo)	semantics='open' ;;
	bar)	semantics='dup' ;;
	*)	semantics='failed' ;;
	esac
	[[ $semantics == @(${FDFS[fdfs].semantics}) ]] || err_exit "'4< ${FDFS[fdfs].dir}/3' $semantics semantics instead of ${FDFS[fdfs].semantics} -- expected '$exp', got '$got'"
fi

# 2004-11-25 ancient /dev/fd/N redirection bug fix
#
# The comsub output file is always appended to (see sh_subtmpfile()), so a
# redirection to it via a path must not truncate it. This means that the
# second redirection below must not lose the output written before it, even
# where the OS gives 'open' semantics to /dev/fd/N paths.
got=$(
	set +x
	{
		print -n 1
		print -n 2 > ${FDFS[fdfs].dir}/2
		print -n 3
		print -n 4 > ${FDFS[fdfs].dir}/2
	}  2>&1
)
exp='1234'
[[ $got == "$exp" ]] || err_exit "${FDFS[fdfs].dir}/N redirection in comsub loses output -- expected '$exp', got '$got'"

cat > close0 <<\!
exec 0<&-
echo $(./close1)
!
print "echo abc" > close1
chmod +x close0 close1
x=$(./close0)
if	[[ $x != "abc" ]]
then	err_exit "picked up file descriptor zero for opening script file"
fi
cat > close0 <<\!
	for ((i=0; i < 1100; i++))
	do	exec 4< /dev/null
		read -u4
	done
	exit 0
!
./close0 2> /dev/null || err_exit "multiple exec 4< /dev/null can fail"
$SHELL -c '
	trap "rm -f in out" EXIT
	for ((i = 0; i < 1000; i++))
	do	print -r -- "This is a test"
	done > in
	> out
	exec 1<> out
	builtin cat
	print -r -- "$(<in)"
	cmp -s in out'  2> /dev/null
[[ $? == 0 ]] || err_exit 'builtin cat truncates files'
cat >| script <<-\!
print hello
( exec 3<&- 4<&-)
exec 3<&- 4<&-
print world
!
chmod +x script
[[ $( $SHELL ./script) == $'hello\nworld' ]] || err_exit 'closing 3 & 4 causes script to fail'
( exec  > '' ) 2> /dev/null  && err_exit '> "" does not fail'
unset x
( exec > ${x} ) 2> /dev/null && err_exit '> $x, where x null does not fail'
exec <<!
foo
bar
!
( exec 0< /dev/null)
read line
if	[[ $line != foo ]]
then	err_exit 'file descriptor not restored after exec in subshell'
fi
exec 3>&- 4>&-
[[ $( {
	read -r line; print -r -- "$line"
	(
	        read -r line; print -r -- "$line"
	) & wait "$!"
	while	read -r line
	do	print -r -- "$line"
	done
 } << !
line 1
line 2
line 3
!) == $'line 1\nline 2\nline 3' ]] || err_exit 'read error with subshells'
# 2004-05-11 bug fix
cat > $tmp/1 <<- ++EOF++
	script=$tmp/2
	trap "rm -f \$script" EXIT
	exec 9> \$script
	for ((i=3; i<9; i++))
	do	eval "while read -u\$i; do : ; done \$i</dev/null"
		print -u9 "exec \$i< /dev/null"
	done
	for ((i=0; i < 60; i++))
	do	print -u9 -f "%.80c\n"  ' '
	done
	print -u9 'print ok'
	exec 9<&-
	chmod +x \$script
	\$script
++EOF++
chmod +x $tmp/1
[[ $($SHELL  $tmp/1) == ok ]]  || err_exit "parent i/o causes child script to fail"
# 2004-12-20 redirection loss bug fix
cat > $tmp/1 <<- \++EOF++
	function a
	{
		trap 'print ok' EXIT
		: > /dev/null
	}
	a
++EOF++
chmod +x $tmp/1
[[ $($tmp/1) == ok ]] || err_exit "trap on EXIT loses last command redirection"
print > /dev/null {n}> $tmp/1
[[ ! -s $tmp/1 ]] && newio=1
if	[[ $newio && $(print hello | while read -u$n; do print $REPLY; done {n}<&0) != hello ]]
then	err_exit "{n}<&0 not working with for loop"
fi
[[ $({ read -r; read -u3 3<&0; print -- "$REPLY" ;} <<!
hello
world
!) == world ]] || err_exit 'I/O not synchronized with <&'
x="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNSPQRSTUVWXYZ1234567890"
for ((i=0; i < 62; i++))
do	printf "%.39c\n"  ${x:i:1}
done >  $tmp/seek
if	redirect 3<> $tmp/seek
then	[[ $(3<#) -eq 0 ]] || err_exit "not at position 0"
	[[ $(3<# ((EOF))) -eq 40*62 ]] || err_exit "not at end-of-file"
	redirect 3<# ((40*8)) || err_exit "absolute seek fails"
	read -u3
	[[ $REPLY == +(i) ]] || err_exit "expected iiii..., got $REPLY"
	[[ $(3<#) == $(3<# ((CUR)) ) ]] || err_exit '$(3<#)!=$(3<#((CUR)))'
	redirect 3<# ((CUR+80))
	read -u3
	[[ $REPLY == {39}(l) ]] || err_exit "expected lll..., got $REPLY"
	redirect 3<# ((EOF-80))
	read -u3
	[[ $REPLY == +(9) ]] || err_exit "expected 999..., got $REPLY"
	redirect 3># ((80))
	print -u3 -f "%.39c\n"  @
	redirect 3># ((80))
	read -u3
	[[ $REPLY == +(@) ]] || err_exit "expected @@@..., got $REPLY"
	read -u3
	[[ $REPLY == +(d) ]] || err_exit "expected ddd..., got $REPLY"
	redirect 3># ((EOF))
	print -u3 -f "%.39c\n"  ^
	[[ $(3<# ((CUR-0))) -eq 40*63 ]] || err_exit "not at extended end-of-file"
	redirect 3<# ((40*62))
	read -u3
	[[ $REPLY == +(^) ]] || err_exit "expected ddd..., got $REPLY"
	redirect 3<# ((0))
	redirect 3<# *jjjj*
	read -u3
	[[  $REPLY == {39}(j) ]] || err_exit "<# pattern failed"
	[[ $(redirect 3<## *llll*) == {39}(k) ]] || err_exit "<## pattern not saving standard output"
	read -u3
	[[  $REPLY == {39}(l) ]] || err_exit "<## pattern failed to position"
	redirect 3<# *abc*
	read -u3 && err_exit "not found pattern not positioning at eof"

	cat $tmp/seek | read -r <# *WWW*
	[[ $REPLY == *WWWWW* ]] || err_exit '<# not working for pipes'

	# The next test seeks past a 2 GiB boundary, which may fail on 32-bit systems. To prevent
	# a test failure, the long seek test is only run on 64-bit systems.
	# https://github.com/att/ast/commit/a5c692e1bd0d800e3f19be249d3170e69cbe001d
	if [[ $(builtin getconf 2> /dev/null; getconf LONG_BIT 2>&1) == 64 ]]; then
		{ < $tmp/seek <# ((2358336120)) ;} 2> /dev/null || err_exit 'long seek not working'
	fi
else	err_exit "$tmp/seek: cannot open for reading"
fi
redirect 3<&- || 'cannot close 3'
for ((i=0; i < 62; i++))
do	printf "%.39c\n"  ${x:i:1}
done >  $tmp/seek
if	redirect {n}<> $tmp/seek
then	{ redirect {n}<#((EOF)) ;} 2> /dev/null || err_exit '{n}<# not working'
	if	$SHELL -c '{n}</dev/null' 2> /dev/null
	then	[[ $({n}<#) -eq 40*62 ]]  || err_exit '$({n}<#) not working'
	else	err_exit 'not able to parse {n}</dev/null'
	fi
fi

if((!SHOPT_SCRIPTONLY));then
$SHELL -ic '
{
    print -u2  || exit 2
    print -u3  || exit 3
    print -u4  || exit 4
    print -u5  || exit 5
    print -u6  || exit 6
    print -u7  || exit 7
    print -u8  || exit 8
    print -u9  || exit 9
}  3> /dev/null 4> /dev/null 5> /dev/null 6> /dev/null 7> /dev/null 8> /dev/null 9> /dev/null' > /dev/null 2>&1
exitval=$?
(( exitval ))  && err_exit  "print to unit $exitval failed"
fi # !SHOPT_SCRIPTONL~Y

$SHELL -c "{ > $tmp/1 ; date;} >&- 2> /dev/null" > $tmp/2
[[ -s $tmp/1 || -s $tmp/2 ]] && err_exit 'commands with standard output closed produce output'
if ((can_close_stdout)); then
$SHELL -c "$SHELL -c ': 3>&1' 1>&- 2>/dev/null" && err_exit 'closed standard output not passed to child shell'
fi # can_close_stdout
[[ $(cat  <<- \EOF | $SHELL
	do_it_all()
	{
		dd 2>/dev/null  # not a ksh93 builtin
		return $?
	}
	do_it_all ; exit $?
	hello world
EOF) == 'hello world' ]] || err_exit 'invalid readahead on stdin'
$SHELL -c 'exec 3>; /dev/null'  2> /dev/null && err_exit '>; with exec should be an error'
$SHELL -c ': 3>; /dev/null'  2> /dev/null || err_exit '>; not working with at all'
print hello > $tmp/1
$SHELL -c "false >; $tmp/1"
status=$?
(( status == 1 )) || err_exit "unexpected exit status" \
	"(expected 1, got $status)"
exp='hello'
got=$(<$tmp/1)
[[ $got == "$exp" ]] || err_exit '>; not preserving file on failure' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
$SHELL -c "sed -e 's/hello/hello world/' $tmp/1" >; $tmp/1
status=$?
(( status == 0 )) || err_exit "unexpected exit status" \
	"(expected 0, got $status)"
exp='hello world'
got="$(<$tmp/1)"
[[ $got == "$exp" ]] || err_exit '>; not updating file on success' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

$SHELL -c 'exec 3<>; /dev/null'  2> /dev/null && err_exit '<>; with exec should be an error'
$SHELL -c ': 3<>; /dev/null'  2> /dev/null || err_exit '<>; not working with at all'
print $'hello\nworld' > $tmp/1
if	! $SHELL -c "false <>; $tmp/1"  2> /dev/null
then	[[ $(<$tmp/1) == $'hello\nworld' ]] || err_exit '<>; not preserving file on failure'
fi
if	! $SHELL -c "head -1 $tmp/1" <>; $tmp/1  2> /dev/null
then	[[ $(<$tmp/1) == hello ]] || err_exit '<>; not truncating file on success of head'
fi
print $'hello\nworld' > $tmp/1
if	! $SHELL -c head  < $tmp/1 <#((6)) <>; $tmp/1  2> /dev/null
then	[[ $(<$tmp/1) == world ]] || err_exit '<>; not truncating file on success of behead'
fi

file=$tmp/file
(
: disabling xtrace so we can redirect stderr for this test
set +x
redirect 5>$file 2>&5
print -u5 -f 'This is a test\n'
print -u2 OK
)
exp=$'This is a test\nOK'
got=$(< $file)
[[ $got == $exp ]] || err_exit "output garbled when stderr is duped -- expected $(printf %q "$exp"), got $(printf %q "$got")"
print 'hello world' > $file
1<>; $file  1># ((5))
(( $(wc -c < $file) == 5 )) || err_exit "$file was not truncate to 5 bytes"

$SHELL -c "PS4=':2:'
	exec 1> $tmp/21.out 2> $tmp/22.out
	set -x
	printf ':1:A:'
	print \$(:)
	print :1:Z:" 1> $tmp/11.out 2> $tmp/12.out
[[ -s $tmp/11.out ]] && err_exit "standard output leaked past redirection"
[[ -s $tmp/12.out ]] && err_exit "standard error leaked past redirection"
exp=$':1:A:\n:1:Z:'
got=$(<$tmp/21.out)
[[ $exp == "$got" ]] || err_exit "standard output garbled -- expected $(printf %q "$exp"), got $(printf %q "$got")"
exp=$':2:printf :1:A:\n:2::\n:2:print\n:2:print :1:Z:'
got=$(<$tmp/22.out)
[[ $exp == "$got" ]] || err_exit "standard error garbled -- expected $(printf %q "$exp"), got $(printf %q "$got")"

tmp=$tmp $SHELL 2> /dev/null -c 'exec 3<&1 ; exec 1<&- ; exec > $tmp/outfile;print foobar' || err_exit 'exec 1<&- causes failure'
[[ $(<$tmp/outfile) == foobar ]] || err_exit 'outfile does not contain foobar'
[[ $(<$tmp/outfile) == foobar ]] <&- >&- 2>&- || err_exit '$(<file) does not work with stdin, stdout and/or stderr closed'

print hello there world > $tmp/foobar
sed  -e 's/there //' $tmp/foobar  >; $tmp/foobar
[[ $(<$tmp/foobar) == 'hello world' ]] || err_exit '>; redirection not working on simple command'
print hello there world > $tmp/foobar
{ sed  -e 's/there //' $tmp/foobar;print done;} >; $tmp/foobar
[[ $(<$tmp/foobar) == $'hello world\ndone' ]] || err_exit '>; redirection not working for compound command'
print hello there world > $tmp/foobar
$SHELL -c "sed  -e 's/there //' $tmp/foobar  >; $tmp/foobar"
[[ $(<$tmp/foobar) == 'hello world' ]] || err_exit '>; redirection not working with -c on a simple command'

print hello there world > $tmp/foobar
chmod a-w $tmp/foobar
if	[[ ! -w $tmp/foobar ]]
then	(: >; $tmp/foobar) 2> /dev/null && err_exit '>; should fail for a file without write permission'
	[[ $(<$tmp/foobar) == 'hello there world' ]] || err_exit '>; clobbered a read-only file'
fi
chmod u+w $tmp/foobar

binfalse=$(PATH=${DEFPATH:-$(getconf PATH)}; whence -p false)
for	(( i=1; i < 50; i++ ))
do	out=$("$binfalse" 2>/dev/null)
	if	(( $? == 0 ))
	then	err_exit 'wrong error code with redirection'
		break
	fi
done

for i in 1
do	:
done	{n}< /dev/null
[[ -r /dev/fd/$n ]] &&  err_exit "file descriptor n=$n left open after {n}<"

n=$( exec {n}< /dev/null; print -r -- $n)
[[ -r /dev/fd/$n ]] && err_exit "file descriptor n=$n left open after subshell"

# ======
# Truncating a file using <> and >#num
# https://github.com/att/ast/issues/61
# The <>; redirection operator didn't work correctly in -c scripts
# https://github.com/att/ast/issues/9
# https://github.com/ksh93/ksh/issues/278

# the extra '3>&2 3>&-' is to verify it all keeps working with multiple redirections
typeset -A exp=(
	['3>&2 3>&- 1<>;nums >#5']=$'1\n2\n3\n4'
	[': 3>&2 3>&- 1<>;nums >#5']=$'1\n2\n3\n4'
	['{ :; } 3>&2 3>&- 1<>;nums >#5']=$'1\n2\n3\n4'
	['(:) 3>&2 3>&- 1<>;nums >#5']=$'1\n2\n3\n4'
	['while false; do :; done 3>&2 3>&- 1<>;nums >#5']=$'1\n2\n3\n4'
	['until true; do :; done 3>&2 3>&- 1<>;nums >#5']=$'1\n2\n3\n4'
	['if false; then :; fi 3>&2 3>&- 1<>;nums >#5']=$'1\n2\n3\n4'
	['case x in y) :;; esac 3>&2 3>&- 1<>;nums >#5']=$'1\n2\n3\n4'
	['fn() { :; } 3>&2 3>&- 1<>;nums >#5; fn']=$'1\n2\n3\n4'
	['echo x 3>&2 3>&- 1<>;nums']=x
	['{ echo x; } 3>&2 3>&- 1<>;nums']=x
	['(echo x) 3>&2 3>&- 1<>;nums']=x
	['while :; do echo x; break; done 3>&2 3>&- 1<>;nums']=x
	['until ! :; do echo x; break; done 3>&2 3>&- 1<>;nums']=x
	['if :; then echo x; fi 3>&2 3>&- 1<>;nums']=x
	['case x in x) echo x;; esac 3>&2 3>&- 1<>;nums']=x
	['fn() { echo x; } 3>&2 3>&- 1<>;nums; fn']=x
)
nums=$'1\n2\n3\n4\n5\n6\n7\n8\n9\n10'
for script in "${!exp[@]}"
do
	echo "$nums" >nums
	eval "$script"
	got=$(<nums)
	[[ $got == "${exp[$script]}" ]] || err_exit "IOREWRITE: '$script' failed in main shell" \
		"(expected $(printf %q "${exp[$script]}"), got $(printf %q "$got"))"
	echo "$nums" >nums
	eval "( $script )"
	got=$(<nums)
	[[ $got == "${exp[$script]}" ]] || err_exit "IOREWRITE: '$script' failed in subshell" \
		"(expected $(printf %q "${exp[$script]}"), got $(printf %q "$got"))"
	echo "$nums" >nums
	"$SHELL" -c "$script"
	got=$(<nums)
	[[ $got == "${exp[$script]}" ]] || err_exit "IOREWRITE: '$script' failed as -c script" \
		"(expected $(printf %q "${exp[$script]}"), got $(printf %q "$got"))"
	echo "$nums" >nums
	echo "$script" >test.sh
	"$SHELL" test.sh
	got=$(<nums)
	[[ $got == "${exp[$script]}" ]] || err_exit "IOREWRITE: '$script' failed as regular script" \
		"(expected $(printf %q "${exp[$script]}"), got $(printf %q "$got"))"
done
unset exp script

got=$("$SHELL" -c $'trap "echo bye" 0\n{ echo hi; } >/dev/null' 2>&1)
exp=bye
[[ $got == "$exp" ]] || err_exit "redirection in last -c script command persists for trap" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

echo $'trap "echo bye" 0\n{ echo hi; } >/dev/null' >test.sh
got=$("$SHELL" test.sh 2>&1)
exp=bye
[[ $got == "$exp" ]] || err_exit "redirection in last regular script command persists for trap" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Exit behaviour of 'exec', 'command exec', 'redirect' on redirections

actual=$(exec 2>&- 3>&2; echo should not reach)
[[ -z $actual ]] || err_exit "redirection error in 'exec' does not cause exit"
actual=$(command exec 2>&- 3>&2; echo ok)
[[ $actual == ok ]] || err_exit "redirection error in 'command exec' causes exit"
actual=$(redirect 2>&- 3>&2; echo ok)
[[ $actual == ok ]] || err_exit "redirection error in 'redirect' causes exit"

# Test that 'redirect' does not accept non-redir args
expect=$'*: redirect: incorrect syntax: /dev/null/foo\n status = 2'
actual=$( (redirect /dev/null/foo) 2>&1; echo " status = $?" );
[[ $actual == $expect ]] || err_exit 'redirect command accepts non-redirection argument' \
	"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"
actual=$( (redirect /dev/null/foo >$tmp/wrong_redirect) 2>&1; echo " status = $?" )
[[ $actual == $expect ]] || err_exit 'redirect command accepts non-redirection argument along with redirection' \
	"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"
[[ -e $tmp/wrong_redirect ]] && err_exit "redirect command executes redirections before checking arguments"

# ======
# Process substitution

# An output process substitution should work when combined with a redirection.
result=$("$SHELL" -c 'echo ok > >(sed s/ok/good/); wait' 2>&1)
[[ $result == good ]] || err_exit 'process substitution does not work with redirections' \
				"(expected 'good', got $(printf %q "$result"))"

# Process substitution in an interactive shell or profile script shouldn't
# print the process ID of the asynchronous process.
if((!SHOPT_SCRIPTONLY));then
echo 'false >(false)' > "$tmp/procsub-envtest"
result=$(set +x; ENV=$tmp/procsub-envtest "$SHELL" -ic 'true >(true)' 2>&1)
[[ -z $result ]] || err_exit 'interactive shells and/or profile scripts print a PID during process substitution' \
				"(expected '', got $(printf %q "$result"))"
fi # !SHOPT_SCRIPTONLY

# ======
# Out of range file descriptors shouldn't cause 'read -u' to segfault
"$SHELL" -c 'read -u2000000' 2> /dev/null
[[ $? == 1 ]] || err_exit "Large file descriptors cause 'read -u' to crash"

# Separately test numbers outside of the 32-bit limit as well
"$SHELL" -c 'read -u2000000000000' 2> /dev/null
[[ $? == 1 ]] || err_exit "File descriptors larger than the 32-bit limit cause 'read -u' to crash"

# Negative numbers shouldn't segfault either
"$SHELL" -c 'read -u-2000000' 2> /dev/null
[[ $? == 1 ]] || err_exit "Negative file descriptors cause 'read -u' to crash"

# An out of range fd shouldn't segfault with redirections
"$SHELL" -c 'true 9>&20000000000000000000' 2> /dev/null
[[ $? == 1 ]] || err_exit "Out of range file descriptors cause redirections to segfault"

# ======
# A file descriptor opened with 'exec' or 'redirect' leaked out of a subshell.
exec 3>&-  # close FD 3 just in case
(exec 3>"$tmp/fdleak.txt")
{ echo bug >&3; } 2>/dev/null
if	[[ -s "$tmp/fdleak.txt" ]]
then	exec 3>&-
	err_exit "Open file descriptor leaks out of subshell"
fi
# However, it should still survive a shared-state command substitution if it's not 1 (stdout).
redirect 3>&-  # close FD 3 just in case
: ${ redirect 3>"$tmp/fdshared.txt"; }
{ echo good >&3; } 2>/dev/null
if	[[ ! -s "$tmp/fdshared.txt" ]]
then	err_exit "Open file descriptor does not survive shared-state command substitution"
fi
redirect 3>&-

# ======
# On unpatched ksh on macOS, 'read' used to block when reading from a FIFO and there was no final newline.
# Same symptom on NetBSD, different cause: https://github.com/ksh93/ksh/issues/961
if	mkfifo "$tmp/fifo_no_lf"
then	"$SHELL" -c 'print -n foo >$0 & while read f; do :; done <$0' "$tmp/fifo_no_lf" &
	ksh_pid=$!
	# Poll for completion rather than a TERM watchdog with a fixed
	# deadline: under heavy load even starting the nested shell can
	# take several seconds, but a genuine hang still exceeds 20s.
	integer tries=0
	while	kill -0 "$ksh_pid" 2> /dev/null && ((tries++ < 200))
	do	sleep .1
	done
	if	kill -0 "$ksh_pid" 2> /dev/null
	then	kill "$ksh_pid" 2> /dev/null
		wait "$ksh_pid" 2> /dev/null
		err_exit "'read' hangs on EOF without final linefeed when reading from FIFO"
	else	wait "$ksh_pid" 2> /dev/null
	fi
	unset tries ksh_pid
else	warning "mkfifo failed; cannot test reading from FIFO"
fi

# ======
# "&>file" redirection operator, shorthand for ">file 2>&1" (new as of 93u+m; inherited from old SHOPT_BASH)
if	[[ -o ?posix ]] && command set -o posix
then
	# This should print in a background job, then create an empty file, as '>aha1.txt' is a separate command.
	eval '	print -u1 bad1 &>aha1.txt
		print -u2 bad2 &>aha2.txt
	' >/dev/null 2>&1
	[[ -s aha1.txt ]] && err_exit "&> not deactivated in POSIX mode (stdout; got '$(cat aha1.txt)')"
	[[ -s aha2.txt ]] && err_exit "&> not deactivated in POSIX mode (stderr; got '$(cat aha2.txt)')"
	set +o posix
	# This should write the text to the file.
	eval '	print -u1 ok1 &>aha1.txt
		print -u2 ok2 &>aha2.txt
	' >/dev/null 2>&1
	[[ $(< aha1.txt) == ok1 ]] || err_exit '&> does not redirect stdout'
	[[ $(< aha2.txt) == ok2 ]] || err_exit '&> does not redirect stderr'
	# In POSIX mode, file descriptors > 2 should remain open when invoking another program
	(set -o posix; exec 7>ok.txt; "$SHELL" -c 'print ok >&7' 2>/dev/null)
	[[ $(<ok.txt) == ok ]] || err_exit 'File descriptors > 2 not inherited in POSIX mode'
fi
(exec 7>bad.txt; "$SHELL" -c 'print bad >&7' 2>/dev/null)
[[ $(<bad.txt) == '' ]] || err_exit 'File descriptors > 2 inherited without POSIX mode' "(got $actual)"

# ======
# File descriptor leak with process substitution
# https://github.com/ksh93/ksh/issues/67
if	(ulimit -n 18) 2>/dev/null
then	err=$(
		ulimit -n 15 || exit 0
		fdUser() {
			:
		}
		set +x
		for ((i=1; i<10; i++))
		do	fdUser <(:) >(:) || exit
		done 2>&1
	) || err_exit 'Process substitution leaks file descriptors when used as argument to function' \
		"(got $(printf %q "$err"))"

	# File descriptor leak after 'command not found' with process substitution as argument
	exp=127
	expout=$(
		set +x
		PATH=/dev/null
		LINENO=1
		for ((i=1; i<20; i++))
		do	notfound
		done 2>&1
		exit 0
	)
	gotout=$(
		ulimit -n 18 || exit 0
		set +x
		PATH=/dev/null
		LINENO=1
		for ((i=1; i<20; i++))
		do	notfound <(:) >(:)
		done 2>&1
		exit
	)
	got=$?
	((got==exp)) || err_exit "Process substitution leaks file descriptors when used as argument to nonexistent command" \
		"(expected exit status $exp, got status $got)"
	[[ $expout == "$gotout" ]] || err_exit "Process substitution leaks file descriptors when used as argument to nonexistent command" \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$expout") <(print -r -- "$gotout") | sed $'s/^/\t| /')"

	# Same as above, but also test commands executed with command(1)
	gotout=$(
		ulimit -n 18 || exit 0
		set +x
		PATH=/dev/null
		LINENO=1
		for ((i=1; i<20; i++))
		do	command notfound <(:) >(:)
		done 2>&1
		exit
	)
	got=$?
	((got==exp)) || err_exit "Process substitution leaks file descriptors when used as argument to nonexistent command run with command(1)" \
		"(expected exit status $exp, got status $got)"
	[[ $expout == "$gotout" ]] || err_exit "Process substitution leaks file descriptors when used as argument to nonexistent command run with command(1)" \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$expout") <(print -r -- "$gotout") | sed $'s/^/\t| /')"

	# Now test with command -x
	gotout=$(
		ulimit -n 18 || exit 0
		set +x
		PATH=/dev/null
		LINENO=1
		for ((i=1; i<20; i++))
		do	command -x notfound <(:) >(:)
		done 2>&1
		exit
	)
	got=$?
	((got==exp)) || err_exit "Process substitution leaks file descriptors when used as argument to nonexistent command run with 'command -x'" \
		"(expected exit status $exp, got status $got)"
	[[ $expout == "$gotout" ]] || err_exit "Process substitution leaks file descriptors when used as argument to nonexistent command run with 'command -x'" \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$expout") <(print -r -- "$gotout") | sed $'s/^/\t| /')"
else	warning "can't set ulimit; skipping tests for process substitution leaking file descriptors when used as argument"
fi

got=$(command -x cat <(command -x echo foo) 2>&1) || err_exit "process substitution doesn't work with 'command'" \
	"(got $(printf %q "$got"))"

# ======
# A redirection with a null command could crash under certain circumstances (rhbz#1200534)
if((!SHOPT_SCRIPTONLY));then
"$SHELL" -i >/dev/null 2>&1 -c '
	function dlog
	{
		fc -ln -0
	}
	trap dlog DEBUG
	for((i=0;i<1000;i++))
	do	>"$1/rhbz1200534"
	done
	exit
' empty_redir_crash_test "$tmp"
((!(e = $?))) || err_exit 'crash on null-command redirection with DEBUG trap' \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"
fi # !SHOPT_SCRIPTONLY

# ======
# stdout was misdirected if an EXIT/ERR trap handler was defined in a -c script
# https://github.com/att/ast/issues/36
exp=$'exit to stdout\ntrap to stdout'
exp2=$'exit to file\ntrap to file'
got=$(export tmp; "$SHELL" -ec \
'	function log
	{
		echo "$* to stdout"
		echo "$* to file" >> $tmp/ast36_a.test.log
	}
	function test_exit
	{
		log trap
	}
	trap test_exit EXIT
	log exit
')
[[ $got == "$exp" ]] || err_exit 'stdout misdirected to file with EXIT/ERR trap defined (1)' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
[[ $(< $tmp/ast36_a.test.log) == "$exp2" ]] || err_exit 'stdout not correctly redirected to file with EXIT/ERR trap defined (1)' \
	"(expected $(printf %q "$exp2"), wrote $(printf %q "$(< $tmp/ast36_a.test.log)"))"

exp=$'trap to stdout\nexit to stdout'
exp2=$'trap to file\nexit to file'
got=$(export tmp; "$SHELL" -ec \
'	function log
	{
		echo "$* to stdout"
		echo "$* to file" >> $tmp/ast36_b.test.log
	}
	function test_exit
	{
		trap test_exittrap EXIT
		log trap
	}
	function test_exittrap
	{
		log exit
	}
	test_exit
')
[[ $got == "$exp" ]] || err_exit 'stdout misdirected to file with EXIT/ERR trap defined (2)' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
[[ $(< $tmp/ast36_b.test.log) == "$exp2" ]] || err_exit 'stdout not correctly redirected to file with EXIT/ERR trap defined (2)' \
	"(expected $(printf %q "$exp2"), wrote $(printf %q "$(< $tmp/ast36_b.test.log)"))"

# ======
# Redirections of the form {varname}>file stopped working if brace expansion was turned off
((SHOPT_BRACEPAT)) && set +B
(redirect {v}>$tmp/v.out && echo ok >&$v && redirect {v}>&-) 2>/dev/null
((SHOPT_BRACEPAT)) && set -B
[[ -r $tmp/v.out && $(<$tmp/v.out) == ok ]] || err_exit '{varname}>file not working with brace expansion turned off'

# ...and they didn't work in subshells: https://github.com/ksh93/ksh/issues/167
(redirect {v}>$tmp/v.out; echo ok2 >&$v) 2>/dev/null
[[ -r $tmp/v.out && $(<$tmp/v.out) == ok2 ]] || err_exit 'redirect {varname}>file not working in a subshell'

# ======
# Process substitution hang in ksh93v- 2013-10-10 alpha
{
	producer() {
		for ((i = 0; i < 20000; i++ )) do
			print xxxxx${i}xxxxx
		done
	}
	consumer() {
		while read var; do
			print ${var}
		done < ${1}
	}
	consumer <(producer) > /dev/null
} & pid=$!
(sleep 30; kill -HUP $pid) 2> /dev/null &
pid2=$!
wait $pid 2> /dev/null || err_exit "process substitution hangs"
kill $pid2 2> /dev/null

# ======
# Test for looping or lingering process substitution processes
# https://github.com/ksh93/ksh/issues/213
procsub_pid=$(
	ulimit -t unlimited 2>/dev/null  # fork the subshell
	true >(true) <(true) >(true) <(true)
	echo "$!"
)
integer -s i=0
while	kill -0 "$procsub_pid"	# on the Alpine Linux console (no GUI), these take about a second to disappear
do	sleep .1
	((++i > 10)) && break
done 2>/dev/null
unset i
if kill -0 "$procsub_pid" 2>/dev/null; then
	kill -TERM "$procsub_pid" # don't leave around what is effectively a zombie process
	err_exit "process substitutions loop or linger after parent shell finishes"
fi
(true <(true) >(true) <(true) >(true); wait "$!") &
sleep .25
if kill -0 $! 2> /dev/null; then
	kill -TERM $!
	err_exit "process substitutions linger when unused"
fi

# process substitutions should work correctly with delays
procsub_delay()
{
	sleep .1  # a delay >50ms, the current fifo_check delay in xec.c
	cat "$@"
}
exp=$'hi\nthere\nworld'
got=$(procsub_delay <(echo hi) <(echo there) <(echo world))
[[ $got == "$exp" ]] || err_exit "process substitutions passed to function failed" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# process substitutions should work regardless of umask
got=$(umask 777; set +x; { cat <(echo ok); } 2>&1)
[[ $got == ok ]] || err_exit "process substitution failed with umask 777 (got $(printf %q "$got"))"

# ======
# https://github.com/att/ast/issues/1336
# Use the /proc pseudo filesystem on Linux as a convenient way to force a write I/O error.
if [[ -e /proc/self/mem && $(uname) == Linux ]]
then
	actual=$(LC_ALL=C "$SHELL" -c 'echo > /proc/self/mem; echo okay' 2>&1)
	expect='write.*failed.*okay'
	[[ "$actual" =~ $expect ]] || err_exit "I/O failure not handled" \
		"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"
fi

# ======
# Test for BUG_CSUBSTDO: If stdout is closed before running a command substitution,
# redirecting any file descriptor in the command substitution would break stdout
# inside of the command substitution. This only occurred when redirecting any other
# file descriptor inside of the command substitution.
exp='Foo bar'
{ got=$(echo 'Foo bar' 2>/dev/null); } >&-
[[ $got == "$exp" ]] || err_exit "\$(Comsub) with closed stdout doesn't reopen stdout" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
{ got=${ print 'Foo bar' 2>/dev/null; }; } >&-
[[ $got == "$exp" ]] || err_exit "\${ Comsub; } with closed stdout doesn't reopen stdout" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
{ got=`print 'Foo bar' 2>/dev/null`; } >&-
[[ $got == "$exp" ]] || err_exit "\`Comsub\` with closed stdout doesn't reopen stdout" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"


# ======
# In shcomp, process substitution did not work when used as the file name to a redirection.
# https://github.com/ksh93/ksh/issues/165
# Note: avoid testing this in a command substitution, as those are always parsed at runtime,
# meaning shcomp will also include them as literal source text instead of compiling them.
echo ok > >(cat >out1)
wait "$!"  # the procsub is run asynchronously, so wait before reading from the file
cat >out2 < <(case x in x) cat out1;; esac)
[[ $(<out2) == ok ]] || err_exit "process substitution not working as file name to redirection" \
	"(expected 'ok', got $(printf %q "$(<out2)"))"

# ======
# Reading a file through a command substitution
# https://github.com/att/ast/issues/203
TMPF=$tmp/tmpf
echo foo >$TMPF
export TMPF
[[ -n "$($SHELL -c 'echo $(<$TMPF)' <&-)" ]] || err_exit "Closing stdin causes failure when reading file through \$(<)"
[[ -n "$($SHELL -c "$SHELL -c 'echo \$(<$TMPF) >&2' >&-" 2>&1)" ]] || err_exit "Closing stdout causes failure when reading file through \$(<)"
[[ -n "$($SHELL -c 'echo $(<$TMPF)' 2>&-)" ]]  || err_exit "Closing stderr causes failure when reading file through \$(<)"

# ======
# Verify that symlinks are correctly canonicalized as part of a conditional redirection.
# https://github.com/att/ast/issues/492
mkdir -p dir1/dir2
ln -s dir1 s1
cd dir1
ln -s dir2 s2
cd ..
exp=symlinks-resolved
print wrong-answer > dir1/dir2/x
print $exp >; s1/s2/x
got=$(< dir1/dir2/x)
[[ $got == "$exp" ]] || err_exit "symlink in conditional redirect wrong" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# ksh misbehaved when stdout is closed
# https://github.com/ksh93/ksh/issues/314
if ((can_close_stdout)); then
"$SHELL" -c 'pwd; echo "$?" >&2; echo test; echo "$?" > file' >&- 2>stderr
exp='1'
[[ $(<file) == "$exp" ]] || err_exit "ksh misbehaves when stdout is closed (1)" \
	"(expected $(printf %q "$exp"), got $(printf %q "$(<file)"))"
exp=$'pwd: write to -?[0-9]+ failed \\[.*\\]\n1'
[[ $(<stderr) =~ $exp ]] || err_exit "ksh misbehaves when stdout is closed (2)" \
	"(expected match of $(printf %q "$exp"), got $(printf %q "$(<stderr)"))"
for cmd in echo print printf
do	"$cmd" hi >&- && err_exit "'$cmd' does not detect closed stdout (simple redirection)"
	"$SHELL" -c "$cmd hi" >&- && err_exit "'$cmd' does not detect closed stdout (inherited FD)"
done
if	[[ -c /dev/full ]]
then	for cmd in echo print printf
	do	"$cmd" hi >/dev/full 2>/dev/null && err_exit "'$cmd' does not detect disk full (simple redirection)"
		"$SHELL" -c "$cmd hi" >/dev/full 2>/dev/null && err_exit "'$cmd' does not detect disk full (inherited FD)"
	done
fi
fi # can_close_stdout

# ======
# Command substitution hangs, writing infinite zero bytes, when redirecting standard output on a built-in that forks
# https://github.com/ksh93/ksh/issues/416
"$SHELL" -c 'echo "$(ulimit -t unlimited >/dev/null 2>&1; echo "ok $$")"' >out 2>&1 &
pid=$!
(sleep 1; kill -9 "$pid") 2>/dev/null &
if	wait "$pid" 2>/dev/null
then	kill "$!"  # the sleep process
	[[ $(<out) == "ok $pid" ]] || err_exit "comsub fails after fork with stdout redirection" \
		"(expected 'ok $pid', got $(printf %q "$(<out)"))"
else	err_exit "comsub hangs after fork with stdout redirection"
fi

# https://github.com/ksh93/ksh/issues/416#issuecomment-1008866883
exp='line'
"$SHELL" -c 'alias foo=bar; echo $(alias foo >/dev/null; echo "$1")' "$0" "$exp" >out 2>&1 &
pid=$!
(sleep 1; kill -9 "$pid") 2>/dev/null &
if	wait "$pid" 2>/dev/null
then	kill "$!"  # the sleep process
	[[ $(<out) == "$exp" ]] || err_exit "comsub fails after stdout redirection" \
		"(expected '$exp', got '$(<out)')"
else	err_exit "comsub hangs after stdout redirection"
fi

# same bug for compound/block commands: https://github.com/ksh93/ksh/issues/784
exp=$'funA\nA'
"$SHELL" -c '
	BugFunction() {
	  { echo "funA" >&2; } >&2
	  echo A
	}
	Result=$(BugFunction)
	echo $Result
' >out 2>&1 &
pid=$!
(sleep 1; kill -9 "$pid") 2>/dev/null &
if	wait "$pid" 2>/dev/null
then	kill "$!"  # the sleep process
	[[ $(<out) == "$exp" ]] || err_exit "double redirection in command substitution" \
		"(expected $(printf %q "$exp"), got $(printf %q "$(<out)"))"
else	err_exit "double redirection in command substitution causes shell hang"
fi

# ======
# https://github.com/ksh93/ksh/issues/161
got=$(
	set +x
	redirect 2>&1 9>&1
	( { redirect 9>&1; } 6<&2 9<&- )
	echo "test" >&9 # => 9: cannot open [Bad file descriptor]
)
[[ $got == 'test' ]] || err_exit "File descriptor is unexpectedly closed after exec in subshell" \
	"(expected 'test', got $(printf %q "$got"))"
got=$(
	set +x
	exec 2>&1 9>&1
	exec 9>&-
	v=$( { exec 9>&1; } )
	echo "test" >&9
)
exp=': 9: cannot open ['
[[ $got == *"$exp"* ]] || err_exit "issue 161 hypothetical bug 1" \
	"(expected match of *$(printf %q "$exp")*, got $(printf %q "$got"))"
got=$(
	set +x
	exec 2>&1
	openfd() { exec 6>&1; }
	openfd
	echo "test" >&6
)
[[ $got == 'test' ]] || err_exit "issue 161 hypothetical bug 2" \
	"(expected 'test', got $(printf %q "$got"))"
got=$(
	set +x
	exec 4>&1
	foo=${ { redirect 4>&1; } 6<&2 4<&-; }
	echo "test" >&4 # => 4: cannot open [Bad file descriptor]
)
[[ $got == 'test' ]] || err_exit "File descriptor is unexpectedly closed after exec in shared-state command substitution" \
	"(expected 'test', got $(printf %q "$got"))"

# A subshell fork inside a command substitution, while file descriptors are
# locally closed by a redirection, must not hang when the command substitution
# collects its output.
: >"$tmp/issue161.out"
(	exec 3>&1 4>&2
	x=$( (echo A) | ( ulimit -c 0; echo done >/dev/null ) >&4 3>&- 4>&- 5>&- )
	echo test >"$tmp/issue161.out"
) &
test_pid=$!
(sleep 3; kill -s KILL "$test_pid" 2>/dev/null) &	# watchdog to keep a hang from hanging the entire suite
sleep_pid=$!
wait "$test_pid" 2>/dev/null
e=$?
kill "$sleep_pid" 2>/dev/null
if	((e))
then	err_exit "comsub hangs after subshell fork with locally closed file descriptors" \
		"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"))"
elif	[[ $(<"$tmp/issue161.out") != 'test' ]]
then	err_exit "comsub output lost after subshell fork with locally closed file descriptors" \
		"(expected 'test', got $(printf %q "$(<"$tmp/issue161.out")"))"
fi
unset test_pid sleep_pid e

got=$(
	before=${.sh.pid}
	{ :; } 9>&-
	{ :; } 8<&-
	print -r -- "$before ${.sh.pid}"
)
pid1=${got% *}
pid2=${got#* }
[[ $pid1 == "$pid2" ]] || err_exit "closing a file descriptor in a compound command causes a fork" \
	"(expected same .sh.pid, got '$pid1' and '$pid2')"
unset pid1 pid2

# ======
# Test positional parameters in filescan loop
# In 93u+, "$@" wrongly acted like "$*"; fix was backported from 93v- beta
if ((SHOPT_FILESCAN))
then
	echo 'one/two/three' >foo
	got=$(IFS=/; while <foo; do printf '[%s] ' "$REPLY" "$#" "$1" "$2" "$3" "$*" "$@" $* $@; done)
	exp='[one/two/three] [3] [one] [two] [three] [one/two/three] [one] [two] [three] [one] [two] [three] [one] [two] [three] '
	[[ $got == "$exp" ]] || err_exit '$REPLY or positional parameters incorrect in filescan loop' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
fi

# ======
# A process substitution should be valid after a redirection
# https://github.com/ksh93/ksh/issues/418
got=$(set +x; eval ': </dev/null <(true)' 2>&1)
[[ e=$? -eq 0 && -z $got ]] || err_exit "spurious syntax error on process substitution following redirection" \
	"(expected status 0 and '', got status $e and $(printf %q "$got"))"
got=$(set +x; eval ': <&1 <(/dev/null' 2>&1)
exp='*: syntax error at line *: `('\'' unmatched'
[[ $got == $exp ]] || err_exit "': <&1 <(/dev/null' fails to throw a syntax error" \
	"(expected match of $(printf %q "$exp"), got $(printf %q "$got"))"
got=$(set +x; eval '{ :; } <(: wrong)' 2>&1)
exp='*: syntax error at line *: `<(: wrong)'\'' unexpected'
[[ $got == $exp ]] || err_exit "'{ :; } <(: wrong)' throws incorrect syntax error" \
	"(expected match of $(printf %q "$exp"), got $(printf %q "$got"))"
got=$(set +x; eval ': >/dev/null >(true)' 2>&1)
[[ e=$? -eq 0 && -z $got ]] || err_exit "spurious syntax error on process substitution following redirection" \
	"(expected status 0 and '', got status $e and $(printf %q "$got"))"
got=$(set +x; eval ': >&1 >(/dev/null' 2>&1)
exp='*: syntax error at line *: `('\'' unmatched'
[[ $got == $exp ]] || err_exit "': >&1 >(/dev/null' fails to throw a syntax error" \
	"(expected match of $(printf %q "$exp"), got $(printf %q "$got"))"
got=$(set +x; eval '{ :; } >(: wrong)' 2>&1)
exp='*: syntax error at line *: `>(: wrong)'\'' unexpected'
[[ $got == $exp ]] || err_exit "'{ :; } >(: wrong)' throws incorrect syntax error" \
	"(expected match of $(printf %q "$exp"), got $(printf %q "$got"))"
got=$(set +x; ulimit -c 0; eval 'cat >out <(echo OK)' 2>&1; echo ===; cat out)
#             ^^^^^^^^^^^ fork to fail gracefully on 93u+ 2012-08-01
exp=$'===\nOK'
[[ $got == "$exp" ]] || err_exit "process substitution nixes output redirection" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# https://github.com/ksh93/ksh/issues/591
(ulimit -n 2147483648; "$SHELL" --version) >/dev/null 2>&1
let "$? <= 128" || err_exit "crash on huge RLIMIT_NOFILE"
(ulimit -n 8; "$SHELL" --version) >/dev/null 2>&1
let "$? <= 128" || err_exit "crash on tiny RLIMIT_NOFILE"

# ======
got=$(eval ': >>&2' 2>&1)
[[ e=$? -eq 3 && $got == *'syntax error'* ]] || err_exit ">>&2 should be a syntax error (got \$?==$e, $(printf %q "$got"))"
got=$(eval ': <<&2' 2>&1)
[[ e=$? -eq 3 && $got == *'syntax error'* ]] || err_exit "<<&2 should be a syntax error (got \$?==$e, $(printf %q "$got"))"

# ======
got=$(set +x; redirect 2>&1; print 'xyz' | "$SHELL" -c 'read -n2 && print "$REPLY"')
exp=xy
[[ $got == "$exp" ]] || err_exit "read -n2 from pipe fails (expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# https://github.com/att/ast/issues/1093
# Check that I/O errors are detected, even with SIGPIPE ignored
got=$(
	set +x
	{
		(
			trap "" PIPE
			typeset -F3 i
			# allow for buffering: keep trying for up to a second before giving up
			for ((i = SECONDS + 1; SECONDS < i; ))
			do	print hi || { print "$?" >&2; exit; }
			done
		) | true
	} 2>&1
)
exp='1'
[[ $got == "$exp" ]] || err_exit "I/O error not detected (expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# https://github.com/ksh93/ksh/issues/975
# 'print -uFD' output, where FD > 1, was intermittently lost or corrupted when
# a pipeline that writes to standard error runs inside a command substitution
# that also redirects the FD to 1 (standard output). This resulted in two
# output streams simultaneously writing to the same regular file, each using
# their own buffering, which produced indeterminate results. The fix puts the
# shared file descriptor in O_APPEND mode which tells the kernel to append each
# write atomically to the current end of file.
#     The reproducers are inherently racy at the script level as they have two
# streams writing to the same comsub capture file, one buffered via cat(1).
# Therefore only test that each line was written atomically and the result is
# uncorrupted; accept that the second and third lines may appear in any order.
for ((fd=2; fd<=9; fd++))
do	got=$(
		set +x
		eval "{
			{
				print -u$fd foobar
				print abcdefghijk
				print -u$fd bazquux
			} | cat
		} $fd>&1"
	)
	exp=$'foobar\nbazquux\nabcdefghijk'
	exp2=$'foobar\nabcdefghijk\nbazquux'
	[[ $got == "$exp" || $got == "$exp2"  ]] || err_exit "bug 975, print -u$fd" \
		"(expected $(printf %q "$exp") or  $(printf %q "$exp2"), got $(printf %q "$got"))"
done
# same again for shell redirection
for ((fd=2; fd<=9; fd++))
do	got=$(
		set +x
		eval "{
			{
				print >&$fd foobar
				print abcdefghijk
				print >&$fd bazquux
			} | cat
		} $fd>&1"
	)
	exp=$'foobar\nbazquux\nabcdefghijk'
	exp2=$'foobar\nabcdefghijk\nbazquux'
	[[ $got == "$exp" || $got == "$exp2"  ]] || err_exit "bug 975, print >&$fd" \
		"(expected $(printf %q "$exp") or  $(printf %q "$exp2"), got $(printf %q "$got"))"
done

# Stress test for this race condition
fails=0
typeset -i i fails n=200
exp=$'start\nend1\nend2\nend3'
for ((i=0; i<n; i++))
do	exp+=$'\nabcdefghijk'
done  # omit final \n to match comsub's stripping of final newline
explen=${#exp}
for ((i=0; i<n; i++))
do
	got=$(
		{
			{
				print -u8 start
				# i can be reused safely in the subshell
				for ((i=0; i<200; i++))
				do	print abcdefghijk
				done
				print >&7 end1
				print -u8 end2
				print >&9 end3
			} | cat
		} 7>&1 8>&1 9>&1
	)
	# The reproducer is inherently racy at the script level as it has four streams writing
	# to the same comsub capture file, one buffered via cat(1). The end* lines will usually
	# appear before any of the 'abcdefghijk' lines, but may intermittently appear anywhere
	# else. This test only checks that no data loss occurs and that each individual line is
	# written atomically, i.e., without being corrupted or lost. Therefore, only check the
	# length, the beginning ('start'), and the presence of intact end{1,2,3} anywhere.
	[[ ${#got} -eq $explen && $got == $'start\n'* && $got$'\n' == *$'\nend1\n'*
	   && $got$'\n' == *$'\nend2\n'* && $got$'\n' == *$'\nend3\n'* ]] || ((fails++))
done
((fails == 0)) || err_exit "bug 975 stress test: $fails/$n iterations produced wrong output"
unset i fails n explen

# Redirecting to a path that refers to the comsub output file (such as
# /dev/stderr, a symlink to /proc/self/fd/2) used to truncate that file, which
# lost all output that had already been written to it. It is now appended to.
typeset -i i failed=0
exp=$'foobar\nfoobar\nabcdefghijk'
exp2=$'foobar\nabcdefghijk\nfoobar'
for ((i=0; i<20; i++))
do	got=$(
		set +x
		{
			{
				print foobar > ${FDFS[fdfs].dir}/2
				print abcdefghijk
				print foobar > ${FDFS[fdfs].dir}/2
			} | cat
		} 2>&1
	)
	[[ $got == "$exp" || $got == "$exp2" ]] || ((failed++))
done
((failed == 0)) || err_exit "bug 975, redirect to ${FDFS[fdfs].dir}/N in comsub" \
	"lost output in $failed/20 iterations"
# without a pipe, the output order is fixed
unset failed
got=$(
	set +x
	{
		print foobar > ${FDFS[fdfs].dir}/2
		print abcdefghijk
		print foobar > ${FDFS[fdfs].dir}/2
	} 2>&1
)
exp=$'foobar\nabcdefghijk\nfoobar'
[[ $got == "$exp" ]] || err_exit "bug 975, redirect to ${FDFS[fdfs].dir}/N in comsub" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
# the comsub output file is not a user file: no noclobber error for it
got=$(set -C +x; { print -n ok > ${FDFS[fdfs].dir}/2; } 2>&1)
exp=ok
[[ $got == "$exp" ]] || err_exit "bug 975, redirect to ${FDFS[fdfs].dir}/N with noclobber" \
	"(expected '$exp', got '$got')"
unset i

# ======
# The <#pattern redirection must not make the shell lose the matching line from standard input
if	mkfifo "$tmp/fifo_patredir" 2> /dev/null
then	printf 'first line\nsecond line\nthird line\n' > $tmp/fifo_patredir &
	exp='first line'
	got=$($SHELL -c '<# first*; read -r; print -r -- "$REPLY"' < $tmp/fifo_patredir)
	wait "$!"
	[[ $got == "$exp" ]] || err_exit '<#pattern on a pipe loses the matching line' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
	rm -f $tmp/fifo_patredir &
else	warning "mkfifo failed; cannot test <# with read builtin via FIFO"
fi

# ======
# The <#pattern redirection must let a non-shell command see the matching line and the
# rest of the input. A pipe cannot be rewound, so the shell must read ahead and pass the
# data that it read on to the command; before, that data was lost to external commands.
exp=$'second line\nthird line'
got=$(printf 'first line\nsecond line\nthird line\n' | sed -n p <# second*)
[[ $got == "$exp" ]] || err_exit 'the <#pattern redirection loses input for external commands' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# Also check that input beyond the shell's own read buffer is passed on correctly.
exp=2000
got=$(awk 'BEGIN { for(i=1;i<=2000;i++) print i; }' | sed -n '$p' <# 1999)
[[ $got == "$exp" ]] || err_exit 'the <#pattern redirection loses input for external commands' \
	"(expected $exp, got $(printf %q "$got"))"

# <#pattern in a non-final pipeline component with an external command
got=$(print $'1\n2\n3\n4\n5\n6\n7\n8\n9\n10' | command -x cat <#5 | head)
exp=$'5\n6\n7\n8\n9\n10'
[[ $got == "$exp" ]] || err_exit '<#pattern in non-final pipeline component' \
        "(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# Same, but with input beyond the shell's read buffer, which the shell must read
# ahead and pass on to the external command without losing any of it.
got=$(awk 'BEGIN { for(i=1;i<=100;i++) print i; }' | command -x cat <#50 | head -1)
[[ $got == 50 ]] || err_exit '<#pattern in non-final pipeline component loses input' \
        "(expected 50, got $(printf %q "$got"))"

# The same must work on an input pipe that never ends: the shell must not wait
# for the input to end (which would hang).
got=$(while :; do print no; done | command -x cat <#n? | head -1)
[[ $got == no ]] || err_exit '<#pattern hangs on an input pipe that never ends' \
        "(expected no, got $(printf %q "$got"))"

# Skipping over a lot of input must not lose data, nor keep the skipped data
# buffered (which could fill up the file system).
got=$({ awk 'BEGIN { for(i=1;i<=400000;i++) print i; }' | command -x cat <#399999 | tail -1; } 5>/dev/null)
[[ $got == 400000 ]] || err_exit '<#pattern loses input when skipping a long way' \
        "(expected 400000, got $(printf %q "$got"))"

# Input that a shell built-in has already read must not be passed on to a
# non-shell command again. The shell reads ahead to find a <#pattern match, so
# it has to keep track of how much of that read-ahead the built-in consumed.
exp=$'x=b\nc\nd'
got=$(printf 'a\nb\nc\nd\n' | { <#b; read -r x; print -r -- "x=$x"; command -x cat; })
[[ $got == "$exp" ]] || err_exit 'input read by a built-in is passed on to a non-shell command again' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# The same when the input continues beyond what the shell has read ahead.
got=$(awk 'BEGIN { for(i=1;i<=10000;i++) print i; }' | { <#5000; read -r x; print -r -- "x=$x"; command -x cat; })
[[ $got == $'x=5000\n5001\n'* ]] || err_exit 'input read by a built-in is passed on to a non-shell command again' \
	"(got $(printf %q "${got:0:80}")$( ((${#got} > 80)) && print -n '...' ))"
n=$(print -r -- "$got" | wc -l)
((n == 5001)) || err_exit 'input read by a built-in is passed on to a non-shell command again' \
	"(expected 5001 lines, got $n)"
unset n

# A matching record that is longer than the shell's read buffer must be passed on
# as a whole, also after a built-in has read part of the read-ahead.
long=xxxxxxxxxx # length==10
while	((${#long} < 10000))
do	long+=$long
done
long=${long:0:10000}
got=$(printf 'DISCARD LINE ONE\nDISCARD LINE TWO\n%s\nend\nmore\n' "$long" \
	| { <#x*; read -r x; print -r -- "${#x}"; command -x cat; })
unset long
exp=$'10000\nend\nmore'
[[ $got == "$exp" ]] || err_exit 'a matching record longer than the read buffer is not passed on correctly' \
	"(expected $(printf %q "$exp"), got $(printf %q "${got:0:80}")$( ((${#got} > 80)) && print -n '...' ))"

# On seekable input, a record longer than the shell's read buffer before
# the matching record must not stop the <#pattern search at the end of
# the first bufferful.
long=xxxxxxxxxx # length==10
while	((${#long} < 1000000))
do	long+=$long
done
long=${long:0:1000000}
printf '%s\nTARGET\nafter\n' "$long" >"$tmp/bigpat.txt"
unset long
got=$("$SHELL" -c 'cat <#TARGET' <"$tmp/bigpat.txt")
exp=$'TARGET\nafter'
[[ $got == "$exp" ]] || err_exit 'seekable <#pattern search stops in the middle of a long record' \
	"(expected $(printf %q "$exp"), got $(printf %q "${got:0:80}")$( ((${#got} > 80)) && print -n '...' ))"
rm -f "$tmp/bigpat.txt"

# ======
# A standard error redirection associated directly with a command must not redirect the shell's status message for a
# child process terminated by a signal, whereas a standard error redirection on an enclosing compound command must do.
{ got=$( "$SHELL" -c 'kill -s KILL "$$"' 2>&1 ); } 2>/dev/null
[[ -z $got ]] || err_exit 'signal message erroneously captured by command substitution' \
	"(got $(printf %q "$got"))"
got=$( { "$SHELL" -c 'kill -s KILL "$$"'; } 2>&1 )
[[ -n $got ]] || err_exit 'signal message not captured by redirected compound command'
{ "$SHELL" -c 'kill -s KILL "$$"' 2>signalled1.out; } 2>enclosed1.out
[[ -s signalled1.out ]] && err_exit 'signal message erroneously redirected by 2>file' \
	"(got $(printf %q "$(<signalled1.out)"))"
[[ -s enclosed1.out ]] || err_exit 'signal message not redirected by compound command (1)'
{ "$SHELL" -c 'kill -s KILL "$$"' 2>;signalled2.out; } 2>enclosed2.out
[[ -e signalled2.out ]] && err_exit 'signal message erroneously redirected by 2>;file' \
	"(got $(printf %q "$(<signalled2.out)"))"
[[ -s enclosed2.out ]] || err_exit 'signal message not redirected by compound command (2)'
# A successful <>; redirection to a target that is not a regular file uses the
# Empty placeholder as the temporary file name. Its final truncate must not be
# applied to the shell's own standard error, which may be a regular file.
print 'PRISTINE' >err.trunc
"$SHELL" -c 'exec 2<>err.trunc; command -x cat </dev/null 2<>;/dev/null'
[[ $(<err.trunc) == PRISTINE ]] || err_exit 'successful <>; redirection truncated standard error file' \
	"(got $(printf %q "$(<err.trunc)"))"

# ======
# Filescan loops shouldn't leak file descriptors.
# https://github.com/ksh93/ksh/pull/1071
if	((SHOPT_FILESCAN))
then	unset i
	exp=0
	file=$tmp/filescan.txt
	script=$tmp/filescan_script.ksh
	cat > "$script" <<-!
	echo $'foo\nbar\nbaz' > "$file"
	for ((i=0; i<20; i++))
	do	while < "$file"
		do	:
		done
	done
	ulimit -n 15 || exit 0
	(cd /; cd "$tmp")  # Trigger bug
	exit \$?
	!
	gotout=$(set +x; "$SHELL" "$script" 2>&1)
	got=$?
	((got==exp)) || err_exit "SHOPT_FILESCAN leaks file descriptors when using regular files" \
		"(got \$?==$got, $(printf %q "$gotout"))"

	gotout=$(
		set +x
		redirect 2>&1
		ulimit -n 15 || exit 0
		for ((i=0; i<20; i++))
		do	while < <(echo 'good')
			do	:
			done
		done
	)
	got=$?
	((got==exp)) || err_exit "SHOPT_FILESCAN leaks file descriptors when using process substitutions" \
		"(got \$?==$got, $(printf %q "$gotout"))"
fi

# ======
# A process substitution must be part of its word, like command substitution
# https://github.com/ksh93/ksh/issues/215
got=$(set -- foo<(print x)bar; print -r -- "$#" "$@")
[[ $got == '1 foo'*'bar' ]] || err_exit 'process substitution after text split into separate arguments' \
	"(got $(printf %q "$got"))"
got=$(set -- --file=<(print x); print -r -- "$#" "$@")
[[ $got == '1 --file='* ]] || err_exit 'process substitution as long option value split into separate arguments' \
	"(got $(printf %q "$got"))"
got=$(set -- <(print x)bar; print -r -- "$#" "$@")
[[ $got == '1 /'*'bar' ]] || err_exit 'process substitution before text split into separate arguments' \
	"(got $(printf %q "$got"))"

# Process substitutions must be re-expanded on every loop iteration, not
# cached as loop invariants
got=$(for ((i=1; i<3; i++)); do cat <(echo "$i") || exit 1; done)
[[ $got == $'1\n2' ]] || err_exit 'process substitution not re-expanded in for loop' \
	"(got $(printf %q "$got"))"
got=$(i=0; while ((i++ < 2)); do cat <(echo "$i"); done)
[[ $got == $'1\n2' ]] || err_exit 'process substitution not re-expanded in while loop' \
	"(got $(printf %q "$got"))"
got=$(i=0; until ((i++ >= 2)); do cat <(echo "$i"); done)
[[ $got == $'1\n2' ]] || err_exit 'process substitution not re-expanded in until loop' \
	"(got $(printf %q "$got"))"
got=$(for ((i=1; i<3; i++)); do for ((j=1; j<3; j++)); do cat <(echo "$i$j"); done; done)
[[ $got == $'11\n12\n21\n22' ]] || err_exit 'process substitution not re-expanded in nested loop' \
	"(got $(printf %q "$got"))"
got=$(for ((i=1; i<3; i++)); do cat <(echo "a$i") <(echo "b$i"); done)
[[ $got == $'a1\nb1\na2\nb2' ]] || err_exit 'multiple process substitutions not re-expanded in loop' \
	"(got $(printf %q "$got"))"
process_sub_loop_fn() { cat <(echo "$1"); }
got=$(for i in a b c; do process_sub_loop_fn "$i"; done)
unset -f process_sub_loop_fn
[[ $got == $'a\nb\nc' ]] || err_exit 'process substitution not re-expanded in function called from loop' \
	"(got $(printf %q "$got"))"
got=$(for ((i=1; i<3; i++)); do cat < <(echo "r$i"); done)
[[ $got == $'r1\nr2' ]] || err_exit 'redirection process substitution not re-expanded in loop' \
	"(got $(printf %q "$got"))"
got=$(for ((i=1; i<3; i++)); do exec 3< <(echo "e$i"); cat <&3; exec 3<&-; done)
[[ $got == $'e1\ne2' ]] || err_exit 'exec process substitution not re-expanded in loop' \
	"(got $(printf %q "$got"))"
got=$(for ((i=1; i<3; i++)); do print -r -- "$(cat <(echo "n$i"))"; done)
[[ $got == $'n1\nn2' ]] || err_exit 'process substitution in command substitution not re-expanded in loop' \
	"(got $(printf %q "$got"))"
out=$tmp/procsub-loop.out
for ((i=1; i<4; i++)); do print "$i" > >(cat >> "$out"); done
wait
got=$(sort "$out")
[[ $got == $'1\n2\n3' ]] || err_exit 'output process substitution not re-expanded in loop' \
	"(got $(printf %q "$got"))"

# ======
# A trapped signal must interrupt 'read -n' from a slow pipe promptly,
# rather than being deferred until input arrives
if	mkfifo "$tmp/fifo_readn_trap" 2> /dev/null
then	got=$(
		trap 'print trapped' USR1
		{ sleep .2; kill -USR1 "${.sh.ppid}"; sleep 2; print -n x; } > "$tmp/fifo_readn_trap" &
		read -n1 c < "$tmp/fifo_readn_trap"
		print "status=$? c=$c"
	)
	if	[[ $got == $'trapped\nstatus='*' c=' ]]
	then	typeset st
		st=${got%%' c='*}
		st=${st##*=}
		((st > 128)) || err_exit "'read -n' interrupted by trapped signal returned wrong status" \
			"(expected status >128, got $st)"
	else	err_exit "'read -n' not interrupted by trapped signal" \
			"(expected trapped signal before input, got $(printf %q "$got"))"
	fi
	unset st
else	warning "mkfifo failed; cannot test 'read -n' trap interruption"
fi

# ====== ADD NEW TESTS ABOVE THIS LINE ======
# check tests run in parallel (see top)
for pid in "${parallel[@]}"
do	wait "$pid" || ((Errors += $?))
done

# ======
END_TESTS
