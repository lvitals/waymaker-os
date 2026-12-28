# Build 32-bit packages in a real i686 (Arch Linux 32) container, without root.
# SPDX-License-Identifier: GPL-3.0-or-later

WMOS_BUILDER32_IMAGE="${WMOS_BUILDER32_IMAGE:-localhost/waymaker-os-builder32}"
# Packages Arch Linux 32 lacks or has too old, in build order.
# lua last: an empty package that pulls lua54, not wanted where the others are built
WMOS_I686_PACKAGES=(libdisplay-info libsodium zeromq fontconfig wlroots0.20 lua)

# pacman.conf of Arch Linux 32; $1: destination, $2: "local" to add our repo, once it has
# something (the first package built has none to take from there). The mirrors are
# in $WMOS_WORK_DIR/mirrorlist-i686, a file the downloader reorders when one is slow.
write_pacman_conf_i686() {
	local repo
	sed 's/^/Server = /; s|$|/$arch/$repo|' "$WMOS_WORK_DIR/mirrors-i686" >"$WMOS_WORK_DIR/mirrorlist-i686"
	{
		printf '[options]\nHoldPkg = pacman glibc\nArchitecture = i686\nParallelDownloads = 8\n'
		printf 'SigLevel = Required DatabaseOptional\nLocalFileSigLevel = Optional\n'
		if [[ "${2:-}" == local && -e "$WMOS_REPO_DIR/i686/waymaker-local.db" ]]; then
			printf '[waymaker-local]\nSigLevel = Optional TrustAll\nServer = file://%s/i686\n' "$WMOS_REPO_DIR"
		fi
		for repo in core extra community; do
			printf '[%s]\nInclude = %s\n' "$repo" "$WMOS_WORK_DIR/mirrorlist-i686"
		done
	} >"$1"
}

# Every mirror of the official list, the fastest from where the build runs first; the
# installer ranks them the same way, with the same script.
rank_mirrors_i686() {
	local list="$WMOS_WORK_DIR/mirrors-i686"
	# its mirrors come and go: a ranking is kept a few hours only
	if [[ "${WMOS_REFRESH_MIRRORS:-0}" -eq 0 && -n "$(find "$list" -mmin "-${WMOS_MIRROR_TTL_I686:-360}" 2>/dev/null)" ]]; then
		return
	fi
	log "Ranking Arch Linux 32 mirrors"
	bash "$WMOS_ROOT/installer/scripts/wmos-mirrors32.sh" >"$list.tmp" || die "The Arch Linux 32 mirrors could not be ranked"
	mv "$list.tmp" "$list"
	log "Fastest Arch Linux 32 mirror: $(head -n1 "$list")"
}

# archlinux32's signing keys, populated in /etc/pacman.d/gnupg of the builder: the keyring
# package from the ranked mirrors, the fastest that has it.
ensure_keyring_i686() {
	local dir="$WMOS_WORK_DIR/keyring-i686" name m
	[[ -f "$dir/usr/share/pacman/keyrings/archlinux32.gpg" ]] && return
	log "Fetching the Arch Linux 32 keyring"
	mkdir -p "$dir"
	while read -r m; do
		name="$(curl -fsSL -m 120 "$m/i686/core/" \
			| grep -oE 'archlinux32-keyring-[0-9][^"<>]*\.pkg\.tar\.zst' | sort -uV | tail -n1)" || name=""
		[[ -n "$name" ]] || continue
		if curl -fsSL -m 300 -o "$dir/k.pkg.tar.zst" "$m/i686/core/$name" \
			&& bsdtar -xf "$dir/k.pkg.tar.zst" -C "$dir" usr/share/pacman/keyrings; then
			return
		fi
	done <"$WMOS_WORK_DIR/mirrors-i686"
	die "No Arch Linux 32 mirror gave its keyring"
}

ensure_builder32_image() {
	podman image exists "$WMOS_BUILDER32_IMAGE" && return
	ensure_builder_image
	rank_mirrors_i686
	ensure_keyring_i686
	write_pacman_conf_i686 "$WMOS_WORK_DIR/pacman-i686.conf"
	log "Creating the i686 build container"
	podman run --rm --init --privileged -v /w \
		-v "$WMOS_WORK_DIR:$WMOS_WORK_DIR" -v waymaker-os-pacman-cache32:/cache \
		"$WMOS_BUILDER_IMAGE" bash -euc '
			cp "$1"/keyring-i686/usr/share/pacman/keyrings/archlinux32* /usr/share/pacman/keyrings/
			pacman-key --init; pacman-key --populate archlinux32
			mkdir -p /w/root
			pacstrap -C "$1/pacman-i686.conf" -c -G -M /w/root --cachedir /cache \
				base base-devel git meson ninja python hwdata wayland wayland-protocols libdrm libinput \
				libxkbcommon pixman seatd lcms2 libliftoff libglvnd mesa libsodium systemd-libs \
				xorg-xwayland libxcb xcb-util-errors xcb-util-renderutil xcb-util-wm zstd
			tar -C /w/root --exclude=./dev/* --exclude=./proc/* --exclude=./sys/* -cf "$1/rootfs32.tar" .
		' _ "$WMOS_WORK_DIR"
	podman import -q "$WMOS_WORK_DIR/rootfs32.tar" "$WMOS_BUILDER32_IMAGE" >/dev/null
	rm -f "$WMOS_WORK_DIR/rootfs32.tar"
}

# Run a script in the i686 container as its root (the invoking user outside).
run_i686() {
	podman run --rm -i --init -v "$WMOS_WORK_DIR:$WMOS_WORK_DIR" \
		-v "$WMOS_VENDOR_DIR:$WMOS_VENDOR_DIR" -v "$WMOS_ROOT:/src:ro" \
		"$WMOS_BUILDER32_IMAGE" setarch i686 bash -euo pipefail "$@"
}

# The packages of WMOS_I686_PACKAGES, kept in the local repo until their PKGBUILD changes.
build_i686_dependencies() {
	local pkg repo="$WMOS_REPO_DIR/i686" stamp
	mkdir -p "$repo"
	ensure_builder32_image
	rank_mirrors_i686
	for pkg in "${WMOS_I686_PACKAGES[@]}"; do
		stamp="$repo/.$pkg.$(sha256sum "$WMOS_ROOT/target/i686/$pkg/PKGBUILD" | cut -c1-16)"
		[[ -e "$stamp" ]] && continue
		log "Building $pkg for i686"
		rm -f "$repo/$pkg"-*.pkg.tar.* "$repo/.$pkg."*
		# those built before it are in the repository: newer than Arch Linux 32's
		index_local_repo i686 >/dev/null
		keep_mirror_order_i686
		write_pacman_conf_i686 "$WMOS_WORK_DIR/pacman-i686-build.conf" local
		# makepkg refuses root: use an unprivileged user inside the container.
		run_i686 -s -- "$pkg" "$repo" "$WMOS_WORK_DIR/pacman-i686-build.conf" "$WMOS_WORK_DIR/mirrorlist-i686" <<'EOF'
useradd -m build
for dep in "$2"/*.pkg.tar.zst; do
	[[ -e "$dep" ]] || continue
	case "$dep" in *waymaker-git*) continue ;; esac
	pacman -U --arch i686 --noconfirm --overwrite '*' "$dep" >/dev/null
done
# what the PKGBUILD needs and the builder lacks, as makepkg -s would; fetched by the
# installer's downloader, which leaves a mirror that crawls
mapfile -t need < <(cd "/src/target/i686/$1" && bash -c 'source PKGBUILD; printf "%s\n" "${depends[@]}" "${makedepends[@]}"' | sed 's/[<>=].*//')
# pacstrap -G left the builder without a keyring: the repository's packages are checked with it
if [[ ! -d /etc/pacman.d/gnupg ]]; then
	pacman-key --init >/dev/null 2>&1
	pacman-key --populate archlinux32 >/dev/null 2>&1
fi
log() { printf '[waymaker-os]   %s\n' "$*"; }
progress() { :; }
export WMOS_MIRRORLIST_FILE="$4"
source /src/installer/scripts/wmos-download.sh
download_packages / "$3" "${need[@]}"
pacman -S --config "$3" --noconfirm --needed --asdeps "${need[@]}" >/dev/null
cp -r "/src/target/i686/$1" /home/build/pkg
chown -R build /home/build/pkg
cd /home/build/pkg
runuser -u build -- env PKGEXT=.pkg.tar.zst PACKAGER="Waymaker OS <waymaker-os@local>" makepkg --noconfirm --nodeps
cp ./*.pkg.tar.zst "$2/"
EOF
		touch "$stamp"
	done
	keep_mirror_order_i686
}

# the mirrors as the downloader left them: the slow ones last
keep_mirror_order_i686() {
	[[ -f "$WMOS_WORK_DIR/mirrorlist-i686" ]] || return 0
	sed -n 's|^Server = \(.*\)/\$arch/\$repo$|\1|p' "$WMOS_WORK_DIR/mirrorlist-i686" >"$WMOS_WORK_DIR/mirrors-i686.new"
	if [[ -s "$WMOS_WORK_DIR/mirrors-i686.new" ]]; then
		mv -f "$WMOS_WORK_DIR/mirrors-i686.new" "$WMOS_WORK_DIR/mirrors-i686"
	fi
	rm -f "$WMOS_WORK_DIR/mirrors-i686.new"
}

# Waymaker and the installer, compiled as 32-bit. $1: pkgver, $2: package root.
build_waymaker_i686() {
	run_i686 -s -- "$1" "$2" "$WMOS_WAYMAKER_SRC" "$WMOS_REPO_DIR/i686" <<'EOF'
for dep in "$4"/{libdisplay-info,libsodium,wlroots0.20}-*.pkg.tar.zst; do
	pacman -U --arch i686 --noconfirm --overwrite '*' "$dep" >/dev/null
done
# Out of tree: the checkout holds the 64-bit objects.
mkdir /b; cd /b
git config --global --add safe.directory '*'
git clone -q "$3" waymaker
make -C waymaker -j"$(nproc)" PREFIX=/usr
make -C waymaker install PREFIX=/usr DESTDIR="$2"
cp -r /src/installer installer; cd installer
make clean; make -j"$(nproc)" LIBWINGS_INC=/b/waymaker/libwings/include LIBWINGS_LIB=/b/waymaker/libwings
cp wmos-installer "$2/../wmos-installer.i686"
cp wmos-probe "$2/../wmos-probe.i686"
EOF
}
