#!/usr/bin/env bash
# Thin wrapper around waymaker-os.sh --qemu for functional testing.
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
exec "$ROOT/waymaker-os.sh" --qemu "$@"
