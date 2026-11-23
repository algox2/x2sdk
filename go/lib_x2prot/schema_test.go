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
// Source: go/lib_x2prot/schema_test.go
//

package lib_x2prot

import (
	"testing"

	"algox2/go/gen/ams"
	"algox2/go/gen/x2"
)

// orderLayout is the canonical text of the layout of
// ams.SampMengNewOrderReqMsg, as the comptest atf_x2cli.Appmsg stores it.
const orderLayout = "gendb.msg  ctype:ams.SampMengNewOrderReqMsg  payloadhdr:ams.MsgHeader  type:2004  len:33  comment:\"\"\n" +
	"gendb.msgfield  msgfield:ams.SampMengNewOrderReqMsg/ioc  fldtype:fixed  arg:bool  offset:8  width:1  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SampMengNewOrderReqMsg/price  fldtype:fixed  arg:i64  offset:13  width:8  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SampMengNewOrderReqMsg/qty  fldtype:fixed  arg:i32  offset:9  width:4  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SampMengNewOrderReqMsg/symbol  fldtype:rightpad  arg:char  offset:21  width:8  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SampMengNewOrderReqMsg/user  fldtype:fixed  arg:u32  offset:29  width:4  aux:0\n"

// Compute the id of the order layout, as the test writes it and as amc
// generates it into the Go codec, and check that each is the id the C++
// x2write printed for the rows of the tree.
func TestSchemaIdAsCpp(t *testing.T) {
	for _, text := range []string{orderLayout, ams.SampMengNewOrderReqMsg_Openacr} {
		id := GetSchemaId(x2.Schemakind_openacr, "ams.SampMengNewOrderReqMsg", text)
		if got := SchemaIdText(id); got != "88a362a7-18a1-d740-702f-3a23d1de1f8c" {
			t.Errorf("GetSchemaId = %s of %q", got, text)
		}
	}
}

// Read the first row of a layout and rows that are no gendb.msg row, and check
// that each reads as gendb::Msg_ReadStrptrMaybe reads it.
func TestReadMsg(t *testing.T) {
	msg, ok := ReadMsg(GetOpenacrFirstRow(orderLayout))
	if !ok || msg.Ctype != "ams.SampMengNewOrderReqMsg" || msg.Type != 2004 || msg.Len != 33 || msg.Payloadhdr != "ams.MsgHeader" {
		t.Errorf("ReadMsg = %+v %v", msg, ok)
	}
	for _, line := range []string{"no layout here", "gendb.msgfield  msgfield:a/b", "gendb.msg  ctype:a  type:x", "gendb.msg  ctype:a  len:9999999999"} {
		if _, ok := ReadMsg(line); ok {
			t.Errorf("ReadMsg(%q) reads", line)
		}
	}
	if got := GetOpenacrFirstRow("one row"); got != "one row" {
		t.Errorf("GetOpenacrFirstRow = %q", got)
	}
}
