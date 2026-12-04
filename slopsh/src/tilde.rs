//! Tilde expansion (XCU 2.6.1, D-037): `~` gives $HOME and `~NAME` the home
//! directory of user NAME from /etc/passwd. The prefix runs to the first '/' (or
//! ':' in an assignment); if any of it is quoted or expanded, nothing happens. An
//! unknown user or an unset HOME leaves the word as written.

use alloc::vec;
use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, O_CLOEXEC, O_RDONLY};

use crate::shell::at;
use crate::variables;
use crate::word::{name_char, word_end, Expansion, Fail, XP_ASSIGNMENT, XP_BRACED};

/// Larger account files are not read.
const PASSWD_MAX: usize = 1 << 20;
/// A home directory must fit a path.
const HOME_MAX: usize = 4096;
/// Login names this long or longer are not looked up.
const NAME_MAX: usize = 256;

/// The home directory field of NAME's line in /etc/passwd.
fn passwd_home(name: &[u8]) -> Option<Vec<u8>> {
    let file = fd::open(b"/etc/passwd", O_RDONLY | O_CLOEXEC, 0).ok()?;
    let mut text = vec![0u8; PASSWD_MAX];
    let mut used = 0;
    while used < PASSWD_MAX {
        match fd::read(file, &mut text[used..]) {
            Err(Errno::EINTR) => continue,
            Ok(0) | Err(_) => break,
            Ok(count) => used += count,
        }
    }
    let _ = fd::close(file);
    text.truncate(used);
    // The text ends at a NUL byte, as a C string would.
    if let Some(nul) = text.iter().position(|&c| c == 0) {
        text.truncate(nul);
    }
    for line in text.split(|&c| c == b'\n') {
        // name:password:uid:gid:gecos:home:shell
        if !(line.starts_with(name) && line.get(name.len()) == Some(&b':')) {
            continue;
        }
        let mut fields = line.splitn(7, |&c| c == b':');
        let home = fields.nth(5);
        // The home field counts only when a shell field follows it.
        if let (Some(home), Some(_)) = (home, fields.next()) {
            if !home.is_empty() && home.len() < HOME_MAX {
                return Some(home.to_vec());
            }
        }
    }
    None
}

fn login_char(c: u8) -> bool {
    name_char(c) || c == b'.' || c == b'-'
}

/// At an unquoted '~' where a tilde-prefix may start: true when expanded and the
/// cursor moved past the prefix, false to keep '~' literal.
pub fn expand(text: &[u8], cursor: &mut usize, xp: &mut Expansion, flags: u32) -> Result<bool, Fail> {
    // The login name, without removed backslash-newlines, which do not quote the
    // prefix (PR #34 review).
    let mut name = Vec::new();
    let mut end = *cursor + 1;
    loop {
        let c = at(text, end);
        if c == b'\\' && at(text, end + 1) == b'\n' {
            end += 2;
            continue;
        }
        if c == 0
            || c == b'/'
            || (flags & XP_ASSIGNMENT != 0 && c == b':')
            || (flags & XP_BRACED != 0 && c == b'}')
            || word_end(c)
        {
            break;
        }
        if !login_char(c) || name.len() + 1 == NAME_MAX {
            return Ok(false); // quoted, expanded or not a user name
        }
        name.push(c);
        end += 1;
    }
    let home = if name.is_empty() {
        match variables::get(xp.shell, b"HOME") {
            Some(home) => home,
            None => return Ok(false),
        }
    } else {
        match passwd_home(&name) {
            Some(home) => home,
            None => return Ok(false),
        }
    };
    xp.other = true;
    xp.append(&home, false)?;
    *cursor = end;
    Ok(true)
}
