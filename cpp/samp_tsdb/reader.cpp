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
// Source: cpp/samp_tsdb/reader.cpp
//
// The reader: a native-api userproc that turns Graphite points,
// "<series> <value> [<unix seconds>]", into one-second bars, which the multires
// indexes over its output roll up.  With -event it runs an alert rule instead
// (event.cpp).  A value is stored to 3 decimal digits, as round(v * 1000),
// and every block says its digits.
// Every output record is a function of the input in stream order: bars close by
// their series' points, runs go out by the rules of AddPoint and CloseTo, and a
// checkpoint falls every -ckpt_every input positions.  So a restart from a checkpoint
// writes the same blocks at the same positions, and the appender keeps the first copy.

#include "include/algo.h"
#include "include/samp_tsdb.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"
#include "include/lib_x2prot.h"

// Return one block of BAR, the one-second bars of SERIES from unix second SEC
// on, whose values have DIGITS decimal digits, built in the reader's message
// buffer.
static ams::MsgHeader &FmtBlock(strptr series, i64 sec, algo::aryptr<x2::MetricBar> bar, int digits) {
    ary_RemoveAll(samp_tsdb::_db.databuf);
    lib_x2prot::EncodeMetricBar(samp_tsdb::_db.databuf, bar, digits);
    x2::MetricBlockMsg *block = samp_tsdb::MetricBlockMsg_FmtByteAry(samp_tsdb::_db.msgbuf, algo::UnTime(sec * 1000000000), algo::UnDiff(1000000000), u16(elems_N(bar)), series, ary_Getary(samp_tsdb::_db.databuf));
    return Castbase(*block);
}

// Write one block of BAR, the one-second bars of SERIES from unix second SEC
// on, whose values have DIGITS decimal digits, to the reader's output.
void samp_tsdb::EmitBlock(strptr series, i64 sec, algo::aryptr<x2::MetricBar> bar, int digits) {
    lib_x2cli::CkptEmit(_db.c_out, &FmtBlock(series, sec, bar, digits));
}

// Publish SERIES' run of closed bars as one block, and empty the run.  A run
// never passes a multiple of 600 seconds, so its block, at most about 35 bytes a
// bar, fits a record.
static void EmitRun(samp_tsdb::FSeries &series) {
    i64 nrun = samp_tsdb::run_N(series);
    if (nrun > 0) {
        samp_tsdb::EmitBlock(series.series, series.end_sec - nrun, samp_tsdb::run_Getary(series), samp_tsdb::kDigits);
        samp_tsdb::_db.trace.n_block++;
        samp_tsdb::run_RemoveAll(series);
    }
}

// Close the bars of SERIES up to second UPTO.  Each second after the open bar
// holds the last value with no point, up to -stale seconds past the last point.
// A series with no open bar has ended (EndSeries), so it holds no value.
// The run goes out at each multiple of 600 seconds, so a block never spans one.
static void CloseTo(samp_tsdb::FSeries &series, i64 upto) {
    i64 hold_end = series.open ? series.last_sec + samp_tsdb::_db.cmdline.stale : series.end_sec - 1;
    while (series.end_sec < upto && (series.open || series.end_sec <= hold_end)) {
        x2::MetricBar bar = series.open
            ? x2::MetricBar(series.vmin, series.vmax, series.vend, 0, 1, series.n)
            : x2::MetricBar(series.last, series.last, series.last, 0, 1, 0);
        bar.vsum = u64(bar.vend - bar.vmin);
        samp_tsdb::run_Alloc(series) = bar;
        series.open = false;
        series.end_sec++;
        if (series.end_sec % 600 == 0) {
            EmitRun(series);
        }
    }
}

// Take the point VALUE, encoded, at second SEC into SERIES, from a record
// sequenced at second SEQ_SEC.  A point in a later second closes the bars
// before it.  The run then goes out when a silence broke it, since a block
// covers consecutive seconds, and when the point is less than 600 seconds old,
// so a live chart sees the closed bars within a second.  A backfill point waits
// for a multiple of 600 seconds, a silence or a checkpoint, so a year of backfill
// writes a block per 600 seconds of bars.  A point for a second the series has
// closed is dropped and counted, because a multires index drops a bar that lands
// before its metric's open bar.
static void AddPoint(samp_tsdb::FSeries &series, i64 sec, i64 value, i64 seq_sec) {
    bool late = sec < series.end_sec;
    bool join = series.open && sec == series.end_sec;
    if (late) {
        samp_tsdb::_db.trace.n_late++;
    } else if (join) {
        i64_UpdateMin(series.vmin, value);
        i64_UpdateMax(series.vmax, value);
        series.vend = value;
        series.n++;
    } else {
        CloseTo(series, sec);
        if (series.end_sec < sec || sec + 600 > seq_sec) {
            EmitRun(series);
        }
        series.end_sec = sec;
        series.open = true;
        series.vmin = value;
        series.vmax = value;
        series.vend = value;
        series.n = 1;
    }
    if (!late) {
        series.last = value;
        series.last_sec = sec;
        samp_tsdb::_db.trace.n_point++;
    }
}

// End SERIES at its last point, for an end mark: close its open bar, add an
// end bar in the next second and write the run.  The end bar covers no second
// and holds no point (nsec 0, n 0), so a chart reads no value of the series
// from there.  No other bar has both: a held bar covers its second (nsec 1,
// n 0), and an alert's bar holds its event (nsec 0, n 1).  A series with no
// open bar has ended already, and takes no second end bar.
static void EndSeries(samp_tsdb::FSeries &series) {
    if (series.open) {
        CloseTo(series, series.end_sec + 1);
        samp_tsdb::run_Alloc(series) = x2::MetricBar(series.last, series.last, series.last, 0, 0, 0);
        series.end_sec++;
    }
    EmitRun(series);
}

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
bool samp_tsdb::ReadPointMaybe(strptr line, algo::UnTime seq_time, strptr &out_series, double &out_value, i64 &out_fixed, i64 &out_sec) {
    strptr word[4];
    int nword = 0;
    ind_beg(algo::Word_curs, token, line) {
        if (nword < 4) {
            word[nword] = token;
        }
        nword++;
    }ind_end;
    double time = double(seq_time.value) / 1e9;
    algo::StringIter value_iter(nword > 1 ? word[1] : strptr());
    algo::StringIter time_iter(nword > 2 ? word[2] : strptr());
    bool point = (nword == 2 || nword == 3) && ch_N(word[0]) <= 128;
    bool end = nword > 1 && word[1] == "nan";
    point = point && (end || (algo::TryParseDouble(value_iter, out_value) && value_iter.EofQ()
                              && lib_x2prot::MetricValueMaybe(out_value, kDigits, out_fixed)));
    out_value = end ? NAN : out_value;
    point = point && (nword == 2 || (algo::TryParseDouble(time_iter, time) && time_iter.EofQ()));
    point = point && time >= 0 && time <= double(seq_time.value) / 1e9 + 86400;
    out_series = word[0];
    out_sec = i64(floor(time));
    return point;
}

// Read LINE, one line of a record sequenced at SEQ_TIME, into the bars.  An
// end mark ends its series.  A bad line is dropped and counted.
static void ReadLine(strptr line, algo::UnTime seq_time) {
    strptr name;
    double value = 0;
    i64 fixed = 0;
    i64 sec = 0;
    bool point = samp_tsdb::ReadPointMaybe(line, seq_time, name, value, fixed, sec);
    bool end = point && isnan(value);
    samp_tsdb::FSeries *ended = end ? samp_tsdb::ind_series_Find(name) : NULL;
    if (ended) {
        EndSeries(*ended);
    } else if (point && !end) {
        AddPoint(samp_tsdb::ind_series_GetOrCreate(name), sec, fixed, seq_time.value / 1000000000);
    } else if (ch_N(algo::Trimmed(line)) > 0) {
        samp_tsdb::_db.trace.n_badline++;
        verblog("samp_tsdb.badline" << Keyval("line", line));
    }
}

// h_ckpt_reset hook: forget every series, so the snapshot the cut names is
// restored into an empty reader.
static void CkptResetCb(samp_tsdb::FDb &, lib_x2cli::FCkpt &) {
    samp_tsdb::series_RemoveAll();
    samp_tsdb::watch_RemoveAll();
}

// h_ckpt_state hook: restore one series, or with -event one watched series,
// from MSG, a record of the snapshot.  A block restores the run of the series
// that the row before it restored.  A block at other digits than kDigits, such
// as one a reader wrote before blocks carried digits, is refused, since its
// values would go out again as thousandths.
static void CkptStateCb(samp_tsdb::FDb &db, ams::MsgHeader &msg) {
    x2::RawMsg *rec = x2::RawMsg_Castdown(msg);
    x2::MetricBlockMsg *block = x2::MetricBlockMsg_Castdown(msg);
    samp_tsdb::FSeries *runof = block ? samp_tsdb::ind_series_Find(x2::metric_Getary(*block)) : NULL;
    strptr text = rec ? algo::memptr_ToStrptr(x2::data_Getary(*rec)) : strptr();
    samp_tsdb::Series row;
    int digits = 0;
    if (runof) {
        vrfy_(lib_x2prot::DecodeMetricBar(x2::data_Getary(*block), samp_tsdb::run_AllocN(*runof, block->nbar), digits));
        vrfy(digits == samp_tsdb::kDigits, tempstr() << "samp_tsdb.snapshot_digits"
             << Keyval("series", runof->series) << Keyval("digits", digits) << Keyval("want", samp_tsdb::kDigits)
             << Keyval("comment", "the snapshot is from an older encoding; set the sample up again"));
    } else if (db.cmdline.event) {
        samp_tsdb::RestoreWatch(text);
    } else if (samp_tsdb::Series_ReadStrptrMaybe(row, text)) {
        samp_tsdb::FSeries &series = samp_tsdb::series_Alloc();
        samp_tsdb::series_CopyIn(series, row);
        vrfy_(samp_tsdb::series_XrefMaybe(series));
    }
}

// Write TEXT, one row of the reader's state, to the snapshot.
static void PublishRow(strptr text) {
    ary_RemoveAll(samp_tsdb::_db.msgbuf);
    x2::RawMsg_FmtAlloc(ary_GetAlloc(samp_tsdb::_db.msgbuf), algo::strptr_ToMemptr(text));
    lib_x2cli::CkptPublishSnap((ams::MsgHeader*)samp_tsdb::_db.msgbuf.ary_elems);
}

// h_ckpt_snap hook: write the reader's state, one row per series or watched
// series.  A series row holds the last value and the open bar.  A series whose
// run is not yet written, as at a checkpoint that an x2.SnapReqMsg in the input
// asks for, follows its row with the run as one block.
static void SnapCb(samp_tsdb::FDb &db, lib_x2cli::FCkptstream &) {
    ind_beg(samp_tsdb::_db_series_curs, series, db) {
        samp_tsdb::Series row;
        samp_tsdb::series_CopyOut(series, row);
        PublishRow(tempstr() << row);
        i64 nrun = samp_tsdb::run_N(series);
        if (nrun > 0) {
            lib_x2cli::CkptPublishSnap(&FmtBlock(series.series, series.end_sec - nrun, samp_tsdb::run_Getary(series), samp_tsdb::kDigits));
        }
    }ind_end;
    ind_beg(samp_tsdb::_db_watch_curs, watch, db) {
        samp_tsdb::Watch row;
        samp_tsdb::watch_CopyOut(watch, row);
        PublishRow(tempstr() << row);
    }ind_end;
}

// h_ckpt_input hook: read message MSG line by line, into the bars or with
// -event into the alert rule.  A message that is not text, such as a keyed
// Kafka record, is counted as a bad line.  Every -ckpt_every input positions
// the reader writes every run and takes a checkpoint, so it falls at the same
// message every run.
static void CkptInputCb(samp_tsdb::FDb &db, ams::MsgHeader &msg) {
    x2::RawMsg *rec = x2::RawMsg_Castdown(msg);
    algo::UnTime seq_time = lib_x2cli::_db.c_ckpt->seq_time;
    strptr text = rec ? algo::memptr_ToStrptr(x2::data_Getary(*rec)) : strptr();
    if (!rec) {
        db.trace.n_badline++;
        verblog("samp_tsdb.badrecord" << Keyval("type", msg.type));
    }
    ind_beg(algo::Line_curs, line, text) {
        if (db.cmdline.event) {
            samp_tsdb::WatchLine(line, seq_time);
        } else {
            ReadLine(line, seq_time);
        }
    }ind_end;
    u32 every = db.cmdline.ckpt_every;
    u64 pos = lib_x2cli::_db.c_ckpt->c_cur->resume.value;
    db.trace.inpos = pos;
    if (every > 0 && pos % every == 0) {
        ind_beg(samp_tsdb::_db_series_curs, series, db) {
            EmitRun(series);
        }ind_end;
        lib_x2cli::CkptNow();
    }
}

// h_auth_ok hook: resume from the checkpoint.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Run as a reader userproc, the bar reader or with -event the event reader:
// declare the checkpoint's streams, connect, and let MainLoop drive the
// checkpoint sequence until the userproc is ended.
void samp_tsdb::RunRead() {
    command::samp_tsdb &cmd = _db.cmdline;
    vrfy(ch_N(cmd.out) > 0, "samp_tsdb.no_output  comment:'the reader needs -out'");
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_tsdb";
    lib_x2cli::CkptInit(cmd.cut, cmd.snap);
    _db.c_out = &lib_x2cli::CkptAddOutput(cmd.out);
    lib_x2cli::CkptAddInput(cmd.in);
    if (cmd.event) {
        InitEvent();
    }
    lib_x2cli::h_ckpt_reset_Set2(_db, CkptResetCb);
    lib_x2cli::h_ckpt_state_Set2(_db, CkptStateCb);
    lib_x2cli::h_ckpt_input_Set2(_db, CkptInputCb);
    lib_x2cli::h_ckpt_snap_Set2(_db, SnapCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(cmd.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    samp_tsdb::MainLoop();
}
