## What each client supports
<a href="#what-each-client-supports"></a>

Every language gets the same message types, generated from one schema, so every language reads and writes the same records. The client libraries differ in how much more they do. Today C++ is the full-featured client, and every tool and sample uses it. The others can read, follow and publish, and are catching up ([Apps on X2](/txt/x2sdk/README.md#apps-on-x2) says where we are taking them).

Python has two clients, by role.  `pyx2` is the C++ library loaded into Python ([pyx2](/txt/so/pyx2/README.md)), so it carries most of what the C++ client does: it runs as a userproc over shm, and the release ships it prebuilt.  `py/x2` is the pure-Python client over TCP, on its own event loop or on asyncio, built on the same x2cli contract as the Go, Rust, TypeScript and Java clients, and one wheel of it installs anywhere.

|                                           | C++                   | TypeScript            | Go                             | Python                       | pyx2                             | Rust                                     | Java |
| ----------------------------------------- | --------------------- | --------------------- | ------------------------------ | ---------------------------- | -------------------------------- | ---------------------------------------- | ---- |
| library                                   | `cpp/lib_x2cli`       | `ts/lib_x2cli`        | `go/x2`                        | `py/x2`                      | `pyx2`                           | `rs/x2`                                  | `java/x2` |
| try it with                               | every tool and sample | `ts/x2cli`, `ts/x2ui` | `go/cmd/gox2read`, `gox2write` | `py/x2read.py`, `x2write.py` | `py/pyx2read.py`, `pyx2write.py` | `rs/x2/src/bin/rsx2read`, `rsx2write.rs` | `java/bin/x2read`, `x2write` |
| x2cli library                             | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| event loop                                | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| message structs generated from the schema | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| connect and authenticate with a token     | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| authenticate as a named user or as root   | ✓                     |                       |                                |                              | ✓                                |                                          |  |
| TLS                                       | ✓                     | wss                   |                                |                              | ✓                                |                                          |  |
| a gateway list, failing over to the next  | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| gateway policy: first, random, lb, home   | ✓                     |                       |                                |                              | ✓                                |                                          |  |
| reconnect, reopening streams and reads    | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| read a range, and follow the stream's end | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| lane publish                              | ✓                     | ✓                     | ✓                              | ✓                            | ✓                                | ✓                                        | ✓ |
| append publish: exactly-once resubmission | ✓                     |                       |                                |                              | ✓                                |                                          |  |
| key and key-range reads on an index       | ✓                     | range                 |                                | ✓                            | ✓                                |                                          |  |
| checkpoint: cut, snapshot and resume      | ✓                     |                       |                                | ✓                            | ✓                                | ✓                                        |  |
| keyed state in RocksDB, in the checkpoint | ✓                     |                       |                                |                              |                                  |                                          |  |
| shadow run against the stored output      | ✓                     |                       |                                |                              |                                  |                                          |  |
| run as a native-api userproc over shm     | ✓                     |                       | ✓                              |                              | ✓                                | ✓                                        |  |
| publish metrics                           | ✓                     |                       |                                |                              |                                  |                                          |  |
| payload schemas and Avro                  | ✓                     |                       |                                |                              | ✓                                |                                          |  |
| send cluster commands                     | ✓                     | ✓                     |                                |                              |                                  |                                          |  |

Some cells need a word.  C++ key reads are written in `x2read` and `x2cli` over
the generated query messages, and TypeScript has the range query, which x2ui
uses.  Python reads a key address with `x2.KeyRead` in `py/x2` and with
`Connector.read` in pyx2.  TypeScript connects over a WebSocket, or over TCP to a `tcp://` address,
and dials a `wss://` address over TLS.  Run `pnpm test` in `ts/x2cli` to test the TypeScript library and its
clients; it needs Node and nothing else.  Go and Rust attach over shm as a userproc but read through
the gateway even there.  Python attaches over shm through pyx2: one `pyx2.so` loads into any CPython
3.10 or later, and the release carries it beside the server binaries.  pyx2 runs the C++ client there
because the shared-memory attach needs memory fences, which pure Python lacks, so `py/x2` connects over TCP alone.
Python's event loop runs on the calling thread (`x2.run`) or on asyncio
(`x2.aio.run`), and Rust's runs blocking (`x2::run`) or on tokio
(`x2::tokio::run`, behind the crate's `tokio` feature).  After a reconnect the
app hears the reopen's `UAOpenedMsg`, which carries the eof the stream opened
again at.  A lane eof counts every writer, so a writer cannot confirm that the
stream holds all of its records.
