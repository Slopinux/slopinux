//! Signed malformed containers exercise checks AFTER signature verification.
use super::{
    package_fixture::{self, METADATA, SEED},
    Checks,
};
use alloc::{ffi::CString, string::ToString, vec::Vec};
use sloplibc::ffi;
use spam::{
    json::{self, Json},
    package::{self, Content, Entry, Error},
};

fn resign(bytes: &mut Vec<u8>) {
    bytes.truncate(bytes.len() - 64);
    let mut message = b"Slopinux .slpkg v1\0".to_vec();
    message.extend_from_slice(&package::sha256(bytes));
    let mut sig = [0; 64];
    // SAFETY: all arrays and slices have the sizes promised to the C API.
    unsafe {
        slopcrypto::slop_ed25519_sign(
            SEED.as_ptr(),
            message.as_ptr().cast(),
            message.len(),
            sig.as_mut_ptr(),
        );
    }
    bytes.extend_from_slice(&sig);
}
pub(super) fn changed_index(bytes: &[u8], edit: impl FnOnce(&mut Json)) -> Vec<u8> {
    let n = u64::from_le_bytes(bytes[16..24].try_into().unwrap()) as usize;
    let mut index = json::parse(&bytes[32..32 + n]).unwrap();
    edit(&mut index);
    let text = json::to_string(&index);
    let mut out = bytes[..32].to_vec();
    out[16..24].copy_from_slice(&(text.len() as u64).to_le_bytes());
    out.extend_from_slice(text.as_bytes());
    out.extend_from_slice(&bytes[32 + n..]);
    resign(&mut out);
    out
}
fn field(index: &mut Json, at: usize, key: &str, value: Json) {
    let Json::Object(root) = index else {
        return;
    };
    let Some(Json::Array(files)) = root.get_mut("files") else {
        return;
    };
    let Json::Object(entry) = &mut files[at] else {
        return;
    };
    entry.insert(key.to_string(), value);
}
pub(super) fn run(c: &mut Checks) {
    let key = package::public_key(&SEED);
    let entries = package_fixture::entries();
    let bytes = package::build(METADATA, &entries, &SEED).unwrap();
    let verified = package::verify(&bytes, &key).unwrap();
    c.check(
        verified.entries() == entries && verified.metadata() == METADATA,
        "package: signed round trip",
    );
    c.check(
        package::build(METADATA, &entries, &SEED).unwrap() == bytes,
        "package: reproducible build",
    );
    let mut reversed = entries.clone();
    reversed.reverse();
    c.check(
        package::build(METADATA, &reversed, &SEED).unwrap() == bytes,
        "package: canonical entry order",
    );
    c.check(
        matches!(
            package::verify(&bytes, &package::public_key(&[43; 32])),
            Err(Error::Signature)
        ),
        "package: unknown key rejected",
    );
    for i in 0..bytes.len() {
        let mut bad = bytes.clone();
        bad[i] ^= 1;
        c.check(
            package::verify(&bad, &key).is_err(),
            "package: changing EVERY byte rejected",
        );
    }
    for n in 0..bytes.len() {
        c.check(
            package::verify(&bytes[..n], &key).is_err(),
            "package: every truncated prefix rejected",
        );
    }
    let mut extra = bytes.clone();
    extra.push(0);
    c.check(
        matches!(package::verify(&extra, &key), Err(Error::Length)),
        "package: trailing byte rejected",
    );
    for (at, keyname, value, error) in [
        (
            1,
            "path",
            Json::String("/absolute".to_string()),
            Error::Path,
        ),
        (
            1,
            "path",
            Json::String("../outside".to_string()),
            Error::Path,
        ),
        (
            1,
            "path",
            Json::String("bin/../outside".to_string()),
            Error::Path,
        ),
        (
            1,
            "path",
            Json::String("bin//hello".to_string()),
            Error::Path,
        ),
        (
            1,
            "path",
            Json::String("bin/\0hello".to_string()),
            Error::Path,
        ),
        (1, "path", Json::String("bin".to_string()), Error::Order),
        (
            1,
            "path",
            Json::String("binz/hello".to_string()),
            Error::Parent,
        ),
        (1, "mode", Json::from_u64(0o4755), Error::Mode),
        (1, "mode", Json::from_u64(0o2755), Error::Mode),
        (
            1,
            "kind",
            Json::String("hardlink".to_string()),
            Error::EntryType,
        ),
        (
            1,
            "kind",
            Json::String("device".to_string()),
            Error::EntryType,
        ),
        (
            1,
            "kind",
            Json::String("fifo".to_string()),
            Error::EntryType,
        ),
        (1, "offset", Json::from_u64(1), Error::Offset),
        (1, "length", Json::from_u64(u64::MAX), Error::Offset),
        (
            1,
            "size",
            Json::from_u64(package::MAX_UNPACKED as u64 + 1),
            Error::Limit,
        ),
        (1, "sha256", Json::String("0".repeat(64)), Error::Checksum),
        (
            2,
            "target",
            Json::String("/outside".to_string()),
            Error::Offset,
        ),
    ] {
        let bad = changed_index(&bytes, |index| field(index, at, keyname, value));
        let actual = package::verify(&bad, &key).err();
        c.check(
            actual == Some(error),
            &alloc::format!(
                "package: signed invalid {}: expected {:?}, got {:?}",
                keyname,
                error,
                actual
            ),
        );
    }
    for target in ["/outside", "../../outside", "link", "../bin/link"] {
        let hash: alloc::string::String = package::sha256(target.as_bytes())
            .iter().map(|b| alloc::format!("{:02x}", b)).collect();
        let bad = changed_index(&bytes, |index| {
            field(index, 2, "target", Json::String(target.to_string()));
            field(index, 2, "size", Json::from_u64(target.len() as u64));
            field(index, 2, "sha256", Json::String(hash));
        });
        c.check(package::verify(&bad, &key).err() == Some(Error::Symlink),
                "package: signed escaping/cyclic link rejected after checksum verification");
    }
    // Test dangerous symlink structures through the same builder validation.
    for target in ["/outside", "../../outside", "link", "../bin/link"] {
        let mut bad = entries.clone();
        bad[2].content = Content::Symlink(target.to_string());
        c.check(
            package::build(METADATA, &bad, &SEED).err() == Some(Error::Symlink),
            "package: escaping/cyclic link rejected",
        );
    }
    let mut bad = entries.clone();
    bad[2].content = Content::Symlink(".".to_string());
    bad.push(Entry {
        path: "escape".to_string(),
        mode: 0o777,
        content: Content::Symlink("bin/link/../../outside".to_string()),
    });
    c.check(
        package::build(METADATA, &bad, &SEED).err() == Some(Error::Symlink),
        "package: expand symlinks before dot-dot",
    );
    let mut bad = entries.clone();
    bad.push(Entry {
        path: "bin/link/child".to_string(),
        mode: 0o600,
        content: Content::File(Vec::new()),
    });
    c.check(
        package::build(METADATA, &bad, &SEED).err() == Some(Error::Parent),
        "package: symlink cannot be extraction parent",
    );
    let mut bad = entries.clone();
    bad.push(entries[0].clone());
    c.check(
        package::build(METADATA, &bad, &SEED).err() == Some(Error::Order),
        "package: duplicate builder input",
    );
    let bad = changed_index(&bytes, |index| {
        if let Json::Object(root) = index {
            root.insert(
                "package".to_string(),
                Json::String("[package]\nname='incomplete'".to_string()),
            );
        }
    });
    c.check(
        matches!(package::verify(&bad, &key), Err(Error::Metadata)),
        "package: metadata required fields",
    );
    let bad = changed_index(&bytes, |index| {
        if let Json::Object(root) = index {
            if let Some(Json::Array(files)) = root.get_mut("files") {
                files.resize(package::MAX_ENTRIES + 1, files[0].clone());
            }
        }
    });
    c.check(
        matches!(package::verify(&bad, &key), Err(Error::Limit)),
        "package: too many entries refused",
    );
    let bad = changed_index(&bytes, |index| field(index, 1, "size", Json::from_u64(1)));
    c.check(
        matches!(
            package::verify(&bad, &key),
            Err(Error::Compression(spam::gzip::Error::OutputLimit))
        ),
        "package: signed decompression bomb refused",
    );
    for (at, error) in [
        (8, Error::Version),
        (12, Error::Header),
        (16, Error::Limit),
        (24, Error::Length),
    ] {
        let mut bad = bytes.clone();
        if at == 16 || at == 24 {
            bad[at..at + 8].fill(255);
        } else {
            bad[at] = 2;
        }
        c.check(
            package::verify(&bad, &key).err() == Some(error),
            "package: unsupported versions, flags, overflowing lengths",
        );
    }
    let huge_path = "a".repeat(256);
    c.check(
        !package::valid_path(&huge_path),
        "package: oversized path component refused",
    );
    let bad = changed_index(&bytes, |index| {
        if let Json::Object(root) = index {
            root.insert("unexpected".to_string(), Json::Null);
        }
    });
    c.check(
        matches!(package::verify(&bad, &key), Err(Error::Index)),
        "package: unknown index field refused",
    );
    extraction(c, &verified);
}
fn extraction(c: &mut Checks, verified: &package::VerifiedPackage) {
    // The host runner chdirs into its own build/test/spam-unit directory. In
    // QEMU this is a fresh initramfs. Never run this binary directly on the host.
    let leaf = CString::new(".").unwrap();
    // SAFETY: terminated dot path; opens current test directory without following links.
    let parent = unsafe {
        ffi::openat(
            ffi::AT_FDCWD,
            leaf.as_ptr(),
            ffi::O_DIRECTORY | ffi::O_NOFOLLOW | ffi::O_CLOEXEC,
        )
    };
    c.check(parent >= 0, "extract: open test directory");
    if parent < 0 {
        return;
    }
    c.check(
        verified.extract_at(parent, "../escape").is_err(),
        "extract: destination must be one component",
    );
    c.check(
        verified.extract_at(parent, "unpacked").is_ok(),
        "extract: verified package to new directory",
    );
    c.check(
        verified.extract_at(parent, "unpacked").is_err(),
        "extract: refuses existing destination",
    );
    let path = CString::new("unpacked/bin/hello").unwrap();
    // SAFETY: path is a fixed fixture path, flags are read-only.
    let fd = unsafe { ffi::openat(parent, path.as_ptr(), ffi::O_NOFOLLOW | ffi::O_CLOEXEC) };
    c.check(fd >= 0, "extract: installed file opens");
    if fd >= 0 {
        let mut buf = [0u8; 64];
        // SAFETY: writable buffer is exactly buf.len() bytes.
        let n = unsafe { ffi::read(fd, buf.as_mut_ptr().cast(), buf.len()) };
        c.check(
            n == 19 && &buf[..19] == b"hello from package\n",
            "extract: installed bytes",
        );
        // SAFETY: fd is owned and open.
        c.check(unsafe { ffi::close(fd) } == 0, "extract: close file");
    }
    // SAFETY: parent is owned and open.
    c.check(unsafe { ffi::close(parent) } == 0, "extract: close parent");
}
