## Serving the UI
<a href="#serving-the-ui"></a>

X2's UI is a web page that shows an instance's streams, its nodes and its
traffic.  `x2ui` serves the page for one instance.  It reads the instance's
gateways from `x2cfg`, starts nginx on port 3000, and nginx serves the page
and relays the page's requests to the gateways.  The terminal that started
the page shows a sign-in link, `http://localhost:3000/#token=<token>`, and the
page opened at it signs in as the instance's `ui` user.

This guide serves the page in the SDK image, on a Linux host, and beside an
instance that already runs.  [Configuring x2ui](/txt/x2/x2ui.md) says which
clusters the page offers, and `x2ui -help` lists its options.

### In the SDK image
<a href="#in-the-sdk-image"></a>

The image holds the built page and nginx.  The quick start's `x2sdk-start` maps
port 3000.  In the image's shell, start the instance with `-ui`:

```bash
bash <(curl -fsSL https://raw.githubusercontent.com/algox2/x2sdk/main/x2sdk/bin/x2sdk-start)
x2sup -temp -daemon -ui
```

Once the instance is ready, the supervisor starts `x2ui` and prints its
sign-in link:

```
x2sup.ui_ready  signin:"http://localhost:3000/#token=<token>"
```

Open it in a browser on your host.  The supervisor stops `x2ui` with the
instance.

`x2sdk-start` prints the `docker run` line it runs, and the comment at the top of
`x2sdk/bin/x2sdk-start` says why it needs each of its
settings.

### On a Linux host
<a href="#on-a-linux-host"></a>

Each GitHub release carries an `x2-ui` tarball per platform, with the built page
and the programs that serve it.  Unpack it over the tree that the `x2sdk` and
`x2-server` tarballs made, as
[Starting a local X2](/txt/x2sdk/guides/local.md#starting-a-local-x2) describes:

```bash
gh release download <version> -R algox2/x2sdk -p 'x2-ui-*Linux-x86_64.tar.gz' -D ..
tar -xzf ../x2-ui-<version>.Linux-x86_64.tar.gz
```

The page needs nginx 1.19.5 or later, which no tarball holds.
`bin/x2sdk-prereq` installs nginx 1.27.0, and the apt package of Ubuntu 24.04
is recent enough: `sudo apt-get install nginx`.  Then start the instance with
the page:

```bash
x2sup -temp -daemon -ui
```

To serve the page on another port, start the instance without `-ui` and run
`x2ui -port:<port>` in the same tree.

### Beside an instance that already runs
<a href="#beside-an-instance-that-already-runs"></a>

`x2ui` finds an instance the way `x2cli` does: the one `-initdir` names, else
the one that the last `x2sup -temp` started.  It serves the page until you stop
it:

```bash
x2ui -initdir:temp/sdk
```

The `x2-ui` image runs `x2ui` alone, for an instance whose directory you mount
at `/instance`.  A local instance's gateways listen on the host, so run the
image on the host's network:

```bash
docker run --rm --network host -v $PWD/temp/sdk:/instance ghcr.io/algox2/x2-ui:latest
```

### Signing in
<a href="#signing-in"></a>

The sign-in link carries the instance's `ui` token after `#token=`.  A browser
sends no fragment to the server, and the page removes it from the address bar
and keeps the token in the tab's storage.  When the tab holds a token pasted
into the connect form for that cluster, the page asks before the link's token
replaces it.  `x2sup`, `x2ui` and the dev launcher
print the link on a terminal, and the bare address to a log.  `x2cfg -initdir:<dir>
-token -user:ui` prints the token again.  A page opened at the bare address
reads as anon.  To sign in as another user, paste that user's token into the
page's connect form.  `x2cfg -token` on the instance's host prints the
instance's tokens.

<!-- TODO: serving the page for a deployed cluster, once "Deploying your first cluster" in the README has its commands -->
