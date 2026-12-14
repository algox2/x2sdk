## NATS / JetStream compatibility
<a href="#nats-jetstream-compatibility"></a>
Denominator: the NATS spec surface (nats.go StreamConfig/ConsumerConfig, the
$JS.API subjects).  For each item the disposition is one of:

- **S — satisfy**: x2 has (or trivially maps to) the primitive; the client
  observes the expected result.  `S*` = already done.
- **≈ — substitute & echo**: x2 gives an equal-or-stronger guarantee by its own
  means; echo what the client asked, the difference is invisible.
- **↓ — report-down**: x2 gives less than asked and the client relies on it;
  map to the real value and report it, never silently under-deliver.
- **✗ — decline**: x2 genuinely can't and it is niche/unreasonable; refuse with
  nats-server's error code.

The one test behind all four: *would doing less silently mislead the client
about a guarantee it depends on?*  If yes -> S or ↓, never ≈/silent.

### Core NATS
<a href="#core-nats"></a>

| Item                                               | Disp | x2 mapping / note |
| -------------------------------------------------- | ---- | ----------------- |
| CONNECT/INFO/PING/PONG/PUB/HPUB/SUB/UNSUB/MSG/HMSG | S*   | done |
| queue groups, request/reply                        | S*   | done, cross-gateway |
| echo:false                                         | S*   | echo:false applies to interest delivery (a subject with no stream, and the Core copy of a transformed JetStream publish), plain and queue, local and across gateways; a subscription that reads a stream receives every record, its publisher's included |
| per-subject ACL                                    | S*   | a subject whose natural path has an ancestor entry is that path's stream, judged by its rows at every gate, a JetStream stream's records by their subjects; a denied client is refused SUB and PUB |
| cross-protocol read/write                          | S*   | a governed subject's records are its natural path's stream, shared with Kafka, RESP and MQTT; a literal subject that names a link resolves to the link's target for a publish and a subscribe, and a delivery carries the subscribed name; a wildcard matches the streams in its subtree and follows no link, unlike a native `%` at a leaf; a subject with no stream is stored nowhere; a record another protocol writes to a JetStream subject stream, which root alone may write (through a link), reads on that stream's subject |
| wildcard-only first publish                        | S*   | a publish with no stream is delivered by interest to the matching subscriptions on every gateway, so a wildcard subscriber on any gateway receives it |
| inbox namespace                                    | S*   | a client's `_INBOX.X` in a SUB, a reply-to and a push consumer's deliver subject is written `_INBOX.<tag>.X`, the tag a keyed hash of its principal, and read back untagged; a reply reaches that principal's subscriptions alone, on any gateway |
| JetStream API by the ACL                           | S*   | `+c` on `/nats/stream` to make a stream and ownership to remove it, `+r` on the stream's path (and a mirror's origin) for every other request, a stream without it answering as absent, `+w` to update or purge it (and on an interest or workqueue stream to pull or ack, since its acks remove records), `+r` on every governed path a mask can match and on each origin at create and update (10069) |

### $JS.API operations
<a href="#-js-api-operations"></a>

| Item                                                       | Disp | x2 mapping / note |
| ---------------------------------------------------------- | ---- | ----------------- |
| STREAM/CONSUMER create/info/names/list/delete/update/purge | S*   | done |
| STREAM.MSG.GET (seq)                                       | S*   | done; `last_by_subj` is served too |
| stream sequence                                            | ≈    | a JetStream sequence is a position on the partition plus one; other streams' records and the markers that open and close a subject stream take positions too, so a new stream's first message takes the sequence after its subject stream's opening marker, seq 2 only on a partition nothing else has written to, and sequences have gaps, which STREAM.INFO reports as num_deleted |
| DIRECT.GET                                                 | S*   | done; the one-record fetch of STREAM.MSG.GET, answered as a raw message |
| KV ($KV.*)                                                 | S*   | done; a bucket is a keyed stream (subjects $KV.<b>.<k>, history = max_msgs_per_subject); put/get/del = publish/get/purge over x2 keyed records |
| Object store ($OBJ.*)                                      | S*   | done; a chunked stream over x2 streams |
| STREAM.MSG.DELETE                                          | ✗    | x2 log is append-only; mid-log delete not native; niche |
| ACCOUNT.PURGE, templates                                   | ✗    | admin/niche |
| CONSUMER.PAUSE                                             | S*   | done; the consumer holds delivery until pause_until |
| priority (PIN/UNPIN, groups)                               | ✗    | not served |

### Publish headers
<a href="#publish-headers"></a>

| Item                                                 | Disp   | x2 mapping / note |
| ---------------------------------------------------- | ------ | ----------------- |
| Nats-Expected-Last-Sequence                          | S*     | judged against the partition's end, which is the JetStream sequence; unlike nats-server, a record of another stream on the partition moves that end and refuses the publish |
| Nats-Expected-Last-Sequence on a later batch message | S*     | fails the batch with 10164; nats-server answers 10071 instead when the value is not the stream's last sequence |
| Nats-Expected-Last-Subject-Sequence                  | S*     | judged against the newest record of the key |
| Nats-TTL                                             | S* / ↓ | the record's expiry: every JetStream reader passes over it once the TTL passes, so MSG.GET, DIRECT.GET and KV Get return the subject's previous record or not found, and a new consumer skips it; a malformed TTL or one under 1s draws 10165, and a stream without allow_msg_ttl 10166; ↓ STREAM.INFO, KV Status and a consumer's num_pending count an expired record until retention frees it, and no delete marker is written; ↓ max_age still hides a record whose TTL is longer, or `never`, where nats-server keeps a `never` record past max_age (ADR-43) |
| Nats-Msg-Id                                          | S*     | judged across gateways and partition moves, and ahead of the stream's limits |

### StreamConfig (spec fields)
<a href="#streamconfig-spec-fields-"></a>

| Field                                                                                                | Disp   | x2 mapping / note |
| ---------------------------------------------------------------------------------------------------- | ------ | ----------------- |
| name, subjects, first_seq                                                                            | S*     | done |
| duplicate_window                                                                                     | S* / ↓ | done; ↓ a stream whose msgids outgrow the dedup memory (topo dedupmb) holds a shorter window, and a retry older than it may store twice; `dedup_cut` names the stream and how far the window falls short, and `txn -dedup` lists the window it holds now; STREAM.INFO shows the configured window, since nats has no field for a shorter one and a client writes the config back on update |
| retention: limits                                                                                    | ≈      | echo; a client sets max_* but does not assert eviction; x2 keeps the stream bounded its own way |
| retention: interest / workqueue                                                                      | S* / ≈ | a record is hidden from every reader and STREAM.INFO once its consumers acked it, read off their ack floors and pending deliveries; STREAM.INFO and CONSUMER.INFO, which answer only a caller that may read the stream, start each consumer of the stream on the gateway asked and count the acked records out, on a gateway that never served the consumer too; a deleted workqueue consumer leaves its ack floor; of two overlapping workqueue consumers created at once through two gateways, the one that the cluster records first stands everywhere and the other's create is refused (10100/10099); ≈ by design for an ack above the consumer's floor: the floor is a position, as a Kafka offset is, so an acked record above it reappears in STREAM.INFO, MSG.GET and DIRECT.GET on the other gateways until the floor passes it, and is delivered again after a restart (at-least-once); a stop saves every moved floor first, so a crash, or a stop that takes more than a second to save them, loses the last second's floor; the policy may not change on update (10052), where nats-server allows limits<->interest |
| max_msgs/max_bytes/max_age/max_msgs_per_subject                                                      | S* / ↓ | a zero max_msgs, max_bytes or max_msgs_per_subject is unset and reads back as -1, as on nats-server, and a zero max_age reads back as 0, as there; a limit hides, it does not delete: it hides the oldest records from every reader and from STREAM.INFO (max_bytes under discard old is judged by the partition's appender, which sees every record's size and writes the floor to `/sys/cmd` at most once a second; every gateway hides the records below it), and the records stay for x2 retention; a consumer of the whole stream counts a record a limit or a rollup hides in num_pending until it passes over it, above nats-server's count; ↓ max_bytes holds within a second of appends past the bound, and after an appender handoff a stream holds up to twice max_bytes, plus what the old appender appended after its last floor row, until the new appender has appended max_bytes, an excess that stays while writes stop; max_bytes counts every stored message until the floor passes it, also one that max_msgs_per_subject, a rollup, a purge, max_age, a message TTL or an ack under interest or workqueue retention hides, so combined with one of them the floor can hide records nats-server keeps |
| max_msg_size                                                                                         | ≈      | echo in INFO; not asserted; 0 reads back as -1, as on nats-server |
| discard                                                                                              | S*     | `old` lets the limits hide the oldest; `new` refuses the publish, or the atomic batch whole, that would cross max_msgs or max_bytes, and hides nothing |
| discard_new_per_subject                                                                              | ≈      | echo; not observed |
| num_replicas                                                                                         | ≈ / ↓  | 0 is unset and reads back as 1, as on nats-server; ↓ the stored value is echoed, and nothing in x2's replication reads it, so it does not describe x2's durability |
| storage, compression, placement                                                                      | ≈      | echo; x2's own layer, invisible |
| no_ack                                                                                               | S      | small: skip ack tracking for the stream's consumers -- observed (client does not ack) |
| sealed                                                                                               | S*     | done; an update seals, and a sealed stream refuses publish and purge with 10109 |
| deny_purge                                                                                           | S*     | done; PURGE refused with 10110, and an update may not cancel it |
| republish                                                                                            | S* / ↓ | a Core subscriber of the destination receives a copy of each stored record, read off the stream, under the stream's read grant; ↓ a copy is never stored, so a destination overlapping a stream is refused (10052); the first copy per subject after a read starts can carry Nats-Last-Sequence 0, and a copy can name a purged message |
| subject_transform                                                                                    | S*     | a publish is stored under the mapped subject, and its Core subscribers receive it as published; a publish the transform would move under another ACL entry is refused (10077); wildcard, $n and partition are served, split, slice, left, right and random refused (10156) |
| mirror                                                                                               | S* / ↓ | a view of the origin's directory at the origin's sequences; its own floors, limits and consumers; an origin purge stays the origin's, a rollup reaches it; the origin's delete is refused while a mirror reads it (10050); opt_start_seq and opt_start_time are resolved once at the create, and a purge of a mirror counts exactly, so the count, subjects and pending are exact; ↓ an opt_start_seq past the origin's last sequence + 1 counts the records the origin stores below it after the create, which delivery skips; transforms, external, a mirror of a mirror, max_age, max_msgs, max_bytes and promotion refused (10052) |
| sources                                                                                              | S* / ↓ | one gateway copies each origin into the stream's own sequence with Nats-Stream-Source; filter, transforms, opt_start_seq and opt_start_time served; a transform moving a subject under another ACL entry copies nothing; ↓ around a gateway joining or stopping, two gateways may copy for up to 3 s, so a message may arrive twice; external refused (10052); at most 64 per stream |
| consumer_limits                                                                                      | ≈      | echo; x2 has its own bounds |
| allow_direct / mirror_direct                                                                         | S      | ride DIRECT.GET |
| allow_rollup_hdrs / allow_msg_ttl / allow_msg_counter / allow_atomic(_batched) / allow_msg_schedules | S* / ✗ | allow_rollup_hdrs, allow_msg_ttl and allow_atomic are served (see Nats-TTL); allow_msg_ttl may be turned on by an update and never off (10052); allow_msg_counter and allow_msg_schedules are refused |
| subject_delete_marker_ttl                                                                            | ↓      | stored and echoed, so a KV bucket with LimitMarkerTTL is made; at least 1s, refused on a mirror (10052), and it turns on allow_msg_ttl and rollups as nats-server does; ↓ no marker is written, so a watcher learns of no expiry |
| description, metadata, template_owner, persist_mode                                                  | ≈      | advisory / x2's own |

### ConsumerConfig (spec fields)
<a href="#consumerconfig-spec-fields-"></a>

| Field                                                                                                             | Disp   | x2 mapping / note |
| ----------------------------------------------------------------------------------------------------------------- | ------ | ----------------- |
| durable_name/name, ack_policy, ack_wait, max_deliver, opt_start_seq, opt_start_time, max_ack_pending, max_waiting | S*     | done; a consumer the client leaves unnamed is named by the gateway |
| deliver_policy all/new/by_start_sequence                                                                          | S*     | done |
| filter_subject (one)                                                                                              | S*     | done |
| -NAK with a delay, +TERM with a reason                                                                            | S*     | a `-NAK` with a JSON `delay` redelivers once the delay passes; a `+TERM` reason is accepted |
| ack with a reply subject (AckSync, double ack)                                                                    | ≈      | an ack the consumer's floor passes is answered once the cluster has stored that floor, about one round trip to the txn later, so the answer means the ack is stored; an ack above the floor, or one that another gateway's higher floor overtook, is answered at once and is not stored; an ack ignored for lack of +w is not answered |
| deliver_subject, deliver_group, idle_heartbeat                                                                    | S*     | done |
| replay_policy instant                                                                                             | S*     | done |
| deliver_policy last                                                                                               | S*     | done |
| deliver_policy by_start_time                                                                                      | S*     | starts at the stream's first record and passes over the records sequenced before the start time; until it reaches the start time its num_pending is above nats-server's exact count |
| deliver_policy last_per_subject                                                                                   | S*     | done |
| filter_subjects (multiple)                                                                                        | S*     | a consumer with several masks reads the partition and delivers the records any mask matches |
| headers_only                                                                                                      | S*     | done |
| backoff                                                                                                           | S*     | each delivery attempt waits its entry of the list before it falls due again, and the last entry repeats; a list of more than 100 entries is refused |
| max_batch/max_expires/max_bytes                                                                                   | S*     | a pull that asks for more than a cap is refused with the 409 status naming it; a pull's own max_bytes ends it when the next record does not fit |
| flow_control                                                                                                      | ≈      | accepted and never exercised: no flow control request is sent, and delivery backpressure keeps a slow receiver from being overwhelmed |
| replay_policy original                                                                                            | ✗      | refused as not implemented; records go out as fast as the reader takes them |
| rate_limit_bps                                                                                                    | ✗      | refused as not implemented |
| inactive_threshold                                                                                                | S*     | done; an ephemeral consumer with no receiver is deleted |
| pause_until                                                                                                       | S*     | done; set at create or by CONSUMER.PAUSE |
| update (CONSUMER.CREATE with action update or none)                                                               | S* / ↓ | changes ack_wait, max_deliver, backoff, max_ack_pending, headers_only, inactive_threshold and the pull caps in place on every gateway: a changed wait moves the deadlines already waiting; the fields nats-server keeps fixed draw 10012 with its text, from nats-server's checkNewConsumerConfig; ↓ deliver_subject and deliver_group are fixed too (10012), since a push consumer's bindings are made once; ↓ filter_subject(s) is fixed (10012, filter subject can not be updated; 10100 first when it overlaps a workqueue rival), since acks below the read position are inferred under the filter; delete and re-create the consumer |
| priority_policy/timeout/groups                                                                                    | ✗      | not served |
| num_replicas, mem_storage, sample_freq, description, metadata                                                     | ≈      | advisory / x2's own |
