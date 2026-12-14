// Copyright (C) 2024-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2014-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/fbuf.cpp -- Byte buffer
//

#include "include/amc.h"

static bool ReadQ(amc::FFbuf &fbuf) {
    return fbufdir_Get(fbuf) == dmmeta_Fbufdir_fbufdir_in;
}

static bool DgrambufQ(amc::FFbuf &fbuf) {
    return fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Dgrambuf;
}

static bool BytebufQ(amc::FFbuf &fbuf) {
    return fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Bytebuf;
}

// True when FIELD, an fbuf, declares a reserve and its basepool is an Lpool, which hands out
// power-of-two blocks and keeps a freed one resident: Realloc then rounds a grown size up
// to the block, and FreeBlock gives a large block's pages to the system.  A malloc-backed
// buffer leaves both to malloc, which grows in place and returns a large chunk itself.
static bool LpoolBlockQ(amc::FField &field) {
    amc::FField *basepool = amc::GetBasepool(field);
    return field.c_fbuf->reserve > 0 && basepool && basepool->reftype == dmmeta_Reftype_reftype_Lpool;
}

static bool HasFdQ(amc::FFbuf &fbuf) {
    return fbuf.iotype != amc::dmmeta_fbufiotype_nofd;
}

// True when FBUF is a write buffer that shares one descriptor with a read buffer.  The read
// buffer then carries the descriptor and its epoll registration, and this buffer has no
// iohook of its own.
static bool PairedQ(amc::FFbuf &fbuf) {
    return ch_N(fbuf.pair) > 0;
}

// The field whose iohook holds FIELD's descriptor: the read buffer for a paired write
// buffer, the buffer itself otherwise.
static amc::FField &IohookField(amc::FField &field) {
    amc::FFbuf &fbuf = *field.c_fbuf;
    return PairedQ(fbuf) && fbuf.p_pair ? *fbuf.p_pair : field;
}

// The write buffer's field when FIELD is the read half of a pair; NULL otherwise.  The
// pairing is declared on the write buffer, so read the reverse direction off the ctype's
// field list and not from a back-reference: an empty pair is the common case, and an xref
// keyed on it would collide across every fbuf that leaves it unset.
static amc::FField *PairWritefld(amc::FField &field) {
    amc::FField *ret = NULL;
    ind_beg(amc::ctype_c_field_curs,other,*field.p_ctype) {
        if (other.c_fbuf && PairedQ(*other.c_fbuf) && other.c_fbuf->p_pair == &field) {
            ret = &other;
        }
    }ind_end;
    return ret;
}

// Bind $iohook to the member holding this buffer's descriptor, so a body that reads or writes
// the fd names one thing whether the buffer owns its registration or borrows its pair's.
static void SetIohook(amc::FField &field) {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    Set(R, "$iohook", tempstr()<<name_Get(IohookField(field))<<"_iohook");
}

// Test whether CTYPE has an operator == that generated code can call.  A builtin carries the
// native operator; a ccmp with genop:Y has one emitted from the ctype's fields; a ccmp with
// extrn:Y declares a hand-written comparison.  A ctype with none of the three has no ==, and
// code comparing two of its values does not compile.  A ccmp that is neither extrn nor genop
// is not enough, because order:Y alone emits Cmp, Lt and Eq and no operator.  These are the
// three sources that the minmax check reads for operator <.
static bool EqOpQ(amc::FCtype &ctype) {
    return ctype.c_bltin!=NULL || (ctype.c_ccmp!=NULL && (ctype.c_ccmp->extrn || ctype.c_ccmp->genop));
}

// -----------------------------------------------------------------------------

// Check the element type of every Bytebuf and Linebuf: one byte wide, and for a Linebuf
// comparable with ==.
// A Linebuf or Bytebuf measures its message in bytes, and its element type is the unit the
// message is handed back in.  A Bytebuf of u32 keeps a 12-byte message as msglen 12 and
// returns 12 elements, 48 bytes, 36 of them past the data.  Only a one-byte element makes
// the two units the same.  A Msgbuf carries its length in the header and has any element type.
// Run after gen_compute_size: only a bltin or extern ctype carries a declared csize, and a
// generated ctype's width comes from the emitted struct body.  An element of unknown width
// is rejected under its own reason.
// A Linebuf finds the end of its message by comparing each element with the delimiter, so
// its ScanMsg reads `hdr[msglen] == <dflt>`.  Emit the comparison only for the reading
// direction and only when the scanner is amc's own (an ffunc ScanMsg with extrn:Y is the user's).
void amc::gen_check_fbuf() {
    ind_beg(amc::_db_field_curs, field, amc::_db) if (field.c_fbuf) {
        amc::FFbuf &fbuf = *field.c_fbuf;
        bool bytelen = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Bytebuf
            || fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Linebuf;
        i64 nbyte = amc::Ctype_Nbit(*field.p_arg) / 8;
        amc::FFfunc *scanff = amc::FindFfunc(field, "ScanMsg");
        bool eqscan = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Linebuf
            && ReadQ(fbuf)
            && (scanff == NULL || !scanff->extrn);
        tempstr reason;
        if (bytelen && nbyte != 1) {
            reason << (nbyte == 0
                       ? "the element type's width is not known in this run, so it cannot be shown to be one byte"
                       : "Bytebuf/Linebuf count length in bytes; the element type must be one byte wide");
        } else if (eqscan && !EqOpQ(*field.p_arg)) {
            reason << "Linebuf scans for the delimiter with ==; the element type needs an equality operator:"
                   << " a builtin type, or a ccmp with genop:Y or extrn:Y";
        }
        if (ch_N(reason) > 0) {
            prerr("amc.fbuf_elem"
                  <<Keyval("fbuf",fbuf.field)
                  <<Keyval("fbuftype",fbuf.fbuftype)
                  <<Keyval("arg",field.arg)
                  <<Keyval("nbyte",nbyte)
                  <<Keyval("comment",reason));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}

// Generate the buffer's members and the functions that its direction and buffer type call;
// txt/exe/amc/fbuf.md documents the reftype.
void amc::tclass_Fbuf() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FNs &ns = *amc::_db.genctx.p_field->p_ctype->p_ns;
    (void)ns;
    vrfy(field.c_fbuf, tempstr()<<"fbuf record required for field "<<field.field);
    amc::FFbuf &fbuf = *field.c_fbuf;

    Set(R, "$dflt", field.dflt.value);
    Set(R, "$ns", ns.ns);
    Set(R, "$fbufreserve", tempstr()<<fbuf.reserve);
    Set(R, "$fbufceiling", tempstr()<<fbuf.ceiling);

    // A ceiling bounds a write buffer's backlog, so a read buffer has none.  The close at the
    // ceiling must wake a step (the eof or ready condition), or a dead peer's record stays.
    amc::FFcond *ceileof = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_eof);
    amc::FFcond *ceilready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);
    bool ceilarmed = ceileof || (ceilready && HasFdQ(fbuf));
    tempstr ceilerr;
    if (fbuf.ceiling == 0) {
    } else if (ReadQ(fbuf)) {
        ceilerr << "a ceiling belongs on a write buffer";
    } else if (fbuf.ceiling < fbuf.reserve) {
        ceilerr << "a ceiling is at least the reserve";
    } else if (fbuf.ceiling > u32(INT32_MAX)) {
        ceilerr << "a ceiling is at most INT32_MAX, since an i32 addresses the buffer";
    } else if (!ceilarmed) {
        ceilerr << "the close at the ceiling arms nothing: give the buffer an eof condition, or a ready condition and a descriptor";
    }
    if (ch_N(ceilerr)) {
        prerr("amc.fbuf_ceiling"
              <<Keyval("fbuf",fbuf.field)
              <<Keyval("reserve",fbuf.reserve)
              <<Keyval("ceiling",fbuf.ceiling)
              <<Keyval("comment",ceilerr));
        algo_lib::_db.exit_code++;
    }

    amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);
    amc::FFcond *space = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_space);

    // space reports that a congested buffer has drained, the producer's wake, and only an out
    // buffer has a producer to wake.  On an in buffer the app is the consumer, and its wake is
    // ready.
    if (space && ReadQ(fbuf)) {
        prerr("amc.fbuf_space_in"
              <<Keyval("fbuf",fbuf.field)
              <<Keyval("comment","space is the producer-side wake of an out buffer; an in buffer has no producer"));
        algo_lib::_db.exit_code++;
    }

    // The ready condition doubles as the file descriptor's readiness callback, which the kernel
    // hands the buffer's parent row alone.
    if (ready && HasFdQ(fbuf) && amc::FcondNocallbackQ(*ready)) {
        prerr("amc.fbuf_ready_via"
              <<Keyval("fbuf",fbuf.field)
              <<Keyval("via",ready->via)
              <<Keyval("comment","ready is installed as the fd readiness callback, which passes the parent row; via has no way through"));
        algo_lib::_db.exit_code++;
    }

    // A pair is declared on the write buffer, and exactly one of the two carries the epoll
    // registration.  A reversal arms no descriptor and stalls the connection, so check it here.
    if (PairedQ(fbuf)) {
        amc::FFbuf *pair = fbuf.p_pair ? fbuf.p_pair->c_fbuf : NULL;
        tempstr err;
        if (!fbuf.p_pair) {
            err << "pair names no known field";
        } else if (ReadQ(fbuf)) {
            err << "pair belongs on the write buffer; the read buffer is the one it names";
        } else if (!pair) {
            err << "pair names a field that is not an fbuf";
        } else if (fbuf.p_pair->p_ctype != field.p_ctype) {
            err << "pair names a field of another ctype; the two buffers share one record";
        } else if (!ReadQ(*pair)) {
            err << "pair must name a read buffer";
        } else if (!HasFdQ(fbuf) || !HasFdQ(*pair)) {
            err << "both buffers of a pair need a descriptor (iotype other than nofd)";
        } else if (fbuf.iotype != pair->iotype) {
            err << "both buffers of a pair must have the same iotype";
        }
        if (ch_N(err)) {
            prerr("amc.fbuf_pair"
                  <<Keyval("fbuf",fbuf.field)
                  <<Keyval("pair",fbuf.pair)
                  <<Keyval("comment",err));
            algo_lib::_db.exit_code++;
        }
    }

    // A Msgbuf and a Dgrambuf both frame by a length field and hand the message back as a
    // pointer into the buffer.  They differ in whether bytes carry across a refill, which only
    // Refill and ScanMsg care about.
    bool inmsgbuf = (fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Msgbuf || DgrambufQ(fbuf)) && ReadQ(fbuf);
    bool linebuf = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Linebuf;

    // a length-framed buffer must have lenfld
    vrfy(!inmsgbuf || field.p_arg->c_lenfld, tempstr()<<"Msgbuf/Dgrambuf requires a type with lenfld. field: "<<field.field);
    vrfy(!linebuf || ch_N(field.dflt.value) > 0, "Linebuf requires dflt (end of line value)");

    // The element type's width is checked in gen_check_fbuf, which runs after struct sizes are
    // computed.

    Set(R, "$Rettype", (inmsgbuf ? "$Cpptype*" : "algo::aryptr<$Cpptype>"));

    // how to force the elems to go to the end of of the struct?
    InsVar(R, field.p_ctype    , "u8*", "$name_elems", "NULL", "pointer to elements of indirect array");
    InsVar(R, field.p_ctype    , "u32", "$name_max", "0", "current length of allocated array");
    InsVar(R, field.p_ctype    , "i32", "$name_start", "", "beginning of valid bytes (in bytes)");
    InsVar(R, field.p_ctype    , "i32", "$name_end", "", "end of valid bytes (in bytes)");
    InsVar(R, field.p_ctype    , "i32", "$name_msglen", "", "current message length");
    InsVar(R, field.p_ctype    , "algo::Errcode", "$name_err", "", "system error code");
    if (HasFdQ(fbuf) && field.c_fbuf->iotype == dmmeta_fbufiotype_openssl) {
        InsVar(R, field.p_ctype, "SSL*", "$name_ssl", "", "TLS connection");
    }
    // A paired write buffer declares no iohook: the descriptor and its single registration live
    // on the read buffer it names.
    if (HasFdQ(fbuf) && !PairedQ(fbuf)) {
        InsVar(R, field.p_ctype, "algo_lib::FIohook", "$name_iohook", "", "edge-triggered hook for the buffer");
    }
    if (ReadQ(fbuf) == false && HasFdQ(fbuf)) {
        InsVar(R, field.p_ctype, "u64", "$name_n_eagain", "", "eagain counter");
    }
    if (field.do_trace) {
        if (ReadQ(fbuf)) {
            InsVar(R, field.p_ctype, "u64", "$name_n_read_byte", "", "read bytes");
            InsVar(R, field.p_ctype, "u64", "$name_n_read_msg", "", "read messages");
        } else {
            InsVar(R, field.p_ctype, "u64", "$name_n_write_byte", "", "written bytes");
            InsVar(R, field.p_ctype, "u64", "$name_n_write_msg", "", "written messages");
        }
    }
    InsVar(R, field.p_ctype    , "bool", "$name_eof", "", "no more data will be written to buffer; a write buffer at eof refuses every write");
    InsVar(R, field.p_ctype    , "bool", "$name_msgvalid", "", "current message is valid");
    InsVar(R, field.p_ctype    , "bool", "$name_epoll_enable", "", "use epoll?");
    if (ReadQ(fbuf) == false && HasFdQ(fbuf)) {
        InsVar(R, field.p_ctype, "bool", "$name_zerocopy", "", "support zero-copy optimization");
    }
    if (space) {
        InsVar(R, field.p_ctype, "bool", "$name_congested", "", "buffer reached the high-water mark; the drain past the low-water mark wakes the producer");
    }

    if (ready) {
        Set(R, "$ready", name_Get(*ready->p_ins));
    }

    amc::FCtype &arg = *field.p_arg;
    if (inmsgbuf) {
        Set(R, "$lenfld", name_Get(*arg.c_lenfld->p_field));
        Set(R, "$lenval", LengthExpr(arg, "(*hdr)"));
    }
}

// -----------------------------------------------------------------------------

// Generate $name_BeginRead: attach a file descriptor to the read buffer and arm its
// edge-triggered epoll readiness hook.
void amc::tfunc_Fbuf_BeginRead() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    SetIohook(field);

    amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);

    // Attach a read buffer named by a pair with $name_BeginReadWrite, which arms the one
    // registration for both directions, because a read-only attach on the same descriptor would
    // leave the write side dark.
    if (ReadQ(fbuf) && HasFdQ(fbuf) && !PairWritefld(field)) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Attach file descriptor and begin reading using edge-triggered epoll.");
        Ins(&R, func.comment, "File descriptor becomes owned by $Partype.$name via FIohook field.");
        if (ready) {
            Ins(&R, func.comment, "Whenever the file descriptor becomes readable, insert $parname into $ready.");
        }
        Ins(&R, func.proto, "$name_BeginRead($Parent, algo::Fildes fd)",false);
        Ins(&R, func.ret  , "void",false);
        Ins(&R, func.body, "$parname.$iohook.fildes = fd;");
        if (ready) {
            Set(R, "$condfunc", amc::FcondInsFunc(*ready));
            Ins(&R, func.body, "callback_Set1($parname.$iohook, $parname, $condfunc);");
            Ins(&R, func.body, "IOEvtFlags flags;");
            Ins(&R, func.body, "read_Set(flags, true);");
            Ins(&R, func.body, "if ($parname.$name_epoll_enable) {");
            Ins(&R, func.body, "    algo_lib::IohookAdd($parname.$iohook, flags);");
            Ins(&R, func.body, "} else {");
            Ins(&R, func.body, "    $condfunc($pararg);");
            Ins(&R, func.body, "}");
        }
    }
}

// Generate $name_BindMsg for a read fbuf whose ScanMsg is hand-written (ffunc ScanMsg with
// extrn:Y).  A hand scanner takes the length of the message at the read cursor from the peer:
// a frame header or a parser.  BindMsg is the one place a hand scanner reports a message,
// and badline hand_msgvalid refuses a hand write of the msgvalid flag, so every length a
// peer names is bounded here before GetMsg returns it or SkipMsg advances by it.
// A length below MINLEN ends the buffer with EBADMSG: a frame shorter than its header would
// skip less than itself, and 0 would read the same frame forever.  A length the bytes held
// cover is the message; a longer one waits, since the scanner may grow the buffer toward it
// (a gateway grows it with the bytes that arrive), and Refill ends a full buffer that holds no
// message with E2BIG.
// A scanner that holds a message of no bytes as its own state passes MINLEN 0.
void amc::tfunc_Fbuf_BindMsg() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    amc::FFfunc *scanff = amc::FindFfunc(field, "ScanMsg", true);
    if (ReadQ(fbuf) && scanff && scanff->extrn) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Report MSGLEN, the length a hand scanner read for the message at the read cursor.");
        Ins(&R, func.comment, "A length below MINLEN ends the buffer with EBADMSG; a length the bytes held cover");
        Ins(&R, func.comment, "is the current message; a longer one waits for bytes.");
        Ins(&R, func.ret  , "void",false);
        Ins(&R, func.proto, "$name_BindMsg($Parent, i64 msglen, i64 minlen)",false);
        Ins(&R, func.body, "bool shortframe = msglen < minlen;");
        Ins(&R, func.body, "bool found = !shortframe && msglen <= $name_N($pararg);");
        Ins(&R, func.body, "if (shortframe) {");
        Ins(&R, func.body, "    $parname.$name_eof = true;");
        Ins(&R, func.body, "    $parname.$name_err = algo::FromErrno(EBADMSG);");
        Ins(&R, func.body, "}");
        Ins(&R, func.body, "$parname.$name_msglen = found ? i32(msglen) : 0;");
        Ins(&R, func.body, "$parname.$name_msgvalid = found;");
    }
}

void amc::tfunc_Fbuf_GetMsg() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    bool msgbuf = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Msgbuf || DgrambufQ(fbuf);
    bool linebuf = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Linebuf;
    bool bytebuf = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Bytebuf;
    bool custom_scan = amc::FindFfunc(field, "ScanMsg") != NULL;

    if (ReadQ(fbuf)) {
        amc::FFunc& getmsg = amc::CreateCurFunc();
        Ins(&R, getmsg.comment, "Look for valid message at current position in the buffer.");
        Ins(&R, getmsg.comment, "If message is already there, return a pointer to it. Do not skip message (call SkipMsg to do that).");
        Ins(&R, getmsg.comment, "If there is no message, read once from underlying file descriptor and try again.");
        if (DgrambufQ(fbuf)) {
            Ins(&R, getmsg.comment, "One refill is one datagram: messages already in the buffer are returned");
            Ins(&R, getmsg.comment, "one at a time, and only an exhausted buffer reads the next datagram.");
            Ins(&R, getmsg.comment, "Bytes the datagram could not frame are dropped with it, never carried.");
        }
        if (linebuf) {
            Ins(&R, getmsg.comment, "The message is found by looking for delimiter $dflt.");
            Ins(&R, getmsg.comment, "The return value is an aryptr. If ret.elems is non-NULL, the message is valid (possibly empty).");
            Ins(&R, getmsg.comment, "If ret.elems is NULL, no message can be extracted from buffer.");
            Ins(&R, getmsg.comment, "The returned aryptr excludes the trailing delimiter.");
            Ins(&R, getmsg.comment, "SkipMsg will skip both the line and the delimiter.");
            Ins(&R, getmsg.comment, "A partial line at the end of input is NOT returned.");
        } else if (bytebuf) {
            if (custom_scan) {
                Ins(&R, getmsg.comment, "The message boundary is determined by a custom ScanMsg function implemented by user");
            } else {
                Ins(&R, getmsg.comment, "The message is any number of bytes > 0");
            }
        } else if (msgbuf) {
            Ins(&R, getmsg.comment, "The message is length-delimited based on field $lenfld field");
        }
        Ins(&R, getmsg.comment, "");
        Ins(&R, getmsg.ret  , "$Rettype",false);
        Ins(&R, getmsg.proto, "$name_GetMsg($Parent)",false);
        Ins(&R, getmsg.body,    "$Rettype ret;");
        Ins(&R, getmsg.body,    "if (!$parname.$name_msgvalid) {");
        Ins(&R, getmsg.body,    "    $name_ScanMsg($pararg);");
        if (HasFdQ(fbuf)) {
            Ins(&R, getmsg.body, "    if (!$parname.$name_msgvalid) {");
            Ins(&R, getmsg.body, "        bool readable = $name_Refill($pararg);");
            Ins(&R, getmsg.body, "        if (readable) {");
            Ins(&R, getmsg.body, "            $name_ScanMsg($pararg);");
            Ins(&R, getmsg.body, "        }");
            Ins(&R, getmsg.body, "    }");
        }
        Ins(&R, getmsg.body,     "}");
        Ins(&R, getmsg.body,     "$Cpptype *hdr = ($Cpptype*)($parname.$name_elems + $parname.$name_start);");
        if (linebuf || bytebuf) {
            Ins(&R, getmsg.body, "if ($parname.$name_msgvalid) {");
            Ins(&R, getmsg.body, "    ret.elems = hdr;");
            Ins(&R, getmsg.body, "    ret.n_elems = $parname.$name_msglen;");
            Ins(&R, getmsg.body, "}");
        } else if (msgbuf) {
            Ins(&R, getmsg.body, "ret = $parname.$name_msgvalid ? hdr : NULL;");
        }
        if (amc::FFcond *eof = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_eof)) {
            Ins(&R, getmsg.body, "if (!$parname.$name_msgvalid && $parname.$name_eof) { // all messages processed");
            amc::AddFcondOp(getmsg.body, *eof, "Insert");
            Ins(&R, getmsg.body, "}");
        }
        Ins(&R, getmsg.body, "return ret;");
    }
}

void amc::tfunc_Fbuf_Init() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;

    amc::FFunc& init = amc::CreateCurFunc();
    init.inl = false;
    Ins(&R, init.body    , "$parname.$name_elems = NULL; // $name: initialize");
    Ins(&R, init.body    , "$parname.$name_max = 0; // $name: initialize");
    Ins(&R, init.body    , "$parname.$name_end = 0; // $name: initialize");
    Ins(&R, init.body    , "$parname.$name_start = 0; // $name: initialize");
    Ins(&R, init.body    , "$parname.$name_eof = false; // $name: initialize");
    if (ReadQ(fbuf) == false && HasFdQ(fbuf)) {
        Ins(&R, init.body, "$parname.$name_zerocopy = false; // $name: initialize");
        Ins(&R, init.body, "$parname.$name_n_eagain = 0; // $name: initialize");
    }
    Ins(&R, init.body, "$parname.$name_msgvalid = false; // $name: initialize");
    Ins(&R, init.body, "$parname.$name_msglen = 0; // $name: initialize");
    Ins(&R, init.body, "$parname.$name_epoll_enable = true; // $name: initialize");
    if (HasFdQ(fbuf) && field.c_fbuf->iotype == dmmeta_fbufiotype_openssl) {
        Ins(&R, init.body, "$parname.$name_ssl = NULL; // $name: initialize");
    }
    // initialize buffer
    Ins(&R, init.body, "$name_Realloc($pararg, $fbufreserve);");

    if (field.do_trace) {
        if (ReadQ(fbuf)) {
            Ins(&R, init.body, "$parname.$name_n_read_byte = 0; // $name: initialize");
            Ins(&R, init.body, "$parname.$name_n_read_msg = 0; // $name: initialize");
        } else {
            Ins(&R, init.body, "$parname.$name_n_write_byte = 0; // $name: initialize");
            Ins(&R, init.body, "$parname.$name_n_write_msg = 0; // $name: initialize");
        }
    }
}

void amc::tfunc_Fbuf_Max() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& maxitems = amc::CreateCurFunc();
    Ins(&R, maxitems.ret  , "i32", false);
    Ins(&R, maxitems.proto, "$name_Max($Parent)", false);
    Ins(&R, maxitems.body, "return $parname.$name_max;");
}

// Generate $name_Ceiling for a buffer that declares one: the backlog at which a reserve
// write closes the buffer.  The ceiling belongs to the field, but the function takes the
// parent as Max does, because two ctypes of one namespace may each hold a buffer of the same
// name, and the parent's type tells their functions apart.
void amc::tfunc_Fbuf_Ceiling() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFbuf &fbuf = *amc::_db.genctx.p_field->c_fbuf;
    if (fbuf.ceiling != 0) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.ret  , "i32", false);
        Ins(&R, func.proto, "$name_Ceiling($Parent)", false);
        Ins(&R, func.body , "(void)$parname;");
        Ins(&R, func.body , "return $fbufceiling;");
    }
}

void amc::tfunc_Fbuf_N() {
    algo_lib::Replscope &R = amc::_db.genctx.R;

    amc::FFunc& navail = amc::CreateCurFunc();
    Ins(&R, navail.ret  , "i32",false);
    Ins(&R, navail.proto, "$name_N($Parent)",false);
    Ins(&R, navail.body, "return $parname.$name_end - $parname.$name_start;");
}

// Generate $name_Refill: read available bytes from the file descriptor into the read buffer.
void amc::tfunc_Fbuf_Refill() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    SetIohook(field);
    if (ReadQ(fbuf) && HasFdQ(fbuf)) {
        amc::FFunc& refill = amc::CreateCurFunc();
        Ins(&R, refill.ret  , "bool",false);
        Ins(&R, refill.proto, "$name_Refill($Parent)",false);
        if (DgrambufQ(fbuf)) {
            Ins(&R, refill.comment, "Read one datagram, replacing whatever the buffer held.");
            Ins(&R, refill.comment, "");
            Ins(&R, refill.comment, "A datagram is a message boundary, so nothing carries across a refill:");
            Ins(&R, refill.comment, "the bytes a previous datagram could not frame belong to that datagram");
            Ins(&R, refill.comment, "and are dropped with it.  That is what makes the buffer immune to a");
            Ins(&R, refill.comment, "length field it cannot satisfy -- there is no partial message to strand");
            Ins(&R, refill.comment, "at the buffer's start, so the next read always begins cleanly -- and it");
            Ins(&R, refill.comment, "is why there is no shift, no growth, and no end of input.");
            Ins(&R, refill.comment, "Return TRUE while the socket may hold another datagram.");
            Ins(&R, refill.body   , "bool readable = ValidQ($parname.$iohook.fildes);");
            Ins(&R, refill.body   , "if (readable) {");
            Ins(&R, refill.body   , "    $parname.$name_start = 0;");
            Ins(&R, refill.body   , "    $parname.$name_end = 0;");
            Ins(&R, refill.body   , "    $parname.$name_msgvalid = false;");
            Ins(&R, refill.body   , "    ssize_t ret = read($parname.$iohook.fildes.value, $parname.$name_elems, $name_Max($pararg));");
            Ins(&R, refill.body   , "    readable    = !(ret < 0 && errno == EAGAIN);");
            Ins(&R, refill.body   , "    // A datagram socket never ends, so a zero-length read is one empty");
            Ins(&R, refill.body   , "    // datagram rather than eof; only a refusal by the socket is recorded.");
            Ins(&R, refill.body   , "    if (ret < 0 && errno != EAGAIN) {");
            Ins(&R, refill.body   , "        $parname.$name_err = algo::FromErrno(errno); // fetch errno");
            Ins(&R, refill.body   , "    }");
            Ins(&R, refill.body   , "    $parname.$name_end = i32_Max(i32(ret),0);");
            Ins(&R, refill.body   , "}");
        } else {
            Ins(&R, refill.body    , "bool readable = ValidQ($parname.$iohook.fildes);");
            Ins(&R, refill.body    , "if (readable) {");
            Ins(&R, refill.body    , "    int fd     = $parname.$iohook.fildes.value;");
            Ins(&R, refill.body    , "    i32 max    = $name_Max($pararg);");
            Ins(&R, refill.body    , "    i32 end    = $parname.$name_end;");
            Ins(&R, refill.body    , "    i32 nbytes = end - $parname.$name_start; // # bytes currently in buffer");
            Ins(&R, refill.body    , "    i32 nfree  = max - end; // bytes available at the end of buffer");
            Ins(&R, refill.body    , "    if (nbytes == 0 || nfree == 0) { // make more room for reading (or take advantage of free shift)");
            Ins(&R, refill.body    , "        $name_Shift($pararg);");
            Ins(&R, refill.body    , "        end = $parname.$name_end;");
            Ins(&R, refill.body    , "        nfree = max - end;");
            Ins(&R, refill.body    , "    }");
            Ins(&R, refill.body    , "    if (nfree == 0) {");
            Ins(&R, refill.body    , "        // The buffer is full and holds no complete message, so the framing");
            Ins(&R, refill.body    , "        // asked for one larger than the buffer can ever hold and the connection");
            Ins(&R, refill.body    , "        // cannot make progress.  A read into zero room returns zero without eof,");
            Ins(&R, refill.body    , "        // which would pin the connection on the read list and spin the loop, so");
            Ins(&R, refill.body    , "        // it is retired here instead.");
            Ins(&R, refill.body    , "        $parname.$name_eof = true;");
            Ins(&R, refill.body    , "        $parname.$name_err = algo::FromErrno(E2BIG);");
            Ins(&R, refill.body    , "        readable = false;");
            if (fbuf.iotype == dmmeta_fbufiotype_openssl) {
                Ins(&R, refill.body, "    } else if ($parname.$name_ssl) {");
                // SSL_get_error reads the thread's whole error queue, so an entry left by another
                // connection would read as this read's own failure.
                Ins(&R, refill.body, "        ERR_clear_error();");
                Ins(&R, refill.body, "        int ret = SSL_read($parname.$name_ssl,$parname.$name_elems + end, nfree);");
                Ins(&R, refill.body, "        int err = SSL_get_error($parname.$name_ssl,ret);");
                Ins(&R, refill.body, "        bool fdretry = err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE;");
                Ins(&R, refill.body, "        bool sslretry = fdretry || err == SSL_ERROR_WANT_CONNECT || err == SSL_ERROR_WANT_ACCEPT || err == SSL_ERROR_WANT_X509_LOOKUP;");
                Ins(&R, refill.body, "        bool zero = err == SSL_ERROR_ZERO_RETURN;");
                Ins(&R, refill.body, "        readable = !fdretry;");
                Ins(&R, refill.body, "        bool error = err && !sslretry;");
                Ins(&R, refill.body, "        bool eof = error || zero;");
                Ins(&R, refill.body, "        $parname.$name_end += i32_Max(ret,0); // new end of bytes");
                Ins(&R, refill.body, "        if (error) {");
                Ins(&R, refill.body, "            $parname.$name_err = algo::MakeErrcode(algo_Errns_ssl, err);");
                Ins(&R, refill.body, "        }");
                Ins(&R, refill.body, "        $parname.$name_eof |= eof;");
                Ins(&R, refill.body, "    } else {");
            } else {
                Ins(&R, refill.body, "    } else {");
            }
            {
                Ins(&R, refill.body, "        ssize_t ret         = read(fd, $parname.$name_elems + end, nfree);");
                Ins(&R, refill.body, "        readable            = !(ret < 0 && errno == EAGAIN);");
                Ins(&R, refill.body, "        bool error          = ret < 0 && errno != EAGAIN; // detect permanent error on this fd");
                Ins(&R, refill.body, "        bool eof            = error || ret == 0;");
                Ins(&R, refill.body, "        $parname.$name_end += i32_Max(ret,0); // new end of bytes");
                Ins(&R, refill.body, "        if (error) {");
                Ins(&R, refill.body, "            $parname.$name_err = algo::FromErrno(errno); // fetch errno");
                Ins(&R, refill.body, "        }");
                Ins(&R, refill.body, "        $parname.$name_eof |= eof;");
            }
            Ins(&R, refill.body    , "    }");
            Ins(&R, refill.body    , "}");
        }
        amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);
        if (ready && ready->rem) {
            Ins(&R, refill.body    , "if (!readable && $parname.$name_epoll_enable) {");
            amc::AddFcondOp(refill.body, *ready, "Remove");
            Ins(&R, refill.body    , "}");
        }
        Ins(&R, refill.body    , "return readable;");
    }
}

// Emit into BODY, inside a test that the empty buffer grew past its reserve, the return
// to the reserve: the buffer is empty, so a fresh block replaces it and no byte moves.
// RemoveAll of a write buffer and Trim of a read buffer emit it.
static void InsReturnToReserve(algo::cstring &body) {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    Ins(&R, body, "    // the buffer is empty, so a fresh block replaces it with no copy");
    Ins(&R, body, "    $name_FreeBlock($pararg);");
    Ins(&R, body, "    $parname.$name_elems = NULL;");
    Ins(&R, body, "    $parname.$name_max = 0;");
    Ins(&R, body, "    $name_Realloc($pararg, $fbufreserve);");
}

void amc::tfunc_Fbuf_RemoveAll() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    amc::FFunc& removeall = amc::CreateCurFunc();
    Ins(&R, removeall.comment, "Discard contents of the buffer.");
    if (!ReadQ(fbuf) && fbuf.reserve > 0) {
        Ins(&R, removeall.comment, "A write buffer that grew past its reserve returns to it, so one burst does not");
        Ins(&R, removeall.comment, "cost the record its peak allocation for the rest of its life.");
    }
    Ins(&R, removeall.ret      , "void",false);
    Ins(&R, removeall.proto    , "$name_RemoveAll($Parent)",false);
    Ins(&R, removeall.body     , "$parname.$name_start    = 0;");
    Ins(&R, removeall.body     , "$parname.$name_end      = 0;");
    Ins(&R, removeall.body     , "$parname.$name_msgvalid = false;");
    if (!ReadQ(fbuf) && fbuf.reserve > 0) {
        Ins(&R, removeall.body , "if ($parname.$name_max > $fbufreserve) {");
        InsReturnToReserve(removeall.body);
        Ins(&R, removeall.body , "}");
    }
    if (amc::FFcond *space = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_space)) {
        Ins(&R, removeall.body , "// the buffer is now empty, so a congested producer can proceed");
        Ins(&R, removeall.body , "if ($parname.$name_congested) {");
        Ins(&R, removeall.body , "    $parname.$name_congested = false;");
        amc::AddFcondOp(removeall.body, *space, "Insert");
        Ins(&R, removeall.body , "}");
    }
}

void amc::tfunc_Fbuf_ScanMsg() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    bool dgrambuf = DgrambufQ(fbuf);
    bool msgbuf = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Msgbuf;
    bool linebuf = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Linebuf;
    bool bytebuf = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Bytebuf;

    if (ReadQ(fbuf)) {
        amc::FFunc& scanmsg = amc::CreateCurFunc();
        Ins(&R, scanmsg.comment, "");
        Ins(&R, scanmsg.ret  , "void",false);
        Ins(&R, scanmsg.proto, "$name_ScanMsg($Parent)",false);
        // ffunc:<field>/ScanMsg with extrn:Y means the user supplies the scanner; amc emits only the
        // prototype and no default byte/line/msg scanner.
        amc::FFfunc *scanff = amc::FindFfunc(field, "ScanMsg", true);
        if (scanff && scanff->extrn) {
            scanmsg.acrkey << "ffunc:"<<field.field<<".ScanMsg";
            scanmsg.extrn=true;
        }
        if (!scanmsg.extrn) {
            scanmsg.priv = true;
            if (linebuf || msgbuf || dgrambuf) {
                Ins(&R, scanmsg.body, "$Cpptype *hdr = ($Cpptype*)($parname.$name_elems + $parname.$name_start);");
            }
            Ins(&R, scanmsg.body    , "i32 avail = $name_N($pararg);");
            Ins(&R, scanmsg.body    , "i32 msglen;");
            Ins(&R, scanmsg.body    , "bool found = false;");
            if (linebuf) {
                Ins(&R, scanmsg.body, "// scan for delimiter starting from the previous place where we left off.");
                Ins(&R, scanmsg.body, "// at the end, save offset back to $parname so we don't have to re-scan.");
                Ins(&R, scanmsg.body, "// returned message length **does not include delimiter**.");
                Ins(&R, scanmsg.body, "// a line that exceeds buffer length is not returned.");
                Ins(&R, scanmsg.body, "for (msglen = $parname.$name_msglen; msglen < avail; msglen += sizeof($Cpptype)) {");
                Ins(&R, scanmsg.body, "    if (hdr[msglen] == $dflt) { // delimiter?");
                Ins(&R, scanmsg.body, "        found = true;");
                Ins(&R, scanmsg.body, "        break;");
                Ins(&R, scanmsg.body, "    }");
                Ins(&R, scanmsg.body, "}");
                Ins(&R, scanmsg.body, "if (!found && msglen >= $name_Max($pararg)) {");
                Ins(&R, scanmsg.body, "    $parname.$name_eof = true; // cause user to detect eof");
                Ins(&R, scanmsg.body, "    $parname.$name_err = algo::FromErrno(E2BIG); // argument list too big -- closest error code");
                Ins(&R, scanmsg.body, "}");
            } else if (bytebuf) {
                Ins(&R, scanmsg.body, "found = avail>0;");// all remaining bytes
                Ins(&R, scanmsg.body, "msglen = avail;");
            } else if (dgrambuf) {
                Ins(&R, scanmsg.body, "// A datagram carries whole messages and nothing partial, so a length");
                Ins(&R, scanmsg.body, "// this datagram cannot satisfy ends the datagram rather than the");
                Ins(&R, scanmsg.body, "// buffer.  There is nothing inside a datagram to resynchronize on --");
                Ins(&R, scanmsg.body, "// the next message would begin wherever this one claimed to end, and");
                Ins(&R, scanmsg.body, "// that place does not exist -- so no eof is raised and the remaining");
                Ins(&R, scanmsg.body, "// bytes go when the next refill drops them.");
                Ins(&R, scanmsg.body, "msglen = ssizeof($Cpptype);");
                Ins(&R, scanmsg.body, "if (avail >= msglen) {");
                Ins(&R, scanmsg.body, "    msglen = $lenval; // check rest of the message");
                Ins(&R, scanmsg.body, "}");
                Ins(&R, scanmsg.body, "found = msglen >= ssizeof($Cpptype) && avail >= msglen;");
                Ins(&R, scanmsg.body, "if (!found) {");
                Ins(&R, scanmsg.body, "    msglen = 0;");
                Ins(&R, scanmsg.body, "}");
            } else if (msgbuf) {// msgbuf
                Ins(&R, scanmsg.body, "msglen = ssizeof($Cpptype);");// this is the minimum readable message
                Ins(&R, scanmsg.body, "if (avail >= msglen) {");
                Ins(&R, scanmsg.body, "    msglen = $lenval; // check rest of the message");
                Ins(&R, scanmsg.body, "}");
                Ins(&R, scanmsg.body, "found = msglen >= ssizeof($Cpptype) && avail >= msglen;");
                Ins(&R, scanmsg.body, "if (msglen < ssizeof($Cpptype) || msglen > $name_Max($pararg)) {");
                Ins(&R, scanmsg.body, "    $parname.$name_eof = true; // cause user to detect eof");
                Ins(&R, scanmsg.body, "    $parname.$name_err = algo::FromErrno(E2BIG); // argument list too big -- closest error code");
                Ins(&R, scanmsg.body, "}");
            }
            Ins(&R, scanmsg.body    , "$parname.$name_msglen = msglen;");
            Ins(&R, scanmsg.body    , "$parname.$name_msgvalid = found;");
            MaybeUnused(scanmsg, Subst(R,"$parname"));
        }
    }
}

void amc::tfunc_Fbuf_Shift() {
    algo_lib::Replscope &R = amc::_db.genctx.R;

    amc::FFunc& shift = amc::CreateCurFunc();
    shift.priv = true;
    shift.inl = false;
    Ins(&R, shift.comment, "Shift existing bytes over to the beginning of the buffer");
    Ins(&R, shift.ret  , "void",false);
    Ins(&R, shift.proto, "$name_Shift($Parent)",false);
    Ins(&R, shift.body, "i32 start = $parname.$name_start;");
    Ins(&R, shift.body, "i32 bytes_n = i32_Max($parname.$name_end - start, 0); // a cursor past the end keeps no byte");
    Ins(&R, shift.body, "if (bytes_n > 0) {");
    Ins(&R, shift.body, "    memmove($parname.$name_elems, $parname.$name_elems + start, bytes_n);");
    Ins(&R, shift.body, "}");
    Ins(&R, shift.body, "$parname.$name_end = bytes_n;");
    Ins(&R, shift.body, "$parname.$name_start = 0;");
}

// Generate $name_SkipBytes: mark a number of buffer bytes as consumed, advancing the read cursor.
void amc::tfunc_Fbuf_SkipBytes() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    if (!ReadQ(fbuf) || fbuf.p_fbuftype->skipbytes) {
        amc::FFunc& skipbytes = amc::CreateCurFunc();
        Ins(&R, skipbytes.comment, "Mark some buffer contents as read.");
        Ins(&R, skipbytes.comment, "");
        Ins(&R, skipbytes.ret      , "void",false);
        Ins(&R, skipbytes.proto    , "$name_SkipBytes($Parent, int n)",false);
        Ins(&R, skipbytes.body     , "int avail = $parname.$name_end - $parname.$name_start;");
        Ins(&R, skipbytes.body     , "n = i32_Min(n,avail);");
        Ins(&R, skipbytes.body     , "$parname.$name_start += n;");
        Ins(&R, skipbytes.body     , "$parname.$name_msgvalid = false;");
        if (field.do_trace && ReadQ(fbuf)) {
            Ins(&R, skipbytes.body, "    if (n) {");
            Ins(&R, skipbytes.body, "        $ns::_db.trace.$partrace_$name_n_read_byte+=n;");
            Ins(&R, skipbytes.body, "        $parname.$name_n_read_byte+=n;");
            Ins(&R, skipbytes.body, "        $ns::_db.trace.$partrace_$name_n_read_msg++;");
            Ins(&R, skipbytes.body, "        $parname.$name_n_read_msg++;");
            Ins(&R, skipbytes.body, "    }");
        }
        if (amc::FFcond *space = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_space)) {
            Ins(&R, skipbytes.body, "// A congested buffer drained to the low-water mark can take a full");
            Ins(&R, skipbytes.body, "// message again, so the producer parked on the space condition is woken");
            Ins(&R, skipbytes.body, "// exactly once per congestion episode: this is the only place bytes");
            Ins(&R, skipbytes.body, "// leave an out buffer, so it is the only place the room can appear.");
            Ins(&R, skipbytes.body, "// The marks are fractions of the reserve, which stays put while the");
            Ins(&R, skipbytes.body, "// allocation grows and shrinks.");
            Ins(&R, skipbytes.body, "if ($parname.$name_congested && $name_N($pararg) * 4 <= $fbufreserve) {");
            Ins(&R, skipbytes.body, "    $parname.$name_congested = false;");
            amc::AddFcondOp(skipbytes.body, *space, "Insert");
            Ins(&R, skipbytes.body, "}");
        }
        if (!ReadQ(fbuf) && fbuf.reserve > 0) {
            Ins(&R, skipbytes.body, "// a drained buffer that grew past its reserve returns to it");
            Ins(&R, skipbytes.body, "if ($name_N($pararg) == 0 && $parname.$name_max > $fbufreserve) {");
            Ins(&R, skipbytes.body, "    $name_RemoveAll($pararg);");
            Ins(&R, skipbytes.body, "}");
        }
    }
}

// Generate $name_SkipMsg: advance the read cursor past the current message.
void amc::tfunc_Fbuf_SkipMsg() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    bool linebuf = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Linebuf;

    amc::FFunc& skipmsg = amc::CreateCurFunc();
    skipmsg.inl = false;
    Ins(&R, skipmsg.comment, "Skip current message, if any.");
    Ins(&R, skipmsg.ret  , "void",false);
    Ins(&R, skipmsg.proto, "$name_SkipMsg($Parent)",false);
    Ins(&R, skipmsg.body    , "if ($parname.$name_msgvalid) {");
    Ins(&R, skipmsg.body    , "    int skip = $parname.$name_msglen;");
    if (linebuf) {
        Ins(&R, skipmsg.body, "    skip += ssizeof($Cpptype); // delimiter");
    }
    Ins(&R, skipmsg.body    , "    if (skip < 0 || skip > $parname.$name_end - $parname.$name_start) {");
    Ins(&R, skipmsg.body    , "        // a message ends within the bytes held; one that does not names no place to resume");
    Ins(&R, skipmsg.body    , "        $parname.$name_eof = true;");
    Ins(&R, skipmsg.body    , "        $parname.$name_err = algo::FromErrno(EBADMSG);");
    Ins(&R, skipmsg.body    , "        skip = 0;");
    Ins(&R, skipmsg.body    , "    }");
    Ins(&R, skipmsg.body    , "    $parname.$name_start += skip;");
    Ins(&R, skipmsg.body    , "    $parname.$name_msgvalid = false;");
    Ins(&R, skipmsg.body    , "    $parname.$name_msglen   = 0; // reset message length -- important for delimited streams");
    if (field.do_trace && ReadQ(fbuf)) {
        Ins(&R, skipmsg.body, "    $ns::_db.trace.$partrace_$name_n_read_byte+=skip;");
        Ins(&R, skipmsg.body, "    $parname.$name_n_read_byte+=skip;");
        Ins(&R, skipmsg.body, "    $ns::_db.trace.$partrace_$name_n_read_msg++;");
        Ins(&R, skipmsg.body, "    $parname.$name_n_read_msg++;");
    }
    Ins(&R, skipmsg.body    , "}");
}

// Generate $name_Grow: make room for a reserve write by doubling the allocation, or by
// closing the buffer when the peer has stopped reading.
// A peer that stops reading while it keeps asking would make doubling spend the process's
// memory on one connection, so a buffer that declares a ceiling stops there.  The mark of
// such a peer is its backlog, the bytes queued from earlier answers, and not the size of one
// answer.  So a write closes the buffer when the backlog has reached the ceiling, and a
// buffer holds at most the ceiling plus one answer.
// Refusing the one write would leave a hole in the peer's stream, because a reserve writer
// never checks.  So the close records ENOBUFS, sets eof (every later write is refused), and
// arms the teardown condition: eof when the buffer has one, ready otherwise.
// An i32 addresses the allocation, so no buffer grows past INT32_MAX: one with a ceiling
// closes there; one without exits, since its writer was promised that every block is written.
void amc::tfunc_Fbuf_Grow() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    amc::FFunc& func = amc::CreateCurFunc();
    func.priv = true;
    Ins(&R, func.comment, "Make room for IN_N more bytes by growing the buffer.");
    Ins(&R, func.ret  , "void",false);
    Ins(&R, func.proto, "$name_Grow($Parent, i32 in_n)",false);
    Ins(&R, func.body , "i64 need = i64($name_N($pararg)) + in_n;");
    // Each branch opens with "if" when first and "} else if" after.  eof closes only a write
    // buffer: on a read buffer it says the input ended, and a reserve write still fills it.
    Set(R, "$growif", "if");
    if (!ReadQ(fbuf)) {
        Ins(&R, func.body , "$growif ($parname.$name_eof) {");
        Ins(&R, func.body , "    // a closed buffer takes no bytes, so it needs no room");
        Set(R, "$growif", "} else if");
    }
    if (fbuf.ceiling != 0) {
        Ins(&R, func.body , "$growif ($name_N($pararg) >= $fbufceiling || need > INT32_MAX) {");
        Ins(&R, func.body , "    // the backlog reached the ceiling, or no allocation can hold the block");
        Ins(&R, func.body , "    $parname.$name_err = algo::FromErrno(ENOBUFS);");
        Ins(&R, func.body , "    $parname.$name_eof = true;");
        amc::FFcond *eof = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_eof);
        amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);
        if (eof) {
            amc::AddFcondOp(func.body, *eof, "Insert");
        } else if (ready && HasFdQ(fbuf)) {
            amc::AddFcondOp(func.body, *ready, "Insert");
        }
    } else {
        Ins(&R, func.body , "$growif (need > INT32_MAX) {");
        Ins(&R, func.body , "    FatalErrorExit(\"$ns.fbuf_nomem  field:$field  comment:'a block would grow the buffer past INT32_MAX'\");");
    }
    Set(R, "$growif", "} else if");
    Ins(&R, func.body , "$growif (need > $name_Max($pararg)) {");
    Ins(&R, func.body , "    $name_Shift($pararg);");
    Ins(&R, func.body , "    i64 grow = i64($parname.$name_max) + i64_Max($parname.$name_max, in_n);");
    if (fbuf.ceiling != 0) {
        Ins(&R, func.body , "    // doubling stops at the ceiling, and one answer may pass it");
        Ins(&R, func.body , "    grow = i64_Max(need, i64_Min(grow, $fbufceiling));");
    }
    Ins(&R, func.body , "    $name_Realloc($pararg, i32(i64_Min(grow, INT32_MAX)));");
    Ins(&R, func.body , "}");
}

// Generate $name_WriteReserve: append a block of bytes, growing the buffer as the block
// needs.
void amc::tfunc_Fbuf_WriteReserve() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFbuf &fbuf = *amc::_db.genctx.p_field->c_fbuf;
    amc::FFunc& func = amc::CreateCurFunc();
    Ins(&R, func.comment, "Write IN_N bytes from IN to the buffer, growing the buffer as needed, and return");
    Ins(&R, func.comment, "whether the whole block was written.  Only a buffer at eof refuses the write.");
    if (fbuf.ceiling != 0) {
        Ins(&R, func.comment, "A block that arrives when the backlog has reached the ceiling closes the buffer.");
    }
    Ins(&R, func.ret  , "bool",false);
    Ins(&R, func.proto, "$name_WriteReserve($Parent, u8 *in, i32 in_n)",false);
    Ins(&R, func.body , "$name_Grow($pararg, in_n);");
    Ins(&R, func.body , "return $name_WriteAll($pararg, in, in_n);");
}

// Generate $name_WriteAll: append a block of bytes to the write buffer, shifting or flushing to the fd to make room.
void amc::tfunc_Fbuf_WriteAll() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    SetIohook(field);

    amc::FFunc& writeall = amc::CreateCurFunc();
    Ins(&R, writeall.comment, "Write bytes to the buffer. If the entire block is accepted, return true,");
    Ins(&R, writeall.comment, "Otherwise return false.");
    Ins(&R, writeall.comment, "Bytes in the buffer are potentially shifted left to make room for the message.");
    Ins(&R, writeall.comment, "");
    Ins(&R, writeall.ret  , "bool",false);
    Ins(&R, writeall.proto, "$name_WriteAll($Parent, u8 *in, i32 in_n)",false);
    Ins(&R, writeall.body    , "int max = $name_Max($pararg);");
    Ins(&R, writeall.body    , "// check if message doesn't fit. if so, shift bytes over.");
    Ins(&R, writeall.body    , "// the sum is i64, since a cursor near INT32_MAX plus a block overflows an i32");
    Ins(&R, writeall.body    , "if (i64($parname.$name_end) + in_n > max) {");
    Ins(&R, writeall.body    , "    $name_Shift($pararg);");
    Ins(&R, writeall.body    , "}");
    Ins(&R, writeall.body    , "// now try to write the message.");
    Ins(&R, writeall.body    , "i32 end = $parname.$name_end;");
    if (ReadQ(fbuf)) {
        Ins(&R, writeall.body, "bool fits = i64(end) + in_n <= max;");
    } else {
        Ins(&R, writeall.body, "// a buffer at eof is closed, and a byte after a refused one would reach the");
        Ins(&R, writeall.body, "// peer past a hole in its stream");
        Ins(&R, writeall.body, "bool fits = !$parname.$name_eof && i64(end) + in_n <= max;");
    }
    Ins(&R, writeall.body, "    if (fits) {");
    if (field.do_trace && !ReadQ(fbuf)) {
        Ins(&R, writeall.body, "    $ns::_db.trace.$partrace_$name_n_write_byte+=in_n;");
        Ins(&R, writeall.body, "    $ns::_db.trace.$partrace_$name_n_write_msg++;");
        Ins(&R, writeall.body, "    $parname.$name_n_write_byte+=in_n;");
        Ins(&R, writeall.body, "    $parname.$name_n_write_msg++;");
    }
    if (ReadQ(fbuf) == false && HasFdQ(fbuf)) {
        Ins(&R, writeall.body, "    if ($parname.$name_zerocopy && $name_N($pararg)==0) {// in kernel bypass situations this is faster");
        if (fbuf.iotype == dmmeta_fbufiotype_openssl) {
            Ins(&R, writeall.body, "    if ($parname.$name_ssl) {");
            Ins(&R, writeall.body, "        ERR_clear_error();");
            Ins(&R, writeall.body, "    }");
            Ins(&R, writeall.body, "    int rc = $parname.$name_ssl ? SSL_write($parname.$name_ssl, in, in_n)");
            Ins(&R, writeall.body, "         : write($parname.$iohook.fildes.value, in, in_n);");
        } else {
            Ins(&R, writeall.body, "    int rc = write($parname.$iohook.fildes.value, in, in_n);");
        }
        Ins(&R, writeall.body, "        if (rc >= 0) {");
        Ins(&R, writeall.body, "            in += rc;");
        Ins(&R, writeall.body, "            in_n -= rc;");
        Ins(&R, writeall.body, "        }");
        Ins(&R, writeall.body, "    }");
    }
    Ins(&R, writeall.body    , "    if (in_n > 0) {");
    Ins(&R, writeall.body    , "        memcpy($parname.$name_elems + end, in, in_n);");
    Ins(&R, writeall.body    , "        $parname.$name_end = end + in_n;");
    amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);
    if (ReadQ(fbuf) == false && HasFdQ(fbuf) && ready) {
        Ins(&R, writeall.body, "        // schedule outflow");
        amc::AddFcondOp(writeall.body, *ready, "Insert");
    }
    Ins(&R, writeall.body    , "    }");
    Ins(&R, writeall.body, "    }");
    if (amc::FindFcond(field, amc::amcdb_tcond_Fbuf_space)) {
        Ins(&R, writeall.body, "// At the high-water mark the buffer is full enough that a producer must");
        Ins(&R, writeall.body, "// expect refusals, and an actual refusal proves it whatever the occupancy");
        Ins(&R, writeall.body, "// -- a message larger than a quarter of the buffer can be refused while");
        Ins(&R, writeall.body, "// the buffer still sits below the mark.  Latching on either fact is what");
        Ins(&R, writeall.body, "// turns the later drain past the low-water mark into a single wake");
        Ins(&R, writeall.body, "// ($name_SkipBytes), and it guarantees that a producer whose message can");
        Ins(&R, writeall.body, "// ever fit is woken again; the gap between the marks is what keeps a");
        Ins(&R, writeall.body, "// producer writing at the drain rate from being woken on every message.");
        Ins(&R, writeall.body, "// A message longer than the whole reserve does not latch on its refusal");
        Ins(&R, writeall.body, "// -- that caller must resize ($name_WriteReserve).  The marks are fractions");
        Ins(&R, writeall.body, "// of the reserve rather than of the allocation, so a buffer that grew does");
        Ins(&R, writeall.body, "// not move its own threshold out of reach.");
        Ins(&R, writeall.body, "int cong_max = $fbufreserve;");
        Ins(&R, writeall.body, "bool cong_hi = cong_max > 0 && $name_N($pararg) * 4 >= cong_max * 3;");
        Ins(&R, writeall.body, "bool cong_refused = !fits && in_n <= cong_max;");
        Ins(&R, writeall.body, "if (cong_hi || cong_refused) {");
        Ins(&R, writeall.body, "    $parname.$name_congested = true;");
        Ins(&R, writeall.body, "}");
    }
    Ins(&R, writeall.body    , "return fits;");
}

void amc::tfunc_Fbuf_WriteMsg() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;

    bool outmsgbuf = fbuf.fbuftype == dmmeta_Fbuftype_fbuftype_Msgbuf && !ReadQ(fbuf);

    if (outmsgbuf) {
        amc::FCtype &arg = *field.p_arg;
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl = false;
        Ins(&R, func.ret  , "bool",false);
        if (arg.c_lenfld) {
            Set(R, "$writemsg_lenval", amc::LengthExpr(arg, "msg"));
            Ins(&R, func.proto, "$name_WriteMsg($Parent, $Cpptype &msg)",false);
            Ins(&R, func.body    , "return $name_WriteAll($pararg, (u8*)&msg, $writemsg_lenval);");
        } else {
            Ins(&R, func.proto, "$name_WriteMsg($Parent, $Cpptype &msg, u32 len)",false);
            Ins(&R, func.body    , "return $name_WriteAll($pararg, (u8*)&msg, len);");
        }
    }
}

// Generate $name_BeginWrite: attach a file descriptor to the write buffer and arm its edge-triggered outflow hook.
void amc::tfunc_Fbuf_BeginWrite() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    SetIohook(field);

    amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);

    // A paired write buffer is attached by its read buffer's $name_BeginReadWrite and owns no
    // descriptor to attach on its own.
    if (ReadQ(fbuf) == false && HasFdQ(fbuf) && !PairedQ(fbuf)) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Attach file descriptor and begin outflowing buffer reading using edge-triggered epoll.");
        if (ready) {
            Ins(&R, func.comment, "Whenever buffer is non-empty and fd is writable, insert $parname into $ready.");
        }
        Ins(&R, func.comment, "User should implement a step function that calls $name_Outflow.");
        Ins(&R, func.proto, "$name_BeginWrite($Parent, algo::Fildes fd, bool nodelete)",false);
        Ins(&R, func.ret  , "void",false);
        if (ready) {
            Set(R, "$condfunc", amc::FcondInsFunc(*ready));
            Ins(&R, func.body, "callback_Set1($parname.$iohook, $parname, $condfunc);");
        }
        Ins(&R, func.body, "if (nodelete) {");
        Ins(&R, func.body, "    $parname.$name_epoll_enable    = false; // cannot register fd twice -- disable epoll on shared fd");
        Ins(&R, func.body, "    $parname.$iohook.nodelete = true;");
        Ins(&R, func.body, "}");
        Ins(&R, func.body, "$parname.$iohook.fildes    = fd;");
        if (ready) {
            Ins(&R, func.body, "IOEvtFlags flags;");
            Ins(&R, func.body, "write_Set(flags, true);");
            Ins(&R, func.body, "if ($parname.$name_epoll_enable) {");
            Ins(&R, func.body, "    algo_lib::IohookAdd($parname.$iohook, flags);");
            Ins(&R, func.body, "}");
        }
    }
}

// Generate $name_PairReady: turn one descriptor's readiness into the ready condition of each buffer of the pair.
// The kernel reports a hangup or an error together with the bytes that came before it, so
// the function arms the read side on either, as on a read event; the read reaches the end
// after the bytes.  A pair whose read buffer has no ready list ends at once.
void amc::tfunc_Fbuf_PairReady() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    SetIohook(field);

    amc::FField *writefldp = PairWritefld(field);
    if (ReadQ(fbuf) && HasFdQ(fbuf) && writefldp) {
        amc::FField &writefld = *writefldp;
        amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);
        amc::FFcond *writeready = amc::FindFcond(writefld, amc::amcdb_tcond_Fbuf_ready);
        amc::FFcond *eof = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_eof);
        Set(R, "$pairname", name_Get(writefld));
        amc::FFunc& func = amc::CreateCurFunc();
        func.priv = true;
        Ins(&R, func.comment, "Readiness callback for the descriptor $name and $pairname share.");
        Ins(&R, func.comment, "The kernel reports which directions are ready; each one arms its own buffer.");
        Ins(&R, func.proto, "$name_PairReady($Parent)",false);
        Ins(&R, func.ret  , "void",false);
        if (ready) {
            Ins(&R, func.body, "// A hangup or an error arrives with the bytes the peer sent before it,");
            Ins(&R, func.body, "// and those bytes are input like any other: the read reaches the end of");
            Ins(&R, func.body, "// the stream after them, and the last message read queues the end.");
            Ins(&R, func.body, "if (read_Get($parname.$iohook.flags) || eof_Get($parname.$iohook.flags) || err_Get($parname.$iohook.flags)) {");
            amc::AddFcondOp(func.body, *ready, "Insert");
            Ins(&R, func.body, "}");
        }
        if (writeready) {
            Ins(&R, func.body, "if (write_Get($parname.$iohook.flags)) {");
            amc::AddFcondOp(func.body, *writeready, "Insert");
            Ins(&R, func.body, "}");
        }
        if (eof && !ready) {
            Ins(&R, func.body, "// A descriptor error or hangup reaches neither read nor write, so the");
            Ins(&R, func.body, "// connection would sit unarmed with nothing left to wake it; end it here.");
            Ins(&R, func.body, "if (eof_Get($parname.$iohook.flags) || err_Get($parname.$iohook.flags)) {");
            Ins(&R, func.body, "    $parname.$name_eof = true;");
            amc::AddFcondOp(func.body, *eof, "Insert");
            Ins(&R, func.body, "}");
        }
    }
}

// Generate $name_BeginReadWrite: attach one descriptor to a read/write buffer pair under a single epoll registration.
void amc::tfunc_Fbuf_BeginReadWrite() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    SetIohook(field);

    amc::FField *writefld = PairWritefld(field);
    if (ReadQ(fbuf) && HasFdQ(fbuf) && writefld) {
        Set(R, "$pairname", name_Get(*writefld));
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Attach FD to the $name / $pairname buffer pair and arm it for both directions.");
        Ins(&R, func.comment, "An epoll registration is keyed by descriptor, so the pair carries exactly one:");
        Ins(&R, func.comment, "it subscribes to read and write together, and $name_PairReady fans each");
        Ins(&R, func.comment, "reported direction out to the buffer that owns it.  No dup of FD is needed,");
        Ins(&R, func.comment, "which is what lets the pair work under a kernel-bypass stack.");
        Ins(&R, func.comment, "File descriptor becomes owned by $Partype.$name via FIohook field.");
        Ins(&R, func.proto, "$name_BeginReadWrite($Parent, algo::Fildes fd)",false);
        Ins(&R, func.ret  , "void",false);
        Ins(&R, func.body, "$parname.$iohook.fildes = fd;");
        Ins(&R, func.body, "callback_Set1($parname.$iohook, $parname, $name_PairReady);");
        Ins(&R, func.body, "IOEvtFlags flags;");
        Ins(&R, func.body, "read_Set(flags, true);");
        Ins(&R, func.body, "write_Set(flags, true);");
        Ins(&R, func.body, "algo_lib::IohookAdd($parname.$iohook, flags);");
    }
}

// Generate $name_Outflow: write buffered bytes to the file descriptor, retiring the readiness hook once drained.
void amc::tfunc_Fbuf_Outflow() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field     = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf       = *field.c_fbuf;
    SetIohook(field);
    Set(R,"$partrace", Varname(*field.p_ctype));

    amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);
    amc::FFcond *eof = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_eof);

    if (!ReadQ(fbuf) && HasFdQ(fbuf)) {
        amc::FFunc& func = amc::CreateCurFunc();
        if (ready && ready->rem) {
            Ins(&R, func.comment, "Once all bytes are written or when fd buffer is full, buffer is automatically removed from $ready list.");
            Ins(&R, func.comment, "Edge-triggered epoll will re-insert $name into $ready.");
        }
        Ins(&R, func.proto, "$name_Outflow($Parent)",false);
        Ins(&R, func.ret  , "bool",false);
        Ins(&R, func.body    , "int  nwrite   = $name_N($pararg);");
        Ins(&R, func.body    , "int  start    = $parname.$name_start;");
        Ins(&R, func.body    , "int  nwritten;");
        if (fbuf.iotype == dmmeta_fbufiotype_openssl) {
            Ins(&R, func.body, "if ($parname.$name_ssl) {");
            // A writable fd schedules the buffer even when empty, and SSL_write with num=0 is an error.
            // So progress is a strictly positive return, and a zero goes through the sslretry test.
            Ins(&R, func.body, "    if (nwrite > 0) {");
            Ins(&R, func.body, "        ERR_clear_error(); // SSL_get_error reads the whole queue of the thread");
            Ins(&R, func.body, "        nwritten = SSL_write($parname.$name_ssl, $parname.$name_elems + start, nwrite);");
            Ins(&R, func.body, "        int err = SSL_get_error($parname.$name_ssl,nwritten);");
            Ins(&R, func.body, "        bool fdretry = err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE;");
            Ins(&R, func.body, "        bool sslretry = fdretry || err == SSL_ERROR_WANT_CONNECT || err == SSL_ERROR_WANT_ACCEPT || err == SSL_ERROR_WANT_X509_LOOKUP;");
            Ins(&R, func.body, "        bool good = nwritten > 0 || sslretry;");
            Ins(&R, func.body, "        // a write that moved nothing is negative, as write() on EAGAIN is");
            if (ready && ready->rem) {
                Ins(&R, func.body, "        // (with $name_epoll_enable, the exit below unschedules the buffer until the descriptor's next event)");
            }
            Ins(&R, func.body, "        nwritten = nwritten > 0 ? nwritten : -1;");
            if (field.do_trace) {
                Ins(&R, func.body, "        if (fdretry) {");
                Ins(&R, func.body, "            $ns::_db.trace.$partrace_$name_n_eagain++;");
                Ins(&R, func.body, "            $parname.$name_n_eagain++;");
                Ins(&R, func.body, "        }");
            }
            Ins(&R, func.body, "        if (!good) {");
            Ins(&R, func.body, "            $parname.$name_err = algo::MakeErrcode(algo_Errns_ssl, err); // save error code");
            Ins(&R, func.body, "            $parname.$name_eof = true; // a write that failed for good closes the buffer");
            if (eof) {
                Ins(&R, func.body, "            // the end");
                amc::AddFcondOp(func.body, *eof, "Insert");
            }
            Ins(&R, func.body, "        }");
            Ins(&R, func.body, "    } else {");
            Ins(&R, func.body, "        nwritten = 0; // nothing to write: SSL_write rejects a zero byte count");
            Ins(&R, func.body, "    }");
            Ins(&R, func.body, "} else {");
        } {
            Ins(&R, func.body    , "nwritten = nwrite > 0 ? write($parname.$iohook.fildes.value, $parname.$name_elems + start, nwrite) : 0;");
            Ins(&R, func.body    , "bool good     = nwritten >= 0 || errno == EAGAIN;");
            if (field.do_trace) {
                Ins(&R, func.body, "if(nwritten < 0 && errno == EAGAIN) {");
                Ins(&R, func.body, "    $ns::_db.trace.$partrace_$name_n_eagain++;");
                Ins(&R, func.body, "    $parname.$name_n_eagain++;");
                Ins(&R, func.body, "}");
            }
            Ins(&R, func.body    , "if (!good) {");
            Ins(&R, func.body    , "    $parname.$name_err = algo::FromErrno(errno); // save error code");
            Ins(&R, func.body    , "    $parname.$name_eof = true; // a write that failed for good closes the buffer");
            if (eof) {
                Ins(&R, func.body, "    // the end");
                amc::AddFcondOp(func.body, *eof, "Insert");
            }
            Ins(&R, func.body    , "}");
        }
        if (fbuf.iotype == dmmeta_fbufiotype_openssl) {
            Ins(&R, func.body, "}");
        }
        Ins(&R, func.body    , "if (nwritten > 0) {");
        Ins(&R, func.body    , "    $name_SkipBytes($pararg,nwritten); // skip written bytes");
        Ins(&R, func.body    , "}");
        if (ready && ready->rem) {
            Ins(&R, func.body    , "bool done = $name_N($pararg)==0;");
            Ins(&R, func.body    , "if ($parname.$name_epoll_enable) {");
            Ins(&R, func.body    , "    done |= nwritten<0;");
            Ins(&R, func.body    , "}");
            Ins(&R, func.body    , "if (done) {");
            Ins(&R, func.body    , "    // done writing");
            amc::AddFcondOp(func.body, *ready, "Remove");
            Ins(&R, func.body    , "}");
        }
        Ins(&R, func.body    , "return nwritten > 0;");
    }
}

void amc::tfunc_Fbuf_EndRead() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    SetIohook(field);

    if (ReadQ(fbuf) && HasFdQ(fbuf)) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.proto, "$name_EndRead($Parent)",false);
        Ins(&R, func.ret  , "void",false);
        Ins(&R, func.body, "if (ValidQ($parname.$iohook.fildes)) {");
        Ins(&R, func.body, "    $parname.$name_eof = true;");
        if (amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready)) {
            amc::AddFcondOp(func.body, *ready, "Insert");
        }
        Ins(&R, func.body, "}");
    }
}

void amc::tfunc_Fbuf_EndWrite() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    SetIohook(field);

    if (ReadQ(fbuf) == false && HasFdQ(fbuf)) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.proto, "$name_EndWrite($Parent)",false);
        Ins(&R, func.ret  , "void",false);
        Ins(&R, func.body, "if (ValidQ($parname.$iohook.fildes)) {");
        Ins(&R, func.body, "    // zero-byte write for remote side");
        Ins(&R, func.body, "    ssize_t rc=write($parname.$iohook.fildes.value, \"\", 0);");
        Ins(&R, func.body, "    (void)rc;");
        Ins(&R, func.body, "}");
    }
}

void amc::tfunc_Fbuf_Realloc() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& func = amc::CreateCurFunc();
    Ins(&R, func.comment, "Unconditionally reallocate buffer to have size NEW_MAX");
    Ins(&R, func.comment, "If the buffer has data in it, NEW_MAX is adjusted so that the data is not lost");
    Ins(&R, func.comment, "(best to call this before filling the buffer)");
    Ins(&R, func.proto, "$name_Realloc($Parent, int new_max)",false);
    Ins(&R, func.ret  , "void",false);
    Ins(&R, func.body, "new_max = i32_Max(new_max, $parname.$name_end);");
    if (LpoolBlockQ(*amc::_db.genctx.p_field)) {
        Ins(&R, func.comment, "A NEW_MAX past the reserve rounds up to a power of two, the size of the Lpool's block");
        // a size past the reserve rounds up to the Lpool's power-of-two block, so max
        // names the whole block and FreeBlock gives back all of its pages; the old
        // block leaves through FreeBlock, the one free of a buffer with a reserve
        Ins(&R, func.body, "if (new_max > $fbufreserve) {");
        Ins(&R, func.body, "    new_max = i32(u64_Min(algo::BumpToPow2(u64(new_max)), INT32_MAX));");
        Ins(&R, func.body, "}");
        Ins(&R, func.body, "if (i64(new_max) != i64($parname.$name_max) || !$parname.$name_elems) {");
        Ins(&R, func.body, "    u8 *new_mem = (u8*)$basepool_AllocMem(new_max);");
        Ins(&R, func.body, "    if (UNLIKELY(!new_mem)) {");
        Ins(&R, func.body, "        FatalErrorExit(\"$ns.fbuf_nomem  field:$field  comment:'out of memory'\");");
        Ins(&R, func.body, "    }");
        Ins(&R, func.body, "    if ($parname.$name_elems) {");
        Ins(&R, func.body, "        memcpy(new_mem, $parname.$name_elems, $parname.$name_end);");
        Ins(&R, func.body, "        $name_FreeBlock($pararg);");
        Ins(&R, func.body, "    }");
        Ins(&R, func.body, "    $parname.$name_elems = new_mem;");
        Ins(&R, func.body, "    $parname.$name_max = new_max;");
        Ins(&R, func.body, "}");
    } else {
        Ins(&R, func.body, "u8 *new_mem = $parname.$name_elems");
        Ins(&R, func.body, "            ? (u8*)$basepool_ReallocMem($parname.$name_elems, $parname.$name_max, new_max)");
        Ins(&R, func.body, "            : (u8*)$basepool_AllocMem(new_max);");
        Ins(&R, func.body, "if (UNLIKELY(!new_mem)) {");
        Ins(&R, func.body, "    FatalErrorExit(\"$ns.fbuf_nomem  field:$field  comment:'out of memory'\");");
        Ins(&R, func.body, "}");
        Ins(&R, func.body, "$parname.$name_elems = new_mem;");
        Ins(&R, func.body, "$parname.$name_max = new_max;");
    }
}

// Generate the fbuf's contribution to the parent's Uninit: return the buffer's memory to its
// pool and leave the field in the state of a fresh Init, so a record reinitialized in place
// neither frees a block twice nor reuses a freed one.
void amc::tfunc_Fbuf_Uninit() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc& uninit = amc::CreateCurFunc();
    Ins(&R, uninit.body, "if ($parname.$name_elems) {");
    if (amc::_db.genctx.p_field->c_fbuf->reserve > 0) {
        Ins(&R, uninit.body, "    $name_FreeBlock($pararg); // ($field)");
    } else {
        Ins(&R, uninit.body, "    $basepool_FreeMem($parname.$name_elems, $parname.$name_max); // ($field) $name_max is the byte size Realloc allocated");
    }
    Ins(&R, uninit.body, "}");
    Ins(&R, uninit.body, "$parname.$name_elems = NULL;");
    Ins(&R, uninit.body, "$parname.$name_max = 0;");
}

void amc::tfunc_Fbuf_GetAlloc() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FField         &field      = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    if (BytebufQ(fbuf)) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        AddRetval(func, "algo::Alloc", "ret", "");
        Ins(&R, func.proto, "$name_GetAlloc($Parent)", false);
        Ins(&R, func.body, "ret.ctx = &$parname;");
        Ins(&R, func.body, "void *(*begin)($Partype&,i32) = $name_BeginAlloc;");
        Ins(&R, func.body, "ret.begin = algo::BeginAllocFcn(begin);");
        Ins(&R, func.body, "ret.end = NULL;");
    }
}

void amc::tfunc_Fbuf_GetAllocReserve() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FField         &field      = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    if (BytebufQ(fbuf)) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        AddRetval(func, "algo::Alloc", "ret", "");
        Ins(&R, func.proto, "$name_GetAllocReserve($Parent)", false);
        Ins(&R, func.body, "ret.ctx = &$parname;");
        Ins(&R, func.body, "void *(*begin)($Partype&,i32) = $name_BeginAllocReserve;");
        Ins(&R, func.body, "ret.begin = algo::BeginAllocFcn(begin);");
        Ins(&R, func.body, "ret.end = NULL;");
    }
}

// Generate $name_BeginAlloc: reserve a contiguous block of bytes in the byte buffer and
// return a write pointer, or NULL when it does not fit.
void amc::tfunc_Fbuf_BeginAlloc() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FField         &field      = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    if (BytebufQ(fbuf)) {
        Set(R,"$partrace", Varname(*field.p_ctype));
        amc::FFunc& func = amc::CreateCurFunc();
        AddRetval(func, "void*", "ret", "NULL");
        Ins(&R, func.comment, "// Return pointer to a block of IN_N contiguous bytes in the buffer.");
        Ins(&R, func.comment, "// No reallocation is performed. If not possible, return NULL.");
        Ins(&R, func.proto, "$name_BeginAlloc($Partype &$parname, i32 in_n)", false);
        Ins(&R, func.body    , "int max = $name_Max($pararg);");
        Ins(&R, func.body    , "// the sum is i64, since a cursor near INT32_MAX plus a block overflows an i32");
        Ins(&R, func.body    , "if (i64($parname.$name_end) + in_n > max) {");
        Ins(&R, func.body    , "    $name_Shift($pararg);");
        Ins(&R, func.body    , "}");
        if (ReadQ(fbuf)) {
            Ins(&R, func.body, "if (i64($parname.$name_end) + in_n <= max) {");
        } else {
            Ins(&R, func.body, "if (!$parname.$name_eof && i64($parname.$name_end) + in_n <= max) {// a closed buffer refuses the block");
        }
        Ins(&R, func.body    , "    ret = (u8*)$parname.$name_elems + $parname.$name_end;");
        Ins(&R, func.body    , "    $parname.$name_end += in_n;");
        if (field.do_trace && !ReadQ(fbuf)) {
            // FmtAlloc-style sends go through here and not _WriteAll, so bump the write counters here
            // too (one message per alloc).
            Ins(&R, func.body, "    $ns::_db.trace.$partrace_$name_n_write_byte+=in_n;");
            Ins(&R, func.body, "    $ns::_db.trace.$partrace_$name_n_write_msg++;");
            Ins(&R, func.body, "    $parname.$name_n_write_byte+=in_n;");
            Ins(&R, func.body, "    $parname.$name_n_write_msg++;");
        }
        amc::FFcond *ready = amc::FindFcond(field, amc::amcdb_tcond_Fbuf_ready);
        if (ReadQ(fbuf) == false && HasFdQ(fbuf) && ready) {
            Ins(&R, func.body, "    // schedule outflow");
            amc::AddFcondOp(func.body, *ready, "Insert");
        }
        Ins(&R, func.body    , "}");
        if (amc::FindFcond(field, amc::amcdb_tcond_Fbuf_space)) {
            Ins(&R, func.body, "// A refused block is a refused write, and the producer that formats");
            Ins(&R, func.body, "// into the buffer waits for the same drain as one that copies into");
            Ins(&R, func.body, "// it, so the latch is the one $name_WriteAll sets, on the same two facts.");
            Ins(&R, func.body, "int cong_max = $fbufreserve;");
            Ins(&R, func.body, "bool cong_hi = cong_max > 0 && $name_N($pararg) * 4 >= cong_max * 3;");
            Ins(&R, func.body, "bool cong_refused = !ret && in_n <= cong_max;");
            Ins(&R, func.body, "if (cong_hi || cong_refused) {");
            Ins(&R, func.body, "    $parname.$name_congested = true;");
            Ins(&R, func.body, "}");
        }
    }
}

void amc::tfunc_Fbuf_BeginAllocReserve() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FField         &field      = *amc::_db.genctx.p_field;
    amc::FFbuf &fbuf = *field.c_fbuf;
    if (BytebufQ(fbuf)) {
        amc::FFunc& func = amc::CreateCurFunc();
        AddRetval(func, "void*", "", "");
        Ins(&R, func.comment, "// Return pointer to a block of IN_N contiguous bytes in the buffer.");
        Ins(&R, func.comment, "// Buffer is reallocated as necessary; only a buffer at eof returns NULL.");
        if (fbuf.ceiling != 0) {
            Ins(&R, func.comment, "// A block that arrives when the backlog has reached the ceiling closes the buffer.");
        }
        Ins(&R, func.proto, "$name_BeginAllocReserve($Partype &$parname, i32 in_n)", false);
        Ins(&R, func.body    , "$name_Grow($pararg, in_n);");
        Ins(&R, func.body    , "return $name_BeginAlloc($parname, in_n);");
    }
}

// Generate $name_Trim for a read buffer that declares a reserve: a drained buffer that
// grew past its reserve returns to it (InsReturnToReserve).  The caller picks the moment,
// because a frame handler may hold a pointer into the buffer until it has finished with
// the message.  A buffer that holds bytes keeps its allocation.  A write buffer returns to
// its reserve in RemoveAll, which SkipBytes calls once the buffer drains.
void amc::tfunc_Fbuf_Trim() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFbuf &fbuf = *amc::_db.genctx.p_field->c_fbuf;
    if (ReadQ(fbuf) && fbuf.reserve > 0) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Return a drained buffer that grew past its reserve to the reserve.");
        Ins(&R, func.ret   , "void", false);
        Ins(&R, func.proto , "$name_Trim($Parent)", false);
        Ins(&R, func.body  , "if ($name_N($pararg) == 0 && $parname.$name_max > $fbufreserve) {");
        Ins(&R, func.body  , "    $name_RemoveAll($pararg);");
        InsReturnToReserve(func.body);
        Ins(&R, func.body  , "}");
    }
}

// Generate $name_FreeBlock for a buffer that declares a reserve: the one free of the
// buffer's block, which the return to the reserve and Uninit call, and Realloc too on an
// Lpool.  An Lpool keeps a freed block resident for the life of the process, so on an
// Lpool (LpoolBlockQ) a block that grew past the reserve to 1 MiB or more first gives its
// pages to the system (algo_lib::ReleasePages), all but the first page, where the pool
// writes its free-list link.  On a transparent huge page the advice splits the huge page
// under the block, and only the first small page stays resident; advising the first page
// too would let the link write fault in a whole new huge page, and the resident set would
// not fall.  Realloc rounds a grown max up to the Lpool's power-of-two block, so the
// release covers the whole block past its first page.  A block under
// 1 MiB keeps its pages: a reserve-size block, which the next record reuses, and a grown
// block under the threshold, such as a 256 or 512 KiB block grown from a 128 KiB reserve,
// which stays resident in the Lpool.  A block on huge pages keeps its pages too, since
// ReleasePages never advises it.  Malloc returns a large chunk to the
// system itself, so a malloc-backed FreeBlock only frees.
void amc::tfunc_Fbuf_FreeBlock() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFbuf &fbuf = *amc::_db.genctx.p_field->c_fbuf;
    if (fbuf.reserve > 0) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.priv = true;
        Ins(&R, func.ret   , "void", false);
        Ins(&R, func.proto , "$name_FreeBlock($Parent)", false);
        if (LpoolBlockQ(*amc::_db.genctx.p_field)) {
            Ins(&R, func.comment, "Free the block to its pool; a grown block of 1 MiB or more gives its pages past the first to the system first.");
            // past the reserve and at least 1 MiB: one bound
            Set(R, "$releasemin", tempstr() << i64_Max(i64(fbuf.reserve) + 1, 1048576));
            Ins(&R, func.body  , "if ($parname.$name_max >= $releasemin) {");
            // the pool's free-list link lands in the first page, so the release starts past it
            Ins(&R, func.body  , "    algo_lib::ReleasePages($parname.$name_elems + 1, $parname.$name_max - 1);");
            Ins(&R, func.body  , "}");
        } else {
            Ins(&R, func.comment, "Free the block to its pool, which returns a large block to the system itself.");
        }
        Ins(&R, func.body  , "$basepool_FreeMem($parname.$name_elems, $parname.$name_max);");
    }
}

// Generate $name_Reserve for a buffer that declares a reserve: the size the buffer
// allocates at init and returns to through Trim.  The function takes the parent as Max does.
void amc::tfunc_Fbuf_Reserve() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFbuf &fbuf = *amc::_db.genctx.p_field->c_fbuf;
    if (fbuf.reserve > 0) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.ret  , "i32", false);
        Ins(&R, func.proto, "$name_Reserve($Parent)", false);
        Ins(&R, func.body , "(void)$parname;");
        Ins(&R, func.body , "return $fbufreserve;");
    }
}
