//! D-139: signed recipes. File names and order come exclusively from the
//! checked manifest. No archive paths, links, modes or timestamps on the wire.
use crate::{package, patch, recipe::{self, Origin, Recipe}, repo_metadata::RecipeTarget};
use alloc::{collections::BTreeSet, format, string::String, vec::Vec};
use slopcrypto::{slop_ed25519_sign, slop_ed25519_verify};

const MAGIC: &[u8; 8] = b"SLREC\x01\r\n";
const DOMAIN: &[u8] = b"Slopinux .slrecipe v1\0";
const SIG: usize = 64;

#[derive(Debug, PartialEq, Eq)]
pub enum Error {
    Limit,
    Format,
    Manifest,
    Source,
    Signature,
    Target,
}

/// A checked file relative to the recipe directory.
pub struct File<'a> {
    pub directory: Option<&'static str>,
    pub name: &'a str,
    pub limit: usize,
    digest: Option<[u8; 32]>,
}

impl File<'_> {
    fn check(&self, data: &[u8]) -> Result<(), Error> {
        if data.len() > self.limit {
            return Err(Error::Limit);
        }
        if self.digest.is_some_and(|d| d != package::sha256(data)) {
            return Err(Error::Source);
        }
        Ok(())
    }

    fn path(&self) -> String {
        match self.directory {
            Some(dir) => format!("{}/{}", dir, self.name),
            None => String::from(self.name),
        }
    }
}

fn files(recipe: &Recipe) -> Result<Vec<File<'_>>, Error> {
    if matches!(recipe.script.as_str(), "package.toml" | "sources" | "patches") {
        return Err(Error::Manifest);
    }
    let mut list = alloc::vec![File {
        directory: None, name: &recipe.script, limit: recipe::MAX_SCRIPT, digest: None,
    }];
    let mut patches = BTreeSet::new();
    let mut sources = BTreeSet::new();
    for source in &recipe.sources {
        for name in &source.patches {
            if patches.insert(name) {
                list.push(File { directory: Some("patches"), name, limit: patch::MAX_PATCH, digest: None });
            }
        }
        if let Origin::File(name) = &source.origin {
            if !sources.insert(name) {
                return Err(Error::Manifest);
            }
            list.push(File {
                directory: Some("sources"), name, limit: package::MAX_PACKAGE, digest: Some(source.sha256),
            });
        }
    }
    Ok(list)
}

fn message(body: &[u8]) -> Vec<u8> {
    let mut msg = DOMAIN.to_vec();
    msg.extend_from_slice(&package::sha256(body));
    msg
}

fn append(body: &mut Vec<u8>, bytes: &[u8]) -> Result<(), Error> {
    if bytes.len() > package::MAX_PACKAGE.saturating_sub(body.len() + 4 + SIG) {
        return Err(Error::Limit);
    }
    body.extend_from_slice(&(bytes.len() as u32).to_le_bytes());
    body.extend_from_slice(bytes);
    Ok(())
}

pub struct Prepared {
    body: Vec<u8>,
}

/// Read each input at most once, before opening the signing key.
pub fn prepare<E: From<Error>>(
    manifest: &[u8], mut read: impl FnMut(&File<'_>, usize) -> Result<Vec<u8>, E>,
) -> Result<Prepared, E> {
    let recipe = Recipe::parse(manifest).map_err(|_| Error::Manifest)?;
    let mut body = MAGIC.to_vec();
    append(&mut body, manifest)?;
    for file in files(&recipe)? {
        let remaining = package::MAX_PACKAGE.checked_sub(body.len() + 4 + SIG).ok_or(Error::Limit)?;
        let data = read(&file, file.limit.min(remaining))?;
        file.check(&data)?;
        append(&mut body, &data)?;
    }
    Ok(Prepared { body })
}

impl Prepared {
    pub fn sign(mut self, seed: &[u8; 32]) -> Vec<u8> {
        let msg = message(&self.body);
        let mut signature = [0; SIG];
        // SAFETY: fixed-size key and signature, valid message slice.
        unsafe {
            slop_ed25519_sign(seed.as_ptr(), msg.as_ptr().cast(), msg.len(), signature.as_mut_ptr());
        }
        self.body.extend_from_slice(&signature);
        self.body
    }
}

fn frame<'a>(input: &mut &'a [u8]) -> Result<&'a [u8], Error> {
    let (size, rest) = input.split_at_checked(4).ok_or(Error::Format)?;
    let len = u32::from_le_bytes(size.try_into().map_err(|_| Error::Format)?) as usize;
    let (bytes, tail) = rest.split_at_checked(len).ok_or(Error::Format)?;
    *input = tail;
    Ok(bytes)
}

pub struct Verified<'a> {
    pub recipe: Recipe,
    pub files: Vec<(String, &'a [u8])>,
}

/// Verify against an externally trusted publisher before parsing any frames.
pub fn verify<'a>(bytes: &'a [u8], keys: &[[u8; 32]]) -> Result<Verified<'a>, Error> {
    if bytes.len() > package::MAX_PACKAGE || keys.len() > crate::repo_metadata::MAX_PUBLISHER_KEYS {
        return Err(Error::Limit);
    }
    if bytes.len() < MAGIC.len() + SIG || !bytes.starts_with(MAGIC) {
        return Err(Error::Format);
    }
    let (body, signature) = bytes.split_at(bytes.len() - SIG);
    let msg = message(body);
    if !keys.iter().any(|key| {
        // SAFETY: signature is the final 64 bytes, key and message are valid slices.
        unsafe { slop_ed25519_verify(key.as_ptr(), msg.as_ptr().cast(), msg.len(), signature.as_ptr()) == 1 }
    }) {
        return Err(Error::Signature);
    }
    let mut input = &body[MAGIC.len()..];
    let manifest = frame(&mut input)?;
    let recipe = Recipe::parse(manifest).map_err(|_| Error::Manifest)?;
    let mut entries = alloc::vec![(String::from("package.toml"), manifest)];
    for file in files(&recipe)? {
        let data = frame(&mut input)?;
        file.check(data)?;
        entries.push((file.path(), data));
    }
    if !input.is_empty() {
        return Err(Error::Format);
    }
    Ok(Verified { recipe, files: entries })
}

pub fn verify_target<'a>(bytes: &'a [u8], target: &RecipeTarget) -> Result<Verified<'a>, Error> {
    if bytes.len() > package::MAX_PACKAGE || bytes.len() as u64 != target.length || package::sha256(bytes) != target.sha256 {
        return Err(Error::Target);
    }
    let verified = verify(bytes, &target.keys)?;
    let r = &verified.recipe;
    if r.name != target.name || r.version != target.version || r.target != target.architecture {
        return Err(Error::Target);
    }
    Ok(verified)
}
