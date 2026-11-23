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
// Source: cpp/samp_tsdb/event.cpp
//
// The event reader, -in with -event: runs an alert rule over each series that
// -match names.  The rule fires once a series has stood below -line for -hold
// seconds.  It writes a start record when the rule fires and an end
// record at the first point back, each an x2.KeyedMsg keyed by the series, and
// with each start a bar valued the alerts of that UTC day so far.

#include "include/algo.h"
#include "include/samp_tsdb.h"
#include "include/lib_ams.h"
#include "include/lib_prot.h"
#include "include/lib_x2cli.h"
#include "include/lib_x2prot.h"

// Write an alert record of WATCH, a start or an end as STATE says, for the
// point at unix second SEC.  An end names SEC, the first point back.  A start
// whose point is within a minute of now, a live one, also goes to the -pager
// file.  A failed append is logged.
static void EmitEvent(samp_tsdb::FWatch &watch, strptr state, i64 sec) {
    samp_tsdb::FDb &db = samp_tsdb::_db;
    samp_tsdb::Event row;
    row.series = watch.series;
    row.state = state;
    row.start = samp_tsdb::GetUtcTime(watch.start_sec);
    bool start = state == "start";
    row.end = start ? tempstr() : samp_tsdb::GetUtcTime(sec);
    lib_x2prot::MetricValue_Print(watch.peak, samp_tsdb::kDigits, row.peak);
    row.tpeak = samp_tsdb::GetUtcTime(watch.tpeak_sec);
    tempstr text;
    text << row;
    ary_RemoveAll(db.msgbuf);
    x2::KeyedMsg *rec = x2::AllocKeyedRecord(ary_GetAlloc(db.msgbuf), algo::UnTime(), x2::KeyedFlags(), watch.series, text);
    lib_x2cli::CkptEmit(db.c_out, &Castbase(*rec));
    bool live = algo::CurrUnTime().value / 1000000000 - sec < 60;
    if (start && live && ch_N(db.cmdline.pager) > 0
        && !algo::StringToFile(tempstr() << text << eol, db.cmdline.pager, algo::FileFlags(algo_FileFlags_append), false)) {
        prerr("samp_tsdb.pager_fail" << Keyval("pager", db.cmdline.pager) << Keyval("series", watch.series));
    }
}

// Count WATCH's alert, which fires now, and write a bar of the series at the
// alert's start valued the alerts of its UTC day so far, a count of 0 digits.
// The bar covers no second, so a coarser bar ends at the day's count.
static void EmitCount(samp_tsdb::FWatch &watch) {
    i64 day = watch.start_sec / 86400;
    watch.nday = day == watch.day ? watch.nday + 1 : 1;
    watch.day = day;
    watch.nfire++;
    lib_ams::MetricSet(*watch.c_alerts, watch.nfire);
    i64 value = i64(watch.nday);
    x2::MetricBar bar(value, value, value, 0, 0, 1);
    samp_tsdb::EmitBlock(watch.series, watch.start_sec, algo::aryptr<x2::MetricBar>(&bar, 1), 0);
}

// Hook WATCH, a watched series just made or restored, to its gauge, made if
// absent, and publish it.  A restore makes the series again, and gauges stay.
static void WatchGauge(samp_tsdb::FWatch &watch) {
    tempstr name;
    name << "alerts." << watch.series;
    lib_ams::FMetric *metric = lib_ams::ind_metric_Find(tempstr() << lib_ams::MetricOwner() << "." << name);
    watch.c_alerts = metric ? metric : &lib_ams::MetricDef(name, x2_MetricType_gauge, x2_Unit_);
    lib_ams::MetricSet(*watch.c_alerts, watch.nfire);
}

// Take the point VALUE at second SEC into WATCH, with PEAK, the value in
// thousandths, so a snapshot's text restores the peak exactly.  The first
// point past the rule's line opens an alert, and a point farther past moves
// its peak.  The alert fires, with a start record, at the first point the
// rule has held for -hold seconds.  The first point back closes the alert,
// with an end record when it fired.  A point earlier than the last one read is dropped and
// counted, so a source that prints its history again leaves the alerts as
// they were.
static void WatchPoint(samp_tsdb::FWatch &watch, double value, i64 peak, i64 sec) {
    bool late = sec < watch.last_sec;
    bool past = !late && value < samp_tsdb::_db.cmdline.line;
    bool begin = past && !watch.open;
    bool finish = !late && !past && watch.open;
    if (begin || (past && peak < watch.peak)) {
        watch.peak = peak;
        watch.tpeak_sec = sec;
    }
    if (begin) {
        watch.start_sec = sec;
        watch.fired = false;
    }
    bool fire = past && !watch.fired && sec - watch.start_sec >= samp_tsdb::_db.cmdline.hold;
    if (late) {
        samp_tsdb::_db.trace.n_late++;
    } else {
        watch.open = past;
        watch.last_sec = sec;
    }
    if (fire) {
        watch.fired = true;
        EmitCount(watch);
        EmitEvent(watch, "start", sec);
    }
    if (finish && watch.fired) {
        EmitEvent(watch, "end", sec);
        watch.fired = false;
    }
}

// Restore one watched series from TEXT, a row of the snapshot.
void samp_tsdb::RestoreWatch(strptr text) {
    Watch row;
    if (Watch_ReadStrptrMaybe(row, text)) {
        FWatch &watch = watch_Alloc();
        watch_CopyIn(watch, row);
        vrfy_(watch_XrefMaybe(watch));
        WatchGauge(watch);
    }
}

// Read LINE, one line of a record sequenced at SEQ_TIME, and watch its point
// when -match names the series.  An end mark holds no value and is skipped.
void samp_tsdb::WatchLine(strptr line, algo::UnTime seq_time) {
    strptr name;
    double value = 0;
    i64 sec = 0;
    i64 peak = 0;
    bool point = ReadPointMaybe(line, seq_time, name, value, peak, sec) && !isnan(value);
    if (point && algo_lib::Regx_Match(_db.regx_match, name)) {
        FWatch &watch = ind_watch_GetOrCreate(name);
        if (!watch.c_alerts) {
            WatchGauge(watch);
        }
        WatchPoint(watch, value, peak, sec);
    }
}

// Read -match for the event reader.
void samp_tsdb::InitEvent() {
    algo_lib::Regx_ReadSql(_db.regx_match, _db.cmdline.match, true);
}
