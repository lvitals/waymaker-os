#!/usr/bin/env bash
# Succeeds when the repositories of the packages can be reached. No output.
# SPDX-License-Identifier: GPL-3.0-or-later
set -u
LIST="${WMOS_MIRRORLIST_FILE:-/etc/pacman.d/mirrorlist}"
arch=x86_64
[[ "$(uname -m)" == x86_64 ]] || arch=i686
tried=0
while read -r _ _ url; do
	url="${url//\$repo/core}"
	url="${url//\$arch/$arch}"
	if curl -fsIL -o /dev/null --connect-timeout 4 -m 8 "$url/core.db"; then exit 0; fi
	tried=$((tried + 1))
	[[ "$tried" -lt 4 ]] || break
done < <(grep '^Server' "$LIST")
exit 1
