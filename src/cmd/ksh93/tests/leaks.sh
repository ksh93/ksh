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
#          atheik <14833674+atheik@users.noreply.github.com>           #
#                  Lev Kujawski <int21h@mailbox.org>                   #
#                                                                      #
########################################################################

. "${SHTESTS_COMMON:-${0%/*}/_common}"

if	((SHELL_ASAN && !SHELL_LSAN))
then	warning "ksh was compiled with ASan and LSan is disabled or unavailable; skipping tests"
	exit 0
fi

# Determine method for running tests.
# For LeakSanitizer, looping isn't required so getmem() is irrelevant.
if	((SHELL_LSAN))
then	getmem()
	{
		return 0
	}
# On Linux, we can use /proc to get byte granularity for vsize (field 23).
elif	[[ -f /proc/$$/stat && $(uname) == Linux ]]
then	getmem()
	{
		print $(( $(cut -f 23 -d ' ' </proc/$$/stat ) / 1024 ))
	}
# On UnixWare, read the process virtual size with ps
elif	[[ $(uname) == UnixWare ]] &&
	n=$(ps -o vsz= -p "$$" 2>/dev/null) &&
	let "($n) == ($n) && n > 0"
then	getmem()
	{
		ps -o vsz= -p "$$"
	}
# Otherwise, make do with the nonstandard 'rss' (real resident size) keyword
# of the 'ps' command (the standard 'vsz', virtual size, is not usable).
elif	n=$(ps -o rss= -p "$$" 2>/dev/null) &&
	let "($n) == ($n) && n > 0" 2>/dev/null
then	getmem()
	{
		ps -o rss= -p "$$"
	}
else	warning 'cannot find method to measure memory usage; skipping tests'
	exit 0
fi

# Parameters for test blocks.
# Intended to cope with all non-deterministic OS memory management artefacts.
#
# Theory: if we can get a sequence of $min_good_blocks blocks of $block_iter iterations without the memory state changing,
# then we can safely assume it's not a memory leak, break the loop, and consider the test succeeded. To allow for
# unpredictable OS memory management artefacts, that sequence is allowed to occur anywhere within $max_iter iterations.
# This speeds up the tests, as successful tests can bow out at $((min_good_blocks * block_iter)) iterations if they're
# lucky. If the OS decides to randomly grow the memory heap, it may take more tries, but hopefully not more than
# $max_iter iterations. If the loop counter reaches $max_iter, then we assume a memory leak and throw a test failure.

if	((SHELL_LSAN))
then	typeset -ir max_iter=2 block_iter=1 min_good_blocks=1		# LSan only needs one run
else	typeset -ir max_iter=65536 block_iter=128 min_good_blocks=16
fi

# Set up test block construct.
# Known leaks can be marked known=y to turn them into non-fail warnings.
#
# Usage:
#	TEST	title='description' [ known=y [ url=<issue tracker URL> ] ]
#		<optional preparatory commands>
#	DO
#		<test payload commands>
#	DONE
#
# To avoid messing up $LINENO, aliases should not contain newline characters.
# To keep things readable, backslash line continuation is used instead.

typeset .lt	# create lt (leak test) namespace for internal variables
typeset -i .lt.before=0 .lt.after=0 .lt.total=0 .lt.good=0 .lt.i=0 .lt.j=0
alias TEST=\
'for .lt.i in 1; do '\
'	unset -v known url; '
	# optional preparatory commands go here
alias DO=\
'	if	[[ -v known && ! -v DEBUG ]]; '\
'	then	warning "skipping test for known leak \"$title\";" '\
'			"export DEBUG=y to test" ${url:+"and help us fix it at: $url"}; '\
'		break; '\
'	fi; '\
'	.lt.before=$(getmem) .lt.good=0 .lt.total=0; '\
'	for ((.lt.i = 0; .lt.i < max_iter; .lt.i += block_iter)); '\
'	do	for ((.lt.j = 0; .lt.j < block_iter; .lt.j++)); '\
'		do '
			# test payload commands go here
alias DONE=\
'		done; '\
'		.lt.after=$(getmem); '\
'		if	((.lt.after <= .lt.before)); '\
'		then	((.lt.good++ == min_good_blocks)) && break; '\
'		else 	((.lt.good = 0)); '\
'			((.lt.total += (.lt.after - .lt.before))); '\
'			.lt.before=$(getmem); '\
'		fi; '\
'	done; '\
'	if	((.lt.i >= max_iter)); '\
'	then	if	[[ -v known ]]; '\
'		then	err_exit "known leak: $title: leaked approx ${.lt.total} KiB after ${.lt.i} iterations" '\
'				${url:+"-- help us fix it at: $url"}; '\
'		else	err_exit "$title: leaked approx ${.lt.total} KiB after ${.lt.i} iterations"; '\
'		fi; '\
'	elif	[[ -v known ]]; '\
'	then	warning "did not detect known leak \"$title\": succeeded after ${.lt.i} iterations)" ${url:+"-- see: $url"}; '\
'	elif	[[ -v DEBUG ]]; '\
'	then	_message "$LINENO" "[DEBUG] test \"$title\" succeeded after ${.lt.i} iterations"; '\
'	fi; '\
'done'

# For testing enum types.
enum Test1_t=(lorem ipsum dolor sit amet consectetur adipiscing elit curabitur scelerisque massa nec diam fermentum tempor)

# A long-ish string value.
typeset -r longval="a value that is long enough to cross the threshold for the detection of a memory leak in case one exists"

# ____ Begin memory leak tests ____

TEST	title='variable value reset'
	integer i=0
	u=foo
DO
	u=$((++i))
DONE

# data for the next two tests...
data="(v=;sid=;di=;hi=;ti='1328244300';lv='o';id='172.3.161.178';var=(k='conn_num._total';u=;fr=;l='Number of Connections';n='22';t='number';))"
read -C stat <<< "$data"

while	:
do	print -r -- "$data"
done | \
TEST	title='read -C when deleting compound variable'
DO	read -u$n -C stat
DONE {n}<&0-

TEST	title='read -C when using <<<'
DO
	read -C stat <<< "$data"
DONE

unset data stat

# ======
# Unsetting an associative array shouldn't cause a memory leak
# See https://www.mail-archive.com/ast-users@lists.research.att.com/msg01016.html
TEST	title='unset of associative array'
	typeset -A stuff
DO
	unset stuff[xyz]
	typeset -A stuff[xyz]
	stuff[xyz][elem0]="data0"
	stuff[xyz][elem1]="data1"
	stuff[xyz][elem2]="data2"
	stuff[xyz][elem3]="data3"
	stuff[xyz][elem4]="data4"
DONE

# https://github.com/ksh93/ksh/issues/94
TEST	title='defining associative array in subshell'
DO
	(typeset -A foo=([a]=1 [b]=2 [c]=3))
	(typeset -Ai foo=([a]=1 [b]=2 [c]=3))
DONE

TEST	title='defining and unsetting associative array in subshell'
DO
	(typeset -A foo=([a]=1 [b]=2 [c]=3); unset foo)
	(typeset -Ai foo=([a]=1 [b]=2 [c]=3); unset foo)
DONE

TEST	title='unsetting associative array in subshell'
	typeset -A foo=([a]=1 [b]=2 [c]=3)
DO
	(unset foo)
DONE
unset foo

# ======
# Memory leak when resetting PATH and clearing hash table
# ...test for leak:
TEST	title='PATH reset before PATH search'
DO
	PATH=/dev/null true	# set/restore PATH & clear hash table
	command -v ls		# do PATH search, add to hash table
DONE >/dev/null
# ...test for another leak that only shows up when building with nmake:
TEST	title='PATH reset'
DO
	PATH=/dev/null true	# set/restore PATH & clear hash table
DONE >/dev/null

# ======
# Defining a function in a virtual subshell
# https://github.com/ksh93/ksh/issues/114

TEST	title='ksh function defined in virtual subshell'
	unset -f foo
DO
	(function foo { :; }; foo)
DONE

TEST	title='POSIX function defined in virtual subshell'
	unset -f foo
DO
	(foo() { :; }; foo)
DONE

# Unsetting a function in a virtual subshell

TEST	title='ksh function unset in virtual subshell'
	function foo { echo bar; }
DO
	(unset -f foo)
DONE

TEST	title='POSIX function unset in virtual subshell'
	foo() { echo bar; }
DO
	(unset -f foo)
DONE

TEST	title='ksh function defined and unset in virtual subshell'
DO
	(function foo { echo baz; }; unset -f foo)
DONE

TEST	title='POSIX function defined and unset in virtual subshell'
DO
	(foo() { echo baz; }; unset -f foo)
DONE

# ======
# Function execution abandoned by a jump out of a virtual subshell

TEST	title='functions abandoned by exit in virtual subshells'
DO
	integer leak_i
	for((leak_i=0; leak_i<16; leak_i++))
	do
		( function leak_exit_f { exit 1; }; leak_exit_f )
	done
DONE

TEST	title='function EXIT trap action that exits'
DO
	x=$(
		function leak_xt_f { trap "exit 0 # $longval" EXIT; }
		leak_xt_f
	)
DONE

# ======
# Sourcing a dot script in a virtual subshell

TEST	title='script dotted in virtual subshell'
	echo 'echo "$@"' > $tmp/dot.sh
DO
	(. "$tmp/dot.sh" dot one two three >/dev/null)
DONE

TEST	title='script sourced in virtual subshell'
	echo 'echo "$@"' > $tmp/dot.sh
DO
	(source "$tmp/dot.sh" source four five six >/dev/null)
DONE

# ======
# Multiple leaks when using arrays in functions (Red Hat #921455)
# Fix based on: https://src.fedoraproject.org/rpms/ksh/blob/642af4d6/f/ksh-20120801-memlik.patch

TEST	title='associative array in function'
	function _hash
	{
		typeset w=([abc]=1 [def]=31534 [xyz]=42)
		print -u2 $w 2>&-
		# accessing the var will leak
	}
DO
	_hash
DONE

TEST	title='indexed array in function'
	function _array
	{
		typeset w=(1 31534 42)
		print -u2 $w 2>&-
		# unset w will prevent leak
	}
DO
	_array
DONE

TEST	title='indexed compound array in function called by command substitution'
	function _comsub_indexed_array
	{
		typeset -a a=( [0]=(x=1) [1]=(x=2) )
	}
DO
	state=$(_comsub_indexed_array)
DONE

TEST	title='associative compound array in function called by command substitution'
	function _comsub_assoc_array
	{
		typeset -A a=( [u]=(x=1) [v]=(x=2) )
	}
DO
	state=$(_comsub_assoc_array)
DONE

TEST	title='unset associative compound array element in command substitution'
	function _comsub_unset_array_element
	{
		typeset -A a=( [u]=(x=1) [v]=(x=2) )
		unset 'a[u]'
	}
DO
	state=$(_comsub_unset_array_element)
DONE

TEST	title='nested associative array in function called by command substitution'
	function _comsub_nested_assoc_array
	{
		typeset -A a=( [key1]=( [key2]=val2 ) )
	}
DO
	state=$(_comsub_nested_assoc_array)
DONE

TEST	title='nested indexed array in local compound after failed lookup'
	function _nested_indexed_lookup
	{
		compound c
		c.a=((x))
		: ${c.a[1][0]}  # grow the array and leave a nonzero subscript
	}
DO
	_nested_indexed_lookup
DONE

TEST	title='compound array append in a local compound'
	function _compound_append
	{
		compound c
		compound -a c.attrs
		c.attrs+=(name=x)
	}
DO
	_compound_append
DONE

TEST	title='4-D compound array assignment in virtual subshells'
	compound -a leak4d
	function _set4d { leak4d=( [1][1][1][1]=(integer a=1) ); }
DO
	(_set4d); (_set4d)
DONE

TEST	title='redeclaring associative array in command substitution'
DO
	state=$(typeset -A leakarr=( [a]=AAAA ); typeset -A leakarr=( [a]=7 ))
DONE

# ======
# Memory leak in typeset (Red Hat #1036470)
# Fix based on: https://src.fedoraproject.org/rpms/ksh/blob/642af4d6/f/ksh-20120801-memlik3.patch
# The fix was backported from ksh 93v- beta.

TEST	title='typeset in function called by command substitution'
	function myFunction
	{
		typeset toPrint="something"
		echo "${toPrint}"
	}
DO
	state=$(myFunction)
DONE

# ======
# Check that unsetting an alias frees both the node and its value

TEST	title='unalias'
	integer i=0
DO
	alias "test$i=command$i"
	unalias "test$i"
	((i++))
DONE

# ======
# Check that 'unalias -a' frees both the nodes and their values.
# Since 'unalias -a' also removes the aliases used by the test harness, save and restore them.

TEST	title='unalias -a'
	integer i=0
	saved_aliases=$(alias -p)
DO
	alias "test$i=command$i"
	unalias -a
	((i++))
DONE
eval "$saved_aliases"

# ======
# Red Hat bug rhbz#982142: command substitution leaks

# case1: Nested command substitutions
# (reportedly already fixed in 93u+, but let's keep the test)
TEST	title='nested command substitutions'
DO
	a=`true 1 + \`true 1 + 1\``	# was: a=`expr 1 + \`expr 1 + 1\``
DONE

# case2: Command alias
TEST	title='alias in command substitution'
	alias ls='true -ltr'		# was: alias ls='ls -ltr'
DO
	eval 'a=`ls`'
DONE
unalias ls

# case2b: Alias at the very end of the input (at EOF, with no following
# delimiter) in eval; this used to leak a stream per iteration
TEST	title='alias at end of eval string'
	alias ls='true -ltr'
DO
	eval 'ls'
DONE
unalias ls

# case3: Function call via autoload
TEST	title='function call via autoload in command substitution'
	cat >$tmp/func1 <<-\EOF
	function func1
	{
	    echo "func1 call";
	}
	EOF
	FPATH=$tmp
	autoload func1
DO
	a=`func1`
DONE; unset FPATH

# A function autoload loop used to leak the function file path name and the
# loop detection tree nodes. https://github.com/ksh93/ksh/issues/136
TEST	title='function autoload loop detection'
	mkdir $tmp/autoload-loop
	print self >$tmp/autoload-loop/self
DO
	(FPATH=$tmp/autoload-loop; self) 2>/dev/null
DONE
rm -rf $tmp/autoload-loop

# ======

# add some random utilities to the hash table to detect memory leak on hash table reset when changing PATH
random_utils=(chmod cp mv awk sed diff comm cut sort uniq date env find mkdir rmdir pr sleep)
save_PATH=$PATH

TEST	title='clear hash table (hash -r) in main shell'
DO
	hash -r
	hash "${random_utils[@]}"
DONE

TEST	title='set PATH value in main shell'
DO
	PATH=/dev/null
	PATH=$save_PATH
	hash "${random_utils[@]}"
DONE

TEST	title='run command with preceding PATH assignment in main shell'
DO
	PATH=/dev/null command true
DONE

TEST	title='set PATH attribute in main shell'
DO
	typeset -A PATH
	unset PATH
	PATH=$save_PATH
	hash "${random_utils[@]}"
DONE

TEST	title='unset PATH in main shell'
DO
	unset PATH
	PATH=$save_PATH
	hash "${random_utils[@]}"
DONE

TEST	title='clear hash table (hash -r) in subshell'
	hash "${random_utils[@]}"
DO
	(hash -r)
DONE

TEST	title='set PATH value in subshell'
DO
	(PATH=/dev/null)
DONE

TEST	title='run command with preceding PATH assignment in subshell'
DO
	(PATH=/dev/null command true)
DONE

TEST	title='set PATH attribute in subshell'
DO
	(readonly PATH)
DONE

TEST	title='unset PATH in subshell'
DO
	(unset PATH)
DONE

TEST	title='hash in command substitution followed by PATH reset'
DO
	x=$(hash cut)
	PATH=/dev/null
	PATH=$save_PATH
DONE

TEST	title='set FPATH value in subshell'
DO
	unset FPATH
	FPATH=$PWD
	(unset FPATH; FPATH=$PWD; :)
DONE
unset FPATH

# ======
# Test for a memory leak after 'cd' (in relation to $PWD and $OLDPWD)
TEST	title='PWD and/or OLDPWD changed by cd'
DO
	cd /tmp 2>/dev/null || cd /
	cd - > /dev/null
	PWD=/foo
	OLDPWD=/bar
	cd /bin
	cd /usr 2>/dev/null || cd /
	cd /dev
	cd /dev
	cd - > /dev/null
	unset OLDPWD PWD
	cd /bin
	cd "$tmp"
DONE

# ======
TEST	title='variable with predefined discipline function in subshell'
DO
	(SECONDS=1)
	(LANG=C_EU)
	(SECONDS=1; LANG=C_EU)
	(LC_NUMERIC=C_EU)
	(IFS=foobar)
DONE

TEST	title='function-local SECONDS in command substitutions'
	function _local_seconds { typeset SECONDS=0; :; }
DO
	for ((_n=0; _n<16; _n++))
	do	x=$(_local_seconds)
	done
DONE

# ======
TEST title='showing --man info'
DO
	set --man >/dev/null 2>&1
	ulimit --man >/dev/null 2>&1
DONE

# ======
# Possible memory leak when using the += operator on variables
# in an invocation-local scope.
bintrue=$(PATH=${DEFPATH:-$(getconf PATH)}; whence -p true)
testfunc() { true; }
alias testalias=testfunc
TEST title='+= operator used before command'
DO
	baz=bar
	baz+=baz :          # Special builtin
	baz+=foo true       # Regular builtin
	baz+=foo "$bintrue" # External command
	baz+=foo testfunc   # Function
	baz+=foo testalias  # Alias
	unset baz
DONE

# ======
TEST	title='assigning and comparing enum rvalue in arithmetic'
	Test1_t foo
DO
	(((foo = amet) && foo == amet && foo != fermentum))
DONE

# ======
# Assigning to a zero-filled or right-justified variable used to leak the
# previous value because nv_putval() allocated a fresh buffer instead of
# reusing or freeing the old one.
TEST	title='assign to zero-filled and right-justified variables'
	typeset -Z8 zfill=0
	typeset -R5 rjust=0
DO
	(( zfill++ ))
	(( rjust++ ))
DONE; unset zfill rjust

# ======
TEST	title='running external command by default path'
DO
	command -px true
DONE

# ======
TEST	title='trap and command substitution'
	trap ': long-enough trap action to detect the leak' USR1
DO
	v=`echo a`
	v=$(echo a)
	(echo a)
DONE >/dev/null
trap - USR1

# ======
# https://github.com/ksh93/ksh/issues/995
TEST	title='printf date/time formatting with user-supplied date/time'
	export date
DO
	printf -v date '%(%K.%3N)T'
	printf -v jday '%(%j)T' "${date}"
DONE
unset date jday

# ======
# Converting any type of scalar variable to an associative array leaked the old scalar value.
TEST	title='typeset -A on scalar variable'
DO
	tvar=loremipsum
	typeset -A tvar
	unset tvar
	typeset -i tvar=42
	typeset -A tvar
	unset tvar
	typeset -b tvar=abc
	typeset -A tvar
	unset tvar
	typeset -F tvar=3.14159
	typeset -A tvar
	unset tvar
DONE

# ======
# Converting an associative array to upper or lower case leaked the old element values.
TEST	title='case mapping of associative array values'
DO
	typeset -A -u tvar=( [x]=$longval )
	unset tvar
	typeset -A -l tvar=( [x]=$longval )
	unset tvar
DONE

# Case mapping an array with nested arrays or compound variables leaked their tables.
TEST	title='case mapping of nested array values'
DO
	typeset -A -u tvar=( [a]=( [A]=$longval ) [b]=( x=$longval ) )
	unset tvar
	typeset -A -l tvar=( [a]=( [A]=$longval ) [b]=( x=$longval ) )
	unset tvar
DONE

# ======
# Assigning to a binary variable leaked the buffer holding the previous value.
b=VGhlIHF1aWNrIGJyb3duIGZveCBqdW1wcyBvdmVyIHRoZSBsYXp5IGRvZy4gMDEyMzQ1Njc4OWFiY2RlZiE=
TEST	title='reassign a binary variable'
DO
	typeset -b tvar=$b
	tvar=$b
	unset tvar
DONE

TEST	title='append to a binary variable'
DO
	typeset -b tvar=$b
	tvar+=$b
	unset tvar
DONE
unset b

# ======
# Former leaks involving shell discipline functions in combination with subshells

TEST title='assign to a variable with shell disciplines in a subshell'
	unset foo
	foo.get() { :; }
	foo.getn() { :; }
	foo.set() { :; }
	foo.unset() { :; }
DO
	(foo="a sufficiently long value to cross the threshold for the detection of a memory leak in case one should exist")
DONE

TEST title='assign to a special variable with shell disciplines in a subshell'
	PATH.get() { :; }
	PATH.getn() { :; }
	PATH.set() { :; }
	PATH.unset() { :; }
DO
	(PATH="a sufficiently long value to cross the threshold for the detection of a memory leak in case one should exist")
DONE; unset -f PATH.get PATH.getn PATH.set PATH.unset

TEST title='assign to an enum variable with shell disciplines in a subshell'
	unset foo
	Test1_t foo
	foo.get() { :; }
	foo.getn() { :; }
	foo.set() { :; }
	foo.unset() { :; }
DO
	(foo=adipiscing)
DONE

TEST title='assign an invalid value to an enum variable with shell disciplines in a subshell'
	unset foo
	Test1_t foo
	foo.get() { :; }
	foo.getn() { :; }
	foo.set() { :; }
	foo.unset() { :; }
DO
	(foo=BADVAL) 2>/dev/null
DONE

# ... the same tests again, but now with the functions defined within the subshells

TEST title='assign to a variable with shell disciplines defined in a subshell'
	unset foo
DO
	(
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo=$longval
	)
DONE

TEST title='assign to a special variable with shell disciplines defined in a subshell'
DO
	(
		PATH.get() { :; }
		PATH.getn() { :; }
		PATH.set() { :; }
		PATH.unset() { :; }
		PATH=$longval
	)
DONE; unset -f PATH.get PATH.getn PATH.set PATH.unset

TEST title='assign to an enum variable with shell disciplines defined in a subshell'
	unset foo
DO
	(
		Test1_t foo
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo=adipiscing
	)
DONE

TEST title='assign an invalid value to an enum variable with shell disciplines defined in a subshell'
	unset foo
DO
	(
		Test1_t foo
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo=$longval
	) 2>/dev/null
DONE

# ... the same tests again, but now with indexed array assignments

TEST title='assign to an indexed array with shell disciplines defined in a subshell'
	unset foo
DO
	(
		typeset -a foo
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo[3]=$longval
	)
DONE

TEST title='assign to a special indexed array with shell disciplines defined in a subshell'
DO
	(
		typeset -a PATH
		PATH.get() { :; }
		PATH.getn() { :; }
		PATH.set() { :; }
		PATH.unset() { :; }
		PATH[3]=$longval
	)
DONE; unset -f PATH.get PATH.getn PATH.set PATH.unset

TEST title='assign to an enum indexed array with shell disciplines defined in a subshell'
	unset foo
DO
	(
		Test1_t -a foo
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo[3]=adipiscing
	)
DONE

TEST title='assign an invalid value to an enum indexed array with shell disciplines defined in a subshell'
	unset foo
DO
	(
		Test1_t -a foo
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo[3]=$longval
	) 2>/dev/null
DONE

# ... the same tests again, but now with associative array assignments

TEST title='assign to an associative array with shell disciplines defined in a subshell'
	unset foo
DO
	(
		typeset -A foo
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo[abc]=$longval
	)
DONE

TEST title='assign to a special associative array with shell disciplines defined in a subshell'
DO
	(
		typeset -A PATH
		PATH.get() { :; }
		PATH.getn() { :; }
		PATH.set() { :; }
		PATH.unset() { :; }
		PATH[abc]=$longval
	)
DONE; unset -f PATH.get PATH.getn PATH.set PATH.unset

TEST title='assign to an enum associative array with shell disciplines defined in a subshell'
	unset foo
DO
	(
		Test1_t -A foo
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo[abc]=adipiscing
	)
DONE

TEST title='assign an invalid value to an enum associative array with shell disciplines defined in a subshell'
	unset foo
DO
	(
		Test1_t -A foo
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo[abc]=$longval
	) 2>/dev/null
DONE

# ======
TEST title='redefine the shell disciplines of an indexed array in a subshell'
	unset foo
DO
	typeset -a foo
	foo[1]=one
	foo.get() { :; }
	foo.getn() { :; }
	foo.set() { :; }
	foo.unset() { :; }
	(
		foo.get() { :; }
		foo.getn() { :; }
		foo.set() { :; }
		foo.unset() { :; }
		foo[2]=$longval
	)
DONE

# ======
# A script file without a #! path is executed by reinitialising the shell in a
# forked child instead of starting a new shell (see sh_reinit()). Check that
# reinitialising does not leak memory. Only test this under LeakSanitizer, as
# measuring memory usage is unreliable due to one-off allocator growth. This
# test isn't compatible with gcov profile generation.
#
# Also assign the result of a command substitution before reinitialising
# (_ri_dummy=$(true)), as that marks the variable as not owning its value
# (NV_NOFREE), which previously made sh_reinit() skip freeing the variable
# node. Perform a pattern match as well, which allocates the .sh.match
# Vmalloc region that sh_reinit() used to leak.
has_gcov() {
	whence -q readelf || return 0  # Skip if readelf cannot validate the binary
	[[ -n $(readelf -s "$SHELL" | grep "__gcov") ]] && return 0
	return 1
}
if	((SHELL_LSAN)) && ! has_gcov
then	cat > reinit_loop.sh <<-'EOF'
	if	[[ -v _ri_n ]]
	then	_ri_n=$((_ri_n + 1))
	else	_ri_n=0
	fi
	_ri_dummy=$(true)
	[[ abc == a* ]]
	export _ri_n
	if	(( _ri_n < 1 ))
	then	exec "$0"
	fi
	EOF
	chmod +x reinit_loop.sh
	got=$(./reinit_loop.sh) || err_exit 'executing a script without a #! path failed'
	rm -f reinit_loop.sh
fi

# ======
# Check that reinitialising the shell releases state owned by namerefs,
# type definitions, functions and fixed-size arrays. This can only be
# tested with LeakSanitizer.
if	((SHELL_LSAN)) && ! has_gcov
then	cat > reinit_leak.sh <<-'EOF'
	:
	EOF
	chmod +x reinit_leak.sh
	for src in \
		"( typeset -A a; a[3]=AAAA; a[3]=BB ); :" \
		"function f { typeset -A a; a=([1]=1 [3]=4 [xyz]=xyz); a+=([2]=2 [3]=3 [foo]=bar); ./reinit_leak.sh; }; ( f )" \
		"typeset -a a; nameref n=a[1]" \
		"typeset -n _=target; target=hello" \
		"function .sh.math.add x y { .sh.value=x+y; }" \
		"compound cx; typeset -a cx.ar[4][4]; print -v cx >/dev/null; print -v cx | read -C l" \
		"typeset -T LeakMethod_t=(typeset x; integer y=5; function x.getn { ((.sh.value=++_.y)); })" \
		$'typeset -T LeakHelp_t=(\n\tlength()\n\t{\n\t\t:\n\t}\n\ttypeset -fh \'distance from the origin\' length\n)' \
		"typeset -T LeakValue_t=(integer .=-1; _='%F%H')" \
		"typeset -T Box_t=(float x=2; float y=4; comvar=(top=8 bottom=9)); typeset -T Cube_t=(Box_t _=(y=5); float z=1)" \
		"typeset -T Pt_t=(float x=1); typeset -T Pt_t=(Pt_t _=(x=3); float z=2)"
	do	got=$(ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=1" \
			"$SHELL" -c "$src; ./reinit_leak.sh" 2>&1) ||
			err_exit "leak or crash on reinitialising shell: $(printf %q "$src")" \
				"(got $(printf %q "$got"))"
		[[ $got != *Sanitizer* ]] ||
			err_exit "leak or crash on reinitialising shell: $(printf %q "$src")" \
				"(got $(printf %q "$got"))"
	done
	rm -f reinit_leak.sh
fi

# ======
# An error while walking a compound variable tree must restore the variable
# tree state before propagating the error, or the enclosing function scope
# leaks when the shell is reinitialised for a script without a #! path.
if	((SHELL_LSAN && SHOPT_NAMESPACE)) && ! has_gcov
then	cat > reinit_leak.sh <<-'EOF'
	:
	EOF
	cat > walk_tree_leak.sh <<-'EOF'
	(
	namespace LeakWalkNS
	{
		function g
		{
			nameref d=$1
			typeset -A d.l1
			a=-
			typeset -A d.l1["$a"].l2
			typeset -A d.l1["$a"].l2["$a"].l3
			typeset -A d.l1["$a"].l2["$a"].l3["$a"].entries
			d.l1["$a"].l2["$a"].l3["$a"].entries[abcd]=(
				name=abcd
				typeset -a xlfd=(AAAA BBBB)
			)
			print -r -- "${d.l1["$a"]}"
		}
		function f
		{
			mytree_local=()
			g mytree_local
		}
		f
		./reinit_leak.sh
	}
	)
	:
	EOF
	chmod +x reinit_leak.sh
	got=$(ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=1" \
		"$SHELL" ./walk_tree_leak.sh 2>&1) ||
		err_exit "leak on error while walking a compound variable tree: $(printf %q "$got")"
	[[ $got != *Sanitizer* ]] ||
		err_exit "leak on error while walking a compound variable tree: $(printf %q "$got")"
	rm -f reinit_leak.sh walk_tree_leak.sh
fi

# ======
# Discarding a namespace table must release all indexed array elements,
# not just the current element.
if	((SHELL_LSAN && SHOPT_NAMESPACE)) && ! has_gcov
then	cat > reinit_leak.sh <<-'EOF'
	:
	EOF
	chmod +x reinit_leak.sh
	got=$(ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=1" \
		"$SHELL" -c "( namespace LeakNS { typeset -a a=(AAAA BBBB); }; ./reinit_leak.sh )" 2>&1) ||
		err_exit "leak discarding a namespace indexed array: $(printf %q "$got")"
	[[ $got != *Sanitizer* ]] ||
		err_exit "leak discarding a namespace indexed array: $(printf %q "$got")"
	rm -f reinit_leak.sh
fi

# ======
# Trap actions that call exit make sh_trap() longjmp out of the subshell
# exit code that runs them, which used to skip freeing the action.

TEST	title='EXIT trap that calls exit in a subshell'
DO
	( trap "exit 0 # $longval" 0; exit 1 )
DONE

TEST	title='ERR trap action that exits'
DO
	x=$(
		set -e
		trap "exit 1 # $longval" ERR
		false
	)
DONE

# ======
# Calling a .sh.math.* function in a command substitution creates temporary
# namerefs for its parameters; these used to be leaked when the subshell
# exited because the parameter nodes were moved to the subshell scope before
# they could be unset and freed.
TEST	title='math function call in command substitution'
	function .sh.math.add x y { .sh.value=x+y; }
DO
	got=$(typeset -i z; z='add(2,3)')
DONE; unset -f .sh.math.add

# ======
# A readonly integer associative array created in a command substitution used
# to lose (leak) its element values when the subshell exited.
TEST	title='readonly integer associative array in command substitution'
DO
	got=$(typeset -r -A -i arr=([a]=10 [b]=20 [c]=30 [d]=40 [e]=50))
DONE

# ======
# A tracked alias to a path-bound builtin (in SH_CMDLIB_DIR) leaked the path
# component's builtin-lib buffer when the alias was removed.
TEST	title='tracked alias to a path-bound builtin'
DO
	got=$(PATH=/opt/ast/bin:$PATH; command -v getconf)
DONE

# ======
# Unsetting a variable with a discipline function leaked the discipline
# handle and the function definition node.
TEST	title='unset variable with discipline function'
DO
	float x
	x.getn() { .sh.value=1; }
	unset x
DONE

# ======
# Function stacks leaked when defining and unsetting shell functions

# The stack on which a function body was compiled was leaked when the
# function was defined in a command substitution.
TEST	title='function definition in command substitution'
DO
	got=$(function f { :; })
DONE

# Redefining a function in a command substitution leaked the old body stack.
TEST	title='function redefinition in command substitution'
DO
	got=$(function f { :; }; function f { :; })
DONE

# A nested function definition leaked its body stack when its parent was freed.
TEST	title='nested function definition in command substitution'
DO
	got=$(function f { function g { :; }; })
DONE

# A function that was called before being unset leaked its body stack.
TEST	title='function call before unset'
DO
	eval 'function f { :; }; f; unset -f f'
DONE

# ======

TEST	title='compound array element created in a virtual subshell'
DO
	( typeset -a foo; foo[1]=(x=3) )
DONE

# ======

TEST	title='unset of associative array with grown nested indexed arrays'
DO
	typeset -A a
	integer i j
	for ((i=0; i<2; i++))
	do	for ((j=0; j<5; j++))
		do	a[i][j]=$j
		done
	done
	a[1][5]=5
	unset a
DONE

TEST	title='unset of associative array with compound-assigned grown nested arrays'
DO
	typeset -A a
	a[0]=( 0 1 2 3 4 )
	a[1]=( 0 1 2 3 4 )
	a[1][5]=5
	unset a
DONE

TEST	title='nested indexed array assignment in a virtual subshell'
DO
	typeset -a a=( ( 0 ) ( 1 ) ( 2 ) )
	( a=(( 3 4 ) 5 6) )
	unset a
DONE

TEST	title='nested associative array assignment in a virtual subshell'
DO
	typeset -A a=( [a]=( [A]=0 ) [b]=( [A]=1 ) [c]=( [A]=2 ) )
	( a=( [a]=( [A]=3 [B]=4 ) [b]=5 [c]=6) )
	unset a
DONE

TEST	title='closing a scope with associative array containing a nested array of compounds'
	function leak_nested_arr
	{
		typeset -A a
		a[x]=((n=1) (n=2))
	}
DO
	leak_nested_arr
DONE

TEST	title='compound array element lookup in a command substitution'
DO
	compound -a tarr
	tarr[1].text=$longval
	got=$(typeset + tarr[2])
	unset tarr
DONE

TEST	title='retyping an instance of a type with an array member to an enum'
	typeset -T LeakRT_t=( typeset -a l )
	enum LeakRE_t=( VERY BAD TYPE )
DO
	LeakRT_t leakrt
	leakrt.l[1]=x
	LeakRE_t leakrt=BAD
	unset leakrt
DONE

TEST	title='printing a type namespace with a get discipline'
	typeset -T LeakPT_t=(
		function get { .sh.value=x; }
	)
	LeakPT_t leakpt
DO
	typeset -p .sh.type >/dev/null
DONE

TEST	title='indexed array element scalar replaced by a compound value'
DO
	z=()
	z.bar[1]=$longval
	z.bar[1]=(x=12 y=5)
	unset z
DONE

TEST	title='function executed in a forked command substitution'
DO
	got=$(
		function leak_f1 { ulimit -c 0; }
		function leak_f2 { leak_f1 >&2; }
		OUT=$(leak_f2)
	)
DONE

TEST	title='pathname expansion with FIGNORE'
	FIGNORE='*.nonexistent'
DO
	: /dev/nul?
DONE

TEST	title='fixed-size binary read into a preallocated variable'
	typeset -b -Z1000 binread
DO
	read -N1000 binread < /dev/zero
DONE

TEST	title='unsetting a function static variable'
	function leak_static { integer -S leak_static_v=1; unset leak_static_v; }
DO
	leak_static
DONE

TEST	title='invalid regular expression in printf %R/%P'
DO
	printf %R '[' 2>/dev/null
	printf %P '[' 2>/dev/null
DONE

TEST	title='printf %B with unset variable with nounset option'
	unset nonexistent
DO
	(set -u; printf %B nonexistent) 2>/dev/null
DONE

TEST	title='initializing an enum with an invalid value'  # Requires LSan
DO
	(Test1_t invalid_enumval_test=notvalid) 2>/dev/null
DONE

TEST	title='ignored trap set in a function'
DO
	function leak_trap_fn { trap '' CHLD; }
	leak_trap_fn
DONE

# ======
# Reinitialising a shell with saved trap actions or forking a command
# substitution with an EXIT trap must not leak the trap strings. Also test
# converting an indexed array element containing a nested array to an enum.
if	((SHELL_LSAN)) && ! has_gcov
then	cat > reinit_leak.sh <<-'EOF'
	:
	EOF
	chmod +x reinit_leak.sh
	got=$(ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=1" \
		"$SHELL" -c 'trap "true" EXIT; trap "" FPE; x=$(./reinit_leak.sh)' 2>&1) ||
		err_exit "leak reinitialising shell with saved trap actions: $(printf %q "$got")"
	[[ $got != *Sanitizer* ]] ||
		err_exit "leak reinitialising shell with saved trap actions: $(printf %q "$got")"

	got=$(ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=1" \
		"$SHELL" -c '
			function leak_trap_a { trap "true" EXIT; print >&2; }
			function leak_trap_b { trap "true" EXIT; leak_trap_a; }
			x=${ ( leak_trap_b ) ; }
		' 2>&1) ||
		err_exit "leak of EXIT trap action forking a command substitution: $(printf %q "$got")"
	[[ $got != *Sanitizer* ]] ||
		err_exit "leak of EXIT trap action forking a command substitution: $(printf %q "$got")"

	got=$(ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=1" \
		"$SHELL" -c 'enum LeakEnum_t=(neg null pos); LeakEnum_t -a container=( [3][1]=neg )' 2>&1)
	[[ $got != *Sanitizer* ]] ||
		err_exit "leak converting nested array to enum: $(printf %q "$got")"
	rm -f reinit_leak.sh
fi

# ======
test_exit
