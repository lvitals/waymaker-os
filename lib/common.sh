# Shared helpers for Waymaker OS build tooling.
# Comments and operator messages are in English.
# SPDX-License-Identifier: GPL-3.0-or-later

set -euo pipefail
# Failures inside $(...) must abort too.
shopt -s inherit_errexit

WMOS_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export WMOS_ROOT

WMOS_VERSION="${WMOS_VERSION:-$(date +%Y.%m.%d)}"
WMOS_WAYMAKER_URL="${WMOS_WAYMAKER_URL:-https://github.com/lvitals/waymaker.git}"
WMOS_WAYMAKER_REF="${WMOS_WAYMAKER_REF:-main}"

WMOS_OUT_DIR="${WMOS_OUT_DIR:-$WMOS_ROOT/out}"
WMOS_WORK_DIR="${WMOS_WORK_DIR:-$WMOS_ROOT/work}"
WMOS_VENDOR_DIR="${WMOS_VENDOR_DIR:-$WMOS_ROOT/vendor}"
WMOS_REPO_DIR="${WMOS_VENDOR_DIR}/repo"
WMOS_WAYMAKER_SRC="${WMOS_VENDOR_DIR}/waymaker"

# Arch Linux 32 mirror root (i686)
WMOS_ARCH32_MIRROR="${WMOS_ARCH32_MIRROR:-https://mirror.archlinux32.org}"

log()  { printf '[waymaker-os] %s\n' "$*"; }
warn() { printf '[waymaker-os] WARNING: %s\n' "$*" >&2; }
die()  { printf '[waymaker-os] ERROR: %s\n' "$*" >&2; exit 1; }

need_cmd() {
	command -v "$1" >/dev/null 2>&1 || die "Required command not found: $1"
}

# Delete a build tree that may hold files owned by subordinate uids.
remove_tree() {
	[[ -e "$1" ]] || return 0
	rm -rf -- "$1" 2>/dev/null && return 0
	unshare --map-auto --map-root-user --setuid 0 --setgid 0 rm -rf -- "$1" \
		|| die "Cannot remove $1"
}

ensure_dirs() {
	mkdir -p "$WMOS_OUT_DIR" "$WMOS_WORK_DIR" "$WMOS_VENDOR_DIR" "$WMOS_REPO_DIR"
}

# Two builds sharing the work dir corrupt each other.
lock_build() {
	need_cmd flock
	local lock="$WMOS_WORK_DIR/.build.lock" owner
	# Append mode: a failed attempt must not erase the owner's record.
	exec 9>>"$lock"
	if ! flock -n 9; then
		owner="$(cat "$lock")"
		die "Another build is already using $WMOS_WORK_DIR (${owner:-owner unknown}). Wait for it, stop it, or use another --work-dir and --out-dir"
	fi
	printf 'PID %s, started %s\n' "$$" "$(date +%T)" >"$lock"
}

normalize_arch() {
	case "$1" in
		x86_64|amd64|64) printf 'x86_64\n' ;;
		i686|i386|32)    printf 'i686\n' ;;
		all)             printf 'all\n' ;;
		*) die "Unsupported architecture: $1 (use x86_64, i686, or all)" ;;
	esac
}

arch_list() {
	local a
	a="$(normalize_arch "$1")"
	if [[ "$a" == all ]]; then
		printf 'x86_64\ni686\n'
	else
		printf '%s\n' "$a"
	fi
}

qemu_bin_for_arch() {
	case "$1" in
		x86_64) printf 'qemu-system-x86_64\n' ;;
		i686)   printf 'qemu-system-i386\n' ;;
		*) die "No QEMU binary mapping for $1" ;;
	esac
}

iso_name_for() {
	printf 'waymaker-os-%s-%s.iso' "$WMOS_VERSION" "$1"
}

img_name_for() {
	printf 'waymaker-os-%s-%s.img' "$WMOS_VERSION" "$1"
}

# The newest version with an ISO for arch $1 in $WMOS_OUT_DIR, or nothing.
latest_iso_version() {
	local f v=() n
	for f in "$WMOS_OUT_DIR"/waymaker-os-*-"$1".iso; do
		[[ -f "$f" ]] || continue
		n="${f##*/waymaker-os-}"
		v+=("${n%-"$1".iso}")
	done
	(( ${#v[@]} )) || return 0
	printf '%s\n' "${v[@]}" | sort -V | tail -n 1
}

# Sets ISO to the image of arch $1 that QEMU boots. Without --version, and when
# this run builds no ISO, it is the newest one, so a build made before midnight
# still boots after it. WMOS_VERSION follows, for the label of the image.
select_iso() {
	local v
	if [[ "${WMOS_PICK_LATEST_ISO:-0}" -eq 1 ]]; then
		v="$(latest_iso_version "$1")"
		[[ -n "$v" ]] && WMOS_VERSION="$v"
	fi
	ISO="$WMOS_OUT_DIR/$(iso_name_for "$1")"
	[[ -f "$ISO" ]] || die "ISO not found: $ISO (build with --build-iso first)"
}
