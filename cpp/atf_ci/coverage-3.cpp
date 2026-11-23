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
// Target: atf_ci (exe) -- Normalization tests (see citest table)
// Exceptions: yes
// Source: cpp/atf_ci/coverage-3.cpp
//

#include "include/algo.h"
#include "include/atf_ci.h"

// -----------------------------------------------------------------------------

// First citest of the coverage-3 job: build the coverage binaries.
void atf_ci::citest_cov_prep_3() {
    atf_ci::BuildCoverage();
}

// Run the comptests tagged coverage:coverage-3 against the coverage build
// (see RunCompCov for how the suite is cut).
void atf_ci::citest_atf_comp_cov_3() {
    atf_ci::RunCompCov(atfdb_cijob_coverage_3);
}

// Last citest of the coverage-3 job: its line counts, for covfinal.
void atf_ci::citest_cov_gcov_3() {
    atf_ci::RunCovGcov();
}
