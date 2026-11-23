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
// Target: golib_x2cli (custom) -- The Go client of X2: the x2cli library, its loop, its tools and its tests
// Source: go/x2/field.go
//
// Field reads one field out of a message by its path, as lib_x2cli's field.cpp
// does, looking through the wrappers around the payload.  A wrapper exposes its
// own attributes under names that begin with @: a keyed message its key as
// @key, and a headers message each header as @<name>.  Every other path goes on
// to the message the wrapper carries.  An app's openacr message reads by the
// layout the schema loader holds for its type number.  A field that is not
// there reads as absent, with the reason.  A JSON or Avro body is not decoded
// here yet, and reads as unparsed.

package x2

import (
	"encoding/binary"
	"math"
	"strconv"
	"strings"

	"algox2/go/algo_lib"
	"algox2/go/gen/algo"
	"algox2/go/gen/lib_x2cli"
	x2gen "algox2/go/gen/x2"
	"algox2/go/lib_x2prot"
)

// fieldString returns a Fieldval that holds the string TEXT.
func fieldString(text []byte) lib_x2cli.Fieldval {
	return lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_string}, Str: string(text)}
}

// fieldAbsent returns a Fieldval that is absent for the reason ABSENT.
func fieldAbsent(absent uint8) lib_x2cli.Fieldval {
	return lib_x2cli.Fieldval{Absent: lib_x2cli.Absent{Value: absent}}
}

// FieldvalText returns VAL as the C++ code prints a lib_x2cli.Fieldval row, as
// x2read -field prints it.
func FieldvalText(val lib_x2cli.Fieldval) string {
	return "lib_x2cli.Fieldval" + algo_lib.Keyval("kind", lib_x2cli.Fieldkind_Print(val.Kind.Value)) +
		algo_lib.Keyval("absent", lib_x2cli.Absent_Print(val.Absent.Value)) +
		algo_lib.Keyval("i", strconv.FormatInt(val.I, 10)) + algo_lib.Keyval("d", algo_lib.Double(val.D)) +
		algo_lib.Keyval("str", val.Str)
}

// findHeader returns the header named NAME in HDR, a canonical header block of
// repeated u16 name-len, name, u32 value-len and value (lib_x2prot's
// HdrPairNext), and false when HDR holds none.  Names compare without regard to
// ASCII case, and a repeated name reads as its first.
func findHeader(hdr []byte, name string) ([]byte, bool) {
	for len(hdr) >= 2 {
		nl := int(binary.LittleEndian.Uint16(hdr))
		if len(hdr) < 2+nl+4 {
			break
		}
		hname := hdr[2 : 2+nl]
		vl := int(binary.LittleEndian.Uint32(hdr[2+nl:]))
		if len(hdr) < 2+nl+4+vl || vl < 0 {
			break
		}
		if strings.EqualFold(string(hname), name) {
			return hdr[2+nl+4 : 2+nl+4+vl], true
		}
		hdr = hdr[2+nl+4+vl:]
	}
	return nil, false
}

// openacrField reads the field at PATH of BODY, an app's openacr message whose
// type number on the cluster is MSGTYPE, by the layout LAYOUT, nil when the
// loader holds none (lib_x2cli's OpenacrField).  An unsigned integer and a
// string of bytes are read as a store cuts a key (lib_x2prot), and a signed
// integer, a bool and a float are decoded here, once the field lies inside the
// body.
func openacrField(body []byte, msgtype uint32, layout *schemaEntry, path string) lib_x2cli.Fieldval {
	if layout == nil || layout.msg.Ctype == "" {
		return fieldAbsent(lib_x2cli.Absent_unparsed)
	}
	var row *lib_x2prot.Msgfield
	for i := range layout.fields {
		if row == nil && layout.fields[i].Name() == path {
			row = &layout.fields[i]
		}
	}
	if row == nil {
		return fieldAbsent(lib_x2cli.Absent_missing)
	}
	// the reads below check the header's type against the field's, and a
	// record reaches the app under the app's own number
	msg := append([]byte(nil), body...)
	binary.LittleEndian.PutUint32(msg, msgtype)
	fld := lib_x2prot.OpenacrFieldFill(*row, msgtype)
	ln := int64(min(uint64(binary.LittleEndian.Uint32(msg[4:])), uint64(len(msg))))
	fixed := fld.Fldtype.Value == algo.Fldtype_fixed
	inside := fld.Offset >= 0 && fld.Width >= 0 && int64(fld.Offset)+int64(fld.Width) <= ln
	var at []byte
	if inside {
		at = msg[fld.Offset : fld.Offset+fld.Width]
	}
	unparsed := fieldAbsent(lib_x2cli.Absent_unparsed)
	arg := fld.Arg
	switch {
	case lib_x2prot.IndexfldIntQ(&fld):
		if id, ok := lib_x2prot.IndexfldIdMaybe(&fld, msg); ok {
			return lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_int_}, I: int64(id)}
		}
		return unparsed
	case fixed && (arg == "i8" || arg == "i16" || arg == "i32" || arg == "i64") && fld.Width >= 1 && fld.Width <= 8:
		if at == nil {
			return unparsed
		}
		var raw uint64
		for i := range at {
			raw |= uint64(at[i]) << (8 * i)
		}
		shift := 64 - uint(fld.Width)*8
		return lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_int_}, I: int64(raw<<shift) >> shift}
	case fixed && arg == "bool" && fld.Width == 1:
		if at == nil {
			return unparsed
		}
		var i int64
		if at[0] != 0 {
			i = 1
		}
		return lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_bool_}, I: i}
	case fixed && (arg == "f32" || arg == "float" || arg == "f64" || arg == "double") && (fld.Width == 4 || fld.Width == 8):
		if at == nil {
			return unparsed
		}
		d := float64(math.Float32frombits(binary.LittleEndian.Uint32(at)))
		if fld.Width == 8 {
			d = math.Float64frombits(binary.LittleEndian.Uint64(at))
		}
		return lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_float_}, D: d}
	case lib_x2prot.IndexfldBytesQ(&fld):
		if key, ok := lib_x2prot.IndexfldKeyMaybe(&fld, msg); ok {
			return fieldString(key)
		}
		return unparsed
	}
	return fieldAbsent(lib_x2cli.Absent_mismatch)
}

// findField reads PATH out of MSG on client C, looking through every wrapper on
// the way (lib_x2cli's FindField).
func (s *Schema) findField(c *Client, msg []byte, path string) lib_x2cli.Fieldval {
	attr := strings.HasPrefix(path, "@")
	attrname := strings.TrimPrefix(path, "@")
	for {
		if len(msg) < 8 {
			return fieldAbsent(lib_x2cli.Absent_missing)
		}
		var keyed x2gen.KeyedMsg
		var headers x2gen.HeadersMsg
		var dated x2gen.EventTimeMsg
		var raw x2gen.RawMsg
		var text x2gen.TextMsg
		var payload []byte
		switch binary.LittleEndian.Uint32(msg) {
		case x2gen.KeyedMsg_Type:
			if keyed.Decode(msg) != nil {
				return fieldAbsent(lib_x2cli.Absent_unparsed)
			}
			if attr && attrname == "key" {
				return fieldString(keyed.Key)
			}
			payload = keyed.Payload
		case x2gen.HeadersMsg_Type:
			if headers.Decode(msg) != nil {
				return fieldAbsent(lib_x2cli.Absent_unparsed)
			}
			if value, ok := findHeader(headers.Hdr, attrname); attr && ok {
				return fieldString(value)
			}
			payload = headers.Payload
		case x2gen.EventTimeMsg_Type:
			if dated.Decode(msg) != nil {
				return fieldAbsent(lib_x2cli.Absent_unparsed)
			}
			payload = dated.Payload
		default:
			switch {
			case attr:
				return fieldAbsent(lib_x2cli.Absent_missing)
			case binary.LittleEndian.Uint32(msg) == x2gen.RawMsg_Type && raw.Decode(msg) == nil:
				if path == "" {
					return fieldString(raw.Data)
				}
				return fieldAbsent(lib_x2cli.Absent_missing)
			case binary.LittleEndian.Uint32(msg) == x2gen.TextMsg_Type && text.Decode(msg) == nil:
				if path == "" {
					return fieldString(text.Data)
				}
				return fieldAbsent(lib_x2cli.Absent_missing)
			}
			if apptype := c.AppmsgClusterType(msg); apptype != 0 {
				// an app's message: its type number names a record on
				// /sys/schema, and the record names the layout
				var layout *schemaEntry
				if record := s.entries[lib_x2prot.GetAppmsgSchemaId(apptype)]; record != nil && record.state == schemaKnown {
					layout = s.entries[record.layoutId]
				}
				return openacrField(msg, apptype, layout, path)
			}
			// a JSON, Avro or protobuf body is not decoded here, and every
			// other message is no payload format a field read reads
			return fieldAbsent(lib_x2cli.Absent_unparsed)
		}
		// a wrapper carries one message
		if len(payload) < 8 || int(binary.LittleEndian.Uint32(payload[4:])) > len(payload) {
			return fieldAbsent(lib_x2cli.Absent_missing)
		}
		msg = payload[:binary.LittleEndian.Uint32(payload[4:])]
	}
}

// Field returns the field at PATH of MSG, a message the app read on client C, a
// payload or a wrapper around one, with the value as WANT asks for it: a
// lib_x2cli.Fieldkind_ value, or Fieldkind_any for any type (lib_x2cli's
// FieldGet).  A field reads as absent, with the reason, when no field is at the
// path, when its value is of another type or is no scalar, and when the payload
// does not decode.  An app's openacr message reads by the layout the loader
// holds for its type number, and the loader holds a record back until that
// layout settles, so a record the app is handed never waits for one.
func (s *Schema) Field(c *Client, msg []byte, path string, want uint8) lib_x2cli.Fieldval {
	ret := s.findField(c, msg, path)
	if ret.Absent.Value == lib_x2cli.Absent_none && want != lib_x2cli.Fieldkind_any && ret.Kind.Value != want {
		ret = fieldAbsent(lib_x2cli.Absent_mismatch)
	}
	return ret
}
