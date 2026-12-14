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
// Target: golib_x2cli (custom) -- The Go client of X2: the x2cli library, its loop, its tools and its tests
// Source: go/internal/x2tool/x2tool.go
//

// Package x2tool holds what the Go x2read and x2write share with the C++ ones,
// so that a test can run either with the same command line.
//
// The command line is amc's: an option is -name:value, a bare -name sets a flag,
// and an argument without a leading dash fills the positional option.  A tool
// names the options it takes, and Parse refuses any other, so a command line
// the Go tool does not carry out fails at once.  The diagnostic options every amc
// tool takes (-verbose, -debug, -trace) are taken and ignored.
//
// A gateway is named as lib_x2cli names one.  A node index ("0"), or a node and
// a gateway ("1-3"), resolves through the port variables of the local instance,
// which the tool reads from the instance's own files.  A policy word (random, first, lb, home) stands for
// every gateway node of the instance, and any other name is a host:port.
package x2tool

import (
	"bufio"
	"fmt"
	"math"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"

	"algox2/go/algo_lib"
	"algox2/go/gen/ams"
)

// LimitProcs caps the Go runtime at two processors unless GOMAXPROCS is set.
// A tool runs one event loop, as a C++ tool runs one thread.  The runtime's
// default of one processor per core gives each tool dozens of threads on a large
// host, so a test that starts fifty readers runs out of tasks.
func LimitProcs() {
	if os.Getenv("GOMAXPROCS") == "" {
		runtime.GOMAXPROCS(2)
	}
}

// Cmdline is a parsed command line: the value of each option given, by name,
// and the positional arguments in order.
type Cmdline struct {
	opt map[string]string
	Pos []string
}

// Parse reads ARGS, the arguments after the program name, against KNOWN, the
// names of the options the tool takes.  A bare -name reads as -name:Y.  An
// option outside KNOWN is an error.
func Parse(args []string, known []string) (*Cmdline, error) {
	// every amc tool takes the diagnostic options of algo_lib, and a parent
	// passes its own on to the tools it starts, so they come with any command
	// line, with -v and -d as their aliases; they change what a C++ tool logs,
	// and nothing it does
	ok := map[string]bool{"verbose": true, "v": true, "debug": true, "d": true, "trace": true}
	for _, k := range known {
		ok[k] = true
	}
	ret := &Cmdline{opt: map[string]string{}}
	for _, a := range args {
		if !strings.HasPrefix(a, "-") || a == "-" {
			ret.Pos = append(ret.Pos, a)
			continue
		}
		name, value, has := strings.Cut(a[1:], ":")
		if !has {
			value = "Y"
		}
		if !ok[name] {
			return nil, fmt.Errorf("unknown option -%s", name)
		}
		if prev, seen := ret.opt[name]; seen && name == "stream" {
			// the one list option the tools take: -stream may repeat
			value = prev + "\n" + value
		}
		ret.opt[name] = value
	}
	return ret, nil
}

// Str returns the value of option NAME, or DFLT when the command line leaves
// it out.
func (c *Cmdline) Str(name, dflt string) string {
	if v, ok := c.opt[name]; ok {
		return v
	}
	return dflt
}

// List returns every value of the list option NAME, in order.
func (c *Cmdline) List(name string) []string {
	if v, ok := c.opt[name]; ok {
		return strings.Split(v, "\n")
	}
	return nil
}

// Uint32 returns option NAME, an amc u32, or DFLT when the command line
// leaves it out.
func (c *Cmdline) Uint32(name string, dflt uint32) (uint32, error) {
	v, ok := c.opt[name]
	if !ok {
		return dflt, nil
	}
	n, err := strconv.ParseUint(v, 10, 32)
	if err != nil {
		return 0, fmt.Errorf("-%s:%s is not an unsigned 32-bit integer", name, v)
	}
	return uint32(n), nil
}

// Seconds returns option NAME, an amc double that counts seconds, as a
// duration, or DFLT when the command line leaves it out.
func (c *Cmdline) Seconds(name string, dflt time.Duration) (time.Duration, error) {
	v, ok := c.opt[name]
	if !ok {
		return dflt, nil
	}
	sec, err := strconv.ParseFloat(v, 64)
	if err != nil || math.IsNaN(sec) || math.IsInf(sec, 0) || sec > float64(math.MaxInt64)/float64(time.Second) {
		return 0, fmt.Errorf("-%s:%s is not a number of seconds", name, v)
	}
	return time.Duration(sec * float64(time.Second)), nil
}

// Bool returns flag NAME, false when the command line leaves it out.  The
// values amc writes and reads are Y, N, true, false, 1 and 0.
func (c *Cmdline) Bool(name string) (bool, error) {
	v, ok := c.opt[name]
	switch {
	case !ok:
		return false, nil
	case v == "Y" || v == "true" || v == "1":
		return true, nil
	case v == "N" || v == "false" || v == "0":
		return false, nil
	}
	return false, fmt.Errorf("-%s:%s is not a flag value", name, v)
}

// BoolOr returns flag NAME, or DFLT when the command line leaves it out.
func (c *Cmdline) BoolOr(name string, dflt bool) (bool, error) {
	if _, ok := c.opt[name]; !ok {
		return dflt, nil
	}
	return c.Bool(name)
}

// portVars returns the port variables of the local instance, by name.  An
// instance-less run returns none.
func portVars() map[string]string {
	return instanceVars(false)
}

// accountCache holds what accountRows and accountEntry read, by getent
// argument list, so a process asks getent once per question however many
// paths it judges.
var accountCache = map[string][][]string{}

// accountCacheMu guards accountCache.
var accountCacheMu sync.Mutex

// getentRows returns the rows getent prints for ARGS, each split at its
// colons, read once per process (accountCache).  A host with no getent
// prints none.
func getentRows(args ...string) [][]string {
	accountCacheMu.Lock()
	defer accountCacheMu.Unlock()
	key := strings.Join(args, " ")
	ret, ok := accountCache[key]
	if !ok {
		b, _ := exec.Command("getent", args...).Output()
		for _, line := range strings.Split(string(b), "\n") {
			if line != "" && !strings.HasPrefix(line, "#") {
				ret = append(ret, strings.Split(line, ":"))
			}
		}
		accountCache[key] = ret
	}
	return ret
}

// accountRows returns every row of the account database DB (passwd, group)
// that the system's account lookup (NSS) enumerates: Go's os/user enumerates
// no account.  A directory service (sssd, winbind) enumerates none of its
// accounts by default, so only the test that no other account holds a group
// reads this list.
func accountRows(db string) [][]string {
	return getentRows(db)
}

// accountEntry returns the row of the account database DB (passwd, group)
// whose number is ID, as getpwuid and getgrgid look it up through NSS, a
// directory service's account included, or nil.
func accountEntry(db string, id int) []string {
	var ret []string
	if rows := getentRows(db, strconv.Itoa(id)); len(rows) > 0 {
		ret = rows[0]
	}
	return ret
}

// field returns field I of the account row ROW as a number, or -1.
func field(row []string, i int) int {
	ret := -1
	if i < len(row) {
		if n, err := strconv.Atoi(row[i]); err == nil {
			ret = n
		}
	}
	return ret
}

// privateGroupRuleQ reports whether GID, named GROUPNAME, is the private group
// of the owner OWNERNAME, whose primary group is OWNERGID: GID is that primary
// group, it carries the owner's name, MEMBERS (the group's listed member names)
// names nobody but the owner, and OTHERGIDS (the primary gid of every other
// account) does not hold GID.  A group write bit for such a group lets no other
// account write.  The name test stands in for a directory service's accounts,
// which the lookup does not list (lib_x2cli PrivateGroupRuleQ).
func privateGroupRuleQ(gid int, groupName string, ownerGid int, ownerName string, members []string, otherGids []int) bool {
	ret := gid == ownerGid && groupName == ownerName
	for _, m := range members {
		ret = ret && m == ownerName
	}
	for _, g := range otherGids {
		ret = ret && g != gid
	}
	return ret
}

// privateGroupQ reports whether GID is the effective user's private group
// (privateGroupRuleQ), judged on the user's and the group's entries, looked up
// by number (accountEntry), on the group's member list, and on the primary
// group of every other account the account lookup lists (lib_x2cli PrivateGroupQ).
func privateGroupQ(gid int) bool {
	euid := os.Geteuid()
	var otherGids []int
	self := accountEntry("passwd", euid)
	for _, row := range accountRows("passwd") {
		if field(row, 2) != euid {
			otherGids = append(otherGids, field(row, 3))
		}
	}
	// a gid that more than one group name maps to is no private group
	// (lib_x2cli GroupEntryN), whichever entry a lookup returns
	ngrp := 0
	for _, row := range accountRows("group") {
		if field(row, 2) == gid {
			ngrp++
		}
	}
	grp := accountEntry("group", gid)
	if ngrp > 1 {
		grp = nil
	}
	var members []string
	if len(grp) > 3 && grp[3] != "" {
		members = strings.Split(grp[3], ",")
	}
	return self != nil && grp != nil && privateGroupRuleQ(gid, grp[0], field(self, 3), self[0], members, otherGids)
}

// pathRefusal returns why the file or directory PATH may hold what another
// account wrote, or "" when no other account may write it (lib_x2cli
// PathRefusal): its owner is the effective user or root, other users have no
// write bit, and a group write bit is allowed only for the user's private
// group (privateGroupQ) and only with no access ACL (aclProbe); off Linux,
// where the ACL is not read (aclRead), every group write bit is refused.  A
// path whose ACL a probe could not read is refused.  The reason
// names the remedy.
func pathRefusal(path string) string {
	ret := ""
	var st syscall.Stat_t
	euid := uint32(os.Geteuid())
	switch {
	case syscall.Stat(path, &st) != nil:
		ret = "it is missing"
	case st.Uid != euid && st.Uid != 0:
		owner := "uid " + strconv.Itoa(int(st.Uid))
		if row := accountEntry("passwd", int(st.Uid)); row != nil {
			owner = row[0]
		}
		ret = "another account owns it (" + owner + "); name the instance with X2INITDIR"
	case foreignAclProbe(path) == 1:
		ret = "an ACL lets another account write it, or is an NFSv4 or rich ACL, whose entries this judge does not read; name the instance with X2INITDIR"
	case foreignAclProbe(path) == -1 || (st.Mode&0o020 != 0 && aclProbe(path) == -1):
		// an ACL the probe could not read may hold an entry granting write
		ret = "its ACL could not be read, and it may let another account write it; name the instance with X2INITDIR"
	case st.Mode&0o020 != 0 && aclProbe(path) == 1:
		// under an access ACL the group bits show the ACL's mask, so a group
		// write bit says a named user or group may write, whatever the owning
		// group is
		full, _ := filepath.Abs(path)
		ret = "a POSIX ACL may let another account write it; run setfacl -b " + full + ", or name the instance with X2INITDIR"
	case st.Mode&0o002 != 0 || (st.Mode&0o020 != 0 && (!aclRead || !privateGroupQ(int(st.Gid)))):
		full, _ := filepath.Abs(path)
		ret = "another account may write it; run chmod g-w,o-w " + full + ", or name the instance with X2INITDIR"
	}
	return ret
}

// ownPathQ reports whether no other account may write PATH (pathRefusal).
func ownPathQ(path string) bool {
	return pathRefusal(path) == ""
}

// realPath returns PATH resolved to its physical form, absolute with every
// symlink followed, or "" when it is empty or missing (lib_x2cli RealPath, as
// realpath(3)).  A relative path is read from the physical working directory,
// and its components are followed in order, a ".." after a link leaving where
// the link leads: filepath.Abs would take $PWD, the logical working directory,
// and clean ".." away before any link is read.
func realPath(path string) string {
	ret := ""
	var err error
	if path != "" && !filepath.IsAbs(path) {
		var wd string
		wd, err = os.Getwd()
		if err == nil {
			wd, err = filepath.EvalSymlinks(wd)
		}
		path = wd + string(filepath.Separator) + path
	}
	if path != "" && err == nil {
		ret, err = filepath.EvalSymlinks(path)
	}
	if err != nil {
		ret = ""
	}
	return ret
}

// stickyTrustQ reports whether DIR is a sticky directory owned by the
// effective user or root, which lets another account rename only its own
// entries.
func stickyTrustQ(dir string) bool {
	var st syscall.Stat_t
	euid := uint32(os.Geteuid())
	return syscall.Stat(dir, &st) == nil && st.Mode&syscall.S_ISVTX != 0 && (st.Uid == euid || st.Uid == 0)
}

// lookupOwnQ reports whether no other account may replace ENTRY, a name in
// the directory DIR (lib_x2cli LookupOwnQ): no other account may write DIR, or
// DIR is a trusted sticky directory and ENTRY, as lstat sees it, is owned by
// the effective user or root.
func lookupOwnQ(dir, entry string) bool {
	var st syscall.Stat_t
	euid := uint32(os.Geteuid())
	entryOwn := syscall.Lstat(entry, &st) == nil && (st.Uid == euid || st.Uid == 0)
	return (stickyTrustQ(dir) && entryOwn) || ownPathQ(dir)
}

// linkWalkRefusedPath returns the first directory the kernel looks a name up
// in while it resolves PATH that lets another account replace that name, or
// "" when none does (lib_x2cli LinkWalkRefusedPath).  The walk resolves PATH
// as the kernel does, from / (a relative PATH from the physical working
// directory), one name at a time, and judges each directory it looks a name
// up in: every directory on PATH, and at every link of a chain, the
// directories on the way to where that link leads, the directories holding
// the intermediate links included.  A name refused in a trusted sticky
// directory is another account's entry, and the walk returns the entry, so
// the refusal never names a shared sticky directory such as /tmp.  A walk
// that meets more than 40 links returns the link it stopped at.
func linkWalkRefusedPath(path string) string {
	refused := ""
	cur := "/"
	rest := path
	if !filepath.IsAbs(path) {
		// a failed lookup of the working directory refuses: a relative PATH
		// judged from / would judge another tree than the read reaches
		wd, err := os.Getwd()
		if err == nil {
			wd, err = filepath.EvalSymlinks(wd)
		}
		rest = wd + "/" + path
		if err != nil {
			refused, rest = ".", ""
		}
	}
	nlink := 0
	for rest != "" && refused == "" {
		name := rest
		next := ""
		if i := strings.IndexByte(rest, '/'); i >= 0 {
			name, next = rest[:i], rest[i+1:]
		}
		rest = next
		entry := strings.TrimSuffix(cur, "/") + "/" + name
		var st syscall.Stat_t
		present := syscall.Lstat(entry, &st) == nil
		switch {
		case name == "" || name == ".":
			// names the directory the walk is in
		case name == "..":
			cur = filepath.Dir(cur)
		case !lookupOwnQ(cur, entry):
			if stickyTrustQ(cur) {
				refused = entry
			} else {
				refused = cur
			}
		case !present:
			rest = ""
		case st.Mode&syscall.S_IFMT == syscall.S_IFLNK && nlink >= 40:
			refused = entry
		case st.Mode&syscall.S_IFMT == syscall.S_IFLNK:
			nlink++
			target, err := os.Readlink(entry)
			if err != nil || target == "" {
				// a target the walk cannot read would be judged as an empty name, in the link's own directory
				refused = entry
			} else {
				if filepath.IsAbs(target) {
					cur = "/"
				}
				rest = target + "/" + rest
			}
		default:
			cur = entry
		}
	}
	return refused
}

// kindQ reports whether PATH names a directory, or with FILE a regular file.
func kindQ(path string, file bool) bool {
	st, err := os.Stat(path)
	return err == nil && (file && st.Mode().IsRegular() || !file && st.IsDir())
}

// pathOrAncestorRefused returns PATH when another account may write where it
// leads (ownPathQ), else the first directory on the way there, at every link of
// the chain, that lets another account replace a name in it
// (linkWalkRefusedPath), else "" (lib_x2cli PathOrAncestorRefused).
func pathOrAncestorRefused(path string) string {
	if !ownPathQ(path) {
		return path
	}
	return linkWalkRefusedPath(path)
}

// instanceRefusedPath returns the first path an instance in DIR is read from
// that another account may write, or "" when none is (lib_x2cli
// InstanceRefusedPath): DIR, DIR/data, DIR/data/atfdb, and each of var.ssim and
// token.ssim that exists there, each with every directory above where it leads
// (pathOrAncestorRefused).
func instanceRefusedPath(dir string) string {
	data := filepath.Join(dir, "data")
	atfdb := filepath.Join(data, "atfdb")
	vars := filepath.Join(atfdb, "var.ssim")
	token := filepath.Join(atfdb, "token.ssim")
	ret := pathOrAncestorRefused(dir)
	if ret == "" && kindQ(data, false) {
		ret = pathOrAncestorRefused(data)
	}
	if ret == "" && kindQ(atfdb, false) {
		ret = pathOrAncestorRefused(atfdb)
	}
	if ret == "" && kindQ(vars, true) {
		ret = pathOrAncestorRefused(vars)
	}
	if ret == "" && kindQ(token, true) {
		ret = pathOrAncestorRefused(token)
	}
	return ret
}

// initdir returns the directory of the local instance, found as lib_x2cli
// finds it (GetInitdir): $X2INITDIR, else the path in the temp/x2dir pointer
// file, which x2sup -temp writes, else the current directory, which is where a
// deployed instance runs its tools.  The instance's files name the gateway the
// tool sends its token to, so the two cases that read the working directory
// take an instance only when no other account may write a path it is read
// from: the working directory and every directory above it, the pointer and
// temp/, each with every directory above where it leads, and the instance's
// paths (instanceRefusedPath).  The pointer's directory
// is returned resolved (realPath), the path the test judged.  A refused instance is
// no instance, and the return is empty; when the refused directory holds an
// instance, stderr gets lib_x2cli's instance_refused line naming the path and
// the remedy.
func initdir() string {
	ret := os.Getenv("X2INITDIR")
	if ret != "" {
		return ret
	}
	pointer := kindQ("temp/x2dir", true)
	refused := ""
	found := ""
	switch {
	case !pointer:
		found = "."
	case !ownPathQ("."):
		refused = "."
	default:
		refused = linkWalkRefusedPath(".")
	}
	if pointer && refused == "" {
		// temp and the pointer are judged where they lead, with every
		// directory above, as an instance file is: either may be a link
		tempRefused := pathOrAncestorRefused("temp")
		ptrRefused := ""
		if tempRefused == "" {
			ptrRefused = pathOrAncestorRefused("temp/x2dir")
		}
		switch {
		case tempRefused != "":
			refused = tempRefused
		case ptrRefused != "":
			refused = ptrRefused
		default:
			if b, err := os.ReadFile("temp/x2dir"); err == nil {
				named := strings.TrimSpace(string(b))
				found = realPath(named)
				if found == "" {
					refused = named
				}
			}
		}
	}
	if refused == "" && found != "" {
		refused = instanceRefusedPath(found)
	}
	if refused == "" {
		ret = found
	} else if pointer || kindQ("data/atfdb/var.ssim", true) {
		// a refused directory says why only when it holds an instance
		fmt.Fprintln(os.Stderr, "lib_x2cli.instance_refused"+algo_lib.Keyval("path", refused)+algo_lib.Keyval("comment", pathRefusal(refused)))
	}
	return ret
}

// instanceVars returns the variables of the local instance, by name, as x2cfg
// prints them: the port variables and the cluster's name (x2env) from the
// instance's data/atfdb/var.ssim, and initdir, the instance directory, when
// the file holds any.  With TOKEN it adds each principal's token from
// data/atfdb/token.ssim as x2token_<user>.  An instance-less run, and one
// whose instance is refused (initdir), returns none.
func instanceVars(token bool) map[string]string {
	dir := initdir()
	ret := map[string]string{}
	if dir == "" {
		return ret
	}
	readInstanceFile(filepath.Join(dir, "data/atfdb/var.ssim"), "atfdb.var", func(t *algo_lib.Tuple) {
		if name := t.Get("var"); name != "" {
			ret[name] = t.Get("value")
		}
	})
	if len(ret) > 0 {
		ret["initdir"] = dir
	}
	if token {
		readInstanceFile(filepath.Join(dir, "data/atfdb/token.ssim"), "x2db.token", func(t *algo_lib.Tuple) {
			if user := t.Get("user"); user != "" {
				ret["x2token_"+user] = t.Get("token")
			}
		})
	}
	return ret
}

// readInstanceFile calls EACH with every tuple of the file PATH whose head is
// HEAD.  A file that is absent or unreadable holds no tuple, as lib_x2cli reads
// one, so every client sees the same instance.
func readInstanceFile(path string, head string, each func(*algo_lib.Tuple)) {
	if f, err := os.Open(path); err == nil {
		sc := bufio.NewScanner(f)
		for sc.Scan() {
			if t := algo_lib.ReadTuple(sc.Text()); t.Head == head {
				each(&t)
			}
		}
		f.Close()
	}
}

// shortQ reports whether NAME is a node index or a node and a gateway: digits
// with at most one dash.
func shortQ(name string) bool {
	ndash := 0
	for _, c := range name {
		switch {
		case c == '-':
			ndash++
		case c < '0' || c > '9':
			return false
		}
	}
	return name != "" && ndash <= 1
}

// resolveShort returns the address of the gateway NAME, a node index or a node
// and a gateway, from the port variables VARS: its host:port, or the path of
// the unix-domain socket of a gateway that serves the x2 framing on one alone.
// A variable counts when x2cfg prints it, as lib_x2cli counts one, so the empty
// ip of a local instance makes the host:port :<port>, which dials this host.
// The address on the ext plane (x2<n><g>netextip) comes first, as the C++ tools
// ask lib_x2cli for that plane, and the plain one serves when there is none.
func resolveShort(name string, vars map[string]string) (string, error) {
	node, proc, _ := strings.Cut(name, "-")
	if proc == "" {
		proc = "0"
	}
	key := "x2" + node + proc
	ip, hasIp := vars[key+"netextip"]
	if !hasIp {
		ip, hasIp = vars[key+"ip"]
	}
	port, hasPort := vars[key+"port"]
	path, hasPath := vars["x2l"+node+proc+"path"]
	switch {
	case hasIp && hasPort:
		return ip + ":" + port, nil
	case hasPath:
		return path, nil
	}
	return "", fmt.Errorf("gateway %s: no port variables %sip and %sport, and no x2l%s%spath", name, key, key, node, proc)
}

// gwNodeQ reports whether node NODE runs a gateway, as the port variables VARS
// say: gateway 0 of a gateway node has a port, or a socket path.
func gwNodeQ(node int, vars map[string]string) bool {
	n := strconv.Itoa(node)
	_, hasPort := vars["x2"+n+"0port"]
	_, hasPath := vars["x2l"+n+"0path"]
	return hasPort || hasPath
}

// ResolveGw returns the addresses of the gateways that SPEC names, a -gw value:
// a comma-separated list whose elements are policy words and gateways, a
// gateway being a node index, a node and a gateway, or a host:port, and several
// joined by | one element.  As in lib_x2cli, the gateways named are the set, in
// the order given, and a list that names none stands for every gateway node of
// the instance, in node order.  A policy word names no gateway; the Go client
// carries no policy yet, so it dials the set in order.  An empty SPEC reads as
// DFLT.
func ResolveGw(spec, dflt string) ([]string, error) {
	if spec == "" {
		spec = dflt
	}
	var vars map[string]string
	loadVars := func() {
		if vars == nil {
			vars = portVars()
		}
	}
	var ret []string
	for _, name := range gwTerms(spec) {
		if shortQ(name) {
			loadVars()
			addr, err := resolveShort(name, vars)
			if err != nil {
				return nil, err
			}
			ret = append(ret, addr)
		} else {
			ret = append(ret, name)
		}
	}
	if len(ret) == 0 {
		loadVars()
		for node := 0; gwNodeQ(node, vars); node++ {
			addr, err := resolveShort(strconv.Itoa(node), vars)
			if err != nil {
				return nil, err
			}
			ret = append(ret, addr)
		}
	}
	if len(ret) == 0 {
		return nil, fmt.Errorf("-gw:%s names no gateway of the local instance", spec)
	}
	return ret, nil
}

// Cred is the credential the tool logs in with: Token, the bearer token,
// empty to log in with no credentials; Env, the cluster a gateway must
// announce before the token goes to it, set when the token is a stored one;
// and NoEnv, set when a principal was named but no cluster was, so no stored
// token goes out.
type Cred struct {
	Token string
	Env   string
	NoEnv bool
}

// Token returns the credential that the tool logs in with, picked as
// lib_x2cli picks it (SetCred, IntendedEnv, ResolveToken).  An explicit -token
// wins.  Otherwise -user, or -r for root, names a principal, and its token is
// the one the local instance holds for it on the intended cluster
// (intendedEnv), else the one that ~/.x2/token.ssim holds for it there, else
// the one credd holds for it there (creddToken), else empty; a gateway must
// then announce that cluster.  With no intended
// cluster, no stored token goes out (NoEnv).  With no principal named, the
// token is $X2TOKEN, or empty.
func Token(cmd *Cmdline, dflt string) (Cred, error) {
	root, err := cmd.Bool("r")
	if err != nil {
		return Cred{}, err
	}
	user := cmd.Str("user", "")
	if user == "" && root {
		user = "root"
	}
	if token := cmd.Str("token", ""); token != "" {
		return Cred{Token: token}, nil
	}
	if user == "" {
		return Cred{Token: os.Getenv("X2TOKEN")}, nil
	}
	spec := cmd.Str("gw", "")
	if spec == "" {
		spec = dflt
	}
	env := intendedEnv(cmd, spec)
	if env == "" {
		return Cred{NoEnv: true}, nil
	}
	home := ""
	if dir := os.Getenv("HOME"); dir != "" {
		// an absent file holds no token
		b, _ := os.ReadFile(filepath.Join(dir, ".x2", "token.ssim"))
		home = string(b)
	}
	token := principalToken(user, env, instanceVars(true), home)
	if token == "" {
		token = creddToken(user, env)
	}
	return Cred{Token: token, Env: env}, nil
}

// credName returns the name under which credd holds the token of principal
// USER on the cluster ENV: x2.<env>.<user> (lib_x2cli GetCredName).
func credName(user, env string) string {
	return "x2." + env + "." + user
}

// creddToken returns the token credd holds for principal USER on the cluster
// ENV (credName), or empty when ENV is empty, no daemon answers on
// $HOME/.ssh/credd/credd.sock, or it refuses or holds no such name (lib_x2cli
// TokenFromCredd).  The request is one lib_cred.ShowReq tuple on one line; the
// reply is one lib_cred.Value or lib_cred.Error tuple on one line, read within
// two seconds (lib_cred Request).
func creddToken(user, env string) string {
	if env == "" {
		return ""
	}
	path := filepath.Join(os.Getenv("HOME"), ".ssh", "credd", "credd.sock")
	conn, err := net.DialTimeout("unix", path, 2*time.Second)
	if err != nil {
		return ""
	}
	defer conn.Close()
	_ = conn.SetDeadline(time.Now().Add(2 * time.Second))
	req := "lib_cred.ShowReq" + algo_lib.Keyval("client", "x2tool") + algo_lib.Keyval("name", credName(user, env)) + "\n"
	if _, err := conn.Write([]byte(req)); err != nil {
		return ""
	}
	line, err := bufio.NewReader(conn).ReadString('\n')
	if err != nil && line == "" {
		return ""
	}
	tup := algo_lib.ReadTuple(strings.TrimSpace(line))
	if tup.Head != "lib_cred.Value" {
		return ""
	}
	return tup.Get("value")
}

// intendedEnv returns the cluster the tool means to reach, named before any
// gateway answers (lib_x2cli IntendedEnv): the tool's -env, else $X2ENV, else
// the local instance's x2env when SPEC, a -gw value, names the instance's own
// gateways (instanceGwQ).  A gateway named by its address belongs to no known
// cluster, so the return is empty there.
func intendedEnv(cmd *Cmdline, spec string) string {
	ret := cmd.Str("env", "")
	if ret == "" {
		ret = os.Getenv("X2ENV")
	}
	if ret == "" {
		vars := instanceVars(false)
		if instanceGwQ(spec, vars) {
			ret = vars["x2env"]
		}
	}
	return ret
}

// gwTerms returns the gateway terms SPEC, a -gw value, names, as lib_x2cli
// InstallGwList reads it: comma-separated elements, each read trimmed; an
// empty element names nothing, an element that is a policy word (random,
// first, lb, home) sets the policy and names no gateway, and any other element
// names the terms it joins with |, each read trimmed.  A policy word joined
// with | to another term is a term itself, an address.  The dial list
// (ResolveGw) and the token gate (instanceGwQ) both read SPEC here, so the
// gateways the token may go to are the ones the tool dials.
func gwTerms(spec string) []string {
	var ret []string
	for _, elem := range strings.Split(spec, ",") {
		word := strings.TrimSpace(elem)
		policy := word == "random" || word == "first" || word == "lb" || word == "home"
		if word == "" || policy {
			continue
		}
		for _, name := range strings.Split(word, "|") {
			if name = strings.TrimSpace(name); name != "" {
				ret = append(ret, name)
			}
		}
	}
	return ret
}

// instanceGwQ reports whether every gateway that SPEC, a -gw value, names
// (gwTerms) is one of the local instance's, whose variables are VARS: a node
// index, a node and a gateway, or an address the instance's port variables
// name (instanceAddrQ).
func instanceGwQ(spec string, vars map[string]string) bool {
	for _, name := range gwTerms(spec) {
		if !shortQ(name) && !instanceAddrQ(name, vars) {
			return false
		}
	}
	return true
}

// loopbackQ reports whether HOST, the host of a dialed address, names the
// loopback: empty, 127.0.0.1 or localhost.
func loopbackQ(host string) bool {
	return host == "" || host == "127.0.0.1" || host == "localhost"
}

// instanceAddrQ reports whether TERM, a gateway named by address or socket
// path, is a gateway of the instance whose variables are VARS (lib_x2cli
// InstanceGwQ): a socket path an x2<n><p>path variable holds, or the
// host:port of one gateway, both read from that gateway's variables: its
// x2<s><n><p>port variable holds the port, and the host is the value of one of
// its ip variables (x2<s><n><p>ip, x2<s><n><p>ip_<plane>), or the loopback
// when one of them is empty or the loopback or the gateway has none
// (lib_x2cli GwVarAddrQ).
func instanceAddrQ(term string, vars map[string]string) bool {
	host, port := term, ""
	if i := strings.LastIndex(term, ":"); i >= 0 {
		host, port = term[:i], term[i+1:]
	}
	addrQ := func(key string) bool {
		hasip, ret := false, false
		for name, value := range vars {
			if name == key+"ip" || strings.HasPrefix(name, key+"ip_") {
				hasip = true
				ret = ret || value == host || (loopbackQ(host) && loopbackQ(value))
			}
		}
		return ret || (!hasip && loopbackQ(host))
	}
	ret := false
	for name, value := range vars {
		if strings.HasPrefix(name, "x2") {
			ret = ret || (strings.HasSuffix(name, "path") && value == term)
			ret = ret || (strings.HasSuffix(name, "port") && value == port && addrQ(strings.TrimSuffix(name, "port")))
		}
	}
	return ret
}

// principalToken returns the token of principal USER on the cluster ENV: the
// token that the local instance's variables VARS hold for it (x2token_<user>)
// when the instance's cluster (x2env) is ENV, else the token of the x2db.token
// row of HOME, the text of the user's token file, for USER on ENV, else empty
// (lib_x2cli ResolveToken).  A host that deployed several clusters holds the
// instance tokens of the last one alone.
func principalToken(user, env string, vars map[string]string, home string) string {
	if token := vars["x2token_"+user]; env != "" && vars["x2env"] == env && token != "" {
		return token
	}
	ret := ""
	for _, line := range strings.Split(home, "\n") {
		tup := algo_lib.ReadTuple(line)
		if tup.Head == "x2db.token" && tup.Get("user") == user && tup.Get("env") == env {
			ret = tup.Get("token")
		}
	}
	return ret
}

// ProcIdText returns ID as the C++ code prints an ams.ProcId: its process type
// by name, its node index and its process index, joined by dashes.
func ProcIdText(id ams.ProcId) string {
	return ams.Proctype_Print(id.Proctype()) + "-" + strconv.Itoa(int(id.Nodeidx())) + "-" + strconv.Itoa(int(id.Procidx()))
}
