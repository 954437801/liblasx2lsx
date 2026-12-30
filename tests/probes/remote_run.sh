#!/system/bin/sh
# SPDX-License-Identifier: MIT
#
# remote_run.sh — 目标机侧单条探针执行器（由 run_probes.sh --hdc 下发调用）
# 用法：sh remote_run.sh <探针目录> <探针名> <超时秒>
#
# 目标机是 toybox，没有 tr / awk / hexdump，这里只用 cat/od/grep/tail/echo。
# 输出格式（宿主按行解析）：RC / HEX_BEGIN..HEX_END / BEF / AFT / DMN / dmesg 尾部
d=$1
p=$2
t=$3
cd "$d" || exit 9

P=/sys/module/lasx2lsx/parameters
rd() {
    v=$(cat "$1" 2>/dev/null)
    if [ -n "$v" ]; then echo "$v"; else echo 0; fi
}
snap3() {
    if [ -d "$P" ]; then
        echo "$(rd $P/stat_lasx_intercepted) $(rd $P/stat_rt_upcalls) $(rd $P/stat_sigill_passthrough)"
    else
        echo "0 0 0"
    fi
}

c0=$(dmesg 2>/dev/null | grep -cE 'lasx2lsx|r5-suspect|xvst-suspect')
b=$(snap3)
timeout -s KILL "$t" "./$p" 3>marks.tmp
rc=$?
a=$(snap3)
c1=$(dmesg 2>/dev/null | grep -cE 'lasx2lsx|r5-suspect|xvst-suspect')

echo "RC $rc"
echo "HEX_BEGIN"
od -An -tx1 -v marks.tmp 2>/dev/null
echo "HEX_END"
echo "BEF $b"
echo "AFT $a"
echo "DMN $((c1 - c0))"
# 只输出本次新增的行（旧行不算命中）
if [ $((c1 - c0)) -gt 0 ]; then
    dmesg 2>/dev/null | grep -E 'lasx2lsx|r5-suspect|xvst-suspect' | sed -n "$((c0 + 1)),\$p" | head -8
fi
rm -f marks.tmp
