// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Target: atf_amc (exe) -- Unit tests for amc (see amctest table)
// Exceptions: yes
// Source: cpp/atf_amc/fbuf.cpp
//

#include "include/atf_amc.h"

#include <openssl/err.h>

void atf_amc::cd_in_msg_Step() {
    // do nothing
}

void atf_amc::amctest_msgbuf_test0() {
    atf_amc::Msgbuf msgbuf;
    atf_amc::MsgHeader *msg = in_buf_GetMsg(msgbuf);
    vrfy_(msg == NULL);
}

void atf_amc::amctest_msgbuf_test1() {
    atf_amc::Msgbuf msgbuf;
    atf_amc::MsgHeader *msg;
    atf_amc::MsgHeader hdr(atf_amc::MsgType(1), atf_amc::MsgLength(4));
    in_buf_WriteAll(msgbuf, (u8*)&hdr, hdr.length);
    msg = in_buf_GetMsg(msgbuf);
    vrfy_(msg->type == hdr.type && msg->length == hdr.length);
    in_buf_SkipMsg(msgbuf);
    msg = in_buf_GetMsg(msgbuf);
    vrfy_(msg == NULL);
}

void atf_amc::amctest_msgbuf_test1_1() {
    atf_amc::Msgbuf msgbuf;
    atf_amc::MsgHeader *msg;
    atf_amc::MsgHeader hdr(atf_amc::MsgType(1), atf_amc::MsgLength(3));
    in_buf_WriteAll(msgbuf, (u8*)&hdr, hdr.length);
    msg = in_buf_GetMsg(msgbuf);
    vrfy_(msg == NULL);
}

void atf_amc::amctest_msgbuf_test1_2() {
    atf_amc::Msgbuf msgbuf;
    atf_amc::MsgHeader *msg;
    atf_amc::MsgHeader hdr(atf_amc::MsgType(1), atf_amc::MsgLength(4));
    in_buf_WriteAll(msgbuf, (u8*)&hdr, hdr.length);
    msg = in_buf_GetMsg(msgbuf);
    vrfyeq_((msg==NULL), false);
    in_buf_RemoveAll(msgbuf);
    msg = in_buf_GetMsg(msgbuf);
    vrfyeq_((msg==NULL), true);
}

void atf_amc::amctest_msgbuf_test2() {
    atf_amc::Msgbuf msgbuf;
    atf_amc::MsgHeader *msg;
    atf_amc::MsgHeader hdr(atf_amc::MsgType(1), atf_amc::MsgLength(4));
    in_buf_WriteAll(msgbuf, (u8*)&hdr, hdr.length);
    in_buf_WriteAll(msgbuf, (u8*)&hdr, hdr.length-1);
    msg = in_buf_GetMsg(msgbuf);
    vrfy_(msg->type == hdr.type && msg->length == hdr.length);
    in_buf_SkipMsg(msgbuf);
    msg = in_buf_GetMsg(msgbuf);
    vrfy_(msg == NULL);
    msgbuf.in_buf_eof = true;
    in_buf_GetMsg(msgbuf);
    vrfy_(msgbuf.in_buf_eof && !msgbuf.in_buf_msgvalid);
}

void atf_amc::amctest_msgbuf_test3() {
    atf_amc::Msgbuf msgbuf;
    atf_amc::MsgHeader *msg;
    atf_amc::MsgHeader hdr1(atf_amc::MsgType(1), atf_amc::MsgLength(4));
    atf_amc::MsgHeader hdr2(atf_amc::MsgType(2), atf_amc::MsgLength(4));
    atf_amc::MsgHeader hdr3(atf_amc::MsgType(3), atf_amc::MsgLength(4));
    in_buf_WriteAll(msgbuf, (u8*)&hdr1, hdr1.length);
    in_buf_WriteAll(msgbuf, (u8*)&hdr2, hdr2.length);
    in_buf_WriteAll(msgbuf, (u8*)&hdr3, hdr3.length);
    msg = in_buf_GetMsg(msgbuf);
    vrfy_(msg->type == hdr1.type && msg->length == hdr1.length);
    in_buf_SkipMsg(msgbuf);
    msg = in_buf_GetMsg(msgbuf);
    vrfy_(msg->type == hdr2.type && msg->length == hdr2.length);
    in_buf_SkipMsg(msgbuf);
    msg = in_buf_GetMsg(msgbuf);
    vrfy_(msg->type == hdr3.type && msg->length == hdr3.length);
    in_buf_SkipMsg(msgbuf);
}

void atf_amc::amctest_msgbuf_test4() {
    atf_amc::Msgbuf msgbuf;
    char buf[64+4];
    frep_(i,sizeof(buf)) buf[i] = i; // some pattern
    atf_amc::MsgHeader *msg;
    // first message - 4 bytes
    atf_amc::MsgHeader *hdr=new (buf) atf_amc::MsgHeader(atf_amc::MsgType(1), atf_amc::MsgLength(4));
    // second message - 64 bytes
    atf_amc::MsgHeader *hdr2=new (buf+4) atf_amc::MsgHeader(atf_amc::MsgType(2), atf_amc::MsgLength(64));
    in_buf_WriteAll(msgbuf, (u8*)hdr, 4); // write first message in full
    in_buf_WriteAll(msgbuf, (u8*)hdr2, 60); // write second message partially
    //
    msg = in_buf_GetMsg(msgbuf); // get first message
    vrfy_(msg);
    vrfyeq_(msg->type, hdr->type); //it should be OK
    vrfyeq_(msg->length, hdr->length); //it should be OK
    vrfyeq_(memcmp(msg, hdr, hdr->length), 0);
    in_buf_SkipMsg(msgbuf);//skip first message

    msg = in_buf_GetMsg(msgbuf);// try to access next message
    vrfyeq_((u64)msg, (u64)0);// message should not be there

    vrfy_(in_buf_WriteAll(msgbuf, ((u8*)hdr2)+60, 4));// write remainder of second message
    msg = in_buf_GetMsg(msgbuf);// try to access second message
    vrfy_(msg);
    vrfyeq_(msg->type, hdr2->type);// message is there
    vrfyeq_(msg->length, hdr2->length);// message is there
    vrfyeq_(memcmp(msg, hdr2, hdr2->length), 0);
    in_buf_SkipMsg(msgbuf);// skip second message
    msg = in_buf_GetMsg(msgbuf);// try to access third (non-existent) message
    vrfyeq_((u64)msg, (u64)0);// it shouldn't be there
}

void atf_amc::amctest_msgbuf_test5() {
    atf_amc::Msgbuf msgbuf;

    atf_amc::MsgHeader hdr;
    hdr.length.value = sizeof(hdr);
    in_buf_WriteAll(msgbuf, (u8*)&hdr, sizeof(hdr));// write a message into the buffer
    cd_in_msg_Insert(msgbuf);
    vrfyeq_(cd_in_msg_InLlistQ(msgbuf), true);
    atf_amc::MsgHeader *msg = in_buf_GetMsg(msgbuf);// access message
    vrfyeq_(msg !=NULL, true);// message must be there
    in_buf_SkipMsg(msgbuf);// skip it
    vrfyeq_(cd_in_msg_InLlistQ(msgbuf), true);// still readable
    msg = in_buf_GetMsg(msgbuf);// access message
    vrfyeq_(msg !=NULL, false);// message is not there
    vrfyeq_(cd_in_msg_InLlistQ(msgbuf), false);// must not be readable
}

void atf_amc::amctest_msgbuf_test6() {
    atf_amc::Msgbuf msgbuf;

    atf_amc::MsgHeader hdr;
    hdr.length.value = 1;
    in_buf_WriteAll(msgbuf, (u8*)&hdr, sizeof(hdr));// write a message into the buffer
    atf_amc::MsgHeader *msg = in_buf_GetMsg(msgbuf);// access message
    vrfyeq_(msg==NULL, true);// message must NOT be there
    vrfyeq_(msgbuf.in_buf_eof, true);// eof flag must be set
    vrfyeq_(msgbuf.in_buf_err.value != 0, true);// error flag must be set
}

void atf_amc::amctest_msgbuf_test7() {
    atf_amc::Msgbuf msgbuf;

    atf_amc::MsgHeader hdr;
    hdr.length.value = 65;
    in_buf_WriteAll(msgbuf, (u8*)&hdr, sizeof(hdr));// write a message into the buffer
    atf_amc::MsgHeader *msg = in_buf_GetMsg(msgbuf);// access message
    vrfyeq_(msg==NULL, true);// message must NOT be there
    vrfyeq_(msgbuf.in_buf_eof, true);// eof flag must be set
    vrfyeq_(msgbuf.in_buf_err.value != 0, true);// error flag must be set
}

void atf_amc::amctest_msgbuf_test8() {
    // set up a couple of pipes for testing msgbuf.
    // they will be used from here on to the end
    int pipefd[2];
    vrfy(pipe(pipefd) == 0, "pipe");
    algo::Fildes read_fd(pipefd[0]);
    algo::Fildes write_fd(pipefd[1]);
    (void)algo::SetBlockingMode(read_fd, false);
    (void)algo::SetBlockingMode(write_fd, false);

    atf_amc::Msgbuf msgbuf;
    in_buf_BeginRead(msgbuf, read_fd);// set up iohook
    // on some platforms (Windows) IoHookAdd marks the pipe readable up
    // front; normalize to the not-readable state the asserts below expect
    cd_in_msg_Remove(msgbuf);
    msgbuf.in_buf_iohook.nodelete=true;

    atf_amc::MsgHeader hdr;
    hdr.length.value = sizeof(hdr);
    vrfyeq_((u64)write(write_fd.value, &hdr, sizeof(hdr)), sizeof(hdr));// write to the write end of the pipe
    prlog("1");
    vrfyeq_(cd_in_msg_InLlistQ(msgbuf), false); // the buffer is not readable
    callback_Call(msgbuf.in_buf_iohook, msgbuf.in_buf_iohook);// call the iohook callback
    prlog("2");
    vrfyeq_(cd_in_msg_InLlistQ(msgbuf), true);// the buffer should have become readable

    atf_amc::MsgHeader *msg = in_buf_GetMsg(msgbuf);// access message
    vrfyeq_(msg !=NULL, true);// message must be there
    in_buf_SkipMsg(msgbuf);// skip it
    vrfyeq_((u64)in_buf_GetMsg(msgbuf), (u64)0);// access message -- this should return 0
    prlog("3");
    vrfyeq_(cd_in_msg_InLlistQ(msgbuf), false);// the buffer should have become NOT readable

    char drain;
    while (read(read_fd.value,&drain,1) > 0) {// read any remaining bytes out of the pipe
    }
}

void atf_amc::amctest_msgbuf_test9() {
    // set up a couple of pipes for testing msgbuf.
    // they will be used from here on to the end
    int pipefd[2];
    vrfy(pipe(pipefd) == 0, "pipe");
    algo::Fildes read_fd(pipefd[0]);
    algo::Fildes write_fd(pipefd[1]);
    (void)algo::SetBlockingMode(read_fd, false);
    (void)algo::SetBlockingMode(write_fd, false);

    atf_amc::Msgbuf msgbuf;
    in_buf_BeginRead(msgbuf, read_fd);// set up iohook
    msgbuf.in_buf_iohook.nodelete=true;

    char buf[64+4];
    frep_(i,sizeof(buf)) buf[i] = i; // some pattern
    new (buf) atf_amc::MsgHeader(atf_amc::MsgType(1), atf_amc::MsgLength(4)); // first message - 4 bytes
    new (buf+4) atf_amc::MsgHeader(atf_amc::MsgType(2), atf_amc::MsgLength(64)); // second message - 64 bytes
    int nmsg_read=0;
    for (int i=0; i<ssizeof(buf); i++) {
        vrfyeq_((u64)write(write_fd.value, buf+i, 1), (u64)1);// write 1 byte
        nmsg_read += in_buf_GetMsg(msgbuf) != NULL;
        in_buf_SkipMsg(msgbuf);
    }
    vrfyeq_(msgbuf.in_buf_eof, false);
    vrfyeq_(msgbuf.in_buf_err.value, (u32)0); //  no error
    vrfyeq_(nmsg_read, 2); //  two messages should have been read
    char drain;
    while (read(read_fd.value,&drain,1) > 0) {// read any remaining bytes out of the pipe
    }
}

void atf_amc::amctest_msgbuf_test10() {
    // set up a couple of pipes for testing msgbuf.
    // they will be used from here on to the end
    int pipefd[2];
    vrfy(pipe(pipefd) == 0, "pipe");
    algo::Fildes read_fd(pipefd[0]);
    algo::Fildes write_fd(pipefd[1]);
    (void)algo::SetBlockingMode(read_fd, false);
    (void)algo::SetBlockingMode(write_fd, false);

    atf_amc::Msgbuf msgbuf;
    in_buf_BeginRead(msgbuf, read_fd);// set up iohook
    msgbuf.in_buf_iohook.nodelete=true;

    char buf[64];
    memset(buf,0,sizeof(buf));
    bool msg_valid = false;
    int msg_size = 0;
    int nmsg_written = 0;
    int nmsg_read = 0;
    int msg_offset = 0;
    bool phase1 = true;
    bool phase2 = true;
    bool phase3 = true;
    srandom(12346);// fixed seed: the walk below is deterministic
    while (nmsg_written < 10000 || nmsg_read < nmsg_written) {
        // rarely switch phases -- this forces system to visit different states
        if (algo::i32_WeakRandom(100) < 5) phase1 = !phase1;
        if (algo::i32_WeakRandom(100) < 5) phase2 = !phase2;
        if (algo::i32_WeakRandom(100) < 5) phase3 = !phase3;
        phase1 &= nmsg_written < 10000;
        // phase 1: stuff messages into pipe
        if (phase1) {
            if (!msg_valid) {
                msg_size = i32_Max(algo::i32_WeakRandom(sizeof(buf)-1), 4);
                // randomly sized message
                new (buf) atf_amc::MsgHeader(atf_amc::MsgType(nmsg_written), atf_amc::MsgLength(msg_size));
                msg_valid = true;
                msg_offset=0;
            }
            if (msg_valid) {
                int nwrite = i32_Min(msg_size-msg_offset, algo::i32_WeakRandom(sizeof(buf)-1));
                int written=write(write_fd.value, buf+msg_offset, nwrite);
                if (written>0) {
                    msg_offset += written;
                    msg_valid = msg_offset==msg_size ? false : msg_valid;
                    nmsg_written += msg_offset == msg_size;
                }
            }
        }
        // phase2: read messages into buffer
        if (phase2) {
            callback_Call(msgbuf.in_buf_iohook, msgbuf.in_buf_iohook);
        }

        // phase3: read messages from buffer
        if (phase3 && cd_in_msg_InLlistQ(msgbuf)) {
            atf_amc::MsgHeader *hdr = in_buf_GetMsg(msgbuf);
            if (hdr) {
                vrfyeq_(hdr->type, nmsg_read % 65536);
            }
            vrfy_(!msgbuf.in_buf_eof);
            nmsg_read += hdr != NULL;
            in_buf_SkipMsg(msgbuf);
        }
    }

    vrfyeq_(msgbuf.in_buf_eof, false);

    char drain;
    while (read(read_fd.value,&drain,1) > 0) {// read any remaining bytes out of the pipe
    }
}

void atf_amc::amctest_msgbuf_extra_test() {
    atf_amc::Msgbuf msgbuf;
    atf_amc::MsgHdrLT hdr1(1,'A');
    atf_amc::MsgHdrLT hdr2(1,'B');
    atf_amc::MsgHdrLT hdr3(1,'O');
    out_extra_WriteMsg(msgbuf, hdr1);
    out_extra_WriteMsg(msgbuf, hdr2);
    out_extra_WriteMsg(msgbuf, hdr3);
    algo::memptr msgs(msgbuf.out_extra_elems, msgbuf.out_extra_end);
    // test the curs
    i32 cnt = 0;
    ind_beg(atf_amc::MsgHdrLT_curs,msg,msgs) {
        ++cnt;
        switch (cnt) {
            break; case 1: vrfyeq(msg->type,hdr1.type,"msg.1"); vrfyeq(msg->len,hdr1.len,"msg.1");
            break; case 2: vrfyeq(msg->type,hdr2.type,"msg.2"); vrfyeq(msg->len,hdr2.len,"msg.2");
            break; case 3: vrfyeq(msg->type,hdr3.type,"msg.3"); vrfyeq(msg->len,hdr3.len,"msg.3");
        }
    }ind_end;
    vrfyeq_(cnt, 3);
    in_extra_WriteAll(msgbuf, msgbuf.out_extra_elems, msgbuf.out_extra_end);
    atf_amc::MsgHdrLT *msg;
    msg = in_extra_GetMsg(msgbuf);
    vrfy(msg,"msg.1");
    vrfyeq(msg->type,hdr1.type,"msg.1");
    vrfyeq(msg->len,hdr1.len,"msg.1");
    in_extra_SkipMsg(msgbuf);
    msg = in_extra_GetMsg(msgbuf);
    vrfy(msg,"msg.2");
    vrfyeq(msg->type,hdr2.type,"msg.2");
    vrfyeq(msg->len,hdr2.len,"msg.2");
    in_extra_SkipMsg(msgbuf);
    msg = in_extra_GetMsg(msgbuf);
    vrfy(msg,"msg.3");
    vrfyeq(msg->type,hdr3.type,"msg.3");
    vrfyeq(msg->len,hdr3.len,"msg.3");
    in_extra_SkipMsg(msgbuf);
    msg = in_extra_GetMsg(msgbuf);
    vrfy_(msg == nullptr);
}

void atf_amc::amctest_linebuf_test1() {
    atf_amc::Linebuf linebuf;
    strptr line = in_GetMsg(linebuf);
    vrfyeq_((u64)line.elems, (u64)NULL);
}

void atf_amc::amctest_linebuf_test2() {
    atf_amc::Linebuf linebuf;
    in_WriteAll(linebuf, (u8*)"abcd\n", 5);
    strptr line = in_GetMsg(linebuf);
    vrfyeq_(line, strptr("abcd"));
    in_SkipMsg(linebuf);
}

void atf_amc::amctest_linebuf_test3() {
    atf_amc::Linebuf linebuf;
    in_WriteAll(linebuf, (u8*)"abcd", 4);
    strptr line = in_GetMsg(linebuf);
    vrfyeq_((u64)line.elems, (u64)NULL);
    in_SkipMsg(linebuf);
    in_WriteAll(linebuf, (u8*)"\n", 1);
    line = in_GetMsg(linebuf);
    vrfyeq_(line, strptr("abcd"));
    in_SkipMsg(linebuf);
}

void atf_amc::amctest_linebuf_test4() {
    atf_amc::Linebuf linebuf;
    in_WriteAll(linebuf,(u8*)"\n",1);
    strptr line = in_GetMsg(linebuf);
    vrfyeq_(line, strptr(""));
    in_SkipMsg(linebuf);
}

void atf_amc::amctest_linebuf_test5() {
    atf_amc::Linebuf linebuf;
    for(int i = 0; i < 1000; i++) {
        in_WriteAll(linebuf,(u8*)" ",1);
    }
    strptr line = in_GetMsg(linebuf);
    vrfyeq_(line.elems==NULL, true);
    vrfyeq_(linebuf.in_err.value!=0, true);
    vrfyeq_(linebuf.in_eof, true);
}

void atf_amc::amctest_bytebuf_test1() {
    atf_amc::Bytebuf bytebuf;
    strptr line = in_GetMsg(bytebuf);
    vrfyeq_(line, strptr("",0));
}

void atf_amc::amctest_bytebuf_test2() {
    atf_amc::Bytebuf bytebuf;
    in_WriteAll(bytebuf, (u8*)"abcd", 4);
    strptr line = in_GetMsg(bytebuf);
    vrfyeq_(line, strptr("abcd",4));
    in_SkipBytes(bytebuf, 1);// skip 1
    line = in_GetMsg(bytebuf);
    vrfyeq_(line, strptr("bcd",3));
    in_SkipBytes(bytebuf, 5);// skip too many
    line = in_GetMsg(bytebuf);
    vrfyeq_(line, strptr("",0));
}

void atf_amc::amctest_bytebuf_dyn_test1() {
    atf_amc::BytebufDyn bytebuf;
    vrfy_(in_Max(bytebuf)==0);
    vrfy_(in_WriteAll(bytebuf, (u8*)"abcd", 4)==false);// doesn't have a buffer

    in_Realloc(bytebuf, 10);
    vrfy_(in_Max(bytebuf)==10);// added buffer space

    vrfy_(in_WriteAll(bytebuf, (u8*)"abcd", 4));

    in_Realloc(bytebuf, 3);
    vrfy_(in_Max(bytebuf)==4);// won't lose data

    strptr line = in_GetMsg(bytebuf);
    vrfyeq_(line, strptr("abcd",4));
    in_SkipBytes(bytebuf, 1);// skip 1
    line = in_GetMsg(bytebuf);
    vrfyeq_(line, strptr("bcd",3));
    in_SkipBytes(bytebuf, 5);// skip too many
    line = in_GetMsg(bytebuf);
    vrfyeq_(line, strptr("",0));
}

// Custom framer: 4 bytes at a time, or, when _db.custom_msglen is set, a frame of that
// length with a 4-byte header, as a scanner that reads a peer's length field does.
void atf_amc::in_custom_ScanMsg(atf_amc::Msgbuf &msgbuf) {
    i64 msglen = _db.custom_msglen != 0 ? _db.custom_msglen : 4;
    in_custom_BindMsg(msgbuf, msglen, 4);
}

// Check that the generated buffer bounds the length a hand scanner reports.
// 1. Write 10 bytes and make the scanner report 20; check that GetMsg returns no
//    message and leaves the buffer open.
// 2. Make the scanner report 4 again; check that the message is served.
// 3. On a fresh buffer, make it report more than the buffer holds; check that GetMsg
//    waits with the buffer open, and that it serves the message once the buffer grows
//    to the length and the bytes arrive, as a gateway grows a buffer with a frame's bytes.
// 4. Make it report -1 on a fresh buffer; check the same, with EBADMSG.
// 5. Make it report 2, below its 4-byte header, on a fresh buffer; check that GetMsg
//    returns no message and ends the buffer with EBADMSG, where a frame of 2 bytes would
//    lose the frame alignment.
// 6. Force msgvalid with a msglen past the bytes held and call SkipMsg; check that the
//    read cursor stays put and that the buffer ends with EBADMSG.
void atf_amc::amctest_FbufScanBound() {
    atf_amc::Msgbuf msgbuf;
    in_custom_WriteAll(msgbuf,(u8*)"abcdefghij",10);
    _db.custom_msglen = 20;
    vrfyeq_(in_custom_GetMsg(msgbuf).n_elems, 0);
    vrfy_(!msgbuf.in_custom_eof);
    _db.custom_msglen = 0;
    vrfyeq_(in_custom_GetMsg(msgbuf), algo::strptr("abcd"));
    in_custom_SkipMsg(msgbuf);

    atf_amc::Msgbuf msgbuf_grow;
    in_custom_WriteAll(msgbuf_grow,(u8*)"abcdefghij",10);
    i32 want = in_custom_Max(msgbuf_grow) + 1;
    _db.custom_msglen = want;
    vrfyeq_(in_custom_GetMsg(msgbuf_grow).n_elems, 0);
    vrfy_(!msgbuf_grow.in_custom_eof);
    in_custom_Realloc(msgbuf_grow, want);
    tempstr fill;
    algo::ch_AllocNVal(fill, want - 10, 'x');
    in_custom_WriteAll(msgbuf_grow, (u8*)fill.ch_elems, ch_N(fill));
    vrfyeq_(in_custom_GetMsg(msgbuf_grow).n_elems, want);

    atf_amc::Msgbuf msgbuf_neg;
    in_custom_WriteAll(msgbuf_neg,(u8*)"abcdefghij",10);
    _db.custom_msglen = -1;
    vrfyeq_(in_custom_GetMsg(msgbuf_neg).n_elems, 0);
    vrfy_(msgbuf_neg.in_custom_eof);
    vrfy_(msgbuf_neg.in_custom_err == algo::FromErrno(EBADMSG));

    atf_amc::Msgbuf msgbuf_short;
    in_custom_WriteAll(msgbuf_short,(u8*)"abcdefghij",10);
    _db.custom_msglen = 2;
    vrfyeq_(in_custom_GetMsg(msgbuf_short).n_elems, 0);
    vrfy_(msgbuf_short.in_custom_eof);
    vrfy_(msgbuf_short.in_custom_err == algo::FromErrno(EBADMSG));
    _db.custom_msglen = 0;

    atf_amc::Msgbuf msgbuf_skip;
    in_custom_WriteAll(msgbuf_skip,(u8*)"abcdefghij",10);
    msgbuf_skip.in_custom_msgvalid = true; // ignore:hand_msgvalid -- breaks the invariant SkipMsg checks
    msgbuf_skip.in_custom_msglen = 1000;
    in_custom_SkipMsg(msgbuf_skip);
    vrfyeq_(msgbuf_skip.in_custom_start, 0);
    vrfy_(msgbuf_skip.in_custom_eof);
    vrfy_(msgbuf_skip.in_custom_err == algo::FromErrno(EBADMSG));
}

void atf_amc::amctest_msgbuf_custom() {
    atf_amc::Msgbuf msgbuf;
    // try custom framer
    in_custom_WriteAll(msgbuf,(u8*)"abcdefghij",10);
    vrfyeq_(in_custom_GetMsg(msgbuf), algo::strptr("abcd"));
    vrfyeq_(in_custom_GetMsg(msgbuf), algo::strptr("abcd"));
    in_custom_SkipMsg(msgbuf);
    vrfyeq_(in_custom_GetMsg(msgbuf), algo::strptr("efgh"));
    in_custom_SkipMsg(msgbuf);
    vrfyeq_(in_custom_GetMsg(msgbuf), algo::strptr(""));
    in_custom_WriteAll(msgbuf,(u8*)"kl",2);
    vrfyeq_(in_custom_GetMsg(msgbuf), algo::strptr("ijkl"));
    in_custom_SkipMsg(msgbuf);

    // try SkipBytes instead of SkipMsg
    in_custom_WriteAll(msgbuf,(u8*)"abcdefghij",10);
    vrfyeq_(in_custom_GetMsg(msgbuf), algo::strptr("abcd"));
    in_custom_SkipBytes(msgbuf,1);
    vrfyeq_(in_custom_GetMsg(msgbuf), algo::strptr("bcde"));
    in_custom_SkipBytes(msgbuf,1);
    vrfyeq_(in_custom_GetMsg(msgbuf), algo::strptr("cdef"));
}

// --------------------------------------------------------------------------------

// Read-direction fbuf on a global (FDb) ctype: buffer state and trace counters
// live on _db, and every generated member access goes through it.
void atf_amc::amctest_FbufGlobalRead() {
    atf_amc::in_fb_RemoveAll();
    u64 byte0 = atf_amc::_db.in_fb_n_read_byte;
    u64 msg0  = atf_amc::_db.in_fb_n_read_msg;
    vrfy_(atf_amc::in_fb_WriteAll((u8*)"hello", 5));
    algo::aryptr<char> msg = atf_amc::in_fb_GetMsg();
    vrfyeq_(msg.n_elems, 5);
    atf_amc::in_fb_SkipMsg();
    vrfyeq_(atf_amc::_db.in_fb_n_read_byte - byte0, u64(5));
    vrfyeq_(atf_amc::_db.in_fb_n_read_msg - msg0, u64(1));
    vrfy_(atf_amc::in_fb_GetMsg().elems == NULL);
}

// --------------------------------------------------------------------------------

// Write-direction fbuf on a global (FDb) ctype:
// WriteAll counts written bytes and messages on _db.
void atf_amc::amctest_FbufGlobalWrite() {
    atf_amc::out_fb_RemoveAll();
    u64 byte0 = atf_amc::_db.out_fb_n_write_byte;
    u64 msg0  = atf_amc::_db.out_fb_n_write_msg;
    vrfy_(atf_amc::out_fb_WriteAll((u8*)"hello", 5));
    vrfyeq_(atf_amc::out_fb_N(), 5);
    vrfyeq_(atf_amc::_db.out_fb_n_write_byte - byte0, u64(5));
    vrfyeq_(atf_amc::_db.out_fb_n_write_msg - msg0, u64(1));
}

// --------------------------------------------------------------------------------

// Out-direction flow control: the space condition.  A producer writing into a
// full out buffer has no event to wait for, and a loop that re-judges a condition
// it cannot bring about keeps the process awake through a congestion episode.
// The room appears in one place, the drain, so the drain announces it.  An out
// fbuf latches a congested flag on the write side at three quarters full and arms
// the space condition once the buffer falls back to one quarter.
void atf_amc::amctest_FbufSpaceDrain() {
    atf_amc::FCondtest &condtest = atf_amc::condtest_Alloc();
    vrfy_(atf_amc::condtest_XrefMaybe(condtest));
    u8 fill[64];// the buffer's own capacity: a structural bound, not a guess
    memset(fill, 'x', sizeof(fill));
    i32 max = atf_amc::out_buf_Max(condtest);
    vrfyeq_(max, 64);
    vrfy_(!atf_amc::cd_condtest_space_InLlistQ(condtest));
    // below the high-water mark: no congestion, so nothing to wake
    vrfy_(atf_amc::out_buf_WriteAll(condtest, fill, 40));
    vrfyeq_(atf_amc::out_buf_N(condtest), 40);
    vrfy_(!condtest.out_buf_congested);
    // crossing three quarters latches congestion; the space condition is the
    // drain's to announce, so membership does not follow the write
    vrfy_(atf_amc::out_buf_WriteAll(condtest, fill, 10));
    vrfy_(condtest.out_buf_congested);
    vrfy_(!atf_amc::cd_condtest_space_InLlistQ(condtest));
    // a partial drain that stays above one quarter is not yet room
    atf_amc::out_buf_SkipBytes(condtest, 20);
    vrfyeq_(atf_amc::out_buf_N(condtest), 30);
    vrfy_(condtest.out_buf_congested);
    vrfy_(!atf_amc::cd_condtest_space_InLlistQ(condtest));
    // falling to the low-water mark clears the latch and arms the producer
    atf_amc::out_buf_SkipBytes(condtest, 20);
    vrfyeq_(atf_amc::out_buf_N(condtest), 10);
    vrfy_(!condtest.out_buf_congested);
    vrfy_(atf_amc::cd_condtest_space_InLlistQ(condtest));
    vrfyeq_(atf_amc::cd_condtest_space_N(), 1);
    // the queue is armed on the rising edge only (rem:N), so draining further
    // neither re-arms nor releases it -- the consumer owns the removal
    atf_amc::out_buf_SkipBytes(condtest, 10);
    vrfyeq_(atf_amc::out_buf_N(condtest), 0);
    vrfy_(atf_amc::cd_condtest_space_InLlistQ(condtest));
    atf_amc::cd_condtest_space_Remove(condtest);
    // a write refused outright latches too: the message fits the buffer's
    // capacity, so the producer has room to wait for
    vrfy_(atf_amc::out_buf_WriteAll(condtest, fill, 64));
    vrfy_(!atf_amc::out_buf_WriteAll(condtest, fill, 8));
    vrfy_(condtest.out_buf_congested);
    atf_amc::out_buf_SkipBytes(condtest, 64);
    vrfy_(atf_amc::cd_condtest_space_InLlistQ(condtest));
    atf_amc::cd_condtest_space_Remove(condtest);
    // A block reserved in place is a write too: a refused reservation latches below the high-water
    // mark as a refused write does, and the same drain arms the producer.
    vrfy_(atf_amc::out_buf_BeginAlloc(condtest, 40) != NULL);
    vrfy_(!condtest.out_buf_congested);
    vrfy_(atf_amc::out_buf_BeginAlloc(condtest, 30) == NULL);
    vrfy_(condtest.out_buf_congested);
    atf_amc::out_buf_SkipBytes(condtest, 40);
    vrfy_(!condtest.out_buf_congested);
    vrfy_(atf_amc::cd_condtest_space_InLlistQ(condtest));
    atf_amc::cd_condtest_space_Remove(condtest);
    atf_amc::condtest_Delete(condtest);
}

// --------------------------------------------------------------------------------

// Discarding a congested out buffer is a drain: the room appears all at once, so
// the producer parked on the space condition wakes.
void atf_amc::amctest_FbufSpaceRemoveAll() {
    atf_amc::FCondtest &condtest = atf_amc::condtest_Alloc();
    vrfy_(atf_amc::condtest_XrefMaybe(condtest));
    u8 fill[64];// the buffer's own capacity: a structural bound, not a guess
    memset(fill, 'x', sizeof(fill));
    vrfy_(atf_amc::out_buf_WriteAll(condtest, fill, 60));
    vrfy_(condtest.out_buf_congested);
    vrfy_(!atf_amc::cd_condtest_space_InLlistQ(condtest));
    atf_amc::out_buf_RemoveAll(condtest);
    vrfyeq_(atf_amc::out_buf_N(condtest), 0);
    vrfy_(!condtest.out_buf_congested);
    vrfy_(atf_amc::cd_condtest_space_InLlistQ(condtest));
    // an uncongested buffer has no producer waiting, so discarding it arms
    // nothing
    atf_amc::cd_condtest_space_Remove(condtest);
    vrfy_(atf_amc::out_buf_WriteAll(condtest, fill, 10));
    vrfy_(!condtest.out_buf_congested);
    atf_amc::out_buf_RemoveAll(condtest);
    vrfy_(!atf_amc::cd_condtest_space_InLlistQ(condtest));
    atf_amc::condtest_Delete(condtest);
}

// --------------------------------------------------------------------------------

// Fill an out buffer by reserve writes past its 256-byte ceiling, and check that
// the ceiling bounds the backlog, not one answer:
// 1. Write 100 bytes, then 300 more, by WriteReserve.
// 2. Check that both are in, 400 bytes, and the buffer is open.
// 3. Write 8 more bytes by WriteReserve.
// 4. Check that the buffer still holds 400 bytes, is at eof, records ENOBUFS,
//    and armed its eof condition.
// 5. Drain 300 bytes, so that a small block fits the space again.
// 6. Write 8 bytes by WriteAll, BeginAlloc and WriteReserve in turn.
// 7. Check that every one is refused and the buffer still holds 100 bytes.
void atf_amc::amctest_FbufCeiling() {
    atf_amc::FCondtest &condtest = atf_amc::condtest_Alloc();
    vrfy_(atf_amc::condtest_XrefMaybe(condtest));
    u8 fill[512];// past the ceiling by one answer: a structural bound, not a guess
    memset(fill, 'x', sizeof(fill));
    atf_amc::out_buf_WriteReserve(condtest, fill, 100);
    atf_amc::out_buf_WriteReserve(condtest, fill, 300);
    vrfyeq_(atf_amc::out_buf_N(condtest), 400);
    vrfy_(!condtest.out_buf_eof);
    vrfy_(condtest.out_buf_err == algo::Errcode());
    vrfy_(!atf_amc::cd_condtest_eof_InLlistQ(condtest));
    atf_amc::out_buf_WriteReserve(condtest, fill, 8);
    vrfyeq_(atf_amc::out_buf_N(condtest), 400);
    vrfy_(condtest.out_buf_eof);
    vrfy_(condtest.out_buf_err == algo::FromErrno(ENOBUFS));
    vrfy_(atf_amc::cd_condtest_eof_InLlistQ(condtest));
    atf_amc::out_buf_SkipBytes(condtest, 300);
    vrfyeq_(atf_amc::out_buf_N(condtest), 100);
    vrfy_(!atf_amc::out_buf_WriteAll(condtest, fill, 8));
    vrfy_(atf_amc::out_buf_BeginAlloc(condtest, 8) == NULL);
    atf_amc::out_buf_WriteReserve(condtest, fill, 8);
    vrfyeq_(atf_amc::out_buf_N(condtest), 100);
    atf_amc::cd_condtest_eof_Remove(condtest);
    atf_amc::cd_condtest_space_Remove(condtest);
    atf_amc::condtest_Delete(condtest);
}

// --------------------------------------------------------------------------------

// Reserve blocks in an out buffer by BeginAllocReserve, the path of a formatted
// answer, and check that the ceiling closes it as it closes WriteReserve:
// 1. Reserve 300 bytes, one answer past the 256-byte ceiling.
// 2. Check that the block is granted and the buffer is open.
// 3. Reserve 8 more bytes.
// 4. Check that the block is refused, the buffer still holds 300 bytes, is at
//    eof, records ENOBUFS, and armed its eof condition.
void atf_amc::amctest_FbufCeilingAlloc() {
    atf_amc::FCondtest &condtest = atf_amc::condtest_Alloc();
    vrfy_(atf_amc::condtest_XrefMaybe(condtest));
    vrfy_(atf_amc::out_buf_BeginAllocReserve(condtest, 300) != NULL);
    vrfyeq_(atf_amc::out_buf_N(condtest), 300);
    vrfy_(!condtest.out_buf_eof);
    vrfy_(atf_amc::out_buf_BeginAllocReserve(condtest, 8) == NULL);
    vrfyeq_(atf_amc::out_buf_N(condtest), 300);
    vrfy_(condtest.out_buf_eof);
    vrfy_(condtest.out_buf_err == algo::FromErrno(ENOBUFS));
    vrfy_(atf_amc::cd_condtest_eof_InLlistQ(condtest));
    atf_amc::cd_condtest_eof_Remove(condtest);
    atf_amc::cd_condtest_space_Remove(condtest);
    atf_amc::condtest_Delete(condtest);
}

// --------------------------------------------------------------------------------

// Fill an out buffer that has a descriptor and an outflow ready list to the
// 256-byte ceiling, and check that the close arms the ready list itself, because
// a peer that stops reading never makes its descriptor writable again:
// 1. Write 300 bytes by WriteReserve, and take the buffer off the ready list.
// 2. Write 8 more bytes by WriteReserve.
// 3. Check that the buffer is at eof, records ENOBUFS, and is on the ready
//    list again.
void atf_amc::amctest_FbufCeilingReady() {
    atf_amc::Sslbuf sslbuf;
    u8 fill[300];// one answer past the ceiling: a structural bound, not a guess
    memset(fill, 'x', sizeof(fill));
    atf_amc::out_WriteReserve(sslbuf, fill, 300);
    vrfyeq_(atf_amc::out_N(sslbuf), 300);
    atf_amc::cd_sslbuf_out_Remove(sslbuf);
    atf_amc::out_WriteReserve(sslbuf, fill, 8);
    vrfyeq_(atf_amc::out_N(sslbuf), 300);
    vrfy_(sslbuf.out_eof);
    vrfy_(sslbuf.out_err == algo::FromErrno(ENOBUFS));
    vrfy_(atf_amc::cd_sslbuf_out_InLlistQ(sslbuf));
    atf_amc::cd_sslbuf_out_Remove(sslbuf);
}

// --------------------------------------------------------------------------------

// Grow an out buffer past its 64-byte reserve, and check that congestion is
// judged against the reserve and that a drained buffer returns to it:
// 1. Write 100 bytes by WriteReserve.
// 2. Check that the buffer grew and is congested.
// 3. Drain 60 bytes, and check that the buffer is still congested and grown.
// 4. Drain the last 40 bytes.
// 5. Check that the drain cleared the latch, armed the space condition, and
//    returned the allocation to 64 bytes.
// 6. Write 200 bytes by WriteReserve, then discard them with RemoveAll.
// 7. Check that the discard also returns the allocation to 64 bytes.
void atf_amc::amctest_FbufShrink() {
    atf_amc::FCondtest &condtest = atf_amc::condtest_Alloc();
    vrfy_(atf_amc::condtest_XrefMaybe(condtest));
    u8 fill[256];// the buffer's ceiling: a structural bound, not a guess
    memset(fill, 'x', sizeof(fill));
    atf_amc::out_buf_WriteReserve(condtest, fill, 100);
    vrfyeq_(atf_amc::out_buf_N(condtest), 100);
    vrfy_(atf_amc::out_buf_Max(condtest) > 64);
    vrfy_(condtest.out_buf_congested);
    atf_amc::out_buf_SkipBytes(condtest, 60);
    vrfy_(condtest.out_buf_congested);
    vrfy_(atf_amc::out_buf_Max(condtest) > 64);
    atf_amc::out_buf_SkipBytes(condtest, 40);
    vrfy_(!condtest.out_buf_congested);
    vrfy_(atf_amc::cd_condtest_space_InLlistQ(condtest));
    vrfyeq_(atf_amc::out_buf_Max(condtest), 64);
    atf_amc::cd_condtest_space_Remove(condtest);
    atf_amc::out_buf_WriteReserve(condtest, fill, 200);
    vrfy_(atf_amc::out_buf_Max(condtest) > 64);
    atf_amc::out_buf_RemoveAll(condtest);
    vrfyeq_(atf_amc::out_buf_Max(condtest), 64);
    atf_amc::cd_condtest_space_Remove(condtest);
    atf_amc::condtest_Delete(condtest);
}

// --------------------------------------------------------------------------------

// Trim a read buffer that grew past its 64-byte reserve:
// 1. Grow the buffer to 4096 bytes and write 100 bytes into it.
// 2. Check that Trim keeps the allocation while the buffer holds bytes.
// 3. Skip the 100 bytes, and check that Skip alone keeps the allocation, so a handler may
//    hold a pointer into the buffer until the caller trims.
// 4. Trim, and check that the allocation is back at 64 bytes and the buffer is empty.
void atf_amc::amctest_FbufTrim() {
    atf_amc::Bytebuf bytebuf;
    u8 fill[100];
    memset(fill, 'x', sizeof(fill));
    vrfyeq_(atf_amc::in_Reserve(bytebuf), 64);
    atf_amc::in_Realloc(bytebuf, 4096);
    atf_amc::in_WriteAll(bytebuf, fill, sizeof(fill));
    atf_amc::in_Trim(bytebuf);
    vrfyeq_(atf_amc::in_Max(bytebuf), 4096);
    atf_amc::in_SkipBytes(bytebuf, 100);
    vrfyeq_(atf_amc::in_Max(bytebuf), 4096);
    atf_amc::in_Trim(bytebuf);
    vrfyeq_(atf_amc::in_Max(bytebuf), 64);
    vrfyeq_(atf_amc::in_N(bytebuf), 0);
}

// --------------------------------------------------------------------------------

// Write blocks into a buffer whose cursor sits 10 bytes below INT32_MAX, where the
// cursor plus the block overflows an i32, and check that each write shifts to the front:
// 1. Grow the buffer to INT32_MAX bytes, and put both cursors 10 bytes below its end,
//    so the buffer holds no bytes.
// 2. Write 100 bytes by WriteAll.
// 3. Check that the write succeeded, and that the buffer holds the 100 bytes at the front.
// 4. Put both cursors 10 bytes below the end again, and reserve 100 bytes by BeginAlloc.
// 5. Check that the block is at the front of the buffer and the buffer holds 100 bytes.
void atf_amc::amctest_FbufOffsetOverflow() {
    atf_amc::Bytebuf bytebuf;
    u8 fill[100];
    memset(fill, 'x', sizeof(fill));
    // the allocation is virtual: the test touches its first page and nothing past it
    atf_amc::in_Realloc(bytebuf, INT32_MAX);
    vrfyeq_(atf_amc::in_Max(bytebuf), INT32_MAX);
    bytebuf.in_start = INT32_MAX - 10;
    bytebuf.in_end = INT32_MAX - 10;
    vrfy_(atf_amc::in_WriteAll(bytebuf, fill, sizeof(fill)));
    vrfyeq_(bytebuf.in_start, 0);
    vrfyeq_(bytebuf.in_end, 100);
    vrfyeq_(bytebuf.in_elems[99], 'x');
    bytebuf.in_start = INT32_MAX - 10;
    bytebuf.in_end = INT32_MAX - 10;
    void *block = atf_amc::in_BeginAlloc(bytebuf, 100);
    vrfy_(block == bytebuf.in_elems);
    vrfyeq_(atf_amc::in_N(bytebuf), 100);
}

// --------------------------------------------------------------------------------

// Grow an lpool-backed buffer to 2 MiB and trim it, once with the block recorded as a
// huge-route range and once without, and check that the generated FreeBlock keeps the
// pages of the first and gives back the pages of the second.  The record is the one the
// base allocator writes when it maps a block on hugetlb pages, so the test judges the
// skip on any host, huge pages or not.
// 1. Grow the buffer to 2 MiB, and record the block's range in sbrk's huge-range record.
// 2. Trim the drained buffer.  Check that n_release_skip rose by one, that
//    n_release_page held, and that the buffer is back at its reserve.  Remove the record.
// 3. Grow the buffer to 2 MiB again and trim it.  Check that n_release_page rose by one
//    and that n_release_skip held.
void atf_amc::amctest_FbufHugeRelease() {
    atf_amc::Lpoolbuf lpoolbuf;
    i32 size = 2 * 1024 * 1024;
    // 1. a block the record names as huge
    atf_amc::in_Realloc(lpoolbuf, size);
    vrfyeq_(atf_amc::in_Max(lpoolbuf), size);
    u32 n = algo_lib::_db.sbrk_n_hugerange;
    vrfy_(n < 256);
    algo_lib::_db.sbrk_hugelo[n] = u64(lpoolbuf.in_elems);
    algo_lib::_db.sbrk_hugehi[n] = u64(lpoolbuf.in_elems) + u64(size);
    algo_lib::_db.sbrk_n_hugerange = n + 1;
    u64 page0 = algo_lib::_db.trace.n_release_page;
    u64 skip0 = algo_lib::_db.trace.n_release_skip;
    // 2. the trim keeps the huge block's pages
    atf_amc::in_Trim(lpoolbuf);
    u64 page1 = algo_lib::_db.trace.n_release_page;
    u64 skip1 = algo_lib::_db.trace.n_release_skip;
    algo_lib::_db.sbrk_n_hugerange = n;
    vrfyeq_(atf_amc::in_Max(lpoolbuf), atf_amc::in_Reserve(lpoolbuf));
    vrfyeq_(skip1 - skip0, u64(1));
    vrfyeq_(page1 - page0, u64(0));
    // 3. an ordinary block gives its pages back
    atf_amc::in_Realloc(lpoolbuf, size);
    vrfyeq_(atf_amc::in_Max(lpoolbuf), size);
    atf_amc::in_Trim(lpoolbuf);
    vrfyeq_(algo_lib::_db.trace.n_release_page - page1, u64(1));
    vrfyeq_(algo_lib::_db.trace.n_release_skip - skip1, u64(0));
}

// --------------------------------------------------------------------------------

// Return this process's resident set in bytes, from the VmRSS line of /proc/self/status;
// 0 when the line is missing.
static i64 SelfRssBytes() {
    i64 ret = 0;
    tempstr text = algo::FileToString("/proc/self/status", algo::FileFlags());
    ind_beg(algo::Line_curs, line, text) {
        if (StartsWithQ(line, "VmRSS:")) {
            ret = algo::ParseI64(algo::Pathcomp(Trimmed(algo::ch_RestFrom(line, 6)), " LL"), 0) * 1024;
        }
    }ind_end;
    return ret;
}

// Grow an lpool-backed buffer to 2 MiB, write every byte, and trim it, and check that the
// resident set falls by the block less one page.  The lpool takes a 2 MiB block from sbrk,
// which advises its mappings onto transparent huge pages, so on a host whose THP mode is
// madvise or always the block may sit on one huge page.  FreeBlock leaves the block's first
// page out of the release, since the pool's free-list link lands there: advising it too
// would let the link write fault in a fresh huge page, and the resident set would not fall.
// 1. Grow the buffer to 2 MiB and write every byte, so each page is resident.
// 2. Read the resident set.  Trim the drained buffer, and read the resident set again.
// 3. When the block lies on the hugetlb route (sbrk_HugeQ), which keeps its pages, stop.
//    Else check that n_release_page rose by one, and on Linux, the platform with
//    /proc/self/status, that the resident set fell by at least 1.5 MiB.
void atf_amc::amctest_FbufReleaseRss() {
#ifdef __linux__
    bool rss_known = true;
#else
    bool rss_known = false;
#endif
    atf_amc::Lpoolbuf lpoolbuf;
    i32 size = 2 * 1024 * 1024;
    atf_amc::in_Realloc(lpoolbuf, size);
    vrfyeq_(atf_amc::in_Max(lpoolbuf), size);
    memset(lpoolbuf.in_elems, 'x', size_t(size));
    bool huge = algo_lib::sbrk_HugeQ(lpoolbuf.in_elems);
    u64 page0 = algo_lib::_db.trace.n_release_page;
    i64 rss0 = SelfRssBytes();
    atf_amc::in_Trim(lpoolbuf);
    i64 rss1 = SelfRssBytes();
    verblog("atf_amc.FbufReleaseRss"
            << Keyval("huge", huge)
            << Keyval("rss_known", rss_known)
            << Keyval("rss_grown", rss0)
            << Keyval("rss_trimmed", rss1));
    vrfyeq_(atf_amc::in_Max(lpoolbuf), atf_amc::in_Reserve(lpoolbuf));
    if (!huge) {
        vrfyeq_(algo_lib::_db.trace.n_release_page - page0, u64(1));
        vrfy(!rss_known || rss0 - rss1 >= 3 * size / 4, tempstr() << "the free of a 2 MiB block left it resident"
             << Keyval("rss_grown", rss0) << Keyval("rss_trimmed", rss1));
    }
}

// --------------------------------------------------------------------------------

// Write-direction fbuf with iotype:openssl: a TLS hard error (SSL_write on an SSL
// object with no connect/accept role fails with SSL_ERROR_SSL) must record the
// error code and unschedule the buffer from the outflow ready list, as a plain
// write() hard error does.  The failed write also closes the buffer: it is at
// eof and a later write is refused.
void atf_amc::amctest_sslbuf_outflow_error() {
    atf_amc::Sslbuf sslbuf;
    SSL_CTX *ctx = SSL_CTX_new(TLS_method());
    SSL *ssl = ctx ? SSL_new(ctx) : NULL;
    // Collect observations first and assert after the teardown, so a failing assertion does not
    // leak the SSL objects; each starts at the value its assertion expects.
    bool wrote = true;
    bool sched = true;
    bool flushed = false;
    bool errset = true;
    bool unsched = false;
    bool closed = true;
    bool refused = true;
    if (ssl) {
        sslbuf.out_ssl = ssl;
        wrote   = out_WriteAll(sslbuf, (u8*)"x", 1);
        sched   = cd_sslbuf_out_InLlistQ(sslbuf);
        flushed = out_Outflow(sslbuf);
        errset  = sslbuf.out_err.value != 0;
        unsched = cd_sslbuf_out_InLlistQ(sslbuf);
        closed  = sslbuf.out_eof;
        refused = !out_WriteAll(sslbuf, (u8*)"y", 1);
    }
    // the provoked SSL_ERROR_SSL entry stays on the thread's OpenSSL error
    // queue; whatever runs next in the same process would read it as its own
    ERR_clear_error();
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    vrfy_(ctx != NULL);
    vrfy_(ssl != NULL);
    vrfy_(wrote);
    vrfyeq_(sched, true); // WriteAll schedules outflow
    vrfyeq_(flushed, false); // hard error: nothing written
    vrfy_(errset); // error code recorded
    vrfyeq_(unsched, false); // buffer unscheduled
    vrfy_(closed); // the failed write closed the buffer
    vrfy_(refused); // and a closed buffer takes no further write
}

// --------------------------------------------------------------------------------

// Write-direction fbuf with iotype:openssl and nothing buffered: a fresh TLS
// connection is scheduled for outflow when its descriptor is writable, before
// anything is buffered, so Outflow runs with a byte count of zero.  OpenSSL
// treats SSL_write with num=0 as an error, so Outflow must not call SSL_write
// with an empty buffer.  It unschedules the empty buffer as it does a drained one.
void atf_amc::amctest_sslbuf_outflow_zero() {
    atf_amc::Sslbuf sslbuf;
    SSL_CTX *ctx = SSL_CTX_new(TLS_method());
    SSL *ssl = ctx ? SSL_new(ctx) : NULL;
    // Collect observations first and assert after the teardown, so a failing assertion does not
    // leak the SSL objects; each starts at the value its assertion expects.
    bool flushed = false;
    bool errset = false;
    bool sched = false;
    if (ssl) {
        sslbuf.out_ssl = ssl;
        cd_sslbuf_out_Insert(sslbuf);// schedule an empty buffer
        flushed = out_Outflow(sslbuf);
        errset  = sslbuf.out_err.value != 0;
        sched   = cd_sslbuf_out_InLlistQ(sslbuf);
    }
    ERR_clear_error();
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    vrfy_(ctx != NULL);
    vrfy_(ssl != NULL);
    vrfyeq_(flushed, false); // nothing was written
    vrfyeq_(errset, false); // SSL_write was not called, so no error was recorded
    vrfyeq_(sched, false); // empty buffer unscheduled
}

// --------------------------------------------------------------------------------

// Give context CTX a fresh self-signed P-256 key and certificate, so the test reads no file.
// Return TRUE when CTX holds both.
static bool SslCtxSelfSign(SSL_CTX *ctx) {
    EVP_PKEY *pkey = EVP_EC_gen("P-256");
    X509 *x509 = X509_new();
    bool ok = ctx && pkey && x509;
    ok = ok && X509_set_version(x509, 2) == 1;
    ok = ok && ASN1_INTEGER_set(X509_get_serialNumber(x509), 1) == 1;
    ok = ok && X509_gmtime_adj(X509_getm_notBefore(x509), 0) != NULL;
    ok = ok && X509_gmtime_adj(X509_getm_notAfter(x509), 3600) != NULL;
    ok = ok && X509_set_pubkey(x509, pkey) == 1;
    ok = ok && X509_NAME_add_entry_by_txt(X509_get_subject_name(x509), "CN", MBSTRING_ASC, (const unsigned char*)"atf", -1, -1, 0) == 1;
    ok = ok && X509_set_issuer_name(x509, X509_get_subject_name(x509)) == 1;
    ok = ok && X509_sign(x509, pkey, EVP_sha256()) > 0;
    ok = ok && SSL_CTX_use_certificate(ctx, x509) == 1;
    ok = ok && SSL_CTX_use_PrivateKey(ctx, pkey) == 1;
    X509_free(x509);
    EVP_PKEY_free(pkey);
    return ok;
}

// Run the handshake of client session CLIENT and server session SERVER, which share a
// socket pair, until both finish or 100 rounds pass.  Return TRUE when both finished.
static bool SslPairHandshake(SSL *client, SSL *server) {
    bool done = false;
    for (int i = 0; i < 100 && !done; i++) {
        int rc_client = SSL_do_handshake(client);
        int rc_server = SSL_do_handshake(server);
        done = rc_client == 1 && rc_server == 1;
    }
    return done;
}

// Read an established TLS session whose peer sent nothing, with an entry another connection left
// on the OpenSSL error queue of the thread, and check that the read waits and leaves the buffer open.
// 1. Complete a handshake between a client and a server session over a socket pair.
// 2. Call in_Refill on the client to take the session tickets, put an error on the queue, and call it again.
// 3. Check that the read reports the descriptor drained and sets neither in_eof nor in_err.
void atf_amc::amctest_sslbuf_refill_stale_error() {
    atf_amc::Sslbuf sslbuf;
    int fds[2] = {-1,-1};
    // macOS has no SOCK_NONBLOCK, so the pair is made non-blocking after it is made
    vrfy_(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
    vrfy_(algo::SetBlockingMode(algo::Fildes(fds[0]), false) == 0);
    vrfy_(algo::SetBlockingMode(algo::Fildes(fds[1]), false) == 0);
    SSL_CTX *client_ctx = SSL_CTX_new(TLS_client_method());
    SSL_CTX *server_ctx = SSL_CTX_new(TLS_server_method());
    bool certok = SslCtxSelfSign(server_ctx);
    SSL *client = client_ctx ? SSL_new(client_ctx) : NULL;
    SSL *server = certok ? SSL_new(server_ctx) : NULL;
    // Observations start at the value that fails their assertion; teardown runs before the checks.
    bool shook = false;
    bool readable = true;
    bool eof = true;
    bool errset = true;
    if (client && server) {
        SSL_set_fd(client, fds[0]);
        SSL_set_connect_state(client);
        SSL_set_fd(server, fds[1]);
        SSL_set_accept_state(server);
        shook = SslPairHandshake(client, server);
        sslbuf.in_iohook.fildes = algo::Fildes(fds[0]);
        sslbuf.in_ssl = client;
        // the first read takes the session tickets, and clears the queue on that path
        (void)atf_amc::in_Refill(sslbuf);
        ERR_raise(ERR_LIB_SSL, SSL_R_WRONG_VERSION_NUMBER); // what a failed handshake of another connection leaves
        readable = atf_amc::in_Refill(sslbuf);
        eof = sslbuf.in_eof;
        errset = sslbuf.in_err.value != 0;
    }
    ERR_clear_error();
    sslbuf.in_ssl = NULL;
    SSL_free(client);
    SSL_free(server);
    SSL_CTX_free(client_ctx);
    SSL_CTX_free(server_ctx);
    close(fds[1]);
    vrfy_(certok);
    vrfy_(shook);
    vrfyeq_(readable, false); // the peer sent nothing
    vrfyeq_(eof, false);
    vrfyeq_(errset, false);
}

// --------------------------------------------------------------------------------

// Flush a TLS buffer into a socket whose send queue is full, and check that the write
// takes the buffer off the ready list, as a plain write does on EAGAIN.
// 1. Fill the send queue of one end of a socket pair, and start a client TLS session on it.
// 2. Buffer one byte with epoll enabled, then call out_Outflow.
// 3. Check that nothing was written, the buffer stays open, and it left the ready list.
void atf_amc::amctest_sslbuf_outflow_wantwrite() {
    atf_amc::Sslbuf sslbuf;
    int fds[2] = {-1,-1};
    // macOS has no SOCK_NONBLOCK, so the pair is made non-blocking after it is made
    vrfy_(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
    vrfy_(algo::SetBlockingMode(algo::Fildes(fds[0]), false) == 0);
    vrfy_(algo::SetBlockingMode(algo::Fildes(fds[1]), false) == 0);
    char junk[4096] = {};
    while (write(fds[0], junk, sizeof(junk)) > 0) {
    }
    SSL_CTX *ctx = SSL_CTX_new(TLS_method());
    SSL *ssl = ctx ? SSL_new(ctx) : NULL;
    // Observations start at the value that fails their assertion; teardown runs before the checks.
    bool wantwrite = false;
    bool flushed = true;
    bool eof = true;
    bool errset = true;
    bool sched = true;
    if (ssl) {
        SSL_set_fd(ssl, fds[0]);
        SSL_set_connect_state(ssl);
        sslbuf.out_ssl = ssl;
        sslbuf.out_epoll_enable = true;
        out_WriteAll(sslbuf, (u8*)"x", 1);
        flushed = out_Outflow(sslbuf);
        wantwrite = SSL_get_error(ssl, -1) == SSL_ERROR_WANT_WRITE;
        eof = sslbuf.out_eof;
        errset = sslbuf.out_err.value != 0;
        sched = cd_sslbuf_out_InLlistQ(sslbuf);
    }
    ERR_clear_error();
    sslbuf.out_ssl = NULL;
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    close(fds[0]);
    close(fds[1]);
    vrfy_(ssl != NULL);
    vrfy_(wantwrite);
    vrfyeq_(flushed, false);
    vrfyeq_(eof, false);
    vrfyeq_(errset, false);
    vrfyeq_(sched, false); // the descriptor's next event schedules it again
}

// --------------------------------------------------------------------------------

// Fbuf backed by a private lpool: Realloc allocates the buffer as plain bytes,
// and Uninit must return it to the pool with that same byte size.  The lpool
// files a freed block on a freelist keyed by size, so an inflated size would park
// the 8K record on the 32K freelist.
void atf_amc::amctest_fbuf_lpool_free() {
    void *elems = NULL;
    {
        atf_amc::Lpoolbuf lpoolbuf;
        elems = lpoolbuf.in_elems;
        vrfy_(elems != NULL);
        vrfyeq_(lpoolbuf.in_max, u32(8192));
    }
    void *blk32 = atf_amc::lpool_AllocMem(sizeof(atf_amc::MsgHeader) * 8192);
    vrfy_(blk32 != elems); // the 32K freelist must not hold the 8K record
    void *rec8 = atf_amc::lpool_AllocMem(8192);
    vrfy_(rec8 == elems); // the record is recycled within its own size class
    atf_amc::lpool_FreeMem(rec8, 8192);
    atf_amc::lpool_FreeMem(blk32, sizeof(atf_amc::MsgHeader) * 8192);
}

// A datagram buffer walks the whole messages one datagram packed, in order.
void atf_amc::amctest_dgrambuf_walk() {
    atf_amc::Dgrambuf dgrambuf;
    atf_amc::MsgHeader first(atf_amc::MsgType(1), atf_amc::MsgLength(4));
    atf_amc::MsgHeader second(atf_amc::MsgType(2), atf_amc::MsgLength(4));
    in_WriteAll(dgrambuf, (u8*)&first, first.length);
    in_WriteAll(dgrambuf, (u8*)&second, second.length);
    atf_amc::MsgHeader *msg = in_GetMsg(dgrambuf);
    vrfy_(msg != NULL && msg->type == first.type);
    in_SkipMsg(dgrambuf);
    msg = in_GetMsg(dgrambuf);
    vrfy_(msg != NULL && msg->type == second.type);
    in_SkipMsg(dgrambuf);
    vrfy_(in_GetMsg(dgrambuf) == NULL);
}

// A length the datagram cannot satisfy ends the datagram and raises no eof.  A
// stream framer sets eof for an unframeable length, which is wrong for a datagram
// socket, and strands the bad header at the buffer start.  A datagram buffer
// reports no message and leaves eof alone, so the next refill drops the bad bytes
// with the datagram.
void atf_amc::amctest_dgrambuf_badlen() {
    atf_amc::Dgrambuf dgrambuf;
    atf_amc::MsgHeader hdr(atf_amc::MsgType(1), atf_amc::MsgLength(3));
    in_WriteAll(dgrambuf, (u8*)&hdr, ssizeof(hdr));
    vrfy_(in_GetMsg(dgrambuf) == NULL);
    vrfyeq_(dgrambuf.in_eof, false);
}

// A message whose declared length runs past the datagram is not returned, and
// it too raises no eof: the bytes are a truncated tail, not an error.
void atf_amc::amctest_dgrambuf_overrun() {
    atf_amc::Dgrambuf dgrambuf;
    atf_amc::MsgHeader hdr(atf_amc::MsgType(1), atf_amc::MsgLength(32));
    in_WriteAll(dgrambuf, (u8*)&hdr, ssizeof(hdr));
    vrfy_(in_GetMsg(dgrambuf) == NULL);
    vrfyeq_(dgrambuf.in_eof, false);
}
