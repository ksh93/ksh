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
#         hyenias <58673227+hyenias@users.noreply.github.com>          #
#                  Lev Kujawski <int21h@mailbox.org>                   #
#            Johnothan King <johnothanking@protonmail.com>             #
#                                                                      #
########################################################################
# @(#)math1.sh (ksh 93u+m) 2026-12-20

# generate part 1 of the ksh math builtin table: the acos..copysign
# functions from data/math.tab, plus the header preamble and table
# frame (see features/math.sh)

# This script is run by iffe(1) via src/cmd/ksh93/Mamfile, in the ksh93
# build directory. It only sets the part parameters and sources the
# shared engine, features/math.sh, which does the probing and
# generation; that way all parts stay in parallelisable sync.

math_first=acos
math_last=copysign
math_header=1
# Source the shared engine from its copy in the ksh93 build
# directory (put there by the Mamfile); iffe(1) sources a temporary
# copy of this script there, so a relative path would not work.
. "${INSTALLROOT?}/src/cmd/ksh93/math.sh"
