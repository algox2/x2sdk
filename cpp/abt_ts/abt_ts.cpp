// Copyright (C) 2025-2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: abt_ts (exe) -- Tool to manage/compile typescript
// Exceptions: yes
// Source: cpp/abt_ts/abt_ts.cpp
//

#include "include/algo.h"
#include "include/algo.h"
#include "include/abt_ts.h"

// Return whether the tree holds the TypeScript package of directory PKGDIR, which its
// package.json says.  The x2sdk-full tree has ts/x2ui/dist and the x2-ui release's
// nginx config, so its ts/x2ui exists and holds no package.
static bool TsPackageQ(strptr pkgdir) {
    return algo::FileQ(algo::DirFileJoin(pkgdir, "package.json"));
}

// -----------------------------------------------------------------------------
// Return the directory of each sample page the tree holds, separated by spaces.
// A sample page is a package ts/samp_<name>, which x2ui's relay serves at
// /demo/<name>/ from its build, so a new page needs no edit here.
static tempstr GetPagedirList() {
    tempstr ret;
    ind_beg(algo::Dir_curs, entry, "ts/samp_*") {
        if (TsPackageQ(entry.pathname)) {
            ret << " " << entry.pathname;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------
// Run pnpm with the arguments ARGS in each directory of PKGDIR_LIST, separated by
// spaces, in its order.  A package the tree lacks is passed over: a tree that the
// X2 SDK unpacks into holds ts/x2cli and the sample pages, and no x2ds or x2ui.
static void PnpmEach(strptr pkgdir_list, strptr args) {
    ind_beg(algo::Word_curs, pkgdir, pkgdir_list) {
        if (TsPackageQ(pkgdir)) {
            prlog("abt_ts: pnpm " << args << " in " << pkgdir);
            SysCmd(tempstr() << "pnpm -C " << pkgdir << " " << args, FailokQ(false));
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

void abt_ts::Main() {
    int action=0;
    if (_db.cmdline.clean) {
        prlog("abt_ts: clean");
        prlog("remove node_modules from each ts/ package");
        SysCmd("rm -rf ts/*/node_modules",FailokQ(false));

        prlog("remove pnpm cache");
        SysCmd("rm -rf ~/.pnpm* ~/.config/pnpm ~/.cache/pnpm || true",FailokQ(false));
        // this is suspected to slow down next compile , but av found no evidence of that (about 1.5m either way)
        SysCmd("rm -rf ~/.local/share/pnpm/store || true",FailokQ(false));
        action++;
    }
    if (_db.cmdline.build) {
        _db.cmdline.normalize=true;
    }
    if (_db.cmdline.normalize) {
        _db.cmdline.install=true;
    }
    // x2ds goes before x2ui, which depends on it.  The SDK docs site (ts/x2docs) joins only
    // the checks: no run reads it, and its install is the largest of the tree.
    tempstr pkgdir_list = tempstr() << "ts/x2ds ts/x2ui ts/x2cli ts/x2tfstate" << GetPagedirList();
    if (_db.cmdline.normalize) {
        pkgdir_list << " ts/x2docs";
    }
    // -install alone readies the packages for a run (an impl:ts test); -normalize adds the typecheck
    if (_db.cmdline.install) {
        PnpmEach(pkgdir_list, "--silent install --force");
        action++;
    }
    if (_db.cmdline.normalize) {
        // The SDK docs site's tsconfig includes the types astro generates into the gitignored
        // ts/x2docs/.astro, which a clean checkout lacks; astro sync writes them
        PnpmEach("ts/x2docs", "--silent exec astro sync");
        PnpmEach(pkgdir_list, "exec tsc --noEmit");
        // x2ui's lint holds the folder order of ts/x2ui/src and refuses an unused local (llrule x2ui.folder)
        PnpmEach("ts/x2ui", "exec eslint .");
        action++;
    }
    if (_db.cmdline.indent_recent) {
        prlog("abt_ts: indent");
        // Re-indent the .ts files under ts/x2ui touched in the previous commit, with x2ui's
        // local prettier.  Each package owns its own formatting, so skip files outside it.
        SysCmd("git diff --name-only HEAD^ HEAD \\*.ts | grep '^ts/x2ui/' | sed 's|^ts/x2ui/||' | xargs -r -L20 bash -c '(cd ts/x2ui && pnpm exec prettier --write \"$@\")' _",FailokQ(true));
        SysCmd("(cd ts/x2ui && pnpm exec prettier --write . --log-level silent)",FailokQ(false));
        SysCmd("(cd ts/x2ds && pnpm exec prettier --write . --log-level silent)",FailokQ(false));
        action++;
    }
    // -build adds the bundles of x2ui and each sample page to -normalize; a tree without the
    // x2ui package builds the sample's bundle alone.  It also builds the SDK docs site
    // (ts/x2docs), whose build checks every link of txt/x2sdk, so a broken link in the
    // SDK's markdown fails the build that brought it.
    if (_db.cmdline.build) {
        PnpmEach(tempstr() << "ts/x2ui ts/x2docs" << GetPagedirList(), "build");
        action++;
    }
    vrfy(action>0,"nothing to do");
}
