//! Test-only CLI with process-kill/error checkpoints (see fault-checkpoint.rs).
#![no_std]
#![no_main]
#[path = "fault-checkpoint.rs"]
mod fault_checkpoint;
use fault_checkpoint::checkpoint;
sloplibc::entry!(fault_main);
fn fault_main(args: sloplibc::args::Args) -> i32 {
    spam::cli::run(args, checkpoint)
}
