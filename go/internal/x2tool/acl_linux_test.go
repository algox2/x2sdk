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
// Source: go/internal/x2tool/acl_linux_test.go
//

//go:build linux

package x2tool

import (
	"syscall"
	"testing"
)

// Judge the errors an ACL probe may fail with, and check that only an absent
// or unsupported attribute reads as no ACL (lib_x2cli AclAbsentErrQ), so the
// instance judge fails closed:
//  1. Check that ENODATA, ENOENT and ENOTSUP read as no ACL.
//  2. Check that EACCES and EIO do not.
func TestAclAbsentErr(t *testing.T) {
	for _, err := range []syscall.Errno{syscall.ENODATA, syscall.ENOENT, syscall.ENOTSUP} {
		if !aclAbsentErr(err) {
			t.Errorf("aclAbsentErr(%v) = false", err)
		}
	}
	for _, err := range []syscall.Errno{syscall.EACCES, syscall.EIO} {
		if aclAbsentErr(err) {
			t.Errorf("aclAbsentErr(%v) = true", err)
		}
	}
}

// setACL writes VALUE as PATH's POSIX access ACL.
func setACL(path string, value []byte) error {
	return syscall.Setxattr(path, "system.posix_acl_access", value, 0)
}
