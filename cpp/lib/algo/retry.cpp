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
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/retry.cpp -- retry_curs
//

#include "include/algo.h"

// Return the time since the loop began, as text for a log line, such as 2.3s.
static tempstr ElapsedText(double elapsed) {
    tempstr ret;
    algo::double_PrintPrec(elapsed, ret, 1, false, false);
    ret << "s";
    return ret;
}

// Turn the verbose log category back on if CURS turned it off.  A nested loop finds it
// already off and leaves the restore to the outer loop.
void algo::retry_curs_Unmute(algo::retry_curs &curs) {
    if (curs.mute) {
        algo_lib_logcat_verbose.enabled = true;
        curs.mute = false;
    }
}

// Begin a retry loop with a WAIT_SEC budget in CURS; callers scale WAIT_SEC (for a
// slow-build factor) and the cursor uses it as given.  FAILOK picks what exhaustion
// means: by default the last comment is raised as the failure (the condition was
// mandatory); with FAILOK the loop ends and logs the last comment once.
void algo::retry_curs_Reset(algo::retry_curs &curs, double wait_sec, bool failok DFLTVAL(false)) {
    curs.accept = false;
    curs.failok = failok;
    curs.deadline_sec = wait_sec;
    curs.t0 = algo::CurrUnTime();
    curs.niter = 0;
    curs.nsec = 0;
    ch_RemoveAll(curs.comment);
    ch_RemoveAll(curs.prev_comment);
}

// Return true while the body of CURS has not accepted and the budget is unspent.  One
// attempt always runs.  The comment is cleared before each attempt so the body just
// appends.
// The body runs with the verbose log category off, so a body polling a command five
// times a second does not bury the comment under fifty identical command lines;
// retry_curs_Next restores it.
// When the loop ends, a verbose run logs the verdict: accept, proceed (budget spent
// under failok) or giveup.  A failok loop logs its verdict and last comment even when
// not verbose.  A loop without failok that spends its budget raises the last comment.
bool algo::retry_curs_ValidQ(algo::retry_curs &curs) {
    double elapsed = ToSecs(algo::CurrUnTime() - curs.t0);
    bool verbose = algo_lib::_db.cmdline.verbose;
    bool expired = !curs.accept && curs.niter > 0 && elapsed >= curs.deadline_sec;
    bool ret = !curs.accept && !expired;
    if (ret) {
        ch_RemoveAll(curs.comment);
        curs.mute = algo_lib_logcat_verbose.enabled;
        algo_lib_logcat_verbose.enabled = false;
    } else if (verbose || (expired && curs.failok)) {
        tempstr out;
        out << "algo.retry"
            << Keyval("verdict", curs.accept ? "accept" : curs.failok ? "proceed" : "giveup")
            << Keyval("niter", curs.niter)
            << Keyval("elapsed", ElapsedText(elapsed));
        if (!verbose) {
            // a verbose run has logged this comment already, on the line where it appeared
            out << Keyval("comment", curs.comment);
        }
        prlog(out);
    }
    vrfy(!expired || curs.failok, tempstr() << "retry: gave up after " << curs.niter << " tries over "
         << curs.deadline_sec << "s: " << curs.comment);
    return ret;
}

// Turn verbose back on after the body of CURS, count the attempt, log its comment when
// verbose, and sleep one poll interval before the next try (skipped once accepted).
// A settling wait evaluates one condition five times a second, so the log carries a
// line only when the comment differs from the previous one, with the time since the
// loop began and a dot for each second between.
void algo::retry_curs_Next(algo::retry_curs &curs) {
    algo::retry_curs_Unmute(curs);
    curs.niter++;
    if (algo_lib::_db.cmdline.verbose) {
        double elapsed = ToSecs(algo::CurrUnTime() - curs.t0);
        i32 sec = i32(elapsed);
        if (curs.niter == 1 || curs.comment != curs.prev_comment) {
            prlog("algo.retry"
                  << Keyval("elapsed", ElapsedText(elapsed))
                  << Keyval("iter", curs.niter)
                  << Keyval("comment", curs.comment));
            curs.prev_comment = curs.comment;
        } else if (sec > curs.nsec) {
            algo::PrlogDot(sec - curs.nsec);
        }
        curs.nsec = sec;
    }
    // The pause doubles from 20 ms to 200 ms, so a condition that holds soon is seen within
    // tens of milliseconds and a long wait polls at most five times a second.
    if (!curs.accept) {
        usleep(u32(20000) << i32_Min(curs.niter - 1, 3));
    }
}

// The cursor CURS is itself the handle the body reads and writes; return it.
algo::retry_curs &algo::retry_curs_Access(algo::retry_curs &curs) {
    return curs;
}
