// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/time.cpp -- UnTime / UnDiff functions
//

#include "include/algo.h"

// Read a decimal integer of at most WIDTH digits at PARSER, behind an optional sign,
// and return it.  NFIELD grows by the digits read, so a caller can tell a written zero
// from no digits.
static int ReadInt(algo::StringIter &parser, int width, int &nfield) {
    if (width<=0) {
        width=0x7fffffff;
    }
    int  number_so_far = 0;
    int  chars_read    = 0;
    bool isneg         = SkipChar(parser, '-');
    (void)SkipChar(parser, '+');
    do {
        char c        = parser.Peek();
        if (!algo_lib::DigitCharQ(c)) break;
        int  prev     = number_so_far;
        number_so_far = number_so_far*10+(int(c)-'0');
        parser.GetChar();
        chars_read++;
        nfield++;
        if (prev>number_so_far) {
            return 0;
        }
    } while (chars_read < width);
    return algo::i32_NegateIf(number_so_far,isneg);
}

// Read a fraction of a second of at most WIDTH digits at PARSER and return nanoseconds;
// NFIELD grows by the digits read.
static int ReadNS(algo::StringIter &parser, int width, int &nfield) {
    int start = parser.index;
    int ns = ReadInt(parser,width,nfield);
    int chars_read = parser.index - start;
    u32 mul = 1;
    switch(9 - chars_read) {
    case 0: mul  = 1; break;
    case 1: mul  = 10; break;
    case 2: mul  = 100; break;
    case 3: mul  = 1000; break;
    case 4: mul  = 10000; break;
    case 5: mul  = 100000; break;
    case 6: mul  = 1000000; break;
    case 7: mul  = 10000000; break;
    case 8: mul  = 100000000; break;
    case 9: mul  = 1000000000; break;
    default: mul = INT_MAX; break;
    }
    return ns * mul;
}

// -----------------------------------------------------------------------------

// Read an ISO 8601 zone designator at ITER and return whether one stood there: Z, or a
// sign with hours and minutes, with or without a colon (+02:00, -0400, -07).  GMTOFF
// receives the offset east of UTC in seconds (zero for Z) and ITER advances past it.
// With no designator both stay as they were.
bool algo::ReadZoneOffset(algo::StringIter &iter, i64 &gmtoff) {
    bool ret   = false;
    int  start = iter.index;
    char sign  = iter.Peek();
    if (sign == 'Z') {
        iter.GetChar();
        gmtoff = 0;
        ret    = true;
    } else if (sign == '+' || sign == '-') {
        int ndigit = 0;
        iter.GetChar();
        int hour = ReadInt(iter, 2, ndigit);
        if (ndigit > 0) {
            (void)SkipChar(iter, ':');
            int min = ReadInt(iter, 2, ndigit);
            gmtoff  = i64_NegateIf(i64(hour)*SECS_PER_HOUR + i64(min)*SECS_PER_MIN, sign == '-');
            ret     = true;
        } else {
            iter.index = start;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the local zone's offset east of UTC, in seconds, at unix instant SECS.
static i64 GetLocalOffset(i64 secs) {
    time_t t = time_t(secs);
    struct tm fields;
    localtime_r(&t, &fields);
    return i64(timegm(&fields)) - secs;
}

// Return the unix instant, in seconds, that a local date and time names.  WALL holds
// the fields as the seconds they name in UTC.  Two instants carry 01:30 when the clocks
// go back, none carries 02:30 when they go forward.  mktime() resolves both from a
// guess it keeps between calls, so two processes can differ.
// The answer here depends on WALL and the zone alone.  A repeated time reads as its
// first pass; a skipped time reads with the offset before the jump, so 02:30 is the
// instant the clocks named 03:30.  The offsets a day before and after WALL are the two
// that a change near WALL can put in force.
static i64 ReadLocalWall(i64 wall) {
    i64 off_before = GetLocalOffset(wall - algo::SECS_PER_DAY);
    i64 off_after  = GetLocalOffset(wall + algo::SECS_PER_DAY);
    i64 early      = wall - i64_Max(off_before, off_after);
    i64 late       = wall - i64_Min(off_before, off_after);
    bool early_ok  = GetLocalOffset(early) == wall - early;
    bool late_ok   = late != early && GetLocalOffset(late) == wall - late;
    i64 ret = wall - off_before;
    if (early_ok) {
        ret = early;
    } else if (late_ok) {
        ret = late;
    }
    return ret;
}

// Return the unix instant, in seconds, that the local date and time of S name, or -1
// when the fields name no date.  A field out of range carries into the next, as with
// mktime().  With negative tm_isdst, which every reader leaves, the answer is the same
// in every process: a repeated time reads as its first pass, a skipped one with the
// offset before the jump.  A tm_isdst of 0 or 1 asks mktime() for standard or daylight
// time.
static i64 GetLocalSecs(const algo::TimeStruct &S) {
    i64 ret = -1;
    struct tm fields = S;
    if (S.tm_isdst < 0) {
        errno = 0;
        i64 wall = timegm(&fields);
        if (wall != -1 || errno == 0) {
            ret = ReadLocalWall(wall);
        }
    } else {
        ret = mktime(&fields);
    }
    return ret;
}

// Append to OUT the ISO 8601 offset of the local zone at instant T, such as -05:00.
// UnTime and UnixTime print local time and then this offset, so the text names one
// instant on every host, whatever its zone; ReadZoneOffset reads it back.
void algo::PrintLocalZone(algo::UnixTime t, algo::cstring &out) {
    i64 off = GetLocalOffset(t.value);
    i64 mag = off < 0 ? -off : off;
    out << (off < 0 ? '-' : '+');
    i64_PrintPadLeft(mag / SECS_PER_HOUR, out, 2);
    out << ':';
    i64_PrintPadLeft(mag % SECS_PER_HOUR / SECS_PER_MIN, out, 2);
}

// -----------------------------------------------------------------------------

// Read the text at ITER by strftime-style format SPEC, fill the fields of OUT that SPEC
// names, and return whether the text matched.  ITER advances past what was read.  A
// format naming a field matches only by reading one (a digit or a month or weekday
// name), because every numeric field reads zero with no digit under it, and a format
// like %Y%m%d would match the empty string, which an absent json field, an unset ssim
// attr and a blank column reduce to.  A format of literals alone matches by its literals.
bool algo::TimeStruct_Read(TimeStruct &out, algo::StringIter &iter, const strptr& spec) {
    int    field_width  = 10;
    bool   percent      = false;
    bool   hasfield     = false;// SPEC names a field
    int    nfield       = 0;// digits and names read
    for (int i=0; i<elems_N(spec); i++) {
        if (percent) {
            if (spec[i] != '%' && spec[i] != '-') {
                hasfield = true;
            }
            switch (spec[i]) {
            case '%':
                if (!SkipChar(iter, '%')) {
                    return 0;
                }
                break;
            case 'b':
                {
                    iter.Ws();
                    if (iter.index+3 > elems_N(iter.expr)) {
                        return 0;// out-of-bounds
                    }
                    strptr ident=qGetRegion(iter.expr, iter.index,3);
                    iter.index+=elems_N(ident);
                    out.tm_mon = GetMonthZeroBased(ident);
                    if (out.tm_mon==-1) {
                        return 0;
                    }
                    nfield++;
                }
                break;
            case 'B':
                {
                    iter.Ws();
                    strptr indent = RestFrom(iter.expr, iter.index);
                    out.tm_mon = GetWholeMonthZeroBased(indent);
                    if (out.tm_mon == -1) {
                        return 0;
                    }
                    iter.index += elems_N(GetMonthNameZeroBased(out.tm_mon));
                    nfield++;
                }
                break;
            case 'a':
                {
                    iter.Ws();
                    strptr ident=qGetRegion(iter.expr, iter.index,3);
                    if (iter.index+3 > elems_N(iter.expr)) {
                        return 0;// out-of-bounds
                    }
                    iter.index+=elems_N(ident);
                    out.tm_wday = GetWeekday(ident);
                    if (out.tm_wday==-1) {
                        return 0;
                    }
                    nfield++;
                }
                break;
            case 'm':
                field_width = i32_Min(field_width,2);
                out.tm_mon = i32_Max(ReadInt(iter,field_width,nfield)-1, 0);
                break;
            case 'T':
                {
                    out.tm_sec = ReadInt(iter,10,nfield);
                    if (SkipChar(iter, ':')) {
                        out.tm_min = out.tm_sec;
                        out.tm_sec = ReadInt(iter,10,nfield);
                        if (SkipChar(iter, ':')) {
                            out.tm_hour = out.tm_min;
                            out.tm_min = out.tm_sec;
                            out.tm_sec=ReadInt(iter,10,nfield);
                        }
                    }
                    if (SkipChar(iter, '.')) {
                        out.tm_nsec = ReadNS(iter, field_width,nfield);
                    }
                }
                break;
            case 'd':
                field_width = i32_Min(field_width,2);
                out.tm_mday = ReadInt(iter,field_width,nfield);
                if (out.tm_mday == -1) {
                    return 0;
                }
                break;
            case 'y':
                out.tm_year = ReadInt(iter,field_width,nfield);
                if (out.tm_year == -1) {
                    return 0;
                }
                if (out.tm_year>=0 && out.tm_year<=69) {
                    out.tm_year += 100;
                } else if (out.tm_year>=70 && out.tm_year<=99) {
                } else if (out.tm_year>=1970 && out.tm_year<2038) {
                    out.tm_year -= 1900;
                } else {
                    return 0;
                }
                break;
            case 'Y':
                field_width = i32_Min(field_width,4);
                out.tm_year = ReadInt(iter,field_width,nfield);
                out.tm_year -= 1900;
                break;
            case 'H':
                field_width = i32_Min(field_width,2);
                out.tm_hour = ReadInt(iter,field_width,nfield);
                break;
            case 'M':
                field_width = i32_Min(field_width,2);
                out.tm_min = ReadInt(iter,field_width,nfield);
                break;
            case 'S':
                field_width = i32_Min(field_width,2);
                out.tm_sec = ReadInt(iter,field_width,nfield);
                break;
            case 'X':
                out.tm_nsec = ReadNS(iter, field_width,nfield);
                break;
            case '-':
                out.tm_neg = SkipChar(iter, '-');
                if (!out.tm_neg) {
                    (void)SkipChar(iter, '+');
                }
                break;
            default:
                return 0;
                break;
            }
            percent=false;
        } else if (spec[i] == '%') {
            percent=true;
            if (i<elems_N(spec)-2 && spec[i+1]=='.' && algo_lib::DigitCharQ(spec[i+2])) {
                field_width = spec[i+2] - '0';
                i+=2;
            } else {
                field_width = 10;
            }
        } else if (spec[i] == '/') {
            // / separator matches both / and -
            bool ok = SkipChar(iter, '/')
                || SkipChar(iter, '-');
            if (!ok) {
                return false;
            }
        } else if (spec[i] == ' ') {
            int index=iter.index;
            iter.Ws();
            if (i>0 && spec[i-1] == ' ') {// multiple spaces in the template
                continue;
            } else {
                if (iter.index-index<1) {
                    return 0;   // no ws found
                }
            }
        } else {
            if (!SkipChar(iter, spec[i])) {
                return 0;
            }
        }
    }
    return !hasfield || nfield > 0;
}

// -----------------------------------------------------------------------------

static TimeStruct SecsToTs(i64 secs, i64 nsecs) {
    TimeStruct ret;
    ret.tm_neg = secs < 0 || nsecs < 0;
    secs = algo::Abs(secs);
    ret.tm_nsec  = int(algo::Abs(nsecs));
    ret.tm_sec   = int(secs % 60);
    secs        /= 60;
    ret.tm_min   = int(secs % 60);
    secs        /= 60;
    ret.tm_hour  = int(secs);
    return ret;
}

TimeStruct algo::ToTimeStruct(UnDiff   U) {
    return SecsToTs(U.value / UNTIME_PER_SEC  , U.value % UNTIME_PER_SEC  );
}
TimeStruct algo::ToTimeStruct(UnixDiff U) {
    return SecsToTs(U.value, 0);
}

algo::UnixDiff algo::ToUnixDiff(const TimeStruct &S) {
    return UnixDiff(i64_NegateIf(i64(S.tm_hour) * SECS_PER_HOUR  + i64(S.tm_min) * SECS_PER_MIN + i64(S.tm_sec),S.tm_neg));
}

algo::UnDiff algo::ToUnDiff(const TimeStruct &S) {
    return UnDiff(i64_NegateIf((i64(S.tm_hour) * SECS_PER_HOUR   + i64(S.tm_min) * SECS_PER_MIN + i64(S.tm_sec)) * UNTIME_PER_SEC   + i64(S.tm_nsec),S.tm_neg));
}

// -----------------------------------------------------------------------------

const algo::UnixTime algo::LocalDate(UnixTime in) {
    struct tm t = GetLocalTimeStruct(in);
    t.tm_hour   = 0;
    t.tm_min    = 0;
    t.tm_sec    = 0;
    t.tm_isdst  = -1;
    return ToUnixTime(TimeStruct(t));
}

// -----------------------------------------------------------------------------

TimeStruct algo::GetLocalTimeStruct(UnixTime U) {
    const time_t secs = U.value;
    TimeStruct ret;
    localtime_r(&secs, &ret);
    return ret;
}

// -----------------------------------------------------------------------------

TimeStruct algo::GetLocalTimeStruct(UnTime U) {
    time_t secs  = time_t(U.value / UNTIME_PER_SEC);
    int    nsecs = int(U.value % UNTIME_PER_SEC);
    // correct negative value
    if (nsecs<0) {
        --secs;
        nsecs += UNTIME_PER_SEC;
    }
    TimeStruct ret;
    ret.tm_nsec = nsecs;
    localtime_r(&secs, &ret);
    return ret;
}

// -----------------------------------------------------------------------------

const algo::UnTime algo::LocalDate(UnTime in) {
    TimeStruct t = GetLocalTimeStruct(in);
    t.tm_hour   = 0;
    t.tm_min    = 0;
    t.tm_sec    = 0;
    t.tm_nsec   = 0;
    t.tm_isdst  = -1;
    return ToUnTime(t);
}

algo::UnDiff algo::StripDate(UnTime t) {
    return t - LocalDate(t);
}

// -----------------------------------------------------------------------------

algo::TimeStruct algo::GetGMTimeStruct(algo::UnTime U) {
    time_t secs  = time_t(U.value / UNTIME_PER_SEC);
    int    nsecs = int(U.value % UNTIME_PER_SEC);
    // correct negative value
    if (nsecs<0) {
        --secs;
        nsecs += UNTIME_PER_SEC;
    }
    TimeStruct ret;
    ret.tm_nsec = nsecs;
    gmtime_r(&secs, &ret);
    return ret;
}

// Return the instant that the local date and time of S name, or the zero time when S
// names no date.  A repeated or skipped local time reads the same in every process
// (GetLocalSecs).
algo::UnixTime algo::ToUnixTime(const TimeStruct &S) {
    UnixTime ret;
    i64 secs = GetLocalSecs(S);
    if (secs != -1) {
        ret.value = secs;
    }
    return ret;
}

// Return the instant that the local date, time and nanoseconds of S name, or the zero
// time when S names no date.  A repeated or skipped local time reads the same in every
// process (GetLocalSecs).
algo::UnTime algo::ToUnTime(const TimeStruct &S) {
    UnTime ret;
    i64 secs = GetLocalSecs(S);
    if (secs != -1) {
        ret.value = secs * UNTIME_PER_SEC + S.tm_nsec;
    }
    return ret;
}

// -----------------------------------------------------------------------------

static const char *weekdays_names[] = {
    "Sun","Mon","Tue","Wed","Thu","Fri","Sat"
};

// empty string -> 0; invalid weekday -> -1; other weekdays map to 0..6, compatible with
// struct tm's tm_wday
int algo::GetWeekday(strptr wday){
    rep_(i,_array_count(weekdays_names)) {
        if (StrEqual(wday, weekdays_names[i],false)) return i;
    }
    return -1;
}

const strptr algo::GetWeekdayName(int index){
    return LIKELY(u32(index) < u32(_array_count(weekdays_names))) ? weekdays_names[index] : strptr();
}
static const char *month_names[] = {
    "January","February","March","April","May","June","July","August","September","October","November","December",
};
static const int month_days[] = {
    31,29,31,30,31,30,31,31,30,31,30,31
};
int algo::GetMonthZeroBased(strptr month) {
    rep_(i,_array_count(month_names)) {
        strptr m = month_names[i];
        if (elems_N(month) <= elems_N(m) && StartsWithQ(m, month,false)) {
            return i;
        }
    }
    return -1;
}

int algo::GetWholeMonthZeroBased(strptr s) {
    rep_(i,_array_count(month_names)) {
        strptr m = month_names[i];
        if (StartsWithQ(s, m, false)) {
            return i;
        }
    }
    return -1;
}

// Return the abbreviated month name (Jan, Feb, ...) for zero-based INDEX; empty when
// out of range.
const strptr algo::GetMonthNameZeroBased(int index) {
    return LIKELY(u32(index) < u32(_array_count(month_names))) ? strptr(month_names[index]) : strptr();
}

const strptr algo::GetMonthNameZeroBasedShort(int index) {
    return u32(index) < u32(_array_count(month_names)) ? strptr((char*)month_names[index],3) : strptr();
}

// -----------------------------------------------------------------------------

// DateCache -- Roughly 200x faster LocalDate
const algo::UnTime algo::DateCache_LocalDate(algo::DateCache &dc, UnTime in) {
    if (!(in.value >= dc.min.value && in.value < dc.max.value)) {
        UnTime date = LocalDate(in);
        dc.min = date;
        // Some days have 23 hours, so let the cache be slow in the last hour of the short day
        // (a Saturday anyway)
        dc.max.value = date.value + UNTIME_PER_SEC * SECS_PER_HOUR * 23;
    }
    return dc.min;
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------

algo::UnTime algo::ToUnTime(WTime s) {
    const i64 multiplier = algo::UNTIME_PER_SEC / WTIME_PER_SEC;
    const i64 upper_bound = LLONG_MAX / multiplier + WTIME_OFFSET;
    const i64 lower_bound = WTIME_OFFSET;
    i64 result = LLONG_MAX;
    if (s.value < lower_bound) {
        result = 0;
    } else if (s.value <= upper_bound) {
        result = (s.value - WTIME_OFFSET) * multiplier;
    }
    return UnTime(result);
}

// Set OUT to the instant at NANOS nanoseconds into Julian day JULIAN, the form of an INT96
// timestamp of Parquet (old Spark and Impala writers).  Return false, OUT unchanged, for
// NANOS outside one day or a day past the roughly 292 years an i64 of ns spans.
bool algo::JulianToUnTime(i64 julian, i64 nanos, algo::UnTime &out) {
    // 2440588 is the Julian day of the Unix epoch; i64 nanoseconds span 106751 days
    i64 day = julian - 2440588;
    i64 dayns = i64(86400) * algo::UNTIME_PER_SEC;
    bool ok = day > -106751 && day < 106751 && nanos >= 0 && nanos < dayns;
    if (ok) {
        out = algo::UnTime(day * dayns + nanos);
    }
    return ok;
}

// -----------------------------------------------------------------------------

algo::UnTime algo::ParseUnTime(StringIter &s, const algo::strptr spec) {
    TimeStruct ts;
    const bool ok = algo::TimeStruct_Read(ts, s, spec);
    if(ok == false) {
        return {};
    }
    return ToUnTime(ts);
}
algo::UnTime algo::ParseUnTime(const algo::strptr& s, const algo::strptr spec) {
    StringIter si(s);
    return ParseUnTime(si, spec);
}

// -----------------------------------------------------------------------------

// Set the TZ environment variable to ZONE and notify the C runtime.
void algo::SetTz(strptr zone) {
#ifdef WIN32
    putenv(Zeroterm(tempstr() << algo_lib::dev_envvar_TZ << "=" << zone));
    _tzset();
#else
    setenv(algo_lib::dev_envvar_TZ,Zeroterm(tempstr() << zone),1);
    tzset();
#endif
}
