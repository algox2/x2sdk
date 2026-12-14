// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Source: cpp/atf_amc/dispatch.cpp
//

#include "include/atf_amc.h"

// -----------------------------------------------------------------------------

void atf_amc::amctest_DispRead1() {
    // nothing interesting
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_DispRead2() {
    strptr msg = "atf_amc.VarlenK  i.0:0  i.1:1  i.2:2";
    algo::ByteAry byteary;
    ary_Reserve(byteary, 1024);
    atf_amc::Msgs_ReadMsgMaybe(msg, byteary);// must return switch, or else type information is lost
    atf_amc::VarlenK *varlenk = (atf_amc::VarlenK*)byteary.ary_elems;
    vrfyeq_(varlenk && (i32)varlenk->length == ary_N(byteary), true);
    if (i_N(*varlenk) == 3) {
        vrfyeq_((i32)i_Getary(*varlenk)[0], 0);
        vrfyeq_((i32)i_Getary(*varlenk)[1], 1);
        vrfyeq_((i32)i_Getary(*varlenk)[2], 2);
    }
    // print the message back!
    tempstr out;
    VarlenK_Print(*varlenk, out);
    vrfyeq_(out, "atf_amc.VarlenK  i.0:0  i.1:1  i.2:2");
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_DispRead3() {
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_DispRead4() {
    strptr msg = "atf_amc.Seqmsg  payload:'atf_amc.Text  text:\"blahblah\"'";
    algo::ByteAry byteary;
    ary_Reserve(byteary, 1024);
    atf_amc::MsgHeaderMsgs_ReadMsgMaybe(msg, byteary);
    atf_amc::Seqmsg *seqmsg = (atf_amc::Seqmsg*)byteary.ary_elems;
    vrfyeq_(seqmsg->type, atf_amc_MsgType_atf_amc_Seqmsg);

    atf_amc::MsgHeader *payload = payload_Get(*seqmsg);
    vrfyeq_(payload!=NULL, true);
    if (payload) {
        atf_amc::Text *text = atf_amc::Text_Castdown(*payload);
        vrfyeq_(text!=NULL, true);
        if (text) {
            vrfyeq_(text_Getary(*text), "blahblah");
        }
    }
}

// -----------------------------------------------------------------------------

// Check that dispatch read supports both lowercase and uppercase versions
void atf_amc::amctest_DispReadSsimfile() {
    algo::ByteAry byteary;
    // Detect lowercase version
    {
        ary_RemoveAll(byteary);
        atf_amc::Ssimfiles result = atf_amc::Ssimfiles_ReadMsg("dmmeta.ctype ctype:a.b",byteary);
        dmmeta::Ctype &ctype=(dmmeta::Ctype&)byteary.ary_elems[0];
        vrfy_(result== atf_amc_Ssimfiles_dmmeta_Ctype);
        vrfy_(ctype.ctype == "a.b");
    }
    // Uppercase version
    {
        ary_RemoveAll(byteary);
        atf_amc::Ssimfiles result = atf_amc::Ssimfiles_ReadMsg("dmmeta.Ctype ctype:c.d",byteary);
        dmmeta::Ctype &ctype=(dmmeta::Ctype&)byteary.ary_elems[0];
        vrfy_(result== atf_amc_Ssimfiles_dmmeta_Ctype);
        vrfy_(ctype.ctype == "c.d");
    }
    // unknown type
    {
        ary_RemoveAll(byteary);
        atf_amc::Ssimfiles result = atf_amc::Ssimfiles_ReadMsg("something else",byteary);
        vrfy_(result.type == 0);
    }
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_TestDispFilter() {
    atf_amc::DispFilter filter;
    Tuple tuple;
    (void)Tuple_ReadStrptrMaybe(tuple, "atf_amc.DispFilter  strval:abcd  start_intval:44 end_intval:100");
    DispFilter_ReadTupleMaybe(filter, tuple);
    atf_amc::DispType1 type1;
    type1.strval = "abcd";
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), true);
    atf_amc::DispType2 type2;
    type2.intval = 44;
    vrfyeq_(atf_amc::DispFilter_MatchDispType2(filter, type2), true);
    type2.intval = 100;
    vrfyeq_(atf_amc::DispFilter_MatchDispType2(filter, type2), true);
    type2.intval = 43;
    vrfyeq_(atf_amc::DispFilter_MatchDispType2(filter, type2), false);
    type2.intval = 101;
    vrfyeq_(atf_amc::DispFilter_MatchDispType2(filter, type2), false);
    atf_amc::DispType3 type3;
    type3.intval = 55;
    type3.strval="abcd";
    vrfyeq_(atf_amc::DispFilter_MatchDispType3(filter, type3), true);
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_TestDispFilter2() {
    atf_amc::DispFilter filter;
    Tuple tuple;
    vrfy(Tuple_ReadStrptrMaybe(tuple, "atf_amc.DispFilter  strval_regx:a%d"), algo_lib::_db.errtext);
    DispFilter_ReadTupleMaybe(filter, tuple);
    atf_amc::DispType1 type1;
    type1.strval = "abcd";
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), true);
    type1.strval = "acbe";
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), false);
    type1.strval = "adfffffffffffffffffd";
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), true);
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_TestDispFilter3() {
    atf_amc::DispFilter filter;
    Tuple tuple;
    vrfy(Tuple_ReadStrptrMaybe(tuple, "atf_amc.DispFilter  intval:44"), algo_lib::_db.errtext);
    DispFilter_ReadTupleMaybe(filter, tuple);
    atf_amc::DispType2 type2;
    type2.intval = 44;
    vrfyeq_(atf_amc::DispFilter_MatchDispType2(filter, type2), true);
    type2.intval = 45;
    vrfyeq_(atf_amc::DispFilter_MatchDispType2(filter, type2), false);
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_TestDispFilter4() {
    atf_amc::DispFilter filter;
    Tuple tuple;
    (void)Tuple_ReadStrptrMaybe(tuple, "atf_amc.DispFilter"
                                "  start_dateval:'2015-01-01T01:02:03.456789012'"
                                "  end_dateval:'2015-02-03T04:05:06.789012345'");
    DispFilter_ReadTupleMaybe(filter, tuple);

    atf_amc::DispType1 type1;
    vrfy(UnTime_ReadStrptrMaybe(type1.dateval, "2014-01-01T00:00:00"), algo_lib::_db.errtext);
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), false);// too early
    vrfy(UnTime_ReadStrptrMaybe(type1.dateval, "2015-01-01T01:02:03.456789011"), algo_lib::_db.errtext);
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), false);// one nanosecond too early
    vrfy(UnTime_ReadStrptrMaybe(type1.dateval, "2015-02-03T04:05:06.789012346"), algo_lib::_db.errtext);
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), false);// one nanosecond too late
    vrfy(UnTime_ReadStrptrMaybe(type1.dateval, "2015-01-01T01:02:03.456789012"), algo_lib::_db.errtext);
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), true);// earliest valid time
    vrfy(UnTime_ReadStrptrMaybe(type1.dateval, "2015-02-03T04:05:06.789012345"), algo_lib::_db.errtext);
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), true);// latest valid time
    vrfy(UnTime_ReadStrptrMaybe(type1.dateval, "2015-01-10T00:00:00"), algo_lib::_db.errtext);
    vrfyeq_(atf_amc::DispFilter_MatchDispType1(filter, type1), true);// some time in the middle
}

// -----------------------------------------------------------------------------

// Allocate a FReqA under a new owner, and enter it into its indexes.
static atf_amc::FReqA &NewReqA() {
    atf_amc::FReqA &reqa = atf_amc::reqa_Alloc();
    reqa.p_owner = &atf_amc::reqowner_Alloc();
    vrfy_(atf_amc::reqa_XrefMaybe(reqa));
    return reqa;
}

// Allocate a FReqB under a new owner, and enter it into its indexes.
static atf_amc::FReqB &NewReqB() {
    atf_amc::FReqB &reqb = atf_amc::reqb_Alloc();
    reqb.p_owner = &atf_amc::reqowner_Alloc();
    vrfy_(atf_amc::reqb_XrefMaybe(reqb));
    return reqb;
}

// -----------------------------------------------------------------------------

// Set a field of dispatch type to each member, and check each typed Get, the case and Remove.
// 1. Check that a new query holds no requester: EmptyQ, and both Gets return NULL.
// 2. Set req to a FReqA: check that GetFReqA returns it, GetFReqB NULL, the case is FReqA's.
// 3. Set req to a FReqB: check that GetFReqA returns NULL and GetFReqB returns it.
// 4. Remove the FReqA, which req does not hold: check that req still holds the FReqB.
// 5. Remove the FReqB: check that req is empty and its case is the default.
void atf_amc::amctest_DispRefGet() {
    atf_amc::FReqA &reqa = NewReqA();
    atf_amc::FReqB &reqb = NewReqB();
    atf_amc::FQuery &query = atf_amc::query_Alloc();
    vrfy_(atf_amc::req_EmptyQ(query));
    vrfy_(atf_amc::req_GetFReqA(query) == NULL && atf_amc::req_GetFReqB(query) == NULL);
    atf_amc::req_Set(query, reqa);
    vrfy_(atf_amc::req_GetFReqA(query) == &reqa);
    vrfy_(atf_amc::req_GetFReqB(query) == NULL);
    vrfy_(atf_amc::type_GetEnum(query.req) == atf_amc_Req_atf_amc_FReqA);
    atf_amc::req_Set(query, reqb);
    vrfy_(atf_amc::req_GetFReqA(query) == NULL);
    vrfy_(atf_amc::req_GetFReqB(query) == &reqb);
    vrfy_(atf_amc::type_GetEnum(query.req) == atf_amc_Req_atf_amc_FReqB);
    atf_amc::req_Remove(query, reqa);
    vrfy_(atf_amc::req_GetFReqB(query) == &reqb);
    atf_amc::req_Remove(query, reqb);
    vrfy_(atf_amc::req_EmptyQ(query));
    vrfy_(query.req.type == 0 && query.req.ptr == NULL);
    atf_amc::query_Delete(query);
    atf_amc::reqowner_Delete(*reqa.p_owner);
    atf_amc::reqowner_Delete(*reqb.p_owner);
}

// -----------------------------------------------------------------------------

// Insert queries under requesters of two kinds through one field of dispatch type.
// 1. Make query 1 hold a FReqA and query 2 a FReqB, and xref both: check that each
//    requester's zd_query holds exactly its own query.
// 2. Delete query 1: check that the FReqA's list is empty and the FReqB's list holds query 2.
// 3. Delete query 2: check that the FReqB's list is empty.
void atf_amc::amctest_DispRefXref() {
    atf_amc::FReqA &reqa = NewReqA();
    atf_amc::FReqB &reqb = NewReqB();
    atf_amc::FQuery &query1 = atf_amc::query_Alloc();
    query1.id = 1;
    atf_amc::req_Set(query1, reqa);
    vrfy_(atf_amc::query_XrefMaybe(query1));
    atf_amc::FQuery &query2 = atf_amc::query_Alloc();
    query2.id = 2;
    atf_amc::req_Set(query2, reqb);
    vrfy_(atf_amc::query_XrefMaybe(query2));
    vrfy_(atf_amc::zd_query_N(reqa) == 1 && atf_amc::zd_query_First(reqa) == &query1);
    vrfy_(atf_amc::zd_query_N(reqb) == 1 && atf_amc::zd_query_First(reqb) == &query2);
    atf_amc::query_Delete(query1);
    vrfy_(atf_amc::zd_query_N(reqa) == 0);
    vrfy_(atf_amc::zd_query_N(reqb) == 1 && atf_amc::zd_query_First(reqb)->id == 2);
    atf_amc::query_Delete(query2);
    vrfy_(atf_amc::zd_query_N(reqb) == 0);
    atf_amc::reqowner_Delete(*reqa.p_owner);
    atf_amc::reqowner_Delete(*reqb.p_owner);
}

// -----------------------------------------------------------------------------

// Delete an owner whose field of dispatch type holds a requester, and check the cascade.
// 1. Make owner A hold a FReqA with two queries, and owner B a FReqB with one query,
//    each requester entering its owner's req through its own p_owner.
// 2. Delete owner A: check that its FReqA and both its queries are gone, and that the
//    FReqB and its query remain.
// 3. Delete owner B: check that no query and no FReqA remains.
void atf_amc::amctest_DispRefCascdel() {
    i32 nquery = atf_amc::zd_query_N();
    i32 nreqa = atf_amc::zd_reqa_N();
    atf_amc::FReqA &reqa = NewReqA();
    atf_amc::FReqOwner &ownera = *reqa.p_owner;
    vrfy_(atf_amc::req_GetFReqA(ownera) == &reqa);
    frep_(i,2) {
        atf_amc::FQuery &query = atf_amc::query_Alloc();
        atf_amc::req_Set(query, reqa);
        vrfy_(atf_amc::query_XrefMaybe(query));
    }
    atf_amc::FReqB &reqb = NewReqB();
    atf_amc::FReqOwner &ownerb = *reqb.p_owner;
    atf_amc::FQuery &queryb = atf_amc::query_Alloc();
    atf_amc::req_Set(queryb, reqb);
    vrfy_(atf_amc::query_XrefMaybe(queryb));
    vrfy_(atf_amc::zd_query_N() == nquery + 3 && atf_amc::zd_reqa_N() == nreqa + 1);
    atf_amc::reqowner_Delete(ownera);
    vrfy_(atf_amc::zd_reqa_N() == nreqa);
    vrfy_(atf_amc::zd_query_N() == nquery + 1);
    vrfy_(atf_amc::zd_query_N(reqb) == 1 && atf_amc::zd_query_First(reqb) == &queryb);
    atf_amc::reqowner_Delete(ownerb);
    vrfy_(atf_amc::zd_query_N() == nquery);
}

// -----------------------------------------------------------------------------

// Enter requesters of two kinds into one owner's field of dispatch type through their own Upptrs.
// 1. Enter a FReqA under the owner: check that req holds it as a FReqA.
// 2. Enter a FReqB under the same owner: check that XrefMaybe refuses it with duplicate_key
//    and that req still holds the FReqA.
// 3. Delete the FReqA: check that its Uninit empties req.
// 4. Enter the FReqB again: check that req now holds it as a FReqB.
void atf_amc::amctest_DispRefPtrXref() {
    atf_amc::FReqOwner &owner = atf_amc::reqowner_Alloc();
    atf_amc::FReqA &reqa = atf_amc::reqa_Alloc();
    reqa.p_owner = &owner;
    vrfy_(atf_amc::reqa_XrefMaybe(reqa));
    vrfy_(atf_amc::req_GetFReqA(owner) == &reqa && atf_amc::req_GetFReqB(owner) == NULL);
    atf_amc::FReqB &reqb = atf_amc::reqb_Alloc();
    reqb.p_owner = &owner;
    vrfy_(!atf_amc::reqb_XrefMaybe(reqb));
    vrfy_(algo_lib::_db.errtext == "atf_amc.duplicate_key  xref:atf_amc.FReqOwner.req");
    vrfy_(atf_amc::req_GetFReqA(owner) == &reqa);
    atf_amc::reqa_Delete(reqa);
    vrfy_(atf_amc::req_EmptyQ(owner));
    vrfy_(atf_amc::reqb_XrefMaybe(reqb));
    vrfy_(atf_amc::req_GetFReqB(owner) == &reqb && atf_amc::type_GetEnum(owner.req) == atf_amc_Req_atf_amc_FReqB);
    atf_amc::reqowner_Delete(owner);
}

// -----------------------------------------------------------------------------

// Read two messages into one buffer, and check the dispatch value each read returns.
// 1. Read a Varlen2Msg into an empty buffer: check that the value's case is Varlen2Msg and
//    its pointer is the buffer's start.
// 2. Read a second one: check that its pointer is the first message's end, where the
//    buffer, possibly moved by the growth, now holds it.
// 3. Read text naming no message: check that the value's pointer is NULL and ReadMsgMaybe
//    returns false.
void atf_amc::amctest_DispReadValue() {
    algo::ByteAry buf;
    atf_amc::MsgHeaderMsgs d1 = atf_amc::MsgHeaderMsgs_ReadMsg("atf_amc.Varlen2Msg  s1:Salve  s2:Mi  s3:Munde!", buf);
    vrfy_(atf_amc::value_GetEnum(d1.type) == atf_amc_MsgType_atf_amc_Varlen2Msg);
    vrfy_(d1.ptr == ary_Getary(buf).elems);
    int len1 = ary_N(buf);
    atf_amc::MsgHeaderMsgs d2 = atf_amc::MsgHeaderMsgs_ReadMsg("atf_amc.Varlen2Msg  s1:Hallo  s2:Mein  s3:Welt!", buf);
    vrfy_(atf_amc::value_GetEnum(d2.type) == atf_amc_MsgType_atf_amc_Varlen2Msg);
    vrfy_(d2.ptr == ary_Getary(buf).elems + len1);
    atf_amc::MsgHeaderMsgs d3 = atf_amc::MsgHeaderMsgs_ReadMsg("no.SuchMsg  x:1", buf);
    vrfy_(d3.ptr == NULL);
    vrfy_(!atf_amc::MsgHeaderMsgs_ReadMsgMaybe("no.SuchMsg  x:1", buf));
}

// Read field key across the messages of dispatch Getdisp through its generated getter:
// 1. Check that a message with key at the top level and in a nested struct reads the top one.
// 2. Check that a message with key only in a nested struct reads the nested one.
// 3. Check that a message with no key, and one the row's skipmsg names, read NULL.
void atf_amc::amctest_DispGet() {
    atf_amc::GetTopMsg top;
    top.key = 1;
    top.inner.key = 2;
    u32 *topkey = atf_amc::Getdisp_key_Get(atf_amc::Castbase(top));
    vrfy_(topkey && *topkey == 1);
    atf_amc::GetNestedMsg nested;
    nested.inner.key = 3;
    u32 *nestedkey = atf_amc::Getdisp_key_Get(atf_amc::Castbase(nested));
    vrfy_(nestedkey && *nestedkey == 3);
    atf_amc::GetNoneMsg none;
    vrfy_(atf_amc::Getdisp_key_Get(atf_amc::Castbase(none)) == NULL);
    atf_amc::GetSkipMsg skip;
    skip.key = 4;
    vrfy_(atf_amc::Getdisp_key_Get(atf_amc::Castbase(skip)) == NULL);
}
