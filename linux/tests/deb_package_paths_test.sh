#!/bin/sh
set -eu

script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
work_dir=$(mktemp -d)
trap 'rm -rf -- "$work_dir"' EXIT
mkdir "$work_dir/bin"

cat > "$work_dir/bin/make" <<'EOF'
#!/bin/sh
set -eu
for arg do
	case "$arg" in
		BUILD_DIR=*) build_dir=${arg#BUILD_DIR=} ;;
	esac
done
case "$build_dir" in *[[:space:]]*) exit 1 ;; esac
cat > "$build_dir/jpegview-linux" <<'BINARY'
#!/bin/sh
test "$1" = --export-app-icon && touch "$2"
BINARY
chmod 755 "$build_dir/jpegview-linux"
EOF
cat > "$work_dir/bin/dpkg-shlibdeps" <<'EOF'
#!/bin/sh
set -eu
test "$#" -eq 2
test "$1" = -O
case "$2" in -e/*'deb output/'*/build/jpegview-linux) ;; *) exit 1 ;; esac
test -x "${2#-e}"
printf '%s\n' 'shlibs:Depends=libc6'
EOF
cat > "$work_dir/bin/dpkg-deb" <<'EOF'
#!/bin/sh
set -eu
test -x "$3/usr/bin/jpegview-linux"
test -f "$3/usr/share/icons/hicolor/64x64/apps/jpegview-linux.png"
grep -q '^Depends: libc6,' "$3/DEBIAN/control"
touch "$4"
EOF
cat > "$work_dir/bin/patchelf" <<'EOF'
#!/bin/sh
exit 0
EOF
chmod 755 "$work_dir"/bin/*
(
	cd "$work_dir"
	PATH="$work_dir/bin:$PATH" OUTPUT_DIR='deb output' SEVENZIP_SOURCE_ROOT='' RAR_BACKEND_ROOT='' \
		sh "$script_dir/package-deb.sh" 1.0.0 24 >/dev/null
	test -f 'deb output/jpegview-linux_1.0.0_ubuntu24_amd64.deb'
)
echo 'Debian package output path test passed.'
