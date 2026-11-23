// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Target: samp_meng (exe) -- Sample matching engine
// Exceptions: yes
// Source: cpp/samp_meng/samp_meng.cpp -- Main source
//
// samp_meng matches orders: it reads an order log into a book and emits the trades, new
// orders and cancels that follow.  It runs in either of two shapes, and the shape decides
// what the platform can promise about it.
// Named a cut (-cut), it is a checkpoint-enabled native-api userproc that resumes from the
// cut, checkpoints its book on its own schedule, and appends its output under a replica tag.
// lib_x2cli (cpp/lib_x2cli/ckpt.cpp) does all of that; this file adds the book, the three
// hooks, the book's state records, and the matcher's metrics.  In this shape the matcher is
// deterministic, so two can publish one tape: its clock is the sequencing time of the record
// it reads, so every copy reading position K computes the same output byte for byte.
// Named no cut, it is a pipe filter, `x2read | samp_meng | x2write`, reading and emitting
// through lib_ams.  A pipe carries no sequencing time, so the clock is the wall clock and the
// matcher is a deterministic function of nothing: fine as a demonstration, and two copies
// may not share one output.

#include "include/algo.h"
#include "include/samp_meng.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// Emit a message to the matcher's append stream when this matcher checkpoints, else through
// lib_ams (binary to the output shm, or ssim text on stdout).
//
// The two differ beyond transport.  A checkpointed matcher's records are producer-sequenced:
// their position is a function of the input position, so a restart re-derives them at the
// positions they occupy and a twin's copies collapse against them.  A lib_ams emit is
// positionless and lands wherever the downstream stream ends.  The test is whether a
// checkpoint sequence exists: a template's child names its cut through -proc, and its -cut
// stays empty.
template<class T> static void Emit(T &msg) {
    if (lib_x2cli::_db.c_ckpt) {
        lib_x2cli::CkptEmit(samp_meng::_db.c_out, &Castbase(msg));
    } else {
        lib_ams::EmitMsg(Castbase(msg));
    }
}

void samp_meng::In_SampMengTextMsg(ams::SampMengTextMsg &) {
}

// Bring SYMBOL into the book with its two order queues and return true when it was not there
// already.  A symbol's id is its position among the symbols, so creation order is part of the
// book's state.
//
// Creating and announcing a symbol are separate because a restore creates without
// announcing: the output stream already carries the announcement, and re-emitting it during
// a resume would append a record no input asked for.
static bool CreateSymbol(ams::SampMengSymbol name) {
    samp_meng::FSymbol &symbol = samp_meng::ind_symbol_GetOrCreate(name);
    bool fresh = symbol.id == 0;
    if (fresh) {
        symbol.id = samp_meng::symbol_N();
        for (int i=0; i<2; i++) {
            samp_meng::FOrdq &ordq=samp_meng::ordq_Alloc();
            ordq.p_symbol=&symbol;
            samp_meng::ordq_XrefMaybe(ordq);
        }
    }
    return fresh;
}

// Bring USER into the book, and report whether it was not there already.
static bool CreateUser(i32 user) {
    int n_user = samp_meng::ind_user_N();
    samp_meng::ind_user_GetOrCreate(user);
    return samp_meng::ind_user_N() > n_user;
}

// Create new symbol
void samp_meng::In_SampMengNewSymbolReqMsg(ams::SampMengNewSymbolReqMsg &msg) {
    if (CreateSymbol(msg.symbol)) {
        ams::SampMengNewSymbolMsg out;
        out.symbol = msg.symbol;
        Emit(out);
    }
}

// Create new user
void samp_meng::In_SampMengNewUserReqMsg(ams::SampMengNewUserReqMsg &msg) {
    if (CreateUser(msg.user)) {
        ams::SampMengNewUserMsg out;
        out.user = msg.user;
        Emit(out);
    }
}

// File ORDER on the book of SYMBOL, on side BUY, under the key that sorts the best price first
// and, at one price, the lowest order id.  The live path and the restore both call it, so a
// restored book sorts as the live one did.
static void FileOrder(samp_meng::FOrder &order, samp_meng::FSymbol &symbol, bool buy) {
    order.p_ordq = &samp_meng::c_ordq_qFind(symbol, !buy);
    order.ordkey.price = algo::i64_NegateIf(order.price.value, buy);
    order.ordkey.order = order.order;
    samp_meng::order_XrefMaybe(order);
}

// True when ORDER rests on the buy side: the first of its symbol's two queues holds the bids.
static bool BuyQ(samp_meng::FOrder &order) {
    return order.p_ordq == samp_meng::c_ordq_Find(*order.p_ordq->p_symbol, 0);
}

// Match new order MSG against the other side of its symbol's book, publish a trade for each
// resting order it fills, and rest what is left, or drop it when MSG is IOC.  An order naming
// a symbol or user the book lacks produces nothing.
//
// The best resting order trades first: the best price, and at one price the lowest order id,
// which is arrival order.  Matching stops at the first resting order that does not cross,
// since no order behind it crosses either (comptest samp_exch.Addorder).
// The output order is: a trade per fill, a cancel for each resting order a fill empties, and
// the NewOrder of the remainder last (samp_meng.Smoke, samp_exch.Sim).  A trade carries the
// resting order's symbol, side and remaining quantity, and a cancel its symbol, so a tape
// reader such as samp_md keeps no book of its own.
//
// The order is stamped with _db.now, not the wall clock, which is what makes this matcher
// reproducible.  The stamp reaches the emitted SampMengNewOrderMsg, so a wall-clock stamp
// would give a different tape every run and a twin would disagree about timestamps, a
// disagreement the appender's dedup cannot detect.
void samp_meng::In_SampMengNewOrderReqMsg(ams::SampMengNewOrderReqMsg &msg) {
    samp_meng::FUser *user = ind_user_Find(msg.user);
    samp_meng::FSymbol *symbol = ind_symbol_Find(msg.symbol);
    if (user && symbol) {
        bool buy = msg.qty > 0;
        samp_meng::FOrder &order = order_Alloc();
        order.order = _db.next_order_id++;
        order.price = msg.price;
        order.time = _db.now;
        order.qty = labs(msg.qty);
        order.p_user = user;
        FileOrder(order, *symbol, buy);
        samp_meng::FOrdq &xside = c_ordq_qFind(*symbol, buy);
        samp_meng::FOrder *xorder = bh_order_First(xside);
        while (order.qty != 0
               && xorder
               && (buy ? order.price.value >= xorder->price.value : order.price.value <= xorder->price.value)) {
            int matchqty = i32_Min(order.qty, xorder->qty);
            order.qty -= matchqty;
            xorder->qty -= matchqty;
            ams::SampMengOrderTradeMsg out;
            out.order = xorder->order;
            out.symbol = msg.symbol;
            out.buy = !buy;
            out.qty = matchqty;
            out.price = xorder->price;
            out.left = xorder->qty;
            Emit(out);
            _db.n_trade++;
            if (xorder->qty == 0) {
                CancelOrder(xorder, true);
            }
            xorder = bh_order_First(xside);
        }
        if (order.qty != 0 && !msg.ioc) {
            ams::SampMengNewOrderMsg out;
            out.time = order.time;
            out.price = order.price;
            out.order = order.order;
            out.symbol = msg.symbol;
            out.qty = order.qty;
            out.buy = buy;
            Emit(out);
        } else {
            CancelOrder(&order, false);
        }
    }
}

// Delete ORDER from the book; with NOTIFY, first emit a cancel that names its id and symbol.
void samp_meng::CancelOrder(samp_meng::FOrder *order, bool notify) {
    if (notify) {
        ams::SampMengCancelOrderMsg out;
        out.order = order->order;
        out.symbol = order->p_ordq->p_symbol->symbol;
        Emit(out);
    }
    order_Delete(*order);
}

void samp_meng::In_SampMengCancelReqMsg(ams::SampMengCancelReqMsg &msg) {
    if (samp_meng::FOrder *order = ind_order_Find(msg.order)) {
        CancelOrder(order,true);
    }
}

void samp_meng::In_SampMengMassCancelReqMsg(ams::SampMengMassCancelReqMsg &msg) {
    if (samp_meng::FUser *user = ind_user_Find(msg.user)) {
        while (!zd_order_EmptyQ(*user)) {
            CancelOrder(zd_order_First(*user),true);
        }
    }
}

// Restore one record of the book a predecessor checkpointed.  The records are typed, so each
// kind is a castdown and restores its part: the scalars, one symbol, one user, or one resting
// order.  Symbols come back in written order, because a symbol's id is its position and an
// order names its symbol by name.
static void RestoreCb(samp_meng::FDb &db, ams::MsgHeader &msg) {
    ams::SampMengBookMsg *book = ams::SampMengBookMsg_Castdown(msg);
    ams::SampMengSymbolrowMsg *symbolrow = ams::SampMengSymbolrowMsg_Castdown(msg);
    ams::SampMengUserrowMsg *userrow = ams::SampMengUserrowMsg_Castdown(msg);
    ams::SampMengRestingMsg *resting = ams::SampMengRestingMsg_Castdown(msg);
    if (book) {
        db.next_order_id = book->next_order_id;
    } else if (symbolrow) {
        CreateSymbol(symbolrow->symbol);
    } else if (userrow) {
        CreateUser(userrow->user);
    } else if (resting) {
        samp_meng::FSymbol *symbol = samp_meng::ind_symbol_Find(resting->symbol);
        samp_meng::FUser *user = samp_meng::ind_user_Find(resting->user);
        if (symbol && user) {
            samp_meng::FOrder &order = samp_meng::order_Alloc();
            order.order = resting->order;
            order.price = resting->price;
            order.qty = resting->qty;
            order.time = resting->time;
            order.p_user = user;
            FileOrder(order, *symbol, resting->buy);
        }
    }
}

// Write the book as this checkpoint's state: the scalars, the symbols in id order, the users,
// then every resting order, which is the order a restore needs since an order names a symbol
// and user and a symbol's id is its position.
static void SnapCb(samp_meng::FDb &db, lib_x2cli::FCkptstream &) {
    ams::SampMengBookMsg book;
    book.next_order_id = db.next_order_id;
    lib_x2cli::CkptPublishSnap(&Castbase(book));
    ind_beg(samp_meng::_db_symbol_curs, symbol, db) {
        ams::SampMengSymbolrowMsg row;
        row.symbol = symbol.symbol;
        lib_x2cli::CkptPublishSnap(&Castbase(row));
    }ind_end;
    ind_beg(samp_meng::_db_user_curs, user, db) {
        ams::SampMengUserrowMsg row;
        row.user = user.user;
        lib_x2cli::CkptPublishSnap(&Castbase(row));
    }ind_end;
    i64 n_resting = 0;
    ind_beg(samp_meng::_db_symbol_curs, symbol, db) {
        ind_beg(samp_meng::symbol_c_ordq_curs, ordq, symbol) {
            ind_beg(samp_meng::ordq_bh_order_curs, order, ordq) {
                ams::SampMengRestingMsg row;
                row.order = order.order;
                row.symbol = symbol.symbol;
                row.price = order.price;
                row.qty = order.qty;
                row.time = order.time;
                row.user = order.p_user ? order.p_user->user : 0;
                row.buy = BuyQ(order);
                lib_x2cli::CkptPublishSnap(&Castbase(row));
                n_resting++;
            }ind_end;
        }ind_end;
    }ind_end;
    prlog("samp_meng.ckpt"
          <<Keyval("next_order_id", db.next_order_id)
          <<Keyval("n_symbol", samp_meng::symbol_N())
          <<Keyval("n_user", samp_meng::user_N())
          <<Keyval("n_resting", n_resting));
}

// h_ckpt_input hook: read one input record MSG into the book DB.  Stamp the clock the record
// carries, match, and checkpoint every -ckpt_every input positions.  The schedule counts the
// input's position, which the cut restores, so a twin and a restarted matcher checkpoint at
// the same record.  A count of records this process read would restart at 0 and diverge from
// its twin's.
static void CkptInputCb(samp_meng::FDb &db, ams::MsgHeader &msg) {
    db.now = lib_x2cli::_db.c_ckpt->seq_time;
    db.n_in++;
    samp_meng::In_Dispatch(msg);
    u32 every = db.cmdline.ckpt_every;
    u64 pos = lib_x2cli::_db.c_ckpt->c_cur->resume.value;
    if (every > 0 && pos % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// h_auth_ok hook: resume, which for a checkpointed client is one call.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Enroll this matcher in metric publishing and define its three figures: records read, trades
// emitted, and orders resting in the book.  All are auto-polled from the state, so the
// matching path reports nothing itself.
static void EnableMetric() {
    lib_ams::MetricStdEnable(&samp_meng::_db.trace, tempstr() << samp_meng::_db.trace);
    lib_ams::FMetric &n_in = lib_ams::MetricDef("n_in", x2_MetricType_counter, x2_Unit_count);
    lib_ams::SetSource(n_in, samp_meng::_db.n_in);
    lib_ams::FMetric &n_trade = lib_ams::MetricDef("n_trade", x2_MetricType_counter, x2_Unit_count);
    lib_ams::SetSource(n_trade, samp_meng::_db.n_trade);
    lib_ams::FMetric &n_resting = lib_ams::MetricDef("n_resting", x2_MetricType_gauge, x2_Unit_count);
    lib_ams::SetSource(n_resting, samp_meng::ind_order_N);
}

// Route an inbound lib_ams message, an ams.SampMeng* type, into In_Dispatch.  In stdio mode
// lib_ams parses text into InputLineMsg, re-parsed here as an ams message.  A pipe carries no
// sequencing time, so the clock is the wall clock and the matcher is not reproducible.
static void OnRecv(lib_ams::FShm &shm, ams::MsgHeader &msg) {
    (void)shm;
    samp_meng::_db.now = algo::CurrUnTime();
    if (ams::InputLineMsg *ilm = ams::InputLineMsg_Castdown(msg)) {
        algo::strptr line = Trimmed(ams::payload_Getary(*ilm));
        algo::ByteAry buf;
        if (samp_meng::In_ReadMsgMaybe(line, buf)) {
            samp_meng::In_Dispatch(*(ams::MsgHeader*)buf.ary_elems);
        }
    } else {
        samp_meng::In_Dispatch(msg);
    }
}

// Run the matcher in the mode its options choose: a checkpointing X2 reader with -cut, or as a
// template child whose -proc names its cut, input and state stream; otherwise a pipe filter.
void samp_meng::Main() {
    if (_db.cmdline.cut != "" || lib_x2cli::CkptProcMemberQ(_db.cmdline.proc)) {
        lib_x2cli::Init();
        lib_x2cli::_db.cmdline.procname = "samp_meng";
        lib_x2cli::_db.cmdline.quiet = true;
        lib_x2cli::CkptInit(_db.cmdline.cut, _db.cmdline.snap);
        samp_meng::_db.c_out = ch_N(_db.cmdline.out) > 0 ? &lib_x2cli::CkptAddOutput(_db.cmdline.out) : NULL;
        lib_x2cli::_db.c_ckpt->replica = _db.cmdline.replica;
        lib_x2cli::_db.c_ckpt->acklevel = _db.cmdline.acklevel;
        lib_x2cli::CkptAddInput(_db.cmdline.in);
        lib_x2cli::h_ckpt_state_Set2(_db, RestoreCb);
        lib_x2cli::h_ckpt_input_Set2(_db, CkptInputCb);
        lib_x2cli::h_ckpt_snap_Set2(_db, SnapCb);
        lib_x2cli::h_auth_ok_Set0(AuthOkCb);
        lib_x2cli::BeginConnect(_db.cmdline.proc);
        EnableMetric();
    } else {
        lib_ams::Init(_db.cmdline.proc, OnRecv);
    }
    samp_meng::MainLoop();
}
