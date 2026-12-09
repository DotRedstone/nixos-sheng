#!/usr/bin/env bash

# ---
# Module: Build RootFS Script
# Description: Wrapper script to build NixOS root filesystem
# Scope: Script
# ---
set -euo pipefail

IMAGE_HELPER="$(dirname "$(realpath "${BASH_SOURCE[0]}")")/scripts/sheng-rootfs-image.sh"

IMAGE_SIZE="${IMAGE_SIZE:-auto}"
ROOTFS_FLAKE_ATTR="${ROOTFS_FLAKE_ATTR:-mobileRootfsImage}"
FILESYSTEM_UUID="${FILESYSTEM_UUID:-ee8d3593-59b1-480e-a3b6-4fefb17ee7d8}"
TIMESTAMP="$(date +"%Y%m%d_%H%M%S")"
OUT_DIR="${OUT_DIR:-out}"
OUT_LINK="${OUT_DIR}/nixos-sheng-${ROOTFS_FLAKE_ATTR}"
if [ -n "${NIX_BUILD_FLAGS:-}" ]; then
    read -r -a NIX_BUILD_FLAGS_ARRAY <<< "${NIX_BUILD_FLAGS}"
else
    NIX_BUILD_FLAGS_ARRAY=(--fallback)
fi

if [ -n "${ROOTFS_BACKEND:-}" ] && [ "${ROOTFS_BACKEND}" != "mobile" ]; then
    echo "ROOTFS_BACKEND=${ROOTFS_BACKEND} is no longer supported."
    echo "This project now flashes the Mobile NixOS generated rootfs image."
    exit 1
fi

if ! command -v nix >/dev/null 2>&1; then
    echo "nix is required. Install Nix with flakes enabled first."
    exit 1
fi

mkdir -p "${OUT_DIR}"

case "${ROOTFS_FLAKE_ATTR}" in
    mobileRootfsImage)
        ROOTFS_VARIANT="minimal"
        ;;
    mobileRootfsImageGnome)
        ROOTFS_VARIANT="gnome"
        ;;
    *)
        echo "Unsupported ROOTFS_FLAKE_ATTR=${ROOTFS_FLAKE_ATTR}"
        echo "Supported values: mobileRootfsImage, mobileRootfsImageGnome"
        exit 1
        ;;
esac

ROOTFS_IMG="nixos-sheng-${ROOTFS_VARIANT}-${TIMESTAMP}.img"

echo "==> Building Mobile NixOS generated rootfs image: ${ROOTFS_FLAKE_ATTR}"
nix --extra-experimental-features "nix-command flakes" \
    build "./nixos#${ROOTFS_FLAKE_ATTR}" \
    --out-link "${OUT_LINK}" \
    "${NIX_BUILD_FLAGS_ARRAY[@]}"

ROOTFS_DIR="$(readlink -f "${OUT_LINK}")"
ROOTFS_SOURCE="$(
    find "${ROOTFS_DIR}" -type f \( -name "rootfs.img" -o -name "rootfs.img.zst" \) | head -n 1
)"

if [ -z "${ROOTFS_SOURCE}" ] || [ ! -f "${ROOTFS_SOURCE}" ]; then
    echo "Could not find rootfs.img or rootfs.img.zst in ${ROOTFS_DIR}"
    exit 1
fi

# 校验完成前不要将临时文件暴露为可刷写的 .img。
ROOTFS_OUTPUT="${OUT_DIR}/${ROOTFS_IMG}"
ROOTFS_TEMP="$(mktemp "${ROOTFS_OUTPUT}.partial.XXXXXX")"
trap 'rm -f -- "${ROOTFS_TEMP}"' EXIT

echo "==> Copying rootfs image to ${ROOTFS_OUTPUT}"
case "${ROOTFS_SOURCE}" in
    *.zst)
        if ! command -v zstd >/dev/null 2>&1; then
            echo "zstd is required to decompress ${ROOTFS_SOURCE}"
            exit 1
        fi
        zstd -dc "${ROOTFS_SOURCE}" > "${ROOTFS_TEMP}"
        ;;
    *)
        cp --reflink=auto --sparse=always "${ROOTFS_SOURCE}" "${ROOTFS_TEMP}"
        ;;
esac

chmod u+w "${ROOTFS_TEMP}"
bash "${IMAGE_HELPER}" geometry "${ROOTFS_TEMP}"

if [ "${IMAGE_SIZE}" != "auto" ]; then
    echo "==> Resizing rootfs image to ${IMAGE_SIZE}"
    bash "${IMAGE_HELPER}" resize "${ROOTFS_TEMP}" "${IMAGE_SIZE}"
fi

echo "==> Setting rootfs UUID ${FILESYSTEM_UUID}"
tune2fs -U "${FILESYSTEM_UUID}" "${ROOTFS_TEMP}" >/dev/null
bash "${IMAGE_HELPER}" geometry "${ROOTFS_TEMP}"
e2fsck -fn "${ROOTFS_TEMP}"
mv -- "${ROOTFS_TEMP}" "${ROOTFS_OUTPUT}"

echo "Done: ${OUT_DIR}/${ROOTFS_IMG}"
echo "Note: a Mobile NixOS rootfs is expected to contain nix/store and nix-path-registration."
