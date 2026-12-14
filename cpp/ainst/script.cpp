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
// Source: cpp/ainst/script.cpp
//
// The generated bash: the preamble of shell verbs every package function writes
// against, the download step built from dev.extpkgsrc rows, each package's stage and
// post functions, and the scripts of -check and -prereq.  A package function
// (extpkg_<key>, one per file named after its row) composes text with AddStage and
// AddPost; the bash function it emits is inst_<key>.  The download step is the only
// network access in the script, and it checks every sha256.

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Shell-safe spelling of KEY, for use inside a generated identifier.  An installation key
// or artifact name may carry a character that bash rejects in a function or variable
// name, so one rule serves both.
static algo::tempstr GetSymbol(algo::strptr key) {
    algo::tempstr ret;
    frep_(i,key.n_elems) {
        char c = key[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        ret << (ok ? c : '_');
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Shell-safe spelling of INST's own key, which names its generated functions
// inst_<symbol>_stage, inst_<symbol>_post and inst_<symbol>.  The rpm driver names the
// first from another file.
algo::tempstr ainst::GetExtpkgSymbol(ainst::FExtpkg &extpkg) {
    return GetSymbol(extpkg.extpkg);
}

// -----------------------------------------------------------------------------

// The release PKG is pinned to, or 0 when nothing pins it.  The version lives in
// dev.extpkgver and not beside the package name, because dev.extpkg is compiled into
// this program, and a version bump would rewrite generated source and rebuild the tree
// for one row of data.
algo::strptr ainst::GetExtpkgVersion(ainst::FExtpkg &extpkg) {
    algo::strptr ret("0");
    if (extpkg.c_extpkgver && ch_N(extpkg.c_extpkgver->version)) {
        ret = extpkg.c_extpkgver->version;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Shell expression for the quoted local path of artifact NAME of INST.  The download
// step assigns the variable this names, so an install line reads bytes that already
// matched their sha256.  One variable serves every architecture, since the download step
// picks the row of the machine it runs on.  An artifact that the table lacks is fatal
// here, because an empty path in the script fails much later without naming the
// installation.
algo::tempstr ainst::GetExtpkgsrcVar(ainst::FExtpkg &extpkg, algo::strptr name) {
    (void)GetExtpkgsrc(extpkg,name);
    algo::tempstr ret;
    ret << "\"$art_" << GetSymbol(extpkg.extpkg) << "_" << GetSymbol(name) << "\"";
    return ret;
}

// -----------------------------------------------------------------------------

// Return the first row of artifact NAME of INST, and stop the run when INST has no
// artifact of that name.
ainst::FExtpkgsrc &ainst::GetExtpkgsrc(ainst::FExtpkg &extpkg, algo::strptr name) {
    ainst::FExtpkgsrc *extpkgsrc = NULL;
    ind_beg(ainst::extpkg_zd_extpkgsrc_curs,src,extpkg) if (!extpkgsrc && name_Get(src) == name) {
        extpkgsrc = &src;
    }ind_end;
    vrfy(extpkgsrc, algo::tempstr()<<"ainst.no_extpkgsrc"
         <<Keyval("inst",extpkg.extpkg)
         <<Keyval("name",name)
         <<Keyval("comment","installation has no artifact of that name"));
    return *extpkgsrc;
}

// -----------------------------------------------------------------------------

// Return the file name that the URL of artifact NAME of INST ends with, such as
// kafka_2.13-3.9.0.tgz.  An install line that names a file or the directory an archive
// unpacks to takes it from here, so a new URL and sha256 row is the whole upgrade.
algo::strptr ainst::GetExtpkgsrcFile(ainst::FExtpkg &extpkg, algo::strptr name) {
    return algo::Pathcomp(GetExtpkgsrc(extpkg,name).url,"/RR");
}

// -----------------------------------------------------------------------------

// Append one line to the part of INST that places files under the staging root, which an
// rpm packages.  A line here writes through ainst_install, ainst_mkdir or ainst_root and
// names no absolute destination.
void ainst::AddStage(ainst::FExtpkg &extpkg, algo::strptr line) {
    extpkg.stage << "    " << line << eol;
}

// -----------------------------------------------------------------------------

// Write the lines that place CONTENT at PATH under the staging root, through a quoted
// heredoc so the shell expands nothing.
void ainst::AddStageFile(ainst::FExtpkg &extpkg, algo::strptr path, algo::strptr content) {
    extpkg.stage << "    ainst_write " << algo::strptr_ToBash(path) << " <<'AINST_FILE_EOF'" << eol;
    extpkg.stage << content;
    if (content.n_elems > 0 && content[content.n_elems-1] != '\n') {
        extpkg.stage << eol;
    }
    extpkg.stage << "AINST_FILE_EOF" << eol;
}

// -----------------------------------------------------------------------------

// Write the lines that place the payload at SRC at PATH under the staging root.  A
// payload longer than a line or two (an init script, a kernel module, a systemd unit)
// lives under conf/ainst, because it is shell or C or yaml and a C++ translation unit is
// the wrong home.  The generated script carries the bytes, so an image still gets one
// self-contained program.
void ainst::AddStageFileFrom(ainst::FExtpkg &extpkg, algo::strptr path, algo::strptr src) {
    ainst::AddStageFile(extpkg,path,algo::FileToString(src,algo_FileFlags__throw));
}

// -----------------------------------------------------------------------------

// Write the lines that place the payload at SRC at the shell path expression PATH.
void ainst::AddStageTextFrom(ainst::FExtpkg &extpkg, algo::strptr path, algo::strptr src) {
    ainst::AddStageText(extpkg,path,algo::FileToString(src,algo_FileFlags__throw));
}

// -----------------------------------------------------------------------------

// Write the lines that place CONTENT at the shell path expression PATH.  StageFile
// writes what the installation installs; this writes what it builds from (a source file
// replaced inside an unpacked tree), so it skips the staging root.  PATH is written as
// given, so a caller that needs quoting supplies it.
void ainst::AddStageText(ainst::FExtpkg &extpkg, algo::strptr path, algo::strptr content) {
    extpkg.stage << "    cat > " << path << " <<'AINST_TEXT_EOF'" << eol;
    extpkg.stage << content;
    if (content.n_elems > 0 && content[content.n_elems-1] != '\n') {
        extpkg.stage << eol;
    }
    extpkg.stage << "AINST_TEXT_EOF" << eol;
}

// -----------------------------------------------------------------------------

// Append one line to the part of INST that acts on the live system: adding a user,
// enabling a unit, refreshing the linker cache.  None of these can be staged into a
// directory, and the rpm carries these lines as its %post.
void ainst::AddPost(ainst::FExtpkg &extpkg, algo::strptr line) {
    extpkg.post << "    " << line << eol;
}

// -----------------------------------------------------------------------------

// Write the vocabulary that every generated install function is written against.  Set the
// frontend once, so no apt call stops to ask.
// Eight verbs carry it.  ainst_fetch answers with the path of one verified artifact;
// ainst_noarch stops an install whose artifact has no build for the machine; ainst_tmpdir
// answers with a fresh working directory; ainst_unpack answers with the directory an
// archive unpacks into; ainst_install places a file under the staging root; ainst_write
// writes one from stdin; ainst_mkdir creates a directory; ainst_root turns a destination
// into a path under that root.  Applying $ROOT in those four lets one function serve a
// live install and an rpm build.
// Every working directory lives under $AINST_TMP, which the script removes on exit, so an
// image layer ships no leftover tree.
// INTRO, when given, is a comment block after the generator's note.  Both comments follow
// the first command, because src_ed -hdr replaces every comment above it.
// The raw string's delimiter is SH, because the shell text holds a parenthesis followed
// by a quote, which would end a bare R"( string.  Each verb is declared
// "function ainst_x {", because src_ed parses "ainst_x() {" as a C++ signature.
void ainst::WritePreamble(algo::cstring &out, algo::strptr intro DFLTVAL("")) {
    out << "#!/usr/bin/env bash" << eol;
    out << "set -euo pipefail" << eol;
    out << "# Generated by ainst.  Edit cpp/ainst/<extpkg>.cpp and the dev.extpkg tables." << eol;
    out << intro;
    out << "export DEBIAN_FRONTEND=noninteractive" << eol;
    out << eol;
    out << "ROOT=${ROOT:-" << ainst::_db.cmdline.root << "}" << eol;
    // A package runs make install DESTDIR="$ROOT" from inside its own source tree, so a
    // relative root would land under that tree.  Make the root absolute once, for every
    // package.
    out << "[ -z \"$ROOT\" ] || { mkdir -p \"$ROOT\" && ROOT=$(cd \"$ROOT\" && pwd); }" << eol;
    out << "# a caller that names AINST_TMP builds every package at one path on each run," << eol;
    out << "# as an image build needs; the script makes that directory and refuses one that exists" << eol;
    out << "if [[ -n ${AINST_TMP:-} ]]; then mkdir \"$AINST_TMP\"; else AINST_TMP=$(mktemp -d); fi" << eol;
    out << "trap 'rm -rf \"$AINST_TMP\"' EXIT" << eol;
    out << "AINST_CACHE=${AINST_CACHE:-" << ainst::_db.cmdline.cache << "}" << eol;
    out << R"SH(
# The facts of the system a package installs on, named once.  macOS keeps /usr
# read-only, so a package installs under /usr/local there; it has neither
# sha256sum nor nproc; and a build finds the libraries it links first in
# /usr/local, where ainst put them, and then in Homebrew's prefix, since macOS
# keeps none of its own.  A package tests $DARWIN for any other difference.
if [[ $OSTYPE == darwin* ]]; then
    DARWIN=Y
    PREFIX=/usr/local
    export PKG_CONFIG_PATH=/usr/local/lib/pkgconfig:/opt/homebrew/opt/openssl@3/lib/pkgconfig:/opt/homebrew/lib/pkgconfig
    export CPPFLAGS="-I/usr/local/include -I/opt/homebrew/opt/openssl@3/include -I/opt/homebrew/include"
    export LDFLAGS="-L/usr/local/lib -L/opt/homebrew/opt/openssl@3/lib -L/opt/homebrew/lib"
else
    DARWIN=N
    PREFIX=/usr
fi
# a package runs what an earlier one installed, and root's PATH on macOS leaves
# /usr/local/bin and /usr/local/sbin out, and nginx lands in sbin.  On Linux
# $PREFIX is /usr, and putting /usr/bin first would hide what ainst installed
# under /usr/local/bin
if [[ $DARWIN == Y ]]; then
    export PATH="$PREFIX/bin:$PREFIX/sbin:$PATH"
fi

# Check sha256 lines on stdin, with whichever tool the system has.
function ainst_sha256_check {
    if command -v sha256sum >/dev/null; then sha256sum -c -; else shasum -a 256 -c -; fi
}

# Answer with the number of processors this process may run on, for a parallel
# build.  nproc honors the affinity mask of a build under --cpuset-cpus, and
# macOS, which has no nproc, answers with the online count.
function ainst_nproc {
    if command -v nproc >/dev/null; then nproc; else getconf _NPROCESSORS_ONLN; fi
}

# Stop the install: package $1 has no artifact $2 built for this machine.
function ainst_noarch {
    echo "ainst.noarch  extpkg:$1  name:$2  arch:$(uname -m)  comment:\"no source of this artifact is built for this architecture\"" >&2
    exit 1
}

# Answer with the local path of one artifact, fetching it once.
# The cache is keyed by content, so the same bytes are fetched once however many
# installations name them, and a partial download is never promoted.
function ainst_fetch {
    local url=$1 sha=$2 dest="$AINST_CACHE/$2"
    # a cached file is checked like a fresh one, since anyone who can write the
    # cache could have put it there; one that fails is fetched again
    if [[ -f $dest ]] && ! echo "$sha  $dest" | ainst_sha256_check >/dev/null 2>&1; then
        rm -f "$dest"
    fi
    # a server that drops a connection or a TLS handshake for a moment fails one
    # try, so curl tries five times, and --retry-all-errors is what makes a
    # connection or TLS error count as one to retry
    if [[ ! -f $dest ]]; then
        mkdir -p "$AINST_CACHE"
        if ! curl -fsSL --retry 4 --retry-all-errors --retry-delay 5 --connect-timeout 30 "$url" -o "$dest.part"; then
            echo "ainst.fetchfail  url:$url  comment:\"the download failed 5 times; the server may be down\"" >&2
            rm -f "$dest.part"
            exit 1
        elif ! echo "$sha  $dest.part" | ainst_sha256_check >/dev/null; then
            echo "ainst.badsha  url:$url  want:$sha" >&2
            rm -f "$dest.part"
            exit 1
        fi
        mv "$dest.part" "$dest"
    fi
    echo "$dest"
}

# Answer with PATH under the staging root, creating the directory it sits in.
# A caller that writes through a program of its own -- gpg -o, a redirect -- gets
# the same guarantee ainst_install and ainst_write make, so a buildroot that has
# only just been created is not a place where those writes fail.
function ainst_root {
    mkdir -p "$ROOT$(dirname "$1")"
    echo "$ROOT$1"
}

# Place SRC at DEST under the staging root, with mode MODE.
function ainst_install {
    mkdir -p "$ROOT$(dirname "$3")"
    install -m "$1" "$2" "$ROOT$3"
}

# Create DIR under the staging root.
function ainst_mkdir {
    mkdir -p "$ROOT$1"
}

# Write stdin to PATH under the staging root, creating its parent directory.
function ainst_write {
    mkdir -p "$ROOT$(dirname "$1")"
    cat > "$ROOT$1"
}

# Answer with a fresh directory under the scratch directory, which goes when the
# script exits.  The directories are numbered in the order the script makes them,
# so two runs under one $AINST_TMP build each package at one path.  A compiler
# writes that path into the debug info of what it builds, so the files come out
# the same.
function ainst_tmpdir {
    local n=1
    while [[ -e $AINST_TMP/$n ]]; do n=$((n+1)); done
    mkdir "$AINST_TMP/$n" && echo "$AINST_TMP/$n"
}

# Unpack ARCHIVE into a directory of its own and answer with that directory.
# Nothing is stripped from the paths inside, so a caller names the archive's own
# top-level directory where it has one and the directory itself where it does not.
# The format is read from the first bytes rather than from the name: the cache
# names every file by its sha256, so no name here carries a suffix, and one url
# in this tree serves a zip from a path ending in "archive".  A host with no
# unzip, such as the ci image, unpacks a zip with python3's zipfile, which keeps
# no file modes; ainst_install sets the mode of every file it installs.
function ainst_unpack {
    local dir magic
    dir=$(ainst_tmpdir)
    magic=$(head -c 2 "$1")
    case "$magic" in
        PK) if command -v unzip >/dev/null; then unzip -q "$1" -d "$dir"; else python3 -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$1" "$dir"; fi ;;
        *)  tar -xf "$1" -C "$dir" ;;
    esac
    echo "$dir"
}
)SH";
}

// -----------------------------------------------------------------------------

// Return the shell assignment that fetches EXTPKGSRC of EXTPKG into its variable.
static tempstr GetFetchLine(ainst::FExtpkg &extpkg, ainst::FExtpkgsrc &extpkgsrc) {
    tempstr ret;
    ret << "art_" << GetSymbol(extpkg.extpkg) << "_" << GetSymbol(name_Get(extpkgsrc))
        << "=$(ainst_fetch " << algo::strptr_ToBash(extpkgsrc.url)
        << " " << algo::strptr_ToBash(extpkgsrc.sha256) << ")";
    return ret;
}

// True when EXTPKGSRC is the first source of EXTPKG with its name, where the download
// step writes that artifact's fetch.
static bool FirstOfNameQ(ainst::FExtpkg &extpkg, ainst::FExtpkgsrc &extpkgsrc) {
    ainst::FExtpkgsrc *first = NULL;
    ind_beg(ainst::extpkg_zd_extpkgsrc_curs,src,extpkg) if (!first && name_Get(src) == name_Get(extpkgsrc)) {
        first = &src;
    }ind_end;
    return first == &extpkgsrc;
}

// Write the fetch of every artifact of INST, one shell variable per artifact.  Nothing
// else in the script reaches the network, so an installation's whole download and all its
// sha256 checks are these lines.
//
// An artifact built for any machine has one row and one fetch.  An artifact built per
// architecture has a row for each, keyed <name>.<arch>, and the fetch picks the row of
// the machine that runs the script, so one script serves every architecture.  A machine
// with no row of its own stops the install by name.  Mixing the two would let an
// architecture nobody built for fetch another's bytes, so refuse a name whose rows
// disagree.
void ainst::WriteFetch(ainst::FExtpkg &extpkg, algo::cstring &out) {
    ind_beg(ainst::extpkg_zd_extpkgsrc_curs,extpkgsrc,extpkg) if (FirstOfNameQ(extpkg,extpkgsrc)) {
        bool per_arch = ch_N(arch_Get(extpkgsrc)) > 0;
        if (per_arch) {
            out << "    case \"$(uname -m)\" in" << eol;
        }
        ind_beg(ainst::extpkg_zd_extpkgsrc_curs,src,extpkg) if (name_Get(src) == name_Get(extpkgsrc)) {
            vrfy(per_arch == (ch_N(arch_Get(src)) > 0), algo::tempstr()<<"ainst.mixed_arch"
                 <<Keyval("extpkgsrc",src.extpkgsrc)
                 <<Keyval("comment","an artifact is built for any machine or per architecture, not both"));
            if (per_arch) {
                out << "        " << arch_Get(src) << ") " << GetFetchLine(extpkg,src) << " ;;" << eol;
            } else {
                out << "    " << GetFetchLine(extpkg,src) << eol;
            }
        }ind_end;
        if (per_arch) {
            out << "        *) ainst_noarch " << extpkg.extpkg << " " << name_Get(extpkgsrc) << " ;;" << eol;
            out << "    esac" << eol;
        }
    }ind_end;
}

// Write the lines that end a function of INST early, with a message, on an architecture
// the package is not built for.  The package's other functions still run everywhere else.
static void WriteNoarchGuard(ainst::FExtpkg &extpkg, algo::cstring &out) {
    if (ainst::zd_extpkgnoarch_N(extpkg) > 0) {
        out << "    case \"$(uname -m)\" in" << eol;
        ind_beg(ainst::extpkg_zd_extpkgnoarch_curs,extpkgnoarch,extpkg) {
            out << "        " << arch_Get(extpkgnoarch) << ") echo "
                << algo::strptr_ToBash(tempstr() << "ainst.skip  extpkg:" << extpkg.extpkg
                                       << "  arch:" << arch_Get(extpkgnoarch)
                                       << "  comment:" << algo::strptr_ToSsim(extpkgnoarch.comment))
                << " >&2; return 0 ;;" << eol;
        }ind_end;
        out << "    esac" << eol;
    }
}

// -----------------------------------------------------------------------------

// Write INST as three shell functions: its stage, its post, and the two in order.  A live
// install calls the third; an rpm build calls the first under a buildroot and carries the
// second as its %post.
static void WriteExtpkg(ainst::FExtpkg &extpkg, algo::cstring &out) {
    tempstr sym(GetSymbol(extpkg.extpkg));
    out << eol;
    out << "# -----------------------------------------------------------------------------" << eol;
    out << "# " << extpkg.extpkg << " " << ainst::GetExtpkgVersion(extpkg);
    if (ch_N(extpkg.comment)) {
        out << " -- " << extpkg.comment;
    }
    out << eol;
    out << "inst_" << sym << "_stage() {" << eol;
    WriteNoarchGuard(extpkg,out);
    ainst::WriteFetch(extpkg,out);
    out << extpkg.stage;
    out << "    :" << eol;
    out << "}" << eol;
    out << eol;
    out << "inst_" << sym << "_post() {" << eol;
    WriteNoarchGuard(extpkg,out);
    out << extpkg.post;
    out << "    :" << eol;
    out << "}" << eol;
    out << eol;
    out << "inst_" << sym << "() {" << eol;
    out << "    inst_" << sym << "_stage" << eol;
    out << "    inst_" << sym << "_post" << eol;
    out << "}" << eol;
}

// -----------------------------------------------------------------------------

// Compose EXTPKG's stage and post text from scratch with its install function, at the
// version its dev.extpkgver row holds now.  A second call replaces the text of the first.
void ainst::BuildExtpkg(ainst::FExtpkg &extpkg) {
    extpkg.stage = "";
    extpkg.post = "";
    step_Call(extpkg,extpkg);
}

// -----------------------------------------------------------------------------

// Write the preamble and the functions of every selected installation.  The result is a
// library of shell functions that calls none of them, and both the driver that runs an
// install and the one that builds an rpm start from it, differing in what they call and
// under which root.  INTRO is the preamble's opening comment.  Compose the stage and post
// text from scratch each time, since -prereq writes one script per package and two
// packages may name the same installation.
void ainst::WriteFunc(algo::cstring &out, algo::strptr intro DFLTVAL("")) {
    ainst::WritePreamble(out, intro);
    ind_beg(ainst::_db_zd_sel_extpkg_curs,extpkg,ainst::_db) {
        ainst::BuildExtpkg(extpkg);
        WriteExtpkg(extpkg,out);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Assemble the script that performs every selected installation, in table order, with the
// functions first and the calls last.
void ainst::WriteScript(algo::cstring &out) {
    ainst::WriteFunc(out);
    out << eol;
    out << "# -----------------------------------------------------------------------------" << eol;
    ind_beg(ainst::_db_zd_sel_extpkg_curs,extpkg,ainst::_db) {
        out << "inst_" << GetSymbol(extpkg.extpkg) << eol;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Write to OUT the apt step of a prerequisites script: one apt-get install of the tools a
// build of this tree runs and of the Ubuntu package of every system library that a target
// of this tree links.
//
// A developer who clones a package and runs ai needs the headers of each library its
// targets link, and a hand-kept list drifts.  So derive the list from the tables:
// dev.targsyslib says which libraries are linked, and the deb of each dev.syslib row names
// the Ubuntu package with its headers.  A library that libc or the kernel provides has no
// deb.  The list covers every target of this tree, a superset for any one package.
//
// The step is the shell function inst_ubuntu, which the runner calls before every
// download, because ainst_fetch runs curl.  It does nothing on macOS, which takes its
// libraries from Homebrew.  Its probe, which the runner tests to skip the step, holds when
// dpkg knows every package on the list.
static void WriteDebStep(algo::cstring &out) {
    // The build tools (compiler, make, git, python with pip), what fetches run (curl,
    // certificates, unzip), then the servers bin/normalize runs: MariaDB and cppcheck.
    tempstr deb(" g++ make git pkg-config python3 python3-pip curl ca-certificates file patchelf unzip"
                " mariadb-server mariadb-client cppcheck ");
    ind_beg(ainst::_db_syslib_curs, syslib, ainst::_db) {
        tempstr word(tempstr() << " " << syslib.deb << " ");
        if (syslib.deb != "" && c_targsyslib_N(syslib) > 0 && FindStr(deb, word) < 0) {
            deb << syslib.deb << " ";
        }
    }ind_end;
    out << eol;
    out << "# -----------------------------------------------------------------------------" << eol;
    out << "# The Ubuntu packages a build and bin/normalize need: the compiler and the tools" << eol;
    out << "# they run, and the headers of every system library a target links" << eol;
    out << "# (dev.syslib, dev.targsyslib)." << eol;
    out << "PREREQ_DEB=\"" << Trimmed(deb) << "\"" << eol;
    out << "inst_ubuntu() {" << eol;
    out << "    if [[ $DARWIN == N ]]; then" << eol;
    out << "        apt-get update" << eol;
    out << "        # shellcheck disable=SC2086" << eol;
    out << "        apt-get install -y $PREREQ_DEB" << eol;
    out << "    fi" << eol;
    out << "}" << eol;
}

// -----------------------------------------------------------------------------

// Write to OUT the runner of a prerequisites script, which PACKAGE names in what it
// prints.  A person runs the script once on a fresh machine and again after a pin moved,
// so it prints one line per step and skips what is there.  The function prereq_step runs
// one step: it tests the step's probe and reports the step present when the probe holds,
// or runs the step's install with its output in a log and reports the time.  A failing
// step prints the log's last lines and the summary, and ends the script.  The summary row
// comes last in every case.
static void WriteRunner(algo::strptr package, algo::cstring &out) {
    out << eol;
    out << "# -----------------------------------------------------------------------------" << eol;
    out << "# The runner: one line per step on the terminal, and the detail in a log." << eol;
    out << "PREREQ_NAME=" << package << "-prereq" << eol;
    out << R"SH(PREREQ_LOG=${PREREQ_LOG:-$PWD/temp/$PREREQ_NAME.log}
prereq_i=0
prereq_installed=0
prereq_present=0
prereq_start=$SECONDS

# Print the summary row, with RESULT ok or failed.
prereq_summary() {
    echo "$PREREQ_NAME.summary  result:$1  installed:$prereq_installed  present:$prereq_present  nstep:$PREREQ_NSTEP  elapsed:$((SECONDS - prereq_start))s  log:$PREREQ_LOG"
}

# Run one step: NAME and VERSION say what it installs, PROBE is a shell command that
# holds on a machine that has it, and FUNC installs it.  A step whose probe holds is
# skipped, which is what makes a second run of the script cheap and safe.
prereq_step() {
    local name=$1 version=$2 probe=$3 func=$4 rc t0
    prereq_i=$((prereq_i + 1))
    printf '[%2d/%d] %-12s %-14s ' "$prereq_i" "$PREREQ_NSTEP" "$name" "$version"
    # a probe reads a tool's banner, and some tools exit non-zero on --help
    # while they print it, so the probe runs without pipefail
    if [[ -n $probe ]] && (set +o pipefail; eval "$probe") >/dev/null 2>&1; then
        echo "present"
        prereq_present=$((prereq_present + 1))
        return 0
    fi
    printf 'installing ... '
    t0=$SECONDS
    echo "== $name $version" >>"$PREREQ_LOG"
    set +e
    (set -e; "$func") >>"$PREREQ_LOG" 2>&1
    rc=$?
    set -e
    if [[ $rc != 0 ]]; then
        echo "FAILED, exit $rc; the end of $PREREQ_LOG:"
        tail -n 20 "$PREREQ_LOG" | sed 's/^/    /'
        prereq_summary failed
        exit 1
    fi
    echo "done in $((SECONDS - t0))s"
    prereq_installed=$((prereq_installed + 1))
}

# Refuse a run that is not root, and start a fresh log.
prereq_begin() {
    if [[ $(id -u) != 0 ]]; then
        echo "$PREREQ_NAME: run it as root, for example: sudo $0" >&2
        exit 1
    fi
    mkdir -p "$(dirname "$PREREQ_LOG")"
    : >"$PREREQ_LOG"
    echo "$PREREQ_NAME: preparing this machine; the detail of each step goes to $PREREQ_LOG"
}

prereq_begin
)SH";
    // The Ubuntu step is present when dpkg reports every package on the list installed.
    // dpkg-query fails on a package it has never seen, so the probe counts the installed ones
    // and ignores the command's status.
    int nstep = 1;
    tempstr steps;
    steps << "prereq_step ubuntu - "
          << algo::strptr_ToBash("[[ $DARWIN == Y ]] || [[ $(dpkg-query -W -f='${Status}\\n' $PREREQ_DEB 2>/dev/null | grep -c 'ok installed') == $(wc -w <<<\"$PREREQ_DEB\") ]]")
          << " inst_ubuntu" << eol;
    ind_beg(ainst::_db_zd_sel_extpkg_curs, extpkg, ainst::_db) {
        // A probe names the pinned release as $VERSION, filled in here as text, because a probe
        // may quote it where no shell variable reaches.
        algo_lib::Replscope V;
        Set(V, "$VERSION", ainst::GetExtpkgVersion(extpkg), false);
        tempstr probe(extpkg.c_extpkgprobe ? algo_lib::Subst(V, extpkg.c_extpkgprobe->probe) : tempstr());
        steps << "prereq_step " << extpkg.extpkg << " " << algo::strptr_ToBash(ainst::GetExtpkgVersion(extpkg))
              << " " << algo::strptr_ToBash(probe) << " inst_" << GetSymbol(extpkg.extpkg) << eol;
        nstep++;
    }ind_end;
    out << "PREREQ_NSTEP=" << nstep << eol;
    out << steps;
    out << "prereq_summary ok" << eol;
}

// -----------------------------------------------------------------------------

// Return the prerequisites script of PACKAGE: the Ubuntu packages that a build and
// bin/normalize need, then every third-party package that its dev.pkgextpkg rows name, in
// the order of those rows.  A row may need one before it, as kcat needs librdkafka, and
// the table keeps a package's rows in written order.  A package with no rows gets the
// Ubuntu step alone.
static tempstr GetPrereqScript(algo::strptr package) {
    ainst::zd_sel_extpkg_RemoveAll();
    tempstr list;
    ind_beg(ainst::_db_pkgextpkg_curs, pkgextpkg, ainst::_db) {
        if (package_Get(pkgextpkg) == package) {
            ainst::zd_sel_extpkg_Insert(*pkgextpkg.p_extpkg);
            list << "#   " << pkgextpkg.p_extpkg->extpkg << " " << ainst::GetExtpkgVersion(*pkgextpkg.p_extpkg)
                 << ": " << pkgextpkg.comment << eol;
        }
    }ind_end;
    // A package that names no third-party package installs the Ubuntu step alone and
    // downloads nothing of its own.
    bool download = ch_N(list) > 0;
    tempstr intro;
    intro << "#" << eol;
    intro << "# Install what a developer needs to build and run " << package << " on a fresh machine:" << eol;
    intro << "# the Ubuntu packages a build and bin/normalize need" << (download ? ", then, in this order:" : ".") << eol;
    intro << list;
    if (download) {
        intro << "# Each download is pinned and checked against its sha256 before it is used." << eol;
    }
    intro << "# Run it as root from the top of the " << package << " tree, for example:" << eol;
    intro << "#     sudo bin/" << package << "-prereq" << eol;
    intro << "# It prints one line per step and a summary row at the end; the detail of each" << eol;
    intro << "# step goes to the log it names, temp/" << package << "-prereq.log by default." << eol;
    intro << "# A step whose software is there is reported present and skipped, so running" << eol;
    intro << "# the script again is safe and quick.  ainst -prereq writes this file from the" << eol;
    intro << "# tables, and a CI check fails when it is stale." << eol;
    tempstr ret;
    ainst::WriteFunc(ret, intro);
    WriteDebStep(ret);
    WriteRunner(package, ret);
    return ret;
}

// -----------------------------------------------------------------------------

// Return the comment header of the script at PATH: the lines between its shebang and its
// first command.  src_ed -hdr writes that header (copyright, license, description) and keeps
// it on every later run, but adds the copyright only in the commit that changes the
// script.  So a rewrite of the script carries the header over, or the next normalize
// finds the copyright gone.  A script that does not exist yet has no header.
static tempstr GetScriptHeader(algo::strptr path) {
    tempstr ret;
    bool body = false;
    ind_beg(algo::FileLine_curs, line, path) {
        if (ind_curs(line).i > 0 && !body) {
            body = !(StartsWithQ(line, "#") || Trimmed(line) == "");
            if (!body) {
                ret << line << eol;
            }
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the files that the packages this tree installs ship, one per line: the output
// of apm -installed -t -showfile.  apm runs only when a dev.pkgupstream row says
// install:Y, so a tree that installs nothing gets an empty list.
tempstr ainst::GetInstalledFiles() {
    tempstr ret;
    bool install = false;
    ind_beg(ainst::_db_pkgupstream_curs, pkgupstream, ainst::_db) {
        install = install || pkgupstream.install;
    }ind_end;
    if (install) {
        command::apm_proc apm;
        apm.cmd.in = ainst::_db.cmdline.in;
        apm.cmd.installed = true;
        apm.cmd.t = true;
        apm.cmd.showfile = true;
        apm.proc.fstdout = "|";
        apm_Start(apm);
        ind_beg(algo::FileLine_curs, line, apm.proc.from_stdout) {
            dev::Gitfile gitfile;
            if (dev::Gitfile_ReadStrptrMaybe(gitfile, line)) {
                ret << gitfile.gitfile << eol;
            }
        }ind_end;
        algo_lib::ProcWait(apm.proc);
        vrfy(apm.proc.status == 0, tempstr() << "ainst.installed_fail" << Keyval("status", apm.proc.status)
             << Keyval("comment", "apm -installed -t -showfile failed, so ainst cannot tell the installed files; build apm"));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Write bin/<package>-prereq for each open-source package, and print one ainst.prereq row
// per file.  An open-source package is one that a developer clones on its own, without
// this tree and so without ainst.  The package carries the file, and the developer runs
// it to prepare a machine.  The package's dev.pkgextpkg rows add third-party packages to
// its script.  The header of the file that the script replaces stays after the shebang.
// A script that a package this tree installs ships stays as shipped: the tree from which
// the package comes holds the installers it lists (GetInstalledFiles).
void ainst::WritePrereq() {
    tempstr installed(GetInstalledFiles());
    ind_beg(ainst::_db_package_curs, package, ainst::_db) {
        tempstr path(tempstr() << "bin/" << package.package << "-prereq");
        bool shipped = false;
        ind_beg(algo::Line_curs, line, installed) {
            shipped = shipped || line == path;
        }ind_end;
        if (package.opensource && !shipped) {
            tempstr body(GetPrereqScript(package.package));
            i32 first = FindChar(body, '\n') + 1;
            tempstr script;
            script << ch_FirstN(body, first) << GetScriptHeader(path) << ch_RestFrom(body, first);
            if (!ainst::_db.cmdline.dry_run) {
                algo::StringToFile(script, path);
                chmod(Zeroterm(path), 0755);
            }
            prlog("ainst.prereq" << Keyval("package", package.package) << Keyval("file", path)
                  << Keyval("nextpkg", zd_sel_extpkg_N()));
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Assemble the script that stages every selected installation under a scratch root of its
// own and reports which ones fail.  A stage fetches the artifacts, checks their sha256 and
// builds, and writes only under $ROOT, so the check exercises everything that an install
// depends on from outside while touching nothing on the host.  Each stage runs in a
// subshell with its own errexit and scratch directory, removed once the package is
// reported, so one failure ends that package alone and a large build does not hold its
// disk for the rest of the run.  The driver prints one ainst.check line per package and
// the log tail of a failure, and exits non-zero when any package failed.
void ainst::WriteCheckScript(algo::cstring &out) {
    ainst::WriteFunc(out);
    out << eol;
    out << "# -----------------------------------------------------------------------------" << eol;
    out << "set +e" << eol;
    out << "nfail=0" << eol;
    out << R"SH(
# Report package $1, whose stage exited with code $2 and wrote log $3.
# A failed stage's last line is what stopped it.
function ainst_check {
    if [[ $2 == 0 ]]; then
        echo "ainst.check  extpkg:$1  ok:Y"
        return
    fi
    nfail=$((nfail + 1))
    echo "ainst.check  extpkg:$1  ok:N  comment:\"$(tail -1 "$3" | tr -d '"' | cut -c1-200)\""
    tail -20 "$3" | sed 's/^/    /'
}
)SH";
    ind_beg(ainst::_db_zd_sel_extpkg_curs,extpkg,ainst::_db) {
        out << eol;
        out << "dir=$(ainst_tmpdir)" << eol;
        out << "( set -e; AINST_TMP=$dir; ROOT=$dir/root; inst_" << ainst::GetExtpkgSymbol(extpkg) << "_stage ) > \"$dir.log\" 2>&1" << eol;
        out << "ainst_check " << extpkg.extpkg << " $? \"$dir.log\"" << eol;
        out << "rm -rf \"$dir\" \"$dir.log\"" << eol;
    }ind_end;
    out << "exit $((nfail > 0))" << eol;
}
