#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
#
# lasx2lsx: LASX(256-bit) -> LSX(128-bit) 仿真内核模块的板级挂载脚本。
# 由 device/board/loongson/2k3000/kernel/build_kernel.sh 通过
# apply_patch_if_exists 调用，接口与 kernel/linux/common_modules/*/apply_*.sh 一致：
#   $1 = OHOS_SOURCE_ROOT
#   $2 = KERNEL_BUILD_ROOT (out/kernel/src_tmp/linux-6.6)
#   $3 = PRODUCT_NAME
#   $4 = KERNEL_VERSION
#
# 动作：把 src/ 下驱动源码复制到内核树 drivers/misc/lasx2lsx/，并向
# drivers/misc/{Kconfig,Makefile} 注入挂载点（幂等，重复执行不重复追加）。
# 模块开关由板级 defconfig 的 CONFIG_LASX2LSX=y 控制（内建进 vmlinux.efi）。

set -e

OHOS_SOURCE_ROOT=$1
KERNEL_BUILD_ROOT=$2
PRODUCT_NAME=$3
KERNEL_VERSION=$4

LASX_PATCH_ROOT=$OHOS_SOURCE_ROOT/device/board/loongson/2k3000/kernel/patch/lasx2lsx

main()
{
	local dst=$KERNEL_BUILD_ROOT/drivers/misc/lasx2lsx

	if [ ! -d "$LASX_PATCH_ROOT/src" ]; then
		echo "lasx2lsx: missing source directory $LASX_PATCH_ROOT/src"
		exit 1
	fi

	rm -rf "$dst"
	mkdir -p "$dst"
	cp -f "$LASX_PATCH_ROOT"/src/* "$dst"/
	cp -f "$LASX_PATCH_ROOT"/Kconfig "$LASX_PATCH_ROOT"/Kbuild "$dst"/

	if ! grep -q 'drivers/misc/lasx2lsx/Kconfig' "$KERNEL_BUILD_ROOT/drivers/misc/Kconfig"; then
		echo 'source "drivers/misc/lasx2lsx/Kconfig"' >> "$KERNEL_BUILD_ROOT/drivers/misc/Kconfig"
	fi

	if ! grep -q 'lasx2lsx' "$KERNEL_BUILD_ROOT/drivers/misc/Makefile"; then
		echo 'obj-$(CONFIG_LASX2LSX) += lasx2lsx/' >> "$KERNEL_BUILD_ROOT/drivers/misc/Makefile"
	fi
}

main
