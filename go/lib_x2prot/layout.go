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
// Target: golib_x2prot (custom) -- The Go port of lib_x2prot: schema ids, openacr layouts, stream addresses and key parts
// Source: go/lib_x2prot/layout.go
//
// The fields of an app's openacr layout, and the reads of a field out of a
// message, as lib_x2prot makes them.  A layout comes from a client, so every
// offset and width a layout gives comes off the wire, and a read refuses
// a field that reaches past its message.  No byte outside the message is read,
// whatever the layout claims.

package lib_x2prot

import (
	"encoding/binary"
	"strconv"
	"strings"

	"algox2/go/algo_lib"
	"algox2/go/gen/algo"
	"algox2/go/gen/x2"
	"algox2/go/gen/x2db"
)

// hdrLen is the length of ams.MsgHeader, the header that frames every message.
const hdrLen = 8

// Msgfield is one gendb.msgfield row of an openacr layout: the field's key,
// <ctype>/<field>, how it is laid out, its scalar ctype, and its offset, width
// and aux, whose meaning the layout gives.
type Msgfield struct {
	Msgfield string
	Fldtype  uint8
	Arg      string
	Offset   int32
	Width    int32
	Aux      int32
}

// Msg returns the ctype of field ROW, its key up to the last slash, as
// gendb.Msgfield.msg is.
func (row *Msgfield) Msg() string {
	if i := strings.LastIndexByte(row.Msgfield, '/'); i >= 0 {
		return row.Msgfield[:i]
	}
	return ""
}

// Name returns the field's name in its ctype, its key after the last slash, as
// gendb.Msgfield.name is.
func (row *Msgfield) Name() string {
	return row.Msgfield[strings.LastIndexByte(row.Msgfield, '/')+1:]
}

// readInt32 sets V to the decimal number TEXT holds, and returns false when TEXT
// holds no such number of 32 bits.  An empty TEXT leaves V 0.
func readInt32(text string, v *int32) bool {
	n, err := strconv.ParseInt(text, 10, 32)
	if text != "" {
		*v = int32(n)
	}
	return text == "" || err == nil
}

// ReadMsgfield returns the gendb.msgfield row that LINE holds, and false when
// LINE holds no such row, or a layout name, offset, width or aux that does not
// read, as gendb::Msgfield_ReadStrptrMaybe refuses it.
func ReadMsgfield(line string) (Msgfield, bool) {
	tup := algo_lib.ReadTuple(line)
	ret := Msgfield{Msgfield: tup.Get("msgfield"), Arg: tup.Get("arg")}
	ok := tup.Head == "gendb.msgfield"
	if v := tup.Get("fldtype"); ok && v != "" {
		ret.Fldtype, ok = algo.Fldtype_Value(v)
	}
	ok = ok && readInt32(tup.Get("offset"), &ret.Offset)
	ok = ok && readInt32(tup.Get("width"), &ret.Width)
	ok = ok && readInt32(tup.Get("aux"), &ret.Aux)
	return ret, ok
}

// OpenacrMsgMaybe reads the first row of the openacr layout TEXT, and returns
// it with why it cannot lay out an app's message of ctype NAME, or with an empty
// string when it can (lib_x2prot::OpenacrMsgMaybe).  The first row is the
// gendb.msg row of NAME, and the message is framed by ams.MsgHeader, since a
// reader learns a message's type from its first four bytes.  Its own type lies
// between 1 and x2db.Appmsg_type_first-1, since a number of the cluster's
// range reads back as the cluster's own, and 0 marks no type.
func OpenacrMsgMaybe(name, text string) (Msg, string) {
	msg, ok := ReadMsg(GetOpenacrFirstRow(text))
	ret := ""
	switch {
	case !ok:
		ret = "the layout's first row is no gendb.msg row"
	case msg.Ctype != name:
		ret = "the layout's first row lays out " + msg.Ctype + ", not " + name
	case msg.Payloadhdr != "ams.MsgHeader":
		ret = msg.Ctype + " is framed by " + msg.Payloadhdr + ", and a body is framed by ams.MsgHeader"
	case msg.Len < hdrLen:
		ret = msg.Ctype + " is " + strconv.Itoa(int(msg.Len)) + " bytes, shorter than its own header"
	case msg.Type == 0 || msg.Type >= uint64(x2db.Appmsg_type_first):
		ret = msg.Ctype + " has type " + strconv.FormatUint(msg.Type, 10) + ", and an app's own type lies between 1 and " +
			strconv.FormatUint(uint64(x2db.Appmsg_type_first)-1, 10) + ", below the cluster's range"
	}
	return msg, ret
}

// OpenacrFieldMaybe returns why the field ROW of the openacr layout of MSG lies
// outside the message, or an empty string when it lies inside
// (lib_x2prot::OpenacrFieldMaybe).  An inline field lies between the header and
// the message's fixed length.  A varlen field begins at the fixed length, and
// the fields that end it lie inside the fixed part.  A computed field (cppfunc)
// occupies no bytes, so it lies nowhere and passes; a read of it reads as
// mismatch, as lib_x2cli's OpenacrField reads it.
func OpenacrFieldMaybe(msg Msg, row Msgfield) string {
	hdr := int64(hdrLen)
	ln := int64(msg.Len)
	varlen := row.Fldtype == algo.Fldtype_varlen || row.Fldtype == algo.Fldtype_varlen2
	computed := row.Fldtype == algo.Fldtype_cppfunc
	endfldOk := (row.Width == 0 || (int64(row.Width) >= hdr && int64(row.Width)+4 <= ln)) &&
		(row.Fldtype != algo.Fldtype_varlen2 || (int64(row.Aux) >= hdr && int64(row.Aux)+4 <= ln))
	i := func(n int64) string { return strconv.FormatInt(n, 10) }
	ret := ""
	if computed {
		// no bytes to place
	} else if varlen && (int64(row.Offset) != ln || !endfldOk) {
		ret = row.Msgfield + " is a varlen at offset " + i(int64(row.Offset)) + " ended by fields at " +
			i(int64(row.Width)) + " and " + i(int64(row.Aux)) + ", outside the " + i(ln) + " fixed bytes of " + msg.Ctype
	} else if !varlen && (int64(row.Offset) < hdr || row.Width < 0 || int64(row.Offset)+int64(row.Width) > ln) {
		ret = row.Msgfield + " spans bytes " + i(int64(row.Offset)) + " to " + i(int64(row.Offset)+int64(row.Width)) +
			", outside bytes " + i(hdr) + " to " + i(ln) + " of " + msg.Ctype
	}
	return ret
}

// OpenacrLayoutMaybe reads the first row of the openacr layout TEXT, and returns
// it with why the layout cannot lay out an app's message of ctype NAME, or with
// an empty string when it can (lib_x2prot::OpenacrLayoutMaybe): its gendb.msg
// row frames the message by ams.MsgHeader (OpenacrMsgMaybe), every later row
// is a gendb.msgfield row of that ctype, and every field lies inside the
// message (OpenacrFieldMaybe).  A reader loads a layout by the same rules, so
// a layout the office gives a number to is one that every reader can load.
func OpenacrLayoutMaybe(name, text string) (Msg, string) {
	msg, ret := OpenacrMsgMaybe(name, text)
	for i, line := range strings.Split(text, "\n") {
		if ret != "" || i == 0 || line == "" {
			continue
		}
		row, ok := ReadMsgfield(line)
		switch {
		case !ok:
			ret = "a row after the first is no gendb.msgfield row"
		case row.Msg() != msg.Ctype:
			ret = "the row of " + row.Msgfield + " lays out another ctype than " + msg.Ctype
		default:
			ret = OpenacrFieldMaybe(msg, row)
		}
	}
	return msg, ret
}

// OpenacrFieldFill returns the field ROW of an app's message whose type number
// on the cluster is MSGTYPE as an index field, with its key, MSGTYPE, and its
// fldtype, arg, offset, width and aux (lib_x2prot::OpenacrFieldFill).  The
// index and the stream are left empty.
func OpenacrFieldFill(row Msgfield, msgtype uint32) x2.Indexfld {
	return x2.Indexfld{Msgfield: row.Msgfield, Msgtype: msgtype, Fldtype: algo.Fldtype{Value: row.Fldtype},
		Arg: row.Arg, Offset: row.Offset, Width: row.Width, Aux: row.Aux}
}

// GetAppmsgKey returns the key on /sys/schema of the record that names the
// layout the office gave the type number TYP: appmsg/<type> in decimal
// (lib_x2prot::GetAppmsgKey).
func GetAppmsgKey(typ uint32) string {
	return "appmsg/" + strconv.FormatUint(uint64(typ), 10)
}

// GetAppmsgSchemaId returns the id a reader files the /sys/schema record of the
// type number TYP under, beside the layouts it files by their own ids: the hash
// of the record's key under kind 0, which no stored schema has
// (lib_x2prot::GetAppmsgSchemaId).
func GetAppmsgSchemaId(typ uint32) x2.SchemaId {
	return GetSchemaId(0, "appmsg", GetAppmsgKey(typ))
}

// DecimalIdMaybe returns the id KEY names in decimal, and false when KEY is no
// such id: digits alone, no leading zero but in 0 itself, at most 2^64-1
// (lib_x2prot::DecimalIdMaybe).  One id then has one key.
func DecimalIdMaybe(key string) (uint64, bool) {
	ok := len(key) > 0 && len(key) <= 20 && (key[0] != '0' || len(key) == 1)
	var val uint64
	for i := 0; ok && i < len(key); i++ {
		digit := uint64(key[i] - '0')
		ok = key[i] >= '0' && digit <= 9 && val <= (^uint64(0)-digit)/10
		if ok {
			val = val*10 + digit
		}
	}
	return val, ok
}

// AppmsgKeyMaybe returns the type number that KEY, a key on /sys/schema, names
// as appmsg/<type>, and false when it names none (lib_x2prot::AppmsgKeyMaybe).
func AppmsgKeyMaybe(key string) (uint32, bool) {
	id, ok := uint64(0), strings.HasPrefix(key, "appmsg/")
	if ok {
		id, ok = DecimalIdMaybe(key[len("appmsg/"):])
	}
	ok = ok && id <= 0xffffffff
	return uint32(id), ok
}

// ReadAppmsgType returns the type number TEXT holds, an x2db.appmsg row's type
// as the C++ code prints it: the name of an x2db.Appmsg type constant, or the
// number in decimal.  It returns 0 for any other text.
func ReadAppmsgType(text string) uint32 {
	ret, ok := x2db.Appmsg_type_Value(text)
	if !ok {
		n, err := strconv.ParseUint(text, 10, 32)
		if err == nil {
			ret = uint32(n)
		}
	}
	return ret
}

// msgLen returns the length of MSG as its header gives it, cut to the bytes MSG
// holds, or 0 when MSG holds no header.
func msgLen(msg []byte) int64 {
	if len(msg) < hdrLen {
		return 0
	}
	return min(int64(binary.LittleEndian.Uint32(msg[4:])), int64(len(msg)))
}

// IndexfldIntQ says whether FLD reads an unsigned integer, which a dense index
// takes as an id (lib_x2prot::IndexfldIntQ).
func IndexfldIntQ(fld *x2.Indexfld) bool {
	fixed := fld.Fldtype.Value == algo.Fldtype_fixed || fld.Fldtype.Value == algo.Fldtype_fixed_be
	arg := fld.Arg
	return fixed && (arg == "u8" || arg == "u16" || arg == "u32" || arg == "u64") && fld.Width >= 1 && fld.Width <= 8
}

// IndexfldBytesQ says whether FLD reads a string of bytes, which a sparse index
// takes as a key: an inline array or string of char, a varlen of char or u8, or
// the computed field x2.SsimMsg/pkey (lib_x2prot::IndexfldBytesQ).
func IndexfldBytesQ(fld *x2.Indexfld) bool {
	t := fld.Fldtype.Value
	layout := t == algo.Fldtype_fixed || t == algo.Fldtype_rpascal || t == algo.Fldtype_rightpad ||
		t == algo.Fldtype_leftpad || t == algo.Fldtype_varlen || t == algo.Fldtype_varlen2
	computed := t == algo.Fldtype_cppfunc && fld.Msgfield == "x2.SsimMsg/pkey"
	varlen := t == algo.Fldtype_varlen || t == algo.Fldtype_varlen2
	return (fld.Arg == "char" && layout) || (fld.Arg == "u8" && varlen) || computed
}

// IndexfldIdMaybe returns the unsigned integer the field FLD holds in MSG, and
// false when MSG is not of the field's type or the field reaches past it
// (lib_x2prot::IndexfldIdMaybe).  A fixed_be field reads big-endian, and every
// other one little-endian.
func IndexfldIdMaybe(fld *x2.Indexfld, msg []byte) (uint64, bool) {
	ok := len(msg) >= hdrLen && binary.LittleEndian.Uint32(msg) == fld.Msgtype && IndexfldIntQ(fld) &&
		fld.Offset >= 0 && int64(fld.Offset)+int64(fld.Width) <= msgLen(msg)
	var ret uint64
	if ok {
		at := msg[fld.Offset : fld.Offset+fld.Width]
		for i := range at {
			if fld.Fldtype.Value == algo.Fldtype_fixed_be {
				ret = ret<<8 | uint64(at[i])
			} else {
				ret |= uint64(at[i]) << (8 * i)
			}
		}
	}
	return ret, ok
}

// readEndfld returns the u32 at byte OFF of MSG, and false when it reaches past
// the message.  An end field amc adds for a varlen is such a u32.
func readEndfld(msg []byte, off int32) (uint32, bool) {
	ok := off >= 0 && int64(off)+4 <= msgLen(msg)
	if !ok {
		return 0, false
	}
	return binary.LittleEndian.Uint32(msg[off:]), true
}

// IndexfldKeyMaybe returns the bytes of the field FLD in MSG, and false when MSG
// is not of the field's type or does not hold it (lib_x2prot::IndexfldKeyMaybe).
// An inline array or string lies at its offset, ended the way its format ends
// it, and a varlen lies between the end fields amc adds.  An unsigned integer
// field is its value as eight bytes, most significant first, so its keys sort by
// number.  The computed field x2.SsimMsg/pkey is no field of an app's message,
// and reads as false.  A field that would reach past the message reads as
// false.
func IndexfldKeyMaybe(fld *x2.Indexfld, msg []byte) ([]byte, bool) {
	n := msgLen(msg)
	ok := n >= hdrLen && binary.LittleEndian.Uint32(msg) == fld.Msgtype
	beg := int64(fld.Offset)
	end := int64(fld.Offset) + int64(fld.Width)
	inside := beg >= 0 && fld.Width >= 0 && end <= n
	t := fld.Fldtype.Value
	var ret []byte
	switch {
	case !ok:
		// another message type
	case IndexfldIntQ(fld):
		var id uint64
		id, ok = IndexfldIdMaybe(fld, msg)
		if ok {
			ret = binary.BigEndian.AppendUint64(nil, id)
		}
		return ret, ok
	case t == algo.Fldtype_cppfunc:
		return nil, false
	case t == algo.Fldtype_varlen || t == algo.Fldtype_varlen2:
		var begoff, endoff uint32
		if fld.Width != 0 {
			begoff, ok = readEndfld(msg, fld.Width)
		}
		if ok && t == algo.Fldtype_varlen2 {
			endoff, ok = readEndfld(msg, fld.Aux)
		}
		beg = int64(fld.Offset) + int64(begoff)
		end = n
		if t == algo.Fldtype_varlen2 {
			end = int64(fld.Offset) + int64(endoff)
		}
	case t == algo.Fldtype_rpascal:
		ok = fld.Width > 0 && inside
		if ok {
			end = beg + min(int64(msg[end-1]), int64(fld.Width)-1)
		} else {
			end = beg
		}
	case t == algo.Fldtype_rightpad:
		ok = inside
		for ok && end > beg && msg[end-1] == byte(fld.Aux) {
			end--
		}
	case t == algo.Fldtype_leftpad:
		ok = inside
		for ok && beg < end && msg[beg] == byte(fld.Aux) {
			beg++
		}
	default:
		// a fixed array of char reads to its first NUL
		ok = t == algo.Fldtype_fixed && fld.Arg == "char" && inside
		if ok {
			for i := beg; i < end; i++ {
				if msg[i] == 0 {
					end = i
					break
				}
			}
		}
	}
	ok = ok && beg >= 0 && beg <= end && end <= n
	if ok {
		ret = append([]byte(nil), msg[beg:end]...)
	}
	return ret, ok
}
