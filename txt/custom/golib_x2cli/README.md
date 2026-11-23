## golib_x2cli - The Go client of X2: the x2cli library, its loop, its tools and its tests


### Description
<a href="#description"></a>
The sources are in go/x2, go/internal, go/cmd and go/examples, with go/go.mod.
Its own toolchain builds them: `go build` and `go test`, run from go/.  abt
builds nothing here, and the namespace carries the sources' license. The tools
under go/cmd are the Go impl's programs that the conformance comptests drive.
