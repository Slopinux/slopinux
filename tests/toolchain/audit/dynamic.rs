//! Known-bad audit case: an ordinary Rust program with the standard library, linked by
//! the host C compiler driver with its defaults (a dynamic, position-independent
//! executable against glibc, with the host's startup objects and the toolchain's std).
//! The ELF audit must reject it.

fn main() {}
