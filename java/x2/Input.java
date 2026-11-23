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
// Source: java/x2/Input.java
//

package x2;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;

// A source of the app's work that the loop takes beside the gateway's events:
// the lines of a reader, or a queue that other threads put items into.  The
// loop hands each item to the app's function for it, on the loop's thread, and
// takes no other input until that function returns.  The app passes its
// inputs to Loop.run.
//
//   Input stdin = Input.lines(System.in, (c, line) -> ..., (c, err) -> ...);
//   Input.Queue<String> q = Input.queue((c, item) -> ...);
//   Loop.run(opts, handler, stdin, q);
//
// A thread other than the loop's only moves items into an input: the reader
// thread of a lines input, or a thread that calls Queue.put.
public abstract class Input {
    // A line of a reader, as LINE, to the function for it, with the client C.
    @FunctionalInterface
    public interface LineFn<T> {
        void line(Client c, T line);
    }

    // The end of a reader: ERR is the read error that ended it, or null at its
    // end of file.
    @FunctionalInterface
    public interface EndFn {
        void end(Client c, IOException err);
    }

    // An item of a queue, to the function for it.
    @FunctionalInterface
    public interface ItemFn<T> {
        void item(Client c, T item);
    }

    // The items not yet taken, in order.
    final BlockingQueue<Object> items;
    // The loop that runs the input, while it runs.
    volatile Loop loop;
    // The loop takes no item while the app holds the input.
    private boolean paused;
    // The loop took the input's last item.
    boolean done;

    Input(BlockingQueue<Object> items) {
        this.items = items;
    }

    // Hold the input while PAUSED is set: the loop takes none of its items
    // until the app releases it.  Call it before the run, or on the loop's
    // thread.  A lines input holds at most a few thousand lines meanwhile, and
    // its reader then waits.
    public final void pause(boolean paused) {
        Loop l = loop;
        if (l != null && Thread.currentThread() != l.thread) {
            throw new IllegalStateException("x2: Input.pause off the loop's thread");
        }
        this.paused = paused;
    }

    // TRUE when the loop may take an item of the input now.
    final boolean readyQ() {
        return !paused && !done && !items.isEmpty();
    }

    // Hand ITEM to the app's function for it, with the client C.
    abstract void take(Client c, Object item);

    // The loop L starts running the input.
    void start(Loop l) {
        loop = l;
    }

    // The run ended: the input's thread, if any, stops.
    void stop() {
        loop = null;
    }

    // Wake the loop for an item put on the input.
    final void wake() {
        Loop l = loop;
        if (l != null) {
            l.wake();
        }
    }

    // The lines of IN, each to LINE as a String decoded as UTF-8, and its end
    // to END.  A line ends at a newline, which it leaves out, and keeps every
    // other byte, a carriage return included.  A last line with no newline is a
    // line too.  The input reads IN on a thread of its own once the run starts.
    public static Input lines(InputStream in, LineFn<String> line, EndFn end) {
        return new Lines(in, (c, b) -> line.line(c, new String(b, StandardCharsets.UTF_8)), end);
    }

    // The lines of IN as lines does, each to LINE as its bytes.
    public static Input rawLines(InputStream in, LineFn<byte[]> line, EndFn end) {
        return new Lines(in, line, end);
    }

    // A queue whose items go to FN, in the order other threads put them.
    public static <T> Queue<T> queue(ItemFn<T> fn) {
        return new Queue<>(fn);
    }

    // A queue that other threads feed with put.
    public static final class Queue<T> extends Input {
        private final ItemFn<T> fn;

        Queue(ItemFn<T> fn) {
            super(new LinkedBlockingQueue<>());
            this.fn = fn;
        }

        // Put ITEM on the queue, from any thread; it never waits.  The loop hands
        // it to the queue's function after the items put before it.
        public void put(T item) {
            items.add(item);
            wake();
        }

        @Override
        @SuppressWarnings("unchecked")
        void take(Client c, Object item) {
            fn.item(c, (T)item);
        }
    }

    // The lines of a reader.
    static final class Lines extends Input {
        // The end of the reader, with its error or null.
        private record End(IOException err) {
        }

        // The most lines that wait for the loop before the reader waits.
        static final int MAXLINES = 4096;

        private final InputStream in;
        private final LineFn<byte[]> line;
        private final EndFn end;
        private volatile boolean stopped;

        Lines(InputStream in, LineFn<byte[]> line, EndFn end) {
            super(new LinkedBlockingQueue<>(MAXLINES));
            this.in = in;
            this.line = line;
            this.end = end;
        }

        @Override
        void start(Loop l) {
            super.start(l);
            Thread t = new Thread(this::readLoop, "x2-lines");
            t.setDaemon(true);
            t.start();
        }

        @Override
        void stop() {
            stopped = true;
            super.stop();
        }

        @Override
        void take(Client c, Object item) {
            if (item instanceof End e) {
                done = true;
                end.end(c, e.err());
            } else {
                line.line(c, (byte[])item);
            }
        }

        // The reader thread: put each line of IN on the input, then its end.
        // A read error drops the partial line, since a cut record is worse than
        // a missing one.
        private void readLoop() {
            byte[] buf = new byte[1 << 16];
            ByteArrayOutputStream cur = new ByteArrayOutputStream();
            IOException err = null;
            try {
                for (int n = in.read(buf); n >= 0 && !stopped; n = in.read(buf)) {
                    int from = 0;
                    for (int i = 0; i < n; i++) {
                        if (buf[i] == '\n') {
                            cur.write(buf, from, i - from);
                            put(cur.toByteArray());
                            cur.reset();
                            from = i + 1;
                        }
                    }
                    cur.write(buf, from, n - from);
                }
            } catch (IOException e) {
                err = e;
            }
            if (err == null && cur.size() > 0) {
                put(cur.toByteArray());
            }
            put(new End(err));
        }

        // Put ITEM on the input, waiting while it is full, until the run stops.
        private void put(Object item) {
            boolean taken = false;
            try {
                while (!taken && !stopped) {
                    taken = items.offer(item, 100, TimeUnit.MILLISECONDS);
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                stopped = true;
            }
            if (taken) {
                wake();
            }
        }
    }
}
