//! Fixed-capacity byte strings and message building for PID 1.
//!
//! slopinit must never panic and never depend on the heap while it runs (D-019,
//! D-047), so every string it keeps lives in a [`Text`]: an array with a length, which
//! truncates instead of growing. Messages are assembled from pieces with [`put!`]
//! rather than with `core::fmt`, whose machinery can panic and cannot carry bytes that
//! are not UTF-8 (unit files, paths and control requests are arbitrary bytes).

/// Something bytes can be appended to.
pub trait Sink {
    fn put(&mut self, data: &[u8]);
}

/// A byte string of at most `N - 1` bytes, always followed by a NUL byte so that it
/// can be handed to the kernel as a C string ([`Text::as_ptr`]).
///
/// Appending more than fits keeps what fits and sets the [`Text::truncated`] flag:
/// the same contract as `snprintf` into a buffer of `N` bytes.
#[derive(Clone, Copy)]
pub struct Text<const N: usize> {
    len: usize,
    truncated: bool,
    buf: [u8; N],
}

impl<const N: usize> Text<N> {
    /// The empty string. All bytes are zero, so a `static` built from it lives in
    /// `.bss`.
    pub const EMPTY: Self = Text { len: 0, truncated: false, buf: [0; N] };

    pub const fn new() -> Self {
        Self::EMPTY
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.buf.get(..self.len).unwrap_or(&[])
    }

    /// Pointer to the bytes followed by a NUL. The contents must not contain a NUL
    /// themselves for the kernel to see all of them; everything slopinit passes to the
    /// kernel this way comes from text that was cut at its first NUL.
    pub fn as_ptr(&self) -> *const u8 {
        self.buf.as_ptr()
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// True when an append did not fit since the last [`Text::clear`] or
    /// [`Text::truncate`].
    pub fn truncated(&self) -> bool {
        self.truncated
    }

    pub fn clear(&mut self) {
        self.truncate(0);
    }

    /// Cuts the string back to `len` bytes (no effect if it is shorter) and clears
    /// the truncation flag.
    pub fn truncate(&mut self, len: usize) {
        if len < self.len {
            self.len = len;
        }
        self.truncated = false;
        self.terminate();
    }

    /// Replaces the contents with as much of `data` as fits.
    pub fn set(&mut self, data: &[u8]) {
        self.clear();
        self.put(data);
    }

    fn terminate(&mut self) {
        if let Some(end) = self.buf.get_mut(self.len) {
            *end = 0;
        }
    }
}

impl<const N: usize> Sink for Text<N> {
    fn put(&mut self, data: &[u8]) {
        // One byte is reserved for the terminator.
        let room = N.saturating_sub(1).saturating_sub(self.len);
        let take = data.len().min(room);
        let end = self.len.saturating_add(take);
        if let (Some(target), Some(source)) = (self.buf.get_mut(self.len..end), data.get(..take)) {
            for (to, from) in target.iter_mut().zip(source) {
                *to = *from;
            }
            self.len = end;
        }
        if take < data.len() {
            self.truncated = true;
        }
        self.terminate();
    }
}

/// A value that can be written into a message: text as it is, integers in decimal.
pub trait Piece {
    fn put_into<S: Sink>(&self, out: &mut S);
}

impl<T: Piece + ?Sized> Piece for &T {
    fn put_into<S: Sink>(&self, out: &mut S) {
        (**self).put_into(out);
    }
}

impl Piece for str {
    fn put_into<S: Sink>(&self, out: &mut S) {
        out.put(self.as_bytes());
    }
}

impl Piece for [u8] {
    fn put_into<S: Sink>(&self, out: &mut S) {
        out.put(self);
    }
}

impl<const N: usize> Piece for Text<N> {
    fn put_into<S: Sink>(&self, out: &mut S) {
        out.put(self.as_bytes());
    }
}

impl Piece for u64 {
    fn put_into<S: Sink>(&self, out: &mut S) {
        // 20 digits hold u64::MAX.
        let mut digits = [0u8; 20];
        let mut value = *self;
        let mut start = digits.len();
        loop {
            start = start.saturating_sub(1);
            if let Some(digit) = digits.get_mut(start) {
                // value % 10 is below 10, so the sum stays an ASCII digit.
                *digit = b'0'.wrapping_add((value % 10) as u8);
            }
            value /= 10;
            if value == 0 || start == 0 {
                break;
            }
        }
        out.put(digits.get(start..).unwrap_or(&[]));
    }
}

impl Piece for i64 {
    fn put_into<S: Sink>(&self, out: &mut S) {
        if *self < 0 {
            out.put(b"-");
        }
        self.unsigned_abs().put_into(out);
    }
}

impl Piece for u32 {
    fn put_into<S: Sink>(&self, out: &mut S) {
        u64::from(*self).put_into(out);
    }
}

impl Piece for i32 {
    fn put_into<S: Sink>(&self, out: &mut S) {
        i64::from(*self).put_into(out);
    }
}

impl Piece for usize {
    fn put_into<S: Sink>(&self, out: &mut S) {
        // usize is 64 bits on the only supported target (x86_64).
        (*self as u64).put_into(out);
    }
}

/// Appends each piece to a [`Sink`]: `put!(text, "pid ", pid, "\n")`.
macro_rules! put {
    ($sink:expr, $($piece:expr),+ $(,)?) => {{
        $( $crate::text::Piece::put_into(&$piece, &mut $sink); )+
    }};
}
pub(crate) use put;

/// The part of `text` before its first NUL byte. Text read from files and sockets is
/// handled as a C string would be: a NUL ends it.
pub fn until_nul(text: &[u8]) -> &[u8] {
    match text.iter().position(|&byte| byte == 0) {
        Some(end) => text.get(..end).unwrap_or(text),
        None => text,
    }
}

/// `text` without leading and trailing spaces, tabs and carriage returns.
pub fn trim(text: &[u8]) -> &[u8] {
    let blank = |byte: &u8| matches!(*byte, b' ' | b'\t' | b'\r');
    let start = text.iter().position(|byte| !blank(byte)).unwrap_or(text.len());
    let end = text.iter().rposition(|byte| !blank(byte)).map_or(start, |last| last.saturating_add(1));
    text.get(start..end).unwrap_or(&[])
}

/// The non-empty fields of `text` separated by any of the bytes in `separators`
/// (several separators in a row count as one).
pub fn tokens<'a>(text: &'a [u8], separators: &'a [u8]) -> impl Iterator<Item = &'a [u8]> {
    text.split(move |byte| separators.contains(byte)).filter(|token| !token.is_empty())
}
