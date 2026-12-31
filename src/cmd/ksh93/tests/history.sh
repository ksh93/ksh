########################################################################
#                                                                      #
#              This file is part of the ksh 93u+m package              #
#             Copyright (c) 2026 Contributors to ksh 93u+m             #
#                      and is licensed under the                       #
#                 Eclipse Public License, Version 2.0                  #
#                                                                      #
#                A copy of the License is available at                 #
#      https://www.eclipse.org/org/documents/epl-2.0/EPL-2.0.html      #
#         (with md5 checksum 84283fa8859daf213bdda5a9f8d1be1d)         #
#                                                                      #
#              Siteshwar Vashisht <svashisht@redhat.com>               #
#                  Martijn Dekker <martijn@inlv.org>                   #
#                                                                      #
########################################################################

# Tests for the shell history file, including locking and concurrent access.
. "${SHTESTS_COMMON:-${0%/*}/_common}"
SETUP_TESTS

((!SHOPT_SCRIPTONLY)) || { warning "interactive shell was compiled out -- tests skipped"; exit 0; }

# use maximum possible history size by default for these tests
HISTSIZE=16384

# ======
# The following tests are run in parallel because they are slow; they are checked at the end
# note: Errors is known to be 0 upon invoking these

typeset -a parallel=( )  # array of PIDs

(
	Errors=0
	# A $HISTFILE lock wedged by another process must not hang a new shell
	# forever: acquisition times out after ~2s and proceeds unlocked. The
	# holder is a C program using fcntl locks (flock(1) uses flock(2)).
	cc=${CC:-cc}
	if	command -v "$cc" >/dev/null 2>&1
	then
		histfile=$tmp/hist_lockwait/history
		mkdir -p "${histfile%/*}" || exit
		printf '\201\001oldcmd\n\0\0' >"$histfile"
		cat >"${histfile%/*}/holder.c" <<-'CEOF'
		#include <fcntl.h>
		#include <stdio.h>
		#include <unistd.h>
		int main(int argc, char *argv[])
		{
			int fd;
			struct flock fl;
			if (argc < 2 || (fd = open(argv[1], O_RDWR)) < 0)
				return 1;
			fl.l_type = F_WRLCK;
			fl.l_whence = SEEK_SET;
			fl.l_start = 0;
			fl.l_len = 0;
			fl.l_pid = 0;
			if (fcntl(fd, F_SETLKW, &fl) < 0)
				return 1;
			printf("LOCKED\n");
			fflush(stdout);
			sleep(60);
			return 0;
		}
		CEOF
		if	! (unset C_INCLUDE_PATH CPATH; "$cc" -o "${histfile%/*}/holder" "${histfile%/*}/holder.c") 2>/dev/null
		then	warning "compiling history lock holder failed -- history lock wait test skipped"
		else
			"${histfile%/*}/holder" "$histfile" >"${histfile%/*}/holder.out" 2>&1 &
			holder=$!
			for ((i = 0; i < 100; i++))
			do	grep -q LOCKED "${histfile%/*}/holder.out" 2>/dev/null && break
				sleep .05
			done
			fifo=$histfile.fifo
			mkfifo -m 600 "$fifo" || { warning "mkfifo failed; skipping history lock wait test"; fifo=
				kill "$holder" 2>/dev/null; wait "$holder" 2>/dev/null; holder=; }
			if	[[ -n $fifo ]]
			then	HISTFILE=$histfile "$SHELL" -i <$fifo >$histfile.out 2>&1 &
				hpid=$!
				exec 9>$fifo	# keep the fifo open: the shell must not see EOF yet
				print -u9 'echo LOCKWAIT_STARTED'
				# lock acquisition should time out after about 2s, then proceed
				for ((i = 0; i < 300; i++))
				do	grep -q LOCKWAIT_STARTED "$histfile.out" 2>/dev/null && break
					sleep .05
				done
				got=$(<$histfile.out)
				if	[[ $got == *LOCKWAIT_STARTED* ]]
				then	print -u9 exit
				else	kill -9 "$hpid" 2>/dev/null
					err_exit "interactive shell hung acquiring a wedged \$HISTFILE lock" \
						"(output: $(printf %q "$got"))"
				fi
				exec 9>&-
				kill "$holder" 2>/dev/null
				wait "$holder" 2>/dev/null
				wait "$hpid" 2>/dev/null
				[[ $got == *LOCKWAIT_STARTED* ]] || got=$(<$histfile.out)
				[[ $got == *"history file cannot be locked"* ]] || err_exit "no lock failure warning when \$HISTFILE lock times out" \
					"(output: $(printf %q "$got"))"
				unset hpid
			fi
		fi
		unset cc holder fifo i histfile got
	else	warning "no C compiler available -- history lock wait test skipped"
	fi
	exit "$Errors"
) &
parallel+=( $! )

(
	Errors=0
	# A trapped signal interrupting a contended history lock poll in a
	# command substitution must not longjmp out via sh_subfork() with the
	# lock count incremented: the poll must time out with its warning.
	cc=${CC:-cc}
	if	command -v "$cc" >/dev/null 2>&1
	then
		histfile=$tmp/hist_poll/history
		mkdir -p "${histfile%/*}" || exit
		printf '\201\001oldcmd\n\0\0' >"$histfile"
		cat >"${histfile%/*}/holder.c" <<-'CEOF'
		#include <fcntl.h>
		#include <stdio.h>
		#include <string.h>
		#include <unistd.h>
		int main(int argc, char *argv[])
		{
			int fd;
			struct flock fl;
			if (argc < 2 || (fd = open(argv[1], O_RDWR)) < 0)
				return 1;
			fl.l_type = F_WRLCK;
			fl.l_whence = SEEK_SET;
			fl.l_start = 0;
			fl.l_len = 0;
			fl.l_pid = 0;
			if (argc > 2 && strcmp(argv[2], "try") == 0)
			{
				if (fcntl(fd, F_SETLK, &fl) == 0)
				{
					printf("FREE\n");
					return 0;
				}
				printf("HELD\n");
				return 1;
			}
			if (fcntl(fd, F_SETLKW, &fl) < 0)
				return 1;
			printf("LOCKED\n");
			fflush(stdout);
			sleep(30);
			return 0;
		}
		CEOF
		if	! (unset C_INCLUDE_PATH CPATH; "$cc" -o "${histfile%/*}/holder" "${histfile%/*}/holder.c") 2>/dev/null
		then	warning "compiling history lock holder failed -- history lock signal test skipped"
		else
			"${histfile%/*}/holder" "$histfile" >"${histfile%/*}/holder.out" 2>&1 &
			holder=$!
			for ((i = 0; i < 100; i++))
			do	grep -q LOCKED "${histfile%/*}/holder.out" 2>/dev/null && break
				sleep .05
			done
			fifo=$histfile.fifo
			mkfifo -m 600 "$fifo" || { warning "mkfifo failed; skipping history lock signal test"; fifo=
				kill "$holder" 2>/dev/null; wait "$holder" 2>/dev/null; holder=; }
			if	[[ -n $fifo ]]
			then	HISTFILE=$histfile "$SHELL" -i <$fifo >$histfile.out 2>&1 &
				hpid=$!
				exec 9>$fifo	# keep the fifo open until the command is sent
				print -u9 "x=\$(trap ':' USR1; print -s one; echo done); echo COMSUBDONE:\$x"
				exec 9>&-
				sleep .2	# let the comsub enter the contended lock poll
				(while kill -0 $hpid 2>/dev/null; do kill -USR1 $hpid 2>/dev/null; sleep .02; done) &
				spampid=$!
				for ((i = 0; i < 120; i++))
				do	grep -q "history file cannot be locked" "$histfile.out" 2>/dev/null && break
					kill -0 $hpid 2>/dev/null || break
					sleep .05
				done
				kill -9 $hpid 2>/dev/null; wait $hpid 2>/dev/null
				kill $spampid 2>/dev/null; wait $spampid 2>/dev/null
				kill $holder 2>/dev/null; wait $holder 2>/dev/null
				got=$(<$histfile.out)
				[[ $got == *"history file cannot be locked"* ]] || err_exit "signal during contended history lock poll lost the lock timeout warning" \
					"(output: $(printf %q "$got"))"
				got=$("${histfile%/*}/holder" "$histfile" try)
				[[ $got == FREE ]] || err_exit "history lock still held after signal-interrupted poll" \
					"(lockcheck: $(printf %q "$got"))"
				unset hpid spampid
			fi
		fi
		unset cc holder fifo i histfile got
	else	warning "no C compiler available -- history lock signal test skipped"
	fi
	exit "$Errors"
) &
parallel+=( $! )

# ======
# Between 2025-05-30 and 2026-09-02, 'print -s' failed to write to the history file.
# https://github.com/ksh93/ksh/issues/1019
exp=hello$$
got=$(print -s "hello$$"; fc -l -0 2>&1)
[[ $got == *[$'\t ']"$exp" ]] || err_exit "print -s fails to write to history file" \
	"(expected match of *[\t ]$(printf %q "$exp"), got $(printf %q "$got"))"

# ======
# The tests until the next '# ======' were generated by Claude Opus 4.6 directed by Siteshwar
# Vashisht on 2026-09-02, then corrected and largely rewritten by Martijn Dekker.
# See https://github.com/ksh93/ksh/issues/997 and https://github.com/ksh93/ksh/pull/1020

# Basic sanity: a single interactive session writes and retains history
histfile=$tmp/hist_basic
got=$(
	HISTFILE=$histfile
	print -s "echo alpha"
	print -s "echo bravo"
	print -s "echo charlie"
	fc -l -N 3 2>&1
)
[[ $got == *alpha* && $got == *bravo* && $got == *charlie* ]] \
	|| err_exit "single session: print -s entries not retained in history (got $(printf %q "$got"))"
[[ -f $histfile ]] || err_exit "HISTFILE not created"

# History file survives re-open
histfile=$tmp/hist_reopen
HISTFILE=$histfile
print -s "first_session_cmd"
HISTFILE=/dev/null
got=$(HISTFILE=$histfile; fc -l -N 5 2>&1)
[[ $got == *first_session_cmd* ]] \
	|| err_exit "history entry from prior session not visible after reopen (got $(printf %q "$got"))"

# Large -N arguments must not be truncated to int
histfile=$tmp/hist_bigN
(
	HISTFILE=$histfile
	print -s "bigN_alpha"
	print -s "bigN_bravo"
	print -s "bigN_charlie"
)
for n in 4294967295 4294967296
do	got=$(HISTFILE=$histfile; fc -l -N "$n" 2>&1)
	for word in bigN_alpha bigN_bravo bigN_charlie
	do	[[ $got == *"$word"* ]] || err_exit "fc -l -N $n missing $word (got $(printf %q "$got"))"
	done
done
unset histfile got n word

# Concurrent writes to the same HISTFILE
# note: n_sessions * n_lines should be < 16384
histfile=$tmp/hist_concurrent
typeset -i n_sessions=64 n_lines=255 present total
typeset -Z3 s i
typeset -a bgpids=( )
for ((s=0; s<n_sessions; s++))
do	(
		HISTFILE=$histfile
		typeset -Z3 i
		for ((i=0; i<$n_lines; i++))
		do	print -s "session_${s}_cmd_${i}"
		done
	) &
	bgpids+=( $! )
done
wait "${bgpids[@]}"
unset bgpids
# read back
((total = n_sessions * n_lines))
got=$(
	HISTFILE=$histfile
	fc -l -N "$((n_sessions * n_lines + 50))" 2>&1 | LC_ALL=C sed $'s/^[0-9]*[ \t]*//' | LC_ALL=C sort
)
present=$(print "$got" | wc -l)
if	((present == total))
then	exp=
	for ((s=0; s<n_sessions; s++))
	do	for ((i=0; i<n_lines; i++))
		do	exp+=${exp:+$'\n'}session_${s}_cmd_${i}
		done
	done
	test "$got" = "$exp" || err_exit "concurrent history writes: got $total entries as expected, but entries differ." \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$exp") <(print -r -- "$got") | LC_ALL=C sed $'s/^/\t| /; 25s/.*/\t| [...]/; 26,$d')"
else	err_exit "concurrent history writes: expected $total entries, got $present." \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$exp") <(print -r -- "$got") | LC_ALL=C sed $'s/^/\t| /; 25s/.*/\t| [...]/; 26,$d')"
fi
unset n_sessions n_lines s i present total

# History trimming
typeset -i size1 size2
mkdir hist_trim
histfile=$tmp/hist_trim/sh_history
(
	HISTFILE=$histfile
	typeset -i i
	for ((i=0; i<1000; i++))
	do	print -s "trimtest_cmd_${i}"
	done
) >/dev/null 2>&1				# older ksh misdirects 'print -s' to stdout or stderr here
size1=$(wc -c <$histfile)
touch -t 202007120143.13 "$histfile"		# make the history file 'old' to force a physical trim of the file
chmod a-w hist_trim				# verify that trimming works with a non-writable parent directory
# only the last 50 entries should survive; 'print -s' triggers the trim
(
	HISTSIZE=50
	HISTFILE=$histfile
	print -s extra1001
) >/dev/null 2>&1				# older ksh misdirects 'print -s' to stdout or stderr here
chmod +w hist_trim				# avoid interfering with cleanup (rm -rf)
size2=$(wc -c <$histfile)
((size2 < size1)) || err_exit "history file did not reduce in size ($size2 >= $size1)"
got=$(HISTSIZE=100 HISTFILE=$histfile "$SHELL" -c 'fc -l -N 100' 2>&1 | LC_ALL=C sed $'s/^[0-9]*[ \t]*//')
exp=
for ((i=950; i<1000; i++))
do	exp+=${exp:+$'\n'}trimtest_cmd_${i}
done
exp+=$'\n'extra1001
[[ $got == "$exp" ]] || err_exit "trimmed history entries incorrect" \
	"(expected $(printf %q "$exp"), got $(printf %q "$got"))"
unset size1 size2 got exp i

# Rapidly alternating sessions: open, write one entry, close; repeat
# with the same HISTFILE. Tests lock acquire/release cycling.
typeset -i s total=1000 present missing
histfile=$tmp/hist_cycle
exp=
for ((s=0; s<total; s++))
do	HISTFILE=$histfile
	print -s "cycle_cmd_$s"
	HISTFILE=/dev/null
done
HISTFILE=$histfile
got=$(fc -l -N "$((total + 15))" 2>&1 | LC_ALL=C sed $'s/^[0-9]*[ \t]*//')
present=$(print "$got" | wc -l)
if	((present == total))
then	exp=
	for ((s=0; s<total; s++))
	do	exp+=${exp:+$'\n'}cycle_cmd_$s
	done
	test "$got" = "$exp" || err_exit "sequential session cycling: got $total entries as expected, but entries differ." \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$exp") <(print -r -- "$got") | LC_ALL=C sed $'s/^/\t| /; 25s/.*/\t| [...]/; 26,$d')"
else	err_exit "sequential session cycling: expected $total entries, got $present." \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$exp") <(print -r -- "$got") | LC_ALL=C sed $'s/^/\t| /; 25s/.*/\t| [...]/; 26,$d')"
fi
unset s total present missing
HISTFILE=/dev/null

# Stress test 1: many concurrent sessions each writing one line, history file reinitialised for each line
histfile=$tmp/hist_stress_1
typeset -i total=200 present s
typeset -a bgpids=( )
for ((s=0; s<total; s++))
do	(HISTFILE=$histfile; print -s "stress_cmd_$s") &
	bgpids+=( $! )
done
wait "${bgpids[@]}"
unset bgpids
got=$(HISTFILE=$histfile; fc -l -N 1 2>&1)
[[ e=$? -eq 0 && -n $got ]] || err_exit "ksh produced no history output after $total concurrent sessions" \
	"(got status $e, $(printf %q "$got")"
# verify history file's initial magic byte (HIST_UNDO == 8#201)
(LC_CTYPE=C; [[ $(<$histfile) == $'\201'* ]]) || err_exit "history file magic byte corrupted after stress test 1"
# read back
got=$(HISTFILE=$histfile; fc -l -N "$((total + 50))" 2>&1 | LC_ALL=C sed $'s/^[0-9]*[ \t]*//' | LC_ALL=C sort -n -t_ -k3)
present=$(print "$got" | wc -l)
if	((present == total))
then	exp=
	for ((s=0; s<total; s++))
	do	exp+=${exp:+$'\n'}stress_cmd_$s
	done
	test "$got" = "$exp" || err_exit "concurrent one-line stress test 1: got $total entries as expected, but entries differ." \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$exp") <(print -r -- "$got") | LC_ALL=C sed $'s/^/\t| /; 25s/.*/\t| [...]/; 26,$d')"
else
	err_exit "concurrent one-line stress test 1: expected $total entries, got $present." \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$exp") <(print -r -- "$got") | LC_ALL=C sed $'s/^/\t| /; 25s/.*/\t| [...]/; 26,$d')"
fi
unset total present s histfile

# Stress test 2: many concurrent sessions each writing one line, history file initialised once
HISTFILE=$tmp/hist_stress_2
typeset -i total=200 present s
typeset -a bgpids=( )
for ((s=0; s<total; s++))
do	print -s "stress_cmd_$s" &
	bgpids+=( $! )
done
wait "${bgpids[@]}"
unset bgpids
got=$(fc -l -N 1 2>&1)
[[ e=$? -eq 0 && -n $got ]] || err_exit "ksh produced no history output after $total concurrent sessions" \
	"(got status $e, $(printf %q "$got")"
# verify history file's initial magic byte (HIST_UNDO == 8#201)
(LC_CTYPE=C; [[ $(<$HISTFILE) == $'\201'* ]]) || err_exit "history file magic byte corrupted after stress test 2"
# read back
got=$(fc -l -N "$((total + 50))" 2>&1 | LC_ALL=C sed $'s/^[0-9]*[ \t]*//' | LC_ALL=C sort -n -t_ -k3)
present=$(print "$got" | wc -l)
if	((present == total))
then	exp=
	for ((s=0; s<total; s++))
	do	exp+=${exp:+$'\n'}stress_cmd_$s
	done
	test "$got" = "$exp" || err_exit "concurrent one-line stress test 2: got $total entries as expected, but entries differ." \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$exp") <(print -r -- "$got") | LC_ALL=C sed $'s/^/\t| /; 25s/.*/\t| [...]/; 26,$d')"
else
	err_exit "concurrent one-line stress test 2: expected $total entries, got $present." \
		$'Diff follows:\n'"$(diff -u <(print -r -- "$exp") <(print -r -- "$got") | LC_ALL=C sed $'s/^/\t| /; 25s/.*/\t| [...]/; 26,$d')"
fi
unset total present s
HISTFILE=/dev/null

# A command that is entered over multiple lines must not be written to the
# history file before it is complete: a command that another session writes in
# the meantime would end up in the middle of it, leaving an unterminated
# command behind that is cancelled or merged on the next scan, so both commands
# are lost. The complete command must be stored as one unit. The history index
# of the session that entered it must also include the commands written by
# other sessions, or that session cannot find its own command with fc or by
# scrolling back with the arrow keys.
# https://github.com/ksh93/ksh/issues/864
typeset -i i
long=$(awk -v ORS= 'BEGIN { for (i = 0; i < 4200; i++) print "x"; }')
for variant in small large
do	histfile=$tmp/hist_multiline/$variant/history
	mkdir -p "${histfile%/*}" || exit
	: >$histfile
	fifo=$histfile.fifo
	mkfifo -m 600 "$fifo" || { warning "mkfifo failed; skipping concurrent multiline commands test"; break; }
	HISTFILE=$histfile "$SHELL" -i <$fifo >$histfile.out 2>&1 &
	hpid=$!
	exec 9>$fifo		# keep the fifo open: the shell must not see EOF yet
	# Wait until the session has started and written to its history file.
	print -u9 "print WARMUP"
	for ((i = 0; i < 100; i++))
	do	LC_ALL=C grep -q WARMUP "$histfile" && break
		sleep .01
	done
	if	[[ $variant == large ]]
	then	marker="LONGDONE # $long"			# larger than HIST_BSIZE
		print -u9 "if true; then print $marker"
		# Only a command larger than HIST_BSIZE was wrongly written to the
		# file before it was finished; wait for that first so that the
		# corruption is reproduced, otherwise this loop just expires.
		size=$(wc -c <$histfile)
		for ((i = 0; i < 100; i++))
		do	(( $(wc -c <$histfile) > size )) && break
			sleep .01
		done
	else	marker="then print SMALLDONE"			# well within HIST_BSIZE
		print -u9 "if true"
		print -u9 "$marker"
	fi
	(HISTFILE=$histfile; print -s other_session)		# concurrent write
	print -u9 fi
	print -u9 'fc -ln 1'
	print -u9 exit
	exec 9>&-
	wait "$hpid"
	# The session that entered the command must have both in its own history.
	got=$(<$histfile.out)
	[[ $got == *other_session* ]] \
		|| err_exit "multiline history command ($variant): concurrent session's command lost" \
		"(fc output: $(printf %q "$got"))"
	[[ $got == *"$marker"* ]] || err_exit "multiline history command ($variant):" \
		"incomplete or lost after a concurrent write" \
		"(fc output: $(printf %q "$got" | cut -c 1-200))"
	# A new session must find both commands in the history file as well.
	got=$(
		HISTFILE=$histfile
		fc -ln 1 2>&1
	)
	[[ $got == *other_session* ]] || err_exit "multiline history command ($variant):" \
		"concurrent session's command not in history file" \
		"(fc output: $(printf %q "$got"))"
	[[ $got == *"$marker"* ]] || err_exit "multiline history command ($variant):" \
		"missing from history file" \
		"(fc output: $(printf %q "$got"))"
done
unset i long variant histfile fifo hpid got marker size

# A large history file must not cause an out-of-bounds read in hist_nearend()
# when a command boundary coincides with the end of the history buffer.
# https://github.com/ksh93/ksh/issues/1089
histfile=$tmp/hist_nearend
{
	printf '\201\001\000\000'
	for ((i=0; i<17025; i++))
	do	printf 'x\n\000\000'
	done
} >$histfile
got=$(
	HISTSIZE=2000
	HISTFILE=$histfile
	print -s hist_nearend_test
	fc -l -N 1
)
[[ $got == *hist_nearend_test* ]] || err_exit "history file overrun in hist_nearend" \
	"(got $(printf %q "$got"))"
unset i histfile got

# ======
# check tests run in parallel (see near the top)
for pid in "${parallel[@]}"
do	wait "$pid" || ((Errors += $?))
done

# ======
END_TESTS
