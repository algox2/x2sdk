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

void amc::tfunc_Exec_Init() {
}

void amc::tfunc_Exec_Uninit() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& uninit = amc::CreateCurFunc();
    Ins(&R, uninit.body, "$name_Kill($pararg); // kill child, ensure forward progress");
}

void amc::tfunc_Exec_Wait() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& wait = amc::CreateCurFunc();
    Ins(&R, wait.ret  , "void",false);
    Ins(&R, wait.proto, "$name_Wait($Parent)",false);
    // close the stdin pipe first so the child sees EOF and can exit
    Ins(&R, wait.body, "algo_lib::Close($_to_stdin);");
    Ins(&R, wait.body, "if ($_pid > 0) {");
    Ins(&R, wait.body, "    int wait_flags = 0;");
    Ins(&R, wait.body, "    int wait_status = 0;");
    Ins(&R, wait.body, "    int rc = -1;");
    Ins(&R, wait.body, "    do {");
    Ins(&R, wait.body, "        // really wait for subprocess to exit");
    Ins(&R, wait.body, "        rc = waitpid($_pid,&wait_status,wait_flags);");
    Ins(&R, wait.body, "    } while (rc==-1 && errno==EINTR);");
    Ins(&R, wait.body, "    if (rc == $_pid) {");
    Ins(&R, wait.body, "        $_status = wait_status;");
    Ins(&R, wait.body, "        $_pid = 0;");
    Ins(&R, wait.body, "    }");
    Ins(&R, wait.body, "}");
    // close the read ends; caller must drain them before _Wait to avoid deadlock
    Ins(&R, wait.body, "algo_lib::Close($_from_stdout);");
    Ins(&R, wait.body, "algo_lib::Close($_from_stderr);");
}


void amc::tfunc_Exec_Kill() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& kill = amc::CreateCurFunc();
    Ins(&R, kill.ret  , "void",false);
    Ins(&R, kill.proto, "$name_Kill($Parent)",false);
    Ins(&R, kill.body, "if ($_pid > 0) {");
    Ins(&R, kill.body, "    if ($_reaper) {");
    Ins(&R, kill.body, "        (void)algo_lib::ReaperSignal($_pid, 9, true); // the init kills every descendant");
    Ins(&R, kill.body, "    } else {");
    Ins(&R, kill.body, "        kill($_pgroup ? -$_pid : $_pid,9); // pgroup child dies as a whole group");
    Ins(&R, kill.body, "    }");
    Ins(&R, kill.body, "    $name_Wait($pararg);");
    Ins(&R, kill.body, "}");
}

void amc::tfunc_Exec_Start() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    (void)field;

    amc::FFunc& start = amc::CreateCurFunc();
    Ins(&R, start.comment, "If subprocess already running, do nothing. Otherwise, start it");
    Ins(&R, start.ret  , "int",false);
    Ins(&R, start.proto, "$name_Start($Parent)",false);
    Ins(&R, start.body, "int retval = 0;");
    Ins(&R, start.body, "if ($_pid == 0) {");
    Ins(&R, start.body, "    verblog($name_ToCmdline($pararg)); // maybe print command");
    Ins(&R, start.body, "#ifdef WIN32");
    Ins(&R, start.body, "    algo_lib::ResolveExecFname($_path);");
    Ins(&R, start.body, "    tempstr cmdline($name_ToCmdline($pararg));");
    Ins(&R, start.body, "    $_pid = dospawn(Zeroterm($_path),Zeroterm(cmdline),$_timeout,$_fstdin,$_fstdout,$_fstderr);");
    Ins(&R, start.body, "#else");
    // The parent builds the whole child -- argv, descriptors, group, limits -- in an
    // algo_lib::Spawn, and SpawnStart makes a child that runs it in the parent's memory,
    // so the child copies no page of the parent's heap.  A reaper command keeps a fork:
    // its child becomes the incarnation's relay, which never execs, and the command it
    // forks below itself runs the same description through SpawnExec.
    Ins(&R, start.body, "    algo_lib::Spawn spawn;");
    Ins(&R, start.body, "    spawn.path = $_path;");
    Ins(&R, start.body, "    $name_ToArgv($pararg, spawn.args);");
    Ins(&R, start.body, "    spawn.pgid = $_pgroup && !$_reaper ? 0 : -1; // own process group: a kill by the child's pid alone would orphan its descendants alive");
    Ins(&R, start.body, "    spawn.timeout = $_timeout;");
    Ins(&R, start.body, "    spawn.memlimitmb = $_memlimitmb;");
    Ins(&R, start.body, "    spawn.coreaffinity = $_coreaffinity;");
    // stdout is redirected before stderr, so fstderr=">&1" merges stderr into the stdout pipe
    Ins(&R, start.body, "    (void)algo_lib::SpawnRedirect(spawn, $_fstdin, 0, $_to_stdin);");
    Ins(&R, start.body, "    (void)algo_lib::SpawnRedirect(spawn, $_fstdout, 1, $_from_stdout);");
    Ins(&R, start.body, "    (void)algo_lib::SpawnRedirect(spawn, $_fstderr, 2, $_from_stderr);");
    // a reaper child reports the pid of the command it forks below itself on this pipe
    Ins(&R, start.body, "    int report_pipe[2] = {-1,-1}; // [0]=command pid (read), [1]=command (write)");
    Ins(&R, start.body, "    if ($_reaper && pipe(report_pipe) != 0) {");
    Ins(&R, start.body, "        report_pipe[0] = -1; // no report: the command pid reads as the relay's");
    Ins(&R, start.body, "        report_pipe[1] = -1;");
    Ins(&R, start.body, "    }");
    Ins(&R, start.body, "    if ($_reaper) {");
    Ins(&R, start.body, "        algo_lib::SpawnPrep(spawn);");
    Ins(&R, start.body, "        $_pid = spawn.err == 0 ? algo_lib::ForkChild() : -1;");
    Ins(&R, start.body, "        if ($_pid == 0) {");
    Ins(&R, start.body, "            algo_lib::DieWithParent();");
    Ins(&R, start.body, "            if ($_pgroup) {");
    Ins(&R, start.body, "                (void)setpgid(0, 0);");
    Ins(&R, start.body, "            }");
    Ins(&R, start.body, "            // the child becomes the relay of the incarnation, which forks its init; only the command returns");
    Ins(&R, start.body, "            if (report_pipe[0] >= 0) (void)close(report_pipe[0]);");
    Ins(&R, start.body, "            algo_lib::ReaperFork(report_pipe[1]);");
    Ins(&R, start.body, "            int err = algo_lib::SpawnExec(spawn);");
    Ins(&R, start.body, "            prerr(\"$ns.$name_execv\"");
    Ins(&R, start.body, "                  <<Keyval(\"errno\",err)");
    Ins(&R, start.body, "                  <<Keyval(\"errstr\",strerror(err))");
    Ins(&R, start.body, "                  <<Keyval(\"comment\",\"Execv failed\"));");
    Ins(&R, start.body, "            _exit(127); // if failed to start, exit anyway");
    Ins(&R, start.body, "        } else if ($_pid == -1 && spawn.err == 0) {");
    Ins(&R, start.body, "            spawn.err = errno; // failed to fork");
    Ins(&R, start.body, "        } else if ($_pid > 0 && $_pgroup) {");
    Ins(&R, start.body, "            // mirror the relay's setpgid: the group must exist the moment the fork");
    Ins(&R, start.body, "            // returns, or a group kill racing the relay's first quantum finds no group.");
    Ins(&R, start.body, "            // EACCES -- the relay's own setpgid won -- is the benign side of the race.");
    Ins(&R, start.body, "            (void)setpgid($_pid, $_pid);");
    Ins(&R, start.body, "        }");
    Ins(&R, start.body, "        algo_lib::SpawnCloseFd(spawn);");
    Ins(&R, start.body, "    } else {");
    // SpawnStart returns once the child has exec'd, so its process group already exists
    Ins(&R, start.body, "        $_pid = algo_lib::SpawnStart(spawn);");
    Ins(&R, start.body, "    }");
    Ins(&R, start.body, "    if (spawn.err != 0) { // the child failed to start or to exec");
    Ins(&R, start.body, "        prerr(\"$ns.$name_execv\"");
    Ins(&R, start.body, "              <<Keyval(\"errno\",spawn.err)");
    Ins(&R, start.body, "              <<Keyval(\"errstr\",strerror(spawn.err))");
    Ins(&R, start.body, "              <<Keyval(\"comment\",\"Execv failed\"));");
    Ins(&R, start.body, "    }");
    Ins(&R, start.body, "    if ($_pid == -1) {");
    Ins(&R, start.body, "        retval = spawn.err; // no child was made");
    Ins(&R, start.body, "    }");
    // Parent: learn the command's pid.  The command writes it once it has reset its signal
    // dispositions, so a signal sent after the read reaches it.  EOF means no command reported:
    // the namespaces were refused, or the init or the command died before the write.
    Ins(&R, start.body, "    $_cmdpid = $_pid > 0 ? algo_lib::GetChildHostPid($_pid) : $_pid; // published pids are host pids");
    Ins(&R, start.body, "    if (report_pipe[1] >= 0) (void)close(report_pipe[1]);");
    Ins(&R, start.body, "    if (report_pipe[0] >= 0) {");
    Ins(&R, start.body, "        i32 cmdpid = 0;");
    Ins(&R, start.body, "        ssize_t nread = -1;");
    Ins(&R, start.body, "        do {");
    Ins(&R, start.body, "            nread = $_pid > 0 ? read(report_pipe[0], &cmdpid, sizeof(cmdpid)) : 0;");
    Ins(&R, start.body, "        } while (nread == -1 && errno == EINTR);");
    Ins(&R, start.body, "        $_cmdpid = nread == ssize_t(sizeof(cmdpid)) ? cmdpid : 0;");
    Ins(&R, start.body, "        (void)close(report_pipe[0]);");
    Ins(&R, start.body, "    }");
    Ins(&R, start.body, "#endif");
    Ins(&R, start.body, "}");
    Ins(&R, start.body, "$_status = $_pid > 0 ? 0 : -1; // if didn't start, set error status");
    Ins(&R, start.body , "return retval;");
}

void amc::tfunc_Exec_Exec() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& exec = amc::CreateCurFunc();
    Ins(&R, exec.comment, "Execute subprocess and return its wait() status; decode with algo::WaitStatusToExitCode");
    Ins(&R, exec.ret  , "int",false);
    Ins(&R, exec.proto, "$name_Exec($Parent)",false);
    Ins(&R, exec.body, "$name_Start($pararg);");
    Ins(&R, exec.body, "$name_Wait($pararg);");
    Ins(&R, exec.body, "return $_status;");
}

void amc::tfunc_Exec_ExecX() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& exec = amc::CreateCurFunc();
    Ins(&R, exec.comment, "Execute subprocess; throw human-readable exception on error");
    Ins(&R, exec.ret  , "void",false);
    Ins(&R, exec.proto, "$name_ExecX($Parent)",false);
    Ins(&R, exec.body, "int rc = $name_Exec($pararg);");
    Ins(&R, exec.body, "vrfy(rc==0, tempstr() << \"algo_lib.exec\" << Keyval(\"cmd\",$name_ToCmdline($pararg))"
        "\n    << Keyval(\"comment\",algo::DescribeWaitStatus($_status)));");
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
    Ins(&R, tocmdline.ret  , "algo::tempstr",false);
    Ins(&R, tocmdline.proto, "$name_ToCmdline($Parent)",false);
    Ins(&R, tocmdline.body, "algo::tempstr retval;");
    Ins(&R, tocmdline.body, "retval << $_path << \" \";");
    Ins(&R, tocmdline.body, "command::$cmdname_PrintArgv($_cmd,retval);");
    // Show only file redirects; "|" (pipe) and "<&N"/">&N" (fd dup) are internal plumbing.
    Ins(&R, tocmdline.body, "if (algo_lib::RedirectFileQ($_fstdin)) {");
    Ins(&R, tocmdline.body, "    retval << \" \" << $_fstdin;");
    Ins(&R, tocmdline.body, "}");
    Ins(&R, tocmdline.body, "if (algo_lib::RedirectFileQ($_fstdout)) {");
    Ins(&R, tocmdline.body, "    retval << \" \" << $_fstdout;");
    Ins(&R, tocmdline.body, "}");
    Ins(&R, tocmdline.body, "if (algo_lib::RedirectFileQ($_fstderr)) {");
    Ins(&R, tocmdline.body, "    retval << \" 2\" << $_fstderr;");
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
    // form args array
    amc::FFunc& execv = CreateCurFunc(true);
    algo_lib::Replscope &R = amc::_db.genctx.R;
    AddRetval(execv, "int", "ret", "0");
    Ins(&R, execv.comment, "Call execv with specified parameters");
    Ins(&R, execv.body,"algo::StringAry args;");
    Ins(&R, execv.body,"$name_ToArgv($pararg, args);");
    // form argv
    Ins(&R, execv.body,"char **argv = (char**)alloca((ary_N(args)+1)*sizeof(*argv));");
    Ins(&R, execv.body,"ind_beg(algo::StringAry_ary_curs,arg,args) {");
    Ins(&R, execv.body,"    argv[ind_curs(arg).index] = Zeroterm(arg);");
    Ins(&R, execv.body,"}ind_end;");
    Ins(&R, execv.body,"argv[ary_N(args)] = NULL;");

    Ins(&R, execv.body,"// if $_path is relative, search for it in PATH");
    Ins(&R, execv.body,"algo_lib::ResolveExecFname($_path);");
    Ins(&R, execv.body,"ret = execv(Zeroterm($_path),argv);");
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

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "fstdin")
                                            , "algo.cstring"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("redirect for stdin")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "fstdout")
                                            , "algo.cstring"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("redirect for stdout")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "fstderr")
                                            , "algo.cstring"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("redirect for stderr")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "to_stdin")
                                            , "algo.Fildes"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("write end of stdin pipe when fstdin==\"|\"; closed by _Wait")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "from_stdout")
                                            , "algo.Fildes"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("read end of stdout pipe when fstdout==\"|\"; closed by _Wait")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "from_stderr")
                                            , "algo.Fildes"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("read end of stderr pipe when fstderr==\"|\"; closed by _Wait")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "pid")
                                            , "pid_t"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("pid of running child process")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "timeout")
                                            , "i32"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr("0")
                                            , algo::Comment("optional timeout for child process")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "memlimitmb")
                                            , "u32"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr("0")
                                            , algo::Comment("optional child memory ceiling MB (10^6): RLIMIT_DATA before exec; 0 = leave inherited")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "coreaffinity")
                                            , "algo.I32RangeAry"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("optional CPUs the child may run on, set before exec; empty = leave inherited")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "status")
                                            , "i32"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("last exit status of child process")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "pgroup")
                                            , "bool"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("run child in its own process group; _Kill targets the group")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "reaper")
                                            , "bool"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr()
                                            , algo::Comment("run child under an init that kills every descendant with it")));

        Field_AddChild(field, dmmeta::Field(SubfieldName(field, "cmdpid")
                                            , "i32"
                                            , dmmeta_Reftype_reftype_Val
                                            , algo::CppExpr("0")
                                            , algo::Comment("host pid of the command: the init's child with reaper, else the child")));
    }ind_end;
}
