# Fetch Waymaker and build a local pacman package for the live/target media.
# SPDX-License-Identifier: GPL-3.0-or-later

# shellcheck source=common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/common.sh"

# User that owns build artifacts when the script is invoked via sudo.
wmos_build_user() {
	if [[ "${EUID}" -eq 0 && -n "${SUDO_USER:-}" && "${SUDO_USER}" != root ]]; then
		printf '%s\n' "$SUDO_USER"
		return
	fi
	if [[ "${EUID}" -ne 0 ]]; then
		id -un
		return
	fi
	printf '\n'
}

# Run a command as the invoking (non-root) user when we were started with sudo.
# makepkg refuses to run as root; keep ISO steps (mkarchiso) as root separately.
run_as_build_user() {
	local user
	user="$(wmos_build_user)"
	if [[ -z "$user" || "$user" == root ]]; then
		"$@"
		return
	fi
	if command -v runuser >/dev/null 2>&1; then
		runuser -u "$user" -- "$@"
	else
		sudo -u "$user" -- "$@"
	fi
}

ensure_build_tree_owned() {
	local user path="$1"
	user="$(wmos_build_user)"
	[[ -n "$user" && "$user" != root ]] || return 0
	chown -R "$user":"$user" "$path"
}

# The commit Waymaker is built from: WMOS_WAYMAKER_PIN when set (a deploy builds the commit its
# manifest names), else the ref ($1) as the remote has it: a branch, a tag or a commit.
waymaker_target() {
	local ref="$1" c
	if [[ -n "${WMOS_WAYMAKER_PIN:-}" ]]; then
		git -C "$WMOS_WAYMAKER_SRC" rev-parse -q --verify "$WMOS_WAYMAKER_PIN^{commit}" \
			|| die "Waymaker has no commit $WMOS_WAYMAKER_PIN"
		return
	fi
	for c in "refs/remotes/origin/$ref" "refs/tags/$ref" "$ref"; do
		git -C "$WMOS_WAYMAKER_SRC" rev-parse -q --verify "$c^{commit}" && return
	done
	die "Waymaker has no branch, tag or commit $ref"
}

# The checkout moved to what is built, exactly: it is the remote's, not a place to work. What
# was there and the remote has not (commits of a history rewritten since, changes by hand) is
# kept aside, a branch and a stash, and said.
waymaker_checkout() {
	local ref="$1" target head kept
	target="$(waymaker_target "$ref")"
	head="$(git -C "$WMOS_WAYMAKER_SRC" rev-parse -q --verify HEAD || true)"
	if [[ -n "$(git -C "$WMOS_WAYMAKER_SRC" status --porcelain --untracked-files=no)" ]]; then
		git -C "$WMOS_WAYMAKER_SRC" -c user.name=waymaker-os -c user.email=waymaker-os@localhost \
			stash push -q -m "waymaker-os: changes kept before building $target" \
			|| die "The changes in $WMOS_WAYMAKER_SRC could not be put aside"
		warn "Changes not committed in $WMOS_WAYMAKER_SRC kept in its stash (git stash list)"
	fi
	if [[ -n "$head" && "$head" != "$target" ]] \
		&& [[ -z "$(git -C "$WMOS_WAYMAKER_SRC" for-each-ref --contains "$head" refs/remotes/origin refs/tags)" ]]; then
		kept="wmos-kept-$(date +%Y%m%d%H%M%S)"
		git -C "$WMOS_WAYMAKER_SRC" branch -q "$kept" "$head"
		warn "Commits of $WMOS_WAYMAKER_SRC the remote has not kept in the branch $kept"
	fi
	if git -C "$WMOS_WAYMAKER_SRC" rev-parse -q --verify "refs/remotes/origin/$ref" >/dev/null \
		&& [[ -z "${WMOS_WAYMAKER_PIN:-}" ]]; then
		git -C "$WMOS_WAYMAKER_SRC" checkout -q -f -B "$ref" "$target"
	else
		git -C "$WMOS_WAYMAKER_SRC" checkout -q -f --detach "$target"
	fi
	[[ "$(git -C "$WMOS_WAYMAKER_SRC" rev-parse HEAD)" == "$target" ]] \
		|| die "Waymaker could not be checked out at $target"
	log "Waymaker at $(git -C "$WMOS_WAYMAKER_SRC" log -1 --format='%h %s')"
}

fetch_waymaker() {
	local ref="${WMOS_WAYMAKER_REF:-main}"
	ensure_dirs
	need_cmd git

	# If a previous sudo run left root-owned files, reclaim them when possible.
	if [[ -e "$WMOS_WAYMAKER_SRC" && ! -w "$WMOS_WAYMAKER_SRC" && "${EUID}" -ne 0 ]]; then
		die "Waymaker source at $WMOS_WAYMAKER_SRC is not writable (likely owned by root). Run: sudo chown -R \"\$USER\":\"\$USER\" \"$WMOS_VENDOR_DIR\""
	fi
	if [[ "${EUID}" -eq 0 && -e "$WMOS_WAYMAKER_SRC" ]]; then
		ensure_build_tree_owned "$WMOS_VENDOR_DIR"
	fi

	if [[ -d "$WMOS_WAYMAKER_SRC/.git" ]]; then
		log "Updating Waymaker in $WMOS_WAYMAKER_SRC (ref: ${WMOS_WAYMAKER_PIN:-$ref})"
		git -C "$WMOS_WAYMAKER_SRC" remote set-url origin "$WMOS_WAYMAKER_URL"
		# --force: tags moved on the remote are taken as they are there
		local deepen=()
		# a clone of old was shallow: a pinned commit may be under its tip
		[[ "$(git -C "$WMOS_WAYMAKER_SRC" rev-parse --is-shallow-repository)" != true ]] || deepen=(--unshallow)
		git -C "$WMOS_WAYMAKER_SRC" fetch -q --force --tags --prune "${deepen[@]}" origin \
			'+refs/heads/*:refs/remotes/origin/*' \
			|| die "Cannot fetch Waymaker from $WMOS_WAYMAKER_URL"
		waymaker_checkout "$ref"
	else
		log "Cloning Waymaker from $WMOS_WAYMAKER_URL (ref: ${WMOS_WAYMAKER_PIN:-$ref})"
		rm -rf "$WMOS_WAYMAKER_SRC"
		# the whole history: a pinned commit may not be the tip, and describe names the package
		git clone -q "$WMOS_WAYMAKER_URL" "$WMOS_WAYMAKER_SRC" || die "Cannot clone $WMOS_WAYMAKER_URL"
		waymaker_checkout "$ref"
	fi

	# Prefer SUDO_USER ownership so later non-root work is not blocked
	ensure_build_tree_owned "$WMOS_WAYMAKER_SRC"
}

# Numbered as Waymaker OS: a deploy gives the version of its repository (YYYY.MM.DD, then .1...),
# another build that of today. pacman -Syu updates from it the installed systems.
waymaker_pkgver() {
	printf '%s\n' "${WMOS_WAYMAKER_PKGVER:-$(date +%Y.%m.%d)}"
}

# Arch's filesystem package owns /usr/sbin as a symlink to bin; shipping a real
# directory there is a file conflict.
merge_sbin() {
	[[ -d "$1/usr/sbin" ]] || return 0
	mkdir -p "$1/usr/bin"
	mv "$1"/usr/sbin/* "$1/usr/bin/"
	rmdir "$1/usr/sbin"
}

# Build a local .pkg.tar.zst without makepkg (safe as root).
build_waymaker_package_destdir() {
	local arch="$1" pkgver="$2" pkgname="$3" buildroot="$4"
	local destdir pkgfile

	need_cmd tar
	need_cmd zstd
	destdir="$buildroot/pkg"
	mkdir -p "$destdir"
	if [[ "$arch" == i686 && "$(uname -m)" != i686 ]]; then
		build_waymaker_i686 "$pkgver" "$destdir" >&2 || die "Waymaker could not be built for $arch"
	else (
		cd "$WMOS_WAYMAKER_SRC"
		make clean || true
		# PREFIX at build time too: the programs keep the paths of their data
		make -j"$(nproc 2>/dev/null || echo 2)" PREFIX=/usr
		make install PREFIX=/usr DESTDIR="$destdir"
	) >&2 || return 1
	fi
	[[ -x "$destdir/usr/bin/waymaker" ]] || die "Waymaker was not built for $arch: nothing was installed in $destdir"
	merge_sbin "$destdir"
	cat >"$destdir/.PKGINFO" <<EOF
pkgname = $pkgname
pkgver = $pkgver-1
pkgdesc = Waymaker Wayland compositor and libwings toolkit (Waymaker OS)
url = https://github.com/lvitals/waymaker
builddate = $(date +%s)
packager = Waymaker OS <waymaker-os@local>
size = $(du -sb "$destdir" | awk '{print $1}')
arch = $arch
license = GPL-3.0-or-later
depend = wlroots0.20
depend = wayland
depend = libxkbcommon
depend = libinput
depend = pixman
depend = libdrm
depend = mesa
depend = seatd
depend = libsodium
depend = libxcb
EOF
	pkgfile="$WMOS_REPO_DIR/$arch/${pkgname}-${pkgver}-1-${arch}.pkg.tar.zst"
	# pacman expects member names without a leading "./"
	(cd "$destdir" && tar --zstd --owner=0 --group=0 -cf "$pkgfile" .PKGINFO -- *)
	printf '%s\n' "$pkgfile"
}

# Every package of the image belongs in /usr. $1: directory of packages
check_package_prefix() {
	local pkg list tmp f
	need_cmd bsdtar
	# Files, not pipes: GNU grep stops at the first match and breaks the pipe.
	tmp="$(mktemp -d)"
	for pkg in "$1"/*.pkg.tar.zst; do
		list="$(bsdtar -tf "$pkg")" || die "Cannot read $pkg"
		if grep -qE '^(\./)?usr/local/' <<<"$list"; then
			die "$pkg installs files in /usr/local"
		fi
		case "$pkg" in *waymaker-git*) ;; *) continue ;; esac
		# the pictures of people the installer offers are WPrefs'
		grep -qE '^(\./)?usr/share/WPrefs/faces/[a-z]+\.svg$' <<<"$list" || die "$pkg has no pictures of people"
		# The programs keep the paths of their data: WPrefs finds its icons by them.
		for f in WPrefs wdm; do
			bsdtar -xOf "$pkg" "usr/bin/$f" >"$tmp/bin" || die "$pkg has no $f"
			tr '\0' '\n' <"$tmp/bin" >"$tmp/strings"
			if grep -qaxE '/usr/local/(share/WPrefs|libexec)(/.*)?' "$tmp/strings"; then
				die "$f in $pkg was built for /usr/local"
			fi
			if [[ "$f" == WPrefs ]] && ! grep -qax '/usr/share/WPrefs' "$tmp/strings"; then
				die "WPrefs in $pkg was not built for /usr"
			fi
		done
		# The programs load the shared libwings from /usr/lib, not from the tree they were built in.
		need_cmd readelf
		bsdtar -xOf "$pkg" usr/bin/WPrefs >"$tmp/bin"
		local so runpath
		so="$(readelf -d "$tmp/bin" | sed -n 's/.*(NEEDED).*\[\(libwings\.so[^]]*\)\].*/\1/p')"
		runpath="$(readelf -d "$tmp/bin" | sed -n 's/.*(R\(UN\)\{0,1\}PATH).*\[\(.*\)\].*/\2/p')"
		if [[ -n "$so" ]]; then
			grep -qxE "(\./)?usr/lib/${so//./\\.}" <<<"$list" || die "$pkg lacks usr/lib/$so, which its programs load"
			[[ "$runpath" == /usr/lib ]] || die "WPrefs in $pkg looks for libwings in '$runpath', not /usr/lib"
		fi
	done
	rm -rf "$tmp"
}

# The database of the local repository of arch $1, of the packages there are in it now; none
# when there are none (pacman refuses a repository without its database).
index_local_repo() {
	local dir="$WMOS_REPO_DIR/$1" pkgs
	need_cmd repo-add
	rm -f "$dir"/waymaker-local.{db,files}*
	pkgs=("$dir"/*.pkg.tar.zst)
	[[ -e "${pkgs[0]}" ]] || return 0
	repo-add "$dir/waymaker-local.db.tar.zst" "${pkgs[@]}"
}

# Build Waymaker with makepkg as a non-root user when possible.
build_waymaker_package() {
	local arch="$1"
	local buildroot pkgver pkgname pkgfile user

	fetch_waymaker
	need_cmd make
	mkdir -p "$WMOS_REPO_DIR/$arch"

	pkgname="waymaker-git"
	pkgver="$(waymaker_pkgver)"
	buildroot="$WMOS_WORK_DIR/waymaker-pkg-$arch"
	rm -rf "$buildroot"
	mkdir -p "$buildroot"
	ensure_build_tree_owned "$WMOS_WORK_DIR"
	ensure_build_tree_owned "$WMOS_REPO_DIR"

	log "Building Waymaker ($arch) local package ($pkgver)"

	# makepkg refuses root. Under sudo (ISO builds) always use DESTDIR packaging.
	if [[ "$arch" == i686 && "$(uname -m)" != i686 ]]; then
		pkgfile="$(build_waymaker_package_destdir "$arch" "$pkgver" "$pkgname" "$buildroot")"
	elif [[ "${EUID}" -eq 0 ]]; then
		log "Root build detected; packaging via DESTDIR (makepkg is not used as root)"
		pkgfile="$(build_waymaker_package_destdir "$arch" "$pkgver" "$pkgname" "$buildroot")"
	elif command -v makepkg >/dev/null 2>&1; then
		cp "$WMOS_ROOT/target/PKGBUILD.waymaker-git" "$buildroot/PKGBUILD"
		mkdir -p "$buildroot/src"
		rm -rf "$buildroot/src/waymaker"
		cp -a "$WMOS_WAYMAKER_SRC" "$buildroot/src/waymaker"
		sed -i "s/^pkgver=.*/pkgver=${pkgver}/" "$buildroot/PKGBUILD"
		sed -i "s/^arch=.*/arch=('${arch}')/" "$buildroot/PKGBUILD"
		# Drop VCS pkgver() so the stamped pkgver is used as-is
		sed -i '/^pkgver()/,/^}/d' "$buildroot/PKGBUILD"

		(
			cd "$buildroot"
			makepkg -f --skipchecksums --skipinteg --nodeps
		) || warn "makepkg failed; falling back to DESTDIR packaging"

		pkgfile="$(ls -1 "$buildroot"/${pkgname}-*.pkg.tar.* 2>/dev/null | head -n1 || true)"
		if [[ -z "$pkgfile" ]]; then
			pkgfile="$(build_waymaker_package_destdir "$arch" "$pkgver" "$pkgname" "$buildroot")"
		else
			cp -f "$pkgfile" "$WMOS_REPO_DIR/$arch/"
			pkgfile="$WMOS_REPO_DIR/$arch/$(basename "$pkgfile")"
		fi
	else
		pkgfile="$(build_waymaker_package_destdir "$arch" "$pkgver" "$pkgname" "$buildroot")"
	fi

	check_package_prefix "$WMOS_REPO_DIR/$arch"
	# Drop stale builds: the whole directory is shipped in the image.
	find "$WMOS_REPO_DIR/$arch" -name "${pkgname}-*.pkg.tar.*" ! -path "$pkgfile" -delete
	index_local_repo "$arch"
	ensure_build_tree_owned "$WMOS_REPO_DIR/$arch"
	log "Local package ready: $pkgfile"
}

# What the sources of libwings are: the commit, and what was changed in it by hand.
libwings_revision() {
	git -C "$WMOS_WAYMAKER_SRC" rev-parse HEAD
	git -C "$WMOS_WAYMAKER_SRC" diff HEAD -- libwings | cksum
}

# libwings.a of the sources there are now. One made from others is not good enough: it lacks
# what they have, and its structures may not be those of the headers the installer includes.
build_libwings() {
	local dir="$WMOS_WAYMAKER_SRC/libwings" stamp="$WMOS_VENDOR_DIR/.libwings-revision" revision
	local as=()
	revision="$(libwings_revision)"
	if [[ -f "$dir/libwings.a" && "$(cat "$stamp" 2>/dev/null)" == "$revision" ]]; then
		return
	fi
	if [[ "${EUID}" -eq 0 && -n "$(wmos_build_user)" ]]; then
		ensure_build_tree_owned "$WMOS_WAYMAKER_SRC"
		as=(run_as_build_user)
	fi
	log "Building libwings (required by the graphical installer)"
	rm -f "$stamp"
	# objects of other sources, or of other headers, are not told apart by make
	"${as[@]}" make -C "$dir" clean >/dev/null
	"${as[@]}" make -C "$dir" -j"$(nproc 2>/dev/null || echo 2)" PREFIX=/usr
	printf '%s\n' "$revision" >"$stamp"
}

build_installer_binary() {
	local waymaker_inc waymaker_lib
	local as=()

	fetch_waymaker
	need_cmd make
	need_cmd cc

	waymaker_inc="$WMOS_WAYMAKER_SRC/libwings/include"
	waymaker_lib="$WMOS_WAYMAKER_SRC/libwings"
	build_libwings

	log "Building Waymaker OS graphical installer"
	if [[ "${EUID}" -eq 0 && -n "$(wmos_build_user)" ]]; then
		ensure_build_tree_owned "$WMOS_ROOT/installer"
		as=(run_as_build_user)
	fi
	"${as[@]}" make -C "$WMOS_ROOT/installer" \
		LIBWINGS_INC="$waymaker_inc" \
		LIBWINGS_LIB="$waymaker_lib" \
		clean all
}
