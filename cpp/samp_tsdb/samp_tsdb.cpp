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
// Target: samp_tsdb (exe) -- Sample time-series database: text points into one-second bars and multires rollups
// Exceptions: yes
// Source: cpp/samp_tsdb/samp_tsdb.cpp
//
// samp_tsdb: a time-series database built from X2 streams and indexes.  The
// modes are in reader.cpp (-in), event.cpp (-event) and gbgrid.cpp (-gbgrid).

#include "include/algo.h"
#include "include/samp_tsdb.h"

// Return unix second SEC printed in UTC as YYYY-MM-DDTHH:MM:SSZ.  Every time
// samp_tsdb prints is in UTC, so a reader on any host reads one instant.
tempstr samp_tsdb::GetUtcTime(i64 sec) {
    tempstr ret;
    algo::TimeStruct_Print(algo::GetGMTimeStruct(algo::UnTime(sec * 1000000000)), ret, "%Y-%m-%dT%TZ");
    return ret;
}

// Run the mode the command line names: -gbgrid, or the reader
// when -in names its input.  A command line that names none exits 1.
void samp_tsdb::Main() {
    command::samp_tsdb &cmd = _db.cmdline;
    if (cmd.gbgrid) {
        RunGbgrid();
    } else if (ch_N(cmd.in) > 0) {
        RunRead();
    } else {
        prerr("samp_tsdb.no_mode" << Keyval("comment", "name a mode: -gbgrid, or -in to read"));
        algo_lib::_db.exit_code = 1;
    }
}
