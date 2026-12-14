// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: gcache (exe) -- Compiler cache
// Exceptions: yes
// Header: include/gcache.h
//

#include "include/gen/gcache_gen.h"
#include "include/gen/gcache_gen.inl.h"
#include "include/sha.h"

namespace gcache { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/gcache/gcache.cpp
    //

    // Set the cache directory up as the command line asks and resolve _db.dir.
    // -install creates, marks and shares -dir and implies -enable; -enable links
    // .gcache to it; -disable removes the link.  A failed step is reported once as a
    // gcache.error and reaches the exit code, and a bad -dir leaves a working link.
    // -install refuses a -dir that is a link.
    void ManageCacheDir();

    // Walk the cache under DIR: delete each entry older than DEL_THRESH (every entry when it is
    // zero), count entries newer than ACCESS_THRESH as recent, and enter the rest in bh_cachefile
    // for EvictToBudget.  SUBDIR is false at the cache's top, whose files (the log, gc.time)
    // are no entries.  A held precompiled header is kept.  No directory is deleted: a compile
    // makes its entry's directory (CachedFile) before it compiles and publishes into it after.
    void RemoveOldFilesRecurse(strptr dir, algo::UnTime del_thresh, algo::UnTime access_thresh, bool subdir = false);

    // Remove log entries older than THRESH
    void CleanLog(algo::UnTime thresh);

    // cache administration
    void Clean();

    // Process command line
    void ProcessCommandLine();

    // Transform the compilation command.  The target suffix gives the phase: .ii replaces
    // -c by -E, and .gch replaces -x lang by -x lang-header.  SOURCE, TARGET and FLAGS
    // replace the source and target and add flags; the header of -include stays as given.
    tempstr MakeCmd(strptr source = "", strptr target = "", strptr flags = "");

    // run specified cmd under bash, return exit code
    int RunCmd(strptr cmd);

    // Compose cached file name from sha1 hash, making the two directories above it.  A
    // directory made here gets 2775 at once, so another user sharing the cache can store
    // an entry in it.
    tempstr CachedFile(strptr sha1);

    // Copy the contents of file descriptor FROM to file TO_FNAME through a temporary
    // file renamed into place.  A failure deletes the temporary file.
    bool FdToFile(algo::Fildes from, algo::cstring &to_fname);

    // Append report to log file
    void Log();
    void Report();

    // Precompile the header of the preprocessed file.  It indexes the `# linenum
    // filename flags` markers, and the directive `void __gcache_pragma_pch_preprocess();`
    // marks a file eligible when no meaningful line precedes it, the latest such file
    // winning.  The marker is a prototype that no file defines, because it passes the
    // preprocessor as it is and may repeat, so any number of headers carry it.  It rewrites _db.preproc_file to read the precompiled header, which only
    // gcc supports.  A header that fails to build leaves the file as it was.
    // One compile builds a missing header under the exclusive lock of <sha1>.lock; a
    // compile that finds the lock taken waits up to 120 s for a shared lock, which the
    // builder's unlock or exit grants, then uses the header if the builder wrote it.
    // Under -force the compile builds the header itself or goes without it.
    void Pch();

    // main routine
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:gcache
}
