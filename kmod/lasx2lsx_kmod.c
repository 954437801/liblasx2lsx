// SPDX-License-Identifier: GPL-2.0-only
/*
 * lasx2lsx_kmod.c — On-demand, LD_PRELOAD-free LASX-to-LSX kernel module
 *
 * Production target: Loongson 3B6000M / 2K3000 (LSX + LBT, no hardware LASX).
 *   - Hardware natively raises EXCCODE_INE -> do_ri on LASX instructions.
 *   - Module intercepts user RI traps on demand, maps the embedded freestanding
 *     liblasx2lsx PIE runtime (lasx_rt_blob) and a 64KB per-thread context
 *     (reused across thread exits), and redirects user execution to
 *     lasx_rt_trap_entry without signals, TLS, or pthread hooks.
 *   - Hooks first-use EXCCODE_BTDIS (do_lbt) on patched jiscr1 sites so
 *     pre-existing, newly cloned, and fork()ed threads lazily bind $scr1/$scr2.
 *
 * Verification mode (sim_3a6000=1 target_comm=<prefix> on Loongson 3A6000):
 *   - Additionally intercepts EXCCODE_LASXDIS (do_lasx) for target_comm
 *     processes so CSR.EUEN.LASXEN stays 0, faithfully simulating 3B6000M /
 *     2K3000 reserved-instruction traps on 3A6000 hardware.
 */

#include <linux/atomic.h>
#include <linux/cpu.h>
#include <linux/cpuhotplug.h>
#include <linux/cpumask.h>
#include <linux/ctype.h>
#include <linux/delay.h>
#include <linux/hashtable.h>
#include <linux/init.h>
#include <linux/kallsyms.h>
#if __has_include(<linux/instrumentation.h>)
#include <linux/instrumentation.h>
#endif
#include <linux/kernel.h>
#include <linux/kprobes.h>
#include <linux/list.h>
#include <linux/mm.h>
#include <linux/mman.h>
#if __has_include(<linux/mmap_lock.h>)
#include <linux/mmap_lock.h>
#endif
#include <linux/mmu_notifier.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pid.h>
#include <linux/ptrace.h>
#include <linux/rcupdate.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>
#include <linux/sched/task.h>
#include <linux/slab.h>
#include <linux/smp.h>
#include <linux/spinlock.h>
#include <linux/stop_machine.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include "lasx_entry_compat.h"
#include <linux/wait.h>
#if LASX_USE_IRQENTRY
#include <linux/entry-common.h>
#include <linux/tracepoint.h>
#include <trace/events/sched.h>
#endif

#include <asm/cpu-features.h>
#include <asm/cpu-info.h>
#include <asm/cpu.h>
#include <asm/processor.h>
#if __has_include(<asm/loongarch.h>)
#include <asm/loongarch.h>
#else
#include <asm/loongarchregs.h>
#endif
#include <asm/ptrace.h>
#include <asm/thread_info.h>

#include "lasx_kproto.h"
#include "lasx_rt_meta.h"

#ifndef noinstr
#define noinstr
#endif

#ifndef cpu_has_iocsr
#define cpu_has_iocsr (read_cpucfg(LOONGARCH_CPUCFG1) & CPUCFG1_IOCSR)
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 17, 0)
#define lasx_noinstr_atomic_inc(v) raw_atomic_long_inc(v)
#else
#define lasx_noinstr_atomic_inc(v) atomic_long_inc(v)
#endif

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("On-demand LD_PRELOAD-free LASX-to-LSX binary translation for Loongson 3B6000M / 2K3000");

extern const u8 lasx_rt_blob[];

/* Module parameters */
static bool sim_3a6000 = false;
module_param(sim_3a6000, bool, 0444);
MODULE_PARM_DESC(sim_3a6000, "Enable 3A6000 LASX-disable simulation for verification only (default: false)");

static char target_comm[TASK_COMM_LEN] = "";
module_param_string(target_comm, target_comm, sizeof(target_comm), 0644);
MODULE_PARM_DESC(target_comm, "Optional comm prefix filter (empty = all processes on 3B6000M/2K3000; required when sim_3a6000=1)");

static int dbg_trap_limit = 64;
module_param(dbg_trap_limit, int, 0644);
MODULE_PARM_DESC(dbg_trap_limit, "Log the first N LASX traps (insn + base register) to dmesg (0 = off)");

/* Runtime log gate for normal-operation paths.  0 (default) keeps dmesg
 * silent except load/unload messages and rt-fault evidence; 1 adds key
 * state events (alive-check, tctx-reclaim/skip/new, probe-installed);
 * 2 adds high-frequency suspect prints (lasx-trap, still bounded by
 * dbg_trap_limit, and r5-suspect).  Injection prints follow their own
 * dbg_anomaly/dbg_misjudge switch. */
static int dbg_log;
module_param(dbg_log, int, 0644);
MODULE_PARM_DESC(dbg_log, "Runtime log gate to dmesg: 0=off (default), 1=key state events, 2=all");

/* Defense verification injections (box30 controlled tests):
 *   dbg_anomaly=1  force stime mismatch -> exercises alive-anomaly conservative path
 *                  (expected: anomaly print, judge-alive, reclaim blocked, probes PASS)
 *   dbg_misjudge=1 force alive=false after real+double-check -> exercises in_rt
 *                  reclaim-skip last line of defense (simulates field misjudge)
 * Both default 0; only for verification, never enabled in production. */
static int dbg_anomaly;
module_param(dbg_anomaly, int, 0644);
MODULE_PARM_DESC(dbg_anomaly, "Force stime mismatch in alive check (verify alive-anomaly conservative path)");
static int dbg_misjudge;
module_param(dbg_misjudge, int, 0644);
MODULE_PARM_DESC(dbg_misjudge, "Force alive=false after checks (verify in_rt reclaim-skip defense, field misjudge simulation)");
static int dbg_no_skip;
module_param(dbg_no_skip, int, 0644);
MODULE_PARM_DESC(dbg_no_skip, "Disable in_rt reclaim-skip check (with dbg_misjudge=1 reproduces field crash; verify skip necessity)");

static bool enable_runtime = true;
module_param(enable_runtime, bool, 0644);
MODULE_PARM_DESC(enable_runtime, "Enable on-demand lasx_rt injection (false = pure SIGILL trap verification)");

static atomic_t g_mode_flags = ATOMIC_INIT(LASX_KMODE_DEFAULT);
static bool g_patch_lasxdis = false;
static enum cpuhp_state g_cpuhp_state;
static bool g_cpuhp_registered = false;

static int parse_interpret_mode_str(const char* val, u32* out_flags)
{
    char buf[64];
    char *p, *tok;
    u32 flags = LASX_KMODE_ONE;
    bool saw_any = false;

    if (!val)
        return -EINVAL;

    strscpy(buf, val, sizeof(buf));
    p = strim(buf);
    if (*p == '\0') {
        *out_flags = LASX_KMODE_DEFAULT;
        return 0;
    }

    while ((tok = strsep(&p, ",|; \t\n")) != NULL) {
        if (*tok == '\0')
            continue;
        saw_any = true;
        if (strcmp(tok, "off") == 0 || strcmp(tok, "pure_emu") == 0) {
            *out_flags = LASX_KMODE_PURE_EMU;
            return 0;
        } else if (strcmp(tok, "one") == 0 || strcmp(tok, "emu") == 0) {
            flags = LASX_KMODE_ONE;
        } else if (strcmp(tok, "block") == 0) {
            flags |= LASX_KMODE_BLOCK;
        } else if (strcmp(tok, "loop") == 0) {
            flags |= LASX_KMODE_LOOP;
        } else if (strcmp(tok, "usedef") == 0) {
            flags |= LASX_KMODE_USEDEF;
        } else if (strcmp(tok, "frag") == 0) {
            flags |= LASX_KMODE_FRAG;
        } else if (strcmp(tok, "blockloop") == 0) {
            flags |= LASX_KMODE_BLOCK | LASX_KMODE_LOOP;
        } else if (strcmp(tok, "default") == 0) {
            flags = LASX_KMODE_DEFAULT;
        } else {
            return -EINVAL;
        }
    }

    if (!saw_any)
        return -EINVAL;

    if ((flags & LASX_KMODE_BLOCK) && (flags & LASX_KMODE_USEDEF))
        flags &= ~LASX_KMODE_BLOCK;

    *out_flags = flags;
    return 0;
}

static int param_set_interpret_mode(const char* val, const struct kernel_param* kp)
{
    u32 flags = 0;
    int ret;

    (void)kp;
    ret = parse_interpret_mode_str(val, &flags);
    if (ret)
        return ret;
    atomic_set(&g_mode_flags, (int)flags);
    return 0;
}

static int param_get_interpret_mode(char* buf, const struct kernel_param* kp)
{
    u32 flags = (u32)atomic_read(&g_mode_flags);
    int len = 0;

    (void)kp;
    if (flags == LASX_KMODE_PURE_EMU)
        return scnprintf(buf, PAGE_SIZE, "off\n");
    if (flags == LASX_KMODE_ONE)
        return scnprintf(buf, PAGE_SIZE, "one\n");

    if (flags & LASX_KMODE_USEDEF)
        len += scnprintf(buf + len, PAGE_SIZE - len, "%susedef", len ? "," : "");
    else if (flags & LASX_KMODE_BLOCK)
        len += scnprintf(buf + len, PAGE_SIZE - len, "%sblock", len ? "," : "");
    if (flags & LASX_KMODE_LOOP)
        len += scnprintf(buf + len, PAGE_SIZE - len, "%sloop", len ? "," : "");
    if (flags & LASX_KMODE_FRAG)
        len += scnprintf(buf + len, PAGE_SIZE - len, "%sfrag", len ? "," : "");
    len += scnprintf(buf + len, PAGE_SIZE - len, "\n");
    return len;
}

static const struct kernel_param_ops interpret_mode_ops = {
    .set = param_set_interpret_mode,
    .get = param_get_interpret_mode,
};
module_param_cb(interpret_mode, &interpret_mode_ops, NULL, 0644);
MODULE_PARM_DESC(interpret_mode, "JIT mode: usedef,loop,frag (default), block, one/emu, or off");

/* Read-only observability counters via /sys/module/lasx2lsx/parameters/ */
static atomic_long_t cnt_lasx_intercepted = ATOMIC_LONG_INIT(0);
static atomic_long_t cnt_lasx_passthrough = ATOMIC_LONG_INIT(0);
static atomic_long_t cnt_rt_upcalls = ATOMIC_LONG_INIT(0);
static atomic_long_t cnt_lbt_inits = ATOMIC_LONG_INIT(0);
static atomic_long_t cnt_mm_injections = ATOMIC_LONG_INIT(0);
static atomic_long_t cnt_tctx_allocs = ATOMIC_LONG_INIT(0);
static atomic_long_t cnt_tctx_reused = ATOMIC_LONG_INIT(0);
static atomic_long_t cnt_sigill_passthrough = ATOMIC_LONG_INIT(0);
static atomic_long_t cnt_hcall_patches = ATOMIC_LONG_INIT(0);

static int param_get_atomic_long(char* buf, const struct kernel_param* kp)
{
    const atomic_long_t* v = (const atomic_long_t*)kp->arg;
    return scnprintf(buf, PAGE_SIZE, "%ld\n", atomic_long_read(v));
}

static const struct kernel_param_ops ro_atomic_ops = {
    .get = param_get_atomic_long,
};

module_param_cb(stat_lasx_intercepted, &ro_atomic_ops, &cnt_lasx_intercepted, 0444);
module_param_cb(stat_lasx_passthrough, &ro_atomic_ops, &cnt_lasx_passthrough, 0444);
module_param_cb(stat_rt_upcalls, &ro_atomic_ops, &cnt_rt_upcalls, 0444);
module_param_cb(stat_lbt_inits, &ro_atomic_ops, &cnt_lbt_inits, 0444);
module_param_cb(stat_mm_injections, &ro_atomic_ops, &cnt_mm_injections, 0444);
module_param_cb(stat_tctx_allocs, &ro_atomic_ops, &cnt_tctx_allocs, 0444);
module_param_cb(stat_tctx_reused, &ro_atomic_ops, &cnt_tctx_reused, 0444);
module_param_cb(stat_sigill_passthrough, &ro_atomic_ops, &cnt_sigill_passthrough, 0444);
module_param_cb(stat_hcall_patches, &ro_atomic_ops, &cnt_hcall_patches, 0444);

/* Per-thread context tracking inside an injected mm_struct.
 *
 * Owner identity is kept as a reference to the thread's struct pid, not a
 * numeric pid: task_pid_nr() is the init-namespace id while find_get_pid()
 * resolves in current's active PID namespace.  ArkWeb render threads run in
 * a child PID namespace, so the numeric pair (pid, start_time) never matched
 * a live owner and two live threads ping-ponged on one 64KB tctx/stack.
 * task_pid(current) is namespace-independent; get_pid() pins both the pid
 * object and its number until the matching put_pid(). */
struct lasx_tctx_node {
    struct list_head list;
    struct pid* owner_pid;
    pid_t pid; /* init-ns pid at claim time, diagnostic logs only */
    u64 start_time;
    unsigned long uaddr;
};

/* Per-process (mm_struct) runtime state */
struct lasx_mm_ctx {
    struct hlist_node hnode;
    struct rcu_head rcu;
    struct mm_struct* mm;
    unsigned long rt_base;
    spinlock_t lock;
    struct list_head tctx_list;
    struct mmu_notifier mn;
    bool mn_registered;
    /* Cached VMA window of the last redirect: a steady-state run stays in
     * the same code window, so the per-trap find_vma is only needed when
     * the faulting pc escapes it.  A stale window (munmap/remap) only
     * makes the loop-scanner clamp imprecise, never unsafe. */
    u64 win_lo;
    u64 win_hi;
};

static DEFINE_HASHTABLE(lasx_mm_hash, 8);
static DEFINE_SPINLOCK(lasx_mm_hash_lock);
static DEFINE_MUTEX(lasx_inject_mutex);

/* Original C handlers resolved by name, independently of vector code layout. */
typedef asmlinkage void (*loongarch_exc_fn_t)(struct pt_regs* regs);
static loongarch_exc_fn_t orig_do_ri;
static loongarch_exc_fn_t orig_do_lasx;
static loongarch_exc_fn_t orig_do_lbt;

#define VEC_ENTRY_WORDS 7
static u32 saved_lasx_insns[VEC_ENTRY_WORDS];
static u32 saved_lbt_insns[VEC_ENTRY_WORDS];
static u32 patched_lasx_insns[VEC_ENTRY_WORDS];
static u32 patched_lbt_insns[VEC_ENTRY_WORDS];
static u32 saved_ri_insns[VEC_ENTRY_WORDS];
static u32 patched_ri_insns[VEC_ENTRY_WORDS];
static unsigned long vec_stride;
static bool vectors_live;
/* Read by the assembly entry; kernelsp is a per-CPU kernel symbol. */
unsigned long lasx_kernelsp;
unsigned long lasx_ret_from_exception;
extern void lasx_entry_ri(void), lasx_entry_lbt(void), lasx_entry_lasx(void);
static atomic_t active_traps = ATOMIC_INIT(0);
#if LASX_USE_IRQENTRY
static irqentry_state_t (*kernel_irqentry_enter)(struct pt_regs*);
static void (*kernel_irqentry_exit)(struct pt_regs*, irqentry_state_t);
#endif

/* A modern irqentry exit can terminate the task instead of returning. Keep
 * stack frames on this short list so sched_process_exit can release them. */
struct lasx_active_trap {
#if LASX_USE_IRQENTRY
    struct lasx_active_trap *next, **prev;
    struct task_struct* task;
#endif
};

#if LASX_USE_IRQENTRY
static struct lasx_active_trap* active_head;
static atomic_t active_lock = ATOMIC_INIT(0);
static struct tracepoint* task_exit_tp;
static void* task_exit_probe;

/* These operations also run outside context tracking. Avoid lockdep, tracing,
 * and debug-list helpers there; the lock only protects pointer updates. */
static __always_inline unsigned long lasx_active_lock(void)
{
    unsigned long flags;
    raw_local_irq_save(flags);
    while (raw_atomic_cmpxchg_acquire(&active_lock, 0, 1))
        cpu_relax();
    return flags;
}

static __always_inline void lasx_active_unlock(unsigned long flags)
{
    raw_atomic_set_release(&active_lock, 0);
    raw_local_irq_restore(flags);
}

static __always_inline void lasx_untrack_trap(struct lasx_active_trap* trap)
{
    *trap->prev = trap->next;
    if (trap->next)
        trap->next->prev = trap->prev;
    raw_atomic_dec(&active_traps);
}

static void lasx_task_exit(void* unused, struct task_struct* task)
{
    struct lasx_active_trap *trap, *next;
    unsigned long flags = lasx_active_lock();
    (void)unused;
    for (trap = active_head; trap; trap = next) {
        next = trap->next;
        if (trap->task == task)
            lasx_untrack_trap(trap);
    }
    lasx_active_unlock(flags);
}

static void lasx_task_exit_group(void* unused, struct task_struct* task, bool group_dead)
{
    (void)group_dead;
    lasx_task_exit(unused, task);
}

#ifdef CONFIG_TRACEPOINTS
static void find_task_exit_tp(struct tracepoint* tp, void* unused)
{
    (void)unused;
    if (!strcmp(tp->name, "sched_process_exit"))
        task_exit_tp = tp;
}
#endif

static int register_task_exit(void)
{
#ifdef CONFIG_TRACEPOINTS
    /* Select the exact prototype from these headers, including vendor kernels. */
    if (__same_type(&register_trace_sched_process_exit, int (*)(void (*)(void*, struct task_struct*, bool), void*)))
        task_exit_probe = lasx_task_exit_group;
    else if (__same_type(&register_trace_sched_process_exit, int (*)(void (*)(void*, struct task_struct*), void*)))
        task_exit_probe = lasx_task_exit;
    else
        return -EOPNOTSUPP;
    for_each_kernel_tracepoint(find_task_exit_tp, NULL);
    if (task_exit_tp)
        return tracepoint_probe_register(task_exit_tp, task_exit_probe, NULL);
#endif
    pr_err("lasx2lsx: sched_process_exit tracepoint is required on this kernel\n");
    return -EOPNOTSUPP;
}

static void unregister_task_exit(void)
{
#ifdef CONFIG_TRACEPOINTS
    tracepoint_probe_unregister(task_exit_tp, task_exit_probe, NULL);
    tracepoint_synchronize_unregister();
#endif
}
#endif

static void noinstr lasx_trap_exit(struct lasx_active_trap* trap)
{
#if LASX_USE_IRQENTRY
    unsigned long flags = lasx_active_lock();
    lasx_untrack_trap(trap);
    lasx_active_unlock(flags);
#else
    (void)trap;
    atomic_dec(&active_traps);
#endif
}

static __always_inline void lasx_trap_enter(struct lasx_active_trap* trap)
{
#if LASX_USE_IRQENTRY
    unsigned long flags = lasx_active_lock();
    trap->task = current;
    trap->next = active_head;
    trap->prev = &active_head;
    if (active_head)
        active_head->prev = &trap->next;
    active_head = trap;
    raw_atomic_inc(&active_traps);
    lasx_active_unlock(flags);
#else
    (void)trap;
    atomic_inc(&active_traps);
#endif
}

/* The hardware entry begins with IRQs off. Save t0/t1 before the absolute
 * jump, then build pt_regs in our own assembly, without decoding kernel code.
 * Linux does not enable IRQs or return into these first 28 bytes. */
static void encode_vector_entry(unsigned long addr, u32 out[VEC_ENTRY_WORDS])
{
    out[0] = 0x0400c02cU; /* csrwr t0, KS0 (0x30) */
    out[1] = 0x0400c42dU; /* csrwr t1, KS1 (0x31) */
    out[2] = 0x1400000cU | (u32)(((addr >> 12) & 0xfffffUL) << 5);
    out[3] = 0x0380018cU | (u32)((addr & 0xfffUL) << 10);
    out[4] = 0x1600000cU | (u32)(((addr >> 32) & 0xfffffUL) << 5);
    out[5] = 0x0300018cU | (u32)(((addr >> 52) & 0xfffUL) << 10);
    out[6] = 0x4c000180U; /* jirl zero, t0, 0 */
}

static int init_kernel_symbols(void)
{
    unsigned long (*lookup)(const char*);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 7, 0)
#ifdef CONFIG_KPROBES
    struct kprobe kp = { .symbol_name = "kallsyms_lookup_name" };
    int ret = register_kprobe(&kp);
    if (ret) {
        pr_err("lasx2lsx: cannot resolve kallsyms_lookup_name: %d\n", ret);
        return ret;
    }
    lookup = (void*)kp.addr;
    unregister_kprobe(&kp);
#else
    pr_err("lasx2lsx: CONFIG_KPROBES is required to resolve kernel symbols\n");
    return -EOPNOTSUPP;
#endif
#else
    lookup = kallsyms_lookup_name;
#endif
    lasx_kernelsp = lookup("kernelsp");
    orig_do_ri = (void*)lookup("do_ri");
    orig_do_lbt = (void*)lookup("do_lbt");
    if (g_patch_lasxdis)
        orig_do_lasx = (void*)lookup("do_lasx");
#if LASX_USE_IRQENTRY
    kernel_irqentry_enter = (void*)lookup("irqentry_enter");
    kernel_irqentry_exit = (void*)lookup("irqentry_exit");
    if (!kernel_irqentry_enter || !kernel_irqentry_exit)
        goto missing;
#else
    lasx_ret_from_exception = lookup("ret_from_exception");
    if (!lasx_ret_from_exception)
        goto missing;
#endif
    if (lasx_kernelsp && orig_do_ri && orig_do_lbt && (!g_patch_lasxdis || orig_do_lasx))
        return 0;
missing:
    pr_err("lasx2lsx: required kernel exception symbol is unavailable\n");
    return -EOPNOTSUPP;
}

static unsigned long local_vec_stride(void)
{
    unsigned int vs = (csr_read32(LOONGARCH_CSR_ECFG) >> 16) & 7;
    /* VS=0 shares a single entry. Each replaced prefix must fit its slot. */
    return vs ? 1UL << (vs + 2) : 0;
}

/* Read sanitized ASCII CPU model name from IOCSR 0x20 if available */
static void read_iocsr_cpu_model(char out[16])
{
    int i, w = 0;

    memset(out, 0, 16);
    if (!cpu_has_iocsr)
        return;

    {
        u64 raw = iocsr_read64(LOONGARCH_IOCSR_CPUNAME);
        char tmp[9];
        memcpy(tmp, &raw, 8);
        tmp[8] = '\0';
        for (i = 0; i < 8 && tmp[i] != '\0'; i++) {
            if (isprint((unsigned char)tmp[i]) && !isspace((unsigned char)tmp[i]))
                out[w++] = tmp[i];
        }
        out[w] = '\0';
    }
}

/* Gate module initialization strictly to 3B6000M / 2K3000 in production,
 * or explicit sim_3a6000=1 verification mode on LASX-capable hosts.
 */
static int lasx_check_platform(char model_out[16])
{
    u32 prid = boot_cpu_data.processor_id;
    bool is_la364;

    read_iocsr_cpu_model(model_out);

    if (!cpu_has_lsx) {
        pr_err("lasx2lsx: CPU lacks LSX (128-bit SIMD) support\n");
        return -ENODEV;
    }
    if (!cpu_has_lbt) {
        pr_err("lasx2lsx: CPU lacks LBT extension required by jiscr1 runtime\n");
        return -ENODEV;
    }

    if (sim_3a6000) {
        if (!cpu_has_lasx) {
            pr_err("lasx2lsx: sim_3a6000=1 is only valid on LASX-capable verification hosts\n");
            return -EINVAL;
        }
        if (target_comm[0] == '\0' || (target_comm[0] == '*' && target_comm[1] == '\0')) {
            pr_err("lasx2lsx: sim_3a6000=1 requires a non-empty target_comm filter to protect host services\n");
            return -EINVAL;
        }
        g_patch_lasxdis = true;
        return 0;
    }

    /* Production mode: never initialize on CPUs that already have hardware LASX */
    if (cpu_has_lasx) {
        pr_info("lasx2lsx: CPU '%s' (PRID 0x%08x) natively supports LASX; module only initializes on 3B6000M / 2K3000\n", model_out[0] ? model_out : "unknown", prid);
        return -ENODEV;
    }

    is_la364 = ((prid & PRID_COMP_MASK) == PRID_COMP_LOONGSON) && ((prid & PRID_SERIES_MASK) == PRID_SERIES_LA364);

    if (!is_la364 || (model_out[0] != '\0' && !strstr(model_out, "3B6000M") && !strstr(model_out, "2K3000"))) {
        pr_info("lasx2lsx: unsupported CPU '%s' (PRID 0x%08x); module only initializes on 3B6000M / 2K3000\n", model_out[0] ? model_out : "unknown", prid);
        return -ENODEV;
    }

    g_patch_lasxdis = false;
    return 0;
}

/* Lockless, noinstr-safe process filter:
 *   - On 3B6000M / 2K3000 (!g_patch_lasxdis): empty target_comm matches ALL user tasks.
 *   - On 3A6000 verification (g_patch_lasxdis): empty/"*" target_comm is always rejected.
 *     Match the process leader so renamed audio/codec threads stay in simulation.
 */
static __always_inline bool should_intercept_current(void)
{
    const char* p = target_comm;
    const char* c = g_patch_lasxdis ? current->group_leader->comm : current->comm;
    char first = READ_ONCE(p[0]);
    int i;

    if (first == '\0')
        return !g_patch_lasxdis;

    if (unlikely(first == '*' && READ_ONCE(p[1]) == '\0'))
        return !g_patch_lasxdis;

    for (i = 0; i < TASK_COMM_LEN - 1; i++) {
        char ch = READ_ONCE(p[i]);
        if (ch == '\0')
            return true;
        if (c[i] != ch)
            return false;
    }
    return true;
}

static struct lasx_mm_ctx* lookup_mm_ctx_rcu(struct mm_struct* mm)
{
    struct lasx_mm_ctx* mctx;

    if (!mm)
        return NULL;
    hash_for_each_possible_rcu(lasx_mm_hash, mctx, hnode, (unsigned long)mm)
    {
        if (mctx->mm == mm)
            return mctx;
    }
    return NULL;
}

/* ==== BEGIN fn=free_mm_ctx_tctx_list ==== */
static void free_mm_ctx_tctx_list(struct lasx_mm_ctx* mctx)
{
    struct lasx_tctx_node *node, *tmp;
    unsigned long flags;
    LIST_HEAD(dead);

    spin_lock_irqsave(&mctx->lock, flags);
    list_for_each_entry_safe(node, tmp, &mctx->tctx_list, list)
    {
        list_del(&node->list);
        list_add(&node->list, &dead);
    }
    spin_unlock_irqrestore(&mctx->lock, flags);

    /* put_pid/kfree outside the spinlock: dropping the last struct pid ref can
     * release the pid namespace, which must not happen IRQ-disabled. */
    list_for_each_entry_safe(node, tmp, &dead, list)
    {
        list_del(&node->list);
        put_pid(node->owner_pid);
        node->owner_pid = NULL;
        kfree(node);
    }
}
/* ==== END fn=free_mm_ctx_tctx_list ==== */

static void lasx_mn_release(struct mmu_notifier* mn, struct mm_struct* mm)
{
    struct lasx_mm_ctx* mctx = container_of(mn, struct lasx_mm_ctx, mn);
    unsigned long flags;
    bool unhashed = false;

    (void)mm;
    spin_lock_irqsave(&lasx_mm_hash_lock, flags);
    if (!hlist_unhashed(&mctx->hnode)) {
        hash_del_rcu(&mctx->hnode);
        unhashed = true;
    }
    spin_unlock_irqrestore(&lasx_mm_hash_lock, flags);

    if (unhashed) {
        free_mm_ctx_tctx_list(mctx);
        kfree_rcu(mctx, rcu);
    }
}

static const struct mmu_notifier_ops lasx_mn_ops = {
    .release = lasx_mn_release,
};

#define LASX_RT_HINT_VA 0x50000000UL

static bool probe_rt_signature(unsigned long va)
{
    u8 sig[16];

    if (!va || va >= TASK_SIZE || (va & 0x3fffUL) != 0)
        return false;
    if (copy_from_user(sig, (const void __user*)va, sizeof(sig)) != 0)
        return false;
    return memcmp(sig, lasx_rt_blob, sizeof(sig)) == 0;
}

/* Detect an existing lasx_rt image inherited across fork() regardless of VA */
static unsigned long find_inherited_rt_base(struct mm_struct* mm)
{
    unsigned long cands[4];
    int n_cands = 0;
    int i;

    /* 1. Fast path: default hint address */
    if (probe_rt_signature(LASX_RT_HINT_VA))
        return LASX_RT_HINT_VA;

    /* 2. Check ancestor mm_structs in lasx_mm_hash */
    rcu_read_lock();
    {
        struct task_struct* p = current;
        int depth;
        for (depth = 0; depth < 4 && p; depth++) {
            struct task_struct* parent = rcu_dereference(p->real_parent);
            struct lasx_mm_ctx* pmctx;
            if (!parent || parent == p)
                break;
            pmctx = lookup_mm_ctx_rcu(READ_ONCE(parent->mm));
            if (pmctx && pmctx->rt_base && n_cands < (int)ARRAY_SIZE(cands))
                cands[n_cands++] = pmctx->rt_base;
            p = parent;
        }
    }
    rcu_read_unlock();

    for (i = 0; i < n_cands; i++) {
        if (probe_rt_signature(cands[i]))
            return cands[i];
    }

    /* 3. General VMA scan for anonymous R-X VMA of size LASX_RT_TEXT_SIZE */
    n_cands = 0;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0)
    mmap_read_lock(mm);
#else
    down_read(&mm->mmap_sem);
#endif
    {
        struct vm_area_struct* vma;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 1, 0)
        VMA_ITERATOR(vmi, mm, 0);
        for_each_vma(vmi, vma)
#else
        for (vma = mm->mmap; vma; vma = vma->vm_next)
#endif
        {
            if (!vma->vm_file && (vma->vm_flags & VM_EXEC) && (vma->vm_end - vma->vm_start) == LASX_RT_TEXT_SIZE) {
                cands[n_cands++] = vma->vm_start;
                if (n_cands >= (int)ARRAY_SIZE(cands))
                    break;
            }
        }
    }
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0)
    mmap_read_unlock(mm);
#else
    up_read(&mm->mmap_sem);
#endif

    for (i = 0; i < n_cands; i++) {
        if (probe_rt_signature(cands[i]))
            return cands[i];
    }

    return 0;
}

/* Map embedded lasx_rt_blob into current->mm on first LASX trap, or adopt
 * an existing lasx_rt mapping inherited across fork().
 */
static struct lasx_mm_ctx* get_or_create_mm_ctx(bool allow_inject)
{
    struct mm_struct* mm = current->mm;
    struct lasx_mm_ctx* mctx;
    unsigned long rt_base = 0, data_va;
    bool adopted = false;
    size_t off;
    int ret;
    unsigned long flags;

    if (!mm)
        return ERR_PTR(-EINVAL);

    rcu_read_lock();
    mctx = lookup_mm_ctx_rcu(mm);
    rcu_read_unlock();
    if (mctx)
        return mctx;

    mutex_lock(&lasx_inject_mutex);
    rcu_read_lock();
    mctx = lookup_mm_ctx_rcu(mm);
    rcu_read_unlock();
    if (mctx) {
        mutex_unlock(&lasx_inject_mutex);
        return mctx;
    }

    rt_base = find_inherited_rt_base(mm);
    if (rt_base != 0)
        adopted = true;

    if (!adopted && !allow_inject) {
        mutex_unlock(&lasx_inject_mutex);
        return ERR_PTR(-ENOENT);
    }

    if (!adopted) {
        /* 1. Map [0, LASX_RT_TOTAL_SIZE) as R-X (preferring LASX_RT_HINT_VA) */
        rt_base = vm_mmap(NULL, LASX_RT_HINT_VA, LASX_RT_TOTAL_SIZE, PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, 0);
        if (IS_ERR_VALUE(rt_base)) {
            mutex_unlock(&lasx_inject_mutex);
            return ERR_PTR((long)rt_base);
        }

        /* 2. Replace [LASX_RT_TEXT_SIZE, LASX_RT_TOTAL_SIZE) with RW data/bss */
        data_va = vm_mmap(NULL, rt_base + LASX_RT_TEXT_SIZE, LASX_RT_TOTAL_SIZE - LASX_RT_TEXT_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, 0);
        if (IS_ERR_VALUE(data_va)) {
            vm_munmap(rt_base, LASX_RT_TOTAL_SIZE);
            mutex_unlock(&lasx_inject_mutex);
            return ERR_PTR((long)data_va);
        }

        /* 3. Populate runtime image via FOLL_FORCE|FOLL_WRITE (flushes I-cache) */
        for (off = 0; off < LASX_RT_FILE_SIZE;) {
            size_t chunk = min_t(size_t, 0x4000UL, LASX_RT_FILE_SIZE - off);
            int written = access_process_vm(current, rt_base + off, (void*)(lasx_rt_blob + off), (int)chunk, FOLL_FORCE | FOLL_WRITE);
            if (written != (int)chunk) {
                vm_munmap(rt_base, LASX_RT_TOTAL_SIZE);
                mutex_unlock(&lasx_inject_mutex);
                return ERR_PTR(-EFAULT);
            }
            off += chunk;
        }
        __asm__ volatile("ibar 0" ::: "memory");
    }

    mctx = kzalloc(sizeof(*mctx), GFP_KERNEL);
    if (!mctx) {
        if (!adopted)
            vm_munmap(rt_base, LASX_RT_TOTAL_SIZE);
        mutex_unlock(&lasx_inject_mutex);
        return ERR_PTR(-ENOMEM);
    }

    mctx->mm = mm;
    mctx->rt_base = rt_base;
    spin_lock_init(&mctx->lock);
    INIT_LIST_HEAD(&mctx->tctx_list);
    mctx->mn.ops = &lasx_mn_ops;

    ret = mmu_notifier_register(&mctx->mn, mm);
    if (ret) {
        kfree(mctx);
        if (!adopted)
            vm_munmap(rt_base, LASX_RT_TOTAL_SIZE);
        mutex_unlock(&lasx_inject_mutex);
        return ERR_PTR(ret);
    }
    mctx->mn_registered = true;

    spin_lock_irqsave(&lasx_mm_hash_lock, flags);
    hash_add_rcu(lasx_mm_hash, &mctx->hnode, (unsigned long)mm);
    spin_unlock_irqrestore(&lasx_mm_hash_lock, flags);

    atomic_long_inc(&cnt_mm_injections);
    mutex_unlock(&lasx_inject_mutex);
    return mctx;
}

/* ==== BEGIN fn=is_tctx_owner_alive ==== */
static bool is_tctx_owner_alive(struct mm_struct* mm, struct pid* owner, pid_t nr, u64 stime)
{
    struct task_struct* task;
    bool alive = false;

    if (!owner) {
        if (dbg_log >= 1)
            pr_err_ratelimited("lasx2lsx: alive-check nr=%d stime=%llx -> no-owner-pid\n", nr, (u64)stime);
        return false;
    }

    rcu_read_lock();
    task = pid_task(owner, PIDTYPE_PID);
    {
        /* dbg_anomaly 注入：强制 stime 不匹配，走 alive-anomaly 保守判活路径 */
        u64 stime_chk = dbg_anomaly ? (stime ^ 1UL) : stime;
        if (!task || (task->flags & PF_EXITING)) {
            /* 真死形态：pid 已 detach（task==NULL）或线程正在退出
             * （PF_EXITING 后不再进用户态，其 rt 栈可安全回收） */
            if (dbg_log >= 1)
                pr_err_ratelimited("lasx2lsx: alive-check nr=%d stime=%llx -> task=%p exiting=%d\n",
                                   nr, (u64)stime, task, task ? !!(task->flags & PF_EXITING) : -1);
        } else if (READ_ONCE(task->mm) == mm && task->start_time == stime_chk) {
            alive = true;
        } else {
        /* 活线程（非 exiting）但 mm/stime 不匹配：静态复查（OHOS linux-6.6
         * 源码）start_time 仅 copy_process 一处赋值、同进程线程共享 mm，
         * 两条件对活线程不应失败——出现即异常形态（现场取证点）。保守
         * 按活处理：宁可泄漏一个节点，也不 reclaim 活线程正在使用/即将
         * 使用的 rt 栈（tctx 乒乓 = 现场视频崩溃根因）。 */
        if (dbg_log >= 1)
            pr_err_ratelimited("lasx2lsx: alive-check nr=%d stime=%llx -> alive-anomaly mm_ok=%d stime_ok=%d task_mm=%p task_stime=%llx comm=%s/%d%s\n",
                               nr, (u64)stime,
                               READ_ONCE(task->mm) == mm, task->start_time == stime_chk,
                               READ_ONCE(task->mm), (u64)task->start_time, task->comm, task->pid,
                               dbg_anomaly ? " [injected]" : "");
        alive = true;
    }
    }
    rcu_read_unlock();

    /* Double-check: 保守复验一次（owner 引用已 pin 住 struct pid，pid_task 在
     * RCU 下只会看到 detach/exiting 的真死；保留日志便于注入验证对照）。 */
    if (!alive) {
        bool alive2 = false;
        rcu_read_lock();
        task = pid_task(owner, PIDTYPE_PID);
        /* 与主判定同构：task 存活且非 exiting 即按活处理
         * （mm/stime 异常也判活，保守原则一致） */
        if (task && !(task->flags & PF_EXITING)) {
            alive2 = true;
            if ((READ_ONCE(task->mm) != mm || task->start_time != stime) && dbg_log >= 1)
                pr_err_ratelimited("lasx2lsx: alive-check nr=%d stime=%llx -> double-check alive-anomaly mm_ok=%d stime_ok=%d comm=%s/%d\n",
                                   nr, (u64)stime, READ_ONCE(task->mm) == mm,
                                   task->start_time == stime, task->comm, task->pid);
        }
        rcu_read_unlock();
        if (alive2) {
            if (dbg_log >= 1)
                pr_err_ratelimited("lasx2lsx: alive-check nr=%d stime=%llx -> double-check rescued (transient miss)\n",
                                   nr, (u64)stime);
            alive = true;   /* 落到统一出口，接受 dbg_misjudge 覆盖 */
        }
    }
    /* dbg_misjudge 注入：绕过全部检查与救援强制判死（模拟现场活线程误判，
     * 压测 in_rt reclaim-skip 最后防线）；仅验证用，默认 0。 */
    if (alive && dbg_misjudge) {
        pr_err("lasx2lsx: alive-check nr=%d stime=%llx -> misjudge-forced alive=false (dbg_misjudge)\n",
               nr, (u64)stime);
        alive = false;
    }
    return alive;
}
/* ==== END fn=is_tctx_owner_alive ==== */

/* Whether the judged-dead owner still has a live task referencing its pid.
 * no-pid/exiting deaths mean nobody can be executing in that rt stack
 * anymore, so a lingering in_rt=ACTIVE there is orphaned state and the slot
 * is safe to reclaim.  Only a live (misjudged) owner needs the reclaim-skip
 * protection; skipping orphans forever would leak one 64KB node per such
 * thread and crowd the 8-slot candidate window. */
/* ==== BEGIN fn=tctx_owner_task_live ==== */
static bool tctx_owner_task_live(struct pid* owner, u64 stime)
{
    struct task_struct* t;
    bool live = false;

    if (!owner)
        return false;
    rcu_read_lock();
    t = pid_task(owner, PIDTYPE_PID);
    if (t && !(t->flags & PF_EXITING) && t->start_time == stime)
        live = true;
    rcu_read_unlock();
    return live;
}
/* ==== END fn=tctx_owner_task_live ==== */

static int init_user_tctx(unsigned long uaddr, unsigned long rt_base, bool clear_td)
{
    struct lasx_trap_frame __user* utf = (struct lasx_trap_frame __user*)uaddr;

    if (clear_td) {
        if (clear_user((void __user*)(uaddr + LASX_TD_OFFSET), LASX_TD_CLEAR_SIZE) != 0)
            return -EFAULT;
    }

    if (put_user((u64)LASX_TCTX_MAGIC, &utf->magic) || put_user((u64)rt_base, &utf->rt_base) || put_user((u64)LASX_RT_TEXT_SIZE, &utf->rt_text_len) || put_user((u32)LASX_IN_RT_NONE, &utf->in_rt) ||
        put_user((u32)0, &utf->trap_count)) {
        return -EFAULT;
    }
    return 0;
}

/* Read-only tctx lookup for diagnostic paths: enriching a log line must not
 * allocate a 64KB tctx or reclaim someone else's node (that would mutate the
 * state machine and the tctx-new/reclaim counters the defenses are verified
 * with).  Returns 0 when no node matches the current thread. */
/* ==== BEGIN fn=lookup_tctx ==== */
static unsigned long lookup_tctx(struct lasx_mm_ctx* mctx)
{
    struct pid* owner = task_pid(current);
    u64 stime = current->start_time;
    struct lasx_tctx_node *node;
    unsigned long uaddr = 0;
    unsigned long flags;

    spin_lock_irqsave(&mctx->lock, flags);
    list_for_each_entry(node, &mctx->tctx_list, list)
    {
        if (node->owner_pid == owner && node->start_time == stime) {
            uaddr = node->uaddr;
            break;
        }
    }
    spin_unlock_irqrestore(&mctx->lock, flags);
    return uaddr;
}
/* ==== END fn=lookup_tctx ==== */

/* ==== BEGIN fn=get_or_create_tctx ==== */
/* Look up, recycle from exited thread, or allocate 64KB per-thread context */
static unsigned long get_or_create_tctx(struct lasx_mm_ctx* mctx)
{
    struct pid* owner = task_pid(current);
    pid_t pid = task_pid_nr(current);
    u64 stime = current->start_time;
    struct lasx_tctx_node *node, *reclaim = NULL;
    struct pid* self_ref;
    unsigned long uaddr = 0;
    unsigned long flags;

    uaddr = lookup_tctx(mctx);
    if (uaddr)
        return uaddr;

    if (!owner)
        return (unsigned long)-EINVAL;
    self_ref = get_pid(owner);
    if (!self_ref)
        return (unsigned long)-EINVAL;

    mutex_lock(&lasx_inject_mutex);

    /* Re-check under mutex and collect up to 8 candidate slots to test liveness.
     * Each candidate pins its owner's struct pid across the lock drop so the
     * liveness check cannot observe a recycled pid number. */
    {
        struct lasx_tctx_node* cands[8];
        struct pid* cand_owners[8];
        pid_t cand_pids[8];
        u64 cand_stimes[8];
        int n_cands = 0, i;

        spin_lock_irqsave(&mctx->lock, flags);
        list_for_each_entry(node, &mctx->tctx_list, list)
        {
            if (node->owner_pid == owner && node->start_time == stime) {
                uaddr = node->uaddr;
                break;
            }
            if (n_cands < (int)ARRAY_SIZE(cands)) {
                cands[n_cands] = node;
                cand_owners[n_cands] = get_pid(node->owner_pid);
                cand_pids[n_cands] = node->pid;
                cand_stimes[n_cands] = node->start_time;
                n_cands++;
            }
        }
        spin_unlock_irqrestore(&mctx->lock, flags);

        if (uaddr) {
            for (i = 0; i < n_cands; i++)
                put_pid(cand_owners[i]);
            put_pid(self_ref);
            mutex_unlock(&lasx_inject_mutex);
            return uaddr;
        }

        for (i = 0; i < n_cands; i++) {
            u32 owner_in_rt = 0;
            if (is_tctx_owner_alive(mctx->mm, cand_owners[i], cand_pids[i], cand_stimes[i]))
                continue;
            /* 判死但其 tctx 仍在 rt 执行中（in_rt!=NONE）且 owner 仍有活
             * task（活线程误判的现场形态）：此时抢栈会直接破坏对方执行——
             * 跳过该候选，让当前线程走 alloc 新节点。owner 已无活 task
             *（真死/exiting）时 in_rt 残留必为孤儿状态，直接回收。
             * dbg_no_skip=1 时旁路该防线（与 dbg_misjudge=1 联用复现现场
             * 崩溃）。 */
            if (!dbg_no_skip &&
                tctx_owner_task_live(cand_owners[i], cand_stimes[i]) &&
                get_user(owner_in_rt, &((struct lasx_trap_frame __user*)cands[i]->uaddr)->in_rt) == 0 &&
                owner_in_rt != LASX_IN_RT_NONE) {
                if (dbg_log >= 1)
                    pr_err("lasx2lsx: tctx-reclaim-skip uaddr=%lx nr=%d in_rt=%u (owner judged dead but still in rt)\n",
                           cands[i]->uaddr, cand_pids[i], owner_in_rt);
                continue;
            }
            reclaim = cands[i];
            break;
        }
        for (i = 0; i < n_cands; i++)
            put_pid(cand_owners[i]);
    }

    if (reclaim) {
        pid_t old_pid = reclaim->pid;
        u64 old_stime = reclaim->start_time;
        if (init_user_tctx(reclaim->uaddr, mctx->rt_base, true) == 0) {
            struct pid* old_owner;
            spin_lock_irqsave(&mctx->lock, flags);
            old_owner = reclaim->owner_pid;
            reclaim->owner_pid = self_ref;
            reclaim->pid = pid;
            reclaim->start_time = stime;
            uaddr = reclaim->uaddr;
            spin_unlock_irqrestore(&mctx->lock, flags);
            self_ref = NULL; /* ownership transferred to node */
            put_pid(old_owner);

            atomic_long_inc(&cnt_tctx_reused);
            if (dbg_log >= 1)
                pr_err("lasx2lsx: tctx-reclaim uaddr=%lx new_pid=%d/%llx old_pid=%d/%llx comm=%s/%d\n",
                       uaddr, pid, (u64)stime, old_pid, old_stime, current->comm, current->pid);
            mutex_unlock(&lasx_inject_mutex);
            return uaddr;
        }
    }

    uaddr = vm_mmap(NULL, 0, LASX_TCTX_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, 0);
    if (IS_ERR_VALUE(uaddr)) {
        put_pid(self_ref);
        mutex_unlock(&lasx_inject_mutex);
        return uaddr;
    }

    if (init_user_tctx(uaddr, mctx->rt_base, false) != 0) {
        vm_munmap(uaddr, LASX_TCTX_SIZE);
        put_pid(self_ref);
        mutex_unlock(&lasx_inject_mutex);
        return (unsigned long)-EFAULT;
    }

    node = kmalloc(sizeof(*node), GFP_KERNEL);
    if (!node) {
        vm_munmap(uaddr, LASX_TCTX_SIZE);
        put_pid(self_ref);
        mutex_unlock(&lasx_inject_mutex);
        return (unsigned long)-ENOMEM;
    }
    node->owner_pid = self_ref;
    node->pid = pid;
    node->start_time = stime;
    node->uaddr = uaddr;

    spin_lock_irqsave(&mctx->lock, flags);
    list_add(&node->list, &mctx->tctx_list);
    spin_unlock_irqrestore(&mctx->lock, flags);

    atomic_long_inc(&cnt_tctx_allocs);
    if (dbg_log >= 1)
        pr_err("lasx2lsx: tctx-new uaddr=%lx pid=%d stime=%llx comm=%s/%d\n",
               uaddr, pid, (u64)stime, current->comm, current->pid);
    mutex_unlock(&lasx_inject_mutex);
    return uaddr;
}
/* ==== END fn=get_or_create_tctx ==== */

/* Exact LoongArch LASX 256-bit opcode recognizer */
static bool is_lasx_insn(u32 instr)
{
    u32 top8 = instr >> 24;

    if (top8 >= 0x74 && top8 <= 0x77)
        return true;
    if (top8 == 0x0a)
        return true;
    if (top8 == 0x0c)
        return ((instr >> 23) & 1U) != 0;
    if (top8 == 0x0d) {
        u32 lo = (instr >> 20) & 7U;
        return (lo == 2U || lo == 6U);
    }
    if (top8 == 0x2c)
        return ((instr >> 23) & 1U) != 0;
    if (top8 == 0x32 || top8 == 0x33)
        return true;
    /* XVLDX (0x7090) and XVSTX (0x7098) */
    if ((instr >> 15) == 0x7090U || (instr >> 15) == 0x7098U)
        return true;
    return false;
}

static inline bool is_jiscr1_insn(u32 instr) { return (instr & 0xfc0003e0U) == 0x48000300U; }

/* ==== BEGIN fn=redirect_to_lasx_rt ==== */
static int redirect_to_lasx_rt(struct pt_regs* regs, struct lasx_mm_ctx* mctx, unsigned long tctx_uaddr, u32 trap_kind)
{
    struct lasx_trap_frame __user* utf = (struct lasx_trap_frame __user*)tctx_uaddr;
    u32 mflags = (u32)atomic_read(&g_mode_flags);
    struct vm_area_struct* vma;
    u64 code_lo = 0, code_hi = 0;

    /* Record the VMA that contains the faulting instruction so the runtime's
     * loop scanner can clamp its code reads to mapped memory.  Done before
     * in_rt is set: in_rt=ACTIVE must stay the last failing write, otherwise
     * an -EFAULT here would leave the thread permanently marked as in-rt.
     * Reuse the cached window when the pc is inside it (steady state), only
     * fall back to find_vma when it escapes (hot-path suggestion #8). */
    {
        u64 c_lo = READ_ONCE(mctx->win_lo);
        u64 c_hi = READ_ONCE(mctx->win_hi);

        if (regs->csr_era >= c_lo && regs->csr_era < c_hi) {
            code_lo = c_lo;
            code_hi = c_hi;
        } else {
            {
                struct mm_struct* mm = current->mm;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0)
                mmap_read_lock(mm);
#else
                down_read(&mm->mmap_sem);
#endif
                vma = find_vma(mm, regs->csr_era);
                if (vma && vma->vm_start <= regs->csr_era) {
                    code_lo = (u64)vma->vm_start;
                    code_hi = (u64)vma->vm_end;
                }
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0)
                mmap_read_unlock(mm);
#else
                up_read(&mm->mmap_sem);
#endif
            }
            if (code_hi) {
                WRITE_ONCE(mctx->win_lo, code_lo);
                WRITE_ONCE(mctx->win_hi, code_hi);
            }
        }
    }

    if (put_user((u64)regs->csr_era, &utf->orig_pc) || put_user((u64)regs->regs[3], &utf->orig_sp) || put_user((u64)regs->regs[4], &utf->orig_a0) || put_user((u64)regs->regs[1], &utf->orig_ra) ||
        put_user(mflags, &utf->mode_flags) || put_user(trap_kind, &utf->trap_kind) ||
        put_user(code_lo, &utf->code_lo) || put_user(code_hi, &utf->code_hi) ||
        put_user((u32)LASX_IN_RT_ACTIVE, &utf->in_rt))
        return -EFAULT;

    regs->regs[4] = tctx_uaddr;
    regs->regs[3] = tctx_uaddr + LASX_STACK_TOP_OFF;
    regs->csr_era = mctx->rt_base;

    /* Keep the thread SCR2 snapshot coherent with the hardware $scr2 that
     * the runtime binds, so any later _restore_lbt() (e.g. lazy own_lbt after a
     * context switch) resumes with the correct thread-data pointer.  The
     * layout differs per kernel line: vendor 4.19 and mainline 6.6+ keep it in
     * thread.lbt (struct loongarch_lbt), while vendor 5.4 and mainline
     * 5.19..6.5 keep top-level thread.scr2. */
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 0, 0) || LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 0)
    current->thread.lbt.scr2 = tctx_uaddr + LASX_TD_OFFSET;
#else
    current->thread.scr2 = tctx_uaddr + LASX_TD_OFFSET;
#endif
    return 0;
}
/* ==== END fn=redirect_to_lasx_rt ==== */

enum lasx_trap_result {
    LASX_TRAP_HANDLED,
    LASX_TRAP_NATIVE,
    LASX_TRAP_RI,
};

/* Called with IRQs enabled, outside the atomic die-notifier chain. */
static enum lasx_trap_result lasx_handle_trap(struct pt_regs* regs, int trapnr)
{
    struct lasx_mm_ctx* mctx;
    unsigned long tctx_uaddr;
    u32 insn, in_rt = LASX_IN_RT_NONE;
    bool named = should_intercept_current();
    bool enabled = READ_ONCE(enable_runtime);

    if (irqs_disabled())
        return LASX_TRAP_RI;
    current->thread.trap_nr = trapnr;
    if (get_user(insn, (u32 __user*)regs->csr_era))
        return LASX_TRAP_RI;

    /* Debug: record the trapping instruction and its base-register value so
     * emulation faults (e.g. store through a NULL base) can be attributed. */
    if (dbg_log >= 2 && dbg_trap_limit > 0 && is_lasx_insn(insn)) {
        u32 rj = (insn >> 5) & 0x1f;
        pr_err("lasx2lsx: lasx-trap insn=%08x pc=%llx rj=%u rj_val=%llx comm=%s/%d\n",
               insn, (u64)regs->csr_era, rj, (u64)regs->regs[rj], current->comm, current->pid);
        dbg_trap_limit--;
    }

    /* Watch for a corrupted $r5 (should hold a pointer, never a tiny value):
     * independent of dbg_trap_limit so the trapping instruction right before
     * the corruption stays visible.  The crash-site window (low 12 bits
     * 0x358..0x364 of libffmpeg's xvldi/xvstx/xvst trio) is logged
     * unconditionally so the r5 value right after add.d is also captured. */
    if ((regs->regs[5] > 0 && regs->regs[5] < 0x10000UL) ||
        (((u32)regs->csr_era & 0xfffU) >= 0x358U && ((u32)regs->csr_era & 0xfffU) <= 0x364U &&
         (insn == 0x77e00000U || insn == 0x384c6480U || insn == 0x2cc080a0U))) {
        u64 tpc = 0;
        struct lasx_mm_ctx* rmctx;
        unsigned long rtctx;
        rcu_read_lock();
        rmctx = lookup_mm_ctx_rcu(current->mm);
        rcu_read_unlock();
        if (rmctx) {
            rtctx = lookup_tctx(rmctx);
            if (rtctx)
                get_user(tpc, (u64 __user*)(rtctx + TF_OFF_ORIG_PC));
        }
        if (dbg_log >= 2)
            pr_err_ratelimited("lasx2lsx: r5-suspect val=%llx pc=%llx tf_pc=%llx insn=%08x r4=%llx r22=%llx r25=%llx r1=%llx r23=%llx r18=%llx comm=%s/%d\n",
                               (u64)regs->regs[5], (u64)regs->csr_era, tpc, insn,
                               (u64)regs->regs[4], (u64)regs->regs[22], (u64)regs->regs[25],
                               (u64)regs->regs[1], (u64)regs->regs[23], (u64)regs->regs[18],
                               current->comm, current->pid);
    }

    /* rt probe-install report: lets us see which process actually installed
     * the SIGSEGV fault probe (distinguishes "probe missing" from "probe
     * overridden by crashpad"). */
    if (trapnr == EXCCODE_INE && regs->regs[11] == LASX_HCALL_PROBE_MAGIC && insn == LASX_HCALL_INSN) {
        if (dbg_log >= 1)
            pr_err("lasx2lsx: probe-installed comm=%s/%d tid=%lld sa_ret=%lld\n",
                   current->comm, current->pid, (long long)regs->regs[4], (long long)regs->regs[5]);
        regs->csr_era += 4;
        return LASX_TRAP_HANDLED;
    }

    /* xvst low-target report: the runtime found mem+off below 64KB.  Read
     * uc->__gregs[rj] from the user ucontext ourselves so we can tell a
     * mis-filled ucontext from a bad base-register read. */
    if (trapnr == EXCCODE_INE && regs->regs[11] == LASX_HCALL_XVST_MAGIC && insn == LASX_HCALL_INSN) {
        u64 ucaddr = regs->regs[4];
        u32 xinstr = (u32)regs->regs[5];
        int xrj = (int)regs->regs[6];
        u64 xmem = regs->regs[7];
        u64 xrecheck = regs->regs[8]; /* $a4: rt-side re-read just before hypercall */
        u64 gpr_at_uc = 0, gpr0 = 0, gpr18 = 0;
        struct lasx_mm_ctx* xmctx;
        unsigned long xtctx = 0;
        rcu_read_lock();
        xmctx = lookup_mm_ctx_rcu(current->mm);
        rcu_read_unlock();
        if (xmctx)
            xtctx = lookup_tctx(xmctx);
        if (ucaddr && ucaddr < TASK_SIZE) {
            if (xrj >= 0 && xrj < 32)
                access_process_vm(current, ucaddr + 184 + (u64)xrj * 8, &gpr_at_uc, 8, FOLL_FORCE);
            access_process_vm(current, ucaddr + 184, &gpr0, 8, FOLL_FORCE);
            access_process_vm(current, ucaddr + 184 + 18 * 8, &gpr18, 8, FOLL_FORCE);
        }
        if (dbg_log >= 2)
            pr_err("lasx2lsx: xvst-suspect uc=%llx tctx=%lx tpid=%d tgid=%d instr=%08x rj=%d rj_raw=%llx mem=%llx recheck=%llx uc.gregs[rj]=%llx g0=%llx g18=%llx comm=%s/%d\n",
                   ucaddr, xtctx, task_pid_nr(current), task_tgid_nr(current), xinstr, xrj, (u64)regs->regs[6], xmem, xrecheck, gpr_at_uc, gpr0, gpr18,
                   current->comm, current->pid);
        regs->csr_era += 4;
        return LASX_TRAP_HANDLED;
    }

    /* rt fault-report hypercall: the runtime's SIGSEGV probe passes si_addr in
     * $a4 and the raw ucontext pointer in $a5; log both (kernel-side, always
     * visible in dmesg) and skip the trapping word. */
    if (trapnr == EXCCODE_INE && regs->regs[11] == LASX_HCALL_FAULT_MAGIC && insn == LASX_HCALL_INSN) {
        u64 fault_addr = regs->regs[4];
        u64 uctx = regs->regs[5];
        u8 buf[448];
        u64 sc_pc = 0;
        u32 insn_at_pc = 0;
        struct lasx_mm_ctx* fmctx;
        unsigned long ftctx;
        memset(buf, 0, sizeof(buf));
        if (uctx && uctx < TASK_SIZE)
            access_process_vm(current, uctx, buf, sizeof(buf), FOLL_FORCE);
        /* Kernel new-world frame: sc_pc at +176, sc_regs[32] at +184. */
        memcpy(&sc_pc, buf + 176, 8);
        if (sc_pc && sc_pc < TASK_SIZE)
            get_user(insn_at_pc, (u32 __user*)sc_pc);
        pr_err("lasx2lsx: rt-fault addr=0x%llx sc_pc=0x%llx(insn=%08x)\n",
               fault_addr, sc_pc, insn_at_pc);
        /* Cross-print several qwords of the reported context so a mis-based
         * ucontext pointer (or a shifted pc field) is visible immediately:
         * q0@0, q21@168, q22@176, q23@184, q24@192, q47@376. */
        {
            u64 q0, q21, q22, q23, q24, q47;
            memcpy(&q0, buf + 0, 8);
            memcpy(&q21, buf + 168, 8);
            memcpy(&q22, buf + 176, 8);
            memcpy(&q23, buf + 184, 8);
            memcpy(&q24, buf + 192, 8);
            memcpy(&q47, buf + 376, 8);
            pr_err("lasx2lsx: rt-fault-uc q0=%llx q21=%llx q22=%llx q23=%llx q24=%llx q47=%llx uctx=%llx\n",
                   q0, q21, q22, q23, q24, q47, uctx);
        }
        /* Compare the fault-time GPRs (sc_regs) against the user GPRs saved
         * at the last rt entry (tf->gpr); only print the diverging ones so a
         * corrupted register stands out immediately. */
        rcu_read_lock();
        fmctx = lookup_mm_ctx_rcu(current->mm);
        rcu_read_unlock();
        if (fmctx) {
            u64 tf_gpr[32];
            int gi;
            ftctx = lookup_tctx(fmctx);
            if (ftctx) {
                memset(tf_gpr, 0, sizeof(tf_gpr));
                for (gi = 0; gi < 32; gi++)
                    get_user(tf_gpr[gi], &((struct lasx_trap_frame*)ftctx)->gpr[gi]);
                for (gi = 0; gi < 32; gi++) {
                    u64 sc_gpr = 0;
                    memcpy(&sc_gpr, buf + 184 + gi * 8, 8);
                    if (sc_gpr != tf_gpr[gi] && dbg_log >= 1)
                        pr_err("lasx2lsx: rt-fault GPR diff r%d: sc=0x%llx tf=0x%llx\n",
                               gi, sc_gpr, tf_gpr[gi]);
                }
            }
        }
        regs->csr_era += 4;
        return LASX_TRAP_HANDLED;
    }

    /* Native LBT instructions, including runtime register binding, need the
     * original hardware handler. Only external jiscr1 sites need a context. */
    if (trapnr == EXCCODE_BTDIS && !is_jiscr1_insn(insn))
        return LASX_TRAP_NATIVE;

    rcu_read_lock();
    mctx = lookup_mm_ctx_rcu(current->mm);
    rcu_read_unlock();

    if (!mctx && !named) {
        mctx = get_or_create_mm_ctx(false);
        if (IS_ERR(mctx)) {
            if (PTR_ERR(mctx) == -ENOENT)
                return trapnr == EXCCODE_INE ? LASX_TRAP_RI : LASX_TRAP_NATIVE;
            return LASX_TRAP_RI;
        }
    }

    if (trapnr == EXCCODE_INE && regs->regs[11] == LASX_HCALL_MAGIC && insn == LASX_HCALL_INSN) {
        unsigned long target_pc = regs->regs[4];
        u32 new_insn = (u32)regs->regs[5];
        int written = -EFAULT;

        if ((target_pc & 3UL) == 0 && target_pc < TASK_SIZE)
            written = access_process_vm(current, target_pc, &new_insn, sizeof(new_insn), FOLL_FORCE | FOLL_WRITE);
        regs->regs[4] = written == sizeof(new_insn) ? 0UL : (unsigned long)-EFAULT;
        regs->csr_era += 4;
        if (written == sizeof(new_insn))
            atomic_long_inc(&cnt_hcall_patches);
        return LASX_TRAP_HANDLED;
    }

    if (trapnr == EXCCODE_LASXDIS)
        atomic_long_inc(&cnt_lasx_intercepted);
    /* Existing jiscr1 patches still need SCR bindings after injection stops. */
    if (!enabled && trapnr != EXCCODE_BTDIS) {
        if (trapnr == EXCCODE_INE && is_lasx_insn(insn))
            atomic_long_inc(&cnt_lasx_intercepted);
        return LASX_TRAP_RI;
    }
    if (!is_lasx_insn(insn) && !is_jiscr1_insn(insn)) {
        atomic_long_inc(&cnt_sigill_passthrough);
        return LASX_TRAP_RI;
    }
    if (trapnr == EXCCODE_INE && is_lasx_insn(insn))
        atomic_long_inc(&cnt_lasx_intercepted);

    if (!mctx)
        mctx = get_or_create_mm_ctx(trapnr != EXCCODE_BTDIS && named);
    if (IS_ERR(mctx))
        return trapnr == EXCCODE_BTDIS && PTR_ERR(mctx) == -ENOENT ? LASX_TRAP_NATIVE : LASX_TRAP_RI;

    if (regs->csr_era >= mctx->rt_base && regs->csr_era < mctx->rt_base + LASX_RT_TOTAL_SIZE)
        return trapnr == EXCCODE_BTDIS ? LASX_TRAP_NATIVE : LASX_TRAP_RI;

    tctx_uaddr = get_or_create_tctx(mctx);
    if (IS_ERR_VALUE(tctx_uaddr))
        return LASX_TRAP_RI;

    if (trapnr != EXCCODE_BTDIS && get_user(in_rt, &((struct lasx_trap_frame __user*)tctx_uaddr)->in_rt) == 0) {
        if (in_rt == LASX_IN_RT_PASSTHRU) {
            put_user((u32)LASX_IN_RT_NONE, &((struct lasx_trap_frame __user*)tctx_uaddr)->in_rt);
            atomic_long_inc(&cnt_sigill_passthrough);
            return LASX_TRAP_RI;
        }
        if (in_rt == LASX_IN_RT_ACTIVE)
            return LASX_TRAP_RI;
    }

    if (redirect_to_lasx_rt(regs, mctx, tctx_uaddr, trapnr == EXCCODE_BTDIS ? LASX_TRAP_LBT_INIT : LASX_TRAP_LASX_INSN))
        return LASX_TRAP_RI;
    atomic_long_inc(trapnr == EXCCODE_BTDIS ? &cnt_lbt_inits : &cnt_rt_upcalls);
    return LASX_TRAP_HANDLED;
}

/* Modern vector stubs enter with IRQs off and context tracking still in user
 * mode. Establish the same boundary as the original C handlers before sleeping.
 * On the legacy path the wrapper enables IRQs after tracking its lifetime. */
static __always_inline enum lasx_trap_result lasx_user_trap(struct pt_regs* regs, int trapnr)
{
#if LASX_USE_IRQENTRY
    irqentry_state_t state = kernel_irqentry_enter(regs);
    enum lasx_trap_result result;
    unsigned long resume_pc;

    instrumentation_begin();
    local_irq_enable();
    result = lasx_handle_trap(regs, trapnr);
    resume_pc = regs->csr_era;
    local_irq_disable();
    instrumentation_end();
    kernel_irqentry_exit(regs, state);

    /* Exit may have delivered a pending signal. Do not pass that signal
     * handler's PC to the original handler for the old exception. Sigreturn
     * will retry the original instruction if it still needs native handling. */
    if (regs->csr_era != resume_pc)
        return LASX_TRAP_HANDLED;
    return result;
#else
    return lasx_handle_trap(regs, trapnr);
#endif
}

asmlinkage void noinstr my_do_ri(struct pt_regs* regs);
asmlinkage void noinstr my_do_lasx(struct pt_regs* regs);
asmlinkage void noinstr my_do_lbt(struct pt_regs* regs);

asmlinkage void noinstr my_do_ri(struct pt_regs* regs)
{
    struct lasx_active_trap active;
    lasx_trap_enter(&active);
#if !LASX_USE_IRQENTRY
    local_irq_enable();
#endif
    if (!user_mode(regs) || lasx_user_trap(regs, EXCCODE_INE) != LASX_TRAP_HANDLED)
        orig_do_ri(regs);
    local_irq_disable();
    lasx_trap_exit(&active);
}

asmlinkage void noinstr my_do_lasx(struct pt_regs* regs)
{
    enum lasx_trap_result result;

    struct lasx_active_trap active;
    lasx_trap_enter(&active);
#if !LASX_USE_IRQENTRY
    local_irq_enable();
#endif
    result = user_mode(regs) ? lasx_user_trap(regs, EXCCODE_LASXDIS) : LASX_TRAP_NATIVE;
    if (result == LASX_TRAP_NATIVE) {
        lasx_noinstr_atomic_inc(&cnt_lasx_passthrough);
        orig_do_lasx(regs);
    } else if (result == LASX_TRAP_RI) {
        orig_do_ri(regs);
    }
    local_irq_disable();
    lasx_trap_exit(&active);
}

asmlinkage void noinstr my_do_lbt(struct pt_regs* regs)
{
    enum lasx_trap_result result;

    struct lasx_active_trap active;
    lasx_trap_enter(&active);
#if !LASX_USE_IRQENTRY
    /* LBT can fault inside IRQ-off FP save/restore. Match the kernel KMODE
     * entry: unlike RI/LASX, it preserves the interrupted IRQ state. */
    if (regs->csr_prmd & CSR_PRMD_PIE)
        local_irq_enable();
#endif
    result = user_mode(regs) ? lasx_user_trap(regs, EXCCODE_BTDIS) : LASX_TRAP_NATIVE;
    if (result == LASX_TRAP_NATIVE)
        orig_do_lbt(regs);
    else if (result == LASX_TRAP_RI)
        orig_do_ri(regs);
    local_irq_disable();
    lasx_trap_exit(&active);
}

static bool local_vectors_match(bool allow_patched)
{
    unsigned long eentry = csr_read64(LOONGARCH_CSR_EENTRY);
    const void *ri, *lbt, *lasx;

    if (!eentry || local_vec_stride() != vec_stride)
        return false;
    ri = (void*)(eentry + EXCCODE_INE * vec_stride);
    lbt = (void*)(eentry + EXCCODE_BTDIS * vec_stride);
    lasx = (void*)(eentry + EXCCODE_LASXDIS * vec_stride);
#define ENTRY_MATCH(p, name) (!memcmp(p, saved_##name##_insns, sizeof(saved_##name##_insns)) || \
    (allow_patched && !memcmp(p, patched_##name##_insns, sizeof(patched_##name##_insns))))
    return ENTRY_MATCH(ri, ri) && ENTRY_MATCH(lbt, lbt) && (!g_patch_lasxdis || ENTRY_MATCH(lasx, lasx));
#undef ENTRY_MATCH
}

struct sm_patch_req {
    bool restore;
    atomic_t checked, errors;
};

static void write_local_eentry_vectors(const struct sm_patch_req* req)
{
    unsigned long eentry = csr_read64(LOONGARCH_CSR_EENTRY);
    u32 *ri = (void*)(eentry + EXCCODE_INE * vec_stride);
    u32 *lbt = (void*)(eentry + EXCCODE_BTDIS * vec_stride);
    u32 *lasx = (void*)(eentry + EXCCODE_LASXDIS * vec_stride);
    const u32 *ri_insns = req->restore ? saved_ri_insns : patched_ri_insns;
    const u32 *lbt_insns = req->restore ? saved_lbt_insns : patched_lbt_insns;
    const u32 *lasx_insns = req->restore ? saved_lasx_insns : patched_lasx_insns;
    int i;

    for (i = 0; i < VEC_ENTRY_WORDS; i++) {
        WRITE_ONCE(ri[i], ri_insns[i]);
        WRITE_ONCE(lbt[i], lbt_insns[i]);
        if (g_patch_lasxdis)
            WRITE_ONCE(lasx[i], lasx_insns[i]);
    }
    __asm__ volatile("dbar 0\n\tibar 0" ::: "memory");
}

static int apply_vector_patch_sm(void* arg)
{
    struct sm_patch_req* req = arg;
    if (!req->restore) {
        if (!local_vectors_match(false))
            atomic_inc(&req->errors);
        smp_mb(); /* Publish errors before the relaxed completion counter. */
        atomic_inc(&req->checked);
        /* All callbacks run with IRQs off under the CPU hotplug lock. Verify
         * every original table before any CPU starts writing a prefix. */
        while (atomic_read(&req->checked) != num_online_cpus())
            cpu_relax();
        smp_mb(); /* Acquire every CPU's result before checking or writing. */
        if (atomic_read(&req->errors))
            return -EINVAL;
    }
    write_local_eentry_vectors(req);
    WRITE_ONCE(vectors_live, !req->restore);
    return 0;
}

static void lasx_sync_trap_returns(void* unused) { (void)unused; }

static void drain_trap_returns(void)
{
    while (atomic_read(&active_traps))
        msleep(1);
    /* The counter is dropped with IRQs off. This IPI waits for assembly exits. */
    on_each_cpu(lasx_sync_trap_returns, NULL, 1);
}

/* Online callbacks run on the new CPU before it can return to user mode.
 * Its table is either the already-patched shared table or an original copy. */
static int lasx_cpu_online(unsigned int cpu)
{
    unsigned long flags;
    struct sm_patch_req req = { .restore = false };
    (void)cpu;
    if (!READ_ONCE(vectors_live))
        return 0;
    if (!local_vectors_match(true))
        return -EINVAL;
    local_irq_save(flags);
    write_local_eentry_vectors(&req);
    local_irq_restore(flags);
    return 0;
}

static int __init lasx2lsx_kmod_init(void)
{
    char cpu_model[16];
    unsigned long local_eentry;
    struct sm_patch_req req;
    int ret;

#if !LASX_USE_IRQENTRY && defined(CONFIG_PREEMPT)
    pr_err("lasx2lsx: preemptible kernels with legacy exception entry are not supported\n");
    return -EOPNOTSUPP;
#endif
    ret = lasx_check_platform(cpu_model);
    if (ret)
        return ret;

    ret = init_kernel_symbols();
    if (ret)
        return ret;
    local_eentry = csr_read64(LOONGARCH_CSR_EENTRY);
    vec_stride = local_vec_stride();
    if (!local_eentry || vec_stride < VEC_ENTRY_WORDS * sizeof(u32)) {
        pr_err("lasx2lsx: unsupported EENTRY/ECFG.VS configuration\n");
        return -EINVAL;
    }
    memcpy(saved_ri_insns, (void*)(local_eentry + EXCCODE_INE * vec_stride), sizeof(saved_ri_insns));
    memcpy(saved_lbt_insns, (void*)(local_eentry + EXCCODE_BTDIS * vec_stride), sizeof(saved_lbt_insns));
    if (g_patch_lasxdis)
        memcpy(saved_lasx_insns, (void*)(local_eentry + EXCCODE_LASXDIS * vec_stride), sizeof(saved_lasx_insns));
    encode_vector_entry((unsigned long)lasx_entry_ri, patched_ri_insns);
    encode_vector_entry((unsigned long)lasx_entry_lbt, patched_lbt_insns);
    encode_vector_entry((unsigned long)lasx_entry_lasx, patched_lasx_insns);
#if LASX_USE_IRQENTRY
    ret = register_task_exit();
    if (ret)
        return ret;
#endif
    /* Register before publishing hooks: registration failure cannot leave
     * injected mmu_notifiers behind in a module whose init then fails. The
     * callback stays idle until stop_machine has installed all entries. */
    ret = cpuhp_setup_state_nocalls(CPUHP_AP_ONLINE_DYN, "loongarch/lasx2lsx:online", lasx_cpu_online, NULL);
    if (ret < 0)
        goto fail_trace;
    g_cpuhp_state = (enum cpuhp_state)ret;
    g_cpuhp_registered = true;
    req.restore = false;
    atomic_set(&req.checked, 0);
    atomic_set(&req.errors, 0);
    ret = stop_machine(apply_vector_patch_sm, &req, cpu_online_mask);
    if (ret) {
        cpuhp_remove_state_nocalls(g_cpuhp_state);
        g_cpuhp_registered = false;
        goto fail_trace;
    }

    pr_info("lasx2lsx: initialized on %s (%u CPUs, mode=%s, target_comm='%s', rt=%luKB)\n", cpu_model[0] ? cpu_model : "LA364", num_online_cpus(), g_patch_lasxdis ? "3A6000-sim" : "3B6000M/2K3000",
            target_comm[0] ? target_comm : "<all>", LASX_RT_FILE_SIZE / 1024UL);
    return 0;
fail_trace:
#if LASX_USE_IRQENTRY
    unregister_task_exit();
#endif
    return ret;
}

static void __exit lasx2lsx_kmod_exit(void)
{
    struct sm_patch_req req;
    struct lasx_mm_ctx* mctx;
    struct hlist_node* tmp;
    int bkt;

    if (g_cpuhp_registered) {
        cpuhp_remove_state_nocalls(g_cpuhp_state);
        g_cpuhp_registered = false;
    }

    req.restore = true;
    stop_machine(apply_vector_patch_sm, &req, cpu_online_mask);
    drain_trap_returns();
#if LASX_USE_IRQENTRY
    unregister_task_exit();
#endif

    /* Unregister mmu_notifiers for any still-running processes */
    for (;;) {
        struct lasx_mm_ctx* victim = NULL;
        unsigned long flags;

        spin_lock_irqsave(&lasx_mm_hash_lock, flags);
        hash_for_each_safe(lasx_mm_hash, bkt, tmp, mctx, hnode)
        {
            hash_del_rcu(&mctx->hnode);
            victim = mctx;
            break;
        }
        spin_unlock_irqrestore(&lasx_mm_hash_lock, flags);

        if (!victim)
            break;

        if (victim->mn_registered && mmget_not_zero(victim->mm)) {
            mmu_notifier_unregister(&victim->mn, victim->mm);
            mmput(victim->mm);
        }
        free_mm_ctx_tctx_list(victim);
        kfree_rcu(victim, rcu);
    }
    rcu_barrier();

    pr_info("lasx2lsx: unloaded (intercepted=%ld, upcalls=%ld, lbt_inits=%ld, mm=%ld, tctx=%ld/%ld)\n", atomic_long_read(&cnt_lasx_intercepted), atomic_long_read(&cnt_rt_upcalls),
            atomic_long_read(&cnt_lbt_inits), atomic_long_read(&cnt_mm_injections), atomic_long_read(&cnt_tctx_allocs), atomic_long_read(&cnt_tctx_reused));
}

module_init(lasx2lsx_kmod_init);
module_exit(lasx2lsx_kmod_exit);
