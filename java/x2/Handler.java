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
// Source: java/x2/Handler.java
//

package x2;

// The app's handler of the events of a run (Loop.run).
@FunctionalInterface
public interface Handler {
    // Take EV, the next event of the x2cli library, on the loop's thread.  The
    // loop calls this once per event, in the library's order, and takes no
    // other input until it returns.  The handler makes requests through C,
    // whose calls return at once, and the events those requests cause come
    // after this call returns.  It never blocks: work that waits runs on
    // another thread and reaches the loop as an Input.  An exception it throws
    // ends the run, and Loop.run throws it.
    void event(Client c, Event ev);
}
