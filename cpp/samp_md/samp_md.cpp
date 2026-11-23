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
// Target: samp_md (exe) -- Sample market data: a matcher's book, a keyed stream per symbol
// Exceptions: yes
// Source: cpp/samp_md/samp_md.cpp
//
// samp_md reads a matcher's tape and writes the book it describes as market data, one keyed
// stream per symbol: <out>/<symbol>.  A resting order is the key o/<order>, its value the
// order's whole state, and a delete of the key ends it.  A trade goes under the key last.  So
// a reader takes one symbol's book with one snapshot read of that stream and follows it for
// that symbol's changes alone.
// Every record states a value outright, never a change such as "40 less": a browser that
// takes a snapshot and then follows from the eof it took before sees some records twice.
// Comptest samp_md.Smoke holds the values.
// Every tape record names its symbol, and a trade states what it leaves of the resting order,
// so each record maps to one market data record and samp_md keeps no book.  The symbols come
// from -symbol, because a checkpointing reader declares its outputs before it connects.  A
// record of an unlisted symbol is dropped.
// Named a cut (-cut), it is a checkpointing native-api userproc that resumes from the cut and
// appends at producer-sequenced positions; its snapshot holds only the positions the cut
// needs.  Named no cut, it is a pipe filter, `samp_meng | samp_md`, that prints each record
// with the stream it goes to.

#include "include/algo.h"
#include "include/samp_md.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// Write the record VALUE under KEY on the stream of SYMBOL, or a delete of KEY when VALUE is
// NULL: to the output stream when this reader checkpoints, else as one stdout line, the
// record's tuple with the stream as its last attribute.
static void EmitKeyed(samp_md::FSymbol &symbol, algo::strptr key, ams::MsgHeader *value) {
    x2::KeyedFlags flags;
    x2::del_Set(flags, value == NULL);
    algo::memptr payload = value ? algo::memptr((u8*)value, value->length) : algo::memptr();
    algo::ByteAry buf;
    x2::KeyedMsg *keyed = samp_md::KeyedMsg_FmtByteAry(buf, algo::UnTime(), flags, key, payload);
    if (lib_x2cli::_db.c_ckpt) {
        lib_x2cli::CkptEmit(symbol.c_out, &Castbase(*keyed));
    } else {
        tempstr line;
        (void)ams::MsgHeaderMsgs_PrintMsg(line, Castbase(*keyed), keyed->length);
        prlog(line<<Keyval("stream", symbol.path));
    }
}

// Write an order of SYMBOL under its key: order ORDER rests on side BUY at PRICE with QTY left.
static void EmitOrder(samp_md::FSymbol &symbol, u64 order, bool buy, ams::I64Price8 price, u32 qty) {
    ams::SampMdOrderMsg out;
    out.order = order;
    out.symbol = symbol.symbol;
    out.buy = buy;
    out.price = price;
    out.qty = qty;
    EmitKeyed(symbol, tempstr() << "o/" << order, &Castbase(out));
}

// Write the order MSG announces.
void samp_md::In_SampMengNewOrderMsg(ams::SampMengNewOrderMsg &msg) {
    if (samp_md::FSymbol *symbol = ind_symbol_Find(msg.symbol)) {
        EmitOrder(*symbol, msg.order, msg.buy, msg.price, msg.qty);
    }
}

// Write trade MSG under its symbol's last trade, and what it leaves of the resting order it
// filled.  An emptied order keeps its key and its last value until the matcher's next
// cancel deletes it: a value of quantity zero would draw an empty order until then.
void samp_md::In_SampMengOrderTradeMsg(ams::SampMengOrderTradeMsg &msg) {
    if (samp_md::FSymbol *symbol = ind_symbol_Find(msg.symbol)) {
        ams::SampMdTradeMsg out;
        out.symbol = msg.symbol;
        out.order = msg.order;
        out.buy = msg.buy;
        out.price = msg.price;
        out.qty = msg.qty;
        EmitKeyed(*symbol, "last", &Castbase(out));
        if (msg.left > 0) {
            EmitOrder(*symbol, msg.order, msg.buy, msg.price, msg.left);
        }
    }
}

// Delete the key of the order MSG cancels.
void samp_md::In_SampMengCancelOrderMsg(ams::SampMengCancelOrderMsg &msg) {
    if (samp_md::FSymbol *symbol = ind_symbol_Find(msg.symbol)) {
        EmitKeyed(*symbol, tempstr() << "o/" << msg.order, NULL);
    }
}

// h_ckpt_input hook: read one tape record MSG and checkpoint when this reader's schedule says.
static void CkptInputCb(samp_md::FDb &db, ams::MsgHeader &msg) {
    db.n_in++;
    samp_md::In_Dispatch(msg);
    u32 every = db.cmdline.ckpt_every;
    if (every > 0 && db.n_in % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// h_auth_ok hook: resume, which for a checkpointed client is one call.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Route an inbound lib_ams message into In_Dispatch.  In stdio mode lib_ams gives a text line
// as an InputLineMsg, which is parsed as an ams message.
static void OnRecv(lib_ams::FShm &shm, ams::MsgHeader &msg) {
    (void)shm;
    if (ams::InputLineMsg *ilm = ams::InputLineMsg_Castdown(msg)) {
        algo::strptr line = Trimmed(ams::payload_Getary(*ilm));
        algo::ByteAry buf;
        if (samp_md::In_ReadMsgMaybe(line, buf)) {
            samp_md::In_Dispatch(*(ams::MsgHeader*)buf.ary_elems);
        }
    } else {
        samp_md::In_Dispatch(msg);
    }
}

// Make a symbol row for each name of -symbol, in list order, with its stream path.  A repeated
// name keeps its first row.  The order is fixed, because the cut pairs each declared output
// with its position by its place in the list.
static void CreateSymbols() {
    ind_beg(algo::Sep_curs, name, samp_md::_db.cmdline.symbol, ',') {
        ams::SampMengSymbol key(Trimmed(name));
        if (key.symbol != "" && !samp_md::ind_symbol_Find(key)) {
            samp_md::FSymbol &symbol = samp_md::symbol_Alloc();
            symbol.symbol = key;
            symbol.path = algo::DirFileJoin(samp_md::_db.cmdline.out, key.symbol);
            (void)samp_md::symbol_XrefMaybe(symbol);
        }
    }ind_end;
}

// Run in the mode the options choose: with -cut, or as a template child, a checkpointing X2
// reader declaring one output per symbol; otherwise a pipe filter.  A reader that names no
// symbol refuses to start.
void samp_md::Main() {
    CreateSymbols();
    bool ckpt = _db.cmdline.cut != "" || lib_x2cli::CkptProcMemberQ(_db.cmdline.proc);
    if (samp_md::ind_symbol_N() == 0) {
        prerr("samp_md.no_symbol"
              <<Keyval("comment", "name the symbols to serve with -symbol:SYM0,SYM1"));
        algo_lib::_db.exit_code = 1;
    } else if (ckpt) {
        lib_x2cli::Init();
        lib_x2cli::_db.cmdline.procname = "samp_md";
        lib_x2cli::_db.cmdline.quiet = true;
        lib_x2cli::CkptInit(_db.cmdline.cut, _db.cmdline.snap);
        ind_beg(samp_md::_db_symbol_curs, symbol, samp_md::_db) {
            symbol.c_out = &lib_x2cli::CkptAddOutput(symbol.path);
        }ind_end;
        lib_x2cli::CkptAddInput(_db.cmdline.in);
        lib_x2cli::h_ckpt_input_Set2(_db, CkptInputCb);
        lib_x2cli::h_auth_ok_Set0(AuthOkCb);
        lib_x2cli::BeginConnect(_db.cmdline.proc);
    } else {
        lib_ams::Init(_db.cmdline.proc, OnRecv);
    }
    if (samp_md::ind_symbol_N() > 0) {
        samp_md::MainLoop();
    }
}
