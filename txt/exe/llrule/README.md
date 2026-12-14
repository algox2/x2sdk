## llrule - Select the agent rulesets of a path or target, print them, and load them into a session
<a href="#llrule"></a>
llrule prints the rules an AI coding agent follows when it changes a part of the
tree, and serves as the Claude Code hook that gives a session those rules.  A
person reads a ruleset with `llrule <ruleset>`; a session gets each ruleset whole,
the first time it edits a file that the ruleset governs.  Rules govern changes to the
tree, so running a tool loads none.

### Syntax
<a href="#syntax"></a>
```usage
llrule: Select the agent rulesets of a path or target, print them, and load them into a session
Usage: llrule [[-llruleset:]<regx>] [options]
    OPTION        TYPE    DFLT  COMMENT
    -in           string  ""    A path in the checkout whose rules load; empty: the cwd's, or the hook event's
    [llruleset]   regx    ""    Select rulesets by name
    -path         string  ""    Select the rulesets an edit of this path loads
    -target       regx    ""    Select the rulesets linked to these targets
    -event                      Select by the Claude Code hook event json on stdin
    -hook                       Answer the hook event on stdin, keeping the session file
    -sess         string  ""    Session file: print only rulesets it lacks, and add them; -hook keeps it
    -f            enum    auto  Output format (auto|pc|ssim|md|name|json)
    -color                Y     Style the output when stdout is a terminal
    -force_color                Style the output even when stdout is not a terminal
    -lockwait     int     30    Seconds -hook and -sess wait for the session file lock, then fail
    -verbose      flag          Verbosity level (0..255); alias -v; cumulative
    -debug        flag          Debug level (0..255); alias -d; cumulative
    -trace        string  ""    Trace expression: log categories to enable, as category[:filter],...
    -help                       Print help and exit; alias -h
    -version                    Print version and exit
    -signature                  Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

#### Rulesets and their links
<a href="#rulesets-and-their-links"></a>

A ruleset is a row of `dev.llruleset`: its key, a display name (`title`) and what
it governs.  Its rules are rows of `dev.llrule`, keyed `<ruleset>.<rule>`, each with
its text; a rule that applies only to some files says so in its text.  llrule
drops a row whose reference names no row, such as a rule of a ruleset that
`dev.llruleset` lacks, and loads the rest, so a dangling row costs only itself
and the hook still sends every other ruleset; `acr -check` finds the row.  A
`dev.llrulefile` row names the markdown file that explains a ruleset, such as
`txt/rule/<ns>.md`.  Ruleset `agents` is rows too: abt_md prints it into the
`AGENTS.md` at the top of a checkout with `llrule agents -f:pc`, and Claude Code loads
that file in every session, so `agents` has no links and the hook never sends it.
Ruleset `commit` has no links either: `gli -squash -llp` puts it in the question
that asks for a commit message, and `txt/rule/commit.md` explains it.  Ruleset `claudecode` holds
the rules of a Claude Code session alone, such as how it makes worktrees and helper
sessions; it has no links either, and the hook sends it at each start, which only Claude
Code sends, so a harness such as lltui never gets it.

A ruleset also offers recipes, rows of `dev.llrecipe` keyed `<ruleset>.<recipe>`:
each holds one command line a model can run or adapt, and what it shows or does.
A tool's recipes are a dozen ways to use the tool; openacr's are the queries that
map a namespace, such as `src_ed -where:name:$ns.% -text -field:head`.  `$ns` stands for the key
of a namespace ruleset.  A recipe with `run:Y` runs for each printed ruleset that
names a target, with `$ns` bound to its key, and its output prints after that
ruleset's rules: `openacr.steps` prints the namespace's `Steps` function, the steps
of one pass of its main loop.  A recipe runs in the checkout of the tables, for 10
seconds at most; a hook event runs only the recipes of the checkout that holds its
`bin/llrule`.  A procedure that needs logic is a function of a tool,
such as a diagnostic, and its recipe is the command that runs it.

Three tables link a ruleset to the tree.

- A row of `dev.llruletarget`, keyed `<ruleset>/<target>`, links a ruleset to a
  target: an edit of a file that `dev.targsrc` lists for the target selects it.  A
  generated file, under a directory that a row of ssimfile:dev.gendir names, selects no
  target.  A file that no
  target lists yet, such as a new source, selects the rulesets that every target
  with a file in its directory links.  A new file in `cpp/amc/`, which amc, amc_gc
  and amc_vis share, selects the rulesets all three link; one in `include/`, which
  holds the headers of many targets, selects only those of its path prefixes.  An
  edit of a target's file also selects the rulesets of each library the target links
  directly, a `dev.targdep` row: an edit of `cpp/acr/main.cpp` selects algo_lib's
  rules, which govern how a caller uses algo_lib.  A library that only a library links
  stays out: when tool T links library A and A links library B, an edit of T selects
  no rule of B.  A target with a ruleset of its own links that ruleset alone, and the ruleset's
  dependencies bring the layers it stands on.
- A row of `dev.llrulepath`, keyed `<ruleset>/<path>`, links a ruleset to a path
  prefix: a directory (ending in `/`, the root is `/`) or a file.  A path selects the
  rulesets of each of its prefixes, root first: an edit of `data/dmmeta/field.ssim`
  selects those of `/`, `data/`, `data/dmmeta/` and the file.
- A row of `dev.llrulesetdep`, keyed `<ruleset>.<dep>` as `dev.targdep` is, makes
  `dep` load before `ruleset`: `openacr.cpp` loads cpp before openacr, and
  `amc.openacr` loads both before amc.  Each namespace's ruleset depends on the
  layer it stands on.  llrule refuses a cycle.

A selection holds the rulesets each selected ruleset depends on, and prints in
dependency order: a ruleset's level is the length of its longest dependency
chain, and the rulesets print by level: cpp, then openacr, then amc.

#### Selecting and printing
<a href="#selecting-and-printing"></a>

The positional argument selects rulesets by name; `-target` selects the rulesets of
targets, and `-path` those an edit of a file selects.  With no selector, llrule prints
every ruleset.

`-f` picks the output format.

| `-f`   | Output |
| ------ | ------ |
| `auto` | a paragraph per ruleset, the same at a terminal and in a pipe; rule names bold at a terminal |
| `pc`   | the text a session gets; with `-hook`, the decision line, then that text |
| `md`   | a markdown section per ruleset |
| `ssim` | the rows of each ruleset |
| `name` | the keys; with `-hook`, the decision line |
| `json` | with `-hook`, the hook answer |

In `pc` form a ruleset prints as its rules, a line `recipe <name>: <cmd>  # <comment>`
per recipe, the output of the recipes that run, then its markdown file: the whole file
when the ruleset has no rules and the file fits the cap, else the file's headings
with their line numbers, which the model reads into on demand, and, when the ruleset
has no rules, the file's Invariants section.

A rule that governs one file lives in the file's header comment.  So in `pc` and
`auto` form, `-path` prints the header comment of the file after the rulesets, the
srccomment `src_ed` reads from the checkout: the line `<path>:`, then the comment lines
indented four spaces.  A file with no header comment, or one that no `dev.gitfile`
row lists, adds no line.

`-sess:<file>` makes llrule remember what it printed: it prints only the selected
rulesets and the header comment that the ssim file lacks, then records them in it.

#### The Claude Code hook
<a href="#the-claude-code-hook"></a>

`-hook` reads a Claude Code hook event on stdin and answers it.
`.claude/settings.json` runs `$CLAUDE_PROJECT_DIR/bin/llrule -hook`, the llrule of the
checkout the session started in, at session start, at a subagent's start, and after
each edit (`PostToolUse` of Edit, Write, MultiEdit and NotebookEdit, which Claude Code
sends only after a call that succeeded).  A start selects ruleset `claudecode` and the
rulesets of `/`, which govern deciding a change and every text, before any edit; an edit
that has run selects those of `/` and of the file it names.  Any other call, such as
Bash or Read, and an edit's `PreToolUse`, which comes before the permission prompt and
the edit, select nothing and pass at once, leaving the session file as it was.  The llrule of
the session's current directory stays unrun, so a session standing in another checkout
runs no binary of that checkout.  A session start first builds `acr`, `abt`,
`src_ed` and `llrule` with `ai` when the checkout lacks any of them, so a
fresh worktree gets its rules and header comments too.

- An edit selects by its path, every link resolved, so an edit through
  `.claude/skills` selects the rulesets of `.agents/skills`.
- An edit selects the rulesets of the checkout that holds the edited file, so an edit
  in another worktree reads that worktree's rules.  A session
  that stands outside every checkout reads the rules of the checkout that holds
  `bin/llrule`.  `-in` names the checkout whose rules load in place of these, as a
  harness that keeps its rules in one checkout does (lltui); the edited file still
  selects by its path in its own checkout, whose header comment it carries.
- The hook runs the tools and recipes of its own checkout alone: for an edit in
  another checkout, its own `src_ed` reads the header comment, and the other
  checkout's recipes stay unrun.  Its own checkout holds the binary's real path, or
  the absolute path it was started by (`$CLAUDE_PROJECT_DIR/bin/llrule`); a binary
  that neither places, as a copy outside every checkout, runs no tool and no recipe.

The session file, `<session>/llrule.ssim` or
`<session>/subagents/agent-<id>.llrule.ssim` beside the session's transcript, holds
a `llrule.Sessruleset` row per ruleset the session loaded, in any checkout, and a
`llrule.Sesssrc` row per file whose header comment the session got,
by its absolute path.  Claude Code
deletes it with the transcript, and a start after `/clear` or a compaction forgets
it.

The hook never refuses a call.  After an edit that selects a new ruleset, the hook
attaches the rules as context (`additionalContext` of `PostToolUse`): they say the edit
has run, and the model checks it against them and patches the file where it breaks one.
An edit the user declines or that fails gets no rules, so they stay unloaded.  A refusal would make the model
write the whole edit again; with context it writes only the fix.  The rulesets count as
loaded at once, so a later call of the same turn gets only rulesets new to the session.
An edit of a file whose header comment the session lacks carries it once, after the
rulesets; `-f:name` prints `context` and the rulesets, and adds `header <path>`.  A start
adds its rulesets as context, which Claude Code cuts at 10,000 characters: a start whose
context passes llrule's cap (`llrule.FDb.cap`) fails as `llrule.startcap`, naming the
size, the cap and the rulesets, and marks nothing loaded; comptest
`llrule.StartFitsCap` fails first, in CI.  A hook that fails says so to the model and
the user, and the session goes on.

A session file that an older llrule wrote still reads: a ruleset it holds `sent:Y`, whose
text went to the model in a refusal, counts as loaded, one it holds `pending:Y` as not
loaded, and its `llrule.Sesscall` rows, one per turn of refused calls, drop.

A harness that runs the tool calls itself, as lltui does, keeps its chain's session file
and answers each call: `-hook -sess:<file>` reads and writes that file in place of the
one beside a transcript, and `-f:pc` prints the `-f:name` line, then the rules and the
header comment with no lead-in, for the harness to word its own, or nothing when the
session holds every ruleset the call selects (`error`, then the message, when llrule
fails).  A harness sends an edit as `PostToolUse`, the one edit event the hook answers.  An event
whose `tool_input` holds `target` in place of `file_path` asks for the rulesets of a
run of that target (lltui's `intend` of a tool): llrule answers it as an edit, against
the same file, so a ruleset an edit sent prints nothing, and a
name that no target has fails with `llrule.nomatch`.  The harness may add
`llrule.Sessskill` rows, one per skill whose text reached the chain; llrule keeps them
as read, and a start after `/clear` drops them with the rest.

### Tests
<a href="#tests"></a>

`llrule.Hook` checks which rulesets and header comments each event loads, and
`llrule.StartFitsCap` that a start of this tree fits the cap; both run in CI.  The other
`llrule.%` comptests ask a model a set of cases about a ruleset in one prompt and
compare each answer with the rule keys its author meant; run them with
`atf_comp 'llrule.%' -cijob:none`.

### Examples
<a href="#examples"></a>

```
llrule cpp                                 # the C++ rules, bold at a terminal
llrule cpp -force_color | less -r          # the same, bold in a pager
llrule -target:amc_gc -f:name              # cpp openacr amc amc_gc
llrule -path:data/dmmeta/field.ssim -f:pc  # what an edit of field.ssim loads
llrule -path:cpp/llrule/hook.cpp -f:pc     # the rulesets, then the file's header comment
llrule -target:amc -f:md                   # the Rules section of a doc page
```

### Options
<a href="#options"></a>
#### -in -- A path in the checkout whose rules load; empty: the cwd's, or the hook event's
<a href="#-in"></a>

The checkout is the nearest directory at or above `-in` that holds
`data/dev/llruleset.ssim`, so `-in:data` reaches the checkout from any of its
subdirectories, and `-in:data/dev/llruleset.ssim` reads the same checkout.  With no
`-in`, the checkout is the current directory's, or, with `-event` or `-hook`, the
event's (see [The Claude Code hook](#the-claude-code-hook)).  `-path` selects by the
path in its own checkout, whichever checkout's rules load.

#### -llruleset -- Select rulesets by name
<a href="#-llruleset"></a>

A name that matches no ruleset but matches rule keys prints those rules alone, each in the `-f` form
(`rule <key>: <text>` by default), so a citation such as `llrule cpp.hook` shows its
rule; `-sess` refuses it with `llrule.rulekey_sess`, since a session records rulesets.  A name that matches neither, and a `-target` that matches no target, fail with
`llrule.nomatch`, which names it.

#### -path -- Select the rulesets an edit of this path loads
<a href="#-path"></a>

#### -target -- Select the rulesets linked to these targets
<a href="#-target"></a>

It selects the rulesets linked to each target, without those of the libraries the
target links, which an edit of the target's files adds.

#### -event -- Select by the Claude Code hook event json on stdin
<a href="#-event"></a>

#### -hook -- Answer the hook event on stdin, keeping the session file
<a href="#-hook"></a>

#### -sess -- Session file: print only rulesets it lacks, and add them; -hook keeps it
<a href="#-sess"></a>

#### -f -- Output format
<a href="#-f"></a>

#### -color -- Style the output when stdout is a terminal
<a href="#-color"></a>

#### -force_color -- Style the output even when stdout is not a terminal
<a href="#-force_color"></a>

#### -lockwait -- Seconds -hook and -sess wait for the session file lock, then fail
<a href="#-lockwait"></a>

The runs of one session take turns on the session file's lock.  A run that waits for it
longer than this fails with `llrule.lockwait`, which the hook reports to the model and the
user, since Claude Code drops the answer of a hook that outlives its own timeout.
