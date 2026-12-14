## lib_x2s3 - S3 archive: key naming, manifest, object listing and requests


### Overview
<a href="#overview"></a>
An x2 archive in an S3 bucket is, per stream, one manifest object and a run of
batch objects.  lib_x2s3 is the one definition of that layout.
[x2s3](/txt/exe/x2s3/README.md) writes an archive through it and
`x2s3read` reads one, so neither tool spells the
convention itself and the two cannot drift apart.

The library covers five things.  It names the keys: a stream's manifest, a
stream's object starting at a given seq, and the prefix the two share.  It
writes and reads the manifest body.  It performs the requests, signed with
SigV4, checksummed on the way up, and retried when S3 answers that it is busy.
It uploads an object as the caller writes it, in the background of the
caller's main loop ([Upload](#upload)).  And it lists, deletes and aborts the keys of
a scope ([Maintenance](#maintenance)).

### Maintenance
<a href="#maintenance"></a>
A scope is a key prefix, or a stream: its objects and its manifest, never the keys of a
stream whose name extends it (`KeyInQ`).  `ListPrefix` fills `_db.object` with the
objects of a scope, and `DeleteObjects` deletes them.  `ListUploads` fills
`_db.pending` with the unfinished multipart uploads of a scope, and `AbortUploads`
hands those that began before a given time to the upload machine, whose aborts the
caller's steps then run.  The upload listing names no prefix to
S3, since minio applies one only when it is a whole key, and keeps the scope on its own
side.  `UploadForget` hands one listed upload to the [Upload](#upload) machine, which
aborts it with its own retries; x2s3 uses it at start.

### Configuration
<a href="#configuration"></a>
The fields on `lib_x2s3::_db` are the configuration: bucket, region, endpoint
override, the host:port to dial in its place (`s3_connect`), key prefix, whether to
use TLS, the retry budget, the listing page size and the credential file.  A tool fills them from its own command line and calls `Init` once,
which normalizes the key prefix and fills in what the tool left unset.  The
library takes no command line of its own, so the two tools can spell their
options differently while meaning the same thing.

Credentials are `AWS_ACCESS_KEY_ID`, `AWS_SECRET_ACCESS_KEY` and
`AWS_SESSION_TOKEN`.  With `credfile` set, `Init` reads the key pair once from that
file under the home directory into `_db`, and returns false when the file sets no
pair or sets a session token, which a file never holds.  Otherwise a
request reads all three from the environment as it is set up.  They never
appear in a process's argv.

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

### Upload
<a href="#upload"></a>
An upload (`lib_x2s3.FUpload`) writes one object to one key while the caller's
main loop runs.  The caller writes into the upload, and the library sends what
it holds to S3 in parts, retries each request that fails, and tells the caller
once the object is at its key.  Nothing is on disk behind an upload, so a slow
bucket costs memory.  x2s3 writes each batch of a stream and each manifest
through an upload.

The caller drives an upload with these functions:

| Function            | Effect |
| ------------------- | ------ |
| `UploadOpen`        | Make an upload of a key |
| `UploadGzip`        | Compress the bytes `UploadWrite` takes with gzip at a level |
| `UploadParquet`     | Make a `lib_parquet` file the object; the upload frees it |
| `UploadWrite`       | Append bytes to the object |
| `UploadAddRowMaybe` | Add one Avro body to the Parquet file as a row |
| `UploadRowBegin`    | Begin a Parquet row whose values a walk sends as events |
| `UploadRowEnd`      | End the row `UploadRowBegin` began; keep it or cut it |
| `UploadHold`        | Keep the upload from S3, or let it go |
| `UploadClose`       | Write the end of the object; false when it holds no byte |
| `UploadAbort`       | Let the upload go; its done hook is never called |
| `HeldNbyte`         | Bytes every upload holds in memory |

- A part is the body of one request.  The upload seals the part it fills once it
  holds `_db.part_nbyte`, and only when no earlier part waits to go, so a slow
  bucket grows the part and does not multiply parts.  S3 refuses a part under 5
  MiB that is not the last, at the end; the caller checks the size first.
- The upload picks its requests itself.  An upload that closes with one part and
  no multipart upload begun sends the object as one PUT; an upload whose first
  part goes before it closes sends a multipart upload.  A small object costs one
  request, and a large one is never held whole.
- A Parquet object holds the rows of one `lib_parquet` file.  Its rows wait in
  the column buffers until they hold `_db.group_nbyte`, and then go onto the
  filling part as one row group, so the file holds at most a row group and one
  row.  A part holds whole row groups: a row group larger than a part makes a
  larger part.  The caller adds the footer's key-value pairs with
  `lib_parquet::AddKv` before `UploadClose`.
- `UploadClose` writes the rest of the rows and the footer, or the gzip trailer.
  An upload that then holds no byte, such as a Parquet file that took no row, is
  freed at once and sends nothing.
- A held upload takes writes and sends nothing.  x2s3 holds every batch of a
  stream but the oldest, so the stream's objects land in order.
- `nbyte` is the size of the object so far as stored; held Parquet rows count at
  the size of their column buffers.  x2s3 closes a batch at `-batch_mb` by it.

The `done` hook fires once, from the step `zd_upload_done`, when the upload
settles.  `upstate` holds the outcome:

| upstate   | Meaning |
| --------- | ------- |
| `land`    | The object is at its key (`landed`) |
| `lost`    | S3 lost the multipart upload (`NoSuchUpload`, `InvalidPart`) |
| `refused` | S3 refused a request for good, logged as `lib_x2s3.upload_refused` |

- After `lost`, the caller writes the object again.  A PUT is never lost.
- A refused request is an HTTP 4xx answer that a retry does not change, such as
  a 403 for wrong keys or a 404 `NoSuchBucket`.  The caller decides what follows:
  it ends with a named error, or writes the object again later.
- A request that fails in any other way (no answer, a 5xx, a 408, a 429, a 400
  `RequestTimeout`) backs off and goes again, logged as `lib_x2s3.s3_failed`.

The library releases the upload after the hook, so the caller drops its pointer
in the hook.  The `h_release` hook fires each time a landed part frees its bytes,
so a caller that bounds its memory (x2s3's `-queue_mb_total`) learns of the room
at once.

An upload that no owner wants (settled other than landed, or let go with
`UploadAbort`) and that began a multipart upload sends AbortMultipartUpload,
retried up to `_db.retry_max` attempts, and is freed once S3 holds no multipart
upload under its id.  Only an abort that S3 refuses or that spends its attempts
(`lib_x2s3.abort_failed`), and the multipart uploads of a process that died,
leave parts in the bucket until the next x2s3 start, `x2s3read -abort` or a
lifecycle rule of the bucket removes them.
