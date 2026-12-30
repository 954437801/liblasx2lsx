# kmod + musl 程序级指令探针（单指令 / 两指令 / 三指令）

目标：在 musl 用户态 + `lasx2lsx.ko` 接管的环境里，用**一条序列一个静态探针**判定
「是否被接管 / 结果是否正确 / GPR 是否被写坏 / 卡死在第几步」，并定位到具体指令与步骤。

## 现场只读纪律

目标机可能同时被其他人使用，探针运行遵守：

- **不改模块参数**（`interpret_mode`、`dbg_trap_limit`、`enable_runtime` 一律只读）；
- **不重启/重载模块**，不触发 UI、不启停应用、不播放视频；
- 只在 `/data/local/tmp/probes/` 写探针与临时标记文件，跑完删除 `marks.tmp`；
- 重复验证用 `--no-push`，避免反复覆盖目标机文件。

## 目录与命名

```
tests/probes/
├─ probe_common.h        标记 / 快照 / 断言宏（汇编版）
├─ probe_data.h          共用 .bss（三档共用）
├─ probe_c.h             C 版协议：标量参考 + 向量执行自校验
├─ probe_thread.h        clone/sched_yield 原语（无 libc 多线程）
├─ src/one/              单指令（10）
├─ src/two/              两指令（7）
├─ src/three/            三指令 / 循环体 / 跨页（6）
├─ src/vec/            算术/逻辑/移位/比较/浮点/转换/置换/接管/多线程（54）
├─ run_probes.sh         运行器（本机 / hdc / --group）
└─ remote_run.sh         目标机侧执行器（toybox 兼容）
```

产物：`build/probes/{one,two,three}_<名>`，例如 `build/probes/two_xvst_std`。

## 形态

- `-nostdlib -static`、`ET_EXEC`、e_flags 新世界 `0x43`，只走 `write`/`exit_group`。
- 操作数缓冲 32B 对齐；栈切到自备区；结果读回只用标量指令。
- 指令直接写助记符（binutils ≥ 2.42 支持 LASX），构建前用
  `loongarch64-linux-gnu-objdump -D -b binary -m loongarch` 核对编码。
- `vec/` 档为 C 探针：**标量 C 运算算期望值，向量指令算实际值**，逐 8 字节比对；
  编译加 `-ffreestanding -fno-builtin -fno-tree-vectorize -fno-math-errno`，避免
  自动向量化与 libm 依赖。缺失指令的接管探针只验证「能否执行」（PASS / rc=132）。

## 探针清单

单指令 10（`one/`）：

| 探针 | 指令 | 判定 |
|---|---|---|
| `xvst` | `xvst $xr0,$a1,32`（0x2cc080a0，现场同款） | 落点 + 未波及 + GPR |
| `xvst_ua` | 同上，基址 `buf+1` | dump 缓冲看落点（不报错就是差异） |
| `xvstx` | `xvstx $xr0,$a1,$a2`（0x384c18a0） | 索引存储落点 + GPR |
| `xvstelm` | `xvstelm.d $xr0,$a1,0,0` | 单元素落点 + 未波及 |
| `xvld` / `xvld_ua` | `xvld $xr0,$a1,32` | 不崩 + GPR + 内存未被误写 |
| `xvldx` | `xvldx $xr0,$a1,$a2` | 同上 |
| `xvldrepl` | `xvldrepl.d $xr0,$a1,0` | 同上 |
| `xvpickve2gr` | `xvpickve2gr.d $a0,$xr0,0` | GPR 比对跳过 r4 |
| `xvldi` | `xvldi $xr0,0` | 基线 |

> 读方向的单指令只判「不崩 + GPR 不变 + 内存未被误写」：向量读结果必须落地才能比对，
> 落地就变成两指令；内容正确性由 `two/xvld_xvst`、`two/xvld_xvpick` 承担。

两指令 7（`two/`，基址/索引全程用 `$a1`/`$a2`）：

| 探针 | 序列 | 意图 |
|---|---|---|
| `xvst_std` | `xvst` → `st.d $a0,$a1,0` | 复刻现场「向量写后标量写崩在 0x20」 |
| `xvstx_ldd` | `xvstx` → `ld.d $a0,$a1,0` | 索引存储后同基址读 |
| `xvld_xvst` | `xvld` → `xvst $xr0,$a3,0` | 拷贝，逐 qword 比对 |
| `xvldi_xvst` | `xvldi` → `xvst,$a1,32` | 常量清零后存 |
| `xvst_xvpick` | `xvst` → `xvpickve2gr.d` | 存后用标量读向量寄存器 |
| `xvld_xvpick` | `xvld` → `xvpickve2gr.d` | 读入后 lane0 落地校验 |
| `xvst_xvst` | `xvst(0)` → `xvst(32)` | 同基址两次写 |

三指令 6（`three/`）：

| 探针 | 序列 | 意图 |
|---|---|---|
| `xvld_xvst_std` | `xvld` → `xvst` → `st.d` | 最贴近现场崩溃形态 |
| `xvldi_xvst_xvld` | `xvldi` → `xvst(0)` → `xvld(0)` | 写后立刻读回 |
| `xvst3` | `xvst(0)` → `xvst(32)` → `xvst(64)` | 连续三条同基址 |
| `xvstx_xvst_std` | `xvstx` → `xvst` → `st.d` | 索引 + 直接 + 标量 |
| `xvst_loop8` | 循环 8×：`xvst $xr0,$a1,0` + `$a1+=32` | 块级翻译复用；cold/hot 各跑一遍同一循环体，覆盖 256B，guard 区 256B..320B 保持 `0xAA` |
| `xvst_pagecross` | `xvst $xr0,$a1,0`，`$a1 = g_buf_page+4088` | 4KB 页尾前 8B 起写 32B 跨页；逐 8B 校验前 8B / 后 24B 落点 |

> `xvst_loop8` / `xvst_pagecross` 用 `FILL_AA_BUF`（标量循环填 `0xAA`）与
> `EXP_*_B`（缓冲由调用方指定）宏，共用数据区新增 `g_buf_loop`(320B) 与
> `g_buf_page`(4KB 对齐 + 8KB)；后者带启动页对齐自检，不对齐直接报 `FAIL(data) step=0`。

算术/浮点/转换/置换/接管/并发 54（`vec/`，C 探针）：

| 文件 | 覆盖指令 | 用例数 |
|---|---|---|
| `arith_add` | xvadd.b/h/w/d | 4 |
| `arith_sub` | xvsub.b/h/w/d | 4 |
| `arith_mul` | xvmul.h/w/d、xvmuh.hu/wu | 5 |
| `arith_minmax` | xvmax.b、xvmin.hu、xvmaxi.w、xvmini.d、xvneg.b | 5 |
| `arith_xvadd_w` | xvadd.w（首个 C 探针，含 INT32_MAX/MIN 环绕） | 1 |
| `logic_bitwise` | xvand.v / xvor.v / xvxor.v / xvnor.v / xvandn.v / xvorn.v | 6 |
| `shift_imm` | xvslli.b/h/d、xvsrli.w/b、xvsrai.w | 6 |
| `cmp_basic` | xvseq.b/w、xvslt.w、xvsle.hu、xvseqi.b、xvslti.w | 6 |
| `fbasic_add` | xvfadd.s/d | 2 |
| `fbasic_muldiv` | xvfmul.s/d、xvfdiv.s/d | 4 |
| `fbasic_unary` | xvfsqrt.s/d | 2 |
| `fbasic_minmax` | xvfmax.s、xvfmin.d | 2 |
| `fma_madd` | xvfmadd.s/d、xvfmsub.s、xvfnmadd.d | 4 |
| `fcmp_basic` | xvfcmp.ceq.s、xvfcmp.clt.d、xvfcmp.cun.s | 3 |
| `conv_fp` | xvfcvtl.d.s、xvfcvth.d.s | 2 |
| `conv_int` | xvftintrz.w.s、xvftintrz.l.d、xvffint.d.l | 3 |
| `conv_ext` | xvexth.w.h、xvexth.d.w | 2 |
| `perm_ilv` | xvilvl.w、xvilvh.w、xvpackev.b、xvpickev.w | 4 |
| `mt_xvst` | 4 线程：独立基址各写 128 次 + 同基址并发写 128 次 | 2 阶段 |
| `tctx_pressure` | mmap→xvst→munmap 400 轮 + clone→xvst→exit 128 轮 | 2 阶段 |
| `miss_*`（34） | `doc/missing_instructions.txt` 的 38 条未实现清单（除 `xvfcmp.cond.d/s` 汇编器不支持） | 34 |

> `miss_*` 只判「能否执行」：PASS = 已接管；rc=132 = 真实 SIGILL。生成器见 `tmp/probes-missing/gen.sh`。
> 已发现的 LoongArch 特殊语义（C 参考已按此写）：`xvexth` 取**每个 128 位半区的高半**；
> `xvfcvtl/cvth` 与 `xvilvl/vh`、`xvpackev`、`xvpickev` 均按 128 位分段；`xvandn/orn` 不对称
> （`~vj&vk` / `vj|~vk`）；`xvfnmadd = -(a·b)-c`。

## 标记协议（fd=3 单字节）

| 标记 | 含义 |
|---|---|
| `A` | 启动 |
| `1`/`2`/`3` | 第 k 步开始（cold / hot 两阶段复用同一编号） |
| `G` | 该步执行前 GPR 快照已落盘（32 个 GPR，r30 为探针暂存不入快照） |
| `B`/`E` | cold 阶段本步指令前/后 |
| `b`/`e` | hot 阶段本步指令前/后 |
| `X` | 其后紧跟 96 字节操作数缓冲原样 dump |
| `P` | PASS |
| `F` | FAIL，随后 24 字节记录：`[0]='F' [1]=kind [2]=step [3]=idx低8位 [4..7]=idx(32位) [8..15]=pre [16..23]=post` |

`kind`：`G`(71)=GPR 错（`idx` 是寄存器号）；`D`(68)=数据错（`idx` 是缓冲偏移）。
`idx` 以 `[4..7]` 的 32 位小端值为准（跨页 `off` 可 > 255，`[3]` 仅为兼容旧解析）。

退出码：`0` PASS；`1` 结果错或 GPR 污染；`132` 未接管（真实 SIGILL）；`137` 超时；`135/139` SIGBUS/SIGSEGV。

判读：
- 只有 `A/1..3/B` 无 `E` → 卡在该步指令执行（trap/翻译）
- 有 `E` 无 `P` 且带 `F` → 定位到 `step` 与 `reg/off`
- cold 通过、hot 失败 → 片段/块复用问题（`interpret_mode=off` 下应退化）

## 用法

```sh
make probes                                        # 全建（one+two+three+vec）
make probes-one / probes-two / probes-three / probes-vec   # 分档构建
tests/probes/run_probes.sh --qemu "qemu-loongarch64-static -cpu la464"   # 本机自检
tests/probes/run_probes.sh --hdc IP:8710           # 下发并在目标机跑
tests/probes/run_probes.sh --hdc IP:8710 --no-push # 现场只读，用已有二进制
tests/probes/run_probes.sh --group two             # 只跑某一档（one|two|three|vec）
```

输出一行一探针：`探针 / 退出码 / 最后标记 / 结论 / 计数器增量 / dmesg 命中`；
失败行给出 `step` 与 `r<reg>` 或 `off`、前后值。

## 本机自检结果（QEMU la464）

```
one_*    10/10 PASS
two_*     7/7  PASS
three_*   6/6  PASS
vec_*    50/54 PASS   （xvfrecipe.d/s、xvfrsqrte.d/s → SIGILL，QEMU la464 本身不支持）
```

`one_xvst_ua` / `one_xvld_ua` 在 QEMU 上不触发对齐异常，落点按字节精确（`buf+33..64`）。

负向自检：去掉 `FILL_AA_BUF` 预填后，`xvst_loop8` 报 `off=256`、`xvst_pagecross` 报
`off=4072`（均为 guard / 未波及区非 `0xAA`），证明断言链路与 32 位 `idx` 都生效。

## 现场结果（3B6000M / OH 6.1.0，`interpret_mode=off`、`enable_runtime=Y`）

### 四档全量（77/77 PASS）

| 档位 | 结果 | 计数器（itc/up 增量） |
|---|---|---|
| `one`（10） | 10/10 PASS | `xvld/xvldx/xvldrepl/xvldi/xvld_ua/xvpickve2gr/xvst_ua` +2；`xvst/xvstx/xvstelm` +3 |
| `two`（7） | 7/7 PASS | `xvldi_xvst/xvld_xvst/xvld_xvpick/xvst_std/xvstx_ldd` +2；`xvst_xvpick/xvst_xvst` +3 |
| `three`（6） | 6/6 PASS | `xvld_xvst_std`/`xvst_pagecross` +2/+3；`xvldi_xvst_xvld`/`xvstx_xvst_std` +3；`xvst3` +4；`xvst_loop8` +17 |
| `vec`（54） | 54/54 PASS | 18 个语义探针按用例数 +2…+24；`miss_*` 均为 +5；`mt_xvst` +2048（4×128×2×2）；`tctx_pressure` +1056（400×2+128×2） |

计数器增量与各探针的 LASX 指令条数逐一吻合，`passthrough`/`sigill` 恒为 0，
说明全部走了解释器路径且没有回退。跑完这批 dmesg **无新增** `r5-suspect`/`xvst-suspect`/`rt-fault`。

> `xvst_loop8` 的 `itc+17` = `xvldi` 1 条 + cold 8 次 + hot 8 次，精确证明循环体在两阶段
> 各执行了 8 次（若块复用后少跑/多跑，计数与落点会同时不一致）。

### 未对齐基址（`one_xvst_ua`）

基址 `buf+1`、32B 向量写：现场**不报错**，按字节精确落在 `buf+33..64`：

```
00000000000000aa  (buf+32, 仅高字节被写)
0000000000000000  (buf+40/48/56)
aaaaaaaaaaaaaa00  (buf+64, 仅低字节被写)
```

与 QEMU 行为一致，说明仿真比硬件宽容（硬件预期 `BUS_ADRERR`）。这也是
现场 `av_codec_service SIGBUS` 的一个可疑面：仿真未复刻对齐陷阱。

### 跨页存储（`three_xvst_pagecross`）

基址 `g_buf_page+4088`（4KB 页尾前 8B）、写 32B 跨页：现场 **PASS，退出码 0（无 SIGBUS）**，
itc+3（`xvldi` 1 + cold 1 + hot 1）。逐 8B 断言确认：

```
[4088,4096)  零   # 第 1 页尾 8B
[4096,4120)  零   # 第 2 页首 24B
[4072,4088) / [4120,4136)  0xAA   # 两侧未被波及
```

结论：仿真把非 32B 对齐、且跨 4KB 页的向量存储按字节精确拆分落地，既无 `BUS_ADRERR`
也无越界。硬件在此形态预期陷阱，因此 **「跨页 + 非对齐」是仿真与硬件行为差异的第二个面**
（第一个是 `one_xvst_ua` 的页内非对齐）。

### 关键发现：`missing_instructions.txt` 已过时

38 条「未实现」指令逐条探针（`vec_miss_*`）在现场**全部 PASS**：

- 34 条被接管并执行完成（itc+5、sig+0）；
- 4 条（`xvfrecipe.d/s`、`xvfrsqrte.d/s`）QEMU la464 不支持（SIGILL），
  但现场 emu **能接管执行**——说明仿真实现比 QEMU 参考更全。

结论：`doc/missing_instructions.txt` 与当前 `src/emu` 实现已不一致，需用覆盖率工具重新生成。
注意：`miss_*` 只验证「不崩」，不校验结果值；结果正确性需后续补语义参考。

### 重大发现：现场内核 syscall 会清零 caller-saved `t0-t8`

用最小隔离探针（设置 t0-t8 与 s2 → 调 syscall → 回读）：

| 寄存器 | QEMU la464 | 现场 3B6000M |
|---|---|---|
| `$s2`（r22, callee-saved） | 保持 | 保持 |
| `$t0`–`$t8`（r12–r20, caller-saved） | 保持 | **全部变 0** |

`getpid` 与 `sched_yield` 结果一致，是通用 syscall 路径而非个别调用。
按 Linux syscall ABI，除 a0（返回值）外所有寄存器都应保持；现场内核清零 t0-t8
属于平台级差异（疑似内核 LASX 补丁修改了 syscall 返回路径）。

影响与关联：

- 任何「跨 syscall 使用 t0-t8」的代码在现场都会崩。glibc/musl 的 syscall 是纯汇编、
  不跨 syscall 持有 t 寄存器，所以普通程序不中招；但**未声明 clobber 的 C 内联汇编**
  会中招——`tctx_pressure` 第一版就是这样被自己的 bug 打崩的（GCC 把 `g_seed`
  地址留在 `$t6` 跨 syscall）→ `xvld` 基址变 0 → `rt-fault addr=0x0`、`ra=0x2b`。
- 现场 `av_codec_service` 的 `rt-fault addr=0x0/0x20` 与 rt 内 `ra=0x2b`（非法返回地址）
  形态高度吻合：如果 rt 或其依赖的代码同样依赖 t 寄存器跨 syscall，就会重现该崩法。
  这是目前最具体的可疑根因，建议优先核查内核 syscall 返回路径与注入的 rt 是否
  跨 syscall 使用 t0-t8。

### 压力验证

20 轮 × 5 探针（`one_xvst`/`two_xvst_std`/`three_xvld_xvst_std`/`one_xvstx`/`three_xvst3`）= 100 次：

```
rounds=20 total=100 fail=0      itc_delta=280 (=20×14，与指令总数精确吻合)
```

压测期间 dmesg 仅 `probe-installed`，无 `r5-suspect`/`rt-fault`；`marks.tmp` 已清理。

### 首轮（旧名单指令探针，已并入上表）

| 探针 | 结论 | 计数器 | 说明 |
|---|---|---|---|
| `probe_xvst`（旧名） | PASS | itc+3 up+3 | 对齐基址 cold/hot 均正确，GPR 零差异 |
| `probe_xvstx`（旧名） | PASS | itc+3 up+3 | 基址+索引均未被写坏 |
| `probe_xvsta`（旧名） | PASS(buf) | itc+2 up+2 | 未对齐基址不报错，按字节精确写到 `buf+33..64` |

结论：**单/两/三指令粒度、含同基址「向量写 + 标量写」组合，在现场纯解释器模式下全部正确**，
`$a1`/`$a2` 不被污染、向量结果落点与内容正确、GPR 零差异。现场 `r5-suspect`/`rt-fault`
仍需更长上下文才会暴露，已排除的参数见下一节。

## 实现要点（踩过的坑）

- `STEP_PRE` 必须**先快照再写标记**：`MARK` 用 `a0/a1/a2/a7` 发系统调用，后快照会把
  被污染的 `$a1` 当成真实基址存下来（曾导致 `xvst` 写到别处、缓冲全 0xAA）。
- 指令自身的「正当写入寄存器」（如 `xvpickve2gr` 写 `$a0`）要用 `STEP_DIFF_N` 跳过，
  且读回值必须在 `CE`（写标记）之前寄存到别的寄存器，否则会被系统调用覆盖。
- 目标机 toybox 没有 `tr`/`awk`/`hexdump`；`remote_run.sh` 只用 `cat/od/grep/tail`，
  fd 重定向必须写 `3>`；`od` 要带 `-v`，否则重复行被折叠成 `*`。
- 计数器可能因他人重载模块归零，runner 会标注「计数归零/模块重载」。

## 已排除的假设

| 假设 | 结论 | 依据 |
|---|---|---|
| 单条 `xvst` 会污染 `$a1`/`$a2` | 否 | `one_xvst`/`one_xvstx` GPR 零差异 |
| 向量写后同基址标量写会崩 | 否 | `two_xvst_std`、`three_xvld_xvst_std` PASS |
| 连续多条向量写失效 | 否 | `two_xvst_xvst`、`three_xvst3` PASS |
| 写后立刻读回内容错 | 否 | `three_xvldi_xvst_xvld`、`two_xvld_xvst` PASS |
| 索引写（`xvstx`）算错地址 | 否 | `one_xvstx`、`three_xvstx_xvst_std` PASS |
| 冷热两阶段不一致（片段复用） | 否 | 全部探针 cold/hot 同结论 |
| 循环体内 8 次向量写会被合并/跳过 | 否 | `three_xvst_loop8` itc+17、256B 全部落地、guard 未动 |
| 跨 4KB 页的向量写会越界或崩 | 否（仿真） | `three_xvst_pagecross` PASS、无 SIGBUS、逐 8B 落点精确 |
| 算术/浮点/转换/置换结果错 | 否 | 18 个 `vec` 语义探针（共 61 个用例）全部 PASS |
| “未实现”清单里的指令真的未实现 | 否 | 34 个 `miss_*` 现场 PASS（itc+5、sig+0） |
| 多线程（4 线程并发 xvst）会污染基址/撕裂 | 否 | `mt_xvst` PASS，itc+2048 |
| tctx 复用（`tctx_reused` 4→258）后地址记账错 | 否 | `tctx_pressure` PASS，itc+1056 |

注：压测中偶见的 `r5-suspect ... insn=00000881 comm=one_xvst` 是 `movgr2scr $scr1,$a0`
（LBT SCR 绑定路径）被 `$r5<64KB` 启发式误报，不是数据错误。

## vec 档扩展：复现清单第 3-6 条（2026-12-11，box30 物理机）

验证环境换为 **box30**（3B6000M/4，新世界 6.6.0-loong64-desktop，`ssh root@box30`），
`run_probes.sh` 新增 `--ssh HOST` 通道（推送+执行同 hdc 路径）；ko 在 box30 本机编译。
现场 hdc 通道已于 2026-12-11 恢复（盘符 `DATA_4T`→`DATA_4T1`，见环境.txt）。

### 现场结果（鸿蒙 3B6000M / kernel 6.6.101，新 ko）

**80 PASS + 1 预期 FAIL**（`vec_syscall_regs`）、0 TIMEOUT / 0 SIGNAL —— 与 box30
基线完全一致。

首轮曾出现 `vec_signal_chain` SIGNAL(SIGSEGV)：现场 ko 是 13:52 构建，早于
当日 16:52 的 SA_NODEFER 修复与 17:01 的 Kbuild 依赖修复 —— **旧 ko 缺
SA_NODEFER，嵌套 fault 致命**。按环境.txt 记录的交叉构建命令重建 ko
（srctree/objtree 分离 + 鸿蒙工具链 + 命令行 `ARCH=loongarch`）后重载，
signal_chain PASS itc+202（与 box30 精确一致），全量回到 80+1。

### 第 3 条：信号嵌套（`vec_signal_chain`，PASS itc+202）

- 策略 B：不与 rt 争抢 handler —— 先让 rt 装 `rt_fault_probe`（保存我们的
  handler 为 prev），信号经 rt handler **链式转发**到 `chain_handler`，处理后
  验证 SIGSEGV/SIGBUS handler 仍归 rt（`rt_probe_ensure` 不被顶掉）。
- handler 内再触发 fault（嵌套，命中 66 次精确校验）+ handler 内执行 `xvst` 均通过。
- 修复 1：`ucontext::sc_pc` 实测偏移 **176**（`sc_regs[32]` @184；asm-generic
  头推算的 40 是错的，kmod 注释 + rt-fault-uc q22 双重实锤）。
- 修复 2：rt 的 fault handler 原 flags=4 无 `SA_NODEFER`，handler 内嵌套 fault
  致命 → `lasx_rt_glue.c` 改 `4UL | 0x40000000UL`。
- 修复 3（真 bug）：`kmod/Kbuild` 显式声明 `lasx_rt_blob.o: lasx_rt.bin` ——
  `.incbin` 文件依赖不被内核构建跟踪，改 rt 后 blob.o 不重编、ko 静默带旧 blob。

### 第 4 条：rt 绑定路径（`vec_rt_binding`，PASS itc+834）

- SCR1/2/3 只读不变量（每次 trap 重设 scr2）、`stx.d` 基址复刻 64 轮、
  FCSR/FCC 往返、256 轮高密度 trap 下寄存器保持。
- 静态审查结论：**rt 的 t 寄存器使用安全** —— glue.c 全部 18 处 syscall 走
  `raw_syscall6`（已声明 t0-t8 clobber），entry.S 无 syscall、用 s0（callee-saved）
  保存 trap frame；JIT 不发 syscall。本轮暴露的坑均在探针侧（probe_c.h 已补 clobber）。

### 第 5 条：`interpret_mode=default` 对照（完成）

热改 `/sys/module/lasx2lsx/parameters/interpret_mode` 为 default（usedef+loop+frag）
后全量 vec 全 PASS、itc 骤降（JIT 符合预期）、**无 SIGBUS/对齐陷阱复现**；
已改回 off。原「下一步」第 4 条（需现场许可）就此关闭。

### 第 6 条：指令流回放（`vec_replay`，PASS itc+35，dmesg 命中 7）

种子 64 条（3 条现场 dmesg 真实指令 + 61 条汇编器提取，`tmp/probe-replay/gen_seeds.sh`
生成带反汇编注释的 `replay_seeds.h`）。回放模型：写 RWX slot 页 → 设置 GPR 操作数
窗口（基址/目的值）→ `jirl $zero` 跳入执行 → 尾部 `jr $r13` 回快照 → 除指令自身
rd 外窗口寄存器逐一比对（现场 rt-fault 基址被打成 0 即此失效形态）；
`executed>=20` 下限自检防全被 skip 假绿。

本轮踩到并修复的**三个框架 bug**（均为探针自身，非 rt）：

1. **`jirl` 编码写错**：手写 `0x034001a0`（不存在的编码）被执行为 ALU 指令，
   pc 滑到 slot+8 SIGILL；权威编码 = `0x4c000000|(N<<5)`（objdump：`ret`=`0x4c000020`）。
   同时跳转改 `jirl $zero`（不链接）——链接版会把返回地址写进窗口基址 $r1，
   使 `xvst $xr3,$ra,16` 写到只读 text（上一轮崩因）。
2. **指令位段解析反了**：objdump 实测所有格式统一 `rd=[4:0]`、`rj=[9:5]`、
   第三操作数/移位量=`[14:10]`；原按 `rd=[14:10]` 解析与 rk 互换，导致
   `ld.d $a1,$ra,0` 被误判 rd=0、把指令自身目标 r5 纳入校验而误报 FAIL。
3. **野地址访存需跳过**：`xvldx` 双基址相加 base+base 必溢出 → 装
   SIGSEGV/SIGBUS handler（pc+4 跳过，装在 rt 之前由 `rt_probe_ensure` 链式保存），
   指令不生效、GPR 窗口照常由 trap 恢复并校验。

### syscall 返回路径画像（box30 / 6.6 新世界内核）

`vec_syscall_regs` 位图实测：**t0-t8（r12-r20）9 个被 syscall 清零**（diff
`0xFF800`），其余 21 个寄存器（ra/tp/fp/a1-a7/s0-s9/sp）全部保持 —— 与旧世界
现场画像**完全一致**。结论：这不是 vendor 补丁回归，而是上游内核 syscall 返回
本就不恢复 caller-saved；已文档化为「跨 syscall 不可用 t0-t8」。探针侧
`probe_c.h` 的三个 syscall 原语已补 t0-t8 clobber（防御性）。该行 FAIL 为
**预期证据**，计入全量时应保留。

### box30 全量基线（2026-12-11）

**80 PASS + 1 预期 FAIL**（`vec_syscall_regs`）、0 TIMEOUT / 0 SIGNAL。
现场（鸿蒙 hdc）同为 80+1，两环境基线一致。

## 下一步

1. ~~核查现场内核 syscall 返回路径为何清零 `t0-t8`，并检查注入的 rt
   是否跨 syscall 使用 t 寄存器~~ —— 已闭环：box30/6.6 实测画像与现场一致
   （上游内核本就不恢复 caller-saved，非 vendor 回归）；rt 静态审查安全
   （全走 raw_syscall6 带 clobber）。详见「syscall 返回路径画像」与第 4 条。
2. 对 34 个 `miss_*` 指令补语义参考（当前只判「不崩」），并同步铲除
   `doc/missing_instructions.txt` 的过时条目。
3. 现场复现故障时，用 `probe-installed comm=` 把探针进程与故障进程对齐（`target_comm`）。
4. ~~若要复刻对齐陷阱差异（页内非对齐 / 跨页），需要 `interpret_mode=default`
   做对照~~ —— 已完成（见「第 5 条」），无对齐陷阱复现。
5. 若后续换成有 LASX 的机器（如 3A6000），用同一批探针做硬件基线，直接对比仿真与硬件。

## 视频播放崩溃深挖（2026-12-11/12，hdc 现场 + box30 对照）

浏览器（MuJie/arkweb libffmpeg）播放 2.2GB H.264 BD 时 render 进程崩溃。
本轮在纯仿真（`interpret_mode=pure_emu`/getter 显示 `off`）下逐层定位。

### 双环境基线（探针 81 个）

`run_probes.sh --ssh root@box30`（新世界 glibc 物理机）与 `--hdc 192.168.110.21:8710`
（OHOS musl 现场）全量结果**完全一致：80 PASS + 1 预期 FAIL**（`vec_syscall_regs`）。
探针层面未发现 musl/glibc 差异。

### ucontext 偏移：glibc 头与 OH-gcc 头均实测一致（排除）

- `loongarch64-linux-gnu-gcc-14` 与 OHOS `loongarch64-unknown-linux-gnu-gcc`
  分别编译 `uc_offset.c`（qemu 运行）：`__pc@176`、`__gregs@184`、`__gregs[5]@224`，
  与 kmod 硬编码 184 及 rt blob `ld.d $s3,$t1,184` **三方一致**。
- 现场崩溃 ucontext 的 `q21@168=0xaaaaaaaaaaaaaaaa`（arkweb sigaltstack 填充）与
  探针 ucontext 的 `q21=0` 差异为**结构 padding/信号栈内容，非布局错位**（不被读取字段）。
- 结论：**“C 读与 kmod 读同地址不同值”的偏移假设排除**。

### xvst-suspect 读回对照（recheck）机制

`xvst_dbg_report` 在超调用前对同一槽位二次读取（`$a4`），kmod 打印
`mem`（仿真入口首读）/`recheck`（报告前再读）/`uc.gregs[rj]`（内核侧读）三方：

```
xvst-suspect ... mem=6 recheck=6 uc.gregs[rj]=6 g0=0 g18=7c46
```

三方完全一致 → **读取路径无误，小值是 ucontext 真值**（上一轮 0 vs 大值矛盾
为偶发，未再复现；g0=0、g18 非零证明 kmod 读路径健康）。同时新增
`tctx=` 字段确认 rt 私有栈 `uc = tctx + 0xfb40`（entry.S 60KB 栈区）。

### 崩溃点 binutils 权威反汇编（libffmpeg.so）

`.text` VMA = file off + 0x4000；运行时 base 由 pc 低 16 位反推。

```
# av_packet_ref+0x140（崩溃三连，pc 低12位 e35c/e360/e364）
9e350: ld.d  $a0, $fp, 0        # 对象
9e354: ld.d  $a0, $a0, 8        # 缓冲指针
9e358: add.d $a1, $a0, $s2      # a1 = buf + s2   (s2 = r25)
9e35c: xvldi $xr0, 0
9e360: xvstx $xr0, $a0, $s2     # [buf+s2] 正常 → 不崩
9e364: xvst  $xr0, $a1, 32      # ← 崩溃指令 2cc080a0

# av_grow_packet+0xd0（pc 低12位 d8f0/d8f4/d8f8，r5 小值是 len 合法）
9d8ec: add.d $a2, $a0, $a1      # a2 = buf + len
9d8f0: xvldi $xr0, 0
9d8f4: xvstx $xr0, $a0, $a1
9d8f8: xvst  $xr0, $a2, 32      # rj = r6
```

**修正**：早期“xvstx 不崩但 xvst 崩”悖论的解：两指令基址不同——
xvstx 用 `$a0`（正常缓冲指针），xvst 用 `$a1`（=add.d 结果，异常时为 6）。

### 崩溃形态一：a1=6 → xvst 写 [0x26]

```
r5-suspect val=6 pc=...e360/e364 r4=<正常buf> r25=<待抓>
xvst-suspect ... mem=6 recheck=6 uc.gregs[5]=6
rt-fault addr=0x26 sc_pc=0x5000c204   # 6+32=0x26，rt 仿真 store 自身 SIGSEGV
```

- **Media 线程正常**：`a1 = buf + 0x17 / buf + 6`（`r25=s2` 为合法小偏移，
  实测 `r25=6` 时 `a1=r4+6` 精确吻合）；**ThreadPoolForeg 异常**：`a1=6`（≠buf+s2）。
- 唯一自洽解释：**TF 的 add.d(9e358) 结果未进入 a1**（未执行/被跳过），
  a1 保持进入函数前的旧值 6。
- **9e35c 原始 trap 行缺失之谜**：`tf_pc=` 字段证明 9e35c 的 redirect
  确实发生（rt 入口行 `pc=500001f0 tf_pc=...e35c`），但 `pc=...e35c` 的
  r5-suspect 行不存在——而代码顺序上 r5-suspect(1058) 在 redirect(1251) 之前，
  该行“必存在”。r5-suspect 已改为窗口（低12位 0x358..0x364 + 指令白名单）
  无条件打印仍抓不到 → **待查**（疑与 jiscr1 patch 读到 480003xx 或
  trap 双入口路径有关）。

### 崩溃形态二：执行流/上下文被栈数据污染

```
rt-fault addr=0xfffffffffffffff5 sc_pc=0xfffffffffffffff5   # -11 = -EAGAIN
rt-fault addr=0x6c7561662d74725b sc_pc=同值                 # ASCII "[rt-faul"（dmesg 日志串）
rt-fault addr=0x7f6987815c sc_pc=0x7ff0073f80(insn=290000e6) # pc 落在用户栈上执行
rt-fault-uc ... q47=6                                        # ra=6
rt-fault addr=0x100 sc_pc=0x100 / addr=0x0 sc_pc=0x0         # 低值 pc
```

- `si_addr == sc_pc == 垃圾值`：rt probe 上报的 siginfo/ucontext 内容
  是栈残留（-11、日志串、0xaa 填充）；q47(sc_regs[24]=ra)=6 表明 **ra 也被污染**。
- 与形态一同源：**寄存器/上下文被小值或栈值污染**，污染值族
  {0, 3, 4, 6, 0x26, 0x100, -11, "[rt-faul", 栈地址}。
- 单指令/两指令/三指令探针（含信号嵌套、多线程、tctx 压力）全部 PASS，
  说明污染需要**真实浏览器的高密度并发 trap + crashpad 信号链**才会出现。

### 本轮新增的 kmod 观测点（均为独立于 dbg_trap_limit 的调试输出）

| 字段 | 位置 | 用途 |
|---|---|---|
| `recheck` | xvst-suspect `$a4` | C 侧二次读，区分“值变了”vs“读错地址” |
| `tctx` | xvst-suspect | 确认 uc 所属 rt 私有栈（tctx+0xfb40） |
| `tf_pc` | r5-suspect（读 tf+0x8） | rt 返回目标 pc，定位跳过指令之谜 |
| `r25/r1/r23` | r5-suspect | s2/ra/fp 现场，解 add.d 操作数 |
| 窗口无条件打印 | r5-suspect | 低12位 0x358..0x364 + 指令白名单，抓 r5≥64K 时刻 |
| `q0/q21/q22/q23/q24/q47` | rt-fault-uc | ucontext 多偏移交叉验证 |

### 根因锁定：tctx 乒乓 reclaim（两活线程共享 rt 栈）

在 `get_or_create_tctx` 的 reclaim/new 路径与 `is_tctx_owner_alive` 加打印后，
现场抓到决定性序列（浏览器 render 进程，Media/ThreadPoolForeg 两线程）：

```
tctx-reclaim uaddr=7f6da30000 new_pid=19714(Media)    old_pid=19708(TF)    # 反复交替
tctx-reclaim uaddr=7f6da30000 new_pid=19708(TF)       old_pid=19714(Media)
xvst-suspect uc=7f6da3fb40 tctx=7f6da30000 tpid=19714 tgid=19703 comm=Media
xvst-suspect uc=7f6da3fb40 tctx=7f6da30000 tpid=19708 tgid=19703 comm=TF
```

**两个不同 tid 共享同一 tctx（rt 60KB 私有栈）与同一 suc 局部 ucontext**：
`is_tctx_owner_alive` 把**活线程**误判为死 → 对方 reclaim 改 owner →
下一次 get 查找 miss 再反向 reclaim → 乒乓。后果链：

- suc（rt 栈上的 `synth_ucontext`）被两线程并发读写 →
  **C 侧读 `mem=0` 而 kmod 读 `uc.gregs[5]=7f6e374a16` 的“同地址不同值”矛盾**（间歇复现）；
- tf.gpr 被覆盖 → **a1=6 污染 → xvst 写 [0x26] 崩溃**；
- ra/pc 被覆盖 → **栈上执行、pc=-11/"[rt-faul"/0x100 垃圾值崩溃**。

**全部崩溃形态的统一根因。**

#### box30 对照（新 ko 带诊断，2026-12-12）

box30 本机编译同套源码（rt blob + kmod）并部署，跑多线程探针：

| 探针 | 结果 | tctx 行为 |
|---|---|---|
| `vec_mt_xvst`（4 线程并发） | PASS | 4 个 `tctx-new` 各自独立，无 reclaim |
| `vec_tctx_pressure`（128 轮 clone） | PASS | 127 次 reclaim **全部合法**（`exiting=1` 或 `no-pid`，真死） |
| `vec_signal_chain` | PASS | 无异常 |

**box30（6.6.0-loong64-desktop/glibc）无法复现活线程误判**——
现场（OHOS 6.6.101）特有。`alive-check` 逐条件打印已就位，待现场 hdc
通道恢复后抓取失败条件（候选：`mm_ok`/`stime_ok`/`no-pid` 三类）。

#### 新探针系列与仿真闭环（2026-12-12 第二轮）

针对“三连 trap 恢复链是否改写 GPR”设计的探针（均在 `tests/probes/src/vec/`）：

| 探针 | 设计 | box30 结果 |
|---|---|---|
| `regcap` | 单次：全部 caller-saved 填互异 pattern → 三连 → asm 内快照比对 | PASS |
| `regloop` | regcap × 4096 轮单线程 | PASS |
| `mt_regcap` | 双线程并发 × 4096 轮 pattern 快照（复刻现场 Media/TF 形态） | PASS |
| `mt_trio`（修正后） | 双线程 4096 轮：每轮重填 0xAA → 三连 → s2/a1 当轮比对 + 字节级落点校验 | 3/3 PASS |

配套 rt 侧打点（`src/emu/lasx_mem.c` `do_lasx_emu_xvstx`）：仿真用
`UC_GPR(rk)` 若读出 off∉{6,0x17}（探针合法值集合）立即超调用上报——
实测 **count=0，仿真侧 off 全程正确**。

**结论**：修正探针 CHECK 两个设计缺陷后（① qword 粒度 want 在边界
qword 必假失败；② 跨轮重填导致上一轮正常写被当异常），box30 上
双线程高频三连的落点、s2、a1、仿真 off **全部正常**——
**box30 仿真无 bug，此前 mt_trio 的 `data_err=0x400000` FAIL 是探针
自身缺陷（qword 边界 + 反汇编确认 break 被优化为 k++ 继续，累计放大）**。

`alive-check` 逐条件（新 ko）在 box30 `tctx_pressure` 128 次回收中
**全部 `no-pid`（真死线程）**，零 `stime_ok=0`/`mm_ok=0` 误判——
再次确认活线程误判为现场 OHOS 内核特有。

**教训**：探针写跨 trap 存活的计数器/边界校验时，want 必须与 store
指令的字节粒度对齐，且每轮校验前重填基准值；否则假 FAIL 会掩盖
真问题（本轮浪费多轮迭代）。

#### reclaim_race：现场触发路径复刻（2026-12-12）

`vec/reclaim_race.c`：线程 A 长驻高频三连（持有 tctx、逐字节校验落点），
线程 B 循环 clone 短命线程 C——C 首 trap 走
`get_or_create_tctx → cands=[A] → is_tctx_owner_alive(A)`，即现场误判
发生的同一路径。

box30 结果（3 轮 + 双重验证 2 轮全 PASS）：

- `tctx-reclaim` 126-189 次/轮，**全部 `no-pid`（真死 C），A 的节点
  从未被 reclaim**——alive(A) 恒 true；
- A 的 pattern 快照与落点逐字节全过，无共享破坏。

→ **现场触发路径在 box30 上无法复现误判**，OHOS 特有结论第三次强化。

#### 防御性加固（已入码、box30 验证）

**第一层：双重校验**

`is_tctx_owner_alive` 增加双重校验：

1. **no-pid 复检**：`find_get_pid` 首次返回 NULL 时立即重查，
   二次成功则继续正常判定（挡 pid lookup 瞬态窗口）；
2. **条件失败复检**：首次判定“死”（exiting）时重验，两次一致才
   接受“死”，不一致打印 `double-check rescued (transient miss)` 并按活处理。

**第二层：alive 判定保守化（2026-12-12，不依赖现场数据的根因修复）**

静态复查 OHOS linux-6.6 源码：`task->start_time` 仅 `fork.c:2648`
（copy_process）一处赋值，patches 无改动；同进程线程共享 mm——
四条件中 `mm_ok`/`stime_ok` 对活线程不应失败。据此改判定语义：

| 形态 | 判定 | 打印 |
|---|---|---|
| `task==NULL` 或 `PF_EXITING` | 死（可 reclaim） | `alive-check -> task=.. exiting=..` |
| task 活、mm/stime 全匹配 | 活 | 无 |
| **task 活（非 exiting）但 mm/stime 不匹配** | **活（保守，不 reclaim）** | `alive-anomaly mm_ok=.. stime_ok=.. task_stime=.. comm=..` |
| no-pid（复检后仍无） | 死（可 reclaim） | `alive-check -> no-pid` |

理由：宁可泄漏一个 64KB 节点（mm 释放时统一回收），也不 reclaim
活线程正在/即将使用的 rt 栈——tctx 乒乓是现场全部崩溃形态的根因。
真死线程几乎不受影响（do_exit 先设 PF_EXITING、reap 才 detach pid，
回收主路径仍是 no-pid/exiting）。

**第三层：reclaim 前 in_rt 使用中检查**

判死的候选若其 tctx `in_rt != LASX_IN_RT_NONE`（owner 仍可能在 rt
内执行），跳过该候选改走 alloc 新节点，打印 `tctx-reclaim-skip
uaddr=.. nr=.. in_rt=.. (owner judged dead but still in rt)`——
即使 alive 误判发生，也阻断“执行中抢栈”。

**box30 回归（防御全部入码后，2026-12-12）**

- 全量 86 探针：**85 PASS + 1 预期 FAIL**（`vec_syscall_regs`，
  两遍一致）；
- dmesg 统计：`alive-anomaly`=0、`tctx-reclaim-skip`=0、
  `double-check rescued`=0（防御零误触发）；
- `tctx-reclaim` 886 次全部 `no-pid`（真死），回收功能无损；
- reclaim_race/mt_trio 全 PASS。

现场待部署后：若误判走 mm/stime 路径 → `alive-anomaly` 打印且
乒乓被阻断（修复+取证一步完成）；若走 no-pid/exiting → 逐条件
打印给出真实失败条件。

#### 受控注入验证：三层防御有效性实证（2026-12-12，box30）

新增三个验证参数（默认 0，仅验证用）：

| 参数 | 作用 |
|---|---|
| `dbg_anomaly` | 强制 stime 不匹配 → 走 alive-anomaly 保守判活路径 |
| `dbg_misjudge` | 真实检查+double-check 后强制 alive=false（绕过救援，模拟现场活线程误判） |
| `dbg_no_skip` | 旁路 in_rt reclaim-skip 防线（与 misjudge 联用复现现场崩溃） |

三组对照实验（每组 reclaim_race / mt_trio / tctx_pressure）：

| 实验 | 配置 | 结果 | 证明 |
|---|---|---|---|
| A | `dbg_anomaly=1` | 3/3 rc=0；`alive-anomaly [injected]` 打印（判活）；A 的节点从未被 reclaim（190 次回收全为死 C 链） | **第二层保守化有效**：mm/stime 异常时确实判活不 reclaim |
| B | `dbg_misjudge=1` | **9/9 rc=0**（3 轮）；`misjudge-forced` 11 次；**`reclaim-skip` 6 次拦截**（in_rt=1 执行中抢栈被拒）；其余 5 次 owner 在用户态被 reclaim（下次 trap 重分配新节点，无害） | **第三层 in_rt skip 有效**：完全误判下仍不崩 |
| C | `misjudge=1 + no_skip=1` | **reclaim_race/mt_trio 3/3 轮 SIGSEGV(139)**；`rt-fault` 320 次（`addr=0x3` 小值、`0xffffffffffffffff` 垃圾——与现场 a1=6 写 [0x26]、pc 垃圾值同形态）；单线程 tctx_pressure 3/3 rc=0（无并发共享不崩） | **skip 是必要防线；现场崩溃机制（乒乓共享 rt 栈→小值/垃圾地址→SIGSEGV）在 box30 受控复现** |

参数归零后基线恢复：4 关键探针 rc=0、全部注入/崩溃计数 0。

#### 日志总开关 `dbg_log`（常态静默，2026-12-12）

kmod 运行时打印统一收口到 `dbg_log`（0644，默认 0）：常态运行 dmesg 只保留
加载/卸载消息与 `rt-fault` 故障证据（pstore 取证依赖，不受开关控制）；
注入打印（`alive-anomaly [injected]`/`misjudge-forced`）跟随各自 `dbg_*` 注入参数。

| `dbg_log` | 打印内容 |
|---|---|
| 0（默认） | 仅加载/卸载 + `rt-fault` 主证据行（addr/pc + ucontext 摘要）；无 tctx-new/alive-check/r5-suspect/lasx-trap |
| 1 | + 关键状态事件：alive-check 系列（ratelimited）、tctx-reclaim/skip/new、probe-installed、rt-fault GPR diff（逐寄存器） |
| 2 | + 高频嫌疑打印：lasx-trap（仍受 `dbg_trap_limit` 限流）、r5-suspect（ratelimited） |

运行时热切换：`echo 1 > /sys/module/lasx2lsx/parameters/dbg_log`。

box30 验证（2026-12-12）：默认态全量 89 探针后
`dmesg | grep lasx2lsx | grep -vE "initialized|unloaded|rt-fault"` = 0 行、
回归 88 PASS + 1 预期 FAIL；`dbg_log=1` 时 tctx-new/probe-installed 恢复、
`dbg_log=2` 时 lasx-trap 恢复、归零后立即静默。

**结论**：① 修复证据链闭环（静态不可能 → 注入 A 证明保守化阻断 →
注入 B 证明 skip 兜底 → 注入 C 复现现场崩溃反证两道防线必要）；
② 现场“活线程误判→共享 rt 栈→小值/垃圾地址崩溃”机制首次在
box30 受控实证（此前无法复现）；③ 崩溃需并发共享（单线程不崩），
与现场 Media/TF 双线程形态一致。


### musl 差异面系统梳理与动态库探针（2026-12-12 第三轮）

对 musl vs glibc 差异面逐一评估对 LASX 仿真的影响与探针覆盖：

| 差异面 | 影响 | 覆盖状态 |
|---|---|---|
| TLS/TCB 布局（`$tp`、jiscr1 SCR 绑定） | 高 | `vec_rt_binding` 双环境 PASS |
| ucontext/sigcontext 字段偏移（rt probe 读 uc） | 高 | 双环境全量一致；现场 `q21=0xaaaa` 已排除（sigaltstack 专属） |
| sigaltstack / 信号链 | 中 | `vec_signal_chain` 双环境 PASS |
| pthread_create（clone flags / TLS 设置） | 中 | `mt_*` 双线程 PASS（现场 musl pthread 跑过全量） |
| fork/exec LASX runtime 继承 | 中 | `test_lasx_fork` 双环境 PASS |
| malloc/堆布局 | 低（只改崩溃形态不改翻译） | 现场浏览器实测 |
| **动态链接 ldso + `.so` 内 LASX（trap PC 窗口）** | **高（现场 libffmpeg.so 即此形态）** | **此前盲区（全部探针 static）→ 本轮补 `vec_dso_trio`** |

#### vec_dso_trio：动态库三连探针（新）

- 结构：`tests/probes/src/dso/{dso_trio.c,libtrio.c}` → `vec_dso_trio`
  动态链接 `vec_libtrio.so`（RUNPATH `$ORIGIN`）；三连在 **.so 内**执行；
  `probe_c.h` 加 `PROBE_NO_ENTRY` 条件编译（动态版由 main 写 'A'/'1'/'P'）；
  `run_probes.sh` 分发时 `.so` 只推送不执行（`grep -v '\.so$'` + 附加推送）。
- box30（glibc ldso）：**PASS**（4096 轮字节级校验），且
  `lasx-trap insn=77e00000 pc=7ff30585b8` —— **trap PC 落在动态库映射
  窗口（0x7f...）被正确拦截→仿真→返回**，复刻现场 libffmpeg.so 形态。
- 全量回归：**87 探针 86 PASS + 1 预期 FAIL**（dso 自动纳入清单）。
- **musl 侧验证（12-12，box30 提前完成，不等 hdc）**：本机交叉构建
  musl 1.2.5 工具链（`tmp/musl-toolchain/`，CROSS_COMPILE=loongarch64-
  linux-gnu-，ld-musl 即 libc.so 装到 box30 `/lib/`），编出：
  - `vec_dso_trio_musl`（musl ldso 动态加载）：**PASS**（`A 1 P`），
    `lasx-trap pc=7ff3ef04f8` 落 musl .so 映射；
  - `vec_pthread_trio_musl`（musl 静态，真实 pthread_create/TLS）：**PASS**；
  - `vec_pthread_trio`（glibc -pthread 对照）：**PASS**；
  - 三者跑完 dmesg 零异常（rt-fault/xvst-suspect/anomaly=0）。
  musl 与 glibc 双侧的 ldso/pthread/动态库窗口全部 PASS；
  musl 构建脚本 `tmp/musl-toolchain/build_musl_probes.sh`（可复用）。
- 全量回归（含 vec_pthread_trio）：**88 探针 87 PASS + 1 预期 FAIL**。
- **待现场（组合确认）**：hdc 恢复后现场（OHOS musl + 6.6.101 内核）
  重跑 `vec_dso_trio`/`vec_pthread_trio`（musl 版可经 hdc 下发）→
  musl 差异面完全闭环。

### 待解问题（优先级序）

1. **现场 `is_tctx_owner_alive` 活线程误判的失败条件——已结案
   （2026-12-12 现场验证完成）**：hdc 恢复（.188）后三层防御 ko
   部署 + 2.2GB 播放 25 分钟验证，`reclaim=0 alive-anomaly=0
   skip=0`——**现场崩溃根本未走到乒乓路径**（阶段 6 已确认真实
   崩溃源为 rt fault 循环）；乒乓机制与防御已由 box30 受控注入
   完整实证（实验 A/B/C），三层防御代码在位作保障，无需现场
   复现条件。历史 hdc 死锁与新地址无关（设备重启自愈，.21→.188）。
2. **9e35c 原始 r5-suspect 行缺失——已解答（2026-12-12，静态+现场双证）**：
   - `redirect_to_lasx_rt`（lasx2lsx_kmod.c:1099）**每次 redirect 都写
     `orig_pc`**，包括 `trapnr==EXCCODE_BTDIS → LASX_TRAP_LBT_INIT`
     （jiscr1 站点）路径 → **tf_pc=e35c 只证明 redirect 发生，不区分
     trap 类型**；
   - r5-suspect 窗口条件的指令白名单仅 `{0x77e00000, 0x384c6480,
     0x2cc080a0}`（xvldi/xvstx/xvst）——**若 9e35c 此刻是 jiscr1
     patch 指令（`is_jiscr1_insn` 掩码 `(insn&0xfc0003e0)==0x48000300`
     匹配 480003xx，文件头注释“first-use EXCCODE_BTDIS on patched
     jiscr1 sites”），则 BTDIS trap：r5-suspect 条件不满足不打印
     （正常，非丢失），redirect 照常写 tf_pc**——矛盾解除；
   - 早期疑点“jiscr1 patch 读到 480003xx”即此路径；
   - **现场确认（2026-12-12 播放中实抓）**：r5-suspect 实例
     `val=14e/15a/18f/12e pc=tf_pc=7f5675d8f0 insn=482dc300`——
     `(0x482dc300 & 0xfc0003e0) == 0x48000300` **精确匹配
     is_jiscr1_insn**，静态解答完全证实；同窗口第二行
     `pc=500001f0 insn=00000982` 为 rt 侧同一 val 的重复 trap；
     播放 25 分钟共 358 条 r5-suspect（val 均为合法小偏移，sig=0
     无害）——**r5-suspect 是 jiscr1 站点的正常监控输出，非崩溃前兆**。
3. **TF a1=6 的 add.d 跳过机制——已解答（2026-12-12，box30 受控复现）**：
   实验 C（`dbg_misjudge=1 + dbg_no_skip=1`）完整现场（`expC_full.log`，
   5/5 轮 SIGSEGV）证明 **add.d 未被跳过，是恢复链输入被污染**：
   - 时序因果 1:1:1：每轮 `misjudge-forced` → `tctx-reclaim` →
     **0.17ms 后 `rt-fault`**（11:11:11）；
   - **tf.gpr 覆盖证据**：乒乓共享 tctx → 两线程 tf.gpr 同块内存
     互相覆盖，`GPR diff` 273 条几乎全部 32 寄存器不一致；
     tf 列高频值：**`0x6` ×27（现场 a1=6 同值）**、
     **`0xaa`/`0xaaaaaaaaaaaaaaaa` ×22（探针重填基准 = 对方校验
     循环中 load 进寄存器的数据值）**、`0x17`/`0x10`（三连合法 off）；
   - **机制**：rt 尾声恢复寄存器时读到对方写的 tf.gpr →
     a0 被恢复成 0/6 → `add.d $a1,$a0,$s2(6)` **正常执行但输入是
     垃圾** → a1=6 → `xvst` 写小地址；
   - 崩溃形态与现场一致：`addr=0x3`（小值）、`0xffffffffffffffff`、
     `0x0`、`sc_pc=0xffffffffffffffff insn=00000000`（pc 垃圾）。
4. **栈污染形态的信号帧来源——静态解答（2026-12-12）**：
   - ASCII `"[rt-faul"` 来源确认：`rt_fault_probe`
     （kmod/rt/lasx_rt_glue.c:561）的栈上消息缓冲 `char buf[600]`
     以 `"[rt-fault] si_addr=0x"` 开头（:574）；
   - 该 handler `flags = SA_SIGINFO|SA_NODEFER`（:637）**未设
     SA_ONSTACK** → 跑在被中断线程的当前栈（不切 sigaltstack）；
   - **机制**：tctx 乒乓共享 rt 栈时，A 线程 handler 的 `buf[600]`
     写入与 B 线程的 sigframe（ucontext）交错 → B 的 `sc_pc` 等字段
     读到 A 的消息缓冲 → `sc_pc=0x6c7561662d74725b`（"[rt-faul"）；
     与“同一 ucontext 地址 C 侧/kmod 侧读值不同”同源；
   - **根因同 #3（乒乓共享栈），非 sigaltstack 本身问题**——
     三层防御阻断乒乓后该形态同步消失；
   - box30 实验 C 未复现 ASCII 形态（rt-fault 均为小值/垃圾地址，
     进程先死），现场浏览器长时运行 + crashpad 链式 handler 更易
     交错——不影响根因结论。
   - **补充（2026-12-12 14:33 现场实锤，见 #5）**：即使不发生乒乓，
     handler 恢复原指令导致的 fault 循环也会把 buf 内容反复写进
     嵌套现场，`buf` 已改 static 消除该污染源。
   ~~三连回放探针~~ 已由 `mt_trio`（修正后）覆盖，box30 全 PASS。

5. **第二崩溃源：rt fault 循环 → 内核 Fatal exception——现场实锤并已修复
   （2026-12-12）**：
   - **现场**：pstore `Panic#2`（14:33，uptime 35024s）：
     `Kernel panic - not syncing: Fatal exception`；
   - **特征**：17 次 `rt-fault` **全部同 `addr=0x303030780a303030`
     同 `sc_pc=0x7f56d0a1e8(insn=386a1486)`，1ms 内每 ~60µs 一次**；
     GPR diff 503 条，sc 列被 rt_fault_probe buf ASCII 污染
     （`0x6c7561662d74725b`="[rt-faul" 等）；
   - **防御统计全 0**（`reclaim`/`alive-anomaly`/`skip`/`no-pid` = 0）
     → **与 tctx 乒乓无关，是独立崩溃源**：handler dump 后链式
     crashpad → 恢复原现场 → **同一指令重演 → 再 fault** →
     循环无上限 → 内核 Fatal exception；
   - **修复（lasx_rt_glue.c rt_fault_probe）**：
     ① 循环保护：同 pc 连续 fault ≥3 次 → 改写 ucontext pc
     （+4 跳过陷阱指令）+ `loop-skip` 标记 + 不链式；
     ≥5 次 → `rt_fault_die`（SIG_DFL + 再 fault 死）——
     **进程死优于内核 panic**；
     ② `buf[600]` 改 static（消除栈交错污染源）；
   - **审核加固（2026-12-12，9891140 复审后）**：
     · 计数窗口：锚定首 fault 的固定 10ms 窗口（不再每次刷新，慢速
       可恢复的同 pc fault 不累积成误跳过）；无空槽时覆盖最旧窗口
       （不再按 tid 取模踩掉正在累计的槽）；clock_gettime 失败退化
       为无窗口计数；
     · 信号链：SIGSEGV/SIGBUS 前序**分槽保存**（rt_prev_sa[2]）并按
       sig 链式；install 先查后装（当前已是本 probe 时不覆盖前序），
       修复“仅 SIGBUS 被替换时重装 SIGSEGV 把前序写成自身 → 链式
       自递归 + 应用 crashpad 链路丢失”；链式过滤 SIG_DFL/SIG_IGN；
     · reclaim-skip 前复核 owner 是否仍有活 task（pid+stime 匹配）：
       no-pid/exiting 真死留下的 in_rt=ACTIVE 孤儿直接回收（不再永久
       泄漏/挤占 8 槽候选窗口），活线程误判仍被拦截（注入 B 实证）；
     · 日志路径（r5-suspect/xvst-suspect/rt-fault GPR diff）改只读
       lookup_tctx，不再分配/回收 tctx 污染 tctx-new/reclaim 计数；
     · redirect 写序：in_rt=ACTIVE 恢复为最后一次可失败写；
     · 验证：box30 loop-skip SURVIVED（pc 0x9b0×2→0x9b4）、全量
       88 PASS；物理机（OHOS）全量 88 PASS + 1 预期 FAIL、
       dmesg 运行时零行。
   - **构建链**：rt blob 需单独编（`kmod/Makefile` 的
     `lasx_rt.bin` 目标无源依赖会误报最新）：
     `make -C kmod/rt CROSS_COMPILE=<OHOS prebuilts gcc-loongarch64-linux-gnu>
     /bin/loongarch64-unknown-linux-gnu-` → 再跑 10-build；
   - **实战验证（2026-12-12，双环境 PASS）**：新探针
     `vec_fault_loop`（tests/probes/src/vec_fault_loop.c）模拟
     crashpad 场景（自装 SIGSEGV handler 直接 return）→ 必然
     fault 的 store 同 pc 重演：
     · box30（glibc）：`sc_pc=0x1200009b0` ×2 → 第3次
       `0x1200009b4`（pc+4 跳过）→ `SURVIVED loop-skip,
       segv_hits=2` rc=0 marks=[A 1 P]、`rt_fault.log`
       loop-skip=1、run_probes PASS；
     · 现场 OHOS（musl，musl-gcc -static 版）：
       `sc_pc=0x120000364` ×2 → `0x120000368`（+4）→
       SURVIVED rc=0 marks=[A 1 P]、loop-skip=1、无 panic；
   - **回归**：新 ko box30 87 PASS + 1 预期 FAIL；现场
     86 PASS + 1 预期 FAIL + 2×127（glibc 动态探针在 musl 系统，
     预期）；
   - **现场 2.2GB 播放验证（14:48-15:13，25 分钟）**：
     自动导航（新标签页 inputText 方案）→ 播放器加载 →
     东宝片头→正片流畅，轮询 DONE `anomaly=0 reclaim=0
     skip=0 sig=0`，跨过历史 panic 点（上次 15 分钟即崩），
     设备无重启；期间抓到 r5-suspect（val=134
     comm=ThreadPoolForeg，无害类）。

## 2026-12-17：PID namespace tctx 误判（腾讯视频 88s 冻结根因）+ musl 全方位适配

### 1. 现场现象与真实根因

- 现象：腾讯视频播放页广告剩余 88s 冻结，`RenderExited exitSig 11`（render SIGSEGV）。
- **根因：`.browser:render` 运行在子 PID namespace 时 tctx 归属判定失效**，不是单条
  指令寄存器不隔离，也不是 LASX 仿真语义错误：
  - `NSpid: 7256 1`，ns `pid:[4026532640]`，init ns 为 `pid:[4026531836]`；
  - `task_pid_nr(current)` 返回 init-ns 全局 PID，而 `find_get_pid(nr)` 在
    `task_active_pid_ns(current)` 子 ns 中查找 → 活线程被 `alive-check -> no-pid`
    判死；`lookup_tctx` 按数值 pid 匹配失败，`tctx_owner_task_live` 同源失效；
  - 两个存活 Media 线程（6951/7013）40ms 内乒乓 `tctx-reclaim` 同一 64KB tctx
    （含 60KB 私有 rt 栈）：A 线程 rt `dladdr()` 栈上 `char buf[2048]`（`/proc/self/maps`
    文本 `/system/lib64/platformsdk/...`）覆盖 B 线程 `lagoon_assembler_t as`
    （cursor 偏移 8 变 ASCII `m/lib64/`）→ `la_vst` `stptr.w $a3,$t0,0`
    （insn=25000187，sc_pc=0x50138e98）SIGSEGV → rt-fault GPR 全 ASCII → render 崩溃。
- 旁证：每线程 tf/gpr/vr 按 tctx 保存、每指令寄存器隔离本身正确；侵占来自
  tctx/私有栈所有权隔离在 PID namespace 下失效。

### 2. 修复

- **kmod tctx 所有权改为 namespace 无关**：
  - `struct lasx_tctx_node` 增加 `struct pid *owner_pid`（`get_pid(task_pid(current))`
    引用 pin 住 pid 对象与号码）；
  - `lookup_tctx` 用 `node->owner_pid == task_pid(current) && start_time 匹配`；
  - `is_tctx_owner_alive` / `tctx_owner_task_live` 改用 `pid_task(owner, PIDTYPE_PID)`
    （RCU 下返回 task 或 NULL），保留 no-owner-pid / exiting / alive-anomaly /
    dbg_misjudge 日志语义；
  - `get_or_create_tctx` 候选数组持 get_pid 引用、解锁后判活，循环/失败路径
    put_pid 严格配对；reclaim 时替换 owner_pid 并 put_pid(old)；
  - `free_mm_ctx_tctx_list` 锁内摘链、锁外 put_pid + kfree。
- **musl / OHOS 全方位适配**：
  - **JIT thread_data 基址改用 psABI 保留寄存器 `$r21`**（`LA_TD=LA_R21`，
    LoongArch ELF psABI 保留 `$r21/$u0`，编译器不分配）：`la_td_enter` =
    `movgr2scr scr3,r21; movscr2gr r21,scr2`，`la_td_leave` = `movscr2gr r21,scr3`，
    `$tp` 全程不动；异步信号落入 JIT 时 handler 看到真实的 musl TCB，不再破坏
    errno/栈保护等 TLS 访问（旧实现把 thread_data* 放 `$tp`，信号期间 `$tp` 错位）；
  - `LA_RX` 枚举值即 r21，原作为 xvpickve/xvinsve0 等桥接指令临时 GPR →
    改为 `LA_JIT_SCRATCH=LA_T8` + `thread_data_t.jit_scratch` 保存/恢复
    （opt_gen.c / opt_gen_usedef.c / opt_gen_xvmap.c 全部替换；仅 LASX_PROFILE
    编译的 profile_emit 仍用 r21/scr3，记为遗留项）；
  - `dladdr()`（`/proc/self/maps` 静态 `dli_fname_buf`）与 `frags[].created`
    判重/创建全部纳入 `interpret_lock`，片段生成失败回滚 `created=0`；
  - `rt_fault_probe` 静态 `buf[600]` 改局部栈缓冲（tctx 修复后线程私有栈安全），
    安装 flags 增 `SA_ONSTACK`，`rt_probe_install_one` 加 `rt_probe_lock` 串行化；
  - hypercall 内联 asm clobber 补 `$t0-$t8`（OHOS syscall 清零 caller-saved）；
    `interpret_lock`/`rt_heap_lock` 变量 volatile + memory clobber。

### 3. 验证

- 构建产物：ko md5 `13cf1f282ec7e1e7ce89e1dc3978cf30`（1671936B），
  `lasx_rt.bin` md5 `a4e699130c52513ef6757855b5e8002e`；已同步板级
  `patch/lasx2lsx/src` 与 `kernel/modules/lasx2lsx.ko`。
- 设备 192.168.110.188:8710（2K3000/3B6000M，OHOS musl）：新 ko 热替换后打开腾讯视频
  播放页：3 个 Media 线程各自 `tctx-new`、`tctx_reused=0`，无 `alive-check ... no-pid`、
  无乒乓 `tctx-reclaim`、无 `rt-fault`；广告 91→72→65→11→结束，进入正片
  06:06/46:46 持续播放，render 存活，音频 `pcmC1D0p state RUNNING`、Master on。
  旧 Media 线程退出后新线程正常回收（alive-check task=0 真死）。
- 回归：全量探针 88 PASS + 1 预期 FAIL（`vec_syscall_regs`，已知）；
  新增 `tests/probes/src/vec/tp_signal.c`（fake TCB `$tp` + 另一 raw 线程 1ms `tgkill`
  SIGUSR1 + LASX 热循环）PASS：信号期间 `$tp` 恒等于 fake TCB，且 r21 高地址命中
  证明信号确实落在 JIT 窗口；`vec_reclaim_race` / `vec_regcap` PASS。
  `vec_replay` dmesg 的 `rt-fault GPR diff r21: sc=...600 tf=0x0` 为 r21=td 诊断输出噪声。
- 镜像：两包（flash / multichip）system.img 已注入新 ko（`13cf1f28…`），
  `LoongHong-6.1-RC1-2K3000-flash-1217-all.zip` 重新打包并更新 sha256；
  设备 `/system/lib/modules/lasx2lsx.ko` 已替换并用其重载验证。
