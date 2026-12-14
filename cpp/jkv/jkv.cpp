// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Target: jkv (exe) -- JSON <-> key-value mapping tool
// Exceptions: yes
// Source: cpp/jkv/jkv.cpp
//

#include "include/algo.h"
#include "include/algo.h"
#include "include/jkv.h"
#include "include/lib_json.h"

// Whether the string VALUE prints as a heredoc: it is over 500 bytes, it spans
// three or more lines, and it holds no byte below 0x20 but newline and tab.  A
// carriage return or other control byte would not survive being read back
// line by line, so such a string keeps its escaped form.
static bool HeredocQ(algo::strptr value) {
    int nline = 1;
    bool plain = true;
    for (int i = 0; i < elems_N(value); i++) {
        u8 c = value[i];
        nline += c == '\n';
        plain = plain && (c >= 0x20 || c == '\n' || c == '\t');
    }
    return elems_N(value) > 500 && nline >= 3 && plain;
}

// Return the delimiter that ends the heredoc of VALUE: EOF when no line of
// VALUE is EOF, and otherwise EOF and one more than the largest N of a line
// EOF<N>.  One pass over the lines finds it, and no line can equal it.
static tempstr GetHeredocDelim(algo::strptr value) {
    bool taken = false;
    u64 max = 0;
    ind_beg(algo::Line_curs, line, value) {
        algo::strptr digits = ch_RestFrom(line, 3);
        u64 n = 0;
        if (line == "EOF") {
            taken = true;
        } else if (StartsWithQ(line, "EOF") && elems_N(digits) <= 18 && u64_ReadStrptrMaybe(n, digits)) {
            max = u64_Max(max, n);
        }
    }ind_end;
    tempstr ret("EOF");
    if (taken) {
        ret << max + 1;
    }
    return ret;
}

// Return the index of the first character of KEY that is in SEP and stands
// outside a quoted field name, or with LAST the index of the last such one,
// or -1 when KEY holds none.  A quoted field name runs from a double quote to
// the next double quote that no backslash escapes.
static int FindSepIndex(algo::strptr key, algo::strptr sep, bool last) {
    int ret = -1;
    bool quoted = false;
    bool escaped = false;
    for (int i = 0; i < elems_N(key) && (last || ret < 0); i++) {
        char c = key[i];
        if (escaped) {
            escaped = false;
        } else if (quoted && c == '\\') {
            escaped = true;
        } else if (c == '"') {
            quoted = !quoted;
        } else if (!quoted && ch_FindFirst(sep, c).beg < elems_N(sep)) {
            ret = i;
        }
    }
    return ret;
}

// Whether KV opens a quoted field name that no double quote closes.
static bool QuoteOpenQ(algo::strptr kv) {
    bool quoted = false;
    bool escaped = false;
    for (int i = 0; i < elems_N(kv); i++) {
        char c = kv[i];
        if (escaped) {
            escaped = false;
        } else if (quoted && c == '\\') {
            escaped = true;
        } else if (c == '"') {
            quoted = !quoted;
        }
    }
    return quoted;
}

// Return the key of the key-value KV: the text before its first colon
// outside a quoted field name, or all of KV when it holds no such colon.
static algo::strptr GetKvKey(algo::strptr kv) {
    int i = FindSepIndex(kv, ":", false);
    return i < 0 ? kv : ch_FirstN(kv, i);
}

// Return the value of the key-value KV: the text after its first colon
// outside a quoted field name, or an empty string when it holds no such colon.
static algo::strptr GetKvVal(algo::strptr kv) {
    int i = FindSepIndex(kv, ":", false);
    return i < 0 ? algo::strptr() : ch_RestFrom(kv, i + 1);
}

// Whether the field name NAME prints bare in a path.  A name that is empty,
// or holds a path character (. - : "), or a control byte, prints as a json
// string instead, so that it reads back to the same name.
static bool BareNameQ(algo::strptr name) {
    bool ret = elems_N(name) > 0;
    for (int i = 0; i < elems_N(name); i++) {
        u8 c = name[i];
        ret = ret && c >= 0x20 && c != '.' && c != '-' && c != ':' && c != '"';
    }
    return ret;
}

// Append to OUT the key-value lines of NODE, each path starting with PREFIX.
// A string that HeredocQ accepts prints as a heredoc: PREFIX:<<DELIM on one
// line, the string as it is, and DELIM on a line of its own.  The lines
// between the first and the last, joined with newlines, are the string, so a
// string that ends in a newline prints an empty line before DELIM.  The output reads
// back to the same document when its top level is an object; a top-level array prints
// paths that start with '-', which ApplyKv reads as relative to the previous key.
void jkv::PrintKv(lib_json::FNode &node, algo::strptr prefix, cstring &out) {
    verblog("["<<prefix<<"]: "<<lib_json::type_ToCstr(node)<<" "<<node.value);
    switch(node.type) {
    case lib_json_FNode_type_field: {
        ind_beg(lib_json::node_c_child_curs,child,node) {
            PrintKv(child, prefix, out);
        }ind_end;
    }break;
    case lib_json_FNode_type_array: {
        if (c_child_N(node) > 0) {
            ind_beg(lib_json::node_c_child_curs,child,node) {
                tempstr new_prefix;
                new_prefix << prefix << "-" << ind_curs(child).index;
                PrintKv(child, new_prefix, out);
            }ind_end;
        } else {
            out<<prefix<<":[]"<<eol;
        }
    }break;
    case lib_json_FNode_type_object: {
        if (c_child_N(node) > 0) {
            ind_beg(lib_json::node_c_child_curs,child,node) {
                tempstr new_prefix(prefix);
                if (new_prefix != "") {
                    new_prefix << ".";
                }
                if (BareNameQ(child.value)) {
                    new_prefix << child.value;
                } else {
                    lib_json::JsonSerializeString(child.value, new_prefix);
                }
                PrintKv(child, new_prefix, out);
            }ind_end;
        } else {
            out<<prefix<<":{}"<<eol;
        }
    }break;
    case lib_json_FNode_type_string: {
        if (HeredocQ(node.value)) {
            tempstr delim = GetHeredocDelim(node.value);
            out<<prefix<<":<<"<<delim<<eol;
            out<<node.value<<eol;
            out<<delim<<eol;
        } else {
            out<<prefix<<"::";
            tempstr str;
            lib_json::JsonSerializeString(node.value, str);
            out<<ch_GetRegion(str,1,ch_N(str)-2);
            out<<eol;
        }
    }break;
    case lib_json_FNode_type_true:
    case lib_json_FNode_type_false:
    case lib_json_FNode_type_number:
    case lib_json_FNode_type_null: {
        out<<prefix<<":";
        lib_json::JsonSerialize(&node, out);
        out<<eol;
    }break;
    }// switch
}

// -----------------------------------------------------------------------------

// Return the field name that the quoted field name QUOTED stands for, read as
// a json string.  QUOTED must be one whole json string, its closing quote its
// last byte, and anything else is refused.
static tempstr GetQuotedName(algo::strptr quoted) {
    lib_json::FParser parser;
    lib_json::JsonParse(parser, quoted);
    lib_json::JsonParse(parser, "");
    int close = -1;
    bool escaped = false;
    for (int i = 1; i < elems_N(quoted) && close < 0; i++) {
        if (escaped) {
            escaped = false;
        } else if (quoted[i] == '\\') {
            escaped = true;
        } else if (quoted[i] == '"') {
            close = i;
        }
    }
    bool whole = close >= 0 && close + 1 == elems_N(quoted);
    bool ok = whole && lib_json::JsonParseOkQ(parser) && parser.root_node
        && parser.root_node->type == lib_json_FNode_type_string;
    vrfy(ok, tempstr() << "jkv.badkey: a quoted field name is not one json string" << Keyval("name", quoted));
    return tempstr(parser.root_node->value);
}

// Store the value that VAL parsed under NODE at the path KEY, making the
// objects, fields and array elements the path names.  A path is a run of
// segments: .NAME or a NAME at the start names an object field, and -INDEX an
// array element.  A NAME that starts with a double quote is a json string up
// to its closing quote, so it may hold any character; a bare NAME ends at the
// next . or -.  The value is a scalar, {} or [], so its type and text are
// copied, and VAL keeps its node, which it frees even when a bad KEY is
// refused.
void jkv::SetPath(lib_json::FNode *node, algo::strptr key, lib_json::FParser &val) {
    while (key != "") {
        bool index = key[0] == '-';
        bool dot = key[0] == '.';
        algo::strptr rest = ch_RestFrom(key, index || dot ? 1 : 0);
        int end = FindSepIndex(rest, ".-", false);
        end = end < 0 ? elems_N(rest) : end;
        algo::strptr part = ch_FirstN(rest, end);
        key = ch_RestFrom(rest, end);
        if (index) {
            node->type = lib_json_FNode_type_array;
            u32 num = 0;
            u32_ReadStrptrMaybe(num, part);
            while (u32(c_child_N(*node)) <= num) {
                lib_json::NewNode(node, lib_json_FNode_type_null);
            }
            node = c_child_Find(*node, num);
        } else if (part != "") {
            cstring fieldname(StartsWithQ(part, "\"") ? strptr(GetQuotedName(part)) : part);
            node->type = lib_json_FNode_type_object;
            lib_json::FNode* fieldnode = lib_json::ind_objfld_Find(lib_json::FldKey(node,fieldname));
            if (!fieldnode) {
                // NewFieldVal refuses the empty name, which a quoted name can be
                fieldnode = &lib_json::NewNode(&lib_json::NewFieldNode(node, fieldname), lib_json_FNode_type_null);
            }
            node = fieldnode;
        }
    }
    vrfy_(c_child_N(*val.root_node) == 0);
    c_child_Cascdel(*node);// delete any children
    node->type = val.root_node->type;
    node->value = val.root_node->value;
}

// -----------------------------------------------------------------------------

// Apply the key-value KV to NODE.  The value follows the first colon outside a quoted
// field name: a string after "::", and json otherwise, which never starts with ':' or
// '<'; so the two characters after the key tell the forms apart, ":<<" opening the
// heredoc that ApplyKvText reads.  A key that starts with '.' or '-' extends the previous
// key, and an empty key names the next array element.  Refuse a quoted field name that
// no double quote closes, and a value that is not json (jkv.badval), which includes the
// empty value of a KV with no colon: a dropped key-value would read as success.
void jkv::ApplyKv(lib_json::FNode &node, algo::strptr kv) {
    vrfy(FindSepIndex(kv, ":", false) >= 0 || !QuoteOpenQ(kv), tempstr() << "jkv.badkey: no double quote closes the quoted field name" << Keyval("kv", kv));
    tempstr key(GetKvKey(kv));
    strptr val = GetKvVal(kv);
    int last_dot = FindSepIndex(_db.last_kv, ".", true);
    int last_dash = FindSepIndex(_db.last_kv, "-", true);
    strptr dot_prefix = ch_FirstN(_db.last_kv, i32_Max(last_dot, 0));
    strptr dash_prefix = ch_FirstN(_db.last_kv, i32_Max(last_dash, 0));
    if (StartsWithQ(key,".")) {// .blah:val -> start from last key
        key = tempstr() << dot_prefix << key;
    } else if (StartsWithQ(key,"-")) {// -blah:val -> use last prefix key
        key = tempstr() << dash_prefix << key;
    } else if (key == "") {// empty key = last key + 1
        int num=0;
        i32_ReadStrptrMaybe(num,ch_RestFrom(_db.last_kv, last_dash + 1));
        strptr prefix = dash_prefix;
        if (prefix != "") {
            num = num+1;
        } else {
            prefix = _db.last_kv;
        }
        key = tempstr() << prefix << "-" << num;
    }
    lib_json::FParser parser;
    if (StartsWithQ(val,":")) {
        JsonParse(parser,tempstr() << '"' << ch_RestFrom(val,1) << '"');
    } else {
        JsonParse(parser,val);
    }
    JsonParse(parser,"");
    bool good = lib_json::JsonParseOkQ(parser) && parser.root_node != NULL;
    vrfy(good, tempstr() << "jkv.badval: the value is not json" << Keyval("kv", kv)
         << Keyval("comment", "write a string as key::text, or quote it as key:\"text\""));
    verblog("apply "
            <<Keyval("key",key)
            <<Keyval("val",val));
    SetPath(&node,key,parser);
    _db.last_kv=key;
}

// -----------------------------------------------------------------------------

// Apply to NODE every key-value of TEXT, one per line, as ApplyKv does.  A
// line KEY:<<DELIM opens a heredoc: the lines after it up to a line equal to
// DELIM, joined with newlines, are the string KEY takes.  An empty line outside
// a heredoc holds no key-value and is skipped.  A heredoc that TEXT ends inside
// of is refused.
void jkv::ApplyKvText(lib_json::FNode &node, algo::strptr text) {
    tempstr key;
    tempstr delim;
    cstring body;
    int nline = 0;
    ind_beg(algo::Line_curs, line, text) {
        strptr val = GetKvVal(line);
        if (delim != "" && line == strptr(delim)) {
            tempstr kv;
            kv << key << ":";
            lib_json::JsonSerializeString(body, kv);
            ApplyKv(node, kv);
            delim = "";
        } else if (delim != "") {
            if (nline > 0) {
                body << "\n";
            }
            body << line;
            nline++;
        } else if (StartsWithQ(val, "<<") && elems_N(val) > 2) {
            key = GetKvKey(line);
            delim = ch_RestFrom(val, 2);
            body = "";
            nline = 0;
        } else if (line != "") {
            ApplyKv(node, line);
        }
    }ind_end;
    vrfy(delim == "", tempstr() << "jkv.heredoc: no line ends the heredoc" << Keyval("key", key) << Keyval("delim", delim));
}

// -----------------------------------------------------------------------------

void jkv::Main() {
    // in-memory object
    lib_json::FParser parser;
    // read input
    cstring input;
    if (_db.cmdline.file == "-") {
        ind_beg(algo::FileLine_curs,line,algo::Fildes(0)) {
            input << line << eol;
        }ind_end;
    } else {
        input = FileToString(_db.cmdline.file);
    }
    // input -> object
    if (_db.cmdline.r) {
        parser.root_node = &lib_json::NewNode(NULL,lib_json_FNode_type_object);// start with empty object
        ApplyKvText(*parser.root_node,input);
    } else {
        lib_json::JsonParse(parser,input);
        lib_json::JsonParse(parser,"");// finalize
        if (!parser.root_node) {
            parser.root_node = &lib_json::NewNode(NULL,lib_json_FNode_type_object);// recover from failure
        }
    }
    // apply kvs
    // A command-line argument is one key-value, so a string that spans lines
    // stays whole.  Only an argument whose value opens a heredoc is read as
    // lines.
    ind_beg(command::jkv_kv_curs,kv,_db.cmdline) {
        if (StartsWithQ(GetKvVal(kv), "<<")) {
            ApplyKvText(*parser.root_node,kv);
        } else {
            ApplyKv(*parser.root_node,kv);
        }
    }ind_end;
    if (_db.cmdline.output == command_jkv_output_auto) {
        _db.cmdline.output = _db.cmdline.write
            ? (_db.cmdline.r ? command_jkv_output_kv : command_jkv_output_json)
            : (_db.cmdline.r ? command_jkv_output_json : command_jkv_output_kv);
    }
    cstring out;
    if (_db.cmdline.output == command_jkv_output_json) {
        lib_json::JsonSerialize(parser.root_node, out, _db.cmdline.pretty);
        out << eol;
    } else if (_db.cmdline.output == command_jkv_output_kv) {
        PrintKv(*parser.root_node, "", out);
    }
    if (_db.cmdline.write && _db.cmdline.file != "-") {
        // the edited file is the run's whole product, so a write nobody checked is a run that reports
        // success and produced nothing
        vrfy(algo::SaveFile(out,_db.cmdline.file,"jkv.error","edited file"), "jkv: nothing written");
    } else {
        prlog_(out);
    }
}
