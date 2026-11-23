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
// Target: pyx2 (so) -- Python extension module: an X2 client built on lib_x2cli
// Exceptions: yes
// Source: cpp/pyx2/pyx2.cpp
//
// pyx2 is lib_x2cli loaded into a Python process.  The interpreter imports the
// shared object, PyInit_pyx2 runs the generated Load, which initializes every
// library of the closure, and the module then offers one class, Connector, whose
// methods map to the library's calls.  This file holds the module, the
// Connector, and the wait that every blocking call is made of.
// The library runs on the thread that calls into the connector.  A call that has
// to wait for the gateway runs the library's main loop in slices of at most a
// tenth of a second, with the GIL released, so other Python threads run while it
// waits and a KeyboardInterrupt ends the wait at the next slice.  The handlers
// the loop dispatches to (read.cpp, write.cpp) touch only the in-memory database
// and never Python, and each one that changes what a Python call waits on ends
// the slice (Wake).  So the loop never runs while Python holds the data, and the
// data never changes under Python.

#include "include/algo.h"
#include "include/pyx2.h"

// -----------------------------------------------------------------------------

// Return the request id of the app's next request.
x2::RequestId pyx2::NextRequestId() {
    x2::RequestId ret = pyx2::_db.next_request_id;
    pyx2::_db.next_request_id.value++;
    return ret;
}

// End the slice of the main loop that is running, so the Python call waiting in
// it tests its condition.  A handler calls it when it has changed what a call may
// be waiting on.
void pyx2::Wake() {
    algo_lib::ReqExitMainLoop();
}

// Raise pyx2.Error with TEXT, and return NULL, which a CPython function returns
// to say that it raised.
PyObject *pyx2::RaiseError(algo::strptr text) {
    PyErr_SetString(pyx2::_db.error, Zeroterm(tempstr(text)));
    return NULL;
}

// Return true when the calling thread made the connector.  Otherwise raise
// RuntimeError and return false.  The library is single-threaded and its loop
// runs with the GIL released, so a second thread calling in would mutate the
// database under the first.
bool pyx2::CheckOwner() {
    bool ret = pyx2::_db.made && u64(PyThread_get_thread_ident()) == pyx2::_db.owner;
    if (!pyx2::_db.made) {
        PyErr_SetString(PyExc_RuntimeError, "pyx2: no Connector exists");
    } else if (!ret) {
        PyErr_SetString(PyExc_RuntimeError, "pyx2: the Connector belongs to the thread that made it");
    }
    return ret;
}

// Return true when the calling thread owns the connector and the connection has
// not ended for good.  Otherwise raise, RuntimeError or pyx2.Error, and return
// false.  Every call that asks the gateway for something checks it, so a program
// that goes on after close or after the library gave up hears so at once.
bool pyx2::CheckLive() {
    bool ret = pyx2::CheckOwner();
    if (ret && pyx2::_db.ended) {
        pyx2::RaiseError("the connection to X2 has ended");
        ret = false;
    }
    return ret;
}

// Read TIMEOUT, a Python number of seconds or None, into the clock value
// DEADLINE at which a wait ends.  None, or no argument, waits forever.  Return
// false with TypeError raised when TIMEOUT is neither.
bool pyx2::ReadDeadline(PyObject *timeout, algo::SchedTime &deadline) {
    bool ret = true;
    deadline = algo::SchedTime(u64(INT64_MAX));
    if (timeout && timeout != Py_None) {
        double secs = PyFloat_AsDouble(timeout);
        ret = !PyErr_Occurred();
        if (ret) {
            algo::SchedTime now = algo::CurrSchedTime();
            deadline = algo::SchedTime(now.value + algo::ToSchedTime(secs > 0 ? secs : 0).value);
        }
    }
    return ret;
}

// Return the bytes the reads hold that no Reader has taken: the batch each read
// is filling.  A batch Python took is Python's, and is not counted.
u64 pyx2::UntakenBytes() {
    u64 ret = 0;
    ind_beg(pyx2::_db_zd_read_curs, read, pyx2::_db) {
        if (read.p_batch) {
            ret += u64(ary_N(read.p_batch->buf));
        }
    }ind_end;
    return ret;
}

// Return true when the reads hold readbuf bytes or more untaken.
bool pyx2::ReadFullQ() {
    return pyx2::UntakenBytes() >= pyx2::_db.readbuf;
}

// Raise pyx2.Error saying which reads hold the bytes that stop a Reader from
// waiting, and return NULL.
PyObject *pyx2::RaiseReadFull() {
    tempstr text;
    text << "the reads of";
    ind_beg(pyx2::_db_zd_read_curs, read, pyx2::_db) {
        if (read.p_batch && ary_N(read.p_batch->buf) > 0) {
            text << (read.metric ? algo::strptr(" (metrics)") : algo::strptr(""));
            ind_beg(pyx2::read_zd_readstream_curs, readstream, read) {
                text << " " << readstream.name;
            }ind_end;
        }
    }ind_end;
    text << " hold " << pyx2::UntakenBytes() << " bytes no Reader has taken, and readbuf is "
         << pyx2::_db.readbuf << "; take their records or close them, or raise readbuf";
    return pyx2::RaiseError(text);
}

// Run one slice of a wait that ends at DEADLINE, and return true when the caller
// may test its condition and wait again.  NEED_INPUT says whether what the caller
// waits for arrives from the gateway: a record, pubcredit, an answer.  A wait that
// needs only the out-buffers to drain, or the connections to close, runs its
// slice with input held (lib_x2cli::ReadPause) while the reads hold readbuf bytes
// untaken, so the bound holds through it.  A wait that needs input while the reads
// hold readbuf bytes untaken raises pyx2.Error naming them (RaiseReadFull), since
// reading on would grow the reads past readbuf and holding input would hold the
// wait forever.  The slice runs the library's main loop
// with the GIL released until a handler wakes it (Wake), a tenth of a second
// passes, or DEADLINE comes.  A false return means DEADLINE has passed, or else a
// Python exception is set: a pending signal raised its exception, the library
// threw, or the connection ended for good.
//
// The connection ends for good when the library gives up on it, which it says
// the way it says it to an executable: it sets the exit code and asks the main
// loop to stop.  Its retry budget is spent, or the gateway refused this client in
// a way no retry cures.  Every later call then raises at once.
bool pyx2::WaitSlice(algo::SchedTime deadline, bool need_input) {
    algo::SchedTime now = algo::CurrSchedTime();
    bool full = pyx2::ReadFullQ();
    bool ret = !pyx2::_db.ended && now < deadline;
    if (ret && need_input && full) {
        // a wait whose deadline passed is a timeout, and no refusal
        pyx2::RaiseReadFull();
        ret = false;
    }
    if (ret) {
        bool hold = full;
        if (hold != lib_x2cli::_db.read_held) {
            lib_x2cli::ReadPause(hold);
        }
        u64 slice = now.value + algo::ToSchedTime(0.1).value;
        algo_lib::_db.limit = algo::SchedTime(slice < deadline.value ? slice : deadline.value);
        tempstr err;
        // the slice keeps the thread state where a checkpoint hook can take the
        // GIL back for its callback (cpp/pyx2/ckpt.cpp)
        pyx2::_db.tstate = PyEval_SaveThread();
        try {
            pyx2::MainLoop();
        } catch (algo_lib::ErrorX &x) {
            err << x;
        }
        PyEval_RestoreThread(pyx2::_db.tstate);
        pyx2::_db.tstate = NULL;
        pyx2::_db.ended = algo_lib::_db.exit_code != 0;
        if (PyErr_Occurred()) {
            // a checkpoint reader callback raised, and its exception is the answer
            ret = false;
        } else if (ch_N(err) > 0) {
            pyx2::RaiseError(err);
            ret = false;
        } else if (pyx2::_db.ended) {
            pyx2::RaiseError("the connection to X2 has ended; the library gave up reconnecting");
            ret = false;
        } else if (PyErr_CheckSignals() != 0) {
            ret = false;
        }
    } else if (pyx2::_db.ended) {
        pyx2::RaiseError("the connection to X2 has ended; the library gave up reconnecting");
    }
    return ret;
}

// Raise pyx2.Timeout with TEXT, which says what did not happen before the
// timeout, unless another exception is already set, and return NULL.  A wait
// whose slice returned false calls it: either the slice set the exception that
// ended the wait, or the deadline passed and nothing did.
PyObject *pyx2::RaiseTimeout(algo::strptr text) {
    if (!PyErr_Occurred()) {
        PyErr_SetString(pyx2::_db.timeout, Zeroterm(tempstr(text)));
    }
    return NULL;
}

// -----------------------------------------------------------------------------

// Hand each message the gateway sends to this module's dispatch, after
// lib_x2cli's own handlers have seen it.
static void MsgCb(int &, ams::MsgHeader &msg) {
    pyx2::In_DispatchVoid(msg);
}

// End the slice a Python call waits in.  lib_x2cli calls it when a connection
// drains its out-buffer: a publish waits for it, and it reaches the app as no
// message.
static void WakeCb() {
    pyx2::Wake();
}

// A connection logged in: end the slice, since a call may wait for the login,
// and start the resume of a checkpoint reader, whose first request may go out
// now and not before.
static void AuthOkCb() {
    pyx2::Wake();
    if (lib_x2cli::_db.c_ckpt) {
        lib_x2cli::CkptBegin();
    }
}

// The connection CONN dropped: settle the acked publishes and end the commands
// that went out on it.
static void DisconnectCb(pyx2::FDb &db, lib_x2cli::FConn &conn) {
    pyx2::WriteDisconnect(db, conn);
    pyx2::CmdDisconnect(conn);
}

// Wire this module into lib_x2cli, which Load has initialized.  The connection
// itself waits for a Connector.
void pyx2::Main() {
    lib_x2cli::h_msg_Set2(pyx2::_db.h_msg_ctx, MsgCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::h_outflow_Set0(WakeCb);
    lib_x2cli::h_disconnect_Set2(pyx2::_db, DisconnectCb);
}

// -----------------------------------------------------------------------------

// Connector.__new__: make the process's one connection to X2 and return it, with
// the connect under way.  The arguments are those of x2read:
//   GW        the gateways the client may use and its policy, as -gw takes them;
//             empty for every gateway of the local instance ($X2INITDIR)
//   USER, ROOT, TOKEN  who to authenticate as, as -user, -r and -token
//   PROC      the -proc a native-api userproc was started with; it connects
//             over the shm pair x2sup made instead of over TCP
//   TLS       the TLS configuration to dial with, as -tlsconf
//   RETRY, BACKOFF, CONN_TIMEOUT  the reconnect budget, as -conn_max_retry,
//             -conn_backoff and -conn_timeout
//   HB        ask the gateway for heartbeats
//   SCHEMA    how the payload schemas records name are loaded, as -schema
//   QUIET     keep the library's connect and disconnect lines off stderr
//   PUBCREDIT follow the gateway's pubcredit, as x2write does; False publishes
//             blindly, as a client that ignores the credit does
//   READBUF   the bytes the reads may hold that no Reader took (WaitSlice)
//   IN_       the directory of the tables the libraries read, the TLS
//             configurations among them, as an executable's -in; the generated
//             Load of a shared object reads none
//   CUT, STATE, INPUTS, OUTPUTS  make a checkpoint reader (CkptSetup)
// A process holds one Connector, since lib_x2cli is one instance per process.
// The call returns at once.  Every request made before the login goes out with
// it, so a program asks for its reads and writes and then waits on them.
// wait_connected waits for the login itself.
static PyObject *Connector_New(PyTypeObject *type, PyObject *args, PyObject *kwds) {
    const char *gw = "";
    const char *user = "";
    int root = 0;
    const char *token = "";
    const char *proc = "";
    const char *tls = "";
    unsigned int retry = 6;
    double backoff = 10.0;
    double conn_timeout = 0.0;
    int hb = 0;
    const char *schema = "none";
    int quiet = 1;
    unsigned long long readbuf = 256ull << 20;
    const char *in = "data";
    const char *cut = "";
    const char *state = "";
    PyObject *inputs = NULL;
    PyObject *outputs = NULL;
    int pubcredit = 1;
    const char *kwlist[] = {"gw", "user", "root", "token", "proc", "tls", "retry", "backoff", "conn_timeout", "hb", "schema", "quiet", "readbuf", "in_", "cut", "state", "inputs", "outputs", "pubcredit", NULL};
    bool ok = PyArg_ParseTupleAndKeywords(args, kwds, "|sspsssIddpspKsssOOp", (char**)kwlist, &gw, &user, &root, &token, &proc, &tls, &retry, &backoff, &conn_timeout, &hb, &schema, &quiet, &readbuf, &in, &cut, &state, &inputs, &outputs, &pubcredit);
    x2::Schemaload schemaload;
    PyObject *ret = NULL;
    if (!ok) {
        // the parser raised
    } else if (pyx2::_db.made) {
        pyx2::RaiseError("a process holds one Connector, and this one has made it");
    } else if (readbuf > (2ull << 30)) {
        // a batch indexes its records by u32 offset (FBatch.off), and one slice may
        // read past readbuf, so readbuf stays at half the range
        pyx2::RaiseError(tempstr() << "readbuf " << u64(readbuf) << " is above 2 GiB, the most a read may hold untaken");
    } else if (!value_SetStrptrMaybe(schemaload, schema)) {
        pyx2::RaiseError(tempstr() << "bad schema " << schema << "; it takes what x2read -schema takes");
    } else if (ch_N(algo::strptr(cut)) > 0 && (!ch_N(algo::strptr(state)) || !inputs)) {
        pyx2::RaiseError("a checkpoint reader names its cut, its state stream and its inputs");
    } else if (ch_N(algo::strptr(cut)) > 0 && algo::strptr(schema) != "none") {
        pyx2::RaiseError("a checkpoint reader loads no schemas; leave schema at none");
    } else {
        try {
            // the tables the libraries read, as an executable's -in loads them: the
            // TLS configurations among them
            vrfy(pyx2::LoadTuplesMaybe(in, true), algo_lib::_db.errtext);
            lib_x2cli::Init();
            if (!ch_N(algo::strptr(proc))) {
                lib_x2cli::InstallGwList(gw, lib_x2cli::TlsQ(tls), "0-0", "ext", false);
            }
            lib_x2cli::SetCred(user, root != 0, token);
            lib_x2cli::_db.cmdline.hb             = hb != 0;
            lib_x2cli::_db.cmdline.tlsconf_name   = tls;
            lib_x2cli::_db.cmdline.conn_timeout   = conn_timeout;
            lib_x2cli::_db.cmdline.conn_backoff   = backoff;
            lib_x2cli::_db.cmdline.conn_max_retry = retry;
            lib_x2cli::_db.cmdline.quiet          = quiet != 0;
            lib_x2cli::_db.cmdline.pubcredit      = pubcredit != 0;
            lib_x2cli::_db.cmdline.procname       = "pyx2";
            // a refused open is the read's or the writer's to report, and the
            // session goes on serving the others
            lib_x2cli::_db.cmdline.error_policy    = lib_x2cli::ErrorPolicy(lib_x2cli_ErrorPolicy_value_app);
            PyObject *empty = PyTuple_New(0);
            ok = ch_N(algo::strptr(cut)) == 0 || pyx2::CkptSetup(cut, state, inputs, outputs ? outputs : empty);
            Py_XDECREF(empty);
        } catch (algo_lib::ErrorX &x) {
            ok = false;
            pyx2::RaiseError(tempstr() << x);
        }
    }
    if (ok && !PyErr_Occurred()) {
        try {
            lib_x2cli::BeginConnect(proc);
            if (!lib_x2cli::_db.c_ckpt) {
                lib_x2cli::SchemaInit(schemaload);
            }
            pyx2::_db.next_request_id = x2::RequestId(lib_ams::_db.proc_id, 1);
            pyx2::_db.readbuf = readbuf;
            pyx2::_db.owner = u64(PyThread_get_thread_ident());
            pyx2::_db.made = true;
            ret = ((allocfunc)PyType_GetSlot(type, Py_tp_alloc))(type, 0);
        } catch (algo_lib::ErrorX &x) {
            pyx2::RaiseError(tempstr() << x);
        }
    }
    return ret;
}

// Connector.wait_connected(timeout=None): wait until the client has logged in to
// a gateway, and return True, or False when TIMEOUT seconds pass first.
static PyObject *Connector_WaitConnected(PyObject *, PyObject *args) {
    PyObject *timeout = NULL;
    algo::SchedTime deadline;
    PyObject *ret = NULL;
    if (PyArg_ParseTuple(args, "|O", &timeout) && pyx2::CheckOwner() && pyx2::ReadDeadline(timeout, deadline)) {
        while (!lib_x2cli::MainConn() && pyx2::WaitSlice(deadline, true)) {
        }
        if (!PyErr_Occurred()) {
            ret = PyBool_FromLong(lib_x2cli::MainConn() != NULL);
        }
    }
    return ret;
}

// Connector.poll(timeout=0): run the library's main loop until something the
// gateway sent reaches a read or a writer, or TIMEOUT seconds pass, and return
// None.  While the reads hold readbuf bytes untaken it returns at once, since
// those records are what the program has to take next.  A program that holds several reads polls and then takes what each read
// holds (Reader.next_batch with timeout 0); an asyncio program calls it when
// fileno() is readable.
static PyObject *Connector_Poll(PyObject *, PyObject *args) {
    PyObject *timeout = NULL;
    algo::SchedTime deadline;
    PyObject *ret = NULL;
    bool ok = PyArg_ParseTuple(args, "|O", &timeout) && pyx2::CheckOwner();
    if (ok && timeout == NULL) {
        deadline = algo::CurrSchedTime();
    } else if (ok) {
        ok = pyx2::ReadDeadline(timeout, deadline);
    }
    if (ok && pyx2::ReadFullQ()) {
        // the reads hold readbuf bytes untaken: what is there to take is the answer
        ret = Py_NewRef(Py_None);
    } else if (ok) {
        // one slice, and at least one pass of the loop even at timeout 0
        algo::SchedTime now = algo::CurrSchedTime();
        bool more = pyx2::WaitSlice(now < deadline ? deadline : algo::SchedTime(now.value + 1), true);
        if (more || !PyErr_Occurred()) {
            ret = Py_NewRef(Py_None);
        }
    }
    return ret;
}

// Connector.fileno(): the descriptor the library's main loop waits on.  It turns
// readable when the loop has something to do, so an event loop that watches it
// calls poll then.
static PyObject *Connector_Fileno(PyObject *, PyObject *) {
    PyObject *ret = NULL;
    if (pyx2::CheckOwner()) {
        ret = PyLong_FromLong(algo_lib::_db.epoll_fd);
    }
    return ret;
}

// Connector.connected: True while the client holds a logged-in session.
static PyObject *Connector_GetConnected(PyObject *, void *) {
    return PyBool_FromLong(pyx2::_db.made && lib_x2cli::MainConn() != NULL);
}

// Connector.close(timeout=1): leave the cluster.  Every connection is closed and
// none is dialed again, so every later call raises.  The close waits up to
// TIMEOUT seconds for the connections to drain what they were sending.
static PyObject *Connector_Close(PyObject *, PyObject *args) {
    PyObject *timeout = NULL;
    algo::SchedTime deadline;
    PyObject *ret = NULL;
    bool ok = PyArg_ParseTuple(args, "|O", &timeout) && pyx2::CheckOwner() && pyx2::ReadDeadline(timeout, deadline);
    if (ok && timeout == NULL) {
        deadline = algo::SchedTime(algo::CurrSchedTime().value + algo::ToSchedTime(1.0).value);
    }
    if (ok) {
        if (!pyx2::_db.ended) {
            lib_x2cli::Leave();
            while (lib_x2cli::zd_conn_N() > 0 && pyx2::WaitSlice(deadline, false)) {
            }
            PyErr_Clear();
            pyx2::_db.ended = true;
        }
        ret = Py_NewRef(Py_None);
    }
    return ret;
}

// Connector.__enter__: return the connector.
static PyObject *Connector_Enter(PyObject *self, PyObject *) {
    return Py_NewRef(self);
}

// Connector.__exit__: close the connector.
static PyObject *Connector_Exit(PyObject *self, PyObject *) {
    PyObject *noargs = PyTuple_New(0);
    PyObject *ret = Connector_Close(self, noargs);
    Py_DECREF(noargs);
    if (ret) {
        Py_DECREF(ret);
        ret = Py_NewRef(Py_False);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Make the Python type that SPEC describes, add it to MODULE under its name, and
// return it, or NULL with an exception set when CPython refuses either.
static PyObject *AddType(PyObject *module, PyType_Spec *spec) {
    PyObject *ret = PyType_FromSpec(spec);
    if (ret && PyModule_AddObjectRef(module, Zeroterm(tempstr(algo::Pathcomp(spec->name, ".RR"))), ret) != 0) {
        Py_CLEAR(ret);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// The module's entry point, which the interpreter calls on `import pyx2`.  It
// loads the libraries of the closure (pyx2::Load) and makes the module with its
// classes and its two exceptions: Error, which every refusal and every lost
// connection raises, and Timeout, its subclass, which a wait that ran out of time
// raises.  A load that fails raises ImportError naming the reason.
PyMODINIT_FUNC PyInit_pyx2() {
    // the argument vector algo_lib keeps as the process's command line; it names
    // the module, since the interpreter's own belongs to the interpreter
    static char argv0[] = "pyx2";
    static char *argv[] = {argv0, NULL};
    static PyMethodDef connector_method[] = {
        {"read", (PyCFunction)(void(*)(void))pyx2::Connector_Read, METH_VARARGS | METH_KEYWORDS, "read(spec, acklevel=1) -> Reader: read the streams SPEC names, name[@range] or a key address as x2read takes it"},
        {"write", (PyCFunction)(void(*)(void))pyx2::Connector_Write, METH_VARARGS | METH_KEYWORDS, "write(path, mode='lane') -> Writer: open PATH for publishing"},
        {"subscribe_metric", (PyCFunction)(void(*)(void))pyx2::Connector_SubscribeMetric, METH_VARARGS | METH_KEYWORDS, "subscribe_metric(regx, rate=1) -> Reader: the metric definitions and updates of every node"},
        {"wait_connected", Connector_WaitConnected, METH_VARARGS, "wait_connected(timeout=None) -> bool: wait for the login"},
        {"create_stream", (PyCFunction)(void(*)(void))pyx2::Connector_CreateStream, METH_VARARGS | METH_KEYWORDS, "create_stream(path, timeout=None): create the stream PATH; a stream that exists is no error"},
        {"create_dir", (PyCFunction)(void(*)(void))pyx2::Connector_CreateDir, METH_VARARGS | METH_KEYWORDS, "create_dir(path, timeout=None): create the directory PATH"},
        {"create_part", (PyCFunction)(void(*)(void))pyx2::Connector_CreatePart, METH_VARARGS | METH_KEYWORDS, "create_part(path, npart, timeout=None): create PATH holding NPART partition streams"},
        {"acl_add", (PyCFunction)(void(*)(void))pyx2::Connector_AclAdd, METH_VARARGS | METH_KEYWORDS, "acl_add(path, user, perm, timeout=None): set the rule of principal USER on PATH to PERM"},
        {"acl_del", (PyCFunction)(void(*)(void))pyx2::Connector_AclDel, METH_VARARGS | METH_KEYWORDS, "acl_del(path, user, timeout=None): remove the rule of principal USER from PATH"},
        {"poll", Connector_Poll, METH_VARARGS, "poll(timeout=0): run the library until something arrives or TIMEOUT passes"},
        {"fileno", Connector_Fileno, METH_NOARGS, "fileno() -> int: the descriptor the library waits on"},
        {"close", Connector_Close, METH_VARARGS, "close(timeout=1): leave the cluster"},
        {"ckpt_run", (PyCFunction)(void(*)(void))pyx2::Connector_CkptRun, METH_VARARGS | METH_KEYWORDS, "ckpt_run(on_input, on_snap, on_state, on_reset=None): run the checkpoint reader until SIGTERM or SIGINT stops it"},
        {"emit", (PyCFunction)(void(*)(void))pyx2::Connector_Emit, METH_VARARGS | METH_KEYWORDS, "emit(data, out=0): emit DATA on output OUT, from the input callback"},
        {"emit_json", (PyCFunction)(void(*)(void))pyx2::Connector_EmitJson, METH_VARARGS | METH_KEYWORDS, "emit_json(text, out=0): emit one JSON value on output OUT, from the input callback"},
        {"emit_keyed", (PyCFunction)(void(*)(void))pyx2::Connector_EmitKeyed, METH_VARARGS | METH_KEYWORDS, "emit_keyed(key, value, out=0): emit VALUE under KEY as a keyed record on output OUT, from the input callback"},
        {"emit_msg", (PyCFunction)(void(*)(void))pyx2::Connector_EmitMsg, METH_VARARGS | METH_KEYWORDS, "emit_msg(msg, out=0): emit one framed x2 message on output OUT, from the input callback"},
        {"publish_snap", pyx2::Connector_PublishSnap, METH_O, "publish_snap(data): publish one record of the state, from the snapshot callback"},
        {"checkpoint", pyx2::Connector_Checkpoint, METH_NOARGS, "checkpoint(): take a checkpoint now, from the input callback"},
        {"__enter__", Connector_Enter, METH_NOARGS, ""},
        {"__exit__", Connector_Exit, METH_VARARGS, ""},
        {NULL, NULL, 0, NULL}
    };
    static PyGetSetDef connector_getset[] = {
        {"connected", Connector_GetConnected, NULL, "True while the client holds a logged-in session", NULL},
        {NULL, NULL, NULL, NULL, NULL}
    };
    static PyType_Slot connector_slot[] = {
        {Py_tp_new, (void*)Connector_New},
        {Py_tp_methods, connector_method},
        {Py_tp_getset, connector_getset},
        {Py_tp_doc, (void*)"Connector(gw='', user='', root=False, token='', proc='', tls='', retry=6, backoff=10.0, conn_timeout=0.0, hb=False, schema='none', quiet=True, readbuf=256MB, in_='data', cut='', state='', inputs=(), outputs=()): the process's connection to X2"},
        {0, NULL}
    };
    static PyType_Spec connector_spec = {"pyx2.Connector", sizeof(pyx2::PyConnector), 0, Py_TPFLAGS_DEFAULT, connector_slot};
    static PyModuleDef moduledef = {PyModuleDef_HEAD_INIT, "pyx2", "X2 client: lib_x2cli for Python", -1, NULL, NULL, NULL, NULL, NULL};
    PyObject *module = NULL;
    tempstr err;
    try {
        pyx2::Load(1, argv);
    } catch (algo_lib::ErrorX &x) {
        err << x;
    }
    if (ch_N(err) > 0) {
        PyErr_SetString(PyExc_ImportError, Zeroterm(tempstr() << "pyx2: " << err));
    } else {
        module = PyModule_Create(&moduledef);
    }
    bool ok = module != NULL;
    if (ok) {
        pyx2::_db.error = PyErr_NewException("pyx2.Error", NULL, NULL);
        pyx2::_db.timeout = PyErr_NewException("pyx2.Timeout", pyx2::_db.error, NULL);
        ok = pyx2::_db.error && pyx2::_db.timeout
            && PyModule_AddObjectRef(module, "Error", pyx2::_db.error) == 0
            && PyModule_AddObjectRef(module, "Timeout", pyx2::_db.timeout) == 0;
    }
    pyx2::_db.type_connector = ok ? AddType(module, &connector_spec) : NULL;
    pyx2::_db.type_reader = pyx2::_db.type_connector ? AddType(module, pyx2::GetReaderSpec()) : NULL;
    pyx2::_db.type_batch = pyx2::_db.type_reader ? AddType(module, pyx2::GetBatchSpec()) : NULL;
    pyx2::_db.type_rec = pyx2::_db.type_batch ? AddType(module, pyx2::GetRecSpec()) : NULL;
    pyx2::_db.type_writer = pyx2::_db.type_rec ? AddType(module, pyx2::GetWriterSpec()) : NULL;
    ok = pyx2::_db.type_writer != NULL;
    if (!ok && module) {
        Py_DECREF(module);
        module = NULL;
    }
    return module;
}
