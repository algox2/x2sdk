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
// Target: samp_exch (exe) -- Sample X2 exchange: fan-in order entry, a hot-hot matcher pair and a trade tape
// Exceptions: yes
// Source: cpp/samp_exch/sim.cpp
//
// The order simulator: -sim prints a random order flow as ssim request messages, one per
// 1/-rate seconds, so a pipe into x2write -payload:x2msg keeps a book moving.  Each symbol's
// reference price steps one tick at a time and leans back toward its anchor; each order rests
// near the reference on its own side or prices through it to trade.  Every 250th message
// cancels one user's orders, so the book stays bounded.  The sequence comes from FDb.rng and
// the timing only paces it, so a run is a function of its options.

#include "include/algo.h"
#include "include/samp_exch.h"


// A tick is a hundredth, and I64Price8 holds a price times 1e8.
static const i64 tick_value = 1000000;
// Users 1 to nuser place the orders; the matcher needs each listed first.
static const u32 nuser = 4;
// Every flush_every-th message cancels the orders of the next user in turn.
static const u32 flush_every = 250;

// Return the next number of the simulator's random sequence, uniform in [0,1).  It is an
// xorshift over FDb.rng, so every run gives the same sequence.
static double GetRandom() {
    u64 &x = samp_exch::_db.rng;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return double(x >> 11) / double(u64(1) << 53);
}

// Return a random integer in [0, N).
static u32 GetRandomBelow(u32 n) {
    return u32_Min(u32(GetRandom() * n), n - 1);
}

// Return TICKS as the matcher's fixed-point price.
static ams::I64Price8 GetPrice(i64 ticks) {
    ams::I64Price8 price;
    price.value = ticks * tick_value;
    return price;
}

// Move the reference price of SIMSYM: with probability 0.08 it steps one tick, toward the
// anchor more often the further it has wandered, so it stays within a few percent of it.
static void MoveRef(samp_exch::FSimsym &simsym) {
    if (GetRandom() < 0.08) {
        double gap = double(simsym.anchor - simsym.ref) / (double(simsym.anchor) * 0.05);
        double up = 0.5 + 0.4 * double_Max(-1.0, double_Min(1.0, gap));
        simsym.ref += GetRandom() < up ? 1 : -1;
    }
}

// Return a random order on SIMSYM from user USER.  The side is a coin flip and the size 100
// to 900 in hundreds, large sizes likeliest.  A resting order sits rand^3 of 1% of the
// reference away on its own side, or of 5% one time in ten, so the book is thick near the
// reference.  About 15% of orders price a few ticks through it and trade.
static ams::SampMengNewOrderReqMsg GetOrder(samp_exch::FSimsym &simsym, u32 user) {
    bool buy = GetRandom() < 0.5;
    double r = GetRandom();
    double spread = GetRandom() < 0.9 ? 0.01 : 0.05;
    i64 away = i64(r * r * r * double(simsym.ref) * spread) + 1;
    bool through = GetRandom() < 0.15;
    i64 delta = through ? -i64(1 + GetRandomBelow(3)) : away;
    i64 ticks = i64_Max(1, buy ? simsym.ref - delta : simsym.ref + delta);
    i32 size = i32_Max(i32(sqrt(GetRandom()) * 10) * 100, 100);
    ams::SampMengNewOrderReqMsg msg;
    msg.ioc = false;
    msg.qty = buy ? size : -size;
    msg.price = GetPrice(ticks);
    msg.symbol = simsym.symbol;
    msg.user = user;
    return msg;
}

// Timehook: print the next message and schedule the one after it.  The message is an order on
// a random symbol from a random user, except that every flush_every-th one cancels all the
// orders of the next user in turn.  After -nmsg messages the hook stops rescheduling and the
// main loop ends; a failed write, as to a pipe whose reader left, ends it too.
static void SimStep() {
    command::samp_exch &cmd = samp_exch::_db.cmdline;
    u32 nsent = samp_exch::_db.nsent;
    if (nsent % flush_every == flush_every - 1) {
        ams::SampMengMassCancelReqMsg msg;
        msg.user = 1 + (nsent / flush_every) % nuser;
        prlog(msg);
    } else {
        samp_exch::FSimsym &simsym = samp_exch::simsym_qFind(GetRandomBelow(u32(samp_exch::simsym_N())));
        MoveRef(simsym);
        u32 user = 1 + GetRandomBelow(nuser);
        prlog(GetOrder(simsym, user));
    }
    samp_exch::_db.nsent++;
    bool more = cmd.nmsg == 0 || samp_exch::_db.nsent < cmd.nmsg;
    if (more && algo_lib::_db.exit_code == 0) {
        algo_lib::ThScheduleIn(samp_exch::_db.th_sim, algo::ToSchedTime(1.0 / cmd.rate));
    }
}

// Start the simulator: list -nsymbol symbols and the users for the matcher, which drops an
// order whose symbol or user it was never given, then schedule the first order.  Symbol
// SYM<i> is anchored at 10 + 15i.  A matcher that knows a symbol or user ignores the second
// listing, so the simulator can start against a seeded book.
void samp_exch::StartSim() {
    command::samp_exch &cmd = samp_exch::_db.cmdline;
    vrfy(cmd.nsymbol > 0 && cmd.rate > 0, "samp_exch: -sim needs -nsymbol and -rate above zero");
    for (u32 i = 0; i < cmd.nsymbol; i++) {
        samp_exch::FSimsym &simsym = samp_exch::simsym_Alloc();
        simsym.symbol.symbol = tempstr() << "SYM" << i;
        simsym.anchor = 1000 + 1500 * i64(i);
        simsym.ref = simsym.anchor;
        ams::SampMengNewSymbolReqMsg msg;
        msg.symbol = simsym.symbol;
        prlog(msg);
    }
    for (u32 user = 1; user <= nuser; user++) {
        ams::SampMengNewUserReqMsg msg;
        msg.user = user;
        prlog(msg);
    }
    algo_lib::hook_Set0(samp_exch::_db.th_sim, SimStep);
    algo_lib::ThScheduleIn(samp_exch::_db.th_sim, algo::ToSchedTime(0));
}
