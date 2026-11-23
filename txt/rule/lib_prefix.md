## lib_prefix: Rules
<a href="#lib_prefix-rules"></a>

`lib_prefix` keeps the segment store of an llt repo: the segments, the refs,
the prefix index and the indexes under `index/`, and [llt](/txt/rule/llt.md)
reads and writes the store only through it.  Its rules are `dev.llrule` rows
(`llrule lib_prefix`) and the comments of `cpp/lib_prefix/lib_prefix.cpp`.  The
library has no steps: its functions read and write files and return.

### The prefix index lives outside index/
<a href="#the-prefix-index-lives-outside-index-"></a>

The prefix index lives at `<repo>/prefix`, although it is derived from the
segments as the files under `index/` are.  It belongs under `index/`, but a
move costs more than a path.  `Reindex` writes only `index/parent` and
`index/snapshot`, so a repo whose prefix entries moved away finds no parent for
its next proxied call, and the call forks.  TODO: move the prefix index together
with a `Reindex` that rebuilds the prefix entries.

### Costs
<a href="#costs"></a>

- A segment's file sits in the folder that its id's first byte names, so a
  folder holds a 256th of the segments.  Resolving an id prefix lists one
  folder when the prefix has two or more digits.
- `AppendContext` takes each parent from `FDb.parent` and reads each segment
  of the chain once, for its messages: O(turns) per call.  A chain grows by one segment per turn, so a long
  conversation reads its whole history once per call, as the request carries
  it anyway.  The walk collects the chain in an array and appends from the
  root, so a chain of any length costs no stack.
- `GetParentId` reads `index/parent` into `FDb.parent` on first use, so a
  run that names segments reads one file of about 80 bytes per segment in
  place of each segment's JSON.  A miss costs one segment read and one append.
- `ListSegment` and `ListRef` read every folder once: O(segments + refs).
  They return names in the order the folders list them, which is no set order.
