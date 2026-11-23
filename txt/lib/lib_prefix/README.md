## lib_prefix - Manage prefixes: segments that name their parents, refs, and the context a chain yields
<a href="#lib_prefix"></a>
An llt repo keeps model calls as segments, as git keeps commits.  A segment is
a json file under `segment/<2 hex>/<38 hex>.json`, named by the SHA1 of its
text, that holds its type, its parent ids and the fields of its type.  A
`root` holds a system prompt and tools; a `turn` holds the messages of one
turn and the model that replied.  A ref is a file under `ref/<name>` that
holds one segment id.  The prefix index, under `prefix/`, names the segment
whose context is a given run of messages.  [llt](/txt/exe/llt/README.md)
reads and writes its repo through this library; the rules are in
[/txt/rule/lib_prefix.md](/txt/rule/lib_prefix.md).

- `lib_prefix::Init(dir)` makes the repo's folders and names the repo the other
  functions use.
- `WriteSegmentMaybe(type, parent, body, id)` writes a segment and returns its
  id; a segment that exists is left as it is.  `AppendRootField` and
  `AppendTurnField` build the body of a root and of a turn.
  `WritePrefixMaybe(base, message, id)` writes the segment's index entry.
- `ReadSegment(id, parser)` parses a segment; `GetParent` lists its parents.
- `ResolveRev(rev)` names a segment by a ref, an id or an id prefix, with
  `^N` and `~N` steps, as git does.
- `AppendContext(parent, root, root_field, out)` builds the system prompt,
  tools and messages that a turn with these parents sends.
- `ReadRef` and `WriteRefMaybe` read and move a ref.
- `ListSegment` and `ListRef` list every segment and ref of the repo.
- `NormalizeRequest(body)` brings a request to the form the store hashes.
