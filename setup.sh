#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
cd "$(dirname "$0")"
if [[ ! -x /usr/bin/python3 ]]; then
    echo 'Install Python 3 to run the setup check.' >&2
    exit 1
fi
exec /usr/bin/python3 -IB tools/setup_user.py "$@"
