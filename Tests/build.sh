#!/bin/bash

# Build the first-party test or fuzz executable. Invoked from the repository
# root as
#   bash build.sh --tests --64
#   bash build.sh --fuzz --64
# or directly as
#   bash Tests/build.sh --64

# Sourced from the top-level build.sh, which resolves 'root' relative to the
# current directory, so always run from Tests/. Avoid dirname/basename: the
# minimal MSYS shell shipped with BuildTools does not provide coreutils.
tests_dir="${0%/*}"
[ "$tests_dir" = "$0" ] && tests_dir="."
cd "$tests_dir" || exit 1

project="tests"
if [ "$1" = "--fuzz" ]; then
	project="fuzz"
	shift
fi
root=".."
render=0
source $root/build.sh "$@"
