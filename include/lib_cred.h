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
// Target: lib_cred (lib) -- Client library: fetch a credential from credd by name
// Exceptions: yes
// Header: include/lib_cred.h
//

#include "include/gen/lib_cred_gen.h"
#include "include/gen/lib_cred_gen.inl.h"

namespace lib_cred { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_cred/lib_cred.cpp
    //

    // Path of the socket the default store's daemon listens on: $HOME/.ssh/credd/credd.sock.
    algo::tempstr SockPath();

    // Bind (SERVE) or connect socket FD to the unix socket at path SOCK, and return
    // what bind or connect returns, errno set on -1.  A path too long for a socket
    // address goes through a descriptor of its directory, as /proc/self/fd/<fd>/<name>,
    // so a socket deep in a tree (a test's home beneath a task's sandbox) works too;
    // ENAMETOOLONG when even that does not fit, or on a platform without O_PATH and
    // /proc (Darwin).  The daemon and its clients both call it, so they reach one
    // socket file whatever its path's length.
    int BindOrConnect(int fd, algo::strptr sock, bool serve);

    // Connect to unix socket SOCK, send LINE and a newline, and read one reply line into
    // OUT_REPLY.  Return false, with OUT_ERR saying why, when nothing listens, the path is
    // too long even for BindOrConnect, or the daemon sends no newline within two seconds.
    // The socket closes before return either way.
    bool Request(algo::strptr sock, algo::strptr line, algo::cstring &out_reply, algo::cstring &out_err);

    // Ask the daemon on SOCK for its status into OUT.  CLIENT names the asking program for
    // the daemon's log.  True when a daemon answers, whatever it said.
    // A daemon outlives rebuilds of its tools, and one with an older status tuple answers
    // with a tuple this binary cannot read.  That still counts as answering: OUT.build
    // reads `unreadable`, so a caller reports an old daemon, not a missing one.
    bool ProbeFrom(algo::strptr sock, algo::strptr client, lib_cred::Status &out);

    // Ask the daemon of this login's own store for its status; see ProbeFrom.
    bool Probe(algo::strptr client, lib_cred::Status &out);

    // Fetch the secret of credential NAME from the daemon on SOCK into OUT_VALUE, naming
    // the caller CLIENT in the daemon's log.  Return false, with OUT_ERR saying why, when no
    // daemon answers or it refuses: an unknown name, or a secret it cannot open.
    bool FetchFrom(algo::strptr sock, algo::strptr client, algo::strptr name, algo::cstring &out_value, algo::cstring &out_err);

    // Fetch the secret of credential NAME from the default store's daemon; see FetchFrom.
    // This is the call a consumer makes.
    bool Fetch(algo::strptr client, algo::strptr name, algo::cstring &out_value, algo::cstring &out_err);

    // Run CMD in bash with INPUT on its standard input and return its standard output.
    // OUT_STATUS receives the exit code, or -1 when INPUT did not reach the process whole.
    // A secret on a command line sits in the process table, readable by any user, and in
    // every log line printing the command; the child's standard input is its own.  So a
    // caller puts the secret in INPUT and CMD reads it from there (curl -K - takes a
    // header from stdin, a shell takes eval "$(cat)").  INPUT is written whole before the
    // output is read, so it must fit in a pipe.
    algo::tempstr SysEvalStdin(algo::strptr cmd, algo::strptr input, int &out_status);

    // Return VALUE as a quoted curl config string, with quotes and backslashes escaped so
    // the secret reaches curl as written.  The caller writes the config line around it and
    // passes it to SysEvalStdin.
    algo::tempstr GetCurlConfigStr(algo::strptr value);

    // Return the value the shell fragment TEXT assigns to the variable VAR, or an
    // empty string when TEXT assigns it nothing.  TEXT is a credential's text, the
    // lines a token file holds for a shell to source, such as
    // `export AWS_ACCESS_KEY_ID=...`.
    //
    // bash reads the fragment, so every quoting a writer chose reads back the way
    // the writer meant it, and the fragment travels on bash's standard input.  bash
    // starts with VAR unset, so a value the caller's environment exports never
    // stands in for one the fragment lacks.
    algo::tempstr EvalVar(algo::strptr text, algo::strptr var);

    // Read the text of credential NAME for program CLIENT into OUT_TEXT: credd's secret of
    // that name when a daemon holds one, else the content of file FNAME.  Return false, with
    // OUT_ERR naming both places, when neither holds it.
    // A credential read from a file under ~/.ssh holds that file's content as its secret,
    // which is what credd -add:% makes of a token file.  So a tool reads one text from
    // either place and parses it one way, and a person moves a token into credd with
    // credd -add:<name> -src:@<file> and removes the file.  A file stays the answer on a
    // host with no person, where nobody starts a daemon.
    bool FetchFile(algo::strptr client, algo::strptr name, algo::strptr fname, algo::cstring &out_text, algo::cstring &out_err);

    // -------------------------------------------------------------------
    // cpp/lib_cred/token.cpp
    //

    // Return the path of the file the token named TOKEN is stated in.
    tempstr GetTokenPath(algo::strptr token);

    // Return the shell command that sources the file the token named TOKEN is stated
    // in.  The command spells the home directory as $HOME, so a printed command reads
    // the same for every operator.
    tempstr GetTokenSourceCmd(algo::strptr token);

    // Return the secret of the token named TOKEN: credd's credential of that name
    // when a daemon answers for it, and otherwise the token the token file states,
    // in either form.  A token neither holds stops the run naming both places.
    tempstr GetTokenValue(algo::strptr token);
}
