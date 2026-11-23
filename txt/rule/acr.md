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
next, and a schema moves ahead of the files that hold its data.  A `-write`
drops the attribute silently and exits 0.

The imperfection is that a dead attribute stays invisible.  `acr -check % -x`
and `amc` pass, and `acr ns:abt` prints the row without the attribute, while the
file still carries the value.  `bin/normalize` reports it as a `normalize_acr`
diff, one full pipeline later.  So a schema change that removes a field also
rewrites the files of its ctype (`acr '<ssimfile>:%' -write -print:N`), and
`acr_ed -del -field ... -write` does that step itself.
