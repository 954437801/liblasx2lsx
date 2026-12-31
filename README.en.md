[中文](README.md)

# liblasx2lsx

LASX (LoongArch SIMD Extension, 256-bit vector instruction) software emulation and binary translation suite, offering two operating modes:

1. **On-Demand Kernel Module (`lasx2lsx.ko` / `liblasx2lsx-dkms`, recommended)**: Intercepts reserved-instruction traps in the kernel and injects a freestanding PIE runtime on demand — **requiring neither `LD_PRELOAD` nor `/etc/ld.so.preload`**, imposing zero overhead on non-LASX processes, and supporting env-sanitizing launchers, statically linked (`-static`) binaries, runtimes with custom `SIGILL` handlers, and strict `W^X` code pages.
2. **Userspace Preload Library (`liblasx2lsx.so`)**: Runs purely in userspace without kernel privileges via `LD_PRELOAD` + `SIGILL` signal interception.

## Use Case

Some LoongArch platforms (e.g. **2K3000**, **3B6000M**) support only LSX (128-bit vector instructions), not LASX (256-bit). Programs compiled with LASX optimization enabled crash with SIGILL on these platforms.

The library provides two complementary compatibility paths: userspace `LD_PRELOAD` + `SIGILL` emulation, and kernel-side on-demand module (DKMS) or OpenHarmony built-in kernel integration. Both are transparent to unmodified programs.

- If your program already implements runtime detection of LASX support and selects appropriate code paths, this library is unnecessary
- This library addresses: **code compiled assuming LASX is available, running on hardware that lacks it**

## How It Works

```
Application (compiled with LASX instructions)
    │
    ▼
┌─ CPU Execution ─────────────────────────────┐
│ LASX instr → hardware unsupported → SIGILL   │
└──────────────────────────────────────────────┘
    │
    ▼
┌─ liblasx2lsx (LD_PRELOAD) ─────────────────┐
│ sigill_handler()                            │
│   ├─ Read instruction + register state      │
│   ├─ JIT translate → LSX instruction seq    │
│   │   (split 256-bit into 2 × 128-bit)      │
│   └─ Pure C emulation (fallback)            │
│   │                                         │
│  Subsequent: replace original instr with    │
│  jiscr1 → jump to JIT code, no more SIGILL  │
└──────────────────────────────────────────────┘
```

Three JIT optimization tiers:

| Strategy | Description |
|----------|-------------|
| **emu** | Pure C emulation, instruction by instruction |
| **block** | Batch translate consecutive LASX instructions |
| **usedef** | Use/def analysis for register allocation (default) |
| **loop** | Loop detection + full loop JIT (default) |

## Build Requirements

```bash
gcc -mlsx                           # Building the library needs -mlsx (LSX 128-bit)
```

If you only need to use the library (no building), grab a pre-built `.so` — no toolchain needed.

## Building

```bash
make          # Build userspace libraries: liblasx2lsx.so + debug + profile
make deb      # Build userspace package liblasx2lsx_<ver>+<YYYYMMDD>.git<gitshort>_<arch>.deb
make deb-dkms # Build on-demand DKMS package liblasx2lsx-dkms_<ver>+<YYYYMMDD>.git<gitshort>_<arch>.deb
make deb-version # Print the current package version (e.g. <ver>+<build date>.git<short hash>)
make kmod     # Build kmod/lasx2lsx.ko directly against the running LoongArch kernel
make deb-new  # new-world package (loong64, cross build)
make deb-old  # old-world package (loongarch64, cross build; fetches loongnix gcc8 once)
make deb-dkms-new / deb-dkms-old  # same for the DKMS package
make ohos-patch-tar  # Build OpenHarmony board patch tar (for OHOS integration, no image)
make clean    # Clean build artifacts
make debug    # Debug build only (liblasx2lsx_dbg.so)
make profile  # Profile build (liblasx2lsx_profile.so)
```

The package version looks like `<ver>+<YYYYMMDD>.git<hash>`: `<ver>` is the base version, taken from the `v*` tag that HEAD points to (with the leading `v` stripped, e.g. `v1.0.2` → `1.0.2`), falling back to the source default when untagged; the build date and commit short hash follow it (with `.dirty` for a modified tree) and are visible in `dpkg -l`. The installed library name follows the base version, e.g. `liblasx2lsx.so.1.0.2`.

### CI Builds

`.github/workflows/build-dkms-deb.yml` builds both DKMS packages inside a `debian:trixie` container (triggered by a `v*` tag push or `workflow_dispatch`):
- Artifacts are `liblasx2lsx-dkms_*_loong64.deb` (new world) and `liblasx2lsx-dkms_*_loongarch64.deb` (old world); they are always uploaded as artifacts and additionally attached to the matching GitHub Release on a tag.
- The OpenHarmony board patch `liblasx2lsx-ohos-patch_*.tar.gz` (new world) is likewise built and attached to the Release on a `v*` tag.
- Version comes from the tag name: when built on a `v*` tag push, the base version of packages/tarballs is the tag name without `v` (e.g. `v1.0.2` → `1.0.2+<date>.git<hash>`), overriding both the compiled-in version and the library filename; `workflow_dispatch` runs fall back to the source default version
- The cross GCC version is not pinned: `tools/cross_toolchain.sh` probes it (its `gcc`/`as` modes pick the newest installed one, CI's `apt` mode probes gcc-15 → 14 → 13), with `gcc-14-...` only as a fallback.

### Old/New World Builds

LoongArch has two ABI worlds, distinguished only by the ELF `e_flags` (`uname -m`
is identical on both). `make` / `make deb` / `make deb-dkms` use the **current
machine's** compiler by default; use the explicit targets to cross-build the
other world (each one runs `make clean` first, so artifacts never mix):

```bash
make deb-new  / make deb-dkms-new   # new world: *_loong64.deb
make deb-old  / make deb-dkms-old   # old world: *_loongarch64.deb (fetches loongnix gcc8 once)
```

The `liblasx2lsx-dkms` package ships a `world` marker and its postinst refuses to
install when the world does not match the machine.

The new-world cross compiler is picked by `tools/cross_toolchain.sh` (newest
installed version, falling back to `loongarch64-linux-gnu-gcc-14`); override with
`make NEW_CC=... deb-new`.

LoongArch hosts use native `gcc`.

## Usage

### On real LoongArch hardware

```bash
# 1. Build the library
make

# 2. Run your program
LD_PRELOAD=./liblasx2lsx.so ./your_loongarch_binary

# 3. Multi-threaded programs work fine
LD_PRELOAD=./liblasx2lsx.so ./your_multithreaded_program
```

### Optimization Control

Set `LIBLASX2LSX_INTERPRET_MODE` environment variable:

```bash
# Default optimization (recommended)
LD_PRELOAD=./liblasx2lsx.so ./your_binary

# Pure emulation, no JIT (debugging)
LIBLASX2LSX_INTERPRET_MODE=emu LD_PRELOAD=./liblasx2lsx.so ./your_binary

# Block mode only (no use/def)
LIBLASX2LSX_INTERPRET_MODE=block LD_PRELOAD=./liblasx2lsx.so ./your_binary
```

Mode reference:

| Mode | Description |
|------|-------------|
| `usedef` | Use/def batch translation optimization |
| `loop` | Loop detection and JIT |
| `frag` | xvmap fragment optimization |
| `block` | Traditional block translation (mutually exclusive with usedef) |
| `emu` / `one` | Pure emulation, all optimization off |

### Disable emulation entirely

```bash
LIBLASX2LSX_INTERPRET=off LD_PRELOAD=./liblasx2lsx.so ./your_binary
```

### How LD_PRELOAD Works

`LD_PRELOAD` is a Linux dynamic linker environment variable. The specified shared library loads before all others. This library uses it as follows:

1. Constructor `register_sigill_handler()` runs automatically at process start
2. Registers a SIGILL signal handler
3. When the program hits a LASX instruction → hardware SIGILL → library intercepts → software emulation
4. After first emulation, replaces the original instruction in-place with `jiscr1`, so subsequent executions jump directly to JIT code without triggering SIGILL

The entire process is transparent to the target program — no code modification or relinking required.

### On-Demand Kernel Module (`LD_PRELOAD`-Free, DKMS)

For system-wide transparent compatibility (e.g. desktop launchers that strip `LD_PRELOAD`, wrapper scripts, `-static` binaries, or Go/JVM/browser runtimes with custom `SIGILL` handlers), install `liblasx2lsx-dkms`:

The module calculates exception entries from `EENTRY` and `ECFG.VS`, saves their first 28 bytes, and jumps to its own register-save assembly without scanning or matching kernel instructions. Register-frame offsets come from the installed kernel's generated headers. Kernels before 5.17 use the legacy exception return path and require a non-preemptible configuration. Tested in 3A6000 simulation mode on Loongnix `4.19.0-19-loongson-3`. Kylin Industry V10 SP1 with `5.4.18-152-generic` also uses the legacy path.

`CONFIG_KALLSYMS_ALL` is required to resolve `kernelsp` and original handlers by name. Kernels since 5.7 also require `CONFIG_KPROBES`; modern kernels also require `CONFIG_TRACEPOINTS` to release active handlers terminated by fatal signals. Missing symbols or a shared exception entry (`ECFG.VS=0`) cause initialization to fail. Modern handlers establish the sleepable kernel context through `irqentry_enter/exit`. Tested in 3A6000 simulation mode on AOSC `6.18.27`.

- **Strict Platform Gating**: By default, the module initializes **strictly on Loongson 3B6000M / 2K3000** (LSX + LBT, no hardware LASX). On CPUs with native LASX (such as 3A6000), module initialization refuses to load (`-ENODEV`) so native performance is never affected.
- **Zero Global Overhead**: Processes that never execute LASX instructions receive zero extra mappings.
- **Multi-Thread & `fork()` Safe**: Uses first-use LBT `EXCCODE_BTDIS` traps to lazily bind `$scr1`/`$scr2` per thread, automatically recycling 64KB context slots from exited threads.

#### Install & Enable (3B6000M / 2K3000)

```bash
# Build and install the DKMS package (builds for the running kernel and auto-loads at boot)
make deb-dkms
sudo dpkg -i liblasx2lsx-dkms_<ver>+<YYYYMMDD>.git<gitshort>_<arch>.deb

# Run any LASX binary directly without LD_PRELOAD:
./your_lasx_binary
```

> Kylin V11 (kysec/ostree) requires installation in maintain mode and kysec label handling; see [doc/kylin_v11_dkms.md](doc/kylin_v11_dkms.md) for details.
> For old-world kernels (Kylin V10 SP1 / UOS 20 4.19), see [doc/old_world_dkms.md](doc/old_world_dkms.md) for DKMS compatibility and verification.

Runtime JIT tuning and observability via sysfs:

```bash
# Inspect or switch JIT mode (default: usedef,loop,frag; options: block / one / off)
cat /sys/module/lasx2lsx/parameters/interpret_mode
echo block | sudo tee /sys/module/lasx2lsx/parameters/interpret_mode

# Inspect trap and injection counters
head /sys/module/lasx2lsx/parameters/stat_*
```

#### Simulation & Verification on 3A6000

3A6000 is supported strictly for verification by passing `sim_3a6000=1` together with a mandatory `target_comm` prefix filter (intercepting `do_lasx` to simulate 3B6000M reserved-instruction traps):

```bash
make kmod kmod-tests
sudo insmod kmod/lasx2lsx.ko sim_3a6000=1 target_comm=test_lasx
env -i ./kmod/tests/test_lasx_raw_ri
env -i ./kmod/tests/test_lasx_suite
env -i ./kmod/tests/test_lasx_static
sudo rmmod lasx2lsx
```

### OpenHarmony Built-in Kernel Integration (No Standalone ko)

On OpenHarmony 2K3000, the driver enters the kernel build tree as a board patch and is built into `vmlinux.efi` with `CONFIG_LASX2LSX=y`. It takes effect at boot without DKMS, a standalone `.ko`, or `LD_PRELOAD`, avoiding vermagic/signature/init-order issues.

- Kernel config: enable `CONFIG_KALLSYMS_ALL=y` and `CONFIG_LASX2LSX=y` (in `2k3000_defconfig`);
- Source sync: `make ohos-tree-sync` copies `kmod/` to the board patch directory and verifies md5; `make ohos-tree-check` only checks drift;
- Verification: lasx2lsx built-in symbols are visible in `/proc/kallsyms`; `/sys/module/lasx2lsx/parameters` exists with `sim_3a6000=N`; `lsmod` shows no standalone `lasx2lsx` module.
- Distribution package: `make ohos-patch-tar` produces `liblasx2lsx-ohos-patch_*.tar.gz`, or download it from the GitHub Release; extract to the board `patch/` directory and add the two/one config lines per the bundled README to integrate.

See [doc/ohos_kernel_integration.md](doc/ohos_kernel_integration.md) for the full integration, directory layout, build hook, rollback and verification details.

## Testing

```bash
make test                        # Default optimization (703 random tests)
make test-one                    # Pure emulation mode
make test-native                 # QEMU native LASX comparison
make test-single TEST=xvadd.b    # Single instruction test
make test-random-compare SEED=N  # Compare native vs emu with seed
```

## Project Structure

```
src/
├── include/          # Header files
├── emu/              # SIGILL handler + instruction emulation + thread data
├── interpret/        # JIT translation layer (batch translation + optimization)
└── lagoon.c          # LoongArch assembler (instruction encoding emission)

kmod/                 # LD_PRELOAD-free on-demand kernel module & DKMS packaging
├── lasx2lsx_kmod.c   # Kernel module (trap hook, lazy injection, LBT init, W^X COW patch)
├── rt/               # Freestanding PIE runtime glue and build scripts
└── tests/            # Freestanding (-nostdlib), static (-static), MT, and W^X tests

tools/                # Utility scripts
tests/                # Unit tests
random_test/          # Random test framework (703 instructions)
doc/
├── development.md             # Developer docs: architecture, debugging, improvements
├── kylin_v11_dkms.md          # Kylin V11 DKMS/kysec install and kernel upgrades
├── old_world_dkms.md          # Old-world kernels (Kylin V10 / UOS 20) DKMS compatibility and verification
├── ohos_kernel_integration.md # OpenHarmony built-in kernel integration
├── kmod_musl_probe.md         # kmod + musl instruction probes and debugging
└── ...                        # Other technical docs
```

## Developer Reference

Architecture details, debugging guide, and known bug patterns:

- [doc/development.md](doc/development.md) — Development documentation
- [doc/kylin_v11_dkms.md](doc/kylin_v11_dkms.md) — Kylin V11 installation and kernel upgrades
- [doc/old_world_dkms.md](doc/old_world_dkms.md) — Old-world kernels (Kylin V10 / UOS 20) DKMS compatibility and verification
- [doc/ohos_kernel_integration.md](doc/ohos_kernel_integration.md) — OpenHarmony built-in kernel integration
- [doc/kmod_musl_probe.md](doc/kmod_musl_probe.md) — kmod + musl probes and debugging

## License

- Userspace library and JIT core (`src/`): MIT
- Kernel module (`kmod/`): GPL-2.0-only (shared protocol header and runtime glue dual-licensed under `GPL-2.0-only OR MIT`)
