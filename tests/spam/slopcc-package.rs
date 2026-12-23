//! The slopcc packages from the starting package to a running program (Stage 8 #14n,
//! D-219): the second suite of spam-build-selftest, which runs it when the image holds
//! what `make slopcc-packages` made, in /fixtures/packages (trees for `spam package`)
//! and /fixtures/recipes (for `spam build`). The user 1000 signs the starting package
//! slopcc-bootstrap with a test key and publishes it in a repository of their own;
//! `spam build` builds slopcc from source in the sandbox with it; slopcc is published in
//! the same repository; a second recipe builds slophello with it, which is installed and
//! run. Both results must be the prepared trees byte for byte, which hold stage 2 of the
//! ordinary build and the slopcc build's slophello. The tools of the published starting
//! package end with one zero byte more than stage 2's, so a recipe that hands them on
//! instead of compiling cannot pass; a recipe that does so is built too, to show it.
//! Then slopcc is installed and its `cc` builds and runs a program (slopcc-001). Last, the
//! C library is in a package of its own, on which a newer slopcc depends (D-261).
use super::*;

const PACKAGES: &str = "/fixtures/packages";
const TOOLS: [&str; 4] = ["slopcc", "slopas", "slopld", "sloparc"];
/// The final banner of this suite, which run-test-slopcc-package requires.
pub const SUITE: &str = "slopcc-package-selftest";
/// What the owners require to be stage 2's, byte for byte (D-219).
const REQUIRED: [&str; 6] = ["bin/slopcc", "bin/slopas", "bin/slopld", "bin/sloparc", "lib/libsloplibc.a", "lib/start.o"];
const OUT: &str = "/home/guest/out";
const RECIPES: &str = "/fixtures/recipes";
/// A build script that hands on the starting package's tools and compiles nothing.
const COPIED: &str = "# slopsh-version: 1
set -eu
mkdir -p \"$DESTDIR/bin\"
for tool in slopcc slopas slopld sloparc; do
    cp \"/deps/slopcc-bootstrap/bin/$tool\" \"$DESTDIR/bin/$tool\"
    chmod 755 \"$DESTDIR/bin/$tool\"
done
";
const HELLO_C: &str = "#include <stdio.h>\n\nint main(void)\n{\n    printf(\"hello, %s\\n\", \"cc\");\n    return 0;\n}\n";
const BANNER: &str = "Slopinux slophello: boot ok\n";

pub fn wanted() -> bool {
    lstat(PACKAGES).is_some()
}

/// Every entry below `root`: its path, type and permissions, and a file's content.
fn tree(root: &str) -> Vec<(String, u32, Vec<u8>)> {
    let mut entries = Vec::new();
    let mut todo = Vec::from([String::new()]);
    while let Some(dir) = todo.pop() {
        for name in children(&format!("{}/{}", root, dir)) {
            let path = if dir.is_empty() { name } else { format!("{}/{}", dir, name) };
            let full = format!("{}/{}", root, path);
            let mode = lstat(&full).map_or(0, |s| s.st_mode);
            let content = if mode & ffi::S_IFMT == ffi::S_IFREG { read_file(&full).unwrap_or_default() } else { Vec::new() };
            if mode & ffi::S_IFMT == ffi::S_IFDIR {
                todo.push(path.clone());
            }
            entries.push((path, mode, content));
        }
    }
    entries.sort();
    entries
}

/// The paths that are not the same (type, permissions, content) below both roots.
fn differences(a: &str, b: &str) -> Vec<String> {
    let (a, b) = (tree(a), tree(b));
    let mut paths: Vec<String> = a.iter().filter(|e| b.binary_search(e).is_err())
        .chain(b.iter().filter(|e| a.binary_search(e).is_err())).map(|e| e.0.clone()).collect();
    paths.sort();
    paths.dedup();
    paths
}

fn same(c: &mut Checks, built: &str, prepared: &str, files: &[&str], label: &str) {
    let found = tree(prepared);
    c.check(files.iter().all(|f| found.iter().any(|e| e.0 == *f && !e.2.is_empty())),
            &format!("{}: the prepared tree holds every file to compare", label));
    let different = differences(built, prepared);
    c.check(different.is_empty(), &format!("{}: byte for byte the ordinary build's ({} entries)", label, found.len()));
    for path in different {
        let _ = errln!("spam-build-selftest: {}: {} differs", label, path);
    }
}

/// Copies a prepared tree for `spam package`, which takes only the user's own files.
fn copy_tree(from: &str, to: &str) -> Result<(), String> {
    mkdir(to, 0o700, USER)?;
    for (path, mode, content) in tree(from) {
        let target = format!("{}/{}", to, path);
        if mode & ffi::S_IFMT == ffi::S_IFDIR {
            mkdir(&target, mode & 0o777, USER)?;
        } else {
            write_file(&target, &content, mode & 0o777, USER)?;
        }
    }
    Ok(())
}

/// One zero byte after the end of each tool of the starting package in `package`: an ELF
/// loader does not read it, and the tools are no longer stage 2's byte for byte.
fn mark_tools(package: &str) -> Result<(), String> {
    for tool in TOOLS {
        let path = format!("{}/payload/bin/{}", package, tool);
        let mut content = read_file(&path).ok_or_else(|| format!("read {}", path))?;
        content.push(0);
        write_file(&path, &content, 0o755, USER)?;
    }
    Ok(())
}

/// The comparison must be able to see a compiler that was not compiled: the `slopcc`
/// recipe with `COPIED` as its script builds, and no tool in its package is stage 2's.
fn copied_tools(c: &mut Checks) -> Result<(), String> {
    let recipe = format!("{}/copied", RECIPES);
    copy_tree(&format!("{}/slopcc", RECIPES), &recipe)?;
    let toml = format!("{}/package.toml", recipe);
    let metadata = String::from_utf8(read_file(&toml).unwrap_or_default()).map_err(|_| "package.toml")?;
    write_file(&toml, metadata.replace("name = \"slopcc\"", "name = \"copied\"").as_bytes(), 0o644, USER)?;
    write_file(&format!("{}/build.sh", recipe), COPIED.as_bytes(), 0o644, USER)?;
    let r = build(c, "copied", &[]);
    expect(c, &r, 0, "build dependency: slopcc-bootstrap@0.1.0", "a recipe that copies the starting package's tools builds");
    let archive = read_file("/home/guest/out/copied-0.1.1-x86_64.slpkg").unwrap_or_default();
    let package = spam::package::inspect(&archive).map_err(|e| e.text())?;
    for tool in TOOLS {
        let path = format!("bin/{}", tool);
        let stage2 = read_file(&format!("{}/slopcc/payload/{}", PACKAGES, path)).unwrap_or_default();
        c.check(package.entries().iter().any(|e| e.path == path && matches!(&e.content, spam::package::Content::File(f) if *f != stage2)),
                &format!("the copied {} is not taken for a built one", tool));
    }
    Ok(())
}

/// The unpacked content of a package archive in the user's store.
fn stored(archive: &str) -> String {
    let digest = spam::package::sha256(&read_file(archive).unwrap_or_default());
    format!("{}/store/{}/root", STATE, spam::database::hex(&digest))
}

fn build(c: &mut Checks, name: &str, more: &[&str]) -> Run {
    let recipe = format!("{}/{}", RECIPES, name);
    let mut args = Vec::from(["build", &recipe, "--sign-key", KEY, "--output", OUT]);
    args.extend(more);
    let start = now_ms();
    let r = spam(Some(USER), &args);
    let _ = outln!("spam-build-selftest: spam build {} took {} ms", name, now_ms() - start);
    c.check(!r.err.contains(KEY_HEX) && !r.out.contains(KEY_HEX), &format!("{}: no signing key in the output", name));
    no_build_left(c, name);
    r
}

/// The installed package's `cc` (slopcc-001): a C program built with one command through
/// the profile's link, the same file as with slopcc and slopld and their explicit paths.
fn installed_cc(c: &mut Checks) -> Result<(), String> {
    expect(c, &spam(Some(USER), &["install", "slopcc", "--yes"]), 0, "", "the slopcc package is installed");
    let tree = format!("{}/profiles/default/current/tree", STATE);
    let file = |name: &str| format!("{}/hello-cc/{}", HOME, name);
    mkdir(&format!("{}/hello-cc", HOME), 0o700, USER)?;
    write_file(&file("hello.c"), HELLO_C.as_bytes(), 0o644, USER)?;
    let (source, object, one, two) = (file("hello.c"), file("hello.o"), file("one"), file("two"));
    let r = run(Some(USER), &format!("{}/bin/cc", tree), &["-o", &one, &source]);
    c.check(r.status == 0 && r.out.is_empty() && r.err.is_empty(), "the installed cc builds hello.c");
    if r.status != 0 {
        let _ = errln!("spam-build-selftest: cc: status {} {}", r.status, r.err);
    }
    let r = run(Some(USER), &one, &[]);
    c.check(r.status == 0 && r.out == "hello, cc\n" && r.err.is_empty(), "the program cc built runs");
    let mut names = children(&format!("{}/hello-cc", HOME));
    names.sort();
    c.check(names == ["hello.c", "one"], "cc leaves nothing but its output");
    let r = run(Some(USER), &format!("{}/bin/slopcc", tree), &["-c", &format!("-I{}/include", tree), "-o", &object, &source]);
    c.check(r.status == 0, "the installed slopcc compiles hello.c");
    let r = run(Some(USER), &format!("{}/bin/slopld", tree), &["-static", "-o", &two, &object,
                &format!("{}/lib/start.o", tree), &format!("{}/lib/libsloplibc.a", tree)]);
    c.check(r.status == 0, "the installed slopld links it");
    let (a, b) = (read_file(&one).unwrap_or_default(), read_file(&two).unwrap_or_default());
    c.check(!a.is_empty() && a == b, "cc's program is byte for byte that of the two commands");
    Ok(())
}

/// A package.toml without a recipe.
fn manifest(name: &str, version: &str, runtime: &str) -> String {
    format!("[package]\nname = \"{}\"\nversion = \"{}\"\ndescription = \"a test\"\nlicense = \"MIT\"\nmaintainer = \"tests\"\narchitecture = [\"x86_64\"]\n\n[dependencies]\nruntime = [{}]\nbuild = []\noptional = []\n", name, version, runtime)
}

/// The files of the prepared slopcc package as two packages, as D-261 plans it: sloplibc has
/// lib/ and include/, and slopcc 0.2.0 has bin/ and needs sloplibc. `cc` of the unchanged
/// slopcc finds the library in the sandbox and in a profile, and a user can go back.
fn split_library(c: &mut Checks, digest: &str) -> Result<(), String> {
    for (name, version, runtime) in [("sloplibc", "0.1.0", ""), ("slopcc", "0.2.0", "\"sloplibc\"")] {
        let own = format!("{}/split-{}", HOME, name);
        mkdir(&own, 0o700, USER)?;
        mkdir(&format!("{}/payload", own), 0o755, USER)?;
        write_file(&format!("{}/package.toml", own), manifest(name, version, runtime).as_bytes(), 0o644, USER)?;
        for (path, mode, content) in tree(&format!("{}/slopcc/payload", PACKAGES)) {
            let target = format!("{}/payload/{}", own, path);
            if (path == "bin" || path.starts_with("bin/")) != (name == "slopcc") {
                continue;
            }
            if mode & ffi::S_IFMT == ffi::S_IFDIR {
                mkdir(&target, mode & 0o777, USER)?;
            } else {
                write_file(&target, &content, mode & 0o777, USER)?;
            }
        }
        let r = spam(Some(USER), &["package", &own, "--sign-key", KEY, "--output", "/home/guest/signed"]);
        expect(c, &r, 0, &format!("{}-{}-x86_64.slpkg", name, version), &format!("split: {} is packaged", name));
    }
    publish(c, digest, &["/home/guest/signed/sloplibc-0.1.0-x86_64.slpkg"], "split: sloplibc is published");
    expect(c, &spam(Some(USER), &["update"]), 0, "", "split: the client sees sloplibc");
    expect(c, &spam(Some(USER), &["install", "sloplibc", "--yes"]), 1, "file conflict at include/",
           "split: sloplibc is refused beside a slopcc that has the same files");
    publish(c, digest, &["/home/guest/signed/slopcc-0.2.0-x86_64.slpkg"], "split: slopcc without the library is published");
    expect(c, &spam(Some(USER), &["update"]), 0, "", "split: the client sees the new slopcc");

    // slophello with cc, which has the library only as another package in /deps.
    let recipe = format!("{}/withcc", RECIPES);
    copy_tree(&format!("{}/slophello", RECIPES), &recipe)?;
    write_file(&format!("{}/build.sh", recipe),
               b"# slopsh-version: 1\nset -eu\ncd /build/src/slophello-0.1.0\nmkdir -p \"$DESTDIR/bin\"\n/deps/slopcc/bin/cc -o \"$DESTDIR/bin/slophello\" slophello.c\n",
               0o644, USER)?;
    mkdir("/home/guest/split-out", 0o700, USER)?;
    let r = spam(Some(USER), &["build", &recipe, "--sign-key", KEY, "--output", "/home/guest/split-out"]);
    expect(c, &r, 0, "build dependency: slopcc@0.2.0 from repository main at /deps/slopcc", "split: a recipe builds with cc");
    c.check(r.out.contains("build dependency: sloplibc@0.1.0 from repository main at /deps/sloplibc"),
            "split: the build sees sloplibc, which only slopcc names");
    let archive = read_file("/home/guest/split-out/slophello-0.1.0-x86_64.slpkg").unwrap_or_default();
    let package = spam::package::inspect(&archive).map_err(|e| e.text())?;
    let wanted = read_file(&format!("{}/slophello/payload/bin/slophello", PACKAGES)).unwrap_or_default();
    c.check(package.entries().iter().any(|e| e.path == "bin/slophello" && matches!(&e.content, spam::package::Content::File(f) if *f == wanted)),
            "split: cc in the sandbox gives the slophello of the two commands");
    // The recipe of sloplibc cannot use such a slopcc, only the starting package. Without
    // the version SPAM would take the older slopcc, as long as the repository has it.
    let toml = format!("{}/package.toml", recipe);
    let metadata = String::from_utf8(read_file(&toml).unwrap_or_default()).map_err(|_| "package.toml")?;
    write_file(&toml, metadata.replace("name = \"slophello\"", "name = \"sloplibc\"")
               .replace("[\"slopcc\"]", "[\"slopcc@>=0.2.0\"]").as_bytes(), 0o644, USER)?;
    let r = build(c, "withcc", &[]);
    expect(c, &r, 1, "slopcc@0.2.0 requires sloplibc, the package this recipe builds",
           "split: a build of sloplibc is never given a slopcc that needs it");

    // The user's update from the old layout, and back.
    let cc = format!("{}/profiles/default/current/tree/bin/cc", STATE);
    let (source, output) = (format!("{}/hello-cc/hello.c", HOME), format!("{}/hello-cc/split", HOME));
    let one = read_file(&format!("{}/hello-cc/one", HOME)).unwrap_or_default();
    for (command, listed) in [(["upgrade", "slopcc", "--yes"], true), (["rollback", "--json", "--yes"], false)] {
        expect(c, &spam(Some(USER), &command), 0, "", &format!("split: {}", command[0]));
        let r = spam(Some(USER), &["list"]);
        c.check(r.out.contains("sloplibc 0.1.0") == listed && r.out.contains(if listed { "slopcc 0.2.0" } else { "slopcc 0.1.1" }),
                &format!("split: {} changes both packages together", command[0]));
        let r = run(Some(USER), &cc, &["-o", &output, &source]);
        c.check(r.status == 0 && r.err.is_empty() && !one.is_empty() && read_file(&output).as_deref() == Some(&one[..]),
                &format!("split: after {} cc gives the same program", command[0]));
    }
    expect(c, &spam(Some(USER), &["check"]), 0, "", "split: spam check passes");
    Ok(())
}

pub fn checks(c: &mut Checks) -> Result<(), String> {
    let system = children("/bin");
    c.check(!system.is_empty() && TOOLS.iter().all(|t| !system.iter().any(|n| n == t)), "the base system has no compiler");
    mkdir(OUT, 0o700, USER)?;
    mkdir("/home/guest/signed", 0o700, USER)?;

    // The three prepared trees are what `spam package` takes; the starting package, its
    // tools marked, and, for the comparison below, the content the two builds must have.
    let mut public = String::new();
    for (name, version) in [("slopcc-bootstrap", "0.1.0"), ("slopcc", "0.1.1"), ("slophello", "0.1.0")] {
        let own = format!("{}/{}", HOME, name);
        copy_tree(&format!("{}/{}", PACKAGES, name), &own)?;
        if name == "slopcc-bootstrap" {
            mark_tools(&own)?;
        }
        let r = spam(Some(USER), &["package", &own, "--sign-key", KEY, "--output", "/home/guest/signed", "--json"]);
        expect(c, &r, 0, &format!("{}-{}-x86_64.slpkg", name, version), &format!("spam package signs the prepared tree of {}", name));
        public = json_field(&r.out, "public_key").ok_or("public key")?;
    }
    write_file("/home/guest/packages.pub", format!("{}\n", public).as_bytes(), 0o644, USER)?;

    let digest = create_repository(c, "repository")?;
    publish(c, &digest, &["/home/guest/signed/slopcc-bootstrap-0.1.0-x86_64.slpkg"], "the starting package is published and signed");
    expect(c, &spam(Some(USER), &["repo", "add", "main", REPOSITORY, "--root-sha256", &digest]), 0, "", "the repository is added");
    let r = build(c, "slophello", &[]);
    expect(c, &r, 1, "requires slopcc@", "slophello cannot be built before slopcc is in the repository");

    copied_tools(c)?;

    // slopcc from source, with the starting package's tools only.
    let r = build(c, "slopcc", &[]);
    expect(c, &r, 0, "build dependency: slopcc-bootstrap@0.1.0 from repository main at /deps/slopcc-bootstrap",
           "slopcc builds from source with the starting package");
    for what in ["libsloplibc.a", "slopcc", "slopas", "slopld", "sloparc", "cc"] {
        c.check(r.err.contains(&format!("built {}\n", what)), &format!("the sandbox built {}", what));
    }
    publish(c, &digest, &["/home/guest/out/slopcc-0.1.1-x86_64.slpkg"], "the built slopcc is published in the same repository");
    expect(c, &spam(Some(USER), &["update"]), 0, "", "the repository's new metadata is fetched");

    // A C program of Slopinux with that package, installed and run.
    let r = build(c, "slophello", &["--install"]);
    expect(c, &r, 0, "build dependency: slopcc@0.1.1 from repository main at /deps/slopcc", "slophello builds with the slopcc package");
    c.check(!r.out.contains("slopcc-bootstrap"), "the second build does not see the starting package");
    let slopcc = stored("/home/guest/out/slopcc-0.1.1-x86_64.slpkg");
    let prepared = format!("{}/slopcc/payload", PACKAGES);
    same(c, &slopcc, &prepared, &REQUIRED, "slopcc");
    same(c, &stored("/home/guest/out/slophello-0.1.0-x86_64.slpkg"), &format!("{}/slophello/payload", PACKAGES), &["bin/slophello"], "slophello");
    let program = format!("{}/profiles/default/current/tree/bin/slophello", STATE);
    let r = run(Some(USER), &program, &[]);
    c.check(r.status == 0 && r.out == BANNER && r.err.is_empty(), "the installed slophello runs");
    let r = run(Some(USER), &program, &["--fail"]);
    c.check(r.status == 1 && r.out == BANNER, "the installed slophello returns its failure status");
    let r = spam(Some(USER), &["list"]);
    c.check(r.status == 0 && r.out.contains("slophello 0.1.0") && !r.out.contains("slopcc"), "no compiler is in the profile");
    expect(c, &spam(Some(USER), &["check"]), 0, "", "spam check passes");

    installed_cc(c)?;
    split_library(c, &digest)?;

    // The comparison must be able to fail: one changed byte in each required file.
    for file in REQUIRED {
        let path = format!("{}/slopcc/payload/{}", HOME, file);
        let mode = lstat(&path).map_or(0, |s| s.st_mode & 0o777);
        let content = read_file(&path).unwrap_or_default();
        let mut changed = content.clone();
        if let Some(last) = changed.last_mut() {
            *last ^= 1;
        }
        write_file(&path, &changed, mode, USER)?;
        c.check(differences(&slopcc, &format!("{}/slopcc/payload", HOME)) == [file], &format!("a changed byte in {} is found", file));
        write_file(&path, &content, mode, USER)?;
    }
    Ok(())
}
