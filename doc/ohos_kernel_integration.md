# lasx2lsx 嵌入 OpenHarmony 内核编译链

本文记录 liblasx2lsx 的板级集成方式：驱动源码作为补丁进入
OpenHarmony 构建树，随板级内核构建自动编译并打进 vmlinux.efi，
以补丁增量（board tar 包）分发，替代 tar 安装包分发。

## 1. 分发方式决策

| 方式 | 结论 | 原因 |
|---|---|---|
| HAP 系统应用 | 不采用 | 应用沙箱无 root，无法加载内核模块 |
| 独立 tar 安装包 + 现场 insmod | 仅调试辅助 | 无法以补丁方式进入构建流；重启需重装 |
| 外 git 库（repo manifest） | 不采用 | 内核核心仓（linux-6.6、common_modules）是 gitcode 官方仓，lasx2lsx 属龙芯板级定制，不宜合入；local_manifests 独立仓维护成本高 |
| 板级补丁集成（本文） | 正式方案 | `device/board/loongson` 与 `vendor/loongson` 本就不是 git 仓，以 tar 补丁包交付，与现有板级补丁流程一致 |

## 2. 集成形态：CONFIG_LASX2LSX=y（内建）

`build_kernel.sh` 只收集 `vmlinux.efi` 与 `efi.img` 两个产物，不执行
`modules_install`；OHOS 的模块进镜像机制是 `ohos_prebuilt_etc +
module_install_dir = "lib/modules"`（如 `loonggpu.ko`），只接受仓内
prebuilt 文件，不接受本构建链的动态 `.ko`。因此选择 `=y` 内建：

- vmlinux.efi 内含驱动，开机自动生效，零运行时加载依赖
- 无 vermagic / 签名 / init 时序问题
- 补丁面最小：board 目录 + 2 处配置行
- 调试卸载场景由 tar/hdc 独立 ko 路径承担（见第 7 节）

## 3. 目录布局

```
openharmony/
└── device/board/loongson/2k3000/kernel/
    ├── patch/
    │   └── lasx2lsx/
    │       ├── apply_lasx2lsx.sh      # 挂载脚本（4 参数，同 common_modules 接口）
    │       ├── Kconfig                # config LASX2LSX tristate
    │       ├── Kbuild                 # 复合对象 + .incbin 依赖
    │       └── src/                   # 驱动源码（由 liblasx2lsx make ohos-tree-sync 同步）
    │           ├── lasx2lsx_kmod.c
    │           ├── lasx_kproto.h
    │           ├── lasx_entry.S
    │           ├── lasx_entry_compat.h
    │           ├── lasx_rt_blob.S
    │           ├── lasx_rt.bin        # rt blob（约 1.6MB）
    │           └── lasx_rt_meta.h
    ├── build_kernel.sh                # +1 变量行 +1 apply 调用行
    └── configs/2k3000_defconfig       # +CONFIG_LASX2LSX=y
```

## 4. 构建链挂载机制

每次内核构建时 `build_kernel.sh` 的 `copy_and_patch_kernel_source()`
重建 `out/kernel/src_tmp/linux-6.6`，然后按顺序执行各模块补丁的
apply 脚本（newip / tzdriver / xpm / ... / lasx2lsx 并列）。
`apply_lasx2lsx.sh` 做三件事（幂等）：

1. `src/` 复制到 `drivers/misc/lasx2lsx/`
2. `drivers/misc/Kconfig` 追加 `source "drivers/misc/lasx2lsx/Kconfig"`
3. `drivers/misc/Makefile` 追加 `obj-$(CONFIG_LASX2LSX) += lasx2lsx/`

Kbuild 要点：`.incbin "lasx_rt.bin"` 的相对路径按汇编器工作目录
（OBJ 输出目录）解析，必须用 `-Wa,-I$(srctree)/$(src)` 绝对化，
否则树内构建报 `file not found: lasx_rt.bin`。

## 5. 构建与验证

```sh
# 完整板级内核构建（宿主机需 flex/bison/mtools 等依赖）
# OH_SRC 指向本机 OpenHarmony 源码树，按实际环境替换
export OH_SRC=/path/to/openharmony
cd "$OH_SRC"
CHIPS=2k3000 bash scripts/07-build-chip-kernels.sh

# 校验配置生效
grep CONFIG_LASX2LSX out/kernel/OBJ/linux-6.6/.config
# 产物位于板级 flash-assets 目录：vmlinux-2k3000.efi
```

模块级快速验证（不跑完整内核构建）：

```sh
KERNEL_SRC="$OH_SRC/out/kernel/src_tmp/linux-6.6"
bash "$OH_SRC/device/board/loongson/2k3000/kernel/patch/lasx2lsx/apply_lasx2lsx.sh" \
    "$OH_SRC" "$KERNEL_SRC" <board_product> linux-6.6
# <board_product> 替换为对应板级产品名
# =m 形态下可单独编译（=y 时随 vmlinux 一起编）
```

验证判据：

1. `.config` 含 `CONFIG_LASX2LSX=y`
2. 构建日志出现 `CC drivers/misc/lasx2lsx/lasx2lsx_kmod.o`
3. 设备刷入新 vmlinux.efi 后，dmesg 出现驱动初始化行（lasx2lsx: initialized）
   且 `lsmod` 无独立模块（内建）
4. 探针测试集（`make test-probes`）全部通过

## 6. 源码同源

liblasx2lsx 仓库是开发主源，板级 `patch/lasx2lsx/src/` 是分发副本：

```sh
cd liblasx2lsx
make ohos-tree-sync    # 同步 kmod 源到板级目录并校验 md5
make ohos-tree-check   # 只校验漂移
```

提交板级补丁前必须 `ohos-tree-check` 无漂移。

## 7. 调试辅助：tar/hdc 独立 ko 路径

不重刷镜像的现场调试仍用独立 out-of-tree 构建的 lasx2lsx.ko：

```sh
hdc file send kmod/lasx2lsx.ko /data/local/tmp/
hdc shell insmod /data/local/tmp/lasx2lsx.ko
```

同一源码、同一 defconfig 下，树内构建与独立构建的 ko 二进制 md5
一致，可互换用于探针回归。

## 8. 回滚

1. `git`/tar 回滚 `device/board/loongson/2k3000/kernel/` 三处：
   删除 `patch/lasx2lsx/`、撤销 `build_kernel.sh` 两行、
   撤销 `2k3000_defconfig` 一行
2. 重新构建内核即恢复原镜像（`src_tmp` 每次构建重建，无需手工清理）

## 9. 实现备注

- `apply_lasx2lsx.sh` 为幂等脚本，重复执行不会重复注入。
- 同一源码与 defconfig 下，树内构建的 `lasx2lsx.ko` 与独立 out-of-tree 构建的
  ko 二进制一致（md5 相同），可互换用于探针回归。
- `=m` 形态用于验证编译链挂载与 `.config` 生效；若板级镜像只收集
  `vmlinux.efi`，需切换为 `=y` 内建（见第 2 节）。
- `=y` 内建同时规避模块形态下 `kallsyms_lookup_name` 依赖导出符号的风险；
  产物 `vmlinux.efi` 内包含 `lasx2lsx:` 驱动字符串与 `lasx_rt_blob` 数据段，
  且无独立 ko。

## 10. 内建模式验证要点

- 配置基线：`.config` 与板级 `2k3000_defconfig` 的差异为
  `CONFIG_KALLSYMS_ALL=y` 与 `CONFIG_LASX2LSX=y`，重编后两项均生效。
- 兼容性：重编内核的导出符号 CRC 应与原内核保持一致，vendor 模块
  modversions 无需重编。
- 刷入新的板级 `vmlinux-2k3000.efi` 后验证：
  - `/proc/kallsyms` 可检索到 `lasx2lsx_kmod_init`、`_exit`、`__initcall` 等内建符号；
  - `/sys/module/lasx2lsx/parameters` 存在，`sim_3a6000=N`、`enable_runtime=Y`、
    `interpret_mode=usedef,loop,frag`，且 `lsmod` 无独立 ko，确认 `=y` 内建生效；
  - GPU 渲染正常，浏览器网络视频播放流畅无卡死；
  - `stat_lasx_intercepted`、`stat_rt_upcalls`、`stat_sigill_passthrough`、
    `stat_lbt_inits`、`stat_tctx_allocs/reused` 等统计接口可用。
- 验证判据不以 dmesg 首行为准（内核日志缓冲在启动早期可能被刷过），
  以内核符号表与 sysfs 参数/统计接口为准。

## 11. 分发包

面向 OHOS 开发者，仓库提供可直接集成的板级补丁分发包，无需 clone 本仓库：

- 包名：`liblasx2lsx-ohos-patch_<version>.tar.gz`（`<version>` 与 DKMS deb 版本一致，
  形如 `<tag 版本>+<YYYYMMDD>.git<hash>`，其中 `<tag 版本>` 为 `v*` tag 名去掉 `v`），
  另附 `.sha256` 校验文件；
- 目录结构（tar 顶层为 `lasx2lsx/`，便于解压到板级 `patch/` 目录）：

  ```
  lasx2lsx/
  ├── apply_lasx2lsx.sh
  ├── Kconfig
  ├── Kbuild
  ├── README.md
  └── src/    # 7 个源文件，含 lasx_rt.bin / lasx_rt_meta.h
  ```

- 获取方式：
  - 本地构建：`make ohos-patch-tar`（输出 `liblasx2lsx-ohos-patch_<version>.tar.gz` 与 `.sha256`）；
  - GitHub Release：`v*` tag 触发 CI 自动构建，tar 随同名 Release 发布，可直接下载。
- 集成：解压后复制到 `device/board/loongson/2k3000/kernel/patch/lasx2lsx/`，
  按包内 `README.md` 添加 `build_kernel.sh` 两行与 `2k3000_defconfig` 一行即可（详见第 3、4 节）。
- 与 `make ohos-tree-sync` 的关系：tar 用于首次交付或离线分发；`ohos-tree-sync` 用于已有
  板级目录后从本仓库同步 `src/` 更新（见第 6 节）。
