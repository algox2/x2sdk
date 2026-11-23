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
// Source: java/x2/X2Exception.java
//

package x2;

import java.io.IOException;

// A failure that ends a run of the loop.  Its kind says what went wrong, so a
// program acts on the kind and prints the message: REFUSED is the gateway
// saying no to a login, an open or a record; PROTOCOL is a gateway that broke
// the protocol or refuses this client's protocol version or signature; CLOSED is a client whose gateways
// could not be reached, or a stream the gateway closed.  Loop.run throws one
// for an x2cli library that ended for any reason but the app's leave, and an
// app passes one to Client.fail for a refusal it ends the run on.
public class X2Exception extends IOException {
    private static final long serialVersionUID = 1L;

    // What went wrong.
    public enum Kind {
        REFUSED,
        PROTOCOL,
        CLOSED
    }

    private final Kind kind;
    private final transient Event event;

    public X2Exception(Kind kind, String message) {
        this(kind, message, null);
    }

    // A failure of KIND that EVENT carried.
    public X2Exception(Kind kind, String message, Event event) {
        super("x2: " + kind.name().toLowerCase() + ": " + message);
        this.kind = kind;
        this.event = event;
    }

    // The kind of this failure.
    public Kind kind() {
        return kind;
    }

    // The event that carried the failure: a Rejected record, a stream's
    // Closed, a GwError, a WriteEnd, a SyncEnd, or the Ended of the x2cli
    // library; null for none.  A tool that prints the C++ tool's line for a
    // refusal reads it here.
    public Event event() {
        return event;
    }
}
