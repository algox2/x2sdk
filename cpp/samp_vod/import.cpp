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
// Target: samp_vod (exe) -- Sample video-on-demand index: clips, moderated chat and polls over HLS segment records
// Exceptions: yes
// Source: cpp/samp_vod/import.cpp
//
// -import: a video file encoded into the channel and cut as a clip of its own, and
// the removal of an import's files when -del deletes its clip.  The channel's ingest
// reads one HLS directory, so an import writes its segments there and appends them to
// the playlist a live encoder writes.  ffmpeg's append_list numbers them after the
// playlist's last segment and marks the start with a discontinuity, so the ingest
// publishes them as the channel's next segments, and the import writes a clip over
// exactly those.  An import encodes in one burst, so earlier chat lands before its
// first segment; a premiere encodes at the video's own pace, so chat lands at the
// moment then playing.  Every file an import owns carries its clip's name: segments
// are imp-<clip>.<n>.ts in the HLS directory, and a source uploaded through x2ui's
// relay is upload/imp-<clip>.src<ext>.  So -del finds one import's files by name.

#include "include/algo.h"
#include "include/samp_vod.h"

// Return the HLS directory that channel -chan's ingest reads, or an empty string when
// no ingest of -chan runs on the X2 the tools find.
tempstr samp_vod::GetChanDir() {
    command::samp_vod ingest;
    bool listed = ReadIngestCmd(QueryX2("userproc vod_ingest -ssim\n"), ingest);
    return listed && ingest.chan == _db.cmdline.chan ? tempstr(ingest.dir) : tempstr();
}

// Return the HLS directory of channel -chan: the one its ingest reads, or, when the X2
// runs no channel, vod/<chan> in the instance's directory, which x2ui's relay serves
// and puts an upload in.  Set SETUP when the channel still has to be set up there.
// Return an empty string when neither exists.
static tempstr GetImportDir(bool &setup) {
    tempstr ret = samp_vod::GetChanDir();
    tempstr instdir = ch_N(ret) == 0 ? samp_vod::GetInstDir() : tempstr();
    setup = ch_N(instdir) > 0;
    if (setup) {
        ret = algo::DirFileJoin(algo::DirFileJoin(instdir, "vod"), samp_vod::_db.cmdline.chan);
    }
    return ret;
}

// Set channel -chan up on PATH, vod/<chan> in the instance's directory, so a cluster
// with no channel takes an upload from a browser.  Return the full path of PATH, or an
// empty string when the setup fails.
static tempstr SetupImportDir(strptr path) {
    algo::CreateDirRecurse(path);
    tempstr dir = algo::GetFullPath(path);
    prlog("samp_vod.import_setup" << Keyval("chan", samp_vod::_db.cmdline.chan) << Keyval("dir", path));
    return samp_vod::SetupChannel(dir, samp_vod::GetInstDir()) ? dir : tempstr();
}

// Return the bytes the imports of DIR, a channel's HLS directory, take on disk: the
// import segment files and the sources kept under DIR/upload.
static u64 GetImportBytes(strptr dir) {
    u64 ret = 0;
    ind_beg(algo::Dir_curs, entry, algo::DirFileJoin(dir, "imp-*")) {
        ret += entry.size;
    }ind_end;
    ind_beg(algo::Dir_curs, entry, tempstr() << algo::DirFileJoin(dir, "upload") << "/*") {
        ret += entry.size;
    }ind_end;
    return ret;
}

// Take the lock that keeps samp_vod's own writers of the channel whose HLS directory
// is DIR apart, into LOCK, and return whether it was free.  An import holds it from
// its checks to its clip, and a clear for its whole run, so two imports never number
// their segments from one playlist end, and a clear never deletes the segments of an
// import that waits for them to publish.  LOCK's scope releases it; an ffmpeg the
// holder starts does not inherit it.
bool samp_vod::LockChanDir(strptr dir, algo_lib::FLockfile &lock) {
    return algo_lib::LockFileInit(lock, algo::DirFileJoin(dir, ".samp_vod.lock"), algo::FailokQ(true));
}

// Return whether an encoder wrote the playlist of DIR in the last five seconds.  Two
// ffmpeg writing one playlist overwrite each other's segments.
bool samp_vod::EncoderBusyQ(strptr dir) {
    tempstr playlist = algo::DirFileJoin(dir, "index.m3u8");
    bool exists = algo::FileQ(playlist);
    return exists && algo::CurrUnTime() < algo::ModTime(playlist) + algo::UnDiffSecs(i64(5));
}

// Wait up to seven seconds, in 100 ms sleeps, for the playlist of DIR, a channel's HLS
// directory, to go quiet, and return whether it did.  An import's own ffmpeg writes
// the playlist as it ends, so a following import or clear finds it written a second
// ago with no encoder running.  An encoder that still runs writes it every two
// seconds, which keeps it busy past the wait.
bool samp_vod::WaitPlaylistQuiet(strptr dir) {
    bool busy = EncoderBusyQ(dir);
    for (int i = 0; i < 70 && busy; i++) {
        algo::SleepMsec(100);
        busy = EncoderBusyQ(dir);
    }
    return !busy;
}

// Return the ffmpeg command line that encodes SRC into DIR as the segments of clip
// CLIP, appended to DIR's playlist.  The flags are the ones a browser and the ingest
// need: H.264 in 4:2:0, a keyframe every two seconds placed by time, 2-second
// segments, and every segment kept in the playlist.  Only the first video and first
// audio stream are taken.  With PREMIERE ffmpeg reads the file at its own pace, so
// chat said meanwhile lands at the moment then playing; without it the segments
// arrive in one burst.
static tempstr GetEncodeCmd(strptr src, strptr dir, strptr clip, bool premiere) {
    tempstr ret;
    ret << "ffmpeg -nostdin -hide_banner -loglevel error" << (premiere ? " -re" : "") << " -i " << algo::strptr_ToBash(src)
        << " -map 0:v:0 -map 0:a:0? -c:v libx264 -preset veryfast -pix_fmt yuv420p"
        << " -force_key_frames 'expr:gte(t,n_forced*2)' -sc_threshold 0 -c:a aac"
        << " -f hls -hls_time 2 -hls_list_size 0 -hls_flags append_list"
        << " -hls_segment_filename " << algo::strptr_ToBash(algo::DirFileJoin(dir, tempstr() << "imp-" << clip << ".%d.ts"))
        << " " << algo::strptr_ToBash(algo::DirFileJoin(dir, "index.m3u8"))
        << " < /dev/null 2>&1";
    return ret;
}

// Return one past the last segment number the playlist of DIR lists, or 0 for a
// playlist that lists none or does not exist.  The playlist names its first segment
// with #EXT-X-MEDIA-SEQUENCE, and every later entry is the next number.
static u64 GetPlaylistEnd(strptr dir) {
    u64 ret = 0;
    ind_beg(algo::FileLine_curs, line, algo::DirFileJoin(dir, "index.m3u8")) {
        strptr text = algo::Trimmed(line);
        u64 seq = 0;
        if (algo::StartsWithQ(text, "#EXT-X-MEDIA-SEQUENCE:") && u64_ReadStrptrMaybe(seq, algo::Pathcomp(text, ":LR"))) {
            ret = seq;
        } else if (ch_N(text) > 0 && text.elems[0] != '#') {
            ret++;
        }
    }ind_end;
    return ret;
}

// Read the playlist of DIR and set SEG_FROM and SEG_TO to the range of segment numbers
// whose files belong to clip CLIP, from START on, SEG_TO one past the last.  Return
// whether the playlist lists any.  A file imp-<clip>.<n>.ts is segment n.  START is
// where the playlist ended before this import, so an earlier import of a file with
// the same name is left out.
static bool FindImportSeg(strptr dir, strptr clip, u64 start, u64 &seg_from, u64 &seg_to) {
    tempstr prefix;
    prefix << "imp-" << clip << ".";
    bool ret = false;
    ind_beg(algo::FileLine_curs, line, algo::DirFileJoin(dir, "index.m3u8")) {
        strptr file = algo::StripDirName(algo::Trimmed(line));
        u64 segno = 0;
        bool mine = algo::StartsWithQ(file, prefix) && algo::EndsWithQ(file, ".ts");
        mine = mine && u64_ReadStrptrMaybe(segno, algo::StripExt(algo::ch_RestFrom(file, ch_N(prefix))));
        mine = mine && segno >= start;
        if (mine) {
            seg_from = ret ? u64_Min(seg_from, segno) : segno;
            seg_to = ret ? u64_Max(seg_to, segno + 1) : segno + 1;
            ret = true;
        }
    }ind_end;
    return ret;
}

// Return whether the channel's seg stream holds segment SEGNO, waiting up to thirty
// seconds for the ingest to publish it.  The ingest reads the playlist every 250 ms,
// so a segment an encoder just wrote lands within a second.
static bool WaitSeg(u64 segno) {
    bool ret = false;
    for (int i = 0; i < 120 && !ret; i++) {
        if (i > 0) {
            algo::SleepMsec(250);
        }
        tempstr out = samp_vod::ReadAddr(tempstr() << samp_vod::GetChanPath("seg") << ":segno[" << segno << "]");
        ret = algo::FindStr(out, "SampVodSegMsg") >= 0;
    }
    return ret;
}

// True when a directory of the PATH holds ffmpeg, the program GetEncodeCmd runs
// through bash, whose lookup reads the PATH alone.
static bool FfmpegQ() {
    return ch_N(algo_lib::PathSearch("ffmpeg")) > 0;
}

// Encode the video file -import names into the channel's HLS directory and cut a clip
// over its segments, named by -clip or after the file.  -premiere encodes at the
// video's own pace.  A bare file name is a file of the directory's upload/, where
// x2ui's relay puts an upload, and the import keeps it there as
// upload/imp-<clip>.src<ext>.  An X2 that runs no channel gets one first, reading
// vod/<chan> in the instance's directory.  The import is refused when the channel
// cannot be set up, when another import or a clear holds the channel's lock, when an
// encoder keeps writing the playlist through WaitPlaylistQuiet's wait, when the
// encode would take the imports past -import_max_mb, and when no directory of the
// PATH holds ffmpeg.  A refusal a retry can clear (setup, lock, busy playlist,
// ffmpeg) and a failed encode keep the upload, so a retry needs
// no second upload; a failed encode prints ffmpeg's own error.  Any other refusal
// deletes the upload.  A file outside upload/ is never moved or deleted.  Exit 1 on
// any refusal or failure.
void samp_vod::RunImport() {
    command::samp_vod &cmd = _db.cmdline;
    bool setup = false;
    tempstr dir = GetImportDir(setup);
    bool bare = algo::FindStr(cmd.import, "/") < 0;
    // A bare name is an upload only when a channel directory holds its upload/.  Otherwise it
    // is a file of the current directory, which the import never moves or deletes.
    bool upload = bare && ch_N(dir) > 0;
    tempstr src = upload ? algo::DirFileJoin(algo::DirFileJoin(dir, "upload"), cmd.import) : tempstr(cmd.import);
    i64 srcsize = algo::FileQ(src) ? algo::GetFileSize(src) : -1;
    if (setup && srcsize >= 0) {
        dir = SetupImportDir(dir);
    }
    tempstr clip = ch_N(cmd.clip) > 0 ? tempstr(cmd.clip) : tempstr(algo::StripExt(algo::StripDirName(cmd.import)));
    for (int i = 0; i < ch_N(clip); i++) {
        if (!algo_lib::IdentCharQ(clip.ch_elems[i]) && clip.ch_elems[i] != '-') {
            clip.ch_elems[i] = '_';
        }
    }
    clip = tempstr(algo::ch_FirstN(clip, 32));
    // The lock is taken before the space is counted, so the count and the encode it
    // allows happen under it.
    algo_lib::FLockfile lock;
    bool locked = ch_N(dir) > 0;
    locked = locked && LockChanDir(dir, lock);
    bool quiet = locked && srcsize >= 0 && WordQ(clip);
    quiet = quiet && WaitPlaylistQuiet(dir);
    // used holds every source the channel keeps under upload/, this one's included when
    // it lies there, so the import adds the size of its encode.
    u64 used = ch_N(dir) > 0 ? GetImportBytes(dir) : 0;
    u64 max = u64(cmd.import_max_mb) << 20;
    tempstr refusal;
    bool retry = false;
    if (srcsize < 0) {
        refusal << "no such file";
    } else if (ch_N(dir) == 0) {
        refusal << "channel " << cmd.chan << " is not set up, and setting it up failed";
        retry = true;
    } else if (!WordQ(clip)) {
        refusal << "name the clip with 1 to 32 letters, digits, _ or - in -clip";
    } else if (!locked) {
        refusal << "another samp_vod -import or -clear works on the channel; try again once it ends";
        retry = true;
    } else if (!quiet) {
        refusal << "an encoder keeps writing the channel's playlist; stop it first";
        retry = true;
    } else if (used + u64(srcsize) > max) {
        refusal << "the channel's imports would take more than " << cmd.import_max_mb << " MB; delete an imported clip with -del";
    } else if (!FfmpegQ()) {
        refusal << "ffmpeg not found: put ffmpeg on the PATH of samp_vod, then try again";
        retry = true;
    }
    tempstr out;
    int status = 0;
    u64 start = ch_N(refusal) == 0 ? GetPlaylistEnd(dir) : 0;
    if (ch_N(refusal) == 0) {
        prlog("samp_vod.import_start" << Keyval("file", src) << Keyval("clip", clip) << Keyval("dir", dir));
        out = algo::SysEval(GetEncodeCmd(src, dir, clip, cmd.premiere), algo::FailokQ(true), 1 << 20, false, &status);
    }
    u64 seg_from = 0;
    u64 seg_to = 0;
    bool encoded = ch_N(refusal) == 0 && status == 0;
    bool found = encoded && FindImportSeg(dir, clip, start, seg_from, seg_to);
    bool published = found && WaitSeg(seg_to - 1);
    bool ok = published && WriteClip(clip, seg_from, seg_to, algo::StripDirName(src));
    if (ch_N(refusal) > 0) {
        prerr("samp_vod.import_refused" << Keyval("file", cmd.import) << Keyval("comment", refusal));
    } else if (!encoded) {
        prerr("samp_vod.import_failed" << Keyval("file", cmd.import) << Keyval("exit", WEXITSTATUS(status)) << Keyval("ffmpeg", algo::Trimmed(out)));
    } else if (!found) {
        prerr("samp_vod.import_empty" << Keyval("file", cmd.import) << Keyval("comment", "ffmpeg wrote no segment of the file"));
    } else if (!published) {
        prerr("samp_vod.import_unpublished" << Keyval("seg_to", seg_to) << Keyval("comment", "the ingest did not publish the import's segments within 30 s"));
    }
    if (upload && srcsize >= 0) {
        tempstr kept = algo::DirFileJoin(algo::DirFileJoin(dir, "upload"), tempstr() << "imp-" << clip << ".src" << algo::GetFileExt(src));
        if (ok) {
            errno_vrfy_(rename(algo::Zeroterm(src), algo::Zeroterm(kept)) == 0);
        } else if (ch_N(refusal) > 0 && !retry) {
            algo::DeleteFile(src);
        }
    }
    if (ok) {
        prlog("samp_vod.import" << Keyval("clip", clip) << Keyval("seg_from", seg_from) << Keyval("seg_to", seg_to));
    } else {
        algo_lib::_db.exit_code = 1;
    }
}

// Delete the files of the import that clip NAME was cut from, if NAME is an imported
// clip: its segment files in the channel's HLS directory and its kept source.  Return
// how many files were deleted.  The seg stream keeps the segments' records, so a clip
// cut over them later finds no files.
int samp_vod::DelImportFile(strptr name) {
    tempstr dir = WordQ(name) ? GetChanDir() : tempstr();
    algo::StringAry file;
    if (ch_N(dir) > 0) {
        ind_beg(algo::Dir_curs, entry, algo::DirFileJoin(dir, tempstr() << "imp-" << name << ".*.ts")) {
            ary_Alloc(file) = entry.pathname;
        }ind_end;
        ind_beg(algo::Dir_curs, entry, tempstr() << algo::DirFileJoin(dir, "upload") << "/imp-" << name << ".*") {
            ary_Alloc(file) = entry.pathname;
        }ind_end;
    }
    ind_beg(algo::StringAry_ary_curs, path, file) {
        algo::DeleteFile(path);
    }ind_end;
    return ary_N(file);
}
