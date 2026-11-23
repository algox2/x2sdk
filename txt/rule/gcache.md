## gcache: Rules
<a href="#gcache-rules"></a>

gcache wraps one compile and serves its object from a shared cache; the usage
is in [/txt/exe/gcache/README.md](/txt/exe/gcache/README.md).  Its rules are
`dev.llrule` rows (`llrule gcache`) and the comments of
`cpp/gcache/gcache.cpp`.  What follows is the design the source does not state.

### A coverage entry serves one checkout
<a href="#a-coverage-entry-serves-one-checkout"></a>

The key of a coverage compile carries the directory the compile runs in.  An
object compiled for coverage names the profile file it writes at run time, and
gcc anchors that name at the working directory: the object's absolute path with
`.gcda` for `.o`, or that path mangled into one component under `-fprofile-dir`.
The notes file records the directory as well.  Two checkouts of one commit
preprocess to the same text under the same relative command line, so a key of
those two alone hands the second checkout an object that writes its profile
under the first checkout's path, and gcov measures nothing for it.  A coverage
entry therefore serves the checkout that wrote it, and a bare object entry
serves every checkout.  `gcache.CoverageCwd` pins this.  gcache's own
precompiled header entry carries no directory under the same flags: a header
compiles to no object and names no profile file, so the `.gch` holds no `.gcda`
name and the object compiled against it is what carries the name.

`-fprofile-prefix-path=<cwd>` with `-fprofile-dir` makes the embedded name
relative to the checkout, which is what keeps atf_cov's gcov command lines
short and the same on every machine.  It does not make the entry shareable:
the flag's own value differs per checkout, and the notes still record the
directory.  A shared coverage entry would need gcache to recognize that
combination of flags, and that special case is declined.

### Under clang the object compiles from the source
<a href="#under-clang-the-object-compiles-from-the-source"></a>

Under clang the object is compiled from the source, never from the preprocessed
text.  clang's warnings depend on where a name came from: a local named
`stdout` shadows nothing in the source, and in the preprocessed text it is
`__stdoutp` shadowing a global, which `-Wshadow -Werror` fails.  clang also
ignores the `pch_preprocess` pragma, so gcache splices no precompiled header
into a compile under clang.  A `.gch` target is still compiled, from the
preprocessed text.
The entry is still keyed by the preprocessed text.  A compile from the source
reads the files again after that text was taken, so an edit saved in between
would file the edited source's object under the old key.  gcache therefore
preprocesses the source a second time after the compile, and files the object
only when the text matches the key (`gcache.ClangSource`).
