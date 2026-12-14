## abt: Rules
<a href="#abt-rules"></a>
abt builds the targets a regex selects, and every target they depend on, in each
build directory that `-cfg` selects.  Its rules are `dev.llrule` rows (`llrule
abt`) and the comments of `cpp/abt/`.  The user documentation is
[/txt/exe/abt/README.md](/txt/exe/abt/README.md).

### A pass owns its directory
<a href="#a-pass-owns-its-directory"></a>
Because of `abt.passdir`, a link reads only the archives of its own pass.

### Self-build and field width
<a href="#self-build-and-field-width"></a>
`abt.stalelog` keeps a tutorial's output the same whether abt rebuilt itself or
was current.  `ai` builds abt with the host's abt, hence `abt.width`: a value in
a loaded table fits the previous abt's field width.

### A library pkg-config locates links from its own installation
<a href="#a-library-pkg-config-locates-links-from-its-own-installation"></a>
Say a Mac has Homebrew's openssl@3 and openssl@4, and `dev.tool_opt` gives every
target `-L /opt/homebrew/lib`, where libssl comes from openssl@4.  The linker
searches its directories in command-line order and takes the first libssl it
finds, so the order of `-L` rows in the file decides the library, and the
headers can come from another installation.  A row of `dev.syslibuname` that
names a pkg-config package and the directory of its `.pc` file removes the order
from the question: abt puts the package's link directories ahead of every `LINK`
row, and its `-I` ahead of every `-isystem`.  The cost is that the bootstrap
files under `bin/bootstrap` build no target that links such a library, because a
fresh host bootstraps before it installs one.

### A release tree names its commit in a row
<a href="#a-release-tree-names-its-commit-in-a-row"></a>
A release tarball holds a tree that `apm -build` made.  Its `.git` holds one
commit that apm made, which names nothing outside the tree, and a machine without
git reads no commit at all.  So a row of `dev/gitinfo.ssim` names the commit and
outranks git.  apm writes the row after its commit, so the published source
holds the file empty, and a checkout keeps it empty.  The imperfection is that a
user who commits on top of an unpacked tree still stamps the release commit
until they empty the file.
