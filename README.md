# Waymaker OS

Minimal Arch Linux live media and graphical installer focused on **Waymaker**
as the only desktop. Built for weak hardware (little RAM, slow CPUs), with
**x86_64** and **i686** images.

The live ISO ships a libwings installer that covers the same configuration
surface as [archinstall](https://github.com/archlinux/archinstall) (language,
locales, mirrors, disk, swap, bootloader, kernels, hostname, authentication,
network, optional packages), but never asks for a desktop environment —
Waymaker and its stack are always installed and configured.

## Repository layout

| Path | Role |
|---|---|
| `waymaker-os.sh` | Self-sufficient entry point (fetch, build, test, QEMU) |
| `installer/` | Graphical installer (libwings) + install backend scripts |
| `profile/` | archiso profile overlays for the live media |
| `target/` | Default package set written into the installed system |
| `qemu/` | QEMU helpers for low-memory functional tests |
| `tests/` | Unit / smoke / QEMU tests |
| `vendor/` | Downloaded Waymaker sources and local package repo (gitignored) |

Waymaker itself is fetched from
[https://github.com/lvitals/waymaker.git](https://github.com/lvitals/waymaker.git)
and packaged into a local repo consumed by the ISO and by the installer.
The default git ref is `main` (`--waymaker-ref` to override).

## Requirements (host)

- Arch Linux host as a regular user (no root/`sudo`; needs `/etc/subuid` entries)
- `pacman`, `git`, `base-devel`, and either `podman` (rootless) or a recent `archiso`
  (picked automatically; force with `WMOS_ISO_BACKEND=host|podman`)
- For tests and QEMU: `qemu-desktop` (64-bit and 32-bit boots), `jq` and `edk2-ovmf` (UEFI boots)
- For `--deploy` and `--deploy-waymaker`: `github-cli`, logged in (`gh auth login`)
- Network access to Arch mirrors and GitHub

Everything at once:

```bash
sudo pacman -S --needed git base-devel podman reflector qemu-desktop jq edk2-ovmf github-cli
```

Before downloading, mirrors are ranked by speed with `reflector` (or `rankmirrors`),
from the host or the builder container. The ranking is reused for 24h;
`--refresh-mirrors` redoes it and `WMOS_MIRROR_COUNTRY` picks the country.

i686 images use [Arch Linux 32](https://archlinux32.org/) mirrors: every mirror of its
official list is timed and the fastest from where the build runs comes first. The ranking
is reused for 6h. Packages Arch Linux 32 lacks or has too old are built in `target/i686`.

## Quick start

```bash
# Show all options
./waymaker-os.sh --help

# Fetch Waymaker, build the installer, produce a 64-bit ISO
./waymaker-os.sh --arch x86_64 --build-iso

# Produce a raw USB image (dd-able) for 32-bit
./waymaker-os.sh --arch i686 --build-img

# Build both architectures
./waymaker-os.sh --arch all --build-iso

# Run unit/smoke tests (no root, no ISO)
./waymaker-os.sh --test

# Boot the last ISO in QEMU with low-memory defaults (weak hardware profile)
./waymaker-os.sh --qemu --arch x86_64 --memory 768 --cpus 1

# Full functional path: build ISO then QEMU smoke boot
./waymaker-os.sh --arch x86_64 --build-iso --test-qemu
```

Artifacts land in `out/`:

- `waymaker-os-<version>-x86_64.iso`
- `waymaker-os-<version>-i686.iso`
- optional `.img` counterparts for direct USB writing

## Installer languages

UI strings live under `installer/locales/`. English is the source language;
additional catalogs follow archinstall-style coverage (`pt_BR`, `es`, `de`,
`fr`, …). System locales/keymaps after install remain full Arch locale choices.

## Default target system

- Kernel: `linux-lts` (override in the installer)
- Swap: zram enabled
- Network: NetworkManager
- Audio: PipeWire (light defaults)
- Desktop: Waymaker only (`waymaker`, `wterm`, `WPrefs`, dockapps, `wdm`, …)
- Hardware setup follows archinstall patterns (firmware, microcode, mkinitcpio)

## License

GPL-3.0-or-later (same family as Waymaker / Window Maker lineage).
