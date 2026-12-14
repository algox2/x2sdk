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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/disp/get.cpp -- Dispatch getter: one field across the messages of a dispatch
//
// A dmmeta.dispget row names a field by name and type.  amc emits <Dispatch>_<name>_Get, which
// returns a pointer to that field of any member message, or NULL for a member that has none.
// A member's own field of that name and type wins; else the one path through Val fields of
// nested ctypes that ends in it; two such paths stop amc with amc.dispget_ambiguous.  The row's
// skipmsg leaves out a member whose field of that name means something else.
//

#include "include/algo.h"
#include "include/amc.h"

// -----------------------------------------------------------------------------

// True when FIELD is a plain stored value that a path may name: no pad, bitfield, substring,
// big-endian wrapper, length or type field.
static bool PathFieldQ(amc::FField &field) {
    return field.reftype == dmmeta_Reftype_reftype_Val && !amc::PadQ(field) && !field.c_bitfld
        && !field.c_substr && !field.c_fbigend && !field.c_lenfld && !field.c_typefld;
}

// Count the paths from ctype CTYPE to a field NAME of type ARG, searching nested Val fields
// DEPTH levels down, and set PATH to the first one found (a.b.name).  A field of CTYPE itself
// counts alone.
static int CountPath(amc::FCtype &ctype, algo::strptr name, amc::FCtype &arg, int depth, algo::cstring &path) {
    int ret = 0;
    ind_beg(amc::ctype_c_field_curs, field, ctype) {
        if (ret == 0 && PathFieldQ(field) && name_Get(field) == name && field.p_arg == &arg) {
            path = name;
            ret = 1;
        }
    }ind_end;
    if (ret == 0 && depth > 0) {
        ind_beg(amc::ctype_c_field_curs, field, ctype) {
            if (PathFieldQ(field) && field.p_arg != &arg) {
                tempstr sub;
                int n = CountPath(*field.p_arg, name, arg, depth - 1, sub);
                if (n > 0 && ret == 0) {
                    path = tempstr() << name_Get(field) << "." << sub;
                }
                ret += n;
            }
        }ind_end;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Generate <Dispatch>_<name>_Get for getter DISPGET of dispatch DISP: a switch on the type field
// whose case per member message returns the field's address, through the member's Castdown,
// which also checks its length.
static void GenGet(amc::FDispatch &disp, amc::FDispget &dispget) {
    amc::FCtype *arg = amc::ind_ctype_Find(dispget.arg);
    vrfy(arg, tempstr() << "amc.dispget_arg" << Keyval("dispget", dispget.dispget) << Keyval("arg", dispget.arg));
    algo_lib::Replscope R;
    R.strict = 2;
    Set(R, "$Hdrtype", amc::NsToCpp(disp.p_ctype_hdr->ctype));
    Set(R, "$Dname", name_Get(disp));
    Set(R, "$name", name_Get(dispget));
    Set(R, "$Argtype", amc::NsToCpp(arg->ctype));
    Set(R, "$typefld", amc::FieldvalExpr(disp.p_ctype_hdr, *disp.p_ctype_hdr->c_typefld->p_field, "msg"));
    amc::FFunc &func = amc::Disp_CreateFunc(Subst(R, "Get_$name"));
    Ins(&R, func.comment, "Return the $name field of message MSG, or NULL when its type carries none.");
    Ins(&R, func.proto, "$Dname_$name_Get()", false);
    amc::AddRetval(func, Subst(R, "$Argtype *"), "ret", "NULL");
    amc::AddProtoArg(func, amc::Refto(Subst(R, "$Hdrtype")), "msg");
    Ins(&R, func.body, "switch($typefld) {");
    algo_lib::Regx skipmsg;
    algo_lib::Regx_ReadSql(skipmsg, dispget.skipmsg, true);
    ind_beg(amc::dispatch_c_dispatch_msg_curs, dispatch_msg, disp) {
        amc::FCtype &msg = *dispatch_msg.p_ctype;
        tempstr path;
        bool skip = ch_N(dispget.skipmsg) > 0 && algo_lib::Regx_Match(skipmsg, msg.ctype);
        int npath = skip ? 0 : CountPath(msg, name_Get(dispget), *arg, 4, path);
        vrfy(npath <= 1, tempstr() << "amc.dispget_ambiguous" << Keyval("dispget", dispget.dispget)
             << Keyval("msg", msg.ctype) << Keyval("npath", npath)
             << Keyval("comment", "name the field so one path reaches it"));
        if (npath == 1 && msg.c_msgtype) {
            Set(R, "$Typeval", msg.c_msgtype->type.value);
            Set(R, "$Msgcpp", amc::NsToCpp(msg.ctype));
            Set(R, "$path", path);
            Ins(&R, func.body, "case $Typeval:");
            Ins(&R, func.body, "    if ($Msgcpp *m = $Msgcpp_Castdown(msg)) {");
            Ins(&R, func.body, "        ret = &m->$path;");
            Ins(&R, func.body, "    }");
            Ins(&R, func.body, "    break;");
        }
    }ind_end;
    Ins(&R, func.body, "default:");
    Ins(&R, func.body, "    break;");
    Ins(&R, func.body, "}");
}

// -----------------------------------------------------------------------------

// Tfunc Dispatch.Get: generate one getter per dmmeta.dispget row of a dispatch of messages
// framed by one header with a type field.
void amc::tfunc_Dispatch_Get() {
    amc::FDispatch &disp = amc::Disp_Cur();
    if (disp.p_ctype_hdr && disp.p_ctype_hdr->c_typefld) {
        ind_beg(amc::dispatch_c_dispget_curs, dispget, disp) {
            GenGet(disp, dispget);
        }ind_end;
    }
}
