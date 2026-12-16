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
// Target: lib_prot (lib) -- Library covering all protocols
// Exceptions: NO
// Header: include/lib_prot.h
//

#include "include/gen/lib_prot_gen.h"
#include "include/gen/lib_prot_gen.inl.h"
#include "include/gen/x2_gen.h"
#include "include/gen/x2_gen.inl.h"
#include "include/gen/tracker_gen.h"
#include "include/gen/tracker_gen.inl.h"

namespace x2 { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_prot/lib_prot.cpp
    //

    // Print ROW in Dewey form part[.stream[.lane]]: an absent axis prints as "x" and
    // absent trailing axes are omitted (e.g. "2.x.3" is lane 3 of partition 2, "x.7"
    // a partition-less stream; a null id prints as "x").
    //     (user-implemented function, prototype is in amc-generated header)
    // void StreamId_Print(x2::StreamId row, algo::cstring &str); // dmmeta.cfmt:x2.StreamId.String

    // Read ROW from Dewey form part[.stream[.lane]]: "x" and missing trailing axes
    // read as absent.  A present axis is decimal digits that fit strictly under its
    // all-ones absent value (widths 12/42/10).  At most three axes; empty input and a
    // trailing "." are rejected.
    // bool StreamId_ReadStrptrMaybe(x2::StreamId &row, strptr in); // dmmeta.cfmt:x2.StreamId.String

    // The key under which a cut member keeps its map on its own state stream: one KV
    // record, replaced whole on every commit.  The checkpointing client, the Kafka
    // gateway and the committer answering a map request all name it through this
    // function, so a mismatch cannot read as an empty map.
    algo::strptr CutMapKey();

    // The key under which a Kafka consumer group keeps its offset metadata beside its
    // map: one x2.OffsetMetaMsg per partition that carries a leader epoch or
    // metadata string.  The gateway writes it with the map and reads it back with it.
    algo::strptr OffsetMetaKey();

    // Return the key of the row PARENT carries, x2.SsimMsg.pkey: the tuple's type tag,
    // a colon, and its first attribute's value, the primary key of every ssim row, so
    // `x2db.path path:/sys/cmd ...` is keyed `x2db.path:/sys/cmd`.  An insert, a
    // replace and a del of one row reach one slot; the committer indexes the row, and
    // a gateway delivers it, under this key.  A tuple with no attribute gives an
    // empty key.  ignore:bigret -- amc declares a cppfunc getter to return its field's
    // type, and a key of any length is a cstring.
    //     (user-implemented function, prototype is in amc-generated header)
    // algo::cstring pkey_Get(x2::SsimMsg &parent);

    // Set up WRAP to reserve PREFIX bytes ahead of a message and return the allocator
    // to format that message through.  The message lands at the tail of one block
    // taken from ALLOC, and WRAP.msg names the block.  The caller then formats the
    // wrapper into the prefix and hands the block to ALLOC's end hook (KeyedMsgWrap
    // does both for an x2.KeyedMsg).  The end hook runs only after the wrapper is
    // written, so a message ALLOC could not place leaves no half-finished block.
    algo::Alloc GetWrapAlloc(lib_prot::Wrapalloc &wrap, const algo::Alloc &alloc, i32 prefix);

    // The allocator to format through the message an x2.KeyedMsg carrying KEY wraps:
    // GetWrapAlloc on WRAP and ALLOC with the wrapper's fixed part and KEY as the
    // prefix.  KeyedMsgWrap finishes the block.  A KEY too long for a frame makes a
    // prefix of -1, which the allocator refuses.
    algo::Alloc GetKeyedWrapAlloc(lib_prot::Wrapalloc &wrap, const algo::Alloc &alloc, algo::strptr key);

    // Write the x2.KeyedMsg wrapper carrying EXPIRES, FLAGS and KEY into the prefix
    // WRAP reserved ahead of BODY, the message formatted through
    // GetKeyedWrapAlloc(WRAP, .., KEY), and hand the finished block to the allocator
    // WRAP wraps.  Return the wrapper.  It is written after the body because its
    // length is known only once the body is formatted.
    x2::KeyedMsg *KeyedMsgWrap(lib_prot::Wrapalloc &wrap, algo::UnTime expires, x2::KeyedFlags flags, algo::strptr key, ams::MsgHeader &body);

    // Return the allocator to format through the message an x2.EventTimeMsg wraps:
    // GetWrapAlloc on WRAP and ALLOC with the wrapper's fixed part as the prefix.
    // ALLOC may itself be a wrap allocator, so a dated body nests under a key.
    // EventTimeMsgWrap finishes the block.
    algo::Alloc GetEventTimeWrapAlloc(lib_prot::Wrapalloc &wrap, const algo::Alloc &alloc);

    // Write the x2.EventTimeMsg wrapper carrying EVENT_TIME into the prefix WRAP
    // reserved ahead of BODY, the message formatted through
    // GetEventTimeWrapAlloc(WRAP, ..), and hand the finished block to the allocator
    // WRAP wraps.  Return the wrapper.
    x2::EventTimeMsg *EventTimeMsgWrap(lib_prot::Wrapalloc &wrap, algo::UnTime event_time, ams::MsgHeader &body);

    // Allocate from ALLOC the message a key-value write stores: an x2.KeyedMsg
    // carrying EXPIRES and FLAGS around an x2.RawMsg whose data is VALUE, indexed
    // under KEY.  A key query reads the same shape back.  Return NULL when ALLOC has
    // no room.
    x2::KeyedMsg *AllocKeyedRecord(const algo::Alloc &alloc, algo::UnTime expires, x2::KeyedFlags flags, algo::strptr key, algo::strptr value);

    // Whether every keyed message among RECORDS, the framed messages of one publish,
    // wraps at most one message, and RECORDS hold an x2.KafkaBatchMsg or an x2.KafkaMarkerMsg only
    // when BATCHOK.
    // A keyed message carries zero or one payload message
    // (zero for a tombstone or a key-query miss); its payload field is a Varlen
    // because amc admits no Opt behind a Varlen key, so this function checks the
    // bound.  Every reader takes the first message the key wraps, so a second one
    // would be stored and shown by no reader.  A Kafka consumer gets a stored batch
    // verbatim, and a batch's header and a marker say whose records are a transaction's and how it
    // ended, so only the Kafka broker, which validated the batch, stores one (BATCHOK).
    bool KeyedShapeOkQ(algo::memptr records, bool batchok);

    // True when RECORDS, the bytes of one publish, hold a time marker.  Only the
    // appender that sequences a stream can say that nothing earlier follows on it, so
    // a publisher may not send one.
    bool TimeMarkerQ(algo::memptr records);

    // -------------------------------------------------------------------
    // include/x2.inl.h
    //

    // Coordinate axis accessors: absent values, presence tests, and container
    // projections of x2.StreamId.  All-ones marks absence on every axis and
    // every position; each function is a few instructions.
    // The "absent" value of the partition axis: all ones (12 bits).  Zero
    // cannot serve -- partition 0 is valid -- so all-ones marks absence on
    // every axis and every position, matching SeqNone.
    inline u16 PartNone();

    // The "absent" value of the stream axis: all ones (42 bits).
    inline u64 StreamNone();

    // The "absent" value of the lane axis: all ones (10 bits).
    inline u16 LaneNone();

    // True when ID carries a partition axis.
    inline bool PartPresentQ(x2::StreamId id);

    // True when ID carries a stream axis.
    inline bool StreamPresentQ(x2::StreamId id);

    // True when ID carries a lane axis.
    inline bool LanePresentQ(x2::StreamId id);

    // True when ID names a partition container: the part axis alone is present.
    inline bool PartQ(x2::StreamId id);

    // True when ID names a lane container (P.x.L): the lane axis is present and
    // the stream axis is absent.  An ephemeral write handle carries both.
    inline bool LaneQ(x2::StreamId id);

    // The null id: every axis absent.  Zero cannot serve as null -- 0.0.0 is a
    // valid record coordinate (partition 0, stream 0, lane 0).
    inline x2::StreamId IdNone();

    // True when ID names something -- at least one axis is present.
    inline bool IdPresentQ(x2::StreamId id);

    // The "no position" sequence value: an axis whose position this value
    // occupies has not been assigned one (a claim's part/stream axes, a
    // laneless record's lane axis).  Zero cannot serve -- seq 0 is a valid
    // position -- so all-ones marks absence, the same convention the coordinate
    // axes use, matching ContainerSeq's no-match return.
    inline algo::SeqType SeqNone();

    // True when SEQ is an assigned position (not SeqNone).  A Txnmsg is
    // sequenced iff its part_seq is present; a claim carries only its lane
    // position.
    inline bool SeqPresentQ(algo::SeqType seq);

    // Return the partition container of ID: stream and lane axes absent.
    inline x2::StreamId PartOf(x2::StreamId id);

    // Return the stream container of ID: lane axis absent.  An id with no
    // stream axis reduces to its partition container.
    inline x2::StreamId StreamOf(x2::StreamId id);

    // Return the lane container of ID: stream axis absent.  An id with no
    // lane axis reduces to its partition container.
    inline x2::StreamId LaneOf(x2::StreamId id);

    // Return the container that sequences ID -- the record's log: its
    // partition when the partition axis is present, else the stream itself (a
    // stream outside any partition is its own log).
    inline x2::StreamId LogOf(x2::StreamId id);

    // The message KEYED wraps, or NULL when it wraps none.  A tombstone and a
    // key-query miss carry a key and no payload.
    inline ams::MsgHeader *GetKeyedPayload(x2::KeyedMsg &keyed);

    // The message HEADERS carries, or NULL when it carries none.
    inline ams::MsgHeader *GetHeadersPayload(x2::HeadersMsg &headers);

    // The number of messages KEYED wraps: zero for a tombstone or a key-query
    // miss, one for every keyed record a front end stores, and more only in a
    // publish the gateway refuses (KeyedShapeOkQ).
    inline i32 KeyedPayloadN(x2::KeyedMsg &keyed);

    // Return the x2.EventTimeMsg of the stored payload MSG, under its key when it
    // is keyed, or NULL when its publisher stated no event time.
    inline x2::EventTimeMsg *GetEventTimeMsg(ams::MsgHeader &msg);

    // Return the body of a stored payload MSG: the message under its KeyedMsg and
    // its EventTimeMsg, either of which may be absent, or NULL for a tombstone.
    // The key wraps outermost, since the store indexes it, and the event time
    // wraps the body it dates.
    inline ams::MsgHeader *GetStoredBody(ams::MsgHeader &msg);

    // Return the event time the publisher of the stored payload MSG set on it, or
    // DFLT when MSG carries none.  A message carries an event time only when its
    // publisher stated one.
    inline algo::UnTime GetEventTime(ams::MsgHeader &msg, algo::UnTime dflt);

    // The bits PERM grants and the bits it denies.  Tokens are read left to right,
    // so a letter's verdict is the sign of the last token naming it.
    inline void ParseAclPerm(algo::strptr perm, x2::Perm &grant, x2::Perm &deny);

    // TRUE when PERM is a perm ParseAclPerm reads whole: groups of the letters r, w and c,
    // each group after the first opened by + or -, the first one signed or not ("r",
    // "+rw-c").  Any other character, a sign with no letter after it, or an empty PERM
    // makes it false, so a value that holds a second principal:perm pair is no perm.
    inline bool AclPermQ(algo::strptr perm);

    // The permission one level down, given PREV at the parent level and the GRANT
    // and DENY that level declares.  A deny clears only a bit no grant at the same
    // level names, so accumulating root to leaf carries a grant to every path below.
    inline x2::Perm AclPermDescend(x2::Perm prev, x2::Perm grant, x2::Perm deny);

    // True when NAME, the basename of a stream, names a partition: "part-<N>", N a run of
    // digits.  A partition is storage, which the gateway opens to root alone, whatever its ACL.
    inline bool PartitionNameQ(algo::strptr name);

    // The letters of PERM in the order read, write, create.  A caller that must not
    // offer one of the verbs clears that bit first.
    inline algo::Smallstr20 AclPermStr(x2::Perm perm);
}

namespace tracker { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_prot/tracker.cpp
    //

    // Return the heading line that opens the notes section of a release description.
    algo::strptr GetNotesHeading();

    // Return the trimmed body of the notes section of DESCRIPTION, a GitLab release
    // description: the lines after the heading (see GetNotesHeading) up to the next
    // level-two heading outside a code fence, or the end.  Empty when DESCRIPTION
    // holds no such section, or an empty one.
    tempstr GetNotesSection(algo::strptr description);

    // Return DESCRIPTION, a GitLab release description, with the body of its notes
    // section replaced by BODY.  The text before the section and from the next
    // level-two heading outside a code fence on stays as it is.  A DESCRIPTION with no
    // notes section gets one at its end.
    tempstr SetNotesSection(algo::strptr description, algo::strptr body);

    // Read the marker of a notes section into MARK, off BODY, the body of the section
    // (see GetNotesSection).  Return true when BODY holds one: a line
    // `<!-- tracker.Notesmark ... -->`.  A section whose marker is gone holds the
    // notes themselves.
    // A marker that an older x2sdk wrote, such as `<!-- gitlab.Notesmark
    // state:pending ... -->`, stays on the server after the type was renamed.  Read
    // under the new name alone, -publish would take the bare comment for the notes.  So the reader takes both
    // names, and every new marker carries the new one.
    bool ReadNotesmark(algo::strptr body, tracker::Notesmark &mark);

    // Return the marker line of MARK, the row in an HTML comment, which a GitLab page
    // does not show.
    tempstr PrintNotesmark(tracker::Notesmark &mark);

    // Return NOTES with each repository-path link `](/<path>)` turned into
    // `](<BASE>/<path>)`; an empty BASE leaves NOTES as they are.  S3 keeps the
    // notes with paths in the published source.  A GitHub release links them into its
    // own repository at its tag, and the GitLab page into the x2 repository at the
    // release's commit; the same path serves both.
    tempstr GetLinkedNotes(algo::strptr notes, algo::strptr base);

    // Return NOTES with each address github.com/<FROM_REPO> turned into one of
    // TO_REPO, and each image address <FROM_GHCR>/<image> turned into
    // <TO_GHCR>/<image>.  S3 keeps one text, and a release also goes to the private
    // repository algox2/x2sdk-staging, whose readers can pull an image only from
    // their own namespace, so each page moves the addresses into its own repository.
    // An address is compared whole: ghcr.io/algox2/x2sdk-staging/x2sdk is no address
    // in ghcr.io/algox2.
    tempstr GetRepoNotes(algo::strptr notes, algo::strptr from_repo, algo::strptr to_repo, algo::strptr from_ghcr, algo::strptr to_ghcr);
}

namespace lib_prot { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_prot/protoset.cpp
    //

    // Replace OUT with the FileDescriptorSet of MSG and every message it reaches: one proto3 file
    // whose package is the longest prefix of MSG's name that names no stated message.  A message
    // nests in the message its name continues, which the write holds too.  A reached message of
    // another package is a named error, since the file holds one package.
    void PbmsgProtoset(lib_pb::FPbmsg &msg, algo::ByteAry &out);

    // State the messages of the FileDescriptorSet SET that MSGNAME, a full name such as
    // otlppb.Span, reaches, under SCOPE, each named <scope>:<full name>, and return MSGNAME's.
    // Every check runs before the first statement, so a refused set states nothing: a set the
    // decode refuses, a message defined twice, no MSGNAME, and a field FieldCheck refuses are each
    // a named error that names the message and the field.  A scope holds one set (FDb.protoscope):
    // the same bytes read again state only the messages not stated yet, and other bytes are a named error.
    lib_pb::FPbmsg &ProtosetPbmsg(algo::memptr set, algo::strptr scope, algo::strptr msgname);
}

#include "include/x2.inl.h"
