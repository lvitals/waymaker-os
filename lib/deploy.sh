# Publish a release: ISO and IMG of both architectures, when main has changed since the last tag,
# or what the image is made of has: Waymaker, or a package of Arch Linux (32) it installs.
# SPDX-License-Identifier: GPL-3.0-or-later

# shellcheck source=common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/common.sh"

WMOS_DEPLOY_BRANCH="${WMOS_DEPLOY_BRANCH:-main}"
WMOS_DEPLOY_REMOTE="${WMOS_DEPLOY_REMOTE:-origin}"

git_root() { git -C "$WMOS_ROOT" "$@"; }

# The commit of the last tag reachable from main; nothing when there is none.
last_tag_commit() {
	local tag
	tag="$(git_root describe --tags --abbrev=0 "$WMOS_DEPLOY_REMOTE/$WMOS_DEPLOY_BRANCH" 2>/dev/null)" || return 0
	git_root rev-list -n1 "$tag"
}

# Tags named as the releases are: YYYY.MM.DD, then YYYY.MM.DD.N.
WMOS_RELEASE_TAG='^[0-9]{4}\.[0-9]{2}\.[0-9]{2}(\.[0-9]+)?$'

# The version of today after those read (one a line): YYYY.MM.DD, and a later one of the same
# day gets .1, .2... after the last one. Waymaker OS and waymaker-git are numbered so.
next_version() {
	local base n=-1 v i
	base="$(date +%Y.%m.%d)"
	while read -r v; do
		[[ "$v" =~ $WMOS_RELEASE_TAG ]] || continue
		if [[ "$v" == "$base" ]]; then i=0
		elif [[ "$v" == "$base".* ]]; then i="${v#"$base".}"
		else continue
		fi
		(( i > n )) && n=$i
	done
	if (( n < 0 )); then printf '%s\n' "$base"; else printf '%s.%s\n' "$base" "$((n + 1))"; fi
}

# The version of the release of today, after the tags of the earlier ones, also when they
# were removed.
deploy_version() {
	git_root tag -l | next_version
}

# What is built must be what is tagged: the checkout is main as it is on the remote, unchanged.
deploy_check_tree() {
	local head main
	need_cmd git
	git_root rev-parse --git-dir >/dev/null 2>&1 || die "$WMOS_ROOT is not a git repository"
	git_root fetch -q --tags "$WMOS_DEPLOY_REMOTE" "$WMOS_DEPLOY_BRANCH" \
		|| die "Cannot fetch $WMOS_DEPLOY_REMOTE: is the active account of gh (gh auth status) one that can read it? gh auth switch"
	main="$(git_root rev-parse "$WMOS_DEPLOY_REMOTE/$WMOS_DEPLOY_BRANCH")"
	head="$(git_root rev-parse HEAD)"
	[[ "$head" == "$main" ]] \
		|| die "The checkout ($(git_root rev-parse --short HEAD)) is not $WMOS_DEPLOY_REMOTE/$WMOS_DEPLOY_BRANCH ($(git_root rev-parse --short "$main")): push, or check it out"
	[[ -z "$(git_root status --porcelain)" ]] || die "There are changes not committed: commit them, or put them aside"
	printf '%s\n' "$main"
}

# --- what a release is made of ------------------------------------------------------------
#
# Each release carries a manifest (waymaker-os-<version>-MANIFEST): the commit of waymaker-os,
# the commit of Waymaker, and every package of each image with its version, as the
# repositories resolve them now. A deploy makes it again: anything different is a release.

# The pacman of the host, root in a user namespace only (nothing of the host is touched), or
# that of the builder image without one. $1: the directory with pacman.conf, its db and cache.
deploy_pacman() {
	local dir="$1"; shift
	local args=(--config "$dir/pacman.conf" --dbpath "$dir/db" --cachedir "$dir/cache"
		--logfile /dev/null --noprogressbar "$@")
	if command -v pacman >/dev/null 2>&1; then
		unshare --map-root-user pacman "${args[@]}"
	else
		need_cmd podman
		ensure_builder_image >&2
		podman run --rm -v "$dir:$dir" "$WMOS_BUILDER_IMAGE" pacman "${args[@]}"
	fi
}

# The commit of Waymaker a build takes now (a ref that is a commit is itself).
waymaker_remote_commit() {
	local out
	out="$(git ls-remote "$WMOS_WAYMAKER_URL" "refs/heads/$WMOS_WAYMAKER_REF" "refs/tags/$WMOS_WAYMAKER_REF")" \
		|| die "Cannot reach $WMOS_WAYMAKER_URL"
	out="${out%%[[:space:]]*}"
	printf '%s\n' "${out:-$WMOS_WAYMAKER_REF}"
}

# The databases of the repositories $3... for arch $2 into $1/db/sync, from the mirrors of
# $1/mirrorlist in their order: one that crawls (less than WMOS_STALL_KIB in WMOS_STALL_SECONDS,
# as the downloads of the build) or fails goes last, for this repository and the next ones.
deploy_fetch_dbs() {
	local dir="$1" arch="$2" repo url got i servers=()
	local secs="${WMOS_STALL_SECONDS:-30}" kib="${WMOS_STALL_KIB:-300}"
	shift 2
	need_cmd curl
	mkdir -p "$dir/db/sync"
	mapfile -t servers < <(sed -n 's/^[[:space:]]*Server[[:space:]]*=[[:space:]]*//p' "$dir/mirrorlist")
	(( ${#servers[@]} )) || die "No mirror for $arch"
	for repo in "$@"; do
		got=0
		for (( i = 0; i < ${#servers[@]}; i++ )); do
			url="${servers[0]//\$repo/$repo}"
			url="${url//\$arch/$arch}/$repo.db"
			if curl -fsSL --connect-timeout 15 --speed-time "$secs" --speed-limit "$((kib * 1024 / secs))" \
				-o "$dir/db/sync/$repo.db.part" "$url" 2>/dev/null; then
				mv -f "$dir/db/sync/$repo.db.part" "$dir/db/sync/$repo.db"
				got=1
				break
			fi
			warn "$url is slow or failed: the next mirror"
			servers=("${servers[@]:1}" "${servers[0]}")
		done
		(( got )) || die "No mirror gave the database $repo of $arch"
	done
	rm -f "$dir/db/sync/"*.part
}

# "name version" of every package the image of $1 installs, dependencies included, from the
# repositories as they are now; those of the profile they do not have (built here) left out.
image_package_versions() {
	local arch="$1" dir="$WMOS_WORK_DIR/deploy-$1" repos="core extra" r pkgs
	[[ "$arch" != i686 ]] || repos="core extra community"
	rm -rf "$dir" && mkdir -p "$dir/db" "$dir/cache"
	if [[ "$arch" == i686 ]]; then
		rank_mirrors_i686 >&2
		sed 's|$|/$arch/$repo|; s|^|Server = |' "$WMOS_WORK_DIR/mirrors-i686" >"$dir/mirrorlist"
	else
		rank_mirrors >&2
		grep '^Server' "$WMOS_MIRRORLIST" >"$dir/mirrorlist"
	fi
	{
		printf '[options]\nArchitecture = %s\nSigLevel = Never\n' "$arch"
		for r in $repos; do printf '[%s]\nInclude = %s/mirrorlist\n' "$r" "$dir"; done
	} >"$dir/pacman.conf"
	deploy_fetch_dbs "$dir" "$arch" $repos
	# the packages and groups of the profile the repositories have
	mapfile -t pkgs < <(grep -Fxf <({ deploy_pacman "$dir" -Slq; deploy_pacman "$dir" -Sgq; } 2>/dev/null) \
		<(grep -vE '^[[:space:]]*(#|$)' "$WMOS_ROOT/profile/packages.$arch" | tr -d '[:blank:]'))
	(( ${#pkgs[@]} )) || die "None of the packages of $arch is in its repositories"
	deploy_pacman "$dir" -Sp --noconfirm --print-format '%n %v' "${pkgs[@]}" 2>/dev/null | sort -u \
		|| die "The packages of $arch could not be resolved"
	rm -rf "$dir"
}

# The manifest of a release of commit $1 made now.
deploy_manifest() {
	local a
	printf 'waymaker-os %s\n' "$1"
	printf 'waymaker %s\n' "$(waymaker_remote_commit)"
	for a in x86_64 i686; do
		image_package_versions "$a" | sed "s/^/$a /"
	done
}

# The manifest of the last release, nothing when there is none or it has none.
last_release_manifest() {
	local tag
	tag="$(gh release view --json tagName -q .tagName 2>/dev/null)" || return 0
	[[ -n "$tag" ]] || return 0
	gh release download "$tag" -p "waymaker-os-$tag-MANIFEST" -O - 2>/dev/null || true
}

# What changed between two manifests, one line each: "<what> <old> -> <new>".
manifest_changes() {
	awk '
		{ key = $1 == "waymaker" || $1 == "waymaker-os" ? $1 : $1 " " $2; val = $NF }
		NR == FNR { old[key] = val; next }
		{ seen[key] = 1; if (!(key in old)) print key, "(new)", val; else if (old[key] != val) print key, old[key], "->", val }
		END { for (k in old) if (!(k in seen)) print k, old[k], "(removed)" }
	' "$1" "$2"
}

# Prints the commit to release, or nothing when the last release has it and is made of the same.
# The manifest of the release is left in $WMOS_WORK_DIR/deploy-manifest.
deploy_needed() {
	local main last manifest="$WMOS_WORK_DIR/deploy-manifest" old="$WMOS_WORK_DIR/deploy-manifest.last" n
	main="$(deploy_check_tree)" || return 1
	mkdir -p "$WMOS_WORK_DIR"
	# the mirrors ranked again, as they are now: the databases here and the packages of the
	# build come from them
	WMOS_REFRESH_MIRRORS=1 rank_mirrors >&2
	WMOS_REFRESH_MIRRORS=1 rank_mirrors_i686 >&2
	log "Resolving what the images are made of" >&2
	deploy_manifest "$main" >"$manifest"
	last="$(last_tag_commit)"
	if [[ -z "$last" || "$last" != "$main" ]]; then
		log "$WMOS_DEPLOY_BRANCH has commits after the last release" >&2
		printf '%s\n' "$main"
		return 0
	fi
	last_release_manifest >"$old"
	if [[ ! -s "$old" ]]; then
		log "The last release does not say what it is made of: released again" >&2
		printf '%s\n' "$main"
		return 0
	fi
	n="$(manifest_changes "$old" "$manifest" | wc -l)"
	if (( n == 0 )); then
		log "Nothing to deploy: the last release is $WMOS_DEPLOY_BRANCH ($(git_root rev-parse --short "$main")), Waymaker and the packages as they are now" >&2
		return 0
	fi
	log "Changed since the last release ($n):" >&2
	manifest_changes "$old" "$manifest" | sort | head -n 20 | sed 's/^/[waymaker-os]   /' >&2
	(( n <= 20 )) || log "  ... and $((n - 20)) more" >&2
	printf '%s\n' "$main"
}

deploy_files() {
	local a
	for a in x86_64 i686; do
		printf '%s\n' "$WMOS_OUT_DIR/$(iso_name_for "$a")" "$WMOS_OUT_DIR/$(img_name_for "$a")"
	done
	printf '%s\n' "$WMOS_OUT_DIR/waymaker-os-$WMOS_VERSION-SHA256SUMS"
	printf '%s\n' "$WMOS_OUT_DIR/waymaker-os-$WMOS_VERSION-MANIFEST"
}

# The release is made as a draft with its files, and published last: the tag (which tells the
# next deploy that this commit is out) exists only when everything is there.
deploy_publish() {
	local commit="$1" files=() f notes
	need_cmd gh
	mapfile -t files < <(deploy_files)
	for f in "${files[@]}"; do [[ -s "$f" ]] || die "Missing $f"; done
	# a draft left by a deploy that failed
	if gh release view "$WMOS_VERSION" --json isDraft -q .isDraft 2>/dev/null | grep -qx true; then
		gh release delete "$WMOS_VERSION" --yes >/dev/null
	fi
	notes="Waymaker OS $WMOS_VERSION ($(git_root rev-parse --short "$commit")): x86_64 and i686, ISO and USB image.
Check the files with: sha256sum -c waymaker-os-$WMOS_VERSION-SHA256SUMS"
	log "Uploading the release $WMOS_VERSION"
	gh release create "$WMOS_VERSION" "${files[@]}" --draft --target "$commit" \
		--title "Waymaker OS $WMOS_VERSION" --notes "$notes" >/dev/null || die "The release could not be made"
	gh release edit "$WMOS_VERSION" --draft=false >/dev/null || die "The release $WMOS_VERSION stays a draft: publish it on GitHub"
	git_root fetch -q --tags "$WMOS_DEPLOY_REMOTE" || true
	log "Released: $(gh release view "$WMOS_VERSION" --json url -q .url)"
	deploy_prune "$WMOS_VERSION"
}

# Only the release just published stays: the others are deleted with their tags, on GitHub
# and here, and so are the tags named as releases that have none. The new one is out
# already, so what cannot be deleted is only reported.
deploy_prune() {
	local keep="$1" tag releases
	releases="$(gh release list --limit 1000 --json tagName -q '.[].tagName')" \
		|| { warn "The releases could not be listed: the earlier ones stay"; return 0; }
	while read -r tag; do
		[[ -n "$tag" && "$tag" != "$keep" ]] || continue
		log "Removing the release $tag"
		gh release delete "$tag" --yes --cleanup-tag >/dev/null || warn "The release $tag could not be removed"
	done <<<"$releases"
	while read -r tag; do
		[[ "$tag" != "$keep" ]] || continue
		git_root push -q "$WMOS_DEPLOY_REMOTE" ":refs/tags/$tag" || warn "The tag $tag could not be removed from $WMOS_DEPLOY_REMOTE"
	done < <(git_root ls-remote --tags --refs "$WMOS_DEPLOY_REMOTE" | sed 's|.*refs/tags/||' | grep -E "$WMOS_RELEASE_TAG")
	while read -r tag; do
		[[ "$tag" != "$keep" ]] || continue
		git_root tag -d "$tag" >/dev/null
	done < <(git_root tag -l | grep -E "$WMOS_RELEASE_TAG")
}

# The account gh uses must be able to publish here. Not "gh auth status": it fails when any
# other account it knows has an expired token, the one in use being fine.
deploy_check_gh() {
	local who can
	need_cmd gh
	who="$(cd "$WMOS_ROOT" && gh api user -q .login 2>/dev/null)" \
		|| die "The active account of gh ($(gh auth status --active 2>&1 | sed -n 's/.*account \([^ ]*\).*/\1/p' | head -n1)) cannot reach GitHub (expired token?): gh auth switch to another, or gh auth login"
	can="$(cd "$WMOS_ROOT" && gh repo view --json viewerPermission -q .viewerPermission 2>/dev/null)" || can=""
	[[ "$can" =~ ^(ADMIN|MAINTAIN|WRITE)$ ]] \
		|| die "The account $who of gh cannot publish releases in this repository (${can:-no access}): gh auth switch"
	log "Publishing as $who"
}

deploy() {
	local commit a
	# the account first: git reaches GitHub through it too
	deploy_check_gh || return 1
	# the images and the repository of the installed systems have the same waymaker-git
	waymaker_check_gh
	commit="$(deploy_needed)" || return 1
	[[ -n "$commit" ]] || return 0
	# the version is that of the tag, unless one was given
	[[ "${WMOS_VERSION_GIVEN:-0}" -eq 1 ]] || WMOS_VERSION="$(deploy_version)" || return 1
	if git_root rev-parse -q --verify "refs/tags/$WMOS_VERSION" >/dev/null; then die "The tag $WMOS_VERSION exists already"; fi
	export WMOS_VERSION
	log "Deploying $WMOS_VERSION from $(git_root rev-parse --short "$commit")"
	"$WMOS_ROOT/tests/run-tests.sh" >&2 || die "The tests failed: nothing is deployed"
	# Waymaker as the manifest says, whatever was pushed since
	WMOS_WAYMAKER_PIN="$(sed -n 's/^waymaker //p' "$WMOS_WORK_DIR/deploy-manifest")"
	WMOS_WAYMAKER_PKGVER="$(waymaker_deploy_version "$WMOS_WAYMAKER_PIN")"
	export WMOS_WAYMAKER_PIN WMOS_WAYMAKER_PKGVER
	# not "build ... || return": that turns errexit off inside the whole build
	for a in x86_64 i686; do
		build_iso_for_arch "$a"
		build_img_for_arch "$a"
	done
	# what was built is what the manifest says
	[[ "$(git -C "$WMOS_WAYMAKER_SRC" rev-parse HEAD 2>/dev/null)" == "$WMOS_WAYMAKER_PIN" ]] \
		|| die "Waymaker was built from $(git -C "$WMOS_WAYMAKER_SRC" rev-parse --short HEAD 2>/dev/null), not $WMOS_WAYMAKER_PIN: nothing is deployed"
	(cd "$WMOS_OUT_DIR" && sha256sum "waymaker-os-$WMOS_VERSION-"*.{iso,img}) \
		>"$WMOS_OUT_DIR/waymaker-os-$WMOS_VERSION-SHA256SUMS"
	# what it is made of: the next deploy compares with it
	cp "$WMOS_WORK_DIR/deploy-manifest" "$WMOS_OUT_DIR/waymaker-os-$WMOS_VERSION-MANIFEST"
	deploy_publish "$commit"
	waymaker_publish "$WMOS_WAYMAKER_PIN" x86_64 i686
}
