# lasx2lsx OpenHarmony 板级补丁

本目录是把 lasx2lsx（LASX→LSX 按需仿真内核模块）集成进 OpenHarmony 龙芯
2K3000 板级内核构建树的补丁模板。它以 `CONFIG_LASX2LSX=y` 内建进
`vmlinux.efi`，随内核构建自动编译，无需独立 `.ko`、DKMS 或 `LD_PRELOAD`。

> 本 tar 仅提供板级**源码补丁模板**（`apply_lasx2lsx.sh`、`Kconfig`、
> `Kbuild`、`src/`），不含独立 `.ko` 或完整固件镜像。

## 目录结构

```
lasx2lsx/
├── apply_lasx2lsx.sh   # 挂载脚本（幂等），由 build_kernel.sh 调用
├── Kconfig             # CONFIG_LASX2LSX tristate 配置项
├── Kbuild              # 复合对象构建规则 + .incbin 依赖声明
├── README.md           # 本说明
└── src/                # 驱动源码（由 liblasx2lsx make ohos-tree-sync 同步）
    ├── lasx2lsx_kmod.c
    ├── lasx_kproto.h
    ├── lasx_entry.S
    ├── lasx_entry_compat.h
    ├── lasx_rt_blob.S
    ├── lasx_rt.bin     # 独立 PIE 运行时镜像（.incbin 嵌入）
    └── lasx_rt_meta.h
```

## 集成步骤

假设 OpenHarmony 源码根目录为 `$OHOS_SOURCE_ROOT`。

### 1. 放置补丁目录

将解压得到的 `lasx2lsx/` 整个目录复制到板级内核补丁目录：

```
$OHOS_SOURCE_ROOT/device/board/loongson/2k3000/kernel/patch/lasx2lsx/
```

### 2. 修改 `build_kernel.sh`（补丁变量行 + 调用行）

在 `device/board/loongson/2k3000/kernel/build_kernel.sh` 中，参照已有
`*_PATCH_FILE` 的写法增加两处（不同 OHOS 版本的脚本上下文/变量名可能略有
差异，请按现有 `*_PATCH_FILE` 风格适配）：

```diff
  # 补丁变量声明区（与其它 *_PATCH_FILE 并列）
+ LASX2LSX_PATCH_FILE=${BUILD_SCRIPT_PATH}/kernel/patch/lasx2lsx/apply_lasx2lsx.sh

  # copy_and_patch_kernel_source() 内的补丁应用区（与其它 apply_patch_if_exists 并列）
+ apply_patch_if_exists "$LASX2LSX_PATCH_FILE" "$ROOT_DIR" "$KERNEL_SRC_TMP_PATH" "$DEVICE_NAME" "$KERNEL_VERSION"
```

### 3. 修改 `configs/2k3000_defconfig`（一行配置）

```
+ CONFIG_LASX2LSX=y
```

建议同时确认 `CONFIG_KALLSYMS_ALL=y` 已开启（内建驱动按符号名查找内核
符号时使用）。

## 验证判据

1. 重新构建内核后，`out/kernel/OBJ/linux-6.6/.config` 含 `CONFIG_LASX2LSX=y`；
2. 构建日志出现 `CC drivers/misc/lasx2lsx/lasx2lsx_kmod.o`；
3. 设备刷入新 `vmlinux-2k3000.efi` 后：
   - `/proc/kallsyms` 可检索 `lasx2lsx_kmod_init`、`_exit`、`__initcall` 等内建符号；
   - `/sys/module/lasx2lsx/parameters` 存在，`sim_3a6000=N`、
     `enable_runtime=Y`、`interpret_mode=usedef,loop,frag`；
   - `lsmod` 无独立 `lasx2lsx` 模块（内建）。

## 回滚

1. 删除 `device/board/loongson/2k3000/kernel/patch/lasx2lsx/` 目录；
2. 撤销 `build_kernel.sh` 的两处修改；
3. 撤销 `2k3000_defconfig` 的 `CONFIG_LASX2LSX=y`；
4. 重新构建内核即恢复原镜像（`src_tmp` 每次构建重建，无需手工清理）。

## 源码同源

`liblasx2lsx` 仓库是开发主源，本目录 `src/` 是分发副本。仓库内
`make ohos-tree-sync` 可把 `kmod/` 主源同步到板级目录并校验 md5，
`make ohos-tree-check` 只校验漂移；提交板级补丁前应保证 `ohos-tree-check`
无漂移。
