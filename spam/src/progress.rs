//! Download progress on a terminal (Stage 8 #10 part 2, D-118; owner answer of
//! 2026-12-07: one updating line per download on a terminal, nothing when output
//! is not a terminal, `--json` unaffected).
//!
//! Slopinux programs move the cursor only within one line so far (slopsh: CR,
//! `ESC[nG`, `ESC[K`), so several updating lines would need cursor movement no
//! program uses yet. The fallback the owner's answer allows is drawn instead:
//! one permanent line per finished download, and a single updating line for the
//! download that last made progress. Everything goes to standard error and only
//! when it is a terminal (and `--json` is not given), so command output that
//! scripts read is never changed. Each line is cut to the terminal's width less
//! one column (80 when the width is unknown), so a narrow terminal never wraps;
//! names from repositories go through `display::line` first.
use crate::{display, download::Event};
use alloc::{format, string::String, vec::Vec};
use sloplibc::ffi;

/// Standard error's width when it is a terminal: the reported number of
/// columns, or 80 when the terminal reports none. None when it is not a
/// terminal.
pub fn stderr_terminal() -> Option<usize> {
    // SAFETY: a plain descriptor number.
    if unsafe { ffi::isatty(2) } != 1 {
        return None;
    }
    let mut size = ffi::Winsize::default();
    // SAFETY: TIOCGWINSZ writes one struct winsize to the pointer.
    let ok = unsafe { ffi::ioctl(2, ffi::TIOCGWINSZ, (&mut size as *mut ffi::Winsize).cast()) } == 0;
    Some(if ok && size.ws_col > 0 { usize::from(size.ws_col) } else { 80 })
}

/// Write to standard error, ignoring failures (progress is never essential).
pub fn write_stderr(bytes: &[u8]) {
    let mut rest = bytes;
    while !rest.is_empty() {
        // SAFETY: `rest` is readable for its length.
        let n = unsafe { ffi::write(2, rest.as_ptr().cast(), rest.len()) };
        if n <= 0 {
            if n < 0 && ffi::errno() == ffi::EINTR {
                continue;
            }
            return;
        }
        rest = &rest[n as usize..];
    }
}

/// A byte count for people: B, KiB or MiB with one decimal.
pub fn amount(n: u64) -> String {
    const KIB: u64 = 1024;
    const MIB: u64 = 1024 * 1024;
    if n < KIB {
        format!("{} B", n)
    } else if n < MIB {
        format!("{}.{} KiB", n / KIB, n % KIB * 10 / KIB)
    } else {
        format!("{}.{} MiB", n / MIB, n % MIB * 10 / MIB)
    }
}

/// The renderer: it turns download events into the bytes to write.
pub struct Progress {
    labels: Vec<String>,
    sizes: Vec<u64>,
    done: Vec<u64>,
    finished: usize,
    width: usize,
    /// An updating line is on the screen.
    line: bool,
}

impl Progress {
    /// `labels[i]` and `sizes[i]` describe job `i`; `width` is the terminal's.
    pub fn new(labels: &[String], sizes: &[u64], width: usize) -> Progress {
        Progress {
            labels: labels.iter().map(|l| display::line(l)).collect(),
            sizes: sizes.to_vec(),
            done: alloc::vec![0; sizes.len()],
            finished: 0,
            width,
            line: false,
        }
    }

    /// `text` cut to the width less one column.
    fn fit(&self, text: &str) -> String {
        text.chars().take(self.width.saturating_sub(1)).collect()
    }

    fn updating(&mut self, job: usize) -> Vec<u8> {
        let size = self.sizes[job];
        let done = self.done[job].min(size);
        let percent = done.saturating_mul(100).checked_div(size).unwrap_or(100);
        let text = format!(
            "{}: {} of {} ({}%), {} of {} done",
            self.labels[job],
            amount(done),
            amount(size),
            percent,
            self.finished,
            self.labels.len()
        );
        self.line = true;
        format!("\r{}\x1b[K", self.fit(&text)).into_bytes()
    }

    /// The bytes that show `event`.
    pub fn event(&mut self, event: &Event<'_>) -> Vec<u8> {
        match *event {
            Event::Progress { job, done, .. } if job < self.done.len() => {
                self.done[job] = done;
                self.updating(job)
            }
            Event::Finished { job } if job < self.done.len() => {
                self.finished += 1;
                let text = if self.done[job] == self.sizes[job] {
                    format!("downloaded {} ({})", self.labels[job], amount(self.sizes[job]))
                } else {
                    format!("download failed: {}", self.labels[job])
                };
                self.line = false;
                format!("\r{}\x1b[K\n", self.fit(&text)).into_bytes()
            }
            _ => Vec::new(),
        }
    }

    /// Clear an updating line left on the screen.
    pub fn finish(&mut self) -> Vec<u8> {
        if core::mem::take(&mut self.line) {
            b"\r\x1b[K".to_vec()
        } else {
            Vec::new()
        }
    }
}
