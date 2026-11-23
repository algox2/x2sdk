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
// Target: doc (exe) -- Render a markdown document to the terminal
// Exceptions: yes
// Source: cpp/doc/docpage.cpp
//
// The pages this tool writes, one function each.  dev.docpage has a row per page:
// its name is the word a location addresses it by, and its comment says what it
// shows.  Each row is compiled in and bound to the function of the same name, so
// adding a page is a row plus a function.  A function draws the page for the
// location on `_db.page` onto the device that asked: `_db.p_out` is where a browser
// wants the html, and NULL means the screen.

#include "include/algo.h"
#include "include/doc.h"

// Lay the access paths of the ctypes the location names onto the page.
void doc::docpage_accesspath() {
    algo::strptr regx = Pathcomp(doc::_db.page, ":LR");
    if (doc::_db.p_out) {
        doc::PutAccesspath(*doc::_db.p_out, regx);
    } else {
        doc::RenderAccesspath(regx);
    }
}

// Lay what amc generated for the ctypes of a selection onto the page.
void doc::docpage_code() {
    tempstr query(doc::LocQuery(doc::_db.page));
    if (doc::_db.p_out) {
        doc::PutCodeHtml(*doc::_db.p_out, query);
    } else {
        doc::RenderCode(query);
    }
}

// Lay one ctype onto the page: its declaration, the prose about its table, where it sits.
void doc::docpage_ctype() {
    algo::strptr name = Pathcomp(doc::_db.page, ":LR");
    if (doc::_db.p_out) {
        doc::PutCtype(*doc::_db.p_out, name);
    } else {
        doc::RenderCtype(name);
    }
}

// Lay the functions a selection is about, or one function's source, onto the page.
void doc::docpage_func() {
    bool one = doc::FuncsrcQ(doc::_db.page);
    tempstr query(doc::LocQuery(doc::_db.page));
    if (doc::_db.p_out && one) {
        doc::PutFuncsrc(*doc::_db.p_out, doc::_db.page);
    } else if (doc::_db.p_out) {
        doc::PutFunc(*doc::_db.p_out, query);
    } else if (one) {
        doc::RenderFuncsrc(doc::FuncsrcName(doc::_db.page), doc::FuncsrcSrc(doc::_db.page));
    } else {
        doc::RenderFunc(query);
    }
}

// Lay a gstatic table onto the page as a document: each record and the function it stands for.
void doc::docpage_gist() {
    if (doc::_db.p_out) {
        doc::PutGist(*doc::_db.p_out, doc::_db.page);
    } else {
        doc::RenderGist(doc::_db.page);
    }
}

// Lay the page of keys onto the page.
void doc::docpage_help() {
    if (doc::_db.p_out) {
        doc::PutHelp(*doc::_db.p_out);
    } else {
        doc::RenderHelp();
    }
}

// Lay one namespace onto the page: its ctypes, sources, dependencies, inputs, tests.
void doc::docpage_ns() {
    algo::strptr ns = Pathcomp(doc::_db.page, ":LR");
    if (doc::_db.p_out) {
        doc::PutNs(*doc::_db.p_out, ns);
    } else {
        doc::RenderNs(ns);
    }
}

// Lay the message roots, or one message, onto the page.
void doc::docpage_msg() {
    if (doc::_db.p_out) {
        doc::PutMsg(*doc::_db.p_out, doc::_db.page);
    } else {
        doc::RenderMsg(doc::_db.page);
    }
}

// Lay the records a query selects onto the page.
void doc::docpage_query() {
    if (doc::_db.p_out) {
        doc::PutQuery(*doc::_db.p_out, doc::_db.page);
    } else {
        doc::RenderQuery(doc::_db.page);
    }
}

// Return the page the location LOC asks for, or NULL when no generated page answers
// for it.  The word before the first colon names the page.  A location with no such
// word is the records of a query.  A bare key is a page about the whole tree, whose
// own name is the location.  A function's source such as `cpp/doc/ns.cpp:NavText`
// has a path before its colon and answers to the row of `func:`.
doc::FDocpage *doc::Docpage(algo::strptr loc) {
    tempstr word(doc::ViewWord(loc));
    doc::FDocpage *ret = NULL;
    if (doc::BarepageQ(loc)) {
        ret = doc::ind_docpage_Find(loc);
    } else if (doc::FuncsrcQ(loc)) {
        ret = doc::ind_docpage_Find("func");
    } else if (ch_N(word) > 0) {
        ret = doc::ind_docpage_Find(word);
    } else if (doc::RecordsQ(loc)) {
        ret = doc::ind_docpage_Find("query");
    }
    return ret;
}
