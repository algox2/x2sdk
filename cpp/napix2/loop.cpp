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
// Target: napix2 (so) -- Node-API addon: an X2 client built on lib_x2cli, run from libuv
// Exceptions: yes
// Source: cpp/napix2/loop.cpp
//
// The main loop of lib_x2cli runs on the JavaScript thread, driven by libuv.
// algo_lib waits on one descriptor, algo_lib::_db.epoll_fd.  The addon watches it
// with a uv_poll handle and keeps a uv_timer at napix2::_db.wake_at.  When either
// fires, Pass runs the main loop (napix2::MainLoop), whose last step is napix2's
// own giveup_time: it overrides algo_lib's, polls the queue without waiting,
// records the next wake time in wake_at, and ends the loop after the one pass.  Then Settle hands the
// results to JavaScript, and ArmTimer sets the timer again.  So one thread runs
// both loops and takes no lock, and the steps never run while JavaScript reads the
// data: a handler the loop dispatches to touches only the in-memory database, and
// JavaScript runs after the pass, except a checkpoint callback, which lib_x2cli
// calls inside a step and fences.
//
// When lib_x2cli asks the loop to end (ReqExitMainLoop lowers the limit, as it does
// when it gives up on its connection), the pass ends with the limit lowered and the
// addon stops driving the loop (LoopStop).
//
// The handles hold the Node event loop open only while a JavaScript caller waits on
// the connector (LoopRefSet), so a program that waits on nothing exits as a Node
// program does.

#include "include/algo.h"
#include "include/napix2.h"

// -----------------------------------------------------------------------------

// Return the milliseconds from now to WAKE, rounded up, since uv_timer counts whole
// milliseconds and an early timer would run a pass with no work.
static u64 WakeDelayMs(algo::SchedTime wake) {
    u64 clocks = algo::u64_SubClip(wake.value, algo::CurrSchedTime().value);
    double ms = double(clocks) * algo_lib::_db.clocks_to_ns / 1e6;
    return u64(ms) + (ms > double(u64(ms)) ? 1 : 0);
}

// Set the timer to the loop's next wake time: at once when the last pass asked for
// another, or JavaScript asked for one since that pass began (PassSoon); never when
// the loop holds no timer; else at wake_at.  The ask from JavaScript wins, since a
// continuation that Settle ran after the pass queued work the pass never saw.
void napix2::ArmTimer() {
    uv_timer_t *timer = napix2::_db.c_timer;
    if (napix2::_db.pass_soon || napix2::_db.wake_at <= algo::CurrSchedTime()) {
        uv_timer_start(timer, napix2::OnTimer, 0, 0);
    } else if (napix2::_db.wake_at >= algo_lib::_db.limit) {
        uv_timer_stop(timer);
    } else {
        uv_timer_start(timer, napix2::OnTimer, WakeDelayMs(napix2::_db.wake_at), 0);
    }
}

// Callback step that overrides algo_lib's giveup_time, the last of every pass: the
// outer event loop owns the waiting, so deliver the i/o the queue holds now
// (algo_lib::IohookPoll) whenever algo_lib's step would wait on it (an iohook, or a
// die-with watch while a step has work pending), and record in wake_at when the loop
// next has work.  That is the clock when an event arrived, since its handling may
// want another pass, as the waiting step does after an i/o wait; else the earliest
// deadline the steps of the pass set in next_loop, from the limit the generated
// MainLoop set it to.  Then set next_loop to the limit, so MainLoop ends after this
// one pass and libuv does the waiting.
void napix2::giveup_time_Step() {
    u64 limit = algo_lib::_db.limit;
    bool queue = algo_lib::_db.n_iohook > 0 || (algo_lib::_db.die_with != 0 && algo_lib::_db.next_loop < limit);
    int n = queue ? algo_lib::IohookPoll() : 0;
    napix2::_db.wake_at = n > 0 ? algo_lib::_db.clock : algo::SchedTime(u64_Min(algo_lib::_db.next_loop, limit));
    algo_lib::_db.next_loop = algo_lib::_db.limit;
}

// Hold the Node event loop open while REF is true: a JavaScript caller waits on the
// connector.  With REF false a program that waits on nothing exits.
void napix2::LoopRefSet(bool ref) {
    uv_handle_t *poll = (uv_handle_t*)napix2::_db.c_poll;
    uv_handle_t *timer = (uv_handle_t*)napix2::_db.c_timer;
    if (ref) {
        uv_ref(poll);
        uv_ref(timer);
    } else {
        uv_unref(poll);
        uv_unref(timer);
    }
}

// Stop driving the main loop, which lib_x2cli asked to end.  The connection has
// ended for good.
void napix2::LoopStop() {
    uv_poll_stop(napix2::_db.c_poll);
    uv_timer_stop(napix2::_db.c_timer);
    napix2::LoopRefSet(false);
}

// Run one pass of the main loop without waiting, hand its results to JavaScript,
// and set the timer for the next pass, or stop when the pass ended at a lowered
// limit.  A library error ends the connection: lib_x2cli threw from a step, and
// the state it left is not one the next pass may run on.  Once the connection has
// ended, no pass runs, and every wait decides at once: a continuation that Settle
// ran may have made a new wait, so Settle runs again until none is left.  Before
// each pass, a leave that close() asked for goes ahead once the writers drained
// (lib_x2cli::LeaveMaybe), and the input is held while the reads hold readbuf
// bytes untaken (lib_x2cli::ReadHoldUpdate).  After the pass, LeaveMaybe runs
// again before Settle: the close wait's deadline is the leave's, and its timehook
// fires inside the pass, so at the timeout the leave goes ahead before close()
// resolves; a leave there asks for the pass that sends it and ends the loop.
void napix2::Pass() {
    tempstr err;
    bool stop = lib_x2cli::_db.ended;
    napix2::_db.pass_soon = false;
    if (!stop) {
        lib_x2cli::LeaveMaybe();
        lib_x2cli::ReadHoldUpdate();
        // a checkpoint callback runs inside the pass, in this scope: the promise
        // continuations it queues run when the scope closes, after the steps
        napi_env env = napix2::_db.env;
        napi_handle_scope hscope = NULL;
        napi_callback_scope cscope = NULL;
        napi_value resource = NULL;
        napi_open_handle_scope(env, &hscope);
        napi_create_object(env, &resource);
        napi_open_callback_scope(env, resource, napix2::_db.async, &cscope);
        try {
            napix2::MainLoop();
        } catch (algo_lib::ErrorX &x) {
            err << x;
        }
        napi_close_callback_scope(env, cscope);
        napi_close_handle_scope(env, hscope);
        stop = ch_N(err) > 0 || algo_lib::_db.limit < algo::SchedTime(u64(0x7fffffffffffffff)) || algo_lib::_db.exit_code != 0;
        if (!stop && !lib_x2cli::_db.left) {
            lib_x2cli::LeaveMaybe();
            if (lib_x2cli::_db.left) {
                // the leave lowered the limit after this pass read it: the next
                // pass sends the leave and ends the loop
                napix2::PassSoon();
            }
        }
    }
    if (ch_N(err) > 0) {
        lib_x2cli::_db.reason = err;
    }
    lib_x2cli::ReqEndSet(stop);
    napix2::Settle();
    while (stop && !lib_x2cli::zd_wait_EmptyQ()) {
        napix2::Settle();
    }
    if (stop) {
        napix2::LoopStop();
    } else {
        napix2::ArmTimer();
    }
}

// libuv callback: algo_lib's descriptor is readable, or holds an error.
void napix2::OnPoll(uv_poll_t *, int, int) {
    if (!napix2::_db.envgone) {
        napix2::Pass();
    }
}

// libuv callback: the loop's wake time has come.
void napix2::OnTimer(uv_timer_t *) {
    if (!napix2::_db.envgone) {
        napix2::Pass();
    }
}

// Node's cleanup hook of the environment, which runs as Node tears it down at
// exit: stop driving the loop, since a pass would settle promises in an
// environment that is going away.  Finalizers that run during the teardown then
// ask for no pass.
void napix2::EnvCleanup(void *) {
    napix2::_db.envgone = true;
    napix2::LoopStop();
}

// Ask for a pass on the next turn of the Node event loop, after a JavaScript call
// queued work for a step (a connect, a close, a publish).  The ask holds through the
// ArmTimer of a pass that is running (pass_soon).  Once Node tears the environment
// down, no pass is asked for (EnvCleanup).
void napix2::PassSoon() {
    if (napix2::_db.c_timer && !napix2::_db.envgone) {
        napix2::_db.pass_soon = true;
        uv_timer_start(napix2::_db.c_timer, napix2::OnTimer, 0, 0);
    }
}

// Start driving the main loop from ENV's libuv loop: set an unbounded limit, watch
// algo_lib's descriptor for reading, and ask for a first pass.  Return false, with
// the error set, when Node gives no loop or libuv refuses the descriptor.
bool napix2::LoopStart(napi_env env) {
    uv_loop_t *loop = NULL;
    bool ok = napi_get_uv_event_loop(env, &loop) == napi_ok && loop != NULL;
    if (ok) {
        napix2::_db.c_poll = (uv_poll_t*)algo_lib::malloc_AllocMem(sizeof(uv_poll_t));
        napix2::_db.c_timer = (uv_timer_t*)algo_lib::malloc_AllocMem(sizeof(uv_timer_t));
        ok = uv_poll_init(loop, napix2::_db.c_poll, algo_lib::_db.epoll_fd) == 0;
    }
    if (ok) {
        algo_lib::_db.limit = algo::SchedTime(u64(0x7fffffffffffffff));
        uv_timer_init(loop, napix2::_db.c_timer);
        uv_poll_start(napix2::_db.c_poll, UV_READABLE, napix2::OnPoll);
        napix2::LoopRefSet(false);
        napix2::PassSoon();
    } else {
        napix2::_db.error = "napix2.loop: Node gave no libuv loop, or libuv refused algo_lib's descriptor";
    }
    return ok;
}
