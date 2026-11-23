// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: atf_amc (exe) -- Unit tests for amc (see amctest table)
// Exceptions: yes
// Source: cpp/atf_amc/fstep.cpp
//

#include "include/atf_amc.h"

// -----------------------------------------------------------------------------

void atf_amc::amctest_fstep_Inline() {
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_fstep_InlineOnce() {
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_fstep_InlineRecur() {
}

// -----------------------------------------------------------------------------

static void IncrNum() {
    atf_amc::_db.timehook_recur_counter++;
}

// Check that a TimeHookRecur keeps calling its callback, and never faster than
// the period it was given.
// bh_timehook_Step reschedules the hook from the loop's own clock, so the period
// is a floor and the firing count in a window measures the platform's sleep: a
// tenth of a second at a hundredth-second period fires ten times on Linux and
// three on a macOS runner.  So the window is a whole second, and the two bounds
// state what the mechanism promises: it keeps firing (more than five times), and
// it never outruns its period (at most a hundred firings plus the immediate one).
void atf_amc::amctest_fstep_TimeHookRecur() {
    bool success=false;
    for (int retry=0; retry<3 && !success; retry++) {
        if (retry>0) {
            atf_amc::_db.timehook_recur_counter=0;
            sleep(1);
        }
        algo_lib::FTimehook th;
        hook_Set0(th, IncrNum);
        ThScheduleRecur(th,algo::ToSchedTime(0.01));
        algo_lib::_db.limit = algo::CurrSchedTime() + algo::ToSchedTime(1.0);
        MainLoop();
        verblog("atf_amc.timehook_recur"<<Keyval("n_fire",atf_amc::_db.timehook_recur_counter));
        success = atf_amc::_db.timehook_recur_counter>=5 && atf_amc::_db.timehook_recur_counter<=101;
    }
    vrfy(success, tempstr()<<"atf_amc.timehook_recur"
         <<Keyval("n_fire",atf_amc::_db.timehook_recur_counter)
         <<Keyval("comment","a second at a hundredth-second period fires often, and at most 101 times"));
}

// -----------------------------------------------------------------------------

void atf_amc::bh_time_entry_Step() {
    time_entry_Delete(*bh_time_entry_RemoveFirst());
    atf_amc::_db.timehook_once_counter++;
}

void atf_amc::amctest_fstep_TimeHookOnce() {
    atf_amc::FTimeEntry &a=time_entry_Alloc();
    time_entry_XrefMaybe(a);
    // initially it's not in the heap
    vrfy_(!bh_time_entry_InBheapQ(a));
    vrfy_(!bh_timehook_InBheapQ(_db.th_bh_time_entry));
    // now schedule it
    a.time = algo::SchedTime(3);
    bh_time_entry_Reheap(a);
    // now the time hook has been scheduled
    vrfy_(bh_timehook_InBheapQ(_db.th_bh_time_entry));

    // add an entry that preempts it
    atf_amc::FTimeEntry &b=time_entry_Alloc();
    time_entry_XrefMaybe(b);
    b.time = algo::SchedTime(2);
    bh_time_entry_Reheap(b);
    vrfy_(bh_timehook_InBheapQ(_db.th_bh_time_entry));
    // b must be scheduled
    vrfy_(_db.th_bh_time_entry.time == b.time);

    // add an entry that doesn't preempts anyone
    atf_amc::FTimeEntry &c=time_entry_Alloc();
    time_entry_XrefMaybe(c);
    c.time = algo::SchedTime(10);
    bh_time_entry_Reheap(c);
    vrfy_(bh_timehook_InBheapQ(_db.th_bh_time_entry));
    // b is still scheduled
    vrfy_(_db.th_bh_time_entry.time == b.time);

    // delete b
    time_entry_Delete(b);
    // a becomes first
    vrfy_(_db.th_bh_time_entry.time == a.time);
    time_entry_Delete(a);
    // c becomes first
    vrfy_(_db.th_bh_time_entry.time == c.time);
    time_entry_Delete(c);
    // timehook heap must be empty now
    vrfy_(algo_lib::bh_timehook_N()==0);

    for (int i=0; i<10; i++) {
        atf_amc::FTimeEntry &e =time_entry_Alloc();
        e.time = algo_lib::_db.clock + algo::ToSchedTime(i*0.01);
        time_entry_XrefMaybe(e);
        bh_time_entry_Reheap(e);
    }
    atf_amc::MainLoop();
    vrfy_(atf_amc::_db.timehook_once_counter == 10);
}
