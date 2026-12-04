//! Where formatted output goes.

use alloc::vec::Vec;

use crate::errno::{Errno, Result};
use crate::io::Stream;

/// A destination for formatted output. The formatter hands over the result in order,
/// as literal runs and as padding.
pub trait Sink {
    /// Takes the next `bytes` of the output.
    fn write(&mut self, bytes: &[u8]) -> Result<()>;

    /// Takes `count` copies of `byte` (padding). `count` can be as large as
    /// [`super::MAX_LEN`], so an implementation must not materialise the run just to
    /// count or discard it.
    fn fill(&mut self, byte: u8, count: usize) -> Result<()>;
}

/// A fixed buffer that keeps what fits and silently drops the rest.
pub(super) struct SliceSink<'a> {
    buf: &'a mut [u8],
    len: usize,
}

impl<'a> SliceSink<'a> {
    pub fn new(buf: &'a mut [u8]) -> Self {
        SliceSink { buf, len: 0 }
    }

    /// The part of the buffer that is still free.
    fn room(&mut self, want: usize) -> &mut [u8] {
        let n = want.min(self.buf.len() - self.len);
        let start = self.len;
        self.len += n;
        &mut self.buf[start..start + n]
    }
}

impl Sink for SliceSink<'_> {
    fn write(&mut self, bytes: &[u8]) -> Result<()> {
        let room = self.room(bytes.len());
        room.copy_from_slice(&bytes[..room.len()]);
        Ok(())
    }

    fn fill(&mut self, byte: u8, count: usize) -> Result<()> {
        self.room(count).fill(byte);
        Ok(())
    }
}

/// Appends to a vector; a failed allocation is `ENOMEM` instead of a panic.
pub(super) struct VecSink<'a>(pub &'a mut Vec<u8>);

impl Sink for VecSink<'_> {
    fn write(&mut self, bytes: &[u8]) -> Result<()> {
        self.0.try_reserve(bytes.len()).map_err(|_| Errno::ENOMEM)?;
        self.0.extend_from_slice(bytes);
        Ok(())
    }

    fn fill(&mut self, byte: u8, count: usize) -> Result<()> {
        self.0.try_reserve(count).map_err(|_| Errno::ENOMEM)?;
        // The capacity is there, so this cannot allocate; the length cannot overflow
        // because the reservation succeeded.
        self.0.resize(self.0.len() + count, byte);
        Ok(())
    }
}

/// Writes to a buffered stream. A failed write reports the stream's error, and the
/// stream's error indicator stays set.
pub(super) struct StreamSink<'a>(pub &'a mut Stream);

impl Sink for StreamSink<'_> {
    fn write(&mut self, bytes: &[u8]) -> Result<()> {
        self.0.write_all(bytes)
    }

    fn fill(&mut self, byte: u8, count: usize) -> Result<()> {
        let chunk = [byte; 32];
        let mut left = count;
        while left > 0 {
            let step = left.min(chunk.len());
            self.0.write_all(&chunk[..step])?;
            left -= step;
        }
        Ok(())
    }
}
