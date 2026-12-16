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
// Target: otlptraf (exe) -- OTLP load sender: send synthetic or replayed OTLP batches, or Prometheus remote_write requests, over HTTP or Kafka at a set rate
// Exceptions: yes
// Source: cpp/otlptraf/broker.cpp
//
// The Kafka connections of the kafka framing.  A connection runs the steps of
// x2db.otlphandshake (ApiVersions, then Metadata naming the run's topics) and then carries
// Produce requests.  The first connection goes to the broker of -url; the Metadata answer
// gives each partition's leader, and once every leader's connection is through its
// handshake, the sending starts.  One Produce request per leader carries the batches of an
// export, and an answer finds its request by correlation id.  The export ends when every
// request is answered, or when written under -required_acks:0.

#include "include/algo.h"
#include "include/otlptraf.h"
#include "include/lib_kapicli.h"
#include "include/lib_netio.h"
#include "include/gen/kapicli_gen.h"
#include "include/gen/kapicli_gen.inl.h"
#include <vector>

// Most Metadata requests a connection repeats while the broker creates a topic
static const u32 MetadataRetryMax = 50;

// Fail the requests in flight on CONN with WHY, finishing each export left with no
// request, and close CONN.  Before the sending starts, the run ends.
static void CloseConn(otlptraf::FConn &conn, strptr why) {
    prerr("otlptraf.kafka_disconnected" << Keyval("node_id", conn.node_id) << Keyval("broker", conn.ipport) << Keyval("err", why));
    // stop first: an export ended below starts no next one on this connection
    algo_lib::_db.exit_code = 1;
    otlptraf::Stop();
    ind_beg(otlptraf::_db_partition_curs, part, otlptraf::_db) if (part.p_conn == &conn) {
        part.p_conn = NULL;
    }ind_end;
    while (otlptraf::FRequest *request = otlptraf::zd_request_First(conn)) {
        otlptraf::FExport *exp = request->p_export;
        otlptraf::request_Delete(*request);
        if (exp) {
            exp->err = why;
            exp->n_wait--;
            if (exp->n_wait == 0) {
                otlptraf::FinishExport(*exp, false, 0, tempstr() << Keyval("url", otlptraf::_db.cmdline.url) << Keyval("err", why));
            }
        }
    }
    otlptraf::conn_Delete(conn);
}

// Answer timeout hook of CONN: its oldest request has waited twice -timeout since the
// broker could read it (ArmAnswer).  The error names
// that request (API key, correlation id, its first partition, its age), which the broker's log
// finds by correlation id.
static void OnAnswerTimeout(otlptraf::FConn &conn) {
    tempstr why;
    why << "no answer within twice -timeout" << Keyval("timeout", otlptraf::_db.cmdline.timeout);
    if (otlptraf::FRequest *first = otlptraf::zd_request_First(conn)) {
        why << Keyval("api", first->api) << Keyval("correlation_id", first->correlation_id);
        if (otlptraf::reqpart_N(*first) > 0) {
            why << Keyval("partition", otlptraf::reqpart_qFind(*first, 0).p_partition->index);
        }
        why << Keyval("age", algo::ToSecs(algo::CurrUnTime() - first->sent_time));
    }
    CloseConn(conn, why);
}

// Arm th_answer of CONN for its oldest request, twice -timeout after the broker could
// read it, or disarm it when no request waits.  A broker reads one request of a
// connection at a time and the next only once it answered the last, so the oldest
// request's wait starts when it went out or when the previous answer arrived
// (FConn.answer_time), whichever is later, however many requests are pipelined.  The
// broker's own deadline, a Produce request's timeout_ms, is -timeout from when it reads
// the request; the second -timeout covers the socket both ways, so an answer of
// REQUEST_TIMED_OUT arrives first.
static void ArmAnswer(otlptraf::FConn &conn) {
    if (otlptraf::FRequest *first = otlptraf::zd_request_First(conn)) {
        algo::UnTime start = first->sent_time.value > conn.answer_time.value ? first->sent_time : conn.answer_time;
        double left = 2.0 * otlptraf::_db.cmdline.timeout - algo::ToSecs(algo::CurrUnTime() - start);
        hook_Set1(conn.th_answer, conn, OnAnswerTimeout);
        algo_lib::ThScheduleIn(conn.th_answer, algo::ToSchedTime(double_Max(left, 0)));
    } else {
        bh_timehook_Remove(conn.th_answer);
    }
}

// Send REQ, a kapicli request, on CONN: frame it, encode it, and note it in FDb.request
// for EXP (NULL for a handshake step).  Return the request record, or NULL when the
// frame does not fit the room left in the out buffer of CONN.  A sent request arms
// th_answer of CONN when it is the oldest (ArmAnswer).
static otlptraf::FRequest *SendRequest(otlptraf::FConn &conn, kapicli::RequestHeader &req, otlptraf::FExport *exp) {
    otlptraf::FDb &db = otlptraf::_db;
    req.correlation_id = ++db.next_correlation;
    req.client_id = db.cmdline.client_id;
    // the request encodes in place after its frame header, which then takes its size
    algo::ByteAry &buf = db.framebuf;
    ary_RemoveAll(buf);
    (void)ary_AllocN(buf, sizeof(kafka::Frame)).elems;
    kapicli::RequestHeaderMsgs_KafkaEncode(buf, req);
    kafka::Frame &frame = *(kafka::Frame*)buf.ary_elems;
    kafka::size_Set(frame, i32(ary_N(buf) - sizeof(kafka::Frame)));
    otlptraf::FRequest *ret = NULL;
    if (otlptraf::out_WriteMsg(conn, frame)) {
        ret = &otlptraf::request_Alloc();
        ret->correlation_id = req.correlation_id;
        ret->p_conn = &conn;
        ret->p_export = exp;
        ret->api = req.request_api_key;
        ret->ver = req.request_api_version;
        ret->sent_time = algo::CurrUnTime();
        vrfy_(otlptraf::request_XrefMaybe(*ret));
        ArmAnswer(conn);
    }
    return ret;
}

// End REQUEST, a Produce request of an export, answered or written: release its records
// from their partitions, and end its export when no request of it is left.
static void ProduceDone(otlptraf::FRequest &request) {
    otlptraf::FExport &exp = *request.p_export;
    ind_beg(otlptraf::request_reqpart_curs, rp, request) {
        rp.p_partition->n_inflight -= rp.n_record;
    }ind_end;
    otlptraf::request_Delete(request);
    exp.n_wait--;
    if (exp.n_wait == 0) {
        tempstr fail;
        if (exp.err != "") {
            fail << Keyval("url", otlptraf::_db.cmdline.url) << Keyval("err", exp.err);
        }
        otlptraf::FinishExport(exp, true, 0, fail);
    }
}

// Send one Produce request per connection of FDb.zd_connpend, carrying the batches of its
// pending partitions for EXP.  Under -required_acks:0 the broker answers none, so the
// request waits on the connection's zd_written until its bytes are written.  A request
// that does not fit the out buffer fails EXP and adds no wait to it.
void otlptraf::ProduceExport(otlptraf::FExport &exp) {
    otlptraf::FDb &db = otlptraf::_db;
    while (otlptraf::FConn *conn = otlptraf::zd_connpend_RemoveFirst()) {
        kapicli::ProduceRequest req;
        req.request_api_version = conn->produce_ver;
        req.acks = db.cmdline.required_acks;
        req.timeout_ms = i32(db.cmdline.timeout * 1000);
        std::vector<otlptraf::Reqpart> reqparts;
        while (otlptraf::FPartition *part = otlptraf::zd_partpend_RemoveFirst(*conn)) {
            otlptraf::FTopic &topic = *part->p_topic;
            if (topic.req_index < 0) {
                topic.req_index = i32(kapicli::topic_data_N(req));
                kapicli::topic_data_Alloc(req).name = topic.topic;
            }
            kapicli::PartitionProduceData0q &pd = kapicli::partition_data_Alloc(kapicli::topic_data_qFind(req, topic.req_index));
            pd.index = part->index;
            kafka::RecordBatch &batch = part->batch;
            batch.magic = 2;
            batch.partition_leader_epoch = -1;
            batch.producer_id = -1;
            batch.producer_epoch = -1;
            batch.base_sequence = -1;
            batch.attributes = i16(db.compression.value);
            batch.last_offset_delta = i32(kafka::records_N(batch)) - 1;
            lib_kapicli::EncodeRecordBatch(pd.records, batch);
            kapicli::records_SetPresent(pd);
            otlptraf::Reqpart rp;
            rp.p_partition = part;
            rp.n_record = u32(kafka::records_N(batch));
            reqparts.push_back(rp);
            part->n_inflight += rp.n_record;
            kafka::records_RemoveAll(batch);
            topic.prev_sticky = topic.sticky;
            topic.sticky = -1;
        }
        ind_beg(kapicli::ProduceRequest_topic_data_curs, td, req) {
            otlptraf::ind_topic_Find(td.name)->req_index = -1;
        }ind_end;
        otlptraf::FRequest *request = SendRequest(*conn, kapicli::Castbase(req), &exp);
        if (request) {
            frep_(i, int(reqparts.size())) {
                otlptraf::reqpart_Alloc(*request) = reqparts[i];
            }
            exp.n_wait++;
            if (db.cmdline.required_acks == 0) {
                otlptraf::zd_written_Insert(*conn, *request);
                otlptraf::cd_conn_outflow_Insert(*conn);
            }
        } else {
            // cpp.steplist: a load run measures a full out buffer as a failed export, as
            // n_defer measures a full -inflight; a frame past the buffer never fits
            frep_(i, int(reqparts.size())) {
                reqparts[i].p_partition->n_inflight -= reqparts[i].n_record;
            }
            if (exp.err == "") {
                exp.err = tempstr() << "a Produce request does not fit the out buffer of its connection"
                                    << Keyval("node_id", conn->node_id);
            }
        }
    }
}

// Send the next handshake step of CONN, or, past the last, count it ready.
static void SendHandshake(otlptraf::FConn &conn) {
    otlptraf::FDb &db = otlptraf::_db;
    if (conn.n_step < u32(otlptraf::c_otlphandshake_N(*db.p_framing))) {
        otlptraf::FOtlphandshake &step = *otlptraf::c_otlphandshake_Find(*db.p_framing, conn.n_step);
        kapicli::RequestHeader *req = NULL;
        vrfy(kapicli::RequestHeaderMsgs_ReadMsgMaybe(step.msg, &req), tempstr() << "otlptraf: a handshake step is no kapicli request"
             << Keyval("otlphandshake", step.otlphandshake));
        if (kapicli::MetadataRequest *meta = kapicli::MetadataRequest_Castdown(*req)) {
            ind_beg(otlptraf::_db_topic_curs, topic, db) {
                kapicli::MetadataRequestTopic3q &mt = kapicli::topics_Alloc(*meta);
                mt.name = topic.topic;
                kapicli::name_SetPresent(mt);
            }ind_end;
            kapicli::topics_SetPresent(*meta);
        }
        bool sent = SendRequest(conn, *req, NULL) != NULL;
        kapicli::RequestHeaderMsgs_DeleteMsg(*req);
        if (!sent) {
            CloseConn(conn, "a handshake request does not fit the out buffer");
        }
    } else {
        otlptraf::KafkaReadyMaybe();
    }
}

// Read ANSWER, an ApiVersions answer on CONN: take the highest Produce version both
// sides take.
static void OnApiVersions(otlptraf::FConn &conn, kapicli::ApiVersionsResponse &answer) {
    vrfy(answer.error_code == 0, tempstr() << "otlptraf.kafka_handshake  ApiVersions answered an error" << Keyval("error_code", answer.error_code));
    ind_beg(kapicli::ApiVersionsResponse_api_keys_curs, key, answer) {
        if (key.api_key == kapicli_RequestHeader_request_api_key_kapicli_ProduceRequest) {
            conn.produce_ver = i16_Min(key.max_version, 12);
        }
    }ind_end;
    vrfy(conn.produce_ver >= 3, tempstr() << "otlptraf.kafka_handshake  the broker takes no Produce version 3 to 12");
}

// Open a connection to the broker NODE_ID at IPPORT, unless one is open.
static void OpenConn(i32 node_id, ietf::Ipport ipport) {
    if (!otlptraf::ind_conn_Find(node_id)) {
        otlptraf::FConn &conn = otlptraf::conn_Alloc();
        conn.node_id = node_id;
        conn.ipport = ipport;
        vrfy_(otlptraf::conn_XrefMaybe(conn));
        otlptraf::BeginConnect(conn);
    }
}

// Read ANSWER, a Metadata answer on CONN: give each of the run's topics its partitions
// and leaders once, and open a connection to each leader.  A topic is known once each of
// its partitions has no error and a leader among the answer's brokers; a topic the broker
// is still creating, or one with a partition that has no leader yet, repeats the step
// after 0.1 s, up to MetadataRetryMax times.
static void OnMetadata(otlptraf::FConn &conn, kapicli::MetadataResponse &answer) {
    bool missing = false;
    ind_beg(kapicli::MetadataResponse_topics_curs, mt, answer) {
        otlptraf::FTopic *topic = otlptraf::ind_topic_Find(mt.name);
        bool led = mt.error_code == 0 && kapicli::partitions_N(mt) > 0;
        ind_beg(kapicli::MetadataResponseTopic3a_partitions_curs, mp, mt) {
            bool listed = false;
            ind_beg(kapicli::MetadataResponse_brokers_curs, broker, answer) {
                listed = listed || broker.node_id == mp.leader_id;
            }ind_end;
            led = led && mp.error_code == 0 && listed;
        }ind_end;
        if (topic && !topic->known && led) {
            frep_(i, kapicli::partitions_N(mt)) {
                otlptraf::FPartition &part = otlptraf::partition_Alloc();
                part.p_topic = topic;
                part.index = i;
                otlptraf::c_partition_Insert(*topic, part);
            }
            ind_beg(kapicli::MetadataResponseTopic3a_partitions_curs, mp, mt) {
                otlptraf::FPartition *part = otlptraf::c_partition_Find(*topic, mp.partition_index);
                vrfy(part, tempstr() << "otlptraf.kafka_metadata  a partition index is past the topic's count" << Keyval("topic", mt.name));
                part->leader = mp.leader_id;
            }ind_end;
            topic->known = true;
        }
    }ind_end;
    ind_beg(otlptraf::_db_topic_curs, topic, otlptraf::_db) {
        missing = missing || !topic.known;
    }ind_end;
    ind_beg(kapicli::MetadataResponse_brokers_curs, broker, answer) {
        ietf::Ipport ipport;
        bool leads = false;
        ind_beg(otlptraf::_db_partition_curs, part, otlptraf::_db) {
            leads = leads || part.leader == broker.node_id;
        }ind_end;
        if (leads) {
            vrfy(lib_netio::ResolveMaybe(tempstr() << broker.host << ":" << broker.port, ipport),
                 tempstr() << "otlptraf.kafka_metadata  a broker address does not resolve" << Keyval("host", broker.host));
            OpenConn(broker.node_id, ipport);
        }
    }ind_end;
    if (missing && conn.n_retry < MetadataRetryMax) {
        conn.n_retry++;
        conn.n_step--;
        hook_Set1(conn.timeout, conn, SendHandshake);
        algo_lib::ThScheduleIn(conn.timeout, algo::ToSchedTime(0.1));
    }
    vrfy(!missing || conn.n_retry < MetadataRetryMax, "otlptraf.kafka_metadata  the broker names no partitions, or no leader of each, for a topic of the run");
}

// Connect hook of CONN: on success arm its buffers and send its first handshake step.
static void OnConnect(otlptraf::FConn &conn) {
    bh_timehook_Remove(conn.timeout);
    int err = lib_netio::GetSocketError(conn.in_iohook.fildes);
    if (err) {
        CloseConn(conn, strerror(err));
    } else {
        otlptraf::in_BeginReadWrite(conn, conn.in_iohook.fildes);
        otlptraf::cd_conn_outflow_Insert(conn);
        SendHandshake(conn);
    }
}

// Connect timeout hook of CONN.
static void OnConnectTimeout(otlptraf::FConn &conn) {
    CloseConn(conn, strerror(ETIMEDOUT));
}

// Begin a nonblocking connect of CONN to its broker, ended by -timeout.
void otlptraf::BeginConnect(otlptraf::FConn &conn) {
    algo::Fildes sock;
    errno_vrfy_(ValidQ(sock = lib_netio::CreateTcpSocket()));
    algo::SetBlockingMode(sock, false);
    errno_vrfy_(lib_netio::SetTcpNoDelay(sock));
    lib_netio::Connect(sock, conn.ipport);
    // a nonblocking connect reports completion as a write edge; OnConnect then arms the pair
    conn.in_iohook.fildes = sock;
    callback_Set1(conn.in_iohook, conn, OnConnect);
    IOEvtFlags flags;
    write_Set(flags, true);
    algo_lib::IohookAdd(conn.in_iohook, flags);
    hook_Set1(conn.timeout, conn, OnConnectTimeout);
    algo_lib::ThScheduleIn(conn.timeout, algo::ToSchedTime(otlptraf::_db.cmdline.timeout));
}

// Start the sending once every topic is known and the leader of each partition has a
// connection through its handshake; give each partition its leader's connection.
void otlptraf::KafkaReadyMaybe() {
    otlptraf::FDb &db = otlptraf::_db;
    bool ready = !algo_lib::bh_timehook_InBheapQ(db.th_send) && !db.stopped;
    u32 n_step = u32(otlptraf::c_otlphandshake_N(*db.p_framing));
    ind_beg(otlptraf::_db_topic_curs, topic, db) {
        ready = ready && topic.known;
    }ind_end;
    ind_beg(otlptraf::_db_partition_curs, part, db) {
        otlptraf::FConn *conn = otlptraf::ind_conn_Find(part.leader);
        ready = ready && conn && conn->n_step >= n_step;
    }ind_end;
    if (ready) {
        ind_beg(otlptraf::_db_partition_curs, part, db) {
            part.p_conn = otlptraf::ind_conn_Find(part.leader);
        }ind_end;
        otlptraf::StartSending();
    }
}

// Read the ApiVersions answer of FDb.c_answer, a handshake step, and send the next step.
void otlptraf::KafkaIn_ApiVersionsResponse(kapicli::ApiVersionsResponse &msg) {
    otlptraf::FConn &conn = *otlptraf::_db.c_answer->p_conn;
    OnApiVersions(conn, msg);
    otlptraf::request_Delete(*otlptraf::_db.c_answer);
    conn.n_step++;
    SendHandshake(conn);
}

// Read the Metadata answer of FDb.c_answer, a handshake step, and send the next step
// unless OnMetadata asked again.
void otlptraf::KafkaIn_MetadataResponse(kapicli::MetadataResponse &msg) {
    otlptraf::FConn &conn = *otlptraf::_db.c_answer->p_conn;
    otlptraf::request_Delete(*otlptraf::_db.c_answer);
    conn.n_step++;
    OnMetadata(conn, msg);
    if (!algo_lib::bh_timehook_InBheapQ(conn.timeout)) {
        SendHandshake(conn);
    }
}

// Read the Produce answer of FDb.c_answer: the first partition error fails its export.
void otlptraf::KafkaIn_ProduceResponse(kapicli::ProduceResponse &msg) {
    otlptraf::FExport &exp = *otlptraf::_db.c_answer->p_export;
    ind_beg(kapicli::ProduceResponse_responses_curs, tr, msg) {
        ind_beg(kapicli::TopicProduceResponse0a_partition_responses_curs, pr, tr) {
            if (pr.error_code != 0 && exp.err == "") {
                exp.err = tempstr() << "Produce answered an error" << Keyval("topic", tr.name)
                                    << Keyval("partition", pr.index) << Keyval("error_code", pr.error_code);
            }
        }ind_end;
    }ind_end;
    ProduceDone(*otlptraf::_db.c_answer);
}

// Read the next answer of a connection: find its request by correlation id, decode the
// answer by the request's API key and version, which the answer itself lacks, and
// dispatch it (KafkaIn).  An answer that names no request or does not decode closes
// the connection; else th_answer moves on to the next oldest request (ArmAnswer).
void otlptraf::cd_conn_read_Step() {
    otlptraf::FConn &conn = *otlptraf::cd_conn_read_RotateFirst();
    if (kafka::Frame *frame = otlptraf::in_GetMsg(conn)) {
        algo::memptr buf = kafka::payload_Getary(*frame);
        algo::memptr peek(buf);
        i32 cid = 0;
        otlptraf::FRequest *request = lib_kapicli::DecodeI32(peek, cid) ? otlptraf::ind_request_Find(cid) : NULL;
        cstring err;
        kapicli::ResponseHeader *msg = request ? kapicli::ResponseHeaderMsgs_KafkaDecode(buf, request->api, request->ver, err) : NULL;
        otlptraf::in_SkipMsg(conn);
        conn.answer_time = algo::CurrUnTime();
        // a handler may close CONN (SendHandshake), so the timer finds it again by node id
        i32 node_id = conn.node_id;
        otlptraf::_db.c_answer = request;
        int n = msg ? otlptraf::KafkaIn_DispatchRaw(otlptraf::KafkaIn(msg->request_api_key, (u8*)msg), UINT32_MAX) : 0;
        otlptraf::_db.c_answer = NULL;
        if (n == 0) {
            CloseConn(conn, tempstr() << "an answer does not decode" << Keyval("correlation_id", cid) << Keyval("decode", err));
        } else if (otlptraf::FConn *live = otlptraf::ind_conn_Find(node_id)) {
            ArmAnswer(*live);
        }
        if (msg) {
            kapicli::ResponseHeaderMsgs_DeleteMsg(*msg);
        }
    }
}

// Close a connection whose read or write failed.
void otlptraf::cd_conn_eof_Step() {
    otlptraf::FConn &conn = *otlptraf::cd_conn_eof_RotateFirst();
    tempstr err;
    if (conn.in_err != algo::Errcode()) {
        err << conn.in_err;
    } else if (conn.out_err != algo::Errcode()) {
        err << conn.out_err;
    } else {
        err << "the broker closed the connection";
    }
    CloseConn(conn, err);
}

// Write out what the out buffer of a connection holds; once it is empty, end the Produce
// requests that wait only to be written (-required_acks:0), and arm th_answer for the
// requests left (ArmAnswer).
void otlptraf::cd_conn_outflow_Step() {
    otlptraf::FConn &conn = *otlptraf::cd_conn_outflow_RotateFirst();
    otlptraf::out_Outflow(conn);
    // an export ProduceDone ends may start the next, whose bytes then wait in the buffer
    bool written = otlptraf::out_N(conn) == 0;
    while (written) {
        otlptraf::FRequest *request = otlptraf::zd_written_First(conn);
        written = request != NULL;
        if (written) {
            ProduceDone(*request);
            written = otlptraf::out_N(conn) == 0;
        }
    }
    ArmAnswer(conn);
}

// Connect to the broker of -url, the first connection; its handshake opens the leaders,
// and the last one through starts the sending.
void otlptraf::OpenBootstrap() {
    otlptraf::FDb &db = otlptraf::_db;
    strptr addr = algo::Pathcomp(db.cmdline.url, "/LR/LR");
    vrfy(lib_netio::ResolveMaybe(addr, db.bootstrap), tempstr() << "otlptraf: -url names no broker address"
         << Keyval("url", db.cmdline.url) << Keyval("comment", "give -url as kafka://host:port"));
    OpenConn(-1, db.bootstrap);
}
