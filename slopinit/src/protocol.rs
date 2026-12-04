//! The PID 1 control socket protocol (D-019), shared by slopinit and slopctl.
//!
//! A client connects, sends one request line and reads one response, after which the
//! server closes the connection:
//!
//! ```text
//! request:   COMMAND [NAME]\n
//! response:  OK\n<body>END\n      (LIST and STATUS)
//!            OK\n                 (every other command that succeeded)
//!            ERR <message>\n
//! ```
//!
//! Commands: LIST, STATUS, START, STOP, RESTART, ENABLE, DISABLE (all but LIST take a
//! unit name), POWEROFF and REBOOT. The socket is root-only (mode 0600).

/// Where slopinit listens.
pub const CONTROL_SOCKET: &[u8] = b"/run/slop/control.sock";

/// Size of the buffer a request line must fit in: at most `CONTROL_LINE_MAX - 2`
/// bytes and the newline.
pub const CONTROL_LINE_MAX: usize = 512;
