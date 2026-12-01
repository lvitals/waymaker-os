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
download_packages() {
	local root="$1" conf="$2" cache="$1/var/cache/pacman/pkg" log="${WMOS_PACMAN_LOG:-/tmp/wmos-pacman.log}"
	local pid try rc now last_kib last_time start_kib kib total percent shown=10
	shift 2
	mkdir -p "$cache" "$root/var/lib/pacman"
	for ((try = 1; try <= DOWNLOAD_TRIES; try++)); do
		LC_ALL=C pacman --root "$root" --config "$conf" --cachedir "$cache" -Syw --noconfirm "$@" \
			</dev/null >"$log" 2>&1 &
		pid=$!
		last_time=$SECONDS total=0
		last_kib="$(du -sk "$cache" | cut -f1)" start_kib="$last_kib"
		while kill -0 "$pid" 2>/dev/null; do
			sleep 1
			kib="$(du -sk "$cache" 2>/dev/null | cut -f1)" || kib="$last_kib"
			if (( total == 0 )); then
				total="$(awk '/^Total Download Size:/ { print int($4 * ($5 == "GiB" ? 1048576 : 1024)) }' "$log")"
				total="${total:-0}"
				# the databases come first, outside the cache: they have their own time
				if (( total == 0 )); then
					if (( SECONDS - last_time >= STALL_SECONDS * 2 )); then kill "$pid" 2>/dev/null || true; break; fi
					continue
				fi
				total=$((start_kib + total)) last_time=$SECONDS last_kib="$kib"
			fi
			if (( total > 0 )); then
				percent=$((10 + 35 * kib / total))
				(( percent <= 45 )) || percent=45
				if (( percent > shown )); then progress "$percent" stage_download; shown=$percent; fi
			fi
			now=$SECONDS
			if (( now - last_time >= STALL_SECONDS )); then
				# nothing to count while signatures are checked: all is there then
				if (( kib - last_kib < STALL_KIB && kib < total )); then kill "$pid" 2>/dev/null || true; break; fi
				last_time=$now last_kib=$kib
			fi
		done
		rc=0
		wait "$pid" || rc=$?
		if (( rc == 0 )); then return 0; fi
		keep_complete "$cache"
		rm -f "$root/var/lib/pacman/db.lck"
		tail -n 5 "$log"
		log "Download attempt $try of $DOWNLOAD_TRIES did not finish"
		demote_mirror
	done
	return 1
}
