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
// Source: java/x2/Options.java
//

package x2;

import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.StandardSocketOptions;
import java.nio.channels.SocketChannel;
import java.time.Duration;

// What Loop.run dials, as whom, and what it tells the x2cli library.  Set the
// fields directly or through the chained setters.
public final class Options {
    // Opens the channel of one dial: a test may hand the loop a channel of its
    // own, or refuse the dial with an IOException.
    @FunctionalInterface
    public interface Dialer {
        // Open a SocketChannel to ADDR, and begin its connect or leave it to the
        // loop.  The loop makes the channel non-blocking and finishes the
        // connect.  An IOException is a failed dial, and its text is the
        // error that the events of the transport carry.
        SocketChannel dial(InetSocketAddress addr) throws IOException;
    }

    // The gateways' x2 ports as host:port, separated by commas.  Each dial
    // takes the gateway after the one dialed last, the first dial gateway 0.
    // An empty host, as in :12001, is this host.
    public String gw = "";
    // A bearer token <id>.<secret>; empty logs in with no credentials.
    public String token = "";
    // The cluster a gateway must announce in its connect answer before the
    // token goes out; a gateway that announces another ends the run
    // (Unauthorized, with Ended's intended and announced).  Empty checks none.
    public String env = "";
    // Ask for heartbeats; granted, the x2cli library beats once a second and
    // drops a connection whose gateway is silent for the deadline the gateway
    // granted in its connect answer, 10 seconds by default.  hbtimeout is the
    // gateway's idle drop to ask for, in seconds; 0 keeps the gateway's.
    public boolean heartbeat = true;
    public long hbtimeout;
    // Ask for pubcredit; the x2cli library then refuses a publish that does not
    // fit (x2.Refusal.why_no_room), and Event.PubRoom says when to publish
    // again.
    public boolean pubcredit;
    // Passes over the gateways per outage before the x2cli library ends; 0
    // dials each once per outage.  The dial before the first login spends the
    // same budget.  At most 2^32-1, which never gives up.
    public long connMaxRetry = 0xffffffffL;
    // The least time between two dials of one gateway; zero dials at once.
    public Duration connBackoff = Duration.ofSeconds(1);
    // The time a dial has to answer; zero waits as long as it takes.
    public Duration connTimeout = Duration.ofSeconds(10);
    // The filesystem id the cluster must name, as 32 hex digits or the dashed
    // uuid form; empty takes the first one a gateway names.
    public String fsid = "";
    // The proc id of the app's request ids, nonzero.  The default is
    // proctype x2write.
    public long procId = 12L << 24;
    // How often the loop moves the x2cli library's clock: the resolution of
    // the heartbeat, the dial backoff and the dial deadline.
    public Duration tick = Duration.ofMillis(50);
    // The bytes the loop holds for the gateway, not yet written to the
    // connection, past which it takes no input until the connection takes them.
    public long sendQueue = 4L << 20;
    // Opens each dial's channel; null dials TCP.
    public Dialer dialer;
    // Print every frame to and from the gateway to stderr.
    public boolean trace;

    public Options() {
    }

    public Options(String gw) {
        this.gw = gw;
    }

    public Options gw(String v) {
        gw = v;
        return this;
    }

    public Options token(String v) {
        token = v;
        return this;
    }

    public Options env(String v) {
        env = v;
        return this;
    }

    public Options heartbeat(boolean v) {
        heartbeat = v;
        return this;
    }

    public Options pubcredit(boolean v) {
        pubcredit = v;
        return this;
    }

    public Options connMaxRetry(long v) {
        connMaxRetry = v;
        return this;
    }

    public Options connBackoff(Duration v) {
        connBackoff = v;
        return this;
    }

    // The 16 bytes of fsid, all zero when it is empty or malformed.
    byte[] fsidBytes() {
        String hex = fsid.replace("-", "");
        byte[] ret = new byte[16];
        if (hex.matches("[0-9a-fA-F]{32}")) {
            for (int i = 0; i < 16; i++) {
                ret[i] = (byte)Integer.parseInt(hex.substring(2 * i, 2 * i + 2), 16);
            }
        }
        return ret;
    }

    // Open a TCP channel to ADDR and begin its connect, without waiting.
    static SocketChannel dialTcp(InetSocketAddress addr) throws IOException {
        SocketChannel ret = SocketChannel.open();
        try {
            ret.configureBlocking(false);
            ret.setOption(StandardSocketOptions.TCP_NODELAY, true);
            ret.connect(addr);
        } catch (IOException | RuntimeException e) {
            ret.close();
            throw e;
        }
        return ret;
    }
}
