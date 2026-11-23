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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Source: cpp/lib_x2cli/cred.cpp
//
// A client names the principal it wants to be (-user) and this file finds the
// credential that proves it, so no tool is handed a secret on its command line.  A
// cluster started locally has an instance directory with a token per configured
// principal (instance.cpp).  A cluster reached over the network takes the token from
// the user's store, ~/.x2/token.ssim, whose rows carry the cluster of issue, or from
// credd, which holds it unlocked in memory under the name x2.<cluster>.<principal>.

#include "include/algo.h"
#include "include/lib_x2cli.h"
#include "include/lib_cred.h"

// Hand this library the credential selection a tool was invoked with: the principal
// USER names, or root when ROOT is set and USER is empty, an explicit TOKEN, and
// DFLT_USER, the principal when none of USER, ROOT, TOKEN or an exported X2TOKEN
// names one (empty for a tool that stays anon).  Call once, before BeginConnect; the
// token resolves when a gateway answers that announces the intended cluster (IntendedEnv).
// The -r shorthand lives here so every tool means the same by it.  An explicit -user
// wins over -r.  ResolveToken reads X2TOKEN only when no principal was named, and
// this one place decides whether the fallback applies.
void lib_x2cli::SetCred(algo::strptr user, bool root, algo::strptr token, algo::strptr dflt_user DFLTVAL("")) {
    bool named = ch_N(user) > 0 || root || ch_N(token) > 0 || getenv(algo_lib::dev_envvar_X2TOKEN) != NULL;
    algo::strptr principal = user;
    if (root && !ch_N(user)) {
        principal = "root";
    } else if (!named) {
        principal = dflt_user;
    }
    _db.cmdline.user  = principal;
    _db.cmdline.token = token;
}

// Fill OUT_TOKEN with the token the local instance holds for USER on the cluster
// named ENV, or leave it empty when there is no local instance, it is a different
// cluster, or it holds no token for that principal.  The call loads the instance's
// port vars and tokens afresh, and takes the token only when the instance's x2env
// equals ENV, because a host that deployed several environments holds tokens of the
// last one alone and the others would refuse them as bad_credentials.
static void TokenFromInstance(algo::strptr user, algo::strptr env, algo::cstring &out_token) {
    lib_x2cli::ReloadLocalVar(true);
    lib_x2cli::FVar *var_token = lib_x2cli::ind_var_Find(tempstr() << "x2token_" << user);
    lib_x2cli::FVar *var_env = lib_x2cli::ind_var_Find("x2env");
    if (var_token && var_env && var_env->value != "" && var_env->value == env) {
        out_token = var_token->value;
    }
}

// Fill OUT_TOKEN with the token the user's own store holds for USER on the cluster
// named ENV, or leave it empty when the file is absent or holds no row for that pair.
// The rows are x2db.token tuples read as generic tuples, because lib_x2cli does not
// carry the cluster schema.
static void TokenFromHome(algo::strptr user, algo::strptr env, algo::cstring &out_token) {
    char *home = getenv(algo_lib::dev_envvar_HOME);
    if (home != NULL) {
        ind_beg(algo::FileLine_curs, line, algo::DirFileJoin(home, ".x2/token.ssim")) {
            algo::Tuple tuple;
            if (algo::Tuple_ReadStrptrMaybe(tuple, line) && tuple.head.value == "x2db.token") {
                bool match = algo::attr_GetString(tuple, "user") == user
                    && algo::attr_GetString(tuple, "env") == env;
                if (match) {
                    out_token = algo::attr_GetString(tuple, "token");
                }
            }
        }ind_end;
    }
}

// Return the name under which credd holds the token of principal USER on the cluster
// named ENV: x2.<env>.<user>.
algo::tempstr lib_x2cli::GetCredName(algo::strptr user, algo::strptr env) {
    return algo::tempstr() << "x2." << env << "." << user;
}

// Fill OUT_TOKEN with the token credd holds for USER on the cluster named ENV
// (GetCredName), or leave it empty when no daemon answers or it holds no such name.
// A service that keeps its token in credd asks for it each time it starts a client,
// so the token reaches no command line, environment or file.  With no cluster named
// there is no name to ask for.
static void TokenFromCredd(algo::strptr user, algo::strptr env, algo::cstring &out_token) {
    algo::cstring value;
    algo::cstring err;
    if (ch_N(env) > 0 && lib_cred::Fetch("lib_x2cli", lib_x2cli::GetCredName(user, env), value, err)) {
        out_token = value;
    } else if (ch_N(env) > 0) {
        verblog("lib_x2cli.credd_token" << Keyval("user", user) << Keyval("env", env) << Keyval("err", err));
    }
}

// Return the cluster this client means to reach, named before any gateway answers: the
// -env the tool passed (cmdline.env), else $X2ENV, else the local instance's x2env when the
// gateways came from the instance's port vars or name one of its gateways by address.  $X2ENV
// reaches every tool, the ones with no -env flag included, and only the operator sets it: a tool
// that dials by address passes -env to the client it runs (dev.badline x2env_set).
// A gateway named by an address the instance does not list belongs to no known cluster, so
// the return is empty there, and a stored token is then sent nowhere.  The peer's announced
// cluster name only confirms this one, since whoever answers the dial chooses that name.
algo::tempstr lib_x2cli::IntendedEnv() {
    algo::tempstr ret;
    const char *envvar = getenv(algo_lib::dev_envvar_X2ENV);
    if (ch_N(lib_x2cli::_db.cmdline.env) > 0) {
        ret << lib_x2cli::_db.cmdline.env;
    } else if (envvar != NULL && *envvar != 0) {
        ret << envvar;
    } else if (!lib_x2cli::_db.addr_dial) {
        lib_x2cli::ReloadLocalVar(true);
        lib_x2cli::FVar *var_env = lib_x2cli::ind_var_Find("x2env");
        ret << (var_env ? strptr(var_env->value) : strptr());
    }
    return ret;
}

// Fill OUT_TOKEN with the credential this client presents, given the principal USER
// it was asked to be and the cluster ENV it talks to, or leave it empty to
// authenticate as nobody in particular.  ENV is the cluster the operator meant
// (IntendedEnv), and selects among the tokens a user's store may hold.
// A caller that named USER gets a lookup by principal alone, in the local instance,
// then the user's store, then credd (GetCredName): $X2TOKEN would
// authenticate a -user:alice run as the root token a shell holds.  $X2TOKEN applies
// only when no principal was named; CI uses it to pass a credential.
void lib_x2cli::ResolveToken(algo::strptr user, algo::strptr env, algo::cstring &out_token) {
    out_token = "";
    if (ch_N(user)) {
        TokenFromInstance(user, env, out_token);
        if (!ch_N(out_token)) {
            TokenFromHome(user, env, out_token);
        }
        if (!ch_N(out_token)) {
            TokenFromCredd(user, env, out_token);
        }
    } else {
        char *envtok = getenv(algo_lib::dev_envvar_X2TOKEN);
        if (envtok != NULL) {
            out_token = envtok;
        }
    }
}
