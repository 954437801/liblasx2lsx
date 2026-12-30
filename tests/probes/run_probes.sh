#!/bin/sh
# SPDX-License-Identifier: MIT
#
# run_probes.sh — 单指令探针运行器（本机 / hdc 远端）
#
# 用法：
#   tests/probes/run_probes.sh                      # 本机跑 build/probes/*（有 LASX 的机器）
#   tests/probes/run_probes.sh --hdc 1.2.3.4:8710   # 下发到目标机跑（musl + lasx2lsx.ko）
#   tests/probes/run_probes.sh --hdc IP --no-push     # 用目标机已有的二进制，不重传（现场只读）
#   tests/probes/run_probes.sh --ssh root@box30        # ssh 通道（Linux 物理机，同 remote_run.sh）
#   tests/probes/run_probes.sh --list               # 只看会跑哪些探针
#   选项：--dest DIR（远端目录，默认 /data/local/tmp/probes）
#         --group one|two|three|vec|all（按档位筛选，默认 all ）
#         --qemu CMD（本机跑时套一层 qemu，如 "qemu-loongarch64-static -cpu la464"）
#         --timeout N（单条超时秒数，默认 5）
#         --probe NAME...（只跑指定探针）
#
# 每条探针输出一行：探针 / 退出码 / 最后标记 / 结论 / 细节 / 计数器增量 / dmesg 命中
# 结论取值：PASS | FAIL(gpr) | FAIL(data) | TIMEOUT | SIGNAL | 卡死(最后标记)
#
# 环境变量：HDC（hdc 可执行文件路径）、HDC_LD_LIBRARY_PATH（hdc 依赖库目录）

set -u

PROBE_DIR=build/probes
DEST=/data/local/tmp/probes
TMO=5
HDC_TARGET=
SSH_TARGET=
LIST_ONLY=0
NO_PUSH=0
GROUP=all
QEMU_CMD=
ONLY=

while [ $# -gt 0 ]; do
    case "$1" in
        --hdc) HDC_TARGET=$2; shift 2 ;;
        --ssh) SSH_TARGET=$2; shift 2 ;;
        --dest) DEST=$2; shift 2 ;;
        --timeout) TMO=$2; shift 2 ;;
        --group) GROUP=$2; shift 2 ;;
        --qemu) QEMU_CMD=$2; shift 2 ;;
        --probe) ONLY="$ONLY $2"; shift 2 ;;
        --list) LIST_ONLY=1; shift ;;
        --no-push) NO_PUSH=1; shift ;;
        -h|--help) sed -n '3,18p' "$0"; exit 0 ;;
        *) echo "未知参数：$1" >&2; exit 2 ;;
    esac
done

if [ -n "$ONLY" ]; then
    PROBES=
    for p in $ONLY; do PROBES="$PROBES $PROBE_DIR/$p"; done
else
    # .so 是动态探针的运行时依赖（rpath $ORIGIN），只分发不执行
    PROBES=$(ls "$PROBE_DIR"/one_* "$PROBE_DIR"/two_* "$PROBE_DIR"/three_* "$PROBE_DIR"/vec_* 2>/dev/null | grep -v '\.so$')
fi
DSOS=$(ls "$PROBE_DIR"/*.so 2>/dev/null)

# musl 变体选择：--hdc 现场（OHOS musl）优先用 *_musl（glibc 动态版在
# musl 系统必 127）；本机/ssh（glibc）跳过 *_musl（musl 动态版无 ldso）。
# 变体未构建时保留原版（现场退化为已知的 2×127 预期）。
if [ -n "$HDC_TARGET" ]; then
    _sel=
    for p in $PROBES; do
        case "$p" in
            */vec_dso_trio|*/vec_pthread_trio|*/vec_fault_loop)
                [ -f "${p}_musl" ] && p="${p}_musl" ;;
            */vec_*_musl) continue ;;
        esac
        _sel="$_sel $p"
    done
    PROBES=$_sel
    _sel_dsos=
    for d in $DSOS; do
        case "$d" in
            */vec_libtrio.so) [ -f "${d%.so}_musl.so" ] && d="${d%.so}_musl.so" ;;
        esac
        _sel_dsos="$_sel_dsos $d"
    done
    DSOS=$_sel_dsos
    unset _sel_dsos
else
    _sel=
    for p in $PROBES; do
        case "$p" in *_musl) ;; *) _sel="$_sel $p" ;; esac
    done
    PROBES=$_sel
    _sel=
    for d in $DSOS; do
        case "$d" in *_musl.so) ;; *) _sel="$_sel $d" ;; esac
    done
    DSOS=$_sel
fi

[ -z "$PROBES" ] && { echo "没有可执行的探针，先 make probes" >&2; exit 2; }
if [ "$GROUP" != all ]; then
    _filtered=
    for p in $PROBES; do
        case "$p" in
            */"$GROUP"_*) _filtered="$_filtered $p" ;;
        esac
    done
    PROBES=$_filtered
    [ -z "$PROBES" ] && { echo "档位 $GROUP 下没有探针" >&2; exit 2; }
fi
if [ "$LIST_ONLY" = 1 ]; then printf '%s\n' $PROBES; exit 0; fi

# 标记流解码：hex 串 -> 最后一个标记；遇到 'F' 读出 24 字节失败记录（kind/step/idx/pre/post），
# 遇到 'X' 读出 96 字节操作数缓冲（12 个小端 qword，逗号分隔）
decode_marks() {
    printf '%s' "$1" | awk '
    function h2d(h,  i,c,v) { v=0; for (i=1;i<=2;i++) { c=tolower(substr(h,i,1)); v=v*16+index("0123456789abcdef",c)-1 } return v }
    # 按字节拼出 64 位值的十六进制文本：避免用 double 累加丢失精度
    function q(off,  i,r) { r=""; for (i=7;i>=0;i--) r = r substr(s,(off+i)*2+1,2); return r }
    { s=$0
      n=length(s)/2; bufq=""
      for (i=0;i<n;i++) {
          b=h2d(substr(s,i*2+1,2))
          if (b>=32 && b<127) last=sprintf("%c", b); else last="."
          if (b==70) { kind=h2d(substr(s,(i+1)*2+1,2)); step=h2d(substr(s,(i+2)*2+1,2));
                        # idx：优先用 [4..7] 的 32 位值（跨页偏移可 > 255）
                        idx=h2d(substr(s,(i+4)*2+1,2))+h2d(substr(s,(i+5)*2+1,2))*256+h2d(substr(s,(i+6)*2+1,2))*65536+h2d(substr(s,(i+7)*2+1,2))*16777216;
                        pre=q(i+8); post=q(i+16); hasf=1; break }
          if (b==88 && bufq=="") {
              for (k=0;k<12;k++) bufq=bufq (k?",":"") q(i+1+k*8)
          }
      }
      printf "LAST=%s HASF=%d KIND=%d STEP=%d IDX=%d PRE=0x%s POST=0x%s BUFQ=%s\n", last, hasf+0, kind+0, step+0, idx+0, pre, post, bufq
    }'
}

report_row() {
    # $1 probe  $2 rc  $3 marks-hex  $4 stat-before  $5 stat-after  $6 dmesg
    _p=$1; _rc=$2; _hex=$3; _sb=$4; _sa=$5; _dm=$6
    _dec=$(decode_marks "$_hex")
    _last=$(echo "$_dec" | sed -n 's/.*LAST=\(.\).*/\1/p')
    _hasf=$(echo "$_dec" | sed -n 's/.*HASF=\([0-9]*\).*/\1/p')
    _kind=$(echo "$_dec" | sed -n 's/.*KIND=\([0-9]*\).*/\1/p')
    _step=$(echo "$_dec" | sed -n 's/.*STEP=\([0-9]*\).*/\1/p')
    _idx=$(echo "$_dec" | sed -n 's/.*IDX=\([0-9]*\).*/\1/p')
    _pre=$(echo "$_dec" | sed -n 's/.*PRE=\([^ ]*\).*/\1/p')
    _post=$(echo "$_dec" | sed -n 's/.*POST=\([^ ]*\).*/\1/p')

    case "$_rc" in
        0) [ "$_last" = "P" ] && _v=PASS || _v="中途停止($_last)" ;;
        1) if [ "$_hasf" = 1 ]; then
               if [ "$_kind" = 71 ]; then
                   _v="FAIL(gpr) step=$_step r$_idx $_pre -> $_post"
               else
                   _v="FAIL(data) step=$_step off=$_idx $_pre -> $_post"
               fi
           else _v="FAIL(无记录)"; fi ;;
        137) _v="TIMEOUT(${TMO}s) 最后标记=$_last" ;;
        132) _v="SIGNAL(SIGILL) 未接管 最后标记=$_last" ;;
        135) _v="SIGNAL(SIGBUS)" ;;
        139) _v="SIGNAL(SIGSEGV)" ;;
        *) _v="rc=$_rc 最后标记=$_last" ;;
    esac

    # _sb/_sa 均为「itc up sig」三个计数；aft < bef 说明期间模块被重载（计数归零）
    _delta=$(echo "$_sb $_sa" | awk '{ if ($4+0 < $1+0) printf "itc+%d up+%d sig+%d (计数归零/模块重载)", $4-$1, $5-$2, $6-$3; else printf "itc+%d up+%d sig+%d", $4-$1, $5-$2, $6-$3 }')
    _bufq=$(echo "$_dec" | sed -n 's/.*BUFQ=\(.*\)/\1/p')
    [ -n "$_bufq" ] && _v="$_v buf=[$_bufq]"
    _hit=$(printf '%s\n' "$_dm" | grep -cE 'r5-suspect|xvst-suspect|rt-fault' 2>/dev/null)
    [ -z "$_hit" ] && _hit=0
    printf '%-24s %-4s %-6s %-58s %-22s dmesg_hit=%s\n' \
        "$(basename "$_p")" "$_rc" "$_last" "$_v" "$_delta" "$_hit"
    if [ -n "$_dm" ]; then echo "$_dm" | sed 's/^/    | /' | head -6; fi
}

if [ -z "$HDC_TARGET" ] && [ -z "$SSH_TARGET" ]; then
    echo "== 本机模式 ==" >&2
    for p in $PROBES; do
        _m=$(mktemp)
        timeout -s KILL "$TMO" $QEMU_CMD "$p" 3>"$_m"; _rc=$?
        _hex=$(od -An -tx1 -v "$_m" | tr -d ' \n')
        rm -f "$_m"
        report_row "$p" "$_rc" "$_hex" "0 0 0 0" "0 0 0 0" ""
    done
    exit 0
fi

: "${HDC:=hdc}"
[ -n "${HDC_LD_LIBRARY_PATH:-}" ] && LD_LIBRARY_PATH=$HDC_LD_LIBRARY_PATH
export LD_LIBRARY_PATH

if [ -n "$SSH_TARGET" ]; then
    echo "== ssh 模式：$SSH_TARGET -> $DEST ==" >&2
    ssh -o StrictHostKeyChecking=no "$SSH_TARGET" "mkdir -p $DEST" >/dev/null 2>&1
    if [ "$NO_PUSH" = 0 ]; then
        for p in $PROBES $DSOS; do
            scp -q -o StrictHostKeyChecking=no "$p" "$SSH_TARGET:$DEST/" || echo "下发失败：$p" >&2
        done
        scp -q -o StrictHostKeyChecking=no tests/probes/remote_run.sh "$SSH_TARGET:$DEST/"
        ssh -o StrictHostKeyChecking=no "$SSH_TARGET" "chmod 755 $DEST/one_* $DEST/two_* $DEST/three_* $DEST/vec_* $DEST/remote_run.sh 2>/dev/null" >/dev/null 2>&1
    fi
else
echo "== hdc 模式：$HDC_TARGET -> $DEST ==" >&2
"$HDC" -t "$HDC_TARGET" shell "mkdir -p $DEST" >/dev/null 2>&1
if [ "$NO_PUSH" = 0 ]; then
    for p in $PROBES $DSOS; do
        "$HDC" -t "$HDC_TARGET" file send "$p" "$DEST/" >/dev/null 2>&1 || echo "下发失败：$p" >&2
    done
    "$HDC" -t "$HDC_TARGET" file send tests/probes/remote_run.sh "$DEST/" >/dev/null 2>&1
    # hdc file send 不保留可执行位，补一次 chmod（三档产物 + 执行器）
    "$HDC" -t "$HDC_TARGET" shell "chmod 755 $DEST/one_* $DEST/two_* $DEST/three_* $DEST/vec_* $DEST/remote_run.sh 2>/dev/null" >/dev/null 2>&1
fi
fi

# 目标机侧脚本完成一次往返：计数器 -> 跑探针 -> 计数器 + 新增 dmesg
for p in $PROBES; do
    _name=$(basename "$p")
    if [ -n "$SSH_TARGET" ]; then
        _out=$(ssh -o StrictHostKeyChecking=no "$SSH_TARGET" "sh $DEST/remote_run.sh $DEST $_name $TMO" 2>/dev/null | tr -d '\r')
    else
        _out=$("$HDC" -t "$HDC_TARGET" shell "sh $DEST/remote_run.sh $DEST $_name $TMO" 2>/dev/null | tr -d '\r')
    fi

    _rc=$(echo "$_out" | sed -n 's/^RC //p')
    _hex=$(echo "$_out" | sed -n '/^HEX_BEGIN$/,/^HEX_END$/p' | sed '1d;$d' | tr -d ' \n')
    _sb=$(echo "$_out" | sed -n 's/^BEF //p')
    _sa=$(echo "$_out" | sed -n 's/^AFT //p')
    _dmn=$(echo "$_out" | sed -n 's/^DMN //p')
    _dm=$(echo "$_out" | sed -n '/^DMN /,$p' | sed '1d')
    [ "${_dmn:-0}" = "0" ] && _dm=""
    report_row "$p" "${_rc:-?}" "$_hex" "${_sb:-0 0 0 }" "${_sa:-0 0 0 }" "$_dm"
done
