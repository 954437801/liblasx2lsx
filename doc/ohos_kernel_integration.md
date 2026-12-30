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
| 板级补丁集成（本文） | 正式方案 | `device/board/loongson` 与 `vendor/loongson` 本就不是 git 仓，以 tar 补丁包交付，与 LoongHong 现有流程一致 |

## 2. 集成形态：CONFIG_LASX2LSX=y（内建）

`build_kernel.sh` 只收集 `vmlinux.efi` 与 `efi.img` 两个产物，不执行
`modules_install`；OHOS 的模块进镜像机制是 `ohos_prebuilt_etc +
module_install_dir = "lib/modules"`（如 `loonggpu.ko`），只接受仓内
prebuilt 文件，不接受本构建链的动态 `.ko`。因此选择 `=y` 内建：

- vmlinux.efi 内含驱动，开机自动生效，零运行时加载依赖
- 无 vermagic / 签名 / init 时序问题
- 补丁面最小：board 目录 + 2 处配置行
- 调试卸载场景由 tar/hdc 独立 ko 路径承担（见第 6 节）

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
# 完整板级内核构建（宿主机需 flex/bison/mtools，缺失时 07 脚本自动
# 回退 /tmp/kern-tools 本地工具包）
OH_SRC=/media/user/DATA_4T1/1-Adaptation/1-Openharmony/openharmony \
CHIPS=2k3000 bash scripts/07-build-chip-kernels.sh

# 校验配置生效
grep CONFIG_LASX2LSX out/kernel/OBJ/linux-6.6/.config
# 产物
ls LoongHong-multichip-assets/flash-assets/vmlinux-2k3000.efi
```

模块级快速验证（不跑完整内核构建）：

```sh
R=/media/user/DATA_4T1/1-Adaptation/1-Openharmony/openharmony
bash $R/device/board/loongson/2k3000/kernel/patch/lasx2lsx/apply_lasx2lsx.sh \
    $R $R/out/kernel/src_tmp/linux-6.6 loongphone linux-6.6
# =m 形态下可单独编译（=y 时随 vmlinux 一起编）
```

验证判据：

1. `.config` 含 `CONFIG_LASX2LSX=y`
2. 构建日志出现 `CC drivers/misc/lasx2lsx/lasx2lsx_kmod.o`
3. 设备刷入新 vmlinux.efi 后，dmesg 出现驱动初始化行（lasx2lsx: initialized）
   且 `lsmod` 无独立模块（内建）
4. 89 探针关键集 PASS（88 PASS 基线）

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
一致（已验证），可互换用于探针回归。

## 8. 回滚

1. `git`/tar 回滚 `device/board/loongson/2k3000/kernel/` 三处：
   删除 `patch/lasx2lsx/`、撤销 `build_kernel.sh` 两行、
   撤销 `2k3000_defconfig` 一行
2. 重新构建内核即恢复原镜像（`src_tmp` 每次构建重建，无需手工清理）

## 9. 当前验证记录（2026-12-14）

- `apply` 脚本幂等验证通过（重复执行不重复注入）
- 模块级构建 ko 与独立 out-of-tree 构建 ko md5 一致
  （`a2f3c9a7a009af4707d975e0f0ee4902`）
- 完整 2k3000 内核构建成功（=m 阶段验证过编译链挂载与 `.config` 生效；
  因镜像收集缺口切换 `=y`）
- `=y` 内建构建成功：vmlinux-2k3000.efi 46458880B（较 =m 版 +1.61MB
  ≈ ko 尺寸），vmlinux 含 82 个 lasx 符号与 lasx_rt_blob 数据段，
  built-in.a 生成且无独立 ko，efi 内含 `lasx2lsx:` 驱动字符串
- =y 同时规避了模块形态下 `kallsyms_lookup_name` 依赖导出符号的风险
- 设备侧同源 ko（同 md5）已通过 88 PASS 探针基线；=y 镜像的
  dmesg initialized 复验在下次刷机时执行

## 10. LTS-GPU 迁移树内建集成验证要点

- 配置基线：迁移树 `.config` 与 board `2k3000_defconfig` 的差异为
  `CONFIG_KALLSYMS_ALL=y` 与 `CONFIG_LASX2LSX=y`，重编后两项均生效。
- 兼容性：重编内核导出符号 CRC 与 release/旧版内核保持一致，vendor 模块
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
