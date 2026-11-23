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
// Source: cpp/amc/disp/read.cpp -- Dispatch read from string
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

amc::FCfmt *amc::FindStringRead(amc::FCtype &ctype) {
    amc::FCfmt *ret = NULL;
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) {
        if (cfmt.read && strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_String) {
            ret = &cfmt;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Set the variables of the read functions of DISP.  The value read is a dispatch value, and
// its case is read through the field holding the case constants, the first field of
// P_CASETYPE: the dispatch ctype's type field, or the field of the header type ctype that
// type holds.
static void Read_Vars(algo_lib::Replscope &R, amc::FDispatch &disp) {
    R.strict=2;
    Set(R, "$Dname", name_Get(disp));
    Set(R, "$Disp", disp.dispatch);
    Set(R, "$ns", ns_Get(disp));
    amc::FCtype &casetype = *disp.p_casetype;
    amc::FField &typefld = *c_field_Find(casetype,0);
    Set(R, "$Dtype", disp.p_dispatch->cpp_type);
    Set(R, "$caseparent", disp.p_casetype == disp.p_dispatch ? "msgtype" : "msgtype.type");
    Set(R, "$casetypefld", strptr(name_Get(typefld)));
    Set(R, "$caseenumprefix", (tempstr() << ns_Get(casetype) << "_"<< name_Get(casetype)));
    Set(R, "$Hdrtype", disp.p_ctype_hdr ? amc::NsToCpp(disp.p_ctype_hdr->ctype) : tempstr());
}

// -----------------------------------------------------------------------------

// Generate <Dname>_ReadMsg, parsing the ascii form of a member.  A case whose ctype owns a varlen tail appends the
// tail's bytes to the buffer and stores the total through the ctype's length field.  The
// total is a runtime value and can exceed what the length word represents: reading a
// 260-byte tuple into a ctype whose length word is a u8 counting the total minus 2 stores
// 2, and every later walk over the buffer reads the payload as the next message header.
// So the store goes through the same three expressions as every other runtime-total store
// (LenfldGuardNeededQ, LenfldCheckExpr, LenfldStoreExpr), and a total that the word cannot
// hold fails the read, leaving the caller to discard the buffer on the false return.
static void GenReadMsg(amc::FDispatch &disp) {
    algo_lib::Replscope R;
    Read_Vars(R, disp);

    amc::FFunc &func = amc::Disp_CreateFunc();
    func.ret = Subst(R,"$Dtype");
    Ins(&R, func.comment, "Parse ascii representation of message into binary, appending new data to BUF.");
    Ins(&R, func.comment, "Return the dispatch value of the message read, or an empty one on failure.");
    if (disp.dyn) {
        Ins(&R, func.proto, "$Dname_ReadMsg(algo::strptr str, $Hdrtype **msg)", false);
        Ins(&R, func.body        , "*msg = NULL;");
    } else {
        Ins(&R, func.proto, "$Dname_ReadMsg(algo::strptr str, algo::ByteAry &buf)", false);
    }
    Ins(&R, func.body            , "bool ok = false;");
    Ins(&R, func.body            , "tempstr msgtype_str;");
    Ins(&R, func.body            , "algo::StringIter iter(str);");
    Ins(&R, func.body            , "cstring_ReadCmdarg(msgtype_str, iter, false); // read first word");
    Ins(&R, func.body            , "$Dtype msgtype;");
    if (!disp.dyn) {
        Ins(&R, func.body        , "int start = ary_N(buf); // the message's offset; its bytes may move as they grow");
    }
    Ins(&R, func.body            , "$casetypefld_SetStrptrMaybe($caseparent, msgtype_str); // map string -> enum");
    Ins(&R, func.body            , "switch ($casetypefld_GetEnum($caseparent)) { // what message is it?");

    ind_beg(amc::dispatch_c_dispatch_msg_curs, msg,disp) {
        bool runtime_len = amc::RuntimeFrameLenQ(*msg.p_ctype);
        amc::FLenfld *lenfld = msg.p_ctype->c_lenfld;
        Set(R, "$Msgname", name_Get(*msg.p_ctype));
        Set(R, "$msgns", ns_Get(*msg.p_ctype));
        Set(R, "$Ctype", amc::NsToCpp(ctype_Get(msg)));
        Ins(&R, func.body        , "case $caseenumprefix_$msgns_$Msgname: {");
        amc::FCfmt *cfmt = FindStringRead(*msg.p_ctype);
        if (!cfmt) {
            Ins(&R, func.body        , "    // no cfmt read:Y found -- cannot read");
        } else if (cfmt->printfmt == dmmeta_Printfmt_printfmt_Tuple || cfmt->printfmt == dmmeta_Printfmt_printfmt_Extern) {
            if (disp.dyn) {
                Ins(&R, func.body    , "    $Ctype *ctype = new $Ctype; // default values");
                Ins(&R, func.body    , "    ok = $Msgname_ReadStrptrMaybe(*ctype, str); // now read attributes");
                Ins(&R, func.body    , "    if (ok) {");
                Ins(&R, func.body    , "        *msg = &Castbase(*ctype);");
                Ins(&R, func.body    , "    } else {");
                Ins(&R, func.body    , "        delete ctype;");
                Ins(&R, func.body    , "    }");
            } else {
                Ins(&R, func.body        , "    int len = sizeof($Ctype);");
                Ins(&R, func.body        , "    $Ctype *ctype = new(ary_AllocN(buf, len).elems) $Ctype; // default values");
                if (runtime_len) {
                    Ins(&R, func.body    , "    algo::ByteAry varlenbuf;");
                    Ins(&R, func.body    , "    algo::ByteAry *varlenbuf_save = algo_lib::_db.varlenbuf;");
                    Ins(&R, func.body    , "    algo_lib::_db.varlenbuf = &varlenbuf;");
                }
                Ins(&R, func.body        , "    ok = $Msgname_ReadStrptrMaybe(*ctype, str); // now read attributes");
                if (runtime_len) {
                    Ins(&R, func.body    , "    len += ary_N(varlenbuf);");
                }
                if (runtime_len && lenfld) {// for non-varlen, length is already valid
                    if (amc::LenfldGuardNeededQ(*lenfld)) {
                        Set(R, "$lenchk", LenfldCheckExpr(*lenfld, "len"));
                        Ins(&R, func.body, "    ok = ok && ($lenchk); // only a total the length field can store round-trips");
                    }
                    Set(R, "$assignlen", AssignExpr(*lenfld->p_field, "*ctype", LenfldStoreExpr(*lenfld, "len"), true));
                    Ins(&R, func.body    , "    $assignlen;");
                }
                if (runtime_len) {
                    Ins(&R, func.body    , "    ary_Addary(buf, ary_Getary(varlenbuf));");
                    Ins(&R, func.body    , "    algo_lib::_db.varlenbuf = varlenbuf_save;");
                }
            }
        } else {
            prerr("amc.bad_dispatch_read"
                  <<Keyval("dispatch_msg",msg.dispatch_msg)
                  <<Keyval("comment","Underlying ctype is not printed as a Tuple, so it cannot be read using dispatch"));
            algo_lib::_db.exit_code=1;
        }
        Ins(&R, func.body        , "} break; // $Ctype case");
        Ins(&R, func.body        , "");
    }ind_end;
    Ins(&R, func.body            , "default: break;");
    Ins(&R, func.body            , "}");
    if (disp.dyn) {
        Ins(&R, func.body        , "msgtype.ptr = ok ? (u8*)*msg : NULL;");
    } else {
        Ins(&R, func.body        , "msgtype.ptr = ok ? ary_Getary(buf).elems + start : NULL;");
    }
    Ins(&R, func.body            , "return ok ? msgtype : $Dtype();");
}

// -----------------------------------------------------------------------------

// Generate <Dname>_ReadMsgMaybe: read a message as <Dname>_ReadMsg does, and return success.
static void GenReadMsgMaybe(amc::FDispatch &disp) {
    algo_lib::Replscope R;
    Read_Vars(R, disp);
    amc::FFunc &read = amc::Disp_CreateFunc();
    read.ret = Subst(R,"bool");
    Ins(&R, read.comment, "Parse ascii representation of message into binary, appending new data to BUF.");
    // A parse's evidence is the message pointer, not its case: a member numbered zero equals the
    // default case.
    if (disp.dyn) {
        Ins(&R, read.proto, "$Dname_ReadMsgMaybe(algo::strptr str, $Hdrtype **msg)", false);
        Ins(&R, read.body            , "return $Dname_ReadMsg(str,msg).ptr != NULL;");
    } else {
        Ins(&R, read.proto, "$Dname_ReadMsgMaybe(algo::strptr str, algo::ByteAry &buf)", false);
        Ins(&R, read.body            , "return $Dname_ReadMsg(str,buf).ptr != NULL;");
    }
}

// -----------------------------------------------------------------------------

// Tfunc Dispatch.ReadMsg: generate <Dispatch>_ReadMsg for a read:Y dispatch.
void amc::tfunc_Dispatch_ReadMsg() {
    amc::FDispatch &disp = amc::Disp_Cur();
    if (disp.read) {
        GenReadMsg(disp);
    }
}

// -----------------------------------------------------------------------------

// Tfunc Dispatch.ReadMsgMaybe: generate <Dispatch>_ReadMsgMaybe for a read:Y dispatch.
void amc::tfunc_Dispatch_ReadMsgMaybe() {
    amc::FDispatch &disp = amc::Disp_Cur();
    if (disp.read) {
        GenReadMsgMaybe(disp);
    }
}
