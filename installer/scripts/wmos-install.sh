#!/usr/bin/env bash
# Waymaker OS install backend — archinstall-inspired, Waymaker-only desktop.
# Progress for the graphical installer: "@@PROGRESS <percent> <stage>" lines.
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
LOG_FILE="${WMOS_INSTALL_LOG:-/tmp/wmos-install.log}"
TARGET="${WMOS_TARGET_ROOT:-/mnt}"
SHARE=/usr/share/waymaker-os
# The pacman repository of Waymaker OS (lib/deploy-waymaker.sh publishes it); $arch is pacman's.
WAYMAKER_REPO='https://github.com/lvitals/waymaker/releases/download/repo-$arch'
CONFIG="" REMOVE_CONFIG=0 CHECK_ONLY=0

log() { printf '%s\n' "$*"; }
die() { printf 'ERROR: %s\n' "$*"; exit 1; }
progress() { printf '@@PROGRESS %d %s\n' "$1" "$2"; }

usage() {
	cat <<EOF
Usage: wmos-install --config <file.json> [--remove-config] [--check]
Installs Arch Linux with Waymaker as the only desktop.
  --remove-config  Delete the file once read (it holds passwords)
  --check          Validate the configuration and exit
EOF
}

while [[ $# -gt 0 ]]; do
	case "$1" in
		--config) CONFIG="${2:-}"; shift 2 ;;
		--remove-config) REMOVE_CONFIG=1; shift ;;
		--check) CHECK_ONLY=1; shift ;;
		-h|--help) usage; exit 0 ;;
		*) die "Unknown option: $1" ;;
	esac
done
[[ -n "$CONFIG" && -f "$CONFIG" ]] || die "Missing --config file"
command -v jq >/dev/null || die "jq is required"

JSON="$(cat "$CONFIG")"
if [[ "$REMOVE_CONFIG" -eq 1 ]]; then rm -f "$CONFIG"; fi
# get <key> <default>
get() { jq -r --arg k "$1" --arg d "${2:-}" 'if has($k) and .[$k] != "" then .[$k] | tostring else $d end' <<<"$JSON"; }
on() { [[ "$(get "$1" "${2:-false}")" == true ]]; }
# one_of <key> <default> <pattern>: a value that is one of the choices
one_of() {
	local v
	v="$(get "$1" "$2")"
	[[ "$v" =~ ^($3)$ ]] || die "Invalid $1: $v" >&2	# the output is the value
	printf '%s' "$v"
}

# --- configuration, all checked before the disk is touched ---
ARCH=x86_64
[[ "$(uname -m)" == x86_64 ]] || ARCH=i686
UEFI=0
if [[ -d /sys/firmware/efi ]]; then UEFI=1; fi

DISK="$(get disk_device)"
MODE="$(one_of disk_mode erase 'erase|free|replace|plan')"
ROOT_PART="$(get root_partition)"
BOOT_DISK="$(get boot_disk same)"
PLAN="$(get partition_plan)"
FS="$(one_of filesystem ext4 'ext4|btrfs|xfs|f2fs')"
BOOT_SIZE="$(one_of boot_size 1024 '512|1024|2048')"
HOME_LAYOUT="$(one_of home_layout none 'none|50|70|other')"
SWAP_DISK="$(one_of swap_disk 0 '0|1|2|4|8|16')"
ZRAM_ALGO="$(one_of zram_algorithm zstd 'zstd|lz4|lz4hc|lzo-rle|lzo')"
ZRAM_SIZE="$(one_of zram_size half 'quarter|half|full')"
BOOTLOADER="$(one_of bootloader grub 'grub|systemd-boot')"
BOOT_TIMEOUT="$(one_of boot_timeout 3 '0|3|5|10')"
KERNEL="$(one_of kernel linux-lts 'linux|linux-lts|linux-zen|linux-hardened')"
GFX="$(one_of gfx_driver auto 'auto|all|intel|amd|nouveau|nvidia|vm')"
MICROCODE="$(one_of microcode auto 'auto|intel|amd|none')"
FIRMWARE="$(one_of firmware full 'full|none')"
AUDIO="$(one_of audio pipewire 'pipewire|none')"
BLUETOOTH="$(one_of bluetooth auto 'auto|on|off')"
NETWORK="$(one_of network_mode networkmanager 'networkmanager|networkd|none')"
FIREWALL="$(one_of firewall none 'none|ufw|firewalld')"
FONTS="$(one_of fonts basic 'basic|emoji|all')"
MIRRORS="$(one_of mirror_region auto 'auto|keep|[A-Z][A-Z]')"
PARALLEL="$(one_of parallel_downloads 5 '[0-9]+')"
RTC="$(one_of rtc utc 'utc|local')"
ROOT_MODE="$(one_of root_mode locked 'locked|same|password')"
LOCALE="$(one_of locale en_US.UTF-8 '[A-Za-z_]+\.UTF-8')"
KEYMAP="$(one_of keymap us '[A-Za-z0-9_.+-]+')"
FONT="$(one_of console_font default8x16 '[A-Za-z0-9-]+')"
XKB_LAYOUT="$(one_of xkb_layout '' '[A-Za-z0-9_,-]*')"
XKB_VARIANT="$(one_of xkb_variant '' '[A-Za-z0-9_,-]*')"
XKB_MODEL="$(one_of xkb_model '' '[A-Za-z0-9_+-]*')"
XKB_OPTIONS="$(one_of xkb_options '' '[A-Za-z0-9_:,+-]*')"
PACKAGES="$(one_of packages '' '([A-Za-z0-9@._+-]+( [A-Za-z0-9@._+-]+)*)?')"
TIMEZONE="$(one_of timezone UTC '[A-Za-z0-9_/+-]+')"
NAME="$(one_of hostname waymaker '[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?')"
AUTOLOGIN="$(one_of autologin '' '([a-z][a-z0-9_-]{0,31})?')"
ROOT_PW="$(get root_password)"
LUKS_PW="$(get luks_password)"
# Not offered by the interface: unattended installs and tests (a serial console).
KERNEL_PARAMS="$(one_of kernel_params '' '[A-Za-z0-9=,._ -]*')"

# --- the users: what is of each one at the same index of every list ---
LOGINS=() NAMES=() FACES=() ADMINS=() LATERS=() PASSWORDS=()
user_field() { jq -r --argjson i "$1" --arg k "$2" '.users[$i][$k] // "" | tostring' <<<"$JSON"; }
read_users() {
	local i count login name
	local -A seen=()
	count="$(jq -r 'if (.users | type) == "array" then .users | length else 0 end' <<<"$JSON")"
	(( count > 0 )) || die "There are no users"
	(( count <= 16 )) || die "Too many users"
	for ((i = 0; i < count; i++)); do
		login="$(user_field "$i" login)"
		name="$(user_field "$i" name)"
		[[ "$login" =~ ^[a-z][a-z0-9_-]{0,31}$ && "$login" != root ]] || die "Invalid login name: $login"
		[[ -z "${seen[$login]:-}" ]] || die "Two users named $login"
		seen[$login]=1
		[[ ! "$name" =~ [:,=[:cntrl:]] && "${#name}" -le 127 ]] || die "Invalid full name of $login"
		[[ "$(user_field "$i" face)" =~ ^[a-z]*$ ]] || die "Invalid picture of $login"
		LOGINS+=("$login")
		NAMES+=("$name")
		FACES+=("$(user_field "$i" face)")
		ADMINS+=("$(user_field "$i" admin)")
		LATERS+=("$(user_field "$i" password_at_first_login)")
		PASSWORDS+=("$(user_field "$i" password)")
		[[ "${LATERS[i]}" == true || -n "${PASSWORDS[i]}" ]] || die "$login has no password"
	done
}
read_users
# the first administrator: -1 when there is none
ADMIN=-1
for i in "${!LOGINS[@]}"; do
	if [[ "${ADMINS[i]}" == true ]]; then ADMIN="$i"; break; fi
done
case "$ROOT_MODE" in
	locked) (( ADMIN >= 0 )) || die "With root locked some user must be an administrator" ;;
	same) (( ADMIN >= 0 )) && [[ "${LATERS[ADMIN]}" != true ]] || die "There is no administrator's password to give root" ;;
	password) [[ -n "$ROOT_PW" ]] || die "root_password is empty" ;;
esac
if [[ -n "$AUTOLOGIN" ]]; then
	known=0
	for i in "${!LOGINS[@]}"; do
		if [[ "${LOGINS[i]}" == "$AUTOLOGIN" && "${LATERS[i]}" != true ]]; then known=1; fi
	done
	(( known )) || die "$AUTOLOGIN cannot log in automatically"
fi
if on encrypt; then [[ -n "$LUKS_PW" ]] || die "luks_password is empty"; fi
if [[ "$ARCH" == i686 ]]; then
	[[ "$KERNEL" =~ ^linux(-lts)?$ ]] || die "$KERNEL does not exist for i686"
	[[ "$BOOTLOADER" == grub ]] || die "i686 boots with GRUB only"
fi
if [[ "$BOOTLOADER" == systemd-boot && "$MODE" == plan ]] && grep -qE 'use /dev/[^ ]+ /efi |use [^ ]+ /boot ' <<<"$PLAN"; then
	die "systemd-boot needs an EFI partition of its own"
fi
[[ "$BOOTLOADER" == grub || "$UEFI" -eq 1 ]] || die "systemd-boot needs UEFI"
[[ "$BOOTLOADER" == grub || "$BOOT_DISK" == same ]] || die "Another boot disk needs GRUB"
[[ "$BOOT_DISK" != "$DISK" ]] || BOOT_DISK=same
[[ "$MODE" != plan || -n "$PLAN" ]] || die "There is no plan of the partitions"
# the file systems of the plan, for their tools
PLAN_FS=""
if [[ "$MODE" == plan ]]; then
	PLAN_FS="$(tr ';' '\n' <<<"$PLAN" | awk '$1 == "use" && $4 != "keep" { print $4 }' | sort -u)"
	FS="$(tr ';' '\n' <<<"$PLAN" | awk '$1 == "use" && $3 == "/" { print $4; exit }')"
	[[ "$FS" =~ ^(ext4|btrfs|xfs|f2fs)$ ]] || die "Invalid plan of the partitions"
fi
if [[ "$CHECK_ONLY" -eq 1 ]]; then log "Configuration OK"; exit 0; fi

[[ "$(id -u)" -eq 0 ]] || die "Must run as root"
[[ -d /run/archiso ]] || die "Only runs on the Waymaker OS live medium"
install -m 600 /dev/null "$LOG_FILE"
exec > >(tee -a "$LOG_FILE") 2>&1

[[ -b "$DISK" && "$(lsblk -dno TYPE "$DISK")" == disk ]] || die "Not a disk: ${DISK:-<empty>}"
LIVE="$(findmnt -no SOURCE /run/archiso/bootmnt 2>/dev/null || true)"
LIVE_DISK="$(lsblk -no PKNAME "${LIVE:-/nonexistent}" 2>/dev/null | head -n1 || true)"
for d in "$DISK" "$BOOT_DISK"; do
	if [[ "$d" == "$LIVE" || "$d" == "/dev/$LIVE_DISK" ]]; then die "$d is the installation medium"; fi
done

# --- helpers ---
# The partition a running sgdisk created: $1 disk, $2 number.
part_path() { if [[ "$1" =~ [0-9]$ ]]; then printf '%sp%s' "$1" "$2"; else printf '%s%s' "$1" "$2"; fi; }
settle() { partprobe "$DISK" 2>/dev/null || true; udevadm settle; sleep 1; }
find_esp() { lsblk -nrpo PATH,PARTTYPE "$1" | awk 'tolower($2) == "c12a7328-f81f-11d2-ba4b-00a0c93ec93b" { print $1; exit }'; }
NEW_PART=""
# new_part <size, 0: the rest> <type> <name>
new_part() {
	local n size="$1"
	n="$(sgdisk -p "$DISK" | awk '/^ +[0-9]+ /{ if ($1 > m) m = $1 } END { print m + 1 }')"
	[[ "$size" == 0 ]] || size="+$size"
	sgdisk -n "$n:0:$size" -t "$n:$2" -c "$n:$3" "$DISK" >/dev/null
	settle
	NEW_PART="$(part_path "$DISK" "$n")"
	[[ -b "$NEW_PART" ]] || die "Partition $NEW_PART did not appear"
	wipefs -aq "$NEW_PART"
}
make_fs() {
	case "$FS" in
		ext4)  mkfs.ext4 -qF "$1" ;;
		btrfs) mkfs.btrfs -qf "$1" ;;
		xfs)   mkfs.xfs -qf "$1" ;;
		f2fs)  mkfs.f2fs -qf "$1" ;;
	esac
}
MOUNT_OPTS=defaults
if [[ "$FS" == btrfs ]] && on btrfs_compress true; then MOUNT_OPTS="compress=zstd"; fi
# lock <partition> <name>: LUKS when asked; the device to use in LOCKED
lock() {
	LOCKED="$1"
	on encrypt || return 0
	printf '%s' "$LUKS_PW" | cryptsetup luksFormat -q --type luks2 --key-file=- "$1"
	printf '%s' "$LUKS_PW" | cryptsetup open --key-file=- "$1" "$2"
	LOCKED="/dev/mapper/$2"
}
cleanup() {
	local rc=$?
	trap - EXIT
	umount -R "$TARGET" 2>/dev/null || true
	cryptsetup close wmos-home 2>/dev/null || true
	cryptsetup close wmos-root 2>/dev/null || true
	exit "$rc"
}

# --- what must hold before anything is erased ---
progress 1 stage_start
if mountpoint -q "$TARGET"; then die "$TARGET is in use"; fi
if [[ "$MODE" != plan ]]; then
while read -r mp; do
	if [[ -n "$mp" ]]; then die "$DISK is in use ($mp)"; fi
done < <(lsblk -nro MOUNTPOINT "$DISK")
fi
OTHER_ESP=""
if [[ "$BOOT_DISK" != same ]]; then
	[[ -b "$BOOT_DISK" ]] || die "Not a disk: $BOOT_DISK"
	if [[ "$UEFI" -eq 1 ]]; then
		OTHER_ESP="$(find_esp "$BOOT_DISK")"
		[[ -n "$OTHER_ESP" ]] || die "$BOOT_DISK has no EFI partition"
	elif [[ "$(lsblk -dno PTTYPE "$BOOT_DISK")" == gpt ]] \
		&& ! lsblk -nro PARTTYPE "$BOOT_DISK" | grep -qi 21686148-6449-6e6f-744e-656564454649; then
		die "$BOOT_DISK (GPT) has no BIOS boot partition"
	fi
fi
if [[ "$MODE" != erase && "$MODE" != plan ]]; then
	[[ "$(lsblk -dno PTTYPE "$DISK")" == gpt ]] || die "Keeping partitions needs a GPT disk"
fi
if [[ "$MODE" == replace ]]; then
	[[ -b "$ROOT_PART" && "/dev/$(lsblk -ndo PKNAME "$ROOT_PART")" == "$DISK" ]] || die "Invalid partition: $ROOT_PART"
	[[ "$ROOT_PART" != "$(find_esp "$DISK")" ]] || die "The EFI partition cannot be replaced"
	# No room is made for a boot partition here.
	if on encrypt; then die "Encryption is not available when replacing a partition"; fi
	if [[ "$UEFI" -eq 1 && -z "$OTHER_ESP" && -z "$(find_esp "$DISK")" ]]; then die "$DISK has no EFI partition"; fi
	if [[ "$BOOTLOADER" == systemd-boot ]]; then die "Replacing a partition needs GRUB"; fi
	if [[ "$UEFI" -eq 0 && "$BOOT_DISK" == same ]] \
		&& ! lsblk -nro PARTTYPE "$DISK" | grep -qi 21686148-6449-6e6f-744e-656564454649; then
		die "$DISK has no BIOS boot partition"
	fi
elif [[ "$MODE" == free ]]; then
	# sgdisk allocates from the largest free block
	free_mib=$(( ( $(sgdisk -E "$DISK" | tail -n1) - $(sgdisk -F "$DISK" | tail -n1) ) / 2048 ))
	(( free_mib > 10240 )) || die "Only ${free_mib} MiB of free space on $DISK (10 GiB needed)"
fi
# The plan of the partitions is tried on the disks as they are now; nothing is written yet.
DISKS_SCRIPT="$SHARE/scripts/wmos-disks.sh"
[[ -r "$DISKS_SCRIPT" ]] || DISKS_SCRIPT="$SCRIPT_DIR/wmos-disks.sh"
if [[ "$MODE" == plan ]]; then
	why="$(bash "$DISKS_SCRIPT" check "$PLAN" 2>&1)" || die "Partitions: $why"
fi
# What the computer has (the graphics cards, the network): wmos-probe, beside the installer.
PROBE="$SCRIPT_DIR/../wmos-probe"
[[ -x "$PROBE" ]] || PROBE="$(command -v wmos-probe)" || die "wmos-probe is missing"
# Asked before anything is erased: it refuses a driver that does not drive the card.
log "Graphics: $("$PROBE" gfx detect | cut -f4 | tr '\n' ' ')"
GFX_PACKAGES="$("$PROBE" gfx packages "$GFX" "$KERNEL")" || die "Graphics driver: $GFX cannot be used here"
DOWNLOAD_SCRIPT="$SHARE/scripts/wmos-download.sh"
[[ -r "$DOWNLOAD_SCRIPT" ]] || DOWNLOAD_SCRIPT="$SCRIPT_DIR/wmos-download.sh"
# shellcheck source=wmos-download.sh
source "$DOWNLOAD_SCRIPT"
# Nothing is erased without the Internet. A network may take a moment to come up.
for ((i = 0; i < 12; i++)); do
	if "$PROBE" online; then break; fi
	sleep 5
done
(( i < 12 )) || die "The package repositories cannot be reached: check the network"
trap cleanup EXIT

# --- mirrors ---
progress 2 stage_mirrors
if [[ "$ARCH" == x86_64 && "$MIRRORS" != keep ]]; then
	args=(--protocol https --age 24 --sort rate --number 8 --connection-timeout 4 --download-timeout 5)
	if [[ "$MIRRORS" == auto ]]; then args+=(--latest 20); else args+=(--country "$MIRRORS"); fi
	if timeout 120 reflector "${args[@]}" >/tmp/mirrorlist.new && grep -q '^Server' /tmp/mirrorlist.new; then
		cat /tmp/mirrorlist.new >/etc/pacman.d/mirrorlist
	else
		log "Mirrors could not be ranked; using those of the medium"
	fi
elif [[ "$ARCH" == i686 && "$MIRRORS" != keep ]]; then
	# Arch Linux 32 has no status feed for reflector: all its mirrors are timed from here.
	if bash "$(dirname "$DOWNLOAD_SCRIPT")/wmos-mirrors32.sh" >/tmp/mirrors32.new; then
		sed 's|$|/$arch/$repo|; s|^|Server = |' /tmp/mirrors32.new >/etc/pacman.d/mirrorlist
		log "Fastest mirror: $(head -n1 /tmp/mirrors32.new)"
	else
		log "Mirrors could not be ranked; using those of the medium"
	fi
fi

# --- packages ---
PKG_LIST="$SCRIPT_DIR/../target/packages.waymaker"
[[ -f "$PKG_LIST" ]] || PKG_LIST="$SHARE/target/packages.waymaker"
mapfile -t PKGS < <(grep -vE '^\s*(#|$)' "$PKG_LIST" \
	| grep -vE '^(linux|linux-lts|linux-zen|linux-hardened|linux-firmware|amd-ucode|intel-ucode|networkmanager|iwd|pipewire.*|wireplumber|grub|efibootmgr)$')
PKGS+=("$KERNEL")
if [[ "$FIRMWARE" == full ]]; then PKGS+=(linux-firmware); fi
case "$MICROCODE" in
	auto)
		if grep -q GenuineIntel /proc/cpuinfo; then PKGS+=(intel-ucode); fi
		if grep -q AuthenticAMD /proc/cpuinfo; then PKGS+=(amd-ucode); fi ;;
	intel|amd) PKGS+=("$MICROCODE-ucode") ;;
esac
if [[ "$ARCH" == x86_64 ]]; then PKGS+=(reflector); fi
# Arch Linux 32: llvm-libs, which mesa loads, needs libxml2.so.2, now in libxml2-legacy
if [[ "$ARCH" == i686 ]]; then PKGS+=(libxml2-legacy); fi
mapfile -t GFX_LIST <<<"$GFX_PACKAGES"
PKGS+=("${GFX_LIST[@]}")
if [[ "$AUDIO" == pipewire ]]; then PKGS+=(pipewire pipewire-alsa pipewire-pulse wireplumber); fi
if [[ "$BLUETOOTH" == auto ]]; then
	BLUETOOTH=off
	if compgen -G '/sys/class/bluetooth/*' >/dev/null; then BLUETOOTH=on; fi
fi
if [[ "$BLUETOOTH" == on ]]; then PKGS+=(bluez bluez-utils); fi
if on printing; then PKGS+=(cups cups-filters); fi
if [[ "$FIREWALL" != none ]]; then PKGS+=("$FIREWALL"); fi
case "$NETWORK" in
	# nm-connection-editor: what "Advanced..." opens in the Network Settings
	networkmanager) PKGS+=(networkmanager wpa_supplicant nm-connection-editor) ;;
	networkd) PKGS+=(iwd) ;;
esac
case "$FONTS" in
	emoji) PKGS+=(noto-fonts-emoji) ;;
	all) PKGS+=(noto-fonts-emoji noto-fonts-cjk) ;;
esac
# a system in Japanese has letters to show it, whatever the fonts chosen
if [[ "$LOCALE" == ja_* && "$FONTS" != all ]]; then PKGS+=(otf-ipafont); fi
if [[ "$FONT" == ter-* ]]; then PKGS+=(terminus-font); fi
if [[ "$BOOTLOADER" == grub ]]; then PKGS+=(grub); fi
# other systems stay in the disks: they go to the menu
OTHER_SYSTEMS=0
if [[ "$BOOTLOADER" == grub ]] && [[ "$MODE" != erase ]]; then
	OTHER_SYSTEMS=1
	PKGS+=(os-prober)
fi
if [[ "$UEFI" -eq 1 ]]; then PKGS+=(efibootmgr); fi
if on encrypt; then PKGS+=(cryptsetup); fi
if on swap_zram true; then PKGS+=(zram-generator); fi
case "$FS" in btrfs) PKGS+=(btrfs-progs) ;; xfs) PKGS+=(xfsprogs) ;; f2fs) PKGS+=(f2fs-tools) ;; ext4) PKGS+=(e2fsprogs) ;; esac
for fs in $PLAN_FS; do
	case "$fs" in btrfs) PKGS+=(btrfs-progs) ;; xfs) PKGS+=(xfsprogs) ;; f2fs) PKGS+=(f2fs-tools) ;; vfat) PKGS+=(dosfstools) ;; esac
done

# The pacman.conf of the medium, with the downloads asked for.
PACMAN_CONF=/tmp/wmos-pacman.conf
sed "/^ParallelDownloads/d; s/^\[options\]/[options]\nParallelDownloads = $PARALLEL/" /etc/pacman.conf >"$PACMAN_CONF"
# The files of packages not installed (menu entries not for the menu): the list of the medium
NOEXTRACT=/etc/pacman.d/waymaker-noextract.conf
[[ -f "$NOEXTRACT" ]] || NOEXTRACT="$SCRIPT_DIR/../profile/airootfs/etc/pacman.d/waymaker-noextract.conf"
if [[ -f "$NOEXTRACT" ]] && ! grep -q "^Include = $NOEXTRACT\$" "$PACMAN_CONF"; then
	sed -i "s|^\[options\]|[options]\nInclude = $NOEXTRACT|" "$PACMAN_CONF"
fi
if ! grep -q '^\[waymaker-local\]' "$PACMAN_CONF"; then
	printf '\n[waymaker-local]\nSigLevel = Optional TrustAll\nServer = file://%s/repo/%s\n' "$SHARE" "$ARCH" >>"$PACMAN_CONF"
fi
# The keyring is made while the live system starts.
for ((i = 0; i < 120; i++)); do
	case "$(systemctl is-active pacman-init.service 2>/dev/null || true)" in activating) sleep 1 ;; *) break ;; esac
done
if on multilib && [[ "$ARCH" == x86_64 ]] && ! grep -q '^\[multilib\]' "$PACMAN_CONF"; then
	printf '\n[multilib]\nInclude = /etc/pacman.d/mirrorlist\n' >>"$PACMAN_CONF"
fi
if [[ -n "$PACKAGES" ]]; then
	read -ra EXTRA <<<"$PACKAGES"
	PKGS+=("${EXTRA[@]}")
fi
# All of them together, before anything is erased: one that does not exist, or that cannot
# be with another, stops here and not in the middle of the installation.
export WMOS_PACKAGES_DB=/run/wmos-install-db WMOS_PACMAN_CONF="$PACMAN_CONF"
bash "$(dirname "$DOWNLOAD_SCRIPT")/wmos-packages.sh" sync || die "The lists of packages could not be downloaded"
TOTAL="$(bash "$(dirname "$DOWNLOAD_SCRIPT")/wmos-packages.sh" resolve "${PKGS[@]}" 2>&1)" || die "Packages: $TOTAL"
log "To install: ${TOTAL%%$'\t'*} packages"

# --- partitions ---
progress 5 stage_partition
BOOT_PART="" ESP_PART="" HOME_PART="" HOME_KEEP=0 HOME_FS="$FS"
OTHER_MOUNTS=() SWAP_PARTS=()
new_fs() {
	case "$2" in
		vfat) mkfs.fat -F32 "$1" >/dev/null ;;
		swap) mkswap -q "$1" ;;
		ntfs) mkfs.ntfs -Q -q "$1" ;;
		*) FS="$2" make_fs "$1" ;;
	esac
}
if [[ "$MODE" == plan ]]; then
	PLAN_OUT="$(bash "$DISKS_SCRIPT" apply "$PLAN")" || die "The partitions could not be made: see the lines above"
	# with a /boot of its own, or an EFI partition of other systems, the EFI one goes to /efi
	has_boot=0
	if grep -q ' /boot ' <<<"$PLAN_OUT"; then has_boot=1; fi
	while read -r word part point fs; do
		# nothing but what the plan asked for is mounted or formatted
		[[ "$word" == use && -b "$part" && "$point" =~ ^(none|swap|/[a-z0-9/_-]*)$ && "$fs" =~ ^(keep|[a-z0-9]+)$ ]] \
			|| die "Unexpected answer of the partitions: $word $part $point $fs"
		case "$point" in
		/) ROOT_PART="$part" ;;
		/home) HOME_PART="$part"; if [[ "$fs" == keep ]]; then HOME_KEEP=1; else HOME_FS="$fs"; fi ;;
		/boot) BOOT_PART="$part"; if [[ "$fs" != keep ]]; then new_fs "$part" "$fs"; fi ;;
		/efi)
			if [[ "$fs" != keep ]]; then new_fs "$part" vfat; fi
			if [[ "$fs" != keep && "$has_boot" -eq 0 ]]; then ESP_PART="$part"; else OTHER_ESP="$part"; fi ;;
		swap) if [[ "$fs" != keep ]]; then new_fs "$part" swap; fi; SWAP_PARTS+=("$part") ;;
		none) if [[ "$fs" != keep ]]; then new_fs "$part" "$fs"; fi ;;
		*) if [[ "$fs" != keep ]]; then new_fs "$part" "$fs"; fi; OTHER_MOUNTS+=("$part $point") ;;
		esac
	done <<<"$PLAN_OUT"
	[[ -b "$ROOT_PART" ]] || die "The plan made no partition for the system"
fi
if [[ "$MODE" == erase ]]; then
	wipefs -aq "$DISK"
	sgdisk --zap-all "$DISK" >/dev/null
	sgdisk -o "$DISK" >/dev/null
	settle
fi
if [[ "$MODE" == plan ]]; then
	:
elif [[ "$MODE" != replace ]]; then
	# Where the boot loader goes.
	if [[ "$UEFI" -eq 1 && -z "$OTHER_ESP" ]]; then
		new_part "${BOOT_SIZE}M" EF00 EFI
		ESP_PART="$NEW_PART"
		mkfs.fat -F32 "$ESP_PART" >/dev/null
	elif [[ "$UEFI" -eq 0 && "$BOOT_DISK" == same ]] \
		&& ! lsblk -nro PARTTYPE "$DISK" | grep -qi 21686148-6449-6e6f-744e-656564454649; then
		new_part 1M EF02 BIOS
	fi
	# GRUB reads the kernels from a partition that is never encrypted.
	if [[ -z "$ESP_PART" ]] && on encrypt; then
		new_part "${BOOT_SIZE}M" 8300 BOOT
		BOOT_PART="$NEW_PART"
		mkfs.ext4 -qF "$BOOT_PART"
	fi
	if [[ "$HOME_LAYOUT" != none ]]; then
		free_mib=$(( ( $(sgdisk -E "$DISK" | tail -n1) - $(sgdisk -F "$DISK" | tail -n1) ) / 2048 ))
		root_mib=$(( free_mib * (100 - HOME_LAYOUT) / 100 ))
		(( root_mib > 7168 )) || die "Too little space for a /home partition of its own"
		new_part "${root_mib}M" 8300 ROOT
		ROOT_PART="$NEW_PART"
		new_part 0 8300 HOME
		HOME_PART="$NEW_PART"
	else
		new_part 0 8300 ROOT
		ROOT_PART="$NEW_PART"
	fi
elif [[ "$UEFI" -eq 1 && -z "$OTHER_ESP" ]]; then
	OTHER_ESP="$(find_esp "$DISK")"	# shared with the other systems: never formatted
fi

progress 8 stage_format
[[ "$MODE" != replace ]] || wipefs -aq "$ROOT_PART"
lock "$ROOT_PART" wmos-root
ROOT_DEV="$LOCKED"
make_fs "$ROOT_DEV"
mkdir -p "$TARGET"
mount -o "$MOUNT_OPTS" "$ROOT_DEV" "$TARGET"
if [[ -n "$HOME_PART" ]]; then
	mkdir -p "$TARGET/home"
	if [[ "$HOME_KEEP" -eq 1 ]]; then
		mount "$HOME_PART" "$TARGET/home"
	else
		lock "$HOME_PART" wmos-home
		HOME_DEV="$LOCKED"
		FS="$HOME_FS" make_fs "$HOME_DEV"
		HOME_OPTS=defaults
		if [[ "$HOME_FS" == btrfs ]] && on btrfs_compress true; then HOME_OPTS="compress=zstd"; fi
		mount -o "$HOME_OPTS" "$HOME_DEV" "$TARGET/home"
	fi
fi
mkdir -p "$TARGET/boot"
ESP_DIR=/boot
if [[ -n "$ESP_PART" ]]; then
	mount -o umask=0077 "$ESP_PART" "$TARGET/boot"
else
	if [[ -n "$BOOT_PART" ]]; then mount "$BOOT_PART" "$TARGET/boot"; fi
	if [[ -n "$OTHER_ESP" ]]; then
		ESP_DIR=/efi
		mkdir -p "$TARGET/efi"
		mount -o umask=0077 "$OTHER_ESP" "$TARGET/efi"
	fi
fi

for m in "${OTHER_MOUNTS[@]}"; do
	mkdir -p "$TARGET${m#* }"
	mount "${m%% *}" "$TARGET${m#* }"
done

progress 10 stage_download
log "Packages: ${PKGS[*]}"
download_packages "$TARGET" "$PACMAN_CONF" "${PKGS[@]}" || die "The packages could not be downloaded"
progress 45 stage_packages
# The installation takes the bar from 45 to 80. stdbuf: pacman keeps its output when it is not a terminal.
LC_ALL=C stdbuf -oL pacstrap -C "$PACMAN_CONF" -K "$TARGET" "${PKGS[@]}" 2>&1 | stdbuf -oL tr '\r' '\n' | awk '
	{ print; fflush() }
	/^Packages? \([0-9]+\)/ { match($0, /[0-9]+/); total = substr($0, RSTART, RLENGTH) }
	/^(\([0-9 ]+\/[0-9]+\) )?installing / && total { n++; p = 45 + int(35 * (n < total ? n : total) / total)
		if (p != last) { print "@@PROGRESS " p " stage_packages"; last = p; fflush() } }'

# --- configuration of the target ---
progress 80 stage_config
in_target() { arch-chroot "$TARGET" "$@"; }
genfstab -U "$TARGET" >>"$TARGET/etc/fstab"
for p in "${SWAP_PARTS[@]}"; do
	printf 'UUID=%s none swap defaults 0 0\n' "$(blkid -p -s UUID -o value "$p")" >>"$TARGET/etc/fstab"
done
[[ -f "$TARGET/usr/share/zoneinfo/$TIMEZONE" ]] || die "Unknown timezone: $TIMEZONE"
ln -sf "/usr/share/zoneinfo/$TIMEZONE" "$TARGET/etc/localtime"
if [[ "$RTC" == local ]]; then in_target hwclock --systohc --localtime || true; else in_target hwclock --systohc --utc || true; fi
printf '%s UTF-8\n' "$LOCALE" >>"$TARGET/etc/locale.gen"
[[ "$LOCALE" == en_US.UTF-8 ]] || printf 'en_US.UTF-8 UTF-8\n' >>"$TARGET/etc/locale.gen"
in_target locale-gen
printf 'LANG=%s\n' "$LOCALE" >"$TARGET/etc/locale.conf"
# The console (kbd) has no keymap for some XKB variants: one is made from the
# nearest one, with what the variant changes, beside it (loadkeys finds its
# includes there, mkinitcpio's sd-vconsole puts it in the initramfs).
# br(thinkpad): the key where Right Ctrl is on ThinkPads' ABNT2 is / ? °.
console_keymap_for_variant() {
	local layout="${XKB_LAYOUT%%,*}" variant="${XKB_VARIANT%%,*}" base name
	local dir="$TARGET/usr/share/kbd/keymaps/i386/qwerty"
	case "$layout:$variant" in
	br:thinkpad) base=br-abnt2 ;;
	br:thinkpad_nodeadkeys) base=br-latin1-abnt2 ;;
	*) return 0 ;;
	esac
	name="$base-thinkpad"
	[[ -f "$dir/$base.map.gz" ]] || return 0
	{
		zcat "$dir/$base.map.gz"
		printf '\n# Made by the installer of Waymaker OS: XKB br(%s), the key at Right Ctrl is / ? °\n' "$variant"
		printf 'keycode  97 = slash question degree\n'
		printf '\tcontrol keycode  97 = Delete\n\talt keycode  97 = Meta_slash\n'
	} >"$dir/$name.map"
	KEYMAP="$name"
}
[[ -z "$XKB_LAYOUT" ]] || console_keymap_for_variant
printf 'KEYMAP=%s\nFONT=%s\n' "$KEYMAP" "$FONT" >"$TARGET/etc/vconsole.conf"
# The same keyboard in the graphical session: what was chosen, or else what systemd's table says.
if [[ -z "$XKB_LAYOUT" ]]; then
	read -r XKB_LAYOUT XKB_MODEL XKB_VARIANT < <(awk -v k="$KEYMAP" '$1 == k { print $2, $3, $4; f = 1; exit }
		END { if (!f) print "us - -" }' "$TARGET/usr/share/systemd/kbd-model-map")
	[[ "$XKB_MODEL" != - ]] || XKB_MODEL=""
	[[ "$XKB_VARIANT" != - ]] || XKB_VARIANT=""
fi
mkdir -p "$TARGET/etc/X11/xorg.conf.d"
{
	printf 'Section "InputClass"\n\tIdentifier "system-keyboard"\n\tMatchIsKeyboard "on"\n'
	for v in LAYOUT MODEL VARIANT OPTIONS; do
		name="XKB_$v" value="${!name}"
		[[ -n "$value" ]] || continue
		printf 'XKB%s=%s\n' "$v" "$value" >>"$TARGET/etc/vconsole.conf"
		printf 'XKB_DEFAULT_%s=%s\n' "$v" "$value" >>"$TARGET/etc/environment"
		lower="${v,,}"
		printf '\tOption "Xkb%s" "%s"\n' "${lower^}" "$value"
	done
	printf 'EndSection\n'
} >"$TARGET/etc/X11/xorg.conf.d/00-keyboard.conf"
# The text editor of the system (git, crontab, sudoedit, ...): Waymaker's, in the terminal.
printf 'EDITOR=wmed\n' >>"$TARGET/etc/environment"
printf '%s\n' "$NAME" >"$TARGET/etc/hostname"
printf '127.0.0.1 localhost\n::1       localhost\n127.0.1.1 %s\n' "$NAME" >"$TARGET/etc/hosts"
rm -f "$TARGET/etc/os-release"	# a link to the file of the package
cat >"$TARGET/etc/os-release" <<EOF
NAME="Waymaker OS"
PRETTY_NAME="Waymaker OS"
ID=waymaker-os
ID_LIKE=arch
BUILD_ID=rolling
HOME_URL="https://github.com/lvitals/waymaker-os"
EOF

if on swap_zram true; then
	case "$ZRAM_SIZE" in quarter) size='ram / 4' ;; half) size='ram / 2' ;; full) size='ram' ;; esac
	printf '[zram0]\nzram-size = %s\ncompression-algorithm = %s\n' "$size" "$ZRAM_ALGO" \
		>"$TARGET/etc/systemd/zram-generator.conf"
fi
if [[ "$SWAP_DISK" != 0 ]]; then
	if [[ "$FS" == btrfs ]]; then
		btrfs filesystem mkswapfile --size "${SWAP_DISK}g" "$TARGET/swapfile"
	else
		dd if=/dev/zero of="$TARGET/swapfile" bs=1M count=$((SWAP_DISK * 1024)) status=none
		chmod 600 "$TARGET/swapfile"
		mkswap -q "$TARGET/swapfile"
	fi
	printf '/swapfile none swap defaults 0 0\n' >>"$TARGET/etc/fstab"
fi

# pacman of the installed system: the repository of Waymaker OS on GitHub, which pacman -Syu
# updates waymaker-git from (the medium's is not kept: its packages only get old).
# Before [core]: pacman takes a package from the first repository that has it, and ours
# replace those of the distribution (fontconfig, lua... on i686)
if ! grep -q '^\[waymaker\]' "$TARGET/etc/pacman.conf"; then
	sed -i "0,/^\[core\]/s||[waymaker]\nSigLevel = Optional TrustAll\nServer = $WAYMAKER_REPO\n\n[core]|" \
		"$TARGET/etc/pacman.conf"
	grep -q '^\[waymaker\]' "$TARGET/etc/pacman.conf" || die "Cannot add the repository of Waymaker OS to the pacman.conf of the system"
fi
sed -i "s/^#\?ParallelDownloads.*/ParallelDownloads = $PARALLEL/" "$TARGET/etc/pacman.conf"
if [[ "$ARCH" == i686 ]]; then
	# "auto" would choose pentium4 on newer processors, and mix both repositories
	sed -i 's/^Architecture.*/Architecture = i686/' "$TARGET/etc/pacman.conf"
elif on multilib; then
	sed -i '/^#\[multilib\]/,/^#Include/ s/^#//' "$TARGET/etc/pacman.conf"
fi
cp /etc/pacman.d/mirrorlist "$TARGET/etc/pacman.d/mirrorlist"
# The same files left out by the updates of the installed system
if [[ -f "$NOEXTRACT" ]]; then
	install -m 644 "$NOEXTRACT" "$TARGET/etc/pacman.d/waymaker-noextract.conf"
	grep -q '^Include = /etc/pacman.d/waymaker-noextract.conf$' "$TARGET/etc/pacman.conf" ||
		sed -i 's|^\[options\]|[options]\nInclude = /etc/pacman.d/waymaker-noextract.conf|' "$TARGET/etc/pacman.conf"
fi

# --- users ---
progress 84 stage_users
# The picture where login screens read it before anybody logs in, and in the home.
set_face() {
	local login="$1" face="$2" service="$TARGET/var/lib/AccountsService" png
	png="$(mktemp --suffix=.png)"
	if ! wmos-installer --face "$face" "$png"; then
		rm -f "$png"
		log "The picture $face of $login could not be made"
		return 0
	fi
	install -d -m 775 "$service/icons"
	install -d -m 700 "$service/users"
	install -m 644 "$png" "$service/icons/$login"
	printf '[User]\nIcon=/var/lib/AccountsService/icons/%s\nSystemAccount=false\n' "$login" >"$service/users/$login"
	chmod 600 "$service/users/$login"
	install -m 644 "$png" "$TARGET/home/$login/.face"
	in_target chown "$login:$login" "/home/$login/.face"
	rm -f "$png"
}
add_user() {
	local i="$1" login="${LOGINS[$1]}"
	in_target useradd -m -U -c "${NAMES[i]}" -s /bin/bash "$login"
	if [[ "${LATERS[i]}" == true ]]; then
		# no password, and one that has expired: the first login asks for a new one
		in_target passwd -d "$login"
		in_target chage -d 0 "$login"
	else
		printf '%s:%s\n' "$login" "${PASSWORDS[i]}" | in_target chpasswd
	fi
	if [[ "${ADMINS[i]}" == true ]]; then in_target usermod -aG wheel "$login"; fi
	if [[ -n "${FACES[i]}" ]]; then set_face "$login" "${FACES[i]}"; fi
}
for i in "${!LOGINS[@]}"; do add_user "$i"; done
if (( ADMIN >= 0 )); then
	printf '%%wheel ALL=(ALL:ALL) ALL\n' >"$TARGET/etc/sudoers.d/wheel"
	chmod 440 "$TARGET/etc/sudoers.d/wheel"
fi
case "$ROOT_MODE" in
	locked)   in_target passwd -l root ;;
	same)     printf 'root:%s\n' "${PASSWORDS[ADMIN]}" | in_target chpasswd ;;
	password) printf 'root:%s\n' "$ROOT_PW" | in_target chpasswd ;;
esac

# --- services ---
enable() { in_target systemctl enable "$@"; }
case "$NETWORK" in
	networkmanager)
		# the networks joined in the installer, with their passwords
		install -d -m 700 "$TARGET/etc/NetworkManager/system-connections"
		for f in /etc/NetworkManager/system-connections/*.nmconnection; do
			if [[ -f "$f" ]]; then install -m 600 "$f" "$TARGET/etc/NetworkManager/system-connections/"; fi
		done
		enable NetworkManager.service ;;
	networkd)
		printf '[Match]\nName=en* wl*\n[Network]\nDHCP=yes\n' >"$TARGET/etc/systemd/network/20-dhcp.network"
		enable systemd-networkd.service systemd-resolved.service iwd.service
		ln -sf ../run/systemd/resolve/stub-resolv.conf "$TARGET/etc/resolv.conf" ;;
esac
if on ntp true; then enable systemd-timesyncd.service; fi
if on trim true; then enable fstrim.timer; fi
if [[ "$BLUETOOTH" == on ]]; then enable bluetooth.service; fi
if on printing; then enable cups.socket; fi
if [[ "$FIREWALL" != none ]]; then enable "$FIREWALL.service"; fi
if [[ "$FIREWALL" == ufw ]]; then sed -i 's/^ENABLED=.*/ENABLED=yes/' "$TARGET/etc/ufw/ufw.conf"; fi
if on power true && [[ -f "$TARGET/usr/lib/systemd/system/wmpowerd.service" ]]; then enable wmpowerd.service; fi
in_target systemd-sysusers
if [[ -f "$TARGET/usr/lib/systemd/system/wdm.service" ]]; then
	enable wdm.service
	in_target systemctl set-default graphical.target
fi
if [[ -n "$AUTOLOGIN" ]]; then
	sed -i "s/AutomaticLoginEnable = NO;/AutomaticLoginEnable = YES;\n  AutomaticLogin = \"$AUTOLOGIN\";/" \
		"$TARGET/etc/xdg/waymaker/WDM"
fi

# --- kernel ---
progress 88 stage_initramfs
CMDLINE="rw"
if on encrypt; then
	HOOKS='base systemd autodetect microcode modconf kms keyboard sd-vconsole block sd-encrypt filesystems fsck'
	CMDLINE="rd.luks.name=$(blkid -s UUID -o value "$ROOT_PART")=wmos-root root=/dev/mapper/wmos-root rw"
	if [[ -n "$HOME_PART" && "$HOME_KEEP" -eq 0 ]]; then
		# the second volume is opened by a key kept in the first
		install -m 600 /dev/null "$TARGET/etc/wmos-home.key"
		head -c 64 /dev/urandom >"$TARGET/etc/wmos-home.key"
		printf '%s' "$LUKS_PW" | cryptsetup luksAddKey --key-file=- "$HOME_PART" "$TARGET/etc/wmos-home.key"
		printf 'wmos-home UUID=%s /etc/wmos-home.key luks\n' "$(blkid -s UUID -o value "$HOME_PART")" >>"$TARGET/etc/crypttab"
	fi
	sed -i "s/^HOOKS=.*/HOOKS=($HOOKS)/" "$TARGET/etc/mkinitcpio.conf"
fi
in_target mkinitcpio -P

# --- boot loader ---
progress 94 stage_boot
if [[ "$BOOTLOADER" == systemd-boot ]]; then
	in_target bootctl install
	on encrypt || CMDLINE="root=UUID=$(blkid -s UUID -o value "$ROOT_DEV") rw"
	printf 'default waymaker.conf\ntimeout %s\n' "$BOOT_TIMEOUT" >"$TARGET/boot/loader/loader.conf"
	printf 'title Waymaker OS\nlinux /vmlinuz-%s\ninitrd /initramfs-%s.img\noptions %s %s\n' \
		"$KERNEL" "$KERNEL" "$CMDLINE" "$KERNEL_PARAMS" >"$TARGET/boot/loader/entries/waymaker.conf"
else
	if [[ "$UEFI" -eq 1 ]]; then
		efi=x86_64-efi
		[[ "$(cat /sys/firmware/efi/fw_platform_size 2>/dev/null || echo 64)" == 64 ]] || efi=i386-efi
		in_target grub-install --target="$efi" --efi-directory="$ESP_DIR" --bootloader-id=WaymakerOS \
			|| on boot_removable true || die "grub-install failed"
		if on boot_removable true; then
			in_target grub-install --target="$efi" --efi-directory="$ESP_DIR" --removable
		fi
	else
		[[ "$BOOT_DISK" != same ]] || BOOT_DISK="$DISK"
		in_target grub-install --target=i386-pc "$BOOT_DISK"
	fi
	sed -i "s/^GRUB_TIMEOUT=.*/GRUB_TIMEOUT=$BOOT_TIMEOUT/; s/^GRUB_DISTRIBUTOR=.*/GRUB_DISTRIBUTOR=\"Waymaker OS\"/" \
		"$TARGET/etc/default/grub"
	extra="$KERNEL_PARAMS"
	if on encrypt; then extra="${CMDLINE% rw} $extra"; fi
	sed -i "s|^GRUB_CMDLINE_LINUX=.*|GRUB_CMDLINE_LINUX=\"$extra\"|" "$TARGET/etc/default/grub"
	if [[ "$OTHER_SYSTEMS" -eq 1 ]]; then
		sed -i '/^#\?GRUB_DISABLE_OS_PROBER=/d' "$TARGET/etc/default/grub"
		printf 'GRUB_DISABLE_OS_PROBER=false\n' >>"$TARGET/etc/default/grub"
		# a menu that is not shown offers no choice
		[[ "$BOOT_TIMEOUT" != 0 ]] || sed -i 's/^GRUB_TIMEOUT=.*/GRUB_TIMEOUT=5/' "$TARGET/etc/default/grub"
	fi
	in_target grub-mkconfig -o /boot/grub/grub.cfg
fi

progress 98 stage_finish
sync
# the agent of pacman's keyring stays in the new system and keeps it busy
gpgconf --homedir "$TARGET/etc/pacman.d/gnupg" --kill all 2>/dev/null || true
for ((i = 0; ; i++)); do
	if umount -R "$TARGET" 2>/dev/null; then break; fi
	# only what still runs from the new system, after a while
	if (( i == 5 )); then fuser -k -M -m "$TARGET" >/dev/null 2>&1 || true; fi
	(( i < 15 )) || die "$TARGET is still in use"
	sleep 1
done
progress 100 stage_done
log "Installation completed successfully"
