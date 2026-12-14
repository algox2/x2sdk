## lib_json - Full json support library
<a href="#lib_json"></a>

lib_json reads a JSON text into a tree of nodes (`JsonParse`) and prints a tree or a value as
JSON.  The scan (`lib_json.FScan`) reads a whole JSON text in one pass with no tree, for a
reader that walks the text itself, such as `lib_pb::JsonToPbuf`: `ScanStart` starts it, the
caller steps with `ScanTake`, `ScanSepMaybe`, `ScanKey`, `ScanScalar` and `ScanSkip`, and
`ScanDoneMaybe` says whether the whole text read with no fault.  Strings, escapes, numbers and
words read as `JsonParse` reads them; a key with no escape reads as a view into the text.
