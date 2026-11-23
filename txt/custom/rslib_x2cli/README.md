## rslib_x2cli - The Rust client of X2: the x2cli library, its loop, its tools and its tests


### Description
<a href="#description"></a>
The sources are in rs/x2, with the workspace manifest rs/Cargo.toml.  Its own
toolchain builds them: `cargo build` over the workspace in rs/.  abt builds
nothing here, and the namespace carries the sources' license. The binaries under
rs/x2/src/bin are the Rust impl's programs that the conformance comptests drive.
