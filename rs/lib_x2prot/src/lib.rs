// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: rslib_x2prot (custom) -- The Rust port of lib_x2prot: schema ids, openacr layouts, stream addresses and key parts
// Source: rs/lib_x2prot/src/lib.rs
//

//! The rules of the C++ lib_x2prot that the Rust client and its tools share,
//! under the C++ names: the id of a payload schema, the rows of an app's
//! openacr layout, and the reads of a field out of a message.  A layout comes
//! from a client, so every offset and width a layout gives comes off the wire,
//! and a read refuses a field that reaches past its message.  No byte outside
//! the message is read, whatever the layout claims.  The crate holds no
//! socket, clock or thread, so the x2cli library may use it.
//!
//! Beside them it holds the stream address
//! `<path>[@<range>][:<index>][<key>]...`: [`split_key_addr`] splits one into
//! its path, its position range and its key part, [`msgrange_parse_str`] reads
//! the range, and [`msgrange_resolve`] turns it into positions.

use x2gen::algo::Fldtype;
use x2gen::x2::Indexfld;
use x2gen::x2db::Appmsg;

mod msgrange;

pub use msgrange::*;

/// The length of ams.MsgHeader, the header that frames every message.
pub const HDR_LEN: usize = 8;

/// Returns the SHA-256 digest of DATA, as OpenSSL's SHA256 computes it for
/// lib_x2prot::GetSchemaId (FIPS 180-4).
pub fn sha256(data: &[u8]) -> [u8; 32] {
    const K: [u32; 64] = [
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
        0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
        0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
        0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
        0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
        0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2,
    ];
    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab,
        0x5be0cd19,
    ];
    let mut msg = data.to_vec();
    msg.push(0x80);
    while msg.len() % 64 != 56 {
        msg.push(0);
    }
    msg.extend_from_slice(&((data.len() as u64) * 8).to_be_bytes());
    for block in msg.chunks(64) {
        let mut w = [0u32; 64];
        for i in 0..16 {
            w[i] = u32::from_be_bytes([
                block[4 * i],
                block[4 * i + 1],
                block[4 * i + 2],
                block[4 * i + 3],
            ]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16]
                .wrapping_add(s0)
                .wrapping_add(w[i - 7])
                .wrapping_add(s1);
        }
        let mut v = h;
        for i in 0..64 {
            let s1 = v[4].rotate_right(6) ^ v[4].rotate_right(11) ^ v[4].rotate_right(25);
            let ch = (v[4] & v[5]) ^ (!v[4] & v[6]);
            let t1 = v[7]
                .wrapping_add(s1)
                .wrapping_add(ch)
                .wrapping_add(K[i])
                .wrapping_add(w[i]);
            let s0 = v[0].rotate_right(2) ^ v[0].rotate_right(13) ^ v[0].rotate_right(22);
            let maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
            let t2 = s0.wrapping_add(maj);
            v = [
                t1.wrapping_add(t2),
                v[0],
                v[1],
                v[2],
                v[3].wrapping_add(t1),
                v[4],
                v[5],
                v[6],
            ];
        }
        for i in 0..8 {
            h[i] = h[i].wrapping_add(v[i]);
        }
    }
    let mut ret = [0u8; 32];
    for (i, word) in h.iter().enumerate() {
        ret[4 * i..4 * i + 4].copy_from_slice(&word.to_be_bytes());
    }
    ret
}

/// Returns the id of the schema of x2.Schemakind value KIND, message name NAME
/// and text TEXT (lib_x2prot::GetSchemaId): the first 128 bits of SHA-256 over
/// the kind's byte, the name, one zero byte and the text.
pub fn get_schema_id(kind: u8, name: &[u8], text: &[u8]) -> [u8; 16] {
    let mut buf = Vec::with_capacity(2 + name.len() + text.len());
    buf.push(kind);
    buf.extend_from_slice(name);
    buf.push(0);
    buf.extend_from_slice(text);
    let mut ret = [0u8; 16];
    ret.copy_from_slice(&sha256(&buf)[..16]);
    ret
}

/// Returns the 16 bytes ID of a schema id as x2.SchemaId prints them, the key
/// /sys/schema stores the schema under.
pub fn schema_id_text(id: &[u8; 16]) -> String {
    algo_lib::uuid(id)
}

/// Returns the first row of the openacr layout TEXT, its gendb.msg row: the
/// text up to its first newline, or all of it when it holds none
/// (lib_x2prot::GetOpenacrFirstRow).
pub fn get_openacr_first_row(text: &str) -> &str {
    text.split('\n').next().unwrap_or("")
}

/// The gendb.msg row of an openacr layout: the ctype it lays out, the header
/// that frames the message, the app's type number of the message, and its fixed
/// length in bytes.
#[derive(Debug, Clone, Default, PartialEq)]
pub struct Msg {
    pub ctype: String,
    pub payloadhdr: String,
    pub type_: u64,
    pub len: i32,
}

/// Returns the number TEXT holds in decimal, with an optional minus for SIGNED,
/// 0 for an empty TEXT, and None for any other text.
fn read_num<T: std::str::FromStr>(text: &str, signed: bool) -> Option<T> {
    let digits = if signed {
        text.strip_prefix('-').unwrap_or(text)
    } else {
        text
    };
    if text.is_empty() {
        "0".parse().ok()
    } else if digits.is_empty() || !digits.bytes().all(|b| b.is_ascii_digit()) {
        None
    } else {
        text.parse().ok()
    }
}

/// Returns the gendb.msg row LINE holds, or None when LINE holds no such row or
/// a type or length that does not read as its number, as
/// gendb::Msg_ReadStrptrMaybe refuses it.
pub fn read_msg(line: &str) -> Option<Msg> {
    let tup = algo_lib::Tuple::read(line);
    if tup.head != "gendb.msg" {
        return None;
    }
    Some(Msg {
        ctype: tup.get("ctype").to_string(),
        payloadhdr: tup.get("payloadhdr").to_string(),
        type_: read_num(tup.get("type"), false)?,
        len: read_num(tup.get("len"), true)?,
    })
}

/// One gendb.msgfield row of an openacr layout: the field's key,
/// <ctype>/<field>, how it is laid out, its scalar ctype, and its offset, width
/// and aux, whose meaning the layout gives.
#[derive(Debug, Clone, Default, PartialEq)]
pub struct Msgfield {
    pub msgfield: String,
    pub fldtype: Fldtype,
    pub arg: String,
    pub offset: i32,
    pub width: i32,
    pub aux: i32,
}

impl Msgfield {
    /// Returns the field's ctype, its key up to the last slash, as
    /// gendb.Msgfield.msg is.
    pub fn msg(&self) -> &str {
        self.msgfield
            .rfind('/')
            .map(|i| &self.msgfield[..i])
            .unwrap_or("")
    }

    /// Returns the field's name in its ctype, its key after the last slash,
    /// as gendb.Msgfield.name is.
    pub fn name(&self) -> &str {
        self.msgfield
            .rfind('/')
            .map(|i| &self.msgfield[i + 1..])
            .unwrap_or(&self.msgfield)
    }
}

/// Returns the gendb.msgfield row LINE holds, or None when LINE holds no such
/// row, or a layout name, offset, width or aux that does not read, as
/// gendb::Msgfield_ReadStrptrMaybe refuses it.
pub fn read_msgfield(line: &str) -> Option<Msgfield> {
    let tup = algo_lib::Tuple::read(line);
    if tup.head != "gendb.msgfield" {
        return None;
    }
    let fldtype = match tup.get("fldtype") {
        "" => Fldtype::default(),
        name => Fldtype::value(name)?,
    };
    Some(Msgfield {
        msgfield: tup.get("msgfield").to_string(),
        fldtype,
        arg: tup.get("arg").to_string(),
        offset: read_num(tup.get("offset"), true)?,
        width: read_num(tup.get("width"), true)?,
        aux: read_num(tup.get("aux"), true)?,
    })
}

/// Reads the first row of the openacr layout TEXT, and returns it with why it
/// cannot lay out an app's message of ctype NAME, or with an empty string when
/// it can (lib_x2prot::OpenacrMsgMaybe).
pub fn openacr_msg_maybe(name: &str, text: &str) -> (Msg, String) {
    match read_msg(get_openacr_first_row(text)) {
        None => (
            Msg::default(),
            "the layout's first row is no gendb.msg row".to_string(),
        ),
        Some(msg) => {
            let why = if msg.ctype != name {
                format!(
                    "the layout's first row lays out {}, not {}",
                    msg.ctype, name
                )
            } else if msg.payloadhdr != "ams.MsgHeader" {
                format!(
                    "{} is framed by {}, and a body is framed by ams.MsgHeader",
                    msg.ctype, msg.payloadhdr
                )
            } else if (msg.len as i64) < HDR_LEN as i64 {
                format!(
                    "{} is {} bytes, shorter than its own header",
                    msg.ctype, msg.len
                )
            } else if msg.type_ == 0 || msg.type_ >= Appmsg::type_first as u64 {
                format!(
                    "{} has type {}, and an app's own type lies between 1 and {}, below the cluster's range",
                    msg.ctype,
                    msg.type_,
                    Appmsg::type_first - 1
                )
            } else {
                String::new()
            };
            (msg, why)
        }
    }
}

/// Returns why the field ROW of the openacr layout of MSG lies outside the
/// message, or an empty string when it lies inside
/// (lib_x2prot::OpenacrFieldMaybe).  A computed field (cppfunc) occupies no
/// bytes, so it passes, and a reader reads it as absent.
pub fn openacr_field_maybe(msg: &Msg, row: &Msgfield) -> String {
    let (hdr, len) = (HDR_LEN as i64, msg.len as i64);
    let (off, width, aux) = (row.offset as i64, row.width as i64, row.aux as i64);
    let varlen = row.fldtype == Fldtype::varlen || row.fldtype == Fldtype::varlen2;
    let endfld_ok = (width == 0 || (width >= hdr && width + 4 <= len))
        && (row.fldtype != Fldtype::varlen2 || (aux >= hdr && aux + 4 <= len));
    if row.fldtype == Fldtype::cppfunc {
        // no bytes to place
        String::new()
    } else if varlen && (off != len || !endfld_ok) {
        format!(
            "{} is a varlen at offset {} ended by fields at {} and {}, outside the {} fixed bytes of {}",
            row.msgfield, off, width, aux, len, msg.ctype
        )
    } else if !varlen && (off < hdr || width < 0 || off + width > len) {
        format!(
            "{} spans bytes {} to {}, outside bytes {} to {} of {}",
            row.msgfield,
            off,
            off + width,
            hdr,
            len,
            msg.ctype
        )
    } else {
        String::new()
    }
}

/// Reads the openacr layout TEXT of an app's message of ctype NAME, and returns
/// its gendb.msg row with why it cannot lay out the message, or with an empty
/// string when it can (lib_x2prot::OpenacrLayoutMaybe): the first row frames
/// the message by ams.MsgHeader (openacr_msg_maybe), every later row is a
/// gendb.msgfield row of that ctype, and every field lies inside the message
/// (openacr_field_maybe).  The schema loader loads a layout by the same rules.
pub fn openacr_layout_maybe(name: &str, text: &str) -> (Msg, String) {
    let (msg, mut why) = openacr_msg_maybe(name, text);
    for line in text.split('\n').filter(|l| !l.is_empty()).skip(1) {
        if !why.is_empty() {
            break;
        }
        why = match read_msgfield(line) {
            None => "a row after the first is no gendb.msgfield row".to_string(),
            Some(row) if row.msg() != msg.ctype => format!(
                "the row of {} lays out another ctype than {}",
                row.msgfield, msg.ctype
            ),
            Some(row) => openacr_field_maybe(&msg, &row),
        };
    }
    (msg, why)
}

/// Returns the field ROW of an app's message whose type number on the cluster
/// is MSGTYPE as an index field (lib_x2prot::OpenacrFieldFill).
pub fn openacr_field_fill(row: &Msgfield, msgtype: u32) -> Indexfld {
    Indexfld {
        msgfield: row.msgfield.clone(),
        msgtype,
        fldtype: row.fldtype,
        arg: row.arg.clone(),
        offset: row.offset,
        width: row.width,
        aux: row.aux,
        ..Indexfld::default()
    }
}

/// Returns the key on /sys/schema of the record that names the layout the
/// office gave the type number TYP: appmsg/<type> in decimal
/// (lib_x2prot::GetAppmsgKey).
pub fn get_appmsg_key(typ: u32) -> String {
    format!("appmsg/{typ}")
}

/// Returns the id a reader files the /sys/schema record of the type number TYP
/// under: the hash of the record's key under kind 0, which no stored schema has
/// (lib_x2prot::GetAppmsgSchemaId).
pub fn get_appmsg_schema_id(typ: u32) -> [u8; 16] {
    get_schema_id(0, b"appmsg", get_appmsg_key(typ).as_bytes())
}

/// Returns the id KEY names in decimal, or None when KEY is no such id: digits
/// alone, no leading zero but in 0 itself, at most 2^64-1
/// (lib_x2prot::DecimalIdMaybe).
pub fn decimal_id_maybe(key: &str) -> Option<u64> {
    let ok = !key.is_empty() && key.len() <= 20 && (!key.starts_with('0') || key.len() == 1);
    if ok && key.bytes().all(|b| b.is_ascii_digit()) {
        key.parse().ok()
    } else {
        None
    }
}

/// Returns the type number KEY, a key on /sys/schema, names as appmsg/<type>,
/// or None when it names none (lib_x2prot::AppmsgKeyMaybe).
pub fn appmsg_key_maybe(key: &str) -> Option<u32> {
    let id = decimal_id_maybe(key.strip_prefix("appmsg/")?)?;
    u32::try_from(id).ok()
}

/// Returns the type number TEXT holds, an x2db.appmsg row's type as the C++
/// code prints it: the name of an x2db.Appmsg type constant, or the number in
/// decimal.  Returns 0 for any other text.
pub fn read_appmsg_type(text: &str) -> u32 {
    Appmsg::type_value(text)
        .or_else(|| {
            if text.is_empty() {
                None
            } else {
                read_num(text, false)
            }
        })
        .unwrap_or(0)
}

/// Returns the length of MSG as its header gives it, cut to the bytes MSG holds,
/// or 0 when MSG holds no header.
fn msg_len(msg: &[u8]) -> i64 {
    if msg.len() < HDR_LEN {
        0
    } else {
        (u32::from_le_bytes([msg[4], msg[5], msg[6], msg[7]]) as i64).min(msg.len() as i64)
    }
}

/// Returns the type of the message MSG, or None when it holds no header.
fn msg_type(msg: &[u8]) -> Option<u32> {
    (msg.len() >= HDR_LEN).then(|| u32::from_le_bytes([msg[0], msg[1], msg[2], msg[3]]))
}

/// Says whether FLD reads an unsigned integer, which a dense index takes as an
/// id (lib_x2prot::IndexfldIntQ).
pub fn indexfld_int_q(fld: &Indexfld) -> bool {
    let fixed = fld.fldtype == Fldtype::fixed || fld.fldtype == Fldtype::fixed_be;
    fixed
        && matches!(fld.arg.as_str(), "u8" | "u16" | "u32" | "u64")
        && (1..=8).contains(&fld.width)
}

/// Says whether FLD reads a string of bytes, which a sparse index takes as a
/// key: an inline array or string of char, a varlen of char or u8, or the
/// computed field x2.SsimMsg/pkey (lib_x2prot::IndexfldBytesQ).
pub fn indexfld_bytes_q(fld: &Indexfld) -> bool {
    let t = fld.fldtype;
    let layout = [
        Fldtype::fixed,
        Fldtype::rpascal,
        Fldtype::rightpad,
        Fldtype::leftpad,
        Fldtype::varlen,
        Fldtype::varlen2,
    ]
    .contains(&t);
    let computed = t == Fldtype::cppfunc && fld.msgfield == "x2.SsimMsg/pkey";
    let varlen = t == Fldtype::varlen || t == Fldtype::varlen2;
    (fld.arg == "char" && layout) || (fld.arg == "u8" && varlen) || computed
}

/// Returns the unsigned integer the field FLD holds in the message bytes MSG,
/// or None when MSG is not of the field's type or the field reaches past it
/// (lib_x2prot::IndexfldIdMaybe).  A fixed_be field reads big-endian, and
/// every other one little-endian.
pub fn indexfld_id_maybe(fld: &Indexfld, msg: &[u8]) -> Option<u64> {
    let ok = msg_type(msg) == Some(fld.msgtype)
        && indexfld_int_q(fld)
        && fld.offset >= 0
        && fld.offset as i64 + fld.width as i64 <= msg_len(msg);
    if !ok {
        return None;
    }
    let at = &msg[fld.offset as usize..(fld.offset + fld.width) as usize];
    let mut ret = 0u64;
    for (i, b) in at.iter().enumerate() {
        if fld.fldtype == Fldtype::fixed_be {
            ret = (ret << 8) | *b as u64;
        } else {
            ret |= (*b as u64) << (8 * i);
        }
    }
    Some(ret)
}

/// Returns the u32 at byte OFF of MSG, or None when it reaches past the
/// message.
fn read_endfld(msg: &[u8], off: i32) -> Option<u32> {
    let ok = off >= 0 && off as i64 + 4 <= msg_len(msg);
    ok.then(|| {
        let o = off as usize;
        u32::from_le_bytes([msg[o], msg[o + 1], msg[o + 2], msg[o + 3]])
    })
}

/// Returns the bytes of the field FLD in the message bytes MSG, or None when
/// MSG is not of the field's type or does not hold it
/// (lib_x2prot::IndexfldKeyMaybe).  An unsigned integer field is its value as
/// eight bytes, most significant first.  The computed field x2.SsimMsg/pkey is
/// no field of an app's message, and reads as None.
pub fn indexfld_key_maybe(fld: &Indexfld, msg: &[u8]) -> Option<Vec<u8>> {
    let n = msg_len(msg);
    if n < HDR_LEN as i64 || msg_type(msg) != Some(fld.msgtype) {
        return None;
    }
    if indexfld_int_q(fld) {
        return indexfld_id_maybe(fld, msg).map(|v| v.to_be_bytes().to_vec());
    }
    let t = fld.fldtype;
    let (mut beg, mut end) = (fld.offset as i64, fld.offset as i64 + fld.width as i64);
    let inside = beg >= 0 && fld.width >= 0 && end <= n;
    let ok = if t == Fldtype::cppfunc {
        false
    } else if t == Fldtype::varlen || t == Fldtype::varlen2 {
        let begoff = if fld.width != 0 {
            read_endfld(msg, fld.width)
        } else {
            Some(0)
        };
        let endoff = if t == Fldtype::varlen2 {
            read_endfld(msg, fld.aux)
        } else {
            Some(0)
        };
        match (begoff, endoff) {
            (Some(b), Some(e)) => {
                beg = fld.offset as i64 + b as i64;
                end = if t == Fldtype::varlen {
                    n
                } else {
                    fld.offset as i64 + e as i64
                };
                true
            }
            _ => false,
        }
    } else if t == Fldtype::rpascal {
        let ok = fld.width > 0 && inside;
        end = if ok {
            beg + (msg[end as usize - 1] as i64).min(fld.width as i64 - 1)
        } else {
            beg
        };
        ok
    } else if t == Fldtype::rightpad {
        while inside && end > beg && msg[end as usize - 1] == fld.aux as u8 {
            end -= 1;
        }
        inside
    } else if t == Fldtype::leftpad {
        while inside && beg < end && msg[beg as usize] == fld.aux as u8 {
            beg += 1;
        }
        inside
    } else {
        // a fixed array of char reads to its first NUL
        let ok = t == Fldtype::fixed && fld.arg == "char" && inside;
        if ok && let Some(nul) = msg[beg as usize..end as usize].iter().position(|b| *b == 0) {
            end = beg + nul as i64;
        }
        ok
    };
    (ok && 0 <= beg && beg <= end && end <= n).then(|| msg[beg as usize..end as usize].to_vec())
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The canonical text of the layout of ams.SampMengNewOrderReqMsg, as the
    /// Rust codec carries it.
    const ORDER: &str = x2gen::ams::SampMengNewOrderReqMsg::OPENACR;

    /// Computes the id of the order layout, and checks that it is the id the C++
    /// x2write printed for the rows of the tree, and that a uuid prints and reads
    /// back as algo::Uuid does.
    #[test]
    fn schema_id_as_cpp() {
        let id = get_schema_id(3, b"ams.SampMengNewOrderReqMsg", ORDER.as_bytes());
        assert_eq!(schema_id_text(&id), "88a362a7-18a1-d740-702f-3a23d1de1f8c");
        assert_eq!(
            algo_lib::read_uuid("88a362a7-18a1-d740-702f-3a23d1de1f8c"),
            Some(id)
        );
        for bad in [
            "8-8a362a7-18a1-d740-702f-3a23d1de1f8c",
            "88a362a7-18a1-d740-702f-3a23d1de1f8c-",
            "",
        ] {
            assert_eq!(algo_lib::read_uuid(bad), None, "{bad}");
        }
        // the digest of the empty text, FIPS 180-4's own example
        assert_eq!(sha256(b"")[..4], [0xe3, 0xb0, 0xc4, 0x42]);
    }

    /// Cuts keys from an app's message of the cluster's range, as the C++ unit
    /// test lib_x2prot.OpenacrfldKey does, and checks that no read leaves the
    /// message:
    /// 1. Builds a 12-byte message of type x2db.Appmsg type_first holding the
    ///    u32 9 at offset 8.
    /// 2. Checks that a field at offset 8 reads 9 as an id and as an eight-byte
    ///    key, and that a field of the app's number 2004 reads nothing.
    /// 3. Cuts the length short, and checks that the field reads nothing.
    /// 4. Gives a string field of each format an offset two gigabytes before the
    ///    message, and checks that each reads nothing, and that
    ///    openacr_field_maybe refuses it and passes the u32 at offset 8.
    #[test]
    fn openacrfld_key() {
        let mut body = Vec::new();
        for v in [Appmsg::type_first, 12, 9] {
            body.extend_from_slice(&v.to_le_bytes());
        }
        let mut fld = Indexfld {
            msgtype: Appmsg::type_first,
            fldtype: Fldtype::fixed,
            arg: "u32".to_string(),
            offset: 8,
            width: 4,
            ..Indexfld::default()
        };
        assert_eq!(indexfld_id_maybe(&fld, &body), Some(9));
        assert_eq!(
            indexfld_key_maybe(&fld, &body),
            Some(vec![0, 0, 0, 0, 0, 0, 0, 9])
        );
        fld.msgtype = 2004;
        assert_eq!(indexfld_id_maybe(&fld, &body), None);
        fld.msgtype = Appmsg::type_first;
        body[4..8].copy_from_slice(&11u32.to_le_bytes());
        assert_eq!(indexfld_id_maybe(&fld, &body), None);
        body[4..8].copy_from_slice(&12u32.to_le_bytes());
        fld.arg = "char".to_string();
        fld.offset = -2000000000;
        fld.width = 1;
        for fmt in [
            Fldtype::rpascal,
            Fldtype::rightpad,
            Fldtype::leftpad,
            Fldtype::fixed,
        ] {
            fld.fldtype = fmt;
            assert_eq!(indexfld_key_maybe(&fld, &body), None);
        }
        let layout =
            read_msg("gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2004  len:12")
                .unwrap();
        let row = read_msgfield(
            "gendb.msgfield  msgfield:ams.Order/name  fldtype:rpascal  arg:char  offset:-2000000000  width:1  aux:0",
        )
        .unwrap();
        assert!(!openacr_field_maybe(&layout, &row).is_empty());
        let row =
            read_msgfield("gendb.msgfield  msgfield:ams.Order/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0")
                .unwrap();
        assert_eq!(openacr_field_maybe(&layout, &row), "");
        assert_eq!((row.msg(), row.name()), ("ams.Order", "user"));
        assert_eq!(
            appmsg_key_maybe("appmsg/2147483648"),
            Some(Appmsg::type_first)
        );
        for key in [
            "appmsg/",
            "appmsg/01",
            "appmsg/4294967296",
            "88a362a7-18a1-d740-702f-3a23d1de1f8c",
        ] {
            assert_eq!(appmsg_key_maybe(key), None, "{key}");
        }
        assert_eq!(read_appmsg_type("first"), Appmsg::type_first);
    }

    /// Judges four openacr layouts of one message, as the C++ unit test
    /// lib_x2prot.OpenacrLayout does, and checks that only the ones every
    /// reader can load pass:
    /// 1. Judges a layout with an inline field and a computed field (cppfunc)
    ///    at offset 0 and width 0, and checks that it passes.
    /// 2. Judges the same layout with a stray row of another ctype, and checks
    ///    that it is refused.
    /// 3. Judges it with a row that is no gendb.msgfield row, and checks that
    ///    it is refused.
    /// 4. Judges it with the message's own type in the cluster's range, and
    ///    checks that it is refused.
    #[test]
    fn openacr_layout() {
        let head =
            "gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:''\n";
        let rows = "gendb.msgfield  msgfield:ams.Order/MsgType  fldtype:cppfunc  arg:algo.strptr  offset:0  width:0  aux:0\n\
                    gendb.msgfield  msgfield:ams.Order/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0\n";
        let stray = "gendb.msgfield  msgfield:ams.Other/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0\n";
        let cluster = "gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2147483648  len:12  comment:''\n";
        let judge = |text: String| openacr_layout_maybe("ams.Order", &text).1;
        assert_eq!(judge(format!("{head}{rows}")), "");
        assert!(!judge(format!("{head}{rows}{stray}")).is_empty());
        assert!(!judge(format!("{head}{rows}dmmeta.ns  ns:ams\n")).is_empty());
        assert!(!judge(format!("{cluster}{rows}")).is_empty());
    }
}
