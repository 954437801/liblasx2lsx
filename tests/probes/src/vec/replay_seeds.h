/* SPDX-License-Identifier: MIT
 * replay_seeds.h — 指令流回放种子（gen_seeds.sh 生成，勿手改）
 * 前 3 条为现场 dmesg 历史真实指令（r5-suspect/rt-fault 抓获）。 */
#ifndef REPLAY_SEEDS_H
#define REPLAY_SEEDS_H
static const unsigned int g_replay_seeds[] = {
    0x2c800240u, /* 现场 r5-suspect: xvld , , 0（=0 崩点） */
    0x384c6480u, /* 现场 r5-suspect */
    0x381c6924u, /* 现场 r5-suspect */
    0x2c800020u, /* xvld        	$xr0, $ra, 0 */
    0x2cc00020u, /* xvst        	$xr0, $ra, 0 */
    0x38480820u, /* xvldx       	$xr0, $ra, $tp */
    0x384c0820u, /* xvstx       	$xr0, $ra, $tp */
    0x32200020u, /* xvldrepl.w  	$xr0, $ra, 0 */
    0x2cc04023u, /* xvst        	$xr3, $ra, 16 */
    0x740b0c41u, /* xvadd.w     	$xr1, $xr2, $xr3 */
    0x740b8c41u, /* xvadd.d     	$xr1, $xr2, $xr3 */
    0x740c8c41u, /* xvsub.h     	$xr1, $xr2, $xr3 */
    0x74850c41u, /* xvmul.w     	$xr1, $xr2, $xr3 */
    0x75260c41u, /* xvand.v     	$xr1, $xr2, $xr3 */
    0x75268c41u, /* xvor.v      	$xr1, $xr2, $xr3 */
    0x75270c41u, /* xvxor.v     	$xr1, $xr2, $xr3 */
    0x75280c41u, /* xvandn.v    	$xr1, $xr2, $xr3 */
    0x75288c41u, /* xvorn.v     	$xr1, $xr2, $xr3 */
    0x769c3041u, /* xvneg.b     	$xr1, $xr2 */
    0x768b3c41u, /* xvaddi.wu   	$xr1, $xr2, 0xf */
    0x77d3fc41u, /* xvandi.b    	$xr1, $xr2, 0xff */
    0x76803c41u, /* xvseqi.b    	$xr1, $xr2, 15 */
    0x772ca041u, /* xvslli.w    	$xr1, $xr2, 0x8 */
    0x77312041u, /* xvsrli.d    	$xr1, $xr2, 0x8 */
    0x76909c41u, /* xvmaxi.h    	$xr1, $xr2, 7 */
    0x74060c41u, /* xvslt.b     	$xr1, $xr2, $xr3 */
    0x74008c41u, /* xvseq.h     	$xr1, $xr2, $xr3 */
    0x77c43c41u, /* xvbitseli.b 	$xr1, $xr2, 0xf */
    0x75308c41u, /* xvfadd.s    	$xr1, $xr2, $xr3 */
    0x75330c41u, /* xvfsub.d    	$xr1, $xr2, $xr3 */
    0x75388c41u, /* xvfmul.s    	$xr1, $xr2, $xr3 */
    0x753e8c41u, /* xvfmin.s    	$xr1, $xr2, $xr3 */
    0x769ce441u, /* xvfsqrt.s   	$xr1, $xr2 */
    0x0a120c41u, /* xvfmadd.s   	$xr1, $xr2, $xr3, $xr4 */
    0x0a520c41u, /* xvfmsub.s   	$xr1, $xr2, $xr3, $xr4 */
    0x0c920c41u, /* xvfcmp.ceq.s	$xr1, $xr2, $xr3 */
    0x769df041u, /* xvfcvtl.d.s 	$xr1, $xr2 */
    0x769df441u, /* xvfcvth.d.s 	$xr1, $xr2 */
    0x769e4841u, /* xvftintrz.w.s	$xr1, $xr2 */
    0x769e0841u, /* xvffint.d.l 	$xr1, $xr2 */
    0x751b0c41u, /* xvilvl.w    	$xr1, $xr2, $xr3 */
    0x751d0c41u, /* xvilvh.w    	$xr1, $xr2, $xr3 */
    0x751e0c41u, /* xvpickev.b  	$xr1, $xr2, $xr3 */
    0x75168c41u, /* xvpackev.h  	$xr1, $xr2, $xr3 */
    0x77980441u, /* xvshuf4i.w  	$xr1, $xr2, 0x1 */
    0x77ec0441u, /* xvpermi.q   	$xr1, $xr2, 0x1 */
    0x769ee441u, /* xvexth.w.h  	$xr1, $xr2 */
    0x741e8c41u, /* xvaddwev.w.h	$xr1, $xr2, $xr3 */
    0x2c000020u, /* vld         	$vr0, $ra, 0 */
    0x2c400020u, /* vst         	$vr0, $ra, 0 */
    0x700b0c41u, /* vadd.w      	$vr1, $vr2, $vr3 */
    0x71270c41u, /* vxor.v      	$vr1, $vr2, $vr3 */
    0x73e00021u, /* vldi        	$vr1, 1 */
    0x00109cc5u, /* add.d       	$a1, $a2, $a3 */
    0x00119cc5u, /* sub.d       	$a1, $a2, $a3 */
    0x004120c5u, /* slli.d      	$a1, $a2, 0x8 */
    0x00159cc5u, /* xor         	$a1, $a2, $a3 */
    0x28c00025u, /* ld.d        	$a1, $ra, 0 */
    0x29c00025u, /* st.d        	$a1, $ra, 0 */
    0x28801025u, /* ld.w        	$a1, $ra, 4 */
    0x29801025u, /* st.w        	$a1, $ra, 4 */
    0x2b800020u, /* fld.d       	$fa0, $ra, 0 */
    0x2bc00020u, /* fst.d       	$fa0, $ra, 0 */
    0x01010820u, /* fadd.d      	$fa0, $fa1, $fa2 */
};
static const unsigned int g_replay_seed_n = sizeof(g_replay_seeds) / sizeof(g_replay_seeds[0]);
#endif
