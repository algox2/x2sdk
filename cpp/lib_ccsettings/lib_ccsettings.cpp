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
// Target: lib_ccsettings (lib) -- Edit the Claude Code settings file in place, keeping every other byte
// Exceptions: yes
// Source: cpp/lib_ccsettings/lib_ccsettings.cpp
//

#include "include/algo.h"
#include "include/lib_json.h"
#include "include/lib_ccsettings.h"

// Return the offset of the one occurrence of TOKEN in TEXT, or -1 when TOKEN
// occurs nowhere or more than once.
int lib_ccsettings::FindOnce(strptr text, strptr token) {
    int at = algo::FindStr(text, token);
    int again = at < 0 ? -1 : algo::FindStr(algo::RestFrom(text, at + 1), token);
    return again < 0 ? at : -1;
}

// Return the offset in TEXT of the first byte at or after AT that is not
// json whitespace, or a colon when COLON is set.
int lib_ccsettings::SkipSpace(strptr text, int at, bool colon) {
    int i = at;
    while (i < elems_N(text) && (algo_lib::WhiteCharQ(text[i]) || (colon && text[i] == ':'))) {
        i++;
    }
    return i;
}

// Return the offset just past the json string whose opening quote is at AT in
// TEXT.  A backslash takes the byte after it along, so an escaped quote stays
// inside the string.
int lib_ccsettings::SkipJsonString(strptr text, int at) {
    int i = at + 1;
    while (i < elems_N(text) && text[i] != '"') {
        i += text[i] == '\\' ? 2 : 1;
    }
    return i + 1;
}

// Return TEXT with the N bytes at AT replaced by WITH.
tempstr lib_ccsettings::SpliceText(strptr text, int at, int n, strptr with) {
    tempstr out;
    out << algo::FirstN(text, at) << with << algo::RestFrom(text, at + n);
    return out;
}

// Parse TEXT as json into PARSER, and return the root node, or NULL when the
// text is not one complete json value.
lib_json::FNode *lib_ccsettings::ParseWhole(lib_json::FParser &parser, strptr text) {
    lib_json::JsonParse(parser, text);
    lib_json::JsonParse(parser, "");
    return lib_json::JsonParseOkQ(parser) ? parser.root_node : NULL;
}

// Return the offset in TEXT, which starts with one json object, of the key KEY, a
// quoted json string, where it is a key of that object, or -1 when the object has no
// such key.  The walk counts the nesting of objects and arrays, passes over strings,
// and stops where the object closes, so a key of the same name deeper inside or after
// the object is passed over.
int lib_ccsettings::FindTopKey(strptr text, strptr key) {
    int depth = 0;
    int ret = -1;
    int i = 0;
    bool open = false;
    while (i < elems_N(text) && ret == -1 && !(open && depth == 0)) {
        char c = text[i];
        if (c == '"') {
            int end = SkipJsonString(text, i);
            bool match = depth == 1 && algo::FirstN(algo::RestFrom(text, i), elems_N(key)) == key;
            match = match && end == i + elems_N(key) && SkipSpace(text, end, false) < elems_N(text) && text[SkipSpace(text, end, false)] == ':';
            if (match) {
                ret = i;
            }
            i = end;
        } else {
            depth += (c == '{' || c == '[') ? 1 : (c == '}' || c == ']') ? -1 : 0;
            open = open || depth > 0;
            i++;
        }
    }
    return ret;
}

// Return the offset in TEXT, a settings file, of the quoted key EVENT_KEY inside the
// top-level hooks object, or -1 when hooks has no such key.  A string equal to the key
// elsewhere in the file is passed over.
static int FindEventKey(strptr text, strptr event_key) {
    strptr hooks_key("\"hooks\"");
    int hooks = lib_ccsettings::FindTopKey(text, hooks_key);
    int obj = hooks < 0 ? -1 : lib_ccsettings::SkipSpace(text, hooks + elems_N(hooks_key), true);
    int rel = obj < 0 ? -1 : lib_ccsettings::FindTopKey(algo::RestFrom(text, obj), event_key);
    return rel < 0 ? -1 : obj + rel;
}

// Return the command of the first hook in hooks.EVENT of the parsed settings ROOT
// whose command holds MARKER, or an empty string when no hook does.  MARKER names
// the hooks one tool writes (as " -snapshot -repo:" names llt's), whatever path and
// options they name.
strptr lib_ccsettings::GetHook(lib_json::FNode *root, strptr event_name, strptr marker) {
    lib_json::FNode *hooks = lib_json::node_Find(root, "hooks");
    lib_json::FNode *event = hooks ? lib_json::node_Find(hooks, event_name) : NULL;
    strptr ret;
    if (event && event->type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, group, *event) {
            lib_json::FNode *list = lib_json::node_GetArray(&group, "hooks");
            if (list) {
                ind_beg(lib_json::node_c_child_curs, hook, *list) {
                    strptr command = lib_json::strptr_Get(&hook, "command");
                    if (ret == "" && algo::FindStr(command, marker) >= 0) {
                        ret = command;
                    }
                }ind_end;
            }
        }ind_end;
    }
    return ret;
}

// Return TEXT, the settings file at PATH, with a hook that runs COMMAND on
// Claude Code's event EVENT, spliced in the way the env edit is: the group goes
// first in hooks.EVENT, which is made when missing, as is hooks.  ASYNC marks the
// hook async, so Claude Code goes on without waiting for it.  A hook whose
// command holds MARKER and differs from COMMAND gets COMMAND in place of its own and
// keeps its other fields, async among them, so the file keeps one such hook per event;
// the same command in other events stays for their own runs.  Every other byte stays.  TEXT that
// has the hook already is returned as it is; an edit that does not parse back
// with the hook ends the run, leaving the file unchanged.
tempstr lib_ccsettings::AddHook(strptr text, strptr path, strptr event_name, strptr marker, strptr command, bool async) {
    lib_json::FParser parser;
    lib_json::FNode *root = ParseWhole(parser, text);
    vrfy(root && root->type == lib_json_FNode_type_object, tempstr() << "lib_ccsettings: not a json object, left unchanged" << Keyval("path", path));
    lib_json::FNode *hooks = lib_json::node_Find(root, "hooks");
    lib_json::FNode *event = hooks ? lib_json::node_Find(hooks, event_name) : NULL;
    vrfy(!hooks || hooks->type == lib_json_FNode_type_object, tempstr() << "lib_ccsettings: hooks is not a json object" << Keyval("path", path));
    vrfy(!event || event->type == lib_json_FNode_type_array, tempstr() << "lib_ccsettings: the event is not a json array" << Keyval("event", event_name) << Keyval("path", path));
    tempstr ret(text);
    strptr prior = GetHook(root, event_name, marker);
    tempstr value;
    lib_json::JsonSerializeString(command, value);
    if (prior != "" && prior != command) {
        tempstr prior_value;
        lib_json::JsonSerializeString(prior, prior_value);
        // one command can stand in several events: take its first copy after this
        // event's key, which lies in this event's array
        tempstr key_text;
        lib_json::JsonSerializeString(event_name, key_text);
        int key = FindEventKey(text, key_text);
        int rel = key < 0 ? -1 : algo::FindStr(algo::RestFrom(text, key), prior_value);
        int at = rel < 0 ? -1 : key + rel;
        vrfy(at >= 0, tempstr() << "lib_ccsettings: the event is not a key of hooks, or the hook is not in its array, left unchanged" << Keyval("event", event_name) << Keyval("path", path));
        ret = SpliceText(text, at, ch_N(prior_value), value);
    } else if (prior == "") {
        tempstr group;
        group << "{\"hooks\": [{\"type\": \"command\", \"command\": " << value << (async ? ", \"async\": true" : "") << "}]}";
        strptr hooks_key("\"hooks\"");
        tempstr event_key;
        lib_json::JsonSerializeString(event_name, event_key);
        int at = -1;
        tempstr insert;
        if (event) {
            int key = FindEventKey(text, event_key);
            vrfy(key >= 0, tempstr() << "lib_ccsettings: the event is not a key of hooks in the text, left unchanged" << Keyval("event", event_name) << Keyval("path", path));
            at = SkipSpace(text, key + ch_N(event_key), true) + 1;
            insert << group << (lib_json::c_child_N(*event) ? "," : "");
        } else if (hooks) {
            int key = FindTopKey(text, hooks_key);
            vrfy(key >= 0, tempstr() << "lib_ccsettings: hooks is not a key in the text, left unchanged" << Keyval("path", path));
            at = SkipSpace(text, key + elems_N(hooks_key), true) + 1;
            insert << "\n    " << event_key << ": [" << group << "]" << (lib_json::c_child_N(*hooks) ? "," : "\n  ");
        } else {
            at = SkipSpace(text, 0, false) + 1;
            insert << "\n  " << hooks_key << ": {" << event_key << ": [" << group << "]}" << (lib_json::c_child_N(*root) ? "," : "\n");
        }
        ret = SpliceText(text, at, 0, insert);
    }
    lib_json::FParser check;
    lib_json::FNode *result = ParseWhole(check, ret);
    vrfy(result && GetHook(result, event_name, marker) == command, tempstr() << "lib_ccsettings: cannot place the hook, left unchanged" << Keyval("event", event_name) << Keyval("path", path));
    return ret;
}
