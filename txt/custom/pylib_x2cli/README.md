## pylib_x2cli - The pure-Python client of X2: the x2cli library, its loop, its tools and its tests


### Description
<a href="#description"></a>
The sources are in py/x2, the tools at the top of py/, py/test and py/examples,
with py/pyproject.toml.  Its own toolchain builds them: no build step: CPython
runs the sources.  abt builds nothing here, and the namespace carries the
sources' license. x2read.py, x2write.py and atf_x2cli.py are the Python impl's
programs that the conformance comptests drive.
