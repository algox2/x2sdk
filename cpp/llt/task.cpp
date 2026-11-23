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
// Source: cpp/llt/task.cpp
//
// -tasks: the task list that a chain leaves.  It replays the TaskCreate and
// TaskUpdate calls of the chain's messages, each with the result the harness
// gave it, and prints the tasks that remain.

#include "include/algo.h"
#include "include/llt.h"
#include "include/lib_json.h"
#include "include/lib_prefix.h"

// Return the text that the tool_result block RESULT holds: its content when
// the content is a string, else the text of the content's first text block,
// or an empty string when it has none.
static strptr GetResultText(lib_json::FNode *result) {
    lib_json::FNode *content = lib_json::node_Find(result, "content");
    strptr ret;
    if (content && content->type == lib_json_FNode_type_string) {
        ret = content->value;
    } else if (content && content->type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, block, *content) {
            if (ret == "" && lib_json::strptr_Get(&block, "type") == "text") {
                ret = lib_json::strptr_Get(&block, "text");
            }
        }ind_end;
    }
    return ret;
}

// Return the task id that TEXT, the result of a TaskCreate call, names, or an
// empty string when TEXT names none.  The harness gives the id, and only its
// result names it: "Task #12 created successfully: <subject>".
static tempstr GetCreatedTask(strptr text) {
    strptr prefix("Task #");
    tempstr ret;
    if (algo::StartsWithQ(text, prefix)) {
        strptr rest = algo::RestFrom(text, elems_N(prefix));
        int n = 0;
        while (n < elems_N(rest) && algo_lib::DigitCharQ(u8(rest[n]))) {
            n++;
        }
        ret = algo::FirstN(rest, n);
    }
    return ret;
}

// Return the TaskCreate or TaskUpdate block of the message MESSAGE whose id is
// TOOL_USE_ID, or NULL when the message holds no such block.
static lib_json::FNode *FindTaskCall(lib_json::FNode *message, strptr tool_use_id) {
    lib_json::FNode *content = lib_json::node_GetArray(message, "content");
    lib_json::FNode *ret = NULL;
    if (content) {
        ind_beg(lib_json::node_c_child_curs, block, *content) {
            strptr name = lib_json::strptr_Get(&block, "name");
            bool task_call = name == "TaskCreate" || name == "TaskUpdate";
            if (!ret && task_call && lib_json::strptr_Get(&block, "id") == tool_use_id) {
                ret = &block;
            }
        }ind_end;
    }
    return ret;
}

// Return the task whose id is TASK.  A task that the chain names for the first
// time is made pending; so an update of a task the chain never created, as
// after a compaction, keeps the fields the update sets.
static llt::FTask &GetTask(strptr task) {
    llt::FTask *ret = llt::ind_task_Find(task);
    if (!ret) {
        ret = &llt::task_Alloc();
        ret->task = task;
        ret->status = "pending";
        llt::task_XrefMaybe(*ret);
    }
    return *ret;
}

// Apply to the task list the call TASK_CALL, a TaskCreate or TaskUpdate
// block, whose result text the harness reported as RESULT_TEXT.  A create
// takes its id from the result and an update from its input.  Each of status,
// subject and owner that the input holds replaces the task's value, and each
// id of addBlockedBy is appended to blocked_by.  A create whose result names
// no id changes nothing.
static void ApplyTaskCall(lib_json::FNode *task_call, strptr result_text) {
    lib_json::FNode *input = lib_json::node_Find(task_call, "input");
    tempstr id;
    if (lib_json::strptr_Get(task_call, "name") == "TaskCreate") {
        id << GetCreatedTask(result_text);
    } else {
        id << lib_json::strptr_Get(input, "taskId");
    }
    if (id != "" && input) {
        llt::FTask &task = GetTask(id);
        if (lib_json::node_Find(input, "status")) {
            task.status = lib_json::strptr_Get(input, "status");
        }
        if (lib_json::node_Find(input, "subject")) {
            task.subject = lib_json::strptr_Get(input, "subject");
        }
        if (lib_json::node_Find(input, "owner")) {
            task.owner = lib_json::strptr_Get(input, "owner");
        }
        lib_json::FNode *blocked_by = lib_json::node_GetArray(input, "addBlockedBy");
        if (blocked_by) {
            ind_beg(lib_json::node_c_child_curs, blocker, *blocked_by) {
                task.blocked_by << (task.blocked_by != "" ? "," : "") << blocker.value;
            }ind_end;
        }
    }
}

// Carry out -tasks: print the task list as the chain of the expression (HEAD
// when it is empty) leaves it, one report.llt_task row per task, in the order
// the chain first named them.  A deleted task prints no row.  The list is a
// replay of the chain's TaskCreate and TaskUpdate calls.  A call counts when
// the next message holds its tool_result and the result is no error, because
// the model learns what the harness did from the result alone; a call that the
// user interrupted or refused changed nothing.  The run reads two files per
// segment of the chain, O(turns), and keeps the context in memory.
void llt::Tasks() {
    cstring root;
    cstring root_field;
    cstring message;
    lib_prefix::AppendContext(lib_prefix::ResolveExpr(llt::GetExpr(), false), root, root_field, message);
    if (algo::EndsWithQ(message, ",")) {
        ch_RemoveLast(message);
    }
    lib_json::FParser parser;
    lib_json::JsonParse(parser, tempstr() << "{\"messages\":[" << message << "]}");
    lib_json::JsonParse(parser, "");
    lib_json::FNode *messages = lib_json::node_GetArray(parser.root_node, "messages");
    vrfy(messages, "llt.tasks: the context does not parse");
    lib_json::FNode *prev = NULL;
    ind_beg(lib_json::node_c_child_curs, msg, *messages) {
        lib_json::FNode *content = lib_json::node_GetArray(&msg, "content");
        if (prev && content) {
            ind_beg(lib_json::node_c_child_curs, block, *content) {
                bool result = lib_json::strptr_Get(&block, "type") == "tool_result";
                lib_json::FNode *task_call = result ? FindTaskCall(prev, lib_json::strptr_Get(&block, "tool_use_id")) : NULL;
                if (task_call && lib_json::strptr_Get(&block, "is_error") != "1") {
                    ApplyTaskCall(task_call, GetResultText(&block));
                }
            }ind_end;
        }
        prev = &msg;
    }ind_end;
    ind_beg(llt::_db_task_curs, task, llt::_db) {
        if (task.status != "deleted") {
            report::llt_task row;
            row.task = task.task;
            row.status = task.status;
            row.owner = task.owner;
            row.blocked_by = task.blocked_by;
            row.subject = task.subject;
            prlog(row);
        }
    }ind_end;
}
