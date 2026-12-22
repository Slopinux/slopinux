//! SPAM, the Slop PAckage Manager (docs/spam/README.md): the library behind the `spam`
//! command. Stage 8 #3 adds the parsers every later part needs: the TOML subset for
//! files people write, JSON for generated metadata, and versions with constraints.
//!
//! `#![no_std]` with `alloc` only (D-065); system access goes through the `sloplibc`
//! crate. Stage 8 #4 adds the signed package container, gzip and verified extraction;
//! crypto is supplied by C slopcrypto through the same FFI layer.

#![no_std]

extern crate alloc;
extern crate sloplibc;

pub mod json;
pub mod display;
pub mod toml;
pub mod version;

mod deflate;
mod deflate_write;
pub mod gzip;

pub mod extract;
pub mod package;
pub mod tar;
pub mod tar_pax;
pub mod patch;
pub mod patch_apply;

pub mod fs;
pub mod database;
pub mod store;
pub mod cli;
pub mod resolver;
pub mod versions;
pub mod aliases;
pub mod query;
pub mod scope;
pub mod links;
pub mod profile;
pub mod history;
pub mod doctor;
pub mod env_shell;
pub mod sandbox;
pub mod sandbox_spec;
pub mod sandbox_mounts;
mod sandbox_child;
mod sandbox_filter;

mod install;
mod plan;
pub mod upgrade;
pub mod lockfile;
pub mod export;
pub mod import;

pub mod url;
pub mod http_response;
pub mod net;
pub mod transport;
pub mod http;
pub mod download;

pub mod recipe;
pub mod recipe_archive;
pub mod build_text;
pub mod build_tree;
pub mod build;
pub mod build_deps;
pub mod repo_metadata;
pub mod repo_sign;
pub mod repo_trust;
pub mod repository;

pub mod repo_config;
pub mod repos;
pub mod cache;
pub mod cache_clean;
pub mod repo_install;
pub mod repo_cli;

pub mod date;
pub mod keyfile;
pub mod publish;
pub mod publish_repo;
pub mod publish_cli;
pub mod repo_http;
pub mod repo_transport;
pub mod progress;
pub mod completion;
pub mod config;
