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
// Target: atf_comp (exe) -- Component test runner: spawn processes and diff the log against a reference
// Exceptions: yes
// Source: cpp/atf_comp/credd.cpp
//
// Comptests for credd, the daemon that holds a session's credentials.  Every
// command runs with HOME set to the test's directory, so the store is
// $tempdir/home/.ssh/credd with the daemon's sockets beside it.  The master
// password comes from CREDD_PASSWORD and a secret from a file named by -src.  The
// second test starts the daemon in the foreground under the harness, so the test
// tracks its pid and asserts its exit.

#include "include/algo.h"
#include "include/atf_comp.h"
#include <unistd.h>

// -----------------------------------------------------------------------------
// Value of a $-expression in the comptest's variable scope.
static tempstr CreddVal(strptr expr) {
    tempstr out;
    Ins(&atf_comp::_db.R,out,expr,false);
    return out;
}

// -----------------------------------------------------------------------------
// Run one shell command of the scenario's own setup, silently.
static void CreddQuiet(strptr cmd) {
    atf_comp::SysCmd(CreddVal(tempstr()<<"( "<<cmd<<" ) >/dev/null 2>&1"),FailokQ(true),DryrunQ(false),EchoQ(false));
}

// -----------------------------------------------------------------------------
// Run credd with ARGS against the test's store, with the master password PASSWORD
// in the environment, or none when PASSWORD is empty, and wait for it to exit with
// EXPECT_EXIT.
static void CreddRun(strptr password, strptr args, int expect_exit) {
    if (password != "") {
        atf_comp::SetEnv(algo_lib::dev_envvar_CREDD_PASSWORD,password);
    } else {
        atf_comp::UnsetEnv(algo_lib::dev_envvar_CREDD_PASSWORD);
    }
    atf_comp::FProc &proc = atf_comp::ProcStart(tempstr()<<"$bindir/credd "<<args);
    atf_comp::ProcWait(proc,expect_exit);
}

// -----------------------------------------------------------------------------
// Run CMD, a shell pipeline, in the scenario's environment and wait for it to exit
// with EXPECT_EXIT.  Use it for commands whose raw output differs on every run and
// whose pipeline reduces it to what the test asserts.  The harness substitutes the
// $-variables in CMD, so the recorded line names $bindir and not one build
// directory, and a shell dollar sign in CMD is written $$.
static void CreddSh(strptr cmd, int expect_exit) {
    tempstr quoted(strptr_ToBash(cmd));
    tempstr line;
    line << "bash -c ";
    // the dollar sign that opens strptr_ToBash's $'...' quoting reaches bash as $$
    if (algo::StartsWithQ(quoted, "$'")) {
        line << "$";
    }
    line << quoted;
    atf_comp::FProc &proc = atf_comp::ProcStart(line);
    atf_comp::ProcWait(proc,expect_exit);
}

// -----------------------------------------------------------------------------
// The home directory and store the scenario runs in, and a file holding a token
// value for -src to read.
static void CreddSetup() {
    atf_comp::SetVar("HOMEDIR",CreddVal("$tempdir/home"));
    atf_comp::SetVar("STORE",CreddVal("$HOMEDIR/.ssh/credd"));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME,"$HOMEDIR");
    CreddQuiet("mkdir -p $HOMEDIR/.ssh");
    CreddQuiet("echo glpat-atfcomp-token > $tempdir/tok");
}

// -----------------------------------------------------------------------------
// Drive the store without a daemon, and check each change that credd takes or
// refuses:
// 1. Add a token of kind nosuch to an empty store, and check that credd refuses
//    it and writes no file of the store.  Add token gl with password pw1, and check that
//    this first change sets the master password.  List the store as a table, as ssim and as
//    json.
// 2. Add a github token with the permission bogus, add gl a second time, add a
//    token with no kind, and add a token whose secret is on the command line.
//    Check that credd refuses each, since it checks a token's permissions against
//    its kind and takes a name once.
// 3. Show gl, and check that credd refuses to show a secret with no daemon.
// 4. Run -check with a long window and with a short one, and check that it finds
//    what expires.
// 5. Add an aws credential, remove gl, and check that a second remove of gl fails.
// 6. Change the password to pw2 with -passwd, which asks for the old one.  Check
//    that pw1 then fails to open the store and pw2 opens it.
// 7. Dump what the files hold, and dump it as json.  Check that the json form has
//    one array per table, and that credd refuses -dump -format:text.
// 8. List the store's files, and check that the removed row is gone from them.
void atf_comp::comptest_credd_Store() {
    CreddSetup();
    CreddSh("CREDD_PASSWORD=pw1 $bindir/credd -add:x -kind:nosuch -src:@$tempdir/tok 2>&1 | grep -o \"credd.badkind  kind:[^ ]*\"; exit $${PIPESTATUS[0]}",1);
    CreddSh("find $HOMEDIR/.ssh -type f",0);
    CreddRun("pw1","-add:gl -kind:gitlab -server:https://gitlab.example.com -account:me -perm:api,read_api -expires:2026-12-31 -src:@$tempdir/tok",0);
    // the default listing is a table; ssim shows the row as the store holds it with the
    // permissions under it, json the cred rows as one array
    CreddRun("pw1","-list",0);
    CreddRun("pw1","-list -format:ssim",0);
    CreddSh("$bindir/credd -list -format:json | grep -o '\"[a-z_]*\":' | sort | uniq -c | sed 's/^ *//'",0);
    CreddRun("pw1","-add:gh -kind:github -perm:repo,bogus -src:@$tempdir/tok",1);
    CreddRun("pw1","-add:gl -kind:gitlab -src:@$tempdir/tok",1);
    // the refusal lists the kinds the tree defines, so only the refusal is kept
    CreddSh("CREDD_PASSWORD=pw1 $bindir/credd -add:nokind -src:@$tempdir/tok 2>&1 | grep -o \"credd.badkind  kind:[^ ]*\"; exit $${PIPESTATUS[0]}",1);
    CreddRun("pw1","-add:cmdline -kind:github -src:glpat-cmdline",1);
    CreddRun("pw1","-show:gl",1);
    CreddRun("pw1","-check -window:30000",0);
    CreddRun("pw1","-check -window:1",0);
    CreddRun("pw1","-add:aws -kind:aws -account:keeper -comment:\"three values as one tuple\" -src:@$tempdir/tok",0);
    CreddRun("pw1","-remove:gl",0);
    CreddRun("pw1","-remove:gl",1);
    CreddRun("pw1","-list",0);
    atf_comp::UnsetEnv(algo_lib::dev_envvar_CREDD_PASSWORD);
    atf_comp::FProc &passwd = atf_comp::ProcStart("$bindir/credd -passwd");
    atf_comp::ProcWrite(passwd, "pw1");
    atf_comp::ProcWrite(passwd, "pw2");
    atf_comp::ProcWrite(passwd, "pw2");
    atf_comp::ProcWriteEof(passwd);
    atf_comp::ProcWait(passwd, 0);
    CreddRun("pw1","-add:late -kind:github -src:@$tempdir/tok",1);
    CreddRun("pw2","-add:late -kind:github -src:@$tempdir/tok",0);
    CreddRun("pw2","-dump",0);
    CreddSh("$bindir/credd -dump -format:json | grep -o '\"[a-z_]*\":' | sort | uniq -c | sed 's/^ *//'",0);
    CreddRun("pw2","-dump -format:text",1);
    CreddSh("ls $STORE/creddb && cat $STORE/creddb/credperm.ssim",0);
}

// -----------------------------------------------------------------------------
// Wait until the credd daemon of the scenario's home, $HOMEDIR, answers -status,
// which it does once its socket is bound.  A daemon that never answers within 200
// tries fails the test with what the last -status printed.
void atf_comp::WaitCredd() {
    bool up = false;
    tempstr last;
    for (int i = 0; i < 200 && !up; i++) {
        last = atf_comp::SysEval(CreddVal("$bindir/credd -status 2>&1"),FailokQ(true));
        up = FindStr(last, "lib_cred.Status") != -1;
        if (!up) {
            usleep(20000);
        }
    }
    // Probe a daemon that never answers once by hand: that tells a socket nothing listens on from a
    // connection the daemon closes unanswered, and its state shows whether it spins or waits.
    tempstr probe;
    if (!up) {
        StringToFile("use IO::Socket::UNIX;\n"
                     "my $s = IO::Socket::UNIX->new(Peer => shift) or die \"connect: $!\\n\";\n"
                     "print $s \"lib_cred.StatusReq  client:probe\\n\";\n"
                     "my $r = <$s>;\n"
                     "print defined $r ? \"reply: $r\" : \"noreply: $!\\n\";\n", CreddVal("$tempdir/probe.pl"));
        probe = atf_comp::SysEval(CreddVal("perl $tempdir/probe.pl $STORE/credd.sock 2>&1; ls -la $STORE 2>&1;"
                                           " ps -axo pid,stat,time,command 2>&1 | grep '[c]redd -'; lsof -a -c credd 2>&1 | head -40"),FailokQ(true));
    }
    vrfy(up, tempstr() << "atf_comp: credd never answered on its socket" << Keyval("status", Trimmed(last))
         << Keyval("probe", Trimmed(probe)));
}

// -----------------------------------------------------------------------------
// Run the credd daemon, and check that it serves tokens, survives a bad peer and a bad
// reload, feeds its agent and follows links:
// 1. Add token gl, and start credd -daemon in the foreground with the password in its environment.
// 2. Show gl; check the daemon opens it.  Show nope; check it refuses the unknown token.
// 3. Send a request from a peer that closes before it reads the reply; check the daemon goes on answering.
// 4. Put a row of an unknown kind in the store and ask for a reload; check the daemon refuses
//    it and goes on serving gl.
// 5. Make key k1 with -keygen, and add key k2 from a file.  Check both reach the agent at the
//    reload the command line sends.  Remove k1; check it leaves the agent.
// 6. Link gli-mr to gl.  Check credd refuses a link to gli-mr and to an absent target, that
//    gli-mr answers with gl's secret, and that credd refuses to remove gl while a link points at it.
// 7. Check that credd refuses to renew key k2 from the token file.  Renew gli-mr from stdin; check gl shows the renewed secret.
// 8. Remove gli-mr and gl, and run -stop.  Check the daemon exits 0 and both sockets are gone.
// -stop ends the daemon and the agent with it.
void atf_comp::comptest_credd_Daemon() {
    CreddSetup();
    atf_comp::SetVar("AGENT",CreddVal("$HOMEDIR/.ssh/ssh_auth_sock"));
    CreddRun("pw","-add:gl -kind:gitlab -server:https://gitlab.example.com -account:me -perm:api -src:@$tempdir/tok",0);
    CreddQuiet("ssh-keygen -q -t ed25519 -N '' -C imported -f $tempdir/imp");
    atf_comp::SetEnv(algo_lib::dev_envvar_CREDD_PASSWORD,"pw");
    atf_comp::FProc &daemon = atf_comp::ProcStart("$bindir/credd -daemon");
    atf_comp::WaitCredd();
    CreddRun("","-status",0);
    CreddRun("","-show:gl",0);
    CreddRun("","-show:nope",1);
    // a peer that sends its request and closes before reading the reply: the daemon's
    // write fails, and the daemon goes on answering
    StringToFile("use IO::Socket::UNIX;\n"
                 "my $sock = IO::Socket::UNIX->new(Peer => shift) or die;\n"
                 "print $sock \"lib_cred.ShowReq  name:gl\\n\";\n"
                 "close $sock;\n"
                 "print \"peer left before the reply\\n\";\n", CreddVal("$tempdir/peer.pl"));
    CreddSh("perl $tempdir/peer.pl $STORE/credd.sock",0);
    CreddRun("","-status",0);
    // a row of a kind the daemon does not know reaches the store: the reload fails,
    // and the daemon goes on serving every credential it held
    CreddSh("cp $STORE/creddb/cred.ssim $tempdir/cred.ssim && sed -i '1i creddb.cred  cred:bad  kind:nosuchkind' $STORE/creddb/cred.ssim",0);
    // the command line reads the store itself, so the daemon is asked directly
    StringToFile("use IO::Socket::UNIX;\n"
                 "my $sock = IO::Socket::UNIX->new(Peer => shift) or die;\n"
                 "print $sock shift, \"\\n\";\n"
                 "my $reply = <$sock>;\n"
                 "print $reply =~ /^lib_cred.Error/ ? \"refused\\n\" : $reply;\n", CreddVal("$tempdir/ask.pl"));
    CreddSh("perl $tempdir/ask.pl $STORE/credd.sock 'lib_cred.ReloadReq  client:test'",0);
    CreddSh("perl $tempdir/ask.pl $STORE/credd.sock 'lib_cred.ShowReq  name:gl'",0);
    CreddSh("cp $tempdir/cred.ssim $STORE/creddb/cred.ssim",0);
    atf_comp::SetEnv(algo_lib::dev_envvar_CREDD_PASSWORD,"pw");
    CreddSh("$bindir/credd -keygen:k1 -comment:'made here' | cut -d' ' -f1,3-",0);
    CreddRun("pw","-add:k2 -kind:sshkey -src:@$tempdir/imp -comment:'brought in'",0);
    CreddRun("","-status",0);
    CreddSh("SSH_AUTH_SOCK=$AGENT ssh-add -L | cut -d' ' -f1,3- | sort",0);
    CreddRun("pw","-remove:k1",0);
    CreddSh("SSH_AUTH_SOCK=$AGENT ssh-add -L | cut -d' ' -f1,3-",0);
    CreddRun("pw","-add:gli-mr -linkto:gl -comment:'what the review bot asks for'",0);
    CreddRun("pw","-add:chain -linkto:gli-mr",1);
    CreddRun("pw","-add:nowhere -linkto:absent",1);
    CreddRun("","-show:gli-mr",0);
    CreddRun("pw","-remove:gl",1);
    CreddRun("pw","-list",0);
    CreddRun("pw","-renew:k2 -src:@$tempdir/tok",1);
    atf_comp::SetEnv(algo_lib::dev_envvar_CREDD_PASSWORD,"pw");
    atf_comp::FProc &renew = atf_comp::ProcStart("$bindir/credd -renew:gli-mr -expires:2027-01-31");
    atf_comp::ProcWrite(renew, "glpat-renewed");
    atf_comp::ProcWriteEof(renew);
    atf_comp::ProcWait(renew, 0);
    CreddRun("","-show:gl",0);
    CreddRun("pw","-remove:gli-mr",0);
    CreddRun("pw","-remove:gl",0);
    CreddRun("","-stop",0);
    atf_comp::ProcWait(daemon,0);
    CreddSh("test -e $AGENT || echo agent socket gone; test -e $STORE/credd.sock || echo daemon socket gone",0);
}

// Race credd -start and credd -daemon on one store, and check that one daemon wins
// and every other credd stands down without touching its sockets:
// 1. Add credential gl, which creates the store.
// 2. Hold the store's lock and run credd -start under it.  Check that it prints
//    credd.starting, exits 0, and that no daemon answers.
// 3. Run three credd -start at once.  Check that one prints the daemon's status and
//    that the other two stand down, as credd.starting or credd.running.
// 4. Run credd -daemon.  Check that it prints credd.starting and exits 1, and that
//    the daemon still answers with gl.
// 5. Run -stop.  Check that the store's lock is free and that both sockets are gone.
// lock.pl takes the store's lock as a daemon does, says whether it took it, and
// runs its command while it holds the lock.
void atf_comp::comptest_credd_Race() {
    CreddSetup();
    StringToFile("use Fcntl ':flock';\n"
                 "$| = 1;\n"
                 "open(my $dir, '<', shift) or die;\n"
                 "print flock($dir, LOCK_EX | LOCK_NB) ? \"store free\\n\" : \"store held\\n\";\n"
                 "exit(@ARGV ? system(@ARGV) >> 8 : 0);\n", CreddVal("$tempdir/lock.pl"));
    CreddRun("pw","-add:gl -kind:gitlab -server:https://gitlab.example.com -account:me -perm:api -src:@$tempdir/tok",0);
    CreddSh("perl $tempdir/lock.pl $STORE $bindir/credd -start",0);
    CreddRun("","-status",0);
    atf_comp::SetEnv(algo_lib::dev_envvar_CREDD_PASSWORD,"pw");
    CreddSh("(for i in 1 2 3; do $bindir/credd -start & done; wait)"
            " | cut -d' ' -f1 | sed s/credd.running/credd.starting/ | sort",0);
    CreddRun("pw","-daemon",1);
    CreddRun("","-show:gl",0);
    CreddRun("","-stop",0);
    CreddSh("perl $tempdir/lock.pl $STORE; test -e $HOMEDIR/.ssh/ssh_auth_sock || echo agent socket gone;"
            " test -e $STORE/credd.sock || echo daemon socket gone",0);
}

// Run the daemon that a service host runs, with -nostore, and check that it serves
// what -seed sends over its socket and writes no table that holds a secret:
// 1. Start credd -nostore -daemon with no password anywhere, and check its status and
//    that it runs no agent.
// 2. Seed key ci, and check that the agent socket appears and the key reaches the agent.
// 3. Seed ci again from another key, and check that the agent holds the new key
//    alone.
// 4. Seed a file that holds no key, and check that the seed exits 1 and that the
//    agent still holds what it held.
// 5. Seed ci under another kind, seed an empty file, and seed an unknown kind.
//    Check that each seed exits 1.
// 6. Run -add, and check that credd refuses it outright.
// 7. Seed an openai credential of two lines from a pipe with -src:-, and check that
//    -show answers with both lines.
// 8. Check that the store holds no cred.ssim with content (no secret on disk).
// 9. Stop the daemon, and check that it exits 0 and that both its sockets are gone.
// 10. Start the daemon again, seed ci so it starts an agent, and kill it with SIGKILL,
//    which gives it no chance to stop its agent.  Check that the agent exits on its own.
// A -nostore daemon reads and writes no store and serves only credentials that
// arrive over its socket.  A refusal is a reply, so the exit code is what a caller
// reads, and every refused seed exits 1, or a job would believe it had an identity.
// Honoring -add would write the store that -nostore exists to avoid.
void atf_comp::comptest_credd_Nostore() {
    CreddSetup();
    atf_comp::SetVar("AGENT",CreddVal("$HOMEDIR/.ssh/ssh_auth_sock"));
    CreddQuiet("ssh-keygen -q -t ed25519 -N '' -C seeded -f $tempdir/seed");
    CreddQuiet("ssh-keygen -q -t ed25519 -N '' -C second -f $tempdir/seed2");
    atf_comp::UnsetEnv(algo_lib::dev_envvar_CREDD_PASSWORD);
    atf_comp::FProc &daemon = atf_comp::ProcStart("$bindir/credd -nostore -daemon");
    atf_comp::WaitCredd();
    CreddRun("","-nostore -status",0);
    atf_comp::Check("agent", algo::FileObjectExistsQ(CreddVal("$AGENT")) ? "socket" : "none");
    CreddRun("","-nostore -seed:ci -kind:sshkey -src:@$tempdir/seed",0);
    atf_comp::Check("agent", algo::FileObjectExistsQ(CreddVal("$AGENT")) ? "socket" : "none");
    CreddSh("SSH_AUTH_SOCK=$AGENT ssh-add -L | cut -d' ' -f1,3- | sort",0);
    // a second seed of the same name replaces the secret, so a step that retries costs
    // nothing; the agent then holds the new key alone
    CreddRun("","-nostore -seed:ci -kind:sshkey -src:@$tempdir/seed2",0);
    CreddSh("SSH_AUTH_SOCK=$AGENT ssh-add -L | cut -d' ' -f1,3- | sort",0);
    // ssh-agent judges the key, and this daemon stores any file as a key, so a seed the agent
    // refuses must come back as a refusal, or a job would report an identity that fails to sign.
    CreddQuiet("echo not a key at all > $tempdir/notakey");
    CreddRun("","-nostore -seed:bogus -kind:sshkey -src:@$tempdir/notakey",1);
    CreddSh("SSH_AUTH_SOCK=$AGENT ssh-add -L | cut -d' ' -f1,3- | sort",0);
    CreddRun("","-nostore -seed:ci -kind:gitlab -src:@$tempdir/tok",1);
    CreddRun("","-nostore -seed:empty -kind:sshkey -src:@/dev/null",1);
    // the refusal lists the kinds the tree defines, so only the refusal is kept
    CreddSh("$bindir/credd -nostore -seed:ci -kind:nosuch -src:@$tempdir/seed 2>&1 | grep -o \"credd.badkind  kind:[^ ]*\"; exit $${PIPESTATUS[0]}",1);
    CreddRun("pw","-nostore -add:gl -kind:gitlab -src:@$tempdir/tok",1);
    // an openai credential is a shell fragment of several lines, and -src:- reads every
    // line of it from a pipe, so -show answers with both
    CreddSh("printf 'OPENAI_ORG=org-atfcomp\\nOPENAI_TOKEN=sk-atfcomp\\n' | $bindir/credd -nostore -seed:frag -kind:openai -src:-",0);
    CreddRun("","-nostore -show:frag",0);
    CreddRun("","-nostore -status",0);
    // No table was written, so the seeded key existed in one process alone.  Check the file,
    // because any plain credd invocation creates an empty creddb directory.
    CreddSh("test -s $STORE/creddb/cred.ssim && echo secret written to disk || echo no secret on disk",0);
    CreddRun("","-nostore -stop",0);
    atf_comp::ProcWait(daemon,0);
    CreddSh("test -e $AGENT || echo agent socket gone; test -e $STORE/credd.sock || echo daemon socket gone",0);
    // the agent polls its command every 10 seconds, and the command ends with the daemon;
    // ssh-add -l exits 2 once no agent answers on the socket, which a dead agent may leave
    atf_comp::FProc &killed = atf_comp::ProcStart("$bindir/credd -nostore -daemon");
    atf_comp::WaitCredd();
    CreddRun("","-nostore -seed:ci -kind:sshkey -src:@$tempdir/seed",0);
    atf_comp::Check("agent", algo::FileObjectExistsQ(CreddVal("$AGENT")) ? "socket" : "none");
    atf_comp::ProcKill(killed, SIGKILL);
    atf_comp::ProcWait(killed, -1);
    CreddSh("for i in $$(seq 40); do SSH_AUTH_SOCK=$AGENT ssh-add -l >/dev/null 2>&1; test $$? = 2 && break; sleep 0.5; done;"
            " SSH_AUTH_SOCK=$AGENT ssh-add -l >/dev/null 2>&1; test $$? = 2 && echo agent gone || echo agent outlived its daemon",0);
}

// Walk a home with the guided path -add:%, add single files with -add:<file>, and check
// what credd offers, takes and refuses:
// 1. Write a home with gli.ssim (two token records, a record naming no server, an unparsed
//    line), an aws *.token file, a binary *.token file, a plain key and a passphrase-protected key.
// 2. Add the plain key's public half with no password; check credd refuses it and writes no store.
// 3. Walk the home.  Take one gli record, the aws token and the plain key; decline the other
//    record.  Check that the locked key fails on a wrong passphrase, and that the walk passes
//    over the binary file and, with a line, the record naming no server.
// 4. Walk again; check the walk skips what the store holds and takes the locked key with the right passphrase.
// 5. Write a token file, a key file and a suffixless token file.  Add each with -add:<file>; check credd offers it.
// 6. Check that credd refuses an empty file, an option meant for -add:<name>, and a public key.
// 7. Walk a third time.  Check the walk adds the declined record and drops its token from
//    gli.ssim, while the record bound in step 3 keeps its own.
// 8. Add a file opening with the github prefix; check credd offers it as a github token.
// 9. List the store, and print gli.ssim and the directory.  Check gli.ssim gains a binding
//    line and keeps its token, in the form an older gli reads.
void atf_comp::comptest_credd_Import() {
    CreddSetup();
    tempstr gli;
    gli << "lib_gli.Server  remoteurl:ssh://git@gitlab.example.com/x/y.git  serverurl:https://gitlab.example.com  username:me  token:glpat-one  project_path:x/y" << eol;
    gli << "lib_gli.Server  remoteurl:ssh://git@gitlab.example.com/x/y.git  serverurl:https://gitlab.example.com  username:bot  token:glpat-two  project_path:x/y  checkout:/home/me/bot" << eol;
    gli << "lib_gli.Server  remoteurl:ssh://git@nowhere.example.com/x/y.git  serverurl:''  username:me  token:glpat-three  project_path:x/y" << eol;
    gli << "some unparsed line" << eol;
    algo::StringToFile(gli, CreddVal("$HOMEDIR/.ssh/gli.ssim"));
    algo::StringToFile("export AWS_ACCESS_KEY_ID=AKIA\nexport AWS_SECRET_ACCESS_KEY=abc\n", CreddVal("$HOMEDIR/.ssh/me.token"));
    CreddQuiet("ssh-keygen -q -t ed25519 -N '' -C plainkey -f $HOMEDIR/.ssh/id_plain");
    CreddQuiet("ssh-keygen -q -t ed25519 -N kp -C lockedkey -f $HOMEDIR/.ssh/id_locked");
    CreddQuiet("echo known > $HOMEDIR/.ssh/known_hosts");
    algo::StringToFile(strptr("\0\1\2", 3), CreddVal("$HOMEDIR/.ssh/bin.token"));
    // Refuse before asking the master password: with no password in the environment and stdin
    // closed, a prompt would fail the run differently.  Check that the store does not exist.
    CreddRun("","-add:$HOMEDIR/.ssh/id_plain.pub",1);
    CreddSh("test -e $STORE/creddb/master.ssim || echo no store written",0);
    atf_comp::SetEnv(algo_lib::dev_envvar_CREDD_PASSWORD,"pw");
    atf_comp::FProc &walk = atf_comp::ProcStart("$bindir/credd -add:%");
    atf_comp::ProcWrite(walk, "y");
    atf_comp::ProcWrite(walk, "n");
    atf_comp::ProcWrite(walk, "y");
    atf_comp::ProcWrite(walk, "n");
    atf_comp::ProcWrite(walk, "y");
    atf_comp::ProcWrite(walk, "");
    atf_comp::ProcWrite(walk, "y");
    atf_comp::ProcWrite(walk, "wrong");
    atf_comp::ProcWrite(walk, "y");
    atf_comp::ProcWrite(walk, "");
    atf_comp::ProcWrite(walk, "2027-06-30");
    atf_comp::ProcWriteEof(walk);
    atf_comp::ProcWait(walk, 0);
    atf_comp::FProc &again = atf_comp::ProcStart("$bindir/credd -add:%");
    atf_comp::ProcWrite(again, "n");
    atf_comp::ProcWrite(again, "y");
    atf_comp::ProcWrite(again, "kp");
    atf_comp::ProcWrite(again, "from the locked file");
    atf_comp::ProcWrite(again, "");
    atf_comp::ProcWriteEof(again);
    atf_comp::ProcWait(again, 0);
    algo::StringToFile("glpat-work\n", CreddVal("$HOMEDIR/.ssh/work.token"));
    CreddQuiet("ssh-keygen -q -t ed25519 -N '' -C workkey -f $HOMEDIR/.ssh/id_work");
    algo::StringToFile("", CreddVal("$HOMEDIR/.ssh/empty.token"));
    algo::StringToFile("export AWS_PROFILE=prod\n", CreddVal("$HOMEDIR/.ssh/aws_prod"));
    atf_comp::FProc &token = atf_comp::ProcStart("$bindir/credd -add:$HOMEDIR/.ssh/work.token");
    atf_comp::ProcWrite(token, "y");
    atf_comp::ProcWrite(token, "");
    atf_comp::ProcWriteEof(token);
    atf_comp::ProcWait(token, 0);
    atf_comp::FProc &key = atf_comp::ProcStart("$bindir/credd -add:$HOMEDIR/.ssh/id_work");
    atf_comp::ProcWrite(key, "y");
    atf_comp::ProcWrite(key, "");
    atf_comp::ProcWrite(key, "");
    atf_comp::ProcWriteEof(key);
    atf_comp::ProcWait(key, 0);
    atf_comp::FProc &nodot = atf_comp::ProcStart("$bindir/credd -add:$HOMEDIR/.ssh/aws_prod");
    atf_comp::ProcWrite(nodot, "y");
    atf_comp::ProcWrite(nodot, "");
    atf_comp::ProcWriteEof(nodot);
    atf_comp::ProcWait(nodot, 0);
    CreddRun("pw","-add:$HOMEDIR/.ssh/empty.token",1);
    CreddRun("pw","-add:$HOMEDIR/.ssh/work.token -expires:2027-01-01",1);
    CreddRun("pw","-add:$HOMEDIR/.ssh/id_work.pub",1);
    // the bot record is added on a third walk and its token dropped from the file; the
    // me record, bound on the first walk, keeps its token
    atf_comp::FProc &drop = atf_comp::ProcStart("$bindir/credd -add:%");
    atf_comp::ProcWrite(drop, "y");
    atf_comp::ProcWrite(drop, "y");
    atf_comp::ProcWrite(drop, "y");
    atf_comp::ProcWriteEof(drop);
    atf_comp::ProcWait(drop, 0);
    // a file opening with the github prefix is offered as a github token
    algo::StringToFile("ghp_fake_test_token\n", CreddVal("$HOMEDIR/.ssh/ghdev.token"));
    atf_comp::FProc &ghtok = atf_comp::ProcStart("$bindir/credd -add:$HOMEDIR/.ssh/ghdev.token");
    atf_comp::ProcWrite(ghtok, "y");
    atf_comp::ProcWrite(ghtok, "");
    atf_comp::ProcWriteEof(ghtok);
    atf_comp::ProcWait(ghtok, 0);
    CreddRun("pw","-list",0);
    CreddSh("cat $HOMEDIR/.ssh/gli.ssim",0);
    CreddSh("ls $HOMEDIR/.ssh",0);
}

// -----------------------------------------------------------------------------
// Mint credentials that the tree declares, with no server to mint them at, and
// check what -mint prints, takes and refuses:
// 1. Write a tree under $tempdir/data that declares four credentials: bot, a group
//    token acting as developer with two scopes; pat, a personal token; norole, a
//    group token with no role; and acct, a group token that the test gives no
//    group.
// 2. Mint bot and pat.  Check that -mint prints the steps a person follows, with
//    the name, role and scopes filled in, and takes the token per -src.
// 3. Mint bot again, then ghost, norole and acct.  Check that credd refuses a name
//    already taken, a name the tree does not declare, a group token with no role,
//    and one with no group.
// 4. List the store, and renew bot.  Check that -renew names the role the tree
//    gives bot.
// The store holds no gitlab token to ask with, so -mint prints the steps.
void atf_comp::comptest_credd_Mint() {
    CreddSetup();
    CreddQuiet("mkdir -p $tempdir/data/dev");
    tempstr cred;
    cred << "dev.cred  cred:acct  kind:gitlab_group  envvar:GITLAB_API_TOKEN  comment:''" << eol;
    cred << "dev.cred  cred:bot  kind:gitlab_group  envvar:GITLAB_API_TOKEN  comment:'the review bot'" << eol;
    cred << "dev.cred  cred:norole  kind:gitlab_group  envvar:GITLAB_API_TOKEN  comment:''" << eol;
    cred << "dev.cred  cred:pat  kind:gitlab  envvar:GITLAB_API_TOKEN  comment:'a person reading the api'" << eol;
    algo::StringToFile(cred, CreddVal("$tempdir/data/dev/cred.ssim"));
    tempstr credrole;
    credrole << "dev.credrole  cred:acct  role:gitlab_group/reporter  comment:''" << eol;
    credrole << "dev.credrole  cred:bot  role:gitlab_group/developer  comment:''" << eol;
    algo::StringToFile(credrole, CreddVal("$tempdir/data/dev/credrole.ssim"));
    tempstr credperm;
    credperm << "dev.credperm  credperm:acct/read_api  comment:''" << eol;
    credperm << "dev.credperm  credperm:bot/api  comment:''" << eol;
    credperm << "dev.credperm  credperm:bot/read_repository  comment:''" << eol;
    credperm << "dev.credperm  credperm:pat/read_api  comment:''" << eol;
    algo::StringToFile(credperm, CreddVal("$tempdir/data/dev/credperm.ssim"));
    CreddRun("pw1","-mint:bot -in:$tempdir/data -server:https://gitlab.example.com -account:algornd -src:@$tempdir/tok",0);
    CreddRun("pw1","-mint:pat -in:$tempdir/data -server:https://gitlab.example.com -src:@$tempdir/tok",0);
    CreddRun("pw1","-mint:bot -in:$tempdir/data -server:https://gitlab.example.com -account:algornd -src:@$tempdir/tok",1);
    CreddRun("pw1","-mint:ghost -in:$tempdir/data -src:@$tempdir/tok",1);
    CreddRun("pw1","-mint:norole -in:$tempdir/data -server:https://gitlab.example.com -account:algornd -src:@$tempdir/tok",1);
    CreddRun("pw1","-mint:acct -in:$tempdir/data -server:https://gitlab.example.com -src:@$tempdir/tok",1);
    CreddRun("pw1","-list -format:ssim",0);
    CreddRun("pw1","-renew:bot -in:$tempdir/data -src:@$tempdir/tok",0);
}
