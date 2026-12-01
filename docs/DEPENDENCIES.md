# Dependencies

Every tool or component Slopinux uses, at build, test or run time.
"Verified" means its presence and version were checked on the build host and recorded here.

## Runtime (inside a Slopinux image)

| Name | Version | Purpose | Permitted | Verified |
|---|---|---|---|---|
| Linux kernel | TBD (Stage 0 #6) | The kernel | yes — the only pre-existing runtime component | no |
| Rust `core` / `compiler_builtins` | toolchain's | Language runtime for Rust components only (D-003) | yes, Rust components only | no |

Nothing else. Any other entry here is a rule violation (AGENTS.md §3).

## Build time (expected — not yet verified)

| Name | Purpose | Required | Verified |
|---|---|---|---|
| GCC or Clang | C compiler | yes | no |
| GNU ld or LLD | Linker | yes | no |
| GNU make | Build orchestration | yes | no |
| Python 3 | Build/test scripts | yes | no |
| binutils (`readelf`, `objdump`, `nm`) | ELF audit | yes | no |
| `cpio` (or own Python writer) | initramfs creation | Stage 1 | no |
| git | Version control | yes | no |
| rustc / cargo | Rust components | only once a Rust component exists | no |

## Test time

| Name | Purpose | Required | Verified |
|---|---|---|---|
| qemu-system-x86_64 | Boot tests | Stage 1 | no |

## Optional development utilities

| Name | Purpose | Verified |
|---|---|---|
| gdb | Debugging, including QEMU `-s` | no |
| strace | Syscall tracing of host-run test binaries | no |
| cppcheck / clang static analyzer / GCC `-fanalyzer` | Static analysis (TESTING.md) | no |
| A fuzzing engine (e.g. AFL++ or libFuzzer) | Fuzz harnesses, build-time only (TESTING.md) | no |
