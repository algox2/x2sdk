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
// Header: include/credd.h
//

#include "include/lib_cred.h"
#include "include/lib_json.h"
#include "include/gen/dev_gen.h"
#include "include/gen/dev_gen.inl.h"
#include "include/gen/credd_gen.h"
#include "include/gen/credd_gen.inl.h"

namespace credd { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/credd/credd.cpp
    //

    // Refuse NAME as a new credential name when the store holds it or it carries a
    // slash, which -add reads as a path.
    void CheckNewName(algo::strptr name);

    // Report the daemon's status, or that none answers.
    void Status();

    // Start the daemon unless one answers already, and point out a daemon from another
    // build.  Ask the master password at the terminal, so the child inherits the
    // derived key across the fork and the daemon needs no terminal.  With -nostore the
    // key comes from the system random source and the daemon waits for a seed request.
    void Start();

    // Give the running daemon the credential that -seed names, read per -src, and
    // report its reply.  A runner has no store and no password, so the daemon holds
    // the secret until it ends and writes nothing.  -kind says what the credential
    // is, and the daemon refuses an unknown kind.
    void Seed();

    // Ask the daemon to stop, report the answer, and wait up to 5 seconds until the
    // daemon has exited and released the store's lock, so a -start that follows
    // finds the store free.
    void Stop();

    // Say that another credd holds the store, so this one stands down.
    void StandDown();

    // Print the secret of the credential -show names, as the daemon opens it,
    // with no decoration, so $(credd -show:name) is the value.  A refusal is
    // reported and the exit code is 1.
    void Show();

    // List every credential that expires within -window days, with the days left.
    void Check();

    // Add what -add names: `%` walks the store's parent directory and offers each
    // token and key; a value with a slash offers that file; any other value is a
    // credential name, never a file.
    void Add();

    // Make an ed25519 key under the name -keygen gives and add it sealed.  Print the
    // public key, and with -pubfile write it to that file as well.
    void Keygen();

    // Renew the token -renew names.  A self_rotate token of a kind with a rotation
    // endpoint rotates over the API, and the new value and provider expiry are sealed
    // in its place.  Any other token, or one the provider refuses, is renewed by a
    // person: print the reissue page and read the new value per -src.  -expires sets
    // the new expiry.
    void Renew();

    // Remove the credential that -remove names, asking the master password.  A
    // credential that links stand for stays until the links go.
    void Remove();

    // Change the master password: reseal every secret under the new key, with a fresh
    // salt and verifier.  The running daemon holds the old key, so Passwd stops it.
    void Passwd();

    // List every credential without the daemon, as a table (auto or text), as the
    // store's ssim rows with secrets shown as sealed, or as a JSON array of cred rows.
    void List();

    // Print the whole store, secrets still sealed, as ssim (auto) or one JSON object
    // with an array per table.  The ssim form under creddb restores the store.
    void Dump();

    // Run the verbs given, in the order command.credd declares them; with none,
    // report the daemon's status.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:credd

    // -------------------------------------------------------------------
    // cpp/credd/daemon.cpp
    //

    // Path of the daemon's socket, inside the store.
    algo::tempstr DaemonSock();

    // Return the path of the ssh agent's socket, ssh_auth_sock beside the store.
    algo::tempstr AgentSock();

    // Send LINE to this store's daemon and return its reply, as lib_cred::Request
    // reports it.
    bool Ask(algo::strptr line, algo::cstring &out_reply, algo::cstring &out_err);

    // Take an exclusive flock on the store directory without waiting, unless this
    // process holds it already, keep its descriptor in _db.lock, and read the store
    // again, since the previous holder may have written it.  When another credd
    // holds the lock, a daemon of this store runs or a start is between its probe
    // and its fork, and _db.lock stays invalid.  A forked daemon inherits the lock
    // and holds it for its life; the kernel drops it when the last holder exits.
    void LockStore();

    // Ask this store's daemon for its status.  Returns true when one answers, with
    // its status in OUT.  A daemon built before the status tuple had its present
    // shape answers with a tuple this binary cannot read; that still counts as
    // answering, and OUT.build then says unreadable, so the caller reports an old
    // daemon rather than a missing one.
    bool ProbeDaemon(lib_cred::Status &out);

    // True when STATUS came from a daemon built from the same source as this binary.
    // An older daemon cannot see a credential that the command line just added.
    bool SameBuildQ(lib_cred::Status &status);

    // Say that the running daemon is from another build than this binary, and what
    // to do about it; say nothing when the builds agree.
    void WarnOldBuild(lib_cred::Status &status);

    // Refuse to go on when a daemon of another build serves the store.  Call it before
    // a verb that changes the store asks for anything, because such a daemon fails to
    // reload a row of a kind it does not know, and the change would go unserved.
    void RefuseOldBuild();

    // Serve the store on its socket, with the master key in _db.key, until a stop
    // request or a signal.  The process refuses dumps and locks its memory, so the key
    // stays out of core files and swap; on exit the agent stops, the socket goes and
    // the key is overwritten.
    void RunDaemon();

    // -------------------------------------------------------------------
    // cpp/credd/import.cpp
    //

    // True when KIND holds a token: it names a place to mint one or says how.
    bool TokenKindQ(credd::FKind &kind);

    // The kinds a person may name, for a prompt: every token kind, and sshkey when
    // WITH_SSHKEY, comma-joined in table order.
    algo::tempstr KindChoices(bool with_sshkey);

    // True when the file at PATHNAME, named FILENAME, is a token file: a name that is
    // not all suffix and text that reads as a token; else WHY receives the refusal.
    // The walk and -add:<file> share this judgment, made before the master password.
    bool TokenFileQ(algo::strptr pathname, algo::strptr filename, algo::cstring &why);

    // Walk the tokens and keys under the store's parent directory and add each one
    // confirmed (-add:%): gli records, then *.token files, then private keys, each in
    // path order; .pub files are passed over.  Ask the master password first, once.
    void ImportDir();

    // Return what the file at PATHNAME would be added as (gli, key or token), or empty
    // with WHY when refused.  -add:<file> judges before it asks the master password,
    // and ImportFile acts on this class.
    algo::tempstr ImportFileClass(algo::strptr pathname, algo::cstring &why);

    // Offer the one file at PATHNAME, already judged FILECLASS by ImportFileClass,
    // as the walk does: explain and confirm each offer.
    void ImportFile(algo::strptr pathname, algo::strptr fileclass);

    // -------------------------------------------------------------------
    // cpp/credd/mint.cpp
    //

    // Read the dev.cred row NAME from the ssimfile directory DIR into OUT_CRED, its
    // dev.credrole into OUT_ROLE and its dev.credperm names, comma-joined, into
    // OUT_PERM.  Return true when the row exists; a missing file is an empty table.
    bool ReadNeed(algo::strptr dir, algo::strptr name, dev::Cred &out_cred, algo::cstring &out_role, algo::cstring &out_perm);

    // Return the steps a person follows to get a token of KIND, with the issuing page
    // and placeholders filled from SERVER, NAME, ACCOUNT, PERM and ROLE.  An empty
    // ROLE reads as the token's current role, which -renew asks for.
    algo::tempstr GetHowto(credd::FKind &kind, algo::strptr server, algo::strptr name, algo::strptr account, algo::strptr perm, algo::strptr role);

    // True when HTTP STATUS says the provider refused the asker, not the request: 401,
    // 403, and 404 for a group or project the asker may not see.
    bool RefusedQ(int status);

    // Return the expiry to ask for when CRED is renewed with no -expires: today plus
    // the lifetime the token was issued with, or 364 days when it has no expiry.
    // Without it GitLab gives a rotated token one week, and -check would name it again
    // at once.
    algo::tempstr GetRenewExpires(credd::FCred &cred);

    // Ask the provider to rotate CRED, authenticated by its own plaintext PLAIN; the
    // old value is revoked.  EXPIRES empty lets the provider choose.  Return the HTTP
    // status, 200 on success, with outputs as PostToken gives them.  The caller checks
    // the kind's rotateurl and the token's self_rotate permission.
    int RotateOverApi(credd::FCred &cred, algo::strptr plain, algo::strptr expires, algo::cstring &out_token, algo::cstring &out_expires, algo::cstring &out_msg);

    // Add the credential -mint names, made to the measure of the tree's dev.cred,
    // dev.credrole and dev.credperm.  -server and -account are asked at a terminal when
    // the kind mints over the API; the master password is asked before the request.
    void Mint();

    // -------------------------------------------------------------------
    // cpp/credd/seal.cpp
    //

    // Derive the 32-byte master key from PASSWORD and SALT with scrypt (N=2^15, r=8,
    // p=1).  False, with OUT_KEY empty, when libcrypto refuses.
    bool DeriveKey(algo::strptr password, algo::strptr salt, algo::cstring &out_key);

    // Seal PLAIN under the 32-byte KEY into OUT as base64 of a fresh 12-byte nonce,
    // the ciphertext and the 16-byte tag.  False on a wrong KEY length or a libcrypto
    // failure.
    bool Seal(algo::strptr key, algo::strptr plain, algo::cstring &out);

    // Open SEALED, a value Seal produced, under KEY into OUT.  False, with OUT empty,
    // on bad base64, a short value, a wrong KEY length, or a tag that fails, which is
    // what a wrong key or a damaged record looks like.
    bool Unseal(algo::strptr key, algo::strptr sealed, algo::cstring &out);

    // -------------------------------------------------------------------
    // cpp/credd/store.cpp
    //

    // Path of the store: -dir when given, else $HOME/.ssh/credd.
    algo::tempstr StoreDir();

    // Read every table from the store into memory, creating the store directory, mode
    // 0700, when absent.  Dies naming the file and line of a row that does not load,
    // such as a credential of an unknown kind.  A failed reload restores the tables
    // as they were, so a daemon keeps serving what it served.  Under -nostore no
    // tables are read, and the directory is still made for the daemon's socket.
    void LoadStore();

    // Write every table of the store back to disk, leaving out removed credentials
    // and their permissions.
    void SaveStore();

    // The store's master record, or NULL when no password has been set yet.
    credd::FMaster *FindMaster();

    // Derive the key for PASSWORD from the master record's salt and prove it by opening
    // the verifier.  OUT_KEY holds the key when right; else it is empty and the result
    // is false.
    bool Unlock(algo::strptr password, algo::cstring &out_key);

    // Make PASSWORD the store's master password: a fresh salt and a verifier sealed
    // under the derived key, in the master record, which is created when absent.
    // OUT_KEY holds the new key.  The caller saves the store.
    void InitMaster(algo::strptr password, algo::cstring &out_key);

    // Ask PROMPT and return the answer: the line typed and echoed at a terminal, the
    // next line under a pipe.  DFLT is offered and answers an empty line.  A verb that
    // asks at a terminal only tests isatty first.
    algo::tempstr AskPlain(algo::strptr prompt, algo::strptr dflt);

    // Ask QUESTION as a yes-or-no question, answered with y; anything else is no.
    bool AskYes(algo::strptr question);

    // Ask PROMPT for a line not shown as typed: echo off at a terminal, the next line
    // under a pipe.  Dies when neither can answer.
    algo::tempstr AskSecret(algo::strptr prompt);

    // Ask PROMPT for the master password: $CREDD_PASSWORD when set, which lets a test
    // or service host supply it without a terminal; else as AskSecret does.
    algo::tempstr AskPassword(algo::strptr prompt);

    // Put the master key in _db.key once.  With a master record, ask the password and
    // end the run on a wrong one; without, this is the first use: ask a new password
    // twice, create the record and write the store.  Every verb that changes the store
    // comes through here, so -nostore refuses here and no sealed credential lands on a
    // disk nobody meant to touch.
    void UnlockPrompt();

    // Put a random key in _db.key, for a daemon that holds no store.  A seeded secret
    // is then sealed as a stored one is, and the agent loads both through the same
    // unseal.  The key is never written or derived.
    void EphemeralKey();

    // Read a secret from where SRC names: "-" is the terminal, one line with echo off
    // under PROMPT, or with MULTILINE every pasted line up to an empty one, echoed; a
    // pipe on stdin answers "-"; "@file" is that file.  Anything else is refused, so a
    // secret never reaches a command line.
    algo::tempstr ReadSecret(algo::strptr src, bool multiline, algo::strptr prompt);

    // Read the secret of a credential of kind KIND from where -src names: pasted lines
    // up to an empty one for a multiline kind, else one line with echo off under
    // PROMPT.
    algo::tempstr ReadKindSecret(credd::FKind &kind, algo::strptr prompt);

    // The current time to the second, for a created stamp a person reads.
    algo::UnTime NowSec();

    // The start of the day that expiry TEXT (YYYY-MM-DD) names, in local time; empty
    // means never, zero.  Dies on any other form, so -expires is checked here.
    algo::UnTime ParseExpires(algo::strptr text);

    // Add one credperm row to CRED per comma-separated name in PERMS, refusing a name
    // the credential's kind does not offer.
    void AddCredperm(credd::FCred &cred, algo::strptr perms);

    // The names of CRED's permissions, comma-separated, in the order added.
    algo::tempstr PermList(credd::FCred &cred);

    // True when a credential named NAME is in the store.
    bool NameTakenQ(algo::strptr name);

    // Add REC as a new credential, with plaintext SECRET sealed under the master key
    // and PERMS as its permissions.  A link stores no secret.  Ask the master password
    // if needed, write the files and tell the daemon to reload.  REC's name must be
    // free (NameTakenQ).
    void StoreCred(creddb::Cred &rec, algo::strptr perms, algo::strptr secret);

    // The credential NAME stands for: itself, or a link's target; NULL when NAME is
    // unknown or the link points at nothing.  One hop resolves a link.
    credd::FCred *Target(algo::strptr name);

    // The names of the links that stand for CRED, comma-separated; empty when none.
    algo::tempstr LinkList(credd::FCred &cred);

    // Tell the running daemon the store changed, and point out a daemon from another
    // build.  A store with no daemon is left alone; the next -start reads the files.
    void NotifyReload();

    // A private directory, mode 0700 inside the store, for a private key that must
    // exist as a file; unlink the file once read.
    algo::tempstr KeyTempDir();

    // The public key of private key PRIV, as `ssh-keygen -y` derives it, comment
    // included; PRIV passes through a file in the private temp directory.  Empty when
    // ssh-keygen cannot read PRIV, as for an encrypted or damaged key.
    algo::tempstr DerivePubkey(algo::strptr name, algo::strptr priv);
}
