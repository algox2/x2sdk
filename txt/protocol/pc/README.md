## pc - the language of agent rulesets and skill procedures
<a href="#pc"></a>

pc is a structured pseudocode with a single exit: a skill states its procedure in
it, and `bin/llrule -f:pc` prints a ruleset in it.  A markdown file holds pc
in a ```` ```pc ```` block; the block below defines the language.

```pc
// pc: pseudocode, the language of agent rules and skill procedures
// A ruleset is rows: dev.llruleset (its key and comment), dev.llrule (<ruleset>.<rule> and text),
// dev.llrulepath (<ruleset>/<path prefix>), dev.llruletarget (<ruleset>/<target>) and
// dev.llrulesetdep (<ruleset>.<dep>); bin/llrule -f:pc prints one in the form below, and a
// rule's text says where it applies.
// A markdown file holds pc in a ```pc block (AGENTS.md holds ruleset agents, which abt_md prints there).
// One statement per line; a block is { }; a line ending in an operator or ',' continues.
// // comment: a reason or a fact about the data, never a step; "string"; """multi-line string"""

// Declarations (order-free; a printed ruleset opens with ruleset, then path, target and dep)
ruleset key: text              // the ruleset's key and, in text, what it governs
path: P ...                    // the path prefixes that load the ruleset: an edit at or below one, a command
                               // that runs one (abt runs bin/abt); a directory ends in /, the root is /
target: T ...                  // the targets whose source files load the ruleset when an edit changes one, and a
                               // file no target lists yet in a directory that holds their files
dep: R ...                     // the rulesets that load first, whenever this one loads
NAME = value                   // constant: a fixed text, such as the shape of a note or the criteria of an AiEval
rule key: text                 // the reader obeys text; full key <ruleset>.<key>; cite a rule by its full key
NAME = {                       // map: one entry per line, key: value; a key appears once
    key: value
}
record Name { field }          // a value reads its fields as x.field
def Name(arg) { stmt }         // single entry, single exit: one return, the last statement
Name(x)                        // a call names a def of its file or a builtin; a step only a model
                               // does is an AiEval

// Patterns
"cpp/%|include/%"              // acr regx over a path, key or command: % any run, | or, ( ) group
"cpp/<ns>/%"                   // <name> captures one segment [a-z0-9_]+; stmt reads it as <ns>
/\bgoto\b/                     // regex over one source line
P & Q    P | Q    !P    true
x ~ P                          // true when x matches P

// Statements; time flows downward
x = expr
if (c) { } else if (c) { } else { }
for (x in xs) { }              // x names one element of the set, xs the list
while (c) { }
return x                       // no break, continue, goto

// Builtins
Load(path)                     // insert the file at path into the session; idempotent; a missing file loads nothing
                               // a markdown file over 300 lines loads by section: its headings (grep -n '^##'),
                               // its Invariants, and each section the change touches
Read(path)                     // read a file into the context
Write(path, text)              // write text into the file at path, replacing what it held
Sh(cmd)                        // run a command in the foreground; returns its output, .status its exit code
ShBg(cmd)                      // run a command in the background; the procedure resumes when it exits
parallel(a, b)                 // run the calls at once; returns their results in order
// The session's steps: each is a req of protocol llp (txt/protocol/llp/README.md), which a
// tool writes into its llp file to have the harness take the step and run the tool again
AiEval(question)               // to:model: a judgment only a model makes; returns the value the question names
Agent(brief)                   // to:agent: start a subagent in the foreground; returns its report
Invoke(tool, args)             // to:tool:<tool>: call the harness tool TOOL, a row of lltdb.tool, with args
                               // key:value; returns its result
Ask(question)                  // to:user: ask the user; returns the answer
Tell(text)                     // to:tell: write to the user
```
