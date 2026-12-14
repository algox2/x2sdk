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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Source: cpp/lib_x2cli/appmsg.cpp
//
// An app numbers its own openacr messages without regard to X2's numbers or another app's,
// so two apps on one cluster can use one number.  The office gives each layout a number
// from the range kept for them (x2db_Appmsg_type_first and up).  The app keeps its own
// numbers, compiled into its code, and this library translates at the boundary: a message
// the app publishes leaves with the cluster's number, and a record it reads arrives with
// its own.  Only the outermost app header is translated, the message inside any X2
// wrappers, since the office refuses a layout that nests a message.  A reader that
// registered nothing sees the cluster's numbers, as every store does.

#include "include/algo.h"
#include "include/lib_x2cli.h"
#include "include/lib_x2prot.h"

// Return the outermost app message MSG carries: the message inside its X2 wrappers
// (UnwrapMsg), or MSG itself when it wraps nothing.
ams::MsgHeader &lib_x2cli::OutermostMsg(ams::MsgHeader &msg) {
    ams::MsgHeader *leaf = &msg;
    while (ams::MsgHeader *inner = lib_x2cli::UnwrapMsg(*leaf)) {
        leaf = inner;
    }
    return *leaf;
}

// Make REQUEST_ID the id of the appmsg command out for layout ROW, the null id when none
// is out.  This is the one place the id changes, so FDb.ind_appmsg_req finds each ask.
void lib_x2cli::AppmsgReqSet(lib_x2cli::FAppmsg &row, x2::RequestId request_id) {
    lib_x2cli::ind_appmsg_req_Remove(row);
    row.request_id = request_id;
    if (request_id != x2::RequestId()) {
        vrfy_(lib_x2cli::ind_appmsg_req_InsertMaybe(row));
    }
}

// The main connection logged in.  An ask out on a connection that is gone is answered
// nowhere, so every layout with neither a number nor a refusal is asked for again
// (AppmsgAskDrain); an answer to an earlier ask names a request id no layout holds, and is
// the app's to ignore.
void lib_x2cli::AppmsgLogin() {
    ind_beg(lib_x2cli::_db_appmsg_curs, row, lib_x2cli::_db) if (row.type == 0 && ch_N(row.error) == 0) {
        AppmsgReqSet(row, x2::RequestId());
        row.refusal = "";
    }ind_end;
    lib_x2cli::AppmsgAskDrain();
}

// Ask the office, on the main connection once it has logged in, for the number of each
// registered layout that has neither a number nor a refusal and is not asked for yet.  Each
// ask is an appmsg -create command under a request id of the library's own, answered
// through In_GUCmdOutputMsg.  Called when a layout is registered and when the main
// connection logs in.
void lib_x2cli::AppmsgAskDrain() {
    lib_x2cli::FConn *conn = lib_x2cli::MainConn();
    ind_beg(lib_x2cli::_db_appmsg_curs, row, lib_x2cli::_db) if (conn && row.type == 0 && ch_N(row.error) == 0 && row.request_id == x2::RequestId()) {
        AppmsgReqSet(row, lib_x2cli::NextLibRequestId());
        tempstr cmdline;
        cmdline << "appmsg " << row.schema_id << " -create";
        algo::ByteAry buf;
        lib_x2cli::UGCmdMsg_FmtByteAry(buf, row.request_id, ams::ProcId(), cmdline);
        lib_x2cli::SendMsg(*conn, ary_Getary(buf));
    }ind_end;
}

// Register TEXT, an openacr layout of one of the app's messages, and return its row, or
// NULL when TEXT starts with no gendb.msg row.  The call asks the office for the layout's
// number and returns at once; h_appmsg is called with each layout as it gets its number or
// a refusal, and AppmsgSettledQ says when every registered layout has one.  The layout
// must already be on /sys/schema, since the gateway fetches it from there for the office.
// Registering a layout again asks nothing more, unless the office refused it: a refusal
// can be transient, such as a timeout, or end once an operator stores the layout or
// grants the capability, so the app registers the layout again to ask again.  A layout of
// a type number outside the app's numbers, and a second layout of a type number already
// registered, are refused at once and for good.  A checkpointing client registers none,
// since its inputs and state reach it past the translation.  An app waits for its layouts
// to settle before it publishes or reads their messages: PubWrite refuses a publish of a
// message whose layout has no number yet.
lib_x2cli::FAppmsg *lib_x2cli::AppmsgRegister(algo::strptr text) {
    vrfy(!_db.c_ckpt, "lib_x2cli: a checkpointing client registers no layouts");
    gendb::Msg msg;
    bool read = gendb::Msg_ReadStrptrMaybe(msg, lib_x2prot::GetOpenacrFirstRow(text));
    x2::SchemaId id = read ? lib_x2prot::GetSchemaId(x2::Schemakind(x2_Schemakind_openacr), msg.ctype, text) : x2::SchemaId();
    lib_x2cli::FAppmsg *ret = read ? lib_x2cli::ind_appmsg_Find(id) : NULL;
    bool fresh = read && !ret;
    lib_x2cli::FAppmsg *same = fresh ? lib_x2cli::ind_appmsg_local_Find(u32(msg.type)) : NULL;
    // A number of the cluster's range reads back as the cluster's own, and 0 marks no type,
    // so the app's numbers lie below the range.
    bool outside = fresh && (u32(msg.type) == 0 || u32(msg.type) >= u32(x2db_Appmsg_type_first));
    if (fresh) {
        ret = &lib_x2cli::appmsg_Alloc();
        ret->schema_id = id;
        ret->local_type = u32(msg.type);
        ret->ctype = msg.ctype;
        ret->text = text;
        if (outside) {
            ret->error << ret->ctype << " has type " << ret->local_type << ", outside the app's numbers 1 to " << (u32(x2db_Appmsg_type_first) - 1);
        } else if (same) {
            // The library maps each app number to one cluster number, so a second layout of the
            // number is refused and stays out of ind_appmsg_local.
            ret->error << same->ctype << " registered type " << ret->local_type << " already, under layout " << same->schema_id;
        }
        vrfy_(lib_x2cli::appmsg_XrefMaybe(*ret));
    }
    // A refusal of the office's is of a layout that ind_appmsg_local holds, where the
    // library's own refusals never go.
    bool retry = read && !fresh && ret->type == 0 && ch_N(ret->error) > 0 && lib_x2cli::ind_appmsg_local_Find(ret->local_type) == ret;
    if (retry) {
        ret->error = "";
        ret->refusal = "";
    }
    if (fresh && ch_N(ret->error) > 0) {
        lib_x2cli::h_appmsg_Call(*ret);
    }
    lib_x2cli::AppmsgAskDrain();
    return ret;
}

// TRUE when every layout the app registered has a number, or a refusal that says why it
// has none.
bool lib_x2cli::AppmsgSettledQ() {
    bool ret = true;
    ind_beg(lib_x2cli::_db_appmsg_curs, row, lib_x2cli::_db) {
        ret = ret && (row.type != 0 || ch_N(row.error) > 0);
    }ind_end;
    return ret;
}

// Return the registered layout the appmsg command REQUEST_ID asks for, or NULL when
// REQUEST_ID asks for none.
static lib_x2cli::FAppmsg *AppmsgByRequest(x2::RequestId request_id) {
    return lib_x2cli::ind_appmsg_req_Find(request_id);
}

// Output MSG of a command.  The answer to the library's own appmsg command is the
// library's, and the app does not see it.  The command runs on the office of every node,
// and only the writer's office answers with the x2db.appmsg row that gives the layout its
// number, so the row settles the layout as it arrives.  A stderr line may come from any
// office, or from the gateway, ahead of the writer's row, so it settles nothing: the first
// is kept, and the end of the command makes it the refusal when no row came (AppmsgEnd).
// Any other output is the app's.
void lib_x2cli::In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg) {
    lib_x2cli::FAppmsg *row = AppmsgByRequest(msg.request_id);
    if (row) {
        _db.withhold = true;
        bool err = algo::strptr(logcat_Getary(msg)) == "stderr";
        algo::strptr text = text_Getary(msg);
        ind_beg(algo::Line_curs, line, text) {
            x2db::Appmsg answer;
            if (err && ch_N(line) > 0 && ch_N(row->refusal) == 0) {
                row->refusal = line;
            } else if (!err && x2db::Appmsg_ReadStrptrMaybe(answer, line) && answer.appmsg == row->schema_id && row->type == 0) {
                row->type = answer.type;
                lib_x2cli::ind_appmsg_type_InsertMaybe(*row);
                lib_x2cli::h_appmsg_Call(*row);
            }
        }ind_end;
    }
}

// The end of request MSG.  The end of the library's own appmsg command closes the ask: a
// layout that got no number by then is refused, with the first stderr line of the command,
// so AppmsgSettledQ ends its wait.  Return whether MSG ends such a command.
bool lib_x2cli::AppmsgEnd(x2::GUEndRequestMsg &msg) {
    lib_x2cli::FAppmsg *row = AppmsgByRequest(msg.request_id);
    if (row) {
        AppmsgReqSet(*row, x2::RequestId());
        if (row->type == 0 && ch_N(row->error) == 0) {
            row->error = ch_N(row->refusal) > 0 ? algo::strptr(row->refusal) : algo::strptr("the office gave the layout no type number");
            lib_x2cli::h_appmsg_Call(*row);
        }
    }
    return row != NULL;
}

// Return the cluster's type number of the outermost app message in MSG: its own type when
// that is a number of the cluster's range, the number the office gave it when the app
// registered its layout, or 0 when it is neither.
u32 lib_x2cli::AppmsgClusterType(ams::MsgHeader &msg) {
    ams::MsgHeader &leaf = lib_x2cli::OutermostMsg(msg);
    lib_x2cli::FAppmsg *row = leaf.type < u32(x2db_Appmsg_type_first) ? lib_x2cli::ind_appmsg_local_Find(leaf.type) : NULL;
    u32 ret = leaf.type >= u32(x2db_Appmsg_type_first) ? leaf.type : 0;
    if (row) {
        ret = row->type;
    }
    return ret;
}

// Give MSG, a payload the app publishes, the cluster's number, and return whether it may
// go out: the outermost app message, when its type is one of a layout the app registered,
// takes the number the office gave the layout.  With APPLY false nothing changes, and the
// return says whether every such layout has its number, since a message sent under the
// app's own number would stay on the stream under a number another app may use.
static bool AppmsgOutOne(ams::MsgHeader &msg, bool apply) {
    ams::MsgHeader &leaf = lib_x2cli::OutermostMsg(msg);
    lib_x2cli::FAppmsg *row = lib_x2cli::ind_appmsg_local_Find(leaf.type);
    if (apply && row && row->type != 0) {
        leaf.type = row->type;
    }
    return !row || row->type != 0;
}

// Translate FRAMES, the publish frames bound for the gateway, in place when APPLY: every
// payload of an x2.Seqmsg or an x2.UGPubMsg leaves with the cluster's number
// (AppmsgOutOne).  Return whether every app message among them has its number.  An app
// that registered nothing sends its frames as written.
bool lib_x2cli::AppmsgOut(algo::memptr frames, bool apply) {
    bool ret = true;
    if (lib_x2cli::appmsg_N() > 0) {
        ind_beg(ams::MsgHeader_curs, frame, frames) {
            x2::Seqmsg *seqmsg = x2::Seqmsg_Castdown(*frame);
            x2::UGPubMsg *pub = x2::UGPubMsg_Castdown(*frame);
            ams::MsgHeader *payload = seqmsg ? x2::payload_Get(*seqmsg) : NULL;
            if (payload) {
                ret = AppmsgOutOne(*payload, apply) && ret;
            }
            if (pub) {
                ind_beg(x2::UGPubMsg_record_curs, rec, *pub) {
                    ret = AppmsgOutOne(rec, apply) && ret;
                }ind_end;
            }
        }ind_end;
    }
    return ret;
}

// Return the message that the app's numbers go into for MSG: MSG itself, or a
// copy of MSG in appmsgbuf when MSG lies in a board, which other readers share.
static ams::MsgHeader *AppmsgDest(ams::MsgHeader &msg) {
    ams::MsgHeader *ret = &msg;
    if (lib_ams::BoardPtrQ(&msg)) {
        ary_Setary(lib_x2cli::_db.appmsgbuf, algo::aryptr<u8>((u8*)&msg, i32(msg.length)));
        ret = (ams::MsgHeader*)lib_x2cli::_db.appmsgbuf.ary_elems;
    }
    return ret;
}

// Give the app's own number to PAYLOAD, a payload of MSG: the outermost app
// message, when its type is the number the office gave a layout the app
// registered, takes the app's number back.  OUT is the message the stores go
// to, or NULL until a payload needs one (AppmsgDest).  Return OUT as updated.
static ams::MsgHeader *AppmsgInOne(ams::MsgHeader &msg, ams::MsgHeader &payload, ams::MsgHeader *out) {
    ams::MsgHeader &leaf = lib_x2cli::OutermostMsg(payload);
    lib_x2cli::FAppmsg *row = leaf.type >= u32(x2db_Appmsg_type_first) ? lib_x2cli::ind_appmsg_type_Find(leaf.type) : NULL;
    if (row) {
        out = out ? out : AppmsgDest(msg);
        ams::MsgHeader &dest = *(ams::MsgHeader*)((u8*)out + ((u8*)&leaf - (u8*)&msg));
        dest.type = row->local_type;
    }
    return out;
}

// Return MSG, a message about to reach the app, as the app reads it: every payload of a
// read record, and of each record of a query answer, carries the app's number
// (AppmsgInOne).  A message in a board comes back as a copy in appmsgbuf, valid until the
// next call; any other message comes back as MSG, changed in place.  An app that
// registered nothing reads the cluster's numbers.
ams::MsgHeader &lib_x2cli::AppmsgIn(ams::MsgHeader &msg) {
    x2::Txnmsg *txnmsg = lib_x2cli::appmsg_N() > 0 ? x2::Txnmsg_Castdown(msg) : NULL;
    x2::GUQueryRecMsg *answer = lib_x2cli::appmsg_N() > 0 ? x2::GUQueryRecMsg_Castdown(msg) : NULL;
    ams::MsgHeader *out = NULL;
    if (txnmsg) {
        ind_beg(x2::Txnmsg_payload_curs, payload, *txnmsg) {
            out = AppmsgInOne(msg, payload, out);
        }ind_end;
    }
    if (answer) {
        ind_beg(x2::GUQueryRecMsg_rec_curs, rec, *answer) {
            x2::Txnmsg *rectxn = x2::Txnmsg_Castdown(rec);
            if (rectxn) {
                ind_beg(x2::Txnmsg_payload_curs, payload, *rectxn) {
                    out = AppmsgInOne(msg, payload, out);
                }ind_end;
            }
        }ind_end;
    }
    return out ? *out : msg;
}
