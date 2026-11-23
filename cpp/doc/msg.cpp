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
// Source: cpp/doc/msg.cpp
//
// A protocol is a header and the messages that begin with it.  The header has a field
// saying which message follows (dmmeta.typefld names it), and each message embeds the
// header as its first member, which is reftype Base.  The pages below walk those
// two tables: from the header to the messages that share it, and from a message to
// the dispatches that receive it.

#include "include/algo.h"
#include "include/doc.h"

// Return the ctype the message header field FIELD belongs to.
static algo::strptr Hdrctype(algo::strptr field) {
    return Pathcomp(field, ".RL");
}

// Return the comment on the ctype NAME, and nothing when the tree holds no such ctype.
static algo::strptr Ctypecomment(algo::strptr name) {
    doc::FCtype *ctype = doc::ind_ctype_Find(name);
    return ctype ? algo::strptr(ctype->comment) : algo::strptr();
}

// Return the comment on the dispatch NAME, which says what that branch reads.
static algo::strptr Dispatchcomment(algo::strptr name) {
    doc::FDispatch *dispatch = doc::ind_dispatch_Find(name);
    return dispatch ? algo::strptr(dispatch->comment) : algo::strptr();
}

// Return how many bytes the message NAME takes on the wire, with a trailing plus when
// it ends in a varlen tail.  The plus separates a size from a floor.
static tempstr Msgsize(algo::strptr name) {
    doc::FMsg *msg = doc::ind_msg_Find(name);
    bool varlen = false;
    tempstr ret;
    if (msg) {
        ind_beg(doc::msg_c_msgfield_curs, msgfield, *msg) {
            varlen = varlen || msgfield.fldtype == algo_Fldtype_varlen;
        }ind_end;
        ret << msg->len << (varlen ? "+" : "");
    }
    return ret;
}

// Append the wire layout of the message NAME to OUT: every leaf field, where it
// begins and how wide it is.  A computed field (cppfunc) takes no bytes and is left
// out.  A reader of a packet capture needs this table, because the offsets come from
// amc's alignment, packing and cloned header.  A varlen has no width: the last ends
// where the header's length says and every other where the end field amc adds says,
// and its offset is where the varlen area begins.  The rows follow the byte order by
// stepping the offsets, which handles the ten messages that put two fields at one
// offset without a tiebreak rule.
static void PutMsgwire(algo::cstring &out, algo::strptr name) {
    doc::FMsg *msg = doc::ind_msg_Find(name);
    tempstr body;
    int last = 0;
    int n = 0;
    if (msg) {
        ind_beg(doc::msg_c_msgfield_curs, msgfield, *msg) {
            last = i32_Max(last, msgfield.offset);
        }ind_end;
        frep_(at, last + 1) {
            ind_beg(doc::msg_c_msgfield_curs, msgfield, *msg) {
                if (msgfield.offset == int(at) && msgfield.fldtype != algo_Fldtype_cppfunc) {
                    n++;
                    body << "|";
                    doc::PutTablecell(body, tempstr() << "`" << doc::name_Get(msgfield) << "`");
                    doc::PutTablecell(body, tempstr() << msgfield.offset);
                    tempstr bytes;
                    if (msgfield.fldtype == algo_Fldtype_varlen) {
                        bytes << "to the end";
                    } else if (msgfield.fldtype == algo_Fldtype_varlen2) {
                        bytes << "to the end field at " << msgfield.aux;
                    } else {
                        bytes << msgfield.width;
                    }
                    doc::PutTablecell(body, bytes);
                    doc::PutTablecell(body, tempstr() << "[" << msgfield.arg << "](ctype:" << msgfield.arg << ")"
                                      << (msgfield.fldtype == algo_Fldtype_fixed_be ? ", big-endian" : ""));
                    body << eol;
                }
            }ind_end;
        }
    }
    if (n > 0) {
        doc::PutSecthead(out, "wire-layout", "Wire Layout");
        out << "| " << doc::Count(n, "field") << " | offset | bytes | reads as |" << eol
            << "|---|---|---|---|" << eol << body << eol;
    }
}

// Return the type the message NAME is dispatched by, as its author wrote it.  The
// expression is kept and not amc's number, because `'A'` shows a character on the
// wire where 65 does not.
static tempstr Msgtypeof(algo::strptr name) {
    doc::FMsgtype *msgtype = doc::ind_msgtype_Find(name);
    tempstr ret;
    if (msgtype) {
        ret << msgtype->type;
    }
    return ret;
}

// Return the roots of every protocol in the tree, as markdown.  A root is a ctype
// carrying a type field, which tells a reader of the wire which message they hold.
// Each entry opens its protocol.
tempstr doc::MsgrootText() {
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_typefld_curs, typefld, doc::_db) {
        algo::strptr name = Hdrctype(typefld.field);
        n++;
        body << "|";
        doc::PutTablecell(body, tempstr() << "[" << name << "](msg:" << name << ")");
        doc::PutTablecell(body, tempstr() << "`" << Pathcomp(typefld.field, ".RR") << "`");
        doc::PutTablecell(body, Ctypecomment(name));
        body << eol;
    }ind_end;
    tempstr ret;
    ret << "## Messages" << eol << "<a href=\"#messages\"></a>" << eol << eol;
    ret << "A message header and the messages that begin with it are one protocol." << eol << eol;
    ret << "| " << doc::Count(n, "protocol") << " | type field | what it is |" << eol
        << "|---|---|---|" << eol << body << eol;
    return ret;
}

// Append the messages that begin with the header NAME to OUT, each leading to its page.
// The set is every field of reftype Base naming the header, because gendb.msg has no
// row for a message with a varlen field.
static void PutMsgset(algo::cstring &out, algo::strptr name) {
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_field_curs, field, doc::_db) {
        bool base = field.reftype == "Base" && field.arg == name;
        algo::strptr msg = Hdrctype(field.field);
        if (base) {
            n++;
            body << "|";
            doc::PutTablecell(body, tempstr() << "[" << msg << "](msg:" << msg << ")");
            doc::PutTablecell(body, tempstr() << "`" << Msgtypeof(msg) << "`");
            doc::PutTablecell(body, Msgsize(msg));
            doc::PutTablecell(body, Ctypecomment(msg));
            body << eol;
        }
    }ind_end;
    if (n > 0) {
        doc::PutSecthead(out, "messages", "Messages");
        out << "| " << doc::Count(n, "message") << " | type | size | what it carries |" << eol
            << "|---|---|---|---|" << eol << body << eol;
    }
}

// Append the dispatches that receive the message NAME to OUT, each leading to its
// handler.  A dmmeta.dispatch_msg row says the message is one case of a dispatch, so
// a reader walks from the wire to the code that reads it in two steps.
static void PutMsgrecv(algo::cstring &out, algo::strptr name) {
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_dispatch_msg_curs, dispatch_msg, doc::_db) {
        if (doc::ctype_Get(dispatch_msg) == name) {
            n++;
            body << "|";
            doc::PutTablecell(body, tempstr() << "[" << doc::dispatch_Get(dispatch_msg)
                              << "](dispatch_msg:" << dispatch_msg.dispatch_msg << ")");
            doc::PutTablecell(body, Dispatchcomment(doc::dispatch_Get(dispatch_msg)));
            body << eol;
        }
    }ind_end;
    if (n > 0) {
        doc::PutSecthead(out, "received-in", "Received In");
        out << "| " << doc::Count(n, "dispatch") << " | what it reads |" << eol
            << "|---|---|" << eol << body << eol;
    }
}

// Return what the page about the message NAME says beyond its declaration, as
// markdown.  A header answers what begins with it, the protocol it heads.  A message
// answers where it is read, every dispatch carrying it.  A ctype that is neither
// yields the empty string and the page is its declaration alone.
tempstr doc::MsgText(algo::strptr name) {
    tempstr ret;
    PutMsgset(ret, name);
    PutMsgwire(ret, name);
    PutMsgrecv(ret, name);
    return ret;
}

// Lay the page about the message location LOC onto the page at the terminal.
void doc::RenderMsg(algo::strptr loc) {
    algo::strptr name = Pathcomp(loc, ":LR");
    if (ch_N(name) == 0) {
        doc::ParseText(doc::MsgrootText());
        doc::RenderDoc();
    } else {
        doc::RenderCtype(name);
        tempstr text(doc::MsgText(name));
        if (ch_N(text) > 0) {
            doc::EndRow();
            doc::ParseText(text);
            doc::RenderDoc();
        }
    }
}
