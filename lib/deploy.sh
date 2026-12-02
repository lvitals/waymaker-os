# Publish a release: ISO and IMG of both architectures, when main has changed since the last tag.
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

# The version of today; a second release of the same day gets .1, .2...
deploy_version() {
	local base n=0 version
	base="$(date +%Y.%m.%d)"
	version="$base"
	while git_root rev-parse -q --verify "refs/tags/$version" >/dev/null; do
		n=$((n + 1))
		version="$base.$n"
	done
	printf '%s\n' "$version"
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

# Prints the commit to release, or nothing when the last tag is already on it.
deploy_needed() {
	local main last
	main="$(deploy_check_tree)" || return 1
	last="$(last_tag_commit)"
	if [[ -n "$last" && "$last" == "$main" ]]; then
		log "Nothing to deploy: the last tag is on $WMOS_DEPLOY_BRANCH ($(git_root rev-parse --short "$main"))" >&2
		return 0
	fi
	printf '%s\n' "$main"
}

deploy_files() {
	local a
	for a in x86_64 i686; do
		printf '%s\n' "$WMOS_OUT_DIR/$(iso_name_for "$a")" "$WMOS_OUT_DIR/$(img_name_for "$a")"
	done
	printf '%s\n' "$WMOS_OUT_DIR/waymaker-os-$WMOS_VERSION-SHA256SUMS"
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
	commit="$(deploy_needed)" || return 1
	[[ -n "$commit" ]] || return 0
	# the version is that of the tag, unless one was given
	[[ "${WMOS_VERSION_GIVEN:-0}" -eq 1 ]] || WMOS_VERSION="$(deploy_version)" || return 1
	if git_root rev-parse -q --verify "refs/tags/$WMOS_VERSION" >/dev/null; then die "The tag $WMOS_VERSION exists already"; fi
	export WMOS_VERSION
	log "Deploying $WMOS_VERSION from $(git_root rev-parse --short "$commit")"
	"$WMOS_ROOT/tests/run-tests.sh" >&2 || die "The tests failed: nothing is deployed"
	# not "build ... || return": that turns errexit off inside the whole build
	for a in x86_64 i686; do
		build_iso_for_arch "$a"
		build_img_for_arch "$a"
	done
	(cd "$WMOS_OUT_DIR" && sha256sum "waymaker-os-$WMOS_VERSION-"*.{iso,img}) \
		>"$WMOS_OUT_DIR/waymaker-os-$WMOS_VERSION-SHA256SUMS"
	deploy_publish "$commit"
}
