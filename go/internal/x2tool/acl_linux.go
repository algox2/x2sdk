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
// Source: go/internal/x2tool/acl_linux.go
//

//go:build linux

package x2tool

import (
	"errors"
	"syscall"
)

// aclRead says that this platform reads a path's POSIX access ACL, so a group
// write bit passes for the user's private group with no ACL (pathRefusal).
const aclRead = true

// aclAbsentErr reports whether ERR, the error of a failed probe for an ACL,
// says the path carries none: the attribute is absent (ENODATA, ENOENT) or the
// file system keeps no such attribute (ENOTSUP).  Any other error (EACCES from
// an NFSv4 server that denies READ_ACL, EIO) leaves an entry granting write
// possible (lib_x2cli AclAbsentErrQ).
func aclAbsentErr(err error) bool {
	return errors.Is(err, syscall.ENODATA) || errors.Is(err, syscall.ENOENT) || errors.Is(err, syscall.ENOTSUP)
}

// xattrProbe returns 1 when PATH carries the extended attribute NAME, with a
// value or an empty one, 0 when it does not (aclAbsentErr), and -1 when the
// probe failed otherwise.
func xattrProbe(path, name string) int {
	ret := 1
	if _, err := syscall.Getxattr(path, name, nil); err != nil && aclAbsentErr(err) {
		ret = 0
	} else if err != nil {
		ret = -1
	}
	return ret
}

// aclProbe returns 1 when PATH carries a POSIX access ACL
// (system.posix_acl_access), 0 when it carries none, and -1 when the probe
// failed (xattrProbe).
func aclProbe(path string) int {
	return xattrProbe(path, "system.posix_acl_access")
}

// foreignAclProbe returns 1 when PATH carries an ACL of a form the judge
// reads no entry of, which may grant write whatever the mode says (lib_x2cli
// ForeignAclProbe): an NFSv4 ACL (system.nfs4_acl, or system.nfs4_acl_xdr on
// ZFS with acltype=nfsv4) or a rich ACL (system.richacl); 0 when it carries
// none; -1 when a probe failed and none was found.
func foreignAclProbe(path string) int {
	ret := 0
	for _, name := range []string{"system.nfs4_acl", "system.nfs4_acl_xdr", "system.richacl"} {
		switch probe := xattrProbe(path, name); {
		case probe == 1 || ret == 1:
			ret = 1
		case probe == -1:
			ret = -1
		}
	}
	return ret
}
