# 银河麒麟 V11（kysec/ostree）DKMS 安装与内核升级

本文说明 `liblasx2lsx-dkms` 在银河麒麟 V11（kysec/ostree 加固系统）上的安装、
kysec 标签持久化以及内核升级后的自动重建与验证。

## 1. DKMS 与 kysec 标签机制

- 包内提供 `kmod/dkms.post_install` hook，通过 `dkms.conf` 的
  `POST_INSTALL="dkms.post_install $kernelver"` 在每次 DKMS 安装
  （包括内核升级触发的 autoinstall）后执行；
- hook 为 `/lib/modules/<kver>/updates/dkms/lasx2lsx.ko` 设置
  `kysec exectl=verified`（依次尝试 `verified`、`trusted`、`kysoft`），
  使 ksaf 允许模块加载；
- `kmod/debian.postinst.in` 在安装期遍历 `/lib/modules/*` 中所有带 headers 的内核
  逐一执行 `dkms install --force`，构建后同样设置 kysec 标签作为兜底；
- 无 `kysec_set` 的非麒麟系统或非 DKMS 安装路径下 hook 安静跳过，不阻断安装。

## 2. 安装（正式维护模式）

麒麟 V11 Normal Mode 下 `/usr`、`/lib/modules` 只读，且本地未签名 deb 会被
Kylin dpkg 签名插件拒绝，因此安装/卸载需进入正式维护模式：

```bash
# Normal Mode 下进入维护模式（需重启生效）
mm-cli -o
# 重启进入 Persistent Maintain Mode 后安装本地 dkms 包
sudo dpkg -i liblasx2lsx-dkms_<version>_loong64.deb
# 安装完成后保存并退出维护模式（需重启回到 Normal Mode）
mm-cli -c -a
```

若安装本地未签名 deb：维护模式下先备份 `/etc/dpkg/dpkg.cfg`，临时注释
`allow-kylinsign`/`verify-kylinsign` 两行，执行 `dpkg` 后立即恢复备份并核对
md5 一致；不要保留修改后的配置继续使用系统。

正常流程应先安装 `liblasx2lsx-dkms`，再安装/升级内核，以便安装新内核包时真实触发
`/etc/kernel/postinst.d/dkms` 的 autoinstall。若系统存在遗留的
`/opt/system/lib/modules` 目录导致 Kylin DKMS 补丁 `depmod -b /opt/system/`
失败，需在维护模式下先迁移该目录后再执行 `dkms autoinstall -k <new-kver>`。

### 2.1 临时维护模式（图形界面点击 Logo 进入）

除 `mm-cli -o` 的正式维护模式外，V11 桌面也可通过图形界面进入临时（实时）维护模式，适合一次性安装/验证：

1. 先保存当前正在编辑的文件；
2. 右键桌面上的“计算机”图标，选择“属性”（弹出系统信息窗口；部分版本入口在“关于/系统信息”页）；
3. 在该窗口内用鼠标连续点击“麒麟软件”小 Logo 图标 5 次，右侧菜单会出现“维护模式”选项；
4. 打开“维护模式”开关，按提示确认并输入当前用户密码，系统会自动注销；重新登录（或按提示重启）后进入维护模式；
5. 用 `mm-cli -s` 确认显示 `Maintain Mode`（`mm-cli -s -t` 可查看维护模式类型）。

退出临时维护模式：

- 先尝试常规保存退出：

  ```bash
  sudo mm-cli -c -a
  ```

- 若在实时/临时维护模式下执行 `mm-cli -c -a` 报错 `Exiting realtime maintain mode is not supported`，改用 D-Bus 关闭维护模式（返回 `true` 后 `/usr` 恢复只读）：

  ```bash
  sudo busctl call com.kylin.MaintainMode /com/kylin/MaintainMode/Object \
      com.kylin.MaintainMode.interface CloseMaintainMode s "all"
  ```

  随后 `reboot` 回到 Normal Mode。

> 注意：部分 V11 2603 版本或定制镜像中，点击 Logo 5 次的入口可能不可用（或在“关于”页而非“属性”页）；此时使用 `sudo mm-cli -o` + 重启进入正式维护模式，或通过 ukui 控制面板的维护模式入口切换。

## 3. 内核升级验证

```bash
# 当前内核与新内核均应显示 installed
dkms status | grep -E 'lasx2lsx|loongvpu|yt8531'

# kysec 标签与可加载性
kysec_get -n exectl /lib/modules/$(uname -r)/updates/dkms/lasx2lsx.ko
kyexectl-verify -f /lib/modules/$(uname -r)/updates/dkms/lasx2lsx.ko -t m
# 预期 exectl 为 verified，kyexectl-verify 返回 0

# 重启进入新内核后
systemctl status lasx2lsx
lsmod | grep lasx2lsx

# 运行 kmod 测试（需在测试二进制所在目录执行，test_lasx_suite 内部使用相对路径）
env -i ./test_lasx_raw_ri
env -i ./test_lasx_suite
env -i ./test_lasx_static
env -i ./test_lasx_fork
env -i ./test_lasx_regs
```

安装/升级后确认 `/etc/dpkg/dpkg.cfg` 已恢复原内容；Normal Mode 下 `mm-cli -s`
应显示 `Normal Mode`，`/lib/modules/<new-kver>/updates/dkms/` 下模块标签均为
`verified`。

## 4. 相关文档

- 内核模块原理与兼容性见 [README.md](../README.md) 的按需加载内核模块章节与
  [development.md](development.md)；
- 旧世界老内核（麒麟 V10 / UOS 20）DKMS 兼容见 [old_world_dkms.md](old_world_dkms.md)；
- kmod 探针与 musl 调试见 [kmod_musl_probe.md](kmod_musl_probe.md)；
- OpenHarmony 内建集成见 [ohos_kernel_integration.md](ohos_kernel_integration.md)。
