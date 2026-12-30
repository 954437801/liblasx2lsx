/* SPDX-License-Identifier: MIT
 *
 * dso/libtrio.c — 动态库三连（vec_libtrio.so）
 *
 * musl/glibc 动态链接场景探针的库侧：xvldi→xvstx→xvst 三连放在**共享库**
 * 里执行，trap PC 落在 .so 映射（0x7f...）内——复刻现场 libffmpeg.so
 * （预编译媒体库）中 LASX 指令的 trap 形态（此前全部探针为 static，
 * musl ldso / 动态库 PC 窗口是盲区）。
 *
 * 落点（与 reclaim_race/mt_trio 同款约定）：
 *   xvstx $xr0, $a0, 6  -> [6, 38)
 *   xvst  $xr0, $a1, 32 -> a1=buf+6 -> [38, 70)
 *   合计字节 [6, 70) 清 0；主程序按此区间字节级校验。
 */
#include <stdint.h>

/* 32 字节对齐的落点缓冲由主程序提供；本函数只做三连写 */
void dso_trio(volatile uint64_t *buf)
{
    __asm__ volatile(
        "move   $a0, %0\n\t"
        "li.d   $s2, 6\n\t"
        "add.d  $a1, $a0, $s2\n\t"
        "xvldi  $xr0, 0\n\t"
        "xvstx  $xr0, $a0, $s2\n\t"
        "xvst   $xr0, $a1, 32\n\t"
        :
        : "r"(buf)
        : "$a0", "$a1", "$s2", "$xr0", "memory");
}
