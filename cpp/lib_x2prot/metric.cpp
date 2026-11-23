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
// Target: lib_x2prot (lib) -- Library containing all X2 protocols
// Exceptions: yes
// Source: cpp/lib_x2prot/metric.cpp
//
// A metric bar is the bounding box of a metric's value over a period, and a block
// is the run of bars one resolution holds over one period of the next coarser
// resolution.  This file merges bars, and encodes a block's bars into
// x2.MetricBlockMsg.data and back.
// A bar's values are signed decimals of a few digits: a value v of D digits is
// stored as round(v * 10^D).  A count is a value of 0 digits.
// A bar's sum adds up, over each whole second the bar covers, how far the value
// stood above the bar's minimum, and nsec counts those seconds, so the mean is
// vmin + vsum / nsec.  A sum measured from the minimum stays small whatever the
// value's magnitude.
// The encoding is six columns, one value per bar in each: the end value, the
// distance from the end value up to the maximum and down to the minimum, the sum,
// the seconds and the count.  A value is written as its difference from the
// previous value in the column, the first from zero, as a zigzag varint, the
// token.  A repeated token is written twice and followed by a varint counting the
// repeats after the second, so a column that holds still costs three bytes.  A
// block of values with digits ends with one more varint, the digits; a block of 0
// digits ends after the columns.  The TypeScript decoder in
// ts/lib_x2cli/metricbar.ts reads the same bytes.

#include "include/algo.h"
#include "include/lib_x2prot.h"

// Return A + N * D, or the largest u64 when that does not fit.
static u64 AddScaledSat(u64 a, u64 n, u64 d) {
    u64 prod = 0;
    u64 ret = 0;
    bool over = __builtin_mul_overflow(n, d, &prod) || __builtin_add_overflow(a, prod, &ret);
    return over ? ~u64(0) : ret;
}

// Return the bar covering the period of EARLIER followed by the period of LATER:
// the least and greatest value of the two, the end value of LATER, the sums of
// their seconds and counts, and their sums, each measured again from the merged
// minimum.  A sum past 2^64 stays at the largest u64, so the mean reads low,
// toward the minimum, and the longer the bar the closer to it.
x2::MetricBar lib_x2prot::MergeMetricBar(x2::MetricBar &earlier, x2::MetricBar &later) {
    x2::MetricBar ret;
    ret.vmin = i64_Min(earlier.vmin, later.vmin);
    ret.vmax = i64_Max(earlier.vmax, later.vmax);
    ret.vend = later.vend;
    u64 sum = AddScaledSat(earlier.vsum, earlier.nsec, u64(earlier.vmin) - u64(ret.vmin));
    sum = AddScaledSat(sum, 1, later.vsum);
    ret.vsum = AddScaledSat(sum, later.nsec, u64(later.vmin) - u64(ret.vmin));
    ret.nsec = earlier.nsec + later.nsec;
    ret.n = earlier.n + later.n;
    return ret;
}

// Return the single bar of the coarser resolution that the bars BAR, in time
// order, aggregate into.  An empty BAR returns a bar of zeros.
x2::MetricBar lib_x2prot::AggregateMetricBar(algo::aryptr<x2::MetricBar> bar) {
    x2::MetricBar ret;
    frep_(i, elems_N(bar)) {
        ret = i == 0 ? bar[i] : MergeMetricBar(ret, bar[i]);
    }
    return ret;
}

// Return the value that column COL of the encoding takes for BAR.
static u64 GetColumnValue(x2::MetricBar &bar, int col) {
    u64 ret = bar.n;
    if (col == 0) {
        ret = u64(bar.vend);
    } else if (col == 1) {
        ret = u64(bar.vmax) - u64(bar.vend);
    } else if (col == 2) {
        ret = u64(bar.vend) - u64(bar.vmin);
    } else if (col == 3) {
        ret = bar.vsum;
    } else if (col == 4) {
        ret = bar.nsec;
    }
    return ret;
}

// Set the field of BAR that column COL of the encoding carries from VALUE.
// Columns 1 and 2 read the end value, so column 0 is set first.
static void SetColumnValue(x2::MetricBar &bar, int col, u64 value) {
    if (col == 0) {
        bar.vend = i64(value);
    } else if (col == 1) {
        bar.vmax = i64(u64(bar.vend) + value);
    } else if (col == 2) {
        bar.vmin = i64(u64(bar.vend) - value);
    } else if (col == 3) {
        bar.vsum = value;
    } else if (col == 4) {
        bar.nsec = value;
    } else {
        bar.n = value;
    }
}

// Append to OUT the run of a token TOKEN that occurs NRUN times in a row: the
// token, and for a run of two or more, the token again and the count after that.
static void EncodeRun(algo::ByteAry &out, u64 token, u64 nrun) {
    algo::EncodeVLCLEU64(out, token);
    if (nrun >= 2) {
        algo::EncodeVLCLEU64(out, token);
        algo::EncodeVLCLEU64(out, nrun - 2);
    }
}

// Append column COL of the bars BAR to OUT.  Each value becomes the zigzag of its
// difference from the previous value, and runs of a token collapse.
static void EncodeColumn(algo::ByteAry &out, algo::aryptr<x2::MetricBar> bar, int col) {
    u64 prev = 0;
    u64 runtoken = 0;
    u64 nrun = 0;
    ind_beg_aryptr(x2::MetricBar, elem, bar) {
        u64 value = GetColumnValue(elem, col);
        i64 delta = i64(value - prev);
        u64 token = (u64(delta) << 1) ^ u64(delta >> 63);
        if (nrun > 0 && token != runtoken) {
            EncodeRun(out, runtoken, nrun);
            nrun = 0;
        }
        runtoken = token;
        nrun++;
        prev = value;
    }ind_end_aryptr;
    if (nrun > 0) {
        EncodeRun(out, runtoken, nrun);
    }
}

// Append the encoding of the bars BAR, in time order, to OUT, as
// x2.MetricBlockMsg.data carries them, with DIGITS, the decimal digits of their
// values (MetricValueMaybe), from 0 to 9.  The message's nbar carries the count.
void lib_x2prot::EncodeMetricBar(algo::ByteAry &out, algo::aryptr<x2::MetricBar> bar, int digits) {
    frep_(col, 6) {
        EncodeColumn(out, bar, col);
    }
    if (digits > 0) {
        algo::EncodeVLCLEU64(out, u64(digits));
    }
}

// Read column COL of every bar in BAR from DATA, and advance DATA past it.
// Return false when DATA ends inside the column, or a run reaches past the last bar.
static bool DecodeColumn(algo::memptr &data, algo::aryptr<x2::MetricBar> bar, int col) {
    i64 nbar = elems_N(bar);
    i64 ibar = 0;
    u64 prev = 0;
    u64 lasttoken = 0;
    bool pair = false;
    bool ok = true;
    while (ok && ibar < nbar) {
        u64 token = 0;
        u64 nrepeat = 0;
        ok = algo::DecodeVLCLEU64(data, token);
        if (ok && pair && token == lasttoken) {
            ok = algo::DecodeVLCLEU64(data, nrepeat);
            ok = ok && nrepeat <= u64(nbar - ibar - 1);
            pair = false;
        } else {
            lasttoken = token;
            pair = true;
        }
        i64 delta = i64(token >> 1) ^ -i64(token & 1);
        for (u64 k = 0; ok && k <= nrepeat; k++) {
            prev += u64(delta);
            SetColumnValue(bar[ibar], col, prev);
            ibar++;
        }
    }
    return ok;
}

// Decode DATA, the encoding of x2.MetricBlockMsg.data, into the bars BAR, one for
// each element, and their decimal digits into OUT_DIGITS.  Return true when DATA
// holds exactly elems_N(BAR) bars, followed by nothing or by digits from 1 to 9;
// on false, BAR and OUT_DIGITS are unspecified.
bool lib_x2prot::DecodeMetricBar(algo::memptr data, algo::aryptr<x2::MetricBar> bar, int &out_digits) {
    bool ok = true;
    u64 digits = 0;
    frep_(col, 6) {
        ok = ok && DecodeColumn(data, bar, col);
    }
    if (ok && elems_N(data) > 0) {
        ok = algo::DecodeVLCLEU64(data, digits) && digits >= 1 && digits <= 9;
    }
    out_digits = int(digits);
    return ok && elems_N(data) == 0;
}

// Return 10 to the power DIGITS.
static u64 Pow10(int digits) {
    u64 ret = 1;
    for (int i = 0; i < digits; i++) {
        ret *= 10;
    }
    return ret;
}

// Encode VALUE into OUT as a bar's value of DIGITS decimal digits:
// round(VALUE * 10^DIGITS).  Return whether it fits, which is when the rounded
// magnitude stays below 2^53, so a double, and a TypeScript number, holds it
// exactly.  NaN and infinity do not fit.
bool lib_x2prot::MetricValueMaybe(double value, int digits, i64 &out) {
    double scaled = round(value * double(Pow10(digits)));
    bool ok = fabs(scaled) < double(u64(1) << 53);
    if (ok) {
        out = i64(scaled);
    }
    return ok;
}

// Append VALUE, a bar's value of DIGITS decimal digits (MetricValueMaybe), to
// OUT as a decimal with DIGITS places.
void lib_x2prot::MetricValue_Print(i64 value, int digits, algo::cstring &out) {
    u64 mag = value < 0 ? u64(0) - u64(value) : u64(value);
    u64 pow = Pow10(digits);
    out << (value < 0 ? "-" : "") << mag / pow;
    if (digits > 0) {
        tempstr frac;
        frac << mag % pow + pow;
        out << "." << ch_RestFrom(frac, 1);
    }
}
