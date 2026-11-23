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
// Source: java/x2/AdminError.java
//

package x2;

// A command that the cluster refused.  line is the command line that Admin
// sent, status the command's status, and text what the cluster printed on
// stderr for it.
public final class AdminError extends X2Exception {
    private static final long serialVersionUID = 1L;

    private final String line;
    private final int status;
    private final String text;

    AdminError(String line, int status, String text) {
        super(Kind.REFUSED, line + ": status " + status + ": " + text.strip());
        this.line = line;
        this.status = status;
        this.text = text;
    }

    // The command line that Admin sent.
    public String line() {
        return line;
    }

    // The status of the command's x2rest.Cmdstat footer.
    public int status() {
        return status;
    }

    // What the cluster printed on stderr for the command.
    public String text() {
        return text;
    }
}
