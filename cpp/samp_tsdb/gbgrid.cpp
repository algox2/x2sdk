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
// Source: cpp/samp_tsdb/gbgrid.cpp
//
// -gbgrid: a source of real points, Great Britain's electricity grid.  It
// prints -days of history of grid frequency and generation by fuel, oldest
// first.  Then it prints the new points as they are published, forever.  Run
// it as a text userproc with -out:/public/tsdb/points_in.
// The data comes from Elexon's Insights API, which needs no key.
//   Contains BMRS data (c) Elexon Limited copyright and database right 2026.
// Each dataset has at most one request in flight.  A request asks for a window
// of time no longer than the dataset's span.  While the windows are behind the
// clock, each request follows the last at once.  After that a request goes out
// every poll seconds.  A dataset's points print in time order.  The source
// skips a point at or before the last one printed for its dataset.  On a
// restart the source prints the history again, which the reader drops as late.

#include "include/algo.h"
#include "include/samp_tsdb.h"
#include "include/lib_curl.h"
#include "include/lib_json.h"

// The datasets gbgrid fetches: the name, which picks how an answer is read in
// ReadAnswer; the longest window of one request and the seconds between two
// requests for new points; and the URL, with $from and $to in place of the
// window.
static const struct {
    const char *gbset;
    i64 span;
    i64 poll;
    const char *url;
} gbset_row[] = {
    {"freq", 86400, 15, "https://data.elexon.co.uk/bmrs/api/v1/datasets/FREQ?measurementDateTimeFrom=$from&measurementDateTimeTo=$to&format=json"},
    {"fuel", 604800, 60, "https://data.elexon.co.uk/bmrs/api/v1/datasets/FUELINST?publishDateTimeFrom=$from&publishDateTimeTo=$to&format=json"},
};

// Return the unix second of ISO 8601 time ISO, 0 when it does not read.
static i64 GetUnixSec(strptr iso) {
    algo::UnTime t;
    return algo::UnTime_ReadStrptrMaybe(t, iso) ? t.value / 1000000000 : 0;
}

// Return the series that Elexon fuel type FUEL adds to, or empty for a fuel
// type outside the charts.  Interconnectors (INTFR and the like) add up to the
// import.
static strptr GetFuelSeries(strptr fuel) {
    strptr ret;
    if (fuel == "CCGT" || fuel == "OCGT") {
        ret = "gb.gen.gas";
    } else if (fuel == "NUCLEAR") {
        ret = "gb.gen.nuclear";
    } else if (fuel == "WIND") {
        ret = "gb.gen.wind";
    } else if (fuel == "BIOMASS") {
        ret = "gb.gen.biomass";
    } else if (fuel == "NPSHYD") {
        ret = "gb.gen.hydro";
    } else if (fuel == "PS") {
        ret = "gb.gen.pumped";
    } else if (StartsWithQ(fuel, "INT")) {
        ret = "gb.import";
    }
    return ret;
}

// Return whether decimal VALUE reads as a number above 0.
static bool PositiveQ(strptr value) {
    double v = 0;
    return double_ReadStrptrMaybe(v, value) && v > 0;
}

// Add a point of SERIES at ISO time TIME with decimal VALUE to the answer
// being read.  A point whose time or value is missing or does not read is left
// out.
static void AddAnswerPoint(strptr time, strptr series, strptr value) {
    i64 sec = GetUnixSec(time);
    double v = 0;
    if (sec > 0 && ch_N(series) > 0 && double_ReadStrptrMaybe(v, value)) {
        samp_tsdb::FGbpoint &point = samp_tsdb::gbpoint_Alloc();
        point.key.time = sec;
        point.key.series = series;
        point.value = v;
        vrfy_(samp_tsdb::gbpoint_XrefMaybe(point));
    }
}

// Read the rows of GBSET's answer under ROOT into points.  Elexon writes a
// frequency of 0 for a measurement it lacks, so a frequency must be above 0.
static void ReadAnswer(samp_tsdb::FGbset &gbset, lib_json::FNode *root) {
    lib_json::FNode *data = lib_json::node_GetArray(root, "data");
    if (data) {
        ind_beg(lib_json::node_c_child_curs, row, *data) {
            if (gbset.gbset == "freq" && PositiveQ(strptr_Get(&row, "frequency"))) {
                AddAnswerPoint(strptr_Get(&row, "measurementTime"), "gb.freq", strptr_Get(&row, "frequency"));
            } else if (gbset.gbset == "fuel") {
                AddAnswerPoint(strptr_Get(&row, "startTime"), GetFuelSeries(strptr_Get(&row, "fuelType")), strptr_Get(&row, "generation"));
            }
        }ind_end;
    }
}

// Print the points of GBSET's answer that come after its last printed point,
// as Graphite lines in time order, in log lines of up to about 32 KB.  Then
// move GBSET's last time on.  The points of one series at one time add up, as
// the fuel types of one series do.  The print deletes every point.
static void PrintAnswer(samp_tsdb::FGbset &gbset) {
    cstring out;
    i64 last = gbset.last;
    samp_tsdb::FGbpoint *point = samp_tsdb::bh_gbpoint_First();
    while (point) {
        samp_tsdb::Gbkey key = point->key;
        double sum = 0;
        while (point && point->key == key) {
            sum += point->value;
            samp_tsdb::gbpoint_Delete(*point);
            point = samp_tsdb::bh_gbpoint_First();
        }
        if (key.time > gbset.last) {
            out << key.series << " ";
            algo::double_PrintPrec(sum, out, 3, true, false);
            out << " " << key.time << "\n";
            last = i64_Max(last, key.time);
        }
        if (ch_N(out) > 0 && (ch_N(out) >= 32000 || !point)) {
            prlog(ch_FirstN(out, ch_N(out) - 1));
            ch_RemoveAll(out);
        }
    }
    gbset.last = last;
}

// Read the answer CALL brings for GBSET, print its points, and set the window
// of the next request.  A window that ended more than a poll behind the clock
// is followed by the next window at once.  After that a window starts an hour
// before the last point, since a point is published after its time, and waits
// a poll.  A failed request goes out again after a poll.
static void OnAnswer(samp_tsdb::FGbset &gbset, lib_curl::FCall &call) {
    lib_json::FParser parser;
    bool ok = call.err == "" && call.resp.code == 200;
    if (ok) {
        lib_json::JsonParse(parser, call.resp.body);
        ok = parser.root_node != NULL;
    }
    i64 now = algo::CurrUnTime().value / 1000000000;
    bool behind = gbset.to + gbset.poll < now;
    if (ok) {
        ReadAnswer(gbset, parser.root_node);
        PrintAnswer(gbset);
    } else {
        prerr("samp_tsdb.gbgrid_fail" << Keyval("gbset", gbset.gbset) << Keyval("code", call.resp.code) << Keyval("err", call.err) << Keyval("url", call.req.url));
    }
    gbset.from = !ok ? gbset.from : behind ? gbset.to : i64_Max(gbset.last - 3600, gbset.to - gbset.span);
    gbset.due = ok && behind ? now : now + gbset.poll;
    gbset.to = 0;
    lib_curl::call_Delete(call);
}

// Ask for GBSET's points from its window start to a span later or NOW,
// whichever comes first.  Return at once; OnAnswer reads the answer.
static void SendRequest(samp_tsdb::FGbset &gbset, i64 now) {
    gbset.to = i64_Min(gbset.from + gbset.span, now);
    lib_curl::FCall &call = lib_curl::call_Alloc();
    call.req.url = gbset.url;
    algo::Replace(call.req.url, "$from", samp_tsdb::GetUtcTime(gbset.from));
    algo::Replace(call.req.url, "$to", samp_tsdb::GetUtcTime(gbset.to));
    call.req.total_timeout_sec = 60;
    lib_curl::done_Set2(call, gbset, OnAnswer);
    lib_curl::CurlBegin(call);
}

// Step: send the request of each dataset that is due and has none in flight.
void samp_tsdb::gb_step_Step() {
    i64 now = algo::CurrUnTime().value / 1000000000;
    ind_beg(_db_gbset_curs, gbset, _db) {
        if (gbset.to == 0 && gbset.due <= now) {
            SendRequest(gbset, now);
        }
    }ind_end;
}

// Fetch the grid from the UTC midnight -days before now, and let the main loop
// drive the requests forever.  A midnight start keeps each one-day frequency
// window within one UTC day, so the daily multires bar never closes early.
void samp_tsdb::RunGbgrid() {
    command::samp_tsdb &cmd = _db.cmdline;
    i64 now = algo::CurrUnTime().value / 1000000000;
    for (int i = 0; i < _array_count(gbset_row); i++) {
        samp_tsdb::FGbset &gbset = samp_tsdb::gbset_Alloc();
        gbset.gbset = gbset_row[i].gbset;
        gbset.url = gbset_row[i].url;
        gbset.span = gbset_row[i].span;
        gbset.poll = gbset_row[i].poll;
        gbset.from = (now - i64(cmd.days) * 86400) / 86400 * 86400;
        vrfy_(samp_tsdb::gbset_XrefMaybe(gbset));
    }
    _db.gb_step = true;
    samp_tsdb::MainLoop();
}
