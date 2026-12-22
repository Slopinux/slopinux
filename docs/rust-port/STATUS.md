# rust-port status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### Native Rust toolchain package (`rust`, optional D-167/D-169/D-227)

- **State:** SYSTEM-TESTED
- **Implemented:** `rust-port/compiler.py` builds static-Cranelift native `rustc 1.100.1` + `rust-slopld` from the checked `rustc-1.100.1-src.tar.xz`; `rust-port/rust-slopld.rs` original static ELF linker; `scripts/rust-package-audit.py`; `tests/rust/native-init.c` + `native-hello.rs`; `make rust-native-package`/`run-test-rust-native`; package uses deterministic test key
- **Missing:** proc macros, Cargo, self-hosting, unwinding, guest inline assembly, production signing/licence release
- **Builds:** host linker, bootstrap and policy fixtures in `make check`
- **Tests:** KVM `run-test-rust-native` PASS 10 checks; see #286 above
- **Known problems:** 2 GiB guest needed for SPAM install; metadata compression patch; test-key only

## Known issues

None recorded besides *Known problems* above.

## Next tasks

Owner request 2026-12-14: see
[ROADMAP](../ROADMAP.md#rust-host-workstream-owner-request-2026-12-14) item 6. Keep the
base `no_std` audit intact. The default archive input is
`$(BUILD)/r6/rustc-1.100.1-src.tar.xz`; generated files go to
`$(BUILD)/rust-native-toolchain/` (D-227).

1. Later gates: proc macros, Cargo, self-hosting, guest inline assembly (packaged
   assembler), and a production signing key and licence release review.
