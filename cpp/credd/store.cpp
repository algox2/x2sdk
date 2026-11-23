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
// Source: cpp/credd/store.cpp
//
// The store on disk, a directory of one ssimfile per creddb table, and the master
// password that opens it.  This file loads and saves the tables, asks the terminal
// for answers, and derives the key.  seal.cpp seals secrets; the verbs are in
// credd.cpp and import.cpp.

#include "include/algo.h"
#include "include/credd.h"
#include "include/lib_crypto.h"
#include <unistd.h>

// Path of the store: -dir when given, else $HOME/.ssh/credd.
algo::tempstr credd::StoreDir() {
    algo::tempstr ret;
    if (credd::_db.cmdline.dir != "") {
        ret << credd::_db.cmdline.dir;
    } else {
        const char *home = getenv(algo_lib::dev_envvar_HOME);
        ret << (home ? home : "") << "/.ssh/credd";
    }
    return ret;
}

// Print the tables as the store's files hold them: the master record into MASTER,
// credentials into CRED, permissions into CREDPERM.  A removed credential and its
// permissions are left out.
static void PrintStore(algo::cstring &master, algo::cstring &cred, algo::cstring &credperm) {
    ind_beg(credd::_db_master_curs, row, credd::_db) {
        creddb::Master out;
        credd::master_CopyOut(row, out);
        master << out << eol;
    }ind_end;
    ind_beg(credd::_db_cred_curs, row, credd::_db) {
        if (!row.removed) {
            creddb::Cred out;
            credd::cred_CopyOut(row, out);
            cred << out << eol;
            ind_beg(credd::cred_c_credperm_curs, perm, row) {
                creddb::Credperm permout;
                credd::credperm_CopyOut(perm, permout);
                credperm << permout << eol;
            }ind_end;
        }
    }ind_end;
}

// Empty the tables and fill them from TEXT, rows as PrintStore prints them, with
// each referenced row ahead of the rows that refer to it.
static void RestoreStore(algo::strptr text) {
    credd::credperm_RemoveAll();
    credd::cred_RemoveAll();
    credd::master_RemoveAll();
    ind_beg(algo::Line_curs, line, text) {
        (void)credd::InsertStrptrMaybe(line);
    }ind_end;
}

// Read every table from the store into memory, creating the store directory, mode
// 0700, when absent.  Dies naming the file and line of a row that does not load,
// such as a credential of an unknown kind.  A failed reload restores the tables
// as they were, so a daemon keeps serving what it served.  Under -nostore no
// tables are read, and the directory is still made for the daemon's socket.
void credd::LoadStore() {
    credd::_db.dir = credd::StoreDir();
    algo::CreateDirRecurse(credd::_db.dir, true, 0700);
    algo::cstring master;
    algo::cstring cred;
    algo::cstring credperm;
    PrintStore(master, cred, credperm);
    credd::credperm_RemoveAll();
    credd::cred_RemoveAll();
    credd::master_RemoveAll();
    if (!credd::_db.cmdline.nostore) {
        algo::CreateDirRecurse(algo::DirFileJoin(credd::_db.dir, "creddb"), true, 0700);
        algo_lib::_db.errtext = "";
        bool ok = credd::LoadTuplesMaybe(credd::_db.dir, false);
        algo::cstring errtext(algo_lib::_db.errtext);
        if (!ok) {
            RestoreStore(tempstr() << master << cred << credperm);
        }
        vrfy(ok, tempstr() << "credd.badstore" << Keyval("dir", credd::_db.dir) << eol << errtext);
    }
}

// Write TEXT as the store's file for SSIMFILE, mode 0600, replacing the old file
// in one rename.
static void SaveTable(algo::strptr ssimfile, algo::strptr text) {
    algo::tempstr fname(algo::SsimFname(credd::_db.dir, ssimfile));
    vrfy(algo::SafeStringToFile(text, fname, 0600), tempstr()
         << "credd.writefail" << Keyval("file", fname));
}

// Write every table of the store back to disk, leaving out removed credentials
// and their permissions.
void credd::SaveStore() {
    algo::cstring master;
    algo::cstring cred;
    algo::cstring credperm;
    PrintStore(master, cred, credperm);
    SaveTable("creddb.master", master);
    SaveTable("creddb.cred", cred);
    SaveTable("creddb.credperm", credperm);
}

// The store's master record, or NULL when no password has been set yet.
credd::FMaster *credd::FindMaster() {
    return credd::master_N() ? &credd::master_qFind(0) : NULL;
}

// Derive the key for PASSWORD from the master record's salt and prove it by opening
// the verifier.  OUT_KEY holds the key when right; else it is empty and the result
// is false.
bool credd::Unlock(algo::strptr password, algo::cstring &out_key) {
    credd::FMaster *master = credd::FindMaster();
    algo::cstring salt;
    algo::cstring check;
    bool ok = master && algo::strptr_ReadBase64(master->salt, salt);
    ok = ok && credd::DeriveKey(password, salt, out_key);
    ok = ok && credd::Unseal(out_key, master->verifier, check);
    ok = ok && check == "credd";
    if (!ok) {
        out_key = "";
    }
    return ok;
}

// Make PASSWORD the store's master password: a fresh salt and a verifier sealed
// under the derived key, in the master record, which is created when absent.
// OUT_KEY holds the new key.  The caller saves the store.
void credd::InitMaster(algo::strptr password, algo::cstring &out_key) {
    algo::cstring salt;
    vrfy(lib_crypto::RandomBytes(16, salt), "credd.norandom");
    credd::FMaster *master = credd::FindMaster();
    if (!master) {
        master = &credd::master_Alloc();
        master->master = "default";
        vrfy(credd::master_XrefMaybe(*master), algo_lib::_db.errtext);
    }
    master->salt = "";
    algo::strptr_PrintBase64(salt, master->salt);
    vrfy(credd::DeriveKey(password, salt, out_key), tempstr() << "credd.kdf" << Keyval("comment", "scrypt refused"));
    vrfy(credd::Seal(out_key, "credd", master->verifier), tempstr() << "credd.seal" << Keyval("comment", "libcrypto refused"));
}

// Read one line from non-terminal stdin into OUT; false at end of input.
static bool ReadPipeLine(algo::cstring &out) {
    out = "";
    char buf[4096];
    bool ok = fgets(buf, sizeof(buf), stdin) != NULL;
    if (ok) {
        out << algo::Trimmed(algo::strptr(buf, strlen(buf)));
    }
    return ok;
}

// Ask PROMPT and return the answer: the line typed and echoed at a terminal, the
// next line under a pipe.  DFLT is offered and answers an empty line.  A verb that
// asks at a terminal only tests isatty first.
algo::tempstr credd::AskPlain(algo::strptr prompt, algo::strptr dflt) {
    algo::tempstr ret;
    algo::cstring out;
    algo::tempstr shown;
    shown << prompt;
    if (dflt != "") {
        shown << " [" << dflt << "]";
    }
    shown << ": ";
    bool ok = isatty(0) ? algo_lib::ReadPlain(shown, out) : ReadPipeLine(out);
    ret << (ok && out != "" ? strptr(out) : dflt);
    return ret;
}

// Ask QUESTION as a yes-or-no question, answered with y; anything else is no.
bool credd::AskYes(algo::strptr question) {
    algo::tempstr answer = credd::AskPlain(tempstr() << question << " (y/N)", "n");
    return answer == "y" || answer == "Y" || answer == "yes";
}

// Ask PROMPT for a line not shown as typed: echo off at a terminal, the next line
// under a pipe.  Dies when neither can answer.
algo::tempstr credd::AskSecret(algo::strptr prompt) {
    algo::tempstr ret;
    algo::cstring out;
    bool ok = isatty(0) ? algo_lib::ReadMasked(prompt, out) : ReadPipeLine(out);
    vrfy(ok, tempstr() << "credd.noterminal" << Keyval("prompt", prompt));
    ret << out;
    return ret;
}

// Ask PROMPT for the master password: $CREDD_PASSWORD when set, which lets a test
// or service host supply it without a terminal; else as AskSecret does.
algo::tempstr credd::AskPassword(algo::strptr prompt) {
    algo::tempstr ret;
    const char *env = getenv(algo_lib::dev_envvar_CREDD_PASSWORD);
    if (env) {
        ret << env;
    } else {
        ret = credd::AskSecret(prompt);
    }
    return ret;
}

// Put the master key in _db.key once.  With a master record, ask the password and
// end the run on a wrong one; without, this is the first use: ask a new password
// twice, create the record and write the store.  Every verb that changes the store
// comes through here, so -nostore refuses here and no sealed credential lands on a
// disk nobody meant to touch.
void credd::UnlockPrompt() {
    vrfy(!credd::_db.cmdline.nostore, tempstr() << "credd.nostore" << Keyval("comment", "-nostore keeps no store to change; a credential reaches the daemon with -seed"));
    if (credd::_db.key != "") {
        // already unlocked in this run
    } else if (credd::FindMaster()) {
        algo::tempstr password = credd::AskPassword("Master password: ");
        vrfy(credd::Unlock(password, credd::_db.key), tempstr()
             << "credd.badpassword" << Keyval("dir", credd::_db.dir)
             << Keyval("comment", "the master password does not match this store"));
    } else {
        prlog("credd.newstore" << Keyval("dir", credd::_db.dir)
              << Keyval("comment", "no master password yet; choose one"));
        algo::tempstr password = credd::AskPassword("New master password: ");
        algo::tempstr again = credd::AskPassword("Again: ");
        vrfy(password != "", tempstr() << "credd.emptypassword" << Keyval("comment", "the master password cannot be empty"));
        vrfy(password == again, tempstr() << "credd.mismatch" << Keyval("comment", "the two answers differ; nothing changed"));
        credd::InitMaster(password, credd::_db.key);
        credd::SaveStore();
        prlog("credd.master" << Keyval("dir", credd::_db.dir) << Keyval("comment", "master password set"));
    }
}

// Put a random key in _db.key, for a daemon that holds no store.  A seeded secret
// is then sealed as a stored one is, and the agent loads both through the same
// unseal.  The key is never written or derived.
void credd::EphemeralKey() {
    vrfy(lib_crypto::RandomBytes(32, credd::_db.key), tempstr() << "credd.norandom" << Keyval("comment", "the system random source refused"));
}

// -----------------------------------------------------------------------------

// Read a secret from where SRC names: "-" is the terminal, one line with echo off
// under PROMPT, or with MULTILINE every pasted line up to an empty one, echoed; a
// pipe on stdin answers "-"; "@file" is that file.  Anything else is refused, so a
// secret never reaches a command line.
algo::tempstr credd::ReadSecret(algo::strptr src, bool multiline, algo::strptr prompt) {
    algo::tempstr ret;
    if (src == "-") {
        if (multiline) {
            if (isatty(0)) {
                prlog(prompt);
            }
            algo::cstring line;
            bool more = true;
            while (more) {
                bool ok = isatty(0) ? algo_lib::ReadPlain("", line) : ReadPipeLine(line);
                more = ok && line != "";
                if (more) {
                    ret << line << eol;
                }
            }
        } else {
            ret = credd::AskSecret(prompt);
        }
    } else if (algo::StartsWithQ(src, "@")) {
        ret << algo::FileToString(algo::ch_RestFrom(src, 1));
    } else {
        vrfy(false, tempstr() << "credd.badsrc" << Keyval("src", src)
             << Keyval("comment", "-src is - for the terminal or @file; a secret is never passed on the command line"));
    }
    return ret;
}

// Read the secret of a credential of kind KIND from where -src names: pasted lines
// up to an empty one for a multiline kind, else one line with echo off under
// PROMPT.
algo::tempstr credd::ReadKindSecret(credd::FKind &kind, algo::strptr prompt) {
    algo::strptr paste = kind.kind == creddb_Kind_kind_sshkey
        ? algo::strptr("Paste the private key, then an empty line:")
        : algo::strptr("Paste the lines, then an empty line:");
    return credd::ReadSecret(credd::_db.cmdline.src, kind.multiline, kind.multiline ? paste : prompt);
}

// The current time to the second, for a created stamp a person reads.
algo::UnTime credd::NowSec() {
    algo::UnTime ret = algo::CurrUnTime();
    ret.value -= ret.value % 1000000000LL;
    return ret;
}

// The start of the day that expiry TEXT (YYYY-MM-DD) names, in local time; empty
// means never, zero.  Dies on any other form, so -expires is checked here.
algo::UnTime credd::ParseExpires(algo::strptr text) {
    algo::UnTime ret;
    if (text != "") {
        algo::tempstr iso;
        iso << text;
        iso << "T00:00:00";
        vrfy(elems_N(text) == 10 && algo::UnTime_ReadStrptrMaybe(ret, iso), tempstr()
             << "credd.badexpires" << Keyval("expires", text)
             << Keyval("comment", "write the expiry as YYYY-MM-DD"));
    }
    return ret;
}

// Add one credperm row to CRED per comma-separated name in PERMS, refusing a name
// the credential's kind does not offer.
void credd::AddCredperm(credd::FCred &cred, algo::strptr perms) {
    ind_beg(algo::Sep_curs, name, perms, ',') {
        algo::strptr trimmed = algo::Trimmed(name);
        if (trimmed != "") {
            vrfy(credd::ind_perm_Find(creddb::Perm_Concat_kind_name(cred.kind, trimmed)), tempstr()
                 << "credd.badperm" << Keyval("kind", cred.kind) << Keyval("perm", trimmed)
                 << Keyval("comment", "not a permission of this kind; credd -list shows the vocabulary"));
            credd::FCredperm &credperm = credd::credperm_Alloc();
            credperm.credperm = creddb::Credperm_Concat_cred_name(cred.cred, trimmed);
            vrfy(credd::credperm_XrefMaybe(credperm), algo_lib::_db.errtext);
        }
    }ind_end;
}

// The names of CRED's permissions, comma-separated, in the order added.
algo::tempstr credd::PermList(credd::FCred &cred) {
    algo::tempstr ret;
    algo::ListSep sep(",");
    ind_beg(credd::cred_c_credperm_curs, credperm, cred) {
        ret << sep << credd::name_Get(credperm);
    }ind_end;
    return ret;
}

// True when a credential named NAME is in the store.
bool credd::NameTakenQ(algo::strptr name) {
    return credd::ind_cred_Find(name) != NULL;
}

// Add REC as a new credential, with plaintext SECRET sealed under the master key
// and PERMS as its permissions.  A link stores no secret.  Ask the master password
// if needed, write the files and tell the daemon to reload.  REC's name must be
// free (NameTakenQ).
void credd::StoreCred(creddb::Cred &rec, algo::strptr perms, algo::strptr secret) {
    credd::UnlockPrompt();
    credd::FCred &cred = credd::cred_Alloc();
    cred.cred = rec.cred;
    cred.kind = rec.kind;
    cred.server = rec.server;
    cred.account = rec.account;
    cred.pubkey = rec.pubkey;
    cred.created = credd::NowSec();
    cred.expires = rec.expires;
    cred.comment = rec.comment;
    cred.linkto = rec.linkto;
    // a link stands for another credential and has no secret of its own
    if (cred.kind != creddb_Kind_kind_link) {
        vrfy(credd::Seal(credd::_db.key, secret, cred.secret), "credd.seal");
    }
    vrfy(credd::cred_XrefMaybe(cred), algo_lib::_db.errtext);
    credd::AddCredperm(cred, perms);
    credd::SaveStore();
    credd::NotifyReload();
    prlog("credd.add" << Keyval("cred", cred.cred) << Keyval("kind", cred.kind)
          << Keyval("linkto", cred.linkto) << Keyval("perm", credd::PermList(cred)));
}

// The credential NAME stands for: itself, or a link's target; NULL when NAME is
// unknown or the link points at nothing.  One hop resolves a link.
credd::FCred *credd::Target(algo::strptr name) {
    credd::FCred *ret = credd::ind_cred_Find(name);
    if (ret && ret->kind == creddb_Kind_kind_link) {
        ret = credd::ind_cred_Find(ret->linkto);
    }
    return ret;
}

// The names of the links that stand for CRED, comma-separated; empty when none.
algo::tempstr credd::LinkList(credd::FCred &cred) {
    algo::tempstr ret;
    algo::ListSep sep(",");
    ind_beg(credd::_db_cred_curs, other, credd::_db) {
        if (other.kind == creddb_Kind_kind_link && other.linkto == cred.cred && !other.removed) {
            ret << sep << other.cred;
        }
    }ind_end;
    return ret;
}

// Tell the running daemon the store changed, and point out a daemon from another
// build.  A store with no daemon is left alone; the next -start reads the files.
void credd::NotifyReload() {
    lib_cred::ReloadReq req;
    req.client = "credd";
    algo::cstring reply;
    algo::cstring err;
    lib_cred::Error error;
    if (credd::Ask(tempstr() << req, reply, err) && lib_cred::Error_ReadStrptrMaybe(error, reply)) {
        prerr("credd.reloadfail" << Keyval("msg", error.msg));
    }
}

// A private directory, mode 0700 inside the store, for a private key that must
// exist as a file; unlink the file once read.
algo::tempstr credd::KeyTempDir() {
    algo::tempstr ret = algo::DirFileJoin(credd::_db.dir, "tmp");
    algo::CreateDirRecurse(ret, true, 0700);
    return ret;
}

// The public key of private key PRIV, as `ssh-keygen -y` derives it, comment
// included; PRIV passes through a file in the private temp directory.  Empty when
// ssh-keygen cannot read PRIV, as for an encrypted or damaged key.
algo::tempstr credd::DerivePubkey(algo::strptr name, algo::strptr priv) {
    algo::tempstr ret;
    algo::tempstr keyfile = algo::DirFileJoin(credd::KeyTempDir(), name);
    (void)unlink(Zeroterm(keyfile));
    vrfy(algo::SafeStringToFile(priv, keyfile, 0600), tempstr() << "credd.writefail" << Keyval("file", keyfile));
    int status = 0;
    ret << algo::Trimmed(algo::SysEval(tempstr() << "ssh-keygen -y -P '' -f " << algo::strptr_ToBash(keyfile) << " 2>/dev/null"
                                       , FailokQ(true), 65536, false, &status));
    (void)unlink(Zeroterm(keyfile));
    if (status != 0) {
        ret = "";
    }
    return ret;
}
