## lib_x2s3 - S3 archive: key naming, manifest, object listing and requests


### Overview
<a href="#overview"></a>
An x2 archive in an S3 bucket is, per stream, one manifest object and a run of
batch objects.  lib_x2s3 is the one definition of that layout.
[x2s3](/txt/exe/x2s3/README.md) writes an archive through it and
`x2s3read` reads one, so neither tool spells the
convention itself and the two cannot drift apart.

The library covers three things.  It names the keys: a stream's manifest, a
stream's object starting at a given seq, and the prefix the two share.  It
writes and reads the manifest body.  And it performs the requests, signed with
SigV4, checksummed on the way up, and retried when S3 answers that it is busy.

### Configuration
<a href="#configuration"></a>
The fields on `lib_x2s3::_db` are the configuration: bucket, region, endpoint
override, key prefix, whether to use TLS, the retry budget, and the listing
page size.  A tool fills them from its own command line and calls `Init` once,
which normalizes the key prefix and fills in what the tool left unset.  The
library takes no command line of its own, so the two tools can spell their
options differently while meaning the same thing.

Credentials are read from `AWS_ACCESS_KEY_ID`, `AWS_SECRET_ACCESS_KEY` and
`AWS_SESSION_TOKEN` in the environment at the moment a request is set up.  They
never travel through a field and never appear in a process's argv.

### Key layout
<a href="#key-layout"></a>
Every key of a stream begins with the configured prefix, the stream's name
without its leading slash, and a dash.  The manifest is that prefix followed by
`manifest.json`, and an object is that prefix followed by the seq it begins at,
zero-padded to twenty digits, and the record format's extension.

The padding is what makes the layout readable.  S3 returns keys in
lexicographic order, and a fixed-width seq makes lexicographic order seq order,
so a listing arrives sorted and the object holding a given seq is found without
opening any of them.  Reading the seq back out of a key is also how a listing
tells an object from the manifest that shares its prefix: the manifest's name
carries no seq.
