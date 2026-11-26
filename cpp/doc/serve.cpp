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
// Target: doc (exe) -- Render a markdown document to the terminal
// Exceptions: yes
// Source: cpp/doc/serve.cpp -- Answering one location per request
//
// The socket half of reading the tree in a browser.  One request is one location,
// rendered from the tree as it stands, with no cache and no page on disk.  The flags
// arrive in the query string on every request, because a server keeps no reader.  A
// path is served only when it is a row of dev.gitfile, so `..`, absolute paths,
// outward symlinks and uncommitted files are refused by construction, and a path
// outside the URL prefix is refused first.

#include "include/algo.h"
#include "include/doc.h"
#include "include/lib_http.h"
#include "include/lib_netio.h"

#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

// Return true when QUERY carries the bare parameter NAME.  The display flags are
// bare, as in `?t&l`, each either in force or not.
static bool ParamQ(algo::strptr query, algo::strptr name) {
    bool ret = false;
    ind_beg(algo::Sep_curs, pair, query, '&') {
        ret = ret || Pathcomp(pair, "=LL") == name;
    }ind_end;
    return ret;
}

// Take the display flags for this request from QUERY, and from nowhere else, so one
// visitor's choice never reaches another's page.  An absent parameter is the closed
// section and the records tab, as on the terminal.
static void ReadFlag(algo::strptr query) {
    doc::_db.meta = ParamQ(query, "meta");
    doc::_db.vis = ParamQ(query, "vis");
    doc::_db.code = ParamQ(query, "code");
    doc::_db.data = ParamQ(query, "data");
    doc::_db.showcmd = ParamQ(query, "cmd");
}

// Return true when the location LOC is one this server may answer.  A fragment comes
// off first.  A query (a location with a `:`), the keys page and a directory (a
// location ending in `/`) name no file and pass without a lookup.  Any other path is
// served only when it is a row of dev.gitfile, so a table lookup gates every file,
// with no path-spelling rules to get wrong.
static bool ServableQ(algo::strptr loc) {
    algo::strptr path = Pathcomp(loc, "#LL");
    bool named = doc::QueryQ(path) || doc::BarepageQ(path) || doc::DirQ(path);
    return named || doc::ind_gitfile_Find(path) != NULL;
}

// Fill RSP with the page for the request whose path is REST and whose query string
// is QUERY, the URL prefix already off.  A search redirects to the location its key
// resolves to under the submitted flags and tab.  A key that named nothing is answered
// with the candidates, and a path that names another location redirects there, so
// every rendered page has its canonical location.  The candidate page takes a key and
// not a location, so `?q=/etc/passwd` reaches no file.  A key or path with a control
// byte names no location and is answered 404, so no answer carries it into a header.
static void AnswerLoc(algo::strptr rest, algo::strptr query, http::Response &rsp) {
    tempstr text(lib_http::QueryVal(query, "q"));
    bool searching = ch_N(text) > 0;
    tempstr search(searching ? doc::ReadText(text) : tempstr());
    tempstr want(searching ? tempstr() : doc::UrlLoc(rest));
    bool clean = lib_http::HeaderValueQ(search) && lib_http::HeaderValueQ(want);
    tempstr loc(!clean ? tempstr() : searching ? doc::ResolveLoc(search) : doc::ResolveLoc(want));
    bool resolved = ch_N(loc) > 0;
    bool servable = resolved && ServableQ(loc);
    bool moved = !searching && ch_N(rest) > 0 && servable && loc != want;
    rsp.content_type = "text/html; charset=utf-8";
    if (moved) {
        rsp.status = "302 Found";
        rsp.location = doc::Tabhref(loc, doc::Curtab());
        rsp.body << "<!DOCTYPE html><p>";
        algo::strptr_PrintHtml(loc, rsp.body);
        rsp.body << "</p>";
    } else if (searching && servable) {
        rsp.status = "302 Found";
        rsp.location = doc::Tabhref(loc, doc::Curtab());
        rsp.body << "<!DOCTYPE html><p>";
        algo::strptr_PrintHtml(search, rsp.body);
        rsp.body << "</p>";
    } else if (searching && !resolved && clean) {
        rsp.status = "200 OK";
        rsp.body << doc::HtmlFind(text);
    } else if (!searching && servable) {
        rsp.status = "200 OK";
        rsp.body << doc::HtmlPage(loc);
    } else {
        rsp.status = "404 Not Found";
        rsp.body << doc::HtmlMiss(searching ? algo::strptr(search) : algo::strptr(want));
    }
}

// Fill RSP with the answer to REQ.  A path outside the URL prefix is refused before
// anything else sees it.  The root `/` redirects to the prefix, and a refusal links
// to it.
static void Answer(http::Request &req, http::Response &rsp) {
    tempstr base(doc::UrlPath());
    tempstr path(algo::UrlDecode(Pathcomp(req.uri, "?LL"), true));
    algo::strptr query(Pathcomp(req.uri, "?LR"));
    bool inside = StartsWithQ(path, base);
    bool root = !inside && path == "/";
    algo::strptr rest = inside ? doc::RestFrom(path, ch_N(base)) : algo::strptr();
    bool slash = ch_N(rest) > 0 && rest.elems[0] == '/';
    prlog("doc.request" << Keyval("path", path) << Keyval("param", query) << Keyval("inside", inside));
    ReadFlag(query);
    if (inside) {
        AnswerLoc(slash ? doc::RestFrom(rest, 1) : rest, query, rsp);
    } else {
        rsp.content_type = "text/html; charset=utf-8";
        rsp.status = root ? "302 Found" : "404 Not Found";
        rsp.location << (root ? doc::UrlRoot() : tempstr());
        rsp.body << "<!DOCTYPE html><title>doc</title><p>nothing is served outside <a href=\"";
        algo::strptr_PrintHtml(doc::UrlRoot(), rsp.body);
        rsp.body << "\">";
        algo::strptr_PrintHtml(doc::UrlRoot(), rsp.body);
        rsp.body << "</a></p>";
    }
}

// Answer requests arriving on LISTEN_FD until the process is killed.  One connection
// is served at a time and closed after its reply, which keeps the request log ordered.
static void ServeLoop(algo::Fildes listen_fd) {
    while (true) {
        ietf::Ipport peer;
        algo::Fildes fd = lib_netio::Accept(listen_fd, peer);
        if (ValidQ(fd)) {
            http::Request req;
            cstring body;
            if (lib_http::ReadRequest(fd, req, body, 4096, 5000)) {
                http::Response rsp;
                Answer(req, rsp);
                lib_http::WriteResponse(fd, rsp);
            }
            close(fd.value);
        }
    }
}

// Bind the address -bind names and answer requests there until the process is
// killed.  The listening address is printed before the first request, so a caller
// knows the server is up.
void doc::Serve() {
    vrfy(ch_N(doc::_db.cmdline.server) > 0,
         "doc.noserver  comment:'-bind needs -server, which is the URL prefix every generated"
         " link carries and the only path this answers for'");
    algo::Fildes listen_fd = lib_netio::CreateTcpSocket();
    vrfy(ValidQ(listen_fd), "doc.nosocket");
    lib_netio::SetReuseAddress(listen_fd);
    vrfy(lib_netio::Bind(listen_fd, doc::_db.cmdline.bind),
         tempstr() << "doc.nobind" << Keyval("bind", doc::_db.cmdline.bind));
    vrfy(lib_netio::Listen(listen_fd, 16), "doc.nolisten");
    ietf::Ipport ipport;
    lib_netio::GetIpportLocal(listen_fd, ipport);
    prlog("doc.listen" << Keyval("bind", ipport) << Keyval("url", doc::_db.cmdline.server));
    ServeLoop(listen_fd);
}
