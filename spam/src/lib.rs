//! SPAM, the Slop PAcker Manager (docs/SPAM.md): the library behind the `spam`
//! command. Stage 8 #3 adds the parsers every later part needs: the TOML subset for
//! files people write, JSON for generated metadata, and versions with constraints.
//!
//! `#![no_std]` with `alloc` only (D-065); system access goes through the `sloplibc`
//! crate, which this library does not need yet.

#![no_std]

extern crate alloc;

pub mod json;
pub mod toml;
pub mod version;
