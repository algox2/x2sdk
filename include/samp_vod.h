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
// Header: include/samp_vod.h
//

#include "include/gen/samp_vod_gen.h"
#include "include/gen/samp_vod_gen.inl.h"

namespace samp_vod { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_vod/clip.cpp
    //

    // Cut the clip named by -clip from media time -from to -to, and write it to <chan>/clip
    // under its name.  The clip starts at the segment playing at -from and ends after the
    // last segment that starts before -to.  Finding them reads seg from its start, since
    // it takes the media time of every segment; this runs once per clip.
    void RunClip();

    // Write clip NAME over segments SEG_FROM up to SEG_TO, the segment after its last one,
    // with TITLE, to <chan>/clip under its name, and return whether it was written.  The
    // clip names $USER as who cut it.
    bool WriteClip(strptr name, u64 seg_from, u64 seg_to, strptr title);

    // Write the playlist and the chat of the clip named by -play into -out, as clip.m3u8
    // and chat.srt.  The chat of a segment is what was typed while it was recorded: the
    // lines from the previous segment's chat_pos up to its own.  So the segment range is
    // read from one segment before the clip, whose chat_pos is where the clip's chat
    // begins; a clip at the video's first segment has chat from position 0.  A subtitle
    // shows each line for the length of the segment it was typed in.  A segment whose
    // run differs from the one before it starts a new encoder run with its own
    // timestamps, so the playlist marks it with #EXT-X-DISCONTINUITY.
    void RunPlay();

    // Write the delete of clip NAME's key to <chan>/clip, and return whether it was
    // written.  The clip's segments and chat stay on their streams.
    bool WriteClipDel(strptr name);

    // Delete the clip named by -del: write the delete of its key to <chan>/clip.  The
    // clip's segments and chat stay on their streams.  A clip that -import cut also loses
    // its files: its segment files and its kept source.
    void RunDel();

    // -------------------------------------------------------------------
    // cpp/samp_vod/import.cpp
    //

    // Return the HLS directory that channel -chan's ingest reads, or an empty string when
    // no ingest of -chan runs on the X2 the tools find.
    tempstr GetChanDir();

    // Take the lock that keeps samp_vod's own writers of the channel whose HLS directory
    // is DIR apart, into LOCK, and return whether it was free.  An import holds it from
    // its checks to its clip, and a clear for its whole run, so two imports never number
    // their segments from one playlist end, and a clear never deletes the segments of an
    // import that waits for them to publish.  LOCK's scope releases it; an ffmpeg the
    // holder starts does not inherit it.
    bool LockChanDir(strptr dir, algo_lib::FLockfile &lock);

    // Return whether an encoder wrote the playlist of DIR in the last five seconds.  Two
    // ffmpeg writing one playlist overwrite each other's segments.
    bool EncoderBusyQ(strptr dir);

    // Wait up to seven seconds, in 100 ms sleeps, for the playlist of DIR, a channel's HLS
    // directory, to go quiet, and return whether it did.  An import's own ffmpeg writes
    // the playlist as it ends, so a following import or clear finds it written a second
    // ago with no encoder running.  An encoder that still runs writes it every two
    // seconds, which keeps it busy past the wait.
    bool WaitPlaylistQuiet(strptr dir);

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
    void RunImport();

    // Delete the files of the import that clip NAME was cut from, if NAME is an imported
    // clip: its segment files in the channel's HLS directory and its kept source.  Return
    // how many files were deleted.  The seg stream keeps the segments' records, so a clip
    // cut over them later finds no files.
    int DelImportFile(strptr name);

    // -------------------------------------------------------------------
    // cpp/samp_vod/ingest.cpp
    //

    // InlineRecur step, 250 ms, armed by the ingest's entry point and paced by its fdelay:
    // publish the segments the playlist gained since the last pass.  The ingest publishes
    // only while its checkpoint sequence is reading and the gateway is connected.  Before
    // the read begins its output has no write position, and the session's own resume
    // reaches the read phase without help from this step.  A publish made with the
    // gateway away takes no position and is lost.  The playlist read is the step's one
    // blocking call; the playlist is a small local file.
    //     (user-implemented function, prototype is in amc-generated header)
    // void ingest_scan_Step(); // dmmeta.fstep:samp_vod.FDb.ingest_scan

    // Run as the ingest userproc: declare the streams the checkpoint stands on, connect,
    // and let the main loop drive the playlist step and the checkpoint sequence until the
    // userproc is ended.  Does not return before then.
    void RunIngest();

    // -------------------------------------------------------------------
    // cpp/samp_vod/moderate.cpp
    //

    // Run as the moderation userproc: declare the input, the two outputs and the
    // checkpoint, connect, and let the main loop drive the checkpoint sequence until the
    // userproc is ended.  Does not return before then.
    void RunModerate();

    // -------------------------------------------------------------------
    // cpp/samp_vod/samp_vod.cpp
    //

    // Return the path of LEAF in this channel's directory, /public/vod/<chan>/LEAF.
    tempstr GetChanPath(strptr leaf);

    // Return the path of the cut entry that the userproc ROLE of this channel resumes
    // from, /cut/vod/<chan>/ROLE.
    tempstr GetCutPath(strptr role);

    // Return whether WORD can name a poll, one of its options or an imported clip: 1 to
    // 32 letters, digits, '_' or '-'.  The tally names each option's gauge
    // poll.<poll>.<option>, so a '.' could give two options one gauge.  The poll records,
    // the snapshot and the result keep 32 bytes of a name.  An import names its segment
    // files imp-<clip>.<n>.ts, so a '.' or wildcard in a clip's name could match another
    // clip's files when -del removes them.
    bool WordQ(strptr word);

    // Return why OPTIONS, the comma-separated options of a poll, cannot open it, or an
    // empty string when they can: 1 to 16 options, each a valid word, none listed twice.
    // -poll and the tally apply this one rule, so a poll that -poll accepts is one the
    // tally opens.  Viewers write chat/raw, so the count is checked before the pairwise
    // comparison, and a record listing thousands costs one pass.
    tempstr GetOptionRefusal(strptr options);

    // Read ADDR with x2read and return what it prints, one message per line.  An x2read
    // that fails throws, which ends the run with its message.
    tempstr ReadAddr(strptr addr);

    // Parse LINE, one row x2read printed, into BUF, and return the message it holds, or
    // NULL when LINE holds none.  A keyed record returns the message it carries, so a clip
    // read by key comes back as its SampVodClipMsg.
    ams::MsgHeader *ReadMsg(strptr line, algo::ByteAry &buf);

    // Publish MSG to STREAM with x2write and return whether it was written.  The message
    // goes as its ssim row with an x2msg payload, so it lands as the typed message.
    // x2write skips a row it cannot parse with x2write.ignore and still exits 0, so the
    // output is checked for that line too.
    bool WriteMsg(strptr stream, ams::MsgHeader &msg);

    // Run the mode the command line names.  A command line that names none reports
    // samp_vod.no_mode and exits 1.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:samp_vod

    // -------------------------------------------------------------------
    // cpp/samp_vod/sim.cpp
    //

    // Simulate viewers on channel -chan: play the script, one turn every -sim_ms, and open
    // the poll -poll names, sim when it names none, with options a and b where the script
    // says.  The poll stays open for every turn after its opening, and for -segs segments
    // when that is longer, so every vote lands inside it.  A failed write ends the run
    // with exit code 1.
    void RunSim();

    // -------------------------------------------------------------------
    // cpp/samp_vod/start.cpp
    //

    // Return what x2cli prints for SCRIPT, a script of queries, and set OK to whether
    // x2cli reached the X2 and answered every query.  A query for a missing row prints
    // nothing and still succeeds, so an empty answer alone cannot tell a missing row from
    // an X2 that is down.
    tempstr QueryX2Status(strptr script, bool &ok);

    // Return what x2cli prints for SCRIPT, a script of queries; empty when nothing
    // answers.
    tempstr QueryX2(strptr script);

    // Read the -dir and -chan of the ingest that OUT, what x2cli printed for the ingest's
    // -ssim query, lists into INGEST, and return whether OUT shows the ingest's command
    // line.  A listing carries the command line once the ingest runs.  GetProcVerb wrote
    // it with samp_vod_ToCmdline, which quotes a value for bash, so CmdlineToArgv undoes
    // that quoting and the generated field reader reads each value back as the setup
    // wrote it.  INGEST keeps its default for an option the command line leaves out.
    bool ReadIngestCmd(strptr out, command::samp_vod &ingest);

    // Make channel -chan run on the X2 the tools find, with the ingest reading DIR, and
    // return whether it does.  The streams, the seg index, session vod and the three
    // userprocs are created where missing and kept where present, so a second setup of
    // the same channel changes nothing.  An ingest that reads another directory is
    // refused, since its segment records name that directory's files.  It returns once
    // the three userprocs run.  The scripts log into INSTDIR, the instance's directory,
    // which also gets the vod/<chan> link x2ui serves the video through.  A real
    // directory standing at vod/<chan> that is not DIR is refused before anything is
    // created.
    bool SetupChannel(strptr dir, strptr instdir);

    // Stop the local X2 in the run directory, if one runs, whatever topology started it:
    // end session vod, which ends every userproc in it, then stop every supervisor.  A
    // supervisor this process runs as a child (-fg) is killed and waited for; a daemon is
    // found by a *.x2sup-0-0.pid file naming a live x2sup, signaled, and waited for up to
    // five seconds, and it removes its own pidfile.  A run directory that -start did not
    // make is refused untouched, exit 1.
    void RunStop();

    // Start the local X2 for -chan: stop any earlier instance, start an X2 of -topo in a
    // fresh run directory, and set the channel up in it with the ingest reading -dir.  A
    // run directory that -start did not make is refused untouched.  Exit 1, saying which
    // part failed, when one does; a failure after the supervisor started stops it again.
    void RunStart();

    // Return the directory of the X2 instance the tools find, as lib_x2cli finds it: the
    // one X2INITDIR names, else the one the tree's temp/x2dir points to.  It is the
    // directory x2ui serves /vod/ from.  Empty when no instance answers there, which is a
    // directory with no port var.
    tempstr GetInstDir();

    // Set channel -chan up on the X2 the tools find, which samp_vod did not start: its
    // streams, index, session and userprocs, with the ingest reading -dir, and the
    // vod/<chan> link in that instance's directory.  A repeat changes nothing.  Exit 1,
    // saying why, when -dir names no directory, no instance answers, or the channel's
    // ingest reads another directory.
    void RunSetup();

    // Clear channel -chan so its page reads as new, as far as X2 allows: stop the encoder
    // userproc, delete every clip and the channel's video files from its HLS directory,
    // leaving any other file there, and cancel every open poll.  It writes a
    // SampVodClearMsg to chat/raw, which the moderator forwards to chat/approved, so a
    // reader of the chat starts after it.  A stream only appends, so the chat, the segment
    // records and the poll results stay on their streams; the playlist stays too, so the
    // next encoder or import numbers its segments after the last one, as the ingest
    // requires.  Refused when no ingest of -chan runs, when an import holds the channel's
    // lock (the clear then holds it itself for its whole run), or when an encoder outside
    // the channel keeps writing its playlist.  Exit 1 on a refusal or a failed write.
    void RunClear();

    // End channel -chan's userprocs on the X2 the tools find by deleting session vod,
    // which ends every userproc in it.  The X2, the channel's streams and its clips stay,
    // so a later -setup resumes the userprocs from their checkpoints.  Exit 1, saying why,
    // when no X2 answers (samp_vod.no_x2, since an empty session query alone reads the same
    // as an X2 with nothing to end) or the X2 runs another channel.
    void RunDetach();

    // -------------------------------------------------------------------
    // cpp/samp_vod/tally.cpp
    //

    // Run as the tally userproc: declare its two inputs, its output and its checkpoint,
    // connect, and let the main loop drive the checkpoint sequence until the userproc is
    // ended.  Does not return before then.
    void RunTally();

    // Open the poll named by -poll with -options, closed by the segment -segs after the
    // newest one, by writing its SampVodPollOpenMsg to chat/raw.  With -cancel, write a
    // SampVodPollCancelMsg for the open poll of that name instead.  The moderator forwards
    // either to chat/approved, where the tally reads it.
    void RunPoll();
}
