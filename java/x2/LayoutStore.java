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
// Source: java/x2/LayoutStore.java
//

package x2;

import gen.x2;
import port.lib_x2prot;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

// The store of the openacr layouts of an app's messages, which it puts on
// /sys/schema and registers with the cluster, as x2write -payload:layout
// does.  The office gives a layout a type number only once /sys/schema holds
// it, so the store waits for its records to commit at the cluster's acklevel
// before it registers them.  Writing /sys/schema is an operator's grant, so a
// store whose principal lacks it registers the layouts an operator stored
// there.
// The app then hears Appmsg for each layout, and publishes its messages once
// the layout has its number.  Hand the store every event of the client
// (handle), and act on the events it returns.
public final class LayoutStore {
    private final List<String> text = new ArrayList<>();
    private final List<byte[]> record = new ArrayList<>(); // the /sys/schema record of each layout
    private long openId = -1;
    private long fetchId = -1; // the fetch of /sys/schema's last record at the cluster's acklevel
    private boolean fetched; // the fetch delivered the record
    private boolean openSent;
    private long sid = -1; // /sys/schema's write handle, from the open's answer
    private int acklevel; // the cluster's acklevel, from the login
    private boolean registered; // the records committed, and the layouts are registered

    // A store of the layouts TEXT, each the canonical text of an openacr
    // layout, such as the OPENACR constant of a Java codec.  A text whose first
    // row is no gendb.msg row is an IllegalArgumentException.
    public LayoutStore(String... text) {
        for (String t : text) {
            lib_x2prot.Msg msg = lib_x2prot.readMsg(lib_x2prot.getOpenacrFirstRow(t));
            if (msg == null) {
                throw new IllegalArgumentException("x2: a layout's first row is no gendb.msg row");
            }
            x2.SchemaMsg schema = new x2.SchemaMsg();
            schema.kind.value = x2.Schemakind.openacr;
            schema.name = msg.ctype.getBytes(StandardCharsets.UTF_8);
            schema.text = t.getBytes(StandardCharsets.UTF_8);
            x2.KeyedMsg keyed = new x2.KeyedMsg();
            byte[] id = lib_x2prot.getSchemaId(x2.Schemakind.openacr, msg.ctype, t);
            keyed.key = lib_x2prot.schemaIdText(id).getBytes(StandardCharsets.UTF_8);
            keyed.payload = frame(schema);
            this.text.add(t);
            record.add(frame(keyed));
        }
    }

    // The wire form of MSG.
    private static byte[] frame(gen.Encode msg) {
        byte[] ret = new byte[msg.size()];
        msg.encode(ret, 0);
        return ret;
    }

    // Take event EV of client C and return the events the app acts on.  The
    // store's own events -- the open of /sys/schema, its refusal, its sync,
    // the records and end of its fetch, and its close -- return none.  The
    // first login opens /sys/schema in lane mode.  The gateway refuses the
    // open to a principal without the grant to write /sys/schema.  When the
    // open ends with no write answer, the store registers every layout without
    // publishing, so the app gets the numbers of the layouts an operator
    // stored.  Each answer of the open publishes every layout from the eof it
    // gives, and syncs.  A sync answer with eof E says only that the records
    // are sequenced.  The office reads a layout through a key query that finds
    // committed records, so the store fetches [E-1, E) at the cluster's
    // acklevel, which delivers the record at E-1 once it commits at that level.
    // That fetch's end with retcode 0, after the record, registers every
    // layout once, and the store lets /sys/schema go.  A fetch that ends
    // otherwise registers nothing.  The reopen that the x2cli library makes
    // then answers the open again, which publishes and syncs again, and the
    // next sync answer fetches again.
    public List<Event> handle(Client c, Event ev) {
        List<Event> ret = new ArrayList<>();
        boolean own = false;
        if (ev instanceof Event.AuthOk a) {
            acklevel = a.acklevel();
            if (!openSent) {
                openSent = true;
                openId = c.newId();
                fetchId = c.newId();
                c.open(openId, "/sys/schema", x2.Openmode.lane, 'A');
            }
        } else if (ev instanceof Event.Opened o && o.rid() == openId) {
            own = true;
            if (o.write() && !registered) {
                sid = o.sid();
                c.publish(sid, o.eof(), record.toArray(new byte[0][]));
                c.sync(sid);
            }
        } else if (ev instanceof Event.GwError g) {
            own = openSent && (g.rid() == openId || g.rid() == fetchId);
        } else if (ev instanceof Event.OpenEnd o) {
            own = o.rid() == openId;
            if (own && sid == -1 && !registered) {
                // the gateway refused the write: register the layouts that
                // /sys/schema holds already
                registered = true;
                for (String t : text) {
                    c.appmsgRegister(t);
                }
            }
        } else if (ev instanceof Event.SyncEnd s) {
            own = openSent && s.sid() == sid;
            if (own && s.why() == x2.UASyncEndMsg.why_answered && !registered && s.eof() == 0) {
                // /sys/schema holds nothing after the publish, so the gateway
                // took no record; registering lets the office's refusal reach
                // the app through Appmsg
                registered = true;
                for (String t : text) {
                    c.appmsgRegister(t);
                }
                c.closeOpen(openId);
            } else if (own && s.why() == x2.UASyncEndMsg.why_answered && !registered) {
                // a fetch still out from an earlier sync goes on, since the
                // x2cli library refuses this one in use, and its end registers
                x2.FetchFlags flags = new x2.FetchFlags();
                flags.set_acklevel(acklevel);
                if (c.fetch(fetchId, sid, s.eof() - 1, s.eof(), flags.value) == null) {
                    fetched = false;
                }
            }
        } else if (ev instanceof Event.Records r) {
            own = openSent && r.rid() == fetchId;
            fetched = fetched || own;
        } else if (ev instanceof Event.Gap g) {
            own = openSent && g.rid() == fetchId;
        } else if (ev instanceof Event.FetchEnd f) {
            own = openSent && f.rid() == fetchId;
            if (own && f.retcode() == 0 && fetched && !registered) {
                registered = true;
                for (String t : text) {
                    c.appmsgRegister(t);
                }
                c.closeOpen(openId);
            }
        } else if (ev instanceof Event.WriteEnd w) {
            own = w.rid() == openId;
        } else if (ev instanceof Event.Closed cl) {
            own = openSent && cl.sid() == sid;
        } else if (ev instanceof Event.Rejected r) {
            own = openSent && r.sid() == sid;
        }
        if (!own) {
            ret.add(ev);
        }
        return ret;
    }
}
