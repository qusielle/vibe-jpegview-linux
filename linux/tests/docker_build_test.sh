#!/bin/sh
set -eu

SCRIPT_DIR=$(cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(cd -- "$SCRIPT_DIR/../.." && pwd)
TEMP_DIR=$(mktemp -d)
trap 'rm -rf "$TEMP_DIR"' EXIT HUP INT TERM

MOCK_BIN="$TEMP_DIR/bin"
TEST_HOME="$TEMP_DIR/home"
mkdir -p "$MOCK_BIN" "$TEST_HOME"
MAKE_LOG="$TEMP_DIR/make-arguments"
cat > "$MOCK_BIN/make" <<'EOF'
#!/bin/sh
set -eu
printf '%s\n' "$@" > "$DOCKER_BUILD_TEST_MAKE_LOG"
if [ "${DOCKER_BUILD_TEST_WRITE_BINARY:-0}" = 1 ]; then
	test "$1" = -C
	cd -- "$2"
	for argument do
		case "$argument" in
			BUILD_DIR=*)
				dir=${argument#BUILD_DIR=}
				case "$dir" in *[[:space:]]*) exit 1 ;; esac
				printf '%s\n' fixture > "$dir/jpegview-linux"
				exit 0 ;;
		esac
	done
	exit 1
fi
EOF
chmod 755 "$MOCK_BIN/make"

run_binary_and_expect_version() {
	source_dir=$1
	expected_version=$2
	environment_version=$3
	shift 3
	rm -f "$MAKE_LOG"
	JPEGVIEW_SOURCE_DIR="$source_dir" \
	OUTPUT_DIR="$TEMP_DIR/output" \
	JPEGVIEW_VERSION="$environment_version" \
	HOME="$TEST_HOME" \
	DOCKER_BUILD_TEST_MAKE_LOG="$MAKE_LOG" \
	PATH="$MOCK_BIN:$PATH" \
		sh "$REPO_DIR/linux/docker-build.sh" binary "$@" >/dev/null
	actual_version=$(sed -n 's/^VERSION=//p' "$MAKE_LOG")
	if [ "$actual_version" != "$expected_version" ]; then
		echo "Expected Docker build version '$expected_version', got '$actual_version'" >&2
		exit 1
	fi
}

automatic_version=$(cd "$REPO_DIR" && GIT_OPTIONAL_LOCKS=0 sh ./linux/version.sh)
run_binary_and_expect_version "$REPO_DIR" "$automatic_version" ''
run_binary_and_expect_version "$REPO_DIR" environment-version environment-version
run_binary_and_expect_version "$REPO_DIR" argument-version environment-version argument-version

# Make runs from linux/, while relative OUTPUT_DIR is supplied by the caller.
(
	cd -- "$TEMP_DIR"
	for output in relative-output 'relative output with spaces'; do
		OUTPUT_DIR="$output" JPEGVIEW_SOURCE_DIR="$REPO_DIR" \
		SEVENZIP_SOURCE_ROOT='' RAR_BACKEND_ROOT='' \
		DOCKER_BUILD_TEST_WRITE_BINARY=1 DOCKER_BUILD_TEST_MAKE_LOG="$MAKE_LOG" \
		PATH="$MOCK_BIN:$PATH" sh "$REPO_DIR/linux/docker-build.sh" binary 1.2.3 >/dev/null
		test -f "$output/jpegview-linux"
	done
	alias_path=$(sed -n 's/^BUILD_DIR=//p' "$MAKE_LOG")
	test -n "$alias_path"
	test ! -L "$alias_path"
)

SOURCE_SNAPSHOT="$TEMP_DIR/source-snapshot"
mkdir -p "$SOURCE_SNAPSHOT/linux"
cp "$REPO_DIR/linux/version.sh" "$REPO_DIR/linux/build-package-binary.sh" "$SOURCE_SNAPSHOT/linux/"
GIT_CEILING_DIRECTORIES="$TEMP_DIR" \
	run_binary_and_expect_version "$SOURCE_SNAPSHOT" 0.0.0+unknown ''

CONFIG_SNAPSHOT="$TEMP_DIR/config-snapshot"
mkdir -p "$CONFIG_SNAPSHOT/linux" "$CONFIG_SNAPSHOT/.git"
cp "$REPO_DIR/linux/build-package-binary.sh" "$CONFIG_SNAPSHOT/linux/"
cat > "$CONFIG_SNAPSHOT/linux/version.sh" <<'EOF'
#!/bin/sh
if [ "${GIT_OPTIONAL_LOCKS:-}" = 0 ]; then
	printf '%s\n' container-safe-directory
else
	exit 1
fi
EOF
run_binary_and_expect_version "$CONFIG_SNAPSHOT" container-safe-directory ''
safe_directories=$(HOME="$TEST_HOME" git config --global --get-all safe.directory)
if ! printf '%s\n' "$safe_directories" | grep -Fqx "$CONFIG_SNAPSHOT"; then
	echo 'Docker build wrapper did not add the mounted source to the container Git safe-directory list' >&2
	exit 1
fi

if [ "$(id -u)" -eq 0 ] && command -v chown >/dev/null 2>&1; then
	FOREIGN_SOURCE="$TEMP_DIR/foreign-owner-source"
	mkdir -p "$FOREIGN_SOURCE/linux"
	cp "$REPO_DIR/linux/version.sh" "$REPO_DIR/linux/build-package-binary.sh" "$FOREIGN_SOURCE/linux/"
	git -C "$FOREIGN_SOURCE" init -q
	git -C "$FOREIGN_SOURCE" config user.name 'Docker Version Test'
	git -C "$FOREIGN_SOURCE" config user.email 'docker-version-test@example.invalid'
	git -C "$FOREIGN_SOURCE" add linux/version.sh linux/build-package-binary.sh
	git -C "$FOREIGN_SOURCE" commit -qm initial
	git -C "$FOREIGN_SOURCE" tag -a 1.2.3 -m 'Docker version test tag'
	chown -R 1000:1000 "$FOREIGN_SOURCE/.git"
	if HOME="$TEST_HOME" git -C "$FOREIGN_SOURCE" rev-parse --verify HEAD >/dev/null 2>&1; then
		echo 'Git ownership regression test setup unexpectedly allowed untrusted metadata' >&2
		exit 1
	fi
	run_binary_and_expect_version "$FOREIGN_SOURCE" 1.2.3 ''
fi

SEVENZIP_SOURCE="$TEMP_DIR/sevenzip-source"
SEVENZIP_OUTPUT="$TEMP_DIR/sevenzip-output"
mkdir -p "$SEVENZIP_SOURCE/DOC" "$SEVENZIP_OUTPUT/lib/jpegview-linux"
printf '%s\n' 'test source license' > "$SEVENZIP_SOURCE/DOC/License.txt"
printf '%s\n' 'test LGPL text' > "$SEVENZIP_SOURCE/DOC/copying.txt"
printf '%s\n' 'test plugin' > "$SEVENZIP_OUTPUT/lib/jpegview-linux/7z.so"
JPEGVIEW_SOURCE_DIR="$REPO_DIR" \
OUTPUT_DIR="$SEVENZIP_OUTPUT" \
SEVENZIP_SOURCE_ROOT="$SEVENZIP_SOURCE" \
SEVENZIP_SOURCE_ARCHIVE="$TEMP_DIR/missing-sevenzip-source.tar.gz" \
RAR_BACKEND_ROOT='' \
DOCKER_BUILD_TEST_MAKE_LOG="$MAKE_LOG" \
PATH="$MOCK_BIN:$PATH" \
	sh "$REPO_DIR/linux/docker-build.sh" binary archive-test >/dev/null
generated_archive="$SEVENZIP_OUTPUT/share/doc/jpegview-linux/7zip-24.09-source.tar.gz"
tar -tzf "$generated_archive" > "$TEMP_DIR/sevenzip-source-members"
if ! grep -Fqx 'sevenzip-source/DOC/License.txt' "$TEMP_DIR/sevenzip-source-members"; then
	echo 'Docker binary build did not package its fallback 7-Zip source archive' >&2
	exit 1
fi

echo 'Docker build version tests passed.'
