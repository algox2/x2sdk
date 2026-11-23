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
// Target: lib_ams (lib) -- Library for AMS middleware, supporting file format & messaging
// Exceptions: NO
// Source: cpp/lib_ams/lathist.cpp
//
// A latency histogram summarizes the latencies one process times as a compact
// binary-logarithmic histogram.  Every sizing parameter lives on the FLathist
// record (shift, posbits, nbucket), computed once from a target accuracy in
// LathistCreate.  The owner closes a window on its own cadence (LathistSnapshot),
// which freezes the window's summary for the metrics and for report.lathist.

#include "include/algo.h"
#include "include/lib_ams.h"
#include "include/lib_ams_metric.h"

// Map latency U (in 1<<shift ns units) to its bucket index in LAT, with a clz
// and two shifts.  Values below EXACT (=1<<posbits) get an exact bucket; above,
// each binary octave splits into 1<<posbits linear buckets by the posbits below
// the leading set bit; values past the top octave saturate to the overflow bucket.
static int LathistBucket(lib_ams::FLathist &lat, u64 u) {
    int posbits = lat.posbits;
    u64 exact = u64(1) << posbits;
    int idx;
    if (u < exact) {
        idx = int(u);
    } else {
        int e = 63 - __builtin_clzll(u);
        int hibits = e - posbits;
        int normal = int(exact) + (hibits << posbits) + int((u >> hibits) - exact);
        idx = normal < int(lat.nbucket) ? normal : int(lat.nbucket);
    }
    return idx;
}

// Return the representative latency (ns) of bucket IDX of LAT: the exact unit
// below EXACT, the midpoint within an octave, the top-octave cap at overflow.
// Used only when a window closes.
static u64 LathistBucketValue(lib_ams::FLathist &lat, int idx) {
    int posbits = lat.posbits;
    u64 exact = u64(1) << posbits;
    u64 unit_ns = u64(1) << lat.shift;
    u64 u;
    if (idx < int(exact)) {
        u = u64(idx);
    } else if (idx >= int(lat.nbucket)) {
        int noctave = int(lat.nbucket >> posbits) - 1;
        u = u64(1) << (posbits + noctave);
    } else {
        int rel = idx - int(exact);
        int hibits = rel >> posbits;
        int position = rel & int(exact - 1);
        u64 lo = (exact + u64(position)) << hibits;
        u = lo + (u64(1) << hibits) / 2;
    }
    return u * unit_ns;
}

// Return V rounded to three significant decimal figures, the histogram's
// resolution.
static u64 Round3SF(u64 v) {
    u64 ret = v;
    if (v >= 1000) {
        double mag = ::pow(10.0, ::floor(::log10(double(v))) - 2.0);
        ret = u64(::floor(double(v) / mag + 0.5) * mag);
    }
    return ret;
}

// Allocate and zero LAT's bucket array: nbucket normal buckets plus one overflow.
static void LathistInitBuckets(lib_ams::FLathist &lat) {
    int size = int(lat.nbucket) + 1;
    buckets_Reserve(lat, size);
    lat.buckets_n = size;
    memset(lat.buckets_elems, 0, size_t(size) * sizeof(u64));
}

// Publish VALUE as the window statistic STAT of histogram LAT, once for the window
// that just closed, when this process defined the histogram's metrics.  A touch
// publishes a repeat, which a polled update would drop.
static void TouchWindowMetric(lib_ams::FLathist &lat, algo::strptr stat, u64 value) {
    lib_ams::FMetric *metric = lib_ams::ind_metric_Find(tempstr() << lib_ams::MetricOwner() << "." << lat.name << "-" << stat);
    if (metric) {
        lib_ams::TouchMetric(*metric, algo::CurrUnTime(), value);
    }
}

// Close LAT's live window: freeze its p50, p90, p99, p99.9 and p99.99, exact min
// and max, sum and count, publish each as one reading of its metric, add the
// window to the totals since start, and start an empty window.  The quantile walk
// is O(nbucket), run once a window.  A window with no samples keeps the previous
// summary, so a metric holds its last value through a quiet spell.
void lib_ams::LathistSnapshot(lib_ams::FLathist &lat) {
    u64 total = lat.n_sample;
    if (total > 0) {
        u64 t50 = total / 2;
        u64 t90 = (total * 9) / 10;
        u64 t99 = (total * 99) / 100;
        u64 t999 = (total * 999) / 1000;
        u64 t9999 = (total * 9999) / 10000;
        u64 cum = 0;
        u64 p50 = 0;
        u64 p90 = 0;
        u64 p99 = 0;
        u64 p999 = 0;
        u64 p9999 = 0;
        int size = int(lat.nbucket) + 1;
        for (int i = 0; i < size; i++) {
            u64 c = buckets_qFind(lat, u64(i));
            if (c != 0) {
                cum += c;
                if (p50 == 0 && cum > t50) {
                    p50 = LathistBucketValue(lat, i);
                }
                if (p90 == 0 && cum > t90) {
                    p90 = LathistBucketValue(lat, i);
                }
                if (p99 == 0 && cum > t99) {
                    p99 = LathistBucketValue(lat, i);
                }
                if (p999 == 0 && cum > t999) {
                    p999 = LathistBucketValue(lat, i);
                }
                if (p9999 == 0 && cum > t9999) {
                    p9999 = LathistBucketValue(lat, i);
                }
            }
        }
        lat.snap_p50 = Round3SF(p50);
        lat.snap_p90 = Round3SF(p90);
        lat.snap_p99 = Round3SF(p99);
        lat.snap_p999 = Round3SF(p999);
        lat.snap_p9999 = Round3SF(p9999);
        lat.snap_min = lat.min_ns;
        lat.snap_max = lat.max_ns;
        lat.snap_sum = lat.sum_ns;
        lat.snap_n = total;
        TouchWindowMetric(lat, "p50", lat.snap_p50);
        TouchWindowMetric(lat, "p90", lat.snap_p90);
        TouchWindowMetric(lat, "p99", lat.snap_p99);
        TouchWindowMetric(lat, "p999", lat.snap_p999);
        TouchWindowMetric(lat, "p9999", lat.snap_p9999);
        TouchWindowMetric(lat, "min", lat.snap_min);
        TouchWindowMetric(lat, "max", lat.snap_max);
        TouchWindowMetric(lat, "sum", lat.snap_sum);
        TouchWindowMetric(lat, "count", lat.snap_n);
        lat.total_ns += lat.sum_ns;
        lat.total_n += total;
        memset(lat.buckets_elems, 0, size_t(lat.buckets_n) * sizeof(u64));
        lat.sum_ns = 0;
        lat.n_sample = 0;
        lat.min_ns = 0;
        lat.max_ns = 0;
    }
}

// Record latency DT into LAT, N times.  N is how many messages share DT, as the
// messages of one record share its delivery.  The cost is a shift, a bucket map
// and a few adds, with no divide, float or clock read.  The caller supplies the
// measured duration.  A window closes off this path, in LathistSnapshot.
void lib_ams::RecordLatency(lib_ams::FLathist &lat, algo::UnDiff dt, u32 n DFLTVAL(1)) {
    u64 ns = u64(dt.value);
    u64 u = ns >> lat.shift;
    buckets_qFind(lat, u64(LathistBucket(lat, u))) += n;
    lat.min_ns = lat.n_sample == 0 ? ns : u64_Min(lat.min_ns, ns);
    lat.max_ns = u64_Max(lat.max_ns, ns);
    lat.sum_ns += ns * n;
    lat.n_sample += n;
}

// Close the current window of every histogram this process holds.
void lib_ams::LathistSnapshotAll() {
    ind_beg(lib_ams::_db_ind_lathist_curs, lat, lib_ams::_db) {
        lib_ams::LathistSnapshot(lat);
    }ind_end;
}

// Return the summary of LAT's last closed window as a report.lathist row, in
// microseconds.  The quantiles are bucket values, good to the histogram's
// accuracy; the min, max and average are exact.  A tail quantile needs samples: the
// p99.99 of a window under ten thousand samples is its max.  Every tool that prints a
// latency summary prints this row.
report::lathist lib_ams::GetLathistReport(lib_ams::FLathist &lat) {
    report::lathist ret;
    ret.name = lat.name;
    ret.nmsg = lat.snap_n;
    ret.min_usec = double(lat.snap_min) / 1000;
    ret.avg_usec = lat.snap_n > 0 ? double(lat.snap_sum) / double(lat.snap_n) / 1000 : 0.0;
    ret.p50_usec = double(lat.snap_p50) / 1000;
    ret.p90_usec = double(lat.snap_p90) / 1000;
    ret.p99_usec = double(lat.snap_p99) / 1000;
    ret.p999_usec = double(lat.snap_p999) / 1000;
    ret.p9999_usec = double(lat.snap_p9999) / 1000;
    ret.max_usec = double(lat.snap_max) / 1000;
    return ret;
}

// Metric sources reading the last completed window's frozen summary.  metric.arg2
// points at the histogram's FLathist.
static u64 LatencyP50(lib_ams::FMetric &metric) {
    return ((lib_ams::FLathist*)metric.arg2)->snap_p50;
}
static u64 LatencyP90(lib_ams::FMetric &metric) {
    return ((lib_ams::FLathist*)metric.arg2)->snap_p90;
}
static u64 LatencyP99(lib_ams::FMetric &metric) {
    return ((lib_ams::FLathist*)metric.arg2)->snap_p99;
}
static u64 LatencyP999(lib_ams::FMetric &metric) {
    return ((lib_ams::FLathist*)metric.arg2)->snap_p999;
}
static u64 LatencyP9999(lib_ams::FMetric &metric) {
    return ((lib_ams::FLathist*)metric.arg2)->snap_p9999;
}
static u64 LatencyMin(lib_ams::FMetric &metric) {
    return ((lib_ams::FLathist*)metric.arg2)->snap_min;
}
static u64 LatencyMax(lib_ams::FMetric &metric) {
    return ((lib_ams::FLathist*)metric.arg2)->snap_max;
}
static u64 LatencySum(lib_ams::FMetric &metric) {
    return ((lib_ams::FLathist*)metric.arg2)->snap_sum;
}
static u64 LatencyCount(lib_ams::FMetric &metric) {
    return ((lib_ams::FLathist*)metric.arg2)->snap_n;
}

// Define the metric <owner>.NAME of TYPE and UNIT, boostable as BOOST says, bound
// to histogram LAT's field read by SRC, carrying the label tuple LABEL.
static void AddSummaryMetric(strptr name, x2_MetricTypeEnum type, x2::Unit unit, bool boost, u64 (*src)(lib_ams::FMetric&), lib_ams::FLathist &lat, strptr label) {
    lib_ams::FMetric &metric = lib_ams::MetricDef(name, type, unit, boost, label);
    lib_ams::SetSource(metric, src);
    metric.arg2 = (u64)&lat;
}

// Create the latency histogram NAME, lat-<kind>, and return it, so the caller
// records into it without a lookup.  ACCURACY is the target relative error; finer
// accuracy costs more buckets.  NAME holds no dot, since a metric's name is its
// last dotted part and the parts before it name the object that reports it.  The
// histogram publishes nothing until LathistDefMetric defines its metrics, which a
// process off any cluster never does.  Call once per histogram at init.
lib_ams::FLathist &lib_ams::LathistCreate(strptr name, double accuracy DFLTVAL(0.05)) {
    lib_ams::FLathist &lat = lib_ams::lathist_Alloc();
    lat.name = name;
    (void)lathist_XrefMaybe(lat);
    lat.shift = 9;// 512ns bottom quantum
    int posbits = 1;
    while (1.0 / double(u64(1) << (posbits + 1)) > accuracy) {
        posbits++;
    }
    lat.posbits = posbits;
    u64 exact = u64(1) << posbits;
    u64 max_unit = (u64(10) * algo::UNTIME_PER_SEC) >> lat.shift;// histogram tops out near 10s
    int noctave = (63 - __builtin_clzll(max_unit)) - posbits + 1;
    lat.nbucket = u32(exact) * u32(1 + noctave);
    LathistInitBuckets(lat);
    return lat;
}

// Define the metrics of histogram LAT under this process's metric owner, so its
// distribution reaches x2mon with no per-message metric traffic: p50, p90, p99,
// p999, p9999, min and max (ns) over the last closed window, sum and count over
// that window, and one total since start (the sum of every recorded latency, with
// the samples as its count).  The quantiles and the total carry the label tuple of
// one Prometheus summary, x2_latency_seconds with proc and lathist; a quantile
// series names its quantile through the quantile key, and the total's nsecsample
// unit exports it as the summary's sum and count.  The min, max, window sum and
// window count carry no tuple, since a summary's sum and count are cumulative and a
// per-window figure under those names would skew every rate.  BOOST marks every
// metric boostable, for a process whose readers' boosts say that somebody watches.
// Quantiles are per process and do not aggregate.
void lib_ams::LathistDefMetric(lib_ams::FLathist &lat, bool boost DFLTVAL(false)) {
    tempstr label;
    label << "x2_latency_seconds" << Keyval(lib_ams::x2db_labelkey_proc, lib_ams::_db.proc_id) << Keyval(lib_ams::x2db_labelkey_lathist, Pathcomp(lat.name, "-LR"));
    AddSummaryMetric(tempstr() << lat.name << "-p50", x2_MetricType_gauge, x2_Unit_nsec, boost, LatencyP50, lat, tempstr() << label << Keyval(lib_ams::x2db_labelkey_quantile, "0.5"));
    AddSummaryMetric(tempstr() << lat.name << "-p90", x2_MetricType_gauge, x2_Unit_nsec, boost, LatencyP90, lat, tempstr() << label << Keyval(lib_ams::x2db_labelkey_quantile, "0.9"));
    AddSummaryMetric(tempstr() << lat.name << "-p99", x2_MetricType_gauge, x2_Unit_nsec, boost, LatencyP99, lat, tempstr() << label << Keyval(lib_ams::x2db_labelkey_quantile, "0.99"));
    AddSummaryMetric(tempstr() << lat.name << "-p999", x2_MetricType_gauge, x2_Unit_nsec, boost, LatencyP999, lat, tempstr() << label << Keyval(lib_ams::x2db_labelkey_quantile, "0.999"));
    AddSummaryMetric(tempstr() << lat.name << "-p9999", x2_MetricType_gauge, x2_Unit_nsec, boost, LatencyP9999, lat, tempstr() << label << Keyval(lib_ams::x2db_labelkey_quantile, "0.9999"));
    AddSummaryMetric(tempstr() << lat.name << "-min", x2_MetricType_gauge, x2_Unit_nsec, boost, LatencyMin, lat, "");
    AddSummaryMetric(tempstr() << lat.name << "-max", x2_MetricType_gauge, x2_Unit_nsec, boost, LatencyMax, lat, "");
    AddSummaryMetric(tempstr() << lat.name << "-sum", x2_MetricType_gauge, x2_Unit_nsec, boost, LatencySum, lat, "");
    AddSummaryMetric(tempstr() << lat.name << "-count", x2_MetricType_gauge, x2_Unit_, boost, LatencyCount, lat, "");
    lib_ams::FMetric &metric = lib_ams::MetricDef(tempstr() << lat.name << "-total", x2_MetricType_counter, x2_Unit_nsecsample, boost, label);
    lib_ams::SetSource(metric, x2_MetricSource_u64, &lat.total_ns, &lat.total_n);
}
