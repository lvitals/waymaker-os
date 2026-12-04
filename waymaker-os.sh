#!/usr/bin/env bash
# waymaker-os.sh — self-sufficient builder for Waymaker OS live media.
#
# Creates minimal Arch Linux ISO/IMG images (x86_64 and i686) with a graphical
# installer built on Waymaker/libwings. Comments and CLI text are English;
# the installer UI is multilingual.
#
# SPDX-License-Identifier: GPL-3.0-or-later

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=lib/common.sh
source "$SCRIPT_DIR/lib/common.sh"
# shellcheck source=lib/build-waymaker.sh
source "$SCRIPT_DIR/lib/build-waymaker.sh"
# shellcheck source=lib/build-iso.sh
source "$SCRIPT_DIR/lib/build-iso.sh"
# shellcheck source=lib/qemu.sh
source "$SCRIPT_DIR/lib/qemu.sh"
# shellcheck source=lib/deploy.sh
source "$SCRIPT_DIR/lib/deploy.sh"
# shellcheck source=lib/deploy-waymaker.sh
source "$SCRIPT_DIR/lib/deploy-waymaker.sh"

usage() {
	cat <<'EOF'
Waymaker OS — build and test live installer media

Usage:
  waymaker-os.sh [options]

Build options:
  --arch <x86_64|i686|all>   Target architecture (default: x86_64)
  --build-iso                Build bootable ISO via archiso (no root needed)
  --build-img                Build dd-able USB image (implies ISO if missing)
  --fetch-only               Only clone/update Waymaker sources
  --build-installer          Build the libwings graphical installer only
  --build-package            Build the local Waymaker pacman package only
  --version <YYYY.MM.DD>     Override image version stamp
  --waymaker-ref <ref>       Git ref for waymaker.git (default: main)
  --deploy                   When main has commits after the last tag, or Waymaker or a package of
                             the images changed since the last release (its MANIFEST): test, build
                             ISO and IMG of x86_64 and i686 (waymaker-os-<date>-<arch>.iso), and
                             publish them as a GitHub release tagged with the date (needs gh logged in);
                             then the pacman repository too, as --deploy-waymaker
  --deploy-waymaker          Build waymaker-git of the commit of --waymaker-ref (and on i686 what it is
                             built on) and publish it as the pacman repository of the installed systems:
                             the release repo-<arch> of Waymaker on GitHub, which keeps only the last
                             one. Versioned as the releases (YYYY.MM.DD, then .1...). Both arches unless
                             --arch is given
  --refresh-mirrors          Rank mirrors again (ranking is reused for 24h)
  --work-dir <path>          Working directory (default: ./work)
  --out-dir <path>           Output directory (default: ./out)

Test options:
  --test                     Run unit/smoke tests (no root, no ISO required)
  --test-qemu                Boot ISO in QEMU headless smoke mode
  --test-install             Install on a virtual disk in QEMU, then start that disk
  --firmware <bios|uefi|all> Firmware of --test-install (default: all)
  --qemu                     Launch interactive QEMU with the built ISO
  --memory <MiB>             QEMU RAM (default: 768, weak-hardware profile)
  --cpus <N>                 QEMU vCPUs (default: 1)
  --disk-size <size>         QEMU virtual disk size (default: 24G)
  --new-disk                 --qemu on a new, empty virtual disk (what the old one had is erased)
  --display <backend>        QEMU display (default: gtk; use none for CI)
  --timeout <seconds>        Smoke-boot timeout (default: 120)

Other:
  -h, --help                 Show this help

Examples:
  ./waymaker-os.sh --arch x86_64 --build-iso
  ./waymaker-os.sh --arch all --build-iso --build-img
  ./waymaker-os.sh --test
  ./waymaker-os.sh --deploy
  ./waymaker-os.sh --deploy-waymaker
  ./waymaker-os.sh --qemu --arch x86_64 --memory 512 --cpus 1
  ./waymaker-os.sh --qemu --arch x86_64 --memory 2048 --new-disk
  ./waymaker-os.sh --arch x86_64 --build-iso --test-qemu
EOF
}

main() {
	local arch="x86_64" arch_given=0
	local do_deploy=0 do_deploy_waymaker=0 do_iso=0 do_img=0 do_fetch=0 do_installer=0 do_package=0
	local do_test_install=0 firmware=all
	local do_test=0 do_test_qemu=0 do_qemu=0

	if [[ $# -eq 0 ]]; then
		usage
		exit 0
	fi

	while [[ $# -gt 0 ]]; do
		case "$1" in
			--arch)           arch="$(normalize_arch "${2:-}")"; arch_given=1; shift 2 ;;
			--build-iso)      do_iso=1; shift ;;
			--build-img)      do_img=1; shift ;;
			--fetch-only)     do_fetch=1; shift ;;
			--build-installer) do_installer=1; shift ;;
			--build-package)  do_package=1; shift ;;
			--version)        WMOS_VERSION="${2:-}"; WMOS_VERSION_GIVEN=1; shift 2 ;;
			--deploy)         do_deploy=1; shift ;;
			--deploy-waymaker) do_deploy_waymaker=1; shift ;;
			--waymaker-ref)   WMOS_WAYMAKER_REF="${2:-}"; shift 2 ;;
			--refresh-mirrors) WMOS_REFRESH_MIRRORS=1; shift ;;
			--work-dir)       WMOS_WORK_DIR="$(realpath -m -- "${2:?--work-dir needs a path}")"; shift 2 ;;
			--out-dir)        WMOS_OUT_DIR="$(realpath -m -- "${2:?--out-dir needs a path}")"; shift 2 ;;
			--test)           do_test=1; shift ;;
			--test-install)   do_test_install=1; shift ;;
			--firmware)       firmware="${2:-}"; shift 2 ;;
			--test-qemu)      do_test_qemu=1; shift ;;
			--qemu)           do_qemu=1; shift ;;
			--memory)         WMOS_QEMU_MEMORY="${2:-}"; shift 2 ;;
			--cpus)           WMOS_QEMU_CPUS="${2:-}"; shift 2 ;;
			--new-disk)       WMOS_QEMU_NEW_DISK=1; shift ;;
			--disk-size)      WMOS_QEMU_DISK_SIZE="${2:-}"; shift 2 ;;
			--display)        WMOS_QEMU_DISPLAY="${2:-}"; shift 2 ;;
			--timeout)        WMOS_QEMU_TIMEOUT="${2:-}"; shift 2 ;;
			-h|--help)        usage; exit 0 ;;
			*) die "Unknown option: $1 (try --help)" ;;
		esac
	done

	export WMOS_VERSION WMOS_WAYMAKER_REF WMOS_WORK_DIR WMOS_OUT_DIR
	export WMOS_QEMU_NEW_DISK=${WMOS_QEMU_NEW_DISK:-0}
	# The date changes at midnight: QEMU then boots the newest ISO already built.
	if (( ! ${WMOS_VERSION_GIVEN:-0} && ! do_iso && ! do_deploy )); then
		WMOS_PICK_LATEST_ISO=1
	fi
	export WMOS_QEMU_MEMORY WMOS_QEMU_CPUS WMOS_QEMU_DISK_SIZE WMOS_QEMU_DISPLAY WMOS_QEMU_TIMEOUT

	WMOS_MIRRORLIST="$WMOS_WORK_DIR/mirrorlist"
	ensure_dirs

	if [[ "$do_test" -eq 1 ]]; then
		"$WMOS_ROOT/tests/run-tests.sh"
	fi

	if [[ "$do_fetch" -eq 1 ]]; then
		fetch_waymaker
	fi

	if (( do_iso || do_img || do_package || do_installer || do_deploy || do_deploy_waymaker )); then
		lock_build
	fi

	local a
	if [[ "$do_deploy" -eq 1 ]]; then
		deploy
	fi

	if [[ "$do_deploy_waymaker" -eq 1 ]]; then
		local arches
		(( arch_given )) || arch=all
		mapfile -t arches < <(arch_list "$arch")
		deploy_waymaker "${arches[@]}"
	fi

	if [[ "$do_package" -eq 1 ]]; then
		while read -r a; do
			build_waymaker_package "$a"
		done < <(arch_list "$arch")
	fi

	if [[ "$do_installer" -eq 1 ]]; then
		build_installer_binary
	fi

	if [[ "$do_iso" -eq 1 ]]; then
		while read -r a; do
			build_iso_for_arch "$a"
		done < <(arch_list "$arch")
	fi

	if [[ "$do_img" -eq 1 ]]; then
		while read -r a; do
			build_img_for_arch "$a"
		done < <(arch_list "$arch")
	fi

	if [[ "$do_test_qemu" -eq 1 ]]; then
		local failed=0
		while read -r a; do
			qemu_smoke_boot "$a" || failed=1
		done < <(arch_list "$arch")
		[[ "$failed" -eq 0 ]] || die "One or more QEMU smoke boots failed"
	fi

	if [[ "$do_test_install" -eq 1 ]]; then
		local failed=0 fw
		[[ "$firmware" =~ ^(bios|uefi|all)$ ]] || die "Invalid --firmware: $firmware"
		while read -r a; do
			for fw in bios uefi; do
				[[ "$firmware" == all || "$firmware" == "$fw" ]] || continue
				if [[ "$a" == i686 && "$fw" == uefi ]]; then continue; fi
				qemu_test_install "$a" "$fw" || failed=1
			done
		done < <(arch_list "$arch")
		[[ "$failed" -eq 0 ]] || die "One or more test installs failed"
	fi

	if [[ "$do_qemu" -eq 1 ]]; then
		# Interactive mode: single arch only
		if [[ "$(normalize_arch "$arch")" == all ]]; then
			die "--qemu requires a single --arch (x86_64 or i686)"
		fi
		run_qemu_iso "$(normalize_arch "$arch")"
	fi

	log "Done."
}

main "$@"
