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
// Source: java/test/x2/Harness.java
//

package x2;

import java.time.Duration;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;
import java.util.function.Function;
import java.util.function.Predicate;

// A run of the loop on a thread of its own, which a test drives from its own
// thread: call runs a function on the loop's thread and returns its result,
// and next waits for an event.  The handler records every event, after the
// app's handler, if any, has taken it on the loop's thread.
final class Harness implements AutoCloseable {
    // The events of the run, in order, for next to take.
    final LinkedBlockingQueue<Event> events = new LinkedBlockingQueue<>();
    // The functions call runs on the loop's thread.
    private final Input.Queue<Function<Client, Object>> calls = Input.queue((c, fn) -> fn.apply(c));
    private final Thread thread;
    // What Loop.run threw, once it returned; null when it returned normally.
    volatile Throwable end;
    private volatile boolean returned;

    Harness(Options opts) {
        this(opts, null);
    }

    // Run the loop with OPTS on a thread of its own.  APP, when given, takes
    // each event on the loop's thread before the harness records it.
    Harness(Options opts, Handler app, Input... inputs) {
        Input[] all = new Input[inputs.length + 1];
        all[0] = calls;
        System.arraycopy(inputs, 0, all, 1, inputs.length);
        thread = new Thread(() -> {
            try {
                Loop.run(opts, (c, ev) -> {
                    if (app != null) {
                        app.event(c, ev);
                    }
                    events.add(ev);
                }, all);
            } catch (Throwable e) {
                end = e;
            }
            returned = true;
        }, "x2-loop");
        thread.start();
    }

    // Run FN on the loop's thread, as an input function, and return what it
    // returns, waiting up to 5 seconds.  Throws what FN throws.
    @SuppressWarnings("unchecked")
    <T> T call(Function<Client, T> fn) throws Exception {
        CompletableFuture<T> ret = new CompletableFuture<>();
        calls.put(c -> {
            try {
                ret.complete(fn.apply(c));
            } catch (RuntimeException e) {
                ret.completeExceptionally(e);
            }
            return null;
        });
        try {
            return ret.get(5, TimeUnit.SECONDS);
        } catch (java.util.concurrent.ExecutionException e) {
            throw (Exception)e.getCause();
        }
    }

    // The first event of TYPE that WANT accepts within 5 seconds; null when
    // none came.  The events before it are dropped.
    @SuppressWarnings("unchecked")
    <T extends Event> T next(Class<T> type, Predicate<T> want) throws InterruptedException {
        long deadline = System.nanoTime() + 5_000_000_000L;
        T ret = null;
        while (ret == null && System.nanoTime() < deadline) {
            Event ev = events.poll(100, TimeUnit.MILLISECONDS);
            if (type.isInstance(ev) && want.test((T)ev)) {
                ret = (T)ev;
            }
        }
        return ret;
    }

    <T extends Event> T next(Class<T> type) throws InterruptedException {
        return next(type, e -> true);
    }

    // The first event that comes within WAIT, or null.
    Event poll(Duration wait) throws InterruptedException {
        return events.poll(wait.toMillis(), TimeUnit.MILLISECONDS);
    }

    // Wait up to 5 seconds for the run to return, and return whether it did.
    boolean join() throws InterruptedException {
        thread.join(5000);
        return returned;
    }

    // Leave, unless the run returned, and wait for it to return.
    @Override
    public void close() {
        if (!returned) {
            calls.put(c -> c.leave());
        }
        try {
            join();
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }
}
