//! Stage 8 #12 part 1 (D-131): the history record `previous.json` and the
//! number of states `clean` keeps. Pure: no filesystem effects.
use super::Checks;
use alloc::{string::ToString, vec::Vec};
use spam::{
    fs,
    history::{self, encode_previous, parse_previous},
};

const ID: &str = "g-0123456789abcdef0123456789abcdef";

fn invalid(bytes: &[u8]) -> bool {
    matches!(parse_previous(bytes), Err(fs::Error::Invalid(_)))
}

pub(super) fn run(c: &mut Checks) {
    // The two forms SPAM writes, byte for byte, and their round trip.
    c.check(encode_previous(None) == b"{\"format\":1,\"previous\":null}", "first-state record text");
    let with = encode_previous(Some(ID));
    c.check(
        with == alloc::format!("{{\"format\":1,\"previous\":\"{}\"}}", ID).into_bytes(),
        "previous-state record text",
    );
    c.check(matches!(parse_previous(&encode_previous(None)), Ok(None)), "first-state record round trip");
    c.check(parse_previous(&with).ok() == Some(Some(ID.to_string())), "previous-state record round trip");
    c.check(with.len() <= history::MAX_PREVIOUS, "the longest record fits its bound");
    // Whitespace and key order are JSON's, not a different record.
    c.check(
        parse_previous(alloc::format!(" {{ \"previous\" : \"{}\" , \"format\" : 1 }} ", ID).as_bytes()).ok()
            == Some(Some(ID.to_string())),
        "key order and whitespace are accepted",
    );
    // Every malformed record is refused with the defined error.
    let long = alloc::format!("{{\"format\":1,\"previous\":null}}{}", " ".repeat(300));
    let cases: Vec<&[u8]> = alloc::vec![
        b"",
        b"{",
        b"null",
        b"[]",
        b"{}",
        b"{\"format\":1}",
        b"{\"previous\":null}",
        b"{\"format\":2,\"previous\":null}",
        b"{\"format\":\"1\",\"previous\":null}",
        b"{\"format\":1.0,\"previous\":null}",
        b"{\"format\":1,\"previous\":null,\"extra\":1}",
        b"{\"format\":1,\"previous\":\"\"}",
        b"{\"format\":1,\"previous\":\"g-1\"}",
        b"{\"format\":1,\"previous\":\"g-0123456789ABCDEF0123456789abcdef\"}",
        b"{\"format\":1,\"previous\":\"g-0123456789abcdef0123456789abcdef0\"}",
        b"{\"format\":1,\"previous\":\"x-0123456789abcdef0123456789abcdef\"}",
        b"{\"format\":1,\"previous\":\"../g-0123456789abcdef0123456789abcde\"}",
        b"{\"format\":1,\"previous\":false}",
        b"{\"format\":1,\"previous\":[]}",
        b"{\"format\":1,\"previous\":null} x",
        b"\xff",
        long.as_bytes(),
    ];
    for (i, bad) in cases.iter().enumerate() {
        c.check(invalid(bad), &alloc::format!("malformed history record {} is refused", i));
    }
    // clean keeps the current state and the KEEP (3) states before it.
    c.check(history::KEEP == 3, "clean keeps 3 earlier states by default");
    for (states, kept) in [(0, 0), (1, 1), (3, 3), (4, 4), (5, 4), (100, 4)] {
        c.check(history::kept(states) == kept, &alloc::format!("clean of {} states keeps {}", states, kept));
    }
}
