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
// Source: java/x2/AdminLost.java
//

package x2;

// A command whose connection was lost before the gateway answered.  The command
// may have run, and a create or an ACL edit is safe to send again.
public final class AdminLost extends X2Exception {
    private static final long serialVersionUID = 1L;

    AdminLost(Event event) {
        super(Kind.CLOSED, "the connection was lost before the command ended", event);
    }
}
