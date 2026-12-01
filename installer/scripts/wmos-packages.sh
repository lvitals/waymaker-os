#!/usr/bin/env bash
# The packages that can be added: for the page of the installer and for wmos-install.
# SPDX-License-Identifier: GPL-3.0-or-later
#   sync [multilib]        refresh the list of packages (root)
#   list <language>        "kind<TAB>package<TAB>name<TAB>summary<TAB>icon<TAB>categories"
#                          kind: app (a program with a name and an icon), package, group
#   resolve <package...>   "count<TAB>bytes to download", all that comes with them; fails with pacman's reason
set -euo pipefail

DB="${WMOS_PACKAGES_DB:-/run/wmos-packages}"
CATALOG="${WMOS_CATALOG:-/usr/share/swcatalog}"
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
list)
	lang="${2:-en}"
	# "extra/firefox 1.0 (group) [installed]" and the description on the next line
	pac -Ss | awk '
		/^[^ ]/ { split($1, a, "/"); name = a[2]; next }
		name != "" { sub(/^ +/, ""); gsub(/\t/, " "); print name "\t" $0; name = "" }' | sort -t$'\t' -u -k1,1 >"$DB/packages"
	[[ -s "$DB/packages" ]]
	{ zcat "$CATALOG"/xml/*.xml.gz 2>/dev/null || true; } | awk -v lang="$lang" -v dir="$CATALOG/icons" -v packages="$DB/packages" '
		function text(s) {
			sub(/^[^>]*>/, "", s); sub(/<\/.*/, "", s)
			gsub(/&lt;/, "<", s); gsub(/&gt;/, ">", s); gsub(/&quot;/, "\"", s); gsub(/&apos;/, "\047", s)
			gsub(/&amp;/, "\\&", s); gsub(/\t/, " ", s)
			return s
		}
		# the language asked for, or the one it is a kind of ("pt" for "pt_BR"), or English
		function rank(s, l) {
			if (s !~ /xml:lang=/) return 1
			match(s, /xml:lang="[^"]*"/); l = substr(s, RSTART + 10, RLENGTH - 11); gsub(/-/, "_", l)
			return l == lang ? 3 : l == short ? 2 : 0
		}
		BEGIN {
			short = lang; sub(/_.*/, "", short)
			while ((getline row < packages) > 0) { split(row, a, "\t"); known[a[1]] = 1 }
		}
		/<components/ { match($0, /origin="[^"]*"/); origin = substr($0, RSTART + 8, RLENGTH - 9) }
		/^ *<component / { type = $0; nr = sr = 0; name = summary = pkg = icon = cats = ""; deep = 0; next }
		/^  <name[ >]/ { r = rank($0); if (r > nr) { nr = r; name = text($0) } }
		/^  <summary[ >]/ { r = rank($0); if (r > sr) { sr = r; summary = text($0) } }
		/^  <pkgname>/ { pkg = text($0) }
		/^  <icon type="cached" width="64"/ { if (icon == "") icon = dir "/" origin "/64x64/" text($0) }
		/^    <category>/ { cats = cats " " text($0) }
		/^<\/component>/ {
			if (type ~ /(desktop|console)-application/ && pkg in known && name != "" &&
			    (!(pkg in best) || length(name) < length(best[pkg]))) {
				best[pkg] = name
				line[pkg] = "app\t" pkg "\t" name "\t" summary "\t" icon "\t" cats " "
			}
		}
		END { for (pkg in line) print line[pkg] }' >"$DB/apps"
	cat "$DB/apps"
	awk -F'\t' 'NR == FNR { app[$2] = 1; next } !($1 in app) { print "package\t" $1 "\t" $1 "\t" $2 "\t\t" }' "$DB/apps" "$DB/packages"
	pac -Sg | sort -u | awk 'NF { print "group\t" $1 "\t" $1 "\t\t\t" }' ;;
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
	echo "usage: wmos-packages sync|list|resolve" >&2
	exit 2 ;;
esac
