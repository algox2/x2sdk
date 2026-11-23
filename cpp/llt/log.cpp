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
// Target: llt (exe) -- Large language tool
// Exceptions: yes
// Source: cpp/llt/log.cpp
//
// -log: the segments the expressions reach, newest first, and the tree of
// descent that -graph draws beside them.  The walk is git log's: a heap of
// segments ordered by the time llt stored each one, newest first; pop the
// newest, print it, reach its parent, never visit a segment twice.  A segment
// has at most one parent, so the segments form a tree, and several
// expressions start several branches of it.  The drawing follows git's
// graph.c for a tree: one column per line of descent, a row's own line, and
// lines that move columns left where two branches meet at their fork point.

#include "include/algo.h"
#include "include/llt.h"

#include "include/lib_json.h"
#include "include/lib_prefix.h"

// True when LHS comes before RHS in a newest-first walk, of -log or of -list:
// the newer time first, then the lesser name, so two rows stored in one tick
// print in one order on every run.
bool llt::Logkey_Lt(llt::Logkey &lhs, llt::Logkey &rhs) {
    return llt::Logkey_Cmp(lhs, rhs) < 0;
}

// Compare LHS and RHS in the order of a newest-first walk: negative when LHS
// comes first, that is when it is newer, or when the times tie and its name is
// the lesser; zero when both have one time and one name.
i32 llt::Logkey_Cmp(llt::Logkey &lhs, llt::Logkey &rhs) {
    i32 ret = lhs.time.value > rhs.time.value ? -1 : lhs.time.value < rhs.time.value ? 1 : 0;
    if (ret == 0) {
        ret = algo::cstring_Cmp(lhs.name, rhs.name);
    }
    return ret;
}

// Return the text of the first text block of CONTENT, a message's content
// list, or an empty string when CONTENT is NULL or holds no text block.
strptr llt::GetFirstText(lib_json::FNode *content) {
    strptr ret;
    if (content) {
        ind_beg(lib_json::node_c_child_curs, block, *content) {
            if (ret == "" && lib_json::strptr_Get(&block, "type") == "text") {
                ret = lib_json::strptr_Get(&block, "text");
            }
        }ind_end;
    }
    return ret;
}

// Return the first line of TEXT, cut to WIDTH bytes at a character boundary,
// the form a row of -log or -list shows a message in.
static tempstr GetLineSummary(strptr text, int width) {
    int newline = algo::FindChar(text, '\n');
    strptr line = newline == -1 ? text : algo::FirstN(text, newline);
    int end = i32_Min(ch_N(line), width);
    while (end > 0 && end < ch_N(line) && (u8(line[end]) & 0xc0) == 0x80) {
        end--;
    }
    tempstr ret(algo::FirstN(line, end));
    return ret;
}

// Return the text a person typed in TEXT, a text block of a user message.  A
// block whose first line a row of lltdb.inject matches is text that Claude
// Code added and gives an empty string, except that a row with wrap:Y gives
// the text after that line, the line that Claude Code put before a message
// the user sent mid-turn.  A block that no row matches gives itself.
static strptr GetTyped(strptr text) {
    int newline = algo::FindChar(text, '\n');
    strptr line = newline == -1 ? text : algo::FirstN(text, newline);
    llt::FInject *match = NULL;
    ind_beg(llt::_db_inject_curs, inject, llt::_db) {
        if (!match && algo_lib::Regx_Match(inject.regx_text, line)) {
            match = &inject;
        }
    }ind_end;
    strptr ret = text;
    if (match) {
        ret = match->wrap && newline != -1 ? algo::Trimmed(algo::RestFrom(text, newline + 1)) : strptr();
    }
    return ret;
}

// Return the text a person typed last in the parsed segment SEGMENT: the
// typed part of the last text block of a user message that holds any, as
// GetTyped gives it, or an empty string.
static strptr GetTypedText(lib_json::FNode *segment) {
    strptr ret;
    lib_json::FNode *messages = lib_json::node_GetArray(segment, "messages");
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            lib_json::FNode *content = lib_json::strptr_Get(&message, "role") == "user" ? lib_json::node_GetArray(&message, "content") : NULL;
            if (content) {
                ind_beg(lib_json::node_c_child_curs, block, *content) {
                    strptr typed = lib_json::strptr_Get(&block, "type") == "text" ? GetTyped(algo::Trimmed(lib_json::strptr_Get(&block, "text"))) : strptr();
                    if (ch_N(typed) > 0) {
                        ret = typed;
                    }
                }ind_end;
            }
        }ind_end;
    }
    return ret;
}

// Return the call that tool_use block BLOCK makes, as Claude Code shows it:
// the tool's name and the first line of its main input, such as
// Bash(Show working tree status).  The main input is the first of
// description, command, file_path, pattern, url, query and prompt that the
// input holds as a string, so a call that a model describes shows the
// description; a call with none shows the name alone.
static tempstr GetToolCall(lib_json::FNode *block) {
    strptr key[] = {"description", "command", "file_path", "pattern", "url", "query", "prompt"};
    strptr arg;
    for (int i = 0; arg == "" && i < int(sizeof(key) / sizeof(key[0])); i++) {
        arg = lib_json::strptr_Get(block, tempstr() << "input." << key[i]);
    }
    int newline = algo::FindChar(arg, '\n');
    tempstr ret(lib_json::strptr_Get(block, "name"));
    if (arg != "") {
        ret << "(" << (newline == -1 ? arg : algo::FirstN(arg, newline)) << ")";
    }
    return ret;
}

// Return the reply of the parsed segment SEGMENT, from its last assistant
// message: the first line of its first text block, or, when it holds no
// text, its tool calls as GetToolCall shows them, joined by ", ".  A segment
// with no assistant message gives an empty string.
tempstr llt::GetReply(lib_json::FNode *segment) {
    lib_json::FNode *messages = lib_json::node_GetArray(segment, "messages");
    lib_json::FNode *content = NULL;
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            if (lib_json::strptr_Get(&message, "role") == "assistant") {
                content = lib_json::node_GetArray(&message, "content");
            }
        }ind_end;
    }
    strptr text = algo::Trimmed(llt::GetFirstText(content));
    int newline = algo::FindChar(text, '\n');
    tempstr ret(newline == -1 ? text : algo::FirstN(text, newline));
    if (ret == "" && content) {
        ind_beg(lib_json::node_c_child_curs, block, *content) {
            if (lib_json::strptr_Get(&block, "type") == "tool_use") {
                ret << (ret != "" ? ", " : "") << GetToolCall(&block);
            }
        }ind_end;
    }
    return ret;
}

// Return the text a row of -log shows for the parsed segment SEGMENT: the
// first line of the text a person typed in it, after "> ", then " -> " and
// its reply as GetReply gives it, each part only when present, cut to 100
// bytes at a character boundary.  Text that Claude Code added to a user
// message, as a row of lltdb.inject matches it, does not count as typed.
tempstr llt::GetText(lib_json::FNode *segment) {
    strptr typed = GetTypedText(segment);
    int newline = algo::FindChar(typed, '\n');
    tempstr reply(llt::GetReply(segment));
    tempstr text;
    if (typed != "") {
        text << "> " << (newline == -1 ? typed : algo::FirstN(typed, newline));
    }
    if (typed != "" && reply != "") {
        text << " -> ";
    }
    text << reply;
    return GetLineSummary(text, 100);
}

// Return the first line of the text a person typed last on the chain that
// ends at segment ID, as GetLineSummary cuts it, or an empty string when the
// last 256 segments of the chain hold none.  -list prints it, so the row of a
// session ref shows the prompt the session works on, past the tool calls
// that followed it.  The walk reads one segment at a time, newest first.
tempstr llt::GetPrompt(strptr id) {
    tempstr next(id);
    tempstr text;
    int nread = 0;
    while (text == "" && next != "" && !lib_prefix::NilQ(next) && nread < 256) {
        lib_json::FParser parser;
        lib_prefix::ReadSegment(next, parser);
        text = GetTypedText(parser.root_node);
        next = lib_prefix::GetParentId(next);
        nread++;
    }
    return GetLineSummary(text, 60);
}

// Reach segment ID in the -log walk and return its row.  A segment reached for
// the first time enters the heap at the time llt stored it; a segment reached
// again stays where it is, so the walk prints each segment once.
static llt::FLogseg &ReachSegment(strptr id) {
    llt::FLogseg *logseg = llt::ind_logseg_Find(id);
    if (!logseg) {
        logseg = &llt::logseg_Alloc();
        logseg->segment = id;
        logseg->logkey.time = lib_prefix::GetSegmentTime(id);
        logseg->logkey.name = id;
        llt::logseg_XrefMaybe(*logseg);
    }
    return *logseg;
}

// Return the new column that the line at screen position I of the graph's
// mapping leads to, or -1 when no line is there.
static i32 GetMapping(llt::Graph &graph, int i) {
    return i >= 0 && i < llt::mapping_N(graph) ? llt::mapping_qFind(graph, i) : -1;
}

// Return the new column that the line at screen position I led to before the
// last collapsing line, or -1.
static i32 GetOldmapping(llt::Graph &graph, int i) {
    return i >= 0 && i < llt::oldmapping_N(graph) ? llt::oldmapping_qFind(graph, i) : -1;
}

// Set screen position I of the graph's mapping to column TARGET.
static void SetMapping(llt::Graph &graph, int i, i32 target) {
    if (i >= 0 && i < llt::mapping_N(graph)) {
        llt::mapping_qFind(graph, i) = target;
    }
}

// True when every line of the mapping sits in its column or one position to
// its right, where a / reaches the column on the next line.
static bool MappingDoneQ(llt::Graph &graph) {
    bool ret = true;
    ind_beg(llt::Graph_mapping_curs, target, graph) {
        ret = ret && (target < 0 || target == i32(ind_curs(target).index / 2));
    }ind_end;
    return ret;
}

// Return the index of segment ID among the new columns, or -1.
static int FindNewcolumn(llt::Graph &graph, strptr id) {
    int ret = -1;
    ind_beg(llt::Graph_newcolumn_curs, column, graph) {
        if (ret == -1 && column == id) {
            ret = ind_curs(column).index;
        }
    }ind_end;
    return ret;
}

// Put segment ID among the new columns, unless it is there already, and map
// the next screen position to its column.  This is
// graph_insert_into_new_columns of git, for a segment with at most one parent.
static void InsertColumn(llt::Graph &graph, strptr id) {
    int i = FindNewcolumn(graph, id);
    if (i < 0) {
        i = llt::newcolumn_N(graph);
        llt::newcolumn_Alloc(graph) = id;
    }
    SetMapping(graph, graph.width, i);
    graph.width += 2;
}

// Move the graph to the row of segment ID, whose parent the walk prints later
// is EDGE, empty when none: the new columns become the columns, ID takes its
// column (a new one at the right when no line waits for it), its parent
// replaces it, and the mapping records where each line goes.  This is
// graph_update_columns of git.
static void UpdateColumn(llt::Graph &graph, strptr id, strptr edge) {
    llt::column_Setary(graph, llt::newcolumn_Getary(graph));
    llt::newcolumn_RemoveAll(graph);
    int ncolumn = llt::column_N(graph);
    llt::oldmapping_Setary(graph, llt::mapping_Getary(graph));
    llt::mapping_RemoveAll(graph);
    llt::mapping_AllocNVal(graph, 2 * (ncolumn + 1) + 2, -1);
    graph.width = 0;
    bool seen = false;
    for (int i = 0; i <= ncolumn && !(i == ncolumn && seen); i++) {
        strptr column = i == ncolumn ? id : strptr(llt::column_qFind(graph, i));
        if (column == id) {
            seen = true;
            if (edge != "") {
                InsertColumn(graph, edge);
            } else {
                graph.width += 2;
            }
        } else {
            InsertColumn(graph, column);
        }
    }
    while (llt::mapping_N(graph) > 1 && GetMapping(graph, llt::mapping_N(graph) - 1) < 0) {
        llt::mapping_RemoveLast(graph);
    }
}

// Append spaces to LINE until it is as wide as the graph.
static void PadLine(llt::Graph &graph, cstring &line) {
    while (ch_N(line) < graph.width) {
        line << ' ';
    }
}

// Return the row's own line of the graph for segment ID: * in its column, |
// in each other, and / for a line that the last collapsing line left one
// position right of its column.  This is graph_output_commit_line of git.
static tempstr GetCommitLine(llt::Graph &graph, strptr id) {
    tempstr ret;
    int ncolumn = llt::column_N(graph);
    bool seen = false;
    for (int i = 0; i <= ncolumn && !(i == ncolumn && seen); i++) {
        strptr column = i == ncolumn ? id : strptr(llt::column_qFind(graph, i));
        if (column == id) {
            seen = true;
            ret << '*';
        } else if (graph.prev_state == llt_Graph_prev_state_collapse && GetOldmapping(graph, 2 * i + 1) == i && GetMapping(graph, 2 * i) < i) {
            ret << '/';
        } else {
            ret << '|';
        }
        ret << ' ';
    }
    PadLine(graph, ret);
    graph.prev_state = llt_Graph_prev_state_commit;
    return ret;
}

// Return a line that moves each line of descent one position toward its
// column: / for a line that moves, | for a line in place, and _ for the one
// line that crosses a long gap.  Two lines that reach one column join.  This
// is graph_output_collapsing_line of git.
static tempstr GetCollapseLine(llt::Graph &graph) {
    llt::oldmapping_Setary(graph, llt::mapping_Getary(graph));
    int size = llt::mapping_N(graph);
    ind_beg(llt::Graph_mapping_curs, target, graph) {
        target = -1;
    }ind_end;
    int horizontal_edge = -1;
    int horizontal_edge_target = -1;
    for (int i = 0; i < size; i++) {
        int target = GetOldmapping(graph, i);
        bool gap = false;
        if (target >= 0 && target * 2 == i) {
            SetMapping(graph, i, target);
        } else if (target >= 0 && GetMapping(graph, i - 1) < 0) {
            SetMapping(graph, i - 1, target);
            gap = horizontal_edge == -1;
            horizontal_edge = gap ? i : horizontal_edge;
        } else if (target >= 0 && GetMapping(graph, i - 1) != target) {
            SetMapping(graph, i - 2, target);
            gap = horizontal_edge == -1;
            horizontal_edge = gap ? i - 1 : horizontal_edge;
        }
        if (gap) {
            horizontal_edge_target = target;
            for (int j = target * 2 + 3; j < i - 2; j += 2) {
                SetMapping(graph, j, target);
            }
        }
    }
    if (size > 0 && GetMapping(graph, size - 1) < 0) {
        llt::mapping_RemoveLast(graph);
    }
    tempstr ret;
    bool used_horizontal = false;
    for (int i = 0; i < llt::mapping_N(graph); i++) {
        int target = GetMapping(graph, i);
        if (target < 0) {
            ret << ' ';
        } else if (target * 2 == i) {
            ret << '|';
        } else if (target == horizontal_edge_target && i != horizontal_edge - 1) {
            if (i != target * 2 + 3) {
                SetMapping(graph, i, -1);
            }
            used_horizontal = true;
            ret << '_';
        } else {
            if (used_horizontal && i < horizontal_edge) {
                SetMapping(graph, i, -1);
            }
            ret << '/';
        }
    }
    PadLine(graph, ret);
    graph.prev_state = llt_Graph_prev_state_collapse;
    return ret;
}

// Append to HEAD the graph line of the row of segment ID, whose parent the
// walk prints later is EDGE, empty when none; append to TAIL the lines that
// move columns left after the row until each sits in its column, each with
// its trailing spaces cut and a newline.  Without -graph both entries are
// empty, so HEAD and TAIL keep one entry per row either way.
static void AddGraph(strptr id, strptr edge, algo::StringAry &head, algo::StringAry &tail) {
    algo::cstring &head_line = algo::ary_Alloc(head);
    algo::cstring &tail_text = algo::ary_Alloc(tail);
    if (llt::_db.cmdline.graph) {
        llt::Graph &graph = llt::_db.graph;
        UpdateColumn(graph, id, edge);
        head_line = GetCommitLine(graph, id);
        while (!MappingDoneQ(graph)) {
            tail_text << algo::TrimmedRight(GetCollapseLine(graph)) << eol;
        }
    }
}

// Print OUT, the report.llt_log rows of the walk, one per line, as an aligned
// table, or as the tuples themselves under -f:ssim.  Under -graph each row
// line starts with its graph line from HEAD, padded to the widest graph line,
// so the columns of the table stay aligned, and the lines of TAIL follow it.
// The header of the table gets blank padding.
static void PrintLog(strptr out, algo::StringAry &head, algo::StringAry &tail) {
    bool table_q = llt::_db.cmdline.f == command_llt_f_table;
    tempstr table;
    if (table_q) {
        algo_lib::SsimToTable(out, "-", table);
    }
    int width = 0;
    ind_beg(algo::StringAry_ary_curs, line, head) {
        width = i32_Max(width, ch_N(line));
    }ind_end;
    ind_beg(algo::StringAry_ary_curs, text, tail) {
        ind_beg(algo::Line_curs, line, text) {
            width = i32_Max(width, ch_N(line));
        }ind_end;
    }ind_end;
    tempstr text;
    i64 i = table_q ? -1 : 0;
    strptr rows = table_q ? strptr(table) : out;
    ind_beg(algo::Line_curs, line, rows) {
        bool row_q = i < algo::ary_N(head) && ch_N(line) > 0;
        if (row_q && llt::_db.cmdline.graph) {
            algo::strptr_PrintPadRight(i >= 0 ? strptr(algo::ary_qFind(head, i)) : strptr(), text, width);
        }
        text << line << eol;
        if (row_q && i >= 0) {
            text << algo::ary_qFind(tail, i);
        }
        i++;
    }ind_end;
    prlog_(text);
}

// Print one report.llt_log row per segment the expressions reach, newest
// first, as git log prints commits.  The segment each expression names starts
// the walk, a copy the expression makes built in memory, and with no
// expression the segment of -ref or HEAD, as GetExpr gives it.  The walk pops
// the newest segment from a heap ordered by the time llt stored each one,
// prints it, and reaches its parent, so one expression lists the chain that
// -context uses, from the segment to the root.  Nil reaches no segment.  Each
// row carries the dollars the eval log records for its segment, as
// ReadEvalcost sums them before the walk.  When two expressions reach one
// segment, a tie of times can print it above a child, and the child's line
// in the drawing ends at the child's row.
// Under -graph a column drawing of the descent precedes each row.  The rows
// print once the walk ends, as PrintLog lays them out.
void llt::Log() {
    algo::StringAry expr;
    ind_beg(command::llt_expr_curs, text, llt::_db.cmdline) {
        algo::ary_Alloc(expr) = text;
    }ind_end;
    if (algo::ary_N(expr) == 0) {
        algo::ary_Alloc(expr) = llt::GetExpr();
    }
    algo::StringAry head;
    algo::StringAry tail;
    tempstr out;
    llt::ReadEvalcost();
    ind_beg(algo::StringAry_ary_curs, text, expr) {
        tempstr id(lib_prefix::ResolveExpr(text, false));
        if (!lib_prefix::NilQ(id)) {
            ReachSegment(id);
        }
    }ind_end;
    while (llt::bh_logseg_N() > 0) {
        llt::FLogseg &logseg = *llt::bh_logseg_RemoveFirst();
        lib_json::FParser parser;
        lib_prefix::ReadSegment(logseg.segment, parser);
        tempstr parent(lib_prefix::GetParent(parser.root_node));
        tempstr edge;
        if (parent != "") {
            llt::FLogseg &reach = ReachSegment(parent);
            if (llt::bh_logseg_InBheapQ(reach)) {
                edge = parent;
            }
        }
        report::llt_log row;
        row.segment = llt::ShowId(logseg.segment);
        row.parent = llt::ShowId(parent);
        row.from = llt::ShowId(lib_json::strptr_Get(parser.root_node, "from"));
        row.model = lib_json::strptr_Get(parser.root_node, "model");
        llt::FEvalcost *evalcost = llt::ind_evalcost_Find(logseg.segment);
        if (evalcost) {
            algo::double_PrintPrec(evalcost->usd, row.usd, 4, false, false);
        }
        row.text = llt::GetText(parser.root_node);
        AddGraph(logseg.segment, edge, head, tail);
        out << row << eol;
    }
    PrintLog(out, head, tail);
}
