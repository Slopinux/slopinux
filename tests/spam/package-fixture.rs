//! Shared test data, never a production signing key.
use alloc::string::ToString;
use alloc::vec;
use alloc::vec::Vec;
use spam::package::{Content, Entry};
pub const SEED: [u8; 32] = [42; 32];
pub const METADATA: &str = "[package]\nname = 'fixture'\nversion = '1.2.3'\narchitecture = ['x86_64']\ndescription = 'Test package'\nlicense = 'MIT'\nmaintainer = 'Slopinux tests'\n[dependencies]\nruntime = []\nbuild = []\noptional = []\n";
pub fn entries() -> Vec<Entry> {
    vec![
        Entry {
            path: "bin".to_string(),
            mode: 0o755,
            content: Content::Directory,
        },
        Entry {
            path: "bin/hello".to_string(),
            mode: 0o755,
            content: Content::File(b"hello from package\n".to_vec()),
        },
        Entry {
            path: "bin/link".to_string(),
            mode: 0o777,
            content: Content::Symlink("../bin/hello".to_string()),
        },
        Entry {
            path: "empty".to_string(),
            mode: 0o600,
            content: Content::File(Vec::new()),
        },
    ]
}
