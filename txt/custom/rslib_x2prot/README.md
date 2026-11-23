## rslib_x2prot - The Rust port of lib_x2prot: schema ids, openacr layouts, stream addresses and key parts


### Description
<a href="#description"></a>
The sources are in rs/lib_x2prot.  Its own toolchain builds them: `cargo build`, as
a crate of the workspace in rs/.  The crate is named lib_x2prot, and its
functions work on the generated codecs of the crate x2gen in rs/gen, which a
caller imports directly.  abt builds nothing here, and the namespace carries the
sources' license.
