## Setup And Installation
<a href="#setup-and-installation"></a>
Presently, this project has been tested with the following distributions / compilers:

* g++ on Linux
* Apple Clang on macOS (Apple Silicon)

The following combinations have been tested at some point but are no longer maintained
and are most likely broken:

* clang on FreeBSD
* clang on Linux (RHEL, CentOS, Ubuntu, Debian)
* g++ on Cygwin
* g++-9 on Linux

MariaDB, OpenSSL, and GNU Readline are the main external dependencies.
MariaDB (formerly MySQL) is not really required, but it's used by `acr_my`, `ssim2mysql` and
`mysql2ssim` utilities. OpenSSL provides `libcrypto` for SHA1 functions, and
Readline provides interactive command-line editing.

### Pre-requisites: CentOS:
<a href="#pre-requisites-centos"></a>
    yum install -y mariadb mariadb-devel mariadb-server

### Pre-requisites: Ubuntu/Debian
<a href="#pre-requisites-ubuntu-debian"></a>
Run the prerequisites script as root, from the top of the tree:

    sudo bin/openacr-prereq

It installs the compiler, the tools that a build and `bin/normalize` run, the
MariaDB server that `acr_my` starts, and the headers of every system library that
a target links.  `ainst -prereq` writes the script from the
tables `dev.syslib` and `dev.targsyslib`, so the list follows the targets
([ainst](/txt/exe/ainst/README.md#a-package-s-prerequisites-script)).  The
script prints one line per step, and a second run skips what the machine has.

To build with `abt -compiler llvm`, install LLVM as well:

    apt install llvm llvm-dev

### Prerequisites: macOS (Apple Silicon)
<a href="#prerequisites-macos-apple-silicon-"></a>
Install the current Command Line Tools for Xcode, with `xcode-select --install`
or from Software Update.  The build passes some clang warning options that only
a newer clang knows, and an older Apple clang skips them.  Apple clang 17 builds
the tree.

Install [Homebrew](https://brew.sh/), then the dependencies:

    brew install mariadb-connector-c mariadb openssl@3 pkgconf readline lz4 zstd rocksdb librdkafka libpq tinyxml2 libxcrypt coreutils

Homebrew uses `/opt/homebrew` on Apple Silicon, and the build reads the headers
and libraries there with no setting in the shell.  `mariadb-connector-c` gives
the `<mariadb/mysql.h>` header that the build includes.  The `mariadb` formula
holds the server that `acr_my` runs, and lacks that header.  Coreutils provides `gtimeout`, which
atf_comp runs by its path, and `gstdbuf`, which line-buffers a text-mode
`ams_bridge` command.

Processes that talk through shared memory keep their segments on a RAM disk at
`/Volumes/shm`, since macOS has no tmpfs.  The cluster supervisor and the test
runners mount it when it is missing, hidden from Finder: the supervisor mounts 1 GiB,
the test runners 8 GiB, and the first of them after a boot sets the size.  The disk
takes memory as segments are first written and gives it back only when it is ejected,
so the memory once used stays taken until the next reboot or
`diskutil eject /Volumes/shm`.  To give a comptest run 8 GiB after the supervisor
mounted 1 GiB, eject the disk first.  A process that finds no disk there refuses with
`lib_ams.no_shmdir`.

The comptests are written for the GNU tools and call them by their plain names,
such as `timeout`, `wc` and `sed`.  Install them and put their plain names
ahead of the macOS tools.  To keep the second line, add it to `~/.zshrc` above
the line that puts `bin` first ([Path](#path)):

    brew install coreutils gnu-sed findutils grep gawk gnu-tar
    for p in gnu-tar gawk grep findutils gnu-sed coreutils; do PATH="/opt/homebrew/opt/$p/libexec/gnubin:$PATH"; done

The comptests also talk to the gateways through each protocol's own client, and
start a PostgreSQL server of their own, so leave it unstarted:

    brew install nats kcat redis mosquitto postgresql@17

A test whose client is missing fails with `command not found` and exit code
127.  A test that needs the server and finds none fails with
`atf_comp.pg_missing`.

### Path
<a href="#path"></a>
Put the relative path `bin` first in your `PATH`.
All commands are issued from this top-level directory. This normalizes all
pathnames to a single form. In macOS's default shell (`zsh`), and in `bash`, use:

    export PATH="bin:$PATH"

`set PATH=$PATH:bin` does not assign `PATH` in `zsh` or `bash`. The `export`
command above affects only the current shell session. To keep it, add the same
line to `~/.zshrc` and reload it:

    echo 'export PATH="bin:$PATH"' >> ~/.zshrc
    source ~/.zshrc

The relative entry follows the directory you are in, so each checkout and each
worktree runs its own tools.  An absolute path to one checkout's `bin` runs that
checkout's tools from every other checkout too.  The tools call each other by
name, so an older checkout's tool then fails in a newer tree, typically with
`unknown option value` from a tool that the build or a test started.  Keep no
absolute path to a `bin` directory in `PATH`, and keep `bin` ahead of every
other entry.

### Building
<a href="#building"></a>
Run `ai`.
See also [ai](/txt/script/ai.md) and [abt](/txt/exe/abt/README.md)

On Apple Silicon, Clang's undefined-inline diagnostic remains enabled. An inline
function declared without a definition is a source error and should be fixed
rather than hidden with `-Wno-undefined-inline`.

### Model harness
<a href="#model-harness"></a>
lltui runs model work on a branch from the terminal and keeps the branch files
in `.llt/branch/`.  After a checkout first holds lltui, follow
the Installing section of the lltui README once.

### Editor configuration files
<a href="#editor-configuration-files"></a>
See files in `conf/` for sample config files that provide ssim syntax highlighting, etc.
Here are some commands to get set it up. You may already have some of these files, so you'll need
to decide whether you want to merge provided configs with yours, replace or do something else.

    ln -s $PWD/conf/emacs.el ~/.emacs
    ln -s $PWD/conf/elisp ~/elisp
    ln -s $PWD/conf/vimrc ~/.vimrc
    ln -s $PWD/conf/vim ~/.vim
    ln -s $PWD/conf/alexei/bash_profile ~/.bash_profile

### Environment Variables
<a href="#environment-variables"></a>
* EDITOR - standard environment variable specifying which editor to use.

### Directory Structure
<a href="#directory-structure"></a>
* `bin`         All executable files. Add relative path 'bin/' to your PATH
* `conf`        Miscellaneous config files for emacs, vi
* `cpp`         All files ending in .cpp; cpp/gen contains outputs from amc
* `data`        All ssim files -- configuration tables etc.
* `diff`        Patch files
* `extern`      Files whose original home is not here.
* `include`     All files ending in .h; include/gen contains outputs from amc
* `lock`        Runtime lock files
* `temp`        Temp dir
* `txt`         .txt and .md (markdown) files

### Binaries
<a href="#binaries"></a>
All executable files are accessible from bin (both scripts and binary executables).
For each binary, there is a soft link from bin to the directory where the binary really sits.

Binaries are compiled with `abt -build` and the soft link in `bin/` can be updated with `abt -install`.

Binaries are not kept in git, only the soft links in bin/ are stored.
To make these links valid, the targets must be built with `ai`, which is a bootstrap script
that will build `abt` if it doesn't yet exist.

### Intermediate Files
<a href="#intermediate-files"></a>
Object files, libraries and executables are kept in `build/release/` directory.
Build directories can be wiped with `make clean`. 
After that, the `abt` binary will no longer exist, and it would have to be re-created with `ai`

The intermediate directory has a flat structure. The name of each object file is the 
path to the .cpp file with `/`s replaced by `.`s.
    
    $ ls build/release/
    abc                    cpp.amc.ctype.read.o     cpp.amc.regx.o          cpp.atf.amc.strconv.o ...
    abt                    cpp.amc.delptr.o         cpp.amc.sbrk.o          cpp.atf.amc.tary.o
    acr                    cpp.amc.dflt.o           cpp.amc.signature.o     cpp.atf.amc.varlen.o
    acr_compl              cpp.amc.disp.call.o      cpp.amc.size.o          cpp.atf.amc.zdlist.o
    ...

### Ssimfiles
<a href="#ssimfiles"></a>
`Ssim`, which stands for *super-simple*, is a line-oriented text format for
describing data in the form of tables of tuples. Each tuple consists
of a type tag and key-value pairs called attributes. The first
key-value pair is a primary key.

    $ acr ctype:amc.% | head
    dmmeta.ctype  ctype:amc.BltinId       comment:""
    dmmeta.ctype  ctype:amc.CppkeywordId  comment:""
    dmmeta.ctype  ctype:amc.Enumstr       comment:Key
    dmmeta.ctype  ctype:amc.FAnonfld      comment:""
    ^^^^^^^^^^^^        ^^^^^^^^^^^^
        |                    |
        type tag             primary key

Every line is treated as an element of a set.  There are no headers or
footers or other file markers, although lines can be commented out with `#`.
Any concatenation, permutation, or subset of two ssim files is a
valid ssim file, just like you would expect with sets.

Leading and trailing whitespace, and whitespace between key-value pairs
is ignored, and may be used to aid legibility.

Both keys and values may encode arbitrary byte sequences. A string
containing non-obvious characters and be enclosed either with single
or double quotes (there being no difference between these types of quotes),
and inside the quotes, C++ string rules exactly apply. So "\t":"\001" is a valid
key-value pair. The list of ssim characters not requiring quotes is given by
`acr charset:%.SsimQuotesafe`.

A single file can contain tuples of any type.
An OpenACR process can accept tuples on input, convert it to binary representation, automatically
place the record in the in-memory database and index it with global and partitioned indexes.
