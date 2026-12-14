## acr: Rules
<a href="#acr-rules"></a>

`acr` queries and edits the ssim database, and every other tool that changes the
schema runs it.  Its rules are `dev.llrule` rows (`llrule acr`) and the comments
of `cpp/acr/`; [/txt/exe/acr/README.md](/txt/exe/acr/README.md) gives each
option.  What follows is the design decision that the source does not state.

### An unrecognized attribute is ignored, never rejected
<a href="#an-unrecognized-attribute-is-ignored-never-rejected"></a>

A schema change removes `dmmeta.Ns.license` while `data/dmmeta/ns.ssim` still
carries `license:Apache` on every row.  If `acr` rejected an attribute that names
no field, the schema change and the rewrite of every file that holds its data
would have to land in one step.

`acr` parses a row against the current ctype and skips an attribute that names
no field.  So a tuple written under one version of a ctype loads under the
next, and a schema moves ahead of the files that hold its data.  `acr.unknownattr` keeps this behavior.

The imperfection is that a dead attribute stays invisible.  `acr -check % -x`
and `amc` pass, and `acr ns:abt` prints the row without the attribute, while the
file still carries the value.  `bin/normalize` reports it as a `normalize_acr`
diff, one full pipeline later.  `acr.delfield` gives the rewrite step.

### Query and edit details
<a href="#query-and-edit-details"></a>

Facts the rows leave out:

- `acr.pattern`: `acr ns:acr%` also selects acr_ed, acr_in and acr_my.
- `acr.dot`: `-check` over `'(dev.target|dev.targdep)'` passes with records:0.
- `acr.cascade`: comptest `acr.CascDel2` covers it.
- `acr.printorder`: a self-reference is ignored; rows follow `dmmeta.ssimsort`
  (comptest `acr.SelfRefOrder`).
- `acr.renamessimfile`: by hand the order is the key field, the ssimfile with
  `-g -x`, the ctype, amc.
- `acr.insert`: `bin/normalize` reports a hand-placed row as `normalize_acr`.
- `acr.check`: `acr_ed -write` runs amc itself only for an action with needamc:Y.
