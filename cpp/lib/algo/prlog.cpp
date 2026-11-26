// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2023 Astra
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
// Source: cpp/lib/algo/prlog.cpp -- prlog macro
//
// -----------------------------------------------------------------------------

#include "include/algo.h"

// Write STR_IN, the text of one log call on LOGCAT stamped TSTAMP, to stdout or stderr
// as LOGCAT says, whatever the filter.  A stream that EscapeTerm marked gets the line
// through strptr_PrintTerm, so a terminal acts on none of its bytes.  A named (non-builtin) category prefixes each
// line with its name, and show_tstamp prefixes the time.  It writes with WriteFile,
// which loops to write all bytes, because some terminals push back and refuse the
// data.
// A failed write is not reported through the log, since the report would meet the
// same failure.  The process ends with a nonzero exit code, because a tool whose
// output was lost has not done its job.
// A run of dots that algo::PrlogDot left open (FDb.dotline) is ended before any other
// line, so no line lands after the dots; a replacement handler takes this on itself.
void algo::PrlogWrite(algo_lib::FLogcat *logcat, algo::SchedTime tstamp, strptr str_in) {
    try {
        algo::Fildes fildes(logcat->stdout ? 1:2);
        // a terminal that EscapeTerm marked shows the line and acts on none of its bytes
        bool escape = logcat->stdout ? algo_lib::_db.escape_stdout : algo_lib::_db.escape_stderr;
        tempstr escaped;
        if (escape) {
            algo::strptr_PrintTerm(str_in, escaped, true);
        }
        strptr str = escape ? strptr(escaped) : str_in;
        bool ok = true;
        if (algo_lib::_db.dotline) {
            // a line logged after a run of progress dots starts on a line of its own
            algo_lib::_db.dotline = false;
            ok = WriteFile(algo::Fildes(1), (u8*)"\n", 1);
        }
        if (algo_lib::_db.show_tstamp || (logcat && !logcat->builtin)) {
            // rich and slow case
            tempstr out;
            algo::UnTime time = algo::CurrUnTime() - algo::UnDiffSecs(double(get_cycles() - tstamp) / get_cpu_hz());
            i64 pos(0);
            i64 start(0);
            while(pos<ch_N(str)) {
                if (str[pos++] == '\n') {
                    // get whole line including eol
                    strptr line = ch_GetRegion(str,start,pos-start);
                    start = pos; // advance to next line
                    if (algo_lib::_db.pending_eol) {
                        out << line;
                        algo_lib::_db.pending_eol = false;
                    } else {
                        // format log line: time logcat: text
                        if (algo_lib::_db.show_tstamp) {
                            UnTime_PrintSpec(time,out,algo_lib::_db.tstamp_fmt);
                        }
                        if (logcat && !logcat->builtin) {
                            out << logcat->logcat <<": ";
                        }
                        out << line;
                    }
                }
            }
            algo_lib::_db.pending_eol = start != pos;
            // write out the temp string with additional annotations
            ok = WriteFile(fildes,(u8*)out.ch_elems,out.ch_n) && ok;
        } else {
            // simple and fast case
            ok = WriteFile(fildes, (u8*)str.elems, i32(str.n_elems)) && ok;
        }
        if (!ok && algo_lib::_db.exit_code == 0) {
            algo_lib::_db.exit_code = 1;
        }
    } catch (...) {
        // coverity UNCAUGHT_EXCEPT -- do not allow this function to throw exception.
    }
}

// -----------------------------------------------------------------------------

// Default prlog handler, called through algo_lib::_db.Prlog, which an application may
// replace: write STR, logged on LOGCAT at TSTAMP, when LogcatFilterQ passes it.  The
// filter runs once per call, so a throttled category counts each call once.
void algo::Prlog(algo_lib::FLogcat *logcat, algo::SchedTime tstamp, strptr str) {
    if (LogcatFilterQ(*logcat,str)) {
        PrlogWrite(logcat,tstamp,str);
    }
}

// -----------------------------------------------------------------------------

// Make Prlog escape each line written to a terminal, so remote text shows and the
// terminal acts on none of its bytes.  The escape is on for stdout and for stderr each
// when that fd is a tty, or for both when FORCE is set; output to a pipe or a file
// keeps its bytes.  A tool that prints bytes a remote party wrote calls this in Main.
void algo_lib::EscapeTerm(bool force) {
    algo_lib::_db.escape_stdout = force || isatty(1);
    algo_lib::_db.escape_stderr = force || isatty(2);
}

// -----------------------------------------------------------------------------

// Enable or disable logcat tracing per trace expression WHAT, a comma-separated list
// of logcat regexes, e.g. a,b,c.  A component may be a pair a:<filter>, where the
// optional regex <filter> may start with ! for a negative match.  Components
// 'timestamps', 'verbose' and 'debug' control those flags.  payload_lim:N is not a
// category: it sets algo_lib::_db.payload_lim, the payload bytes a trace line prints
// before summarizing the rest.
// Every executable applies its -trace option through this function from the generated
// ReadArgv and forwards the expression to the commands it starts.
// Return the number of components that matched something.
int algo_lib::ApplyTrace(algo::strptr what, bool enable DFLTVAL(true)) {
    int nmatch=0;
    for (; what != ""; what=Pathcomp(what, ",LR")) {
        algo::strptr expr=Pathcomp(what,",LL");
        algo::strptr name=Pathcomp(expr,":LL");
        algo::strptr filter=Pathcomp(expr,":LR");
        if (name == "payload_lim") {
            vrfy(i32_ReadStrptrMaybe(algo_lib::_db.payload_lim, filter)
                 , tempstr() << "algo_lib.bad_payload_lim" << Keyval("value", filter));
            nmatch++;
        } else {
            nmatch += algo_lib::ApplyTrace(name,filter,enable);
        }
    }
    return nmatch;
}

// Enable or disable log category NAME with regex FILTER, where a leading ! omits
// matching lines.  Return the number of logcats affected, and mark each changed one
// with algo_lib::_db.clock.
int algo_lib::ApplyTrace(algo::strptr name, algo::strptr filter, bool enable DFLTVAL(true)) {
    int nmatch=0;
    bool negfilter=false;
    if (StartsWithQ(filter,"!")) {
        filter=RestFrom(filter,1);
        negfilter=true;
    }
    algo_lib::Regx name_regx;
    Regx_ReadSql(name_regx,name,true);
    ind_beg(algo_lib::_db_logcat_curs,logcat,algo_lib::_db) {
        if (!logcat.builtin && algo_lib::Regx_Match(name_regx, logcat.logcat)) {
            nmatch++;
            bool changed = false;
            if (enable) {
                logcat.enabled=true;
                changed=true;
                if (filter!="") {
                    Regx_ReadSql((negfilter ? logcat.negfilter : logcat.filter),filter,false);
                }
            } else {
                changed = logcat.enabled;
                logcat.enabled=false;
                algo::Refurbish(logcat.filter);
                algo::Refurbish(logcat.negfilter);
            }
            if (changed) {
                logcat.changed = algo_lib::_db.clock;// mark as changed
                logcat.nmsg=0;// reset message counter
                logcat.suppress=false;// an operator's decision outranks the window in progress
            }
            // update internal flags when logcats are enabled or disabled, so debug and verbose
            // tracing can be selected at runtime with regex filters
            if (&logcat == &algo_lib_logcat_debug) {
                algo_lib::_db.cmdline.debug = logcat.enabled;
            } else if (&logcat == &algo_lib_logcat_verbose2) {
                u8_UpdateMax(algo_lib::_db.cmdline.verbose, logcat.enabled*2);
            } else if (&logcat == &algo_lib_logcat_verbose) {
                u8_UpdateMax(algo_lib::_db.cmdline.verbose, logcat.enabled);
            } else if (&logcat == &algo_lib_logcat_timestamps) {
                algo_lib::_db.show_tstamp = logcat.enabled;
            }
        }
    }ind_end;
    return nmatch;
}

// End LOGCAT's throttle window: lift the suppression, start a fresh count, and report
// how many messages the window turned away.
// Suppression is a flag of its own, never the enabled bit, because enabled is what
// the operator asked for and suppress is what the throttle does this window.  In one
// field, an operator's `trace -update -enabled:N` would last only until this hook
// restored the bit from traffic.
static void LogcatThrottleCheck(algo_lib::FLogcat &logcat) {
    int extra=logcat.nmsg - logcat.maxmsg;
    logcat.suppress=false;
    logcat.nmsg=0;
    if (extra > 0) {
        prlog_cat(logcat,extra<<" more messages suppressed");
    }
}

// Filter STR for output on LOGCAT: it must match FILTER and not NEGFILTER, and an
// empty filter matches all.  ApplyTrace configures both.  With throttling on LOGCAT,
// block the message when more than MAXMSG print within WINDOW secs; the counter
// resets every WINDOW secs.
// The count is of messages this category matched, not printed.  Counting only printed
// ones freezes the count at the cap, so the suppressed tally reads zero and the
// operator is never told the trace is lossy.  TOTMSG counts messages that went out.
bool algo_lib::LogcatFilterQ(algo_lib::FLogcat &logcat, algo::strptr str) {
    bool ret = logcat.enabled
        && (logcat.filter.expr.ch_n==0 || algo_lib::Regx_Match(logcat.filter,str))
        && !algo_lib::Regx_Match(logcat.negfilter,str);
    if (ret && logcat.maxmsg>0) {// check throttle setting
        if (logcat.nmsg==0) {
            // schedule throttle reset
            hook_Set1(logcat.th_throttle, logcat, LogcatThrottleCheck);
            algo_lib::ThScheduleIn(logcat.th_throttle, algo::ToSchedTime(double(logcat.window)));
        }
        logcat.nmsg++;// count number of messages within this window
        // check throttle
        if (logcat.nmsg > logcat.maxmsg) {
            logcat.suppress=true;
        }
    }
    ret = ret && !logcat.suppress;
    if (ret) {
        logcat.totmsg++;// count total messages printed
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Write N progress dots to the stdout log and leave the line open.  Further dots
// continue it.  Any other line logged through the default Prlog ends the run of dots
// first.
void algo::PrlogDot(int n) {
    tempstr dot;
    algo::char_PrintNTimes('.', dot, n);
    algo_lib::_db.dotline = false;
    prlog_(dot);
    algo_lib::_db.dotline = true;
}
