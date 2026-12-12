#!/bin/sh

# 仅输出公开的启动身份字段，可直接作为 ADB 命令执行。
set -eu

[ -r /proc/device-tree/compatible ] || exit 3
compatible=$(tr '\000' '\n' < /proc/device-tree/compatible)
newline='
'
case "$newline$compatible$newline" in
	*"${newline}xiaomi,sheng${newline}"*) printf 'device=sheng\n' ;;
	*) exit 3 ;;
esac

if [ -d /sys/firmware/efi ]; then
	printf 'efi_runtime=yes\n'
else
	printf 'efi_runtime=no\n'
fi
kernel_release=$(uname -r)
printf 'kernel_release=%s\n' "$kernel_release"

# bootconfig 和 cmdline 可能同时存在。冲突时由调用方报告歧义。
if [ -r /proc/cmdline ]; then
	awk -v RS=' ' '
		/^androidboot\.slot_suffix=_[ab][[:space:]]*$/ {
			sub(/^.*=_/, ""); sub(/[[:space:]]*$/, ""); print "slot=" $0
		}
		/^mobile-nixos\.generation=\/nix\/var\/nix\/profiles\/system-[0-9]+-link[[:space:]]*$/ {
			sub(/^.*system-/, ""); sub(/-link.*$/, ""); print "requested_generation=" $0
		}
	' /proc/cmdline
fi
if [ -r /proc/bootconfig ]; then
	awk '$1 == "androidboot.slot_suffix" && $2 == "=" && $3 ~ /^"_[ab]"$/ {
		print "slot=" substr($3, 3, 1)
	}' /proc/bootconfig
fi
