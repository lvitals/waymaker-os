#!/usr/bin/env bash
# Graphics cards and the packages they need: for the pages of the installer and for wmos-install.
# SPDX-License-Identifier: GPL-3.0-or-later
#   detect               "vendor<TAB>device<TAB>kernel driver<TAB>name", one line a card
#   options              "value<TAB>names of the cards": the choices that work on this computer
#   packages <choice> <kernel>
# WMOS_PCI_DIR, WMOS_PCI_IDS and WMOS_ARCH replace what is read from the computer (tests).
set -euo pipefail

PCI="${WMOS_PCI_DIR:-/sys/bus/pci/devices}"
IDS="${WMOS_PCI_IDS:-/usr/share/hwdata/pci.ids}"
ARCH="${WMOS_ARCH:-$(uname -m)}"
[[ "$ARCH" == x86_64 ]] || ARCH=i686

name_of() {
	local vendor="$1" device="$2" short name=""
	case "$vendor" in
		8086) short=Intel ;; 1002) short=AMD ;; 10de) short=Nvidia ;;
		1af4|1b36|1234) short=QEMU ;; 15ad) short=VMware ;; 80ee) short=VirtualBox ;;
		*) short="PCI $vendor" ;;
	esac
	if [[ -r "$IDS" ]]; then
		name="$(awk -v v="$vendor" -v d="$device" '
			/^[0-9a-f]/ { in_v = ($1 == v); next }
			in_v && /^\t[0-9a-f]/ && $1 == d { sub(/^\t[0-9a-f]+ +/, ""); print; exit }' "$IDS")"
	fi
	# "Kaby Lake-U GT2 [HD Graphics 620]": what is in the brackets is the name people know
	if [[ "$name" =~ \[([^]]+)\] ]]; then name="${BASH_REMATCH[1]}"; fi
	name="${name:-$device}"
	printf '%s %s' "$short" "${name:0:28}"
}

detect() {
	local d vendor device driver class
	for d in "$PCI"/*; do
		[[ -r "$d/class" && -r "$d/vendor" && -r "$d/device" ]] || continue
		read -r class <"$d/class"
		# display controllers: VGA, 3D and others
		[[ "$class" == 0x03* ]] || continue
		read -r vendor <"$d/vendor"
		read -r device <"$d/device"
		vendor="${vendor#0x}" device="${device#0x}" driver=-
		if [[ -e "$d/driver" ]]; then driver="$(basename "$(readlink "$d/driver")")"; fi
		printf '%s\t%s\t%s\t%s\n' "$vendor" "$device" "$driver" "$(name_of "$vendor" "$device")"
	done
}

# The oldest packages that do: none | old (VA-API of libva-intel-driver) | vulkan (the same,
# with Vulkan) | media (intel-media-driver) | vpl (Quick Sync). An unknown card is a new one.
intel_kind() {
	case "$1" in
		# i8xx, i9xx, Pineview, GMA 500 to 3650
		1132|7121|7123|7125|3577|3582|358e|2562|2572|2582|258a|2592|2772|27a2|27ae|29b2|29c2|29d2) echo none ;;
		a001|a011|8108|8109|0be[0-9a-f]) echo none ;;
		# 965, G45, Ironlake, Sandy Bridge
		2972|2982|2992|29a2|2a02|2a12|2a42|2e[0-9a-f][0-9a-f]|0042|0046|010[0-9a-f]|011[0-9a-f]|012[0-9a-f]) echo old ;;
		# Apollo Lake, Gemini Lake (before Haswell, whose numbers they share)
		0a84|1a84|1a85|5a84|5a85|3184|3185) echo media ;;
		# Ivy Bridge, Bay Trail, Haswell, Cherry Trail
		015[0-9a-f]|016[0-9a-f]|0f3[0-9a-f]|04[0-9a-f][0-9a-f]|0a[0-9a-f][0-9a-f]) echo vulkan ;;
		0c[0-9a-f][0-9a-f]|0d[0-9a-f][0-9a-f]|22b[0-9a-f]) echo vulkan ;;
		# Broadwell, Skylake, Kaby Lake, Coffee Lake, Comet Lake, Ice Lake, Elkhart and Jasper Lake
		16[0-9a-f][0-9a-f]|19[0-9a-f][0-9a-f]|59[0-9a-f][0-9a-f]|87c[0-9a-f]) echo media ;;
		3e[0-9a-f][0-9a-f]|9b[0-9a-f][0-9a-f]|8a[0-9a-f][0-9a-f]|45[0-9a-f][0-9a-f]|4e[0-9a-f][0-9a-f]) echo media ;;
		*) echo vpl ;;
	esac
}

intel_packages() {
	local kind="$1"
	# Arch Linux 32 has neither intel-media-driver nor vpl-gpu-rt
	if [[ "$ARCH" == i686 && ( "$kind" == media || "$kind" == vpl ) ]]; then kind=vulkan; fi
	case "$kind" in
		old)    echo libva-intel-driver ;;
		vulkan) echo vulkan-intel libva-intel-driver ;;
		media)  echo vulkan-intel intel-media-driver ;;
		vpl)    echo vulkan-intel intel-media-driver libvpl vpl-gpu-rt ;;
		all)    if [[ "$ARCH" == i686 ]]; then echo vulkan-intel libva-intel-driver
			else echo vulkan-intel libva-intel-driver intel-media-driver libvpl vpl-gpu-rt; fi ;;
	esac
}

# nvidia-open drives Turing (GTX 16, RTX 20) and later only.
nvidia_open() { [[ "$ARCH" == x86_64 ]] && (( 16#$1 >= 16#1e00 )); }

nouveau_packages() {
	# The Vulkan of nouveau: Kepler and later, or Turing and later in the mesa of Arch Linux 32.
	if [[ "$ARCH" == i686 ]]; then
		if (( 16#$1 >= 16#1e00 )); then echo vulkan-nouveau; fi
		return
	fi
	case "$1" in
		0f[c-f]?|10[0-3]?|11[89a-f]?|12[89ab]?|1[3-9a-f]??|[2-9a-f]???) echo vulkan-nouveau ;;
	esac
}

# $1: vendor of the cards to consider, or "any"; the cards nvidia-open drives are left out with $2
card_packages() {
	local vendor device driver _
	while IFS=$'\t' read -r vendor device driver _; do
		[[ "$1" == any || "$1" == "$vendor" ]] || continue
		case "$vendor" in
			8086) intel_packages "$(intel_kind "$device")" ;;
			# the "radeon" driver: cards older than GCN, without Vulkan
			1002) if [[ "$driver" != radeon ]]; then echo vulkan-radeon; fi ;;
			10de) if [[ "${2:-}" != nvidia ]] || ! nvidia_open "$device"; then nouveau_packages "$device"; fi ;;
		esac
	done <<<"$CARDS"
}

has_vendor() { grep -q "^$1"$'\t' <<<"$CARDS"; }
has_nvidia_open() {
	local vendor device _
	while IFS=$'\t' read -r vendor device _; do
		if [[ "$vendor" == 10de ]] && nvidia_open "$device"; then return 0; fi
	done <<<"$CARDS"
	return 1
}

packages() {
	local choice="$1" kernel="$2"
	echo mesa
	case "$choice" in
		auto) card_packages any ;;
		all)  intel_packages all; echo vulkan-radeon vulkan-nouveau ;;
		intel) if has_vendor 8086; then card_packages 8086; else intel_packages all; fi ;;
		amd)   if has_vendor 1002; then card_packages 1002; else echo vulkan-radeon; fi ;;
		nouveau) if has_vendor 10de; then card_packages 10de; else echo vulkan-nouveau; fi ;;
		nvidia)
			has_nvidia_open || { echo "nvidia-open needs a GTX 16, RTX 20 or newer card" >&2; return 1; }
			# the other card of a hybrid notebook draws the screen
			card_packages any nvidia
			echo nvidia-open-dkms "$kernel-headers" libva-nvidia-driver ;;
		vm) ;;
		*) echo "unknown graphics choice: $choice" >&2; return 1 ;;
	esac
}

CARDS="$(detect)"
case "${1:-}" in
	detect) if [[ -n "$CARDS" ]]; then printf '%s\n' "$CARDS"; fi ;;
	options)
		printf 'auto\t%s\n' "$(cut -f4 <<<"$CARDS" | awk 'NF && !seen[$0]++ { printf "%s%s", sep, $0; sep = " + " }')"
		printf '%s\t\n' all intel amd nouveau
		if has_nvidia_open; then printf 'nvidia\t\n'; fi
		printf 'vm\t\n' ;;
	packages)
		list="$(packages "${2:?}" "${3:-linux-lts}")"
		tr ' ' '\n' <<<"$list" | awk 'NF && !seen[$0]++' ;;
	*) echo "usage: wmos-gfx detect|options|packages <choice> [kernel]" >&2; exit 2 ;;
esac
