## abt_ts - Tool to manage/compile typescript


### Syntax
<a href="#syntax"></a>
```usage
abt_ts: Tool to manage/compile typescript
Usage: abt_ts [options]
    OPTION          TYPE    DFLT    COMMENT
    -in             string  "data"  Input directory or filename, - for stdin
    -build                          typescript build
    -clean                          typescript clean
    -install                        Install dependencies of every package a run uses
    -normalize                      Install dependencies, typecheck, and lint ts/x2ui
    -indent_recent                  Indent recently modified files
    -verbose        flag            Verbosity level (0..255); alias -v; cumulative
    -debug          flag            Debug level (0..255); alias -d; cumulative
    -trace          string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                           Print help and exit; alias -h
    -version                        Print version and exit
    -signature                      Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -build -- typescript build
<a href="#-build"></a>

#### -clean -- typescript clean
<a href="#-clean"></a>

#### -install -- Install dependencies of every package a run uses
<a href="#-install"></a>

An `impl:ts` run of atf_comp or atf_x2, and an x2test step that runs a `ts/` tool
(tsclient, ui.func), install the packages themselves.  Any other test that runs
ts/x2cli's tsx or a ts/x2ui vitest suite needs `abt_ts -install` first; such a test
that ran without it prints `# exit tsx code:127`.

The SDK docs site, `ts/x2docs`, is no such package: `-normalize` installs it, runs
`astro sync` to write the types its typecheck reads into the gitignored `ts/x2docs/.astro`,
and typechecks it, and `-build` also builds it, which checks every link of `txt/x2sdk`.

#### -normalize -- Install dependencies, typecheck, and lint ts/x2ui
<a href="#-normalize"></a>

#### -indent_recent -- Indent recently modified files
<a href="#-indent_recent"></a>
