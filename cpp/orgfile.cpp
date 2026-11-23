// Copyright (C) 2026 AlgoX2 Corp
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
// Source: cpp/orgfile.cpp
//

#include "include/algo.h"
#include "include/orgfile.h"

// -----------------------------------------------------------------------------

static bool TimeStruct_Match(TimeStruct &ts, strptr str, bool dirname) {
    bool ret=false;
    ind_beg(orgfile::_db_timefmt_curs,timefmt,orgfile::_db) {
        algo::StringIter iter(str);
        if (dirname == timefmt.dirname && algo::TimeStruct_Read(ts, iter, timefmt.timefmt)) {
            ret=true;
            break;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Determine a file's date from its pathname: a directory such as x/2008_02_03/ or
// x/2008-02-03/, or a filename such as PSX_YYYYmmdd_hhmmss.jpg.  Otherwise use the
// modification time, because a move changes the creation time and keeps the modification time.
static bool GetTimestamp(strptr path, TimeStruct &ts) {
    bool ret = TimeStruct_Match(ts, Pathcomp(path,"/RL/RR"),true)
        || TimeStruct_Match(ts, algo::StripDirName(path),false);
    if (!ret) {// go by the modification date (creation date is unreliable)
        struct stat st;
        ret=stat(Zeroterm(tempstr(path)),&st)==0;
        algo::UnixTime mtime(st.st_mtime);
        ts=algo::GetLocalTimeStruct(mtime);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Extract the hash from the output of sha1 (`SHA1 (file) = <hash>`) or sha1sum
// (`<hash>  file`).
static tempstr TrimHash(strptr in) {
    tempstr ret(Trimmed(Pathcomp(in,"=RR")));
    tempstr ret2(Trimmed(Pathcomp(ret," LL")));
    return ret2;
}

// -----------------------------------------------------------------------------

// Access the filename entry for FNAME and compute its hash; filename->p_filehash fetches
// the hash entry, which several filenames may share.  A hash command that fails or prints
// nothing stops the run, since the empty hash would make -dedup delete every file but the
// first and -move overwrite targets as proven duplicates.
orgfile::FFilename *orgfile::AccessFilename(strptr fname) {
    orgfile::FFilename *filename = ind_filename_Find(fname);
    if (!filename) {
        filename = &filename_Alloc();
        tempstr cmd;
        cmd << _db.cmdline.hash;
        cmd << " ";
        strptr_PrintBash(fname,cmd);
        filename->filename = fname;
        filename->filehash = TrimHash(SysEval(cmd,FailokQ(false)));
        vrfy(filename->filehash != "", tempstr("orgfile.nohash") << Keyval("cmd",cmd));
        // cascade create filehash
        ind_filehash_GetOrCreate(filename->filehash);
        vrfy(filename_XrefMaybe(*filename),algo_lib::_db.errtext);
    }
    return filename;
}

// -----------------------------------------------------------------------------

// Determine new filename for FNAME.
tempstr orgfile::GetTgtFname(strptr pathname) {
    tempstr pattern(_db.cmdline.move);
    if (EndsWithQ(pattern,"/")) {
        pattern << StripDirName(pathname);
    }
    tempstr filename(StripDirName(pathname));
    Replace(pattern,"$filename",filename);
    Replace(pattern,"$ext",GetFileExt(pathname));
    Replace(pattern,"$basename",StripExt(filename));
    Replace(pattern,"$dir",GetDirName(pathname));
    TimeStruct ts;
    GetTimestamp(pathname,ts);
    tempstr tgtfname;
    TimeStruct_Print(ts, tgtfname, pattern);
    return tgtfname;
}

// -----------------------------------------------------------------------------

// Hash each filename read from STDIN, and with -commit delete each duplicate.
void orgfile::DedupFile(strptr pathname) {
    orgfile::FFilename *srcfilename = AccessFilename(pathname);
    if (Regx_Match(_db.cmdline.dedup, pathname)) {
        if (c_filename_N(*srcfilename->p_filehash) > 1) {// can dedup?
            orgfile::dedup dedup;
            dedup.original = c_filename_Find(*srcfilename->p_filehash,0)->filename;
            dedup.duplicate = pathname;
            dedup.comment = "contents are identical (based on hash)";
            prlog(dedup);
            if (orgfile::_db.cmdline.commit) {// do dedup
                if (DeleteFile(srcfilename->filename)) {
                    filename_Delete(*srcfilename);
                }
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Move file FROM to TO with the mv command, which crosses filesystems.
static int SystemMv(algo::strptr from, algo::strptr to) {
    CreateDirRecurse(GetDirName(to));
    tempstr cmd;
    cmd<<"mv ";
    strptr_PrintBash(from,cmd);
    cmd<<" ";
    strptr_PrintBash(to,cmd);
    // source and tgt files may be on different filesystems,
    // don't use rename(); use the mv command
    return SysCmd(cmd);
}

// -----------------------------------------------------------------------------

// Move file SRC to TGTFNAME.  TGT points to an existing destination file, if any.  A
// successful move deletes the source entry.
void orgfile::MoveFile(orgfile::FFilename *src, orgfile::FFilename *tgt, strptr tgtfname) {
    vrfy(tgt==NULL || src->filehash==tgt->filehash, "internal error: move with overwrite");
    if (SystemMv(src->filename, tgtfname)) {
        if (!tgt) {
            tgt = &filename_Alloc();
            tgt->filename = tgtfname;
            tgt->filehash = src->filehash;// definitely exists
            vrfy_(filename_XrefMaybe(*tgt));
        }
        // move succeeded, entry no longer needed
        filename_Delete(*src);
    }
}

// -----------------------------------------------------------------------------

// Add suffixes to FNAME until it is a suitable name for a new file.
static tempstr MakeUnique(strptr fname) {
    int index=2;
    cstring ret;
    do {
        ret = tempstr() << StripExt(fname) << "-" << index << GetFileExt(fname);
        index++;
    } while (FileQ(ret));
    return tempstr(ret);
}

// -----------------------------------------------------------------------------
// Read filenames from STDIN, one per line, and find each file's destination with
// GetTgtFname.  Create the directories and move the file when there is no conflict or the
// content hash matches.
void orgfile::MoveFile(strptr pathname) {
    bool canmove=false;
    orgfile::move move;
    move.pathname=pathname;
    if (FileQ(pathname)) {
        move.tgtfile=GetTgtFname(pathname);
    } else {
        move.comment = "file doesn't exist";
    }
    orgfile::FFilename *src = AccessFilename(pathname);
    orgfile::FFilename *tgt = NULL;
    if (move.tgtfile != "" && move.tgtfile != pathname) {
        if (!FileQ(move.tgtfile)) {
            canmove = true;
            move.comment = "move file";
        } else {
            // only if it's known to exist
            tgt = AccessFilename(move.tgtfile);
            canmove = src->filehash == tgt->filehash;
            if (canmove) {
                move.comment = "move file (proven duplicate)";
            } else {
                move.comment = "move file (renaming for uniqueness)";
                move.tgtfile = MakeUnique(move.tgtfile);
                // how could this possibly return anything except NULL?
                tgt = ind_filename_Find(move.tgtfile);
                canmove = true;
            }
        }
        prlog(move);
        if (canmove && _db.cmdline.commit) {// do move
            MoveFile(src,tgt,move.tgtfile);
        }
    }
}

// -----------------------------------------------------------------------------

bool orgfile::RawMove(strptr line) {
    bool ret=false;
    orgfile::move move;
    if (move_ReadStrptrMaybe(move,line)) {
        ret = true;
        bool canmove = false;
        if (_db.cmdline.undo) {
            TSwap(move.pathname, move.tgtfile);
        }
        if (FileQ(move.pathname)) {// source
            move.comment = "move file";
            canmove=true;
        } else {
            move.comment = "original not found";
        }
        prlog(move);
        if (canmove && _db.cmdline.commit) {// do move
            SystemMv(move.pathname, move.tgtfile);
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

bool orgfile::RawDedup(strptr line) {
    bool ret = false;
    orgfile::dedup dedup;
    if (dedup_ReadStrptrMaybe(dedup,line)) {
        ret = true;
        prlog(dedup);
        if (_db.cmdline.commit && !_db.cmdline.undo) {
            DeleteFile(dedup.duplicate);
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

void orgfile::Main() {
    if (DirectoryQ(_db.cmdline.move) && !EndsWithQ(_db.cmdline.move,"/")) {
        _db.cmdline.move << "/";
    }
    ind_beg(algo::FileLine_curs,line,algo::Fildes(0)) {
        if (FileQ(line)) {
            if (_db.cmdline.move != "") {
                MoveFile(line);
            } else if (_db.cmdline.dedup.expr != "") {
                DedupFile(line);
            }
        } else {
            RawMove(line) || RawDedup(line);
        }
    }ind_end;
}
