//! Pipelines of several commands. Every stage is forked first and waits at a gate
//! pipe; one write then releases them all together, so no stage runs before the
//! whole pipeline is set up.

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd};
use sloplibc::process::{Pid, _exit};

use crate::ast::Pipeline;
use crate::eval::execute_command;
use crate::jobs::{self, Launch};
use crate::process::{close_reporting, dup_fd, pipe};
use crate::shell::{Shell, WORDS_MAX};
use crate::{say, signals};

fn connect_pipeline(input_fd: Fd, output: [Fd; 2]) {
    let connected = (if input_fd >= 0 { dup_fd(input_fd, 0).map(|_| ()) } else { Ok(()) })
        .and_then(|()| if output[1] >= 0 { dup_fd(output[1], 1).map(|_| ()) } else { Ok(()) });
    if let Err(error) = connected {
        say!(b"connect pipe: ", error);
        _exit(1);
    }
    for fd in [input_fd, output[0], output[1]] {
        if fd >= 0 && close_reporting(fd).is_err() {
            _exit(1);
        }
    }
}

fn await_start(gate: [Fd; 2]) {
    if close_reporting(gate[1]).is_err() {
        _exit(1);
    }
    let mut start = [0u8; 1];
    let result = loop {
        match fd::read(gate[0], &mut start) {
            Err(Errno::EINTR) => continue,
            other => break other,
        }
    };
    if let Err(error) = result {
        say!(b"read pipeline start: ", error);
    }
    if close_reporting(gate[0]).is_err() || result != Ok(1) {
        _exit(1);
    }
}

/// A byte per stage releases the entire pipeline atomically (fits in PIPE_BUF).
/// Leaving the parent's read end open through the write avoids SIGPIPE here.
fn release_pipeline(fd: Fd, count: usize) -> Result<(), ()> {
    let start = [0u8; WORDS_MAX];
    let result = loop {
        match fd::write(fd, &start[..count]) {
            Err(Errno::EINTR) => continue,
            other => break other,
        }
    };
    match result {
        Ok(written) if written == count => Ok(()),
        Ok(_) => {
            say!(b"start pipeline: short write");
            Err(())
        }
        Err(error) => {
            say!(b"start pipeline: ", error);
            Err(())
        }
    }
}

/// Not inlined, so a single command's frame does not carry the stage state through
/// nested execution.
#[inline(never)]
fn run_stages(shell: &mut Shell, pipeline: &Pipeline) -> i32 {
    let gate = match pipe() {
        Ok(gate) => gate,
        Err(error) => {
            say!(b"pipeline start pipe: ", error);
            return 1;
        }
    };
    let mut children: Vec<Pid> = Vec::with_capacity(pipeline.commands.len());
    // Every stage joins the first's group.
    let mut launch = Launch { pgid: 0, foreground: true, background: false, job: true };
    let mut input_fd: Fd = -1;
    let mut failed = false;
    let count = pipeline.commands.len();
    for (i, command) in pipeline.commands.iter().enumerate() {
        let mut output: [Fd; 2] = [-1, -1];
        if i + 1 < count {
            match pipe() {
                Ok(ends) => output = ends,
                Err(error) => {
                    say!(b"pipe: ", error);
                    failed = true;
                    break;
                }
            }
        }
        match jobs::fork(shell, &mut launch) {
            Ok(0) => {
                await_start(gate);
                connect_pipeline(input_fd, output);
                // Each stage is a child: a loop or function in it cannot break,
                // continue or return into the shell.
                shell.interactive = false;
                shell.loop_depth = 0;
                let status = execute_command(shell, command, true);
                signals::child_exit(shell, status);
            }
            Ok(pid) => children.push(pid),
            Err(()) => failed = true,
        }
        if input_fd >= 0 && close_reporting(input_fd).is_err() {
            failed = true;
        }
        input_fd = output[0];
        if output[1] >= 0 && close_reporting(output[1]).is_err() {
            failed = true;
        }
        if failed {
            break;
        }
    }
    if input_fd >= 0 && close_reporting(input_fd).is_err() {
        failed = true;
    }
    if !failed && release_pipeline(gate[1], children.len()).is_err() {
        failed = true;
    }
    // On setup failure, the children see EOF and exit before running commands.
    if close_reporting(gate[1]).is_err() {
        failed = true;
    }
    if close_reporting(gate[0]).is_err() {
        failed = true;
    }
    let status = jobs::wait_foreground(shell, &children, launch.pgid);
    if failed {
        1
    } else {
        status
    }
}

pub fn execute_pipeline(shell: &mut Shell, pipeline: &Pipeline) -> i32 {
    if pipeline.commands.len() == 1 {
        return execute_command(shell, &pipeline.commands[0], false);
    }
    run_stages(shell, pipeline)
}

