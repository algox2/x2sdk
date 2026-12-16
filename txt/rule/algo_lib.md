## algo_lib: Rules
<a href="#algo_lib-rules"></a>

`algo_lib` is the support library every executable links.  Its rules are
`dev.llrule` rows (`llrule algo_lib`) and the comments of `cpp/lib/algo/`.  Two
of its pieces hold their answer in a data structure chosen for a workload the
source never mentions: `Replscope` substitutes `$` variables into text, and
`Regx` matches a subject against a pattern.  This file holds those decisions.

### A lock holds only on the file its name names
<a href="#a-lock-holds-only-on-the-file-its-name-names"></a>

A flock locks an inode, and a lock file's name can move to another inode while
a process waits.  Say a holder releases its lock and unlinks the file, as every
`FLockfile` without `keep` does at cleanup.  A waiter that opened the file
before the unlink takes the lock on the unlinked inode, and a newcomer that
opens the name creates a new file and locks it too: two processes hold one
lock.  An unlink after the unlock also deletes a file a waiter has just
locked.  So the cleanup unlinks while the lock still holds, and
`LockFileInit` counts a lock only when the name still names the inode it
locked; a stale lock closes the file, reopens the name and waits again, within
what is left of its timeout.  `keep` exists for a file whose content is a
record, never to make a lock safe.  `algo_lib.lockfile` adds that a lock path in a shared
directory then reaches only a file of its own.

### A lock file names its holder two ways
<a href="#a-lock-file-names-its-holder-two-ways"></a>

A lock file names its holder two ways, each in the pid namespace of a procfs
mount, and each can be wrong alone.  `LockFileInit` writes `GetHostPid`, the
holder's pid as the procfs at its `/proc` numbers it, so the number can name an
unrelated process when the file lives in a directory that two containers with
their own `/proc` share.  The kernel's `/proc/locks` lists every flock under the
pid of the process that took it, translated into the pid namespace of the procfs
mount being read.  Read through the host's procfs, which is the initial
namespace's and which a process in a pid namespace of its own may still mount,
the table keeps the taker's pid after the taker exited and the kernel gave the
pid to another process.  Read through a child namespace's own procfs, it has no
line for a taker that namespace cannot see or that has exited.  So a program
that forks after it locks a file leaves the table naming a dead or reused pid.  `GetLockHolderPid` names a holder only when
the two records agree and the pid runs, and a process that signals another by
its lock file takes the pid from it.  `ProcRunsQ` proves a pid from the file to
be one particular process, by its program, an argument and the directory it
runs on, for a caller that must stop a holder the two records disagree on.
`LockHeldQ` says whether anyone holds the lock at all, named or not.

### A variable is found by walking, not by asking
<a href="#a-variable-is-found-by-walking-not-by-asking"></a>

Consider `amc` generating the tree.  It defines about fifteen variables for each
field of each ctype -- `$ns`, `$Partype`, `$Parname`, `$parname`, `$pararg`,
`$name`, `$cppname` and the rest -- and then substitutes them into a few million
lines of C++.  The names share prefixes heavily, which is not an accident: they
are named after the things they stand for, and the things are related.

Held in a hash, that set answers the wrong question.  A substitution has to find
out which key starts at a given dollar sign, and a hash can only answer whether
some particular string is a key.  So the scanner asked once per candidate length:
it hashed `$`, then `$c`, then `$cp`, then `$cpp`, up to the whole of `$cppname`
and past it to the end of the text when nothing matched.  A nine-character
variable cost nine hashes over prefixes of growing length, nine bucket probes and
nine comparisons.  Defining one cost more: with `strict` set, every proper prefix
of every key had to be registered as a variable of its own so the scanner could
tell "keep going" from "no such key", which is eight more records, allocations
and hash inserts for that same nine-character key.  Two fifths of `amc`'s
instructions went into this.

The insight is that the question is about a position in text rather than about a
string, and the structure that answers it is a trie.  Each node consumes some
characters of a key; a node consuming several is what path compression means, so
a run of characters no key branches on costs one node instead of one per
character.  Substituting walks down from the root one character at a time and
stops at the first node carrying a value, which is by construction the shortest
key matching there -- the rule the old scanner got by probing lengths in
increasing order.

Two things the hash had to be told, the trie states by its shape.  Whether one
key is a prefix of another is the ambiguity `strict` reports, and it is a
test of two fields: a node naming no variable but having children has variables
below it, which is what makes defining its key ambiguous.  That test is only
sound because of the invariant above -- a node is created either to carry a value
or to split a shared prefix, and none is ever removed on its own, so a node with
no children is a node that names a variable.  And a value owns no string: the
scope keeps every value concatenated in one, a node names its own with a range,
and clearing a scope is a truncation rather than a walk of records with
destructors.

A node's key is an inline `algo.Smallstr10`, so the walk compares against
characters already in hand rather than following a pointer.  A key with more than
ten characters left to spell becomes several nodes, each the only child of the
one before it.  A node remembers its parent and not its own spelling, so reading
a key back -- for an error message, or to print the scope -- is a walk upward.

Re-defining a variable writes the new value where the old one sat when it fits
and appends otherwise, and the scope counts the bytes it orphans.  Once they
outweigh the values still in use the scope rewrites the string, which is what
keeps a long-lived scope from growing by the size of every value it was ever
given.

### Most expressions are not regular
<a href="#most-expressions-are-not-regular"></a>

`Regx` is a Thompson NFA, and simulating one costs a test of every live state
against every character of the subject.  That is the price of matching a regular
expression without backtracking, and it is worth paying for an expression that
uses the generality.  Almost none do.

An acr or sql pattern is a piece of text with `%` where anything may go, so
`%Replscope%` arrives at the engine as `.*Replscope.*`.  The NFA is at its worst
on exactly that shape: a leading `.*` keeps every state alive, so nothing ever
drops out of the front and the cost is the full product of states and characters.
Over 76MB of ssimfiles that expression took 962 ms while `grep` took 8.

So a compiled Regx first asks whether its expression is a fixed string with an
optional `.*` at either end, and records the string when it is.  Where the `.*`
stands decides which search runs: pinned at both ends the subject has to equal
the string, pinned at one end it has to begin or end with it, and pinned at
neither it may contain it anywhere.  The same expression takes 60 ms, of
which 35 is reading the lines.

This is a different question from the `literal` flag, which they are easy to
confuse.  `literal` says that `Regx.expr` -- the text the caller handed in -- is
itself the string the expression matches, and `acr` reads it to turn a query into
a hash lookup on the primary key.  That has to stay exactly as narrow as it is,
because a caller acts on `expr` when it is set.  The reduction is broader: it
holds for `%Replscope%`, which `literal` must not, and it keeps its own string
rather than pointing at `expr`.

### A selection joins into patterns of at most 64 KiB
<a href="#a-selection-joins-into-patterns-of-at-most-64-kib"></a>

A selection joined from rows whose count no table bounds, such as the hosts a
change reaches, is a list of patterns, since a child's command line holds one
argument of at most 128 KB.  A caller that hands such a selection to another tool
builds it with `RegxAltAppend`, which joins each term into the last pattern while
that stays within 64 KiB, and runs the tool once per pattern.  A term is valid when
it compiles as it stands and wrapped in one group, the two forms a caller passes on,
and leaves no class, group or escape open for the term after it.  `RegxAltAppend`
refuses any other term, and the caller refuses the run, since that term's pattern
would select nothing and its tool would succeed over no rows.  A caller that hands
rows to acr feeds them to `acr -sel`.  A caller that matches in its own process tests
set membership (a hash, or a flag on the row) and builds no pattern.

### A compiled pattern holds memory linear in its length
<a href="#a-compiled-pattern-holds-memory-linear-in-its-length"></a>

An lparen, rparen or branch state consumes no character and its test always
succeeds.  A compiler that removes such states replaces each arc into one with
that state's own arcs, and the arcs then reach every state the removed ones did.
An alternation of N names is a chain of N branch states, and its removal leaves
arc sets of sizes 2, 3, ..., N; `a?a?a?...` leaves every `?` an arc to every later
`a`.  With one bit per state per arc set, a 107 KB alternation of names took
4.5 GB to compile, and any representation of the closed arcs holds N squared
arcs for `a?` repeated N times.

So every state keeps the arcs the parser wrote (`algo_lib.regxlinear`, `RegxState.next`), states that consume nothing
included, and the compiler splices a branch state into a state that has an arc to
it only while that state keeps at most four arcs.  The matcher follows the remaining
branch states as it goes.  At each character it takes the states the previous
character reached, in priority order, and from each walks depth first through the
states that consume nothing; a visited bitset admits each state once per character.
A state that consumes nothing therefore costs one step, never a pass over the front,
and a cycle of them, as `()*` makes, drains after one visit.  Patterns of about
100 KB in seven shapes, the alternation and `a?` among them, compile in fewer than
four states and eight arcs per pattern byte (atf_unit `algo_lib.RegxLongPattern`).
The accept-all marks spread backward from their seeds over each arc once, so 2000
`.*` in a row cost 2000 steps.

What this leaves is the price of the NFA itself: matching costs a step per live
state per character, and a pattern of 60000 `%` keeps 120000 states alive.  acr
took 55 s to match it against every comptest name, so a process that compiles a
pattern a peer sends sets `max_regx_len` on algo_lib's FDb (a server sets 4096),
and a longer pattern compiles invalid and names `algo_lib.regx_too_long`.  A tool
leaves it at 0 and compiles a pattern of any length.  An ordinary pattern matches within
10% of the time spliced arcs took; a group under a leading `.*`, as in
`.*(Regx|Bitset).*`, takes about 1.4 times as long, since its lparen costs a step
per character.

### A group's position belongs to the path, not to the state
<a href="#a-group-s-position-belongs-to-the-path-not-to-the-state"></a>

Where a capture group opened is a fact about the path that reached a state.  One
state stands on as many paths as the expression has ways of reaching it, so a
single remembered position per state is enough only while no two groups are open
at once.  With `(ab(cd)ef)` two are: the outer group opened at 0, the inner at 2,
and one position could hold only the second, so closing the outer group reported
the match as 2..6.

A state carries an opening and a closing position per group, and an arc copies the
whole set forward, so a group closes on the position its own opening recorded.  The
room is taken only when the caller asked for the groups, and the positions live in
the matching context rather than in the compiled expression, which is why matching
writes nothing into the Regx it matches with.

Two paths can reach one state having opened a group in different places.  The
arcs of a state are in priority order -- an alternation's left side first, a star's
body before its exit -- and the matcher walks the paths in that order, so the first
path to reach a state at a character is the one of highest priority, and its
positions are the ones the state keeps; the accept reports the positions of its own
path.  `(a*)(a*)` on `aa` gives 0..2 and 2..2.  A search starts a new path at every
character, after every older one, so of two paths that accept at the same character,
the one that began first gives the match.  The matcher keeps one set of positions
per state per character, so the copy costs a step per arc followed, and only on a
match that asked for groups.  Two callers in the tree ask for groups: `samp_regx`
and the regx unit test.

### A pattern means one thing in C++ and in the browser
<a href="#a-pattern-means-one-thing-in-c-and-in-the-browser"></a>

A reader types `ctype:amc.F(Ns|Ctype)` at `acr`, and it selects the two ctypes
`amc.FNs` and `amc.FCtype`.  A browser page that filters the same table has to
select the same two rows, so it has to read the pattern exactly as algo_lib
does.  A hand-written port in TypeScript did not.  It copied the sql
rewrite and handed the result to a JavaScript `RegExp`, which reads `a{2}` as a
repeat, `\b` as a word boundary, and throws on a stray `)`.  algo_lib's parser
reads all three as plain characters.

So a pattern goes through two translations, and both have to exist once.  The
first rewrites a style, such as sql, into the default syntax.  The second
decides what every character of the default syntax means, including the
malformed ones.  A port of the first alone leaves the second split between
two parsers.

amc writes both translations, from one template (`algo_lib.regxsyntax`), as `RegxRewrite` and
`RegxNormalize` in algo_lib and as `regxCompile` in TypeScript.  Each part of
the syntax is defined in one place:

| part                                          | defined in |
| --------------------------------------------- | ---------- |
| what each character of a style becomes        | `amcdb.regxstyle`, `amcdb.regxrule` |
| the escapes that stand for a class            | `amcdb.regxmacro` |
| which malformed shapes make a pattern invalid | `amcdb.regxlenient` |
| the operators of the default syntax           | the template in `cpp/amc/regxstyle.cpp` |
| classes, empty alternatives and quantifiers   | the template in `cpp/amc/regxstyle.cpp` |
| which punctuation the canonical form escapes  | `RegxPunctExpr` in `cpp/amc/regxstyle.cpp` |

The normalizer's output escapes every literal, closes every class, writes an
empty alternative as an empty group and merges stacked quantifiers.  That
canonical form is where algo_lib's parser and a `RegExp` agree.  Both read
bytes: the TypeScript side matches the UTF-8 bytes of a subject, so `_` covers
one byte of a name that is not ASCII in both.  `amcdb.regxcase` holds examples
that `atf_unit algo_lib.RegxCase` and a TypeScript suite both match.

The same rows give the quote of a style, `RegxQuoteQ` in algo_lib and
`regxQuote` in TypeScript.  It escapes the operators of the style and leaves
every other character as written.

One limit remains.  The form leans on the two engines agreeing on what it
contains, which the examples check but nothing makes impossible.

### Why these are two things and not one
<a href="#why-these-are-two-things-and-not-one"></a>

Both matchers answer "which of a set of patterns starts here", and it is tempting
to fold Replscope into Regx by hanging a substitution on each accepting state.
The set is what separates them.

A Regx is compiled once and matched many times, so it can afford to spend on
preparation what it saves per character -- which is the whole reason `grep` wins,
its lazy DFA being preparation carried further than an NFA carries it.  A
Replscope's set changes constantly: `amc` clears a scope and redefines fifteen
variables for every field of every ctype, tens of thousands of times per run.
Each of those would be a recompilation, and compiling an expression costs far
more than inserting into a trie.  The direction that would pay is the reverse
one, and it stops short of a merge: an alternation of fixed strings is a trie
with failure links, so the structure Replscope uses is what Regx wants when it
comes to reduce `(a|b|c)` the way it already reduces a single fixed string.
Sharing that primitive is worth doing; making one engine out of both is not.

### Why the system helpers exist
<a href="#why-the-system-helpers-exist"></a>

Each bullet gives the failure behind a rule that names a helper.

- `algo_lib.exepath`: once a build installs a new binary over the running one, /proc/self/exe shows a
  ' (deleted)' suffix, and a tool that restarts itself from the raw link fails with ENOENT.
- `algo_lib.filebytes`: algo::FileToString cuts a gzip file to 3 bytes.
- `algo_lib.stepbit`: the executable's init fills step_call at the armed bits before the main loop.
- `algo_lib.bitset`: without ary_ExpandBits, the source's bits past the destination's width are dropped.
- `algo_lib.cursor`: the deleted overload makes the compiler refuse a tempstr that ind_beg frees before
  the first step.
- `algo_lib.fallocate`: AllocateFileSpace takes the range a megabyte at a time and restarts the piece that
  EINTR interrupted; a bare call fails on a signal, and a tmpfs then gives back what the call took.
- `algo_lib.timeprint`: local time plus zone offset reads back to one instant on every host.
- `algo_lib.fork`: the child copies each huge page it writes and dies of SIGBUS when the pool is empty.
- `algo_lib.sigpipe`: with SIGPIPE blocked, a write to a gone reader answers EPIPE.
- `algo_lib.termsink`: the default Prlog writes each tty line through algo::strptr_PrintTerm,
  FTxttbl_Print escapes each cell, a pipe keeps the bytes, and -term forces the escape for a comptest.
- `algo_lib.sinkwriter`: algo::FindSqlParam finds the first ? outside a quoted region.

### A process group dies with the process that started it
<a href="#a-process-group-dies-with-the-process-that-started-it"></a>

A destructor that kills a child never runs when its process exits by `_exit`, a signal or
SIGKILL, and the child's own death signal reaches no grandchild.  algo_lib::WatchGroupMaybe hands
a process group to a watcher, a fork in a session of its own that holds one end of a socket;
the end of file it reads when its starter ends, however it ends, makes it kill every group
left.  A group no watcher takes (it failed to start, or something killed it) dies at once, and
the next call forks a fresh watcher; ProcStart then fails the start with EPIPE.  A harness sets `_db.watch_pgroup`, so ProcStart watches every group it starts outside a
pid namespace, or
calls WatchGroupMaybe with a deadline, as atf_comp does for each comptest's budget and lib_exec for each command's maxtime.  FProc.reaper
ends descendants too, but needs a user namespace, which some hosts refuse.
