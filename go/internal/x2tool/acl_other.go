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
// Source: go/internal/x2tool/acl_other.go
//

//go:build !linux && !darwin

package x2tool

// aclRead says that this platform reads no POSIX access ACL, so pathRefusal
// refuses every group write bit with the chmod remedy, as the TypeScript and
// Java ports do.
const aclRead = false

// aclProbe reports no access ACL, since none is read here (aclRead).
func aclProbe(path string) int {
	return 0
}

// foreignAclProbe reports no ACL of another form, since none is read here:
// every group write bit is refused (aclRead).
func foreignAclProbe(path string) int {
	return 0
}
