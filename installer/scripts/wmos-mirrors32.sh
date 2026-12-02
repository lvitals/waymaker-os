#!/bin/bash
# Ranks the Arch Linux 32 mirrors from where it runs: every HTTPS mirror of the official list,
# timed by a real database download, fastest first, so the nearest come first wherever this
# runs. Prints their base URLs, one per line. Arch Linux 32 has no status feed for reflector.
# Used by the build and by wmos-install.
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

LIST_URL="${WMOS_ARCH32_MIRRORLIST_URL:-https://www.archlinux32.org/mirrorlist/?country=all&protocol=https&ip_version=4}"
PROBE_SECONDS="${WMOS_MIRROR_PROBE_SECONDS:-5}"

say() { printf '%s\n' "$*" >&2; }

list="$(curl -fsSL -m 30 "$LIST_URL")" || { say "Cannot read the Arch Linux 32 mirror list: $LIST_URL"; exit 1; }
mirrors="$(sed -n 's|^#*Server = \(https://[^ ]*\)/\$arch/\$repo$|\1|p' <<<"$list" | awk '!seen[$0]++')"
[[ -n "$mirrors" ]] || { say "The Arch Linux 32 mirror list has no HTTPS mirror"; exit 1; }

# One after the other, so that they do not share the line.
ranked="$(while read -r m; do
	printf '%s %s\n' "$(curl -sL -o /dev/null -m "$PROBE_SECONDS" -w '%{speed_download} %{http_code}' \
		"$m/i686/extra/extra.db" || true)" "$m"
done <<<"$mirrors" | awk '$2 == 200' | sort -rn | awk '{print $3}')"
[[ -n "$ranked" ]] || { say "No Arch Linux 32 mirror answered"; exit 1; }
printf '%s\n' "$ranked"
