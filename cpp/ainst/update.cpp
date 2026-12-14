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
// Target: ainst (exe) -- Install third-party software described by dev.extpkg
// Exceptions: yes
// Source: cpp/ainst/update.cpp
//
// -update: ask each package's upstream for its newest release, and move the package's
// dev.extpkgver and dev.extpkgsrc rows to it.  A url carries its version literally, so
// the new url is the old one with the version substituted, and a package moves whole
// or stays where it was.  With -pin, a local tarball names the new release and gives one
// source its bytes, which the source url is made to serve.

#include "include/algo.h"
#include "include/ainst.h"
#include "include/lib_curl.h"
#include "include/lib_json.h"

// -----------------------------------------------------------------------------

// Fetch URL and answer with the body, empty when the request did not answer 200.  A vendor
// that is down, rate-limiting, or has renamed its repository arrives here as an empty
// body, and the caller reports the package as unreadable and not as current, since
// "nothing newer" and "could not ask" look identical to whoever runs -update.
static algo::tempstr GetBody(algo::strptr url) {
    lib_curl::FRequest req;
    lib_curl::FResponse resp;
    req.url = url;
    req.total_timeout_sec = 30;
    algo::tempstr ret;
    if (lib_curl::Curl(req,resp) && resp.code == 200) {
        ret << resp.body;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Strip the decoration that a release tag carries around its version.  Three upstreams
// spell one release 3.11.0, v3.11.0 and vma_9.8.84, and a url wants the spelling it
// already uses.  So reduce a tag to the part from its first digit onward, and the
// decoration returns when the new version is substituted into the package's url.
static algo::tempstr GetTagVersion(algo::strptr tag) {
    int beg = 0;
    while (beg < tag.n_elems && !(tag[beg] >= '0' && tag[beg] <= '9')) {
        beg++;
    }
    algo::tempstr ret;
    ret << algo::RestFrom(tag,beg);
    return ret;
}

// -----------------------------------------------------------------------------

// True when version A orders after version B, comparing dot-separated numbers.  A string
// sort puts 3.9.0 after 3.11.0, so compare each component as the number it spells; a
// component that spells no number compares as zero, so 1.0-rc1 loses to 1.0.
static bool NewerVersionQ(algo::strptr a, algo::strptr b) {
    bool ret = false;
    bool decided = false;
    algo::StringIter ai(a);
    algo::StringIter bi(b);
    while (!decided) {
        algo::strptr aw = algo::GetTokenChar(ai,'.');
        algo::strptr bw = algo::GetTokenChar(bi,'.');
        if (aw == "" && bw == "") {
            decided = true;
        } else {
            u32 an = 0;
            u32 bn = 0;
            (void)u32_ReadStrptrMaybe(an,aw);
            (void)u32_ReadStrptrMaybe(bn,bw);
            if (an != bn) {
                ret = an > bn;
                decided = true;
            }
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Read the newest release of PKG from github, and record it as PKG's newver.  Ask the
// releases endpoint first, because a release is what a maintainer declares current.  A
// repository that publishes none answers 404, and then the tags endpoint supplies the
// newest tag, ordered by version and not by github's order.
void ainst::upstreamtype_github(ainst::FExtpkg &extpkg) {
    algo::strptr repo = algo::Pathcomp(extpkg.c_extpkgver->upstream,":RR");
    algo::tempstr tag;
    lib_json::FParser relparser;
    algo::tempstr body(GetBody(algo::tempstr()<<"https://api.github.com/repos/"<<repo<<"/releases/latest"));
    if (ch_N(body) && lib_json::JsonParse(relparser,body) && lib_json::JsonParse(relparser,"")) {
        tag << lib_json::strptr_Get(relparser.root_node,"tag_name");
    }
    lib_json::FParser tagparser;
    if (ch_N(tag) == 0) {
        body = GetBody(algo::tempstr()<<"https://api.github.com/repos/"<<repo<<"/tags?per_page=100");
        if (ch_N(body) && lib_json::JsonParse(tagparser,body) && lib_json::JsonParse(tagparser,"")) {
            algo::tempstr best;
            ind_beg(lib_json::node_c_child_curs,child,*tagparser.root_node) {
                algo::strptr name = lib_json::strptr_Get(&child,"name");
                algo::tempstr version(GetTagVersion(name));
                if (ch_N(version) && NewerVersionQ(version,best)) {
                    best = version;
                    tag = name;
                }
            }ind_end;
        }
    }
    extpkg.newver = GetTagVersion(tag);
}

// -----------------------------------------------------------------------------

// Answer with TEXT, every occurrence of FROM replaced by TO.  A url carries its version
// more than once (release path and file name), so every occurrence moves.
static algo::tempstr GetSubst(algo::strptr text, algo::strptr from, algo::strptr to) {
    algo::tempstr ret;
    int i = 0;
    while (i < text.n_elems) {
        int at = algo::FindStr(algo::RestFrom(text,i),from);
        if (at < 0) {
            ret << algo::RestFrom(text,i);
            i = text.n_elems;
        } else {
            ret << algo::qGetRegion(text,i,at) << to;
            i += at + from.n_elems;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Fetch URL and answer with the sha256 of what arrives, empty when the fetch failed.  The
// generated download step checks with sha256sum, so computing the hash with the same
// program makes the two agree.  Set pipefail, because without it a failed curl leaves
// sha256sum exiting 0 and the recorded hash is that of an empty stream.
static algo::tempstr GetUrlSha256(algo::strptr url) {
    algo::tempstr path;
    path << ainst::_db.cmdline.outdir << "/update.sha256";
    CreateDirRecurse(Pathcomp(path,"/RL"));
    algo::tempstr pipeline;
    pipeline << "set -o pipefail; curl -fsSL --max-time 600 " << algo::strptr_ToBash(url) << " | sha256sum";
    algo::tempstr cmd;
    cmd << "bash -c " << algo::strptr_ToBash(pipeline) << " > " << algo::strptr_ToBash(path);
    algo::tempstr ret;
    if (SysCmd(cmd,algo::FailokQ(true),algo::DryrunQ(false)) == 0) {
        algo::tempstr out(algo::FileToString(path,algo::FileFlags()));
        ret << algo::Pathcomp(algo::Trimmed(out)," LL");
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Answer with the sha256 of the local file PATH, empty when it does not read.  Hash with
// sha256sum, the program the install script checks with, so the two agree.
static algo::tempstr GetFileSha256(algo::strptr path) {
    algo::tempstr cmd;
    cmd << "sha256sum " << algo::strptr_ToBash(path) << " 2>/dev/null";
    algo::tempstr out(algo::SysEval(cmd,algo::FailokQ(true),1024));
    algo::tempstr ret;
    ret << algo::Pathcomp(algo::Trimmed(out)," LL");
    return ret;
}

// -----------------------------------------------------------------------------

// Answer with the version that FILENAME spells where the basename of URL spells OLDVER,
// empty when FILENAME is not URL's file at some version.  mytool-1.4.0.Linux-x86_64.tar.gz
// read against .../mytool-1.3.0.Linux-x86_64.tar.gz answers 1.4.0.  The version starts
// with a digit, so mytool-client-1.0 never reads as mytool at "client-1.0".  The url
// moves by replacing every OLDVER in it, so the version holds only when that replacement
// in the basename gives FILENAME exactly: spark at version 0 never reads
// delta-storage-4.1.0.jar as version 1.
static algo::tempstr GetPinVersion(algo::strptr url, algo::strptr oldver, algo::strptr filename) {
    algo::strptr base = algo::Pathcomp(url,"/RR");
    int at = ch_N(oldver) > 0 ? algo::FindStr(base,oldver) : -1;
    algo::tempstr ret;
    if (at >= 0) {
        algo::strptr prefix = algo::FirstN(base,at);
        algo::strptr suffix = algo::RestFrom(base,at + oldver.n_elems);
        int n = filename.n_elems - prefix.n_elems - suffix.n_elems;
        if (n > 0 && algo::StartsWithQ(filename,prefix) && algo::EndsWithQ(filename,suffix)) {
            algo::strptr ver = algo::qGetRegion(filename,prefix.n_elems,n);
            if (ver[0] >= '0' && ver[0] <= '9' && algo::FindStr(ver,"/") < 0 && GetSubst(base,oldver,ver) == filename) {
                ret << ver;
            }
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Send REQ and answer with the HTTP code of the last answer, 0 when no answer came.
// lib_curl::Curl throws on a transport failure (no name, refused, timed out), and the
// caller turns 0 into a refusal line that names the remedy.
static int GetCurlCode(lib_curl::FRequest &req) {
    lib_curl::FResponse resp;
    int ret = 0;
    try {
        bool ok = lib_curl::Curl(req,resp);
        ret = ok ? resp.code : 0;
    } catch (algo_lib::ErrorX &) {
        ret = 0;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Read URL into PATH, following redirects, with TOKEN in a request header when it is
// not empty, and answer with the HTTP code of the last answer, 0 when no answer came.
static int GetUrlFile(algo::strptr url, algo::strptr path, algo::strptr token) {
    lib_curl::FRequest req;
    req.url = url;
    req.follow = true;
    req.outfile = path;
    req.total_timeout_sec = 1800;
    if (ch_N(token) > 0) {
        headers_Alloc(req) << "Authorization: Bearer " << token;
    }
    return GetCurlCode(req);
}

// -----------------------------------------------------------------------------

// Upload the local file PATH to URL with a PUT, carrying TOKEN in a request header, and
// answer with the HTTP code, 0 when no answer came.
static int PutUrlFile(algo::strptr url, algo::strptr path, algo::strptr token) {
    lib_curl::FRequest req;
    req.method = "PUT";
    req.url = url;
    req.infile = path;
    req.total_timeout_sec = 1800;
    headers_Alloc(req) << "Authorization: Bearer " << token;
    return GetCurlCode(req);
}

// -----------------------------------------------------------------------------

// Answer with the host of the git or http URL: https://host/p, ssh://git@host:1008/p and
// git@host:p all answer host.
static algo::tempstr GetUrlHost(algo::strptr url) {
    int scheme = algo::FindStr(url,"://");
    algo::strptr rest = scheme >= 0 ? algo::RestFrom(url,scheme + 3) : url;
    int slash = algo::FindStr(rest,"/");
    rest = slash >= 0 ? algo::FirstN(rest,slash) : rest;
    int user = algo::FindStr(rest,"@");
    rest = user >= 0 ? algo::RestFrom(rest,user + 1) : rest;
    int port = algo::FindStr(rest,":");
    algo::tempstr ret;
    ret << (port >= 0 ? algo::FirstN(rest,port) : rest);
    return ret;
}

// -----------------------------------------------------------------------------

// Answer with the url of this checkout's default git remote with its user part removed,
// empty when it has none.  A runner's remote carries a credential in its user part
// (https://gitlab-ci-token:<token>@host/...), and the url goes on a command line.
static algo::tempstr GetRemoteUrl() {
    algo::tempstr out(algo::SysEval("git ls-remote --get-url 2>/dev/null",algo::FailokQ(true),4096));
    algo::strptr url = algo::Trimmed(out);
    int scheme = algo::FindStr(url,"://");
    int beg = scheme >= 0 ? scheme + 3 : 0;
    algo::strptr rest = algo::RestFrom(url,beg);
    int slash = algo::FindStr(rest,"/");
    algo::strptr authority = slash >= 0 ? algo::FirstN(rest,slash) : rest;
    int user = -1;
    for (int i = 0; i < authority.n_elems; i++) {
        user = authority[i] == '@' ? i : user;
    }
    algo::tempstr ret;
    ret << algo::FirstN(url,beg) << algo::RestFrom(rest,user + 1);
    return ret;
}

// -----------------------------------------------------------------------------

// True when URL may carry the token gli prints for the git remote REMOTE (its user part
// already removed): URL starts with the https base of the server the token is for.  An
// https remote names that server with its port as written (https://host:8443/); an ssh
// remote's port belongs to ssh, so its server's https base is https://host/.  Compare the
// whole prefix, because a url is parsed by libcurl, which ends a host at '?' or '#' and
// takes the last '@' of the authority: https://evil.example#@host/ names evil.example.
// The url comes from a dev.extpkgsrc row that a merge brings, so the token never goes
// where the row says alone.
static bool TokenUrlQ(algo::strptr url, algo::strptr remote) {
    algo::tempstr base;
    if (algo::StartsWithQ(remote,"https://")) {
        algo::strptr rest = algo::RestFrom(remote,8);
        int slash = algo::FindStr(rest,"/");
        base << "https://" << (slash >= 0 ? algo::FirstN(rest,slash) : rest) << "/";
    } else if (ch_N(GetUrlHost(remote)) > 0) {
        base << "https://" << GetUrlHost(remote) << "/";
    }
    return ch_N(base) > 9 && algo::StartsWithQ(url,base);
}

// -----------------------------------------------------------------------------

// Answer with the token gli prints for the git remote REMOTE, empty when gli prints
// none.  Name the remote by its url, because gli otherwise looks for the upstream of
// master, and an app's default branch may be main.  The token reaches ainst on gli's
// standard output, and leaves it only in a request header.
// cpp.shell: gli is found on PATH by name, since the SDK carries ainst and no gli;
// a caller that runs ainst where gli is absent puts a gli on its PATH.
static algo::tempstr GetGliToken(algo::strptr remote) {
    algo::tempstr cmd;
    cmd << "gli -token " << algo::strptr_ToBash(tempstr()<<"-remote:"<<remote) << " 2>/dev/null";
    algo::tempstr out(algo::SysEval(cmd,algo::FailokQ(true),4096));
    algo::tempstr ret;
    ret << algo::Trimmed(out);
    return ret;
}

// -----------------------------------------------------------------------------

// Make URL serve the bytes of the local file PATH, whose sha256 is SHA256, and answer
// whether it does.  Read URL first: bytes it serves must be the file's, because a
// registry keeps a version once it holds it, and two tarballs of one version install
// differently on two hosts.  A GitLab generic package on the git remote's server, over
// https, is read and written with the token gli prints, since a private project serves
// nothing to a request with no token (it answers 401).  Every other url is read with no
// token, and a generic package elsewhere that serves no file is refused
// (ainst.pin_tokenurl), since no token goes there.  A package on the remote's server
// that answers 404 gets the file uploaded, and is read again to check that it serves
// the file.  An installer of a private package takes the file from the cache, which
// the caller fills.  Print one line: ainst.pin_held or ainst.pin_upload on success,
// else a refusal naming the remedy.
static bool PinUrl(algo::strptr url, algo::strptr path, algo::strptr sha256) {
    algo::tempstr remote;
    remote << ainst::_db.cmdline.outdir << "/pin.remote";
    CreateDirRecurse(Pathcomp(remote,"/RL"));
    bool generic = algo::FindStr(url,"/api/v4/projects/") >= 0 && algo::FindStr(url,"/packages/generic/") >= 0;
    algo::tempstr gitremote(generic ? GetRemoteUrl() : tempstr());
    bool tokenurl = generic && TokenUrlQ(url,gitremote);
    algo::tempstr token(tokenurl ? GetGliToken(gitremote) : tempstr());
    int code = tokenurl && ch_N(token) == 0 ? 0 : GetUrlFile(url,remote,token);
    algo::tempstr held(code == 200 ? GetFileSha256(remote) : tempstr());
    algo::strptr tag;
    algo::strptr comment;
    if (tokenurl && ch_N(token) == 0) {
        tag = "ainst.pin_notoken";
        comment = "gli -token printed no token; put gli on PATH and run gli -auth";
    } else if (code == 200 && held == sha256) {
        tag = "ainst.pin_held";
        comment = "the url already serves these bytes";
    } else if (code == 200) {
        tag = "ainst.pin_differs";
        comment = "the url serves other bytes for this version; pin a new version";
    } else if (generic && !tokenurl) {
        tag = "ainst.pin_tokenurl";
        comment = "the url serves no file, and ainst sends gli's token only over https to the host of this checkout's git remote";
    } else if (code != 404 || !generic) {
        tag = "ainst.pin_unreadable";
        comment = generic ? "the registry gave neither the file nor 404 to gli's token; check the token's read_api scope"
            : "the url serves no file, and ainst uploads only to a GitLab generic package";
    } else if (ainst::_db.cmdline.dry_run) {
        tag = "ainst.pin_upload";
        comment = "dry run: nothing sent";
    } else {
        int put = PutUrlFile(url,path,token);
        code = put == 200 || put == 201 ? GetUrlFile(url,remote,token) : put;
        held = code == 200 ? GetFileSha256(remote) : tempstr();
        if (put != 200 && put != 201) {
            tag = "ainst.pin_uploadfail";
            comment = "the registry refused the upload; check the token's api scope";
        } else if (held != sha256) {
            tag = "ainst.pin_uploadfail";
            comment = "uploaded, but the url serves other bytes; read it and retry";
        } else {
            tag = "ainst.pin_upload";
            comment = "uploaded, and the registry serves it";
        }
    }
    bool ret = tag == "ainst.pin_held" || tag == "ainst.pin_upload";
    algo::tempstr out;
    out << tag << Keyval("url",url) << Keyval("code",code) << Keyval("sha256",held) << Keyval("comment",comment);
    if (ret) {
        prlog(out);
    } else {
        prerr(out);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Put the local file PATH into the cache under SHA256, the name the install script
// looks for, so an install on this host fetches nothing.  Copy to a part file first and
// rename it, as the script does, so a reader never sees half a file.
static void CacheFile(algo::strptr path, algo::strptr sha256) {
    algo::tempstr dest;
    dest << ainst::_db.cmdline.cache << "/" << sha256;
    algo::tempstr part;
    part << dest << ".part";
    if (ainst::_db.cmdline.dry_run) {
        prlog("ainst.pin_cache"<<Keyval("path",dest)<<Keyval("comment","dry run: nothing copied"));
    } else {
        CreateDirRecurse(ainst::_db.cmdline.cache);
        algo::CopyFileX(path,part,0644);
        errno_vrfy(rename(Zeroterm(part),Zeroterm(dest)) == 0, tempstr()<<"ainst.pin_cache"<<Keyval("path",dest));
        prlog("ainst.pin_cache"<<Keyval("path",dest));
    }
}

// -----------------------------------------------------------------------------

// Write TUPLE through acr, so the row reaches the ssimfile in sorted order.  ainst reads
// these tables and does not own their files, and acr knows where a row belongs and how to
// quote it.
static void WriteTuple(algo::strptr tuple) {
    algo::tempstr path;
    path << ainst::_db.cmdline.outdir << "/update.ssim";
    CreateDirRecurse(Pathcomp(path,"/RL"));
    algo::StringToFile(tuple,path);
    command::acr acr;
    acr.replace = true;
    acr.write = true;
    acr.report = false;
    algo::tempstr cmd;
    cmd << command::acr_ToCmdline(acr) << " < " << algo::strptr_ToBash(path);
    SysCmd(cmd,algo::FailokQ(false),algo::DryrunQ(ainst::_db.cmdline.dry_run),algo::EchoQ(true));
}

// -----------------------------------------------------------------------------

// Return EXTPKG's stage and post text as its install function writes it at version VER:
// the dev.extpkgver row at VER, and each source url with OLDVER replaced by VER, as
// ApplyUpdate rewrites it, since a function takes names from the url too
// (GetExtpkgsrcFile).  The rows hold VER only while the function runs, and hold their
// pinned values again on return.
static algo::tempstr GetScriptAtVersion(ainst::FExtpkg &extpkg, algo::strptr oldver, algo::strptr ver) {
    algo::tempstr pinned;
    pinned << extpkg.c_extpkgver->version;
    algo::tempstr urls;
    ind_beg(ainst::extpkg_zd_extpkgsrc_curs,extpkgsrc,extpkg) {
        urls << extpkgsrc.url << eol;
        extpkgsrc.url = GetSubst(extpkgsrc.url,oldver,ver);
    }ind_end;
    extpkg.c_extpkgver->version = ver;
    ainst::BuildExtpkg(extpkg);
    algo::tempstr ret;
    ret << extpkg.stage << eol << extpkg.post;
    extpkg.c_extpkgver->version = pinned;
    algo::StringIter iter(urls);
    ind_beg(ainst::extpkg_zd_extpkgsrc_curs,extpkgsrc,extpkg) {
        extpkgsrc.url = algo::GetTokenChar(iter,'\n');
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Move PKG to the release its upstream reader found, rewriting each of its sources.  A
// source url carries the version literally, so the new url is the old one with the old
// version substituted, which fits every spelling (v3.11.0, 3.11.0).
// Abandon the whole package, and write no half update, when a source url lacks the
// version, or when its new url does not answer, because a package pinned to two releases
// installs neither.
// PINSRC, when set, is the source whose new bytes are the local file PINPATH (-pin): its
// sha256 comes from the file.  Only once every source can move is its url made to serve
// the file, since a registry keeps an upload forever, and then the cache gets it.
static void ApplyUpdate(ainst::FExtpkg &extpkg, ainst::FExtpkgsrc *pinsrc, algo::strptr pinpath) {
    algo::tempstr oldver;
    oldver << extpkg.c_extpkgver->version;
    algo::tempstr tuples;
    algo::tempstr pinurl;
    algo::tempstr pinsha;
    int n_bad = 0;
    // A version the install function takes from the rows (GetExtpkgVersion,
    // GetExtpkgsrcFile) moves with them; one its C++ spells itself does not, and then the
    // script at the new version differs from the script at the pinned version with the
    // version replaced.
    algo::tempstr atold(GetScriptAtVersion(extpkg,oldver,oldver));
    algo::tempstr atnew(GetScriptAtVersion(extpkg,oldver,extpkg.newver));
    if (GetSubst(atold,oldver,extpkg.newver) != atnew) {
        prlog("ainst.verinsrc"
              <<Keyval("extpkg",extpkg.extpkg)
              <<Keyval("version",oldver)
              <<Keyval("comment","cpp/ainst names this version too; move both or neither"));
        n_bad++;
    }
    ind_beg(ainst::extpkg_zd_extpkgsrc_curs,extpkgsrc,extpkg) {
        algo::tempstr url;
        if (algo::FindStr(extpkgsrc.url,oldver) < 0) {
            prlog("ainst.nosubst"
                  <<Keyval("extpkgsrc",extpkgsrc.extpkgsrc)
                  <<Keyval("version",oldver)
                  <<Keyval("comment","url does not carry the version, so a new one cannot be derived"));
            n_bad++;
        } else {
            url << GetSubst(extpkgsrc.url,oldver,extpkg.newver);
            bool pin = &extpkgsrc == pinsrc;
            algo::tempstr sha256(pin ? GetFileSha256(pinpath) : GetUrlSha256(url));
            if (pin && ch_N(sha256) != 64) {
                prerr("ainst.pin_unreadfile"
                      <<Keyval("path",pinpath)
                      <<Keyval("comment","sha256sum could not read the file; check its permissions"));
                n_bad++;
            } else if (ch_N(sha256) != 64) {
                prlog("ainst.nofetch"
                      <<Keyval("extpkgsrc",extpkgsrc.extpkgsrc)
                      <<Keyval("url",url)
                      <<Keyval("comment","the url the new release would use does not answer"));
                n_bad++;
            } else {
                dev::Extpkgsrc out;
                extpkgsrc_CopyOut(extpkgsrc,out);
                out.url = url;
                out.sha256 = sha256;
                tuples << out << eol;
                pinurl = pin ? tempstr(url) : pinurl;
                pinsha = pin ? tempstr(sha256) : pinsha;
            }
        }
    }ind_end;
    bool pinok = true;
    if (n_bad == 0 && pinsrc) {
        pinok = PinUrl(pinurl,pinpath,pinsha);
    }
    n_bad += pinok ? 0 : 1;
    if (n_bad == 0 && pinsrc) {
        CacheFile(pinpath,pinsha);
    }
    if (n_bad > 0) {
        prlog("ainst.skip"
              <<Keyval("extpkg",extpkg.extpkg)
              <<Keyval("nbad",n_bad)
              <<Keyval("comment","left at its current release; a package pinned to two releases installs neither"));
        algo_lib::_db.exit_code=1;
    } else {
        dev::Extpkgver extpkgver_out;
        extpkgver_CopyOut(*extpkg.c_extpkgver,extpkgver_out);
        extpkgver_out.version = extpkg.newver;
        tuples << extpkgver_out << eol;
        WriteTuple(tuples);
        prlog("ainst.update"
              <<Keyval("extpkg",extpkg.extpkg)
              <<Keyval("from",oldver)
              <<Keyval("to",extpkg.newver));
    }
}

// -----------------------------------------------------------------------------

// Ask PKG's upstream for a newer release and take it when there is one.  Report "nothing
// newer" and "nowhere to look" as different lines, so a package this cannot follow stays
// visible.  Refuse a release older than the pin: edenhill/kcat is pinned to tag 1.7.1
// while the newest release is 1.7.0, so following "latest" would walk the package
// backwards onto bytes nobody chose.
static void UpdateOne(ainst::FExtpkg &extpkg) {
    ainst::FExtpkgver *extpkgver = extpkg.c_extpkgver;
    algo::strptr scheme = extpkgver ? algo::Pathcomp(extpkgver->upstream,":LL") : algo::strptr();
    ainst::FUpstreamtype *upstreamtype = ainst::ind_upstreamtype_Find(scheme);
    if (!extpkgver || ch_N(extpkgver->upstream) == 0) {
        prlog("ainst.noupstream"
              <<Keyval("extpkg",extpkg.extpkg)
              <<Keyval("comment","no dev.extpkgver upstream, so releases cannot be looked up"));
    } else if (!upstreamtype) {
        prlog("ainst.badupstream"
              <<Keyval("extpkg",extpkg.extpkg)
              <<Keyval("scheme",scheme)
              <<Keyval("comment","no dev.upstreamtype row reads this kind of locator"));
        algo_lib::_db.exit_code=1;
    } else {
        step_Call(*upstreamtype,extpkg);
        if (ch_N(extpkg.newver) == 0) {
            prlog("ainst.unreadable"
                  <<Keyval("extpkg",extpkg.extpkg)
                  <<Keyval("upstream",extpkgver->upstream)
                  <<Keyval("comment","upstream named no release; it may be down, rate-limiting, or renamed"));
            algo_lib::_db.exit_code=1;
        } else if (extpkg.newver == algo::strptr(extpkgver->version)) {
            prlog("ainst.current"<<Keyval("extpkg",extpkg.extpkg)<<Keyval("version",extpkgver->version));
        } else if (!NewerVersionQ(extpkg.newver,extpkgver->version)) {
            prlog("ainst.notnewer"
                  <<Keyval("extpkg",extpkg.extpkg)
                  <<Keyval("have",extpkgver->version)
                  <<Keyval("upstream",extpkg.newver)
                  <<Keyval("comment","what upstream calls current is older than the pin; left alone"));
        } else {
            ApplyUpdate(extpkg,NULL,"");
        }
    }
}

// -----------------------------------------------------------------------------

// -pin: take the new release from the local file the command line names, in place of
// asking an upstream.  The file names its package: exactly one source of the selected
// packages spells the file's name at some version.  A file no source names moves
// nothing and says so, since a caller pins every tarball of a pack and an app takes some
// of them; a file two sources name is refused.  A human names this release, so it need
// not be newer than the pin.
static void PinExtpkg() {
    algo::strptr path = ainst::_db.cmdline.pin;
    algo::strptr filename = algo::Pathcomp(path,"/RR");
    ainst::FExtpkg *found = NULL;
    ainst::FExtpkgsrc *foundsrc = NULL;
    algo::tempstr foundver;
    int n_match = 0;
    ind_beg(ainst::_db_zd_sel_extpkg_curs,extpkg,ainst::_db) if (extpkg.c_extpkgver) {
        ind_beg(ainst::extpkg_zd_extpkgsrc_curs,extpkgsrc,extpkg) {
            algo::tempstr ver(GetPinVersion(extpkgsrc.url,extpkg.c_extpkgver->version,filename));
            if (ch_N(ver) > 0) {
                prlog("ainst.pin_match"<<Keyval("extpkgsrc",extpkgsrc.extpkgsrc)<<Keyval("version",ver));
                found = &extpkg;
                foundsrc = &extpkgsrc;
                foundver = ver;
                n_match++;
            }
        }ind_end;
    }ind_end;
    if (!algo::FileQ(path)) {
        prerr("ainst.pin_nofile"<<Keyval("path",path)<<Keyval("comment","no such file; name the tarball to pin"));
        algo_lib::_db.exit_code = 1;
    } else if (n_match == 0) {
        prlog("ainst.pin_nomatch"
              <<Keyval("path",path)
              <<Keyval("comment","no source url of the selected packages names this file at any version"));
    } else if (n_match > 1) {
        prerr("ainst.pin_ambiguous"
              <<Keyval("path",path)
              <<Keyval("comment","several sources name this file; select one package"));
        algo_lib::_db.exit_code = 1;
    } else {
        found->newver = foundver;
        ApplyUpdate(*found,foundsrc,path);
    }
}

// -----------------------------------------------------------------------------

// Look for a newer release of every selected package, and record what is found.  Write
// each package as it goes, so an interrupted run leaves the packages it moved correctly
// pinned.  With -pin, ask no upstream: move the one package whose source names the local
// tarball (PinExtpkg).
void ainst::UpdateExtpkg() {
    if (ch_N(ainst::_db.cmdline.pin) > 0) {
        PinExtpkg();
    } else {
        ind_beg(ainst::_db_zd_sel_extpkg_curs,extpkg,ainst::_db) {
            UpdateOne(extpkg);
        }ind_end;
    }
}
