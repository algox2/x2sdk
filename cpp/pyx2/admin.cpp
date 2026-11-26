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
// Source: cpp/pyx2/admin.cpp
//
// The Connector's cluster commands: create a stream, a directory or a
// partitioned stream, and add or remove an ACL entry.  Each call sends one
// command line, as x2cli sends it, and waits for the command's end-of-request.
// The gateway ends every command with retcode 0, so the verdict is the status of
// the x2rest.Cmdstat line the command prints, and its stderr text is the reason.
//

#include "include/algo.h"
#include "include/pyx2.h"

// -----------------------------------------------------------------------------

// Send the command LINE on the main connection and wait until it ends or TIMEOUT
// (seconds, or None) passes.  Return None when its status is 0.  Otherwise raise
// pyx2.Error naming the line, the status and the command's stderr text, or
// pyx2.Timeout; a command whose connection dropped or was hung up raises
// pyx2.Error, since its effect is unknown.  A Python exception that the wait
// raised, such as KeyboardInterrupt, is the answer whatever the command did.
static PyObject *RunCmd(algo::strptr line, PyObject *timeout) {
    algo::SchedTime deadline;
    PyObject *ret = NULL;
    if (pyx2::CheckLive() && pyx2::ReadDeadline(timeout, deadline)) {
        while (!lib_x2cli::MainConn() && pyx2::WaitSlice(deadline, true)) {
        }
        lib_x2cli::FConn *conn = PyErr_Occurred() ? NULL : lib_x2cli::MainConn();
        lib_x2cli::FCmd *cmd = conn ? &lib_x2cli::CmdStart(*conn, line) : NULL;
        while (cmd && !cmd->done && pyx2::WaitSlice(deadline, true)) {
            lib_x2cli::CmdCheckConn(*cmd);
        }
        if (PyErr_Occurred()) {
            // the wait raised, and that exception stands
        } else if (!cmd) {
            pyx2::RaiseTimeout("no session with a gateway before the timeout");
        } else if (!cmd->done) {
            pyx2::RaiseTimeout(tempstr() << cmd->line << ": the command did not end before the timeout");
        } else if (ch_N(lib_x2cli::CmdError(*cmd)) > 0) {
            pyx2::RaiseError(lib_x2cli::CmdError(*cmd));
        } else {
            ret = Py_NewRef(Py_None);
        }
        if (cmd) {
            lib_x2cli::cmd_Delete(*cmd);
        }
    }
    return ret;
}

// Connector.create_stream(path, timeout=None): create the stream PATH and wait
// for the cluster's answer.  A stream that exists is no error for a token that
// may create.
PyObject *pyx2::Connector_CreateStream(PyObject *, PyObject *args, PyObject *kwds) {
    const char *path = "";
    PyObject *timeout = NULL;
    const char *kwlist[] = {"path", "timeout", NULL};
    PyObject *ret = NULL;
    if (PyArg_ParseTupleAndKeywords(args, kwds, "s|O", (char**)kwlist, &path, &timeout)) {
        ret = RunCmd(lib_x2cli::CmdLineCreateStream(path), timeout);
    }
    return ret;
}

// Connector.create_dir(path, timeout=None): create the directory PATH, which
// holds streams, and wait for the cluster's answer.
PyObject *pyx2::Connector_CreateDir(PyObject *, PyObject *args, PyObject *kwds) {
    const char *path = "";
    PyObject *timeout = NULL;
    const char *kwlist[] = {"path", "timeout", NULL};
    PyObject *ret = NULL;
    if (PyArg_ParseTupleAndKeywords(args, kwds, "s|O", (char**)kwlist, &path, &timeout)) {
        ret = RunCmd(lib_x2cli::CmdLineCreateDir(path), timeout);
    }
    return ret;
}

// Connector.create_part(path, npart, timeout=None): create the directory PATH
// holding NPART partition streams, which a directory open reads as one
// partitioned stream, and wait for the cluster's answer.  NPART is a u32, and
// a value outside 0..4294967295 raises ValueError before anything is sent.
PyObject *pyx2::Connector_CreatePart(PyObject *, PyObject *args, PyObject *kwds) {
    const char *path = "";
    long long npart = 0;
    PyObject *timeout = NULL;
    const char *kwlist[] = {"path", "npart", "timeout", NULL};
    PyObject *ret = NULL;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "sL|O", (char**)kwlist, &path, &npart, &timeout)) {
        // the arguments raised
    } else if (npart < 0 || npart > (long long)UINT32_MAX) {
        PyErr_Format(PyExc_ValueError, "npart %lld is outside 0..4294967295", npart);
    } else {
        ret = RunCmd(lib_x2cli::CmdLineCreatePart(path, u32(npart)), timeout);
    }
    return ret;
}

// Connector.acl_add(path, user, perm, timeout=None): set the rule of principal
// USER on PATH to PERM, and wait for the answer.  PERM adds bits with + and takes
// them away with -, as "+rw" or "-c".
PyObject *pyx2::Connector_AclAdd(PyObject *, PyObject *args, PyObject *kwds) {
    const char *path = "";
    const char *user = "";
    const char *perm = "";
    PyObject *timeout = NULL;
    const char *kwlist[] = {"path", "user", "perm", "timeout", NULL};
    PyObject *ret = NULL;
    if (PyArg_ParseTupleAndKeywords(args, kwds, "sss|O", (char**)kwlist, &path, &user, &perm, &timeout)) {
        ret = RunCmd(lib_x2cli::CmdLineAclAdd(path, user, perm), timeout);
    }
    return ret;
}

// Connector.acl_del(path, user, timeout=None): remove the rule of principal USER
// from PATH, and wait for the answer.
PyObject *pyx2::Connector_AclDel(PyObject *, PyObject *args, PyObject *kwds) {
    const char *path = "";
    const char *user = "";
    PyObject *timeout = NULL;
    const char *kwlist[] = {"path", "user", "timeout", NULL};
    PyObject *ret = NULL;
    if (PyArg_ParseTupleAndKeywords(args, kwds, "ss|O", (char**)kwlist, &path, &user, &timeout)) {
        ret = RunCmd(lib_x2cli::CmdLineAclDel(path, user), timeout);
    }
    return ret;
}
