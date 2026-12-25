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

alias foo='print hello'
if	[[ $(foo) != hello ]]
then	err_exit 'foo, where foo is alias for "print hello" failed'
fi
if	[[ $(foo world) != 'hello world' ]]
then	err_exit 'foo world, where foo is alias for "print hello" failed'
fi
alias foo='print hello '
alias bar=world
if	[[ $(foo bar) != 'hello world' ]]
then	err_exit 'foo bar, where foo is alias for "print hello " failed'
fi
if	[[ $(foo \bar) != 'hello bar' ]]
then	err_exit 'foo \bar, where foo is alias for "print hello " failed'
fi
alias bar='foo world'
if	[[ $(bar) != 'hello world' ]]
then	err_exit 'bar, where bar is alias for "foo world" failed'
fi
if	[[ $(alias bar) != "bar='foo world'" ]]
then	err_exit 'alias bar, where bar is alias for "foo world" failed'
fi
unalias foo  || err_exit  "unalias foo failed"
alias foo 2> /dev/null  && err_exit "alias for non-existent alias foo returns true"
unset bar
alias bar="print foo$bar"
bar=bar
if	[[ $(bar) != foo ]]
then	err_exit 'alias bar, where bar is alias for "print foo$bar" failed'
fi
unset bar
alias bar='print hello'
if	[[ $bar != '' ]]
then	err_exit 'alias bar cause variable bar to be set'
fi
alias !!=print
if	[[ $(!! hello 2>/dev/null) != hello ]]
then	err_exit 'alias for !!=print not working'
fi
alias foo=echo
if	[[ $(print  "$(foo bar)" ) != bar  ]]
then	err_exit 'alias in command substitution not working'
fi
( unalias foo)
if	[[ $(foo bar 2> /dev/null)  != bar  ]]
then	err_exit 'alias not working after unalias in subshell'
fi
builtin -d rm 2> /dev/null
if	whence rm > /dev/null
then	[[ ! $(alias -t | grep rm= ) ]] && err_exit 'tracked alias not set'
	PATH=$PATH
	[[ $(alias -t | grep rm= ) ]] && err_exit 'tracked alias not cleared'
fi
if	hash -r 2>/dev/null && [[ ! $(hash) ]]
then	PATH=$tmp:$PATH
	for i in foo -foo --
	do	print ':' > $tmp/$i
		chmod +x $tmp/$i
		hash -r -- $i 2>/dev/null || err_exit "hash -r -- $i failed"
		[[ $(hash) == $i=$tmp/$i ]] || err_exit "hash -r -- $i failed, expected $i=$tmp/$i, got $(hash)"
	done
else	err_exit 'hash -r failed'
fi
( alias :pr=print) 2> /dev/null || err_exit 'alias beginning with : fails'
( alias p:r=print) 2> /dev/null || err_exit 'alias with : in name fails'

unalias no_such_alias && err_exit 'unalias should return non-zero for unknown alias'

# ======
# Adding a utility after resetting the hash table should work
hash -r chmod
[[ $(hash) == "chmod=$(whence -p chmod)" ]] || err_exit $'"hash -r \'utility\'" doesn\'t reset the hash table correctly'

# ======
# Attempting to unalias a previously set alias twice should be an error
alias foo=bar
unalias foo
unalias foo && err_exit 'unalias should return non-zero when a previously set alias is unaliased twice'

# Removing the history and r aliases should work without an error from free(3)
if((!SHOPT_SCRIPTONLY));then
err=$(set +x; { "$SHELL" -i -c 'unalias history; unalias r'; } 2>&1) && [[ -z $err ]] \
|| err_exit "the 'history' and 'r' aliases can't be removed (got $(printf %q "$err"))"
fi # !SHOPT_SCRIPTONLY

# ======
# Listing aliases in a script shouldn't break shcomp bytecode
exp="alias foo='bar('
alias four=4
alias three=3
alias two=2
foo='bar('
foo='bar('
four=4
three=3
two=2
foo='bar('
four=4
three=3
two=2
noalias: alias not found
ls=$(whence -p ls)
alias -t ls"
alias_script=alias_script.sh
cat > "$alias_script" << EOF
unalias -a
alias foo='bar('
alias two=2
alias three=3
alias four=4
alias -p
alias foo
alias -x
alias
alias noalias
alias -t ls
alias -t
alias -pt
EOF
got=$(set +x; redirect 2>&1; $SHELL <($SHCOMP "$alias_script"))
[[ $exp == $got ]] || err_exit "Listing aliases corrupts shcomp bytecode" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# Specifying an alias with 'alias -p' should print that alias in a reusable form
exp='alias foo=BAR'
got=$(
	alias foo=BAR bar=FOO
	alias -p foo
)
[[ $exp == $got ]] || err_exit "Specifying an alias with 'alias -p' doesn't work" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

got=$(
	hash -r cat
	alias -tx
	alias -ptx
	alias -ptx cat
	alias -ptx nosuchcommand
)
[[ -z $got ]] || err_exit "The -x option should prevent output when combined with -t" \
	"(got $(printf %q "$got"))"

# Listing members of the hash table with 'alias -pt' should work
exp='alias -t cat
ls: tracked alias not found
alias -t cat
alias -t chmod'
got=$(
	set +x
	redirect 2>&1
	hash -r cat chmod
	alias -pt cat ls  # ls shouldn't be added to the hash table
	alias -pt
)
[[ $exp == $got ]] || err_exit "Listing members of the hash table with 'alias -pt' doesn't work" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# Attempting to list a non-existent alias or tracked alias should fail
# with an error message. Note that the exit status should match the
# number of aliases passed that don't exist.
exp='foo: alias not found
bar: alias not found
nosuchalias: alias not found'
got=$(
	set +x
	redirect 2>&1
	unalias -a
	alias foo bar nosuchalias
)
ret=$?
[[ $exp == $got ]] || err_exit "Listing non-existent aliases with 'alias' should fail with an error message" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
((ret == 3)) || err_exit "Listing non-existent aliases with 'alias' has wrong exit status" \
	"(expected 3, got $ret)"

# Same as above, but tests alias -p with a different number
# of non-existent aliases.
exp='foo: alias not found
bar: alias not found
nosuchalias: alias not found
stillnoalias: alias not found'
got=$(
	set +x
	redirect 2>&1
	unalias -a
	alias -p foo bar nosuchalias stillnoalias
)
ret=$?
[[ $exp == $got ]] || err_exit "Listing non-existent aliases with 'alias -p' should fail with an error message" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
((ret == 4)) || err_exit "Listing non-existent aliases with 'alias -p' has wrong exit status" \
	"(expected 4, got $ret)"

# Tracked aliases next.
exp='rm: tracked alias not found
ls: tracked alias not found'
got=$(
	set +x
	redirect 2>&1
	hash -r
	alias -pt rm ls
)
ret=$?
[[ $exp == $got ]] || err_exit "Listing non-existent tracked aliases with 'alias -pt' should fail with an error message" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
((ret == 2)) || err_exit "Listing non-existent tracked aliases with 'alias -pt' has wrong exit status" \
	"(expected 2, got $ret)"

# Detect zombie aliases with 'alias'.
exp='ls: alias not found
chmod: alias not found'
got=$($SHELL -c '
	hash ls chmod
	hash -r
	alias ls chmod
' 2>&1)
ret=$?
[[ $exp == $got ]] || err_exit "Listing removed tracked aliases with 'alias' should fail with an error message" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
((ret == 2)) || err_exit "Listing removed tracked aliases with 'alias' has wrong exit status" \
	"(expected 2, got $ret)"

# Detect zombie aliases with 'alias -p'.
exp='ls: alias not found
chmod: alias not found'
got=$($SHELL -c '
	hash ls chmod
	hash -r
	alias -p ls chmod
' 2>&1)
ret=$?
[[ $exp == $got ]] || err_exit "Listing removed tracked aliases with 'alias -p' should fail with an error message" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
((ret == 2)) || err_exit "Listing removed tracked aliases with 'alias -p' has wrong exit status" \
	"(expected 2, got $ret)"

# Detect zombie tracked aliases.
exp='ls: tracked alias not found
chmod: tracked alias not found'
got=$($SHELL -c '
	hash ls chmod
	hash -r
	alias -pt ls chmod
' 2>&1)
ret=$?
[[ $exp == $got ]] || err_exit "Listing removed tracked aliases with 'alias -pt' should fail with an error message" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
((ret == 2)) || err_exit "Listing removed tracked aliases with 'alias -pt' has wrong exit status" \
	"(expected 2, got $ret)"

# The exit status on error must be >0, including when handling
# 256 non-existent aliases.
(unalias -a; alias $(integer -s i=0; for((i=0;i<256;i++)) do print -n "x "; done) 2> /dev/null)
got=$?
((got > 0)) || err_exit "Exit status is zero when alias is passed 256 non-existent aliases"

# ======
# https://github.com/ksh93/ksh/pull/417

alias foo=bar
(unalias -a)
alias foo >/dev/null 2>&1 || err_exit "unalias -a leaked out of subshell"
unalias foo
(alias foo=bar)
alias foo >/dev/null 2>&1 && err_exit "alias leaked out of subshell"

alias foo=bar
exp="0 $$"
got=$(alias foo='echo "$? $$"'; eval foo)
[[ $got == "$exp" ]] || err_exit "alias in subshell: expected $(printf %q "$exp"), got $(printf %q "$got")"
got=$(unalias foo; echo "$? $$")
[[ $got == "$exp" ]] || err_exit "unalias in subshell: expected $(printf %q "$exp"), got $(printf %q "$got")"
unalias foo

# ======
# Redefining a predefined alias, then unsetting it, caused a crash on trying to free a non-allocated pointer
# https://github.com/ksh93/ksh/discussions/503#discussioncomment-3337172
if((!SHOPT_SCRIPTONLY));then
got=$({ "$SHELL" -i -c 'alias r=foo; unalias r'; } 2>&1) \
|| err_exit "crash on redefining and unsetting predefined alias (got $(printf %q "$got"))"
echo : >|script
chmod +x script
got=$({ "$SHELL" -i -c 'alias r=foo; ./script'; } 2>&1) \
|| err_exit "crash on running script after redefining predefined alias (got $(printf %q "$got"))"
fi # !SHOPT_SCRIPTONLY

# ======
# Feature request for 93u+m/1.1+: https://github.com/ksh93/ksh/issues/732
got=$(hash -r _non_existent_nonsense_ ls 2>&1; echo status=$?; hash) ln=$LINENO
if	[[ ${.sh.version} == *93u+m/1.0.* || ${.sh.version} != *93u+m/* ]]
then	exp=$'status=0\nls='$(command -v ls)
else	exp=$0[$ln$']: hash: _non_existent_nonsense_: not found\nstatus=1\nls='$(command -v ls)
fi
[[ $got == "$exp" ]] || err_exit "hash nonexistent command (expected $(printf %q "$exp"), got $(printf %q "$got"))"

# Bug fix: 'hash'/'alias -t' should not autoload functions
echo 'bad_func() { :; }' >bad_func
chmod +x bad_func  # bug only triggered if file is executable
(FPATH=$PWD; alias -t bad_func 2>/dev/null; typeset -f bad_func >/dev/null)
(($? > 0)) || err_exit "'hash'/'alias -t' autoloads function"

# ======
# Use after free if alias redefines itself
# https://github.com/ksh93/ksh/issues/990
got=$(set +x; { "$SHELL" -c $'alias foo="alias foo=false\ntrue"\nfoo ' ;} 2>&1)
(( (e = $?) == 0 )) || err_exit "alias redefining itself:" \
	"got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got")"

# ======
# An alias ending in a blank must allow alias expansion on the next word even
# when it follows a keyword such as 'function' or 'for'.
# https://github.com/ksh93/ksh/issues/666
alias 'x=function ' y=f
x y { echo :\); }
got=$(f)
[[ $got == ':)' ]] || err_exit "alias expansion after 'function ' keyword failed (got $(printf %q "$got"))"
alias 'x=for ' y='i ' a=echo
got=
x y in a b
do	got="$got$i"
done
[[ $got == ab ]] || err_exit "alias expansion after 'for ' keyword failed (got $(printf %q "$got"))"
unalias x y a

# ======
# https://github.com/ksh93/ksh/issues/1093

# An alias value starting with a newline must not corrupt the remaining
# alias text when the newline ends one parse and the stack is rewound
# for the next: this used to give a `zero byte' syntax error when the
# alias expanded to a compound command. Run each case in a child shell
# so that a parse error there fails only this test instead of aborting
# the whole test script.
cat >nlfunc.sh <<-'EOF'
	alias _nltest=$'\nfunction _nltest_f { _nltest_result=ok; }\n_nltest_f'
	_nltest
	print -r -- "$_nltest_result"
EOF
got=$("$SHELL" nlfunc.sh 2>&1); e=$?
[[ e -eq 0 && $got == ok ]] || err_exit 'leading-newline alias expanding to a function definition failed' \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

cat >nlgrp.sh <<-'EOF'
	alias _nlgrp=$'\n{ _nlgrp_result=ok; }'
	_nlgrp
	print -r -- "$_nlgrp_result"
EOF
got=$("$SHELL" nlgrp.sh 2>&1); e=$?
[[ e -eq 0 && $got == ok ]] || err_exit 'leading-newline alias expanding to a command group failed' \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

# Alias text remaining after a compound command must survive the freeing
# of the function stack it was copied onto: enclosure-style aliases whose
# closing text ends with a command after the compound close used to read
# freed stack memory on the next parse.
cat >enc.sh <<-'EOF'
	alias _enc_setup=$'\n(\nfunction _enc_f {'
	alias _enc_teardown=$'\n}\n_enc_f\n)\n_enc_done=ok'
	_enc_setup
	:
	_enc_teardown
	print -r -- "$_enc_done"
EOF
got=$("$SHELL" enc.sh 2>&1); e=$?
[[ e -eq 0 && $got == ok ]] || err_exit 'alias text after a compound command was lost or corrupted' \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

# ======
# An alias at the very end of the input must be terminated as if by a
# newline, so an alias value ending in a backslash does not gain a
# trailing space (as it would if terminated by a fabricated space).
exp='wo'
alias eofbs='print -n wo\'
got=$(eval 'eofbs')
unalias eofbs
[[ $got == "$exp" ]] || err_exit 'alias at EOF with trailing backslash' \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# A nested alias whose outer value ends in a blank must not read freed
# memory when checking whether the next word can be an alias (see
# alias_exceptf() in lex.c). Run each case in a child shell so that a
# sanitizer abort there fails only this test instead of aborting the
# whole test script.
cat >nestedblank.sh <<-'EOF'
	alias inner='true -ltr'
	alias sp='inner '
	for ((i=0; i<3; i++))
	do	eval 'a=`sp`'
	done
	print done
EOF
got=$("$SHELL" nestedblank.sh 2>&1); e=$?
[[ e -eq 0 && $got == done ]] || err_exit 'nested blank-ending alias in backtick substitution failed' \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

# The word after a nested blank-ending alias expansion must still be
# alias-checked, because the outer alias value ends in a blank.
cat >nestedchain.sh <<-'EOF'
	alias inner='echo'
	alias sp='inner '
	alias nxt='hi'
	sp nxt
EOF
got=$("$SHELL" nestedchain.sh 2>&1); e=$?
[[ e -eq 0 && $got == hi ]] || err_exit 'alias chaining after nested blank-ending alias failed' \
	"(got status $e$( ((e>128)) && print -n /SIG && kill -l "$e"), $(printf %q "$got"))"

# ======
END_TESTS
