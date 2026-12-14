# AlgoX2 Homebrew tap

Homebrew formulae for [AlgoX2](https://algox2.com), the streaming data platform.
Each formula installs a release of the [X2 SDK](https://github.com/$ghrepo)
for macOS on Apple silicon.

| Formula     | Installs                                                        |
| ----------- | --------------------------------------------------------------- |
| `x2-server` | the X2 server binaries, the rows they read and example tenants |

## Install

```bash
brew tap $tap
brew trust $tap
brew install x2-server
```

Homebrew loads a formula of a third-party tap only after `brew trust` names the
tap.

Upgrade to a new release with `brew update && brew upgrade x2-server`.

## Run

X2 processes share memory through `/Volumes/shm`, and `x2sup` creates it if it is
not present.  To give it a size of your own, mount it before the first `x2sup`; set
`gb` to the size in GiB:

```bash
gb=4; disk=$$(diskutil image attach --noMount ram://$$((gb*2097152))) && newfs_hfs -v shm $$disk && diskutil mount nobrowse $$disk && chmod 1777 /Volumes/shm
```

The disk keeps the memory it has used until it is unmounted.  Unmount it with:

```bash
diskutil eject /Volumes/shm
```

The X2 tools run from the root of the release: they read `data`, start
`bin/<tool>` and write `temp/`, all in the current directory.  Make a directory
of your own that links the release's parts, and start a local instance there:

```bash
mkdir -p ~/x2 && cd ~/x2
for d in bin lib test x2 x2sdk; do ln -sfn "$$(brew --prefix x2-server)/libexec/$$d" $$d; done
ln -sfn x2/data data
x2sup -temp
```

`brew info x2-server` prints these steps for the installed version.  The
[X2 SDK](https://github.com/$ghrepo) documents the tools.

## License

The formulae in this repository are licensed under the Apache License 2.0
([LICENSE](LICENSE)).  The X2 binaries they install are licensed under the
AlgoX2 Evaluation License 1.0, in `LICENSE-server.md` of each installed
formula.  Use beyond evaluation and testing needs a commercial license from AlgoX2:
[algox2.com/contact](https://algox2.com/contact).

x2sdk -publish writes this repository from the X2 SDK release; a change made here
is replaced by the next release.
