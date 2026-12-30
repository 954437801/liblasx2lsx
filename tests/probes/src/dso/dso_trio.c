/* SPDX-License-Identifier: MIT
 *
 * dso/dso_trio.c — 动态链接三连探针（主程序，产物 build/probes/vec_dso_trio）
 *
 * 验证 musl/glibc **动态链接**场景：三连在共享库 vec_libtrio.so 内执行，
 * trap PC 落在 .so 映射窗口（现场 libffmpeg.so 同形态），经 lasx2lsx.ko
 * 拦截 → rt 仿真 → 返回后落点字节级校验。
 *
 * 判定：多轮调用 dso_trio() 后 [6,70) 全 0、区间外全 0xAA；
 * 失败走 probe_fail('D', ...)（fd3 marks，与静态探针协议一致）。
 */
#define PROBE_NO_ENTRY
#include <stdint.h>
#include "probe_c.h"

extern void dso_trio(volatile uint64_t *buf);

#define ROUNDS 4096

static uint64_t g_buf[16] PROBE_ALIGN32;

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    unsigned r, k, b;

    for (r = 0; r < ROUNDS; r++) {
        for (k = 0; k < 16; k++)
            g_buf[k] = 0xAAAAAAAAAAAAAAAAull;

        dso_trio(g_buf);

        for (k = 0; k < 16; k++) {
            u64 word = g_buf[k];
            for (b = 0; b < 8; b++) {
                u64 addr = (u64)k * 8 + b;
                u8 want = (addr >= 6 && addr < 70) ? 0 : 0xaa;
                u8 got = (u8)(word >> (b * 8));
                if (got != want)
                    probe_fail('D', 1, k * 8 + b, want, got);
            }
        }
    }
    return 0;
}
/* ==== END fn=probe ==== */

/* 动态入口：crt 调 main，自行写 'A'/'1'/'P' 序列（协议同 _start 包装） */
int main(void)
{
    probe_mark('A');
    probe_mark('1');
    if (probe() == 0) {
        probe_mark('P');
        probe_exit(0);
    }
    probe_fail('D', 0, 0, 0, 0);
    return 1;
}
