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
// Source: go/lib_x2prot/schema.go
//
// Package lib_x2prot holds the rules of the C++ lib_x2prot that the Go client
// and its tools share, under the C++ names: the id of a payload schema, and the
// first row of an app's openacr layout.  Each rule is the C++ one, and its unit
// test holds values that a C++ run printed.  The package holds no socket, clock
// or goroutine, so the x2cli library may import it.

package lib_x2prot

import (
	"crypto/sha256"
	"strconv"
	"strings"

	"algox2/go/algo_lib"
	"algox2/go/gen/x2"
)

// GetSchemaId returns the id of the schema of kind KIND, an x2.Schemakind
// value, message name NAME and text TEXT (lib_x2prot::GetSchemaId): the first
// 128 bits of SHA-256 over the kind's byte, the name, one zero byte and the
// text.  The zero byte keeps a name from running into the text.
func GetSchemaId(kind uint8, name, text string) x2.SchemaId {
	buf := make([]byte, 0, 2+len(name)+len(text))
	buf = append(buf, kind)
	buf = append(buf, name...)
	buf = append(buf, 0)
	buf = append(buf, text...)
	sum := sha256.Sum256(buf)
	var ret x2.SchemaId
	copy(ret.Value.Value[:], sum[:16])
	return ret
}

// SchemaIdText returns ID as x2.SchemaId prints it, the key /sys/schema stores
// the schema under.
func SchemaIdText(id x2.SchemaId) string {
	return algo_lib.Uuid(id.Value.Value)
}

// Msg is the gendb.msg row of an openacr layout: the ctype the layout lays out,
// the header that frames the message, the app's type number of the message, and
// its fixed length in bytes.
type Msg struct {
	Ctype      string
	Payloadhdr string
	Type       uint64
	Len        int32
}

// GetOpenacrFirstRow returns the first row of the openacr layout TEXT, its
// gendb.msg row: the text up to its first newline, or all of it when it holds
// none (lib_x2prot::GetOpenacrFirstRow).
func GetOpenacrFirstRow(text string) string {
	if eol := strings.IndexByte(text, '\n'); eol >= 0 {
		return text[:eol]
	}
	return text
}

// ReadMsg returns the gendb.msg row that LINE holds, and false when LINE holds
// no gendb.msg row or a type or length that does not read as its number, as
// gendb::Msg_ReadStrptrMaybe refuses it.
func ReadMsg(line string) (Msg, bool) {
	tup := algo_lib.ReadTuple(line)
	ret := Msg{Ctype: tup.Get("ctype"), Payloadhdr: tup.Get("payloadhdr")}
	ok := tup.Head == "gendb.msg"
	if v := tup.Get("type"); ok && v != "" {
		n, err := strconv.ParseUint(v, 10, 64)
		ret.Type, ok = n, err == nil
	}
	if v := tup.Get("len"); ok && v != "" {
		n, err := strconv.ParseInt(v, 10, 32)
		ret.Len, ok = int32(n), err == nil
	}
	return ret, ok
}
