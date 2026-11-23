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
// Source: java/x2tool/X2tool.java
//

package x2tool;

import gen.ams;
import gen.x2;
import port.algo_lib;
import x2.Client;
import x2.Event;
import x2.Handler;
import x2.Input;
import x2.Loop;
import x2.Options;
import x2.X2Exception;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.net.UnixDomainSocketAddress;
import java.nio.ByteBuffer;
import java.nio.channels.SelectionKey;
import java.nio.channels.Selector;
import java.nio.channels.SocketChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.Duration;
import java.time.Instant;
import java.time.LocalDateTime;
import java.time.ZoneId;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

// What the Java x2read and x2write share with the C++ ones, so that a test can
// run either with the same command line.  The C++ x2read and x2write are the
// reference for every line the Java tools print.
//
// The command line is amc's: an option is -name:value, a bare -name sets a
// flag, and an argument without a leading dash fills the positional option.  A
// tool names the options it takes, and parse refuses any other, so a command
// line the Java tool does not carry out fails at once.  The diagnostic options
// every amc tool takes (-verbose, -debug, -trace) are taken and ignored.
//
// A gateway is named as lib_x2cli names one.  A node index ("0"), or a node and
// a gateway ("1-3"), resolves through the port variables of the local instance,
// which the tool reads from the instance's own files.  A policy word (random,
// first, lb, home) names no gateway, and any other name is a host:port.
//
// A refusal by the gateway prints the C++ tool's line for it (printRefusal).
// The lines that lib_x2cli prints about a C++ tool's connection, the Java
// tools print from the loop's events (ConnLog).
public final class X2tool {
    private static final Set<String> POLICY = Set.of("random", "first", "lb", "home");

    private X2tool() {
    }

    // A command line or an environment the tool does not carry out.
    public static class ToolError extends Exception {
        private static final long serialVersionUID = 1L;

        public ToolError(String text) {
            super(text);
        }
    }

    // An end of the tool that the C++ tool prints as a line of its own.  main
    // prints LINE whole on stderr and exits with 1.
    public static final class Exit extends ToolError {
        private static final long serialVersionUID = 1L;

        public Exit(String line) {
            super(line);
        }
    }

    // A parsed command line: the value of each option given, by name, and the
    // positional arguments in order.
    public static final class Cmdline {
        private final Map<String, String> opt;
        public final List<String> pos;

        Cmdline(Map<String, String> opt, List<String> pos) {
            this.opt = opt;
            this.pos = pos;
        }

        // The value of option NAME, or DFLT when the command line leaves it out.
        public String str(String name, String dflt) {
            return opt.getOrDefault(name, dflt);
        }

        // Every value of the list option NAME, in order.
        public List<String> list(String name) {
            return opt.containsKey(name) ? Arrays.asList(opt.get(name).split("\n", -1)) : List.of();
        }

        // Option NAME as a u32, as amc reads one, or DFLT when the command line
        // leaves it out.
        public long u32(String name, long dflt) throws ToolError {
            long ret = dflt;
            if (opt.containsKey(name)) {
                try {
                    ret = Long.parseLong(opt.get(name));
                } catch (NumberFormatException e) {
                    ret = -1;
                }
                if (ret < 0 || ret > 0xffffffffL) {
                    throw new ToolError("-" + name + ":" + opt.get(name) + " is not a u32");
                }
            }
            return ret;
        }

        // Option NAME, a number of seconds from 0 up to 10^9, as a Duration, or
        // DFLT seconds when the command line leaves it out.
        public Duration seconds(String name, double dflt) throws ToolError {
            double sec = dflt;
            if (opt.containsKey(name)) {
                try {
                    sec = Double.parseDouble(opt.get(name));
                } catch (NumberFormatException e) {
                    sec = -1;
                }
                if (!(sec >= 0 && sec < 1e9)) {
                    throw new ToolError("-" + name + ":" + opt.get(name) + " is not a number of seconds");
                }
            }
            return Duration.ofNanos(Math.round(sec * 1e9));
        }

        // Flag NAME, false when the command line leaves it out.  The values amc
        // writes and reads are Y, N, true, false, 1 and 0.
        public boolean bool(String name) throws ToolError {
            String v = opt.get(name);
            boolean ret = false;
            if (v != null && (v.equals("Y") || v.equals("true") || v.equals("1"))) {
                ret = true;
            } else if (v != null && !v.equals("N") && !v.equals("false") && !v.equals("0")) {
                throw new ToolError("-" + name + ":" + v + " is not a flag value");
            }
            return ret;
        }
    }

    // Read ARGS, the arguments after the program name, against KNOWN, the names
    // of the options the tool takes, and return the Cmdline.  A bare -name reads
    // as -name:Y.  An option outside KNOWN is refused.
    public static Cmdline parse(String[] args, String... known) throws ToolError {
        // every amc tool takes the diagnostic options of algo_lib, and a parent
        // passes its own on to the tools it starts; they change what a C++ tool
        // logs, and nothing it does
        Set<String> ok = new HashSet<>(Arrays.asList(known));
        ok.addAll(List.of("verbose", "debug", "trace"));
        Map<String, String> opt = new HashMap<>();
        List<String> pos = new ArrayList<>();
        for (String a : args) {
            if (!a.startsWith("-") || a.equals("-")) {
                pos.add(a);
            } else {
                int colon = a.indexOf(':');
                String name = colon < 0 ? a.substring(1) : a.substring(1, colon);
                String value = colon < 0 ? "Y" : a.substring(colon + 1);
                if (!ok.contains(name)) {
                    throw new ToolError("unknown option -" + name);
                }
                if (name.equals("stream") && opt.containsKey(name)) {
                    // the one list option the tools take: -stream may repeat
                    value = opt.get(name) + "\n" + value;
                }
                opt.put(name, value);
            }
        }
        return new Cmdline(opt, pos);
    }

    // KEY and VALUE as the C++ tools print a field of a line: two spaces, the
    // key, a colon, and the value as ssim.
    public static String keyval(String key, Object value) {
        return algo_lib.keyval(key, value);
    }

    // The rows of the colon-separated account table PATH (/etc/passwd), each
    // split at its colons; an absent file has none.  Java has no getpwuid, so
    // the Java tool reads the file it reads on a host whose accounts are
    // local, and an account that only a directory service (NSS) lists stays
    // unseen.
    static List<String[]> accountRows(String path) {
        List<String[]> ret = new ArrayList<>();
        try {
            for (String line : Files.readAllLines(Path.of(path), StandardCharsets.UTF_8)) {
                if (!line.isEmpty() && !line.startsWith("#")) {
                    ret.add(line.split(":", -1));
                }
            }
        } catch (IOException e) {
            // an absent table lists no account
            ret.clear();
        }
        return ret;
    }

    // Field I of the account row ROW as a number, or -1.
    static long field(String[] row, int i) {
        try {
            return i < row.length ? Long.parseLong(row[i]) : -1;
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    // The effective uid of the process, cached by euid().
    static long euidCache = -2;

    // The effective uid STATUS names, the text of /proc/<pid>/status: the
    // second number of its Uid line (real, effective, saved, filesystem), or
    // -1 when it has no such line.
    public static long statusEuid(String status) {
        long ret = -1;
        for (String line : status.split("\n")) {
            String[] word = line.trim().split("\\s+");
            if (ret == -1 && word.length >= 3 && word[0].equals("Uid:")) {
                try {
                    ret = Long.parseLong(word[2]);
                } catch (NumberFormatException e) {
                    ret = -1;
                }
            }
        }
        return ret;
    }

    // The effective uid of the process.  On Linux it is read from
    // /proc/self/status, since Java has no geteuid.  Elsewhere it is the owner
    // of a file the process creates in the temporary directory, as a new file
    // takes the effective user as its owner on every Unix; a temporary mount
    // that reports a fixed owner misleads that probe, so it runs only where
    // /proc gives no answer.  -1 when neither answers, which refuses every
    // path that neither root nor the user owns.
    public static synchronized long euid() {
        if (euidCache == -2) {
            euidCache = -1;
            try {
                euidCache = statusEuid(Files.readString(Path.of("/proc/self/status")));
            } catch (IOException | RuntimeException e) {
                euidCache = -1;
            }
            if (euidCache == -1) {
                try {
                    Path probe = Files.createTempFile("x2euid", "");
                    try {
                        euidCache = ((Number)Files.getAttribute(probe, "unix:uid")).longValue();
                    } finally {
                        Files.deleteIfExists(probe);
                    }
                } catch (IOException | RuntimeException e) {
                    euidCache = -1;
                }
            }
        }
        return euidCache;
    }

    // Why the file or directory PATH may hold what another account wrote, or
    // an empty string when no other account may write it (lib_x2cli
    // PathRefusal): its owner is the effective user or root, and neither its
    // group nor other users have a write bit.  The C++ tools admit a group
    // write bit for the user's private group when the path carries no POSIX
    // access ACL, since under an ACL the group bits show the ACL's mask.  Java
    // reads no system extended attribute, so this tool sees no ACL, and it
    // refuses every group write bit.  The reason names the remedy.
    public static String pathRefusal(String path) {
        String ret = "";
        long euid = euid();
        try {
            Path p = Path.of(path);
            long uid = ((Number)Files.getAttribute(p, "unix:uid")).longValue();
            int mode = (Integer)Files.getAttribute(p, "unix:mode");
            if (uid != euid && uid != 0) {
                String owner = "uid " + uid;
                for (String[] row : accountRows("/etc/passwd")) {
                    owner = field(row, 2) == uid ? row[0] : owner;
                }
                ret = "another account owns it (" + owner + "); name the instance with X2INITDIR";
            } else if ((mode & 0022) != 0) {
                ret = "another account may write it; run chmod g-w,o-w " + p.toAbsolutePath().normalize() + ", or name the instance with X2INITDIR";
            }
        } catch (IOException | RuntimeException e) {
            ret = "it is missing";
        }
        return ret;
    }

    // True when no other account may write PATH (pathRefusal).
    static boolean ownPathQ(String path) {
        return pathRefusal(path).isEmpty();
    }

    // PATH resolved to its physical form, absolute with every symlink followed,
    // or an empty string when it is missing (lib_x2cli RealPath).
    static String realPath(String path) {
        try {
            return exactName(Path.of(path).toRealPath());
        } catch (IOException | RuntimeException e) {
            return "";
        }
    }

    // The name of P as a String, or an empty string when the String names
    // another file: Java decodes a name with the platform's encoding and
    // replaces a byte it cannot decode, and a Path made from the replaced
    // String holds other bytes than P.  Path.of drops a trailing slash and
    // collapses repeated ones, and a Path read from a link (readSymbolicLink)
    // keeps them, also inside its names, so the two are compared as the bytes
    // their URIs percent-encode, with each run of slashes made one and a
    // trailing one dropped (slashFree): a link to inst/ or inst//data is named
    // exactly.
    static String exactName(Path p) {
        String ret = p.toString();
        return slashFree(p.toUri()).equals(slashFree(Path.of(ret).toUri())) ? ret : "";
    }

    // The raw path of U, its bytes percent-encoded, with each run of slashes
    // made one and a trailing slash dropped.
    static String slashFree(java.net.URI u) {
        String s = u.getRawPath().replaceAll("/+", "/");
        return s.length() > 1 && s.endsWith("/") ? s.substring(0, s.length() - 1) : s;
    }

    // True when DIR is a sticky directory owned by the effective user or root,
    // which lets another account rename only its own entries.
    static boolean stickyTrustQ(String dir) {
        long euid = euid();
        try {
            int mode = (Integer)Files.getAttribute(Path.of(dir), "unix:mode");
            long uid = ((Number)Files.getAttribute(Path.of(dir), "unix:uid")).longValue();
            return (mode & 01000) != 0 && (uid == euid || uid == 0);
        } catch (IOException | RuntimeException e) {
            return false;
        }
    }

    // True when no other account may replace ENTRY, a name in the directory
    // DIR (lib_x2cli LookupOwnQ): no other account may write DIR, or DIR is a
    // trusted sticky directory and ENTRY, as lstat sees it, is owned by the
    // effective user or root.
    static boolean lookupOwnQ(String dir, String entry) {
        long euid = euid();
        boolean entryOwn;
        try {
            long uid = ((Number)Files.getAttribute(Path.of(entry), "unix:uid", java.nio.file.LinkOption.NOFOLLOW_LINKS)).longValue();
            entryOwn = uid == euid || uid == 0;
        } catch (IOException | RuntimeException e) {
            entryOwn = false;
        }
        return (stickyTrustQ(dir) && entryOwn) || ownPathQ(dir);
    }

    // The first directory the kernel looks a name up in while it resolves PATH
    // that lets another account replace that name, or an empty string when
    // none does (lib_x2cli LinkWalkRefusedPath).  The walk resolves PATH as
    // the kernel does, from / (a relative PATH from the physical working
    // directory), one name at a time, and judges each directory it looks a
    // name up in: every directory on PATH, and at every link of a chain, the
    // directories on the way to where that link leads, the directories holding
    // the intermediate links included.  A name refused in a trusted sticky
    // directory is another account's entry, and the walk returns the entry, so
    // the refusal never names a shared sticky directory such as /tmp.  A walk
    // that meets more than 40 links returns the link it stopped at.  A link
    // whose target Java cannot name exactly (exactName) or cannot read is
    // refused, as the link, since the walk would judge another entry than the
    // kernel reaches.
    static String linkWalkRefusedPath(String path) {
        return linkWalkRefusedPath(path, path.startsWith("/") ? "" : realPath("."));
    }

    // linkWalkRefusedPath of PATH, a relative PATH judged from WD, the
    // physical working directory.  An empty WD, a working directory that
    // could not be resolved, refuses "." as lib_x2cli does: a relative PATH
    // judged from / would judge another tree than the read reaches.
    public static String linkWalkRefusedPath(String path, String wd) {
        String refused = "";
        String cur = "/";
        String rest = path;
        if (!path.startsWith("/") && wd.isEmpty()) {
            refused = ".";
        } else if (!path.startsWith("/")) {
            rest = wd + "/" + path;
        }
        int nlink = 0;
        while (!rest.isEmpty() && refused.isEmpty()) {
            int slash = rest.indexOf('/');
            String name = slash < 0 ? rest : rest.substring(0, slash);
            rest = slash < 0 ? "" : rest.substring(slash + 1);
            String entry = (cur.equals("/") ? "" : cur) + "/" + name;
            Path entryPath = Path.of(entry);
            boolean present = Files.exists(entryPath, java.nio.file.LinkOption.NOFOLLOW_LINKS);
            boolean link = present && Files.isSymbolicLink(entryPath);
            if (name.isEmpty() || name.equals(".")) {
                // names the directory the walk is in
            } else if (name.equals("..")) {
                Path up = Path.of(cur).getParent();
                cur = up == null ? "/" : up.toString();
            } else if (!lookupOwnQ(cur, entry)) {
                refused = stickyTrustQ(cur) ? entry : cur;
            } else if (!present) {
                rest = "";
            } else if (link && nlink >= 40) {
                refused = entry;
            } else if (link) {
                nlink++;
                String target;
                try {
                    target = exactName(Files.readSymbolicLink(entryPath));
                } catch (IOException | RuntimeException e) {
                    target = "";
                }
                if (target.isEmpty()) {
                    refused = entry;
                } else {
                    cur = target.startsWith("/") ? "/" : cur;
                    rest = target + "/" + rest;
                }
            } else {
                cur = entry;
            }
        }
        return refused;
    }

    // PATH when another account may write where it leads (ownPathQ), else the
    // first directory on the way there, at every link of the chain, that lets
    // another account replace a name in it (linkWalkRefusedPath), else an
    // empty string (lib_x2cli PathOrAncestorRefused).
    static String pathOrAncestorRefused(String path) {
        return ownPathQ(path) ? linkWalkRefusedPath(path) : path;
    }

    // The first path an instance in DIR is read from that another account may
    // write, or an empty string when none is (lib_x2cli InstanceRefusedPath):
    // DIR, DIR/data, DIR/data/atfdb, and each of var.ssim and token.ssim that
    // exists there, each with every directory above where it leads
    // (pathOrAncestorRefused).
    public static String instanceRefusedPath(String dir) {
        String data = Path.of(dir, "data").toString();
        String atfdb = Path.of(data, "atfdb").toString();
        String var = Path.of(atfdb, "var.ssim").toString();
        String token = Path.of(atfdb, "token.ssim").toString();
        String ret = pathOrAncestorRefused(dir);
        if (ret.isEmpty() && Files.isDirectory(Path.of(data))) {
            ret = pathOrAncestorRefused(data);
        }
        if (ret.isEmpty() && Files.isDirectory(Path.of(atfdb))) {
            ret = pathOrAncestorRefused(atfdb);
        }
        if (ret.isEmpty() && Files.isRegularFile(Path.of(var))) {
            ret = pathOrAncestorRefused(var);
        }
        if (ret.isEmpty() && Files.isRegularFile(Path.of(token))) {
            ret = pathOrAncestorRefused(token);
        }
        return ret;
    }

    // The first path the temp/x2dir pointer of the working directory DIR is
    // read through that another account may write, or an empty string when
    // none is: DIR/temp, then the pointer, each with every directory above
    // where it leads (pathOrAncestorRefused), as an instance file is judged,
    // since either may be a link out of DIR.  The paths are normalized, so a
    // refusal names temp as lib_x2cli does, never ./temp.
    public static String pointerRefused(String dir) {
        String ret = pathOrAncestorRefused(Path.of(dir, "temp").normalize().toString());
        return ret.isEmpty() ? pathOrAncestorRefused(Path.of(dir, "temp", "x2dir").normalize().toString()) : ret;
    }

    // The directory of the local instance, found as lib_x2cli finds it
    // (GetInitdir): X2INITDIR of the environment ENV, else the path in the
    // temp/x2dir pointer file, which x2sup -temp writes, else the current
    // directory, which is where a deployed instance runs its tools.  The
    // instance's files name the gateway the tool sends its token to, so the two
    // cases that read the working directory take an instance only when no other
    // account may write a path it is read from: the working directory and every
    // directory above it, the pointer and temp/, each with every directory above
    // where it leads, and the instance's paths (instanceRefusedPath).  The pointer's directory is returned resolved
    // (realPath), the path the test judged.  A refused instance is no instance, and the return
    // is empty; when the refused directory holds an instance, stderr gets
    // lib_x2cli's instance_refused line naming the path and the remedy.
    static String initdir(Map<String, String> env) {
        String ret = env.getOrDefault("X2INITDIR", "");
        if (ret.isEmpty()) {
            boolean pointer = Files.isRegularFile(Path.of("temp", "x2dir"));
            String refused = !pointer ? "" : !ownPathQ(".") ? "." : linkWalkRefusedPath(".");
            if (pointer && refused.isEmpty()) {
                refused = pointerRefused(".");
            }
            String found = "";
            if (!pointer) {
                found = ".";
            } else if (refused.isEmpty()) {
                String named;
                try {
                    named = Files.readString(Path.of("temp", "x2dir")).strip();
                } catch (IOException e) {
                    // an unreadable pointer names no instance
                    named = "";
                }
                found = named.isEmpty() ? "" : realPath(named);
                if (!named.isEmpty() && found.isEmpty()) {
                    refused = named;
                }
            }
            if (refused.isEmpty() && !found.isEmpty()) {
                refused = instanceRefusedPath(found);
            }
            ret = refused.isEmpty() ? found : "";
            // a refused directory says why only when it holds an instance
            if (!refused.isEmpty() && (pointer || Files.isRegularFile(Path.of("data", "atfdb", "var.ssim")))) {
                System.err.println("lib_x2cli.instance_refused" + keyval("path", refused) + keyval("comment", pathRefusal(refused)));
            }
        }
        return ret;
    }

    // The attributes of each line of the file PATH whose head is HEAD.  A file
    // that is absent or unreadable holds none, as lib_x2cli reads one, so every
    // client sees the same instance.
    static List<Map<String, String>> readInstanceFile(Path path, String head) {
        List<Map<String, String>> ret = new ArrayList<>();
        try {
            for (String line : Files.readAllLines(path, StandardCharsets.UTF_8)) {
                Map<String, String> attr = ssimAttrs(line);
                if (head.equals(attr.get(""))) {
                    ret.add(attr);
                }
            }
        } catch (IOException e) {
            // an absent or unreadable file holds no row
            ret.clear();
        }
        return ret;
    }

    // The variables of the local instance by name, as x2cfg prints them.  See
    // instanceVarsIn.
    static Map<String, String> instanceVars(boolean token) {
        return instanceVars(System.getenv(), token);
    }

    // The variables of the local instance that the environment ENV names
    // (initdir), by name.  See instanceVarsIn.
    static Map<String, String> instanceVars(Map<String, String> env, boolean token) {
        return instanceVarsIn(initdir(env), token);
    }

    // The variables of the instance in directory DIR by name, as x2cfg prints
    // them: the port variables and the cluster's name (x2env) from
    // data/atfdb/var.ssim, and initdir, DIR itself, when the file holds any.
    // With TOKEN, each principal's token from data/atfdb/token.ssim as
    // x2token_<user>.  A directory with no instance, and an empty DIR, which
    // names no instance (initdir), give none.
    public static Map<String, String> instanceVarsIn(String dir, boolean token) {
        Map<String, String> ret = new HashMap<>();
        if (dir.isEmpty()) {
            return ret;
        }
        for (Map<String, String> attr : readInstanceFile(Path.of(dir, "data", "atfdb", "var.ssim"), "atfdb.var")) {
            if (!attr.getOrDefault("var", "").isEmpty()) {
                ret.put(attr.get("var"), attr.getOrDefault("value", ""));
            }
        }
        if (!ret.isEmpty()) {
            ret.put("initdir", dir);
        }
        if (token) {
            for (Map<String, String> attr : readInstanceFile(Path.of(dir, "data", "atfdb", "token.ssim"), "x2db.token")) {
                if (!attr.getOrDefault("user", "").isEmpty()) {
                    ret.put("x2token_" + attr.get("user"), attr.getOrDefault("token", ""));
                }
            }
        }
        return ret;
    }

    // True when NAME is a node index or a node and a gateway: digits with at
    // most one dash.
    static boolean shortQ(String name) {
        int ndash = 0;
        boolean ret = !name.isEmpty();
        for (int i = 0; i < name.length() && ret; i++) {
            char c = name.charAt(i);
            ndash += c == '-' ? 1 : 0;
            ret = (c == '-' || (c >= '0' && c <= '9')) && ndash <= 1;
        }
        return ret;
    }

    // The host:port of the gateway NAME, a node index or a node and a gateway,
    // from the port variables VAR.  A variable counts when x2cfg prints it, as
    // lib_x2cli counts one, so the empty ip of a local instance gives :<port>,
    // which dials this host.  The address on the ext plane (x2<n><g>netextip)
    // comes first, as the C++ tools ask lib_x2cli for that plane, and the plain
    // one serves when there is none.  The Java loop dials TCP alone, so a
    // gateway that serves the x2 framing on a socket file alone is refused.
    static String resolveShort(String name, Map<String, String> var) throws ToolError {
        int dash = name.indexOf('-');
        String node = dash < 0 ? name : name.substring(0, dash);
        String proc = dash < 0 ? "0" : name.substring(dash + 1);
        String key = "x2" + node + proc;
        String ip = var.containsKey(key + "netextip") ? var.get(key + "netextip") : var.get(key + "ip");
        if (ip != null && var.containsKey(key + "port")) {
            return ip + ":" + var.get(key + "port");
        } else if (var.containsKey("x2l" + node + proc + "path")) {
            throw new ToolError("gateway " + name + " serves a socket file alone, which the Java client does not dial");
        }
        throw new ToolError("gateway " + name + ": no port variables " + key + "ip and " + key + "port");
    }

    // The host:port of each gateway that SPEC, a -gw value, names: a
    // comma-separated list whose elements are policy words and gateways, a
    // gateway being a node index, a node and a gateway, or a host:port, and
    // several joined by | one element.  As in lib_x2cli, the gateways named are
    // the set, in the order given, and a list that names none stands for every
    // gateway node of the instance, in node order.  A policy word names no
    // gateway; the Java client carries no policy, so it dials the set in order.
    // An empty SPEC reads as DFLT.
    public static List<String> resolveGw(String spec, String dflt) throws ToolError {
        String s = spec.isEmpty() ? dflt : spec;
        Map<String, String> var = null;
        List<String> ret = new ArrayList<>();
        for (String name : gwTerms(s)) {
            if (shortQ(name)) {
                var = var != null ? var : instanceVars(false);
                ret.add(resolveShort(name, var));
            } else {
                ret.add(name);
            }
        }
        if (ret.isEmpty()) {
            var = var != null ? var : instanceVars(false);
            for (int node = 0; var.containsKey("x2" + node + "0port") || var.containsKey("x2l" + node + "0path"); node++) {
                ret.add(resolveShort(String.valueOf(node), var));
            }
        }
        if (ret.isEmpty()) {
            throw new ToolError("-gw:" + s + " names no gateway of the local instance");
        }
        return ret;
    }

    // The gateway terms SPEC, a -gw value, names, as lib_x2cli InstallGwList
    // reads it: comma-separated elements, each read trimmed; an empty element
    // names nothing, an element that is a policy word sets the policy and
    // names no gateway, and any other element names the terms it joins with |,
    // each read trimmed.  A policy word joined with | to another term is a
    // term itself, an address.  The dial list (resolveGw) and the token gate
    // (instanceGwQ) both read SPEC here, so the gateways the token may go to
    // are the ones the tool dials.
    static List<String> gwTerms(String spec) {
        List<String> ret = new ArrayList<>();
        for (String elem : spec.split(",", -1)) {
            String word = elem.strip();
            if (word.isEmpty() || POLICY.contains(word)) {
                continue;
            }
            for (String term : word.split("\\|", -1)) {
                if (!term.strip().isEmpty()) {
                    ret.add(term.strip());
                }
            }
        }
        return ret;
    }

    // True when every gateway that SPEC, a -gw value, names (gwTerms) is one
    // of the local instance's, whose variables are VARS: a node index, a node
    // and a gateway, or an address the instance's port variables name
    // (instanceAddrQ).
    public static boolean instanceGwQ(String spec, Map<String, String> vars) {
        boolean ret = true;
        for (String name : gwTerms(spec)) {
            ret = ret && (shortQ(name) || instanceAddrQ(name, vars));
        }
        return ret;
    }

    // True when HOST, the host of a dialed address, names the loopback: empty,
    // 127.0.0.1 or localhost.
    static boolean loopbackQ(String host) {
        return host.isEmpty() || host.equals("127.0.0.1") || host.equals("localhost");
    }

    // True when TERM, a gateway named by address or socket path, is a gateway of
    // the instance whose variables are VARS (lib_x2cli InstanceGwQ): a socket
    // path an x2<n><p>path variable holds, or the host:port of one gateway, both
    // read from that gateway's variables: its x2<s><n><p>port variable holds the
    // port, and the host is the value of one of its ip variables (x2<s><n><p>ip,
    // x2<s><n><p>ip_<plane>), or the loopback when one of them is empty or the
    // loopback or the gateway has none (lib_x2cli GwVarAddrQ).
    public static boolean instanceAddrQ(String term, Map<String, String> vars) {
        int i = term.lastIndexOf(':');
        String host = i >= 0 ? term.substring(0, i) : term;
        String port = i >= 0 ? term.substring(i + 1) : "";
        boolean ret = false;
        for (Map.Entry<String, String> var : vars.entrySet()) {
            String name = var.getKey();
            if (name.startsWith("x2")) {
                ret = ret || (name.endsWith("path") && var.getValue().equals(term));
                ret = ret || (name.endsWith("port") && var.getValue().equals(port)
                              && gwVarAddrQ(name.substring(0, name.length() - 4), host, vars));
            }
        }
        return ret;
    }

    // True when HOST is an address of the gateway whose variables start with KEY
    // (lib_x2cli GwVarAddrQ): the value of one of its ip variables, or the
    // loopback when one of them is empty or the loopback or the gateway has none.
    static boolean gwVarAddrQ(String key, String host, Map<String, String> vars) {
        boolean hasip = false;
        boolean ret = false;
        for (Map.Entry<String, String> var : vars.entrySet()) {
            String name = var.getKey();
            if (name.equals(key + "ip") || name.startsWith(key + "ip_")) {
                hasip = true;
                ret = ret || var.getValue().equals(host) || (loopbackQ(host) && loopbackQ(var.getValue()));
            }
        }
        return ret || (!hasip && loopbackQ(host));
    }

    // The attributes of the ssim tuple LINE by name, and its head under the
    // empty name.  A value may be quoted, with \" and \\ inside.
    static Map<String, String> ssimAttrs(String line) {
        Map<String, String> ret = new HashMap<>();
        String rest = line.strip();
        int sp = rest.indexOf(' ');
        ret.put("", sp < 0 ? rest : rest.substring(0, sp));
        rest = sp < 0 ? "" : rest.substring(sp + 1).stripLeading();
        while (!rest.isEmpty()) {
            int colon = rest.indexOf(':');
            String name = colon < 0 ? rest : rest.substring(0, colon);
            rest = colon < 0 ? "" : rest.substring(colon + 1);
            if (rest.startsWith("\"")) {
                StringBuilder value = new StringBuilder();
                int i = 1;
                for (; i < rest.length() && rest.charAt(i) != '"'; i++) {
                    if (rest.charAt(i) == '\\' && i + 1 < rest.length()) {
                        i++;
                    }
                    value.append(rest.charAt(i));
                }
                ret.put(name, value.toString());
                rest = i + 1 < rest.length() ? rest.substring(i + 1) : "";
            } else {
                int end = rest.indexOf(' ');
                ret.put(name, end < 0 ? rest : rest.substring(0, end));
                rest = end < 0 ? "" : rest.substring(end + 1);
            }
            rest = rest.stripLeading();
        }
        return ret;
    }

    // The token of principal USER on the cluster ENV: the token that the
    // local instance's variables VAR hold for it (x2token_<user>) when the
    // instance's cluster (x2env) is ENV, else the token of the x2db.token row
    // of HOME, the text of the user's token file, for USER on ENV, else empty
    // (lib_x2cli ResolveToken).  A host that deployed several clusters holds
    // the instance tokens of the last one alone.
    public static String principalToken(String user, String env, Map<String, String> var, String home) {
        String ret = var.getOrDefault("x2token_" + user, "");
        if (env.isEmpty() || !env.equals(var.getOrDefault("x2env", "")) || ret.isEmpty()) {
            ret = "";
            for (String line : home.split("\n", -1)) {
                Map<String, String> attr = ssimAttrs(line);
                if (attr.get("").equals("x2db.token") && user.equals(attr.get("user")) && env.equals(attr.getOrDefault("env", ""))) {
                    ret = attr.getOrDefault("token", "");
                }
            }
        }
        return ret;
    }

    // The name under which credd holds the token of principal USER on the
    // cluster ENV: x2.<env>.<user> (lib_x2cli GetCredName).
    static String credName(String user, String env) {
        return "x2." + env + "." + user;
    }

    // The token credd holds for principal USER on the cluster ENV (credName),
    // or empty when ENV is empty, no daemon answers on
    // HOME/.ssh/credd/credd.sock of the environment ENVVAR, or it refuses or
    // holds no such name (lib_x2cli TokenFromCredd).  The request is one
    // lib_cred.ShowReq tuple on one line; the reply is one lib_cred.Value or
    // lib_cred.Error tuple on one line, read within two seconds (lib_cred
    // Request).
    static String creddToken(String user, String env, Map<String, String> envvar) {
        String ret = "";
        if (!env.isEmpty()) {
            Path sock = Path.of(envvar.getOrDefault("HOME", ""), ".ssh", "credd", "credd.sock");
            String req = "lib_cred.ShowReq" + keyval("client", "x2tool") + keyval("name", credName(user, env)) + "\n";
            ByteArrayOutputStream reply = new ByteArrayOutputStream();
            try (SocketChannel ch = SocketChannel.open(UnixDomainSocketAddress.of(sock)); Selector sel = Selector.open()) {
                ch.write(ByteBuffer.wrap(req.getBytes(StandardCharsets.UTF_8)));
                ch.configureBlocking(false);
                ch.register(sel, SelectionKey.OP_READ);
                long deadline = System.nanoTime() + 2_000_000_000L;
                ByteBuffer buf = ByteBuffer.allocate(4096);
                boolean more = true;
                while (more) {
                    long left = (deadline - System.nanoTime()) / 1_000_000;
                    more = left > 0 && sel.select(left) >= 0;
                    sel.selectedKeys().clear();
                    buf.clear();
                    int n = more ? ch.read(buf) : -1;
                    reply.write(buf.array(), 0, Math.max(n, 0));
                    more = n >= 0 && reply.toString(StandardCharsets.UTF_8).indexOf('\n') < 0;
                }
            } catch (IOException | RuntimeException e) {
                // no daemon answers: no token
                reply.reset();
            }
            String line = reply.toString(StandardCharsets.UTF_8);
            algo_lib.Tuple tup = algo_lib.readTuple(line.strip());
            ret = tup.head.equals("lib_cred.Value") ? tup.get("value") : "";
        }
        return ret;
    }

    // The cluster the tool means to reach, named before any gateway answers
    // (lib_x2cli IntendedEnv): the tool's -env, else X2ENV of the environment
    // ENV, else the local instance's x2env when SPEC, a -gw value, names the
    // instance's own gateways (instanceGwQ).  A gateway named by its address
    // belongs to no known cluster, so the return is empty there.
    public static String intendedEnv(Cmdline cmd, String spec, Map<String, String> env) {
        String ret = cmd.str("env", "");
        ret = !ret.isEmpty() ? ret : env.getOrDefault("X2ENV", "");
        if (ret.isEmpty()) {
            Map<String, String> vars = instanceVars(env, false);
            ret = instanceGwQ(spec, vars) ? vars.getOrDefault("x2env", "") : "";
        }
        return ret;
    }

    // The credential the tool logs in with: TOKEN, the bearer token, empty to
    // log in with no credentials; ENV, the cluster a gateway must announce
    // before the token goes to it, set when the token is a stored one; and
    // NOENV, set when a principal was named but no cluster was, so no stored
    // token goes out.
    public record Cred(String token, String env, boolean noenv) {
        // The secret stays out of every printed form: an exception, an assertion or a debug
        // print shows the token's id alone.
        @Override
        public String toString() {
            return "Cred[token=" + maskedToken(token) + ", env=" + env + ", noenv=" + noenv + "]";
        }
    }

    // TOK with its secret replaced by ***: the id before the first `.` stays, so a log names the
    // token without carrying the credential.
    static String maskedToken(String tok) {
        int dot = tok.indexOf('.');
        return tok.isEmpty() ? "" : (dot < 0 ? tok : tok.substring(0, dot)) + ".***";
    }

    // The credential that the tool logs in with, picked as lib_x2cli picks it
    // (SetCred, IntendedEnv, ResolveToken), in the environment ENV.  An
    // explicit -token wins.  Otherwise -user, or -r for root, names a
    // principal, and its token is the one the local instance holds for it on
    // the intended cluster (intendedEnv), else the one that ~/.x2/token.ssim
    // holds for it there, else the one credd holds for it there (creddToken),
    // else empty; a gateway must then announce that cluster.  With no intended cluster, no stored token goes out (noenv).
    // With no principal named, the token is X2TOKEN, or empty.
    public static Cred token(Cmdline cmd, String dflt, Map<String, String> env) throws ToolError {
        String user = cmd.str("user", "");
        user = user.isEmpty() && cmd.bool("r") ? "root" : user;
        String token = cmd.str("token", "");
        Cred ret = new Cred(token, "", false);
        if (token.isEmpty() && user.isEmpty()) {
            ret = new Cred(env.getOrDefault("X2TOKEN", ""), "", false);
        } else if (token.isEmpty()) {
            String spec = cmd.str("gw", "").isEmpty() ? dflt : cmd.str("gw", "");
            String intended = intendedEnv(cmd, spec, env);
            String home = "";
            try {
                home = Files.readString(Path.of(env.getOrDefault("HOME", ""), ".x2", "token.ssim"));
            } catch (IOException e) {
                // an absent file holds no token
                home = "";
            }
            ret = intended.isEmpty() ? new Cred("", "", true)
                : new Cred(principalToken(user, intended, instanceVars(env, true), home), intended, false);
            if (!ret.noenv() && ret.token().isEmpty()) {
                ret = new Cred(creddToken(user, intended, env), intended, false);
            }
        }
        return ret;
    }

    // The Options the tool TOOL runs the loop with: the gateways that CMD's
    // -gw names, or that DFLT names when CMD has no -gw; the token that
    // -token, -user and -r pick, with the cluster a gateway must announce to
    // get it, and TOOL's no_env line when a principal names no cluster;
    // heartbeats and pubcredit; and the retry budget, the backoff and the
    // dial's deadline of -conn_max_retry, -conn_backoff and -conn_timeout, with
    // the C++ tools' defaults of 6 passes, 10 seconds and 10 seconds.  The
    // budget covers the dial before the first login too, and a -conn_timeout
    // of 0 waits for the dial as long as the system does.
    public static Options options(Cmdline cmd, String tool, String dflt) throws ToolError {
        Options ret = new Options(String.join(",", resolveGw(cmd.str("gw", ""), dflt)));
        Cred cred = token(cmd, dflt, System.getenv());
        if (cred.noenv()) {
            String user = cmd.str("user", "").isEmpty() ? "root" : cmd.str("user", "");
            System.err.println(tool + ".no_env" + keyval("user", user)
                + keyval("comment", "an address -gw names no cluster, so no stored token is sent; pass -env:<cluster> or set X2ENV"));
        }
        ret.token = cred.token();
        ret.env = cred.env();
        ret.heartbeat = true;
        ret.pubcredit = true;
        ret.connMaxRetry = cmd.u32("conn_max_retry", 6);
        ret.connBackoff = cmd.seconds("conn_backoff", 10.0);
        ret.connTimeout = cmd.seconds("conn_timeout", 10.0);
        return ret;
    }

    // T as the C++ tools print an algo.UnTime in the local zone (see the
    // two-argument unTime).
    public static String unTime(Instant t) {
        return unTime(t, ZoneId.systemDefault());
    }

    // T as the C++ tools print an algo.UnTime in ZONE: the date and time to the
    // second, ISO 8601, then a dot and the nanoseconds with their trailing zeros
    // dropped, when there are any, then the zone's offset, as in -05:00, so the
    // text names T on every host.  The epoch, the zero algo.UnTime, is the unset
    // value and prints as the empty string.
    public static String unTime(Instant t, ZoneId zone) {
        String ret = "";
        if (!t.equals(Instant.EPOCH)) {
            LocalDateTime lt = LocalDateTime.ofInstant(t, zone);
            ret = String.format(Locale.ROOT, "%04d-%02d-%02dT%02d:%02d:%02d", lt.getYear(), lt.getMonthValue(), lt.getDayOfMonth(),
                lt.getHour(), lt.getMinute(), lt.getSecond());
            if (lt.getNano() != 0) {
                ret += "." + String.format(Locale.ROOT, "%09d", lt.getNano()).replaceAll("0+$", "");
            }
            int off = zone.getRules().getOffset(t).getTotalSeconds();
            ret += String.format(Locale.ROOT, "%s%02d:%02d", off < 0 ? "-" : "+", Math.abs(off) / 3600, Math.abs(off) % 3600 / 60);
        }
        return ret;
    }

    // The ams.ProcId VALUE as the C++ code prints it: its process type by name,
    // its node index and its process index, joined by dashes.
    public static String procIdText(long value) {
        ams.ProcId id = new ams.ProcId();
        id.value = value;
        return ams.Proctype.print(id.proctype()) + "-" + id.nodeidx() + "-" + id.procidx();
    }

    // The stream id VALUE, the long that an Event carries, in the Dewey
    // form part[.stream[.lane]] that the C++ code prints (lib_prot
    // x2::StreamId_Print): an absent axis prints as x, and absent trailing axes
    // are left out, so a null id prints as x.
    public static String streamIdText(long value) {
        x2.StreamId sid = new x2.StreamId();
        sid.value = value;
        x2.StreamId none = new x2.StreamId();
        none.value = Event.NO_STREAM;
        StringBuilder ret = new StringBuilder(sid.part() == none.part() ? "x" : String.valueOf(sid.part()));
        if (sid.stream() != none.stream()) {
            ret.append('.').append(sid.stream());
        } else if (sid.lane() != none.lane()) {
            ret.append(".x");
        }
        if (sid.lane() != none.lane()) {
            ret.append('.').append(sid.lane());
        }
        return ret.toString();
    }

    // Print the line that the C++ tool TOOL prints for the gateway's refusal
    // behind ERR, and return whether ERR carries one (an X2Exception with an
    // event).  The gateway's close of a writer's stream prints stream_closed,
    // whether it came as Closed or as the WriteEnd of the writer's open.  A
    // gateway error prints gw_error, whether it came as GwError, as the
    // WriteEnd of a refused write reopen, or as the SyncEnd of a refused sync.
    // The stream_closed line goes to stdout and the others to stderr, where
    // the C++ tools print them.
    public static boolean printRefusal(String tool, Throwable err) {
        Event e = err instanceof X2Exception ? ((X2Exception)err).event() : null;
        boolean ret = true;
        if (e instanceof Event.Rejected r) {
            System.err.println(tool + ".reject" + keyval("stream_id", streamIdText(r.sid())) + keyval("seq", r.beg())
                + keyval("reason", x2.Reason.print(r.reason())) + keyval("comment", "publish rejected; not recoverable"));
        } else if (e instanceof Event.Closed c) {
            printClosed(tool, c.sid(), c.reason());
        } else if (e instanceof Event.WriteEnd w && w.why() == x2.UAWriteEndMsg.why_closed) {
            printClosed(tool, w.sid(), w.closereason());
        } else if (e instanceof Event.GwError g) {
            printGwError(tool, g.reason(), g.text());
        } else if (e instanceof Event.WriteEnd w) {
            printGwError(tool, w.reason(), w.text());
        } else if (e instanceof Event.SyncEnd y && y.why() == x2.UASyncEndMsg.why_refused) {
            printGwError(tool, y.reason(), y.text());
        } else {
            ret = false;
        }
        return ret;
    }

    // Print the C++ tool TOOL's line for the gateway's close of stream SID for
    // REASON, an x2.Closereason.
    static void printClosed(String tool, long sid, int reason) {
        System.out.println(tool + ".stream_closed" + keyval("stream_id", streamIdText(sid)) + keyval("reason", x2.Closereason.print(reason)));
    }

    // Print the C++ tool TOOL's line for a gateway error of REASON, an
    // x2.Reason, with TEXT.
    static void printGwError(String tool, int reason, String text) {
        System.err.println(tool + ".gw_error" + keyval("reason", x2.Reason.print(reason)) + keyval("text", text));
    }

    // What a tool prints about its connection, on stderr and under the tool's
    // name, as lib_x2cli prints it of a C++ tool's connection:
    //
    //   <tool>.connected  gw:<gw>  path:<path>                a login after the first one
    //   <tool>.disconnected  gw:<gw>  err:<err>               a connection ended, other than by the tool's leave
    //   <tool>.connect_error  gw:<gw>  path:<path>  err:<err>  the run ended after its last dial failed
    //
    // gw is the gateway's host:port, with 0.0.0.0 for an empty host, and err
    // is the socket's error text, empty when the gateway closed the connection
    // or the client hung it up.  path is the socket file of a gateway dialed
    // on one, which the Java client never dials, so it prints empty.  -q
    // silences the first two lines.  The loop's events carry the gateway and
    // the error.  The log counts the logins and the connections lost other
    // than by the tool's leave, which the report of x2read prints as
    // n_connect and n_disconnect.
    public static final class ConnLog {
        // The name the lines carry, and -q.
        private final String tool;
        private final boolean quiet;
        // The logins, the connections lost, and the tool leaves.
        private int logins;
        private int drops;
        private boolean leaving;

        // The log of the tool TOOL, with the -q of CMD.
        public ConnLog(String tool, Cmdline cmd) throws ToolError {
            this(tool, cmd.bool("q"));
        }

        // The log of the tool TOOL, which QUIET silences as -q does.
        public ConnLog(String tool, boolean quiet) {
            this.tool = tool;
            this.quiet = quiet;
        }

        // Print the line of the event EV, when it has one.
        public void event(Event ev) {
            if (ev instanceof Event.AuthOk a) {
                if (logins > 0 && !quiet) {
                    System.err.println(tool + ".connected" + keyval("gw", gwText(a.addr())) + keyval("path", ""));
                }
                logins++;
            } else if (ev instanceof Event.Disconnected d && !leaving) {
                if (!quiet) {
                    System.err.println(tool + ".disconnected" + keyval("gw", gwText(d.addr())) + keyval("err", d.error()));
                }
                drops++;
            }
        }

        // The logins so far.
        public int logins() {
            return logins;
        }

        // The connections lost other than by the tool's leave.
        public int drops() {
            return drops;
        }

        // Leave as the tool's own end, which prints no disconnected line.
        public void leave(Client c) {
            leaving = true;
            c.leave();
        }

        // Fail the run with ERR as the tool's own end, which prints no
        // disconnected line.
        public void fail(Client c, Exception err) {
            leaving = true;
            c.fail(err);
        }

        // Run the loop with OPTS, HANDLER and INPUTS (Loop.run), and show this
        // log each event before HANDLER takes it.  A run that ended after its
        // last dial failed prints that dial's connect_error line, whatever -q
        // says, as lib_x2cli prints it, and throws on.
        public void run(Options opts, Handler handler, Input... inputs) throws Exception {
            try {
                Loop.run(opts, (c, ev) -> {
                    event(ev);
                    handler.event(c, ev);
                }, inputs);
            } catch (X2Exception e) {
                if (e.event() instanceof Event.Ended end && end.reason() == x2.Reason.Gateway_unreachable && !end.addr().isEmpty()) {
                    System.err.println(tool + ".connect_error" + keyval("gw", gwText(end.addr())) + keyval("path", "")
                        + keyval("err", end.error()));
                }
                throw e;
            }
        }
    }

    // The gateway ADDR, a host:port as Options.gw names it, as lib_x2cli
    // prints the address it dialed: 0.0.0.0 for an empty host.
    static String gwText(String addr) {
        return addr.startsWith(":") ? "0.0.0.0" + addr : addr;
    }

    // The body of a tool, which returns once the work is done.
    @FunctionalInterface
    public interface Body {
        void run() throws Exception;
    }

    // Print the line of the C++ tool TOOL for ERR, the error that ends it: the
    // line of an Exit whole, the refusal's line (printRefusal), else the
    // error's text as TOOL.error.  A client that ended because its dials ran
    // out prints no line here: the C++ tool prints only the connect_error line
    // that ConnLog.run printed, and none after a lost connection.
    public static void printError(String tool, Throwable err) {
        Event e = err instanceof X2Exception ? ((X2Exception)err).event() : null;
        if (e instanceof Event.Ended end && !end.intended().isEmpty()) {
            // lib_x2cli In_GUConnectMsg prints this line before it ends for Unauthorized
            System.err.println(tool + ".cluster_mismatch" + keyval("intended", end.intended()) + keyval("announced", end.announced())
                + keyval("comment", "the gateway answers for another cluster, so the stored token stays here"));
        }
        if (err instanceof Exit) {
            System.err.println(err.getMessage());
        } else if (e instanceof Event.Ended end && end.reason() == x2.Reason.Gateway_unreachable) {
            // ConnLog.run printed what the C++ tool prints
        } else if (!printRefusal(tool, err)) {
            String text = String.valueOf(err.getMessage()).replace("\\", "\\\\").replace("\"", "\\\"");
            System.err.println(tool + ".error \"" + text + "\"");
        }
    }

    // Run the tool TOOL's body RUN and exit: with 1 after printing the line
    // for the error that ended it (printError), else with 0.
    public static void main(String tool, Body run) {
        int code = 0;
        try {
            run.run();
        } catch (Exception err) {
            printError(tool, err);
            code = 1;
        }
        System.out.flush();
        System.err.flush();
        System.exit(code);
    }
}
