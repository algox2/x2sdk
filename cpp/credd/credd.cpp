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
// Target: credd (exe) -- Hold a session's credentials unlocked in memory and hand them to the tools that authenticate
// Exceptions: yes
// Source: cpp/credd/credd.cpp
//
// The verbs.  A verb that reads the store reads the files; one that changes it asks
// the master password, writes the files and tells the running daemon to reload; one
// that needs a secret open asks the daemon.  The guided paths of -add are in
// import.cpp.

#include "include/algo.h"
#include "include/credd.h"
#include <fcntl.h>
#include <unistd.h>

// Refuse NAME as a new credential name when the store holds it or it carries a
// slash, which -add reads as a path.
void credd::CheckNewName(algo::strptr name) {
    vrfy(algo::FindChar(name, '/') < 0, tempstr()
         << "credd.badname" << Keyval("name", name)
         << Keyval("comment", "a slash makes a path; a credential's name has none"));
    vrfy(!credd::NameTakenQ(name), tempstr()
         << "credd.exists" << Keyval("name", name)
         << Keyval("comment", "a credential of this name is in the store; -remove it first"));
}

// Report the daemon's status, or that none answers.
void credd::Status() {
    lib_cred::Status status;
    if (credd::ProbeDaemon(status)) {
        prlog(status);
        credd::WarnOldBuild(status);
    } else {
        prlog("credd.down" << Keyval("dir", credd::_db.dir) << Keyval("comment", "no daemon answers; credd -start"));
    }
}

// Start the daemon unless one answers already, and point out a daemon from another
// build.  Ask the master password at the terminal, so the child inherits the
// derived key across the fork and the daemon needs no terminal.  With -nostore the
// key comes from the system random source and the daemon waits for a seed request.
void credd::Start() {
    lib_cred::Status status;
    bool running = credd::ProbeDaemon(status);
    if (!running) {
        credd::LockStore();
        running = ValidQ(credd::_db.lock.fd) && credd::ProbeDaemon(status);
    }
    if (running) {
        prlog("credd.running" << Keyval("dir", status.dir) << Keyval("agent", status.agent));
        credd::WarnOldBuild(status);
    } else if (ValidQ(credd::_db.lock.fd)) {
        if (credd::_db.cmdline.nostore) {
            credd::EphemeralKey();
        } else {
            credd::UnlockPrompt();
        }
        algo::tempstr logfile = algo::DirFileJoin(credd::_db.dir, "credd.log");
        pid_t pid = fork();
        errno_vrfy_(pid >= 0);
        if (pid == 0) {
            (void)setsid();
            int devnull = open("/dev/null", O_RDONLY);
            int log = open(Zeroterm(logfile), O_WRONLY | O_CREAT | O_APPEND, 0600);
            (void)dup2(devnull, 0);
            (void)dup2(log, 1);
            (void)dup2(log, 2);
            close(devnull);
            close(log);
            // the child opens its own event queue before the daemon registers
            // its socket, since a kqueue does not survive fork
            algo_lib::IohookInit();
            credd::RunDaemon();
            _exit(0);
        }
        credd::_db.key = "";
        bool up = false;
        for (int i = 0; i < 100 && !up; i++) {
            up = credd::ProbeDaemon(status);
            if (!up) {
                usleep(50000);
            }
        }
        vrfy(up, tempstr() << "credd.startfail" << Keyval("log", logfile));
        prlog(status);
    } else {
        credd::StandDown();
    }
}

// Give the running daemon the credential that -seed names, read per -src, and
// report its reply.  A runner has no store and no password, so the daemon holds
// the secret until it ends and writes nothing.  -kind says what the credential
// is, and the daemon refuses an unknown kind.
void credd::Seed() {
    algo::strptr name = credd::_db.cmdline.seed;
    credd::FKind *kind = credd::ind_kind_Find(credd::_db.cmdline.kind);
    vrfy(kind, tempstr() << "credd.badkind" << Keyval("kind", credd::_db.cmdline.kind)
         << Keyval("comment", tempstr() << "-kind is required with -seed: one of " << credd::KindChoices(true)));
    lib_cred::SeedReq req;
    req.client = "credd";
    req.name = name;
    req.kind = kind->kind;
    req.secret << algo::Trimmed(credd::ReadKindSecret(*kind, "Secret value: "));
    if (kind->kind == creddb_Kind_kind_sshkey) {
        req.secret << eol;
    }
    algo::cstring reply;
    algo::cstring err;
    lib_cred::Error error;
    bool ok = credd::Ask(tempstr() << req, reply, err);
    // a daemon that answers may refuse, so read the reply and not only the exit code
    if (ok && lib_cred::Error_ReadStrptrMaybe(error, reply)) {
        ok = false;
        err = "";
        err << "credd.refused" << Keyval("name", name) << Keyval("msg", error.msg);
    }
    if (ok) {
        prlog(reply);
    } else {
        prerr(err);
        algo_lib::_db.exit_code = 1;
    }
}

// -----------------------------------------------------------------------------

// Ask the daemon to stop, report the answer, and wait up to 5 seconds until the
// daemon has exited and released the store's lock, so a -start that follows
// finds the store free.
void credd::Stop() {
    lib_cred::StopReq req;
    req.client = "credd";
    algo::cstring reply;
    algo::cstring err;
    if (credd::Ask(tempstr() << req, reply, err)) {
        prlog(reply);
        for (int i = 0; i < 100 && !ValidQ(credd::_db.lock.fd); i++) {
            credd::LockStore();
            if (!ValidQ(credd::_db.lock.fd)) {
                usleep(50000);
            }
        }
        vrfy(ValidQ(credd::_db.lock.fd), tempstr() << "credd.stopfail" << Keyval("dir", credd::_db.dir)
             << Keyval("comment", "the daemon answered the stop and still holds the store"));
    } else {
        prlog(err);
    }
}

// Say that another credd holds the store, so this one stands down.
void credd::StandDown() {
    prlog("credd.starting" << Keyval("dir", credd::_db.dir)
          << Keyval("comment", "another credd holds the store: a daemon runs or is starting"));
}

// Print the secret of the credential -show names, as the daemon opens it,
// with no decoration, so $(credd -show:name) is the value.  A refusal is
// reported and the exit code is 1.
void credd::Show() {
    algo::cstring value;
    algo::cstring err;
    credd::FCred *target = credd::Target(credd::_db.cmdline.show);
    if (credd::_db.cmdline.pubfile != "") {
        // the public half is store metadata sealed to nobody, so read it without the
        // daemon and the master password
        vrfy(target, tempstr() << "credd.notfound" << Keyval("name", credd::_db.cmdline.show));
        vrfy(target->kind == creddb_Kind_kind_sshkey && target->pubkey != "", tempstr()
             << "credd.nopubkey" << Keyval("cred", target->cred) << Keyval("kind", target->kind)
             << Keyval("comment", "only an ssh key has a public half"));
        algo::StringToFile(tempstr() << target->pubkey << eol, credd::_db.cmdline.pubfile);
        prlog("credd.pubfile" << Keyval("cred", target->cred) << Keyval("file", credd::_db.cmdline.pubfile)
              << Keyval("comment", "the public key, as authorized_keys takes it"));
    } else if (lib_cred::FetchFrom(credd::DaemonSock(), "credd", credd::_db.cmdline.show, value, err)) {
        prlog(value);
    } else {
        prerr(err);
        algo_lib::_db.exit_code = 1;
    }
}

// List every credential that expires within -window days, with the days left.
void credd::Check() {
    algo::UnTime now = algo::CurrUnTime();
    i64 horizon = now.value + i64(credd::_db.cmdline.window) * 86400 * 1000000000LL;
    ind_beg(credd::_db_cred_curs, cred, credd::_db) {
        algo::UnTime expires = credd::ParseExpires(cred.expires);
        if (expires.value != 0 && expires.value < horizon) {
            prlog("credd.expiring" << Keyval("cred", cred.cred) << Keyval("kind", cred.kind)
                  << Keyval("expires", cred.expires)
                  << Keyval("days", i64((expires.value - now.value) / (86400 * 1000000000LL))));
        }
    }ind_end;
}

// Print the permissions KIND offers, one line each with its comment.
static void PrintPermList(credd::FKind &kind) {
    ind_beg(credd::kind_c_perm_curs, perm, kind) {
        prlog("  " << credd::name_Get(perm) << "  " << perm.comment);
    }ind_end;
}

// Add REC as a link to the credential that -linkto names, which must be a
// credential of its own, since a link resolves in one hop.  A tool that asks for
// REC's name gets the target's secret.
static void AddLink(creddb::Cred &rec) {
    credd::FCred *target = credd::ind_cred_Find(credd::_db.cmdline.linkto);
    vrfy(target, tempstr() << "credd.notfound" << Keyval("name", credd::_db.cmdline.linkto)
         << Keyval("comment", "-linkto names a credential that is not in the store"));
    vrfy(target->kind != creddb_Kind_kind_link, tempstr() << "credd.linkchain" << Keyval("name", target->cred)
         << Keyval("linkto", target->linkto)
         << Keyval("comment", "that is itself a link; link to what it stands for"));
    rec.kind = creddb_Kind_kind_link;
    rec.linkto = target->cred;
    rec.comment = algo::Comment(strptr(credd::_db.cmdline.comment));
    credd::StoreCred(rec, "", "");
}

// Return the kind named KINDNAME, ending the run with credd.badkind when no
// row of creddb.kind has that name.
static credd::FKind *GetKind(strptr kindname) {
    credd::FKind *kind = credd::ind_kind_Find(kindname);
    vrfy(kind, tempstr() << "credd.badkind" << Keyval("kind", kindname)
         << Keyval("comment", tempstr() << "-kind is required with -add: one of " << credd::KindChoices(true)));
    return kind;
}

// Add REC with a secret of its own; see Add.
static void AddSecret(creddb::Cred &rec) {
    bool tty = isatty(0);
    algo::tempstr kindname(credd::_db.cmdline.kind);
    if (kindname == "" && tty) {
        kindname = credd::AskPlain(tempstr() << "Kind (" << credd::KindChoices(true) << ")", "");
    }
    credd::FKind *kind = GetKind(kindname);
    rec.kind = kind->kind;
    bool sshkey = rec.kind == creddb_Kind_kind_sshkey;
    // a kind with one server names it, so only -server overrides it
    rec.server = credd::_db.cmdline.server != "" ? strptr(credd::_db.cmdline.server) : strptr(kind->server);
    rec.account = credd::_db.cmdline.account;
    algo::tempstr perms(credd::_db.cmdline.perm);
    if (!sshkey && tty) {
        if (kind->server == "") {
            rec.server = credd::AskPlain("Server URL", rec.server);
        }
        rec.account = credd::AskPlain("Account", rec.account);
        if (perms == "" && credd::c_perm_N(*kind) > 0) {
            prlog("Permissions this kind offers:");
            PrintPermList(*kind);
            perms = credd::AskPlain("Permissions the token was issued with, comma-separated", "");
        }
    }
    rec.comment = algo::Comment(strptr(credd::_db.cmdline.comment));
    rec.expires = credd::_db.cmdline.expires;
    if (tty) {
        rec.comment = algo::Comment(strptr(credd::AskPlain("Comment", rec.comment)));
        rec.expires = strptr(credd::AskPlain("Expires (YYYY-MM-DD, empty = never)", rec.expires));
    }
    vrfy(rec.kind != creddb_Kind_kind_link, tempstr() << "credd.nolink"
         << Keyval("comment", "a link is made with -linkto, and has no secret to read"));
    (void)credd::ParseExpires(rec.expires);
    algo::tempstr secret = credd::ReadKindSecret(*kind, "Secret value: ");
    algo::tempstr plain;
    plain << algo::Trimmed(secret);
    vrfy(plain != "", "credd.emptysecret  comment:\"no secret was given\""); // ignore:hand_quote
    if (sshkey) {
        plain << eol;
        vrfy(algo::StartsWithQ(plain, "-----BEGIN"), tempstr()
             << "credd.badkey" << Keyval("name", rec.cred) << Keyval("comment", "that is not a private key in PEM or OpenSSH format"));
        rec.pubkey = credd::DerivePubkey(rec.cred, plain);
        vrfy(rec.pubkey != "", tempstr() << "credd.badkey" << Keyval("name", rec.cred)
             << Keyval("comment", "ssh-keygen cannot read a public key out of it; a passphrase-protected key goes through -add:<file>"));
    }
    credd::StoreCred(rec, perms, plain);
}

// Add the credential named NAME.  At a terminal each option not given is asked;
// under a pipe the options are what was given.  The secret is read per -src: one
// line for a token, lines ended by an empty one for a multiline kind.  The master
// password is asked once the name is judged free and before any other question, so a
// mistyped password costs a retype and no answer typed after it is lost.
static void AddNamed(algo::strptr name) {
    creddb::Cred rec;
    rec.cred = name;
    credd::CheckNewName(rec.cred);
    if (credd::_db.cmdline.linkto == "" && credd::_db.cmdline.kind != "") {
        GetKind(credd::_db.cmdline.kind);
    }
    credd::UnlockPrompt();
    if (credd::_db.cmdline.linkto != "") {
        AddLink(rec);
    } else {
        AddSecret(rec);
    }
}

// Add what -add names: `%` walks the store's parent directory and offers each
// token and key; a value with a slash offers that file; any other value is a
// credential name, never a file.
void credd::Add() {
    algo::strptr add = credd::_db.cmdline.add;
    bool path = algo::FindChar(add, '/') >= 0;
    bool guided = add == "%" || path;
    // the guided paths ask for what they need, so refuse an option meant for
    // -add:<name> instead of taking it silently
    command::credd &cmd = credd::_db.cmdline;
    bool named_opt = cmd.linkto != "" || cmd.kind != "" || cmd.server != "" || cmd.account != "" || cmd.perm != ""
        || cmd.expires != "" || cmd.comment != "" || cmd.src != "-";
    vrfy(!(guided && named_opt), tempstr() << "credd.badopt" << Keyval("add", add)
         << Keyval("comment", "-linkto, -kind, -server, -account, -perm, -expires, -comment and -src go with -add:<name>; a file or the walk reads them from the file and asks"));
    if (guided) {
        // judge the file before asking the master password, so a refused file leaves no
        // prompt and no store
        vrfy(add == "%" || algo::FileQ(add), tempstr() << "credd.badfile" << Keyval("file", add) << Keyval("comment", "not an existing regular file"));
        algo::cstring why;
        algo::tempstr fileclass = path ? credd::ImportFileClass(add, why) : algo::tempstr();
        vrfy(!path || fileclass != "", tempstr() << "credd.badfile" << Keyval("file", add) << Keyval("comment", why));
        // the master password once before anything is offered, and the summary after
        credd::UnlockPrompt();
        int n_before = credd::cred_N();
        if (add == "%") {
            credd::ImportDir();
        } else {
            credd::ImportFile(add, fileclass);
        }
        prlog("");
        prlog("credd.import" << Keyval("n_add", credd::cred_N() - n_before) << Keyval("n_cred", credd::cred_N())
              << Keyval("comment", "credd -list shows the store; credd -start serves it"));
    } else {
        AddNamed(add);
    }
}

// Make an ed25519 key under the name -keygen gives and add it sealed.  Print the
// public key, and with -pubfile write it to that file as well.
void credd::Keygen() {
    creddb::Cred rec;
    rec.cred = credd::_db.cmdline.keygen;
    credd::CheckNewName(rec.cred);
    algo::tempstr keyfile = algo::DirFileJoin(credd::KeyTempDir(), rec.cred);
    algo::tempstr pubfile;
    pubfile << keyfile << ".pub";
    (void)unlink(Zeroterm(keyfile));
    (void)unlink(Zeroterm(pubfile));
    algo::tempstr cmd;
    cmd << "ssh-keygen -q -t ed25519 -N '' -C "
        << algo::strptr_ToBash(credd::_db.cmdline.comment != "" ? strptr(credd::_db.cmdline.comment) : strptr(rec.cred))
        << " -f " << algo::strptr_ToBash(keyfile);
    int rc = algo::SysCmd(cmd, FailokQ(true));
    algo::tempstr priv = algo::FileToString(keyfile);
    rec.pubkey << algo::Trimmed(algo::FileToString(pubfile));
    (void)unlink(Zeroterm(keyfile));
    (void)unlink(Zeroterm(pubfile));
    vrfy(rc == 0 && priv != "" && rec.pubkey != "", tempstr() << "credd.keygenfail" << Keyval("cmd", cmd));
    rec.kind = creddb_Kind_kind_sshkey;
    rec.comment = algo::Comment(strptr(credd::_db.cmdline.comment));
    rec.expires = credd::_db.cmdline.expires;
    (void)credd::ParseExpires(rec.expires);
    credd::StoreCred(rec, "", priv);
    if (credd::_db.cmdline.pubfile != "") {
        algo::StringToFile(tempstr() << rec.pubkey << eol, credd::_db.cmdline.pubfile);
        prlog("credd.pubfile" << Keyval("file", credd::_db.cmdline.pubfile) << Keyval("comment", "the public key, as authorized_keys takes it"));
    }
    prlog(rec.pubkey);
}

// Renew the token -renew names.  A self_rotate token of a kind with a rotation
// endpoint rotates over the API, and the new value and provider expiry are sealed
// in its place.  Any other token, or one the provider refuses, is renewed by a
// person: print the reissue page and read the new value per -src.  -expires sets
// the new expiry.
void credd::Renew() {
    credd::FCred *target = credd::Target(credd::_db.cmdline.renew);
    vrfy(target, tempstr() << "credd.notfound" << Keyval("name", credd::_db.cmdline.renew));
    credd::FCred &cred = *target;
    vrfy(cred.kind != creddb_Kind_kind_sshkey, tempstr() << "credd.notoken" << Keyval("cred", cred.cred)
         << Keyval("comment", "an ssh key is not renewed; -keygen a new one and -remove this"));
    // the tree says which role a credential acts in; an unnamed token is reissued in
    // its current role
    dev::Cred need;
    algo::cstring rolename;
    algo::cstring needperm;
    (void)credd::ReadNeed(credd::_db.cmdline.in, cred.cred, need, rolename, needperm);
    credd::FRole *role = credd::ind_role_Find(rolename);
    bool rotate = cred.p_kind->rotateurl != ""
        && credd::ind_credperm_Find(creddb::Credperm_Concat_cred_name(cred.cred, "self_rotate")) != NULL;
    if (cred.cred != credd::_db.cmdline.renew) {
        prlog(credd::_db.cmdline.renew << " is a link to " << cred.cred << ", so that is the token renewed.");
    }
    prlog("Renewing " << cred.cred << ", a " << cred.kind << " token for " << cred.account << " at " << cred.server
          << (cred.expires != "" ? tempstr() << ", expiring " << cred.expires : tempstr()) << ".");
    algo::tempstr links = credd::LinkList(cred);
    if (links != "") {
        prlog("The links " << links << " stand for it and follow along.");
    }
    (void)credd::ParseExpires(credd::_db.cmdline.expires);
    int status = 0;
    algo::cstring secret;
    algo::cstring expires(credd::_db.cmdline.expires);
    algo::cstring msg;
    algo::cstring ask;
    if (rotate) {
        credd::UnlockPrompt();
        algo::cstring plain;
        vrfy(credd::Unseal(credd::_db.key, cred.secret, plain), tempstr() << "credd.unseal" << Keyval("cred", cred.cred));
        ask = credd::_db.cmdline.expires != "" ? strptr(credd::_db.cmdline.expires) : strptr(credd::GetRenewExpires(cred));
        status = credd::RotateOverApi(cred, plain, ask, secret, expires, msg);
    }
    // A refusal means the token can no longer speak for itself, and a person can still
    // reissue it.  Any other failure leaves the store as it was and says why.
    bool refused = credd::RefusedQ(status);
    vrfy(!rotate || status == 200 || refused, tempstr() << "credd.rotatefail" << Keyval("cred", cred.cred)
         << Keyval("status", status) << Keyval("msg", msg));
    if (status == 200) {
        prlog("credd.rotated" << Keyval("cred", cred.cred) << Keyval("asked", ask) << Keyval("expires", expires)
              << Keyval("comment", "GitLab revoked the old value; the new one goes into the store"));
    } else {
        if (refused) {
            prlog("credd.rotaterefused" << Keyval("cred", cred.cred) << Keyval("status", status) << Keyval("msg", msg)
                  << Keyval("comment", "the token may not rotate itself; the steps below are for a person"));
        }
        if (credd::c_credperm_N(cred) > 0) {
            prlog("It was issued with these permissions, which the new token needs too:");
            ind_beg(credd::cred_c_credperm_curs, credperm, cred) {
                credd::FPerm *perm = credd::ind_perm_Find(creddb::Perm_Concat_kind_name(cred.kind, credd::name_Get(credperm)));
                prlog("  " << credd::name_Get(credperm) << (perm ? tempstr() << ": " << perm->comment : tempstr()));
            }ind_end;
        }
        algo::tempstr howto(credd::GetHowto(*cred.p_kind, cred.server, cred.cred, cred.account, credd::PermList(cred)
                                            , role ? credd::name_Get(*role) : strptr()));
        if (howto != "") {
            prlog(howto);
        }
        prlog("The new value replaces the old one in the store once you paste it and give the master password; the running daemon serves it at once.");
        secret = algo::Trimmed(credd::ReadKindSecret(*cred.p_kind, "New token value: "));
        credd::UnlockPrompt();
    }
    vrfy(secret != "", "credd.emptysecret  comment:\"no token value was given\""); // ignore:hand_quote
    vrfy(credd::Seal(credd::_db.key, secret, cred.secret), "credd.seal");
    cred.created = credd::NowSec();
    // a rotated token expires when GitLab says; a pasted one keeps its date unless
    // -expires gives one
    if (status == 200 || expires != "") {
        cred.expires = expires;
    }
    credd::SaveStore();
    credd::NotifyReload();
    prlog("credd.renewed" << Keyval("cred", cred.cred) << Keyval("expires", cred.expires));
}

// Remove the credential that -remove names, asking the master password.  A
// credential that links stand for stays until the links go.
void credd::Remove() {
    algo::strptr name = credd::_db.cmdline.remove;
    credd::FCred *cred = credd::ind_cred_Find(name);
    vrfy(cred, tempstr() << "credd.notfound" << Keyval("name", name));
    algo::tempstr links = credd::LinkList(*cred);
    vrfy(links == "", tempstr() << "credd.haslink" << Keyval("name", name) << Keyval("link", links)
         << Keyval("comment", "links stand for this credential; -remove them first"));
    credd::UnlockPrompt();
    cred->removed = true;
    credd::SaveStore();
    credd::NotifyReload();
    prlog("credd.remove" << Keyval("name", name));
}

// Change the master password: reseal every secret under the new key, with a fresh
// salt and verifier.  The running daemon holds the old key, so Passwd stops it.
void credd::Passwd() {
    credd::UnlockPrompt();
    algo::cstring oldkey(credd::_db.key);
    algo::tempstr password = credd::AskPassword("New master password: ");
    algo::tempstr again = credd::AskPassword("Again: ");
    vrfy(password != "", "credd.emptypassword  comment:\"the master password cannot be empty\""); // ignore:hand_quote
    vrfy(password == again, "credd.mismatch  comment:\"the two answers differ; nothing changed\""); // ignore:hand_quote
    credd::InitMaster(password, credd::_db.key);
    ind_beg(credd::_db_cred_curs, cred, credd::_db) if (cred.kind != creddb_Kind_kind_link) {
        algo::cstring plain;
        vrfy(credd::Unseal(oldkey, cred.secret, plain), tempstr() << "credd.unseal" << Keyval("cred", cred.cred));
        vrfy(credd::Seal(credd::_db.key, plain, cred.secret), "credd.seal");
    }ind_end;
    credd::SaveStore();
    lib_cred::Status status;
    if (credd::ProbeDaemon(status)) {
        credd::Stop();
        prlog("credd.passwd" << Keyval("comment", "master password changed; the daemon was stopped, credd -start to run it under the new one"));
    } else {
        prlog("credd.passwd" << Keyval("comment", "master password changed"));
    }
}

// Add ROW, one printed ssim tuple, to ARRAY as a JSON object of string members.
static void JsonRow(lib_json::FNode &array, algo::strptr row) {
    algo::Tuple tuple;
    if (algo::Tuple_ReadStrptrMaybe(tuple, row)) {
        lib_json::FNode &object = lib_json::NewObjectNode(&array);
        ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
            lib_json::NewStringNode(&object, attr.name, attr.value);
        }ind_end;
    }
}

// List every credential without the daemon, as a table (auto or text), as the
// store's ssim rows with secrets shown as sealed, or as a JSON array of cred rows.
void credd::List() {
    u8 format = credd::_db.cmdline.format == command_credd_format_auto ? u8(command_credd_format_text) : credd::_db.cmdline.format;
    algo::tempstr table;
    algo::tempstr rows;
    table << "cred\tkind\tserver\tcomment" << eol;
    ind_beg(credd::_db_cred_curs, cred, credd::_db) {
        creddb::Cred out;
        credd::cred_CopyOut(cred, out);
        out.secret = "sealed";
        table << cred.cred << "\t" << cred.kind << "\t" << cred.server << "\t" << cred.comment << eol;
        rows << out << eol;
        if (format == command_credd_format_ssim) {
            ind_beg(credd::cred_c_credperm_curs, credperm, cred) {
                creddb::Credperm permout;
                credd::credperm_CopyOut(credperm, permout);
                rows << "  " << permout << eol;
            }ind_end;
        }
    }ind_end;
    if (format == command_credd_format_text) {
        prlog_(algo::Tabulated(table, "\t"));
    } else if (format == command_credd_format_json) {
        lib_json::FNode &root = lib_json::NewArrayNode(NULL);
        ind_beg(algo::Line_curs, line, rows) {
            JsonRow(root, line);
        }ind_end;
        prlog(lib_json::JsonSerializeDelete(root, 1));
    } else {
        prlog_(rows);
    }
}

// Print the whole store, secrets still sealed, as ssim (auto) or one JSON object
// with an array per table.  The ssim form under creddb restores the store.
void credd::Dump() {
    algo::tempstr rows[3];
    algo::strptr tables[3] = {"master", "cred", "credperm"};
    ind_beg(credd::_db_master_curs, master, credd::_db) {
        creddb::Master out;
        credd::master_CopyOut(master, out);
        rows[0] << out << eol;
    }ind_end;
    ind_beg(credd::_db_cred_curs, cred, credd::_db) {
        creddb::Cred out;
        credd::cred_CopyOut(cred, out);
        rows[1] << out << eol;
        ind_beg(credd::cred_c_credperm_curs, credperm, cred) {
            creddb::Credperm permout;
            credd::credperm_CopyOut(credperm, permout);
            rows[2] << permout << eol;
        }ind_end;
    }ind_end;
    u8 format = credd::_db.cmdline.format == command_credd_format_auto ? u8(command_credd_format_ssim) : credd::_db.cmdline.format;
    if (format == command_credd_format_json) {
        lib_json::FNode &root = lib_json::NewObjectNode(NULL);
        for (int i = 0; i < 3; i++) {
            lib_json::FNode &array = lib_json::NewArrayNode(&root, tables[i]);
            ind_beg(algo::Line_curs, line, rows[i]) {
                JsonRow(array, line);
            }ind_end;
        }
        prlog(lib_json::JsonSerializeDelete(root, 1));
    } else {
        vrfy(format == command_credd_format_ssim, tempstr() << "credd.badformat" << Keyval("format", command::format_ToCstr(credd::_db.cmdline))
             << Keyval("comment", "-dump prints ssim or json"));
        for (int i = 0; i < 3; i++) {
            prlog_(rows[i]);
        }
    }
}

// Run the verbs given, in the order command.credd declares them; with none,
// report the daemon's status.
void credd::Main() {
    credd::LoadStore();
    bool any = credd::_db.cmdline.start || credd::_db.cmdline.stop || credd::_db.cmdline.status
        || credd::_db.cmdline.list || credd::_db.cmdline.show != "" || credd::_db.cmdline.check
        || credd::_db.cmdline.add != "" || credd::_db.cmdline.mint != "" || credd::_db.cmdline.keygen != ""
        || credd::_db.cmdline.renew != "" || credd::_db.cmdline.remove != "" || credd::_db.cmdline.passwd
        || credd::_db.cmdline.dump || credd::_db.cmdline.daemon || credd::_db.cmdline.seed != "";
    // every verb that writes the store asks the daemon to reload, so find a daemon
    // that cannot before asking anything
    bool change = credd::_db.cmdline.add != "" || credd::_db.cmdline.mint != "" || credd::_db.cmdline.keygen != ""
        || credd::_db.cmdline.renew != "" || credd::_db.cmdline.remove != "";
    if (change) {
        credd::RefuseOldBuild();
    }
    if (credd::_db.cmdline.start) {
        credd::Start();
    }
    if (credd::_db.cmdline.seed != "") {
        credd::Seed();
    }
    if (credd::_db.cmdline.stop) {
        credd::Stop();
    }
    if (credd::_db.cmdline.status || !any) {
        credd::Status();
    }
    if (credd::_db.cmdline.list) {
        credd::List();
    }
    if (credd::_db.cmdline.show != "") {
        credd::Show();
    }
    if (credd::_db.cmdline.check) {
        credd::Check();
    }
    if (credd::_db.cmdline.add != "") {
        credd::Add();
    }
    if (credd::_db.cmdline.mint != "") {
        credd::Mint();
    }
    if (credd::_db.cmdline.keygen != "") {
        credd::Keygen();
    }
    if (credd::_db.cmdline.renew != "") {
        credd::Renew();
    }
    if (credd::_db.cmdline.remove != "") {
        credd::Remove();
    }
    if (credd::_db.cmdline.passwd) {
        credd::Passwd();
    }
    if (credd::_db.cmdline.dump) {
        credd::Dump();
    }
    if (credd::_db.cmdline.daemon) {
        credd::LockStore();
        if (!ValidQ(credd::_db.lock.fd)) {
            credd::StandDown();
            algo_lib::_db.exit_code = 1;
        } else {
            if (credd::_db.cmdline.nostore) {
                credd::EphemeralKey();
            } else {
                credd::UnlockPrompt();
            }
            credd::RunDaemon();
        }
    }
}
