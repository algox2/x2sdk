// Copyright (C) 2024-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2012 AlgoEngineering LLC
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
// Source: cpp/amc/exec.cpp -- Exec reftype
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

static tempstr DefaultExecPath(amc::FField &field) {
    tempstr ret;
    if (field.dflt.value != "") {
        ret = field.dflt.value;
    } else {
        ret << "\"bin/"<<name_Get(*field.p_arg)<<"\"";
    }
    return ret;
}

// -----------------------------------------------------------------------------

static tempstr SubfieldName(amc::FField &field, strptr name) {
    tempstr ret;
    if (field.c_anonfld) {
        ret << ctype_Get(field) << "." << name;
    } else {
        ret << field.field << "_" << name;
    }
    return ret;
}

// -----------------------------------------------------------------------------

void amc::tclass_Exec() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;

    Set(R, "$cmdname", name_Get(*field.p_arg));
    // allow access to custom fields using $_<fieldname>
    Set(R, "$_", field.c_anonfld ? "$parname." : "$parname.$name_");
}

// The child runs in field proc, an algo_lib.FProc, and algo_lib starts, waits and kills it:
// callers call algo_lib::ProcWait and algo_lib::ProcKill on it, and its own Uninit kills a
// child still running.  A generated function only fills proc.args from path and cmd.
void amc::tfunc_Exec_Init() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& init = amc::CreateCurFunc();
    Ins(&R, init.body, "$_proc.closefd = true; // the child inherits no descriptor above 2");
}

void amc::tfunc_Exec_Start() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& start = amc::CreateCurFunc();
    Ins(&R, start.comment, "If subprocess already running, do nothing. Otherwise, start it");
    Ins(&R, start.comment, "Return 0, or the errno when no child was made (algo_lib::ProcStart)");
    Ins(&R, start.ret  , "int",false);
    Ins(&R, start.proto, "$name_Start($Parent)",false);
    Ins(&R, start.body, "if ($_proc.pid == 0) {");
    Ins(&R, start.body, "    $name_ToArgv($pararg, $_proc.args);");
    Ins(&R, start.body, "}");
    Ins(&R, start.body, "return algo_lib::ProcStart($_proc);");
}

void amc::tfunc_Exec_Exec() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& exec = amc::CreateCurFunc();
    Ins(&R, exec.comment, "Execute subprocess and return its wait() status; decode with algo::WaitStatusToExitCode");
    Ins(&R, exec.ret  , "int",false);
    Ins(&R, exec.proto, "$name_Exec($Parent)",false);
    Ins(&R, exec.body, "$name_ToArgv($pararg, $_proc.args);");
    Ins(&R, exec.body, "return algo_lib::ProcExec($_proc);");
}

void amc::tfunc_Exec_ExecX() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& exec = amc::CreateCurFunc();
    Ins(&R, exec.comment, "Execute subprocess; throw human-readable exception on error");
    Ins(&R, exec.ret  , "void",false);
    Ins(&R, exec.proto, "$name_ExecX($Parent)",false);
    Ins(&R, exec.body, "$name_ToArgv($pararg, $_proc.args);");
    Ins(&R, exec.body, "algo_lib::ProcExecX($_proc);");
}

void amc::tfunc_Exec_ToCmdline() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &execfield = *amc::_db.genctx.p_field;
    if (!HasArgvPrintQ(*execfield.p_arg)) {
        prlog("amc.noargv"
              <<Keyval("exec_field",execfield.field)
              <<Keyval("ctype_arg",execfield.arg)
              <<Keyval("comment","ctype needs to have a cfmt with strfmt:Argv and print:Y"));
        algo_lib::_db.exit_code=1;
    }
    amc::FFunc& tocmdline = amc::CreateCurFunc();
    Ins(&R, tocmdline.comment, "Render the path, the command line and the file redirects as one shell line");
    Ins(&R, tocmdline.ret  , "algo::tempstr",false);
    Ins(&R, tocmdline.proto, "$name_ToCmdline($Parent)",false);
    Ins(&R, tocmdline.body, "algo::tempstr retval;");
    Ins(&R, tocmdline.body, "retval << $_path << \" \";");
    Ins(&R, tocmdline.body, "command::$cmdname_PrintArgv($_cmd,retval);");
    // Show only file redirects; "|" (pipe) and "<&N"/">&N" (fd dup) are internal plumbing.
    Ins(&R, tocmdline.body, "if (algo_lib::RedirectFileQ($_proc.fstdin)) {");
    Ins(&R, tocmdline.body, "    retval << \" \" << $_proc.fstdin;");
    Ins(&R, tocmdline.body, "}");
    Ins(&R, tocmdline.body, "if (algo_lib::RedirectFileQ($_proc.fstdout)) {");
    Ins(&R, tocmdline.body, "    retval << \" \" << $_proc.fstdout;");
    Ins(&R, tocmdline.body, "}");
    Ins(&R, tocmdline.body, "if (algo_lib::RedirectFileQ($_proc.fstderr)) {");
    Ins(&R, tocmdline.body, "    retval << \" 2\" << $_proc.fstderr;");
    Ins(&R, tocmdline.body, "}");
    Ins(&R, tocmdline.body, "return retval;");
}

// Append to FUNC's body code that passes this process's -verbose, -debug and -trace to the
// child whose argv it builds, when CMDTYPE is a command with a ccmdline, so a trace given to
// a tool also reaches the processes it starts.
void amc::GenArgvInherit(algo_lib::Replscope &R, amc::FCtype &cmdtype, amc::FFunc &func) {
    if (cmdtype.c_ccmdline) {
        Ins(&R, func.body,"for (int i=1; i < algo_lib::_db.cmdline.verbose; ++i) {");
        Ins(&R, func.body,"    ary_Alloc(args) << \"-verbose\";");
        Ins(&R, func.body,"}");
        Ins(&R, func.body,"for (int i=1; i < algo_lib::_db.cmdline.debug; ++i) {");
        Ins(&R, func.body,"    ary_Alloc(args) << \"-debug\";");
        Ins(&R, func.body,"}");
        Ins(&R, func.body,"if (algo_lib::_db.cmdline.trace != \"\") {");
        Ins(&R, func.body,"    ary_Alloc(args) << \"-trace:\" << algo_lib::_db.cmdline.trace;");
        Ins(&R, func.body,"}");
    }
}

void amc::tfunc_Exec_ToArgv() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &cmdtype = *amc::_db.genctx.p_field->p_arg;
    // True iff the wrapped command struct has a ccmdline record, meaning the target binary is
    // amc-generated and its ReadArgv understands -name:value.  Otherwise fall back to the
    // two-token -name value that any conventional CLI parses.
    bool amc_command = cmdtype.c_ccmdline != NULL;
    amc::FFunc& func = CreateCurFunc(true);
    AddRetval(func, "void", "", "");
    AddProtoArg(func, "algo::StringAry&", "args", "");
    Set(R,"$cmdtypens",ns_Get(cmdtype));
    Ins(&R, func.comment, "Form array from the command line");
    Ins(&R, func.body, "ary_RemoveAll(args);");
    Ins(&R, func.body, "ary_Alloc(args) << $_path;");
    ind_beg(amc::ctype_c_field_curs, field, cmdtype) if (!FldfuncQ(field)) {
        Set(R, "$fldname", name_Get(field));
        if (field.reftype == dmmeta_Reftype_reftype_Tary) {
            Set(R, "$Ftype", name_Get(*field.p_arg));
            Ins(&R, func.body, "ind_beg($cmdtypens::$name_$fldname_curs,value,$_cmd) {");
            if (amc_command) {
                // amc command -- single argument contains key & value
                Ins(&R, func.body,"    cstring *arg = &ary_Alloc(args);");
                Ins(&R, func.body,"    *arg << \"-$fldname:\";");
            } else {
                // non-amc command -- can't use key-value format. 2 arguments needed
                Ins(&R, func.body,"    ary_Alloc(args) << \"-$fldname\";");
                Ins(&R, func.body,"    cstring *arg = &ary_Alloc(args);");
            }
            Set(R, "$Ftype", name_Get(*field.p_arg));
            Ins(&R, func.body,"    $Ftype_Print(value, *arg);");
            Ins(&R, func.body, "}ind_end;");
        } else {
            if (ch_N(field.dflt.value) > 0) {
                Set(R, "$dflt", field.dflt.value);
                if (field.reftype==dmmeta_Reftype_reftype_Regx) {
                    Set(R, "$chkdflt", "$_cmd.$fldname.expr != $dflt");
                } else {
                    Set(R, "$chkdflt", "$_cmd.$fldname != $dflt");
                }
            } else {
                Set(R, "$chkdflt", "true");
            }
            Ins(&R, func.body, "");
            Ins(&R, func.body, "if ($chkdflt) {");
            if (amc_command) {
                // amc command -- single argument contains key & value
                Ins(&R, func.body,"    cstring *arg = &ary_Alloc(args);");
                Ins(&R, func.body,"    *arg << \"-$fldname:\";");
            } else {
                // non-amc command -- can't use key-value format. 2 arguments needed
                Ins(&R, func.body,"    ary_Alloc(args) << \"-$fldname\";");
                Ins(&R, func.body,"    cstring *arg = &ary_Alloc(args);");
            }
            // #AL# this is a hack -- need a field print function here.
            amc::FFunc* field_print = amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Print"));
            bool has_field_print = field_print != NULL;
            has_field_print |= field.reftype == dmmeta_Reftype_reftype_Regx;
            if (has_field_print) {
                Set(R, "$fns", ns_Get(*field.p_ctype));
                Ins(&R, func.body, "    $fns::$fldname_Print($_cmd, *arg);");
            } else {
                Set(R, "$Ftype", name_Get(*field.p_arg));
                Ins(&R, func.body,"    $Ftype_Print($_cmd.$fldname, *arg);");
            }
            Ins(&R, func.body,"}");
        }
    }ind_end;

    amc::GenArgvInherit(R, cmdtype, func);
}

void amc::tfunc_Exec_Execv() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& execv = CreateCurFunc(true);
    AddRetval(execv, "int", "ret", "0");
    Ins(&R, execv.comment, "Replace this process with the child's program; return -1 when the exec fails (algo_lib::ProcExecv)");
    Ins(&R, execv.body,"$name_ToArgv($pararg, $_proc.args);");
    Ins(&R, execv.body,"ret = algo_lib::ProcExecv($_proc);");
}

// -----------------------------------------------------------------------------

void amc::NewFieldExec() {
    ind_beg(amc::_db_field_curs, field, amc::_db) if (field.reftype == dmmeta_Reftype_reftype_Exec) {
        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "path")
                                            , "algo.cstring"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr(DefaultExecPath(field))
                                            , algo::Comment("path for executable")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "cmd")
                                            , field.arg
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("command line for child process")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "proc")
                                            , "algo_lib.FProc"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("child process: redirects, pid, status; algo_lib runs it")));
    }ind_end;
}
