## X2 SDK: guidance for coding agents
<a href="#x2-sdk-guidance-for-coding-agents"></a>
This file guides an AI coding agent, such as Claude Code, Codex or Cursor, that
works in the X2 SDK repository.  The SDK repository carries it at the top as
`AGENTS.md`, where agents look for it.

### What this repository is
<a href="#what-this-repository-is"></a>
The X2 SDK holds what a developer needs to build an application on X2: client
libraries, the userland tools, sample applications and their documentation.
It is an openacr tree.  The ssimfiles under `data/` are the source of truth, and
`amc` generates most of the C++ from them
([/txt/openacr/README.md](/txt/openacr/README.md)).  The maintainers generate
the whole repository from their own X2 tree.

Run every command from the top directory.  `PATH` holds the relative entry
`bin`, which follows the directory you are in, so never add an absolute one.

### Building
<a href="#building"></a>
Run `ai`.  It bootstraps `abt` when it is missing and builds every C++ target,
and `bin/` links to the binaries.  `ai` exits 0 after a failed compile, so read
`n_err` on the last `report.abt` line.  A tool reported as not found is a target
that has not been built yet.

### Rules
<a href="#rules"></a>
Each tool, library and sample has a ruleset: rules to obey when you change it,
and recipes, one command per task.  A rule is a `dev.llrule` row of
`data/dev/llrule.ssim`, keyed `<ruleset>.<rule>`, and a recipe is a
`dev.llrecipe` row of `data/dev/llrecipe.ssim`; a ruleset takes the name of its
namespace (`x2cli`, `lib_x2cli`), and ruleset `sdk` covers the clients of every
language.  Before you edit a file, read the rulesets its edit loads:
`bin/llrule -path:<file>` prints them, and `bin/llrule <ruleset>` prints one.
Before the first build, read the rows of the ruleset in the two files.

Every session obeys ruleset `agents`: `bin/llrule agents` prints it in pc
([/txt/protocol/pc/README.md](/txt/protocol/pc/README.md)), and before the
first build its rules are the rows of `data/dev/llrule.ssim` keyed `agents.`.

### Where each client lives
<a href="#where-each-client-lives"></a>

| language   | library                                                                                | example                     | guide |
| ---------- | -------------------------------------------------------------------------------------- | --------------------------- | ----- |
| C++        | `cpp/lib_x2cli`                                                                        | every tool and sample       |  |
| Rust       | `rs/x2`                                                                                | `rs/x2/examples/chat.rs`    | `rs/x2/AGENTS.md` |
| Go         | `go/x2`                                                                                | `go/examples/chat`          | `go/x2/AGENTS.md` |
| Python     | `py/x2`, and `cpp/pyx2` loaded as `lib/pyx2.so`                                        | `py/examples/chat.py`       | `py/x2/AGENTS.md` |
| TypeScript | `ts/lib_x2cli`, and `cpp/napix2` loaded as `lib/napix2.so` (`ts/napix2`, `@algox2/x2`) | `ts/x2cli/examples/chat.ts` | `ts/lib_x2cli/AGENTS.md` |
| Java       | `java/x2`                                                                              | `java/examples/Chat.java`   | `java/x2/AGENTS.md` |

Every language reads and writes the same messages, because `amc` generates them
from the schema.  The C++ library is the full one, and every tool and sample
uses it.  Each of the other clients carries its own `AGENTS.md` and a chat
room example, and the example has a walk-through under `txt/x2sdk/tutorials`.

### Generated files
<a href="#generated-files"></a>
Never edit a generated file, since the next run of its generator rewrites it.
`cpp/gen`, `include/gen` and every `gen` directory under `go`, `py`, `rs`,
`ts` and `java` come from `amc`: change the ssimfile and run `amc`.  The block
of a header marked `update-hdr` comes from the sources, so change the function
and run `update-hdr`.

These files are copies, and the next export overwrites a change made to the
copy, so edit the source:

| copy                     | source |
| ------------------------ | ------ |
| `README.md`              | `txt/x2sdk/README.md` |
| `AGENTS.md`, this file   | `txt/x2sdk/AGENTS.md` |
| `llms.txt`               | `x2sdk/conf/llms.txt` |
| `go/x2/AGENTS.md`        | `txt/x2sdk/agents/go.md` |
| `rs/x2/AGENTS.md`        | `txt/x2sdk/agents/rs.md` |
| `py/x2/AGENTS.md`        | `txt/x2sdk/agents/py.md` |
| `ts/lib_x2cli/AGENTS.md` | `txt/x2sdk/agents/ts.md` |
| `java/x2/AGENTS.md`      | `txt/x2sdk/agents/java.md` |

### Documentation
<a href="#documentation"></a>
The docs are markdown under `txt/`.
[/txt/x2sdk/README.md](/txt/x2sdk/README.md) is the map of the SDK.  Four
pages list every doc by what the reader wants to do:
[getting-started.md](/txt/x2sdk/getting-started.md),
[guides.md](/txt/x2sdk/guides.md), [reference.md](/txt/x2sdk/reference.md) and
[how-x2-works.md](/txt/x2sdk/how-x2-works.md).  Each tool
has its reference in `txt/exe/<tool>/README.md`, and `txt/x2` explains X2
itself.  `abt_md` regenerates the generated sections of every page and checks
its links, so run it after you edit a doc.  A page under `txt/rule` holds only
its title in this repository.

### Samples
<a href="#samples"></a>
A sample is an ordinary target with its source in `cpp/samp_<name>`.  Its
walk-through is `txt/x2sdk/samples/samp_<name>.md`, which follows a record through the
source, and its options are in `txt/exe/samp_<name>/README.md`.  To start a
program of your own, copy the sample closest to your problem, as
[getting-started.md](/txt/x2sdk/getting-started.md#making-your-own-program-from-a-sample)
describes.
