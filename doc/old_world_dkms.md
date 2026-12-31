# 旧世界老内核（麒麟 V10 / UOS 20）DKMS 安装与验证

本文说明 `liblasx2lsx-dkms` 在旧世界老内核（麒麟 V10 SP1 5.4、UOS 20 4.19、
Loongnix 4.19）上的兼容差异与安装验证。新旧世界打包与门控规则见
[README.md](../README.md) 的构建与 DKMS 章节。

## 1. 适用范围与内核差异

旧世界统一使用 `loongarch64` 包（`make deb-dkms-old`）。模块在编译期按
`LINUX_VERSION_CODE` 选择内核接口：

| 内核 | 系统 / 验证机 | mmap 锁 | `thread_struct` SCR2 |
|---|---|---|---|
| 4.19 厂商内核 | UOS 20 专业版（`4.19.0-loongson-3-desktop`）/ Loongnix | `down_read(&mm->mmap_sem)` | `thread.lbt.scr2` |
| 5.4 厂商内核 | 麒麟 V10 SP1（`5.4.18-110-generic`） | `down_read(&mm->mmap_sem)` | `thread.scr2` |
| 6.6+ | 麒麟 V11 / OpenHarmony | `mmap_read_lock(mm)` | `thread.lbt.scr2` |

对应实现见 `kmod/lasx2lsx_kmod.c` 的 `redirect_to_lasx_rt()`：5.8 之前的 mmap 锁
走 `mmap_sem`；SCR2 快照在 4.19 厂商内核与 6.6+ 写 `thread.lbt.scr2`，5.4 厂商
内核（及 5.19~6.5 主线）写 `thread.scr2`。

## 2. 安装

```bash
make deb-dkms-old
sudo dpkg -i liblasx2lsx-dkms_<ver>_loongarch64.deb
```

- 旧世界直接 `dpkg -i` 即可，无需 [kylin_v11_dkms.md](kylin_v11_dkms.md) 中的
  麒麟 V11 维护模式流程；装错世界会被 postinst 拒绝。
- 麒麟 V10 存在 `kysec_set` 时 postinst 会自动为 ko 设置 `exectl=verified`；UOS 20
  无 `kysec_set`，自动跳过。

## 3. 验证（2026-12-31）

| 机器 | 系统 | 内核 | 结果 |
|---|---|---|---|
| box185 | 麒麟 V10 SP1 | 5.4.18-110-generic | `dkms status` 为 installed；`insmod`/`rmmod` 正常 |
| box186 | UOS 20 专业版 | 4.19.0-loongson-3-desktop | `dkms status` 为 installed；`insmod`/`rmmod` 正常 |

```bash
dkms status | grep lasx2lsx
# lasx2lsx, 1.0.1+20261231.git23584be.dirty, <kver>, loongarch64: installed

modinfo /lib/modules/$(uname -r)/updates/dkms/lasx2lsx.ko | grep -E '^(filename|vermagic)'
# vermagic 与当前内核版本一致

# 3A5000 原生支持 LASX，加载冒烟需显式模拟模式 + 非空 target_comm
insmod /lib/modules/$(uname -r)/updates/dkms/lasx2lsx.ko sim_3a6000=1 target_comm=lasx_smoke
dmesg | tail -n 3
# lasx2lsx: initialized on 3A5000 (4 CPUs, mode=3A6000-sim, target_comm='lasx_smoke', rt=1420KB)
rmmod lasx2lsx
# lasx2lsx: unloaded (intercepted=0, upcalls=0, lbt_inits=0, mm=0, tctx=0/0)
```

## 4. 已知边界

- 5.10 / 5.15 等其他厂商内核未验证 SCR2 布局与 mmap 锁接口；如遇编译失败，先查
  该内核 `arch/loongarch/include/asm/processor.h` 的 `struct thread_struct`，再
  在 `redirect_to_lasx_rt()` 补版本分支。
- 本文仅覆盖 DKMS 构建/安装与模块加载卸载；3A6000 模拟模式下的指令拦截运行时
  回归可按 [kmod_musl_probe.md](kmod_musl_probe.md) 另行执行。

## 5. 相关文档

- 内核模块原理与兼容性见 [README.md](../README.md) 的按需加载内核模块章节与
  [development.md](development.md)；
- 银河麒麟 V11 DKMS/kysec 与内核升级见 [kylin_v11_dkms.md](kylin_v11_dkms.md)；
- kmod 探针与 musl 调试见 [kmod_musl_probe.md](kmod_musl_probe.md)；
- OpenHarmony 内建集成见 [ohos_kernel_integration.md](ohos_kernel_integration.md)。
