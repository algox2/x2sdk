## bin/bash-indent - bash formatting with shfmt
<a href="#bin-bash-indent"></a>
`bash-indent` formats bash scripts with one `shfmt` process.  It installs `shfmt`
first if `shfmt` isn't on PATH.

    bin/bash-indent <file>...    # rewrite each file in place
    bin/bash-indent < in > out   # with no file: format stdin to stdout

A file that fails to parse stays as it was, and its error names the file and
line; the other files are still formatted, and the exit code is 1.
Pass every file of a run in one call: one process for hundreds of scripts saves seconds.
