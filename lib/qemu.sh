# QEMU helpers tuned for weak-hardware Waymaker OS testing.
# SPDX-License-Identifier: GPL-3.0-or-later

# shellcheck source=common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/common.sh"

# Defaults intentionally low: the product targets slow CPUs and little RAM.
WMOS_QEMU_MEMORY="${WMOS_QEMU_MEMORY:-768}"
WMOS_QEMU_CPUS="${WMOS_QEMU_CPUS:-1}"
WMOS_QEMU_DISK_SIZE="${WMOS_QEMU_DISK_SIZE:-24G}"
WMOS_QEMU_DISPLAY="${WMOS_QEMU_DISPLAY:-gtk}"
WMOS_QEMU_TIMEOUT="${WMOS_QEMU_TIMEOUT:-120}"

# Stopping this script must stop its QEMU too (which never holds the build lock: 9>&-).
qemu_dies_with_us() {
	trap "kill '$1' 2>/dev/null || true" EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM HUP
}

# The virtual disk to use: one another QEMU has open is left to it, the next one is taken.
# An old disk smaller than what is asked grows; what it holds is kept.
prepare_qemu_disk() {
	local arch="$1" n disk info want
	need_cmd qemu-img
	need_cmd jq
	mkdir -p "$WMOS_WORK_DIR"
	for ((n = 1; n <= 9; n++)); do
		disk="$WMOS_WORK_DIR/qemu-$arch-disk$( ((n == 1)) || printf -- '-%d' "$n").qcow2"
		if [[ ! -f "$disk" ]]; then
			qemu-img create -q -f qcow2 "$disk" "$WMOS_QEMU_DISK_SIZE" >&2 || die "Cannot create $disk"
			printf '%s\n' "$disk"
			return
		fi
		# Refused while a QEMU has it open for writing.
		if ! info="$(qemu-img info --output=json "$disk" 2>/dev/null)"; then
			if [[ "${WMOS_QEMU_NEW_DISK:-0}" -eq 1 ]]; then
				warn "$(basename "$disk") is open in another QEMU; it is kept"
				continue
			fi
			qemu-img info -U "$disk" >/dev/null 2>&1 || die "$disk cannot be read (damaged?): remove it to start again"
			warn "$(basename "$disk") is open in another QEMU; using another disk"
			continue
		fi
		# A new, empty disk asked for: this one (not in use) and its UEFI variables start again.
		if [[ "${WMOS_QEMU_NEW_DISK:-0}" -eq 1 ]]; then
			log "New empty disk: $(basename "$disk")" >&2
			rm -f "$disk" "${disk%.qcow2}.vars.fd"
			qemu-img create -q -f qcow2 "$disk" "$WMOS_QEMU_DISK_SIZE" >&2 || die "Cannot create $disk"
			printf '%s\n' "$disk"
			return
		fi
		want="$(numfmt --from=iec "$WMOS_QEMU_DISK_SIZE")" || die "Invalid --disk-size: $WMOS_QEMU_DISK_SIZE"
		if (( $(jq '."virtual-size"' <<<"$info") < want )); then
			log "Growing $(basename "$disk") to $WMOS_QEMU_DISK_SIZE"
			qemu-img resize -q "$disk" "$WMOS_QEMU_DISK_SIZE" >&2 || die "Cannot grow $disk"
		fi 1>&2
		printf '%s\n' "$disk"
		return
	done
	die "Too many QEMUs are open: close one of them"
}

run_qemu_iso() {
	local arch="$1"
	local iso qemu disk extra=()

	select_iso "$arch"; iso="$ISO"
	qemu="$(qemu_bin_for_arch "$arch")"
	need_cmd "$qemu"
	disk="$(prepare_qemu_disk "$arch")"

	log "Starting QEMU ($arch) memory=${WMOS_QEMU_MEMORY}M cpus=${WMOS_QEMU_CPUS}"
	log "ISO: $iso"
	log "Disk: $disk"

	# Prefer OVMF when present; fall back to BIOS for broader host support.
	if [[ "$arch" == x86_64 ]] && [[ -e /usr/share/edk2/x64/OVMF_CODE.4m.fd || -e /usr/share/ovmf/x64/OVMF_CODE.fd ]]; then
		local code vars
		if [[ -e /usr/share/edk2/x64/OVMF_CODE.4m.fd ]]; then
			code=/usr/share/edk2/x64/OVMF_CODE.4m.fd
			vars=/usr/share/edk2/x64/OVMF_VARS.4m.fd
		else
			code=/usr/share/ovmf/x64/OVMF_CODE.fd
			vars=/usr/share/ovmf/x64/OVMF_VARS.fd
		fi
		# One for each disk, kept with it: what an installed system adds to the boot menu.
		local own="${disk%.qcow2}.vars.fd"
		[[ -f "$own" ]] || cp "$vars" "$own"
		extra+=(-drive "if=pflash,format=raw,readonly=on,file=$code")
		extra+=(-drive "if=pflash,format=raw,file=$own")
	fi

	# The disk first, then the ISO, as on a computer: an empty disk does not boot and the
	# firmware goes on to the ISO; once installed, a reboot loads the installed system.
	# The boot menu (Esc) still reaches the ISO.
	"$qemu" \
		-machine q35,accel=kvm:tcg \
		-m "$WMOS_QEMU_MEMORY" \
		-smp "$WMOS_QEMU_CPUS" \
		-cpu max \
		-boot menu=on \
		-drive "file=$disk,if=none,id=disk0,format=qcow2" \
		-device virtio-blk-pci,drive=disk0,bootindex=1 \
		-drive "file=$iso,if=none,id=cd0,media=cdrom,readonly=on" \
		-device ide-cd,drive=cd0,bus=ide.1,bootindex=2 \
		-netdev user,id=net0 \
		-device virtio-net-pci,netdev=net0 \
		-device virtio-vga \
		-display "$WMOS_QEMU_DISPLAY" \
		-serial mon:stdio \
		"${extra[@]}"
}

# The kernel and initramfs of the ISO, in $WMOS_WORK_DIR/smoke-boot-<arch>.
extract_iso_kernel() {
	# Boot the ISO's own kernel directly so the console reaches the serial port,
	# without changing the kernel command line of the shipped image.
	need_cmd bsdtar
	local arch="$1" iso="$2" boot="$WMOS_WORK_DIR/smoke-boot-$1" f
	ISO_LABEL="WMOS_${WMOS_VERSION//./}"
	# Trees extracted by older versions kept the ISO's read-only directories.
	if [[ -d "$boot" ]]; then
		chmod -R u+w "$boot" || die "Cannot clean $boot"
	fi
	rm -rf "$boot" || die "Cannot clean $boot"
	mkdir -p "$boot" || die "Cannot create $boot"
	# Callers test this function with "||", which disables errexit in here:
	# check explicitly, or a stale kernel could be booted and reported as OK.
	for f in vmlinuz-linux initramfs-linux.img; do
		# -O streams the contents, so ISO permissions are not restored.
		bsdtar -xOf "$iso" "waymaker/boot/$arch/$f" >"$boot/$f" && [[ -s "$boot/$f" ]] \
			|| die "Cannot extract $f from $iso"
	done
}

# Headless smoke: boot ISO, wait for a serial banner / timeout, then stop.
qemu_smoke_boot() {
	local arch="$1"
	local iso qemu disk logf pid
	local timeout="${WMOS_QEMU_TIMEOUT}"

	select_iso "$arch"; iso="$ISO"
	qemu="$(qemu_bin_for_arch "$arch")"
	need_cmd "$qemu"
	disk="$(prepare_qemu_disk "$arch")"
	logf="$WMOS_WORK_DIR/qemu-smoke-$arch.log"
	mkdir -p "$WMOS_WORK_DIR"

	extract_iso_kernel "$arch" "$iso"
	local boot="$WMOS_WORK_DIR/smoke-boot-$arch" label="$ISO_LABEL"

	log "QEMU smoke boot ($arch), timeout=${timeout}s"
	"$qemu" \
		-machine q35,accel=kvm:tcg \
		-m "$WMOS_QEMU_MEMORY" \
		-smp "$WMOS_QEMU_CPUS" \
		-cpu max \
		-cdrom "$iso" \
		-drive "file=$disk,if=virtio,format=qcow2" \
		-netdev user,id=net0 \
		-device virtio-net-pci,netdev=net0 \
		-kernel "$boot/vmlinuz-linux" \
		-initrd "$boot/initramfs-linux.img" \
		-append "archisobasedir=waymaker archisolabel=$label console=ttyS0,115200" \
		-nographic \
		-serial mon:stdio \
		-no-reboot \
		>"$logf" 2>&1 9>&- &
	pid=$!
	qemu_dies_with_us "$pid"

	local elapsed=0
	local ok=0
	while kill -0 "$pid" 2>/dev/null; do
		if grep -aq 'waymaker-live login:' "$logf"; then
			ok=1
			break
		fi
		if (( elapsed >= timeout )); then
			break
		fi
		sleep 2
		elapsed=$((elapsed + 2))
	done

	kill "$pid" 2>/dev/null || true
	wait "$pid" 2>/dev/null || true

	if [[ "$ok" -eq 1 ]]; then
		log "QEMU smoke boot OK ($arch); log: $logf"
		return 0
	fi
	warn "QEMU smoke boot did not detect a live banner within ${timeout}s"
	warn "See $logf"
	return 1
}

# Install the ISO on a new virtual disk, unattended, then start that disk.
# $1: arch, $2: bios | uefi
qemu_test_install() {
	local arch="$1" fw="$2"
	local iso dir="$WMOS_WORK_DIR/test-install-$arch-$fw" qemu pid elapsed=0 last="" line
	local common=() serial
	select_iso "$arch"; iso="$ISO"
	qemu="$(qemu_bin_for_arch "$arch")"
	need_cmd "$qemu"
	need_cmd jq
	rm -rf "$dir" && mkdir -p "$dir" || die "Cannot prepare $dir"
	qemu-img create -q -f qcow2 "$dir/disk.qcow2" "${WMOS_TEST_DISK_SIZE:-20G}" || die "qemu-img failed"
	# Measured inside the virtual machine, as on a computer: not the list of the medium, unmeasured.
	local region
	# shellcheck source=mirrors.sh
	region="$(source "$WMOS_ROOT/lib/mirrors.sh"; mirror_country)"
	jq -n --arg region "${region:-auto}" --arg boot "${WMOS_TEST_BOOTLOADER:-grub}" --arg fs "${WMOS_TEST_FS:-ext4}" '{
		disk_device: "/dev/vda", disk_mode: "erase", filesystem: $fs, bootloader: $boot,
		kernel: "linux-lts", mirror_region: $region, parallel_downloads: "8",
		locale: "pt_BR.UTF-8", keymap: "br-abnt2", timezone: "America/Sao_Paulo", hostname: "wmos-test",
		users: [
			{ login: "tester", name: "Pessoa de Teste", face: "astronaut", admin: true, password: "waymaker-test" },
			{ login: "depois", name: "Senha Depois", face: "owl", admin: false, password_at_first_login: true }], swap_zram: true, boot_timeout: "0",
		kernel_params: "console=tty0 console=ttyS0,115200" }' >"$dir/config.json" || die "jq failed"
	extract_iso_kernel "$arch" "$iso"
	common=(-machine q35,accel=kvm:tcg -cpu max -m "${WMOS_TEST_MEMORY:-2048}" -smp "${WMOS_TEST_CPUS:-2}"
		-drive "file=$dir/disk.qcow2,if=virtio,format=qcow2,cache=unsafe"
		-netdev user,id=net0 -device virtio-net-pci,netdev=net0 -display none -no-reboot)
	if [[ "$fw" == uefi ]]; then
		[[ "$arch" == x86_64 ]] || die "UEFI is tested on x86_64 only"
		cp /usr/share/edk2/x64/OVMF_VARS.4m.fd "$dir/vars.fd" || die "edk2-ovmf is needed for --firmware uefi"
		common+=(-drive "if=pflash,format=raw,readonly=on,file=/usr/share/edk2/x64/OVMF_CODE.4m.fd"
			-drive "if=pflash,format=raw,file=$dir/vars.fd")
	fi

	log "Installing on a virtual disk ($arch, $fw); log: $dir/install.log"
	serial="$dir/install.log"
	"$qemu" "${common[@]}" -cdrom "$iso" -vga std -serial "file:$serial" \
		-fw_cfg "name=opt/wmos/config,file=$dir/config.json" \
		-kernel "$WMOS_WORK_DIR/smoke-boot-$arch/vmlinuz-linux" \
		-initrd "$WMOS_WORK_DIR/smoke-boot-$arch/initramfs-linux.img" \
		-append "archisobasedir=waymaker archisolabel=$ISO_LABEL copytoram=n wmos.autoinstall" 9>&- &
	pid=$!
	qemu_dies_with_us "$pid"
	while kill -0 "$pid" 2>/dev/null; do
		line="$(grep -a '^@@PROGRESS' "$serial" 2>/dev/null | tail -n1 | tr -d '\r' || true)"
		if [[ "$line" != "$last" ]]; then
			log "  ${line#@@PROGRESS }"
			last="$line"
		fi
		if (( elapsed >= ${WMOS_TEST_INSTALL_TIMEOUT:-2400} )); then
			kill "$pid"
			wait "$pid" 2>/dev/null || true
			warn "The installation did not finish in time"
			return 1
		fi
		sleep 3
		elapsed=$((elapsed + 3))
	done
	wait "$pid" 2>/dev/null || true
	if ! grep -aq WMOS-INSTALL-OK "$serial"; then
		tail -n 25 "$serial" >&2 || true
		warn "The installation failed ($arch, $fw)"
		return 1
	fi

	log "Starting the installed disk"
	"$qemu" "${common[@]}" -device virtio-vga -serial "file:$dir/boot.log" \
		-monitor "unix:$dir/m.sock,server,nowait" 9>&- &
	pid=$!
	qemu_dies_with_us "$pid"
	elapsed=0
	until grep -aq 'wmos-test login:' "$dir/boot.log" 2>/dev/null; do
		if ! kill -0 "$pid" 2>/dev/null || (( elapsed >= ${WMOS_TEST_BOOT_TIMEOUT:-240} )); then
			kill "$pid" 2>/dev/null || true
			wait "$pid" 2>/dev/null || true
			tail -n 15 "$dir/boot.log" >&2 || true
			warn "The installed system did not reach the login ($arch, $fw)"
			return 1
		fi
		sleep 2
		elapsed=$((elapsed + 2))
	done
	# What the login screen looks like, to be seen by a person. QEMU writes it, from its own directory.
	sleep 15
	python3 -c '
import socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1].rsplit("/", 1)[0] + "/m.sock"); time.sleep(.5)
s.send(("screendump %s -f png\n" % sys.argv[1]).encode()); time.sleep(3)' "$dir/login.png" 2>/dev/null || true
	local shot="screenshot: $dir/login.png"
	[[ -s "$dir/login.png" ]] || shot="no screenshot of the login screen"
	kill "$pid" 2>/dev/null || true
	wait "$pid" 2>/dev/null || true
	log "Installed and started ($arch, $fw); $shot"
}
