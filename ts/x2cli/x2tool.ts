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
// Target: tslib_x2cli (custom) -- The TypeScript client of X2: the x2cli library, its loop, its tools and its tests
// Source: ts/x2cli/x2tool.ts
//

// What the TypeScript x2read and x2write share with the C++ ones, so that a test
// can run either with the same command line.  This is the Go x2tool
// (go/internal/x2tool) in TypeScript.
//
// The command line is amc's: an option is -name:value, a bare -name sets a
// flag, and an argument without a leading dash fills the positional option.  A
// tool names the options it takes, and Parse refuses any other, so a command
// line the TypeScript tool does not carry out fails at once.  The diagnostic
// options every amc tool takes (-verbose, -debug, -trace) are taken and ignored.
//
// A gateway is named as lib_x2cli names one.  A node index ("0"), or a node and
// a gateway ("1-3"), resolves through the port variables of the local
// instance, which the tool reads from the instance's own files.  A policy word
// (random, first, lb, home) names no gateway, a URL (tcp://, ws:// or wss://)
// is dialed as it is, and any other name is a host:port.  A refusal by the
// gateway prints the C++ tool's line for it (RefusalLine), and the tool's
// connection prints lib_x2cli's lines (ConnLog).
import { spawnSync } from "node:child_process";
import { lstatSync, readFileSync, readlinkSync, realpathSync, statSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { WebSocket } from "ws";
import * as ams from "../gen/ams_gen";
import * as x2 from "../gen/x2_gen";
import { Double } from "../lib_x2cli/algo_lib";
import { SsimVal, StreamId_Print } from "../lib_x2cli/index";
import { TAIL, type Client, type ClientEvent, type ClientOptions, type WebSocketCtor } from "../lib_x2cli/client";
import { Msgrange_ParseStr, Msgrange_Resolve } from "../lib_x2cli/lib_x2prot";

const POLICY = new Set(["random", "first", "lb", "home"]);

// A command line or an environment the tool does not carry out.
export class ToolError extends Error {}

// A parsed command line: the value of each option given, by name, and the
// positional arguments in order.
export class Cmdline {
  constructor(
    readonly opt: Map<string, string>,
    readonly pos: string[],
  ) {}

  // The value of option NAME, or DFLT when the command line leaves it out.
  str(name: string, dflt: string): string {
    return this.opt.get(name) ?? dflt;
  }

  // Every value of the list option NAME, in order.
  list(name: string): string[] {
    const v = this.opt.get(name);
    return v === undefined ? [] : v.split("\n");
  }

  // Option NAME as an integer, or DFLT when the command line leaves it out.
  int(name: string, dflt: number): number {
    const v = this.opt.get(name);
    if (v === undefined) {
      return dflt;
    }
    if (!/^-?[0-9]+$/.test(v)) {
      throw new ToolError(`-${name}:${v} is not an integer`);
    }
    return Number(v);
  }

  // Option NAME as a decimal number, which may carry a fraction and an
  // exponent, or DFLT when the command line leaves it out.
  num(name: string, dflt: number): number {
    const v = this.opt.get(name);
    if (v === undefined) {
      return dflt;
    }
    if (!/^[+-]?([0-9]+\.?[0-9]*|\.[0-9]+)([eE][+-]?[0-9]+)?$/.test(v)) {
      throw new ToolError(`-${name}:${v} is not a number`);
    }
    return Number(v);
  }

  // Flag NAME, false when the command line leaves it out.  The values amc
  // writes and reads are Y, N, true, false, 1 and 0.
  bool(name: string): boolean {
    const v = this.opt.get(name);
    if (v === undefined || v === "N" || v === "false" || v === "0") {
      return false;
    }
    if (v === "Y" || v === "true" || v === "1") {
      return true;
    }
    throw new ToolError(`-${name}:${v} is not a flag value`);
  }
}

// Read ARGS, the arguments after the program name, against KNOWN, the names of
// the options the tool takes, and return the Cmdline.  A bare -name reads as
// -name:Y.  An option outside KNOWN is refused.
export function Parse(args: string[], known: string[]): Cmdline {
  // every amc tool takes the diagnostic options of algo_lib, and a parent
  // passes its own on to the tools it starts; they change what a C++ tool
  // logs, and nothing it does
  const ok = new Set([...known, "verbose", "debug", "trace"]);
  const opt = new Map<string, string>();
  const pos: string[] = [];
  for (const a of args) {
    if (!a.startsWith("-") || a === "-") {
      pos.push(a);
      continue;
    }
    const i = a.indexOf(":");
    const name = i < 0 ? a.slice(1) : a.slice(1, i);
    let value = i < 0 ? "Y" : a.slice(i + 1);
    if (!ok.has(name)) {
      throw new ToolError(`unknown option -${name}`);
    }
    if (name === "stream" && opt.has(name)) {
      // the one list option the tools take: -stream may repeat
      value = opt.get(name) + "\n" + value;
    }
    opt.set(name, value);
  }
  return new Cmdline(opt, pos);
}

// The Client options that the dial options of CMD set, as the C++ tools hand
// them to lib_x2cli.  -conn_max_retry, 6 by default, counts the passes over the
// gateway set that one outage retries, so 0 tries each gateway once and ends
// the Client.  The dials before the first login spend this budget as a later
// outage does.  -conn_backoff, in seconds and 10 by default, is the least time
// between two dials of one gateway, and 0 dials at once.  -conn_timeout, in
// seconds and 10 by default, is the time a dial has to answer, and 0 waits as
// long as the system does.  The backoff and the timeout come back in
// milliseconds, as the Client takes them.
export function ConnOptions(cmd: Cmdline): { maxRetry: number; backoff: number; timeout: number } {
  const maxRetry = cmd.int("conn_max_retry", 6);
  const backoff = cmd.num("conn_backoff", 10);
  const timeout = cmd.num("conn_timeout", 10);
  if (maxRetry < 0 || maxRetry > 0xffffffff) {
    throw new ToolError(`-conn_max_retry:${maxRetry} is not a u32`);
  }
  if (backoff < 0) {
    throw new ToolError(`-conn_backoff:${backoff} is below 0`);
  }
  if (timeout < 0) {
    throw new ToolError(`-conn_timeout:${timeout} is below 0`);
  }
  return { maxRetry, backoff: backoff * 1000, timeout: timeout * 1000 };
}

// The Client options of a tool whose command line is CMD, as the C++ tools hand
// them to lib_x2cli: the gateways that -gw names, or DFLT names when CMD has
// no -gw, each a URL, a host:port being dialed over TCP; the token that Token
// picks, with the cluster a gateway must announce to get it, and TOOL's no_env
// line when a principal names no cluster; heartbeats and pubcredit; and the dial options of ConnOptions.  A
// ws:// gateway is dialed with the `ws` package, which stops reading while the
// input is paused.
export function ToolOptions(cmd: Cmdline, dflt: string, tool: string): ClientOptions {
  const cred = Token(cmd, dflt);
  if (cred.noenv) {
    const user = cmd.str("user", "") || "root";
    process.stderr.write(`${tool}.no_env  user:${SsimVal(user)}  comment:${SsimVal("an address -gw names no cluster, so no stored token is sent; pass -env:<cluster> or set X2ENV")}\n`);
  }
  return {
    gw: ResolveGw(cmd.str("gw", ""), dflt).map((g) => (g.includes("://") ? g : "tcp://" + g)),
    token: cred.token !== "" ? cred.token : undefined,
    env: cred.env,
    hb: true,
    pubcredit: true,
    ...ConnOptions(cmd),
    WebSocket: WebSocket as unknown as WebSocketCtor,
  };
}

// V as the C++ tools print a double (algo_lib's Double).
export function DoubleText(v: number): string {
  return Double(v);
}

// MS, milliseconds since the epoch, as the C++ tools print an algo.UnTime: the
// local date and time to the second, ISO 8601, then a dot and the fraction of
// the second with its trailing zeros dropped, when there is one, then the zone's
// offset, as in -05:00, so the text names MS on every host.  The clock of
// JavaScript counts milliseconds, so the fraction has three digits at most.  The
// zero time is the unset value and prints as the empty string.
export function UnTime(ms: number): string {
  let ret = "";
  if (ms !== 0) {
    const d = new Date(ms);
    const p = (n: number, width = 2) => String(n).padStart(width, "0");
    ret = `${p(d.getFullYear(), 4)}-${p(d.getMonth() + 1)}-${p(d.getDate())}T${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}`;
    if (d.getMilliseconds() !== 0) {
      ret += "." + p(d.getMilliseconds(), 3).replace(/0+$/, "");
    }
    const off = -d.getTimezoneOffset() * 60;
    const mag = Math.abs(off);
    ret += `${off < 0 ? "-" : "+"}${p(Math.floor(mag / 3600))}:${p(Math.floor((mag % 3600) / 60))}`;
  }
  return ret;
}

// ID as the C++ code prints an ams.ProcId: its process type by name, its node
// index and its process index, joined by dashes.
export function ProcIdText(id: ams.ProcId): string {
  return `${ams.Proctype_Print(id.proctype)}-${id.nodeidx}-${id.procidx}`;
}

// The rows of the colon-separated account table PATH (/etc/passwd), each
// split at its colons; an absent file has none.  Node has no getpwuid, so the
// TypeScript tool reads the file it reads on a host whose accounts are local,
// and an account that only a directory service (NSS) lists stays unseen.
function AccountRows(path: string): string[][] {
  let text = "";
  try {
    text = readFileSync(path, "utf8");
  } catch {
    // an absent table lists no account
  }
  return text.split("\n").filter((line) => line !== "" && !line.startsWith("#")).map((line) => line.split(":"));
}

// Why the file or directory PATH may hold what another account wrote, or an
// empty string when no other account may write it (lib_x2cli PathRefusal): its
// owner is the effective user or root, and neither its group nor other users
// have a write bit.  The C++ tools admit a group write bit for the user's
// private group when the path carries no POSIX access ACL, since under an ACL
// the group bits show the ACL's mask.  Node reads no system extended
// attribute, so this tool sees no ACL, and it refuses every group write bit.
// The reason names the remedy.
export function PathRefusal(path: string): string {
  let ret = "";
  const euid = process.geteuid?.() ?? -1;
  let st;
  try {
    st = statSync(path);
  } catch {
    st = undefined;
  }
  if (st === undefined) {
    ret = "it is missing";
  } else if (st.uid !== euid && st.uid !== 0) {
    const owner = AccountRows("/etc/passwd").find((f) => Number(f[2]) === st.uid);
    ret = `another account owns it (${owner ? owner[0] : "uid " + st.uid}); name the instance with X2INITDIR`;
  } else if ((st.mode & 0o022) !== 0) {
    ret = `another account may write it; run chmod g-w,o-w ${resolve(path)}, or name the instance with X2INITDIR`;
  }
  return ret;
}

// True when no other account may write PATH (PathRefusal).
function OwnPathQ(path: string): boolean {
  return PathRefusal(path) === "";
}

// PATH resolved to its physical form, absolute with every symlink followed, or
// "" when it is missing (lib_x2cli RealPath).  The native realpath(3) follows a
// link before a ".." after it, as C++ does; Node's own realpathSync drops
// "name/.." from the text first, so it would name another directory.
export function RealPath(path: string): string {
  try {
    return realpathSync.native(path);
  } catch {
    return "";
  }
}

// True when DIR is a sticky directory owned by the effective user or root,
// which lets another account rename only its own entries.
function StickyTrustQ(dir: string): boolean {
  const euid = process.geteuid?.() ?? -1;
  try {
    const st = statSync(dir);
    return (st.mode & 0o1000) !== 0 && (st.uid === euid || st.uid === 0);
  } catch {
    return false;
  }
}

// True when no other account may replace ENTRY, a name in the directory DIR
// (lib_x2cli LookupOwnQ): no other account may write DIR, or DIR is a trusted
// sticky directory and ENTRY, as lstat sees it, is owned by the effective
// user or root.
function LookupOwnQ(dir: string, entry: string): boolean {
  const euid = process.geteuid?.() ?? -1;
  let entryOwn = false;
  try {
    const st = lstatSync(entry);
    entryOwn = st.uid === euid || st.uid === 0;
  } catch {
    entryOwn = false;
  }
  return (StickyTrustQ(dir) && entryOwn) || OwnPathQ(dir);
}

// The name READ returns as bytes, decoded as UTF-8, or undefined when READ
// fails or the decoded string does not encode back to the same bytes: a name
// decoded with a replacement character, or with a leading byte-order mark
// dropped, would name another entry than the kernel reaches.
export function ExactName(read: () => Buffer): string | undefined {
  try {
    const bytes = read();
    const ret = new TextDecoder("utf-8", { fatal: true, ignoreBOM: true }).decode(bytes);
    return Buffer.from(ret, "utf8").equals(bytes) ? ret : undefined;
  } catch {
    return undefined;
  }
}

// The first directory the kernel looks a name up in while it resolves PATH
// that lets another account replace that name, or "" when none does
// (lib_x2cli LinkWalkRefusedPath).  The walk resolves PATH as the kernel
// does, from / (a relative PATH from the physical working directory), one name
// at a time, and judges each directory it looks a name up in: every directory
// on PATH, and at every link of a chain, the directories on the way to where
// that link leads, the directories holding the intermediate links included.
// A name refused in a trusted sticky directory is another account's entry,
// and the walk returns the entry, so the refusal never names a shared sticky
// directory such as /tmp.  A walk that meets more than 40 links returns the
// link it stopped at.  Node reads a name as UTF-8 and replaces a byte that is
// not, which names another entry than the kernel reaches, so the walk refuses
// a link whose target is no UTF-8 (the link) and a relative PATH under a
// working directory whose name is none, or that cannot be found (".").
export function LinkWalkRefusedPath(path: string): string {
  const wd = path.startsWith("/") ? "" : ExactName(() => realpathSync.native(".", { encoding: "buffer" }));
  let refused = !path.startsWith("/") && wd === undefined ? "." : "";
  let cur = "/";
  let rest = refused !== "" ? "" : path.startsWith("/") ? path : `${wd}/${path}`;
  let nlink = 0;
  while (rest !== "" && refused === "") {
    const slash = rest.indexOf("/");
    const name = slash < 0 ? rest : rest.slice(0, slash);
    rest = slash < 0 ? "" : rest.slice(slash + 1);
    const entry = `${cur === "/" ? "" : cur}/${name}`;
    let st: ReturnType<typeof lstatSync> | undefined;
    try {
      st = lstatSync(entry);
    } catch {
      st = undefined;
    }
    if (name === "" || name === ".") {
      // names the directory the walk is in
    } else if (name === "..") {
      cur = dirname(cur);
    } else if (!LookupOwnQ(cur, entry)) {
      refused = StickyTrustQ(cur) ? entry : cur;
    } else if (st === undefined) {
      rest = "";
    } else if (st.isSymbolicLink() && nlink >= 40) {
      refused = entry;
    } else if (st.isSymbolicLink()) {
      nlink++;
      const target = ExactName(() => readlinkSync(entry, { encoding: "buffer" }));
      if (target === undefined) {
        refused = entry;
      } else {
        cur = target.startsWith("/") ? "/" : cur;
        rest = `${target}/${rest}`;
      }
    } else {
      cur = entry;
    }
  }
  return refused;
}

// True when PATH names a directory; FILEQ asks for a file instead.
function KindQ(path: string, fileq: boolean): boolean {
  try {
    const st = statSync(path);
    return fileq ? st.isFile() : st.isDirectory();
  } catch {
    return false;
  }
}

// PATH when another account may write where it leads (OwnPathQ), else the
// first directory on the way there, at every link of the chain, that lets
// another account replace a name in it (LinkWalkRefusedPath), else "" (lib_x2cli
// PathOrAncestorRefused).
function PathOrAncestorRefused(path: string): string {
  return OwnPathQ(path) ? LinkWalkRefusedPath(path) : path;
}

// The first path an instance in DIR is read from that another account may
// write, or "" when none is (lib_x2cli InstanceRefusedPath): DIR, DIR/data,
// DIR/data/atfdb, and each of var.ssim and token.ssim that exists there, each
// with every directory above where it leads (PathOrAncestorRefused).
export function InstanceRefusedPath(dir: string): string {
  const data = join(dir, "data");
  const atfdb = join(data, "atfdb");
  const varfile = join(atfdb, "var.ssim");
  const token = join(atfdb, "token.ssim");
  let ret = PathOrAncestorRefused(dir);
  if (ret === "" && KindQ(data, false)) {
    ret = PathOrAncestorRefused(data);
  }
  if (ret === "" && KindQ(atfdb, false)) {
    ret = PathOrAncestorRefused(atfdb);
  }
  if (ret === "" && KindQ(varfile, true)) {
    ret = PathOrAncestorRefused(varfile);
  }
  if (ret === "" && KindQ(token, true)) {
    ret = PathOrAncestorRefused(token);
  }
  return ret;
}

// The directory of the local instance, found as lib_x2cli finds it
// (GetInitdir): $X2INITDIR, else the path in the temp/x2dir pointer file,
// which x2sup -temp writes, else the current directory, which is where a
// deployed instance runs its tools.  The instance's files name the gateway the
// tool sends its token to, so the two cases that read the working directory
// take an instance only when no other account may write a path it is read
// from: the working directory and every directory above it, the pointer and
// temp/, each with every directory above where it leads, and the instance's
// paths (InstanceRefusedPath).  The pointer's directory
// is returned resolved (RealPath), the path the test judged.  A refused instance is no
// instance, and the return is empty; when the refused directory holds an
// instance, stderr gets lib_x2cli's instance_refused line naming the path and
// the remedy.
export function Initdir(): string {
  let ret = process.env.X2INITDIR ?? "";
  if (ret === "") {
    const pointer = KindQ("temp/x2dir", true);
    let refused = !pointer ? "" : !OwnPathQ(".") ? "." : LinkWalkRefusedPath(".");
    if (pointer && refused === "") {
      // temp and the pointer are judged where they lead, with every directory
      // above, as an instance file is: either may be a link
      refused = PathOrAncestorRefused("temp") || PathOrAncestorRefused("temp/x2dir");
    }
    let found = "";
    if (pointer && refused === "") {
      let named = "";
      try {
        named = readFileSync("temp/x2dir", "utf8").trim();
      } catch {
        // an unreadable pointer names no instance
        named = "";
      }
      found = named === "" ? "" : RealPath(named);
      if (named !== "" && found === "") {
        refused = named;
      }
    } else if (!pointer) {
      found = ".";
    }
    if (refused === "" && found !== "") {
      refused = InstanceRefusedPath(found);
    }
    ret = refused === "" ? found : "";
    // a refused directory says why only when it holds an instance
    if (refused !== "" && (pointer || KindQ("data/atfdb/var.ssim", true))) {
      process.stderr.write(`lib_x2cli.instance_refused  path:${SsimVal(refused)}  comment:${SsimVal(PathRefusal(refused))}\n`);
    }
  }
  return ret;
}

// The attributes of each line of the file PATH whose head is HEAD.  A file
// that is absent or unreadable holds none, as lib_x2cli reads one, so every
// client sees the same instance.
function ReadInstanceFile(path: string, head: string): Map<string, string>[] {
  let text = "";
  try {
    text = readFileSync(path, "utf8");
  } catch {
    // an absent or unreadable file holds no row
    text = "";
  }
  return text.split("\n").map(SsimAttrs).filter((attr) => attr.get("") === head);
}

// The variables of the instance in directory DIR by name, as x2cfg prints
// them: the port variables and the cluster's name (x2env) from
// data/atfdb/var.ssim, and initdir, DIR itself, when the file holds any.  With
// TOKEN, each principal's token from data/atfdb/token.ssim as x2token_<user>.
// A directory with no instance, and an empty DIR, which names no instance
// (Initdir), give none.
export function InstanceVarsIn(dir: string, token: boolean): Map<string, string> {
  const ret = new Map<string, string>();
  if (dir === "") {
    return ret;
  }
  for (const attr of ReadInstanceFile(join(dir, "data/atfdb/var.ssim"), "atfdb.var")) {
    if ((attr.get("var") ?? "") !== "") {
      ret.set(attr.get("var")!, attr.get("value") ?? "");
    }
  }
  if (ret.size > 0) {
    ret.set("initdir", dir);
  }
  if (token) {
    for (const attr of ReadInstanceFile(join(dir, "data/atfdb/token.ssim"), "x2db.token")) {
      if ((attr.get("user") ?? "") !== "") {
        ret.set(`x2token_${attr.get("user")}`, attr.get("token") ?? "");
      }
    }
  }
  return ret;
}

// The variables of the local instance by name, as x2cfg prints them.  See
// InstanceVarsIn.
export function InstanceVars(token = false): Map<string, string> {
  return InstanceVarsIn(Initdir(), token);
}

// True when NAME is a node index or a node and a gateway: digits with at most
// one dash.
export function ShortQ(name: string): boolean {
  return /^[0-9-]+$/.test(name) && name.split("-").length <= 2;
}

// The host:port of the gateway NAME, a node index or a node and a gateway, from
// the port variables VARS.  A variable counts when x2cfg prints it, as
// lib_x2cli counts one, so the empty ip of a local instance gives :<port>,
// which dials this host.  The address on the ext plane (x2<n><g>netextip) comes
// first, as the C++ tools ask lib_x2cli for that plane, and the plain one serves
// when there is none.  The TypeScript tools dial TCP alone, so a gateway that
// serves the x2 framing on a socket file alone is refused.
export function ResolveShort(name: string, vars: Map<string, string>): string {
  const [node, proc] = name.split("-");
  const key = "x2" + node + (proc ?? "0");
  const ip = vars.get(key + "netextip") ?? vars.get(key + "ip");
  const port = vars.get(key + "port");
  if (ip !== undefined && port !== undefined) {
    return ip + ":" + port;
  }
  if (vars.has("x2l" + node + (proc ?? "0") + "path")) {
    throw new ToolError(`gateway ${name} serves a socket file alone, which the TypeScript client does not dial`);
  }
  throw new ToolError(`gateway ${name}: no port variables ${key}ip and ${key}port`);
}

// The host:port of each gateway that SPEC, a -gw value, names: a comma-separated
// list whose elements are policy words and gateways, a gateway being a node
// index, a node and a gateway, or a host:port, and several joined by | one
// element.  As in lib_x2cli, the gateways named are the set, in the order
// given, and a list that names none stands for every gateway node of the
// instance, in node order.  A policy word names no gateway; the TypeScript
// client carries no policy, so it dials the set in order.  An empty SPEC reads
// as DFLT.
export function ResolveGw(spec: string, dflt: string): string[] {
  let vars: Map<string, string> | undefined;
  const ret: string[] = [];
  for (const name of GwTerms(spec || dflt)) {
    if (ShortQ(name)) {
      vars = vars ?? InstanceVars();
      ret.push(ResolveShort(name, vars));
    } else {
      ret.push(name);
    }
  }
  if (ret.length === 0) {
    vars = vars ?? InstanceVars();
    for (let node = 0; vars.has(`x2${node}0port`) || vars.has(`x2l${node}0path`); node++) {
      ret.push(ResolveShort(String(node), vars));
    }
  }
  if (ret.length === 0) {
    throw new ToolError(`-gw:${spec || dflt} names no gateway of the local instance`);
  }
  return ret;
}

// The gateway terms SPEC, a -gw value, names, as lib_x2cli InstallGwList reads
// it: comma-separated elements, each read trimmed; an empty element names
// nothing, an element that is a policy word sets the policy and names no
// gateway, and any other element names the terms it joins with |, each read
// trimmed.  A policy word joined with | to another term is a term itself, an
// address.  The dial list (ResolveGw) and the token gate (InstanceGwQ) both
// read SPEC here, so the gateways the token may go to are the ones the tool
// dials.
export function GwTerms(spec: string): string[] {
  return spec
    .split(",")
    .map((elem) => elem.trim())
    .filter((elem) => elem !== "" && !POLICY.has(elem))
    .flatMap((elem) => elem.split("|").map((name) => name.trim()))
    .filter((name) => name !== "");
}

// True when every gateway that SPEC, a -gw value, names (GwTerms) is one of
// the local instance's, whose variables are VARS: a node index, a node and a
// gateway, or an address the instance's port variables name (InstanceAddrQ).
export function InstanceGwQ(spec: string, vars: Map<string, string>): boolean {
  return GwTerms(spec).every((name) => ShortQ(name) || InstanceAddrQ(name, vars));
}

// True when HOST, the host of a dialed address, names the loopback: empty,
// 127.0.0.1 or localhost.
function LoopbackQ(host: string): boolean {
  return host === "" || host === "127.0.0.1" || host === "localhost";
}

// True when TERM, a gateway named by address or socket path, is a gateway of
// the instance whose variables are VARS (lib_x2cli InstanceGwQ): a socket path
// an x2<n><p>path variable holds, or the host:port of one gateway, both read
// from that gateway's variables: its x2<s><n><p>port variable holds the port,
// and the host is the value of one of its ip variables (x2<s><n><p>ip,
// x2<s><n><p>ip_<plane>), or the loopback when one of them is empty or the
// loopback or the gateway has none (lib_x2cli GwVarAddrQ).
export function InstanceAddrQ(term: string, vars: Map<string, string>): boolean {
  const i = term.lastIndexOf(":");
  const host = i >= 0 ? term.slice(0, i) : term;
  const port = i >= 0 ? term.slice(i + 1) : "";
  const gw = [...vars].filter(([name]) => name.startsWith("x2"));
  const addrQ = (key: string): boolean => {
    const ips = gw.filter(([name]) => name === key + "ip" || name.startsWith(key + "ip_")).map(([, value]) => value);
    return ips.some((value) => value === host || (LoopbackQ(host) && LoopbackQ(value))) || (ips.length === 0 && LoopbackQ(host));
  };
  return gw.some(([name, value]) => (name.endsWith("path") && value === term)
    || (name.endsWith("port") && value === port && addrQ(name.slice(0, -4))));
}

// The attributes of the ssim tuple LINE by name, and its head under the empty
// name.  A value may be quoted, with \" and \\ inside.
export function SsimAttrs(line: string): Map<string, string> {
  const ret = new Map<string, string>();
  let rest = line.trim();
  const sp = rest.indexOf(" ");
  ret.set("", sp < 0 ? rest : rest.slice(0, sp));
  rest = sp < 0 ? "" : rest.slice(sp).trimStart();
  while (rest !== "") {
    const colon = rest.indexOf(":");
    const name = colon < 0 ? rest : rest.slice(0, colon);
    rest = colon < 0 ? "" : rest.slice(colon + 1);
    let value = "";
    if (rest.startsWith('"')) {
      let i = 1;
      for (; i < rest.length && rest[i] !== '"'; i++) {
        if (rest[i] === "\\" && i + 1 < rest.length) {
          i++;
        }
        value += rest[i];
      }
      rest = rest.slice(i + 1);
    } else {
      const end = rest.indexOf(" ");
      value = end < 0 ? rest : rest.slice(0, end);
      rest = end < 0 ? "" : rest.slice(end);
    }
    ret.set(name, value);
    rest = rest.trimStart();
  }
  return ret;
}

// The token of principal USER on the cluster ENV: the token that the local
// instance's variables VARS hold for it (x2token_<user>) when the instance's
// cluster (x2env) is ENV, else the token of the x2db.token row of HOME, the
// text of the user's token file, for USER on ENV, else empty (lib_x2cli
// ResolveToken).  A host that deployed several clusters holds the instance
// tokens of the last one alone.
export function PrincipalToken(user: string, env: string, vars: Map<string, string>, home: string): string {
  const token = vars.get("x2token_" + user) ?? "";
  let ret = env !== "" && vars.get("x2env") === env && token !== "" ? token : "";
  if (ret === "") {
    for (const line of home.split("\n")) {
      const attr = SsimAttrs(line);
      if (attr.get("") === "x2db.token" && attr.get("user") === user && (attr.get("env") ?? "") === env) {
        ret = attr.get("token") ?? "";
      }
    }
  }
  return ret;
}

// The name under which credd holds the token of principal USER on the cluster
// ENV: x2.<env>.<user> (lib_x2cli GetCredName).
export function CredName(user: string, env: string): string {
  return "x2." + env + "." + user;
}

// A node program that connects to the unix socket its first argument names,
// sends its second argument, and prints what the daemon answers up to the
// first newline or the end of the connection.
const CREDD_REQUEST = [
  'const s = require("net").connect(process.argv[1]);',
  'let r = "";',
  's.setEncoding("utf8");',
  's.on("connect", () => s.write(process.argv[2]));',
  's.on("data", (d) => { r += d; if (r.includes("\\n")) { s.destroy(); } });',
  's.on("error", () => {});',
  's.on("close", () => process.stdout.write(r));',
].join("\n");

// The token credd holds for principal USER on the cluster ENV (CredName), or
// empty when ENV is empty, no daemon answers on $HOME/.ssh/credd/credd.sock,
// or it refuses or holds no such name (lib_x2cli TokenFromCredd).  The request
// is one lib_cred.ShowReq tuple on one line; the reply is one lib_cred.Value
// or lib_cred.Error tuple on one line, read within two seconds (lib_cred
// Request).  Token is synchronous and node's sockets are not, so a child node
// makes the request; the secret comes back on its stdout pipe.
export function CreddToken(user: string, env: string): string {
  let ret = "";
  if (env !== "") {
    const sock = join(process.env.HOME ?? "", ".ssh", "credd", "credd.sock");
    const req = "lib_cred.ShowReq  client:" + SsimVal("x2tool") + "  name:" + SsimVal(CredName(user, env)) + "\n";
    const child = spawnSync(process.execPath, ["-e", CREDD_REQUEST, sock, req], { encoding: "utf8", timeout: 2000 });
    const attr = SsimAttrs((child.stdout ?? "").trim());
    ret = attr.get("") === "lib_cred.Value" ? attr.get("value") ?? "" : "";
  }
  return ret;
}

// The cluster the tool means to reach, named before any gateway answers
// (lib_x2cli IntendedEnv): the tool's -env, else $X2ENV, else the local
// instance's x2env when SPEC, a -gw value, names the instance's own gateways
// (InstanceGwQ).  A gateway named by its address belongs to no known cluster,
// so the return is empty there.
export function IntendedEnv(cmd: Cmdline, spec: string): string {
  let ret = cmd.str("env", "") || (process.env.X2ENV ?? "");
  if (ret === "") {
    const vars = InstanceVars();
    ret = InstanceGwQ(spec, vars) ? vars.get("x2env") ?? "" : "";
  }
  return ret;
}

// The credential the tool logs in with: TOKEN, the bearer token, empty to log
// in with no credentials; ENV, the cluster a gateway must announce before the
// token goes to it, set when the token is a stored one; and NOENV, set when a
// principal was named but no cluster was, so no stored token goes out.
export interface Cred {
  token: string;
  env: string;
  noenv: boolean;
}

// The credential the tool logs in with, picked as lib_x2cli picks it
// (SetCred, IntendedEnv, ResolveToken).  An explicit -token wins.  Otherwise
// -user, or -r for root, names a principal, and its token is the one the
// local instance holds for it on the intended cluster, else the one that
// ~/.x2/token.ssim holds for it there, else the one credd holds for it there
// (CreddToken), else empty; a gateway must then announce that cluster.  With no intended cluster, no stored token goes out
// (NOENV).  With no principal named, the token is $X2TOKEN, or empty.
export function Token(cmd: Cmdline, dflt: string): Cred {
  const user = cmd.str("user", "") || (cmd.bool("r") ? "root" : "");
  const ret: Cred = { token: cmd.str("token", ""), env: "", noenv: false };
  if (ret.token === "" && user === "") {
    ret.token = process.env.X2TOKEN ?? "";
  } else if (ret.token === "") {
    const spec = cmd.str("gw", "") || dflt;
    ret.env = IntendedEnv(cmd, spec);
    ret.noenv = ret.env === "";
    let home = "";
    try {
      home = readFileSync(join(process.env.HOME ?? "", ".x2", "token.ssim"), "utf8");
    } catch {
      // an absent file holds no token
    }
    ret.token = ret.noenv ? "" : PrincipalToken(user, ret.env, InstanceVars(true), home);
    if (!ret.noenv && ret.token === "") {
      ret.token = CreddToken(user, ret.env);
    }
  }
  return ret;
}

// The range [BEG, END) that TEXT, the text after a stream's @, names for an open
// that answered START, where a reader of the open starts, and EOF, or null for
// an empty TEXT or one off the grammar (lib_x2cli/lib_x2prot.ts).  A left
// endpoint left out starts at START, and a null TEXT is a stream named without
// a range, which follows the tail from START.  An END of TAIL follows the tail.
export function ReadRange(text: string | null, start: bigint, eof: bigint): [bigint, bigint] | null {
  const parse = Msgrange_ParseStr(text ?? "");
  let ret: [bigint, bigint] | null = null;
  if (text === null) {
    ret = [start, TAIL];
  } else if (text !== "" && parse.ok) {
    const pos = Msgrange_Resolve(parse.msgrange, eof, start);
    ret = [pos.beg, parse.msgrange.follow ? TAIL : pos.end];
  }
  return ret;
}

// The line that the C++ tool TOOL prints for the gateway's refusal EV, and
// whether it goes to stdout, where the C++ tool prints a stream_closed line, or
// to stderr; null for an event that carries no refusal.  The C++ tool prints
// the gateway's frame, so a write role the gateway closed ("writeend" why 1)
// prints as the close, and a refused write reopen ("writeend" why 2) or a
// refused sync ("syncend" why 1) as the gateway's error.
export function RefusalLine(tool: string, ev: ClientEvent): { line: string; stdout: boolean } | null {
  let ret: { line: string; stdout: boolean } | null = null;
  if (ev.kind === "rejected") {
    ret = {
      line: `${tool}.reject  stream_id:${StreamId_Print(new x2.StreamId(ev.sid))}  seq:${ev.beg}  reason:${SsimVal(x2.Reason_Print(new x2.Reason(ev.reason)))}  comment:${SsimVal("publish rejected; not recoverable")}`,
      stdout: false,
    };
  } else if (ev.kind === "closed" || (ev.kind === "writeend" && ev.why === x2.UAWriteEndMsg_why_Enum.closed)) {
    const reason = ev.kind === "closed" ? ev.reason : ev.closereason;
    ret = {
      line: `${tool}.stream_closed  stream_id:${StreamId_Print(new x2.StreamId(ev.sid))}  reason:${SsimVal(x2.Closereason_Print(new x2.Closereason(reason)))}`,
      stdout: true,
    };
  } else if (
    ev.kind === "gwerror" ||
    (ev.kind === "writeend" && ev.why === x2.UAWriteEndMsg_why_Enum.refused) ||
    (ev.kind === "syncend" && ev.why === x2.UASyncEndMsg_why_Enum.refused)
  ) {
    ret = {
      line: `${tool}.gw_error  reason:${SsimVal(x2.Reason_Print(new x2.Reason(ev.reason)))}  text:${SsimVal(ev.text)}`,
      stdout: false,
    };
  }
  return ret;
}

// The tool is ending: Exit ran, and the events that come while stdout and
// stderr drain change nothing.
let exiting = false;

// End the tool with exit code CODE once stdout and stderr have taken what was
// written to them, since a pipe takes it later.  The first call decides the
// code.
export function Exit(code: number): void {
  if (!exiting) {
    exiting = true;
    process.stdout.write("", () => process.stderr.write("", () => process.exit(code)));
  }
}

// The gateway ADDR, as the Client's events name it, as lib_x2cli prints the
// address it dialed: host:port, with 0.0.0.0 for an empty host.
export function AddrText(addr: string): string {
  const hostport = addr.replace(/^[a-z]+:\/\//, "").replace(/\/.*$/, "");
  return hostport.startsWith(":") ? "0.0.0.0" + hostport : hostport;
}

// What a tool prints about its connections, on stderr and under the tool's
// name TOOL, as lib_x2cli prints them of a C++ tool's connection:
//
//   <tool>.connected  gw:<gw>  path:<path>                a login after the first one
//   <tool>.disconnected  gw:<gw>  err:<err>               a connection ended, other than by the tool's leave
//   <tool>.connect_error  gw:<gw>  path:<path>  err:<err>  the client ended after its last dial failed
//
// gw is the gateway's host:port (AddrText), and err the socket's error, empty
// when the gateway closed the connection or the client hung up a silent one.
// path names a gateway's socket file, which the TypeScript client never
// dials, so it is empty.  QUIET (-q) silences the first two lines, and the
// tool's own leave the last two.  A tool that is ending prints none of them.  The log counts the logins and the
// connections lost other than by the tool's leave, which the report of x2read
// prints as n_connect and n_disconnect.
export class ConnLog {
  #logins = 0;
  #drops = 0;
  #leaving = false;

  constructor(
    readonly tool: string,
    readonly quiet: boolean,
  ) {}

  // Print the line of the Client's event EV, when it has one.  The tool hands
  // the log each event before it handles the event itself.
  event(ev: ClientEvent) {
    let line = "";
    if (ev.kind === "authok" && this.#logins > 0 && !this.quiet) {
      line = `${this.tool}.connected  gw:${SsimVal(AddrText(ev.addr))}  path:${SsimVal("")}`;
    } else if (ev.kind === "disconnected" && !this.#leaving && !this.quiet) {
      line = `${this.tool}.disconnected  gw:${SsimVal(AddrText(ev.addr))}  err:${SsimVal(ev.error)}`;
    } else if (ev.kind === "ended" && ev.dial && !this.#leaving) {
      line = `${this.tool}.connect_error  gw:${SsimVal(AddrText(ev.addr))}  path:${SsimVal("")}  err:${SsimVal(ev.error)}`;
    }
    if (ev.kind === "authok") {
      this.#logins++;
    } else if (ev.kind === "disconnected" && !this.#leaving) {
      this.#drops++;
    }
    if (line !== "" && !exiting) {
      process.stderr.write(line + "\n");
    }
  }

  // The logins so far.
  get logins(): number {
    return this.#logins;
  }

  // The connections lost other than by the tool's leave.
  get drops(): number {
    return this.#drops;
  }

  // Leave the client C as the tool's own end, which prints no disconnected
  // line.
  leave(c: Client) {
    this.#leaving = true;
    c.leave();
  }
}

// End the tool TOOL for the Client's end EV, as the C++ tool ends when
// lib_x2cli ends.  A gateway that announced another cluster prints
// cluster_mismatch first.  A spent retry budget prints nothing past the connection's
// lines (ConnLog), connect_error or disconnected, and exits 1.  Any other
// reason prints the tool's error line.
export function Ended(tool: string, ev: Extract<ClientEvent, { kind: "ended" }>): void {
  if (ev.mismatch !== undefined && !exiting) {
    // lib_x2cli In_GUConnectMsg prints this line before it ends for Unauthorized
    process.stderr.write(`${tool}.cluster_mismatch  intended:${SsimVal(ev.mismatch.intended)}  announced:${SsimVal(ev.mismatch.announced)}  comment:${SsimVal("the gateway answers for another cluster, so the stored token stays here")}\n`);
  }
  if (ev.reason === x2.ReasonEnum.Gateway_unreachable) {
    Exit(1);
  } else {
    Fail(tool, null, `the client ended, reason ${x2.Reason_Print(new x2.Reason(ev.reason))}`);
  }
}

// Print the line the C++ tool TOOL prints for the refusal EV, or the error
// TEXT, and end the tool with exit code 1.  A tool that is ending prints
// nothing more, as the C++ tool ends at its first refusal.
export function Fail(tool: string, ev: ClientEvent | null, text: string): void {
  const r = ev === null ? null : RefusalLine(tool, ev);
  if (exiting) {
    // the tool's end is decided
  } else if (r !== null && r.stdout) {
    process.stdout.write(r.line + "\n");
  } else if (r !== null) {
    process.stderr.write(r.line + "\n");
  } else {
    process.stderr.write(`${tool}.error ${JSON.stringify(text)}\n`);
  }
  Exit(1);
}
