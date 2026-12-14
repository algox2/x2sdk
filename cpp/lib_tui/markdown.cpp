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
// Target: lib_tui (lib) -- Full-screen terminal scenes: a tree of boxes and text rebuilt each frame, laid out, and painted as a cell diff
// Exceptions: yes
// Source: cpp/lib_tui/markdown.cpp
//
// Render GitHub-flavored markdown, as a model writes it, to lines of text
// with SGR escapes for a text node, the way a chat transcript shows it:
// headings bold, paragraphs and list items wrapped to the width with a
// hanging indent, code spans cyan, fenced code indented and never wrapped,
// tables aligned in columns, quotes behind a bar.  Emphasis drops its marks,
// since a cell holds no italic, and a link shows its text underlined.  A
// blank line in the source stays one blank line, so the text keeps the
// author's spacing.
//
// A text that parses whole as a JSON object or array (a schema answer, a
// reviewer's findings, a tool's -json output) renders as an outline instead:
// an object's short values on one gray line, each long value under its bold
// key, an array's elements numbered.  The text itself stays as written.

#include "include/algo.h"
#include "include/lib_json.h"
#include "include/lib_tui.h"

// Return the length of the run of character C at byte I of IN.
static int RunLen(strptr in, int i, char c) {
    int n = 0;
    while (i + n < elems_N(in) && in[i + n] == c) {
        n++;
    }
    return n;
}

// True when IN holds a later closing mark MARK, at or after byte FROM, right
// after a character other than a space.
static bool ClosesQ(strptr in, int from, strptr mark) {
    bool ret = false;
    for (int i = from; i + elems_N(mark) <= elems_N(in) && !ret; i++) {
        ret = strptr(in.elems + i, elems_N(mark)) == mark && i > from && in[i - 1] != ' ';
    }
    return ret;
}

// Return the inline markup of IN as text with SGR escapes: **strong** and
// __strong__ bold, `code` cyan, [text](url) the text underlined, *emphasis*,
// _emphasis_ and ~~strike~~ without their marks, a backslash escape as the
// character it escapes.  A mark that nothing closes stays as written.
static tempstr InlineText(strptr in) {
    tempstr ret;
    bool bold = false;
    int i = 0;
    while (i < elems_N(in)) {
        char c = in[i];
        bool wordstart = i == 0 || !(algo_lib::AlphaCharQ(u8(in[i - 1])) || algo_lib::DigitCharQ(u8(in[i - 1])));
        int close = -1;
        if (c == '`') {
            int n = RunLen(in, i, '`');
            strptr fence(in.elems + i, n);
            close = algo::FindFrom(in, fence, i + n);
            if (close >= 0) {
                ret << "\033[36m" << algo::Trimmed(strptr(in.elems + i + n, close - i - n)) << "\033[39m";
                i = close + n;
            } else {
                ret << fence;
                i += n;
            }
        } else if (c == '\\' && i + 1 < elems_N(in) && algo::FindChar(strptr("\\`*_{}[]()#+-.!|~<>"), in[i + 1]) >= 0) {
            ret << in[i + 1];
            i += 2;
        } else if ((c == '*' || c == '_') && RunLen(in, i, c) >= 2 && (bold || ClosesQ(in, i + 2, strptr(in.elems + i, 2)))
                   && (c == '*' || wordstart || bold)) {
            bold = !bold;
            ret << (bold ? "\033[1m" : "\033[22m");
            i += 2;
        } else if (c == '~' && RunLen(in, i, '~') == 2) {
            i += 2;
        } else if ((c == '*' || (c == '_' && wordstart)) && i + 1 < elems_N(in) && in[i + 1] != ' ' && ClosesQ(in, i + 1, strptr(in.elems + i, 1))) {
            i++;
        } else if ((c == '*' || c == '_') && i > 0 && in[i - 1] != ' ' && (i + 1 == elems_N(in) || !(algo_lib::AlphaCharQ(u8(in[i + 1])) || algo_lib::DigitCharQ(u8(in[i + 1]))))) {
            i++;
        } else if (c == '[' && (close = algo::FindFrom(in, "](", i)) > i && algo::FindFrom(in, ")", close) > close) {
            ret << "\033[4m" << InlineText(strptr(in.elems + i + 1, close - i - 1)) << "\033[24m";
            i = algo::FindFrom(in, ")", close) + 1;
        } else {
            ret << c;
            i++;
        }
    }
    ret << (bold ? "\033[22m" : "");
    return ret;
}

// True when LINE, trimmed, opens or closes a fenced code block.
static bool FenceQ(strptr line) {
    strptr t(algo::Trimmed(line));
    return algo::StartsWithQ(t, "```") || algo::StartsWithQ(t, "~~~");
}

// True when LINE is the delimiter row of a table: cells of dashes with an
// optional colon at either end, between pipes.
static bool DelimRowQ(strptr line) {
    strptr t(algo::Trimmed(line));
    bool ret = elems_N(t) >= 3 && algo::FindChar(t, '-') >= 0;
    for (int i = 0; i < elems_N(t) && ret; i++) {
        ret = t[i] == '|' || t[i] == '-' || t[i] == ':' || t[i] == ' ';
    }
    return ret;
}

// Return the cells of table row LINE, each inline-rendered, a cell a line.
static tempstr TableCells(strptr line) {
    strptr t(algo::Trimmed(line));
    t = algo::StartsWithQ(t, "|") ? algo::RestFrom(t, 1) : t;
    t = algo::EndsWithQ(t, "|") ? ch_FirstN(t, elems_N(t) - 1) : t;
    tempstr ret;
    tempstr cell;
    for (int i = 0; i <= elems_N(t); i++) {
        if (i == elems_N(t) || (t[i] == '|' && (i == 0 || t[i - 1] != '\\'))) {
            ret << InlineText(algo::Trimmed(cell)) << "\n";
            cell = "";
        } else {
            cell << t[i];
        }
    }
    return ret;
}

// Return the marker of list item LINE: its leading spaces, then -, * or +,
// or digits and . or ), then a space; else empty.  INDENT gets the spaces
// before it.
static strptr ListMarker(strptr line, int &indent) {
    indent = 0;
    while (indent < elems_N(line) && line[indent] == ' ') {
        indent++;
    }
    int i = indent;
    while (i < elems_N(line) && algo_lib::DigitCharQ(u8(line[i])) && i - indent < 9) {
        i++;
    }
    bool num = i > indent && i < elems_N(line) && (line[i] == '.' || line[i] == ')');
    bool bullet = i == indent && i < elems_N(line) && (line[i] == '-' || line[i] == '*' || line[i] == '+');
    int end = num || bullet ? i + 1 : -1;
    bool ok = end > 0 && end < elems_N(line) && line[end] == ' ';
    return ok ? strptr(line.elems + indent, end - indent) : strptr();
}

// True when LINE starts a block other than a paragraph: a heading, a fence,
// a quote, a table row, a rule or a list item.
static bool BlockStartQ(strptr line) {
    strptr t(algo::Trimmed(line));
    int indent = 0;
    return algo::StartsWithQ(t, "#") || FenceQ(t) || algo::StartsWithQ(t, ">") || algo::StartsWithQ(t, "|")
        || t == "---" || t == "***" || t == "___" || ListMarker(line, indent) != "";
}

// Append to OUT the table of rows ROWS, the lines of a markdown table, with
// its delimiter row second, after the lead REST: the header bold, a rule
// under it, the columns aligned; a table wider than WIDTH shows a row a
// line, its cells joined by a bar.
static void RenderTable(algo::StringAry &rows, int width, strptr rest, cstring &out) {
    algo::U32Ary colw;
    algo::StringAry cells;
    ind_beg(algo::StringAry_ary_curs, row, rows) if (ind_curs(row).index != 1) {
        tempstr one(TableCells(row));
        int k = 0;
        ind_beg(algo::Line_curs, cell, one) {
            if (k >= ary_N(colw)) {
                ary_Alloc(colw) = 0;
            }
            ary_qFind(colw, k) = u32_Max(ary_qFind(colw, k), u32(lib_tui::Width(cell)));
            k++;
        }ind_end;
        ary_Alloc(cells) = one;
    }ind_end;
    int total = lib_tui::Width(rest);
    ind_beg(algo::U32Ary_ary_curs, w, colw) {
        total += int(w) + 2;
    }ind_end;
    ind_beg(algo::StringAry_ary_curs, one, cells) {
        tempstr line(rest);
        int k = 0;
        ind_beg(algo::Line_curs, cell, one) {
            if (total <= width) {
                line << (ind_curs(one).index == 0 ? "\033[1m" : "") << lib_tui::Fit(cell, int(ary_qFind(colw, k)), false) << "\033[0m  ";
            } else {
                line << (k > 0 ? " \033[90m\xe2\x94\x82\033[0m " : "") << cell;
            }
            k++;
        }ind_end;
        out << line << eol;
        if (ind_curs(one).index == 0 && total <= width) {
            out << rest << "\033[90m";
            for (int i = lib_tui::Width(rest); i < total - 2; i++) {
                out << "\xe2\x94\x80";
            }
            out << "\033[0m" << eol;
        }
    }ind_end;
}

// Append to OUT markdown MD rendered as Markdown describes, with no test for JSON.
static void MarkdownText(strptr md, int width, strptr first, strptr rest, cstring &out) {
    algo::StringAry lines;
    ind_beg(algo::Line_curs, line, md) {
        ary_Alloc(lines) = line;
    }ind_end;
    tempstr body;
    bool gap = false;
    int i = 0;
    while (i < ary_N(lines)) {
        strptr line(ary_qFind(lines, i));
        strptr t(algo::Trimmed(line));
        int indent = 0;
        strptr marker(ListMarker(line, indent));
        tempstr para;
        if (t == "") {
            gap = ch_N(body) > 0;
            i++;
        } else if (FenceQ(t)) {
            body << (gap ? "\n" : "");
            i++;
            while (i < ary_N(lines) && !FenceQ(ary_qFind(lines, i))) {
                body << rest << "  \033[90m\xe2\x94\x82\033[0m " << ary_qFind(lines, i) << eol;
                i++;
            }
            i++;
            gap = false;
        } else if (algo::StartsWithQ(t, "#")) {
            body << (gap ? "\n" : "");
            lib_tui::WrapText(tempstr() << "\033[1m" << InlineText(algo::Trimmed(algo::RestFrom(t, RunLen(t, 0, '#')))), width, rest, rest, body);
            i++;
            gap = false;
        } else if (algo::StartsWithQ(t, "|") && i + 1 < ary_N(lines) && DelimRowQ(ary_qFind(lines, i + 1))) {
            body << (gap ? "\n" : "");
            algo::StringAry rows;
            while (i < ary_N(lines) && algo::StartsWithQ(algo::Trimmed(ary_qFind(lines, i)), "|")) {
                ary_Alloc(rows) = ary_qFind(lines, i);
                i++;
            }
            RenderTable(rows, width, rest, body);
            gap = false;
        } else if (t == "---" || t == "***" || t == "___") {
            body << (gap ? "\n" : "") << rest << "\033[90m";
            for (int k = lib_tui::Width(rest); k < i32_Min(width, 60); k++) {
                body << "\xe2\x94\x80";
            }
            body << "\033[0m" << eol;
            i++;
            gap = false;
        } else if (algo::StartsWithQ(t, ">")) {
            body << (gap ? "\n" : "");
            while (i < ary_N(lines) && algo::StartsWithQ(algo::Trimmed(ary_qFind(lines, i)), ">")) {
                para << (ch_N(para) ? " " : "") << algo::Trimmed(algo::RestFrom(algo::Trimmed(ary_qFind(lines, i)), 1));
                i++;
            }
            tempstr bar;
            bar << rest << "\033[90m\xe2\x94\x82\033[0m ";
            lib_tui::WrapText(tempstr() << "\033[90m" << InlineText(para), width, bar, bar, body);
            gap = false;
        } else if (marker != "") {
            body << (gap ? "\n" : "");
            para = algo::Trimmed(algo::RestFrom(line, indent + elems_N(marker)));
            i++;
            int next = 0;
            while (i < ary_N(lines) && algo::Trimmed(ary_qFind(lines, i)) != "" && ListMarker(ary_qFind(lines, i), next) == "" && !BlockStartQ(ary_qFind(lines, i))) {
                para << " " << algo::Trimmed(ary_qFind(lines, i));
                i++;
            }
            bool bullet = marker == "-" || marker == "*" || marker == "+";
            tempstr lead, hang;
            lead << rest;
            for (int k = 0; k < indent; k++) {
                lead << " ";
            }
            hang << lead;
            lead << (bullet ? strptr("\xe2\x80\xa2") : marker) << " ";
            for (int k = 0; k < (bullet ? 2 : elems_N(marker) + 1); k++) {
                hang << " ";
            }
            if (algo::StartsWithQ(para, "[ ] ") || algo::StartsWithQ(para, "[x] ") || algo::StartsWithQ(para, "[X] ")) {
                lead << (para.ch_elems[1] == ' ' ? "\xe2\x98\x90 " : "\xe2\x98\x91 ");
                para = tempstr(algo::RestFrom(strptr(para), 4));
            }
            lib_tui::WrapText(InlineText(para), width, lead, hang, body);
            gap = false;
        } else {
            body << (gap ? "\n" : "");
            while (i < ary_N(lines) && algo::Trimmed(ary_qFind(lines, i)) != "" && (ch_N(para) == 0 || !BlockStartQ(ary_qFind(lines, i)))) {
                para << (ch_N(para) ? " " : "") << algo::Trimmed(ary_qFind(lines, i));
                i++;
            }
            lib_tui::WrapText(InlineText(para), width, rest, rest, body);
            gap = false;
        }
    }
    out << first << algo::RestFrom(strptr(body), algo::StartsWithQ(body, rest) ? int(elems_N(rest)) : 0);
}

// True when an outline drops NODE: null, a blank string, an empty array or object.
static bool DropQ(lib_json::FNode &node) {
    return node.type == lib_json_FNode_type_null
        || (node.type == lib_json_FNode_type_string && algo::Trimmed(node.value) == "")
        || ((node.type == lib_json_FNode_type_array || node.type == lib_json_FNode_type_object) && c_child_N(node) == 0);
}

// True when NODE is a string, a number or a boolean.
static bool ScalarQ(lib_json::FNode &node) {
    return node.type == lib_json_FNode_type_string || node.type == lib_json_FNode_type_number
        || node.type == lib_json_FNode_type_true || node.type == lib_json_FNode_type_false;
}

// Return the text of scalar NODE as the outline shows it.
static strptr ScalarText(lib_json::FNode &node) {
    return node.type == lib_json_FNode_type_true ? strptr("true")
        : node.type == lib_json_FNode_type_false ? strptr("false")
        : strptr(node.value);
}

// Return NODE on one line: a scalar's text, or an array's scalars joined by commas.
static tempstr ShortText(lib_json::FNode &node) {
    tempstr ret;
    if (node.type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, child, node) if (!DropQ(child)) {
            ret << (ch_N(ret) ? ", " : "") << ScalarText(child);
        }ind_end;
    } else {
        ret << ScalarText(node);
    }
    return ret;
}

// True when NODE goes on its object's gray line: a scalar or an array of
// scalars whose text (ShortText) is one line of at most 32 columns, a name or
// a number rather than a sentence.
static bool ShortQ(lib_json::FNode &node) {
    bool ret = ScalarQ(node) || node.type == lib_json_FNode_type_array;
    if (node.type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, child, node) {
            ret = ret && (DropQ(child) || ScalarQ(child));
        }ind_end;
    }
    if (ret) {
        tempstr text(ShortText(node));
        ret = algo::FindChar(text, '\n') < 0 && lib_tui::Width(text) <= 32;
    }
    return ret;
}

// Return the gray line of object NODE: "key: value" of each short field, two spaces apart.
static tempstr GrayLine(lib_json::FNode &node) {
    tempstr ret;
    ind_beg(lib_json::node_c_child_curs, field, node) {
        lib_json::FNode *val = c_child_Find(field, 0);
        if (val && !DropQ(*val) && ShortQ(*val)) {
            ret << (ch_N(ret) ? "  " : "") << field.value << ": " << ShortText(*val);
        }
    }ind_end;
    return ret;
}

// Append to OUT the outline of NODE, DEPTH levels below the root, its lines led
// by LEAD: an object's gray line, then each other field's bold key with its value
// two columns deeper; an array's elements numbered, a blank line between objects;
// a string as markdown; a node 8 levels down as its compact JSON, which bounds
// the recursion (cpp.recursion).
static void OutlineValue(lib_json::FNode &node, int width, strptr lead, int depth, cstring &out) {
    tempstr inner;
    inner << lead << "  ";
    if (depth >= 8) {
        tempstr json;
        lib_json::JsonSerialize(&node, json);
        lib_tui::WrapText(tempstr() << "\033[90m" << json, width, lead, lead, out);
    } else if (node.type == lib_json_FNode_type_object) {
        tempstr gray(GrayLine(node));
        if (gray != "") {
            lib_tui::WrapText(tempstr() << "\033[90m" << gray, width, lead, lead, out);
        }
        ind_beg(lib_json::node_c_child_curs, field, node) {
            lib_json::FNode *val = c_child_Find(field, 0);
            if (val && !DropQ(*val) && !ShortQ(*val)) {
                lib_tui::WrapText(tempstr() << "\033[1m" << field.value, width, lead, lead, out);
                OutlineValue(*val, width, inner, depth + 1, out);
            }
        }ind_end;
    } else if (node.type == lib_json_FNode_type_array) {
        int k = 0;
        ind_beg(lib_json::node_c_child_curs, child, node) if (!DropQ(child)) {
            k++;
            tempstr marker;
            marker << k << ". ";
            tempstr hang(lead);
            for (int i = 0; i < ch_N(marker); i++) {
                hang << " ";
            }
            tempstr item;
            OutlineValue(child, width, hang, depth + 1, item);
            out << (k > 1 && child.type == lib_json_FNode_type_object ? "\n" : "") << lead << marker
                << algo::RestFrom(strptr(item), algo::StartsWithQ(item, hang) ? int(ch_N(hang)) : 0)
                << (item == "" ? "\n" : "");
        }ind_end;
    } else if (node.type == lib_json_FNode_type_string) {
        MarkdownText(node.value, width, lead, lead, out);
    } else {
        lib_tui::WrapText(ScalarText(node), width, lead, lead, out);
    }
}

// Append to OUT the outline of TEXT, a text that parses whole as a JSON object or
// array, for a text node WIDTH columns wide, every line led by REST but the first,
// which FIRST leads (as Markdown leads them).  Return false and append nothing
// when TEXT is no such JSON, or when every value in it is empty.
bool lib_tui::JsonOutlineMaybe(strptr text, int width, strptr first, strptr rest, cstring &out) {
    strptr t(algo::Trimmed(text));
    bool ret = (algo::StartsWithQ(t, "{") && algo::EndsWithQ(t, "}")) || (algo::StartsWithQ(t, "[") && algo::EndsWithQ(t, "]"));
    lib_json::FParser parser;
    if (ret) {
        ret = lib_json::JsonParse(parser, t);
        ret = ret && lib_json::JsonParse(parser, "");
    }
    ret = ret && parser.root_node
        && (parser.root_node->type == lib_json_FNode_type_object || parser.root_node->type == lib_json_FNode_type_array);
    tempstr body;
    if (ret) {
        OutlineValue(*parser.root_node, width, rest, 0, body);
    }
    ret = ret && body != "";
    if (ret) {
        out << first << algo::RestFrom(strptr(body), algo::StartsWithQ(body, rest) ? int(elems_N(rest)) : 0);
    }
    return ret;
}

// Append to OUT markdown MD rendered for a text node WIDTH columns wide,
// every line led by REST but the first, which FIRST leads; FIRST and REST
// take the same columns, such as "● " and two spaces.  A text that parses
// whole as a JSON object or array renders as its outline (JsonOutlineMaybe).
void lib_tui::Markdown(strptr md, int width, strptr first, strptr rest, cstring &out) {
    bool json = lib_tui::JsonOutlineMaybe(md, width, first, rest, out);
    if (!json) {
        MarkdownText(md, width, first, rest, out);
    }
}
