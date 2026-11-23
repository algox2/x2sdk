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
// Source: cpp/lib_cred/token.cpp
//
// A token named by a stem.  credd answers for the stem first, so on a
// workstation the secret is never on disk.  When no daemon holds the name, as
// on a node or a ci runner, the secret comes from the token file
// $HOME/.ssh/<stem>_token that a secret installer writes.  A token file
// comes in two forms.  The current one states CLOUDFLARE_API_TOKEN, with
// CLOUDFLARE_ACCOUNT_ID and CLOUDFLARE_ZONE_ID as the writer knows them, the
// names wrangler reads.  The older one states BEARER and ZONE_ID.  Both are
// read here, so an old file keeps working until its token is next renewed.

#include "include/algo.h"
#include "include/lib_cred.h"

// -----------------------------------------------------------------------------

// Return the path of the file the token named TOKEN is stated in.
tempstr lib_cred::GetTokenPath(algo::strptr token) {
    tempstr ret;
    ret << getenv(algo_lib::dev_envvar_HOME) << "/.ssh/" << token << "_token";
    return ret;
}

// -----------------------------------------------------------------------------

// Return the shell command that sources the file the token named TOKEN is stated
// in.  The command spells the home directory as $HOME, so a printed command reads
// the same for every operator.
tempstr lib_cred::GetTokenSourceCmd(algo::strptr token) {
    tempstr ret;
    ret << "source $HOME/.ssh/" << strptr_ToBash(tempstr() << token << "_token");
    return ret;
}

// -----------------------------------------------------------------------------

// Return the secret of the token named TOKEN: credd's credential of that name
// when a daemon answers for it, and otherwise the token the token file states,
// in either form.  A token neither holds stops the run naming both places.
tempstr lib_cred::GetTokenValue(algo::strptr token) {
    tempstr ret;
    algo::cstring value;
    algo::cstring err;
    if (lib_cred::Fetch("lib_cred", token, value, err)) {
        ret << value;
    } else {
        vrfy(FileQ(lib_cred::GetTokenPath(token)), tempstr()
             <<Keyval("token", token)
             <<Keyval("token_file", lib_cred::GetTokenPath(token))
             <<Keyval("credd", err)
             <<Keyval("comment","neither credd nor a token file holds this token; credd -add it, or install the token file"));
        tempstr script;
        script << lib_cred::GetTokenSourceCmd(token) << " && printf %s \"${CLOUDFLARE_API_TOKEN:-$BEARER}\"";
        ret << SysEval(script, FailokQ(false));
    }
    return ret;
}
