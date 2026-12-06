//! The SPAM command. Runtime access is exclusively through original Slopinux code.
#![no_std]
#![no_main]
sloplibc::entry!(spam_main);
fn spam_main(args: sloplibc::args::Args) -> i32 {
    spam::cli::run(args, spam::store::no_fault)
}
