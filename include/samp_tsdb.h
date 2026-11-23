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
// Header: include/samp_tsdb.h
//

#include "include/gen/samp_tsdb_gen.h"
#include "include/gen/samp_tsdb_gen.inl.h"

namespace samp_tsdb {
    // Decimal digits of every value the readers keep.
    static const int kDigits = 3;
}

namespace samp_tsdb { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_tsdb/event.cpp
    //

    // Restore one watched series from TEXT, a row of the snapshot.
    void RestoreWatch(strptr text);

    // Read LINE, one line of a record sequenced at SEQ_TIME, and watch its point
    // when -match names the series.  An end mark holds no value and is skipped.
    void WatchLine(strptr line, algo::UnTime seq_time);

    // Read -match for the event reader.
    void InitEvent();

    // -------------------------------------------------------------------
    // cpp/samp_tsdb/gbgrid.cpp
    //

    // Step: send the request of each dataset that is due and has none in flight.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gb_step_Step(); // dmmeta.fstep:samp_tsdb.FDb.gb_step

    // Fetch the grid from the UTC midnight -days before now, and let the main loop
    // drive the requests forever.  A midnight start keeps each one-day frequency
    // window within one UTC day, so the daily multires bar never closes early.
    void RunGbgrid();

    // -------------------------------------------------------------------
    // cpp/samp_tsdb/reader.cpp
    //

    // Write one block of BAR, the one-second bars of SERIES from unix second SEC
    // on, whose values have DIGITS decimal digits, to the reader's output.
    void EmitBlock(strptr series, i64 sec, algo::aryptr<x2::MetricBar> bar, int digits);

    // Read LINE, one line of a record sequenced at SEQ_TIME, as a Graphite point,
    // and return whether it is one.  A point names OUT_SERIES, at most 128
    // characters, since the reader writes the name into every block, snapshot row
    // and alert, and a record too large to write would stop the reader.  Its value
    // is OUT_VALUE, and OUT_FIXED in thousandths (kDigits), below 2^53.  Its unix
    // second is OUT_SEC, and a point with no time takes SEQ_TIME.  A time more than
    // a day past SEQ_TIME is refused, since a point stamped in the far future would
    // close its series to every real point after it, and counting from SEQ_TIME makes
    // a replay refuse the same points.  A daily bar's sum stays within 64 bits while
    // the series spans less than about 2e11 in one day; past that it saturates and
    // the daily mean reads low, toward the day's minimum.  A point whose value is nan
    // is an end mark, and its OUT_VALUE is NaN.  Both readers take their points through
    // here, so they refuse the same lines.
    bool ReadPointMaybe(strptr line, algo::UnTime seq_time, strptr &out_series, double &out_value, i64 &out_fixed, i64 &out_sec);

    // Run as a reader userproc, the bar reader or with -event the event reader:
    // declare the checkpoint's streams, connect, and let MainLoop drive the
    // checkpoint sequence until the userproc is ended.
    void RunRead();

    // -------------------------------------------------------------------
    // cpp/samp_tsdb/samp_tsdb.cpp
    //

    // Return unix second SEC printed in UTC as YYYY-MM-DDTHH:MM:SSZ.  Every time
    // samp_tsdb prints is in UTC, so a reader on any host reads one instant.
    tempstr GetUtcTime(i64 sec);

    // Run the mode the command line names: -gbgrid, or the reader
    // when -in names its input.  A command line that names none exits 1.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:samp_tsdb
}
