## x2db - General x2db tables


### x2db.cfgkey
<a href="#x2db-cfgkey"></a>

An environment's file, the one `x2topo -cfg` reads and `x2topo -printcfg` writes, is one map: a
name, three networks, a list of hosts, and topology attributes.  This table
holds the keys the file has of its own, one row each, naming the ssim field
the file reads and writes.  Seven rows: `name`, `networks.net` for the subnet
of `ctrl`, `int` or `ext`, `networks.int.kind`, `networks.ext.kind`, `disks.commit` for the
commit volumes, and `nodes.host` and `nodes.name` inside a node.  Every other key of the file is a topology
attribute spelled by its own name, so `npart: 16` is `x2db.Topo.npart`, and
the table needs no row for it.
`x2topo` reads the file.

### x2db.diag
<a href="#x2db-diag"></a>

One row per diagnostic of the `x2diag` tool.  The
table is compiled into x2diag (gstatic), and each row is bound to one
hand-written diagnostic function through a hook; x2diag's positional
argument is a regx over this table's keys.  The `triage` row runs the
standard sequence of the others and names the problem.

### x2db.intkind
<a href="#x2db-intkind"></a>

The int network of a topology is one of a few kinds: InfiniBand with
multicast groups, Ethernet with multicast groups, Ethernet with one unicast
send per receiver, and the two loopback forms a topology on one host uses.
`x2db.Topo` records the kind as two fields, `nettype` and `mc`, and this
table names each pair, so a file says `int: ib_mcast` where the row says
`nettype:ib mc:Y`.  `eth_unicast` is the default, the one that runs on any
Ethernet.

### x2db.topoattr
<a href="#x2db-topoattr"></a>

A topology carries several dozen settings.  An operator who reads one wants
three things: its value, what it does, and whether changing it would do
anything.  The `x2db.Topo` record answers only the first.  This table answers
the other two, one row per field of that record, and `topo` prints them side by
side.

The `kind` column answers "would changing this do anything".  The answer turns
on one moment in the life of a process: the first turn of its main loop.

A process starts by replaying a genesis file that only `x2fs -create` writes.
The live `/sys/cmd` is a separate store, and that is where a `topo -update`
record lands.  A process receives that store over the fabric, and the first of
those records arrives once its main loop is already turning.  Every value the
process converts before that moment therefore comes from the genesis, on every
start, forever.

A **shape** setting is fixed at genesis.  Either `x2topo` computed the topology
from it — placing partitions, sizing each process's memory reservation, picking
interfaces — or a process converts it during startup, ahead of the main loop.
The two causes differ and the consequence is the same: a change to the record
reaches nothing, and the value moves only by recreating the filesystem with
`x2fs -create -topo_opts`.

A **boot** setting is read after the main loop is turning, at the moment some
object is made — a stream resolving its committer, a store opening.  A change
reaches the objects made after it and leaves the existing ones alone, so the
cluster holds both values at once.  A restart does not settle that, because at
restart the objects are made during replay, before the record arrives, and they
take the genesis value again.

A **live** setting is read wherever the decision it governs is taken — every
send, every retention sweep.  A change takes effect as soon as the record
applies, with no restart.

Reading the field at the decision is not enough to make a setting live.  The
read has to happen after the record could have changed.  A committer re-reads
`cmtsegmb` from the record at every store open, and still writes genesis-sized
segments, because it opens its stores while replaying the log that carries the
change.

The rows are compiled into every binary through `dmmeta.gstatic`, not shipped in
the genesis.  A setting's class follows the read sites in the code, and those
move with the build, so each binary reports what its own code does, and a
cluster part-way through an upgrade answers correctly for every build it runs.

The `comment` is the field's own description, in the wording and the style
`dmmeta.field:x2db.Topo.%` already uses: units named, sentinel values spelled out
as `(0=unlimited)`, a semicolon before the qualifier.  It is copied rather than
paraphrased, because a paraphrase drifts and the reader has no way to tell which
of the two is current.  No process holds `dmmeta.field`, so a row here is the
only description that reaches an operator, and a new setting owes both.  The
row says nothing about where the value is consumed — that is what `kind` is for,
and a comment repeating it says the same thing twice.

Two checks keep the table honest.  `dmmeta.ssimreq` requires a row for every
`x2db.Topo` field, and refuses a row that names no field, so a setting nobody
classified fails the build instead of printing with a blank class.  A shape setting is
refused twice over: it carries no `topo -update` option, and the update path
refuses an attribute whose row reads `shape`.

### x2db.topovol
<a href="#x2db-topovol"></a>

The commit volumes a topology's nodes write to, one row per topology and
volume, keyed `<topo>/<vol>`.  A volume is a row of `x2rdb.vol`, a
filesystem label at data-center scope, and a node's storage rows are the
named volumes its host mounts under that label, one row each.  The rows live
in the inventory dataset beside `x2db.topoenv`, since an operator names them;
`x2topo -cfg` writes them from the file's `disks.commit`, and `x2topo`
reads them when it derives the allocation.

### x2db.verdict
<a href="#x2db-verdict"></a>

One row per problem the `x2diag` tool can name.
A diagnostic run usually raises several findings at once — a node that is
down also fails its partitions, which also parks their publishes — and the
report closes with one of them, because naming the parked publish would send
the reader to the publish path when the answer is the node.  This table
records which problem to name.

A row carries a trigger, a rank, and the sentence the report prints, which
is the row's own comment: a verdict is one statement about the cluster, and
a second field beside the comment would be the same statement twice.  The
trigger is `code`, a sql regx matched against the name of every finding the
run raised, and `andcode`, a second expression of the same form that must
also match when it is present; a row fires when every expression it carries
matches something.  The regx
form is what lets one row stand for a set of findings that mean the same
thing to the reader, such as a node recorded down and a node recorded
suspect.  `rank` orders the rows, most specific first, and the lowest-ranked
row that fires is the verdict; the table is stored in rank order, so it
reads top to bottom as the reduction runs.

The last row is ranked far below the rest and triggers on any finding at
all, so a condition no rule above names still reports as an anomaly rather
than as silence.  A run that raised no finding matches no row, which is the
one verdict the table does not hold: every trigger is a statement about a
finding, and there is none to make a statement about.
