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
// Source: go/internal/x2tool/acl_darwin.go
//

//go:build darwin

package x2tool

import (
	"encoding/binary"
	"errors"
	"syscall"
	"unsafe"
)

// aclRead says that this platform reads no POSIX access ACL (macOS keeps ACLs
// of its own form), so pathRefusal refuses every group write bit with the
// chmod remedy.
const aclRead = false

// aclAbsentErr reports whether ERR, the error of a failed probe for an ACL,
// says the path carries none: it is absent (ENOENT, ENOATTR) or the file
// system keeps none (ENOTSUP, EOPNOTSUPP).  Any other error leaves an entry
// granting write possible (lib_x2cli AclAbsentErrQ).
func aclAbsentErr(err error) bool {
	return errors.Is(err, syscall.ENOENT) || errors.Is(err, syscall.ENOATTR) ||
		errors.Is(err, syscall.ENOTSUP) || errors.Is(err, syscall.EOPNOTSUPP)
}

// aclProbe reports no POSIX access ACL, which macOS keeps in no form of its
// own.
func aclProbe(path string) int {
	return 0
}

// filesecEntryCount returns the entry count of the kauth_filesec SEC that
// the kernel copied out, SIZE bytes of it: its ACL's acl_entrycount, which
// follows the magic and the owner and group GUIDs (36 bytes), or 0 when the
// filesec carries no ACL (KAUTH_FILESEC_NOACL) or is too short to hold one.
func filesecEntryCount(sec []byte, size int) uint32 {
	n := uint32(0)
	if size >= 40 && size <= len(sec) {
		n = binary.NativeEndian.Uint32(sec[36:40])
	}
	if n == 0xffffffff {
		n = 0
	}
	return n
}

// foreignAclProbe returns 1 when PATH, followed through a link as stat
// follows it, carries a macOS extended ACL (chmod +a) with an entry, which
// may grant write whatever the mode says (lib_x2cli ForeignAclProbe, which
// reads it with acl_get_file); 0 when it carries none; -1 when the read failed
// otherwise (aclAbsentErr).  Go reaches no libc call without cgo, so the
// probe asks the kernel call that acl_get_file makes, stat_extended, for the
// path's file security: the kernel copies it out with its size, and reports
// a size of 0 when the file has no ACL.
func foreignAclProbe(path string) int {
	p, err := syscall.BytePtrFromString(path)
	ret := -1
	if err == nil {
		var st [512]byte
		sec := make([]byte, 16384)
		size := uint64(len(sec))
		_, _, errno := syscall.Syscall6(syscall.SYS_STAT_EXTENDED, uintptr(unsafe.Pointer(p)), uintptr(unsafe.Pointer(&st[0])),
			uintptr(unsafe.Pointer(&sec[0])), uintptr(unsafe.Pointer(&size)), 0, 0)
		switch {
		case errno != 0 && aclAbsentErr(errno):
			ret = 0
		case errno != 0:
			ret = -1
		case filesecEntryCount(sec, int(size)) > 0:
			ret = 1
		case size <= uint64(len(sec)):
			ret = 0
		}
	}
	return ret
}
