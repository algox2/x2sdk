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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/lib_cred.cpp
//

#include "include/algo.h"
#include "include/atf_unit.h"

#include "include/lib_cred.h"

// -----------------------------------------------------------------------------

// Read tokens and credentials from files under a home directory that holds no
// credd socket, so every read falls through to the file:
// 1. Point HOME at temp/atf_unit/lib_cred; check that GetTokenPath names
//    .ssh/<token>_token under it, and that GetTokenSourceCmd spells $HOME.
// 2. Write a token file of the current form; check that GetTokenValue returns
//    its CLOUDFLARE_API_TOKEN.  Write one of the older form; check that it
//    returns its BEARER.
// 3. Check that EvalVar returns the value a fragment exports, and an empty
//    string for a variable that it does not assign.  Export that variable in
//    this process, and check that EvalVar still returns an empty string.
// 4. Check that FetchFile reads the file, and that with no file it returns
//    false and names lib_cred.nocred.
// 5. Check that GetCurlConfigStr escapes a quote and a backslash.
// 6. Restore HOME.
void atf_unit::unittest_lib_cred_Token() {
    tempstr home(getenv(algo_lib::dev_envvar_HOME));
    tempstr dir(algo::DirFileJoin(algo::GetCurDir(), "temp/atf_unit/lib_cred"));
    algo::CreateDirRecurse(tempstr() << dir << "/.ssh");
    setenv(algo_lib::dev_envvar_HOME, Zeroterm(dir), 1);
    vrfy_(lib_cred::GetTokenPath("one") == tempstr() << dir << "/.ssh/one_token");
    vrfy_(lib_cred::GetTokenSourceCmd("one") == "source $HOME/.ssh/one_token");
    algo::SafeStringToFile("export CLOUDFLARE_API_TOKEN=new-value\nexport CLOUDFLARE_ACCOUNT_ID=acct\n", lib_cred::GetTokenPath("one"));
    vrfy_(lib_cred::GetTokenValue("one") == "new-value");
    algo::SafeStringToFile("BEARER=old-value\nZONE_ID=zone\n", lib_cred::GetTokenPath("two"));
    vrfy_(lib_cred::GetTokenValue("two") == "old-value");
    vrfy_(lib_cred::EvalVar("export A=1\nB='two words'\n", "B") == "two words");
    vrfy_(lib_cred::EvalVar("export A=1\n", "C") == "");
    setenv("C", "from-the-caller", 1);
    vrfy_(lib_cred::EvalVar("export A=1\n", "C") == "");
    unsetenv("C");
    algo::cstring text;
    algo::cstring err;
    vrfy_(lib_cred::FetchFile("atf_unit", "one", lib_cred::GetTokenPath("one"), text, err));
    vrfy_(text == "export CLOUDFLARE_API_TOKEN=new-value\nexport CLOUDFLARE_ACCOUNT_ID=acct\n");
    vrfy_(!lib_cred::FetchFile("atf_unit", "three", lib_cred::GetTokenPath("three"), text, err));
    vrfy_(algo::StartsWithQ(err, "lib_cred.nocred"));
    vrfy_(lib_cred::GetCurlConfigStr("a\"b\\c") == "\"a\\\"b\\\\c\"");
    setenv(algo_lib::dev_envvar_HOME, Zeroterm(home), 1);
}
