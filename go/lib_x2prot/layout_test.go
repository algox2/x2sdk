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
// Source: go/lib_x2prot/layout_test.go
//

package lib_x2prot

import (
	"bytes"
	"encoding/binary"
	"testing"

	"algox2/go/gen/algo"
	"algox2/go/gen/x2"
	"algox2/go/gen/x2db"
)

// Cut keys from an app's openacr message carrying a type number of the
// cluster's range, and check that no read leaves the message, as the C++ unit
// test lib_x2prot.OpenacrfldKey checks lib_x2prot:
//  1. Build a 12-byte message of type x2db.Appmsg_type_first holding the u32 9
//     at offset 8.
//  2. Check that a field of that type at offset 8 reads 9 as an id and as an
//     eight-byte key, and that a field of the app's own number 2004 reads
//     nothing.
//  3. Cut the message's length field short, and check that the field finds no
//     id.
//  4. Restore the length, and give a string field of each format an offset two
//     gigabytes before the message.  Check that each finds no key, and that
//     OpenacrFieldMaybe refuses such a field and passes the u32 at offset 8.
func TestOpenacrfldKey(t *testing.T) {
	body := make([]byte, 12)
	binary.LittleEndian.PutUint32(body[0:], x2db.Appmsg_type_first)
	binary.LittleEndian.PutUint32(body[4:], 12)
	binary.LittleEndian.PutUint32(body[8:], 9)
	fld := x2.Indexfld{Msgtype: x2db.Appmsg_type_first, Fldtype: algo.Fldtype{Value: algo.Fldtype_fixed}, Arg: "u32", Offset: 8, Width: 4}
	if id, ok := IndexfldIdMaybe(&fld, body); !ok || id != 9 {
		t.Errorf("IndexfldIdMaybe = %d %v", id, ok)
	}
	if key, ok := IndexfldKeyMaybe(&fld, body); !ok || !bytes.Equal(key, []byte{0, 0, 0, 0, 0, 0, 0, 9}) {
		t.Errorf("IndexfldKeyMaybe = %x %v", key, ok)
	}
	fld.Msgtype = 2004
	if _, ok := IndexfldIdMaybe(&fld, body); ok {
		t.Error("a field of the app's number reads the cluster's message")
	}
	fld.Msgtype = x2db.Appmsg_type_first
	binary.LittleEndian.PutUint32(body[4:], 11)
	if _, ok := IndexfldIdMaybe(&fld, body); ok {
		t.Error("a field past the message's length reads")
	}
	binary.LittleEndian.PutUint32(body[4:], 12)
	fld.Arg = "char"
	fld.Offset = -2000000000
	fld.Width = 1
	for _, fmt := range []uint8{algo.Fldtype_rpascal, algo.Fldtype_rightpad, algo.Fldtype_leftpad, algo.Fldtype_fixed} {
		fld.Fldtype.Value = fmt
		if _, ok := IndexfldKeyMaybe(&fld, body); ok {
			t.Errorf("a %s field before the message reads", algo.Fldtype_Print(fmt))
		}
	}
	layout, ok := ReadMsg("gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2004  len:12")
	row, rok := ReadMsgfield("gendb.msgfield  msgfield:ams.Order/name  fldtype:rpascal  arg:char  offset:-2000000000  width:1  aux:0")
	if !ok || !rok || OpenacrFieldMaybe(layout, row) == "" {
		t.Error("OpenacrFieldMaybe passes a field before the message")
	}
	row, rok = ReadMsgfield("gendb.msgfield  msgfield:ams.Order/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0")
	if !rok || OpenacrFieldMaybe(layout, row) != "" || row.Name() != "user" || row.Msg() != "ams.Order" {
		t.Errorf("OpenacrFieldMaybe refuses %+v", row)
	}
}

// Read the strings of each inline format and of a varlen out of one message,
// and check each against what lib_x2prot::IndexfldKeyMaybe cuts:
//  1. Build a message of 4 rpascal bytes "ab" with length 2, 4 rightpad bytes
//     "cd  ", 4 leftpad bytes "  ef", 4 fixed char bytes "gh\0\0", and a varlen
//     "xyz" at the fixed length 24, ended by the end field at offset 20.
//  2. Check that each field reads its text, and that a varlen whose end field
//     lies past the message reads nothing.
func TestIndexfldKeyFormats(t *testing.T) {
	msg := make([]byte, 27)
	binary.LittleEndian.PutUint32(msg[0:], 2004)
	binary.LittleEndian.PutUint32(msg[4:], 27)
	copy(msg[8:], "ab\x00\x02")
	copy(msg[12:], "cd  ")
	copy(msg[16:], "  ef")
	copy(msg[20:], "gh\x00\x00")
	copy(msg[24:], "xyz")
	cases := []struct {
		fldtype uint8
		offset  int32
		width   int32
		aux     int32
		want    string
	}{
		{algo.Fldtype_rpascal, 8, 4, 0, "ab"},
		{algo.Fldtype_rightpad, 12, 4, ' ', "cd"},
		{algo.Fldtype_leftpad, 16, 4, ' ', "ef"},
		{algo.Fldtype_fixed, 20, 4, 0, "gh"},
		{algo.Fldtype_varlen, 24, 0, 0, "xyz"},
	}
	for _, c := range cases {
		fld := x2.Indexfld{Msgtype: 2004, Fldtype: algo.Fldtype{Value: c.fldtype}, Arg: "char", Offset: c.offset, Width: c.width, Aux: c.aux}
		if key, ok := IndexfldKeyMaybe(&fld, msg); !ok || string(key) != c.want {
			t.Errorf("%s at %d reads %q %v, want %q", algo.Fldtype_Print(c.fldtype), c.offset, key, ok, c.want)
		}
	}
	fld := x2.Indexfld{Msgtype: 2004, Fldtype: algo.Fldtype{Value: algo.Fldtype_varlen}, Arg: "char", Offset: 24, Width: 25}
	if _, ok := IndexfldKeyMaybe(&fld, msg); ok {
		t.Error("a varlen whose end field lies past the message reads")
	}
	if typ, ok := AppmsgKeyMaybe("appmsg/2147483648"); !ok || typ != x2db.Appmsg_type_first {
		t.Errorf("AppmsgKeyMaybe = %d %v", typ, ok)
	}
	for _, key := range []string{"appmsg/", "appmsg/01", "appmsg/4294967296", "88a362a7-18a1-d740-702f-3a23d1de1f8c"} {
		if _, ok := AppmsgKeyMaybe(key); ok {
			t.Errorf("AppmsgKeyMaybe(%q) reads", key)
		}
	}
	if ReadAppmsgType("first") != x2db.Appmsg_type_first || ReadAppmsgType("2147483649") != 2147483649 || ReadAppmsgType("x") != 0 {
		t.Error("ReadAppmsgType")
	}
}

// Judge four openacr layouts of one message, and check that the office would
// take only the ones every reader can load, as the C++ unit test
// lib_x2prot.OpenacrLayout checks lib_x2prot:
//  1. Judge a layout with an inline field and a computed field (cppfunc), which
//     amc writes at offset 0 and width 0.  Check that it passes.
//  2. Judge the same layout with a stray row of another ctype.  Check that it
//     is refused.
//  3. Judge it with a row that is no gendb.msgfield row.  Check that it is
//     refused.
//  4. Judge it with the message's own type 0, and in the cluster's range.
//     Check that both are refused, with the range in the text.
func TestOpenacrLayout(t *testing.T) {
	head := "gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:''\n"
	rows := "gendb.msgfield  msgfield:ams.Order/MsgType  fldtype:cppfunc  arg:algo.strptr  offset:0  width:0  aux:0\n" +
		"gendb.msgfield  msgfield:ams.Order/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0\n"
	stray := "gendb.msgfield  msgfield:ams.Other/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0\n"
	cluster := "gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2147483648  len:12  comment:''\n"
	zero := "gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:0  len:12  comment:''\n"
	if _, why := OpenacrLayoutMaybe("ams.Order", head+rows); why != "" {
		t.Errorf("a computed field is refused: %s", why)
	}
	if _, why := OpenacrLayoutMaybe("ams.Order", head+rows+stray); why != "the row of ams.Other/user lays out another ctype than ams.Order" {
		t.Errorf("a stray row: %q", why)
	}
	if _, why := OpenacrLayoutMaybe("ams.Order", head+rows+"dmmeta.ns  ns:ams\n"); why != "a row after the first is no gendb.msgfield row" {
		t.Errorf("a row of another ssimfile: %q", why)
	}
	if _, why := OpenacrLayoutMaybe("ams.Order", cluster+rows); why != "ams.Order has type 2147483648, and an app's own type lies between 1 and 2147483647, below the cluster's range" {
		t.Errorf("a type of the cluster's range: %q", why)
	}
	if _, why := OpenacrLayoutMaybe("ams.Order", zero+rows); why != "ams.Order has type 0, and an app's own type lies between 1 and 2147483647, below the cluster's range" {
		t.Errorf("type 0: %q", why)
	}
}
