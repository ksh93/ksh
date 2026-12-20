########################################################################
#                                                                      #
#               This software is part of the ast package               #
#          Copyright (c) 1982-2013 AT&T Intellectual Property          #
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
# probe the fixed system facts that every FEATURE/math part needs, so
# the parts do not each repeat them (see features/math.sh):
# _typ_long_double, _use_ieeefp and, if ieeefp.h is usable,
# _hdr_ieeefp, plus _use_ast_standards for the header preamble in
# features/math1.sh. The Mamfile extracts the assignment lines this
# script echoes from FEATURE/mathprobe into mathprobe.sh in the build
# directory, and the engine sources that file instead of probing again.

# @(#)mathprobe.sh (ksh 93u+m) 2026-12-20

case $ZSH_VERSION in
?*)	emulate ksh ;;
*)	(command set -o posix) 2>/dev/null && set -o posix ;;
esac
set -o noglob

iffeflags="$IFFEFLAGS -n -v"

# iffe(1) detects long double only if sizeof(long double) > sizeof(double).
eval $(iffe $iffeflags -c "$cc" - typ long.double 2>&$stderr)

eval $(iffe $iffeflags -c "$cc" - tst use_ieeefp -lm 'note{' 'ieeefp.h plays nice' '}end' \
	'link{' \
		'#include <math.h>' \
		'#include <ieeefp.h>' \
		'int main(void) { return 0; }' \
	'}end')
case $_use_ieeefp in
1)	eval $(iffe $iffeflags -c "$cc" - hdr ieeefp.h 2>&$stderr) ;;
esac

echo "_typ_long_double=${_typ_long_double:-}"
echo "_use_ieeefp=${_use_ieeefp:-}"
echo "_hdr_ieeefp=${_hdr_ieeefp:-}"
echo "_use_ast_standards=${_use_ast_standards:-}"
