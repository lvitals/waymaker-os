#!/usr/bin/env bash
# The packages that can be added: for the page of the installer and for wmos-install.
# SPDX-License-Identifier: GPL-3.0-or-later
#   sync [multilib]        refresh the list of packages (root)
#   (what can be added, named by the AppStream catalog: wmos-probe programs <language>)
#   resolve <package...>   "count<TAB>bytes to download", all that comes with them; fails with pacman's reason
set -euo pipefail

DB="${WMOS_PACKAGES_DB:-/run/wmos-packages}"
CONF="${WMOS_PACMAN_CONF:-/etc/pacman.conf}"
SYNC_TIMEOUT="${WMOS_SYNC_TIMEOUT:-40}"
log() { printf '%s\n' "$*" >&2; }
export LC_ALL=C.UTF-8
here="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
# shellcheck source=wmos-download.sh
source "$here/wmos-download.sh"

# A database of its own: the live system's packages are not changed, nothing is "installed".
pac() { pacman --config "$DB/pacman.conf" --dbpath "$DB" --logfile /dev/null "$@"; }

case "${1:-}" in
sync)
	mkdir -p "$DB/local" "$DB/sync"
	cp "$CONF" "$DB/pacman.conf"
	if [[ "${2:-}" == multilib ]] && ! grep -q '^\[multilib\]' "$DB/pacman.conf"; then
		printf '\n[multilib]\nInclude = %s\n' "$MIRRORLIST" >>"$DB/pacman.conf"
	fi
	for ((try = 1; try <= DOWNLOAD_TRIES; try++)); do
		rm -f "$DB/db.lck"
		if timeout "$SYNC_TIMEOUT" pacman --config "$DB/pacman.conf" --dbpath "$DB" --logfile /dev/null -Sy \
			</dev/null >"$DB/log" 2>&1; then
			exit 0
		fi
		demote_mirror
	done
	tail -n 3 "$DB/log" >&2
	exit 1 ;;
resolve)
	shift
	[[ $# -gt 0 ]] || { printf '0\t0\n'; exit 0; }
	# not errexit inside $(): the reason is pacman's
	if ! out="$(pac -Sp --noconfirm --print-format '%n %s' "$@" 2>&1 </dev/null)"; then
		grep -m1 '^error:' <<<"$out" | sed 's/^error: //' >&2 || true
		exit 1
	fi
	awk 'NF == 2 && $2 ~ /^[0-9]+$/ { n++; b += $2 } END { printf "%d\t%.0f\n", n, b }' <<<"$out" ;;
*)
	echo "usage: wmos-packages sync|resolve" >&2
	exit 2 ;;
esac
