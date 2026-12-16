---
order: 2
---

## A client in C++ with OpenACR
<a href="#a-client-in-c-with-openacr"></a>
In this tutorial you write `samp_hello`, a C++ program that writes one message
to a stream and then reads the whole stream back.  It is the program of
[Tutorial 3](/txt/x2sdk/tutorials/tut03.md), built the way X2's own tools and
samples are built: as an OpenACR target that talks to X2 through `lib_x2cli`,
the C++ client library.  Read [OpenACR: the framework under X2](/txt/x2sdk/advanced/openacr.md)
first.  It explains the tables, the generated code and the tools that the
commands below use.

The commands below are live.  `abt_md -tut` runs them in a sandbox when this page
is rebuilt, and the output shown is the output of that run.

The Docker image holds the compiler and the headers that the build needs.  On a
machine of your own, `sudo bin/x2sdk-prereq` installs them.

NOTE: The commands add a program to the tree that you run them in.  They change
its schema under `data/` and its sources under `cpp/` and `include/`.

### Starting the instance
<a href="#starting-the-instance"></a>
Start a fresh one-node instance, and create the stream that the program writes:

```
inline-command: x2sup -temp -daemon </dev/null >/dev/null
```

```
inline-command: echo 'path /public/hello -create' | x2cli
```

### Creating the program
<a href="#creating-the-program"></a>
A program here is described by rows of the schema under `data/`, and `amc`
generates its C++ data structures from them.  `acr_ed -create -target` adds the
rows of a new program, an empty source file and a header:

```
inline-command: acr_ed -create -target samp_hello -write
acr_ed.create_target  target:samp_hello
report.acr_check  records:***  n_err:0
acr.insert  dev.gitfile  gitfile:bin/samp_hello
acr.insert  dev.gitfile  gitfile:cpp/gen/samp_hello_gen.cpp
acr.insert  dev.gitfile  gitfile:cpp/samp_hello/samp_hello.cpp
acr.insert  dev.gitfile  gitfile:include/gen/samp_hello_gen.h
acr.insert  dev.gitfile  gitfile:include/gen/samp_hello_gen.inl.h
acr.insert  dev.gitfile  gitfile:include/samp_hello.h
acr.insert  dev.gitfile  gitfile:txt/exe/samp_hello/README.md
  acr.insert  dev.readmefile  gitfile:txt/exe/samp_hello/README.md      inl:N  sandbox:N  tut:N  filter:""  publish:N  narrow:N  comment:""

acr.insert  dmmeta.ns  ns:samp_hello  nstype:exe  license:Apache  comment:""
  acr.insert  dev.target  target:samp_hello
    acr.insert  dev.targdep  targdep:samp_hello.algo_lib  comment:""
    acr.insert  dev.targdep  targdep:samp_hello.lib_prot  comment:""
    acr.insert  dev.targsrc  targsrc:samp_hello/cpp/gen/samp_hello_gen.cpp        comment:""
    acr.insert  dev.targsrc  targsrc:samp_hello/cpp/samp_hello/samp_hello.cpp     comment:""
    acr.insert  dev.targsrc  targsrc:samp_hello/include/gen/samp_hello_gen.h      comment:""
    acr.insert  dev.targsrc  targsrc:samp_hello/include/gen/samp_hello_gen.inl.h  comment:""
    acr.insert  dev.targsrc  targsrc:samp_hello/include/samp_hello.h              comment:""

  acr.insert  dmmeta.ctype  ctype:samp_hello.FDb  comment:""
    acr.insert  dmmeta.field  field:samp_hello.FDb._db      arg:samp_hello.FDb      reftype:Global  dflt:""  comment:""
    acr.insert  dmmeta.field  field:samp_hello.FDb.cmdline  arg:command.samp_hello  reftype:Val     dflt:""  comment:""

  acr.insert  dmmeta.main  ns:samp_hello  ismodule:N
  acr.insert  dmmeta.nscpp  ns:samp_hello  comment:""
  acr.insert  dmmeta.nsx  ns:samp_hello  genthrow:Y  correct_getorcreate:Y  pool:algo_lib.FDb.malloc  sortxref:Y  pack:N  comment:""

acr.insert  dmmeta.ctype  ctype:command.samp_hello  comment:""
  acr.insert  dmmeta.field  field:command.samp_hello.in  arg:algo.cstring  reftype:Val  dflt:'"data"'  comment:"Input directory or filename, - for stdin"
    acr.insert  dmmeta.floadtuples  field:command.samp_hello.in  autoscan:Y  optional:N  comment:""

  acr.insert  dmmeta.ccmdline  ctype:command.samp_hello  read:Y  basecmdline:algo_lib.FDb.cmdline  comment:""
  acr.insert  dmmeta.cfmt  cfmt:command.samp_hello.Argv  printfmt:Tuple  read:Y  print:Y  sep:""  genop:Y  comment:""
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
dev.srcblock  srcblock:cpp/samp_hello/samp_hello.cpp:1  srcblocktype:copyright  target:samp_hello
dev.srcblock  srcblock:cpp/samp_hello/samp_hello.cpp:3  srcblocktype:license  target:samp_hello
dev.srcblock  srcblock:cpp/samp_hello/samp_hello.cpp:16  srcblocktype:tag  target:samp_hello
dev.srcblock  srcblock:include/samp_hello.h:1  srcblocktype:copyright  target:samp_hello
dev.srcblock  srcblock:include/samp_hello.h:3  srcblocktype:license  target:samp_hello
dev.srcblock  srcblock:include/samp_hello.h:16  srcblocktype:tag  target:samp_hello
dev.srcblock  srcblock:include/samp_hello.h:24  srcblocktype:protosect  name:samp_hello  target:samp_hello
abt.config  builddir:***  ood_src:***  ood_target:***  cache:***
report.abt  n_target:***  time:***  hitrate:***  pch_hitrate:***  n_warn:0  n_err:0  n_install:***
please execute $(acr_compl -install) to add completions support for new target
acr.update  dev.readmefile  gitfile:txt/exe/samp_hello/README.md  inl:N  sandbox:N  tut:N  filter:""  publish:N  narrow:N  comment:"samp_hello -"
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
```

The program links `lib_x2cli`, and the libraries that `lib_x2cli` speaks the
protocol with.  A target dependency row says so:

```
inline-command: printf 'dev.targdep  targdep:samp_hello.lib_x2cli  comment:""\ndev.targdep  targdep:samp_hello.lib_x2prot  comment:""\ndev.targdep  targdep:samp_hello.lib_ams  comment:""\ndev.targdep  targdep:samp_hello.lib_netio  comment:""\n' | acr -insert -check -write
report.acr_check  records:***  n_err:0
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
```

### The command line and the program's state
<a href="#the-command-line-and-the-program-s-state"></a>
A field of `command.samp_hello` is an option of the program.  `-stream` names
the stream, and `-msg` is the text to write:

```
inline-command: acr_ed -create -field command.samp_hello.stream -arg algo.cstring -comment 'Stream to write to and read' -write
report.acr_check  records:***  n_err:0
acr.insert  dmmeta.field  field:command.samp_hello.stream  arg:algo.cstring  reftype:Val  dflt:""  comment:"Stream to write to and read"
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
```

```
inline-command: acr_ed -create -field command.samp_hello.msg -arg algo.cstring -comment 'Text of the message to write' -write
report.acr_check  records:***  n_err:0
acr.insert  dmmeta.field  field:command.samp_hello.msg  arg:algo.cstring  reftype:Val  dflt:""  comment:"Text of the message to write"
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
```

A field of `samp_hello.FDb` is a global of the program.  Every request to the
gateway carries an id, and the answers carry it back.  The program keeps the
next id to use, and the id of its read, so that it knows when the read has
ended:

```
inline-command: acr_ed -create -field samp_hello.FDb.next_request_id -arg x2.RequestId -comment 'Id of the next request' -write
report.acr_check  records:***  n_err:0
acr.insert  dmmeta.field  field:samp_hello.FDb.next_request_id  arg:x2.RequestId  reftype:Val  dflt:""  comment:"Id of the next request"
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
```

```
inline-command: acr_ed -create -field samp_hello.FDb.fetch_request_id -arg x2.RequestId -comment 'Id of the read request' -write
report.acr_check  records:***  n_err:0
acr.insert  dmmeta.field  field:samp_hello.FDb.fetch_request_id  arg:x2.RequestId  reftype:Val  dflt:""  comment:"Id of the read request"
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
```

### Receiving messages from the gateway
<a href="#receiving-messages-from-the-gateway"></a>
The gateway answers with messages.  A dispatch is a generated function that
calls one handler per message type, so the program writes a function for each
type it handles and nothing for the rest.  A dispatch is also a ctype of the same
name: its field `type` holds which message a value refers to, and takes the arg of
the messages' header type field, `u32` for x2 messages.  Create the dispatch `In`,
and add the four messages that the program handles:

```
inline-command: printf '%s\n' 'dmmeta.ctype  ctype:samp_hello.In  comment:"Messages from the gateway"' 'dmmeta.field  field:samp_hello.In.type  arg:u32  reftype:Val  dflt:""  comment:"Which message"' 'dmmeta.anonfld  field:samp_hello.In.type  comment:""' 'dmmeta.dispatch  dispatch:samp_hello.In  unk:N  read:N  print:N  haslen:N  call:Y  strict:N  unkcount:Y  comment:"Messages from the gateway"' | acr -insert -check -write
report.acr_check  records:***  n_err:0
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
```

```
inline-command: acr_ed -create -key:dispatch_msg:samp_hello.In/x2.GUOpenStreamResponseMsg -write
acr_ed.create_key  ssimfile:dmmeta.dispatch_msg  pkey:samp_hello.In/x2.GUOpenStreamResponseMsg
report.acr_check  records:***  n_err:0
acr.insert  dmmeta.dispatch_msg  dispatch_msg:samp_hello.In/x2.GUOpenStreamResponseMsg  comment:""
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
# adding samp_hello.In_GUOpenStreamResponseMsg to cpp/samp_hello/samp_hello.cpp

void samp_hello::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
}

dev.srcblock  srcblock:cpp/samp_hello/samp_hello.cpp:29  srcblocktype:plaintext  target:samp_hello
dev.srcblock  srcblock:cpp/samp_hello/samp_hello.cpp:30  protoline:30  srcblocktype:func  name:samp_hello.In_GUOpenStreamResponseMsg  target:samp_hello  proto:"void samp_hello::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {"  args:"x2::GUOpenStreamResponseMsg &msg) {"  acrkey:dmmeta.dispatch_msg:samp_hello.In/x2.GUOpenStreamResponseMsg
```

```
inline-command: acr_ed -create -key:dispatch_msg:samp_hello.In/x2.Txnmsg -write
acr_ed.create_key  ssimfile:dmmeta.dispatch_msg  pkey:samp_hello.In/x2.Txnmsg
report.acr_check  records:***  n_err:0
acr.insert  dmmeta.dispatch_msg  dispatch_msg:samp_hello.In/x2.Txnmsg  comment:""
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
# adding samp_hello.In_Txnmsg to cpp/samp_hello/samp_hello.cpp

void samp_hello::In_Txnmsg(x2::Txnmsg &msg) {
}

dev.srcblock  srcblock:cpp/samp_hello/samp_hello.cpp:33  protoline:33  srcblocktype:func  name:samp_hello.In_Txnmsg  target:samp_hello  proto:"void samp_hello::In_Txnmsg(x2::Txnmsg &msg) {"  args:"x2::Txnmsg &msg) {"  acrkey:dmmeta.dispatch_msg:samp_hello.In/x2.Txnmsg
```

```
inline-command: acr_ed -create -key:dispatch_msg:samp_hello.In/x2.GUEndRequestMsg -write
acr_ed.create_key  ssimfile:dmmeta.dispatch_msg  pkey:samp_hello.In/x2.GUEndRequestMsg
report.acr_check  records:***  n_err:0
acr.insert  dmmeta.dispatch_msg  dispatch_msg:samp_hello.In/x2.GUEndRequestMsg  comment:""
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
# adding samp_hello.In_GUEndRequestMsg to cpp/samp_hello/samp_hello.cpp

void samp_hello::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
}

dev.srcblock  srcblock:cpp/samp_hello/samp_hello.cpp:36  protoline:36  srcblocktype:func  name:samp_hello.In_GUEndRequestMsg  target:samp_hello  proto:"void samp_hello::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {"  args:"x2::GUEndRequestMsg &msg) {"  acrkey:dmmeta.dispatch_msg:samp_hello.In/x2.GUEndRequestMsg
```

```
inline-command: acr_ed -create -key:dispatch_msg:samp_hello.In/x2.GUAckMsg -write
acr_ed.create_key  ssimfile:dmmeta.dispatch_msg  pkey:samp_hello.In/x2.GUAckMsg
report.acr_check  records:***  n_err:0
acr.insert  dmmeta.dispatch_msg  dispatch_msg:samp_hello.In/x2.GUAckMsg  comment:""
report.acr  n_select:***  n_insert:***  n_delete:***  n_ignore:***  n_update:***  n_file_mod:***  n_badline:0
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
# adding samp_hello.In_GUAckMsg to cpp/samp_hello/samp_hello.cpp

void samp_hello::In_GUAckMsg(x2::GUAckMsg &msg) {
}

dev.srcblock  srcblock:cpp/samp_hello/samp_hello.cpp:39  protoline:39  srcblocktype:func  name:samp_hello.In_GUAckMsg  target:samp_hello  proto:"void samp_hello::In_GUAckMsg(x2::GUAckMsg &msg) {"  args:"x2::GUAckMsg &msg) {"  acrkey:dmmeta.dispatch_msg:samp_hello.In/x2.GUAckMsg
```

- `x2.GUOpenStreamResponseMsg` answers the request to open the stream, and
  says where the stream ends.
- `x2.Txnmsg` is a record of the stream, holding one or more messages.
- `x2.GUEndRequestMsg` says that the gateway has finished a request.
- `x2.GUAckMsg` says that the gateway refused a write.

### The source
<a href="#the-source"></a>
The SDK carries the source in `conf/samp_hello.txt`.  Copy it over the empty
source that `acr_ed` made:

```
inline-command: cp conf/samp_hello.txt cpp/samp_hello/samp_hello.cpp
```

`Main` installs two hooks in `lib_x2cli` and connects.  `OnMsg` hands every
message from the gateway to the dispatch.  `OnAuthOk` runs once the gateway has
accepted the client, and asks it to open the stream for append:

```
inline-command: sed -n '/^static void OnMsg/,/^}/p;/^static void OnAuthOk/,/^}/p;/^void samp_hello::Main/,/^}/p' cpp/samp_hello/samp_hello.cpp
static void OnMsg(int &/*ctx*/, ams::MsgHeader &msg) {
    samp_hello::In_DispatchVoid(msg);
}
static void OnAuthOk() {
    lib_x2cli::OpenStream(NextRequestId(), x2::Openmode(x2_Openmode_append), 'A', samp_hello::_db.cmdline.stream);
}
void samp_hello::Main() {
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_hello";
    lib_x2cli::_db.cmdline.quiet = true;
    static int ctx;
    lib_x2cli::h_msg_Set2(ctx, OnMsg);
    lib_x2cli::h_auth_ok_Set0(OnAuthOk);
    // an empty list names every gateway of the instance that temp/x2dir points at
    lib_x2cli::InstallGwList("", false, "0-0", "ext");
    lib_x2cli::BeginConnect();
    samp_hello::_db.next_request_id = x2::RequestId(lib_ams::_db.proc_id, 1);
    samp_hello::MainLoop();
}
```

The answer to the open names the stream's end.  The program writes `-msg` at
that seq, then reads the stream from seq 0 through the new message.  Each
record that arrives is printed, and the end of the read ends the program:

```
inline-command: sed -n '/^void samp_hello::In_/,/^}/p' cpp/samp_hello/samp_hello.cpp
void samp_hello::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    algo::ByteAry payload;
    x2::RawMsg_FmtAlloc(ary_GetAlloc(payload), algo::strptr_ToMemptr(samp_hello::_db.cmdline.msg));
    algo::ByteAry seqbuf;
    lib_x2cli::FConn *conn = lib_x2cli::StreamConn(msg.stream_id);
    lib_x2cli::PublishSeqmsg(*conn, seqbuf, x2::SeqmsgId(msg.stream_id, algo::SeqType(msg.end_seq)), (ams::MsgHeader*)payload.ary_elems);
    samp_hello::_db.fetch_request_id = NextRequestId();
    x2::FetchFlags flags;
    x2::acklevel_Set(flags, 1);
    lib_x2cli::Fetch(samp_hello::_db.fetch_request_id, msg.stream_id, 0, msg.end_seq + 1, flags);
}
void samp_hello::In_Txnmsg(x2::Txnmsg &msg) {
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        if (x2::RawMsg *raw = x2::RawMsg_Castdown(payload)) {
            prlog(algo::memptr_ToStrptr(x2::data_Getary(*raw)));
        }
    }ind_end;
}
void samp_hello::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    if (msg.request_id == samp_hello::_db.fetch_request_id) {
        algo_lib::ReqExitMainLoop();
    }
}
void samp_hello::In_GUAckMsg(x2::GUAckMsg &msg) {
    if (msg.reason.value != x2_Reason_Success) {
        prerr("samp_hello.refused" << Keyval("reason", msg.reason));
        algo_lib::ReqExitMainLoop();
    }
}
```

### Building and running
<a href="#building-and-running"></a>
`amc` generates the program's data structures and dispatch, and `abt` compiles
and links it into `bin/samp_hello`:

```
inline-command: amc && abt samp_hello -build -install
report.amc  n_cppfile:***  n_cppline:***  n_ctype:***  n_func:***  n_xref:***  n_filemod:***
abt.config  builddir:***  ood_src:***  ood_target:***  cache:***
report.abt  n_target:***  time:***  hitrate:***  pch_hitrate:***  n_warn:0  n_err:0  n_install:***
```

The program finds the instance through `temp/x2dir`, the same way `x2cli` does.
Run it:

```
inline-command: samp_hello -stream:/public/hello -msg:'hello from C++'
hello from C++
```

Run it again.  The second message goes after the first, and the read prints
both:

```
inline-command: samp_hello -stream:/public/hello -msg:'hello again'
hello from C++
hello again
```

Name a stream that does not exist, and the gateway refuses the open.
`lib_x2cli` prints the gateway's error and ends the program with exit code 1:

```
inline-command: samp_hello -stream:/public/nosuch -msg:'hello' 2>&1; echo "exit code $?"
samp_hello.gw_error  reason:"Bad stream name"  text:/public/nosuch
exit code 1
```

### Stopping the instance
<a href="#stopping-the-instance"></a>
```
inline-command: echo 'runlevel -update -target:shutdown' | x2cli -r
from       runlevel  target
x2txn-0-0  service   shutdown
```

The samples of the SDK are built the same way, with more tables and more
handlers.  `samp_cat` copies one stream to another, and `samp_ckpt` adds a
checkpoint ([Tutorial 4](/txt/x2sdk/tutorials/tut04.md)).
[Making your own program from a sample](/txt/x2sdk/advanced/openacr.md#making-your-own-program-from-a-sample)
shows how to start from one of them.
