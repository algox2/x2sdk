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
// Source: cpp/atf_comp/x2_lang.cpp -- Build each language's client of the SDK and run its chat example
//
// The comptests of the SDK's clients in Go, Rust, TypeScript, Java and Python.  Each
// client builds with its own toolchain, and each chat example talks to an x2sup -temp.
// The x2sdk package carries this file, so the SDK image runs the tests CI runs here.

#include "include/algo.h"
#include "include/atf_comp.h"

// -----------------------------------------------------------------------------

// Install the tree's TypeScript packages with abt_ts when ts/x2cli has none, out of the
// log.  A tree unpacked from an SDK tarball has none.
static void TsInstall() {
    if (!algo::DirectoryQ("ts/x2cli/node_modules")) {
        atf_comp::EvalUnlogged("$bindir/abt_ts -install");
    }
}

// -----------------------------------------------------------------------------

// True when the X2 server can run here: this tree defines x2sup, so a missing binary
// fails the test, or the bindir holds the server, as the SDK image's does.  A clone of
// the SDK tree skips the chat examples.
static bool ServerQ() {
    return atf_comp::ind_target_Find("x2sup") || algo::FileQ(atf_comp::Subst("$bindir/x2sup"));
}

// -----------------------------------------------------------------------------

// Run a language's chat example as two members of the room /public/chat, one after the
// other, and fail the test unless each prints the room as it stood when its input
// ended.  CHAT is the command that starts the example; it takes --gw and --name.
// Alice creates the room, sends two messages and prints them.  Bob joins, sends one,
// and prints her two and his own.  Then 100000 filler lines go in, and alice returns
// and says hi again, a line the history already holds at its start.  A program that
// takes that old line for its own new one exits while still printing the filler.  A
// correct one prints the whole room through her new line.
static void ChatCheck(algo::strptr chat) {
    tempstr alice = atf_comp::EvalUnlogged(tempstr() << "printf 'hi\\nhow are you?\\n' | " << chat << " --gw 127.0.0.1:$x2port --name alice");
    vrfy(alice == "alice: hi\nalice: how are you?\n", tempstr() << "x2.chat.alice" << Keyval("out", alice));
    tempstr bob = atf_comp::EvalUnlogged(tempstr() << "printf 'hello alice\\n' | " << chat << " --gw 127.0.0.1:$x2port --name bob");
    vrfy(bob == "alice: hi\nalice: how are you?\nbob: hello alice\n", tempstr() << "x2.chat.bob" << Keyval("out", bob));
    atf_comp::EvalUnlogged("seq 1 100000 | sed 's/^/filler: /' | $bindir/x2write -gw::$x2port -stream:/public/chat");
    tempstr again = atf_comp::EvalUnlogged(tempstr() << "printf 'hi\\n' | " << chat << " --gw 127.0.0.1:$x2port --name alice");
    bool whole = StartsWithQ(again, "alice: hi\nalice: how are you?\nbob: hello alice\nfiller: 1\n");
    whole = whole && EndsWithQ(again, "\nfiller: 100000\nalice: hi\n");
    vrfy(whole, tempstr() << "x2.chat.again" << Keyval("nbyte", ch_N(again)) << Keyval("tail", algo::ch_LastN(again, 80)));
}

// -----------------------------------------------------------------------------

// Build, vet and test every package of the Go client, and skip where the host has no Go
// toolchain:
// 1. Build every package under go/.
// 2. Run go vet over them.
// 3. Run their tests.
// A failed step fails the test with the step's output.
void atf_comp::comptest_x2_GoBuild() {
    tempstr go = atf_comp::GetNativeTool("GO", "go");
    if (ch_N(go)) {
        atf_comp::EvalUnlogged(tempstr() << go << " build -C go ./...");
        atf_comp::EvalUnlogged(tempstr() << go << " vet -C go ./...");
        atf_comp::EvalUnlogged(tempstr() << go << " test -C go ./...");
    } else {
        prlog("atf_comp.skip  comptest:x2.GoBuild  comment:\"no Go toolchain (GO or PATH); the Go client was not built\"");
    }
}

// -----------------------------------------------------------------------------

// The Go chat example (go/examples/chat), as x2.RsChat checks the Rust one.
void atf_comp::comptest_x2_GoChat() {
    if (ServerQ()) {
        atf_comp::FProc &x2 = atf_comp::ProcStart("$bindir/x2sup -i -initdir:$tempdir -bindir:$bindir -temp");
        atf_comp::WaitReadyForTest(x2);
        tempstr go = atf_comp::GetNativeTool("GO", "go");
        if (ch_N(go)) {
            atf_comp::EvalUnlogged(tempstr() << go << " build -C go -o ../$tempdir/chat ./examples/chat");
            ChatCheck("$tempdir/chat");
        } else {
            prlog("atf_comp.skip  comptest:x2.GoChat  comment:\"no Go toolchain (GO or PATH); the chat example did not run\"");
        }
    } else {
        atf_comp::SkipTest("no x2sup in this tree or in $bindir; the SDK image runs the chat examples");
    }
}

// -----------------------------------------------------------------------------

// Build every target of the Rust workspace, its tests and examples included, and skip
// where the host has no cargo.  A failed build fails the test with cargo's output.
void atf_comp::comptest_x2_RsBuild() {
    tempstr cargo = atf_comp::GetNativeTool("CARGO", "cargo");
    if (ch_N(cargo)) {
        atf_comp::EvalUnlogged(tempstr() << cargo << " build -q --manifest-path rs/Cargo.toml --target-dir build/cargo --workspace --all-targets");
    } else {
        prlog("atf_comp.skip  comptest:x2.RsBuild  comment:\"no cargo (CARGO or PATH); the Rust client was not built\"");
    }
}

// -----------------------------------------------------------------------------

// The Rust chat example (rs/x2/examples/chat.rs): a member who joins late reads the
// room's history, and every member sees its own messages come back.
void atf_comp::comptest_x2_RsChat() {
    if (ServerQ()) {
        atf_comp::FProc &x2 = atf_comp::ProcStart("$bindir/x2sup -i -initdir:$tempdir -bindir:$bindir -temp");
        atf_comp::WaitReadyForTest(x2);
        tempstr cargo = atf_comp::GetNativeTool("CARGO", "cargo");
        if (ch_N(cargo)) {
            atf_comp::EvalUnlogged(tempstr() << cargo << " build -q --manifest-path rs/Cargo.toml --target-dir build/cargo --example chat");
            ChatCheck("build/cargo/debug/examples/chat");
        } else {
            prlog("atf_comp.skip  comptest:x2.RsChat  comment:\"no cargo (CARGO or PATH); the chat example did not run\"");
        }
    } else {
        atf_comp::SkipTest("no x2sup in this tree or in $bindir; the SDK image runs the chat examples");
    }
}

// -----------------------------------------------------------------------------

// Typecheck the TypeScript client and run its unit tests:
// 1. Install the tree's TypeScript packages when ts/x2cli has none.
// 2. Typecheck ts/x2cli with tsc.
// 3. Run its vitest suites.
// A failed step fails the test with the step's output.
void atf_comp::comptest_x2_TsBuild() {
    TsInstall();
    atf_comp::EvalUnlogged("ts/x2cli/node_modules/.bin/tsc --noEmit -p ts/x2cli");
    atf_comp::EvalUnlogged("ts/x2cli/node_modules/.bin/vitest run --root ts/x2cli");
}

// -----------------------------------------------------------------------------

// The TypeScript chat example (ts/x2cli/examples/chat.ts), as x2.RsChat checks the Rust
// one.
void atf_comp::comptest_x2_TsChat() {
    if (ServerQ()) {
        atf_comp::FProc &x2 = atf_comp::ProcStart("$bindir/x2sup -i -initdir:$tempdir -bindir:$bindir -temp");
        atf_comp::WaitReadyForTest(x2);
        TsInstall();
        ChatCheck("ts/x2cli/node_modules/.bin/tsx ts/x2cli/examples/chat.ts");
    } else {
        atf_comp::SkipTest("no x2sup in this tree or in $bindir; the SDK image runs the chat examples");
    }
}

// -----------------------------------------------------------------------------

// The Java chat example (java/examples/Chat.java), as x2.RsChat checks the Rust one.  It
// compiles with java/build, and skips where the host has no Java compiler, which
// java/build -check reports.
void atf_comp::comptest_x2_JavaChat() {
    if (ServerQ()) {
        atf_comp::FProc &x2 = atf_comp::ProcStart("$bindir/x2sup -i -initdir:$tempdir -bindir:$bindir -temp");
        atf_comp::WaitReadyForTest(x2);
        if (algo::SysCmd("java/build -check >/dev/null 2>&1", FailokQ(true)) == 0) {
            atf_comp::EvalUnlogged("java/build $tempdir/java java/examples");
            ChatCheck("java -cp $tempdir/java Chat");
        } else {
            prlog("atf_comp.skip  comptest:x2.JavaChat  comment:\"no Java compiler (java/build -check); the chat example did not run\"");
        }
    } else {
        atf_comp::SkipTest("no x2sup in this tree or in $bindir; the SDK image runs the chat examples");
    }
}

// -----------------------------------------------------------------------------

// Install the Python client with pip, and import its modules from the install.  Skip
// where the host has no pip, or no setuptools 64 or later, which py/pyproject.toml
// requires; an older one installs an empty UNKNOWN distribution:
// 1. Copy py/ into the test's tempdir, without the build directories setuptools writes.
// 2. Install the copy into the tempdir with the host's setuptools.
// 3. Import x2, x2.x2cli, x2.aio and the generated codecs from that directory.
// A module the package leaves out fails the import, with Python's output.  A fresh copy
// keeps a stale build/ from shipping a module the package dropped.
void atf_comp::comptest_x2_PyBuild() {
    atf_comp::SetEnv("PYTHONDONTWRITEBYTECODE", "1");
    atf_comp::SetEnv("PYTHONPATH", "$tempdir/py");
    atf_comp::CopyDir("py", "$tempdir/pysrc");
    algo::RemDirRecurse(atf_comp::Subst("$tempdir/pysrc/build"), true);
    algo::RemDirRecurse(atf_comp::Subst("$tempdir/pysrc/x2.egg-info"), true);
    if (algo::SysCmd("python3 -c 'import pip, setuptools, sys; sys.exit(int(setuptools.__version__.split(\".\")[0]) < 64)' >/dev/null 2>&1", FailokQ(true)) == 0) {
        atf_comp::EvalUnlogged("python3 -m pip install -q --no-deps --no-build-isolation --target $tempdir/py $tempdir/pysrc");
        atf_comp::EvalUnlogged("python3 -c 'import x2, x2.x2cli, x2.aio, gen.x2_gen'");
    } else {
        prlog("atf_comp.skip  comptest:x2.PyBuild  comment:\"no pip, or no setuptools 64 or later; the Python client was not installed\"");
    }
}

// -----------------------------------------------------------------------------

// Chat in one room with two copies of the Python chat example, py/examples/chat.py,
// and check that each prints the room from position 0 and every line said after:
// 1. Create the room /public/chat, and write two lines to it with x2write.
// 2. Start ann's chat, and read its output until it prints the second line.
// 3. Give ann's chat one line, and read its output until the line comes back.
// 4. Run bob's chat with two lines on stdin.  Check that it prints the room through
//    ann's line, then its own two lines, and exits.
// 5. Read ann's output until it prints bob's second line, which it takes live.
// 6. Give ann's chat one more line and end its stdin.  Check that it prints that line
//    before it exits, although bob's lines put the line's position past the count of
//    lines ann wrote.
void atf_comp::comptest_x2_ChatPy() {
    if (ServerQ()) {
        atf_comp::SetEnv("PYTHONDONTWRITEBYTECODE", "1");
        atf_comp::FProc &x2 = atf_comp::ProcStart("$bindir/x2sup -i -initdir:$tempdir -bindir:$bindir -temp");
        atf_comp::WaitReadyForTest(x2);
        atf_comp::FProc &x2cli = atf_comp::ProcStart("$bindir/x2cli -gw::$x2port -r");
        atf_comp::ProcWrite(x2cli, "path /public/chat -create -ssim");
        atf_comp::ProcWriteEof(x2cli);
        atf_comp::ProcWait(x2cli);
        atf_comp::FProc &x2write = atf_comp::ProcStart("$bindir/x2write -gw::$x2port -stream:/public/chat");
        atf_comp::ProcWrite(x2write, "host: welcome to the room");
        atf_comp::ProcWrite(x2write, "host: say something");
        atf_comp::ProcWriteEof(x2write);
        atf_comp::ProcWait(x2write);
        atf_comp::FProc &ann = atf_comp::ProcStart("py/examples/chat.py -gw :$x2port -room /public/chat -name ann");
        atf_comp::ProcRead(ann, "host: say something");
        atf_comp::ProcWrite(ann, "hi, I am ann");
        atf_comp::ProcRead(ann, "ann: hi, I am ann");
        atf_comp::FProc &bob = atf_comp::ProcStart("py/examples/chat.py -gw :$x2port -room /public/chat -name bob");
        atf_comp::ProcWrite(bob, "hello ann");
        atf_comp::ProcWrite(bob, "how is the weather?");
        atf_comp::ProcWriteEof(bob);
        atf_comp::ProcWait(bob);
        atf_comp::ProcRead(ann, "bob: how is the weather?");
        atf_comp::ProcWrite(ann, "bye");
        atf_comp::ProcWriteEof(ann);
        atf_comp::ProcWait(ann);
    } else {
        atf_comp::SkipTest("no x2sup in this tree or in $bindir; the SDK image runs the chat examples");
    }
}

// -----------------------------------------------------------------------------

// Walk the terminal tour, bin/x2tour, with no key presses, once against an
// instance it did not start and once against one it starts itself, and check
// that it runs every command of SDK tutorials 1 and 2 both times:
// 1. Start an x2sup -temp, which the tour finds through X2INITDIR.
// 2. Run x2tour -batch.  Check that it skips the start command, prints the output
//    of every other command, skips the stop command, and exits 0.
// 3. Ask the instance its runlevel, and check that it still serves.
// 4. Stop the instance, and point X2INITDIR at an empty directory.
// 5. Run x2tour -batch.  Check that it runs the start command, prints the output
//    of every command, stops the instance at the last step, and exits 0.
void atf_comp::comptest_x2_Tour() {
    if (ServerQ()) {
        atf_comp::Part("running");
        atf_comp::FProc &x2 = atf_comp::ProcStart("$bindir/x2sup -i -initdir:$tempdir -bindir:$bindir -temp");
        atf_comp::WaitReadyForTest(x2);
        atf_comp::FProc &x2tour = atf_comp::ProcStart("bin/x2tour -batch");
        atf_comp::ProcWait(x2tour);
        atf_comp::FProc &x2cli = atf_comp::ProcStart("$bindir/x2cli -gw::$x2port");
        atf_comp::ProcWrite(x2cli, "runlevel");
        atf_comp::ProcWait(x2cli);
        atf_comp::Part("own");
        atf_comp::SetEnv("X2INITDIR", "$tempdir/own");
        atf_comp::FProc &x2tour_own = atf_comp::ProcStart("bin/x2tour -batch");
        atf_comp::ProcWait(x2tour_own);
    } else {
        atf_comp::SkipTest("no x2sup in this tree or in $bindir; the SDK image runs the tour");
    }
}
