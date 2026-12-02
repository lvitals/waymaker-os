#!/usr/bin/env bash
# The disks and their partitions: what there is, and a plan carried out on them.
# SPDX-License-Identifier: GPL-3.0-or-later
#   scan           "disk" and "part" lines (tabs), sizes in bytes
#       disk  path size table first end model bus fingerprint
#       part  path disk number start size fs label used min os kind state
#             kind: primary extended logical; state: free mounted
#             used, min: -1 when not known; min: the least it can be shrunk to, its size when it cannot
#   check <plan>   refuses a plan that cannot be carried out; nothing is written
#   apply <plan>   carries it out; prints "use <device> <mount point> <file system|keep>"
# A plan is commands separated by ';':
#   disk <dev> <fingerprint>                as it was when the plan was made
#   table <dev> gpt|dos                     a new, empty table
#   delete <dev> <number>
#   resize <dev> <number> <fs> <bytes>      from its end; the start stays
#   create <dev> <id> <start> <bytes> linux|efi|bios|swap|home
#   use <partition|@id> <mount point|swap|none> <fs|keep>
set -euo pipefail

MIB=1048576
die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }
say() { printf '%s\n' "$*" >&2; }
clean() { tr -d '\t\n' <<<"$1" | tr -s ' ' | sed 's/^ //; s/ $//'; }
fingerprint() { { blockdev --getsize64 "$1"; sfdisk -d "$1" 2>/dev/null || echo none; } | cksum | cut -d' ' -f1; }
part_path() { if [[ "$1" =~ [0-9]$ ]]; then printf '%sp%s' "$1" "$2"; else printf '%s%s' "$1" "$2"; fi; }
# a property of a device, read from it and not from udev's cache
probe() { blkid -p -s "$2" -o value "$1" 2>/dev/null || true; }
up() { printf '%d' $(( ($1 + MIB - 1) / MIB * MIB )); }

MNT=""
unmount() { if [[ -n "$MNT" ]]; then umount "$MNT" 2>/dev/null || true; rmdir "$MNT" 2>/dev/null || true; fi; MNT=""; }
trap unmount EXIT
mount_at() { MNT="$(mktemp -d)"; mount "$@" "$MNT" 2>/dev/null || { rmdir "$MNT"; MNT=""; return 1; }; }

# USED and MIN of a file system that is not mounted; nothing is written to it
measure() {
	local dev="$1" fs="$2" size="$3" out bs
	USED=-1 MIN="$size"
	case "$fs" in
	ext2|ext3|ext4)
		out="$(dumpe2fs -h "$dev" 2>/dev/null)" || return 0
		bs="$(awk -F: '/^Block size/ { print $2 + 0 }' <<<"$out")"
		USED="$(awk -F: -v b="$bs" '/^Block count/ { c = $2 } /^Free blocks/ { f = $2 } END { printf "%.0f", (c - f) * b }' <<<"$out")"
		MIN="$(resize2fs -P "$dev" 2>/dev/null | awk -F: -v b="$bs" '/minimum/ { printf "%.0f", $2 * b }')" || MIN=""
		# room to breathe: a file system without a free block is of no use
		if [[ "$MIN" =~ ^[0-9]+$ ]]; then MIN=$(( MIN + MIN / 10 + 64 * MIB )); else MIN="$size"; fi ;;
	ntfs)
		# refuses by itself a hibernated or damaged Windows: then it cannot be resized
		out="$(ntfsresize --info --force --no-progress-bar "$dev" 2>/dev/null)" || out=""
		USED="$(awk '/^Space in use/ { for (i = 1; i <= NF; i++) if ($i == "MB") { printf "%.0f", $(i - 1) * 1000000; exit } }' <<<"$out")"
		[[ "$USED" =~ ^[0-9]+$ ]] || USED=-1
		MIN="$(awk '/^You might resize at/ { print $5; exit }' <<<"$out")"
		if [[ "$MIN" =~ ^[0-9]+$ ]] && ! ntfs_unsafe "$dev"; then MIN=$(( MIN + MIN / 10 + 512 * MIB )); else MIN="$size"; fi ;;
	btrfs)
		USED="$(btrfs inspect-internal dump-super "$dev" 2>/dev/null | awk '/^bytes_used/ { print $2 }')" || USED=""
		out="$(btrfs inspect-internal dump-super "$dev" 2>/dev/null | awk '/^num_devices/ { print $2 }')" || out=""
		[[ "$USED" =~ ^[0-9]+$ ]] || USED=-1
		# several devices, or unknown: left as it is
		if [[ "$out" == 1 && "$USED" -ge 0 ]]; then MIN=$(( USED + USED / 5 + 1024 * MIB )); fi ;;
	vfat)
		if mount_at -o ro "$dev"; then USED="$(df -B1 --output=used "$MNT" | tail -n1 | tr -d ' ')"; unmount; fi ;;
	esac
	MIN="$(up "$MIN")"
	if (( MIN > size )); then MIN="$size"; fi
}
# hibernated (hiberfil.sys in use) or not closed cleanly (fast startup)
ntfs_unsafe() { ! ntfs-3g.probe --readwrite "$1" >/dev/null 2>&1; }

# what is installed in it, read without replaying any journal
system_of() {
	local opts name=""
	case "$2" in
	ntfs) opts=ro ;;
	ext2|ext3|ext4) opts=ro,noload ;;
	xfs) opts=ro,norecovery ;;
	btrfs|vfat) opts=ro ;;
	*) return 0 ;;
	esac
	mount_at -o "$opts" "$1" || return 0
	if [[ "$2" == ntfs && -d "$MNT/Windows/System32" ]]; then name=Windows
	elif [[ "$2" == vfat && -d "$MNT/EFI/Microsoft" ]]; then name="Windows EFI"
	else
		for f in "$MNT/etc/os-release" "$MNT/@/etc/os-release"; do
			if [[ -f "$f" && ! -L "$f" ]]; then name="$(sed -n 's/^PRETTY_NAME=//p' "$f" | tr -d '"' | head -n1)"; break; fi
			if [[ -L "$f" ]]; then name=Linux; fi
		done
	fi
	unmount
	clean "$name"
}

# first usable byte and the one after the last
bounds() {
	local dev="$1" size table out
	size="$(blockdev --getsize64 "$dev")"
	table="$(probe "$dev" PTTYPE)"
	FIRST=$MIB END=$(( size / MIB * MIB ))
	if [[ "$table" == gpt || -z "$table" ]]; then END=$(( (size - 34 * 512) / MIB * MIB )); fi
	if [[ "$table" == dos ]] && (( END > 2199023255552 )); then END=$(( 2199023255552 / MIB * MIB )); fi
}

scan() {
	local dev type ro size live livedisk table model bus line start psize num fs label kind state os ptype logical
	if [[ -n "${WMOS_DISKS_SCAN:-}" ]]; then cat "$WMOS_DISKS_SCAN"; return; fi
	live="$(findmnt -no SOURCE /run/archiso/bootmnt 2>/dev/null || true)"
	livedisk="$(lsblk -no PKNAME "${live:-/nonexistent}" 2>/dev/null | head -n1 || true)"
	while read -r dev type ro size; do
		[[ "$type" == disk && "$ro" == 0 && "$size" -gt 4000000000 ]] || continue
		case "$dev" in /dev/zram*|/dev/fd*|/dev/loop*|/dev/sr*) continue ;; esac
		if [[ "$dev" == "$live" || "$dev" == "/dev/$livedisk" ]]; then continue; fi
		table="$(probe "$dev" PTTYPE)"
		[[ "$table" == gpt || "$table" == dos ]] || table=none
		bounds "$dev"
		model="$(clean "$(lsblk -dno MODEL "$dev")")"
		bus="$(clean "$(lsblk -dno TRAN "$dev")")"
		printf 'disk\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$dev" "$size" "$table" "$FIRST" "$END" "$model" "$bus" \
			"$(fingerprint "$dev")" "$(lsblk -dno ROTA "$dev" | tr -d ' ')"
		[[ "$table" != none ]] || continue
		while IFS=$'\t' read -r num start psize ptype; do
			line="$(part_path "$dev" "$num")"
			[[ -b "$line" ]] || continue
			kind=primary
			if [[ "$table" == dos ]]; then
				case "$ptype" in 5|f|85|0x5|0xf|0x85) kind=extended ;; esac
				if (( num > 4 )); then kind=logical; fi
			fi
			fs="$(probe "$line" TYPE)"; label="$(clean "$(probe "$line" LABEL)")"
			state=free os="" USED=-1 MIN="$psize"
			if [[ "$kind" == extended ]]; then
				fs="" label=""
			elif [[ -n "$(lsblk -nro MOUNTPOINTS "$line" | tr -d ' \n')" ]]; then
				state=mounted
			else
				measure "$line" "$fs" "$psize"
				os="$(system_of "$line" "$fs")"
			fi
			# the roles the table itself tells
			case "${ptype^^}" in
				C12A7328-F81F-11D2-BA4B-00A0C93EC93B|EF) if [[ -z "$os" ]]; then os=EFI; fi ;;
				21686148-6449-6E6F-744E-656564454649) os="BIOS boot" ;;
				E3C9E316-0B5C-4DB8-817D-F92DF00215AE) os="Windows reserved" ;;
				DE94BBA4-06D1-4D40-A16A-BFD50179D6AC) os="Windows recovery" ;;
			esac
			printf 'part\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$line" "$dev" "$num" "$start" "$psize" \
				"$fs" "$label" "$USED" "$MIN" "$os" "$kind" "$state"
		done < <(sfdisk -J "$dev" 2>/dev/null | jq -r '.partitiontable | (.sectorsize // 512) as $s | .partitions[]? |
			[(.node | capture("(?<n>[0-9]+)$").n), (.start * $s), (.size * $s), .type] | @tsv')
	done < <(lsblk -dnpbo PATH,TYPE,RO,SIZE)
}

# --- plans ---
declare -a CMDS=()
parse() {
	local IFS=';' c
	for c in $1; do
		c="$(clean "$c")"
		[[ -n "$c" ]] || continue
		[[ "$c" =~ ^(disk\ /dev/[A-Za-z0-9/_-]+\ [0-9]+|table\ /dev/[A-Za-z0-9/_-]+\ (gpt|dos)|delete\ /dev/[A-Za-z0-9/_-]+\ [0-9]+|resize\ /dev/[A-Za-z0-9/_-]+\ [0-9]+\ (ext2|ext3|ext4|ntfs|btrfs|xfs)\ [0-9]+|create\ /dev/[A-Za-z0-9/_-]+\ [0-9]+\ [0-9]+\ [0-9]+\ (linux|efi|bios|swap|home)|use\ (/dev/[A-Za-z0-9/_-]+|@[0-9]+)\ (none|swap|/[a-z0-9/_-]*)\ (keep|ext4|btrfs|xfs|f2fs|vfat|swap|ntfs))$ ]] \
			|| die "Invalid plan: $c"
		CMDS+=("$c")
	done
	[[ ${#CMDS[@]} -gt 0 ]] || die "Empty plan"
}
each() { printf '%s\n' "${CMDS[@]}" | grep "^$1 " || true; }
start_of() { sfdisk -J "$1" | jq -r --argjson n "$2" '.partitiontable | (.sectorsize // 512) as $s | .partitions[] | select((.node | capture("(?<n>[0-9]+)$").n | tonumber) == $n) | .start * $s'; }
size_of() { sfdisk -J "$1" | jq -r --argjson n "$2" '.partitiontable | (.sectorsize // 512) as $s | .partitions[] | select((.node | capture("(?<n>[0-9]+)$").n | tonumber) == $n) | .size * $s'; }
in_use() { [[ -n "$(lsblk -nro MOUNTPOINTS "$1" | tr -d ' \n')" ]]; }
numbers() { sfdisk -J "$1" 2>/dev/null | jq -r '.partitiontable.partitions[]?.node | capture("(?<n>[0-9]+)$").n' || true; }

check() {
	local cmd dev n fs size cur part start bytes kind id s e os oe table count
	local -A known=() wiped=() resized=() gone=() regions=()
	while read -r cmd dev n; do
		[[ -n "$cmd" ]] || continue
		[[ -b "$dev" && "$(lsblk -dno TYPE "$dev")" == disk ]] || die "Not a disk: $dev"
		[[ "$(fingerprint "$dev")" == "$n" ]] || die "$dev changed since it was read: go back to the disks"
		known[$dev]=1
	done < <(each disk)
	for cmd in "${CMDS[@]}"; do
		read -r cmd dev _ <<<"$cmd"
		case "$cmd" in table|delete|resize|create) [[ -n "${known[$dev]:-}" ]] || die "The plan does not know $dev" ;; esac
	done
	while read -r cmd dev _; do
		[[ -n "$cmd" ]] || continue
		if in_use "$dev"; then die "$dev is in use"; fi
		wiped[$dev]=1
	done < <(each table)
	while read -r cmd dev n; do
		[[ -n "$cmd" ]] || continue
		part="$(part_path "$dev" "$n")"
		[[ -b "$part" ]] || die "There is no $part"
		if in_use "$part"; then die "$part is in use"; fi
		gone[$part]=1
	done < <(each delete)
	while read -r cmd dev n fs size; do
		[[ -n "$cmd" ]] || continue
		part="$(part_path "$dev" "$n")"
		[[ -b "$part" ]] || die "There is no $part"
		if in_use "$part"; then die "$part is in use"; fi
		[[ "$(probe "$part" TYPE)" == "$fs" ]] || die "$part is not $fs"
		cur="$(size_of "$dev" "$n")"
		(( size % MIB == 0 && size > 0 )) || die "Invalid size for $part"
		measure "$part" "$fs" "$cur"
		if (( size < cur && size < MIN )); then die "$part cannot be shrunk to $(( size / MIB )) MiB (at least $(( MIN / MIB )))"; fi
		# a hibernated or damaged Windows is not grown either
		if [[ "$fs" == ntfs ]] && ntfs_unsafe "$part"; then die "Windows in $part is hibernated or was not shut down: start it and shut it down"; fi
		resized[$part]="$size"
	done < <(each resize)
	# every partition as it will be: inside the disk, over no other
	for dev in "${!known[@]}"; do
		bounds "$dev"
		if [[ -n "${wiped[$dev]:-}" && "$(each "table $dev" | cut -d' ' -f3)" == gpt ]]; then
			END=$(( ($(blockdev --getsize64 "$dev") - 34 * 512) / MIB * MIB ))
		fi
		regions=() count=0
		table="$(probe "$dev" PTTYPE)"
		if [[ -z "${wiped[$dev]:-}" ]]; then
			for n in $(numbers "$dev"); do
				part="$(part_path "$dev" "$n")"
				[[ -z "${gone[$part]:-}" ]] || continue
				if [[ "$table" == dos ]] && (( n > 4 )); then continue; fi
				s="$(start_of "$dev" "$n")"
				size="${resized[$part]:-$(size_of "$dev" "$n")}"
				regions[$s]="$size"
				count=$((count + 1))
				# what was there already may lie outside the bounds; only what grows is held to them
				if [[ -n "${resized[$part]:-}" ]] && (( s + size > END && size > $(size_of "$dev" "$n") )); then die "$part does not fit in $dev"; fi
			done
		else
			table="$(each "table $dev" | cut -d' ' -f3)"
		fi
		while read -r cmd _ id start bytes kind; do
			[[ -n "$cmd" ]] || continue
			[[ "$table" == gpt || "$table" == dos ]] || die "$dev has no partition table"
			(( start % MIB == 0 && bytes % MIB == 0 && bytes >= MIB )) || die "Invalid new partition in $dev"
			(( start >= FIRST && start + bytes <= END )) || die "A new partition does not fit in $dev"
			[[ -z "${regions[$start]:-}" ]] || die "Two partitions at the same place in $dev"
			regions[$start]="$bytes"
			count=$((count + 1))
			if [[ "$kind" == bios && "$table" != gpt ]]; then die "BIOS boot partitions are for GPT"; fi
		done < <(each "create $dev")
		if [[ "$table" == dos ]] && (( count > 4 )); then die "$dev (MBR) has room for four primary partitions only"; fi
		os=0 oe=0
		for s in $(printf '%s\n' "${!regions[@]}" | sort -n); do
			[[ -n "$s" ]] || continue
			e=$(( s + ${regions[$s]} ))
			(( s >= oe )) || die "Two partitions of $dev overlap"
			os=$s oe=$e
		done
	done
	while read -r cmd part s fs; do
		[[ -n "$cmd" ]] || continue
		if [[ "$part" == @* ]]; then
			each create | awk -v i="${part#@}" '$3 == i { f = 1 } END { exit !f }' || die "The plan has no partition $part"
			[[ "$fs" != keep ]] || die "A new partition has nothing to keep"
		else
			[[ -b "$part" && "$(lsblk -dno TYPE "$part")" == part ]] || die "Not a partition: $part"
			[[ -z "${gone[$part]:-}" && -z "${wiped[/dev/$(lsblk -dno PKNAME "$part")]:-}" ]] || die "$part is deleted by the plan"
			[[ -n "${known[/dev/$(lsblk -dno PKNAME "$part")]:-}" ]] || die "The plan does not know the disk of $part"
			if in_use "$part"; then die "$part is in use"; fi
		fi
	done < <(each use)
	[[ "$(each use | awk '$3 == "/"' | wc -l)" == 1 ]] || die "Exactly one partition is /"
	[[ "$(each use | awk '$3 == "/" { print $4 }')" =~ ^(ext4|btrfs|xfs|f2fs)$ ]] || die "/ has to be formatted"
	[[ -z "$(each use | awk '$3 != "none" && $3 != "swap" { print $3 }' | sort | uniq -d)" ]] || die "Two partitions with the same mount point"
}

reread() {
	udevadm settle
	partprobe "$1" 2>/dev/null || partx -u "$1" 2>/dev/null || true
	udevadm settle
	sleep 1
}
resize_table() {	# dev number bytes: the start, the type and the name stay
	local start sector
	sector="$(blockdev --getss "$1")"
	start="$(start_of "$1" "$2")"
	printf 'start=%s, size=%s\n' $(( start / sector )) $(( $3 / sector )) | sfdisk -q --no-reread --force -N "$2" "$1" >&2 \
		|| die "The partition $2 of $1 could not be resized"
}
check_ext() { local rc=0; e2fsck -fy "$1" >&2 || rc=$?; (( rc <= 2 )) || die "$1 has errors e2fsck could not correct"; }
fs_resize() {	# device fs bytes|max
	local kib="$3"
	case "$2" in
	ext2|ext3|ext4)
		check_ext "$1"
		if [[ "$3" == max ]]; then resize2fs "$1" >&2; else resize2fs "$1" "$(( kib / 1024 ))K" >&2; fi ;;
	ntfs)
		# tried first without writing anything
		if [[ "$3" == max ]]; then
			ntfsresize --no-action --force --no-progress-bar "$1" >&2 && ntfsresize --force --force --no-progress-bar "$1" <<<y >&2
		else
			ntfsresize --no-action --force --no-progress-bar --size "$3" "$1" >&2 \
				&& ntfsresize --force --force --no-progress-bar --size "$3" "$1" <<<y >&2
		fi ;;
	btrfs)
		mount_at "$1" && btrfs filesystem resize "$3" "$MNT" >&2 && unmount ;;
	xfs)
		[[ "$3" == max ]] && mount_at "$1" && xfs_growfs "$MNT" >&2 && unmount ;;
	esac || die "The file system of $1 could not be resized"
}

apply() {
	local cmd dev n fs size cur part id start bytes kind type num sector table
	local -A made=()
	# the file system first, then its partition: never one smaller than what it holds
	while read -r cmd dev n fs size; do
		[[ -n "$cmd" ]] || continue
		cur="$(size_of "$dev" "$n")"
		if (( size >= cur )); then continue; fi
		part="$(part_path "$dev" "$n")"
		say "Shrinking $part to $(( size / MIB )) MiB"
		fs_resize "$part" "$fs" "$size"
		resize_table "$dev" "$n" "$size"
		reread "$dev"
	done < <(each resize)
	while read -r cmd dev type; do
		[[ -n "$cmd" ]] || continue
		say "New partition table in $dev"
		wipefs -aq "$dev"
		printf 'label: %s\n' "$type" | sfdisk -q --no-reread --force "$dev" >&2
		reread "$dev"
	done < <(each table)
	# from the last one: a logical partition deleted renumbers those after it
	while read -r cmd dev n; do
		[[ -n "$cmd" ]] || continue
		say "Deleting $(part_path "$dev" "$n")"
		sfdisk -q --no-reread --force --delete "$dev" "$n" >&2
		reread "$dev"
	done < <(each delete | sort -k2,2 -k3,3nr)
	while read -r cmd dev id start bytes kind; do
		[[ -n "$cmd" ]] || continue
		sector="$(blockdev --getss "$dev")"
		table="$(probe "$dev" PTTYPE)"
		for ((num = 1; ; num++)); do if ! numbers "$dev" | grep -qx "$num"; then break; fi; done
		if [[ "$table" == gpt ]]; then
			case "$kind" in efi) type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B ;; bios) type=21686148-6449-6E6F-744E-656564454649 ;;
				swap) type=0657FD6D-A4AB-43C4-84E5-0933C84B4F4F ;; home) type=933AC7E1-2EB4-4F13-B844-0E14E2AEF915 ;;
				*) type=0FC63DAF-8483-4772-8E79-3D69D8477DE4 ;; esac
		else
			case "$kind" in efi) type=ef ;; swap) type=82 ;; *) type=83 ;; esac
		fi
		say "Creating $(part_path "$dev" "$num") ($(( bytes / MIB )) MiB)"
		printf 'start=%s, size=%s, type=%s\n' $(( start / sector )) $(( bytes / sector )) "$type" \
			| sfdisk -q --no-reread --force --wipe-partitions never -N "$num" "$dev" >&2 || die "A partition could not be created in $dev"
		reread "$dev"
		part="$(part_path "$dev" "$num")"
		[[ -b "$part" ]] || die "$part did not appear"
		[[ "$(start_of "$dev" "$num")" == "$start" ]] || die "$part is not where it should be"
		wipefs -aq "$part"
		made[$id]="$part"
	done < <(each create)
	while read -r cmd dev n fs size; do
		[[ -n "$cmd" ]] || continue
		cur="$(size_of "$dev" "$n")"
		if (( size <= cur )); then continue; fi
		part="$(part_path "$dev" "$n")"
		say "Growing $part to $(( size / MIB )) MiB"
		resize_table "$dev" "$n" "$size"
		reread "$dev"
		fs_resize "$part" "$fs" max
	done < <(each resize)
	while read -r cmd part n fs; do
		[[ -n "$cmd" ]] || continue
		if [[ "$part" == @* ]]; then part="${made[${part#@}]}"; fi
		printf 'use %s %s %s\n' "$part" "$n" "$fs" >&3
	done < <(each use)
}

case "${1:-}" in
scan) scan ;;
check) parse "${2:-}"; check ;;
apply)
	# The output is the result alone. Tools write there too (wipefs, quiet or not: "calling
	# ioctl to re-read partition table"): what they say goes with the messages.
	exec 3>&1 1>&2
	parse "${2:-}"; check; apply ;;
*) echo "usage: wmos-disks scan|check|apply" >&2; exit 2 ;;
esac
