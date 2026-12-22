//! Original static ELF64 x86_64 linker for the Slopinux Rust toolchain.
//!
//! It implements the subset of GNU ld command-line arguments and ELF/ar input
//! handling needed by `rustc` with the Cranelift backend: static ET_EXEC output
//! from ELF64 relocatable objects and GNU ar archives (`.rlib`/`.a`).  It is not
//! a general-purpose linker: dynamic objects, linker scripts, LTO and COMDAT
//! group deduplication are unsupported; unsupported options and inputs are
//! rejected, and unpaired TLSGD or `__tls_get_addr` calls are refused.

#![forbid(unsafe_op_in_unsafe_fn)]

use std::collections::{BTreeSet, HashMap, HashSet};
use std::env;
use std::ffi::CString;
use std::fs;
use std::path::PathBuf;

const BASE_ADDR: u64 = 0x0040_0000;
const PAGE_SIZE: u64 = 0x1000;

const SHF_WRITE: u64 = 0x1;
const SHF_ALLOC: u64 = 0x2;
const SHF_EXECINSTR: u64 = 0x4;
const SHF_TLS: u64 = 0x400;

const SHT_SYMTAB: u32 = 2;
const SHT_STRTAB: u32 = 3;
const SHT_RELA: u32 = 4;
const SHT_NOBITS: u32 = 8;
const SHT_REL: u32 = 9;
const SHT_CREL: u32 = 20;
const SHT_CREL_LLVM: u32 = 0x40000014;

const SHN_UNDEF: u16 = 0;
const SHN_ABS: u16 = 0xfff1;
const SHN_COMMON: u16 = 0xfff2;

const STB_LOCAL: u8 = 0;
const STB_GLOBAL: u8 = 1;
const STB_WEAK: u8 = 2;

const STT_SECTION: u8 = 3;
const STT_TLS: u8 = 6;

const R_X86_64_NONE: u32 = 0;
const R_X86_64_64: u32 = 1;
const R_X86_64_PC32: u32 = 2;
const R_X86_64_PLT32: u32 = 4;
const R_X86_64_GOTPCREL: u32 = 9;
const R_X86_64_32: u32 = 10;
const R_X86_64_32S: u32 = 11;
const R_X86_64_16: u32 = 12;
const R_X86_64_PC16: u32 = 13;
const R_X86_64_8: u32 = 14;
const R_X86_64_PC8: u32 = 15;
const R_X86_64_DTPOFF64: u32 = 17;
const R_X86_64_TPOFF64: u32 = 18;
const R_X86_64_TLSGD: u32 = 19;
const R_X86_64_DTPOFF32: u32 = 21;
const R_X86_64_GOTTPOFF: u32 = 22;
const R_X86_64_TPOFF32: u32 = 23;
const R_X86_64_PC64: u32 = 24;
const R_X86_64_GOTPCRELX: u32 = 41;
const R_X86_64_REX_GOTPCRELX: u32 = 42;

fn err(msg: impl Into<String>) -> String {
    msg.into()
}

fn rd16(b: &[u8], o: usize) -> Result<u16, String> {
    b.get(o..o + 2)
        .map(|s| u16::from_le_bytes([s[0], s[1]]))
        .ok_or_else(|| err("truncated ELF data"))
}

fn rd32(b: &[u8], o: usize) -> Result<u32, String> {
    b.get(o..o + 4)
        .map(|s| u32::from_le_bytes([s[0], s[1], s[2], s[3]]))
        .ok_or_else(|| err("truncated ELF data"))
}

fn rd64(b: &[u8], o: usize) -> Result<u64, String> {
    b.get(o..o + 8)
        .map(|s| {
            let mut a = [0u8; 8];
            a.copy_from_slice(s);
            u64::from_le_bytes(a)
        })
        .ok_or_else(|| err("truncated ELF data"))
}

fn align_up(v: u64, a: u64) -> u64 {
    if a <= 1 {
        return v;
    }
    (v + a - 1) & !(a - 1)
}

fn is_pow2(v: u64) -> bool {
    v != 0 && (v & (v - 1)) == 0
}

fn cstr_at(table: &[u8], off: usize) -> String {
    if off >= table.len() {
        return String::new();
    }
    let end = table[off..]
        .iter()
        .position(|&b| b == 0)
        .map(|n| off + n)
        .unwrap_or(table.len());
    String::from_utf8_lossy(&table[off..end]).into_owned()
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
enum Class {
    Text,
    Rodata,
    Data,
    Tdata,
    Tbss,
    Bss,
}

impl Class {
    fn section_index(self) -> u16 {
        match self {
            Class::Text => 1,
            Class::Rodata => 2,
            Class::Tdata => 3,
            Class::Tbss => 4,
            Class::Data => 5,
            Class::Bss => 6,
        }
    }
}

#[derive(Clone)]
struct InSec {
    name: String,
    flags: u64,
    align: u64,
    size: u64,
    data: Vec<u8>,
    class: Option<Class>,
    class_off: u64,
    tls_off: u64,
    has_loc: bool,
}

struct ObjSym {
    name: String,
    value: u64,
    size: u64,
    info: u8,
    other: u8,
    shndx: u16,
    sec: Option<usize>,
}

impl ObjSym {
    fn binding(&self) -> u8 {
        self.info >> 4
    }
    fn kind(&self) -> u8 {
        self.info & 0xf
    }
}

struct Reloc {
    target_sec: usize,
    offset: u64,
    r_type: u32,
    sym_idx: usize,
    addend: i64,
}

struct Object {
    path: String,
    secs: Vec<InSec>,
    syms: Vec<ObjSym>,
    relocs: Vec<Reloc>,
}

#[derive(Clone)]
enum DefLoc {
    Sec { obj: usize, sec: usize, value: u64 },
    Abs(u64),
    Common { size: u64, align: u64, offset: u64 },
}

#[derive(Clone)]
struct GlobalDef {
    loc: DefLoc,
    binding: u8,
    kind: u8,
    size: u64,
    sec_tls: bool,
}

struct GOTSlot {
    // None means an unresolved weak symbol (value zero).
    target: Option<SymTarget>,
    tls: bool,
}

#[derive(Clone, PartialEq, Eq, Hash)]
enum SymTarget {
    Global(String),
    Local(usize, usize),
    None,
}

struct Resolved {
    addr: u64,
    tls_off: Option<u64>,
}

struct ArchiveMember {
    name: String,
    start: usize,
    end: usize,
    defined: Vec<String>,
}

struct Linker {
    objects: Vec<Object>,
    globals: HashMap<String, GlobalDef>,
    defined_names: HashSet<String>,
    undef_strong: HashSet<String>,
    forced_undef: HashSet<String>,
    wraps: BTreeSet<String>,
    got_slots: Vec<GOTSlot>,
    got_index: HashMap<(SymTarget, bool), usize>,

    // Layout results.
    text_size: u64,
    rodata_size: u64,
    data_size: u64,
    tdata_size: u64,
    tbss_size: u64,
    bss_size: u64,
    tls_span: u64,
    tls_align: u64,

    text_vaddr: u64,
    rodata_vaddr: u64,
    data_vaddr: u64,
    data_seg_data_off: u64,
    data_base: u64,
    bss_vaddr: u64,
    tdata_vaddr: u64,
    data_file_off: u64,
    data_filesz: u64,
    data_memsz: u64,

    text_file_off: u64,
    rodata_file_off: u64,

    common_order: Vec<String>,

    out_path: Option<PathBuf>,
    map_path: Option<PathBuf>,
    entry_name: String,
    strip_all: bool,
}

impl Linker {
    fn new() -> Self {
        Self {
            objects: Vec::new(),
            globals: HashMap::new(),
            defined_names: HashSet::new(),
            undef_strong: HashSet::new(),
            forced_undef: HashSet::new(),
            wraps: BTreeSet::new(),
            got_slots: Vec::new(),
            got_index: HashMap::new(),
            text_size: 0,
            rodata_size: 0,
            data_size: 0,
            tdata_size: 0,
            tbss_size: 0,
            bss_size: 0,
            tls_span: 0,
            tls_align: 1,
            text_vaddr: 0,
            rodata_vaddr: 0,
            data_vaddr: 0,
            data_seg_data_off: 0,
            data_base: 0,
            bss_vaddr: 0,
            tdata_vaddr: 0,
            data_file_off: 0,
            data_filesz: 0,
            data_memsz: 0,
            text_file_off: 0,
            rodata_file_off: 0,
            common_order: Vec::new(),
            out_path: None,
            map_path: None,
            entry_name: "_start".to_string(),
            strip_all: false,
        }
    }

    fn wrap_lookup(&self, name: &str) -> String {
        if self.wraps.contains(name) {
            return format!("__wrap_{name}");
        }
        if let Some(orig) = name.strip_prefix("__real_") {
            if self.wraps.contains(orig) {
                return orig.to_string();
            }
        }
        name.to_string()
    }

    fn symbol_name(&self, sym: &ObjSym) -> String {
        if sym.shndx == SHN_UNDEF { self.wrap_lookup(&sym.name) } else { sym.name.clone() }
    }

    fn add_object(&mut self, path: &str, bytes: &[u8]) -> Result<(), String> {
        let obj = parse_object(path, bytes)?;
        let idx = self.objects.len();
        let mut new_undef = Vec::new();
        for sym in &obj.syms {
            let bind = sym.binding();
            if bind != STB_GLOBAL && bind != STB_WEAK {
                continue;
            }
            if sym.name.is_empty() {
                continue;
            }
            if sym.shndx == SHN_UNDEF {
                if bind == STB_GLOBAL
                    && sym.name != "_GLOBAL_OFFSET_TABLE_"
                    && sym.name != "__tls_get_addr"
                {
                    new_undef.push(sym.name.clone());
                }
                continue;
            }
            // Definition in this object. Determine its storage immediately.
            let (loc, sec_tls) = if sym.shndx == SHN_ABS {
                (DefLoc::Abs(sym.value), false)
            } else if sym.shndx == SHN_COMMON {
                (
                    DefLoc::Common {
                        size: sym.size,
                        align: if sym.value == 0 { 1 } else { sym.value },
                        offset: 0,
                    },
                    false,
                )
            } else if let Some(sec_idx) = sym.sec {
                let sec = &obj.secs[sec_idx];
                let is_tls = sec.flags & SHF_TLS != 0 || sym.kind() == STT_TLS;
                (DefLoc::Sec { obj: idx, sec: sec_idx, value: sym.value }, is_tls)
            } else {
                // Defined symbol in a non-alloc section. Ignore for linking.
                continue;
            };
            let def = GlobalDef {
                loc,
                binding: bind,
                kind: sym.kind(),
                size: sym.size,
                sec_tls,
            };
            self.register_global(&sym.name, def)?;
        }
        self.undef_strong.extend(new_undef);
        self.objects.push(obj);
        Ok(())
    }

    fn register_global(&mut self, name: &str, def: GlobalDef) -> Result<(), String> {
        if let Some(existing) = self.globals.get_mut(name) {
            if (matches!(existing.loc, DefLoc::Common { .. }) && def.binding == STB_WEAK)
                || (matches!(def.loc, DefLoc::Common { .. }) && existing.binding == STB_WEAK)
            {
                return Err(format!("unsupported common and weak definitions of `{name}`"));
            }
            if matches!(existing.loc, DefLoc::Common { .. })
                && matches!(def.loc, DefLoc::Common { .. })
            {
                if let (DefLoc::Common { size: s1, align: a1, .. },
                        DefLoc::Common { size: s2, align: a2, .. }) =
                    (&mut existing.loc, &def.loc)
                {
                    *s1 = (*s1).max(*s2);
                    *a1 = (*a1).max(*a2);
                }
                return Ok(());
            }
            if matches!(existing.loc, DefLoc::Common { .. })
                && !matches!(def.loc, DefLoc::Common { .. })
            {
                *existing = def;
                self.defined_names.insert(name.to_string());
                return Ok(());
            }
            if matches!(def.loc, DefLoc::Common { .. })
                && !matches!(existing.loc, DefLoc::Common { .. })
            {
                return Ok(());
            }
            let existing_weak = existing.binding == STB_WEAK;
            let new_weak = def.binding == STB_WEAK;
            if existing_weak && !new_weak {
                *existing = def;
                self.defined_names.insert(name.to_string());
                return Ok(());
            }
            if existing_weak || new_weak {
                return Ok(());
            }
            return Err(format!("duplicate definition of symbol `{name}`"));
        }
        if matches!(def.loc, DefLoc::Common { .. }) {
            self.common_order.push(name.to_string());
        }
        self.globals.insert(name.to_string(), def);
        self.defined_names.insert(name.to_string());
        Ok(())
    }

    fn unresolved_strong(&self) -> HashSet<String> {
        let mut out = HashSet::new();
        for n in self.undef_strong.iter().chain(self.forced_undef.iter()) {
            let target = self.wrap_lookup(n);
            if !self.defined_names.contains(&target) {
                out.insert(target);
            }
        }
        out
    }

    fn process_archive(&mut self, path: &str, whole_archive: bool) -> Result<(), String> {
        let bytes = fs::read(path).map_err(|e| format!("cannot read archive {path}: {e}"))?;
        let members = parse_archive(&bytes, path)?;
        let mut loaded = vec![false; members.len()];
        if whole_archive {
            for (i, m) in members.iter().enumerate() {
                loaded[i] = true;
                let member_name = format!("{path}({})", m.name);
                self.add_object(&member_name, &bytes[m.start..m.end])?;
            }
            return Ok(());
        }
        loop {
            let unresolved = self.unresolved_strong();
            if unresolved.is_empty() {
                break;
            }
            let mut picked = None;
            for (i, m) in members.iter().enumerate() {
                if loaded[i] {
                    continue;
                }
                if m.defined.iter().any(|s| unresolved.contains(s)) {
                    picked = Some(i);
                    break;
                }
            }
            let Some(i) = picked else { break };
            loaded[i] = true;
            let m = &members[i];
            let member_name = format!("{path}({})", m.name);
            self.add_object(&member_name, &bytes[m.start..m.end])?;
        }
        Ok(())
    }

    fn resolve_def(&self, def: &GlobalDef) -> Result<Resolved, String> {
        match &def.loc {
            DefLoc::Abs(v) => Ok(Resolved { addr: *v, tls_off: None }),
            DefLoc::Common { offset, .. } => Ok(Resolved {
                addr: self.bss_vaddr + *offset,
                tls_off: None,
            }),
            DefLoc::Sec { obj, sec, value } => {
                let s = &self.objects[*obj].secs[*sec];
                if def.sec_tls || s.flags & SHF_TLS != 0 {
                    Ok(Resolved { addr: 0, tls_off: Some(s.tls_off + *value) })
                } else {
                    Ok(Resolved { addr: self.sec_vaddr(s) + *value, tls_off: None })
                }
            }
        }
    }

    fn sec_vaddr(&self, s: &InSec) -> u64 {
        match s.class.unwrap_or(Class::Rodata) {
            Class::Text => self.text_vaddr + s.class_off,
            Class::Rodata => self.rodata_vaddr + s.class_off,
            Class::Data => self.data_base + s.class_off,
            Class::Tdata => self.tdata_vaddr + s.class_off,
            Class::Tbss => 0,
            Class::Bss => self.bss_vaddr + s.class_off,
        }
    }

    fn resolve_obj_symbol(&self, obj_idx: usize, sym_idx: usize) -> Result<Resolved, String> {
        let obj = &self.objects[obj_idx];
        let sym = obj
            .syms
            .get(sym_idx)
            .ok_or_else(|| format!("{}: bad symbol index {sym_idx}", obj.path))?;
        let bind = sym.binding();
        if bind == STB_LOCAL {
            if sym.shndx == SHN_ABS {
                return Ok(Resolved { addr: sym.value, tls_off: None });
            }
            if sym.shndx == SHN_UNDEF {
                return Err(format!("{}: local undefined symbol `{}`", obj.path, sym.name));
            }
            if let Some(sec_idx) = sym.sec {
                let s = &obj.secs[sec_idx];
                if s.flags & SHF_TLS != 0 || sym.kind() == STT_TLS {
                    return Ok(Resolved { addr: 0, tls_off: Some(s.tls_off + sym.value) });
                }
                return Ok(Resolved { addr: self.sec_vaddr(s) + sym.value, tls_off: None });
            }
            return Ok(Resolved { addr: sym.value, tls_off: None });
        }
        if sym.name.is_empty() {
            if let Some(sec_idx) = sym.sec {
                let s = &obj.secs[sec_idx];
                return Ok(Resolved { addr: self.sec_vaddr(s) + sym.value, tls_off: None });
            }
            return Ok(Resolved { addr: 0, tls_off: None });
        }
        let target = self.symbol_name(sym);
        if target == "_GLOBAL_OFFSET_TABLE_" {
            return Ok(Resolved { addr: self.data_base, tls_off: None });
        }
        match self.globals.get(&target) {
            Some(def) => self.resolve_def(def),
            None if bind == STB_WEAK => Ok(Resolved { addr: 0, tls_off: None }),
            None => Err(format!("undefined symbol `{target}` (referenced by {})", obj.path)),
        }
    }

    fn verify_undefined(&self) -> Result<(), String> {
        let unresolved = self.unresolved_strong();
        if unresolved.is_empty() {
            return Ok(());
        }
        let mut names: Vec<_> = unresolved.into_iter().collect();
        names.sort();
        Err(format!("undefined symbol(s): {}", names.join(", ")))
    }

    fn assign_layout(&mut self) -> Result<(), String> {
        let obj_count = self.objects.len();
        // Assign input sections to output classes in load order.
        let mut order: HashMap<Class, Vec<(usize, usize)>> = HashMap::new();
        for obj_idx in 0..obj_count {
            for sec_idx in 0..self.objects[obj_idx].secs.len() {
                let s = &self.objects[obj_idx].secs[sec_idx];
                if s.class.is_some() {
                    order.entry(s.class.unwrap()).or_default().push((obj_idx, sec_idx));
                }
            }
        }
        // TLS layout first so TPOFF values are available.
        let mut tls_cur = 0u64;
        let mut max_tdata = 0u64;
        let mut tls_align = 1u64;
        for &(oi, si) in order.get(&Class::Tdata).map(|v| v.as_slice()).unwrap_or(&[]) {
            let s = &mut self.objects[oi].secs[si];
            let a = if s.align == 0 { 1 } else { s.align };
            if !is_pow2(a) {
                return Err(format!("{}: unsupported section alignment {a}", s.name));
            }
            tls_align = tls_align.max(a);
            tls_cur = align_up(tls_cur, a);
            s.tls_off = tls_cur;
            s.class_off = tls_cur;
            s.has_loc = true;
            tls_cur += s.size;
            max_tdata = max_tdata.max(tls_cur);
        }
        let mut tbss_size = 0u64;
        for &(oi, si) in order.get(&Class::Tbss).map(|v| v.as_slice()).unwrap_or(&[]) {
            let s = &mut self.objects[oi].secs[si];
            let a = if s.align == 0 { 1 } else { s.align };
            if !is_pow2(a) {
                return Err(format!("{}: unsupported section alignment {a}", s.name));
            }
            tls_align = tls_align.max(a);
            tls_cur = align_up(tls_cur, a);
            s.tls_off = tls_cur;
            s.class_off = 0;
            s.has_loc = true;
            tls_cur += s.size;
            tbss_size += s.size;
        }
        self.tdata_size = max_tdata;
        self.tbss_size = tbss_size;
        self.tls_align = tls_align;
        self.tls_span = if tls_cur == 0 { 0 } else { align_up(tls_cur, tls_align) };

        // Prepare GOT before laying out normal data sections.
        self.assign_got()?;
        let got_bytes = (self.got_slots.len() as u64) * 8;

        // Non-TLS classes layout.
        let mut text_cur = 0u64;
        let mut ro_cur = 0u64;
        let mut data_cur = got_bytes;
        let mut bss_cur = 0u64;
        for &(oi, si) in order.get(&Class::Text).map(|v| v.as_slice()).unwrap_or(&[]) {
            let s = &mut self.objects[oi].secs[si];
            let a = if s.align == 0 { 1 } else { s.align };
            if !is_pow2(a) {
                return Err(format!("{}: unsupported section alignment {a}", s.name));
            }
            text_cur = align_up(text_cur, a);
            s.class_off = text_cur;
            s.has_loc = true;
            text_cur += s.size;
        }
        for &(oi, si) in order.get(&Class::Rodata).map(|v| v.as_slice()).unwrap_or(&[]) {
            let s = &mut self.objects[oi].secs[si];
            let a = if s.align == 0 { 1 } else { s.align };
            if !is_pow2(a) {
                return Err(format!("{}: unsupported section alignment {a}", s.name));
            }
            ro_cur = align_up(ro_cur, a);
            s.class_off = ro_cur;
            s.has_loc = true;
            ro_cur += s.size;
        }
        for &(oi, si) in order.get(&Class::Data).map(|v| v.as_slice()).unwrap_or(&[]) {
            let s = &mut self.objects[oi].secs[si];
            let a = if s.align == 0 { 1 } else { s.align };
            if !is_pow2(a) {
                return Err(format!("{}: unsupported section alignment {a}", s.name));
            }
            data_cur = align_up(data_cur, a);
            s.class_off = data_cur;
            s.has_loc = true;
            data_cur += s.size;
        }
        for &(oi, si) in order.get(&Class::Bss).map(|v| v.as_slice()).unwrap_or(&[]) {
            let s = &mut self.objects[oi].secs[si];
            let a = if s.align == 0 { 1 } else { s.align };
            if !is_pow2(a) {
                return Err(format!("{}: unsupported section alignment {a}", s.name));
            }
            bss_cur = align_up(bss_cur, a);
            s.class_off = bss_cur;
            s.has_loc = true;
            bss_cur += s.size;
        }
        // Common symbols live at the end of .bss.
        for name in self.common_order.clone() {
            let (align, size) = match self.globals.get(&name) {
                Some(GlobalDef { loc: DefLoc::Common { align, size, .. }, .. }) => {
                    (*align, *size)
                }
                _ => continue,
            };
            let a = if align == 0 { 1 } else { align };
            bss_cur = align_up(bss_cur, a);
            if let Some(GlobalDef { loc: DefLoc::Common { offset, .. }, .. }) =
                self.globals.get_mut(&name)
            {
                *offset = bss_cur;
            }
            bss_cur += size;
        }
        self.text_size = text_cur;
        self.rodata_size = ro_cur;
        self.data_size = data_cur;
        self.bss_size = bss_cur;
        Ok(())
    }

    fn assign_got(&mut self) -> Result<(), String> {
        // Walk relocations and assign one GOT slot per resolved target.
        let mut requests: Vec<(SymTarget, bool)> = Vec::new();
        for oi in 0..self.objects.len() {
            for r in &self.objects[oi].relocs {
                let is_got = matches!(
                    r.r_type,
                    R_X86_64_GOTPCREL
                        | R_X86_64_GOTPCRELX
                        | R_X86_64_REX_GOTPCRELX
                        | R_X86_64_GOTTPOFF
                );
                if !is_got {
                    continue;
                }
                let sym = self.objects[oi]
                    .syms
                    .get(r.sym_idx)
                    .ok_or_else(|| format!("bad relocation symbol index {}", r.sym_idx))?;
                let bind = sym.binding();
                let target = if bind == STB_LOCAL {
                    SymTarget::Local(oi, r.sym_idx)
                } else if sym.name.is_empty() {
                    SymTarget::None
                } else {
                    SymTarget::Global(self.symbol_name(sym))
                };
                requests.push((target, r.r_type == R_X86_64_GOTTPOFF));
            }
        }
        for (target, tls) in requests {
            let key = (target.clone(), tls);
            if self.got_index.contains_key(&key) {
                continue;
            }
            let idx = self.got_slots.len();
            self.got_slots.push(GOTSlot { target: Some(target.clone()), tls });
            self.got_index.insert(key, idx);
        }
        Ok(())
    }

    fn got_slot_for(&self, oi: usize, r: &Reloc, tls: bool) -> Result<usize, String> {
        let sym = self.objects[oi]
            .syms
            .get(r.sym_idx)
            .ok_or_else(|| format!("bad relocation symbol index {}", r.sym_idx))?;
        let bind = sym.binding();
        let target = if bind == STB_LOCAL {
            SymTarget::Local(oi, r.sym_idx)
        } else if sym.name.is_empty() {
            SymTarget::None
        } else {
            SymTarget::Global(self.symbol_name(sym))
        };
        self.got_index
            .get(&(target, tls))
            .copied()
            .ok_or_else(|| format!("internal error: missing GOT slot for {}", sym.name))
    }
}

fn parse_object(path: &str, b: &[u8]) -> Result<Object, String> {
    if b.len() < 64 || &b[0..4] != b"\x7fELF" {
        return Err(format!("{path}: not an ELF file"));
    }
    if b[4] != 2 || b[5] != 1 {
        return Err(format!("{path}: not a little-endian ELF64 file"));
    }
    if rd16(b, 16)? != 1 {
        return Err(format!("{path}: not a relocatable object"));
    }
    if rd16(b, 18)? != 62 {
        return Err(format!("{path}: not x86_64"));
    }
    let shoff = rd64(b, 40)? as usize;
    let shentsize = rd16(b, 58)? as usize;
    let shnum = rd16(b, 60)? as usize;
    let shstrndx = rd16(b, 62)? as usize;
    if shentsize != 64 {
        return Err(format!("{path}: unsupported section header size {shentsize}"));
    }
    let sh_end = shoff
        .checked_add(shnum.checked_mul(shentsize).ok_or_else(|| err("overflow"))?)
        .ok_or_else(|| err("overflow"))?;
    if sh_end > b.len() {
        return Err(format!("{path}: truncated section header table"));
    }
    struct Shdr {
        name_off: u32,
        ty: u32,
        flags: u64,
        offset: u64,
        size: u64,
        link: u32,
        info: u32,
        entsize: u64,
        align: u64,
    }
    let mut shdrs = Vec::with_capacity(shnum);
    for i in 0..shnum {
        let o = shoff + i * 64;
        shdrs.push(Shdr {
            name_off: rd32(b, o)?,
            ty: rd32(b, o + 4)?,
            flags: rd64(b, o + 8)?,
            offset: rd64(b, o + 24)?,
            size: rd64(b, o + 32)?,
            link: rd32(b, o + 40)?,
            info: rd32(b, o + 44)?,
            entsize: rd64(b, o + 56)?,
            align: rd64(b, o + 48)?,
        });
    }
    if shstrndx >= shdrs.len() {
        return Err(format!("{path}: bad section name table index"));
    }
    let shstr = slice_at(b, shdrs[shstrndx].offset, shdrs[shstrndx].size, path)?;
    let mut secs = Vec::new();
    let mut sec_map = vec![None; shnum];
    for (i, sh) in shdrs.iter().enumerate() {
        // Relocations usually have no SHF_ALLOC. Never silently skip a
        // relocation encoding we cannot apply.
        if matches!(sh.ty, SHT_REL | SHT_CREL | SHT_CREL_LLVM) {
            return Err(format!("{path}: unsupported relocation section type {}", sh.ty));
        }
        if sh.flags & SHF_WRITE != 0 && sh.flags & SHF_EXECINSTR != 0 {
            return Err(format!("{path}: writable and executable section {i}"));
        }
        if i == 0 || sh.flags & SHF_ALLOC == 0 {
            continue;
        }
        if matches!(sh.ty, SHT_SYMTAB | SHT_STRTAB | SHT_RELA | 17) {
            continue;
        }
        let name = cstr_at(shstr, sh.name_off as usize);
        if sh.size > i32::MAX as u64 || sh.align > PAGE_SIZE || !is_pow2(sh.align.max(1)) {
            return Err(format!("{path}: unsupported section size or alignment: {name}"));
        }
        let data = if sh.ty == SHT_NOBITS {
            Vec::new()
        } else {
            slice_at(b, sh.offset, sh.size, path)?.to_vec()
        };
        let class = if sh.flags & SHF_TLS != 0 {
            if sh.ty == SHT_NOBITS { Class::Tbss } else { Class::Tdata }
        } else if sh.flags & SHF_WRITE != 0 {
            if sh.ty == SHT_NOBITS { Class::Bss } else { Class::Data }
        } else if sh.flags & SHF_EXECINSTR != 0 {
            Class::Text
        } else {
            Class::Rodata
        };
        let align = if sh.align <= 1 { 1 } else { sh.align };
        sec_map[i] = Some(secs.len());
        secs.push(InSec {
            name,
            flags: sh.flags,
            align,
            size: sh.size,
            data,
            class: Some(class),
            class_off: 0,
            tls_off: 0,
            has_loc: false,
        });
    }
    // Find the symbol table (objects produced by rustc/GCC contain one).
    let mut symtab_idx = None;
    for (i, sh) in shdrs.iter().enumerate() {
        if sh.ty == SHT_SYMTAB {
            symtab_idx = Some(i);
            break;
        }
    }
    let mut syms = Vec::new();
    let mut symtab_sh_link = 0usize;
    if let Some(si) = symtab_idx {
        let sh = &shdrs[si];
        if sh.link as usize >= shdrs.len() {
            return Err(format!("{path}: bad symbol string table link"));
        }
        let strtab = slice_at(b, shdrs[sh.link as usize].offset, shdrs[sh.link as usize].size, path)?;
        let entsize = if sh.entsize == 0 { 24 } else { sh.entsize as usize };
        if entsize < 24 {
            return Err(format!("{path}: bad symbol entry size"));
        }
        let count = (sh.size as usize) / entsize;
        let table = slice_at(b, sh.offset, sh.size, path)?;
        for i in 0..count {
            let o = i * entsize;
            let name_off = rd32(table, o)? as usize;
            let info = table[o + 4];
            let other = table[o + 5];
            let shndx = rd16(table, o + 6)?;
            let value = rd64(table, o + 8)?;
            let size = rd64(table, o + 16)?;
            if info & 15 == 10 {
                return Err(format!("{path}: GNU IFUNC is unsupported"));
            }
            if shndx == SHN_COMMON && (size > i32::MAX as u64 || value > PAGE_SIZE ||
                                      !is_pow2(value.max(1))) {
                return Err(format!("{path}: unsupported common size or alignment"));
            }
            let name = cstr_at(strtab, name_off);
            let sec = if shndx == SHN_UNDEF || shndx == SHN_ABS || shndx == SHN_COMMON {
                None
            } else if (shndx as usize) < sec_map.len() {
                sec_map[shndx as usize]
            } else {
                None
            };
            syms.push(ObjSym { name, value, size, info, other, shndx, sec });
        }
        symtab_sh_link = si;
    }
    // Relocations.
    let mut relocs = Vec::new();
    for sh in &shdrs {
        if sh.ty != SHT_RELA {
            continue;
        }
        if symtab_idx != Some(sh.link as usize) {
            if symtab_sh_link == sh.link as usize {
                // same table
            } else {
                continue;
            }
        }
        let target = sh.info as usize;
        if target >= sec_map.len() {
            continue;
        }
        let Some(tsec) = sec_map[target] else { continue };
        let entsize = if sh.entsize == 0 { 24 } else { sh.entsize as usize };
        if entsize < 24 {
            return Err(format!("{path}: bad relocation entry size"));
        }
        let table = slice_at(b, sh.offset, sh.size, path)?;
        let count = (sh.size as usize) / entsize;
        for i in 0..count {
            let o = i * entsize;
            let offset = rd64(table, o)?;
            let info = rd64(table, o + 8)?;
            let addend = rd64(table, o + 16)? as i64;
            let width = match info as u32 {
                R_X86_64_NONE => continue,
                R_X86_64_8 | R_X86_64_PC8 => 1,
                R_X86_64_16 | R_X86_64_PC16 => 2,
                R_X86_64_64 | R_X86_64_PC64 | R_X86_64_DTPOFF64 | R_X86_64_TPOFF64 => 8,
                R_X86_64_TLSGD if offset < 4 => return Err(format!("{path}: short TLSGD prefix")),
                R_X86_64_TLSGD => 12,
                _ => 4,
            };
            if offset.checked_add(width).is_none_or(|end| end > secs[tsec].size)
                || (info >> 32) as usize >= syms.len() {
                return Err(format!("{path}: relocation outside input section or symbol table"));
            }
            relocs.push(Reloc {
                target_sec: tsec,
                offset,
                r_type: (info & 0xffff_ffff) as u32,
                sym_idx: (info >> 32) as usize,
                addend,
            });
        }
    }
    Ok(Object { path: path.to_string(), secs, syms, relocs })
}

fn slice_at<'a>(b: &'a [u8], off: u64, size: u64, path: &str) -> Result<&'a [u8], String> {
    let start = usize::try_from(off).map_err(|_| format!("{path}: file offset overflow"))?;
    let len = usize::try_from(size).map_err(|_| format!("{path}: file size overflow"))?;
    let end = start.checked_add(len).ok_or_else(|| format!("{path}: file range overflow"))?;
    b.get(start..end).ok_or_else(|| format!("{path}: truncated file"))
}

fn parse_archive(bytes: &[u8], path: &str) -> Result<Vec<ArchiveMember>, String> {
    if bytes.len() < 8 || &bytes[0..8] != b"!<arch>\n" {
        return Err(format!("{path}: not a GNU ar archive"));
    }
    let mut longnames: Vec<u8> = Vec::new();
    let mut members = Vec::new();
    let mut off = 8usize;
    while off < bytes.len() {
        if off + 60 > bytes.len() {
            return Err(format!("{path}: truncated archive header"));
        }
        let h = &bytes[off..off + 60];
        if &h[58..60] != b"`\n" {
            return Err(format!("{path}: bad archive member magic"));
        }
        let raw_name = String::from_utf8_lossy(&h[0..16]).into_owned();
        let name_field = raw_name.trim_end_matches(' ');
        let size_str = String::from_utf8_lossy(&h[48..58]);
        let size: usize = size_str
            .trim()
            .parse()
            .map_err(|_| format!("{path}: bad archive member size `{size_str}`"))?;
        let data_start = off + 60;
        let data_end = data_start
            .checked_add(size)
            .ok_or_else(|| format!("{path}: archive size overflow"))?;
        if data_end > bytes.len() {
            return Err(format!("{path}: truncated archive member"));
        }
        let data = &bytes[data_start..data_end];
        off = data_end + (data_end & 1);
        if name_field == "//" {
            longnames = data.to_vec();
            continue;
        }
        if name_field == "/" || name_field == "/SYM64/" || name_field.starts_with("__.SYMDEF") {
            continue;
        }
        let mut name;
        let mut mstart = data_start;
        let mend = data_end;
        if let Some(rest) = name_field.strip_prefix("#1/") {
            let n: usize = rest
                .trim()
                .parse()
                .map_err(|_| format!("{path}: bad BSD archive name length"))?;
            if n > mend - mstart {
                return Err(format!("{path}: bad BSD archive name"));
            }
            name = String::from_utf8_lossy(&bytes[mstart..mstart + n])
                .trim_end_matches('\0')
                .to_string();
            mstart += n;
        } else if let Some(rest) = name_field.strip_prefix('/') {
            let noff: usize = rest
                .trim()
                .parse()
                .map_err(|_| format!("{path}: bad archive long name offset"))?;
            if noff >= longnames.len() {
                return Err(format!("{path}: archive long name offset out of range"));
            }
            let end = longnames[noff..]
                .iter()
                .position(|&c| c == b'/' || c == b'\n' || c == 0)
                .map(|n| noff + n)
                .unwrap_or(longnames.len());
            name = String::from_utf8_lossy(&longnames[noff..end]).into_owned();
        } else {
            name = name_field.trim_end_matches('/').to_string();
        }
        if name.is_empty() {
            name = "<unnamed>".to_string();
        }
        let member_bytes = &bytes[mstart..mend];
        if member_bytes.len() >= 4 && &member_bytes[0..4] == b"\x7fELF" {
            let defined = parse_elf_defined_globals(member_bytes, path, &name)?;
            members.push(ArchiveMember { name, start: mstart, end: mend, defined });
        }
    }
    Ok(members)
}

fn parse_elf_defined_globals(b: &[u8], path: &str, member: &str) -> Result<Vec<String>, String> {
    if b.len() < 64 || b[4] != 2 || b[5] != 1 {
        return Err(format!("{path}({member}): bad ELF member"));
    }
    let shoff = rd64(b, 40)? as usize;
    let shentsize = rd16(b, 58)? as usize;
    let shnum = rd16(b, 60)? as usize;
    if shentsize != 64 {
        return Err(format!("{path}({member}): bad section header size"));
    }
    if shoff.checked_add(shnum * 64).is_none_or(|end| end > b.len()) {
        return Err(format!("{path}({member}): truncated section table"));
    }
    let mut out = Vec::new();
    for i in 0..shnum {
        let o = shoff + i * 64;
        if rd32(b, o + 4)? != SHT_SYMTAB {
            continue;
        }
        let offset = rd64(b, o + 24)?;
        let size = rd64(b, o + 32)?;
        let link = rd32(b, o + 40)? as usize;
        let entsize = rd64(b, o + 56)?;
        let entsize = if entsize == 0 { 24 } else { entsize as usize };
        if link >= shnum || entsize < 24 {
            return Err(format!("{path}({member}): bad symbol table"));
        }
        let lo = shoff + link * 64;
        let str_off = rd64(b, lo + 24)?;
        let str_size = rd64(b, lo + 32)?;
        let strtab = slice_at(b, str_off, str_size, member)?;
        let table = slice_at(b, offset, size, member)?;
        let count = (size as usize) / entsize;
        for j in 0..count {
            let so = j * entsize;
            let name_off = rd32(table, so)? as usize;
            let info = table[so + 4];
            let shndx = rd16(table, so + 6)?;
            let bind = info >> 4;
            if shndx != SHN_UNDEF && (bind == STB_GLOBAL || bind == STB_WEAK) {
                let name = cstr_at(strtab, name_off);
                if !name.is_empty() {
                    out.push(name);
                }
            }
        }
        break;
    }
    Ok(out)
}

fn parse_args() -> Result<Linker, String> {
    let mut l = Linker::new();
    let args: Vec<String> = env::args().collect();
    let mut inputs: Vec<(String, bool)> = Vec::new(); // path, whole_archive
    let mut lib_dirs: Vec<PathBuf> = Vec::new();
    // -l options as (index in inputs, name). Every -L applies to every -l, also an
    // earlier one (rustc writes -l first), so they are resolved after the last option.
    let mut libraries: Vec<(usize, String)> = Vec::new();
    let mut i = 1usize;
    let mut whole = false;

    fn need<'a>(args: &'a [String], i: &mut usize, what: &str) -> Result<&'a str, String> {
        *i += 1;
        args.get(*i)
            .map(|s| s.as_str())
            .ok_or_else(|| format!("missing argument for {what}"))
    }

    while i < args.len() {
        let a = &args[i];
        if a == "--" {
            i += 1;
            while i < args.len() {
                inputs.push((args[i].clone(), whole));
                i += 1;
            }
            break;
        }
        if a == "-o" {
            l.out_path = Some(PathBuf::from(need(&args, &mut i, "-o")?));
        } else if a == "-L" {
            lib_dirs.push(PathBuf::from(need(&args, &mut i, "-L")?));
        } else if let Some(v) = a.strip_prefix("-L") {
            if let Some(rest) = v.strip_prefix("native=") {
                lib_dirs.push(PathBuf::from(rest));
            } else if v.starts_with("framework=") {
                return Err(err("frameworks are unsupported"));
            } else if !v.is_empty() {
                lib_dirs.push(PathBuf::from(v));
            }
        } else if a == "-l" {
            let name = need(&args, &mut i, "-l")?;
            libraries.push((inputs.len(), name.to_string()));
            inputs.push((String::new(), whole));
        } else if let Some(name) = a.strip_prefix("-l") {
            if !name.is_empty() {
                libraries.push((inputs.len(), name.to_string()));
                inputs.push((String::new(), whole));
            }
        } else if a == "-u" {
            let sym = need(&args, &mut i, "-u")?;
            l.forced_undef.insert(sym.to_string());
        } else if let Some(sym) = a.strip_prefix("--undefined=") {
            l.forced_undef.insert(sym.to_string());
        } else if let Some(sym) = a.strip_prefix("--wrap=") {
            l.wraps.insert(sym.to_string());
        } else if a == "--wrap" {
            let sym = need(&args, &mut i, "--wrap")?;
            l.wraps.insert(sym.to_string());
        } else if a == "-e" || a == "--entry" {
            l.entry_name = need(&args, &mut i, a)?.to_string();
        } else if let Some(v) = a.strip_prefix("--entry=") {
            l.entry_name = v.to_string();
        } else if a == "-Map" {
            l.map_path = Some(PathBuf::from(need(&args, &mut i, "-Map")?));
        } else if let Some(v) = a.strip_prefix("-Map=") {
            l.map_path = Some(PathBuf::from(v));
        } else if let Some(v) = a.strip_prefix("--map=") {
            l.map_path = Some(PathBuf::from(v));
        } else if a == "--whole-archive" {
            whole = true;
        } else if a == "--no-whole-archive" {
            whole = false;
        } else if a == "--strip-all" {
            l.strip_all = true;
        } else if a == "--strip-debug" {
            // The emitter already omits debugging sections.
        } else if a == "-z" {
            if need(&args, &mut i, "-z")? != "noexecstack" {
                return Err(err("only -z noexecstack is supported"));
            }
        } else if matches!(a.as_str(), "-static" | "-Bstatic" | "-Bdynamic" | "--as-needed"
                           | "--no-as-needed" | "--no-undefined" | "--no-dynamic-linker"
                           | "--eh-frame-hdr" | "--gc-sections" | "-O1") {
            // Static, panic=abort only. Keep all sections; no unwinder or DSOs.
        } else if a.starts_with('-') {
            return Err(format!("unsupported linker option: {a}"));
        } else if a.is_empty() {
            // ignore
        } else {
            inputs.push((a.clone(), whole));
        }
        i += 1;
    }
    for (index, name) in libraries {
        inputs[index].0 = find_library(&name, &lib_dirs)?;
    }

    // A packaged rust-slopld finds the target's startup objects and sloplibc next
    // to its own toolchain tree, so rustc needs no hard-coded install paths.
    if let Ok(exe) = env::current_exe() {
        if let Some(root) = exe.parent().and_then(|p| p.parent()) {
            let native = root.join("lib/rustlib/x86_64-unknown-slopinux/lib/self-contained");
            for name in ["start.o", "platform.o", "libsloplibc.a"] {
                let already = inputs.iter().any(|(p, _)| {
                    std::path::Path::new(p).file_name().and_then(|n| n.to_str()) == Some(name)
                });
                let path = native.join(name);
                if !already && path.is_file() {
                    inputs.push((path.to_string_lossy().into_owned(), false));
                }
            }
        }
    }
    // Process inputs in command line order. Keep archive bytes only for the
    // current archive; direct objects and extracted members are parsed in full.
    for (path, whole) in inputs {
        let bytes = fs::read(&path).map_err(|e| format!("cannot read input {path}: {e}"))?;
        if bytes.len() >= 8 && &bytes[0..8] == b"!<arch>\n" {
            l.process_archive(&path, whole)?;
        } else {
            l.add_object(&path, &bytes)?;
        }
    }
    Ok(l)
}

fn find_library(name: &str, dirs: &[PathBuf]) -> Result<String, String> {
    let fname = match name.strip_prefix(':') {
        Some(file) if file.is_empty() || file.contains('/') => {
            return Err(format!("invalid library filename: -l{name}"));
        }
        Some(file) => file.to_owned(),
        None => format!("lib{name}.a"),
    };
    for d in dirs {
        let p = d.join(&fname);
        if p.is_file() {
            return Ok(p.to_string_lossy().into_owned());
        }
    }
    Err(format!("cannot find -l{name}"))
}

fn write_file(path: &PathBuf, data: &[u8], executable: bool) -> Result<(), String> {
    // The target has no std::os::unix::fs::OpenOptionsExt. Let the kernel
    // apply umask on creation and publish only a completely written file.
    unsafe extern "C" {
        fn open(path: *const i8, flags: i32, ...) -> i32;
        fn write(fd: i32, data: *const std::ffi::c_void, size: usize) -> isize;
        fn close(fd: i32) -> i32;
    }
    let tmp = path.with_file_name(format!(".rust-slopld-{}", std::process::id()));
    let c = CString::new(tmp.as_os_str().as_encoded_bytes()).map_err(|_| err("output path contains NUL"))?;
    // O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC. The temporary is in the destination directory.
    let fd = unsafe { open(c.as_ptr(), 0o2000301, if executable { 0o755u32 } else { 0o644u32 }) };
    if fd < 0 { return Err(format!("cannot create {}: {}", tmp.display(), std::io::Error::last_os_error())); }
    let mut rest = data;
    let mut result = Ok(());
    while !rest.is_empty() {
        // SAFETY: the live fd is ours and rest describes the remaining initialized bytes.
        let n = unsafe { write(fd, rest.as_ptr().cast(), rest.len()) };
        if n <= 0 {
            let e = std::io::Error::last_os_error();
            if n < 0 && e.kind() == std::io::ErrorKind::Interrupted { continue; }
            result = Err(format!("cannot write {}: {e}", tmp.display()));
            break;
        }
        rest = &rest[n as usize..];
    }
    if unsafe { close(fd) } != 0 { result = Err(err("cannot close output")); }
    let result = result.and_then(|_| {
        // Inspect the directory entry rename would replace, including
        // dangling symlinks. As with the temporary, trust the directory.
        match fs::symlink_metadata(path) {
            Ok(meta) if !meta.is_file() => {
                return Err(format!("refusing non-regular output {}", path.display()));
            }
            Err(e) if e.kind() != std::io::ErrorKind::NotFound => return Err(e.to_string()),
            _ => {}
        }
        fs::rename(&tmp, path).map_err(|e| e.to_string())
    });
    if result.is_err() { let _ = fs::remove_file(tmp); }
    result
}

fn main() {
    if let Err(e) = run() {
        eprintln!("rust-slopld: {e}");
        std::process::exit(1);
    }
}

fn run() -> Result<(), String> {
    let mut l = parse_args()?;
    let out_path = l.out_path.clone().ok_or_else(|| err("no output file (-o)"))?;
    l.verify_undefined()?;
    l.assign_layout()?;
    let (file, entry, map_text) = l.emit(&out_path)?;
    write_file(&out_path, &file, true)?;
    if let Some(map) = &l.map_path {
        write_file(map, map_text.as_bytes(), false)?;
    }
    let _ = entry;
    Ok(())
}

// The rest of the emitter is implemented on Linker below.
impl Linker {
    fn emit(&mut self, out_path: &PathBuf) -> Result<(Vec<u8>, u64, String), String> {
        // Determine segment geometry.
        let has_text = self.text_size > 0;
        let has_rodata = self.rodata_size > 0;
        let tdata_size = self.tdata_size;
        let mut data_seg_data_off = 0u64;
        if self.data_size > 0 {
            let da = self.data_align();
            data_seg_data_off = align_up(tdata_size, da);
        }
        let filesz_rw = if self.data_size > 0 { data_seg_data_off + self.data_size } else { tdata_size };
        let bss_off = if self.bss_size > 0 {
            align_up(filesz_rw, self.bss_align())
        } else {
            filesz_rw
        };
        let memsz_rw = if self.bss_size > 0 { bss_off + self.bss_size } else { filesz_rw };
        let has_data = memsz_rw > 0;
        let has_tls = self.tls_span > 0;
        // Program header count: header LOAD, text LOAD, rodata LOAD, data LOAD,
        // TLS, GNU_STACK.
        let mut phnum = 1usize; // header load
        if has_text { phnum += 1; }
        if has_rodata { phnum += 1; }
        if has_data { phnum += 1; }
        if has_tls { phnum += 1; }
        phnum += 1; // GNU_STACK
        let header_end = 64 + (phnum as u64) * 56;
        let text_file_off = if has_text { align_up(header_end, PAGE_SIZE) } else { align_up(header_end, 8) };
        let text_vaddr = BASE_ADDR + text_file_off;
        let mut cur = text_file_off + self.text_size;
        let rodata_file_off = if has_rodata { align_up(cur, PAGE_SIZE) } else { align_up(cur, 8) };
        let rodata_vaddr = BASE_ADDR + rodata_file_off;
        cur = rodata_file_off + self.rodata_size;
        let data_file_off = if has_data { align_up(cur, PAGE_SIZE) } else { align_up(cur, 8) };
        let data_vaddr = BASE_ADDR + data_file_off;
        let data_base = data_vaddr + data_seg_data_off;
        let bss_vaddr = data_vaddr + bss_off;
        let tdata_vaddr = data_vaddr;

        self.text_file_off = text_file_off;
        self.rodata_file_off = rodata_file_off;
        self.data_file_off = data_file_off;
        self.data_seg_data_off = data_seg_data_off;
        self.data_base = data_base;
        self.data_filesz = filesz_rw;
        self.data_memsz = memsz_rw;
        self.text_vaddr = text_vaddr;
        self.rodata_vaddr = rodata_vaddr;
        self.data_vaddr = data_vaddr;
        self.bss_vaddr = bss_vaddr;
        self.tdata_vaddr = tdata_vaddr;

        // Build output buffers.
        let mut text_buf = vec![0u8; self.text_size as usize];
        let mut ro_buf = vec![0u8; self.rodata_size as usize];
        let mut data_buf = vec![0u8; self.data_size as usize];
        let mut tdata_buf = vec![0u8; tdata_size as usize];
        for obj in &self.objects {
            for s in &obj.secs {
                let Some(c) = s.class else { continue };
                if !s.has_loc {
                    continue;
                }
                match c {
                    Class::Text => copy_sec(&mut text_buf, s.class_off, &s.data, &s.name)?,
                    Class::Rodata => copy_sec(&mut ro_buf, s.class_off, &s.data, &s.name)?,
                    Class::Data => copy_sec(&mut data_buf, s.class_off, &s.data, &s.name)?,
                    Class::Tdata => copy_sec(&mut tdata_buf, s.class_off, &s.data, &s.name)?,
                    Class::Tbss | Class::Bss => {}
                }
            }
        }
        // Fill GOT entries now that all class addresses and TLS offsets exist.
        let got_len = self.got_slots.len();
        for slot_idx in 0..got_len {
            let (target, tls) = {
                let slot = &self.got_slots[slot_idx];
                (slot.target.clone(), slot.tls)
            };
            let val: u64 = match target {
                Some(SymTarget::Global(name)) if name == "_GLOBAL_OFFSET_TABLE_" => self.data_base,
                Some(SymTarget::Global(name)) => match self.globals.get(&name) {
                    Some(def) => {
                        if tls {
                            let r = self.resolve_def(def)?;
                            let off = r
                                .tls_off
                                .ok_or_else(|| err(format!("non-TLS symbol `{name}` in GOTTPOFF")))?;
                            tls_offset_value(off, self.tls_span) as u64
                        } else {
                            self.resolve_def(def)?.addr
                        }
                    }
                    None => 0,
                },
                Some(SymTarget::Local(oi, si)) => {
                    let r = self.resolve_obj_symbol(oi, si)?;
                    if tls {
                        let off = r
                            .tls_off
                            .ok_or_else(|| err("non-TLS local symbol in GOTTPOFF"))?;
                        tls_offset_value(off, self.tls_span) as u64
                    } else {
                        r.addr
                    }
                }
                Some(SymTarget::None) | None => 0,
            };
            let o = (slot_idx as u64 * 8) as usize;
            if o + 8 > data_buf.len() {
                return Err(err("internal: GOT overflows data buffer"));
            }
            data_buf[o..o + 8].copy_from_slice(&val.to_le_bytes());
        }
        // Apply relocations.
        self.apply_relocations(&mut text_buf, &mut ro_buf, &mut data_buf, &mut tdata_buf)?;

        // Symbol table content, built before writing file.
        let mut section_names = vec!["", ".text", ".rodata", ".tdata", ".tbss", ".data", ".bss"];
        let (symtab, strtab, first_global) = if self.strip_all {
            (Vec::new(), Vec::new(), 0)
        } else {
            section_names.extend([".symtab", ".strtab"]);
            self.build_symtab()?
        };
        let shstrtab_index = section_names.len();
        section_names.push(".shstrtab");
        let mut shstrtab = Vec::new();
        let mut name_offsets = Vec::new();
        for n in section_names {
            name_offsets.push(shstrtab.len() as u32);
            shstrtab.extend_from_slice(n.as_bytes());
            shstrtab.push(0);
        }
        let symtab_index = 7usize;
        let strtab_index = 8usize;
        let shtext_index = 1usize;
        let shro_index = 2usize;
        let shtdata_index = 3usize;
        let shtbss_index = 4usize;
        let shdata_index = 5usize;
        let shbss_index = 6usize;

        // Resolve entry point.
        let entry_res = self
            .globals
            .get(&self.entry_name)
            .ok_or_else(|| format!("entry symbol `{}` not found", self.entry_name))
            .and_then(|d| self.resolve_def(d))?;
        let entry = entry_res.addr;

        // Lay out non-alloc data after the loadable image.
        let mut file = Vec::new();
        file.resize(header_end as usize, 0);
        // Header.
        let mut eh = [0u8; 64];
        eh[0..4].copy_from_slice(b"\x7fELF");
        eh[4] = 2; // ELFCLASS64
        eh[5] = 1; // little endian
        eh[6] = 1; // EV_CURRENT
        eh[7] = 0; // SysV
        write16(&mut eh, 16, 2); // ET_EXEC
        write16(&mut eh, 18, 62); // EM_X86_64
        write32(&mut eh, 20, 1);
        write64(&mut eh, 24, entry);
        write64(&mut eh, 32, 64); // e_phoff
        write64(&mut eh, 40, 0); // e_shoff filled later
        write32(&mut eh, 48, 0);
        write16(&mut eh, 52, 64); // e_ehsize
        write16(&mut eh, 54, 56); // e_phentsize
        write16(&mut eh, 56, phnum as u16);
        write16(&mut eh, 58, 64); // e_shentsize
        write16(&mut eh, 60, (shstrtab_index + 1) as u16); // e_shnum
        write16(&mut eh, 62, shstrtab_index as u16);
        file[0..64].copy_from_slice(&eh);

        // Program headers.
        let mut ph = Vec::new();
        let mut phdr = |ty: u32, flags: u32, off: u64, vaddr: u64, filesz: u64, memsz: u64, align: u64| {
            let mut p = [0u8; 56];
            write32(&mut p, 0, ty);
            write32(&mut p, 4, flags);
            write64(&mut p, 8, off);
            write64(&mut p, 16, vaddr);
            write64(&mut p, 24, vaddr);
            write64(&mut p, 32, filesz);
            write64(&mut p, 40, memsz);
            write64(&mut p, 48, align);
            ph.extend_from_slice(&p);
        };
        phdr(1, 4, 0, BASE_ADDR, header_end, header_end, PAGE_SIZE);
        if has_text {
            phdr(1, 5, text_file_off, text_vaddr, self.text_size, self.text_size, PAGE_SIZE);
        }
        if has_rodata {
            phdr(1, 4, rodata_file_off, rodata_vaddr, self.rodata_size, self.rodata_size, PAGE_SIZE);
        }
        if has_data {
            phdr(1, 6, data_file_off, data_vaddr, filesz_rw, memsz_rw, PAGE_SIZE);
        }
        if has_tls {
            phdr(7, 4, data_file_off, tdata_vaddr, tdata_size, self.tls_span, self.tls_align);
        }
        phdr(0x6474_e551, 6, 0, 0, 0, 0, 16);
        if ph.len() != phnum * 56 {
            return Err(err("internal: program header count mismatch"));
        }
        file[64..64 + ph.len()].copy_from_slice(&ph);

        // Pad to text offset and append loadable contents.
        pad_to(&mut file, text_file_off);
        if has_text {
            file.extend_from_slice(&text_buf);
        }
        pad_to(&mut file, rodata_file_off);
        if has_rodata {
            file.extend_from_slice(&ro_buf);
        }
        pad_to(&mut file, data_file_off);
        if tdata_size > 0 {
            file.extend_from_slice(&tdata_buf);
        }
        if has_data {
            pad_to_abs(&mut file, data_file_off + data_seg_data_off);
            if self.data_size > 0 {
                file.extend_from_slice(&data_buf);
            }
        }
        let data_file_end = file.len() as u64;
        // Non-alloc sections.
        let symtab_off = align_up(file.len() as u64, 8);
        pad_to(&mut file, symtab_off);
        file.extend_from_slice(&symtab);
        let strtab_off = file.len() as u64;
        file.extend_from_slice(&strtab);
        let shstrtab_off = file.len() as u64;
        file.extend_from_slice(&shstrtab);
        let shoff = align_up(file.len() as u64, 8);
        pad_to(&mut file, shoff);

        // Section headers.
        let mut sh = Vec::new();
        let mut section = |name_off: u32, ty: u32, flags: u64, addr: u64, off: u64, size: u64,
                           link: u32, info: u32, align: u64, entsize: u64| {
            let mut s = [0u8; 64];
            write32(&mut s, 0, name_off);
            write32(&mut s, 4, ty);
            write64(&mut s, 8, flags);
            write64(&mut s, 16, addr);
            write64(&mut s, 24, off);
            write64(&mut s, 32, size);
            write32(&mut s, 40, link);
            write32(&mut s, 44, info);
            write64(&mut s, 48, align);
            write64(&mut s, 56, entsize);
            sh.extend_from_slice(&s);
        };
        // 0: null
        section(0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        // 1: .text
        section(
            name_offsets[shtext_index],
            1,
            0x6,
            text_vaddr,
            if has_text { text_file_off } else { 0 },
            self.text_size,
            0,
            0,
            self.text_align(),
            0,
        );
        // 2: .rodata
        section(
            name_offsets[shro_index],
            1,
            0x2,
            rodata_vaddr,
            if has_rodata { rodata_file_off } else { 0 },
            self.rodata_size,
            0,
            0,
            self.rodata_align(),
            0,
        );
        // 3: .tdata
        section(
            name_offsets[shtdata_index],
            1,
            0x403,
            tdata_vaddr,
            if tdata_size > 0 { data_file_off } else { 0 },
            tdata_size,
            0,
            0,
            self.tls_align,
            0,
        );
        // 4: .tbss
        let tbss_addr = tdata_vaddr + align_up(tdata_size, self.tls_align);
        section(
            name_offsets[shtbss_index],
            SHT_NOBITS,
            0x403,
            tbss_addr,
            if has_data { data_file_off + filesz_rw } else { 0 },
            self.tbss_size,
            0,
            0,
            self.tls_align,
            0,
        );
        // 5: .data
        section(
            name_offsets[shdata_index],
            1,
            0x3,
            if self.data_size > 0 { data_base } else { 0 },
            if self.data_size > 0 { data_file_off + data_seg_data_off } else { 0 },
            self.data_size,
            0,
            0,
            self.data_align(),
            0,
        );
        // 6: .bss
        section(
            name_offsets[shbss_index],
            SHT_NOBITS,
            0x3,
            if self.bss_size > 0 { bss_vaddr } else { 0 },
            if self.bss_size > 0 { data_file_end } else { 0 },
            self.bss_size,
            0,
            0,
            self.bss_align(),
            0,
        );
        if !self.strip_all {
            section(
                name_offsets[symtab_index], SHT_SYMTAB, 0, 0, symtab_off, symtab.len() as u64,
                strtab_index as u32, first_global as u32, 8, 24,
            );
            section(
                name_offsets[strtab_index], SHT_STRTAB, 0, 0, strtab_off, strtab.len() as u64,
                0, 0, 1, 0,
            );
        }
        // .shstrtab is always last.
        section(
            name_offsets[shstrtab_index],
            SHT_STRTAB,
            0,
            0,
            shstrtab_off,
            shstrtab.len() as u64,
            0,
            0,
            1,
            0,
        );
        // Patch e_shoff.
        write64(&mut file, 40, shoff);
        file.extend_from_slice(&sh);

        let map_text = self.make_map();
        let _ = out_path;
        Ok((file, entry, map_text))
    }

    fn text_align(&self) -> u64 {
        self.max_align_class(Class::Text)
    }
    fn rodata_align(&self) -> u64 {
        self.max_align_class(Class::Rodata)
    }
    fn data_align(&self) -> u64 {
        self.max_align_class(Class::Data).max(8)
    }
    fn bss_align(&self) -> u64 {
        self.globals.values().fold(self.max_align_class(Class::Bss), |a, def| {
            match def.loc {
                DefLoc::Common { align, .. } => a.max(align),
                _ => a,
            }
        })
    }
    fn max_align_class(&self, class: Class) -> u64 {
        let mut a = 1u64;
        for o in &self.objects {
            for s in &o.secs {
                if s.class == Some(class) && s.has_loc {
                    a = a.max(s.align);
                }
            }
        }
        a
    }

    fn apply_relocations(
        &self,
        text: &mut [u8],
        ro: &mut [u8],
        data: &mut [u8],
        tdata: &mut [u8],
    ) -> Result<(), String> {
        for (oi, obj) in self.objects.iter().enumerate() {
            let mut relaxed_call = None;
            for (index, r) in obj.relocs.iter().enumerate() {
                if relaxed_call.take() == Some(index) { continue; }
                let sec = &obj.secs[r.target_sec];
                let Some(class) = sec.class else {
                    return Err(format!("{}: relocation in non-alloc section", obj.path));
                };
                let sec_addr = match class {
                    Class::Text => self.text_vaddr + sec.class_off,
                    Class::Rodata => self.rodata_vaddr + sec.class_off,
                    Class::Data => self.data_base + sec.class_off,
                    Class::Tdata => self.tdata_vaddr + sec.class_off,
                    Class::Bss | Class::Tbss => {
                        return Err(format!(
                            "{}: relocation in NOBITS section {}",
                            obj.path, sec.name
                        ))
                    }
                };
                let place_off = (sec.class_off + r.offset) as usize;
                let p = sec_addr + r.offset;
                let buf: &mut [u8] = match class {
                    Class::Text => text,
                    Class::Rodata => ro,
                    Class::Data => data,
                    Class::Tdata => tdata,
                    _ => unreachable!(),
                };
                if r.r_type == R_X86_64_TLSGD {
                    if !obj.relocs.get(index + 1).is_some_and(|call| {
                        call.target_sec == r.target_sec && call.offset == r.offset + 8
                            && call.r_type == R_X86_64_PLT32 && call.addend == -4
                            && r.addend == -4 && obj.syms[call.sym_idx].name == "__tls_get_addr"
                    }) {
                        return Err(format!("{}: unpaired TLSGD", obj.path));
                    }
                    relaxed_call = Some(index + 1);
                    // Cranelift's ELF TLS lowering emits the standard 16-byte
                    // general-dynamic sequence:
                    //   data16 lea sym@tlsgd(%rip),%rdi
                    //   data16 data16 rex.W call __tls_get_addr
                    // For the static Slopinux image relax it to local-exec:
                    //   mov %fs:0,%rax
                    //   lea tpoff(%rax),%rax
                    let sym_r = self.resolve_obj_symbol(oi, r.sym_idx)?;
                    let off = sym_r.tls_off.ok_or_else(|| {
                        format!("{}: TLSGD on non-TLS symbol", obj.path)
                    })?;
                    let tpoff = tls_offset_value(off, self.tls_span);
                    if place_off < 4 {
                        return Err(format!("{}: malformed TLSGD site", obj.path));
                    }
                    let seq = place_off - 4;
                    if seq + 16 > buf.len() {
                        return Err(format!("{}: TLSGD overflows section", obj.path));
                    }
                    let old = &buf[seq..seq + 16];
                    if old[0..4] != [0x66, 0x48, 0x8d, 0x3d]
                        || old[8..12] != [0x66, 0x66, 0x48, 0xe8]
                    {
                        return Err(format!("{}: unexpected TLSGD instruction bytes", obj.path));
                    }
                    let mut repl = [0u8; 16];
                    repl[0..9].copy_from_slice(&[0x64, 0x48, 0x8b, 0x04, 0x25, 0, 0, 0, 0]);
                    repl[9..12].copy_from_slice(&[0x48, 0x8d, 0x80]);
                    let disp = i32::try_from(tpoff).map_err(|_| err("TLSGD overflow"))?;
                    repl[12..16].copy_from_slice(&disp.to_le_bytes());
                    buf[seq..seq + 16].copy_from_slice(&repl);
                    continue;
                }
                if r.r_type == R_X86_64_PLT32 {
                    if let Some(sym_r) = obj.syms.get(r.sym_idx) {
                        if sym_r.name == "__tls_get_addr" {
                            return Err(format!("{}: unpaired __tls_get_addr", obj.path));
                        }
                    }
                }
                let is_got_tls = r.r_type == R_X86_64_GOTTPOFF;
                let sym = if matches!(
                    r.r_type,
                    R_X86_64_GOTPCREL
                        | R_X86_64_GOTPCRELX
                        | R_X86_64_REX_GOTPCRELX
                        | R_X86_64_GOTTPOFF
                ) {
                    let slot = self.got_slot_for(oi, r, is_got_tls)?;
                    let slot_addr = self.data_base + (slot as u64) * 8;
                    Resolved { addr: slot_addr, tls_off: None }
                } else {
                    self.resolve_obj_symbol(oi, r.sym_idx)?
                };
                let a = r.addend;
                match r.r_type {
                    R_X86_64_NONE => {}
                    R_X86_64_64 => {
                        let v = sym.addr.wrapping_add(a as u64);
                        write_at(buf, place_off, &v.to_le_bytes())?;
                    }
                    R_X86_64_PC64 => {
                        let v = sym.addr.wrapping_add(a as u64).wrapping_sub(p);
                        write_at(buf, place_off, &v.to_le_bytes())?;
                    }
                    R_X86_64_PC32 | R_X86_64_PLT32
                    | R_X86_64_GOTPCREL | R_X86_64_GOTPCRELX | R_X86_64_REX_GOTPCRELX
                    | R_X86_64_GOTTPOFF => {
                        let v = sym.addr.wrapping_add(a as u64).wrapping_sub(p);
                        let vi = v as i64;
                        if vi < i32::MIN as i64 || vi > i32::MAX as i64 {
                            return Err(format!(
                                "{}: PC32 relocation overflow for {:#x}",
                                obj.path, v
                            ));
                        }
                        write_at(buf, place_off, &(vi as i32).to_le_bytes())?;
                    }
                    R_X86_64_32 => {
                        let v = sym.addr.wrapping_add(a as u64);
                        if v > u32::MAX as u64 {
                            return Err(format!("{}: R_X86_64_32 overflow", obj.path));
                        }
                        write_at(buf, place_off, &(v as u32).to_le_bytes())?;
                    }
                    R_X86_64_32S => {
                        let v = sym.addr.wrapping_add(a as u64) as i64;
                        if v < i32::MIN as i64 || v > i32::MAX as i64 {
                            return Err(format!("{}: R_X86_64_32S overflow", obj.path));
                        }
                        write_at(buf, place_off, &(v as i32).to_le_bytes())?;
                    }
                    R_X86_64_16 => {
                        let v = sym.addr.wrapping_add(a as u64);
                        if v > u16::MAX as u64 {
                            return Err(format!("{}: R_X86_64_16 overflow", obj.path));
                        }
                        write_at(buf, place_off, &(v as u16).to_le_bytes())?;
                    }
                    R_X86_64_8 => {
                        let v = sym.addr.wrapping_add(a as u64);
                        if v > u8::MAX as u64 {
                            return Err(format!("{}: R_X86_64_8 overflow", obj.path));
                        }
                        write_at(buf, place_off, &[v as u8])?;
                    }
                    R_X86_64_PC16 => {
                        let v = sym.addr.wrapping_add(a as u64).wrapping_sub(p) as i64;
                        if v < i16::MIN as i64 || v > i16::MAX as i64 {
                            return Err(format!("{}: R_X86_64_PC16 overflow", obj.path));
                        }
                        write_at(buf, place_off, &(v as i16).to_le_bytes())?;
                    }
                    R_X86_64_PC8 => {
                        let v = sym.addr.wrapping_add(a as u64).wrapping_sub(p) as i64;
                        if v < i8::MIN as i64 || v > i8::MAX as i64 {
                            return Err(format!("{}: R_X86_64_PC8 overflow", obj.path));
                        }
                        write_at(buf, place_off, &[v as i8 as u8])?;
                    }
                    R_X86_64_TPOFF32 => {
                        let off = sym.tls_off.ok_or_else(|| {
                            format!("{}: TPOFF32 on non-TLS symbol", obj.path)
                        })?;
                        let v = tls_offset_value(off, self.tls_span).wrapping_add(a);
                        let vi = v as i64;
                        if vi < i32::MIN as i64 || vi > i32::MAX as i64 {
                            return Err(format!("{}: TPOFF32 overflow", obj.path));
                        }
                        write_at(buf, place_off, &(vi as i32).to_le_bytes())?;
                    }
                    R_X86_64_TPOFF64 => {
                        let off = sym.tls_off.ok_or_else(|| {
                            format!("{}: TPOFF64 on non-TLS symbol", obj.path)
                        })?;
                        let v = tls_offset_value(off, self.tls_span).wrapping_add(a);
                        write_at(buf, place_off, &v.to_le_bytes())?;
                    }
                    R_X86_64_DTPOFF32 => {
                        let off = sym.tls_off.ok_or_else(|| {
                            format!("{}: DTPOFF32 on non-TLS symbol", obj.path)
                        })?;
                        let v = off as i64 + a;
                        if v < i32::MIN as i64 || v > i32::MAX as i64 {
                            return Err(format!("{}: DTPOFF32 overflow", obj.path));
                        }
                        write_at(buf, place_off, &(v as i32).to_le_bytes())?;
                    }
                    R_X86_64_DTPOFF64 => {
                        let off = sym.tls_off.ok_or_else(|| {
                            format!("{}: DTPOFF64 on non-TLS symbol", obj.path)
                        })?;
                        let v = off.wrapping_add(a as u64);
                        write_at(buf, place_off, &v.to_le_bytes())?;
                    }
                    other => {
                        return Err(format!(
                            "{}: unsupported relocation type {other}",
                            obj.path
                        ))
                    }
                }
            }
        }
        Ok(())
    }

    fn build_symtab(&self) -> Result<(Vec<u8>, Vec<u8>, usize), String> {
        struct SEntry {
            name: String,
            value: u64,
            size: u64,
            info: u8,
            other: u8,
            shndx: u16,
        }
        let mut locals = Vec::new();
        let mut globals = Vec::new();
        for oi in 0..self.objects.len() {
            let obj = &self.objects[oi];
            for (si, sym) in obj.syms.iter().enumerate() {
                if sym.binding() != STB_LOCAL {
                    continue;
                }
                if sym.name.is_empty() || sym.kind() == STT_SECTION {
                    continue;
                }
                if sym.shndx == SHN_UNDEF {
                    continue;
                }
                if sym.shndx == SHN_ABS {
                    locals.push(SEntry {
                        name: sym.name.clone(),
                        value: sym.value,
                        size: sym.size,
                        info: sym.info,
                        other: sym.other,
                        shndx: SHN_ABS,
                    });
                    continue;
                }
                if let Some(sec_idx) = sym.sec {
                    let s = &obj.secs[sec_idx];
                    let Some(c) = s.class else { continue };
                    let (value, shndx) = if s.flags & SHF_TLS != 0 || sym.kind() == STT_TLS {
                        (s.tls_off + sym.value, c.section_index())
                    } else {
                        (self.sec_vaddr(s) + sym.value, c.section_index())
                    };
                    locals.push(SEntry {
                        name: sym.name.clone(),
                        value,
                        size: sym.size,
                        info: sym.info,
                        other: sym.other,
                        shndx,
                    });
                }
                let _ = si;
            }
        }
        let mut names: Vec<&String> = self.globals.keys().collect();
        names.sort();
        for name in names {
            let def = &self.globals[name];
            let (value, shndx) = match &def.loc {
                DefLoc::Abs(v) => (*v, SHN_ABS),
                DefLoc::Common { offset, .. } => (self.bss_vaddr + *offset, 6),
                DefLoc::Sec { obj, sec, value } => {
                    let s = &self.objects[*obj].secs[*sec];
                    let Some(c) = s.class else { continue };
                    if s.flags & SHF_TLS != 0 || def.kind == STT_TLS {
                        (s.tls_off + *value, c.section_index())
                    } else {
                        (self.sec_vaddr(s) + *value, c.section_index())
                    }
                }
            };
            let info = (def.binding << 4) | (def.kind & 0xf);
            globals.push(SEntry {
                name: name.clone(),
                value,
                size: def.size,
                info,
                other: 0,
                shndx,
            });
        }
        let mut strtab = vec![0u8];
        let mut symtab = vec![0u8; 24];
        let push = |e: &SEntry, strtab: &mut Vec<u8>, symtab: &mut Vec<u8>| {
            let name_off = strtab.len() as u32;
            strtab.extend_from_slice(e.name.as_bytes());
            strtab.push(0);
            let mut ent = [0u8; 24];
            write32(&mut ent, 0, name_off);
            ent[4] = e.info;
            ent[5] = e.other;
            write16(&mut ent, 6, e.shndx);
            write64(&mut ent, 8, e.value);
            write64(&mut ent, 16, e.size);
            symtab.extend_from_slice(&ent);
        };
        for e in &locals {
            push(e, &mut strtab, &mut symtab);
        }
        let first_global = symtab.len() / 24;
        for e in &globals {
            push(e, &mut strtab, &mut symtab);
        }
        Ok((symtab, strtab, first_global))
    }

    fn make_map(&self) -> String {
        let mut s = String::new();
        for o in &self.objects {
            s.push_str(&format!("LOAD {}\n", o.path));
        }
        s
    }
}

fn tls_offset_value(off: u64, span: u64) -> i64 {
    (off as i64).wrapping_sub(span as i64)
}

fn copy_sec(dst: &mut [u8], off: u64, data: &[u8], name: &str) -> Result<(), String> {
    let start = off as usize;
    let end = start.checked_add(data.len()).ok_or_else(|| err("section offset overflow"))?;
    if end > dst.len() {
        return Err(format!("section {name} overflows output buffer"));
    }
    dst[start..end].copy_from_slice(data);
    Ok(())
}

fn write_at(buf: &mut [u8], off: usize, data: &[u8]) -> Result<(), String> {
    let end = off.checked_add(data.len()).ok_or_else(|| err("relocation offset overflow"))?;
    if end > buf.len() {
        return Err(err("relocation outside output section"));
    }
    buf[off..end].copy_from_slice(data);
    Ok(())
}

fn pad_to(file: &mut Vec<u8>, off: u64) {
    let off = off as usize;
    if file.len() < off {
        file.resize(off, 0);
    }
}

fn pad_to_abs(file: &mut Vec<u8>, off: u64) {
    pad_to(file, off);
}

fn write16(b: &mut [u8], off: usize, v: u16) {
    b[off..off + 2].copy_from_slice(&v.to_le_bytes());
}
fn write32(b: &mut [u8], off: usize, v: u32) {
    b[off..off + 4].copy_from_slice(&v.to_le_bytes());
}
fn write64(b: &mut [u8], off: usize, v: u64) {
    b[off..off + 8].copy_from_slice(&v.to_le_bytes());
}
