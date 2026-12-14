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

// filesecForeignWrite reports whether the kauth_filesec SEC that the kernel
// copied out, cut to its size, carries an entry that allows writing: a
// KAUTH_ACE_PERMIT entry granting a right of aclWriteRights.  The magic picks
// the byte order (native, else big-endian); the ACL's entry count follows the
// magic and the owner and group GUIDs (offset 36), reads KAUTH_FILESEC_NOACL
// when there is none, and the 24-byte entries (applicant GUID, flags, rights)
// start at offset 44, read only as far as SEC holds them.
func filesecForeignWrite(sec []byte) bool {
	var order binary.ByteOrder = binary.BigEndian
	if len(sec) >= 4 && binary.NativeEndian.Uint32(sec) == 0x012cc16d {
		order = binary.NativeEndian
	}
	n := 0
	if len(sec) >= 40 && order.Uint32(sec[36:]) != 0xffffffff {
		n = int(order.Uint32(sec[36:]))
	}
	ret := false
	for off := 44; n > 0 && off+24 <= len(sec) && !ret; off, n = off+24, n-1 {
		ret = order.Uint32(sec[off+16:])&0xf == 1 && order.Uint32(sec[off+20:])&aclWriteRights != 0
	}
	return ret
}

// aclWriteRights are the kauth rights that let an account write a path: to
// write or append (add a file or a subdirectory), delete it or a child, change the
// ACL or take ownership.
const aclWriteRights = 1<<2 | 1<<4 | 1<<5 | 1<<6 | 1<<12 | 1<<13

// foreignAclProbe returns 1 when PATH, followed through a link as stat
// follows it, carries a macOS extended ACL (chmod +a) entry that allows
// writing it (filesecForeignWrite); 0 when it carries none, since a deny
// entry only narrows what the mode grants; -1 when the read failed otherwise
// (aclAbsentErr).  An entry for the owner is refused too, as in lib_x2cli
// ForeignAclProbe.  Go reaches no libc call without cgo, so
// the probe asks the kernel call that acl_get_file makes, stat_extended, for
// the path's file security: the kernel copies it out with its size, and
// reports a size of 0 when the file has no ACL.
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
		case errno != 0 || size > uint64(len(sec)):
			ret = -1
		case filesecForeignWrite(sec[:size]):
			ret = 1
		default:
			ret = 0
		}
	}
	return ret
}
