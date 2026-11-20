#!/bin/sh
set -eu

script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
mkdir -p -- "$1"
build_dir=$(CDPATH='' cd -- "$1" && pwd)
case "$build_dir" in
	*[[:space:]]*)
		# The Makefile constructs target lists from BUILD_DIR. Give make a single
		# word while keeping the objects and executables in the requested directory.
		temp_parent=$(CDPATH='' cd -- "${TMPDIR:-/tmp}" && pwd)
		case "$temp_parent" in *[[:space:]]*) temp_parent=/tmp ;; esac
		alias_dir=$(mktemp -d "$temp_parent/jpegview-make.XXXXXX")
		trap 'rm -rf -- "$alias_dir"' EXIT
		ln -s -- "$build_dir" "$alias_dir/build"
		build_dir="$alias_dir/build"
		;;
esac
make -C "$script_dir" BUILD_DIR="$build_dir" VERSION="$2" \
	SEVENZIP_SOURCE_ROOT="${SEVENZIP_SOURCE_ROOT:-}" RAR_BACKEND_ROOT="${RAR_BACKEND_ROOT:-}" all
