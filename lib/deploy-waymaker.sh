# Publish the pacman repository of Waymaker OS (waymaker-git, and on i686 what it is built on)
# in a release of Waymaker's own repository on GitHub, one per architecture (tag repo-<arch>):
# the installed systems have it in their pacman.conf, and pacman -Syu updates them from it.
#
#   [waymaker]
#   Server = https://github.com/lvitals/waymaker/releases/download/repo-$arch
#
# The release holds only the last deploy: its packages, waymaker.db and waymaker.files. pacman
# checks each package against the SHA-256 the database has of it.
# SPDX-License-Identifier: GPL-3.0-or-later

# shellcheck source=common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/common.sh"

WMOS_WAYMAKER_REPO_NAME=waymaker

# owner/name of Waymaker on GitHub, from its URL
waymaker_github_repo() {
	local r="${WMOS_WAYMAKER_URL#https://github.com/}"
	r="${r%.git}"
	[[ "$r" =~ ^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$ ]] || die "Waymaker is not on GitHub: $WMOS_WAYMAKER_URL"
	printf '%s\n' "$r"
}

waymaker_release_tag() { printf 'repo-%s\n' "$1"; }

# The commit the release of arch $1 was made of; nothing when there is none.
waymaker_published_commit() {
	gh api "repos/$(waymaker_github_repo)/git/ref/tags/$(waymaker_release_tag "$1")" -q .object.sha 2>/dev/null || true
}

# The files of the release of arch $1; nothing when there is none (not an error: the first
# deploy makes it).
waymaker_published_files() {
	gh release view "$(waymaker_release_tag "$1")" -R "$(waymaker_github_repo)" --json assets -q '.assets[].name' 2>/dev/null || true
}

# The version of waymaker-git in the release of arch $1; nothing when there is none.
waymaker_published_version() {
	local f
	while read -r f; do
		if [[ "$f" =~ ^waymaker-git-(.+)-[0-9]+-$1\.pkg\.tar\.zst$ ]]; then
			printf '%s\n' "${BASH_REMATCH[1]}"
			return
		fi
	done < <(waymaker_published_files "$1")
}

# The version waymaker-git of commit $1 gets: that of the releases when they are of it already,
# else the next of the day after theirs (as the releases of Waymaker OS: YYYY.MM.DD, then .1...).
waymaker_deploy_version() {
	local commit="$1" a v same=1 versions=()
	for a in x86_64 i686; do
		v="$(waymaker_published_version "$a")"
		[[ -z "$v" ]] || versions+=("$v")
		[[ -n "$v" && "$(waymaker_published_commit "$a")" == "$commit" ]] || same=0
	done
	if (( same )) && [[ "${versions[0]}" == "${versions[1]}" ]]; then
		printf '%s\n' "${versions[0]}"
		return
	fi
	printf '%s\n' "${versions[@]}" | next_version
}

# The account gh uses must be able to publish releases of Waymaker.
waymaker_check_gh() {
	local repo can
	need_cmd gh
	repo="$(waymaker_github_repo)"
	can="$(gh repo view "$repo" --json viewerPermission -q .viewerPermission 2>/dev/null)" || can=""
	[[ "$can" =~ ^(ADMIN|MAINTAIN|WRITE)$ ]] \
		|| die "The active account of gh cannot publish releases in $repo (${can:-no access}): gh auth switch"
}

# The name a file of the release has: GitHub turns what is not [A-Za-z0-9._-] into dots
# (the ":" of an epoch), and pacman asks for the name the database has.
release_file_name() { printf '%s\n' "$1" | tr -c 'A-Za-z0-9._\n-' '.'; }

# The packages of the repository of arch $1 (waymaker-git and, on i686, what it is built on),
# as the release names them, sorted.
waymaker_local_packages() {
	local f
	for f in "$WMOS_REPO_DIR/$1"/*.pkg.tar.zst; do
		[[ ! -e "$f" ]] || release_file_name "$(basename "$f")"
	done | sort
}

waymaker_published_packages() {
	local f
	while read -r f; do
		[[ "$f" != *.pkg.tar.* ]] || printf '%s\n' "$f"
	done < <(waymaker_published_files "$1") | sort
}

# The packages of the local repository of arch $1 (Waymaker at commit $2) as the repository of
# the release. What pacman reads is never missing: the packages go up first, then the database
# that names them, and only then the packages of before go.
waymaker_publish_arch() {
	local arch="$1" commit="$2" repo tag dir f name names=() notes
	repo="$(waymaker_github_repo)"
	tag="$(waymaker_release_tag "$arch")"
	dir="$WMOS_WORK_DIR/waymaker-release-$arch"
	need_cmd repo-add
	rm -rf "$dir" && mkdir -p "$dir"
	for f in "$WMOS_REPO_DIR/$arch"/*.pkg.tar.zst; do
		[[ -e "$f" ]] || continue
		name="$(release_file_name "$(basename "$f")")"
		cp "$f" "$dir/$name"
		names+=("$name")
	done
	printf '%s\n' "${names[@]}" | grep -q "^waymaker-git-$WMOS_WAYMAKER_PKGVER-" \
		|| die "No waymaker-git $WMOS_WAYMAKER_PKGVER in $WMOS_REPO_DIR/$arch"
	(cd "$dir" && repo-add -q "$WMOS_WAYMAKER_REPO_NAME.db.tar.gz" "${names[@]}" >/dev/null) \
		|| die "The database of $arch could not be made"
	# a release has no links: the names pacman asks for are copies
	for f in db files; do
		cp --remove-destination "$dir/$WMOS_WAYMAKER_REPO_NAME.$f.tar.gz" "$dir/$WMOS_WAYMAKER_REPO_NAME.$f"
	done
	notes="waymaker-git $WMOS_WAYMAKER_PKGVER, Waymaker at $commit.
The pacman repository of Waymaker OS ($arch). In /etc/pacman.conf, before [core]:

[$WMOS_WAYMAKER_REPO_NAME]
SigLevel = Optional TrustAll
Server = https://github.com/$repo/releases/download/repo-\$arch"
	if ! gh release view "$tag" -R "$repo" >/dev/null 2>&1; then
		log "Creating the release $tag of $repo"
		gh release create "$tag" -R "$repo" --target "$commit" --latest=false \
			--title "Waymaker OS repository ($arch)" --notes "$notes" \
			"${names[@]/#/$dir/}" "$dir/$WMOS_WAYMAKER_REPO_NAME".{db,files}{,.tar.gz} >/dev/null \
			|| die "The release $tag of $repo could not be made"
	else
		log "Updating the release $tag of $repo"
		gh release upload "$tag" -R "$repo" --clobber "${names[@]/#/$dir/}" >/dev/null \
			|| die "The packages of $arch could not be uploaded: the release still has those of before"
		gh release upload "$tag" -R "$repo" --clobber "$dir/$WMOS_WAYMAKER_REPO_NAME".{db,files}{,.tar.gz} >/dev/null \
			|| die "The database of $arch could not be uploaded: the release still has the one of before"
		while read -r f; do
			[[ -n "$f" ]] || continue
			printf '%s\n' "${names[@]}" | grep -qxF "$f" && continue
			gh release delete-asset "$tag" "$f" -R "$repo" --yes >/dev/null || warn "$f could not be removed from $tag"
		done < <(waymaker_published_packages "$arch")
		# the tag is moved, not made again: no history of it is kept
		gh api -X PATCH "repos/$repo/git/refs/tags/$tag" -f sha="$commit" -F force=true >/dev/null \
			|| die "The tag $tag could not be moved to $commit"
		gh release edit "$tag" -R "$repo" --notes "$notes" >/dev/null || warn "The notes of $tag were not updated"
	fi
	rm -rf "$dir"
	log "Published waymaker-git $WMOS_WAYMAKER_PKGVER ($arch): https://github.com/$repo/releases/tag/$tag"
}

# Publish the local repositories of arches $2... (built from Waymaker at commit $1, with
# waymaker-git WMOS_WAYMAKER_PKGVER); a release that has the same packages is left as it is.
waymaker_publish() {
	local commit="$1" a
	shift
	for a in "$@"; do
		if [[ "$(waymaker_published_commit "$a")" == "$commit" \
			&& "$(waymaker_published_packages "$a")" == "$(waymaker_local_packages "$a")" ]]; then
			log "The release $(waymaker_release_tag "$a") has these packages already"
			continue
		fi
		waymaker_publish_arch "$a" "$commit"
	done
}

# --deploy-waymaker: build the repository of arches $@ (waymaker-git of the commit the remote
# has now, and on i686 what it is built on) and publish it where it changed.
deploy_waymaker() {
	local commit a
	waymaker_check_gh
	commit="${WMOS_WAYMAKER_PIN:-$(waymaker_remote_commit)}"
	[[ "$commit" =~ ^[0-9a-f]{40}$ ]] || die "Waymaker has no commit $commit"
	WMOS_WAYMAKER_PIN="$commit"
	WMOS_WAYMAKER_PKGVER="$(waymaker_deploy_version "$commit")"
	export WMOS_WAYMAKER_PIN WMOS_WAYMAKER_PKGVER
	log "Deploying waymaker-git $WMOS_WAYMAKER_PKGVER (${commit:0:7}) for $*"
	for a in "$@"; do
		if [[ "$a" == i686 && "$(uname -m)" != i686 ]]; then
			need_cmd podman
			rank_mirrors_i686
			build_i686_dependencies
		fi
		build_waymaker_package "$a"
	done
	[[ "$(git -C "$WMOS_WAYMAKER_SRC" rev-parse HEAD)" == "$commit" ]] \
		|| die "Waymaker was built from $(git -C "$WMOS_WAYMAKER_SRC" rev-parse --short HEAD), not ${commit:0:7}: nothing is published"
	waymaker_publish "$commit" "$@"
}
