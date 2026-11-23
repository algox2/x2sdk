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
// Source: go/internal/x2tool/x2tool_test.go
//

package x2tool

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"syscall"
	"testing"

	"algox2/go/gen/ams"
)

// Parse a command line as atf_x2 writes one, and check the options, the list
// option, the positional arguments, the diagnostic options and the refusal of an
// option the tool did not name.
func TestParse(t *testing.T) {
	c, err := Parse([]string{"-gw:0", "-stream:/a", "-stream:/b", "-q:Y", "-report", "-trace:slowness", "-v", "-d", "/c"}, []string{"gw", "stream", "q", "report"})
	if err != nil {
		t.Fatal(err)
	}
	if c.Str("gw", "random") != "0" || c.Str("format", "human") != "human" {
		t.Errorf("Str: gw %q format %q", c.Str("gw", "random"), c.Str("format", "human"))
	}
	if got := c.List("stream"); !reflect.DeepEqual(got, []string{"/a", "/b"}) {
		t.Errorf("List(stream) = %q", got)
	}
	if q, err := c.Bool("q"); !q || err != nil {
		t.Errorf("Bool(q) = %v %v", q, err)
	}
	if report, err := c.Bool("report"); !report || err != nil {
		t.Errorf("Bool(report) = %v %v", report, err)
	}
	if !reflect.DeepEqual(c.Pos, []string{"/c"}) {
		t.Errorf("Pos = %q", c.Pos)
	}
	if _, err := Parse([]string{"-schema:lazy"}, []string{"gw"}); err == nil {
		t.Error("Parse took an option the tool did not name")
	}
}

// Resolve gateway names that need no instance, and check that a host:port and a
// socket path come back as given, and that a node index takes the host:port
// whenever x2cfg prints its ip, even an empty one, as a local instance does.
func TestResolveGw(t *testing.T) {
	got, err := ResolveGw("127.0.0.1:8850,/tmp/gw.sock", "random")
	if err != nil || !reflect.DeepEqual(got, []string{"127.0.0.1:8850", "/tmp/gw.sock"}) {
		t.Errorf("ResolveGw = %q %v", got, err)
	}
	// a policy word beside named gateways names no gateway, and | joins
	// gateways into one element
	got, err = ResolveGw("home,127.0.0.1:2|127.0.0.1:3,127.0.0.1:1", "random")
	if err != nil || !reflect.DeepEqual(got, []string{"127.0.0.1:2", "127.0.0.1:3", "127.0.0.1:1"}) {
		t.Errorf("ResolveGw with a policy = %q %v", got, err)
	}
	vars := map[string]string{"x200ip": "10.0.0.1", "x200port": "8850", "x2l10path": "temp/x.sock",
		"x220ip": "", "x220port": "13001", "x2l20path": "temp/y.sock"}
	if addr, err := resolveShort("0", vars); addr != "10.0.0.1:8850" || err != nil {
		t.Errorf("resolveShort(0) = %q %v", addr, err)
	}
	if addr, err := resolveShort("1", vars); addr != "temp/x.sock" || err != nil {
		t.Errorf("resolveShort(1) = %q %v", addr, err)
	}
	if addr, err := resolveShort("2", vars); addr != ":13001" || err != nil {
		t.Errorf("resolveShort(2) = %q %v", addr, err)
	}
	// the ext plane's address comes first, as lib_x2cli's for the C++ tools
	plane := map[string]string{"x240ip": "10.0.0.4", "x240netextip": "192.0.2.4", "x240port": "8854"}
	if addr, err := resolveShort("4", plane); addr != "192.0.2.4:8854" || err != nil {
		t.Errorf("resolveShort(4) = %q %v", addr, err)
	}
	if !gwNodeQ(0, vars) || !gwNodeQ(1, vars) || !gwNodeQ(2, vars) || gwNodeQ(3, vars) {
		t.Error("gwNodeQ counts the wrong gateway nodes")
	}
}

// Pick a principal's token from the instance's variables and from a token
// file, and check that the instance's token wins on its own cluster, that the
// file's row must name the principal and the cluster, and that an unnamed
// instance gives no token of its own.
func TestPrincipalToken(t *testing.T) {
	home := "x2db.token  token:fromhome  user:root  hash:\"\"  env:dev1\n" +
		"x2db.token  token:other  user:root  hash:\"\"  env:prod\n" +
		"x2db.token  token:\"a b\"  user:bob  env:dev1\n"
	vars := map[string]string{"x2env": "dev1", "x2token_root": "frominst"}
	if got := principalToken("root", "dev1", vars, home); got != "frominst" {
		t.Errorf("instance token: got %q", got)
	}
	if got := principalToken("root", "prod", vars, home); got != "other" {
		t.Errorf("home token on another cluster: got %q", got)
	}
	if got := principalToken("bob", "dev1", vars, home); got != "a b" {
		t.Errorf("home token: got %q", got)
	}
	if got := principalToken("carol", "dev1", vars, home); got != "" {
		t.Errorf("no token: got %q", got)
	}
	if got := principalToken("root", "", map[string]string{"x2token_root": "frominst"}, home); got != "" {
		t.Errorf("unnamed instance: got %q", got)
	}
}

// Pick the token of command lines that name no principal or name one through
// an address, and check that -token wins, that X2TOKEN stands in for an unnamed
// principal, and that a principal with an address-named gateway and no -env or
// X2ENV names no cluster, so no stored token goes out (NoEnv).
func TestToken(t *testing.T) {
	t.Setenv("X2TOKEN", "fromenv")
	t.Setenv("X2ENV", "")
	for _, c := range []struct {
		args  []string
		want  string
		noenv bool
	}{
		{[]string{"-token:outright", "-r"}, "outright", false},
		{[]string{}, "fromenv", false},
		{[]string{"-r", "-gw:127.0.0.1:1"}, "", true},
		{[]string{"-user:bob", "-gw:0,127.0.0.1:1"}, "", true},
	} {
		cmd, err := Parse(c.args, []string{"gw", "token", "user", "r"})
		if err != nil {
			t.Fatal(err)
		}
		got, err := Token(cmd, "random")
		if got.Token != c.want || got.NoEnv != c.noenv || err != nil {
			t.Errorf("Token(%q) = %+v %v", c.args, got, err)
		}
	}
	vars := map[string]string{"x200port": "10002", "x200ip": "", "x201port": "10012", "x201ip": "10.0.0.5", "x2l00path": "/run/x2/gw.sock"}
	if !instanceGwQ("random", vars) || !instanceGwQ("0,1-2", vars) || instanceGwQ("0,h:1", vars) {
		t.Error("instanceGwQ")
	}
	// an address the port vars name is the instance's, as in C++
	if !instanceGwQ(":10002", vars) || !instanceGwQ("127.0.0.1:10002|localhost:10002", vars) || !instanceGwQ("10.0.0.5:10012", vars) ||
		!instanceGwQ("/run/x2/gw.sock", vars) || instanceGwQ("203.0.113.5:10002", vars) || instanceGwQ("127.0.0.1:10003", vars) {
		t.Error("instanceGwQ by address")
	}
	// a policy word joined by | is an address, which keeps the stored token home, and the dial
	// list reads each element and term trimmed, as the gate does (gwTerms, lib_x2cli InstallGwList)
	if instanceGwQ("random|0", vars) || !instanceGwQ(" 0 , 1 ", vars) {
		t.Error("instanceGwQ reads -gw as lib_x2cli does")
	}
	if got, err := ResolveGw("random|127.0.0.1:2, 127.0.0.1:3 ", "random"); err != nil || !reflect.DeepEqual(got, []string{"random", "127.0.0.1:2", "127.0.0.1:3"}) {
		t.Errorf("ResolveGw reads terms trimmed = %q %v", got, err)
	}
	// the loopback at a remote gateway's port, and one gateway's host with another's port, reach
	// no gateway of the instance
	if instanceGwQ("localhost:10012", vars) || instanceGwQ(":10012", vars) || instanceGwQ("10.0.0.5:10002", vars) {
		t.Error("instanceGwQ pairs host and port per gateway")
	}
	// an empty element names nothing, and an element is read trimmed
	if !instanceGwQ("0,", vars) || !instanceGwQ("0, 1", vars) {
		t.Error("instanceGwQ reads elements as lib_x2cli does")
	}
}

// Print proc ids, and check each against what the C++ code prints: a proc id
// with a named process type and with type 0.
func TestCppValues(t *testing.T) {
	var id ams.ProcId
	id.SetProctype(ams.Proctype_x2read)
	id.SetNodeidx(2)
	id.SetProcidx(3)
	if got := ProcIdText(id); got != "x2read-2-3" {
		t.Errorf("ProcIdText = %q, want x2read-2-3", got)
	}
	if got := ProcIdText(ams.ProcId{}); got != "-0-0" {
		t.Errorf("ProcIdText of type 0 = %q, want -0-0", got)
	}
}

// Read an instance's files without x2cfg, and check what the tool takes from them:
//  1. Write an instance with x2env env1, x2 gateway 0-1 and a token for alice, and
//     point $X2INITDIR at it.
//  2. Check that the port vars hold x2env, the gateway's port and initdir.
//  3. Check that the token vars hold alice's token, and that -gw:0-1 resolves.
//  4. Point $X2INITDIR at an empty directory, and then at one whose var.ssim is
//     a directory, and check that each reads no var.
func TestInstanceVars(t *testing.T) {
	dir := t.TempDir()
	os.MkdirAll(filepath.Join(dir, "data/atfdb"), 0755)
	os.WriteFile(filepath.Join(dir, "data/atfdb/var.ssim"), []byte("atfdb.var  var:x2env  value:env1\natfdb.var  var:x201ip  value:''\natfdb.var  var:x201port  value:10002\n"), 0644)
	os.WriteFile(filepath.Join(dir, "data/atfdb/token.ssim"), []byte("x2db.token  user:alice  token:t0ken\n"), 0644)
	t.Setenv("X2INITDIR", dir)
	vars := instanceVars(false)
	if vars["x2env"] != "env1" || vars["x201port"] != "10002" || vars["initdir"] != dir || vars["x2token_alice"] != "" {
		t.Errorf("instanceVars(false) = %q", vars)
	}
	vars = instanceVars(true)
	if vars["x2token_alice"] != "t0ken" {
		t.Errorf("instanceVars(true) = %q", vars)
	}
	if got, err := resolveShort("0-1", vars); got != ":10002" || err != nil {
		t.Errorf("resolveShort(0-1) = %q %v", got, err)
	}
	t.Setenv("X2INITDIR", t.TempDir())
	if vars := instanceVars(true); len(vars) != 0 {
		t.Errorf("instanceVars on no instance = %q", vars)
	}
	// a var.ssim that can not be read, here a directory, reads as no file
	unreadable := t.TempDir()
	os.MkdirAll(filepath.Join(unreadable, "data/atfdb/var.ssim"), 0755)
	t.Setenv("X2INITDIR", unreadable)
	if vars := instanceVars(true); len(vars) != 0 {
		t.Errorf("instanceVars on an unreadable file = %q", vars)
	}
}

// Judge instance directories that other accounts may or may not write, as
// lib_x2cli's GetInitdir judges them (InstanceRefusedPath):
//  1. Make an instance below a fresh directory and check that it passes.
//  2. Check that the instance directory o+w is refused, as itself.
//  3. Check that its parent o+w is refused, as the parent.
//  4. Check that a sticky parent o+w passes above an entry the user owns.
//  5. Check that a var.ssim o+w is refused, as the file.
//  6. Check that the working directory as an instance is refused when it is
//     o+w, and reads as no instance.
//  7. Check the private-group rule on its own.
//  8. Link an own directory's entry data to a data directory under a
//     world-writable parent, and check that the parent is refused.  Link
//     another own directory's data to the link cur in that parent, cur
//     leading to an own release, and check that the parent is refused: the
//     directory holding an intermediate link is judged.
//  9. Enter an own instance through a link whose real parent is
//     world-writable, with $PWD naming the link, and check that the walk
//     from the working directory refuses the real parent.
//  10. Point temp/x2dir at that link from an own directory, and check that
//     initdir refuses the real parent; make the real parent the user's own,
//     and check that initdir returns the resolved path.
//  11. Make temp a link to a directory under a world-writable parent, holding
//     a pointer the user owns, and check that initdir refuses that parent:
//     temp is judged where it leads.
//  12. Give an own directory at mode 0775 an access ACL that grants another
//     uid rwx (set as the binary xattr), and check that pathRefusal names the
//     ACL; skip when the file system takes no ACL.
func TestInstanceRefused(t *testing.T) {
	base, _ := filepath.EvalSymlinks(t.TempDir())
	os.Chmod(base, 0700)
	inst := filepath.Join(base, "inst")
	os.MkdirAll(filepath.Join(inst, "data/atfdb"), 0755)
	varfile := filepath.Join(inst, "data/atfdb/var.ssim")
	os.WriteFile(varfile, []byte("atfdb.var  var:x2env  value:env1\n"), 0644)
	os.Chmod(varfile, 0644)
	defer os.Chmod(base, 0700)
	check := func(step string, want string) {
		t.Helper()
		if got := instanceRefusedPath(inst); got != want {
			t.Errorf("%s: instanceRefusedPath = %q, want %q", step, got, want)
		}
	}
	check("own", "")
	os.Chmod(inst, 0777)
	check("instance o+w", inst)
	os.Chmod(inst, 0755)
	os.Chmod(base, 0777)
	check("parent o+w", base)
	os.Chmod(base, 0777|os.ModeSticky)
	check("sticky parent", "")
	os.Chmod(base, 0700)
	os.Chmod(varfile, 0666)
	check("var.ssim o+w", varfile)
	os.Chmod(varfile, 0644)
	t.Setenv("X2INITDIR", "")
	cwd, _ := os.Getwd()
	os.Chdir(inst)
	defer os.Chdir(cwd)
	if got := initdir(); got != "." {
		t.Errorf("initdir of an own working directory = %q", got)
	}
	os.Chmod(inst, 0777)
	if got := initdir(); got != "" || len(instanceVars(false)) != 0 {
		t.Errorf("initdir of an o+w working directory = %q", got)
	}
	os.Chmod(inst, 0755)
	open := filepath.Join(base, "open")
	os.MkdirAll(filepath.Join(open, "inst2/data/atfdb"), 0755)
	os.Chmod(open, 0777)
	defer os.Chmod(open, 0700)
	linked := filepath.Join(base, "linked")
	os.MkdirAll(linked, 0755)
	os.Symlink(filepath.Join(open, "inst2/data"), filepath.Join(linked, "data"))
	if got := instanceRefusedPath(linked); got != open {
		t.Errorf("instance whose data leads under an o+w parent: %q, want %q", got, open)
	}
	// data leads through the link cur, which sits in the o+w directory open and
	// leads to the own release rel: the directory holding cur is refused
	rel := filepath.Join(base, "rel")
	os.MkdirAll(filepath.Join(rel, "data/atfdb"), 0755)
	os.Symlink(filepath.Join(rel, "data"), filepath.Join(open, "cur"))
	chained := filepath.Join(base, "chained")
	os.MkdirAll(chained, 0755)
	os.Symlink(filepath.Join(open, "cur"), filepath.Join(chained, "data"))
	if got := instanceRefusedPath(chained); got != open {
		t.Errorf("instance whose data leads through a link in an o+w directory: %q, want %q", got, open)
	}
	// data leads through the link named by the byte 0xff, no UTF-8, to the data under open;
	// a file system that takes only UTF-8 names (APFS) refuses the link with EILSEQ, so no
	// path holds it; any other failure fails the test
	ff := base + "/\xff"
	if err := os.Symlink(filepath.Join(open, "inst2"), ff); errors.Is(err, syscall.EILSEQ) {
		t.Logf("skip the link named by a byte: the file system refuses the name: %v", err)
	} else if err != nil {
		t.Fatalf("link named by a byte: %v", err)
	} else {
		bytelinked := filepath.Join(base, "bytelinked")
		os.MkdirAll(bytelinked, 0755)
		os.Symlink(ff+"/data", filepath.Join(bytelinked, "data"))
		if got := instanceRefusedPath(bytelinked); got != open {
			t.Errorf("instance whose data leads through a link named by a byte: %q, want %q", got, open)
		}
	}
	safe := filepath.Join(base, "safe")
	os.MkdirAll(safe, 0700)
	viaLink := filepath.Join(safe, "inst2")
	os.Symlink(filepath.Join(open, "inst2"), viaLink)
	os.Chdir(viaLink)
	t.Setenv("PWD", viaLink)
	if got := linkWalkRefusedPath("."); got != open {
		t.Errorf("working directory through a link: linkWalkRefusedPath = %q, want %q", got, open)
	}
	ptr := filepath.Join(base, "ptr")
	os.MkdirAll(filepath.Join(ptr, "temp"), 0755)
	os.WriteFile(filepath.Join(ptr, "temp/x2dir"), []byte(viaLink+"\n"), 0644)
	os.Chdir(ptr)
	t.Setenv("PWD", ptr)
	if got := initdir(); got != "" {
		t.Errorf("pointer through a link under an o+w parent: initdir = %q", got)
	}
	os.Chmod(open, 0755)
	if got := initdir(); got != filepath.Join(open, "inst2") {
		t.Errorf("pointer through a link: initdir = %q, want the resolved %q", got, filepath.Join(open, "inst2"))
	}
	tmpOpen := filepath.Join(base, "tmpopen")
	os.MkdirAll(filepath.Join(tmpOpen, "temp"), 0755)
	os.WriteFile(filepath.Join(tmpOpen, "temp/x2dir"), []byte(filepath.Join(open, "inst2")+"\n"), 0644)
	os.Chmod(tmpOpen, 0777)
	defer os.Chmod(tmpOpen, 0700)
	tmpLink := filepath.Join(base, "tmplink")
	os.MkdirAll(tmpLink, 0755)
	os.Symlink(filepath.Join(tmpOpen, "temp"), filepath.Join(tmpLink, "temp"))
	os.Chdir(tmpLink)
	t.Setenv("PWD", tmpLink)
	if got := initdir(); got != "" {
		t.Errorf("temp a link under an o+w parent: initdir = %q", got)
	}
	os.Chdir(cwd)
	acl := filepath.Join(base, "acl")
	os.MkdirAll(acl, 0755)
	os.Chmod(acl, 0775)
	if !aclRead {
		// no ACL is read here, so a group write bit is refused with the chmod remedy
		if got := pathRefusal(acl); !strings.Contains(got, "chmod g-w,o-w") {
			t.Errorf("group-writable directory where no ACL is read: pathRefusal = %q", got)
		}
	} else if err := setACL(acl, aclBytes(65534)); err != nil {
		t.Logf("skip the ACL step: setxattr: %v", err)
	} else if got := pathRefusal(acl); !strings.Contains(got, "POSIX ACL") {
		t.Errorf("own directory with an access ACL: pathRefusal = %q", got)
	}
	if !privateGroupRuleQ(5, "me", 5, "me", []string{"me"}, []int{7, 8}) || privateGroupRuleQ(5, "me", 5, "me", []string{"me", "you"}, nil) ||
		privateGroupRuleQ(5, "me", 5, "me", nil, []int{5}) || privateGroupRuleQ(5, "me", 6, "me", nil, nil) ||
		privateGroupRuleQ(5, "staff", 5, "me", nil, nil) {
		t.Error("privateGroupRuleQ")
	}
}

// Judge the private group on a host whose directory service lists no account,
// as sssd and winbind do by default:
//  1. Put on PATH a getent that answers the user's uid and gid by number and
//     lists no account and no group without a key.
//  2. Check that the user's primary group passes as its private group: the
//     user and the group are looked up by number (accountEntry).
//  3. Check that a gid the lookup does not answer is no private group.
func TestPrivateGroupKeyed(t *testing.T) {
	dir := t.TempDir()
	euid, gid := os.Geteuid(), 4242
	script := fmt.Sprintf("#!/bin/sh\n"+
		"[ \"$1 $2\" = \"passwd %d\" ] && echo 'me:x:%d:%d::/:/bin/sh'\n"+
		"[ \"$1 $2\" = \"group %d\" ] && echo 'me:x:%d:'\n"+
		"exit 0\n", euid, euid, gid, gid, gid)
	if err := os.WriteFile(filepath.Join(dir, "getent"), []byte(script), 0755); err != nil {
		t.Fatal(err)
	}
	t.Setenv("PATH", dir)
	accountCacheMu.Lock()
	saved := accountCache
	accountCache = map[string][][]string{}
	accountCacheMu.Unlock()
	defer func() {
		accountCacheMu.Lock()
		accountCache = saved
		accountCacheMu.Unlock()
	}()
	if !privateGroupQ(gid) {
		t.Errorf("privateGroupQ(%d) = false with the user and group found by number, want true", gid)
	}
	if privateGroupQ(gid + 1) {
		t.Errorf("privateGroupQ(%d) = true for a gid no lookup answers, want false", gid+1)
	}
}

// Resolve the instance pointer as lib_x2cli's GetInitdir does:
//  1. Make an instance inst and a working directory work beside it, reached
//     through the link link, with $PWD naming the link, and a pointer holding
//     ../inst.  Check that initdir is inst, read from the physical working
//     directory.
//  2. Empty the pointer, and check that initdir finds no instance, though
//     the working directory holds one.
func TestPointerResolve(t *testing.T) {
	base, _ := filepath.EvalSymlinks(t.TempDir())
	os.Chmod(base, 0700)
	inst := filepath.Join(base, "a/inst")
	os.MkdirAll(filepath.Join(inst, "data/atfdb"), 0755)
	os.WriteFile(filepath.Join(inst, "data/atfdb/var.ssim"), []byte("atfdb.var  var:x2env  value:env1\n"), 0644)
	work := filepath.Join(base, "a/work")
	os.MkdirAll(filepath.Join(work, "temp"), 0755)
	os.MkdirAll(filepath.Join(work, "data/atfdb"), 0755)
	os.WriteFile(filepath.Join(work, "data/atfdb/var.ssim"), []byte("atfdb.var  var:x2env  value:env2\n"), 0644)
	link := filepath.Join(base, "link")
	os.Symlink(work, link)
	os.WriteFile(filepath.Join(work, "temp/x2dir"), []byte("../inst\n"), 0644)
	t.Setenv("X2INITDIR", "")
	cwd, _ := os.Getwd()
	defer os.Chdir(cwd)
	os.Chdir(link)
	t.Setenv("PWD", link)
	if got := initdir(); got != inst {
		t.Errorf("pointer ../inst from a linked working directory: initdir = %q, want %q", got, inst)
	}
	os.WriteFile(filepath.Join(work, "temp/x2dir"), []byte("\n"), 0644)
	if got := initdir(); got != "" {
		t.Errorf("empty pointer: initdir = %q, want none", got)
	}
}

// Pick a principal's token by the cluster the operator means (intendedEnv),
// as lib_x2cli picks it:
//  1. Name an instance of cluster dev1 by X2INITDIR, holding root's token,
//     and a token file holding root's token on prod.
//  2. Check that a short -gw takes the instance's token, for dev1.
//  3. Check that X2ENV, and then -env, of prod take the token file's prod row.
//  4. Check that an address -gw names no cluster, so no stored token goes out,
//     and that X2ENV, and then -env, of prod name one there.
//  5. Drop x2env from the instance, and check that a short -gw with no X2ENV
//     names no cluster either (NoEnv), though the token file holds a row with
//     an empty env.
func TestIntendedEnv(t *testing.T) {
	dir := t.TempDir()
	os.MkdirAll(filepath.Join(dir, "inst/data/atfdb"), 0755)
	os.MkdirAll(filepath.Join(dir, "home/.x2"), 0755)
	varfile := filepath.Join(dir, "inst/data/atfdb/var.ssim")
	os.WriteFile(varfile, []byte("atfdb.var  var:x2env  value:dev1\natfdb.var  var:x200ip  value:\"\"\natfdb.var  var:x200port  value:10002\n"), 0644)
	os.WriteFile(filepath.Join(dir, "inst/data/atfdb/token.ssim"), []byte("x2db.token  user:root  token:frominst\n"), 0644)
	os.WriteFile(filepath.Join(dir, "home/.x2/token.ssim"), []byte("x2db.token  user:root  token:homeprod  env:prod\nx2db.token  user:root  token:homenone  env:\"\"\n"), 0644)
	t.Setenv("X2INITDIR", filepath.Join(dir, "inst"))
	t.Setenv("HOME", filepath.Join(dir, "home"))
	t.Setenv("X2ENV", "")
	token := func(args ...string) (Cred, error) {
		cmd, err := Parse(args, []string{"gw", "token", "user", "r", "env"})
		if err != nil {
			t.Fatal(err)
		}
		return Token(cmd, "random")
	}
	if got, err := token("-r", "-gw:0"); got != (Cred{Token: "frominst", Env: "dev1"}) || err != nil {
		t.Errorf("instance env: %+v %v", got, err)
	}
	t.Setenv("X2ENV", "prod")
	if got, err := token("-r", "-gw:0"); got != (Cred{Token: "homeprod", Env: "prod"}) || err != nil {
		t.Errorf("X2ENV: %+v %v", got, err)
	}
	t.Setenv("X2ENV", "")
	if got, err := token("-r", "-gw:0", "-env:prod"); got != (Cred{Token: "homeprod", Env: "prod"}) || err != nil {
		t.Errorf("-env: %+v %v", got, err)
	}
	cmd, _ := Parse([]string{"-gw:203.0.113.5:10002"}, []string{"gw"})
	if got := intendedEnv(cmd, "203.0.113.5:10002"); got != "" {
		t.Errorf("intendedEnv of an address = %q", got)
	}
	own, _ := Parse([]string{"-gw:127.0.0.1:10002"}, []string{"gw"})
	if got := intendedEnv(own, "127.0.0.1:10002"); got != "dev1" {
		t.Errorf("intendedEnv of the instance's own address = %q", got)
	}
	if got, err := token("-r", "-gw:203.0.113.5:10002"); got != (Cred{NoEnv: true}) || err != nil {
		t.Errorf("address -gw: %+v %v", got, err)
	}
	t.Setenv("X2ENV", "prod")
	if got, err := token("-r", "-gw:203.0.113.5:10002"); got != (Cred{Token: "homeprod", Env: "prod"}) || err != nil {
		t.Errorf("address -gw with X2ENV: %+v %v", got, err)
	}
	t.Setenv("X2ENV", "")
	if got, err := token("-r", "-gw:203.0.113.5:10002", "-env:prod"); got != (Cred{Token: "homeprod", Env: "prod"}) || err != nil {
		t.Errorf("address -gw with -env: %+v %v", got, err)
	}
	os.WriteFile(varfile, []byte("atfdb.var  var:x200ip  value:\"\"\natfdb.var  var:x200port  value:10002\n"), 0644)
	if got, err := token("-r", "-gw:0"); got != (Cred{NoEnv: true}) || err != nil {
		t.Errorf("no env: %+v %v", got, err)
	}
}

// aclBytes returns the binary value of a POSIX access ACL that grants the
// owner, the uid UID, the owning group and the mask rwx, and others r-x: a
// header u32 2, then per entry a u16 tag, a u16 perm and a u32 id.
func aclBytes(uid uint32) []byte {
	ret := []byte{2, 0, 0, 0}
	entry := func(tag, perm uint16, id uint32) {
		ret = append(ret, byte(tag), byte(tag>>8), byte(perm), byte(perm>>8), byte(id), byte(id>>8), byte(id>>16), byte(id>>24))
	}
	entry(0x01, 7, 0xffffffff)
	entry(0x02, 7, uid)
	entry(0x04, 7, 0xffffffff)
	entry(0x10, 7, 0xffffffff)
	entry(0x20, 5, 0xffffffff)
	return ret
}

// Walk a path through /proc/1/cwd, a link whose target this account may not read when
// another account runs pid 1, and check that the walk refuses the link, as lib_x2cli
// does: a target read as empty would be judged in the link's own directory.  Skip when
// the link reads, and where it does not exist (macOS has no /proc).
func TestLinkWalkUnreadableLink(t *testing.T) {
	if _, err := os.Lstat("/proc/1/cwd"); err != nil {
		t.Skip("/proc/1/cwd does not exist here")
	}
	if _, err := os.Readlink("/proc/1/cwd"); err == nil {
		t.Skip("/proc/1/cwd reads for this account")
	}
	if got := linkWalkRefusedPath("/proc/1/cwd/x"); got != "/proc/1/cwd" {
		t.Errorf("a link whose target does not read: linkWalkRefusedPath = %q, want /proc/1/cwd", got)
	}
}
