//! The `rm` path guard. Self-contained so that the guard unit test
//! (`tests/slopbox/guard-test.rs`) can include this file alone.

/// False for a path `rm` must refuse: the root (`/`, `//`, ...) and any path whose
/// last component, ignoring trailing slashes, is `.` or `..`.
pub fn removal_allowed(path: &[u8]) -> bool {
    let mut end = path.len();
    while end > 1 && path[end - 1] == b'/' {
        end -= 1;
    }
    if end == 1 && path[0] == b'/' {
        return false;
    }
    let mut start = end;
    while start > 0 && path[start - 1] != b'/' {
        start -= 1;
    }
    let name = &path[start..end];
    name != b"." && name != b".."
}
