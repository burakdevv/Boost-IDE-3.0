#!/usr/bin/env bash
set -euo pipefail

# Boost 4.0 Core SDK Bash derleme sarmalayicisi (boost-build.sh)
# Kullanim: ./boost-build.sh <exe|dll|bib|self-test|verify-d3d12|list-api> [girdi.bst] [-o cikti]

export LANG=C.UTF-8
export LC_ALL=C.UTF-8

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SDK_EXE="${SCRIPT_DIR}/bibcompiler_sdk.exe"
if [[ ! -f "${SDK_EXE}" ]]; then
    SDK_EXE="${SCRIPT_DIR}/../sdk/build/Release/bibcompiler_sdk.exe"
fi
if [[ ! -f "${SDK_EXE}" ]]; then
    SDK_EXE="${SCRIPT_DIR}/../sdk/build/bibcompiler_sdk.exe"
fi
if [[ ! -f "${SDK_EXE}" ]]; then
    echo "[HATA] bibcompiler_sdk.exe bulunamadi: ${SDK_EXE}" >&2
    exit 1
fi

if [[ $# -lt 1 ]]; then
    "${SDK_EXE}" --help
    exit 1
fi

ACTION="$1"
shift

case "${ACTION}" in
    exe)
        if [[ $# -lt 1 ]]; then
            echo "[HATA] Girdi .bst dosyasi gerekli." >&2
            exit 1
        fi
        exec "${SDK_EXE}" --build-exe "$@"
        ;;
    dll)
        if [[ $# -lt 1 ]]; then
            echo "[HATA] Girdi .bst dosyasi gerekli." >&2
            exit 1
        fi
        exec "${SDK_EXE}" --build-dll "$@"
        ;;
    bib)
        if [[ $# -lt 1 ]]; then
            echo "[HATA] Girdi .bst dosyasi gerekli." >&2
            exit 1
        fi
        exec "${SDK_EXE}" --build-bib "$@"
        ;;
    self-test)
        exec "${SDK_EXE}" --self-test
        ;;
    verify-d3d12)
        exec "${SDK_EXE}" --verify-d3d12
        ;;
    list-api)
        exec "${SDK_EXE}" --list-api
        ;;
    version)
        exec "${SDK_EXE}" --version
        ;;
    *)
        exec "${SDK_EXE}" "${ACTION}" "$@"
        ;;
esac
