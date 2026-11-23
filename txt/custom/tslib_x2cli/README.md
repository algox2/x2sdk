## tslib_x2cli - The TypeScript client of X2: the x2cli library, its loop, its tools and its tests


### Description
<a href="#description"></a>
The sources are in ts/lib_x2cli, and the tools and tests of ts/x2cli.  Its own
toolchain builds them: `abt_ts -normalize`, which installs the packages and
typechecks them.  abt builds nothing here, and the namespace carries the
sources' license. tsx2read.ts, tsx2write.ts and atf_x2cli.ts are the TypeScript
impl's programs that the conformance comptests drive.
