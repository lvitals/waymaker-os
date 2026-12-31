#!/usr/bin/env bash
# Unit / smoke tests for Waymaker OS tooling (no root, no full ISO).
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

pass=0
fail=0

run() {
	local name="$1"
	shift
	printf 'TEST: %s ... ' "$name"
	if "$@" >/tmp/wmos-test-out.txt 2>/tmp/wmos-test-err.txt; then
		echo OK
		pass=$((pass + 1))
	else
		echo FAIL
		sed -n '1,40p' /tmp/wmos-test-err.txt >&2 || true
		fail=$((fail + 1))
	fi
}

run help_text "$ROOT/waymaker-os.sh" --help
run normalize_arch bash -c 'source lib/common.sh; [[ $(normalize_arch 64) == x86_64 ]]'
run normalize_arch32 bash -c 'source lib/common.sh; [[ $(normalize_arch 32) == i686 ]]'
run arch_list_all bash -c 'source lib/common.sh; [[ $(arch_list all | wc -l) -eq 2 ]]'
run locales_en test -f installer/locales/en.txt
run locales_pt test -f installer/locales/pt_BR.txt
run packages_64 test -f profile/packages.x86_64
run packages_32 test -f profile/packages.i686
# the installer in Japanese needs its letters on the live medium
run packages_japanese bash -c 'grep -qx otf-ipafont profile/packages.x86_64 && grep -qx otf-ipafont profile/packages.i686'
# releng's scripts are copied: their modes too (.zlogin runs .automated_script.sh)
run releng_permissions bash -c 'for f in /root/.automated_script.sh /usr/local/bin/livecd-sound; do grep -qF "[\"$f\"]=\"0:0:755\"" lib/build-iso.sh || exit 1; done'
run i686_libxml2_legacy bash -c 'grep -qx libxml2-legacy profile/packages.i686 && grep -q "PKGS+=(libxml2-legacy)" installer/scripts/wmos-install.sh'
# and the system installed in Japanese: the lines of the fonts, run as they are
run install_japanese_font bash -c '
  code="$(sed -n "/^case \"\$FONTS\" in/,/otf-ipafont/p" installer/scripts/wmos-install.sh)"
  fonts() { local LOCALE="$1" FONTS="$2" PKGS=(); eval "$code"; echo "${PKGS[*]}"; }
  [[ "$(fonts ja_JP.UTF-8 basic)" == otf-ipafont && "$(fonts ja_JP.UTF-8 emoji)" == "noto-fonts-emoji otf-ipafont" ]] &&
    [[ "$(fonts ja_JP.UTF-8 all)" == "noto-fonts-emoji noto-fonts-cjk" && -z "$(fonts pt_BR.UTF-8 basic)" ]]
'
# "Advanced..." in the Network Settings is disabled without the connection editor
run install_connection_editor grep -qE '^\s*networkmanager\) PKGS\+=\(.*\bnm-connection-editor\b' installer/scripts/wmos-install.sh
run packages_connection_editor bash -c 'grep -qx nm-connection-editor profile/packages.x86_64 && grep -qx nm-connection-editor profile/packages.i686'
run target_pkgs test -f target/packages.waymaker
# without it nothing starts Waymaker's portals: no file chooser, no screen shared in the browsers
run packages_portal bash -c 'for f in target/packages.waymaker profile/packages.x86_64 profile/packages.i686; do grep -qx xdg-desktop-portal "$f" || exit 1; done'
# without it wmfiles shows no drives
run packages_udisks2 bash -c 'for f in target/packages.waymaker profile/packages.x86_64 profile/packages.i686; do grep -qx udisks2 "$f" || exit 1; done'
# without it the sound test of WPrefs plays nothing
run packages_sound_theme bash -c 'for f in target/packages.waymaker profile/packages.x86_64 profile/packages.i686; do grep -qx sound-theme-freedesktop "$f" || exit 1; done'
chmod +x waymaker-os.sh tests/run-tests.sh installer/scripts/*.sh qemu/run-qemu.sh \
	profile/airootfs/usr/bin/* 2>/dev/null || true
run install_script test -x installer/scripts/wmos-install.sh
run install_help installer/scripts/wmos-install.sh --help
run config_defaults bash -c '
  python3 - <<PY
import re, pathlib
c = pathlib.Path("installer/src/config.c").read_text()
assert "linux-lts" in c
assert "waymaker" in c
assert "swap_zram" in c
print("ok")
PY
'
run no_de_choice bash -c '
  ! grep -Eiq "gnome|plasma|xfce|desktop environment selection" installer/src/pages.c
  grep -q "\"desktop\", \"waymaker\"" installer/src/config.c
'
# Every language has the texts of en.txt, no others, each as short as the installer keeps (VAL_LEN)
run i18n_keys bash -c '
  keys() { sed -n "/^#/d; s/=.*//p" "$1" | sort; }
  for f in installer/locales/*.txt; do
    diff <(keys installer/locales/en.txt) <(keys "$f") >&2 || { echo "$f" >&2; exit 1; }
    LC_ALL=C awk "!/^#/ && /=/ { n = length(\$0) - index(\$0, \"=\"); if (n < 1 || n > 255) { print FILENAME \": \" \$0; bad = 1 } }
      END { exit bad }" "$f" >&2 || exit 1
  done
'

# No mirror is written in the code: they come from the official lists.
run mirrors_not_fixed bash -c '! grep -rnE "WMOS_ARCH32_MIRROR\b|FALLBACK_MIRRORS|https://[a-z0-9.]*mirror[a-z0-9.-]*/" lib waymaker-os.sh installer/scripts'

run no_root_required bash -c '! grep -rnE "need_root|re-run with sudo" lib waymaker-os.sh'
run iso_backend_podman bash -c 'source lib/build-iso.sh; podman() { :; }; [[ $(WMOS_ISO_BACKEND=podman iso_backend) == podman ]]'
run iso_backend_invalid bash -c 'source lib/build-iso.sh; ! (WMOS_ISO_BACKEND=bogus iso_backend)'

run mirror_country bash -c 'source lib/build-iso.sh; unset WMOS_MIRROR_COUNTRY
  [[ $(LC_ALL=pt_BR.UTF-8 mirror_country) == BR && -z $(LC_ALL=C mirror_country) ]]'
run mirror_fallback bash -c 'export WMOS_WORK_DIR; WMOS_WORK_DIR="$(mktemp -d)"; trap "rm -rf $WMOS_WORK_DIR" EXIT
  source lib/build-iso.sh; rank_with_reflector() { return 1; }; rank_with_rankmirrors() { echo "Server = x"; }
  rank_mirrors; grep -q "Server = x" "$WMOS_MIRRORLIST"'
# Without --version, QEMU boots the newest ISO already built, even after midnight.
run qemu_latest_iso bash -c 'export WMOS_OUT_DIR; WMOS_OUT_DIR="$(mktemp -d)"; trap "rm -rf $WMOS_OUT_DIR" EXIT
  source lib/common.sh
  touch "$WMOS_OUT_DIR"/waymaker-os-{2026.11.30,2026.12.01,2026.12.01.1}-i686.iso "$WMOS_OUT_DIR"/waymaker-os-2026.12.03-x86_64.iso
  WMOS_VERSION=2026.12.02 WMOS_PICK_LATEST_ISO=1; select_iso i686
  [[ $ISO == */waymaker-os-2026.12.01.1-i686.iso && $WMOS_VERSION == 2026.12.01.1 ]] || exit 1
  WMOS_VERSION=2026.12.02 WMOS_PICK_LATEST_ISO=0; ! (select_iso i686) 2>/dev/null'
# Read-only leftovers must not break the smoke boot, and a kernel that cannot be
# extracted must fail it instead of booting a stale one.
run smoke_stale_kernel bash -c 'export WMOS_WORK_DIR; WMOS_WORK_DIR="$(mktemp -d)"; trap "rm -rf $WMOS_WORK_DIR" EXIT
  export WMOS_OUT_DIR="$WMOS_WORK_DIR"; source lib/qemu.sh
  need_cmd() { :; }; prepare_qemu_disk() { echo disk; }; qemu_bin_for_arch() { echo fakeqemu; }
  fakeqemu() { echo "waymaker-live login:"; exec sleep 20; }
  old="$WMOS_WORK_DIR/smoke-boot-x86_64/waymaker/boot"; mkdir -p "$old"; echo stale >"$old/k"; chmod 555 "$old"
  touch "$WMOS_OUT_DIR/$(iso_name_for x86_64)"
  bsdtar() { echo new; }; qemu_smoke_boot x86_64 || exit 1
  [[ $(cat "$WMOS_WORK_DIR/smoke-boot-x86_64/vmlinuz-linux") == new ]] || exit 1
  bsdtar() { return 1; }; ! (qemu_smoke_boot x86_64 || exit 1)'
run build_lock bash -c '
  export WMOS_WORK_DIR; WMOS_WORK_DIR="$(mktemp -d)"; trap "rm -rf $WMOS_WORK_DIR" EXIT
  source lib/common.sh; lock_build
  ! (exec 9>&-; lock_build)
'

# The backend refuses what would break an install before touching a disk.
cfg_check() { printf '%s' "$1" >/tmp/wmos-cfg-check.json; installer/scripts/wmos-install.sh --check --config /tmp/wmos-cfg-check.json; }
export -f cfg_check
export U='"users":[{"login":"ana","name":"Ana Maria","face":"astronaut","admin":true,"password":"abcd"}]'
run config_ok bash -c 'cfg_check "{$U}"'
run config_no_users bash -c '! cfg_check "{}" && ! cfg_check "{\"users\":[]}" && ! cfg_check "{\"users\":\"ana\"}"'
run config_bad_value bash -c '! cfg_check "{$U,\"filesystem\":\"ntfs; rm\"}"'
# every user is checked before a disk is touched; what is refused says why
users_refused() {
	local r=0 users want out
	while IFS='|' read -r want users; do
		out="$(cfg_check "{\"users\":[$users]}" 2>&1)" && { echo "accepted: $users" >&2; r=1; }
		grep -q "$want" <<<"$out" || { echo "$users: $out" >&2; r=1; }
	done <<'EOF'
Invalid login|{"login":"root","admin":true,"password":"abcd"}
Invalid login|{"login":"Ana","admin":true,"password":"abcd"}
Invalid login|{"login":"a;reboot","admin":true,"password":"abcd"}
Invalid login|{"login":"","admin":true,"password":"abcd"}
Two users|{"login":"ana","admin":true,"password":"abcd"},{"login":"ana","password":"abcd"}
no password|{"login":"ana","admin":true}
Invalid full name|{"login":"ana","name":"a:b","admin":true,"password":"abcd"}
Invalid full name|{"login":"ana","name":"a\nb","admin":true,"password":"abcd"}
Invalid picture|{"login":"ana","face":"../x","admin":true,"password":"abcd"}
administrator|{"login":"ana","admin":false,"password":"abcd"}
EOF
	return $r
}
export -f users_refused
run users_refused bash -c users_refused
run users_later bash -c 'cfg_check "{\"users\":[{\"login\":\"ana\",\"admin\":true,\"password_at_first_login\":true}]}"'
run users_later_root bash -c '! cfg_check "{\"root_mode\":\"same\",\"users\":[{\"login\":\"ana\",\"admin\":true,\"password_at_first_login\":true}]}"'
run users_autologin bash -c 'cfg_check "{\"autologin\":\"ana\",$U}" && ! cfg_check "{\"autologin\":\"bia\",$U}"
	! cfg_check "{\"autologin\":\"ana\",\"users\":[{\"login\":\"ana\",\"admin\":true,\"password_at_first_login\":true}]}"'
run faces grep -q '"/usr/share/WPrefs/faces"' installer/src/faces.c
run installer_icon python3 -c 'import xml.dom.minidom as m; m.parse("installer/data/waymaker-os-installer.svg")'
run i686_pkgbuilds bash -c 'for p in wlroots0.20 libdisplay-info libsodium zeromq fontconfig lua; do bash -n target/i686/$p/PKGBUILD || exit 1; done
	source lib/build-i686.sh; [[ " ${WMOS_I686_PACKAGES[*]} " == *" libsodium "* ]]'

# The paths compiled in must be those of the package (WPrefs finds its icons by them).
run build_prefix bash -c 'for f in lib/build-waymaker.sh lib/build-i686.sh target/PKGBUILD.waymaker-git; do
	grep -Eq "make .*-j.* PREFIX=/usr" "$f" || exit 1; done'
run reboot_guard grep -q "may_reboot() && fork" installer/src/app.c
run install_guard grep -q "d /run/archiso" installer/scripts/wmos-install.sh

# Nothing of Waymaker OS is installed in /usr/local (the builder container's wrapper is not part of it).
run live_prefix bash -c '! grep -rnE "/usr/local/(bin/(wmos|waymaker)|share/waymaker)" lib installer/src installer/scripts installer/data profile
	[[ ! -e profile/airootfs/usr/local && -f profile/airootfs/usr/bin/waymaker-os-autostart ]]'

# The live session waits for the driver of the graphics card: on the firmware's framebuffer
# Waymaker quits when the driver comes. The functions are run as they are in the script.
run live_gpu_wait bash -c '
	set -euo pipefail
	eval "$(sed -n "/^gpus_starting() {/,/^}/p; /^wait_for_gpu() {/,/^}/p" profile/airootfs/usr/bin/waymaker-os-autostart)"
	d="$(mktemp -d)"; a="$d/a" b="$d/b"
	udevadm() { :; }
	mkdir -p "$a/net/driver" "$a/gpu" "$a/vm/driver" "$a/vm/virtio0/drm/card1" "$b/dead/driver"
	echo 0x020000 >"$a/net/class"
	for c in "$a/gpu" "$a/vm" "$b/dead"; do echo 0x030000 >"$c/class"; done
	export WMOS_PCI_DIR="$a" WMOS_GPU_TRIES=20
	[[ -z "$(gpus_starting)" ]]			# no driver: nothing to wait for
	mkdir "$a/gpu/driver"
	[[ "$(gpus_starting)" == gpu ]]			# taken, no card yet
	(sleep 0.5; mkdir -p "$a/gpu/drm/card1") &
	wait_for_gpu 2>"$d/err"
	[[ -d "$a/gpu/drm/card1" && ! -s "$d/err" ]]
	WMOS_PCI_DIR="$b" WMOS_GPU_TRIES=2
	wait_for_gpu 2>"$d/err"				# never comes: goes on, and says so
	grep -q "no display from: dead" "$d/err"
	tail -n 3 profile/airootfs/usr/bin/waymaker-os-autostart | grep -qx wait_for_gpu
'

# Self-contained: only this tree, the package repositories and git.
run self_contained bash -c '! grep -rnE "/home/[a-z]+/workspaces|(ROOT\}?|\.\.)/\.\./?(waymaker|wmaker|archinstall)" \
	--include="*" lib installer/src installer/scripts installer/Makefile target qemu profile waymaker-os.sh
	! grep -nE "(grep|cp|-v).* /etc/pacman.d/mirrorlist" lib/mirrors.sh'

# wmos-probe: the graphics cards, the network, the programs (no libwings)
run build_probe make -s -C installer wmos-probe

# vendor:device:driver, arch, choice -> packages
gfx_is() {
	local d n=0 c arch="$1" choice="$2" cards="$3" want="$4" got
	d="$(mktemp -d)"; mkdir "$d/pci" "$d/drv"
	for c in $cards; do
		IFS=: read -r v i drv <<<"$c"; n=$((n + 1)); mkdir "$d/pci/$n" "$d/drv/$drv" 2>/dev/null || true
		echo 0x030000 >"$d/pci/$n/class"; echo "0x$v" >"$d/pci/$n/vendor"; echo "0x$i" >"$d/pci/$n/device"
		ln -s "$d/drv/$drv" "$d/pci/$n/driver"
	done
	got="$(WMOS_ARCH="$arch" WMOS_PCI_DIR="$d/pci" installer/wmos-probe gfx packages "$choice" linux-lts | paste -sd' ')" || got=refused
	rm -rf "$d"
	[[ "$got" == "$want" ]] || { echo "$*: got '$got'" >&2; return 1; }
}
gfx_table() {
	local h="vulkan-intel intel-media-driver" q="libvpl vpl-gpu-rt" o=libva-intel-driver r=0
	gfx_is x86_64 auto "8086:5916:i915 10de:134d:nouveau" "mesa $h vulkan-nouveau" || r=1	# Kaby Lake + 940MX
	gfx_is x86_64 auto 8086:27a2:i915 "mesa" || r=1				# 945GM
	gfx_is x86_64 auto 8086:2a42:i915 "mesa $o" || r=1			# GM45
	gfx_is x86_64 auto 8086:0116:i915 "mesa $o" || r=1			# Sandy Bridge
	gfx_is x86_64 auto 8086:0a16:i915 "mesa vulkan-intel $o" || r=1		# Haswell
	gfx_is x86_64 auto 8086:0f31:i915 "mesa vulkan-intel $o" || r=1		# Bay Trail
	gfx_is x86_64 auto 8086:5a84:i915 "mesa $h" || r=1			# Apollo Lake
	gfx_is x86_64 auto 8086:1616:i915 "mesa $h" || r=1			# Broadwell
	gfx_is x86_64 auto 8086:9a49:i915 "mesa $h $q" || r=1			# Tiger Lake
	gfx_is x86_64 auto 8086:ffff:xe "mesa $h $q" || r=1			# not known yet
	gfx_is x86_64 auto 1002:9440:radeon "mesa" || r=1			# before GCN
	gfx_is x86_64 auto 1002:73bf:amdgpu "mesa vulkan-radeon" || r=1
	gfx_is x86_64 auto 1af4:1050:virtio-pci "mesa" || r=1
	gfx_is x86_64 auto "" "mesa" || r=1
	gfx_is x86_64 auto 10de:0dc4:nouveau "mesa" || r=1			# Fermi
	gfx_is x86_64 auto 10de:1180:nouveau "mesa vulkan-nouveau" || r=1	# Kepler
	gfx_is x86_64 nvidia 10de:134d:nouveau refused || r=1
	gfx_is x86_64 nvidia 10de:1b80:nouveau refused || r=1			# Pascal
	gfx_is x86_64 nvidia "8086:9a49:i915 10de:2504:nouveau" \
		"mesa $h $q nvidia-open-dkms linux-lts-headers libva-nvidia-driver" || r=1
	gfx_is i686 nvidia 10de:2504:nouveau refused || r=1
	gfx_is i686 auto 8086:9a49:i915 "mesa vulkan-intel $o" || r=1
	gfx_is i686 auto 8086:2572:i915 "mesa" || r=1				# 865G
	gfx_is i686 auto 10de:134d:nouveau "mesa" || r=1
	return $r
}
run gfx_packages gfx_table

# A mirror that crawls is left; what was complete is kept; a good one is not disturbed.
download_stall() {
	local d r=0
	d="$(mktemp -d)"; mkdir "$d/bin"; printf 'Server = slow\nServer = good\n' >"$d/mirrors"
	cat >"$d/bin/pacman" <<'PAC'
#!/bin/bash
c="$FAKE/root/var/cache/pacman/pkg"; echo "Total Download Size:  4.00 MiB"
if grep -m1 Server "$FAKE/mirrors" | grep -q slow; then
	mkdir -p "$c/download-x"; echo done >"$c/download-x/a.pkg.tar.zst"; echo half >"$c/download-x/b.pkg.tar.zst.part"
	exec sleep 60
fi
dd if=/dev/zero of="$c/b.pkg.tar.zst" bs=1M count=4 status=none; sleep 2
PAC
	chmod +x "$d/bin/pacman"
	FAKE="$d" PATH="$d/bin:$PATH" WMOS_STALL_SECONDS=2 WMOS_MIRRORLIST_FILE="$d/mirrors" WMOS_PACMAN_LOG="$d/log" \
		timeout 40 bash -euo pipefail -c 'log() { echo "$*"; }; progress() { echo "@@PROGRESS $*"; }
		source installer/scripts/wmos-download.sh; download_packages "$FAKE/root" conf x' >"$d/out" || r=1
	cat "$d/out" >&2
	grep -q 'Slow mirror.*slow' "$d/out" && [[ "$(grep -c 'attempt' "$d/out")" == 1 ]] || r=2
	[[ "$(head -n1 "$d/mirrors")" == "Server = good" && -f "$d/root/var/cache/pacman/pkg/a.pkg.tar.zst" ]] || r=3
	grep -q '@@PROGRESS 45 stage_download' "$d/out" || r=4
	[[ -z "$(compgen -G "$d/root/var/cache/pacman/pkg/download-*")" ]] || r=5
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run download_stall download_stall


# Names, descriptions and categories come from the catalog, in the language asked for.
packages_list() {
	local d r=0
	d="$(mktemp -d)"; mkdir -p "$d/bin" "$d/swcatalog/xml"
	cp tests/fake-pacman "$d/bin/pacman"; chmod +x "$d/bin/pacman"
	gzip -c tests/data/catalog.xml >"$d/swcatalog/xml/extra.xml.gz"; printf '[options]\n' >"$d/pacman.conf"
	export WMOS_PACKAGES_DB="$d/db" WMOS_CATALOG="$d/swcatalog" WMOS_PACMAN_CONF="$d/pacman.conf" PATH="$d/bin:$PATH"
	bash installer/scripts/wmos-packages.sh sync || r=1
	installer/wmos-probe programs pt_BR >"$d/pt"; installer/wmos-probe programs en >"$d/en"
	cat "$d/pt" >&2
	grep -qP '^app\tfirefox\tFirefox\tNavegador & mais\t.*/firefox.jxl\t Network WebBrowser $' "$d/pt" || r=2
	grep -qP '^app\tfirefox\tFirefox\tWeb browser\t' "$d/en" || r=3
	grep -qP '^app\tgimp\tGIMP\t' "$d/en" || r=4		# the shortest name of the package
	grep -qP '^package\tlibgimp\t' "$d/en" && grep -qP '^group\tgnome\t' "$d/en" || r=5
	! grep -q 'notinrepo' "$d/en" || r=6
	# a component without a type, after a program: htop stays a package, not that program
	grep -qP '^package\thtop\thtop\tProcess viewer\t' "$d/en" && ! grep -qP '^app\thtop\t' "$d/en" || r=9
	# the name of the developer is not the program's
	! grep -q 'Mozilla' "$d/en" || r=10
	[[ "$(bash installer/scripts/wmos-packages.sh resolve gimp)" == $'42\t1048576' ]] || r=7
	! bash installer/scripts/wmos-packages.sh resolve missing 2>"$d/err" && grep -qx 'target not found: missing' "$d/err" || r=8
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run packages_list bash -c "$(declare -f packages_list); packages_list"

# The repositories are reached through the first mirrors, one after the other.
online_probe() {
	local d r=0
	d="$(mktemp -d)"; mkdir "$d/bin"
	printf '#!/bin/sh\necho "$@" >>"%s/asked"\ncase "$*" in *good*) exit 0 ;; esac\nexit 22\n' "$d" >"$d/bin/curl"; chmod +x "$d/bin/curl"
	printf '# a comment\nServer = https://slow/$repo/os/$arch\nServer=https://good/$repo/os/$arch\nServer = https://never\n' >"$d/list"
	PATH="$d/bin:$PATH" WMOS_MIRRORLIST_FILE="$d/list" installer/wmos-probe online || r=1
	[[ "$(wc -l <"$d/asked")" == 2 ]] || r=2				# the third is not asked
	grep -q 'https://good/core/os/\(x86_64\|i686\)/core.db$' "$d/asked" || r=3
	grep -q -- '--connect-timeout 4' "$d/asked" || r=4
	printf 'Server = https://slow/x\n' >"$d/list"
	! PATH="$d/bin:$PATH" WMOS_MIRRORLIST_FILE="$d/list" installer/wmos-probe online || r=5
	! WMOS_MIRRORLIST_FILE="$d/none" installer/wmos-probe online || r=6
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run online_probe bash -c "$(declare -f online_probe); online_probe"

run disks_script bash -n installer/scripts/wmos-disks.sh
# What tools say never passes for a partition: the result has an output of its own, and is checked.
disks_output() {
	local d r=0
	d="$(mktemp -d)"
	sed -n '/^apply)/,/;;/p' installer/scripts/wmos-disks.sh >"$d/case"
	{
		echo 'parse() { :; }; check() { echo noise of check; }'
		echo 'apply() { echo "/dev/vda: calling ioctl to re-read partition table: Success"; echo "use /dev/x / ext4" >&3; }'
		echo 'case apply in'; cat "$d/case"; echo 'esac'
	} >"$d/run"
	[[ "$(bash "$d/run" apply plan 2>/dev/null)" == "use /dev/x / ext4" ]] || r=1
	grep -q '"use %s %s %s' installer/scripts/wmos-disks.sh || grep -q "'use %s %s %s.n' .* >&3" installer/scripts/wmos-disks.sh || r=2
	grep -q 'word" == use && -b "$part"' installer/scripts/wmos-install.sh || r=3
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run disks_output disks_output
run disks_bad_plan bash -c '! bash installer/scripts/wmos-disks.sh check "table /dev/null gpt; touch /tmp/x" 2>/dev/null'

# A disk open in another QEMU is not fought for; a small one grows and keeps what it has.
qemu_disk() {
	local d r=0 p
	d="$(mktemp -d)"
	(
		export WMOS_WORK_DIR="$d" WMOS_OUT_DIR="$d" WMOS_QEMU_DISK_SIZE=1G
		source lib/qemu.sh
		[[ "$(prepare_qemu_disk x86_64)" == "$d/qemu-x86_64-disk.qcow2" ]] || exit 1
		[[ "$(WMOS_QEMU_DISK_SIZE=2G prepare_qemu_disk x86_64)" == "$d/qemu-x86_64-disk.qcow2" ]] || exit 2
		[[ "$(qemu-img info --output=json "$d/qemu-x86_64-disk.qcow2" | jq '."virtual-size"')" == 2147483648 ]] || exit 3
		qemu-system-x86_64 -machine q35,accel=tcg -display none -serial none -monitor none -S -nic none \
			-drive "file=$d/qemu-x86_64-disk.qcow2,if=virtio,format=qcow2" & p=$!
		for ((i = 0; i < 50; i++)); do qemu-img info "$d/qemu-x86_64-disk.qcow2" >/dev/null 2>&1 || break; sleep 0.1; done
		got="$(prepare_qemu_disk x86_64)" || true
		kill "$p"; wait "$p" 2>/dev/null || true
		[[ "$got" == "$d/qemu-x86_64-disk-2.qcow2" ]] || { echo "got $got" >&2; exit 4; }
		[[ "$(prepare_qemu_disk x86_64)" == "$d/qemu-x86_64-disk.qcow2" ]] || exit 5
		# a new disk: empty again, its UEFI variables gone; one in use is left alone
		qemu-io -f qcow2 -c "write -P 7 0 64k" "$d/qemu-x86_64-disk.qcow2" >/dev/null; touch "$d/qemu-x86_64-disk.vars.fd"
		[[ "$(WMOS_QEMU_NEW_DISK=1 prepare_qemu_disk x86_64)" == "$d/qemu-x86_64-disk.qcow2" ]] || exit 6
		[[ ! -e "$d/qemu-x86_64-disk.vars.fd" ]] || exit 7
		qemu-io -f qcow2 -c "read -P 0 0 64k" "$d/qemu-x86_64-disk.qcow2" | grep -q "read 65536" || exit 8
	) || r=$?
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run qemu_disk qemu_disk

# The first i686 package is built with no local repository yet: pacman.conf names it only once
# it has a database (one it cannot read fails every download, whatever the mirror).
run i686_first_package bash -c '
	source lib/build-waymaker.sh; source lib/build-i686.sh
	d="$(mktemp -d)"; WMOS_WORK_DIR="$d/work" WMOS_REPO_DIR="$d/repo"
	mkdir -p "$d/work" "$d/repo/i686"; echo https://m.example >"$d/work/mirrors-i686"
	repo-add() { touch "$1"; ln -sf "${1##*/}" "${1%.tar.zst}"; }
	index_local_repo i686
	write_pacman_conf_i686 "$d/c" local
	! grep -q waymaker-local "$d/c" && grep -q "^\[core\]" "$d/c" || exit 1
	touch "$d/repo/i686/libdisplay-info-1-1-i686.pkg.tar.zst"
	index_local_repo i686
	write_pacman_conf_i686 "$d/c" local
	grep -q "^\[waymaker-local\]" "$d/c"
'

# libwings is made again when its sources change, and only then.
libwings_rebuilt() {
	local d r=0
	d="$(mktemp -d)"
	(
		export WMOS_VENDOR_DIR="$d" WMOS_WORK_DIR="$d/w"
		mkdir -p "$d/waymaker/libwings"
		printf 'libwings.a: ; echo x >>count; cp source $@\nclean: ; rm -f libwings.a\n' >"$d/waymaker/libwings/Makefile"
		echo one >"$d/waymaker/libwings/source"
		g() { git -C "$d/waymaker" -c user.name=t -c user.email=t@example.org "$@" >/dev/null; }
		g init -q; echo count >"$d/waymaker/.gitignore"; g add -A; g commit -qm one
		source lib/build-waymaker.sh
		n() { wc -l <"$d/waymaker/libwings/count"; }
		echo stale >"$d/waymaker/libwings/libwings.a"	# of unknown sources
		build_libwings; [[ "$(cat "$d/waymaker/libwings/libwings.a")" == one && "$(n)" == 1 ]] || exit 1
		build_libwings; [[ "$(n)" == 1 ]] || exit 2
		echo two >"$d/waymaker/libwings/source"; g add -u; g commit -qm two
		build_libwings; [[ "$(cat "$d/waymaker/libwings/libwings.a")" == two && "$(n)" == 2 ]] || exit 3
		echo three >"$d/waymaker/libwings/source"
		build_libwings; [[ "$(cat "$d/waymaker/libwings/libwings.a")" == three ]] || exit 4
	) || r=$?
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run libwings_rebuilt libwings_rebuilt

# --deploy: only a main the last tag is not on, or one whose Waymaker or packages changed since
# the last release (its MANIFEST), is built and released, and the tag comes last.
deploy_flow() {
	local d r=0
	d="$(mktemp -d)"
	(
		set -e
		g() { git -c user.name=t -c user.email=t@example.org -c init.defaultBranch=main "$@" >/dev/null 2>&1; }
		g init -q --bare "$d/remote.git"; g init -q "$d/w"; cd "$d/w"
		echo a >f; g add f; g commit -qm one; g remote add origin "$d/remote.git"; g push -q origin main
		mkdir -p "$d/bin"
		# gh as a log of what it is asked; publishing makes the tag, as GitHub does
		printf '#!/bin/bash\necho "$*" >>"%s/gh.log"\ncase "$*" in\n"api user"*) echo t ;;\n"repo view"*) echo WRITE ;;\n"release edit"*) cd "%s/w"; git tag -f "$3" "$(cat %s/target)"; git push -q -f origin "$3" ;;\n"release create"*) for x; do [[ $p == --target ]] && echo "$x" >%s/target; p=$x; done ;;\n"release view"*" url"*) echo https://example.org/r ;;\n"release view --json tagName"*) git -C "%s/w" tag -l "2*" | sort -V | tail -n1 ;;\n"release download"*) cat "%s/out/waymaker-os-$3-MANIFEST" ;;\n"release list"*) git -C "%s/w" tag -l "2*" ;;\n"release delete"*) cd "%s/w"; git push -q origin ":refs/tags/$3" ;;\n"release view"*) exit 1 ;;\nesac\n' "$d" "$d" "$d" "$d" "$d" "$d" "$d" "$d" >"$d/bin/gh"
		chmod +x "$d/bin/gh"; export PATH="$d/bin:$PATH"
		export WMOS_ROOT="$d/w" WMOS_OUT_DIR="$d/out" WMOS_WORK_DIR="$d/work"; mkdir -p "$d/out"
		source "$OLDPWD/lib/deploy.sh"; WMOS_ROOT="$d/w"
		# the repository of waymaker-git goes out after the release, of the Waymaker built
		waymaker_check_gh() { :; }
		waymaker_deploy_version() { echo "v-$1"; }
		waymaker_publish() { echo "$WMOS_WAYMAKER_PKGVER $*" >>"$d/published"; }
		build_iso_for_arch() { echo iso >"$WMOS_OUT_DIR/$(iso_name_for "$1")"; echo "$1" >>"$d/built"; }
		build_img_for_arch() { echo img >"$WMOS_OUT_DIR/$(img_name_for "$1")"; }
		# Waymaker and the packages of the images as the "remote" has them now; the build
		# checks Waymaker out at the commit it is given
		export WMOS_WAYMAKER_SRC="$d/wmsrc"; g init -q "$d/wmsrc"
		g -C "$d/wmsrc" commit -q --allow-empty -m w1; git -C "$d/wmsrc" rev-parse HEAD >"$d/wm"
		g -C "$d/wmsrc" commit -q --allow-empty -m w2; git -C "$d/wmsrc" rev-parse HEAD >"$d/wm2"
		echo "linux 1" >"$d/pkgs-x86_64"; echo "linux 1" >"$d/pkgs-i686"
		waymaker_remote_commit() { cat "$d/wm"; }
		image_package_versions() { cat "$d/pkgs-$1"; }
		# the mirrors ranked again by every deploy, the cache aside
		rank_mirrors() { echo "x86_64 ${WMOS_REFRESH_MIRRORS:-0}" >>"$d/ranked"; }
		rank_mirrors_i686() { echo "i686 ${WMOS_REFRESH_MIRRORS:-0}" >>"$d/ranked"; }
		build_iso_for_arch() { git -C "$d/wmsrc" checkout -q "$WMOS_WAYMAKER_PIN"; echo iso >"$WMOS_OUT_DIR/$(iso_name_for "$1")"; echo "$1" >>"$d/built"; }
		mkdir -p "$d/w/tests"; printf '#!/bin/sh\n' >"$d/w/tests/run-tests.sh"; chmod +x "$d/w/tests/run-tests.sh"
		echo tests >.gitignore; echo work >>.gitignore; g add .gitignore; g commit -qm ignore; g push -q origin main
		g tag keep HEAD~1; g push -q origin keep
		# no tag yet: deployed
		deploy >/dev/null; [[ "$(sort "$d/built" | tr '\n' ' ')" == "i686 x86_64 " ]] || exit 1
		[[ "$(sort "$d/ranked" | tr '\n' ' ')" == "i686 1 x86_64 1 " ]] || exit 20
		[[ "$(cat "$d/published")" == "v-$(cat "$d/wm") $(cat "$d/wm") x86_64 i686" ]] || exit 21
		t="$(date +%Y.%m.%d)"
		[[ "$(git rev-list -n1 "$t")" == "$(git rev-parse HEAD)" ]] || exit 2
		[[ -s "$d/out/waymaker-os-$t-SHA256SUMS" && "$(wc -l <"$d/out/waymaker-os-$t-SHA256SUMS")" == 4 ]] || exit 3
		grep -q -- "--draft" "$d/gh.log" && grep -q "release edit $t --draft=false" "$d/gh.log" || exit 4
		# the tag on main: nothing
		: >"$d/built"; deploy >/dev/null; [[ ! -s "$d/built" ]] || exit 5
		# a new commit: another release of the same day
		echo b >f; g commit -qam two; g push -q origin main
		deploy >/dev/null; [[ -s "$d/built" ]] && git rev-parse -q --verify "refs/tags/$t.1" >/dev/null || exit 6
		# only the last release stays, with its tag, there and here; other tags stay
		[[ "$(git ls-remote --tags --refs origin | sed 's|.*refs/tags/||' | tr '\n' ' ')" == "$t.1 keep " ]] || exit 9
		[[ "$(git tag -l | tr '\n' ' ')" == "$t.1 keep " ]] && grep -q "release delete $t --yes --cleanup-tag" "$d/gh.log" || exit 10
		# the next one of the day follows the last, not the removed one
		echo e >f; g commit -qam three; g push -q origin main
		deploy >/dev/null; [[ "$(git tag -l | tr '\n' ' ')" == "$t.2 keep " ]] || exit 11
		grep -qx "waymaker $(cat "$d/wm")" "$d/out/waymaker-os-$t.2-MANIFEST" && grep -q "release create $t.2 .*-MANIFEST" "$d/gh.log" || exit 12
		# a new Waymaker, main the same: released again, on the same commit
		cp "$d/wm2" "$d/wm"; : >"$d/built"
		deploy >/dev/null; [[ -s "$d/built" && "$(git tag -l | tr '\n' ' ')" == "$t.3 keep " ]] || exit 13
		[[ "$(git rev-list -n1 "$t.3")" == "$(git rev-parse HEAD)" ]] || exit 14
		# nothing new: nothing
		: >"$d/built"; deploy >/dev/null; [[ ! -s "$d/built" ]] || exit 15
		# a new kernel of one architecture: released again
		echo "linux 2" >"$d/pkgs-i686"
		deploy >/dev/null; [[ -s "$d/built" && "$(git tag -l | tr '\n' ' ')" == "$t.4 keep " ]] || exit 16
		# a release without a manifest (made before them): released again, once
		rm "$d/out/waymaker-os-$t.4-MANIFEST"; : >"$d/built"
		deploy >/dev/null; [[ -s "$d/built" ]] || exit 17
		: >"$d/built"; deploy >/dev/null; [[ ! -s "$d/built" ]] || exit 18
		# Waymaker built from another commit than the manifest's: not released
		echo "linux 3" >"$d/pkgs-i686"
		build_iso_for_arch() { git -C "$d/wmsrc" checkout -q HEAD~1; echo iso >"$WMOS_OUT_DIR/$(iso_name_for "$1")"; }
		n="$(git tag -l | wc -l)"; ! (deploy >/dev/null 2>&1) && [[ "$(git tag -l | wc -l)" == "$n" ]] || exit 19
		build_iso_for_arch() { git -C "$d/wmsrc" checkout -q "$WMOS_WAYMAKER_PIN"; echo iso >"$WMOS_OUT_DIR/$(iso_name_for "$1")"; echo "$1" >>"$d/built"; }
		# changes not committed, or a checkout that is not main: refused
		echo c >f; ! (deploy >/dev/null 2>&1) || exit 7; git checkout -q f
		echo d >f; g commit -qam local; ! (deploy >/dev/null 2>&1) || exit 8
	) || r=$?
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run deploy_flow deploy_flow

# The Waymaker built is the remote's, exactly: a checkout whose history was rewritten on the
# remote, or changed by hand, follows it, what it had kept aside; a pin is that commit.
waymaker_follows_remote() {
	local d r=0
	d="$(mktemp -d)"
	(
		set -e
		g() { git -c user.name=t -c user.email=t@example.org -c init.defaultBranch=main "$@" >/dev/null 2>&1; }
		g init -q "$d/up"; echo old >"$d/up/f"; g -C "$d/up" add f; g -C "$d/up" commit -qm old
		g clone -q --depth 1 "file://$d/up" "$d/vendor/waymaker"
		export WMOS_VENDOR_DIR="$d/vendor" WMOS_WORK_DIR="$d/work" WMOS_OUT_DIR="$d/out" WMOS_WAYMAKER_URL="file://$d/up"
		source lib/build-waymaker.sh
		# here: a commit of its own and a change by hand; there: the history rewritten
		echo mine >"$d/vendor/waymaker/f"; g -C "$d/vendor/waymaker" commit -qam mine
		echo hand >"$d/vendor/waymaker/f"
		g -C "$d/up" checkout -q --orphan new; echo new >"$d/up/f"; g -C "$d/up" commit -qam new
		g -C "$d/up" branch -q -D main; g -C "$d/up" branch -q -m main
		echo two >"$d/up/f"; g -C "$d/up" commit -qam two
		fetch_waymaker >/dev/null 2>&1
		[[ "$(git -C "$d/vendor/waymaker" rev-parse HEAD)" == "$(git -C "$d/up" rev-parse main)" ]] || exit 1
		[[ "$(cat "$d/vendor/waymaker/f")" == two ]] || exit 2
		[[ "$(git -C "$d/vendor/waymaker" for-each-ref --format='%(subject)' 'refs/heads/wmos-kept-*')" == mine ]] || exit 3
		[[ "$(git -C "$d/vendor/waymaker" stash list | wc -l)" == 1 ]] || exit 4
		# pinned: that commit, though main went on
		WMOS_WAYMAKER_PIN="$(git -C "$d/up" rev-parse main~1)" fetch_waymaker >/dev/null 2>&1
		[[ "$(cat "$d/vendor/waymaker/f")" == new ]] || exit 5
		# and back to main, nothing more kept: what it had is the remote's
		fetch_waymaker >/dev/null 2>&1
		[[ "$(cat "$d/vendor/waymaker/f")" == two ]] || exit 6
		[[ "$(git -C "$d/vendor/waymaker" for-each-ref 'refs/heads/wmos-kept-*' | wc -l)" == 1 ]] || exit 7
	) || r=$?
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run waymaker_follows_remote waymaker_follows_remote

# A build that fails stops the build, also when the caller tests it with "||" (errexit off).
build_failure_stops() {
	(
		source lib/build-waymaker.sh
		export WMOS_REPO_DIR="$(mktemp -d)"; trap 'rm -rf "$WMOS_REPO_DIR"' EXIT
		build_waymaker_i686() { return 2; }
		uname() { echo x86_64; }
		# errexit off, as under "||": only the build itself may stop
		{ build_waymaker_package_destdir i686 1 waymaker-git "$WMOS_REPO_DIR" || true; } 2>/dev/null
		echo went on
	) | grep -q "went on" && return 1
	! grep -qE 'build_(iso|img)_for_arch "\$a" \|\|' lib/deploy.sh
}
run build_failure_stops build_failure_stops

# A curl for the ranking of Arch Linux 32: the official list, with $FAKE_LIST_all as body, and mirrors whose speed is in their name (fast., slow., dead.;
# page.: fast, but a page of its own instead of the database).
fake_curl32() {
	mkdir -p "$1"
	cat >"$1/curl" <<'SH'
#!/bin/bash
out=/dev/null
for a; do [[ "${prev:-}" == -o ]] && out=$a; prev=$a; url=$a; done
case "$url" in
	*mirrorlist*) c=${url#*country=}; c=${c%%&*}; v=FAKE_LIST_$c; [[ -n "${!v:-}" ]] || exit 22; printf '%b' "${!v}" ;;
	*fast.*) printf '\x1f\x8b\x08\x00' >"$out"; echo "900000 200" ;;
	*slow.*) printf '\x1f\x8b\x08\x00' >"$out"; echo "1000 200" ;;
	*page.*) echo '<html>' >"$out"; echo "9000000 200" ;;
	*) echo "0 000" ;;
esac
SH
	chmod +x "$1/curl"
}

# The ranking of Arch Linux 32 is kept 6 hours.
mirrors32_ttl() {
	local d
	d="$(mktemp -d)"
	(
		export WMOS_WORK_DIR="$d"; source lib/build-iso.sh
		fake_curl32 "$d/bin"; export PATH="$d/bin:$PATH" FAKE_LIST_all='#Server = https://fast.m.org/$arch/$repo\n'
		echo old >"$d/mirrors-i686"
		touch -d '5 hours ago' "$d/mirrors-i686"; rank_mirrors_i686 >/dev/null; [[ "$(cat "$d/mirrors-i686")" == old ]] || exit 1
		touch -d '7 hours ago' "$d/mirrors-i686"; rank_mirrors_i686 >/dev/null; [[ "$(cat "$d/mirrors-i686")" == https://fast.m.org ]] || exit 2
	); local r=$?; rm -rf "$d"; return $r
}
run mirrors32_ttl mirrors32_ttl
# Every HTTPS mirror of the official list and only them, fastest first; a failure when the
# list cannot be read.
mirrors32_rank() {
	local d r=0 s=installer/scripts/wmos-mirrors32.sh
	d="$(mktemp -d)"; fake_curl32 "$d"
	(
		export PATH="$d:$PATH"
		export FAKE_LIST_all='## Russia\n#Server = https://slow.yandex.ru/archlinux32/$arch/$repo\n#Server = https://dead.x.org/$arch/$repo\n#Server = https://page.y.org/$arch/$repo\n## Brazil\n#Server = https://fast.ufscar.br/archlinux32/$arch/$repo\n#Server = http://fast.plain.org/$arch/$repo\n'
		[[ "$(bash $s | tr '\n' ' ')" == "https://fast.ufscar.br/archlinux32 https://slow.yandex.ru/archlinux32 " ]] || exit 1
		export FAKE_LIST_all='## nothing\n'; ! bash $s 2>/dev/null || exit 2
		unset FAKE_LIST_all; ! bash $s 2>/dev/null || exit 3
	) || r=$?
	rm -rf "$d"; return $r
}
run mirrors32_rank mirrors32_rank
# The installer ranks the mirrors of Arch Linux 32 with the same script.
# pango of Arch Linux 32 needs fontconfig 2.17 or later; its own is 2.14.
run i686_fontconfig bash -c 'source <(grep -E "^(pkgver|epoch|provides)=" target/i686/fontconfig/PKGBUILD)
  [[ $(printf "%s\n" 2.17 "$pkgver" | sort -V | head -n1) == 2.17 && $epoch == 2 && " ${provides[*]} " == *" libfontconfig.so=1-32 "* ]]'
# The installed system takes our packages first, from the repository --deploy-waymaker publishes
# (pacman -Syu updates them from it): [waymaker] before [core], and not the medium's.
run target_remote_repo_first bash -c 'grep -qF "0,/^\[core\]/s||[waymaker]" installer/scripts/wmos-install.sh
	! grep -nE "file://.*repo|cp -a \"\\\$SHARE/repo\"" <(sed -n "/^# pacman of the installed system/,/^# --- users/p" installer/scripts/wmos-install.sh)
	source lib/deploy-waymaker.sh
	url="https://github.com/$(waymaker_github_repo)/releases/download/$(waymaker_release_tag "\$arch")"
	grep -qxF "WAYMAKER_REPO='"'"'$url'"'"'" installer/scripts/wmos-install.sh'

# Waymaker OS and waymaker-git are numbered by day: YYYY.MM.DD, then .1, .2... after the last.
run next_version bash -c 'source lib/deploy.sh; t="$(date +%Y.%m.%d)"
	[[ "$(printf "" | next_version)" == "$t" && "$(printf "2020.01.01.5\nrepo-x86_64\n" | next_version)" == "$t" ]]
	[[ "$(printf "%s\n" "$t" | next_version)" == "$t.1" && "$(printf "%s\n" "$t.3" "$t" "$t.10" | next_version)" == "$t.11" ]]
	# newer than the versions of before, which were commits
	(( $(vercmp "$t" 520e09b) > 0 && $(vercmp "$t.1" "$t") > 0 && $(vercmp "$t.10" "$t.9") > 0 ))'

# --deploy-waymaker: the pacman repository of each arch in the release repo-<arch> of Waymaker,
# only the last one; pacman finds what its database names.
waymaker_deploy_flow() {
	local d r=0
	d="$(mktemp -d)"
	(
		set -e
		g() { git -c user.name=t -c user.email=t@example.org "$@" >/dev/null 2>&1; }
		mkdir -p "$d/bin" "$d/rel"
		# gh as the releases of GitHub, in $d/rel: <tag>/ its files, <tag>.sha its commit
		cat >"$d/bin/gh" <<'GH'
#!/bin/bash
echo "$*" >>"$STATE/gh.log"
args=("$@"); tag="${args[2]}"; rel="$STATE/rel"
case "$1 $2" in
"repo view") echo WRITE ;;
"api repos/"*) [[ "$2" == */git/ref/tags/* ]] || exit 1; cat "$rel/${2##*/}.sha" 2>/dev/null || exit 1 ;;
"api -X") t="${4##*/}"; [[ -d "$rel/$t" ]] || exit 1; echo "${6#sha=}" >"$rel/$t.sha" ;;
"release view") [[ -d "$rel/$tag" ]] || exit 1; [[ "$*" != *assets* ]] || ls "$rel/$tag" ;;
"release create")
	[[ ! -d "$rel/$tag" ]] || exit 1; mkdir "$rel/$tag"
	set -- "${args[@]:3}"
	while (( $# )); do
		case "$1" in --target) echo "$2" >"$rel/$tag.sha"; shift 2 ;; -R|--title|--notes) shift 2 ;; --*) shift ;; *) cp "$1" "$rel/$tag/"; shift ;; esac
	done ;;
"release upload") [[ -d "$rel/$tag" ]] || exit 1; for f in "${args[@]:6}"; do cp "$f" "$rel/$tag/"; done ;;
"release delete-asset") rm "$rel/$tag/$4" ;;
"release edit") ;;
*) exit 1 ;;
esac
GH
		chmod +x "$d/bin/gh"; export PATH="$d/bin:$PATH" STATE="$d"
		export WMOS_ROOT="$OLDPWD" WMOS_WORK_DIR="$d/work" WMOS_VENDOR_DIR="$d/vendor"
		source lib/build-waymaker.sh; source lib/deploy.sh; source lib/deploy-waymaker.sh
		# a package as pacman has them: name, version, arch
		mkpkg() {
			local root; root="$(mktemp -d)"
			printf "pkgname = %s\npkgver = %s\narch = %s\nsize = 1\n" "$1" "$2" "$3" >"$root/.PKGINFO"
			mkdir -p "$WMOS_REPO_DIR/$3"
			(cd "$root" && bsdtar --zstd -cf "$WMOS_REPO_DIR/$3/$1-$2-$3.pkg.tar.zst" .PKGINFO)
			rm -rf "$root"
		}
		# where common.sh has it: WMOS_VENDOR_DIR/waymaker
		export WMOS_WAYMAKER_SRC="$d/vendor/waymaker"; g init -q "$d/vendor/waymaker"
		g -C "$d/vendor/waymaker" commit -q --allow-empty -m w1; git -C "$d/vendor/waymaker" rev-parse HEAD >"$d/wm1"
		g -C "$d/vendor/waymaker" commit -q --allow-empty -m w2; git -C "$d/vendor/waymaker" rev-parse HEAD >"$d/wm2"
		cp "$d/wm1" "$d/wm"
		waymaker_remote_commit() { cat "$d/wm"; }
		rank_mirrors_i686() { :; }
		uname() { echo x86_64; }
		need_cmd() { [[ "$1" == podman ]] || command -v "$1" >/dev/null; }
		# what is built on i686 is there already, an epoch in its name
		build_i686_dependencies() { [[ -e "$WMOS_REPO_DIR/i686/fontconfig-2:2.18-1-i686.pkg.tar.zst" ]] || mkpkg fontconfig 2:2.18-1 i686; }
		build_waymaker_package() {
			git -C "$WMOS_WAYMAKER_SRC" checkout -q "$WMOS_WAYMAKER_PIN"
			rm -f "$WMOS_REPO_DIR/$1"/waymaker-git-*; mkpkg waymaker-git "$(waymaker_pkgver)-1" "$1"
		}
		# each deploy a run of its own, strict as waymaker-os.sh (a test runs with errexit off)
		export d
		declare -f mkpkg waymaker_remote_commit rank_mirrors_i686 uname need_cmd \
			build_i686_dependencies build_waymaker_package >"$d/stubs.sh"
		dw() {
			bash -euo pipefail -c 'source lib/build-waymaker.sh; source lib/deploy.sh; source lib/deploy-waymaker.sh
				source "$1"; deploy_waymaker x86_64 i686' _ "$d/stubs.sh" >/dev/null
		}
		t="$(date +%Y.%m.%d)"
		# no release yet: made
		dw
		for a in x86_64 i686; do
			[[ "$(cat "$d/rel/repo-$a.sha")" == "$(cat "$d/wm1")" && -f "$d/rel/repo-$a/waymaker-git-$t-1-$a.pkg.tar.zst" ]] || exit 1
			# what pacman asks for are files, not links
			[[ -f "$d/rel/repo-$a/waymaker.db" && ! -L "$d/rel/repo-$a/waymaker.db" && -f "$d/rel/repo-$a/waymaker.files" ]] || exit 2
		done
		# the name of the release, the one the database has: no ":"
		[[ -f "$d/rel/repo-i686/fontconfig-2.2.18-1-i686.pkg.tar.zst" ]] || exit 3
		bsdtar -xOf "$d/rel/repo-i686/waymaker.db" | grep -qx "fontconfig-2.2.18-1-i686.pkg.tar.zst" || exit 4
		bsdtar -xOf "$d/rel/repo-i686/waymaker.db" | grep -qx "2:2.18-1" || exit 5
		# the same commit: nothing built again goes up
		n="$(grep -c "release \(create\|upload\)" "$d/gh.log")"
		dw
		[[ "$(grep -c "release \(create\|upload\)" "$d/gh.log")" == "$n" ]] || exit 6
		# a new commit: the next version of the day, the tag moved, the package of before gone
		cp "$d/wm2" "$d/wm"; : >"$d/gh.log"
		dw
		for a in x86_64 i686; do
			[[ "$(cat "$d/rel/repo-$a.sha")" == "$(cat "$d/wm2")" ]] || exit 7
			[[ "$(ls "$d/rel/repo-$a" | grep -c "^waymaker-git-")" == 1 && -f "$d/rel/repo-$a/waymaker-git-$t.1-1-$a.pkg.tar.zst" ]] || exit 8
			bsdtar -xOf "$d/rel/repo-$a/waymaker.db" | grep -qx "$t.1-1" || exit 9
			# the packages before the database that names them, and the old ones gone last
			p="$(grep -n "release upload repo-$a .*\.pkg\.tar" "$d/gh.log" | cut -d: -f1)"
			b="$(grep -n "release upload repo-$a .*waymaker\.db" "$d/gh.log" | cut -d: -f1)"
			x="$(grep -n "release delete-asset repo-$a waymaker-git-$t-1" "$d/gh.log" | cut -d: -f1)"
			[[ -n "$p" && -n "$b" && -n "$x" ]] && (( p < b && b < x )) || exit 10
		done
		[[ -f "$d/rel/repo-i686/fontconfig-2.2.18-1-i686.pkg.tar.zst" ]] || exit 11
		! grep -q "release create" "$d/gh.log" || exit 12
	) || r=$?
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run waymaker_deploy_flow waymaker_deploy_flow
run install_ranks_i686 bash -c 'grep -q "wmos-mirrors32.sh\" >" installer/scripts/wmos-install.sh && grep -q "wmos-mirrors32.sh\"" lib/build-i686.sh'
# A mirror that crawls while the databases come is left too.
download_db_stall() {
	local d r=0
	d="$(mktemp -d)"; mkdir "$d/bin"; printf 'Server = slow\nServer = good\n' >"$d/mirrors"
	cat >"$d/bin/pacman" <<'PAC'
#!/bin/bash
s="$FAKE/root/var/lib/pacman/sync"; mkdir -p "$s"
if grep -m1 Server "$FAKE/mirrors" | grep -q slow; then echo x >"$s/extra.db.part"; exec sleep 60; fi
dd if=/dev/zero of="$s/extra.db" bs=1M count=2 status=none; echo "Total Download Size:  1.00 MiB"
dd if=/dev/zero of="$FAKE/root/var/cache/pacman/pkg/a.pkg.tar.zst" bs=1M count=1 status=none
PAC
	chmod +x "$d/bin/pacman"
	FAKE="$d" PATH="$d/bin:$PATH" WMOS_STALL_SECONDS=2 WMOS_MIRRORLIST_FILE="$d/mirrors" WMOS_PACMAN_LOG="$d/log" \
		timeout 40 bash -euo pipefail -c 'log() { echo "$*"; }; progress() { :; }
		source installer/scripts/wmos-download.sh; download_packages "$FAKE/root" conf x' >"$d/out" || r=1
	grep -q 'Slow mirror.*slow' "$d/out" && [[ "$(head -n1 "$d/mirrors")" == "Server = good" ]] || r=2
	[[ ! -e "$d/root/var/lib/pacman/sync/extra.db.part" ]] || r=3
	rm -rf "$d"; [[ $r == 0 ]] || { echo "r=$r" >&2; return 1; }
}
run download_db_stall download_db_stall

# A QEMU left behind would keep the build lock: stopping the script stops it.
run qemu_not_orphan bash -c 'export WMOS_WORK_DIR; WMOS_WORK_DIR="$(mktemp -d)"; trap "rm -rf $WMOS_WORK_DIR" EXIT
	export WMOS_OUT_DIR="$WMOS_WORK_DIR"
	printf "#!/bin/bash\necho \$\$ >%s/pid; exec sleep 60\n" "$WMOS_WORK_DIR" >"$WMOS_WORK_DIR/fakeqemu"; chmod +x "$WMOS_WORK_DIR/fakeqemu"
	bash -c "source lib/qemu.sh; lock_build; need_cmd() { :; }; prepare_qemu_disk() { echo d; }
		qemu_bin_for_arch() { echo $WMOS_WORK_DIR/fakeqemu; }; extract_iso_kernel() { ISO_LABEL=x; }
		touch \"$WMOS_OUT_DIR/\$(iso_name_for x86_64)\"; qemu_smoke_boot x86_64" & p=$!
	for ((i = 0; i < 50; i++)); do [[ -s "$WMOS_WORK_DIR/pid" ]] && break; sleep 0.1; done
	q="$(cat "$WMOS_WORK_DIR/pid")"; kill "$p"; wait "$p" 2>/dev/null
	sleep 0.3; ! kill -0 "$q" 2>/dev/null && flock -n "$WMOS_WORK_DIR/.build.lock" true'

# Optional: build installer if libwings is available locally
if [[ -f "$ROOT/vendor/waymaker/libwings/libwings.a" ]]; then
	LIBWINGS_SRC="$ROOT/vendor/waymaker"
	run build_installer make -C installer \
		LIBWINGS_INC="$LIBWINGS_SRC/libwings/include" \
		LIBWINGS_LIB="$LIBWINGS_SRC/libwings" all
	run net_units make -s -C installer LIBWINGS_INC="$LIBWINGS_SRC/libwings/include" \
		LIBWINGS_LIB="$LIBWINGS_SRC/libwings" check_net
	run disks_model make -s -C installer LIBWINGS_INC="$LIBWINGS_SRC/libwings/include" \
		LIBWINGS_LIB="$LIBWINGS_SRC/libwings" check_disks
	run users_model make -s -C installer LIBWINGS_INC="$LIBWINGS_SRC/libwings/include" \
		LIBWINGS_LIB="$LIBWINGS_SRC/libwings" check_users
	run dump_config installer/wmos-installer --dump-config /tmp/wmos-cfg.json --lang en
	run build_test_ui make -C installer LIBWINGS_INC="$LIBWINGS_SRC/libwings/include" \
		LIBWINGS_LIB="$LIBWINGS_SRC/libwings" test_ui
	ui_run='d="$(mktemp -d)"; trap "rm -rf $d" EXIT
		printf "/dev/test0\t/dev/test0 20G\n" >"$d/disks"
		printf "#!/bin/sh\necho @@PROGRESS 40 stage_packages\necho hello\necho @@PROGRESS 100 stage_done\nrm -f \"\$2\"\n" >"$d/i"
		chmod +x "$d/i"; mkdir "$d/bin"
		for c in systemctl reboot poweroff shutdown; do
			printf "#!/bin/sh\ntouch \"$d/rebooted\"\n" >"$d/bin/$c"; chmod +x "$d/bin/$c"; done
		cp tests/fake-pacman "$d/bin/pacman"; chmod +x "$d/bin/pacman"
		mkdir -p "$d/swcatalog/xml"; gzip -c tests/data/catalog.xml >"$d/swcatalog/xml/extra.xml.gz"
		printf "[options]\n" >"$d/pacman.conf"
		export WMOS_PACKAGES_DB="$d/db" WMOS_CATALOG="$d/swcatalog" WMOS_PACMAN_CONF="$d/pacman.conf"
		cp tests/fake-nmcli "$d/bin/nmcli"
		printf "#!/bin/sh\ntest -e \"$d/online\"\n" >"$d/bin/curl"; chmod +x "$d/bin/curl" "$d/bin/nmcli"
		printf "Server = https://example.org/\$repo/os/\$arch\n" >"$d/mirrorlist"
		export WMOS_DISKS_SCAN="$PWD/tests/data/disks.tsv" TEST_ONLINE_FILE="$d/online" WMOS_MIRRORLIST_FILE="$d/mirrorlist"
		export PATH="$d/bin:$PATH"; WMOS_FAKE_DISKS="$d/disks" WMOS_INSTALL_SCRIPT="$d/i" timeout 60 installer/test_ui >&2 || exit 1
		sleep 1; [[ ! -e "$d/rebooted" ]]'
	run ui_keyboard bash -c "$ui_run"
	# a small laptop: Wi-Fi alone, the page made for the cable first; 600 lines of screen
	run ui_wifi_only env FAKE_NMCLI_LAPTOP=1 TEST_SCREEN_HEIGHT=600 bash -c "$ui_run"
	run face_png bash -c 'f="$(mktemp)"; installer/wmos-installer --face astronaut "$f" && [[ "$(head -c 4 "$f" | tail -c 3)" == PNG ]] || exit 1
		! installer/wmos-installer --face ../astronaut "$f" && ! installer/wmos-installer --face nothing "$f"; r=$?; rm -f "$f"; exit $r'
	run list_langs installer/wmos-installer --list-langs
	run load_config bash -c 'installer/wmos-installer --load-config /tmp/wmos-cfg.json --dump-config /tmp/wmos-cfg2.json >/dev/null'
else
	echo "TEST: build_installer ... SKIP (libwings not built yet: ./waymaker-os.sh --build-installer)"
	# where it was prepared, what is not tested is a failure
	if [[ -n "${WMOS_REQUIRE_LIBWINGS:-}" ]]; then fail=$((fail + 1)); fi
fi

# QEMU binary presence (functional boot is --test-qemu)
# --qemu boots the disk first and the ISO after it: after installing, the reboot loads the system.
run qemu_boot_disk_first bash -c 'grep -q "virtio-blk-pci,drive=disk0,bootindex=1" lib/qemu.sh && grep -q "ide-cd,drive=cd0,bus=ide.1,bootindex=2" lib/qemu.sh && ! grep -q "order=d" lib/qemu.sh'
run qemu_x86_64_present bash -c 'command -v qemu-system-x86_64'
run qemu_i386_present bash -c 'command -v qemu-system-i386 || command -v qemu-system-x86_64'

echo
echo "Passed: $pass  Failed: $fail"
[[ "$fail" -eq 0 ]]
