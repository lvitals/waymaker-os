# Downloads the packages, leaving a mirror that crawls. Sourced by wmos-install.
# SPDX-License-Identifier: GPL-3.0-or-later

# pacman only gives up below 1 B/s: less than this much in this time is a stall too.
STALL_SECONDS="${WMOS_STALL_SECONDS:-30}"
STALL_KIB="${WMOS_STALL_KIB:-1024}"
DOWNLOAD_TRIES="${WMOS_DOWNLOAD_TRIES:-6}"
MIRRORLIST="${WMOS_MIRRORLIST_FILE:-/etc/pacman.d/mirrorlist}"

# The first mirror goes to the end of the list.
demote_mirror() {
	local first tmp
	first="$(grep -m1 '^Server' "$MIRRORLIST" || true)"
	[[ -n "$first" ]] || return 0
	log "Slow mirror, trying the next one: ${first#Server = }"
	tmp="$(grep -vxF "$first" "$MIRRORLIST" || true)"
	printf '%s\n%s\n' "$tmp" "$first" >"$MIRRORLIST"
}

# pacman moves the files to the cache only after the last one: keep what is complete.
keep_complete() {
	local f
	for f in "$1"/download-*/*; do
		case "$f" in *.part) continue ;; *.pkg.tar.*) if [[ -f "$f" ]]; then mv -f "$f" "$1/"; fi ;; esac
	done
	rm -rf "$1"/download-*
}

# download_packages <root> <pacman.conf> <package...>: from 10 to 45 percent
# what has come so far, in KiB: the databases first, then the packages
# (du complains of a folder not made yet: pipefail must not end the download for it)
downloaded() { { du -skc "$@" 2>/dev/null || true; } | tail -n1 | cut -f1; }

# download_packages <root> <pacman.conf> <package...>: from 10 to 45 percent
download_packages() {
	local root="$1" conf="$2" cache="${WMOS_PACKAGE_CACHE:-$1/var/cache/pacman/pkg}" log="${WMOS_PACMAN_LOG:-/tmp/wmos-pacman.log}"
	local sync="$1/var/lib/pacman/sync" pid try rc last_kib last_time kib packages start total=0 size percent shown=10
	shift 2
	mkdir -p "$cache" "$root/var/lib/pacman"
	for ((try = 1; try <= DOWNLOAD_TRIES; try++)); do
		LC_ALL=C pacman --root "$root" --config "$conf" --cachedir "$cache" -Syw --noconfirm "$@" \
			</dev/null >"$log" 2>&1 &
		pid=$!
		last_time=$SECONDS total=0
		last_kib="$(downloaded "$cache" "$sync")" start="$(downloaded "$cache")"
		while kill -0 "$pid" 2>/dev/null; do
			sleep 1
			kib="$(downloaded "$cache" "$sync")"
			kib="${kib:-$last_kib}"
			# the bar: the packages alone
			packages="$(downloaded "$cache")"
			if (( total == 0 )); then
				size="$(awk '/^Total Download Size:/ { print int($4 * ($5 == "GiB" ? 1048576 : 1024)) }' "$log")"
				if [[ -n "$size" ]]; then total=$((start + size)); fi
			fi
			if (( total > 0 )); then
				percent=$((10 + 35 * (packages - start) / (total - start > 0 ? total - start : 1)))
				(( percent <= 45 )) || percent=45
				if (( percent > shown )); then progress "$percent" stage_download; shown=$percent; fi
			fi
			if (( SECONDS - last_time >= STALL_SECONDS )); then
				# all there: the signatures are being checked, nothing more comes
				if (( kib - last_kib < STALL_KIB && (total == 0 || packages < total) )); then
					kill "$pid" 2>/dev/null || true
					break
				fi
				last_time=$SECONDS last_kib=$kib
			fi
		done
		rc=0
		wait "$pid" || rc=$?
		if (( rc == 0 )); then
			if (( shown < 45 )); then progress 45 stage_download; fi
			return 0
		fi
		keep_complete "$cache"
		rm -f "$root/var/lib/pacman/db.lck" "$sync"/*.part
		tail -n 5 "$log"
		# a repository on this disk (file://) that is not there: no mirror has it
		if grep -q '^error: failed retrieving file .* from disk' "$log"; then
			log "A local repository cannot be read"
			return 1
		fi
		log "Download attempt $try of $DOWNLOAD_TRIES did not finish"
		demote_mirror
	done
	return 1
}
