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
// Source: go/x2/x2cli/layering_test.go
//

package x2cli

import (
	"go/parser"
	"go/token"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
)

// allowed are the packages the x2cli library may import beside the generated
// codecs: none of them holds a socket, a clock or a goroutine.  algo_lib reads
// the ssim rows a command answers with, and formats a time it is given without
// reading the clock; lib_x2prot computes a layout's id.
var allowed = map[string]bool{
	"algox2/go/algo_lib":   true,
	"algox2/go/lib_x2prot": true,
	"container/list":       true,
	"encoding/binary":      true,
	"fmt":                  true,
	"sort":                 true,
	"strconv":              true,
}

// Read the imports of every source file of the x2cli library, its tests left
// out, and check that each one is a generated codec under algox2/go/gen or a
// package of the allowed list.  The compiler refuses an x2cli library that
// imports the loop, since the loop imports it, but it takes one that reaches
// for net, os, sync or time, which would give it a socket, a clock or a
// goroutine of its own (txt/rule/sdk.md).
func TestImportsOnlyCodecs(t *testing.T) {
	files, err := filepath.Glob("*.go")
	if err != nil {
		t.Fatal(err)
	}
	nfile := 0
	for _, path := range files {
		if strings.HasSuffix(path, "_test.go") {
			continue
		}
		nfile++
		src, err := os.ReadFile(path)
		if err != nil {
			t.Fatal(err)
		}
		f, err := parser.ParseFile(token.NewFileSet(), path, src, parser.ImportsOnly)
		if err != nil {
			t.Fatal(err)
		}
		for _, imp := range f.Imports {
			name, _ := strconv.Unquote(imp.Path.Value)
			if !strings.HasPrefix(name, "algox2/go/gen/") && !allowed[name] {
				t.Errorf("%s imports %s, which is neither a generated codec nor allowed", path, name)
			}
		}
	}
	if nfile == 0 {
		t.Fatal("no source file of the x2cli library was read")
	}
}
