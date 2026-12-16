// Copyright (C) 2024,2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2014-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: lib_json (lib) -- Full json support library
// Exceptions: NO
// Source: cpp/lib/lib_json.cpp
//

#include "include/algo.h"
#include <cmath>
#include <charconv>

static void JsonParseError(lib_json::FParser &parser, strptr info) {
    if (lib_json::JsonParseOkQ(parser)) {
        parser.state      = lib_json_FParser_state_err;
        parser.err_info   = info;
        parser.err_offset = parser.offset + parser.ind;
    }
}

// Check that a node of TYPE may be created under PARENT.
// A field goes under an object; a value goes under an array, under an empty field,
// or at the root.  ind_objfld refuses the value of a second field of one name.
// The tree is at most 512 node levels deep (256 levels of JSON, since every
// object member is a field node above its value), so a reader of untrusted JSON
// holds a bounded tree whatever the input nests.
inline bool NodeParentingRulesOkQ(lib_json::FNode *parent, lib_json_FNode_type_Enum type) {
    bool ok = false;
    bool isfield = type == lib_json_FNode_type_field;
    ok     |= parent == NULL && type != lib_json_FNode_type_field;
    ok     |= (parent && parent->type == lib_json_FNode_type_array  && !isfield);
    ok     |= (parent && parent->type == lib_json_FNode_type_field  && !isfield && !c_child_N(*parent));
    ok     |= (parent && parent->type == lib_json_FNode_type_object && isfield);
    ok     &= !parent || parent->depth < 511;
    return ok;
}

// Create a node of TYPE with VALUE under PARENT (the root when PARENT is NULL),
// and index it.  Do not check hierarchy rules.
// Return the node, or NULL when its index refuses it (a second field of one
// name under an object); the refused node is deleted.
static lib_json::FNode *qNewNode(lib_json::FNode *parent, lib_json_FNode_type_Enum type, strptr value) {
    lib_json::FNode *node = &lib_json::node_Alloc();
    node->p_parent         = parent ? parent : node;
    node->depth            = parent ? parent->depth + 1 : 0;
    node->type             = type;
    node->value            = value;
    if (!node_XrefMaybe(*node)) {
        node_Delete(*node);
        node = NULL;
    }
    return node;
}

// Create new node
// enforce hierarchy rules
lib_json::FNode &lib_json::NewNode(lib_json::FNode *parent, lib_json_FNode_type_Enum type, strptr field) {
    bool ok = NodeParentingRulesOkQ(parent,type);
    vrfy(ok, tempstr()<<"lib_json.bad_node_nesting"
         <<Keyval("type", ((u32)type))
         <<Keyval("parent",(parent?type_ToCstr(*parent):"NULL"))
         <<Keyval("comment","Bad combination of field types, or nesting over 512 nodes"));
    lib_json::FNode *node = qNewNode(parent,type,field);
    vrfy(node, algo_lib::_db.errtext);
    return *node;
}

// PARENT    parent node or NULL
// TYPE      node type
// VALUE     node value where applicable (only for field, string, number)
lib_json::FNode &lib_json::NewNode(lib_json::FNode *parent, lib_json_FNode_type_Enum type) {
    return NewNode(parent,type,strptr());
}

// PARENT    parent node or NULL
// TYPE      node type
// VALUE     node value where applicable (only for field, string, number)
// Construct 2 nodes, a "field" node named FIELD, and its value of type TYPE.
// Return the VALUE.
lib_json::FNode &lib_json::NewFieldVal(lib_json::FNode *parent, lib_json_FNode_type_Enum type, strptr field) {
    bool is_obj = parent && parent->type == lib_json_FNode_type_object;
    vrfy(is_obj == !!elems_N(field),"wrong use of field name");
    if (is_obj) {
        parent = qNewNode(parent,lib_json_FNode_type_field,field);
    }
    lib_json::FNode *node = qNewNode(parent, type, strptr());
    vrfy(node, algo_lib::_db.errtext);
    return *node;
}

lib_json::FNode &lib_json::NewFieldNode(lib_json::FNode *parent, strptr field) {
    // note: not smart!
    return NewNode(parent,lib_json_FNode_type_field,field);
}

lib_json::FNode &lib_json::NewObjectNode(lib_json::FNode *parent, strptr field DFLTVAL(strptr())) {
    return NewFieldVal(parent, lib_json_FNode_type_object, field);
}

lib_json::FNode &lib_json::NewArrayNode(lib_json::FNode *parent, strptr field DFLTVAL(strptr())) {
    return NewFieldVal(parent, lib_json_FNode_type_array, field);
}

lib_json::FNode &lib_json::NewStringNode(lib_json::FNode *parent, strptr field DFLTVAL(strptr()), strptr value DFLTVAL(strptr())) {
    lib_json::FNode &node = NewFieldVal(parent, lib_json_FNode_type_string, field);
    node.value = value;
    return node;
}

lib_json::FNode &lib_json::NewNumberNode(lib_json::FNode *parent, strptr field DFLTVAL(strptr()), strptr value DFLTVAL(strptr("0"))) {
    lib_json::FNode &node = NewFieldVal(parent, lib_json_FNode_type_number, field);
    node.value = value;
    return node;
}

lib_json::FNode &lib_json::NewBoolNode(lib_json::FNode *parent, strptr field DFLTVAL(strptr()), bool value DFLTVAL(true)) {
    lib_json::FNode *node(NULL);
    if (value){
        node = &NewFieldVal(parent, lib_json_FNode_type_true, field);
    } else {
        node = &NewFieldVal(parent, lib_json_FNode_type_false, field);
    }
    return *node;
}


// add new node as child of current node (or as root node)
// NULL on error
static lib_json::FNode *JsonNodeAdd(lib_json::FParser &parser, lib_json_FNode_type_Enum type, strptr value=strptr()) {
    lib_json::FNode *node = NodeParentingRulesOkQ(parser.node,type) ? qNewNode(parser.node,type,value) : NULL;
    if (!node) {
        JsonParseError(parser,"misplaced value, duplicate field or nesting too deep");
    } else if (!parser.root_node) {
        parser.root_node = node;
        parser.node      = node;
    }
    return node;
}

// move one level up in tree
static void JsonUp(lib_json::FParser &parser) {
    if (parser.node) {
        parser.node = (parser.node->p_parent != parser.node ? parser.node->p_parent : NULL);
    } else {
        JsonParseError(parser,"closing curly brace or bracket has no opening match");
    }
}

// Open object
static void JsonObjectOpen(lib_json::FParser &parser) {
    parser.node = JsonNodeAdd(parser,lib_json_FNode_type_object);
    parser.need_comma = false;
    parser.have_comma = false;
}

// Close object
static void JsonObjectClose(lib_json::FParser &parser) {
    if (!parser.need_comma && parser.have_comma) {
        JsonParseError(parser,"value expected");
        return;
    }
    if (parser.node && parser.node->type == lib_json_FNode_type_field) {
        if (!c_child_N(*parser.node)) {
            JsonParseError(parser,"field value expected");
            return;
        }
        JsonUp(parser);
    }
    if (parser.node && parser.node->type == lib_json_FNode_type_object) {
        parser.need_comma = true;
        parser.have_comma = false;
        JsonUp(parser);
    } else {
        JsonParseError(parser,"closing curly brace mismatch");
    }
}

// Open array
static void JsonArrayOpen(lib_json::FParser &parser) {
    parser.node = JsonNodeAdd(parser,lib_json_FNode_type_array);
    parser.need_comma = false;
    parser.have_comma = false;
}

// Close array
static void JsonArrayClose(lib_json::FParser &parser) {
    if (!parser.need_comma && parser.have_comma) {
        JsonParseError(parser,"value expected");
        return;
    }
    if (parser.node && parser.node->type == lib_json_FNode_type_array) {
        parser.need_comma = true;
        parser.have_comma = false;
        JsonUp(parser);
    } else {
        JsonParseError(parser,"closing bracket mismatch");
    }
}

// New field
static void JsonField(lib_json::FParser &parser) {
    if (!parser.need_colon) {
        JsonParseError(parser,"unexpected colon");
    }
    parser.need_colon = false;
    if (!parser.node || !(parser.node->type == lib_json_FNode_type_field)) {
        JsonParseError(parser,"unexpected colon");
    }
}

// Next element
static void JsonNextElem(lib_json::FParser &parser) {
    if (!parser.need_comma) {
        JsonParseError(parser,"unexpected comma");
        return;
    }
    parser.need_comma = false;
    parser.have_comma = true;
    if (parser.node && parser.node->type == lib_json_FNode_type_field) {
        JsonUp(parser);
    }
    bool ok = parser.node
        && (parser.node->type == lib_json_FNode_type_object
            || parser.node->type == lib_json_FNode_type_array);
    if (!ok) {
        JsonParseError(parser,"unexpected comma");
    }
}

// Handle number
static void JsonNumber(lib_json::FParser &parser) {
    JsonNodeAdd(parser,lib_json_FNode_type_number,parser.value);
    parser.need_comma = true;
    parser.have_comma = false;
}

// Handle string
static void JsonString(lib_json::FParser &parser) {
    if (parser.node && parser.node->type == lib_json_FNode_type_object) {
        parser.node = JsonNodeAdd(parser,lib_json_FNode_type_field,parser.value);
        parser.need_colon = true;
    } else {
        JsonNodeAdd(parser,lib_json_FNode_type_string,parser.value);
        parser.need_comma = true;
        parser.have_comma = false;
    }
}

// Handle token
static void JsonToken(lib_json::FParser &parser) {
    if (parser.value == "true") {
        JsonNodeAdd(parser,lib_json_FNode_type_true);
        parser.need_comma = true;
        parser.have_comma = false;
    } else if (parser.value == "false") {
        JsonNodeAdd(parser,lib_json_FNode_type_false);
        parser.need_comma = true;
        parser.have_comma = false;
    } else if (parser.value == "null") {
        JsonNodeAdd(parser,lib_json_FNode_type_null);
        parser.need_comma = true;
        parser.have_comma = false;
    } else if (parser.value == "throw" && !parser.root_node) {
        parser.state = lib_json_FParser_state_sec_line;
    } else {
        JsonParseError(parser,tempstr()<<"bad token: "<<parser.value);
    }
}

// Skip whitespace
static void JsonSkipWs(lib_json::FParser &parser) {
    for (; parser.ind<elems_N(parser.buf); ++parser.ind) {
        if (!algo_lib::WhiteCharQ(parser.buf[parser.ind])) {
            parser.state = lib_json_FParser_state_value;
            break;
        }
    }
}

// Parse number
static void JsonParseNumber(lib_json::FParser &parser) {
    bool done = !elems_N(parser.buf);
    i32  beg  = parser.ind;
    for (;parser.ind<elems_N(parser.buf); ++parser.ind) {
        if (!lib_json::JsonNumCharQ(parser.buf[parser.ind])) {
            done = true;
            break;
        }
    }
    ch_Addary(parser.value,RestFrom(FirstN(parser.buf,parser.ind),beg));
    if (done) {
        parser.state = lib_json_FParser_state_ws;
        JsonNumber(parser);
        ch_RemoveAll(parser.value);
    }
}

// Append codepoint C to OUT as UTF-8.  A codepoint above 10ffff appends nothing.
// todo check and not encode:
// d800-dfff  : UTF-16 surrogate pairs, which UTF-8/UTF-32 may not encode.
// fdd0-fdef  : Non-characters.
// xfffe-xffff: Unassigned (x from 0 to 10 hex): fffe-ffff, 1fffe-1ffff, etc.
void lib_json::Utf8Encode(u32 c, cstring &out) {
    if (c<0x80) {
        out << char(c);
    } else if (c<0x0800) {
        out << char((c>>6&0x1f)|0xc0)  << char((c&0x3f)|0x80);
    } else if (c<0x010000) {
        out << char((c>>12&0x0f)|0xe0) << char((c>>6&0x3f)|0x80)  << char((c>>0&0x3f)|0x80);
    } else if (c<0x110000) {
        out << char((c>>18&0x07)|0xf0) << char((c>>12&0x3f)|0x80) << char((c>>6&0x3f)|0x80) << char((c>>0&0x3f)|0x80);
    }
    // 10ffff is the highest defined codepoint
}

// Read the codepoint at POS in S into C, move POS past it, and return whether S holds a
// valid UTF-8 sequence there (algo::Utf8SeqLen).  An ASCII byte is its own codepoint.
bool lib_json::Utf8Decode(strptr s, int &pos, u32 &c) {
    int n = pos < s.n_elems && u8(s[pos]) < 0x80 ? 1 : algo::Utf8SeqLen(s, pos);
    c = n > 0 ? u32(u8(s[pos]) & (n == 1 ? 0x7f : 0x7f >> n)) : 0;
    for (int j = 1; j < n; j++) {
        c = (c << 6) | u32(u8(s[pos + j]) & 0x3f);
    }
    pos += n;
    return n > 0;
}

// expect low surrogate backslash
static void JsonParseStringSurrogate1(lib_json::FParser &parser) {
    if (parser.ind<elems_N(parser.buf)) {
        if (parser.buf[parser.ind++] == '\\') {
            parser.state = lib_json_FParser_state_str_usurr2;
        } else {
            JsonParseError(parser,"UTF-16: low surrogate expected");
        }
    }
}

// expect low surrogate u
static void JsonParseStringSurrogate2(lib_json::FParser &parser) {
    if (parser.ind<elems_N(parser.buf)) {
        if (parser.buf[parser.ind++] == 'u') {
            parser.state = lib_json_FParser_state_str_uesc;
            parser.uesc_need = 4;
        } else {
            JsonParseError(parser,"UTF-16: low surrogate expected");
        }
    }
}

// parse unicode string escape
static void JsonParseStringUnicode(lib_json::FParser &parser) {
    bool ok = true;
    for (;ok && parser.uesc_need && parser.ind<elems_N(parser.buf);--parser.uesc_need,++parser.ind) {
        u8 dig = 0;
        ok &= algo::ParseHex1(parser.buf[parser.ind],dig) == 1;
        parser.uesc_value <<= 4;
        parser.uesc_value  |= dig;
    }
    if (!ok) {
        tempstr info("unrecognized character within unicode char escape: code \\x");
        u64_PrintHex(parser.buf[parser.ind-1],info,2,false,true);
        JsonParseError(parser,info);
        return;
    }
    if (!parser.uesc_need) {
        // decode utf-16
        if (parser.uesc_value<0xd800) {
            // BMP chars
            lib_json::Utf8Encode(parser.uesc_value,parser.value);
            parser.uesc_value = 0;
            parser.state = lib_json_FParser_state_str;
        } else if (parser.uesc_value<0xdc00) {
            // high surrogate
            parser.state = lib_json_FParser_state_str_usurr1;
        } else if (parser.uesc_value<0xe000) {
            // low surrogate, unexpected
            tempstr info("UTF-16: unexpected low surrogate: \\u");
            u64_PrintHex(parser.uesc_value,info,4,false,true);
            JsonParseError(parser,info);
        } else if (parser.uesc_value<0x10000) {
            // rest BMP chars
            lib_json::Utf8Encode(parser.uesc_value,parser.value);
            parser.uesc_value = 0;
            parser.state = lib_json_FParser_state_str;
        } else if ((parser.uesc_value&0xfc00) == 0xdc00) {
            // high word - high surrogate, low word - low surrogate
            u32 value = parser.uesc_value>>6&0x03fffc00;
            value    += parser.uesc_value&0xffff;
            value    -= 0x35FDC00;
            lib_json::Utf8Encode(value,parser.value);
            parser.uesc_value = 0;
            parser.state = lib_json_FParser_state_str;
        } else {
            // error, not a low surrogate
            tempstr info("UTF-16: bad low surrogate: \\u");
            u64_PrintHex(parser.uesc_value&0xffff,info,4,false,true);
            JsonParseError(parser,info);
        }
    }
}

// parse string escape
static void JsonParseStringEscape(lib_json::FParser &parser) {
    if (parser.ind<elems_N(parser.buf)) {
        parser.state = lib_json_FParser_state_str;
        switch (parser.buf[parser.ind]) {
        case '"' :
        case '\\':
        case '/' : parser.value << parser.buf[parser.ind]; break;
        case 'b' : parser.value << '\b';     break;
        case 'f' : parser.value << '\f';     break;
        case 'n' : parser.value << '\n';     break;
        case 'r' : parser.value << '\r';     break;
        case 't' : parser.value << '\t';     break;
        case 'u' : parser.state = lib_json_FParser_state_str_uesc; parser.uesc_need = 4; break;
        default  : {
            tempstr info;
            info << "unrecognized string escape character: code \\x";
            u64_PrintHex(parser.buf[parser.ind],info,2,false,true);
            JsonParseError(parser,info);
            return;
        }
        }
        ++parser.ind;
    }
}

// parse string
static void JsonParseString(lib_json::FParser &parser) {
    bool done = false;
    for (; !done && parser.ind<elems_N(parser.buf); ++parser.ind) {
        switch(parser.buf[parser.ind]) {
        case '\\': parser.state = lib_json_FParser_state_str_esc; ++parser.ind; return; // return immediately
        case '"' : done = true;                            break;
        default  : parser.value << parser.buf[parser.ind]; break;
        }
    }
    if (done) {
        parser.state = lib_json_FParser_state_ws;
        JsonString(parser);
        ch_RemoveAll(parser.value);
    }
}

// parse token
static void JsonParseToken(lib_json::FParser &parser) {
    bool done = !elems_N(parser.buf);
    i32 beg = parser.ind;
    for (;parser.ind<elems_N(parser.buf); ++parser.ind) {
        if (!algo_lib::AlphaCharQ(parser.buf[parser.ind])) {
            done = true;
            break;
        }
    }
    ch_Addary(parser.value,RestFrom(FirstN(parser.buf,parser.ind),beg));
    if (done) {
        parser.state = lib_json_FParser_state_ws;
        JsonToken(parser);
        ch_RemoveAll(parser.value);
    }
}

// parse security line
static void JsonParseSecLine(lib_json::FParser &parser) {
    bool done = !elems_N(parser.buf);
    for (;parser.ind<elems_N(parser.buf); ++parser.ind) {
        if (parser.buf[parser.ind] == ';') {
            ++parser.ind;
            done = true;
            break;
        }
    }
    if (done) {
        parser.state = lib_json_FParser_state_ws;
    }
}

// parse value
static void JsonParseValue(lib_json::FParser &parser) {
    if (parser.ind<elems_N(parser.buf)) {
        char c = parser.buf[parser.ind];
        bool ok = !parser.need_comma || c==',' || c==']' || c=='}';
        if (!ok) {
            JsonParseError(parser,"comma expected");
            return;
        }
        ok = !parser.need_colon || c==':';
        if (!ok) {
            JsonParseError(parser,"colon expected");
            return;
        }
        switch(c) {
        case '{':   ++parser.ind; parser.state = lib_json_FParser_state_ws; JsonObjectOpen(parser);  break;
        case '}':   ++parser.ind; parser.state = lib_json_FParser_state_ws; JsonObjectClose(parser); break;
        case '[':   ++parser.ind; parser.state = lib_json_FParser_state_ws; JsonArrayOpen(parser);   break;
        case ']':   ++parser.ind; parser.state = lib_json_FParser_state_ws; JsonArrayClose(parser);  break;
        case '"':   ++parser.ind; parser.state = lib_json_FParser_state_str;                         break;
        case ':':   ++parser.ind; parser.state = lib_json_FParser_state_ws; JsonField(parser);       break;
        case ',':   ++parser.ind; parser.state = lib_json_FParser_state_ws; JsonNextElem(parser);    break;
        default :
            if (lib_json::JsonFirstNumCharQ(parser.buf[parser.ind])) {
                parser.state = lib_json_FParser_state_number;
            } else                                           { parser.state = lib_json_FParser_state_token; }
            break;
        }
    }
}

// dispatch to parser routine
static void JsonParseDispatch(lib_json::FParser &parser) {
    switch (parser.state) {
    case lib_json_FParser_state_ws        : JsonSkipWs(parser);                break;
    case lib_json_FParser_state_value     : JsonParseValue(parser);            break;
    case lib_json_FParser_state_number    : JsonParseNumber(parser);           break;
    case lib_json_FParser_state_str       : JsonParseString(parser);           break;
    case lib_json_FParser_state_str_esc   : JsonParseStringEscape(parser);     break;
    case lib_json_FParser_state_str_uesc  : JsonParseStringUnicode(parser);    break;
    case lib_json_FParser_state_str_usurr1: JsonParseStringSurrogate1(parser); break;
    case lib_json_FParser_state_str_usurr2: JsonParseStringSurrogate2(parser); break;
    case lib_json_FParser_state_token     : JsonParseToken(parser);            break;
    case lib_json_FParser_state_sec_line  : JsonParseSecLine(parser);          break;
    case lib_json_FParser_state_err       : parser.ind = elems_N(parser.buf);  break; // blackhole
    default: vrfy_(0);
    }
}

inline bool ScalarNodeQ(lib_json::FNode &node) {
    return node.type != lib_json_FNode_type_field
        && node.type != lib_json_FNode_type_array
        && node.type != lib_json_FNode_type_object;
}

// Parse JSON text into a tree according to ECMA-404.  Call repeatedly with new
// data portions; usable directly as a read hook.
//
// PARSER    parser handle
// BUF       input buffer; non-zero-length parses a new portion, zero-length
//           finalizes and checks completeness
// RETURN    true for OK, false for parse error
//
// After finalization the root node is parser.root_node.  The parser destructor
// deletes the tree; to detach it set parser.root_node=NULL.
bool lib_json::JsonParse(lib_json::FParser &parser, strptr buf) {
    parser.buf = buf;
    parser.ind = 0;
    do {
        // at least one time to finalize
        JsonParseDispatch(parser);
    } while (parser.ind<elems_N(parser.buf));
    // check final state
    bool ok = elems_N(parser.buf)
        || (parser.state == lib_json_FParser_state_ws
            && (!parser.node  || (parser.node == parser.root_node && ScalarNodeQ(*parser.node))));
    if (!ok) {
        JsonParseError(parser,"unexpected end of input");
    }
    // advance offset
    parser.offset += elems_N(parser.buf);
    return lib_json::JsonParseOkQ(parser);
}

// AMC cleanup function - automatically delete parsed JSON tree
void lib_json::root_node_Cleanup(lib_json::FParser& parent) {
    if (parent.root_node) {
        node_Delete(*parent.root_node);
        parent.root_node = NULL;
    }
}

// Delete the tree PARSER holds and give PARSER the state of a new parser, so one parser
// reads one text after another (JsonParse) or takes a tree built without text.
void lib_json::JsonParseReset(lib_json::FParser &parser) {
    lib_json::FParser_Uninit(parser);
    lib_json::FParser_Init(parser);
    parser.buf = algo::strptr();
    ch_RemoveAll(parser.value);
    ch_RemoveAll(parser.err_info);
}

// Write STR to OUT as a JSON string, quotes included.  Solidus need not be
// escaped when printing, only when parsing.  JSON text is Unicode, so a byte of
// STR that begins no valid UTF-8 sequence is written as U+FFFD, which keeps OUT
// parseable; a valid sequence is copied as is.  A run of bytes that go out as
// themselves (0x20 to 0x7f but quote and backslash) is copied in one append, since
// most strings are such a run and a call per byte cost the most of a span's write.
void lib_json::JsonSerializeString(algo::strptr str, algo::cstring &out) {
    out << '"';
    lib_json::JsonSerializeStringBody(str, out);
    out << '"';
}

// Write STR to OUT as the inside of a JSON string, escaped as JsonSerializeString escapes it,
// with no quotes, so a caller writes one JSON string from several parts.
void lib_json::JsonSerializeStringBody(algo::strptr str, algo::cstring &out) {
    int i = 0;
    while (i < elems_N(str)) {
        int run = i;
        while (run < elems_N(str) && u8(str[run]) >= 0x20 && u8(str[run]) < 0x80 && str[run] != '"' && str[run] != '\\') {
            run++;
        }
        out << algo::strptr(str.elems + i, run - i);
        i = run;
        int seq_len = i < elems_N(str) ? algo::Utf8SeqLen(str, i) : 0;
        char c = i < elems_N(str) ? str[i] : 0;
        if (i == elems_N(str)) {
            // the run reached the end of STR
        } else if (seq_len > 0) {
            out << algo::strptr(str.elems + i, seq_len);
        } else if (u8(c) >= 0x80) {
            out << "\\uFFFD";
        } else {
            switch (c) {
            case '"' :  out << '\\' << c; break;
            case '\\':  out << '\\' << c; break;
            case '\b':  out << "\\b";    break;
            case '\f':  out << "\\f";    break;
            case '\n':  out << "\\n";    break;
            case '\r':  out << "\\r";    break;
            case '\t':  out << "\\t";    break;
            default  :  if (c & ~0x1f) {
                    out << c;
                } else {
                    // escape control chars
                    out << "\\u";
                    u64_PrintHex(c,out,4,false,true);
                }
                break;
            }
        }
        i += i == elems_N(str) ? 0 : seq_len > 0 ? seq_len : 1;
    }
}

// -----------------------------------------------------------------------------

// Append the ssim tuple TUPLE to OUT as one JSON object with no whitespace: key "@type"
// holds the head, then each attribute in order, its name the key.  A nonzero byte i of
// BARE says attribute i's value is JSON text already (a number, true, false or an object)
// and goes out as it is; every other value, and each one past BARE's end, is a JSON string.
// The caller that knows the schema decides BARE; a caller that does not passes it empty.
void lib_json::TupleToJson(algo::Tuple &tuple, algo::aryptr<u8> bare, algo::cstring &out) {
    out << "{\"@type\":";
    lib_json::JsonSerializeString(tuple.head.value, out);
    ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
        out << ",";
        lib_json::JsonSerializeString(attr.name, out);
        out << ":";
        if (ind_curs(attr).index < elems_N(bare) && bare[ind_curs(attr).index]) {
            out << attr.value;
        } else {
            lib_json::JsonSerializeString(attr.value, out);
        }
    }ind_end;
    out << "}";
}

// -----------------------------------------------------------------------------

// The JSON forms of a scalar: each row of dmmeta.jsonform is one way to print a scalar as
// JSON, and JsonForm<Form> prints a typed value in form <form>.  Code amc generates calls
// it for a protobuf field; the row's hook (jsonform_<form>_print) calls it for a value
// whose form is read at run time (lib_avro's FAvscalar.p_jsonform, resolved as the codec
// table loads, and lib_parquet through it).  A form no
// generated code prints (null, uint, decimal, binary) has its hook alone.
//
// Append VALUE to OUT as true or false.
void lib_json::JsonFormBool(algo::cstring &out, bool value) {
    out << (value ? "true" : "false");
}

// Append VALUE to OUT as a JSON number: a signed integer in decimal.
void lib_json::JsonFormInt(algo::cstring &out, i64 value) {
    out << value;
}

// Append VALUE to OUT as a decimal string, as proto3 writes a 64-bit integer, since a JSON
// number holds 53 bits exactly.
void lib_json::JsonFormQuoted(algo::cstring &out, i64 value) {
    out << '"' << value << '"';
}

// Append the unsigned VALUE to OUT as a decimal string.
void lib_json::JsonFormQuoted(algo::cstring &out, u64 value) {
    out << '"' << value << '"';
}

// Append VALUE to OUT as a JSON number in the fewest digits that read back as the double,
// in plain or scientific notation, whichever is shorter (1.5, 2, 1e+100).  JSON has no NaN
// or infinity, so they print as the strings "NaN", "Infinity" and "-Infinity", as proto3
// JSON writes them.
void lib_json::JsonFormReal(algo::cstring &out, double value) {
    char buf[64];
    if (value != value) {
        out << "\"NaN\"";
    } else if (std::isinf(value)) {
        out << (value > 0 ? "\"Infinity\"" : "\"-Infinity\"");
    } else {
        std::to_chars_result res = std::to_chars(buf, buf + sizeof(buf), value);
        out << algo::strptr(buf, int(res.ptr - buf));
    }
}

// Append VALUE to OUT as JsonFormReal of a double does, in the fewest digits that read back
// as the float.
void lib_json::JsonFormReal(algo::cstring &out, float value) {
    char buf[64];
    if (std::isfinite(value)) {
        std::to_chars_result res = std::to_chars(buf, buf + sizeof(buf), value);
        out << algo::strptr(buf, int(res.ptr - buf));
    } else {
        lib_json::JsonFormReal(out, double(value));
    }
}

// Append the UTF-8 text VALUE to OUT as a JSON string (JsonSerializeString).
void lib_json::JsonFormString(algo::cstring &out, algo::strptr value) {
    lib_json::JsonSerializeString(value, out);
}

// Append BYTES to OUT as a JSON string of their base64.
void lib_json::JsonFormBase64(algo::cstring &out, algo::memptr bytes) {
    out << '"';
    algo::strptr_PrintBase64(algo::memptr_ToStrptr(bytes), out);
    out << '"';
}

// Append BYTES to OUT as a JSON string of their lowercase hex, as OTLP JSON writes a trace
// or span id.
void lib_json::JsonFormHex(algo::cstring &out, algo::memptr bytes) {
    out << '"';
    algo::memptr_PrintHex(bytes, out);
    out << '"';
}

// A group prints by its members, and a codec read in parts by its walk events, so its value
// prints nothing.
void lib_json::jsonform_none_print(lib_json::Jsonval &val) {
    (void)val;
}

// Print null.
void lib_json::jsonform_null_print(lib_json::Jsonval &val) {
    *val.text << "null";
}

// Print VAL.i as a boolean (JsonFormBool).
void lib_json::jsonform_bool__print(lib_json::Jsonval &val) {
    lib_json::JsonFormBool(*val.text, val.i != 0);
}

// Print VAL.i as a signed integer (JsonFormInt).
void lib_json::jsonform_int__print(lib_json::Jsonval &val) {
    lib_json::JsonFormInt(*val.text, val.i);
}

// Print the 64 bits of VAL.i as an unsigned integer in decimal.
void lib_json::jsonform_uint_print(lib_json::Jsonval &val) {
    *val.text << u64(val.i);
}

// Print VAL.i as a decimal string (JsonFormQuoted).
void lib_json::jsonform_quoted_print(lib_json::Jsonval &val) {
    lib_json::JsonFormQuoted(*val.text, val.i);
}

// Print VAL.d as a float when VAL.f32, else as a double (JsonFormReal).
void lib_json::jsonform_real_print(lib_json::Jsonval &val) {
    if (val.f32) {
        lib_json::JsonFormReal(*val.text, float(val.d));
    } else {
        lib_json::JsonFormReal(*val.text, val.d);
    }
}

// Print the unscaled integer VAL.dec as a JSON number with VAL.scale places, every place
// printed (12.50).
void lib_json::jsonform_decimal_print(lib_json::Jsonval &val) {
    algo::PrintScaled(i128(val.dec), val.scale, *val.text);
}

// Print VAL.bytes as a JSON string of one character per byte, U+0000 to U+00FF, as Avro's
// JSON encoding writes bytes and fixed values: each byte reads back from its character.
void lib_json::jsonform_binary_print(lib_json::Jsonval &val) {
    algo::cstring text;
    for (int i = 0; i < elems_N(val.bytes); i++) {
        lib_json::Utf8Encode(u8(val.bytes[i]), text);
    }
    lib_json::JsonSerializeString(text, *val.text);
}

// Print VAL.bytes as a JSON string of UTF-8 text (JsonFormString).
void lib_json::jsonform_string_print(lib_json::Jsonval &val) {
    lib_json::JsonFormString(*val.text, val.bytes);
}

// Print VAL.bytes in base64 (JsonFormBase64).
void lib_json::jsonform_base64_print(lib_json::Jsonval &val) {
    lib_json::JsonFormBase64(*val.text, algo::strptr_ToMemptr(val.bytes));
}

// Print VAL.bytes in lowercase hex (JsonFormHex).
void lib_json::jsonform_hex_print(lib_json::Jsonval &val) {
    lib_json::JsonFormHex(*val.text, algo::strptr_ToMemptr(val.bytes));
}

// -----------------------------------------------------------------------------

// Write the comma W owes before a member or an item, if it owes one.
static void JsonSep(lib_json::JsonWriter &w) {
    if (w.sep) {
        *w.p_out << ",";
    }
    w.sep = false;
}

// Make W write onto the end of OUT, owing no comma.
void lib_json::JsonStart(lib_json::JsonWriter &w, algo::cstring &out) {
    w.p_out = &out;
    w.sep = false;
}

// Open an object when OBJ is set, else an array, as the next value of W.
void lib_json::JsonBegin(lib_json::JsonWriter &w, bool obj) {
    JsonSep(w);
    *w.p_out << (obj ? "{" : "[");
}

// Close the object, when OBJ is set, or the array that W has open.
void lib_json::JsonEnd(lib_json::JsonWriter &w, bool obj) {
    *w.p_out << (obj ? "}" : "]");
    w.sep = true;
}

// Write the member name NAME as a string; the member's value is next.
void lib_json::JsonKey(lib_json::JsonWriter &w, algo::strptr name) {
    JsonSep(w);
    lib_json::JsonSerializeString(name, *w.p_out);
    *w.p_out << ":";
}

// Write a member name from VALUE, the JSON text of a value: a string as it is, and any
// other value as a string of its text, since a JSON member name is a string.
void lib_json::JsonKeyValue(lib_json::JsonWriter &w, algo::strptr value) {
    JsonSep(w);
    if (value.n_elems > 0 && value.elems[0] == '"') {
        *w.p_out << value;
    } else {
        lib_json::JsonSerializeString(value, *w.p_out);
    }
    *w.p_out << ":";
}

// Start the next value of W, an item or a member's value: write the comma it owes, and
// return the text the caller appends the value to.
algo::cstring &lib_json::JsonValue(lib_json::JsonWriter &w) {
    JsonSep(w);
    w.sep = true;
    return *w.p_out;
}

// Serialize the JSON tree to text.
// NODE      root node to start from
// OUT       target string
// PRETTY    0 = compact; 1 = algo style pretty printer; 2 = standard (jq) style
// INDENT    level of indenting (for pretty-formatting)
void lib_json::JsonSerialize(lib_json::FNode* node, cstring &out, u32 pretty DFLTVAL(0), u32 indent DFLTVAL(0)) {
    if (node) {
        switch (node->type) {
        case lib_json_FNode_type_null  :    out<<"null";      break;
        case lib_json_FNode_type_true  :    out<<"true";      break;
        case lib_json_FNode_type_false :    out<<"false";     break;
        case lib_json_FNode_type_number:    out<<node->value; break;

        case lib_json_FNode_type_string: {
            JsonSerializeString(node->value,out);
            break;
        }

        case lib_json_FNode_type_field : {
            // silently omit malformed fields
            if (c_child_N(*node)==1) {
                JsonSerializeString(node->value,out);
                out<<':';
                // jq style: space after:
                if (pretty==2) {
                    out<<' ';
                }
                lib_json::JsonSerialize(c_child_Find(*node,0),out,pretty,indent);
            }
        } break;

        case lib_json_FNode_type_array:
        case lib_json_FNode_type_object: {
            out<< (node->type == lib_json_FNode_type_object ? '{' : '[');
            indent++;
            ind_beg(lib_json::node_c_child_curs, child, *node) {
                if (pretty) {
                    out<< '\n';
                    char_PrintNTimes(' ',out,indent*4);
                }
                // algo style: comma before element
                if (pretty!=2 && ind_curs(child).index > 0) {
                    out<<",";
                }
                lib_json::JsonSerialize(&child,out,pretty,indent);
                // jq style: comma after element
                if (pretty==2 && ind_curs(child).index < u32(c_child_N(*node)-1)) {
                    out<<",";
                }
            }ind_end;
            indent--;
            // newline: always there in algo format
            // only if non-empty object in jq format
            if (pretty==2 ? c_child_N(*node)>0 : pretty>0) {
                out<<'\n';
                char_PrintNTimes(' ',out,indent*4);
            }
            out<< (node->type == lib_json_FNode_type_object ? '}' : ']');
        } break;

        default:
            vrfy_(0);
        }
    }
}

// Return the text of ROOT, a tree that the caller built to print or send, and delete
// the tree.  PRETTY is JsonSerialize's.
tempstr lib_json::JsonSerializeDelete(lib_json::FNode &root, u32 pretty DFLTVAL(0)) {
    tempstr ret;
    lib_json::JsonSerialize(&root, ret, pretty);
    lib_json::node_Delete(root);
    return ret;
}

// Return the last line of TEXT that opens a JSON object, or an empty string.  A tool
// that prints one object as its answer logs its other lines around it.
tempstr lib_json::GetObjectLine(strptr text) {
    tempstr ret;
    ind_beg(algo::Line_curs, line, text) if (StartsWithQ(line, "{")) {
        ret = line;
    }ind_end;
    return ret;
}

// Return the value node of the field KEY of the JSON object MAP, or NULL when MAP
// is NULL or lacks it.  KEY is one key, which may hold a dot.  ind_objfld indexes
// the value node of a field, keyed by the object and the field's name.
lib_json::FNode *lib_json::FindMapValue(lib_json::FNode *map, strptr key) {
    return map ? lib_json::ind_objfld_Find(lib_json::FldKey(map, key)) : NULL;
}

// Add to the JSON object MAP the string VALUE under the key KEY: one object of a
// map from object key to value, which a tool prints for the objects that its
// rows ask for, or for those that a device holds.  A key that MAP holds with
// VALUE is the same object, met twice, as a route that a tool reads once for
// each gateway that shares its route table.  A key that MAP holds with another
// value is two objects with one key,
// which a reader of the map would see as one: print lib_json.map_dupkey, keep
// the first value, and set the exit code, so the run fails.
void lib_json::AddMapValue(lib_json::FNode &map, strptr key, strptr value) {
    lib_json::FNode *other = FindMapValue(&map, key);
    if (!other) {
        lib_json::NewStringNode(&map, key, value);
    } else if (other->value != value) {
        prerr("lib_json.map_dupkey"
              << Keyval("key", key)
              << Keyval("value", value)
              << Keyval("other", other->value)
              << Keyval("comment", "two objects of the map have this key"));
        algo_lib::_db.exit_code = 1;
    }
}

// Return, one per line, the keys of the map WANT whose value the map READ lacks
// or holds otherwise, then the keys of READ that WANT lacks: the drift between
// the objects that rows ask for and those that a device holds.  A terraform
// module that records one object per key computes the same drift, so a tool's
// check and the module agree.  An empty string means the maps agree.  WANT and READ are JSON objects of strings, or NULL for no map.
tempstr lib_json::GetMapDrift(lib_json::FNode *want, lib_json::FNode *read) {
    tempstr ret;
    if (want) {
        ind_beg(lib_json::node_c_child_curs, field, *want) {
            lib_json::FNode *own = FindMapValue(want, field.value);
            lib_json::FNode *other = FindMapValue(read, field.value);
            if (!own || !other || other->value != own->value) {
                ret << field.value << eol;
            }
        }ind_end;
    }
    if (read) {
        ind_beg(lib_json::node_c_child_curs, field, *read) if (!FindMapValue(want, field.value)) {
            ret << field.value << eol;
        }ind_end;
    }
    return ret;
}

// Find node in object chain
// PARENT    node to start from
// PATH      dot-separated list of field keys, e.g. abc.def.ghi
lib_json::FNode* lib_json::node_Find(lib_json::FNode* parent, strptr path) {
    // a path of one key takes one lookup and no split: in an object of a few fields a walk,
    // which costs less than the hash, else the hash; both find the field of that key, so the
    // result does not depend on the object's size.  A dotted path walks key by key.
    bool object = parent && parent->type == lib_json_FNode_type_object;
    bool onekey = elems_N(path) > 0 && algo::FindChar(path, '.') < 0;
    lib_json::FNode *ret = NULL;
    if (onekey && object && c_child_N(*parent) <= 8) {
        ind_beg(lib_json::node_c_child_curs, fld, *parent) if (!ret && fld.value == path && c_child_N(fld) > 0) {
            ret = c_child_Find(fld, 0);
        }ind_end;
    } else if (onekey) {
        ret = object ? ind_objfld_Find(lib_json::FldKey(parent, path)) : NULL;
    } else {
        ret = parent;
        algo::StringIter it(path);
        while (ret && !it.EofQ()) {
            ret = ret->type == lib_json_FNode_type_object ? ind_objfld_Find(lib_json::FldKey(ret, GetTokenChar(it, '.'))) : NULL;
        }
    }
    return ret;
}

// Return the last element of ARRAY whose field "key" holds the text KEY: the entry of KEY in a
// list of {"key":...,"value":...} objects, as OTLP attributes and cloud labels and metadata
// are written; the last one wins when the list repeats a key.  NULL when ARRAY is NULL, is
// no array, or holds no such element.  O(elements).
lib_json::FNode* lib_json::KeyEntryFind(lib_json::FNode* array, strptr key) {
    lib_json::FNode *ret = NULL;
    if (array && array->type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, entry, *array) if (lib_json::strptr_Get(&entry, "key") == key) {
            ret = &entry;
        }ind_end;
    }
    return ret;
}

// Get node value as string; empty on error or null value; true/false become 0/1
// PARENT    node to start from
// PATH      dot-separated list of field keys
strptr lib_json::strptr_Get(lib_json::FNode* parent, strptr path) {
    lib_json::FNode* node = lib_json::node_Find(parent,path);
    strptr ret;
    if (node) {
        switch (node->type) {
        case lib_json_FNode_type_true  :   ret = "1"           ; break;
        case lib_json_FNode_type_false :   ret = "0"           ; break;
        case lib_json_FNode_type_string:
        case lib_json_FNode_type_number:   ret = node->value   ; break;
        default: break;
        }
    }
    return ret;
}

// Set TEXT to the text of the scalar NODE and return true: the value of a string or
// a number, "true" or "false".  For any other node (null, array, object, field) return
// false and append the node type to the error text.  The generated JSON readers
// ($Name_ReadJsonMaybe) read a scalar field through its String read of this text.
bool lib_json::ScalarTextMaybe(lib_json::FNode &node, algo::strptr &text) {
    bool ret = true;
    switch (node.type) {
    case lib_json_FNode_type_true  : text = "true"    ; break;
    case lib_json_FNode_type_false : text = "false"   ; break;
    case lib_json_FNode_type_string:
    case lib_json_FNode_type_number: text = node.value; break;
    default:
        ret = false;
        algo_lib::AppendErrtext("comment", "JSON scalar expected");
        algo_lib::AppendErrtext("jsontype", lib_json::type_ToCstr(node));
        break;
    }
    return ret;
}

// Get array node, NULL on error
// PARENT    node to start from
// PATH      dot-separated list of field keys
lib_json::FNode* lib_json::node_GetArray(lib_json::FNode* parent, strptr path) {
    lib_json::FNode* node = node_Find(parent,path);
    return (!node || node->type != lib_json_FNode_type_array) ? NULL : node;
}

// The values of the array node at PATH, joined with commas; empty when there is
// no array there.  Labels and tags travel as comma lists in filters and record
// fields, while gitlab answers an array.
// PARENT    node to start from
// PATH      dot-separated list of field keys
tempstr lib_json::csv_Get(lib_json::FNode* parent, strptr path) {
    tempstr ret;
    lib_json::FNode* array = node_GetArray(parent,path);
    if (array) {
        algo::ListSep ls(",");
        ind_beg(lib_json::node_c_child_curs, child, *array) {
            ret << ls << child.value;
        }ind_end;
    }
    return ret;
}

// Get node value as u32.  DFLT is returned if the path is not found or the value
// is malformatted.  true/false become 0/1; a string of digits reads as its number.
// PARENT    node to start from
// PATH      dot-separated list of field keys
u32 lib_json::u32_Get(lib_json::FNode* parent, strptr path, int dflt DFLTVAL(0)) {
    lib_json::FNode* node = lib_json::node_Find(parent,path);
    u32 ret=dflt;
    if (node) {
        switch (node->type) {
        case lib_json_FNode_type_true:
            ret = 1;
            break;
        case lib_json_FNode_type_false:
            ret = 0;
            break;
        case lib_json_FNode_type_string:
        case lib_json_FNode_type_number:
            u32_ReadStrptrMaybe(ret,node->value);
            break;
        default: break;
        }
    }
    return ret;
}

// Get node value as i32.  DFLT is returned if the path is not found or the value
// is malformatted.  true/false become 0/1; a string of digits reads as its number.
// PARENT    node to start from
// PATH      dot-separated list of field keys
i32 lib_json::i32_Get(lib_json::FNode* parent, strptr path, int dflt DFLTVAL(0)) {
    lib_json::FNode* node = lib_json::node_Find(parent,path);
    i32 ret=dflt;
    if (node) {
        switch (node->type) {
        case lib_json_FNode_type_true:
            ret = 1;
            break;
        case lib_json_FNode_type_false:
            ret = 0;
            break;
        case lib_json_FNode_type_string:
        case lib_json_FNode_type_number:
            i32_ReadStrptrMaybe(ret,node->value);
            break;
        default: break;
        }
    }
    return ret;
}

// Get node value as u64.  DFLT is returned if the path is not found or the value is
// malformatted.  true/false become 0/1; a string of digits reads as its number, as the
// protobuf JSON mapping writes a 64-bit integer.
// PARENT    node to start from
// PATH      dot-separated list of field keys
u64 lib_json::u64_Get(lib_json::FNode* parent, strptr path, u64 dflt DFLTVAL(0)) {
    lib_json::FNode* node = lib_json::node_Find(parent,path);
    u64 ret = dflt;
    u64 val = 0;
    if (node && (node->type == lib_json_FNode_type_true || node->type == lib_json_FNode_type_false)) {
        ret = node->type == lib_json_FNode_type_true ? 1 : 0;
    } else if (node && (node->type == lib_json_FNode_type_string || node->type == lib_json_FNode_type_number)
               && u64_ReadStrptrMaybe(val, node->value)) {
        ret = val;
    }
    return ret;
}

// Get node value as i64.  DFLT is returned if the path is not found or the value is
// malformatted.  true/false become 0/1; a string of digits reads as its number, as the
// protobuf JSON mapping writes a 64-bit integer.
// PARENT    node to start from
// PATH      dot-separated list of field keys
i64 lib_json::i64_Get(lib_json::FNode* parent, strptr path, i64 dflt DFLTVAL(0)) {
    lib_json::FNode* node = lib_json::node_Find(parent,path);
    i64 ret = dflt;
    i64 val = 0;
    if (node && (node->type == lib_json_FNode_type_true || node->type == lib_json_FNode_type_false)) {
        ret = node->type == lib_json_FNode_type_true ? 1 : 0;
    } else if (node && (node->type == lib_json_FNode_type_string || node->type == lib_json_FNode_type_number)
               && i64_ReadStrptrMaybe(val, node->value)) {
        ret = val;
    }
    return ret;
}

// Get node value as double.  DFLT is returned if the path is not found or the value is
// malformatted.  true/false become 0/1; a number, or a string holding one, reads as it is;
// the strings NaN, Infinity and -Infinity, as the protobuf JSON mapping writes a non-finite
// double, read as those values.
// PARENT    node to start from
// PATH      dot-separated list of field keys
double lib_json::double_Get(lib_json::FNode* parent, strptr path, double dflt DFLTVAL(0)) {
    lib_json::FNode* node = lib_json::node_Find(parent,path);
    double ret = dflt;
    bool text = node && (node->type == lib_json_FNode_type_string || node->type == lib_json_FNode_type_number);
    double val = 0;
    if (node && (node->type == lib_json_FNode_type_true || node->type == lib_json_FNode_type_false)) {
        ret = node->type == lib_json_FNode_type_true ? 1 : 0;
    } else if (text && node->value == "NaN") {
        ret = NAN;
    } else if (text && node->value == "Infinity") {
        ret = INFINITY;
    } else if (text && node->value == "-Infinity") {
        ret = -INFINITY;
    } else if (text && algo::ParseWholeDoubleMaybe(node->value, val)) {
        ret = val;
    }
    return ret;
}

// Get node value as bool.  A number is true if nonzero; a string is true if
// non-empty.  DFLT is returned on any error.
// PARENT    node to start from
// PATH      dot-separated list of field keys
u32 lib_json::bool_Get(lib_json::FNode* parent, strptr path, int dflt DFLTVAL(false)) {
    lib_json::FNode* node = lib_json::node_Find(parent,path);
    bool ret=dflt;
    u32 num(0);
    if (node) {
        switch (node->type) {
        case lib_json_FNode_type_true:
            ret = true;
            break;
        case lib_json_FNode_type_false:
            ret = false;
            break;
        case lib_json_FNode_type_number:
            ret = u32_ReadStrptrMaybe(num,node->value) && num;
            break;
        case lib_json_FNode_type_string:
            ret = ch_N(node->value);
            break;
        default: break;
        }
    }
    return ret;
}

lib_json::FNode *u64_FmtJson(u64 value, lib_json::FNode *parent) {
    lib_json::FNode *node = &lib_json::node_Alloc();
    node->p_parent = parent?parent:node;
    node->type = lib_json_FNode_type_number;
    u64_Print(value,node->value);
    node_XrefMaybe(*node);
    return node;
}

lib_json::FNode *u32_FmtJson(u32 value, lib_json::FNode *parent) {
    return u64_FmtJson(value,parent);
}

lib_json::FNode *u16_FmtJson(u16 value, lib_json::FNode *parent) {
    return u64_FmtJson(value,parent);
}

lib_json::FNode *u8_FmtJson(u8 value, lib_json::FNode *parent) {
    return u64_FmtJson(value,parent);
}


lib_json::FNode *i64_FmtJson(i64 value, lib_json::FNode *parent) {
    lib_json::FNode *node = &lib_json::node_Alloc();
    node->p_parent = parent?parent:node;
    node->type = lib_json_FNode_type_number;
    i64_Print(value,node->value);
    node_XrefMaybe(*node);
    return node;
}

lib_json::FNode *i32_FmtJson(i32 value, lib_json::FNode *parent) {
    return i64_FmtJson(value,parent);
}

lib_json::FNode *i16_FmtJson(i16 value, lib_json::FNode *parent) {
    return i64_FmtJson(value,parent);
}

lib_json::FNode *i8_FmtJson(i8 value, lib_json::FNode *parent) {
    return i64_FmtJson(value,parent);
}


lib_json::FNode *double_FmtJson(double value, lib_json::FNode *parent) {
    lib_json::FNode *node = &lib_json::node_Alloc();
    node->p_parent = parent?parent:node;
    node->type = lib_json_FNode_type_number;
    double_Print(value,node->value);
    node_XrefMaybe(*node);
    return node;
}

lib_json::FNode *float_FmtJson(float value, lib_json::FNode *parent) {
    return double_FmtJson(value,parent);
}

lib_json::FNode *bool_FmtJson(bool value, lib_json::FNode *parent) {
    lib_json::FNode *node = &lib_json::node_Alloc();
    node->p_parent = parent?parent:node;
    node->type = value?lib_json_FNode_type_true:lib_json_FNode_type_false;
    node_XrefMaybe(*node);
    return node;
}

lib_json::FNode *char_FmtJson(char value, lib_json::FNode *parent) {
    lib_json::FNode *node = &lib_json::node_Alloc();
    node->p_parent = parent?parent:node;
    node->type = lib_json_FNode_type_string;
    char_Print(value,node->value);
    node_XrefMaybe(*node);
    return node;
}

lib_json::FNode *algo::strptr_FmtJson(const algo::strptr value, lib_json::FNode *parent) {
    lib_json::FNode *node = &lib_json::node_Alloc();
    node->p_parent = parent?parent:node;
    node->type = lib_json_FNode_type_string;
    strptr_Print(value,node->value);
    node_XrefMaybe(*node);
    return node;
}

lib_json::FNode *algo::cstring_FmtJson(algo::cstring &value, lib_json::FNode *parent) {
    return strptr_FmtJson(value,parent);
}

// TODO generate with amc
lib_json::FNode *algo::Smallstr50_FmtJson(algo::Smallstr50 &value, lib_json::FNode *parent) {
    return strptr_FmtJson(value,parent);
}

// -----------------------------------------------------------------------------

lib_json::FldKey lib_json::fldkey_Get(lib_json::FNode &node) {
    lib_json::FldKey ret;
    if (node.p_parent && node.p_parent->type==lib_json_FNode_type_field) {
        ret.p_object = node.p_parent->p_parent;
        ret.field = node.p_parent->value;
    }
    return ret;
}

// Start SCAN on TEXT, the whole JSON text, at its first byte, with no fault.  A scan reads the
// text in one pass with no tree, for a reader that walks the text itself (lib_pb::JsonToPbuf):
// the caller steps with ScanTake, ScanSepMaybe, ScanKey, ScanScalar and ScanSkip, which read
// strings, escapes, numbers and words as JsonParse reads them.  The first fault clears
// SCAN.ok, and every step after it does nothing.
void lib_json::ScanStart(lib_json::FScan &scan, strptr text) {
    if (!scan.tok) {
        scan.tok = &lib_json::node_Alloc();
    }
    scan.text = text;
    scan.at = 0;
    scan.ok = true;
}

// Delete the token node ScanStart allocated for SCAN, as SCAN ends.
void lib_json::tok_Cleanup(lib_json::FScan &scan) {
    if (scan.tok) {
        lib_json::node_Delete(*scan.tok);
        scan.tok = NULL;
    }
}

// Skip the whitespace at SCAN.at (RFC 8259: space, tab, newline, carriage return).
void lib_json::ScanWs(lib_json::FScan &scan) {
    bool ws = true;
    while (ws && scan.at < elems_N(scan.text)) {
        char c = scan.text[scan.at];
        ws = c == ' ' || c == '\t' || c == '\n' || c == '\r';
        scan.at += ws;
    }
}

// Skip whitespace, and return the character at SCAN.at, 0 at the end.
char lib_json::ScanPeek(lib_json::FScan &scan) {
    lib_json::ScanWs(scan);
    return scan.at < elems_N(scan.text) ? scan.text[scan.at] : 0;
}

// Take the character C after whitespace, or record a fault.
void lib_json::ScanTake(lib_json::FScan &scan, char c) {
    scan.ok = scan.ok && lib_json::ScanPeek(scan) == c;
    scan.at += scan.ok;
}

// Take the separator after a member or an element, ',' or CLOSE, and return whether another
// member or element follows: false at CLOSE or at a fault.
bool lib_json::ScanSepMaybe(lib_json::FScan &scan, char close) {
    char c = lib_json::ScanPeek(scan);
    scan.ok = scan.ok && (c == ',' || c == close);
    scan.at++;
    return scan.ok && c == ',';
}

// Read the 4 hex digits of a \u escape at SCAN.at into C; return false for a non-digit.
static bool ScanU4Maybe(lib_json::FScan &scan, u32 &c) {
    bool ok = scan.at + 4 <= elems_N(scan.text);
    c = 0;
    for (int i = 0; ok && i < 4; i++) {
        u8 dig = 0;
        ok = algo::ParseHex1(scan.text[scan.at + i], dig) == 1;
        c = c << 4 | dig;
    }
    scan.at += 4;
    return ok;
}

// Read the \u escape at SCAN.at, after its "\u", into OUT as JsonParse reads it: a UTF-16
// surrogate pair is one code point, and a lone surrogate is a fault.
static void ScanUescape(lib_json::FScan &scan, cstring &out) {
    u32 c = 0;
    u32 lo = 0;
    bool ok = ScanU4Maybe(scan, c);
    if (ok && c >= 0xd800 && c < 0xdc00) {
        ok = scan.at + 2 <= elems_N(scan.text) && scan.text[scan.at] == '\\' && scan.text[scan.at + 1] == 'u';
        scan.at += 2;
        ok = ok && ScanU4Maybe(scan, lo);
        ok = ok && lo >= 0xdc00 && lo < 0xe000;
        c = 0x10000 + ((c - 0xd800) << 10) + (lo - 0xdc00);
    } else if (c >= 0xdc00 && c < 0xe000) {
        ok = false;
    }
    if (ok) {
        lib_json::Utf8Encode(c, out);
    }
    scan.ok = scan.ok && ok;
}

// Read the escape at SCAN.at, after its backslash, into OUT.
static void ScanEscape(lib_json::FScan &scan, cstring &out) {
    char e = scan.at < elems_N(scan.text) ? scan.text[scan.at] : 0;
    scan.at++;
    switch (e) {
    case '"':
    case '\\':
    case '/':
        out << e;
        break;
    case 'b':
        out << '\b';
        break;
    case 'f':
        out << '\f';
        break;
    case 'n':
        out << '\n';
        break;
    case 'r':
        out << '\r';
        break;
    case 't':
        out << '\t';
        break;
    case 'u':
        ScanUescape(scan, out);
        break;
    default:
        scan.ok = false;
        break;
    }
}

// Read the JSON string at SCAN.at into OUT, its escapes undone; a run with no escape copies
// in one append.
void lib_json::ScanString(lib_json::FScan &scan, cstring &out) {
    ch_RemoveAll(out);
    lib_json::ScanTake(scan, '"');
    bool done = !scan.ok;
    while (!done) {
        i32 beg = scan.at;
        while (scan.at < elems_N(scan.text) && scan.text[scan.at] != '"' && scan.text[scan.at] != '\\') {
            scan.at++;
        }
        ch_Addary(out, algo::strptr(scan.text.elems + beg, scan.at - beg));
        char c = scan.at < elems_N(scan.text) ? scan.text[scan.at] : 0;
        scan.at++;
        if (c == '\\') {
            ScanEscape(scan, out);
        } else {
            scan.ok = scan.ok && c == '"';
        }
        done = !scan.ok || c == '"';
    }
}

// Read the JSON string at SCAN.at, a key, and return it: a view into the text when it holds
// no escape, else its text undone into SCAN.keybuf.
strptr lib_json::ScanKey(lib_json::FScan &scan) {
    lib_json::ScanTake(scan, '"');
    i32 beg = scan.at;
    while (scan.at < elems_N(scan.text) && scan.text[scan.at] != '"' && scan.text[scan.at] != '\\') {
        scan.at++;
    }
    bool plain = scan.ok && scan.at < elems_N(scan.text) && scan.text[scan.at] == '"';
    strptr ret(scan.text.elems + beg, scan.at - beg);
    if (plain) {
        scan.at++;
    } else {
        scan.at = beg - 1;
        lib_json::ScanString(scan, scan.keybuf);
        ret = scan.keybuf;
    }
    return ret;
}

// Read the JSON scalar at SCAN.at into SCAN.tok: a string, a number (its text), true, false
// or null, typed as JsonParse types its node.  An object, an array or another word is a fault.
void lib_json::ScanScalar(lib_json::FScan &scan) {
    lib_json::FNode &tok = *scan.tok;
    char c = lib_json::ScanPeek(scan);
    i32 beg = scan.at;
    if (c == '"') {
        tok.type = lib_json_FNode_type_string;
        lib_json::ScanString(scan, tok.value);
    } else if (c == '-' || algo_lib::DigitCharQ(c)) {
        while (scan.at < elems_N(scan.text) && lib_json::JsonNumCharQ(scan.text[scan.at])) {
            scan.at++;
        }
        tok.type = lib_json_FNode_type_number;
        tok.value = algo::strptr(scan.text.elems + beg, scan.at - beg);
    } else {
        while (scan.at < elems_N(scan.text) && algo_lib::AlphaCharQ(scan.text[scan.at])) {
            scan.at++;
        }
        algo::strptr word(scan.text.elems + beg, scan.at - beg);
        tok.type = word == "true" ? lib_json_FNode_type_true
            : word == "false" ? lib_json_FNode_type_false
            : lib_json_FNode_type_null;
        scan.ok = scan.ok && (word == "true" || word == "false" || word == "null");
    }
}

// Skip the JSON value at SCAN.at, checking its syntax, at DEPTH levels of objects and arrays
// below where the caller's walk stands.
// cpp.recursion: the depth stops at SCAN.skipdepth_max levels, past which the value is a fault.
void lib_json::ScanSkip(lib_json::FScan &scan, int depth) {
    char c = lib_json::ScanPeek(scan);
    scan.ok = scan.ok && depth <= scan.skipdepth_max;
    if (scan.ok && (c == '{' || c == '[')) {
        char close = c == '{' ? '}' : ']';
        scan.at++;
        bool done = lib_json::ScanPeek(scan) == close;
        scan.at += done;
        while (!done) {
            if (c == '{') {
                lib_json::ScanString(scan, scan.tok->value);
                lib_json::ScanTake(scan, ':');
            }
            lib_json::ScanSkip(scan, depth + 1);
            done = !lib_json::ScanSepMaybe(scan, close);
        }
    } else if (scan.ok) {
        lib_json::ScanScalar(scan);
    }
}

// Skip trailing whitespace, and return whether SCAN read its whole text with no fault.
bool lib_json::ScanDoneMaybe(lib_json::FScan &scan) {
    lib_json::ScanWs(scan);
    return scan.ok && scan.at == elems_N(scan.text);
}
