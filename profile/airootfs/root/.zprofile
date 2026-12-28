# Waymaker OS live medium
echo "Waymaker OS live environment"
echo "Starting graphical installer (wmos-installer) under Waymaker..."
if [[ -z ${WMOS_SKIP_GUI:-} && $(tty) == /dev/tty1 ]]; then
	/usr/bin/waymaker-os-autostart || {
		echo "GUI session failed; to try again, run: waymaker-os-autostart"
		echo "Or fall back to: wmos-install --config /path/to/config.json"
	}
fi
