## acr_in: Rules
<a href="#acr_in-rules"></a>

`acr_in` answers which tables a program reads at startup, and prints their rows.
Its rules are `dev.llrule` rows (`llrule acr_in`) and the comments of its source:
`cpp/acr_in/standalone.cpp` states which schema rows a `-standalone` run prints.
Comptest `acr_in.Standalone` checks `acr_in.readback`.
