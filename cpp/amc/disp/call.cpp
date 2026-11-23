// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/disp/call.cpp -- Dispatch call
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

static void Call_UpdateCycles(amc::FDispatch &dispatch, amc::FDispatchmsg &dispmsg) {
    algo_lib::Replscope R;
    Set(R, "$ns", ns_Get(dispatch));
    Set(R, "$Dname", name_Get(dispatch));
    Set(R, "$Msgname", StripNs("",ctype_Get(dispmsg)));
    amc::FFunc& updatecycles = amc::Disp_CreateFunc(Subst(R, "UpdateCycles_$Msgname"));
    updatecycles.priv        = true;
    Ins(&R, updatecycles.ret    , "void",false);
    Ins(&R, updatecycles.proto  , "$Dname_$Msgname_UpdateCycles()",false);
    Ins(&R, updatecycles.body, "u64 cur_cycles = algo::get_cycles();");
    Ins(&R, updatecycles.body, "$ns::_db.trace.dispatch_$Dname_$Msgname_cycles += cur_cycles - algo_lib::_db.clock;");
    Ins(&R, updatecycles.body, "algo_lib::_db.clock = algo::SchedTime(cur_cycles);");
}

// -----------------------------------------------------------------------------

static void AddCtxProtoArg(amc::FDispatch &dispatch, amc::FFunc &func) {
    if (dispatch.c_dispctx) {
        amc::AddProtoArg(func,tempstr()<<dispatch.c_dispctx->p_ctype->cpp_type<<" &", "ctx");
    }
}

static void Call_msgname(algo_lib::Replscope &R, amc::FDispatch &dispatch) {
    ind_beg(amc::dispatch_c_dispatch_msg_curs, dispatch_msg,dispatch) {
        Set(R, "$msgname", StripNs("",ctype_Get(dispatch_msg)));
        Set(R, "$msgns", GetNs(ctype_Get(dispatch_msg)));
        amc::FFunc &func = amc::Disp_CreateFunc(Subst(R, "Msg_$msgns_$msgname"));
        func.glob = false;
        func.acrkey <<"dispatch_msg:"<<dispatch_msg.dispatch_msg;
        func.extrn = true;
        func.ret = "void";
        Ins(&R, func.comment, "User-implemented callback function for dispatch $Disp", false);
        Ins(&R, func.proto, "$Disp_$msgname()", false); {
            AddCtxProtoArg(dispatch,func);
            amc::AddProtoArg(func, tempstr() << dispatch_msg.p_ctype->cpp_type << " &", "msg");
            amc::AddProtoArg(func, "u32", "msg_len", dispatch.haslen);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Call-dispatch by a dispatch value: its case selects the member, and its pointer is the
// message, of LEN bytes.
static void Call_Raw(algo_lib::Replscope &R, amc::FDispatch &dispatch) {
    bool trace_cycle = amc::DispTraceQ(dispatch) && dispatch.c_disptrace->cycle;
    amc::FFunc &func = amc::Disp_CreateFunc();
    func.ret = "int";
    Ins(&R, func.proto, "$Disp_DispatchRaw()", false);
    AddCtxProtoArg(dispatch,func);
    amc::AddProtoArg(func, dispatch.p_dispatch->cpp_type, "d");
    amc::AddProtoArg(func, "u32", "len");
    Set(R, "$getcase", amc::DispCaseValExpr(dispatch, "d"));
    Ins(&R, func.body        , "int ret = 0;");
    if (c_dispatch_msg_N(dispatch) > 0 || dispatch.unk) {// the cases and the default read the message
        Ins(&R, func.body    , "u8 *msg = d.ptr;");
    }
    Ins(&R, func.body        , "switch($getcase) {" );
    ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg,dispatch) {
        bool strict = dispatch.strict && !amc::RuntimeFrameLenQ(*dispmsg.p_ctype);
        Set(R, "$Msgtype", dispmsg.selector);
        Set(R, "$Msgname", StripNs("",ctype_Get(dispmsg)));
        Set(R, "$Ctype", amc::NsToCpp(ctype_Get(dispmsg)));
        Set(R, "$Compare", strict ? "==" : "<=");
        // Check a varlen end offset off the wire before the handler reads a field through it, as
        // the length is checked before the handler reads a fixed field.
        tempstr bound = amc::VarlenBoundExpr(*dispmsg.p_ctype, Subst(R,"(($Ctype&)*msg)"), "len");
        if (bound == "true") {
            Ins(&R, func.body, "case $Msgtype: if (sizeof($Ctype) $Compare len) {");
        } else {
            Set(R, "$bound", bound);
            Ins(&R, func.body, "case $Msgtype: if (sizeof($Ctype) $Compare len && ($bound)) {");
        }
        if (amc::DispTraceQ(dispatch)) {
            Ins(&R, func.body, "    ++$ns::_db.trace.dispatch_$Disp_$Msgname;");
        }
        Ins(&R, func.body    , "    $ns::$Disp_$Msgname();"); {
            amc::AddArg(func.body, "ctx", dispatch.c_dispctx);
            amc::AddArg(func.body, Subst(R,"($Ctype&)*msg"));
            amc::AddArg(func.body, "len", dispatch.haslen);
        }
        if (trace_cycle) {
            Ins(&R, func.body, "    $ns::$Disp_$Msgname_UpdateCycles();");
        }
        Ins(&R, func.body    , "    ret = (int)sizeof($Ctype);");
        Ins(&R, func.body    , "} break;");
    }ind_end;
    Ins(&R, func.body        , "default:");
    if (amc::DispTraceQ(dispatch) && dispatch.unkcount) {
        Ins(&R, func.body    , "    ++$ns::_db.trace.dispatch_$Disp_Unkmsg;");
    }
    if (dispatch.unk) {
        Set(R, "$Hdrtype" , dispatch.p_ctype_hdr->cpp_type);
        Ins(&R, func.body    , "    ret = $ns::$Disp_Unkmsg();"); {
            amc::AddArg(func.body, "ctx", dispatch.c_dispctx);
            amc::AddArg(func.body, Subst(R,"*($Hdrtype*)msg"));
            amc::AddArg(func.body, "len", dispatch.haslen);
        }
    } else {
        Ins(&R, func.body    , "    break;");
    }
    Ins(&R, func.body        , "}");
    Ins(&R, func.body        , "return ret;" );
}

// -----------------------------------------------------------------------------

static bool CanDispatchHdr(amc::FDispatch &dispatch) {
    return dispatch.p_ctype_hdr
        && (dispatch.haslen || dispatch.p_ctype_hdr->c_lenfld)
        && (dispatch.p_ctype_hdr->c_typefld);
}

// -----------------------------------------------------------------------------

// Dispatch entry point for a reference to a message header.  The message address is the
// header address, the message type comes from the header, and the length comes from the
// header if known and from a parameter otherwise.  Return the accepted message length, or 0
// if unknown.
static void Call_Hdr(algo_lib::Replscope &R, amc::FDispatch &dispatch) {
    amc::FFunc &func = amc::Disp_CreateFunc();
    func.ret = "int";
    Ins(&R, func.proto, "$Disp_Dispatch()", false); {
        AddCtxProtoArg(dispatch,func);
        amc::AddProtoArg(func, amc::Refto(dispatch.p_ctype_hdr->cpp_type), "msg");
        amc::AddProtoArg(func, "u32", "msg_len", dispatch.haslen);
    }
    // Expression to access the value of the type field, given a header reference.
    amc::FCtype *hdr=dispatch.p_ctype_hdr;
    Ins(&R, func.body, "return $Disp_DispatchRaw();"); {
        amc::AddArg(func.body, "ctx", dispatch.c_dispctx);
        amc::AddArg(func.body, tempstr() << dispatch.p_dispatch->cpp_type
                    << "(" << FieldvalExpr(hdr, *hdr->c_typefld->p_field, "msg") << ", (u8*)&msg)");
        amc::AddArg(func.body, !dispatch.haslen ? amc::LengthExpr(*hdr, "msg") : strptr("msg_len"));
    }
}

// -----------------------------------------------------------------------------

// Dispatch entry point that takes a message head reference and the length, if absent from
// the header.  Return void.
static void Call_Hdr2(algo_lib::Replscope &R, amc::FDispatch &dispatch) {
    amc::FFunc &func = amc::Disp_CreateFunc();
    func.ret = "void";
    Ins(&R, func.comment, "void rettype useful for hooks", false);
    Ins(&R, func.proto  , "$Disp_DispatchVoid()", false); {
        AddCtxProtoArg(dispatch,func);
        amc::AddProtoArg(func, amc::Refto(dispatch.p_ctype_hdr->cpp_type), "msg");
        amc::AddProtoArg(func, "u32", "msg_len", dispatch.haslen);
    }
    Ins(&R, func.body   , "$Disp_Dispatch();"); {
        amc::AddArg(func.body, "ctx", dispatch.c_dispctx);
        amc::AddArg(func.body, "msg");
        amc::AddArg(func.body, "msg_len", dispatch.haslen);
    }
}

// -----------------------------------------------------------------------------

// Declaration for user-provided function for the default case
static void Call_Unkmsg(algo_lib::Replscope &R, amc::FDispatch &dispatch) {
    amc::FFunc &func = amc::Disp_CreateFunc();
    func.glob = false;
    func.acrkey <<"dispatch:"<<dispatch.dispatch;
    func.extrn = true;
    func.ret = "int";
    Ins(&R, func.comment, "User-implemented callback function for dispatch $Disp", false);
    Ins(&R, func.proto, "$Disp_Unkmsg()", false); {
        AddCtxProtoArg(dispatch,func);
        amc::AddProtoArg(func, amc::Refto(dispatch.p_ctype_hdr->cpp_type), "msg");
        amc::AddProtoArg(func, "u32", "msg_len", dispatch.haslen);
    }
}

// -----------------------------------------------------------------------------

// Set the variables of a call-type dispatch function.
static void Call_Vars(algo_lib::Replscope &R, amc::FDispatch &dispatch) {
    Set(R, "$Disp", name_Get(dispatch));
    Set(R, "$ns"  , ns_Get(dispatch));
}

// Private function adding a message's cycles to the dispatch trace, one per member, for a
// call:Y dispatch whose disptrace has cycle:Y.
void amc::tfunc_Dispatch_UpdateCycles() {
    amc::FDispatch &dispatch = amc::Disp_Cur();
    if (dispatch.call && amc::DispTraceQ(dispatch) && dispatch.c_disptrace->cycle) {
        ind_beg(amc::dispatch_c_dispatch_msg_curs, msg,dispatch) {
            Call_UpdateCycles(dispatch,msg);
        }ind_end;
    }
}

// Declaration of the user-implemented callback of each member, for a call:Y dispatch.
void amc::tfunc_Dispatch_Msg() {
    amc::FDispatch &dispatch = amc::Disp_Cur();
    if (dispatch.call) {
        algo_lib::Replscope R;
        Call_Vars(R,dispatch);
        Call_msgname(R,dispatch);
    }
}

// Refuse a call:Y dispatch with unk:Y whose members share no header: its default case reads
// the header (p_ctype_hdr).  Each tfunc that emits that case checks first, so the check
// holds whatever order the tfuncs run in.
static void Call_CheckUnk(amc::FDispatch &dispatch) {
    vrfy(CanDispatchHdr(dispatch) || !dispatch.unk
         , tempstr() << "amc.say_unk"
         <<Keyval("dispatch",dispatch.dispatch)
         <<Keyval("comment","dispatch by header is not possible, please set unk:N"));
}

// Declaration of the user-implemented default case, for a call:Y dispatch with unk:Y.
void amc::tfunc_Dispatch_Unkmsg() {
    amc::FDispatch &dispatch = amc::Disp_Cur();
    if (dispatch.call) {
        Call_CheckUnk(dispatch);
    }
    if (dispatch.call && dispatch.unk) {
        algo_lib::Replscope R;
        Call_Vars(R,dispatch);
        Call_Unkmsg(R,dispatch);
    }
}

// Call-dispatch by case, the raw form, for a call:Y dispatch.
void amc::tfunc_Dispatch_DispatchRaw() {
    amc::FDispatch &dispatch = amc::Disp_Cur();
    if (dispatch.call) {
        Call_CheckUnk(dispatch);
        algo_lib::Replscope R;
        Call_Vars(R,dispatch);
        Call_Raw(R, dispatch);
    }
}

// Call-dispatch by message header, for a call:Y dispatch whose members share a header with
// a type field and a length (in the header or from the caller).
void amc::tfunc_Dispatch_Dispatch() {
    amc::FDispatch &dispatch = amc::Disp_Cur();
    if (dispatch.call && CanDispatchHdr(dispatch)) {
        algo_lib::Replscope R;
        Call_Vars(R,dispatch);
        Call_Hdr(R, dispatch);
    }
}

// Dispatch returning void, for hooks; present wherever Dispatch is.
void amc::tfunc_Dispatch_DispatchVoid() {
    amc::FDispatch &dispatch = amc::Disp_Cur();
    if (dispatch.call && CanDispatchHdr(dispatch)) {
        algo_lib::Replscope R;
        Call_Vars(R,dispatch);
        Call_Hdr2(R, dispatch);
    }
}
