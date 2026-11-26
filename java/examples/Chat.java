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
// Source: java/examples/Chat.java
//

// chat is a chat room on one X2 stream.  It prints the room's history, then
// follows the room and prints each message as it arrives, while it publishes
// each line you type as "<name>: <line>".  When its input ends it waits until
// every message it sent has come back on the room, so the room it printed ends
// with its own last message, and exits.
//
// Usage: java -cp <classes> Chat --gw host:port --name alice [--room path] [--token t]
//
// The chat creates the room's stream when it is missing.

import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.PrintStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;

import gen.x2;
import x2.Admin;
import x2.AdminEnd;
import x2.AdminLost;
import x2.Client;
import x2.Event;
import x2.Handler;
import x2.Input;
import x2.Loop;
import x2.Message;
import x2.Options;
import x2.X2Exception;

public final class Chat implements Handler {
    // The request ids of the room's open, of its fetch and of its create.
    static final long OPEN = 1;
    static final long FETCH = 2;
    static final long CREATE = 3;

    private final String room;
    private final String name;
    private final PrintStream out = new PrintStream(new FileOutputStream(FileDescriptor.out), false, StandardCharsets.UTF_8);

    // Creates the room, and the create went out.
    private final Admin admin = new Admin();
    private boolean createSent;
    // The room's id once its first Opened came, and the
    // room's eof then: a message below it is history, which this chat never
    // counts as one of its own, even when its text is the same.
    private boolean opened;
    private long sid;
    private long historyEnd;
    // The seqno this chat publishes its next message at: the eof of the latest
    // Opened, moved past every message it publishes.
    private long next;
    // The messages typed and not yet published, and the ones published that
    // have not come back on the room, each in the order it was typed.
    private final ArrayDeque<String> unsent = new ArrayDeque<>();
    private final ArrayDeque<String> pending = new ArrayDeque<>();
    // The input ended.
    private boolean inputEnded;

    Chat(String room, String name) {
        this.room = room;
        this.name = name;
    }

    // Read the options, and run the chat on the loop until its input ended and
    // its messages came back, or until the run fails.
    public static void main(String[] argv) throws Exception {
        String gw = "", room = "/public/chat", name = "", token = "";
        for (int i = 0; i < argv.length; i++) {
            String opt = argv[i].replaceFirst("^--?", "");
            String val = i + 1 < argv.length ? argv[i + 1] : null;
            switch (opt) {
                case "gw" -> gw = val;
                case "room" -> room = val;
                case "name" -> name = val;
                case "token" -> token = val;
                default -> fail(2, "unknown option " + argv[i]);
            }
            if (val == null) {
                fail(2, argv[i] + " needs a value");
            }
            i++;
        }
        if (name.isEmpty()) {
            fail(2, "--name is required");
        }
        Options opts = new Options(gw);
        opts.token = token;
        Chat chat = new Chat(room, name);
        try {
            Loop.run(opts, chat, Input.lines(System.in, chat::line, chat::end));
        } catch (X2Exception e) {
            chat.out.flush();
            fail(1, e.getMessage());
        }
        chat.out.flush();
        System.exit(0);
    }

    // Take one event of the room.
    @Override
    public void event(Client c, Event ev) {
        for (AdminEnd end : admin.handle(ev)) {
            created(c, end);
        }
        if (ev instanceof Event.AuthOk && !createSent) {
            // a create leaves a room that exists as it is, so every member
            // creates the room it joins, and opens it when the create ends
            createSent = true;
            check(c, admin.createStream(c, CREATE, room));
        } else if (ev instanceof Event.Opened o && o.rid() == OPEN) {
            roomOpened(c, o);
        } else if (ev instanceof Event.Records r && r.rid() == FETCH) {
            for (Message m : r.messages(sid)) {
                String text = new String(m.data(), StandardCharsets.UTF_8);
                out.println(shown(text));
                if (Long.compareUnsigned(m.seq, historyEnd) >= 0 && text.equals(pending.peek())) {
                    pending.poll();
                }
            }
            out.flush();
            leaveWhenDone(c);
        } else if (ev instanceof Event.WriteEnd w) {
            c.fail(new X2Exception(X2Exception.Kind.CLOSED, room + ": the gateway ended the write role, reason "
                + w.closereason() + " " + w.reason() + " " + w.text(), w));
        } else if (ev instanceof Event.FetchEnd e && e.rid() == FETCH) {
            c.fail(new X2Exception(X2Exception.Kind.CLOSED, room + ": the read of the room ended: " + e.text(), e));
        } else if (ev instanceof Event.GwError g && (g.rid() == OPEN || g.rid() == FETCH)) {
            c.fail(new X2Exception(X2Exception.Kind.REFUSED, room + ": gateway reason " + g.reason() + ": " + g.text(), g));
        } else if (ev instanceof Event.PubRoom) {
            publish(c);
        }
    }

    // Opened, the first and after each lost connection.  The first records
    // where the history ends and reads the room from its first message on,
    // following its tail.  Every one sets NEXT to the eof it reports.  The
    // messages that have not come back may or may not have landed before the
    // connection dropped, and the eof counts the other members' messages as
    // well.  So they go out again, and a message that did land appears twice,
    // which a chat room can live with.
    private void roomOpened(Client c, Event.Opened o) {
        if (!opened) {
            opened = true;
            sid = o.sid();
            historyEnd = o.eof();
            x2.FetchFlags flags = new x2.FetchFlags();
            flags.set_acklevel(1);
            check(c, c.fetch(FETCH, sid, 0, Client.TAIL, flags.value));
        }
        next = o.eof();
        while (!pending.isEmpty()) {
            unsent.addFirst(pending.pollLast());
        }
        publish(c);
    }

    // A line of the input: it goes out as "<name>: <line>".
    private void line(Client c, String line) {
        if (!line.isEmpty()) {
            unsent.add(name + ": " + line);
            publish(c);
        }
    }

    // The end of the input: leave once every message has come back.
    private void end(Client c, IOException err) {
        inputEnded = true;
        leaveWhenDone(c);
    }

    // Publish the unsent messages at NEXT, while the room is open on a
    // connection.  A message published joins PENDING until it comes back.
    private void publish(Client c) {
        boolean more = opened;
        while (more && !unsent.isEmpty()) {
            x2.Refusal r = c.publish(sid, next, Client.raw(unsent.peek().getBytes(StandardCharsets.UTF_8)));
            if (r == null) {
                pending.add(unsent.poll());
                next++;
            } else {
                // not open: the next Opened publishes; no room: PubRoom does
                more = false;
                if (r.why != x2.Refusal.why_not_open && r.why != x2.Refusal.why_no_room) {
                    check(c, r);
                }
            }
        }
    }

    // Leave once the input ended and every message this chat sent came back.
    private void leaveWhenDone(Client c) {
        if (inputEnded && unsent.isEmpty() && pending.isEmpty()) {
            c.leave();
        }
    }

    // Take the end of the room's create.  The first one that succeeds opens the
    // room for writing in lane mode, and the x2cli library opens it again after
    // a lost connection.  A create that a lost connection ended goes again at the
    // next login.
    private void created(Client c, AdminEnd end) {
        if (end.error() instanceof AdminLost) {
            createSent = false;
        } else if (end.error() != null) {
            c.fail(end.error());
        } else {
            check(c, c.open(OPEN, room, x2.Openmode.lane, 'A'));
        }
    }

    // End the run when the x2cli library refused the request R.
    private void check(Client c, x2.Refusal r) {
        if (r != null) {
            c.fail(new X2Exception(X2Exception.Kind.REFUSED, room + ": request refused, why " + x2.Refusal.why_print(r.why)));
        }
    }

    // Return TEXT, a record's text, as a terminal shows it and acts on none of it: a
    // control character other than tab, DEL and a C1 control are written as \xHH.
    static String shown(String text) {
        StringBuilder ret = new StringBuilder();
        for (int i = 0; i < text.length(); i++) {
            char c = text.charAt(i);
            if (c != '\t' && (c < 0x20 || (c >= 0x7f && c < 0xa0))) {
                ret.append(String.format("\\x%02x", (int) c));
            } else {
                ret.append(c);
            }
        }
        return ret.toString();
    }

    // Print MSG on standard error and exit with CODE.
    private static void fail(int code, String msg) {
        System.err.println("chat: " + msg);
        System.exit(code);
    }
}
