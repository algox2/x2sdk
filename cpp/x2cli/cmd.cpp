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
// Target: x2cli (exe) -- X2 command-line client
// Exceptions: yes
// Source: cpp/x2cli/cmd.cpp
//
// Most verbs are answered in the cluster; x2cli sends the line and prints the
// reply.  A few are answered here.  Which ones is data: an x2db.cmd row's `at` is
// a regx over the proc ids that answer it, and an x2db.cmdat row `x2cli/read` makes
// amc bind x2cli::cmd_read to the verb.  Adding a local verb is a row and a
// handler.  A handler says whether the line, or a rewrite of it, still travels to
// the cluster and whether it started work the connection must answer before the
// prompt returns.

#include "include/algo.h"
#include "include/x2cli.h"
#include "include/gen/x2cmd_gen.h"
#include "include/gen/x2cmd_gen.inl.h"

// `read` -- open a stream on this client's own connection and print what arrives.
// Nothing travels afterwards, but a started read leaves the request outstanding
// until its data ends.
void x2cli::cmd_read(x2cli::Localcmd &local) {
    x2cmd::read cmd;
    x2cli::ReadCmdQ(local.cmdline, cmd);
    local.forward = false;
    if (cmd.help) {
        prlog(x2cmd::read_help);
    } else if (cmd.stop) {
        x2cli::ReadStop(cmd.stream);
    } else {
        local.pending = x2cli::ReadBegin(cmd.stream, cmd.q, cmd.bg, cmd.inc);
    }
}

// `passwd [<user>]` -- set a password.  The password must not travel, so the
// prompt and hashing happen locally and the cluster gets `user -update
// -passhash:<hash>`.  See cpp/x2cli/passwd.cpp for why the hash is what may appear
// in a command line.
void x2cli::cmd_passwd(x2cli::Localcmd &local) {
    x2cmd::passwd cmd;
    algo::StringAry args;
    algo::cstring err;
    x2cli::CmdArgsQ(local.cmdline, "passwd", args);
    if (!x2cmd::passwd_ReadArgv(cmd, args, err)) {
        cmd.help = true;
    }
    if (cmd.help) {
        prlog(x2cmd::passwd_help);
        local.cmdline = "";
    } else {
        x2cli::PasswdRewrite(cmd.user, local.cmdline);
    }
    local.forward = ch_N(local.cmdline) > 0;
}

// Fill ARGS with the words CMDLINE passes to VERB, and return whether the line
// names that verb.  A self-directed prefix (`at x2cli-0-0 passwd alice`) comes off
// before the verb is read.
bool x2cli::CmdArgsQ(algo::strptr cmdline, algo::strptr verb, algo::StringAry &args) {
    algo::StringAry words;
    algo::CmdlineToArgv(cmdline, words);
    int n = ary_N(words);
    int idx = (n >= 2 && ary_qFind(words, 0) == "at" && x2cli::SelfTargetQ(ary_qFind(words, 1))) ? 2 : 0;
    bool ret = idx < n && ary_qFind(words, idx) == verb;
    if (ret) {
        for (int i = idx + 1; i < n; i++) {
            ary_Alloc(args) = ary_qFind(words, i);
        }
    }
    return ret;
}

// Run LOCAL's command line through the handler for its verb, if this client answers
// it.  Return false when no handler is bound, so the caller sends the line as it
// stands.
bool x2cli::LocalCmdDispatch(x2cli::Localcmd &local) {
    algo::StringAry words;
    algo::CmdlineToArgv(local.cmdline, words);
    int n = ary_N(words);
    int idx = (n >= 2 && ary_qFind(words, 0) == "at" && x2cli::SelfTargetQ(ary_qFind(words, 1))) ? 2 : 0;
    x2cli::FCmd *cmd = idx < n ? x2cli::ind_cmd_Find(ary_qFind(words, idx)) : NULL;
    bool ret = cmd != NULL && cmd->step != NULL && x2cli::SelfTargetQ(cmd->at);
    if (ret) {
        step_Call(*cmd, local);
    }
    return ret;
}
