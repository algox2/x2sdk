// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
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
// Target: orgfile (exe) -- Organize and deduplicate files by timestamp and by contents
// Exceptions: yes
// Header: include/orgfile.h
//

#include "include/algo.h"
#include "include/gen/orgfile_gen.h"
#include "include/gen/orgfile_gen.inl.h"

namespace orgfile { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/orgfile.cpp
    //

    // Access the filename entry for FNAME and compute its hash; filename->p_filehash fetches
    // the hash entry, which several filenames may share.  A hash command that fails or prints
    // nothing stops the run, since the empty hash would make -dedup delete every file but the
    // first and -move overwrite targets as proven duplicates.
    orgfile::FFilename *AccessFilename(strptr fname);

    // Determine new filename for FNAME.
    tempstr GetTgtFname(strptr pathname);

    // Hash each filename read from STDIN, and with -commit delete each duplicate.
    void DedupFile(strptr pathname);

    // Move file SRC to TGTFNAME.  TGT points to an existing destination file, if any.  A
    // successful move deletes the source entry.
    void MoveFile(orgfile::FFilename *src, orgfile::FFilename *tgt, strptr tgtfname);

    // Read filenames from STDIN, one per line, and find each file's destination with
    // GetTgtFname.  Create the directories and move the file when there is no conflict or the
    // content hash matches.
    void MoveFile(strptr pathname);
    bool RawMove(strptr line);
    bool RawDedup(strptr line);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:orgfile
}
