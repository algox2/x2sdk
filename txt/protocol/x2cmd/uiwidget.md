## uiwidget - Return the views a widget can take, their flags, and the widgets x2ui ships


### Syntax
<a href="#syntax"></a>
```usage
uiwidget: Return the views a widget can take, their flags, and the widgets x2ui ships
Usage: uiwidget [options]
    OPTION       TYPE  DFLT  COMMENT
    -n                       Show numeric output (default: human-readable)
    -ssim                    Print raw ssim tuples instead of a table
    -help                    Display help and exit; alias -h
    -u                       Use unreliable channel (debugging)
    -count                   Show line count
    -v                       Verbose output
    -widgettype  regx  "%"   Filter by view name
```

### Description
<a href="#description"></a>
`uiwidget` returns what a program needs to build a page of x2ui.  Each
`x2uicfg.widgettype` row is a view a widget can take, such as a chart, a gauge
or a table, with a sentence on what it draws.  Each `x2uicfg.viewflag` row is a
flag that a view reads from its query line.  Each `x2uicfg.widget` row is a
widget that x2ui ships, and each `x2uicfg.widgetmetric` row is a metric that one
of those charts draws.  An AI client on `/mcp` reads them as worked examples, and
the widgets it gives compose_page carry the fields of an `x2uicfg.widget` row.

Each view prints together: the view, then its flags, then its widgets, each
followed by its metrics.  `-widgettype` selects the views by name, so
`uiwidget -widgettype:chart` prints the chart view and the charts x2ui ships.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `uiwidget`.

### REST endpoint
<a href="#rest-endpoint"></a>
`uiwidget` is answered by the process the request arrives at.

Every endpoint below takes these parameters, as URL query parameters:

| Field      | Type     | Default | Comment |
| ---------- | -------- | ------- | ------- |
| widgettype | `string` | "%"     | (regx) Filter by view name |

#### GET /api/v1/uiwidget
<a href="#get-api-v1-uiwidget"></a>

Return the views a widget can take, their flags, and the widgets x2ui ships

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/uiwidget
```
