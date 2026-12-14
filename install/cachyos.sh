#!/usr/bin/env bash
# ascii-eye: установка на CachyOS одной командой
#   curl -fsSL https://raw.githubusercontent.com/Tigransharajyan/ascii-eye/main/install/cachyos.sh | bash
# Флаги (--theme, --yes, --no-autostart, --no-start): bash -s -- --help
set -Eeuo pipefail

main() {
    DISTRO_ID=cachyos
    DISTRO_NAME="CachyOS"
    SCRIPT_NAME=cachyos.sh
    local here="" common
    if [[ -n ${BASH_SOURCE[0]:-} && -f ${BASH_SOURCE[0]} ]]; then
        here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
    fi
    if [[ -n $here && -f $here/common.sh ]]; then
        LOCAL_ROOT=$(dirname -- "$here")
        # shellcheck source=common.sh
        source "$here/common.sh"
    else
        LOCAL_ROOT=""
        common=$(curl -fsSL https://raw.githubusercontent.com/Tigransharajyan/ascii-eye/main/install/common.sh) ||
            { echo "ascii-eye: не удалось скачать установщик, проверь интернет" >&2; exit 1; }
        eval "$common"
    fi
    install_main "$@"
}

main "$@"
