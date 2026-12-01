# Rank Arch mirrors by measured download speed, for the image build.
# SPDX-License-Identifier: GPL-3.0-or-later

# Used by pacman in the build only; the host's mirrorlist is never modified.
WMOS_MIRRORLIST="$WMOS_WORK_DIR/mirrorlist"

# Country to test: WMOS_MIRROR_COUNTRY, or the territory of the locale.
mirror_country() {
	local loc="${LC_ALL:-${LANG:-}}"
	if [[ -n "${WMOS_MIRROR_COUNTRY:-}" ]]; then
		printf '%s\n' "$WMOS_MIRROR_COUNTRY"
	elif [[ "$loc" =~ ^[a-z]+_([A-Z]{2}) ]]; then
		printf '%s\n' "${BASH_REMATCH[1]}"
	fi
}

# Run an Arch tool from the host, or else from the builder container.
mirror_tool() {
	if command -v "$1" >/dev/null 2>&1; then
		timeout 180 "$@"
	elif command -v podman >/dev/null 2>&1; then
		ensure_builder_image >&2
		timeout 180 podman run --rm -i --init "$WMOS_BUILDER_IMAGE" "$@"
	else
		return 127
	fi
}

rank_with_reflector() {
	local country
	local args=(--protocol 'https,http' --age 24 --sort rate --number 8
		--connection-timeout 4 --download-timeout 5)
	country="$(mirror_country)"
	if [[ -n "$country" ]]; then
		args+=(--country "$country")
	else
		args+=(--latest 20)
	fi
	mirror_tool reflector "${args[@]}"
}

# Arch's own list of mirrors, nothing from the host.
remote_mirrorlist() {
	local country
	need_cmd curl
	country="$(mirror_country)"
	curl -fsSL -m 60 "https://archlinux.org/mirrorlist/?country=${country:-all}&protocol=https&ip_version=4" \
		| sed -n 's/^#*\(Server = \)/\1/p'
}

rank_with_rankmirrors() {
	remote_mirrorlist | head -n 20 | mirror_tool rankmirrors -n 8 -
}

# Reuse a ranking for a day unless --refresh-mirrors was given.
rank_mirrors() {
	local tool tmp="$WMOS_MIRRORLIST.tmp"
	if [[ "${WMOS_REFRESH_MIRRORS:-0}" -eq 0 && -s "$WMOS_MIRRORLIST" \
		&& -n "$(find "$WMOS_MIRRORLIST" -mmin -1440)" ]]; then
		log "Using cached mirror ranking ($WMOS_MIRRORLIST)"
		return
	fi
	for tool in reflector rankmirrors; do
		log "Ranking mirrors with $tool"
		if "rank_with_$tool" >"$tmp" && grep -q '^Server' "$tmp"; then
			mv -f "$tmp" "$WMOS_MIRRORLIST"
			log "Fastest mirror: $(grep -m1 '^Server' "$WMOS_MIRRORLIST")"
			return
		fi
		warn "$tool could not rank mirrors"
	done
	rm -f "$tmp"
	warn "Using the mirrors of archlinux.org unranked"
	remote_mirrorlist >"$WMOS_MIRRORLIST" && [[ -s "$WMOS_MIRRORLIST" ]] \
		|| die "Cannot fetch the list of mirrors"
	# Do not cache the fallback: try ranking again next time.
	touch -d '2 days ago' "$WMOS_MIRRORLIST"
}
