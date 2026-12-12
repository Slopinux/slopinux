//! Host name tables (RFC 9525, owners' answer 1): parsing the reference identifier and
//! matching presented subjectAltName entries.

use alloc::vec::Vec;

use sloptls::error::ErrorKind;
use sloptls::host::{dns_matches, matches, ServerName};
use sloptls::limits::{MAX_HOST_NAME, MAX_LABEL};

use crate::support::{cat, tlv, Tally};

fn dns(text: &[u8]) -> Option<Vec<u8>> {
    match ServerName::parse(text) {
        Ok(ServerName::Dns(d)) => Some(Vec::from(d.as_bytes())),
        _ => None,
    }
}

fn v4(text: &[u8]) -> Option<[u8; 4]> {
    match ServerName::parse(text) {
        Ok(ServerName::Ipv4(a)) => Some(a),
        _ => None,
    }
}

fn v6(text: &[u8]) -> Option<[u8; 16]> {
    match ServerName::parse(text) {
        Ok(ServerName::Ipv6(a)) => Some(a),
        _ => None,
    }
}

fn invalid(text: &[u8]) -> bool {
    ServerName::parse(text) == Err(ErrorKind::InvalidHostName)
}

fn v6_of(groups: [u16; 8]) -> [u8; 16] {
    let mut out = [0u8; 16];
    for (i, g) in groups.iter().enumerate() {
        out[2 * i..2 * i + 2].copy_from_slice(&g.to_be_bytes());
    }
    out
}

pub fn run(t: &mut Tally) {
    // ---- reference identifiers: DNS names
    t.eq(dns(b"www.Example.TEST"), Some(Vec::from(&b"www.example.test"[..])), "lower-cased");
    t.eq(dns(b"localhost"), Some(Vec::from(&b"localhost"[..])), "single label");
    t.eq(dns(b"xn--bcher-kva.example"), Some(Vec::from(&b"xn--bcher-kva.example"[..])), "A-label");
    t.eq(dns(b"a-b.c0.example"), Some(Vec::from(&b"a-b.c0.example"[..])), "hyphen and digits");
    t.eq(dns(b"1e100.net"), Some(Vec::from(&b"1e100.net"[..])), "leading digit label");
    for bad in [
        &b""[..], b".", b"example.com.", b".example.com", b"a..b", b"-a.example", b"a-.example",
        b"a_b.example", b"a b.example", b"a\0b.example", b"b\xc3\xbccher.example", b"*.example",
        b"exa%mple.com", b"example.com/", b"user@example.com", b"[example.com]",
    ] {
        t.check(invalid(bad), &alloc::format!("invalid DNS host {:?}", core::str::from_utf8(bad)));
    }
    let label63 = [b'a'; MAX_LABEL];
    let label64 = [b'a'; MAX_LABEL + 1];
    t.check(dns(&cat(&[&label63, b".example"])).is_some(), "63-byte label");
    t.check(invalid(&cat(&[&label64, b".example"])), "64-byte label");
    let mut long = Vec::new();
    while long.len() + 64 <= MAX_HOST_NAME {
        long.extend_from_slice(&[b'b'; 63]);
        long.push(b'.');
    }
    let fill = MAX_HOST_NAME - long.len();
    long.extend_from_slice(&alloc::vec![b'c'; fill]);
    t.eq(long.len(), MAX_HOST_NAME, "built 253-byte name");
    t.check(dns(&long).is_some(), "253-byte host name");
    long.push(b'c');
    t.check(invalid(&long), "254-byte host name");

    // ---- IPv4 (dotted decimal only)
    t.eq(v4(b"192.0.2.1"), Some([192, 0, 2, 1]), "IPv4");
    t.eq(v4(b"0.0.0.0"), Some([0, 0, 0, 0]), "IPv4 zeros");
    t.eq(v4(b"255.255.255.255"), Some([255; 4]), "IPv4 max");
    for bad in [&b"256.1.1.1"[..], b"01.2.3.4", b"1.2.3", b"1.2.3.4.5", b"1.2.3.", b"1..2.3",
                b"1.2.3.4 ", b"0x7f.0.0.1", b"1.2.3.0004", b"example.123", b"123", b"1.2.3.-4"] {
        t.check(invalid(bad), &alloc::format!("invalid IPv4 host {:?}", core::str::from_utf8(bad)));
    }

    // ---- IPv6 (RFC 4291 2.2 text forms)
    t.eq(v6(b"::1"), Some(v6_of([0, 0, 0, 0, 0, 0, 0, 1])), "::1");
    t.eq(v6(b"[::1]"), Some(v6_of([0, 0, 0, 0, 0, 0, 0, 1])), "[::1]");
    t.eq(v6(b"::"), Some([0; 16]), "::");
    t.eq(v6(b"1::"), Some(v6_of([1, 0, 0, 0, 0, 0, 0, 0])), "1::");
    t.eq(v6(b"2001:DB8::a:1"), Some(v6_of([0x2001, 0xdb8, 0, 0, 0, 0, 0xa, 1])), "upper case hex");
    t.eq(v6(b"1:2:3:4:5:6:7:8"), Some(v6_of([1, 2, 3, 4, 5, 6, 7, 8])), "eight groups");
    t.eq(v6(b"1::8"), Some(v6_of([1, 0, 0, 0, 0, 0, 0, 8])), "1::8");
    t.eq(v6(b"1:2:3::5:6:7:8"), Some(v6_of([1, 2, 3, 0, 5, 6, 7, 8])), ":: for one group");
    t.eq(v6(b"::ffff:192.0.2.1"), Some(v6_of([0, 0, 0, 0, 0, 0xffff, 0xc000, 0x0201])), "IPv4-mapped");
    t.eq(v6(b"1:2:3:4:5:6:1.2.3.4"), Some(v6_of([1, 2, 3, 4, 5, 6, 0x0102, 0x0304])), "dotted tail");
    t.eq(v6(b"0000:0000:0000:0000:0000:0000:0000:0001"), Some(v6_of([0, 0, 0, 0, 0, 0, 0, 1])), "full form");
    for bad in [
        &b"1:2:3:4:5:6:7:8:9"[..], b"1:2:3:4:5:6:7", b"1:2:3:4:5:6:7::8", b"1::2::3", b":::",
        b":1:2:3:4:5:6:7", b"1:2:3:4:5:6:7:", b"12345::", b"g::1", b"fe80::1%eth0",
        b"1.2.3.4::", b"::1.2.3.4.5", b"::1.2.3", b"1:2:3:4:5:6:7:1.2.3.4", b"[::1", b"::1]",
        b"[]", b"[1.2.3.4]", b"::ffff:01.2.3.4", b"1::2:", b":",
    ] {
        t.check(invalid(bad), &alloc::format!("invalid IPv6 host {:?}", core::str::from_utf8(bad)));
    }

    // ---- presented dNSName entries (lower-case reference)
    let rows: &[(&[u8], &[u8], bool)] = &[
        (b"www.example.test", b"www.example.test", true),
        (b"WWW.EXAMPLE.TEST", b"www.example.test", true),
        (b"www.example.test", b"example.test", false),
        (b"example.test", b"www.example.test", false),
        (b"*.example.test", b"www.example.test", true),
        (b"*.EXAMPLE.test", b"a.example.test", true),
        (b"*.example.test", b"example.test", false),
        (b"*.example.test", b"a.b.example.test", false),
        (b"*.example.test", b"xn--bcher-kva.example.test", true),
        (b"*.xn--bcher-kva.example", b"a.xn--bcher-kva.example", true),
        (b"a.*.example.test", b"a.b.example.test", false),
        (b"*a.example.test", b"ba.example.test", false),
        (b"a*.example.test", b"ab.example.test", false),
        (b"a*b.example.test", b"axb.example.test", false),
        (b"*.*.example.test", b"a.b.example.test", false),
        (b"**.example.test", b"a.example.test", false),
        (b"*", b"localhost", false),
        (b"*.test", b"example.test", false),
        (b"*.", b"a.", false),
        (b"*.example.test.", b"a.example.test", false),
        (b"www.example.test.", b"www.example.test", false),
        (b"www.example.test\0.evil", b"www.example.test", false),
        (b"www.example.test\0", b"www.example.test", false),
        (b"", b"www.example.test", false),
        (b".example.test", b"www.example.test", false),
        (b"www..example.test", b"www..example.test", false),
        (b"-www.example.test", b"-www.example.test", false),
        (b"w_w.example.test", b"w_w.example.test", false),
        (b"b\xc3\xbccher.example", b"b\xc3\xbccher.example", false),
        (b"192.0.2.1", b"192.0.2.1", true),
    ];
    for (presented, reference, want) in rows {
        t.eq(dns_matches(presented, reference), *want, &alloc::format!("dNSName {:?} vs {:?}", core::str::from_utf8(presented), core::str::from_utf8(reference)));
    }
    let label64 = cat(&[&[b'a'; MAX_LABEL + 1], b".example"]);
    t.eq(dns_matches(&label64, &label64), false, "presented 64-byte label");
    let star64 = cat(&[b"*.", &[b'a'; MAX_LABEL + 1], b".example"]);
    t.eq(dns_matches(&star64, &cat(&[b"x.", &[b'a'; MAX_LABEL + 1], b".example"])), false, "wildcard over 64-byte label");
    let over = alloc::vec![b'a'; MAX_HOST_NAME + 1];
    t.eq(dns_matches(&over, &over), false, "presented name over 253 bytes");

    // ---- GeneralNames matching: types are never mixed (RFC 9525 6.4, 7.4)
    let names = cat(&[
        &tlv(0x82, b"www.example.test"),
        &tlv(0x87, &[192, 0, 2, 1]),
        &tlv(0x87, &v6_of([0x2001, 0xdb8, 0, 0, 0, 0, 0, 1])),
        &tlv(0x87, &[10, 0, 0, 0, 255, 0, 0, 0]),
        &tlv(0x81, b"www.example.test"),
        &tlv(0x86, b"https://www.example.test/"),
    ]);
    let m = |host: &[u8]| ServerName::parse(host).map_err(|_| ErrorKind::InvalidHostName).and_then(|n| matches(&names, &n));
    t.eq(m(b"www.example.test"), Ok(true), "DNS entry");
    t.eq(m(b"192.0.2.1"), Ok(true), "IPv4 entry");
    t.eq(m(b"2001:db8::1"), Ok(true), "IPv6 entry");
    t.eq(m(b"[2001:db8::1]"), Ok(true), "bracketed IPv6");
    t.eq(m(b"::ffff:192.0.2.1"), Ok(false), "IPv4-mapped IPv6 does not match a 4-byte entry");
    t.eq(m(b"10.0.0.0"), Ok(false), "8-byte constraint form never matches");
    t.eq(m(b"192.0.2.2"), Ok(false), "other IPv4");
    let dns_text_ip = tlv(0x82, b"192.0.2.1");
    t.eq(ServerName::parse(b"192.0.2.1").map_err(|_| ErrorKind::InvalidHostName).and_then(|n| matches(&dns_text_ip, &n)), Ok(false), "IP host never matches dNSName text");
    let ip_only = tlv(0x87, &[192, 0, 2, 1]);
    t.eq(ServerName::parse(b"www.example.test").map_err(|_| ErrorKind::InvalidHostName).and_then(|n| matches(&ip_only, &n)), Ok(false), "DNS host never matches iPAddress");
    // Many entries: linear, the last one matches.
    let mut many = Vec::new();
    for i in 0..1024u32 {
        many.extend_from_slice(&tlv(0x82, alloc::format!("h{}.example.test", i).as_bytes()));
    }
    t.eq(ServerName::parse(b"h1023.example.test").map_err(|_| ErrorKind::InvalidHostName).and_then(|n| matches(&many, &n)), Ok(true), "1024 entries, last matches");
}
