# Assemble an archiso profile and build ISO / USB images.
# SPDX-License-Identifier: GPL-3.0-or-later

# shellcheck source=common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/common.sh"
# shellcheck source=build-waymaker.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/build-waymaker.sh"

# shellcheck source=mirrors.sh
source "$WMOS_ROOT/lib/mirrors.sh"
# shellcheck source=build-i686.sh
source "$WMOS_ROOT/lib/build-i686.sh"

prepare_pacman_conf() {
	local arch="$1"
	local dest="$2"
	local repo_url="file://${WMOS_REPO_DIR}/${arch}"

	if [[ "$arch" == x86_64 ]]; then
		cat >"$dest" <<EOF
[options]
ParallelDownloads = 8
HoldPkg     = pacman glibc
Architecture = auto
CheckSpace
SigLevel    = Required DatabaseOptional
LocalFileSigLevel = Optional

[waymaker-local]
SigLevel = Optional TrustAll
Server = ${repo_url}

[core]
Include = ${WMOS_MIRRORLIST}

[extra]
Include = ${WMOS_MIRRORLIST}
EOF
	else
		write_pacman_conf_i686 "$dest" local
	fi
}

stage_profile() {
	local arch="$1"
	local profile="$WMOS_WORK_DIR/profile-$arch"
	local packages_src="$WMOS_ROOT/profile/packages.${arch}"
	local releng="$2"

	# zstd builds several times faster than xz and is lighter to decompress on
	# weak hardware. xz (without the x86 filter, which doubles the CPU time for
	# a negligible gain) yields a smaller image.
	local squash_opts bootmodes="'bios.syslinux' 'uefi.systemd-boot'"
	[[ "$arch" != i686 ]] || bootmodes="'bios.syslinux'"
	case "${WMOS_COMPRESSION:-zstd}" in
		zstd) squash_opts="'-comp' 'zstd' '-Xcompression-level' '15' '-b' '1M'" ;;
		xz)   squash_opts="'-comp' 'xz' '-b' '1M' '-Xdict-size' '1M'" ;;
		*) die "Invalid WMOS_COMPRESSION: $WMOS_COMPRESSION (use zstd or xz)" ;;
	esac

	[[ -d "$releng" ]] || die "archiso releng profile missing: $releng"

	rm -rf "$profile"
	mkdir -p "$profile"
	cp -a "$releng"/. "$profile"/

	# Waymaker OS branding / profile metadata
	cat >"$profile/profiledef.sh" <<EOF
#!/usr/bin/env bash
# shellcheck disable=SC2034
iso_name="waymaker-os"
iso_label="WMOS_$(echo "$WMOS_VERSION" | tr -d '.')"
iso_publisher="Waymaker OS <https://github.com/lvitals/waymaker-os>"
iso_application="Waymaker OS Live Installer"
iso_version="${WMOS_VERSION}"
install_dir="waymaker"
buildmodes=('iso')
bootmodes=(${bootmodes})
arch="${arch}"
pacman_conf="pacman.conf"
airootfs_image_type="squashfs"
airootfs_image_tool_options=(${squash_opts})
bootstrap_tarball_compression=('zstd' '-c' '-T0' '--auto-threads=logical' '--long' '-19')
file_permissions=(
  ["/etc/shadow"]="0:0:400"
  ["/root"]="0:0:750"
  ["/root/.automated_script.sh"]="0:0:755"
  ["/root/.gnupg"]="0:0:700"
  ["/usr/local/bin/choose-mirror"]="0:0:755"
  ["/usr/local/bin/livecd-sound"]="0:0:755"
  ["/usr/bin/wmos-installer"]="0:0:755"
  ["/usr/bin/wmos-probe"]="0:0:755"
  ["/usr/bin/wmos-install"]="0:0:755"
  ["/usr/bin/waymaker-os-autostart"]="0:0:755"
)
EOF

	prepare_pacman_conf "$arch" "$profile/pacman.conf"

	# Package list: start from releng, strip heavy DE noise, add Waymaker stack
	if [[ -f "$packages_src" ]]; then
		cp "$packages_src" "$profile/packages.${arch}"
	else
		die "Missing package list: $packages_src"
	fi

	# Overlay airootfs
	cp -a "$WMOS_ROOT/profile/airootfs"/. "$profile/airootfs"/
	# Arch Linux's guide to installing by hand: the system shows Waymaker OS's own words (etc/motd, etc/issue)
	rm -f "$profile/airootfs/usr/local/bin/Installation_guide"

	# Installer binary + backend scripts into the live root
	local bin="$WMOS_ROOT/installer/wmos-installer" probe="$WMOS_ROOT/installer/wmos-probe"
	if [[ "$arch" == i686 ]]; then
		bin="$WMOS_WORK_DIR/waymaker-pkg-i686/wmos-installer.i686"
		probe="$WMOS_WORK_DIR/waymaker-pkg-i686/wmos-probe.i686"
	fi
	install -Dm755 "$bin" "$profile/airootfs/usr/bin/wmos-installer"
	install -Dm755 "$probe" "$profile/airootfs/usr/bin/wmos-probe"
	install -Dm644 "$WMOS_ROOT/installer/data/waymaker-os-installer.svg" \
		"$profile/airootfs/usr/share/icons/hicolor/scalable/apps/waymaker-os-installer.svg"
	install -Dm644 "$WMOS_ROOT/installer/data/waymaker-os-installer.desktop" \
		"$profile/airootfs/usr/share/applications/waymaker-os-installer.desktop"
	install -Dm755 "$WMOS_ROOT/installer/scripts/wmos-install.sh" \
		"$profile/airootfs/usr/bin/wmos-install"
	mkdir -p "$profile/airootfs/usr/share/waymaker-os"/{scripts,locales,target,repo}
	cp -a "$WMOS_ROOT/installer/scripts/." "$profile/airootfs/usr/share/waymaker-os/scripts/"
	cp -a "$WMOS_ROOT/installer/locales/." "$profile/airootfs/usr/share/waymaker-os/locales/"
	cp -a "$WMOS_ROOT/target/." "$profile/airootfs/usr/share/waymaker-os/target/"

	# Ship the local Waymaker package repo inside the live image
	if [[ -d "$WMOS_REPO_DIR/$arch" ]]; then
		mkdir -p "$profile/airootfs/usr/share/waymaker-os/repo/$arch"
		cp -a "$WMOS_REPO_DIR/$arch"/. "$profile/airootfs/usr/share/waymaker-os/repo/$arch/"
	fi

	# The live pacman.conf: our repository, and never "auto" on 32-bit (it would
	# choose pentium4 on newer processors).
	if [[ "$arch" == i686 ]]; then
		printf '[options]\nHoldPkg = pacman glibc\nArchitecture = i686\nSigLevel = Required DatabaseOptional\nLocalFileSigLevel = Optional\n' \
			>"$profile/airootfs/etc/pacman.conf"
		install -d "$profile/airootfs/etc/pacman.d"
		sed 's|^|Server = |; s|$|/$arch/$repo|' "$WMOS_WORK_DIR/mirrors-i686" \
			>"$profile/airootfs/etc/pacman.d/mirrorlist"
		# releng's own keyring and mirror units are for Arch Linux x86_64
		rm -f "$profile/airootfs/etc/pacman.d/hooks/uncomment-mirrors.hook"
		sed -i 's/--populate.*/--populate archlinux32/' \
			"$profile/airootfs/etc/systemd/system/pacman-init.service"
	else
		printf '[options]\nHoldPkg = pacman glibc\nArchitecture = auto\nSigLevel = Required DatabaseOptional\nLocalFileSigLevel = Optional\n' \
			>"$profile/airootfs/etc/pacman.conf"
	fi
	cat >>"$profile/airootfs/etc/pacman.conf" <<'EOF'

[waymaker-local]
SigLevel = Optional TrustAll
Server = file:///usr/share/waymaker-os/repo/$arch

[core]
Include = /etc/pacman.d/mirrorlist

[extra]
Include = /etc/pacman.d/mirrorlist
EOF
	if [[ "$arch" == i686 ]]; then
		printf '\n[community]\nInclude = /etc/pacman.d/mirrorlist\n' >>"$profile/airootfs/etc/pacman.conf"
	fi

	# The network of the live system is NetworkManager's, as the installer's page asks of it:
	# releng's networkd and iwd would manage the same devices.
	local units="$profile/airootfs/etc/systemd/system"
	rm -f "$units/multi-user.target.wants"/{systemd-networkd,iwd}.service \
		"$units/sockets.target.wants/systemd-networkd.socket" \
		"$units/dbus-org.freedesktop.network1.service" \
		"$units/network-online.target.wants/systemd-networkd-wait-online.service"
	mkdir -p "$units/multi-user.target.wants" "$units/network-online.target.wants"
	ln -sf /usr/lib/systemd/system/NetworkManager.service "$units/multi-user.target.wants/"
	ln -sf /usr/lib/systemd/system/NetworkManager-dispatcher.service \
		"$units/dbus-org.freedesktop.nm-dispatcher.service"
	ln -sf /usr/lib/systemd/system/NetworkManager-wait-online.service "$units/network-online.target.wants/"

	# Autostart the graphical installer under Waymaker on the live session
	install -Dm755 "$WMOS_ROOT/profile/airootfs/usr/bin/waymaker-os-autostart" \
		"$profile/airootfs/usr/bin/waymaker-os-autostart"

	printf '%s\n' "$profile"
}

WMOS_BUILDER_IMAGE="${WMOS_BUILDER_IMAGE:-localhost/waymaker-os-builder}"

# Print how mkarchiso will be run: host | podman (rootless container).
# Override with WMOS_ISO_BACKEND. Neither needs root.
iso_backend() {
	case "${WMOS_ISO_BACKEND:-auto}" in
		host)
			need_cmd mkarchiso
			printf 'host\n'; return ;;
		podman)
			need_cmd podman
			printf 'podman\n'; return ;;
		auto) ;;
		*) die "Invalid WMOS_ISO_BACKEND: $WMOS_ISO_BACKEND (use host or podman)" ;;
	esac
	# Only recent mkarchiso can run unprivileged (through user namespaces).
	if command -v mkarchiso >/dev/null 2>&1 \
		&& { [[ "$EUID" -eq 0 ]] || grep -q '_unshare' "$(command -v mkarchiso)"; }; then
		printf 'host\n'
	elif command -v podman >/dev/null 2>&1; then
		printf 'podman\n'
	else
		die "Building images needs a recent archiso (rootless mkarchiso) or podman; install one of them"
	fi
}

ensure_builder_image() {
	log "Preparing builder container image"
	# The mirrors already ranked, or those of archlinux.org, instead of the image's CDN.
	local vol=() list="$WMOS_MIRRORLIST"
	if [[ ! -s "$list" ]]; then
		list="$WMOS_WORK_DIR/mirrorlist.remote"
		remote_mirrorlist >"$list" || warn "Cannot fetch the list of mirrors"
	fi
	if [[ -s "$list" ]]; then
		vol=(-v "$list:/tmp/build-mirrorlist:ro")
	fi
	podman build -q "${vol[@]}" -t "$WMOS_BUILDER_IMAGE" - >/dev/null <<'EOF'
FROM docker.io/library/archlinux:latest
RUN if [ -s /tmp/build-mirrorlist ]; then cp /tmp/build-mirrorlist /etc/pacman.d/mirrorlist; fi \
 && pacman -Syu --noconfirm --needed archiso reflector pacman-contrib && pacman -Scc --noconfirm
# A rootless container cannot mount devtmpfs: use pacstrap's unshare mode, with
# an identity uid map so file ownership matches what mkarchiso sees.
RUN printf 'root:1:65535\n' | tee /etc/subuid >/etc/subgid \
 && printf '#!/bin/sh\nexec /usr/bin/pacstrap -N "$@"\n' >/usr/local/bin/pacstrap \
 && chmod 755 /usr/local/bin/pacstrap
EOF
}

# The packages of the image, into the cache mkarchiso takes them from (its podman volume),
# leaving a mirror that crawls for the next one; the order found is kept for mkarchiso and next time.
# Only fetched here: they are checked when mkarchiso installs them. $1 arch, $2 profile.
prefetch_packages() {
	local arch="$1" profile="$2" dir="$WMOS_WORK_DIR/prefetch-$1" repos="core extra" r
	[[ "$arch" != i686 ]] || repos="core extra community"
	rm -rf "$dir" && mkdir -p "$dir"
	if [[ "$arch" == i686 ]]; then
		sed 's|$|/$arch/$repo|; s|^|Server = |' "$WMOS_WORK_DIR/mirrors-i686" >"$dir/mirrorlist"
	else
		grep '^Server' "$WMOS_MIRRORLIST" >"$dir/mirrorlist"
	fi
	{
		printf '[options]\nArchitecture = %s\nSigLevel = Never\nParallelDownloads = 5\n' "$arch"
		printf '[waymaker-local]\nServer = file://%s/%s\n' "$WMOS_REPO_DIR" "$arch"
		for r in $repos; do printf '[%s]\nInclude = /w/mirrorlist\n' "$r"; done
	} >"$dir/pacman.conf"
	grep -vE '^[[:space:]]*(#|$)' "$profile/packages.$arch" >"$dir/packages"
	log "Fetching the packages of the image ($arch)"
	# a slow mirror is one that brings less than this in this time
	podman run --rm --init -v "$dir:/w" -v "$WMOS_REPO_DIR:$WMOS_REPO_DIR:ro" \
		-v "$WMOS_ROOT/installer/scripts:/s:ro" \
		-v "waymaker-os-pacman-cache$([[ "$arch" != i686 ]] || echo 32):/var/cache/pacman/pkg" \
		-e WMOS_MIRRORLIST_FILE=/w/mirrorlist -e WMOS_PACKAGE_CACHE=/var/cache/pacman/pkg \
		-e WMOS_PACMAN_LOG=/w/pacman.log -e WMOS_STALL_SECONDS="${WMOS_STALL_SECONDS:-30}" \
		-e WMOS_STALL_KIB="${WMOS_STALL_KIB:-300}" -e WMOS_DOWNLOAD_TRIES="${WMOS_DOWNLOAD_TRIES:-12}" \
		"$WMOS_BUILDER_IMAGE" bash -euc '
			log() { printf "[waymaker-os]   %s\n" "$*"; }
			progress() { :; }
			source /s/wmos-download.sh
			mapfile -t pkgs </w/packages
			download_packages /r /w/pacman.conf "${pkgs[@]}"
		' || warn "Not every package was fetched: mkarchiso fetches the rest"
	# the mirrors as they were left: the slow ones last
	if [[ "$arch" == i686 ]]; then
		sed -n 's|^Server = \(.*\)/\$arch/\$repo$|\1|p' "$dir/mirrorlist" >"$WMOS_WORK_DIR/mirrors-i686.new"
		[[ ! -s "$WMOS_WORK_DIR/mirrors-i686.new" ]] || mv -f "$WMOS_WORK_DIR/mirrors-i686.new" "$WMOS_WORK_DIR/mirrors-i686"
		rm -f "$WMOS_WORK_DIR/mirrors-i686.new"
		prepare_pacman_conf "$arch" "$profile/pacman.conf"
	else
		cp "$dir/mirrorlist" "$WMOS_MIRRORLIST"
	fi
	rm -rf "$dir"
}

run_mkarchiso() {
	local backend="$1" arch="$2" profile="$3"
	local work="$WMOS_WORK_DIR/iso-$arch" dir
	local mounts=()

	# mkarchiso resumes from stamps in its work dir: always start clean.
	remove_tree "$work"
	if [[ "$backend" == host ]]; then
		mkarchiso -v -w "$work" -o "$WMOS_OUT_DIR" "$profile"
		remove_tree "$work"
		return
	fi
	# Same paths inside and outside, so the file:// repo URL stays valid.
	for dir in "$WMOS_WORK_DIR" "$WMOS_REPO_DIR"; do
		mounts+=(-v "$dir:$dir:ro")
	done
	# --privileged grants nothing beyond the invoking user in rootless mode;
	# pacstrap needs it to mount inside the user namespace. The work tree lives
	# in an anonymous volume that --rm discards.
	# --init forwards signals, so Ctrl-C stops the container and frees the lock.
	# If this script dies, the container must not outlive it.
	local name="waymaker-os-build-$$"
	trap "podman kill '$name' >/dev/null 2>&1 || true" EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM HUP
	podman run --rm --init --name "$name" --privileged \
		"${mounts[@]}" -v "$WMOS_OUT_DIR:$WMOS_OUT_DIR" \
		-v /wmos-work -v "waymaker-os-pacman-cache$([[ "$arch" != i686 ]] || echo 32):/var/cache/pacman/pkg" \
		"$WMOS_BUILDER_IMAGE" \
		bash -euc '
			if [[ "$1" == i686 ]]; then
				cp "$4"/keyring-i686/usr/share/pacman/keyrings/archlinux32* /usr/share/pacman/keyrings/
				pacman-key --init; pacman-key --populate archlinux32
			fi
			mkarchiso -v -w /wmos-work -o "$2" "$3"
		' _ "$arch" "$WMOS_OUT_DIR" "$profile" "$WMOS_WORK_DIR" &
	# wait (unlike a foreground command) is interrupted by signals at once.
	wait "$!"
	trap - EXIT INT TERM HUP
}

build_iso_for_arch() {
	local arch="$1"
	local profile out_iso backend releng

	ensure_dirs
	if [[ "$arch" == i686 && "$(uname -m)" != i686 ]]; then
		need_cmd podman
		rank_mirrors_i686
		build_i686_dependencies
	fi
	build_waymaker_package "$arch"
	[[ "$arch" == i686 ]] || build_installer_binary

	backend="$(iso_backend)"
	[[ "$arch" == i686 ]] || rank_mirrors
	log "Building ISO for $arch (backend: $backend)"
	if [[ "$backend" == podman ]]; then
		ensure_builder_image
		releng="$WMOS_WORK_DIR/releng"
		rm -rf "$releng"
		mkdir -p "$releng"
		podman run --rm "$WMOS_BUILDER_IMAGE" \
			tar -C /usr/share/archiso/configs/releng -cf - . | tar -C "$releng" -xf -
	else
		releng=/usr/share/archiso/configs/releng
	fi
	profile="$(stage_profile "$arch" "$releng")"
	rm -f "$WMOS_OUT_DIR/$(iso_name_for "$arch")"
	if [[ "$backend" == podman ]]; then
		prefetch_packages "$arch" "$profile"
	fi
	run_mkarchiso "$backend" "$arch" "$profile"

	out_iso="$WMOS_OUT_DIR/$(iso_name_for "$arch")"
	# mkarchiso names from profiledef; normalize to our expected filename
	local built
	built="$(ls -1t "$WMOS_OUT_DIR"/waymaker-os-*.iso 2>/dev/null | head -n1 || true)"
	if [[ -n "$built" && "$built" != "$out_iso" ]]; then
		mv -f "$built" "$out_iso"
	fi
	[[ -f "$out_iso" ]] || die "ISO was not produced for $arch"
	log "ISO ready: $out_iso"
}

# Convert ISO to a sparse raw image suitable for dd to a USB stick.
build_img_for_arch() {
	local arch="$1"
	local iso img

	iso="$WMOS_OUT_DIR/$(iso_name_for "$arch")"
	img="$WMOS_OUT_DIR/$(img_name_for "$arch")"
	[[ -f "$iso" ]] || build_iso_for_arch "$arch"

	need_cmd dd
	log "Creating USB image $img from $iso"
	rm -f "$img"
	# Hybrid ISOs from archiso are already dd-able; copy as sparse img alias.
	cp --sparse=always "$iso" "$img"
	log "IMG ready: $img"
}
