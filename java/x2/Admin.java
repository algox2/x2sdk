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
// Source: java/x2/Admin.java
//

package x2;

import gen.x2;
import port.algo_lib;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

// Creates path entries and edits their ACLs with the cluster commands that
// x2cli sends: path -create and acl.  It runs in the loop beside the app, as
// txt/rule/sdk.md places a type that keeps state for the app.  Each call sends
// one command through Client.send under the request id the app picks, and
// returns at once.  The app hands every event to handle, which returns the
// commands that the event ended, each with the gateway's verdict.
//
// A create of a name that is already there succeeds, so an app whose token may
// create can create its streams on every AuthOk; a read-only token is refused
// even then.  A lost connection ends every command in flight
// with AdminLost, since the gateway drops the answer with the connection.
public final class Admin {
    // A command in flight: its line, the stderr text the gateway returned for
    // it, and the status of its x2rest.Cmdstat footer.
    private static final class Cmd {
        final String line;
        final StringBuilder stderr = new StringBuilder();
        int status;

        Cmd(String line) {
            this.line = line;
        }
    }

    private final Map<Long, Cmd> cmd = new HashMap<>();

    // Create the stream PATH, under request id ID.
    public x2.Refusal createStream(Client c, long id, String path) {
        return send(c, id, "path " + algo_lib.ssimVal(path) + " -create");
    }

    // Create the directory PATH, under request id ID.
    public x2.Refusal createDir(Client c, long id, String path) {
        return send(c, id, "path " + algo_lib.ssimVal(path) + " -create -t:dir");
    }

    // Create the directory PATH holding NPART partition streams, which a
    // directory open reads as one partitioned stream, under request id ID.
    public x2.Refusal createPart(Client c, long id, String path, int npart) {
        return send(c, id, "path " + algo_lib.ssimVal(path) + " -create -npart:" + Integer.toUnsignedString(npart));
    }

    // Declare the index ADDR, a stream and its index name as <stream>:<index>,
    // over each field of FIELDS, under request id ID.  A field of an app's
    // message is <schemaid>/<field>, the id of its layout and the field's
    // name.  A keyed index is declared on a stream that holds no record yet.
    public x2.Refusal createIndex(Client c, long id, String addr, String... fields) {
        StringBuilder line = new StringBuilder("index ").append(algo_lib.ssimVal(addr)).append(" -create");
        for (String f : fields) {
            line.append(" -field:").append(algo_lib.ssimVal(f));
        }
        return send(c, id, line.toString());
    }

    // Set the rule of principal USER on PATH to PERM, under request id ID.  PERM
    // adds bits with + and takes them away with -, as "+rw" or "-c".  A % in
    // PATH names every entry the pattern matches.
    public x2.Refusal aclAdd(Client c, long id, String path, String user, String perm) {
        return send(c, id, "acl " + algo_lib.ssimVal(path) + " -addperm:" + algo_lib.ssimVal(user + ":" + perm));
    }

    // Remove the rule of principal USER from PATH, under request id ID.
    public x2.Refusal aclDel(Client c, long id, String path, String user) {
        return send(c, id, "acl " + algo_lib.ssimVal(path) + " -delperm:" + algo_lib.ssimVal(user));
    }

    // Read EV and return the commands it ended.  A GUCmdOutputMsg adds to its
    // command's verdict, a GUEndRequestMsg ends the command, and Disconnected
    // and Ended end every command in flight.
    public List<AdminEnd> handle(Event ev) {
        List<AdminEnd> ret = new ArrayList<>();
        if (ev instanceof Event.GwMsg gm) {
            gwMsg(gm.msg(), ret);
        } else if (ev instanceof Event.Disconnected || ev instanceof Event.Ended) {
            for (Long id : cmd.keySet()) {
                ret.add(new AdminEnd(id, new AdminLost(ev)));
            }
            cmd.clear();
        }
        return ret;
    }

    // Send LINE as a UGCmdMsg under ID, and hold the command until its
    // GUEndRequestMsg.  An ID that names a held command is refused why_in_use,
    // and a refused send holds nothing.
    private x2.Refusal send(Client c, long id, String line) {
        x2.Refusal ret;
        if (cmd.containsKey(id)) {
            ret = new x2.Refusal();
            ret.why = x2.Refusal.why_in_use;
        } else {
            x2.UGCmdMsg msg = new x2.UGCmdMsg();
            msg.request_id = c.requestId(id);
            msg.payload = line.getBytes(StandardCharsets.UTF_8);
            byte[] buf = new byte[msg.size()];
            msg.encode(buf, 0);
            ret = c.send(buf);
            if (ret == null) {
                cmd.put(id, new Cmd(line));
            }
        }
        return ret;
    }

    // Read the gateway message FRAME when it answers a held command, and add
    // to ENDED the command it ends.
    private void gwMsg(byte[] frame, List<AdminEnd> ended) {
        int type = -1;
        if (frame.length >= 4) {
            type = (frame[0] & 0xff) | (frame[1] & 0xff) << 8 | (frame[2] & 0xff) << 16 | (frame[3] & 0xff) << 24;
        }
        if (type == x2.GUCmdOutputMsg.TYPE) {
            x2.GUCmdOutputMsg out = x2.GUCmdOutputMsg.decode(frame, 0, frame.length);
            Cmd held = cmd.get(out.request_id.value);
            if (held != null) {
                output(held, new String(out.logcat, StandardCharsets.UTF_8), new String(out.text, StandardCharsets.UTF_8));
            }
        } else if (type == x2.GUEndRequestMsg.TYPE) {
            x2.GUEndRequestMsg end = x2.GUEndRequestMsg.decode(frame, 0, frame.length);
            Cmd held = cmd.remove(end.request_id.value);
            if (held != null) {
                ended.add(new AdminEnd(end.request_id.value,
                    held.status == 0 ? null : new AdminError(held.line, held.status, held.stderr.toString())));
            }
        }
    }

    // Add one GUCmdOutputMsg of log category LOGCAT and text TEXT to CMD: stderr
    // text is kept for the error, and the status of an x2rest.Cmdstat line on
    // stdout is the command's verdict.
    private static void output(Cmd cmd, String logcat, String text) {
        if (logcat.equals("stderr")) {
            cmd.stderr.append(text);
        } else if (logcat.equals("stdout")) {
            for (String line : text.split("\n")) {
                algo_lib.Tuple tup = algo_lib.readTuple(line);
                if (tup.head.equals("x2rest.Cmdstat")) {
                    int status;
                    try {
                        status = Integer.parseInt(tup.get("status"));
                    } catch (NumberFormatException e) {
                        status = -1;
                    }
                    cmd.status = status;
                }
            }
        }
    }
}
