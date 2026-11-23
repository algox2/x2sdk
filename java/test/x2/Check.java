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
// Target: jlib_x2cli (custom) -- The Java client of X2: the x2cli library, its loop, its tools and its tests
// Source: java/test/x2/Check.java
//

package x2;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

// Checks that the tests share, and the records of a source.
final class Check {
    private Check() {
    }

    static int nfail;

    // Print WHAT as a check that passed when COND holds, and count a failure
    // otherwise.
    static void ok(boolean cond, String what) {
        System.out.println((cond ? "ok   " : "FAIL ") + what);
        if (!cond) {
            nfail++;
        }
    }

    // Record I of a source named TAG.
    static byte[] rec(String tag, int i) {
        return (tag + "-" + i).getBytes(StandardCharsets.UTF_8);
    }

    // Records 0 to N-1 of a source named TAG.
    static List<byte[]> source(String tag, int n) {
        List<byte[]> ret = new ArrayList<>();
        for (int i = 0; i < n; i++) {
            ret.add(rec(tag, i));
        }
        return ret;
    }

    // TRUE when GOT holds exactly the records WANT, in order.
    static boolean same(List<byte[]> got, List<byte[]> want) {
        boolean ret = got.size() == want.size();
        for (int i = 0; ret && i < got.size(); i++) {
            ret = java.util.Arrays.equals(got.get(i), want.get(i));
        }
        if (!ret) {
            System.out.println("     got " + got.size() + " records, want " + want.size());
        }
        return ret;
    }
}
