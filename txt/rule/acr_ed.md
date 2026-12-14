## acr_ed: Rules
<a href="#acr_ed-rules"></a>

`acr_ed` edits the schema by printing an `acr` script, and runs it with
`-write`.  Its rules are `dev.llrule` rows (`llrule acr_ed`) and the comments of
`cpp/acr_ed/`; [/txt/exe/acr_ed/README.md](/txt/exe/acr_ed/README.md) gives each
option and worked examples.  What follows are the design decisions that the
source does not state.

### acr_ed writes a script; it does not edit anything itself
<a href="#acr_ed-writes-a-script-it-does-not-edit-anything-itself"></a>

An agent asks `acr_ed` to delete a field and wants to know which files change
before any file does.  An action that reached into the database in C++ and wrote
the file itself would answer that only after the fact.

So every action is a list of `acr` commands, and `acr` has no dependency on
`acr_ed`.  Without `-write` the reader checks the edit, and sees the structure before
it runs, since `acr_ed` appends `amc_vis`'s drawing of the registered ctypes to
the heredoc (`acr_ed.vis`); with `-write` the same script runs.  The imperfection is that the script is a transaction only in the
weak sense of `set -e`: a failure in its second command leaves the tree as the
first command left it.  To see the generated code an action produces, run it
with `-write` in a sandbox: `sandbox acr_ed -reset -diff -- acr_ed <args> -write`
prints the diff.

### A schema edit carries its data consequence
<a href="#a-schema-edit-carries-its-data-consequence"></a>

`acr` ignores an attribute that names no field
([/txt/rule/acr.md](/txt/rule/acr.md)), so a field deleted from the schema
leaves its values in the ssimfile, and `acr -check` and `amc` pass over them.
`bin/normalize` reports them as a `normalize_acr` diff one pipeline later, as a
change unrelated to the edit that caused it.

So the action finishes the edit: it names the files whose contents the schema
change alters, and its script rewrites them after the schema change.  A new
action is judged the same way (`acr_ed.finished`).

`Rename_Field` emits no rewrite, because `acr` renames the column itself
(`acr_ed.renamefield`).  `Delete_Field` rewrites each ssimfile `StoresCtypeQ`
finds, and no ssimfile ctype has a Base today (`acr_ed.base`).
Renaming `dev.Htmlentity.code` to `codepoint` rewrites `dev.htmlentity` beside
`field.ssim` and `funique.ssim` in one `acr` run, and a second
`acr 'dev.htmlentity:%' -write` reports `n_file_mod:0`.  That pass reaches the
ssimfile of the ctype in the new pkey alone, which is why a rename that moves a
field between ssim-backed ctypes is refused: the old table would keep a column
that no field claims.

### Reftype prefixes
<a href="#reftype-prefixes"></a>

`acr fprefix` lists the reftype prefixes (`acr_ed.reftype`): `ind_` Thash, `cd_`
Llist, `p_` Upptr, `c_` Ptrary or Ptr, `bh_` Bheap, `tr_` Atree.
