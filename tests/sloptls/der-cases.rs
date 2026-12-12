//! The DER reader and the time parser: valid, malformed and boundary inputs.

use sloptls::der::{self, tag, DerError, Reader, Tlv};
use sloptls::time::{civil_to_unix, parse_time, UnixTime};

use crate::support::Tally;

fn read_one(data: &[u8]) -> Result<(u8, usize), DerError> {
    let tlv = der::single(data, data.first().copied().unwrap_or(0))?;
    Ok((tlv.tag, tlv.content.len()))
}

pub fn run(t: &mut Tally) {
    // Lengths: short form, long form, the minimal-form rules.
    t.eq(read_one(&[0x04, 0x00]), Ok((0x04, 0)), "empty OCTET STRING");
    let mut v = alloc::vec![0x04, 0x7f];
    v.extend_from_slice(&[0; 0x7f]);
    t.eq(read_one(&v), Ok((0x04, 0x7f)), "short form 127");
    let mut v = alloc::vec![0x04, 0x81, 0x80];
    v.extend_from_slice(&[0; 0x80]);
    t.eq(read_one(&v), Ok((0x04, 0x80)), "long form 128");
    let mut v = alloc::vec![0x04, 0x81, 0x7f];
    v.extend_from_slice(&[0; 0x7f]);
    t.eq(read_one(&v), Err(DerError::NonMinimalLength), "long form for 127");
    let mut v = alloc::vec![0x04, 0x82, 0x00, 0x80];
    v.extend_from_slice(&[0; 0x80]);
    t.eq(read_one(&v), Err(DerError::NonMinimalLength), "leading zero length byte");
    let mut v = alloc::vec![0x04, 0x82, 0x01, 0x00];
    v.extend_from_slice(&[0; 0x100]);
    t.eq(read_one(&v), Ok((0x04, 0x100)), "two length bytes");
    t.eq(read_one(&[0x04, 0x80, 0x00, 0x00]), Err(DerError::IndefiniteLength), "indefinite length");
    t.eq(read_one(&[0x04, 0x85, 1, 0, 0, 0, 0]), Err(DerError::NonMinimalLength), "five length bytes");
    t.eq(read_one(&[0x04, 0x84, 0x7f, 0xff, 0xff, 0xff]), Err(DerError::Truncated), "huge length, no data");
    t.eq(read_one(&[0x04, 0x84, 0xff, 0xff, 0xff, 0xff]), Err(DerError::Truncated), "length 2^32-1");
    t.eq(read_one(&[0x04, 0x03, 0x00]), Err(DerError::Truncated), "content short");
    t.eq(read_one(&[0x04]), Err(DerError::Truncated), "no length");
    t.eq(read_one(&[0x04, 0x82, 0x01]), Err(DerError::Truncated), "length cut");
    t.eq(read_one(&[]), Err(DerError::Truncated), "empty input");
    t.eq(read_one(&[0x1f, 0x01, 0x00]), Err(DerError::HighTagNumber), "high tag number");
    t.eq(read_one(&[0xbf, 0x81, 0x00]), Err(DerError::HighTagNumber), "high tag number, context");
    t.eq(read_one(&[0x04, 0x00, 0x00]), Err(DerError::TrailingData), "trailing byte");
    t.eq(der::single(&[0x04, 0x00], 0x30).map(|_| ()), Err(DerError::UnexpectedTag), "wrong tag");
    t.eq(der::single(&[0x24, 0x00], 0x04).map(|_| ()), Err(DerError::UnexpectedTag), "constructed OCTET STRING");

    // Reader: nesting, optional, finish.
    let data = [0x30, 0x06, 0x02, 0x01, 0x05, 0x01, 0x01, 0xff];
    let mut r = Reader::new(&data);
    let mut inner = r.nested(tag::SEQUENCE).unwrap_or(Reader::new(&[]));
    t.check(r.finish().is_ok(), "reader finished after one value");
    t.eq(inner.optional(tag::BOOLEAN).map(|o| o.is_some()), Ok(false), "optional absent");
    t.eq(inner.content(tag::INTEGER), Ok(&[0x05][..]), "integer content");
    t.eq(inner.optional(tag::BOOLEAN).map(|o: Option<Tlv<'_>>| o.map(|x| x.content.len())), Ok(Some(1)), "optional present");
    t.check(inner.finish().is_ok() && inner.peek_tag().is_none(), "inner finished");
    let mut r = Reader::new(&[0x30, 0x03, 0x02, 0x01]);
    t.eq(r.read(tag::SEQUENCE).map(|_| ()), Err(DerError::Truncated), "nested length past the end");

    // INTEGER.
    t.eq(der::integer(&[]), Err(DerError::BadInteger), "empty integer");
    t.eq(der::integer(&[0x00, 0x7f]), Err(DerError::BadInteger), "redundant 00");
    t.eq(der::integer(&[0xff, 0x80]), Err(DerError::BadInteger), "redundant ff");
    t.check(der::integer(&[0x00, 0x80]).is_ok(), "00 80 minimal");
    t.check(der::integer(&[0xff, 0x7f]).is_ok(), "ff 7f minimal");
    t.check(der::integer(&[0x00]).is_ok(), "zero");
    t.eq(der::unsigned_integer(&[0x80]), Err(DerError::IntegerRange), "negative unsigned");
    t.eq(der::unsigned_integer(&[0x00, 0x80]), Ok(&[0x80][..]), "sign byte stripped");
    t.eq(der::unsigned_integer(&[0x00]), Ok(&[0x00][..]), "zero kept");
    t.eq(der::small_unsigned(&[0x7f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff]), Ok(i64::MAX as u64), "8 bytes");
    t.eq(der::small_unsigned(&[0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff]), Ok(u64::MAX), "u64::MAX");
    t.eq(der::small_unsigned(&[0x01, 0, 0, 0, 0, 0, 0, 0, 0]), Err(DerError::IntegerRange), "2^64");

    // BOOLEAN, NULL.
    t.eq(der::boolean(&[0x00]), Ok(false), "FALSE");
    t.eq(der::boolean(&[0xff]), Ok(true), "TRUE");
    t.eq(der::boolean(&[0x01]), Err(DerError::BadBoolean), "BOOLEAN 01");
    t.eq(der::boolean(&[]), Err(DerError::BadBoolean), "BOOLEAN empty");
    t.eq(der::boolean(&[0xff, 0xff]), Err(DerError::BadBoolean), "BOOLEAN two bytes");
    t.eq(der::null(&[]), Ok(()), "NULL");
    t.eq(der::null(&[0]), Err(DerError::BadNull), "NULL with content");

    // BIT STRING.
    t.eq(der::octet_aligned_bits(&[0, 1, 2]), Ok(&[1, 2][..]), "aligned");
    t.eq(der::octet_aligned_bits(&[0]), Ok(&[][..]), "aligned empty");
    t.eq(der::octet_aligned_bits(&[1, 2]), Err(DerError::BadBitString), "unused bits in key");
    t.eq(der::octet_aligned_bits(&[]), Err(DerError::BadBitString), "no unused-bits byte");
    t.eq(der::named_bits(&[0]), Ok(0), "no named bits");
    t.eq(der::named_bits(&[7, 0x80]), Ok(1), "bit 0");
    t.eq(der::named_bits(&[5, 0xa0]), Ok(0b101), "bits 0 and 2");
    t.eq(der::named_bits(&[1, 0x86]), Ok(0b0110_0001), "bits 0, 5, 6");
    t.eq(der::named_bits(&[7, 0x00, 0x80]), Ok(1 << 8), "bit 8");
    t.eq(der::named_bits(&[6, 0xa0]), Err(DerError::BadBitString), "unused bit set");
    t.eq(der::named_bits(&[4, 0xa0]), Err(DerError::BadBitString), "trailing zero bit not removed");
    t.eq(der::named_bits(&[0, 0x00]), Err(DerError::BadBitString), "trailing zero byte");
    t.eq(der::named_bits(&[8, 0x80]), Err(DerError::BadBitString), "unused 8");
    t.eq(der::named_bits(&[1]), Err(DerError::BadBitString), "unused without bytes");
    t.eq(der::named_bits(&[7, 0, 0, 0x80]), Err(DerError::BadBitString), "more than 16 bits");
    t.eq(der::named_bits(&[]), Err(DerError::BadBitString), "empty bit string");

    // OBJECT IDENTIFIER and its limits.
    t.check(der::oid(&[0x2a, 0x86, 0x48]).is_ok(), "1.2.840");
    t.eq(der::oid(&[]), Err(DerError::BadOid), "empty OID");
    t.eq(der::oid(&[0x2a, 0x80, 0x01]), Err(DerError::BadOid), "leading 0x80");
    t.eq(der::oid(&[0x80, 0x01]), Err(DerError::BadOid), "leading 0x80 first arc");
    t.eq(der::oid(&[0x2a, 0x86]), Err(DerError::BadOid), "ends inside an arc");
    t.check(der::oid(&[0x01; der::MAX_OID_LENGTH]).is_ok(), "OID at the length limit");
    t.eq(der::oid(&[0x01; der::MAX_OID_LENGTH + 1]), Err(DerError::BadOid), "OID one past the limit");
    let mut arc = alloc::vec![0x83];
    arc.extend_from_slice(&[0xff; 17]);
    arc.push(0x7f);
    t.check(der::oid(&cat2(&[0x2a], &arc)).is_ok(), "128-bit arc");
    arc[0] = 0x84;
    t.eq(der::oid(&cat2(&[0x2a], &arc)), Err(DerError::BadOid), "129-bit arc");
    let mut arc = alloc::vec![0x81];
    arc.extend_from_slice(&[0x80; 18]);
    arc.push(0x00);
    t.eq(der::oid(&cat2(&[0x2a], &arc)), Err(DerError::BadOid), "20-byte arc");

    // Time (RFC 5280 4.1.2.5).
    let utc = |s: &[u8]| parse_time(&Tlv { tag: tag::UTC_TIME, content: s, encoded: s });
    let gen = |s: &[u8]| parse_time(&Tlv { tag: tag::GENERALIZED_TIME, content: s, encoded: s });
    t.eq(utc(b"700101000000Z"), Ok(UnixTime(0)), "epoch");
    t.eq(utc(b"000301000000Z"), Ok(UnixTime(951_868_800)), "2000-03-01");
    t.eq(utc(b"000229000000Z"), Ok(UnixTime(951_782_400)), "2000-02-29 (leap century)");
    t.eq(utc(b"380119031408Z"), Ok(UnixTime(2_147_483_648)), "2038-01-19T03:14:08");
    t.eq(utc(b"491231235959Z"), Ok(UnixTime(2_524_607_999)), "2049-12-31T23:59:59");
    t.eq(utc(b"500101000000Z"), Ok(UnixTime(-631_152_000)), "UTCTime 50 is 1950");
    t.eq(utc(b"691231235959Z"), Ok(UnixTime(-1)), "1969-12-31T23:59:59");
    t.eq(gen(b"20500101000000Z"), Ok(UnixTime(2_524_608_000)), "GeneralizedTime 2050");
    t.eq(gen(b"99991231235959Z"), Ok(UnixTime(253_402_300_799)), "9999-12-31");
    t.eq(gen(b"21000301000000Z"), Ok(UnixTime(civil_to_unix(2100, 3, 1, 0, 0, 0))), "2100-03-01");
    t.eq(gen(b"21000229000000Z"), Err(DerError::BadTime), "2100-02-29 (not leap)");
    // Owners' answer to D-115 O-14 (2026-12-07): GeneralizedTime is accepted for years
    // before 2050 too, still only as YYYYMMDDHHMMSSZ.
    t.eq(gen(b"20491231235959Z"), Ok(UnixTime(2_524_607_999)), "GeneralizedTime 2049");
    t.eq(gen(b"20270101000000Z"), utc(b"270101000000Z"), "GeneralizedTime 2027 equals UTCTime");
    t.eq(gen(b"19500101000000Z"), Ok(UnixTime(-631_152_000)), "GeneralizedTime 1950");
    t.eq(gen(b"19000101000000Z"), Ok(UnixTime(-2_208_988_800)), "GeneralizedTime 1900");
    t.eq(gen(b"19000229000000Z"), Err(DerError::BadTime), "1900-02-29 (not leap)");
    t.eq(gen(b"00010101000000Z"), Ok(UnixTime(-62_135_596_800)), "0001-01-01");
    t.eq(gen(b"00010301000000Z"), Ok(UnixTime(-62_130_499_200)), "0001-03-01");
    t.eq(gen(b"00000101000000Z"), Ok(UnixTime(-62_167_219_200)), "0000-01-01 (proleptic Gregorian)");
    t.eq(gen(b"00000229000000Z"), Ok(UnixTime(-62_162_121_600)), "0000-02-29 (year 0 is a leap year)");
    t.eq(gen(b"20000229120000Z"), Ok(UnixTime(951_825_600)), "GeneralizedTime 2000-02-29 noon");
    t.eq(gen(b"20270101000000.5Z"), Err(DerError::BadTime), "fractional seconds before 2050");
    t.eq(gen(b"20270101000000.0Z"), Err(DerError::BadTime), "zero fraction before 2050");
    t.eq(gen(b"20270101000000+0000"), Err(DerError::BadTime), "offset before 2050");
    t.eq(gen(b"20270101000000"), Err(DerError::BadTime), "local time before 2050");
    t.eq(gen(b"202701010000Z"), Err(DerError::BadTime), "no seconds before 2050");
    t.eq(gen(b"2027010100000Z"), Err(DerError::BadTime), "13 digits");
    t.eq(utc(b"280229000000Z"), Ok(UnixTime(1_835_395_200)), "2028-02-29");
    t.eq(utc(b"270229000000Z"), Err(DerError::BadTime), "2027-02-29");
    t.eq(utc(b"270431000000Z"), Err(DerError::BadTime), "April 31");
    t.eq(utc(b"271301000000Z"), Err(DerError::BadTime), "month 13");
    t.eq(utc(b"270001000000Z"), Err(DerError::BadTime), "month 0");
    t.eq(utc(b"270100000000Z"), Err(DerError::BadTime), "day 0");
    t.eq(utc(b"270101240000Z"), Err(DerError::BadTime), "hour 24");
    t.eq(utc(b"270101006000Z"), Err(DerError::BadTime), "minute 60");
    t.eq(utc(b"270101000060Z"), Err(DerError::BadTime), "second 60");
    t.eq(utc(b"2701010000Z"), Err(DerError::BadTime), "no seconds");
    t.eq(utc(b"270101000000"), Err(DerError::BadTime), "no Z");
    t.eq(utc(b"270101000000+0100"), Err(DerError::BadTime), "offset");
    t.eq(utc(b"270101000000z"), Err(DerError::BadTime), "lower-case z");
    t.eq(utc(b"27010100000 Z"), Err(DerError::BadTime), "blank digit");
    t.eq(utc(b"2701010000-0Z"), Err(DerError::BadTime), "sign in digits");
    t.eq(gen(b"20500101000000.5Z"), Err(DerError::BadTime), "fractional seconds");
    t.eq(gen(b"205001010000Z"), Err(DerError::BadTime), "GeneralizedTime without seconds");
    t.eq(parse_time(&Tlv { tag: 0x04, content: b"", encoded: b"" }), Err(DerError::UnexpectedTag), "not a time");
}

fn cat2(a: &[u8], b: &[u8]) -> alloc::vec::Vec<u8> {
    let mut v = alloc::vec::Vec::from(a);
    v.extend_from_slice(b);
    v
}
