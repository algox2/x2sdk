// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2016-2019 NYSE | Intercontinental Exchange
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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/step.cpp -- Step functions
//
// A step is a user function that the amc-generated MainLoop calls periodically.  With
// ftrace, its call count and cycles are recorded.  A step belongs to a global field in
// FDb; to step over records, place them in an index such as a linked list or a heap.
// Waiting on epoll is a step; its sleep follows algo_lib::_db.next_loop, which each
// cycle starts at infinity and each step lowers.
// A step field's reftype must offer a loop condition: an index with an emptiness test,
// a value read directly (Val of bool, Ptr, Upptr), ZSListMT (DestructiveFirst; Inline
// or InlineRecur only), or Global (unconditional).
// Steptypes:
// - Inline: called every cycle until the index empties or the variable goes false.
// - InlineOnce: a row field is the expiration time; the step runs once
//   algo_lib::_db.clock passes it.  The user must dequeue the element.
// - InlineRecur: dmmeta.fdelay sets the delay after the previous call; scale:Y covers the list in one unit.
// - TimeHookRecur: like InlineRecur through a TimeHook armed by FirstChanged (Llist, Bheap only).
// - TimeHookOnce: like InlineOnce, through a global TimeHook for the first element.
//   Its Bheap xref takes inscond:false, and the code that stamps the deadline inserts the row:
//   inscond:true inserts it at a zero deadline, which fires on the next pass.
// - Callback: called every pass while its list is non-empty; the step sets next_loop.
// - Armed: a bit in algo_lib's armed mask of its band; inserts set it, an empty list clears it.
// - Extern: _FirstChanged is user-implemented.
// A step may sit on another namespace's list as an Alias whose srcfield is that list; it
// overrides the library step, which it may call.  A TimeHookRecur alias shares its list's hook.

#include "include/amc.h"

// True if FSTEP sits in the idle band: it runs in a pass with time to give up, and
// when its rate allows.
static bool IdleStepQ(amc::FFstep &fstep) {
    return fstep.stepband == amc::amcdb_stepband_idle;
}

// True if the calls of FSTEP count against a rate: it has an fsteprate row, or it is
// an idle Inline step, whose rate defaults to one call in eight passes.
static bool RatedStepQ(amc::FFstep &fstep) {
    return fstep.c_fsteprate != NULL || (IdleStepQ(fstep) && fstep.steptype == dmmeta_Steptype_steptype_Inline);
}

// True if FSTEP is called from a time hook rather than from Steps().
static bool TimehookStepQ(amc::FFstep &fstep) {
    return fstep.steptype == dmmeta_Steptype_steptype_TimeHookRecur
        || fstep.steptype == dmmeta_Steptype_steptype_TimeHookOnce;
}

// Name of the algo_lib heap holding the time hook of FSTEP: bh_timehook for the work
// band, bh_timehook_idle for the idle band.
static tempstr TimehookHeap(amc::FFstep &fstep) {
    return tempstr() << (IdleStepQ(fstep) ? "bh_timehook_idle" : "bh_timehook");
}

// Check the fstep on alias FIELD, which steps another namespace's list.  The list is a
// global field of another namespace; a step it has of its own runs from Steps() and
// shares the override's band; the steptype needs nothing from the list's namespace.
// Two alias steps on one list in one process are refused where the process's Steps()
// is generated.  Each defect is a generation error.
static void CheckAliasStep(amc::FField &field) {
    amc::FFstep &fstep = *field.c_fstep;
    amc::FField &list = *field.c_falias->p_srcfield;
    if (!amc::GlobalQ(*list.p_ctype) || list.p_ctype->p_ns == field.p_ctype->p_ns) {
        prerr("amc.fstep_alias_list"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("srcfield",list.field)
              <<Keyval("comment","an alias step names a global field of another namespace"));
        algo_lib::_db.exit_code++;
    }
    // A list stepped from a time hook or the armed mask is scheduled by its own FirstChanged, so an
    // override shares it and takes the list's steptype.  TimeHookOnce has no override.
    bool hooked_list = list.c_fstep && !amc::DirectStepQ(*list.c_fstep);
    bool shared_override = hooked_list
        && (list.c_fstep->steptype == dmmeta_Steptype_steptype_TimeHookRecur
            || list.c_fstep->steptype == dmmeta_Steptype_steptype_Armed)
        && fstep.steptype == list.c_fstep->steptype;
    if (hooked_list && !shared_override) {
        prerr("amc.fstep_alias_timehook"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("steptype",fstep.steptype)
              <<Keyval("srcfield",list.field)
              <<Keyval("comment","a TimeHookRecur or Armed step is overridden by an alias step of its own steptype, which shares the list's hook or bit"));
        algo_lib::_db.exit_code++;
    }
    if (list.c_fstep && fstep.p_stepband != list.c_fstep->p_stepband) {
        prerr("amc.fstep_alias_band"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("stepband",fstep.stepband)
              <<Keyval("slot",list.c_fstep->stepband)
              <<Keyval("comment","an override runs in the slot of the step it replaces, so it declares that step's band"));
        algo_lib::_db.exit_code++;
    }
    if (!hooked_list
        && fstep.steptype != dmmeta_Steptype_steptype_Inline
        && fstep.steptype != dmmeta_Steptype_steptype_InlineRecur
        && fstep.steptype != dmmeta_Steptype_steptype_Callback) {
        prerr("amc.fstep_alias_steptype"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("steptype",fstep.steptype)
              <<Keyval("comment","an alias step is Inline, InlineRecur or Callback, or overrides a TimeHookRecur or Armed step"));
        algo_lib::_db.exit_code++;
    }
}

// Validate the fstep against the contract at the top of this file and add the step's
// state fields (next/delay for InlineRecur, the time hook for TimeHook steps).  Report
// each schema shape the Step tfuncs cannot serve as a generation error and continue,
// so one pass names every defect; the error count withholds all output.
void amc::tclass_Step() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFstep &fstep = *field.c_fstep;
    // Generated steps access the field through the namespace global ($ns::_db.$name), so an fstep
    // on a non-global ctype's field names a member FDb lacks; enforce the FDb-field contract here.
    if (!GlobalQ(*field.p_ctype)) {
        prerr("amc.fstep_global"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("ctype",field.p_ctype->ctype)
              <<Keyval("comment","fstep requires a global field (a field of the namespace FDb)"));
        algo_lib::_db.exit_code++;
    }
    // an alias step tests another namespace's list; every check below that reads the step
    // field's shape reads the list's
    amc::FField &list = ListAliasQ(field) ? *field.c_falias->p_srcfield : field;
    if (ListAliasQ(field)) {
        CheckAliasStep(field);
    }
    // The loop condition tests the field for pending work (GetStepCond), so reject a reftype with
    // no such test (Count, Fbuf, Smallstr, a pool).  An Inlary counts only when variable.
    bool steppable = list.reftype == dmmeta_Reftype_reftype_Val
        || list.reftype == dmmeta_Reftype_reftype_Ptr
        || list.reftype == dmmeta_Reftype_reftype_Upptr
        || list.reftype == dmmeta_Reftype_reftype_Global
        || list.reftype == dmmeta_Reftype_reftype_ZSListMT
        || (list.reftype == dmmeta_Reftype_reftype_Inlary && !amc::FixaryQ(list))
        || list.reftype == dmmeta_Reftype_reftype_Atree
        || list.reftype == dmmeta_Reftype_reftype_Bheap
        || list.reftype == dmmeta_Reftype_reftype_Blkhash
        || list.reftype == dmmeta_Reftype_reftype_Lary
        || list.reftype == dmmeta_Reftype_reftype_Llist
        || list.reftype == dmmeta_Reftype_reftype_Ptrary
        || list.reftype == dmmeta_Reftype_reftype_Tary
        || list.reftype == dmmeta_Reftype_reftype_Thash;
    if (!steppable) {
        prerr("amc.fstep_reftype"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("reftype",list.reftype)
              <<Keyval("comment","fstep needs an emptiness test for the loop condition; use an index with EmptyQ (for Inlary: min<max), a Val/Ptr/Upptr, or ZSListMT"));
        algo_lib::_db.exit_code++;
    }
    // InlineOnce and TimeHookOnce read the expiration time from the first row's sort field, which
    // only a Bheap provides; reject here, before every Step tfunc.
    vrfy(!(fstep.steptype == dmmeta_Steptype_steptype_InlineOnce || fstep.steptype == dmmeta_Steptype_steptype_TimeHookOnce)
         || list.reftype == dmmeta_Reftype_reftype_Bheap
         , tempstr()<<"amc.fstep_bheap"
         <<Keyval("fstep",fstep.fstep)
         <<Keyval("steptype",fstep.steptype)
         <<Keyval("reftype",list.reftype)
         <<Keyval("comment","steptype InlineOnce/TimeHookOnce requires the step field to be a Bheap"));
    // TimeHookRecur arms its hook from the index's first row ($name_FirstChanged), which only the
    // Llist and Bheap generators call; on other fields the step compiles but never fires.
    if (fstep.steptype == dmmeta_Steptype_steptype_TimeHookRecur
        && list.reftype != dmmeta_Reftype_reftype_Llist
        && list.reftype != dmmeta_Reftype_reftype_Bheap) {
        prerr("amc.fstep_first"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("steptype",fstep.steptype)
              <<Keyval("reftype",list.reftype)
              <<Keyval("comment","steptype TimeHookRecur requires an Llist or Bheap step field"));
        algo_lib::_db.exit_code++;
    }
    // ZSListMT is concurrent and has no EmptyQ; its loop condition tests DestructiveFirst,
    // which only the Inline and InlineRecur call shapes embed
    if (list.reftype == dmmeta_Reftype_reftype_ZSListMT
        && fstep.steptype != dmmeta_Steptype_steptype_Inline
        && fstep.steptype != dmmeta_Steptype_steptype_InlineRecur) {
        prerr("amc.fstep_zslistmt"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("steptype",fstep.steptype)
              <<Keyval("comment","a ZSListMT step field requires steptype Inline or InlineRecur"));
        algo_lib::_db.exit_code++;
    }
    // fdelay names the delay between invocations, read only by the InlineRecur and
    // TimeHookRecur call shapes; on any other steptype the row configures nothing
    if (fstep.c_fdelay
        && fstep.steptype != dmmeta_Steptype_steptype_InlineRecur
        && fstep.steptype != dmmeta_Steptype_steptype_TimeHookRecur) {
        prerr("amc.fstep_fdelay"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("steptype",fstep.steptype)
              <<Keyval("comment","fdelay applies only to steptype InlineRecur and TimeHookRecur"));
        algo_lib::_db.exit_code++;
    }
    // fdelay scale:Y divides the delay by the row count ($name_N), so a full sweep takes one delay
    // unit.  Only InlineRecur computes it, and the reftype needs an always-generated N.
    bool countable = list.reftype == dmmeta_Reftype_reftype_Bheap
        || list.reftype == dmmeta_Reftype_reftype_Blkhash
        || list.reftype == dmmeta_Reftype_reftype_Thash
        || list.reftype == dmmeta_Reftype_reftype_Tary
        || list.reftype == dmmeta_Reftype_reftype_Lary
        || list.reftype == dmmeta_Reftype_reftype_Ptrary
        || list.reftype == dmmeta_Reftype_reftype_Inlary
        || (list.reftype == dmmeta_Reftype_reftype_Llist && list.c_llist && list.c_llist->havecount);
    if (fstep.c_fdelay && fstep.c_fdelay->scale
        && !((fstep.steptype == dmmeta_Steptype_steptype_InlineRecur
              || fstep.steptype == dmmeta_Steptype_steptype_TimeHookRecur) && countable)) {
        prerr("amc.fstep_scale"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("steptype",fstep.steptype)
              <<Keyval("reftype",list.reftype)
              <<Keyval("comment","fdelay scale:Y requires steptype InlineRecur or TimeHookRecur and a counted step field (Bheap, Blkhash, Thash, Tary, Lary, Ptrary, Inlary, or Llist with havecount)"));
        algo_lib::_db.exit_code++;
    }
    // A rate counts calls per pass, so it suits Inline, which runs every pass it has work.  Other
    // steptypes keep their own clocks.
    if (fstep.c_fsteprate && fstep.steptype != dmmeta_Steptype_steptype_Inline) {
        prerr("amc.fstep_rate_steptype"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("steptype",fstep.steptype)
              <<Keyval("comment","an fsteprate row applies to steptype Inline"));
        algo_lib::_db.exit_code++;
    }
    // a time hook step fires from the algo_lib heap of its band, which has one for the
    // work band and one for the idle band
    if (TimehookStepQ(fstep) && !(fstep.stepband == amc::amcdb_stepband_work) && !IdleStepQ(fstep)) {
        prerr("amc.fstep_timehook_band"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("steptype",fstep.steptype)
              <<Keyval("stepband",fstep.stepband)
              <<Keyval("comment","a time hook step fires in stepband work or idle"));
        algo_lib::_db.exit_code++;
    }
    // An armed step is called from the armed mask of its band (work or idle).  Its list arms it
    // when it fills and disarms it when empty, so the field must be a list.
    if (amc::ArmedStepQ(fstep) && !(fstep.stepband == amc::amcdb_stepband_work) && !IdleStepQ(fstep)) {
        prerr("amc.fstep_armed_band"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("stepband",fstep.stepband)
              <<Keyval("comment","an Armed step runs in stepband work or idle"));
        algo_lib::_db.exit_code++;
    }
    if (amc::ArmedStepQ(fstep) && !ListAliasQ(field) && !field.need_firstchanged) {
        prerr("amc.fstep_armed_list"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("reftype",field.reftype)
              <<Keyval("comment","an Armed step's list arms it when the list fills, so the field is a list with a first element"));
        algo_lib::_db.exit_code++;
    }
    if (fstep.c_fsteprate && (fstep.c_fsteprate->ncall == 0 || fstep.c_fsteprate->npass == 0)) {
        prerr("amc.fstep_rate_zero"
              <<Keyval("fstep",fstep.fstep)
              <<Keyval("comment","an fsteprate names at least one call over at least one pass"));
        algo_lib::_db.exit_code++;
    }
    if (RatedStepQ(fstep)) {
        InsVar(R, field.p_ctype, "u32", "$name_credit", "", "$field \tCalls the step's rate has earned and not spent");
    }
    if (fstep.steptype == dmmeta_Steptype_steptype_InlineRecur) {
        InsVar(R, field.p_ctype, "algo::SchedTime", "$name_next", "", "$field \tNext invocation time");
        InsVar(R, field.p_ctype, "algo::SchedTime", "$name_delay", "", "$field \tDelay between invocations");
    }
    if (TimehookStepQ(fstep) && !ListAliasQ(field)) {
        InsVar(R, field.p_ctype, "algo_lib::FTimehook", "th_$name", "", "$field \tfstep time hook for $field");
    }
}

// Append to BODY, at indent INDENT, the lines that end every run of a step's body:
// sample the clock, add one run and the cycles since the clock's previous sample to
// the step's trace counters, and store the sample as the clock.  The next step's time
// comparisons read that clock, so the sample is needed even when nobody reads the
// counters.
static void InsStepAccount(algo_lib::Replscope &R, algo::cstring &body, algo::strptr indent) {
    Ins(&R, body, tempstr() << indent << "u64 cur_cycles = algo::get_cycles();");
    Ins(&R, body, tempstr() << indent << "++$ns::_db.trace.step_$name;");
    Ins(&R, body, tempstr() << indent << "$ns::_db.trace.step_$name_cycles += cur_cycles - algo_lib::_db.clock.value;");
    Ins(&R, body, tempstr() << indent << "algo_lib::_db.clock = algo::SchedTime(cur_cycles);");
}

// -----------------------------------------------------------------------------

void amc::tfunc_Step_Step() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& step = amc::CreateCurFunc();
    Ins(&R, step.proto  , "$name_Step()",false);
    Ins(&R, step.ret  , "void",false);
    step.acrkey <<"fstep:"<<amc::_db.genctx.p_field->field;
    step.extrn=true;
}

// -----------------------------------------------------------------------------

// Generate the step's Init statements: the delay variable for InlineRecur, the time
// hook setup (and its delay) for the TimeHook steptypes.
// The list that the step on FIELD tests: FIELD, or for an alias step the other
// namespace's list it names.
static amc::FField &GetStepList(amc::FField &field) {
    return ListAliasQ(field) ? *field.c_falias->p_srcfield : field;
}

// Expression for the time hook of the step on FIELD.  The hook lives with the list, so
// an override of a time hook step names the list's hook.
static tempstr GetTimehookExpr(amc::FField &field) {
    amc::FField &list = GetStepList(field);
    return tempstr() << list.p_ctype->p_ns->ns << "::_db.th_" << name_Get(list);
}

void amc::tfunc_Step_Init() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& init = amc::CreateCurFunc();
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFstep &fstep = *field.c_fstep;
    init.inl = false;

    if (fstep.steptype == dmmeta_Steptype_steptype_InlineRecur) {
        if (fstep.c_fdelay) {
            Set(R, "$delay", tempstr()<< value_GetDouble(fstep.c_fdelay->delay));
            Ins(&R, init.body, "$ns::_db.$name_delay = algo::ToSchedTime($delay); // initialize fstep delay ($field)");
        }
    } else if (TimehookStepQ(fstep) && ListAliasQ(field)) {
        // an executable inits its libraries first, so this binding outlives the library's, and
        // the list's hook calls the override
        Set(R, "$th", GetTimehookExpr(field));
        Set(R, "$srcfield", GetStepList(field).field);
        Ins(&R, init.body, "// $field overrides the step of $srcfield, whose hook now calls it");
        Ins(&R, init.body, "hook_Set0($th, $ns::$name_Call);");
    } else if (fstep.steptype == dmmeta_Steptype_steptype_TimeHookRecur) {
        Ins(&R, init.body, "// initialize fstep timehook ($field)");
        Ins(&R, init.body, "// timehook is recurrent with initial frequency=max.");
        Ins(&R, init.body, "hook_Set0($parname.th_$name, $ns::$name_Call);");
        Ins(&R, init.body, "ThInitRecur($parname.th_$name, algo::SchedTime());");
        if (fstep.c_fdelay) {
            Set(R, "$delay", tempstr()<< fstep.c_fdelay->delay);
            Ins(&R, init.body, "$ns::_db.th_$name.delay = algo::ToSchedTime($delay); // initialize fstep delay ($field)");
        }
    } else if (fstep.steptype == dmmeta_Steptype_steptype_TimeHookOnce) {
        Ins(&R, init.body, "// initialize fstep timehook ($field)");
        Ins(&R, init.body, "hook_Set0($parname.th_$name, $ns::$name_Call);");
    }
}

// -----------------------------------------------------------------------------

// Return the loop condition of the step on FIELD: true while the stepped list holds
// pending work.  An alias step tests the other namespace's list.
static tempstr GetStepCond(amc::FField &field) {
    amc::FField &list = amc::ListAliasQ(field) ? *field.c_falias->p_srcfield : field;
    tempstr ref = tempstr() << list.p_ctype->p_ns->ns << "::" << name_Get(list);
    tempstr ret;
    // special work-around for ZSListMT -- EmptyQ  cannot be defined, DestructiveFirst must be used.
    if (list.reftype == dmmeta_Reftype_reftype_ZSListMT) {
        ret = tempstr() << ref << "_DestructiveFirst() != NULL";
    } else if (list.reftype == dmmeta_Reftype_reftype_Inlary) {
        ret = tempstr() << "!" << ref << "_EmptyQ()";
    } else if (ValQ(list)
               || list.reftype == dmmeta_Reftype_reftype_Ptr
               || list.reftype == dmmeta_Reftype_reftype_Upptr) {
        ret = tempstr() << list.p_ctype->p_ns->ns << "::_db." << name_Get(list);
    } else if (list.reftype == dmmeta_Reftype_reftype_Global) {
        ret= "true";
    } else {
        ret = tempstr() << "!" << ref << "_EmptyQ()";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Generate $name_Call: invoke $name_Step on the steptype's schedule: delay-gated for
// InlineRecur, expiration-driven off the first row's sort field for the Once
// steptypes, every pass for Inline, bare for the hook- and caller-driven steptypes.
// An InlineRecur call pins next_loop to clock plus the delay while its condition holds,
// so a zero delay spins the process at a full core.
void amc::tfunc_Step_Call() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFstep &fstep = *field.c_fstep;

    amc::FFunc& call = amc::CreateCurFunc();
    Ins(&R, call.proto  , "$name_Call()",false);
    Ins(&R, call.ret  , "void",false);
    // an alias step tests another namespace's list, whose header a library's inline header
    // may not see, so its call wrapper stays out of line
    call.inl = amc::DirectStepQ(fstep) && !ListAliasQ(field);
    call.priv = !amc::ExternStepQ(fstep) && amc::ImageQ(*field.p_ctype->p_ns);
    Set(R, "$LoopCond", GetStepCond(field));

    if (fstep.steptype == dmmeta_Steptype_steptype_InlineRecur) {
        if (fstep.c_fdelay) {
            Set(R, "$delay", tempstr()<< value_GetDouble(fstep.c_fdelay->delay));
        }

        Ins(&R, call.body, "if ($LoopCond) { // fstep:$field");
        Ins(&R, call.body, "    if ($ns::_db.$name_next < algo_lib::_db.clock) {");
        if (fstep.c_fdelay && fstep.c_fdelay->scale) {
            amc::FField &list = ListAliasQ(field) ? *field.c_falias->p_srcfield : field;
            Set(R, "$listN", tempstr() << list.p_ctype->p_ns->ns << "::" << name_Get(list) << "_N()");
            Ins(&R, call.body, "        u64 effective_delay = $ns::_db.$name_delay / u64_Max(1,$listN);");
            Ins(&R, call.body, "        $ns::_db.$name_next = algo_lib::_db.clock + algo::SchedTime(effective_delay);");
        } else {
            Ins(&R, call.body, "        $ns::_db.$name_next = algo_lib::_db.clock + $ns::_db.$name_delay;");
        }
        Ins(&R, call.body, "        $ns::$name_Step(); // steptype:InlineRecur: call function every N clock cycles");
        InsStepAccount(R, call.body, "        ");
        Ins(&R, call.body, "    }");
        Ins(&R, call.body, "    algo_lib::_db.next_loop.value = u64_Min($ns::_db.$name_next, algo_lib::_db.next_loop);");
        Ins(&R, call.body, "}");
    } else if (fstep.steptype == dmmeta_Steptype_steptype_InlineOnce || fstep.steptype == dmmeta_Steptype_steptype_TimeHookOnce) {
        Set(R, "$sortval" , FieldvalExpr(field.p_arg, *field.c_sortfld->p_sortfld, "(*$name)"));
        Set(R, "$Cpptype"  , field.p_arg->cpp_type);
        Ins(&R, call.body, "// Call Step for all entries expired by this time.");
        Ins(&R, call.body, "// (_db.clock may get updated during this loop, but only those entries");
        Ins(&R, call.body, "// that expired prior will be processed.)");
        Ins(&R, call.body, "algo_lib::_db.step_limit = algo_lib::_db.clock;");
        Ins(&R, call.body, "while ($Cpptype *$name = $ns::$name_First()) { // fstep:$field");
        Ins(&R, call.body, "    algo::SchedTime expire = $sortval;");
        Ins(&R, call.body, "    if (expire < algo_lib::_db.step_limit) {");
        Ins(&R, call.body, "        $ns::$name_Step(); // steptype:InlineOnce: call function at specified time");
        InsStepAccount(R, call.body, "        ");
        if (fstep.steptype == dmmeta_Steptype_steptype_InlineOnce) {
            Ins(&R, call.body, "    algo_lib::_db.next_loop.value = algo_lib::_db.step_limit;");
        }
        Ins(&R, call.body, "    } else {");
        if (fstep.steptype == dmmeta_Steptype_steptype_InlineOnce) {
            Ins(&R, call.body, "    algo_lib::_db.next_loop.value = u64_Min(expire, algo_lib::_db.next_loop);");
        }
        Ins(&R, call.body, "        break;");
        Ins(&R, call.body, "    }");
        Ins(&R, call.body, "}");
    } else if (fstep.steptype == dmmeta_Steptype_steptype_Inline && RatedStepQ(fstep)) {
        // A rate NCALL/NPASS: each pass earns NCALL credit and each call spends NPASS, so credit
        // holds at most NCALL+NPASS-1 after earning.  An idle step's default rate is 1/8.
        u32 ncall = fstep.c_fsteprate ? fstep.c_fsteprate->ncall : 1;
        u32 npass = fstep.c_fsteprate ? fstep.c_fsteprate->npass : 8;
        Set(R, "$ncall", tempstr() << ncall);
        Set(R, "$npass", tempstr() << npass);
        Set(R, "$ncap", tempstr() << (ncall + npass - 1));
        Ins(&R, call.body, "$ns::_db.$name_credit = u32_Min($ns::_db.$name_credit + $ncall, $ncap); // fstep:$field  rate:$ncall/$npass");
        Ins(&R, call.body, "bool called = false;");
        Ins(&R, call.body, "while ($LoopCond && $ns::_db.$name_credit >= $npass) {");
        Ins(&R, call.body, "    $ns::_db.$name_credit -= $npass;");
        Ins(&R, call.body, "    $ns::$name_Step();");
        InsStepAccount(R, call.body, "    ");
        Ins(&R, call.body, "    called = true;");
        Ins(&R, call.body, "}");
        if (IdleStepQ(fstep)) {
            Ins(&R, call.body, "if (!called && $LoopCond && algo_lib::_db.next_loop > algo_lib::_db.clock) {");
            Ins(&R, call.body, "    $ns::$name_Step(); // stepband:idle: the pass has time to give up");
            InsStepAccount(R, call.body, "    ");
            Ins(&R, call.body, "}");
        } else {
            Ins(&R, call.body, "(void)called;");
        }
        Ins(&R, call.body, "if ($LoopCond) {");
        Ins(&R, call.body, "    algo_lib::_db.next_loop = algo_lib::_db.clock;");
        Ins(&R, call.body, "}");
    } else if (fstep.steptype == dmmeta_Steptype_steptype_Inline) {
        Ins(&R, call.body, "if ($LoopCond) { // fstep:$field");
        Ins(&R, call.body, "    $ns::$name_Step(); // steptype:Inline: call function on every step");
        InsStepAccount(R, call.body, "    ");
        Ins(&R, call.body, "    algo_lib::_db.next_loop = algo_lib::_db.clock;");
        Ins(&R, call.body, "}");
    } else if (fstep.steptype == dmmeta_Steptype_steptype_Callback) {
        Ins(&R, call.body, "if ($LoopCond) { // fstep:$field");
        Ins(&R, call.body, "    $ns::$name_Step(); // steptype:Callback: next_loop stays as the step leaves it");
        InsStepAccount(R, call.body, "    ");
        Ins(&R, call.body, "}");
    } else if (amc::ArmedStepQ(fstep)) {
        // the walk calls an armed step; one armed with its list empty has nothing to do and no
        // row will arrive to clear its bit, so the call clears it
        amc::FField &list = GetStepList(field);
        Set(R, "$listns", list.p_ctype->p_ns->ns);
        Set(R, "$listname", name_Get(list));
        Ins(&R, call.body, "if ($LoopCond) { // fstep:$field");
        Ins(&R, call.body, "    $ns::$name_Step(); // steptype:Armed: called while armed");
        InsStepAccount(R, call.body, "    ");
        Ins(&R, call.body, "} else {");
        Ins(&R, call.body, "    $listns::$listname_Disarm();");
        Ins(&R, call.body, "}");
    } else if (fstep.steptype == dmmeta_Steptype_steptype_TimeHookRecur) {
        Ins(&R, call.body   , "$ns::$name_Step();");
        InsStepAccount(R, call.body, "");
        amc::FField &list = GetStepList(field);
        amc::FFdelay *fdelay = list.c_fstep ? list.c_fstep->c_fdelay : NULL;
        if (fdelay && fdelay->scale) {
            // algo_lib re-armed the hook a whole delay out before this call; a scaled delay is one
            // sweep, so the next row is due at delay/N.
            Set(R, "$th", GetTimehookExpr(field));
            Set(R, "$heap", TimehookHeap(fstep));
            Set(R, "$listN", tempstr() << list.p_ctype->p_ns->ns << "::" << name_Get(list) << "_N()");
            Ins(&R, call.body, "if (algo_lib::$heap_InBheapQ($th)) {");
            Ins(&R, call.body, "    $th.time = algo_lib::_db.clock + algo::SchedTime($th.delay.value / u64_Max(1,$listN));");
            Ins(&R, call.body, "    algo_lib::$heap_Reheap($th);");
            Ins(&R, call.body, "}");
        }
    } else if (fstep.steptype == dmmeta_Steptype_steptype_Extern) {
        Ins(&R, call.body   , "$ns::$name_Step();");
        InsStepAccount(R, call.body, "");
    }
}

// -----------------------------------------------------------------------------

void amc::tfunc_Step_FirstChanged() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFstep &fstep = *field.c_fstep;
    if (field.need_firstchanged) {
        amc::FFunc& chg = amc::CreateCurFunc();
        Ins(&R, chg.comment, "First element of index changed.");
        Ins(&R, chg.ret  , "void", false);
        Ins(&R, chg.proto, "$name_FirstChanged($Parent)", false);
        bool is_extern = fstep.steptype == dmmeta_Steptype_steptype_Extern;
        chg.extrn = is_extern;
        if (!is_extern && !GlobalQ(*field.p_ctype)) {
            Ins(&R, chg.body, "(void)$pararg;");
        }
        Set(R, "$heap", TimehookHeap(fstep));
        if (fstep.steptype == dmmeta_Steptype_steptype_TimeHookRecur) {
            chg.priv = true;
            Ins(&R, chg.body, "$Ctype* row = $name_First($pararg);");
            Ins(&R, chg.comment, "If index $name is empty, deschedule time hook $parname.th_$name.");
            Ins(&R, chg.comment, "If index is non-empty, and time hook is not scheduled,");
            Ins(&R, chg.comment, "    schedule it after $parname.th_$name.delay clocks.");
            Ins(&R, chg.comment, "If index is non-empty, and time hook is already scheduled, do nothing");
            Ins(&R, chg.body, "if (row) {");
            Ins(&R, chg.body, "    $heap_Reheap($parname.th_$name); // ($field) TimeHookRecur");
            Ins(&R, chg.body, "} else {");
            Ins(&R, chg.body, "    $heap_Remove($parname.th_$name);");
            Ins(&R, chg.body, "}");
        } else if (fstep.steptype == dmmeta_Steptype_steptype_TimeHookOnce) {
            chg.priv = true;
            Ins(&R, chg.body, "$Ctype* row = $name_First($pararg);");
            Ins(&R, chg.comment, "If index $name is empty, deschedule time hook $parname.th_$name.");
            Ins(&R, chg.comment, "If index is non-empty, update time hook to fire at specified time.");
            Ins(&R, chg.body, "if (row) {");
            Ins(&R, chg.body, "    $parname.th_$name.time = row->$sortfld;");
            Ins(&R, chg.body, "    $heap_Reheap($parname.th_$name); // ($field) TimeHookOnce");
            Ins(&R, chg.body, "} else {");
            Ins(&R, chg.body, "    $heap_Remove($parname.th_$name);");
            Ins(&R, chg.body, "}");
        } else if (amc::ArmedStepQ(fstep)) {
            chg.priv = true;
            Ins(&R, chg.body, "$Ctype* row = $name_First($pararg);");
            Ins(&R, chg.comment, "Arm the step when index $name fills, and disarm it when the index empties.");
            Ins(&R, chg.body, "if (row) {");
            Ins(&R, chg.body, "    $name_Arm(); // ($field) Armed");
            Ins(&R, chg.body, "} else {");
            Ins(&R, chg.body, "    $name_Disarm();");
            Ins(&R, chg.body, "}");
        } else if (is_extern) {
            Ins(&R, chg.comment, "Forward-declaration for user-provided function.");
        } else if (fstep.steptype == dmmeta_Steptype_steptype_Inline) {
            // inline -- do nothing
            chg.priv = true;
        }
    }
}

// -----------------------------------------------------------------------------

// Generate $name_Arm for an Armed step: set its bit in the armed mask of its band, so
// the walk calls it every pass from the next one, and keep the loop from sleeping in
// this pass.
void amc::tfunc_Step_Arm() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFstep &fstep = *field.c_fstep;
    if (amc::ArmedStepQ(fstep) && !ListAliasQ(field)) {
        Set(R, "$mask", amc::ArmedMaskName(fstep));
        Set(R, "$bit", tempstr() << fstep.armbit);
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Arm the step: the walk of its band calls it in every pass until it is disarmed.");
        Ins(&R, func.comment, "The loop does not sleep in the pass that arms it.");
        Ins(&R, func.ret  , "void", false);
        Ins(&R, func.proto, "$name_Arm($Parent)", false);
        func.inl = true;
        Ins(&R, func.body, "algo_lib::_db.$mask |= u64(1) << $bit; // armbit");
        Ins(&R, func.body, "algo_lib::_db.next_loop = algo_lib::_db.clock;");
    }
}

// Generate $name_Disarm for an Armed step: clear its bit, so the walk stops calling it,
// including later in a walk under way.
void amc::tfunc_Step_Disarm() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFstep &fstep = *field.c_fstep;
    if (amc::ArmedStepQ(fstep) && !ListAliasQ(field)) {
        Set(R, "$mask", amc::ArmedMaskName(fstep));
        Set(R, "$bit", tempstr() << fstep.armbit);
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Disarm the step: the walk of its band stops calling it until it is armed.");
        Ins(&R, func.ret  , "void", false);
        Ins(&R, func.proto, "$name_Disarm($Parent)", false);
        func.inl = true;
        Ins(&R, func.body, "algo_lib::_db.$mask &= ~(u64(1) << $bit); // armbit");
    }
}

void amc::tfunc_Step_SetDelay() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFstep &fstep = *field.c_fstep;
    if (fstep.steptype == dmmeta_Steptype_steptype_InlineRecur) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Set inter-step delay to specified value.");
        Ins(&R, func.comment, "The difference between new delay and current delay is added to the next scheduled time.");
        Ins(&R, func.ret  , "void", false);
        Ins(&R, func.proto, "$name_SetDelay($Parent)", false);
        AddProtoArg(func, "algo::SchedTime", "delay");
        Ins(&R, func.body, "i64 diff = delay.value - $ns::_db.$name_delay.value;");
        Ins(&R, func.body, "$ns::_db.$name_delay = delay;");
        Ins(&R, func.body, "if (diff > 0) {");
        Ins(&R, func.body, "    $ns::_db.$name_next.value += diff;");
        Ins(&R, func.body, "} else {");
        Ins(&R, func.body, "    $ns::_db.$name_next.value = algo::u64_SubClip($ns::_db.$name_next.value,-diff);");
        Ins(&R, func.body, "}");
    } else if (fstep.steptype == dmmeta_Steptype_steptype_TimeHookRecur && !ListAliasQ(field)) {
        Set(R, "$th", GetTimehookExpr(field));
        Set(R, "$heap", TimehookHeap(fstep));
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Set the delay of the step's time hook to DELAY.");
        Ins(&R, func.comment, "The difference between new delay and current delay is added to the hook's scheduled time.");
        Ins(&R, func.ret  , "void", false);
        Ins(&R, func.proto, "$name_SetDelay($Parent)", false);
        AddProtoArg(func, "algo::SchedTime", "delay");
        Ins(&R, func.body, "i64 diff = delay.value - $th.delay.value;");
        Ins(&R, func.body, "$th.delay = delay;");
        Ins(&R, func.body, "if (algo_lib::$heap_InBheapQ($th)) {");
        Ins(&R, func.body, "    $th.time.value = diff > 0 ? $th.time.value + diff : algo::u64_SubClip($th.time.value,-diff);");
        Ins(&R, func.body, "    algo_lib::$heap_Reheap($th);");
        Ins(&R, func.body, "}");
    }
}

// -----------------------------------------------------------------------------

// Give every Armed step BAND's bit in algo_lib's armed mask of BAND: library steps the
// top NLIB bits, each executable's own steps the bottom.  Bits run in the order of
// Steps(): the executable's own steps first, then its libraries', namespaces that
// depend on others before the ones they depend on, each namespace's steps in
// declaration order.
static void PrepArmbitBand(amc::FStepband &band) {
    int nlib = 0;
    ind_beg(amc::_db_ns_curs, ns, amc::_db) if (!amc::ImageQ(ns)) {
        ind_beg(amc::ns_c_fstep_curs, fstep, ns) if (fstep.p_stepband == &band && amc::ArmedStepQ(fstep) && !amc::ListAliasQ(*fstep.p_field)) {
            nlib++;
        }ind_end;
    }ind_end;
    int maxparent = 0;
    ind_beg(amc::_db_ns_curs, ns, amc::_db) {
        maxparent = i32_Max(maxparent, c_parentns_N(ns));
    }ind_end;
    int libbit = 64 - nlib;
    for (int nparent = maxparent; nparent >= 0; nparent--) {
        ind_beg(amc::_db_ns_curs, ns, amc::_db) if (!amc::ImageQ(ns) && c_parentns_N(ns) == nparent) {
            ind_beg(amc::ns_c_fstep_curs, fstep, ns) if (fstep.p_stepband == &band && amc::ArmedStepQ(fstep) && !amc::ListAliasQ(*fstep.p_field)) {
                fstep.armbit = libbit;
                libbit++;
            }ind_end;
        }ind_end;
    }
    ind_beg(amc::_db_ns_curs, ns, amc::_db) if (amc::ImageQ(ns)) {
        int bit = 0;
        ind_beg(amc::ns_c_fstep_curs, fstep, ns) if (fstep.p_stepband == &band && amc::ArmedStepQ(fstep) && !amc::ListAliasQ(*fstep.p_field)) {
            fstep.armbit = bit;
            bit++;
        }ind_end;
        if (bit > 64 - nlib) {
            prerr("amc.armed_overflow"
                  <<Keyval("ns",ns.ns)
                  <<Keyval("stepband",band.stepband)
                  <<Keyval("nown",bit)
                  <<Keyval("nlib",nlib)
                  <<Keyval("comment","an executable's own Armed steps and every library's share the 64 bits of a band"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}

// Give every Armed step its bit in algo_lib's armed mask of its band.  A library is
// compiled once and linked into executables with different libraries, so its bit
// cannot depend on the executable.  Every library step gets a bit of its own across the
// tree at the top of the mask, and each executable numbers its own steps from the
// bottom, where no library bit collides.  An alias step takes the bit of the list it
// overrides.
void amc::gen_prep_armbit() {
    ind_beg(amc::_db_stepband_curs, band, amc::_db) {
        PrepArmbitBand(band);
    }ind_end;
}
