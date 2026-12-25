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
#            Johnothan King <johnothanking@protonmail.com>             #
#                  Martijn Dekker <martijn@inlv.org>                   #
#                                                                      #
########################################################################

. "${SHTESTS_COMMON:-${0%/*}/_common}"
SETUP_TESTS

function fun
{
	integer i
	unset xxx
	for i in 0 1
	do	xxx[$i]=$i
	done
}

set -A x zero one two three four 'five six'
if	[[ $x != zero ]]
then	err_exit '$x is not element 0'
fi
if	[[ ${x[0]} != zero ]]
then	err_exit '${x[0] is not element 0'
fi
if	(( ${#x[0]} != 4 ))
then	err_exit "length of ${x[0]} is not 4"
fi
if	(( ${#x[@]} != 6  ))
then	err_exit 'number of elements of x is not 6'
fi
if	[[ ${x[2]} != two  ]]
then	err_exit ' element two is not 2'
fi
if	[[ ${x[@]:2:1} != two  ]]
then	err_exit ' ${x[@]:2:1} is not two'
fi
set -A y -- ${x[*]}
if	[[ $y != zero ]]
then	err_exit '$x is not element 0'
fi
if	[[ ${y[0]} != zero ]]
then	err_exit '${y[0] is not element 0'
fi
if	(( ${#y[@]} != 7  ))
then	err_exit 'number of elements of y is not 7'
fi
if	[[ ${y[2]} != two  ]]
then	err_exit ' element two is not 2'
fi
set +A y nine ten
if	[[ ${y[2]} != two  ]]
then	err_exit ' element two is not 2'
fi
if	[[ ${y[0]} != nine ]]
then	err_exit '${y[0] is not nine'
fi
unset y[4]
if	(( ${#y[@]} != 6  ))
then	err_exit 'number of elements of y is not 6'
fi
if	(( ${#y[4]} != 0  ))
then	err_exit 'string length of unset element is not 0'
fi
unset foo
if	(( ${#foo[@]} != 0  ))
then	err_exit 'number of elements of unset variable foo is not 0'
fi
foo=''
if	(( ${#foo[0]} != 0  ))
then	err_exit 'string length of null element is not 0'
fi
if	(( ${#foo[@]} != 1  ))
then	err_exit 'number of elements of null variable foo is not 1'
fi
unset foo
foo[0]=foo
foo[3]=bar
unset foo[0]
unset foo[3]
if	(( ${#foo[@]} != 0  ))
then	err_exit 'number of elements of left in variable foo is not 0'
fi
unset foo
foo[3]=bar
foo[0]=foo
unset foo[3]
unset foo[0]
if	(( ${#foo[@]} != 0  ))
then	err_exit 'number of elements of left in variable foo again is not 0'
fi
fun
if	(( ${#xxx[@]} != 2  ))
then	err_exit 'number of elements of left in variable xxx is not 2'
fi
fun
if	(( ${#xxx[@]} != 2  ))
then	err_exit 'number of elements of left in variable xxx again is not 2'
fi
set -A foo -- "${x[@]}"
if	(( ${#foo[@]} != 6  ))
then	err_exit 'number of elements of foo is not 6'
fi
if	(( ${#PWD[@]} != 1  ))
then	err_exit 'number of elements of PWD is not 1'
fi
unset x
x[2]=foo x[4]=bar
if	(( ${#x[@]} != 2  ))
then	err_exit 'number of elements of x is not 2'
fi
s[1]=1 c[1]=foo
if	[[ ${c[s[1]]} != foo ]]
then	err_exit 'c[1]=foo s[1]=1; ${c[s[1]]} != foo'
fi
unset s
typeset -Ai s
y=* z=[
s[$y]=1
s[$z]=2
if	(( ${#s[@]} != 2  ))
then	err_exit 'number of elements of s is not 2'
fi
(( s[$z] = s[$z] + ${s[$y]} ))
if	[[ ${s[$z]} != 3  ]]
then	err_exit '[[ ${s[$z]} != 3  ]]'
fi
if	(( s[$z] != 3 ))
then	err_exit '(( s[$z] != 3 ))'
fi
(( s[$y] = s[$y] + ${s[$z]} ))
if	[[ ${s[$y]} != 4  ]]
then	err_exit '[[ ${s[$y]} != 4  ]]'
fi
if	(( s[$y] != 4 ))
then	err_exit '(( s[$y] != 4 ))'
fi
set -A y 2 4 6
typeset -i y
z=${y[@]}
typeset -R12 y
typeset -i y
if	[[ ${y[@]} != "$z" ]]
then	err_exit 'error in array conversion from int to R12'
fi
if	(( ${#y[@]} != 3  ))
then	err_exit 'error in count of array conversion from int to R12'
fi
unset abcdefg
:  ${abcdefg[1]}
set | grep '^abcdefg$' >/dev/null && err_exit 'empty array variable in set list'
unset x y
x=1
typeset -i y[$x]=4
if	[[ ${y[1]} != 4 ]]
then	err_exit 'arithmetic expressions in typeset not working'
fi
unset foo
typeset foo=bar
typeset -a foo
if	[[ ${foo[0]} != bar ]]
then	err_exit 'initial value not preserved when typecast to indexed array'
fi
unset foo
typeset foo=bar
typeset -A foo
if	[[ ${foo[0]} != bar ]]
then	err_exit 'initial value not preserved when typecast to associative'
fi
unset foo
foo=(one two)
typeset -A foo
foo[two]=3
if	[[ ${#foo[*]} != 3 ]]
then	err_exit 'conversion of indexed to associative array failed'
fi
set a b c d e f g h i j k l m
if	[[ ${#} != 13 ]]
then	err_exit '${#} not 13'
fi
unset xxx
xxx=foo
if	[[ ${!xxx[@]} != 0 ]]
then	err_exit '${!xxx[@]} for scalar not 0'
fi
if	[[ ${11} != k ]]
then	err_exit '${11} not working'
fi
if	[[ ${@:4:1} != d ]]
then	err_exit '${@:4:1} not working'
fi
foovar1=abc
foovar2=def
if	[[ ${!foovar@} != +(foovar[[:alnum:]]?([ ])) ]]
then	err_exit '${!foovar@} does not expand correctly'
fi
if	[[ ${!foovar1} != foovar1 ]]
then	err_exit '${!foovar1} != foovar1'
fi
unset xxx
: ${xxx[3]}
if	[[ ${!xxx[@]} ]]
then	err_exit '${!xxx[@]} should be null'
fi
integer i=0
[[ -o xtrace ]] && was_xtrace=1 || was_xtrace=0
{
	set -x
	xxx[++i]=1
	((!was_xtrace)) && set +x
} 2> /dev/null
if	(( i != 1))
then	err_exit "execution trace side effects with array subscripts (expected '1', got '$i')"
fi
unset list
: $(set -A list foo bar)
if	(( ${#list[@]} != 0))
then	err_exit '$(set -A list ...) leaves side effects'
fi
unset list
list= (foo bar bam)
( set -A list one two three four)
if	[[ ${list[1]} != bar ]]
then	err_exit 'array not restored after subshell'
fi
XPATH=/bin:/usr/bin:/usr/ucb:/usr/local/bin:.:/sbin:/usr/sbin
xpath=( $( IFS=: ; echo $XPATH ) )
if	[[ $(print -r  "${xpath[@]##*/}") != 'bin bin ucb bin . sbin sbin' ]]
then	err_exit '${xpath[@]##*/} not applied to each element'
fi
foo=( zero one '' three four '' six)
integer n=-1
if	[[ ${foo[@]:n} != six ]]
then	err_exit 'array offset of -1 not working'
fi
if	[[ ${foo[@]: -3:1} != four ]]
then	err_exit 'array offset of -3:1 not working'
fi
$SHELL -c 'x=(if then else fi)' 2> /dev/null  || err_exit 'reserved words in x=() assignment not working'
unset foo
foo=one
foo=( $foo two)
if	[[ ${#foo[@]} != 2 ]]
then	err_exit 'array getting unset before right hand side evaluation'
fi
foo=(143 3643 38732)
export foo
typeset -i foo
if	[[ $($SHELL -c 'print $foo') != 143 ]]
then	err_exit 'exporting indexed array not exporting 0-th element'
fi
( $SHELL   -c '
	unset foo
	typeset -A foo=([0]=143 [1]=3643 [2]=38732)
	export foo
	typeset -i foo
	[[ $($SHELL -c "print $foo") == 143 ]]'
) 2> /dev/null ||
		err_exit 'exporting associative array not exporting 0-th element'
unset foo
typeset -A foo
foo[$((10))]=ok 2> /dev/null || err_exit 'arithmetic expression as subscript not working'
unset foo
typeset -A foo
integer foo=0
[[ $foo == 0 ]] || err_exit 'zero element of associative array not being set'
unset foo
typeset -A foo=( [two]=1)
for i in one three four five
do	: ${foo[$i]}
done
if	[[ ${!foo[@]} != two ]]
then	err_exit 'error in subscript names'
fi
unset x
x=( 1 2 3)
(x[1]=8)
[[ ${x[1]} == 2 ]] || err_exit 'indexed array produce side effects in subshells'
x=( 1 2 3)
(
	x+=(8)
	[[ ${#x[@]} == 4 ]] || err_exit 'indexed array append in subshell error'
)
[[ ${#x[@]} == 3 ]] || err_exit 'indexed array append in subshell effects parent'
x=( [one]=1 [two]=2 [three]=3)
(x[two]=8)
[[ ${x[two]} == 2 ]] || err_exit 'associative array produce side effects in subshells'
unset x
x=( [one]=1 [two]=2 [three]=3)
(
	x+=( [four]=4 )
	[[ ${#x[@]} == 4 ]] || err_exit 'associative array append in subshell error'
)
[[ ${#x[@]} == 3 ]] || err_exit 'associative array append in subshell effects parent'
unset x
integer i
for ((i=0; i < 40; i++))
do	x[i]=$i
done
[[  ${#x[@]} == 40 ]] || err_exit 'indexed arrays losing values'
[[ $( ($SHELL -c 'typeset -A var; (IFS=: ; set -A var a:b:c ;print ${var[@]});:' )2>/dev/null) == 'a b c' ]] || err_exit 'change associative to index failed'
unset foo
[[ $(foo=good
for ((i=0; i < 2; i++))
do	[[ ${foo[i]} ]] && print ok
done) == ok ]] || err_exit 'invalid optimization for subscripted variables'
(
x=([foo]=bar)
set +A x bam
) 2> /dev/null && err_exit 'set +A with associative array should be an error'
unset bam foo
foo=0
typeset -A bam
unset bam[foo]
bam[foo]=value
[[ $bam == value ]] && err_exit 'unset associative array element error'
: only first element of an array can be exported
unset bam
print 'print ${var[0]} ${var[1]}' > $tmp/script
chmod +x $tmp/script
[[ $($SHELL -c "var=(foo bar);export var;$tmp/script") == foo ]] || err_exit 'export array not exporting just first element'

unset foo
set --allexport
foo=one
foo[1]=two
foo[0]=three
[[ $foo == three ]] || err_exit '--allexport not working with arrays'
set --noallexport
unset foo

cat > $tmp/script <<- \!
	typeset -A foo
	print foo${foo[abc]}
!
[[ $($SHELL -c "typeset -A foo;$tmp/script")  == foo ]] 2> /dev/null || err_exit 'empty associative arrays not being cleared correctly before scripts'
[[ $($SHELL -c "typeset -A foo;foo[abc]=abc;$tmp/script") == foo ]] 2> /dev/null || err_exit 'associative arrays not being cleared correctly before scripts'
unset foo
foo=(one two)
[[ ${foo[@]:1} == two ]] || err_exit '${foo[@]:1} == two'
[[ ! ${foo[@]:2} ]] || err_exit '${foo[@]:2} not null'
unset foo
foo=one
[[ ! ${foo[@]:1} ]] || err_exit '${foo[@]:1} not null'
function EMPTY
{
	typeset i
	typeset -n ARRAY=$1
	for i in ${!ARRAY[@]}
	do	unset ARRAY[$i]
	done
}
unset foo
typeset -A foo
foo[bar]=bam
foo[x]=y
EMPTY foo
[[ $(typeset | grep foo$) == *associative* ]] || err_exit 'array lost associative attribute'
[[ ! ${foo[@]}  ]] || err_exit 'array not empty'
[[ ! ${!foo[@]}  ]] || err_exit 'array names not empty'
unset foo
foo=bar
set -- "${foo[@]:1}"
(( $# == 0 )) || err_exit '${foo[@]:1} should not have any values'
unset bar
exp=4
: ${_foo[bar=4]}
(( bar == 4 )) || err_exit "subscript of unset variable not evaluated -- expected '4', got '$got'"
unset bar
: ${_foo[bar=$exp]}
(( bar == $exp )) || err_exit "subscript of unset variable not evaluated -- expected '$exp', got '$got'"
unset foo bar
foo[5]=4
bar[4]=3
bar[0]=foo
foo[0]=bam
foo[4]=5
[[ ${!foo[2+2]} == 'foo[4]' ]] || err_exit '${!var[sub]} should be var[sub]'
[[ ${bar[${foo[5]}]} == 3 ]] || err_exit  'array subscript cannot be an array instance'
[[ $bar[4] == 3 ]] || err_exit '$bar[x] != ${bar[x]} inside [[ ]]'
(( $bar[4] == 3  )) || err_exit '$bar[x] != ${bar[x]} inside (( ))'
[[ $bar[$foo[5]] == 3 ]]  || err_exit '$bar[foo[x]] != ${bar[foo[x]]} inside [[ ]]'
(( $bar[$foo[5]] == 3  )) || err_exit '$bar[foo[x]] != ${bar[foo[x]]} inside (( ))'
x=$bar[4]
[[ $x == 4 ]] && err_exit '$bar[4] should not be an array in an assignment'
x=${bar[$foo[5]]}
(( $x == 3 )) || err_exit '${bar[$foo[sub]]} not working'
[[ $($SHELL  <<- \++EOF+++
	typeset -i test_variable=0
	typeset -A test_array
	test_array[1]=100
	read test_array[2] <<-!
	2
	!
	read test_array[3] <<-!
	3
	!
	test_array[3]=4
	print "val=${test_array[3]}"
++EOF+++
) == val=4 ]] 2> /dev/null || err_exit 'after reading array[j] and assign array[j] fails'
[[ $($SHELL <<- \+++EOF+++
	pastebin=( typeset -a form)
	pastebin.form+=( name="name"   data="clueless" )
	print -r -- ${pastebin.form[0].name}
+++EOF+++
) == name ]] 2> /dev/null ||  err_exit 'indexed array in compound variable not working'
unset foo bar
: ${foo[bar=2]}
[[ $bar == 2 ]] || err_exit 'subscript not evaluated for unset variable'
unset foo bar
bar=1
typeset -a foo=([1]=ok [2]=no)
[[ $foo[bar] == ok ]] || err_exit 'typeset -a not working for simple assignment'
unset foo
typeset -a foo=([1]=(x=ok) [2]=(x=no))
[[ $(typeset | grep 'foo$') == *index* ]] || err_exit 'typeset -a not creating an indexed array'
foo+=([5]=good)
[[ $(typeset | grep 'foo$') == *index* ]] || err_exit 'append to indexed array not preserving array type'
unset foo
typeset -A foo=([1]=ok [2]=no)
[[ $foo[bar] == ok ]] && err_exit 'typeset -A not working for simple assignment'
unset foo
typeset -A foo=([1]=(x=ok) [2]=(x=no))
[[ ${foo[bar].x} == ok ]] && err_exit 'typeset -A not working for compound assignment'
[[ $($SHELL -c 'typeset -a foo;typeset | grep "foo$"'  2> /dev/null) == *index* ]] || err_exit 'typeset fails for indexed array with no elements'
xxxxx=(one)
[[ $(typeset | grep xxxxx$) == *'indexed array'* ]] || err_exit 'array of one element not an indexed array'
unset foo
foo[1]=(x=3 y=4)
{ [[ ${!foo[1].*} == 'foo[1].x foo[1].y' ]] ;} 2> /dev/null || err_exit '${!foo[sub].*} not expanding correctly'
unset x
x=( typeset -a foo=( [0]="a" [1]="b" [2]="c" ))
[[  ${@x.foo} == 'typeset -a'* ]] || err_exit 'x.foo is not an indexed array'
x=( typeset -A foo=( [0]="a" [1]="b" [2]="c" ))
[[  ${@x.foo} == 'typeset -A'* ]] || err_exit 'x.foo is not an associative array'
$SHELL -c $'x=(foo\n\tbar\nbam\n)' 2> /dev/null || err_exit 'compound array assignment with new-lines not working'
$SHELL -c $'x=(foo\n\tbar:\nbam\n)' 2> /dev/null || err_exit 'compound array assignment with labels not working'
$SHELL -c $'x=(foo\n\tdone\nbam\n)' 2> /dev/null || err_exit 'compound array assignment with reserved words not working'
[[ $($SHELL -c 'typeset -A A; print $(( A[foo].bar ))' 2> /dev/null) == 0 ]] || err_exit 'unset variable not evaluating to 0'
unset a
typeset -A a
a[a].z=1
a[z].z=2
unset a[a]
[[ ${!a[@]} == z ]] || err_exit '"unset a[a]" unsets entire array'
unset a
a=([x]=1 [y]=2 [z]=(foo=3 bar=4))
eval "b=$(printf "%B\n" a)"
eval "c=$(printf "%#B\n" a)"
[[ ${a[*]} == "${b[*]}" ]] || err_exit 'printf %B not preserving values for arrays'
[[ ${a[*]} == "${c[*]}" ]] || err_exit 'printf %#B not preserving values for arrays'
unset a
a=(zero one two three four)
a[6]=six
[[ ${a[-1]} == six ]] || err_exit 'a[-1] should be six'
[[ ${a[-3]} == four ]] || err_exit 'a[-3] should be four'
[[ ${a[-3..-1]} == 'four six' ]] || err_exit "a[-3,-1] should be 'four six'"

FILTER=(typeset scope)
FILTER[0].scope=include
FILTER[1].scope=exclude
[[ ${#FILTER[@]} == 2 ]] ||  err_exit "FILTER array should have two elements not ${#FILTER[@]}"

unset x
function x.get
{
	print sub=${.sh.subscript}
}
x[2]=
z=$(: ${x[1]} )
[[ $z == sub=1 ]] || err_exit 'get function not invoked for indexed array'

unset x
typeset -A x
function x.get
{
	print sub=${.sh.subscript}
}
x[2]=
z=$(: ${x[1]} )
[[ $z == sub=1 ]] || err_exit 'get function not invoked for associative array'

unset y
i=1
a=(11 22)
typeset -m y=a[i]
[[ $y == 22 ]] || err_exit 'typeset -m for indexed array not working'
[[ ${a[i]} || ${a[0]} != 11 ]] && err_exit 'typeset -m for indexed array not deleting element'

unset y
a=([0]=11 [1]=22)
typeset -m y=a[$i]
[[ $y == 22 ]] || err_exit 'typeset -m for associative array not working'
[[ ${a[$i]} || ${a[0]} != 11 ]] && err_exit 'typeset -m for associative array not deleting element'
unset x a j

typeset -a a=( [0]="aa" [1]="bb" [2]="cc" )
typeset -m 'j=a[0]'
typeset -m 'a[0]=a[1]'
typeset -m 'a[1]=j'
[[ ${a[@]} == 'bb aa cc' ]] || err_exit 'moving indexed array elements not working'
unset a j
[[ $(typeset -p a) ]] && err_exit 'unset associative array after typeset -m not working'

typeset -A a=( [0]="aa" [1]="bb" [2]="cc" )
typeset -m 'j=a[0]'
typeset -m 'a[0]=a[1]'
typeset -m 'a[1]=j'
[[ ${a[@]} == 'bb aa cc' ]] || err_exit 'moving associative array elements not working'
unset a j

z=(a b c)
unset x
typeset -m x[1]=z
[[ ${x[1][@]} == 'a b c' ]] || err_exit 'moving indexed array to indexed array element not working'

unset x z
z=([0]=a [1]=b [2]=c)
typeset -m x[1]=z
[[ ${x[1][@]} == 'a b c' ]] || err_exit 'moving associative array to indexed array element not working'

{
typeset -a arr=(
	float
)
} 2> /dev/null
[[ ${arr[0]} == float ]] || err_exit 'typeset -a should not expand alias for float'
unset arr

# the next test runs in a subshell to avoid making 'arr' readonly for all the other tests, and
# has also been updated to account for the fact that 'float' now comes as a builtin, not an alias
(
	alias float='typeset -lE'
	eval '{
		typeset -r -a arr=(
			float
		)
	}' 2>/dev/null
	[[ ${arr[0]} == float ]]
) || err_exit 'typeset -r -a should not expand alias for float'

{
typeset -a arr2=(
	typeset +r
)
} 2> /dev/null
[[ ${arr2[0]} == typeset ]] || err_exit 'typeset -a should not process declarations'
unset arr2

$SHELL 2> /dev/null -c $'typeset -a arr=(\nfor)' || err_exit 'typeset -a should allow reserved words as first argument'

$SHELL 2> /dev/null -c $'typeset -r -a arr=(\nfor)' || err_exit 'typeset -r -a should allow reserved words as first argument'

typeset arr2[6]
[[ ${#arr2[@]} == 0 ]] || err_exit 'declaration "typeset array[6]" should not show any elements'

arr2[1]=def
[[ ${arr2[1]} == def ]] || err_exit 'declaration "typeset array[6]" causes arrays causes wrong side effects'

unset foo
typeset foo[7]
[[ ${#foo[@]} == 0 ]] || err_exit 'typeset foo[7] should not have one element'

a=123 $SHELL  2> /dev/null -c 'integer a[5]=3 a[2]=4; unset a;x=0; ((a[++x]++));:' || err_exit 'unsetting array variable leaves side effect'

unset foo
foo=(aa bb cc)
foo=( ${foo[@]:1} )
[[ ${foo[@]} == 'bb cc' ]] || err_exit "indexed array assignment using parts of array for values gives wrong result of ${foo[@]}"

unset foo
foo=([xx]=aa [yy]=bb [zz]=cc)
foo=( ${foo[yy]} ${foo[zz]} )
[[ ${foo[@]} == 'bb cc' ]] || err_exit "associative array assignment using parts of array for values gives wrong result of ${foo[@]}"

unset foo
typeset -a foo=(abc=1 def=2)
[[ ${foo[1]} == def=2 ]] || err_exit "indexed array with elements containing = not working"

unset foo
typeset -a foo=( a b )
typeset -p foo[10]
[[ ${!foo[@]} == '0 1' ]] || err_exit 'typeset -p foo[10] has side effect'

unset foo
exp='typeset -a foo=((11 22) (66) )'
x=$(
	typeset -a foo=( ( 11 22 ) ( 44 55 ) )
	foo[1]=(66)
	typeset -p foo
) 2> /dev/null
[[ $x == "$exp" ]] || err_exit 'setting element 1 of indexed array foo failed'
unset foo
exp='typeset -a foo=((11 22) (x=3))'
x=$(
	typeset -a foo=( ( 11 22 ) ( 44 55 ) )
	foo[1]=(x=3)
	typeset -p foo
) 2> /dev/null
[[ $x == "$exp" ]] || err_exit 'setting element 1 of array to compound variable failed' \
	"(expected $(printf %q "$exp"), got $(printf %q "$x"))"

# test for cloning a very large indexed array - can core dump
(
    trap 'x=$?;exit $(( $x!=0 ))' EXIT
    $SHELL <<- \EOF
	(
		print '('
		integer i
		for ((i=0 ; i < 16384 ; i++ )) ; do
			printf '\tinteger var%i=%i\n' i i
		done
		printf 'typeset -a ar=(\n'
		for ((i=0 ; i < 16384 ; i++ )) ; do
			printf '\t[%d]=%d\n' i i
		done
		print ')'
		print ')'
	) | read -C hugecpv
	compound hugecpv2=hugecpv
	v=$(typeset -p hugecpv)
	# FIXME: the == operator in [[ ... ]] may crash in the regex code for large values due to
	# excessive recursion; replace with a test(1) invocation (it doesn't call the regex code).
	# More info: https://github.com/ksh93/ksh/issues/207#issuecomment-2508747419
	#[[ ${v/hugecpv/hugecpv2} == "$(typeset -p hugecpv2)" ]]
	test "${v/hugecpv/hugecpv2}" = "$(typeset -p hugecpv2)"
EOF
) 2> /dev/null || err_exit 'copying a large array fails'

unset foo
typeset -a foo
foo+=(bar)
[[ ${foo[0]} == bar ]] || 'appending to empty array not working'

unset isnull
typeset -A isnull
isnull[mdapp]=Y
: ${isnull[@]}
isnull[mdapp]=N
[[ ${isnull[*]} != *N* ]] && err_exit 'bug after ${arr[@]} with one element associative array'

unset arr2
arr2=()
typeset -A arr2
unset arr2
[[ $(typeset -p arr2) ]] && err_exit 'unset associative array of compound variables not working'

arr3=(x=3)
typeset -A arr3
[[  $(typeset -p arr3) == 'typeset -A arr3=()' ]] || err_exit 'typeset -A does not first unset compound variable.'

arr4=(x=3)
typeset -a arr4
[[  $(typeset -p arr4) == 'typeset -a arr4' ]] || err_exit 'typeset -a does not first unset compound variable.'

alias foo=bar
arr5=(foo bar)
[[ $(typeset -p arr5) == 'typeset -a arr5=(foo bar)' ]] || err_exit 'typeset expanding non-declaration aliases'

typeset -A Foo
Foo=([a]=AA;[b]=BB)
[[ ${Foo[a]} == AA ]] || err_exit 'Foo[a] is {Foo[a]} not AA'

# ======
# Crash when listing an indexed array
expect=$'A=($\'\\\'\')\nB=(aa)\nC=(aa)'
actual=$("$SHELL" -c 'A[0]="'\''" B[0]=aa C[0]=aa; typeset -a') \
	|| err_exit "Crash when listing indexed array (exit status $?)"
[[ $actual == "$expect" ]] || err_exit 'Incorrect output when listing indexed array' \
	"(expected $(printf %q "$expect"), got $(printf %q "$actual"))"

# ======
# Arrays in virtual/non-forked subshells
# https://github.com/att/ast/issues/416
# https://github.com/ksh93/ksh/issues/88

unset foo
(typeset -a foo)
[[ -n ${ typeset -p foo; } ]] && err_exit 'Null indexed array leaks out of subshell'

unset foo
(typeset -a foo=(1 2 3))
[[ -n ${ typeset -p foo; } ]] && err_exit 'Indexed array with init value leaks out of subshell'

unset foo
(typeset -a foo; foo=(1 2 3))
[[ -n ${ typeset -p foo; } ]] && err_exit 'Indexed array leaks out of subshell'

unset foo
(typeset -A foo)
[[ -n ${ typeset -p foo; } ]] && err_exit 'Null associative array leaks out of subshell'

unset foo
(typeset -A foo=([bar]=baz [lorem]=ipsum))
[[ -n ${ typeset -p foo; } ]] && err_exit 'Associative array with init value leaks out of subshell'

unset foo
(typeset -A foo; foo=([bar]=baz [lorem]=ipsum))
[[ -n ${ typeset -p foo; } ]] && err_exit 'Associative array leaks out of subshell'

# Redeclaring a compound array in nested virtual subshells must not lose
# values if the variable has the same name as in the parent environment.
exp='typeset -C -a tarr=([1]=(text=five))
typeset -C -a tarr=([1]=(text=four))
typeset -C -a tarr=([1]=(text=three))
typeset -C -a tarr=([1]=(text=two))
typeset -C -a tarr=([1]=(text=one))'
got=$(
	compound -a tarr
	tarr[1].text=one
	(
		compound -a tarr
		tarr[1].text=two
		(
			compound -a tarr
			tarr[1].text=three
			(
				compound -a tarr
				tarr[1].text=four
				(
					compound -a tarr
					tarr[1].text=five
					typeset -p tarr
				)
				typeset -p tarr
			)
			typeset -p tarr
		)
		typeset -p tarr
	)
	typeset -p tarr
)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit 'compound array value lost in nested virtual subshell' \
	"(expected status 0 and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e" ) and $(printf %q "$got"))"

# Same, with the variable unset before each redeclaration.
exp='five four three two one'
got=$(
	compound -a tarr
	tarr[1].text=one
	(
		unset tarr
		compound -a tarr
		tarr[1].text=two
		(
			unset tarr
			compound -a tarr
			tarr[1].text=three
			(
				unset tarr
				compound -a tarr
				tarr[1].text=four
				(
					unset tarr
					compound -a tarr
					tarr[1].text=five
					print -rn -- "${tarr[1].text} "
				)
				print -rn -- "${tarr[1].text} "
			)
			print -rn -- "${tarr[1].text} "
		)
		print -rn -- "${tarr[1].text} "
	)
	print -r -- "${tarr[1].text}"
)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit 'compound array value lost in nested virtual subshell after unset' \
	"(expected status 0 and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e" ) and $(printf %q "$got"))"

# Also check that typeset -p displays the unset-and-redeclared arrays correctly.
exp='typeset -C -a tarr=([1]=(text=five))
typeset -C -a tarr=([1]=(text=four))
typeset -C -a tarr=([1]=(text=three))
typeset -C -a tarr=([1]=(text=two))
typeset -C -a tarr=([1]=(text=one))'
got=$(
	compound -a tarr
	tarr[1].text=one
	(
		unset tarr
		compound -a tarr
		tarr[1].text=two
		(
			unset tarr
			compound -a tarr
			tarr[1].text=three
			(
				unset tarr
				compound -a tarr
				tarr[1].text=four
				(
					unset tarr
					compound -a tarr
					tarr[1].text=five
					typeset -p tarr
				)
				typeset -p tarr
			)
			typeset -p tarr
		)
		typeset -p tarr
	)
	typeset -p tarr
)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit 'compound array value not printed in nested virtual subshell after unset' \
	"(expected status 0 and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e" ) and $(printf %q "$got"))"

# Same, for an associative array with an awkward quoted subscript.
exp="typeset -C -A tarr=(['a][b']=(text=five))
typeset -C -A tarr=(['a][b']=(text=four))
typeset -C -A tarr=(['a][b']=(text=three))
typeset -C -A tarr=(['a][b']=(text=two))
typeset -C -A tarr=(['a][b']=(text=one))"
got=$(
	compound -A tarr
	tarr['a][b'].text=one
	(
		unset tarr
		compound -A tarr
		tarr['a][b'].text=two
		(
			unset tarr
			compound -A tarr
			tarr['a][b'].text=three
			(
				unset tarr
				compound -A tarr
				tarr['a][b'].text=four
				(
					unset tarr
					compound -A tarr
					tarr['a][b'].text=five
					typeset -p tarr
				)
				typeset -p tarr
			)
			typeset -p tarr
		)
		typeset -p tarr
	)
	typeset -p tarr
)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit 'compound associative array value not printed after unset' \
	"(expected status 0 and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e" ) and $(printf %q "$got"))"

# The same must work when xtrace is enabled and PS4 expands variables: the
# prompt expansion must not interfere with restoring saved compound array
# members in virtual subshells.
exp='five four three two one'
got=$(
	{
		PS4='+ [${SECONDS}${RANDOM}${LINENO}${.sh.pid}${.sh.subshell}${PPID}] '
		set -x
		compound -a tarr
		tarr[1].text=one
		(
			unset tarr
			compound -a tarr
			tarr[1].text=two
			(
				unset tarr
				compound -a tarr
				tarr[1].text=three
				(
					unset tarr
					compound -a tarr
					tarr[1].text=four
					(
						unset tarr
						compound -a tarr
						tarr[1].text=five
						print -rn -- "${tarr[1].text} "
					)
					print -rn -- "${tarr[1].text} "
				)
				print -rn -- "${tarr[1].text} "
			)
			print -rn -- "${tarr[1].text} "
		)
		print -r -- "${tarr[1].text}"
	} 2>/dev/null
)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit 'compound array value lost after unset with xtrace enabled' \
	"(expected status 0 and $(printf %q "$exp")," \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e" ) and $(printf %q "$got"))"

# ======
# Multidimensional associative arrays shouldn't be created with an extra 0 element
unset foo
typeset -A foo
typeset -A foo[bar]
expect="typeset -A foo=([bar]=() )"
actual="$(typeset -p foo)"
# $expect and $actual are quoted intentionally
[[ "$expect" == "$actual" ]] || err_exit "Multidimensional associative arrays are created with an extra array member (expected $expect, got $actual)"

# ======
# Unsetting an array element removed all following elements if after subscript range expansion
# https://github.com/ksh93/ksh/issues/254
for range in \
	0..3 1..3 0..2 0..1 1..2 2..3 0..-1 0..-2 \
	.. 0.. 1.. 2.. 3.. ..0 ..1 ..2 ..3 \
	-4.. -3.. -2.. -1.. ..-4 ..-3 ..-2 ..-1 \
	-4..-1 -3..-1 -2..-1 -1..-1
do
	unset foo
	set -A foo a b c d e f
	eval "true \${foo[$range]}"
	unset foo[2] # remove 3rd element 'c'
	exp="a b d e f"
	got=${foo[@]}
	[[ $got == "$exp" ]] || err_exit "Expanding indexed array range \${foo[$range]} breaks 'unset foo[2]'" \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
done

# ======
# https://github.com/att/ast/issues/23
unset foo bar
typeset -a foo=([1]=w [2]=x) bar=(a b c)
foo+=("${bar[@]}")
[[ $(typeset -p foo) == 'typeset -a foo=([1]=w [2]=x [3]=a [4]=b [5]=c)' ]] || err_exit 'Appending does not work if array contains empty indexes'

# ======
# Array expansion should work without crashing or
# causing spurious syntax errors.
exp='b c'
got=$("$SHELL" -c '
       typeset -a ar=([0]=a [1]=b [2]=c)
       integer a=1 b=2
       print ${ar[${a}..${b}]}
' 2>&1)
[[ $exp == $got ]] || err_exit $'Substituting array elements with ${ar[${a}..${b}]} doesn\'t work' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
got=$("$SHELL" -c 'test -z ${foo[${bar}..${baz}]}' 2>&1)
[[ -z $got ]] || err_exit $'Using ${foo[${bar}..${baz}]} when the variable ${foo} isn\'t set fails in error' \
	"(got $(printf %q "$got"))"

# ======
# Spurious '[0]=' element in 'typeset -p' output for indexed array variable that is set but empty
# https://github.com/ksh93/ksh/issues/420
# https://github.com/att/ast/issues/69#issuecomment-325435618
exp='len=0: typeset -a Y_ARR=()'
got=$("$SHELL" -c '
	typeset -a Y_ARR
	function Y_ARR.unset {
		:
	}
	print -n "len=${#Y_ARR[@]}: "
	typeset -p Y_ARR
')
[[ $exp == $got ]] || err_exit 'Giving an array a .unset discipline function adds a spurious [0] element' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# https://github.com/att/ast/issues/69#issuecomment-325551035
exp='len=0: typeset -a X_ARR=()'
got=$("$SHELL" -c '
	typeset -a X_ARR=(aa bb cc)
	unset X_ARR[2]
	unset X_ARR[1]
	unset X_ARR[0]
	print -n "len=${#X_ARR[@]}: "
	typeset -p X_ARR
')
[[ $exp == $got ]] || err_exit 'Unsetting all elements of an array adds a spurious [0] element' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# https://github.com/ksh93/ksh/issues/419
# Unsetting an array element must not remove the array's discipline functions
exp=$'unset 1\nunset 2\ntypeset -a X_ARR=(aa)'
got=$("$SHELL" -c '
	typeset -a X_ARR=(aa bb cc)
	function X_ARR.unset
	{
		print "unset ${.sh.subscript}"
	}
	unset X_ARR[1]
	unset X_ARR[2]
	typeset -p X_ARR
')
[[ $got == "$exp" ]] || err_exit 'Unsetting an array element removes the array unset discipline' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

exp=$'len=0\ntypeset -a X_ARR=()\ndone'
got=$("$SHELL" -c '
	typeset -a X_ARR=(aa bb cc)
	function X_ARR.unset { :; }
	function X_ARR.get { :; }
	function X_ARR.getn { :; }
	function X_ARR.set { :; }
	function X_ARR.append { :; }
	unset X_ARR[2]
	unset X_ARR[1]
	unset X_ARR[0]
	print "len=${#X_ARR[@]}"
	typeset -p X_ARR
	for d in get getn set append unset
	do
		typeset -fp "X_ARR.$d" >/dev/null || print "missing $d"
	done
	print done
')
[[ $got == "$exp" ]] || err_exit 'Unsetting all array elements removes the array discipline functions' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

exp=$'unset x\nunset y\nlen=0\ntypeset -A A=()\nkept'
got=$("$SHELL" -c '
	typeset -A A=([x]=1 [y]=2)
	function A.unset { print "unset ${.sh.subscript}"; }
	unset "A[x]"
	unset "A[y]"
	print "len=${#A[@]}"
	typeset -p A
	typeset -fp A.unset >/dev/null && print kept
')
[[ $got == "$exp" ]] || err_exit 'Unsetting associative array elements removes the array discipline functions' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

exp=$'unset\nlen=0\nremoved'
got=$("$SHELL" -c '
	typeset -a X_ARR=(aa bb cc)
	function X_ARR.unset { print unset; }
	unset X_ARR
	print "len=${#X_ARR[@]}"
	typeset -p X_ARR 2>/dev/null
	typeset -fp X_ARR.unset >/dev/null || print removed
')
[[ $got == "$exp" ]] || err_exit 'Unsetting an array with a discipline does not remove all elements and disciplines' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# https://github.com/ksh93/ksh/issues/383
unset foo
exp=bar
got=$(echo "${foo[42]=bar}")
[[ $got == "$exp" ]] || err_exit '${array[index]=value} does not assign value' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
exp=baz
got=$(echo "${foo[42]:=baz}")
[[ $got == "$exp" ]] || err_exit '${array[index]:=value} does not assign value' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
exp=': parameter not set'
got=$(set +x; redirect 2>&1; : ${foo[42]?})
[[ $got == *"$exp" ]] || err_exit '${array[index]?error} does not throw error' \
	"(expected match of *$(printf %q "$exp"), got $(printf %q "$got"))"
exp=': parameter null'
got=$(set +x; redirect 2>&1; foo[42]=''; : ${foo[42]:?})
[[ $got == *"$exp" ]] || err_exit '${array[index]:?error} does not throw error' \
	"(expected match of *$(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# A multidimensional indexed array should be printed correctly by
# 'typeset -p'. Additionally, the printed command must produce the
# same result when reinput to the shell.
unset foo
typeset -a foo[1][2]=bar
exp='typeset -a foo=(typeset -a [1]=([2]=bar) )'
got=$(typeset -p foo)
[[ $exp == "$got" ]] || err_exit "Multidimensional indexed arrays are not printed correctly with 'typeset -p'" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset foo
typeset -a foo=(typeset -a [1]=([2]=bar) )
got=$(typeset -p foo)
[[ $exp == "$got" ]] || err_exit "Output from 'typeset -p' for indexed array cannot be used for reinput" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Regression test for 'typeset -a' from ksh93v- 2013-04-02
"$SHELL" -c 'a=(foo bar); [[ $(typeset -a) == *"a=("*")"* ]]' || err_exit "'typeset -a' doesn't work correctly"

# ======
# https://github.com/ksh93/ksh/issues/409
got=$(typeset -a a=(1 2 3); (typeset -A a; typeset -p a); typeset -p a)
exp=$'typeset -A a=([0]=1 [1]=2 [2]=3)\ntypeset -a a=(1 2 3)'
[[ $got == "$exp" ]] || err_exit 'conversion of indexed array to associative fails in subshell' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# spurious command execution of a word starting with '[' but not containing ']=' in associative array assignments
# https://github.com/ksh93/ksh/issues/427
exp=': syntax error at line 1: `[badword]'\'' unexpected'
got=$(set +x -f; PATH=/dev/null; eval 'typeset -A badword=([x]=1 \[badword])' 2>&1)
[[ e=$? -eq 3 && $got == *"$exp" ]] || err_exit 'issue 427 test 1' \
		"(expected status 3 and *$(printf %q "$exp"), got status $e and $(printf %q "$got"))"
exp=': syntax error at line 1: `[bar_key\]=]'\'' unexpected'
got=$(set +x -f; PATH=/dev/null; eval 'fn=([foo_key]=foo_val [bar_key\]=])' 2>&1)
[[ e=$? -eq 3 && $got == *"$exp" ]] || err_exit 'issue 427 test 2' \
		"(expected status 3 and *$(printf %q "$exp"), got status $e and $(printf %q "$got"))"
exp=': syntax error at line 1: `[abcdefg]\=r_key'\'' unexpected'
got=$(set +x -f; PATH=/dev/null; eval 'fn=([foo]=bar [abcdefg]\=r_key)' 2>&1)
[[ e=$? -eq 3 && $got == *"$exp" ]] || err_exit 'issue 427 test 3' \
		"(expected status 3 and *$(printf %q "$exp"), got status $e and $(printf %q "$got"))"
exp=''
got=$(set +x -f; PATH=/dev/null; eval 'fn=([foo]=bar [abcdef"g"]=r_key)' 2>&1)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit 'issue 427 test 4' \
		"(expected status 0 and $(printf %q "$exp"), got status $e and $(printf %q "$got"))"
exp=': syntax error at line 1: `[badword]=good'\'' unexpected'
got=$(set +x -f; PATH=/dev/null; eval 'badword=([x]=1 \[badword]=good)' 2>&1)
[[ e=$? -eq 3 && $got == *"$exp" ]] || err_exit 'issue 427 test 5' \
		"(expected status 3 and *$(printf %q "$exp"), got status $e and $(printf %q "$got"))"

# ======
# arithmetic subscript that yields 0 while incrementing variable caused crash (in 'read')
# or spurious error (in 'printf -v') due to double evaluation of the arithmetic expression
# https://github.com/ksh93/ksh/issues/606
unset i n a
exp=$'typeset -a a=(foo bar)\ntypeset -l -i n=2'
got=$(set +x; { "$SHELL" -c 'integer n=0; read a\[n++] <<< foo; read a\[n++] <<< bar; typeset -p a n';} 2>&1)
[[ e=$? -eq 0 && $got == "$exp" ]] || err_exit '2x read a[n++]' \
	"(expected status 0, $(printf %q "$exp");" \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"
got=$(integer n=0; printf -v a\[n++] foo 2>&1; printf -v a\[n++] bar 2>&1; typeset -p a n)
[[ (e=$? -eq 0 && $got == "$exp") || .sh.version -lt 20211118 ]] || err_exit '2x printf -v a[n++]' \
	"(expected status 0, $(printf %q "$exp"); got status $e, $(printf %q "$got"))"
# check for 'typeset -a a=(foo)' (ARRAY_FILL) and not 'typeset -a a=foo'
exp=$'i=1\ntypeset -a a=(foo)'
got=$(i=0; typeset -a a; printf -v a\[i++] foo 2>&1; typeset -p i a)
[[ (e=$? -eq 0 && $got == "$exp") || .sh.version -lt 20211118 ]] || err_exit '1x printf -v a[i++]' \
	"(expected status 0, $(printf %q "$exp"); got status $e, $(printf %q "$got"))"

# ======
# tests for preserving array type, backported from ksh 93v- beta

# ... from 2013-07-19:

unset ar
ar=(foo bar bam)
ar=()
got=$(typeset -p ar)
exp='typeset -a ar'
[[ $got == "$exp" ]] || err_exit 'ar=() does not preserve index array type' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

unset ar
typeset -A ar=([0]=foo [1]=bar [2]=bam)
ar=()
got=$(typeset -p ar)
exp='typeset -A ar=()'
[[ $got == "$exp" ]] || err_exit 'ar=() does not preserve associative array type' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

unset ar
typeset -CA ar
ar[1]=(foo=1; bar=2)
ar[3]=(foo=3; bar=4)
ar=()
got=$(typeset -p ar)
exp='typeset -C -A ar=()'
[[ $got == "$exp" ]] || err_exit 'ar=() does not preserve -C attribute' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

unset ar
ar=(foo bar bam)
ar=()
got=$(typeset -p ar)
exp='typeset -a ar'
[[ $got == "$exp" ]] || err_exit 'ar=() for index array should preserve index array type' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

unset ar
typeset -A ar=([1]=foo [3]=bar)
ar=()
got=$(typeset -p ar)
exp='typeset -A ar=()'
[[ $got == "$exp" ]] || err_exit 'ar=() for associative array should preserve index array type' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ... from 2013-07-27:

unset ar
integer -a ar=( 2 3 4 )
ar=()
got=$(typeset -p ar)
exp='typeset -a -l -i ar'
[[ $got == "$exp" ]] || err_exit 'ar=() for index array should preserve attributes' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

unset ar
integer -a ar=( 2 3 4 )
integer -A ar=([1]=9 [3]=12)
ar=()
got=$(typeset -p ar)
exp='typeset -A -l -i ar=()'
[[ $got == "$exp" ]] || err_exit 'ar=() for associative array should preserve attributes' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
got=$(typeset -A yarr; typeset -i yarr[lorem=ipsum]=456 yarr[foo=bar]=123 2>&1; typeset -p yarr)
exp='typeset -A -i yarr=([foo=bar]=123 [lorem=ipsum]=456)'
[[ $got == "$exp" ]] || err_exit "associative array index containing '=' misparsed in declaration command" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset SUCCESS
got=$(typeset toto[${SUCCESS:=0}]="SUCCESS" 2>&1; typeset -p toto)
exp='typeset -a toto=(SUCCESS)'
[[ $got == "$exp" ]] || err_exit "array index containing expansion containing '=' misparsed in declaration command" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# https://github.com/ksh93/ksh/issues/905
unset x y2
got=$( set +x; redirect 2>&1; x=( (a=1 b=2) (c=3 d=4) ); typeset y2=${x[0].a}; echo $y2 )
exp='1'
[[ $got == "$exp" ]] || err_exit "typeset y2=\${x[0].a} (expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Assigning beyond the bounds of a fixed-size array must give a
# 'subscript out of range' error, not crash with a heap-buffer-overflow.
# https://github.com/ksh93/ksh/issues/1025
if ((SHOPT_FIXEDARRAY))
then
	exp=': subscript out of range'
	got=$("$SHELL" -c 'typeset -a fire[4]; typeset -a fire=(a b c d e f); print reached' 2>&1)
	[[ $got == *"$exp" && $got != *reached* ]] || err_exit 'no error when assigning beyond fixed-size array bounds' \
		"(expected match of *$(printf %q "$exp") without 'reached', got $(printf %q "$got"))"
	got=$("$SHELL" -c 'typeset -a fire[4]; fire[4]=x; print reached' 2>&1)
	[[ $got == *"$exp" && $got != *reached* ]] || err_exit 'no error on out-of-range fixed-size array subscript assignment' \
		"(expected match of *$(printf %q "$exp") without 'reached', got $(printf %q "$got"))"
	got=$("$SHELL" -c 'typeset -a fire[4]; print ${fire[4]}' 2>&1)
	[[ $got == *"$exp" ]] || err_exit 'no error on out-of-range fixed-size array subscript reference' \
		"(expected match of *$(printf %q "$exp"), got $(printf %q "$got"))"

	# assigning within the bounds of a fixed-size array must keep working
	got=$("$SHELL" -c 'typeset -a fire[4]; typeset -a fire=(a b c d); fire[1]=z; print ${fire[1]}' 2>&1)
	exp='z'
	[[ $got == "$exp" ]] || err_exit 'in-bounds fixed-size array assignment failed' \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
fi

# ======
# ${x[sub]=def} must assign to the element named in the subscript, even
# if the default word contains expansions of the same array that change
# the current array element. https://github.com/ksh93/ksh/issues/966

got=$(typeset -A x; x[a]=1; y=${x[a]}; : "${x[b]=${x[a]}}"; : "${x[c]=$y}"; typeset -p x)
exp='typeset -A x=([a]=1 [b]=1 [c]=1)'
[[ $got == "$exp" ]] || err_exit 'associative array default assignment on unset with same-array expansion assigns to wrong element' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

got=$(typeset -a x; x[0]=a; y=${x[0]}; : "${x[1]=${x[0]}}"; : "${x[2]=$y}"; print "[0]=${x[0]} [1]=${x[1]} [2]=${x[2]}")
exp='[0]=a [1]=a [2]=a'
[[ $got == "$exp" ]] || err_exit 'indexed array default assignment on unset with same-array expansion assigns to wrong element' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# the default word may also read the element being assigned to
got=$(typeset -A x; : "${x[b]=${x[b]}new}"; print "${x[b]}")
exp='new'
[[ $got == "$exp" ]] || err_exit 'default assignment on unset reading the element being assigned to' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# the assignment must still work when the default word does not touch the array
got=$(typeset -A x; : "${x[b]=zzz}"; print "${x[b]}")
exp='zzz'
[[ $got == "$exp" ]] || err_exit 'default assignment on unset to array element without same-array expansion' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ...and the same again, but for :=

# ${x[sub]:=def} must assign to the element named in the subscript, even
# if the default word contains expansions of the same array that change
# the current array element. https://github.com/ksh93/ksh/issues/966
got=$(typeset -A x; x[a]=1; y=${x[a]}; : "${x[b]:=${x[a]}}"; : "${x[c]:=$y}"; typeset -p x)
exp='typeset -A x=([a]=1 [b]=1 [c]=1)'
[[ $got == "$exp" ]] || err_exit 'associative array default assignment on empty with same-array expansion assigns to wrong element' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

got=$(typeset -a x; x[0]=a; y=${x[0]}; : "${x[1]:=${x[0]}}"; : "${x[2]:=$y}"; print "[0]=${x[0]} [1]=${x[1]} [2]=${x[2]}")
exp='[0]=a [1]=a [2]=a'
[[ $got == "$exp" ]] || err_exit 'indexed array default assignment on empty with same-array expansion assigns to wrong element' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# the default word may also read the element being assigned to
got=$(typeset -A x; : "${x[b]:=${x[b]}new}"; print "${x[b]}")
exp='new'
[[ $got == "$exp" ]] || err_exit 'default assignment on empty reading the element being assigned to' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# the assignment must still work when the default word does not touch the array
got=$(typeset -A x; : "${x[b]:=zzz}"; print "${x[b]}")
exp='zzz'
[[ $got == "$exp" ]] || err_exit 'default assignment on empty to array element without same-array expansion' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Default assignments (${var=def} and ${var:=def}) on *unset* associative
# array elements should assign to the element named in the subscript.
# The basic cases above are shared with issue #966; test some extra aspects.
# https://github.com/ksh93/ksh/issues/1027
got=$(typeset -A x; x[c]=3; : "${x[b]=${x[c]}}"; print "${x[b]}")
exp='3'
[[ $got == "$exp" ]] || err_exit 'default assignment on unset associative array element with expansion of another element' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

got=$(typeset -A x; : "${x[b]=zzz}"; typeset -p x)
exp='typeset -A x=([b]=zzz)'
[[ $got == "$exp" ]] || err_exit 'default assignment on unset associative array element assigns exactly one element' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Associative arrays of various types failed to be unset
# https://github.com/ksh93/ksh/issues/345
unset arr
for type in '' L8 LZ8 R8 RZ8 i ui si sui F E; do
	got=$(
		typeset -A$type arr=([foo]=1 [bar]=2 [baz]=4)
		unset arr
		typeset -p arr
		[[ -z ${arr+s} && ! -v arr ]]
	)
	[[ $? -eq 0 && -z $got ]] || err_exit "associative array of type -A$type fails to be unset" \
		"(got $(printf %q "$got"))"
done

# ======
# Nested values in multidimensional indexed array assignments were
# executed as commands if they looked like declaration commands
# https://github.com/ksh93/ksh/issues/792

exp='typeset -a arr=((a (export demo array) c) (typeset demo array) )'
unset arr
# test it with typeset -a...
got=$(typeset -a arr=( (a (export demo array) c) (typeset demo array) ); typeset -p arr)
[[ $got == "$exp" ]] || err_exit 'multidimensional indexed array assignment with values looking like declaration commands' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
# ...and without typeset (implicit array assignment)
got=$(arr=( (a (export demo array) c) (typeset demo array) ); typeset -p arr)
[[ $got == "$exp" ]] || err_exit 'multidimensional indexed array assignment with values looking like declaration commands' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# A subshell that redefines the discipline functions of an associative
# array must not make the parent lose its own definitions.
got=$("$SHELL" -c '
	typeset -A x
	x.get() { print get; }
	x.set() { print set; }
	x.unset() { print unset; }
	(
		x[abc]=long
		typeset -A x
		x.get() { :; }
		x.set() { :; }
		x.unset() { :; }
	)
	x[def]=ghi
	print -- ${x[def]:-N}
	unset "x[def]"
')
exp=$'set\nset\nget\nghi\nunset'
[[ $got == "$exp" ]] || err_exit "subshell redefining the disciplines of an associative array loses the parent's" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# A subscript of an associative array element is an arbitrary string that may even contain
# '[' and ']'. The nv_name() function used to reconstruct the canonical name with the raw
# subscript between brackets (without backslash escaping), so the resulting name could not
# be re-parsed unambiguously. The prefix of a compound assignment is built from the element
# name, so for the element [']['] (subscript "][") it was parsed as an empty subscript
# followed by the beginning of another subscript, and the compound value was assigned to
# the element with the empty subscript instead.

for sub in \
	'' '[' ']' '][' '[]' '[]]' \
	'[abc' 'ab[c' 'ab]c' 'abc[' 'abc]' \
	'bar].baz[quux' '[bar].baz[quux]' \
	'\' '\\' ']\[' '\[\]\]' 'ab\cd' \
	'xxx xxx->xxx->xxx->xx:xx.x->(x * @ xx:xx)->(xxxxx:xxxx)' \
	'xxx xxx->xxx->xxx->xx:xx.x->(x [ * @ xx:xx)->(xxxxx:xxxx)' \
	'xxx xxx->xxx->xxx->xx:xx.x->(x \ * @ xx:xx)->(xxxxx:xxxx)' \
	'xxx xxx->xxx->xxx->xx:xx.x->(x ] * @ xx:xx)->(xxxxx:xxxx)'
do
	unset foo
	command typeset -A foo=([$sub]=(x=1 y=2))  # 'command' avoids exiting on 'invalid variable name' error
	got=$(typeset -p foo)
	exp="typeset -A foo=(['$sub']=(x=1;y=2))"
	[[ $got == "$exp" ]] || err_exit "compound value assignment to associative array element ['$sub'] misparsed" \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
	((${#foo[@]} == 1)) || err_exit "compound value assignment to element ['$sub'] creates ${#foo[@]} elements, expected 1"
	[[ ${foo[$sub].x} == 1 && ${foo[$sub].y} == 2 ]] || err_exit "fields of element ['$sub'] not assigned correctly"

	unset foo
	typeset -A foo
	command eval 'foo[$sub]=(y=2 x=1)'  # 'command eval' avoids exiting on 'invalid variable name' error
	got=$(typeset -p foo)
	exp="typeset -A foo=(['$sub']=(x=1;y=2))"
	[[ $got == "$exp" ]] || err_exit "compound value assignment to element ['$sub'] without declaration command misparsed" \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

	# this is the documented expansion for backslash-escaping '[', ']' and '\' in the subscript for passing as argument
	subesc=${sub//@(\[|\]|\\)/\\\1}

	# replace the compound value with a scalar 'OK'
	printf -v "foo[$subesc]" 'OK'
	got=$(typeset -p foo)
	exp="typeset -A foo=(['$sub']=OK)"
	[[ $got == "$exp" ]] || err_exit "backslash-escaped subscript [$subesc] passed to 'printf -v'" \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

	# unset it
	unset "foo[$subesc]"
	got=$(typeset -p foo)
	exp="typeset -A foo=()"
	[[ $got == "$exp" ]] || err_exit "backslash-escaped subscript [$subesc] passed to 'unset'" \
		"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
done
unset foo sub subesc

# ======
# The maximum subscript of an indexed array used to be 4194303 (2^22-1)
# because the element count and the array flags shared the same struct
# member. The count is now kept separately, so the limit is INT_MAX.
# https://github.com/ksh93/ksh/issues/1068
unset a
if	! eval 'a[4194304]=x' 2>out  # on ksh, 'eval' stops script from exiting on error
then	err_exit "assignment to array element 4194304 failed (got $(printf %q "$(<out)"))"
else	got=${a[4194304]}
	[[ $got == x ]] || err_exit "assignment to array element 4194304 lost value (got $(printf %q "$got"))"
	(( ${#a[@]} == 1 )) || err_exit "\${#a[@]} is ${#a[@]}, expected 1"
	[[ ${!a[@]} == 4194304 ]] || err_exit "\${!a[@]} is ${!a[@]}, expected 4194304"
	[[ ${a[@]} == x ]] || err_exit "\${a[@]} is ${a[@]}, expected x"
	[[ ${a[-1]} == x ]] || err_exit 'a[-1] does not refer to the last element'
	unset 'a[4194304]'
	(( ${#a[@]} == 0 )) || err_exit "\${#a[@]} is ${#a[@]} after unset, expected 0"
	unset a
	exp=': subscript out of range'
	# Subscripts beyond INT_MAX must be rejected without integer overflow.
	# Assigning to INT_MAX itself is not tested as this would allocate a
	# vector of 2^31 elements (17+ GB on a 64-bit system).
	for sub in 2147483648 4294967296 4294967297
	do	got=$("$SHELL" -c "a[$sub]=x; print reached" 2>&1)
		[[ $got == *"$exp" && $got != *reached* ]] || err_exit "subscript $sub was not rejected" \
			"(expected match of *$(printf %q "$exp") without 'reached', got $(printf %q "$got"))"
	done
	# A negative subscript is an offset from the end. Any subscript
	# that is still negative after that adjustment must be rejected.
	got=$("$SHELL" -c 'unset a; a[-2147483648]=x; print reached' 2>&1)
	[[ $got == *"$exp" && $got != *reached* ]] || err_exit 'out-of-range negative subscript was not rejected' \
		"(expected match of *$(printf %q "$exp") without 'reached', got $(printf %q "$got"))"
fi

# ======
# At shell exit, all associative array elements must be freed, including null
# elements and elements not starting at the current array position. As this
# happens during shell exit, it can only be detected with LeakSanitizer, so
# only test it under ASan.
if	((SHELL_ASAN)) && [[ $HOSTTYPE == linux.* ]]
then	for src in \
		'typeset -A a; a[one]=1 a[two]=2 a[three]=3' \
		'typeset -A a=([1]=(x=ok) [2]=(x=no)); : ${a[bar].x}' \
		'typeset -A a; a[one]=1; a[two]=2; (a[two]=herewego); :' \
		'compound -a a1; integer i; for ((i=1; i<4; i++)); do [[ "$(typeset + a1[i])" == "" ]] && a1[i].text=hello; done' \
		'got=$(typeset -a a; a[1]=( (1 2) ); :)' \
		'got=$(typeset -A x; : "${x[b]=${x[b]}new}")' \
		'typeset -A x; ( x[abc]=long; typeset -A x ); :' \
		'z=([0]=a [1]=b [2]=c); unset x; typeset -m x[1]=z; (x=0); :'
	do	got=$(ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=1" \
			"$SHELL" -c "$src" 2>&1)
		(( $? == 0 )) && [[ $got != *LeakSanitizer* ]] ||
			err_exit "leak on shell exit: $(printf %q "$src")" \
				"(got $(printf %q "$got"))"
	done
fi

# ======
# The element count was one too high inside a virtual subshell after a
# compound value was assigned to an associative array element
typeset -A a
a[one]=(colour=red)
got=$( ( a[two]=(colour=green); print ${#a[@]} ) )
[[ $got == 2 ]] || err_exit 'associative array count wrong in virtual subshell' \
	"(expected 2, got $(printf %q "$got"))"
exp='typeset -A a=([one]=(colour=red))'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'associative array count test lost parent element' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset a

# A subscript lookup creates an uncounted placeholder element; deleting
# it must not decrement the element count.
typeset -A a
a[one]=(colour=red)
nameref n=a[missing]
unset n
exp='typeset -A a=([one]=(colour=red))'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'unsetting reference to missing assoc element lost elements' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
got=$( ( unset n; print ${#a[@]} ) )
[[ $got == 1 ]] || err_exit 'assoc array count wrong after unsetting reference to missing element' \
	"(expected 1, got $(printf %q "$got"))"
unset a

# ======
# Assigning a subvariable to an array-valued array element must fail.
# It used to attach a compound value discipline to the array element,
# leaving it both an array and a compound variable whose value could not
# be represented by 'typeset -p'.
# https://github.com/ksh93/ksh/issues/148
unset a
exp=': a[1]: not a compound variable'
got=$(set +x; { "$SHELL" -c 'a=((a b) (c)); a[1].x=y; print reached' ;} 2>&1)
[[ e=$? -eq 1 && $got == *"$exp" && $got != *reached* ]] || err_exit \
	"assigning a subvariable to an array-valued indexed array element was not rejected" \
	"(expected status 1 and *$(printf %q "$exp") without 'reached', got status $e and $(printf %q "$got"))"
exp=': a[k]: not a compound variable'
got=$(set +x; { "$SHELL" -c 'typeset -A a=([k]=(1 2)); a[k].x=y; print reached' ;} 2>&1)
[[ e=$? -eq 1 && $got == *"$exp" && $got != *reached* ]] || err_exit \
	"assigning a subvariable to an array-valued associative array element was not rejected" \
	"(expected status 1 and *$(printf %q "$exp") without 'reached', got status $e and $(printf %q "$got"))"
unset a

# ======
# Assigning a subvariable to a scalar array element must convert the
# element into a compound variable cleanly, discarding the old scalar
# value. It used to output a bogus ".=value" member or corrupt neighbours.
# https://github.com/ksh93/ksh/issues/148
unset a
a=(x y)
a[0].foo=bar
exp='typeset -a a=((foo=bar) y)'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'assigning subvariable to scalar array element produced wrong compound value' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
[[ ${a[0].foo} == bar && ${a[1]} == y ]] || err_exit 'assigning subvariable to scalar array element lost surrounding values' \
	"(got foo=${a[0].foo}, a[1]=${a[1]})"
unset a
eval "$exp"
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'typeset -p output after converting scalar array element is not re-enterable' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset 'a[0]'
[[ -z ${a[0].foo-} && $(typeset -p | grep -F 'a[0].foo') == '' ]] || err_exit 'unsetting converted scalar array element left its subvariable behind'
unset a
a=(x y)
a.foo=bar
exp='typeset -a a=((foo=bar) y)'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'assigning subvariable to bare array did not convert element 0 cleanly' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset a

# A dot without an explicit subscript on an array must always refer to
# element 0, even if another element was the last one assigned. It used to
# use the current subscript, corrupting the array and making 'typeset -p'
# output the same subscript in an infinite loop.
unset a
typeset -a a
a[1]=hi
a.bar=baz
exp='typeset -a a=((bar=baz) hi)'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'subvariable assignment on array did not target element 0' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
(( ${#a[@]} == 2 )) || err_exit "subvariable assignment on array gave ${#a[@]} elements, expected 2"
[[ ${a[0].bar} == baz && ${a[1]} == hi ]] || err_exit 'subvariable assignment on array corrupted elements' \
	"(got a[0].bar=${a[0].bar}, a[1]=${a[1]})"
unset a
typeset -A a
a[x]=1
a.bar=baz
exp='typeset -A a=([0]=(bar=baz) [x]=1)'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'subvariable assignment on associative array did not target subscript 0' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset a

# ======
# Converting an indexed array to an associative array must preserve
# nested array and compound element values.
# https://github.com/ksh93/ksh/issues/148
unset a
a=((a b) (c))
typeset -A a
exp='typeset -A a=([0]=(a b) [1]=(c) )'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'typeset -A conversion lost nested array element values' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
[[ ${a[0][1]} == b && ${a[1][0]} == c ]] || err_exit 'typeset -A conversion lost nested array elements' \
	"(got a[0][1]=${a[0][1]}, a[1][0]=${a[1][0]})"
unset a
a=((x=1) (y=2))
typeset -A a
exp='typeset -A a=([0]=(x=1) [1]=(y=2))'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'typeset -A conversion lost compound element values' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
[[ ${a[0].x} == 1 && ${a[1].y} == 2 ]] || err_exit 'typeset -A conversion lost compound element fields' \
	"(got a[0].x=${a[0].x}, a[1].y=${a[1].y})"
unset a
a=(( (x=1) (y=2) ) ( (z=3) ))
typeset -A a
exp='typeset -A a=([0]=((x=1) (y=2)) [1]=((z=3)) )'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'typeset -A conversion lost deeply nested element values' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset a

# ======
# Appending a compound or array value list with explicit subscripts to
# an indexed array must preserve the array type and its existing elements.
# https://github.com/ksh93/ksh/issues/148
unset a
a=((a b) (c))
a+=([1]=([blah]=x))
exp='typeset -a a=((a b) (c) ([blah]=x) )'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'appending subscripted compound value converted indexed array' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
[[ ${a[0][1]} == b && ${a[1][0]} == c && ${a[2][blah]} == x ]] ||
	err_exit 'appending subscripted compound value lost indexed array elements' \
	"(got a[0][1]=${a[0][1]}, a[1][0]=${a[1][0]}, a[2][blah]=${a[2][blah]})"
(( ${#a[@]} == 3 )) || err_exit "appending subscripted compound value gave ${#a[@]} elements, expected 3"
unset a
a=(0 1 2)
a+=([1]=([blah]=x))
exp='typeset -a a=(0 1 2 ([blah]=x) )'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'appending subscripted compound value to flat indexed array failed' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset a
typeset -A a=([x]=1)
a+=([1]=([blah]=x))
exp='typeset -A a=([1]=([blah]=x) [x]=1)'
got=$(typeset -p a)
[[ $got == "$exp" ]] || err_exit 'appending subscripted compound value to associative array failed' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset a

# ======
# Ksh should handle large indexed arrays without crashing
got=$( (
	set +x
	ulimit -c 0 2>/dev/null  # Fork to avoid crashing the parent test script
	typeset -a fire[400]
	typeset -a fire=($(awk -v ORS= 'BEGIN { for(i=0;i<398;i++) print "Example_Sentence_Made_Elongated_For_Arbitrary_Benchmarking "; }'))
	fire_new=$(awk -v ORS= 'BEGIN { for(i=0;i<398;i++) print "Secondary_Sentence_Made_Elongated_For_Arbitrary_Benchmarking "; }')
	quux()
	(
		typeset -a fire=($fire_new)
		: ${fire[*]}
	)
	for ((i=0; i!=10000; i++))
	do	quux
	done
) 2>&1 )
ret=$?
((ret==0)) || err_exit "creating large indexed arrays doesn't work correctly (got exit status $ret, output $(printf %q "$got"))"

# ======
# Closing a function scope inside a virtual subshell must discard saved
# variables belonging to that scope instead of restoring them into a freed
# scope dictionary.
(
	function f_scopeclose
	{
		typeset -A a_scopeclose
		a_scopeclose[one]=(colour=red)
		nameref n_scopeclose=a_scopeclose[missing]
		unset n_scopeclose
		unset a_scopeclose
	}
	f_scopeclose
) || err_exit 'closing function scope with saved associative array in virtual subshell failed'

# ======
# Replacing a compound indexed array element in a nested virtual subshell
# must not corrupt the shared element node's dictionary link.
(
	z=()
	z.bar[0]=hello
	z.bar[1]=(x=4 y=5)
	( z.bar[1]=yes )
	[[ ${z.bar[0]} == hello && ${z.bar[1].x} == 4 && ${z.bar[1].y} == 5 ]]
) || err_exit 'compound indexed array element corrupted in nested virtual subshell'

# ======
# Unsetting an associative array element created in an enclosing virtual
# subshell must not treat its saved copy as belonging to the current one.
got=$(
	typeset -A a_nested_scope
	a_nested_scope[u]=( [x]=( [p]=one ) )
	(
		unset 'a_nested_scope[u]'
		print "inner=${a_nested_scope[u]+set}"
	)
	print "outer=${a_nested_scope[u]+set}"
)
exp=$'inner=\nouter='
[[ $got == "$exp" ]] || err_exit 'nested associative array element unset in nested virtual subshell failed' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# 'print -v' on an integer or float array must not output raw binary data
unset ar
integer -a ar
ar+=( 4 )
ar+=( 5 6 )
exp=$'(\n\t4\n\t5\n\t6\n)'
got=$(print -v ar)
[[ $got == "$exp" ]] || err_exit 'print -v not working for integer arrays' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# Reading a nonexistent array element in arithmetic must not create it
# (and must yield 0, not uninitialised memory).
unset A
integer -A A
(( A[a] ))
[[ -z ${!A[@]} ]] || err_exit '(( A[a] )) should not create element a of A' \
	"(created elements: ${!A[@]})"
[[ $((A[b])) == 0 ]] || err_exit 'reading a nonexistent associative element in arithmetic should give 0' \
	"(got $((A[b])))"
[[ -z ${!A[@]} ]] || err_exit 'reading a nonexistent associative element in arithmetic created it' \
	"(created elements: ${!A[@]})"
unset A
integer -a A
[[ $((A[3])) == 0 ]] || err_exit 'reading a nonexistent indexed element in arithmetic should give 0' \
	"(got $((A[3])))"
[[ -z ${!A[@]} ]] || err_exit 'reading a nonexistent indexed element in arithmetic created it' \
	"(created elements: ${!A[@]})"

# ======
# Subscripts in assignments should not be doubly evaluated.
integer i=0
typeset -i a[i++]=5
typeset -i a[i++]=7
[[ ${a[0]} == 5 && ${a[1]} == 7 && $i == 2 ]] || err_exit 'typeset -i a[i++]=v gave wrong elements' \
	"or evaluated subscript twice (a=${a[*]}, i=$i)"
unset a i

# ======
END_TESTS
