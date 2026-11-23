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
// Target: lib_gzip (lib) -- Gzip compression wrapper (zlib)
// Exceptions: yes
// Header: include/lib_gzip.h
//

#include "include/gen/lib_gzip_gen.h"
#include "include/gen/lib_gzip_gen.inl.h"

namespace lib_gzip { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_gzip/lib_gzip.cpp
    //

    // Gzip-compress SRC into DST (single call, no streaming).
    void Gzip(algo::strptr src, tempstr &dst);

    // Inflate gzip buffer SRC into DST, growing DST in chunks until the stream's logical end.
    // A nonzero MAX_OUT caps the output and inflation past it throws, because a tiny input can
    // inflate to gigabytes.
    void Gunzip(algo::strptr src, algo::cstring &dst, i64 max_out = 0);

    // Open GZIP as an empty gzip stream at LEVEL, 1 (cheapest) to 9, or -1 for zlib's default 6.
    void GzipBegin(lib_gzip::FGzip &gzip, int level = -1);

    // Compress SRC into the open stream GZIP, appending whatever comes out to DST.
    void GzipWrite(lib_gzip::FGzip &gzip, algo::strptr src, algo::cstring &dst);

    // Release GZIP's compressor without finishing the stream, for a producer abandoning output.
    void GzipAbort(lib_gzip::FGzip &gzip);

    // Close stream GZIP, appending its tail to DST; the tail plus all GzipWrite output is one gzip file.
    void GzipEnd(lib_gzip::FGzip &gzip, algo::cstring &dst);
}
