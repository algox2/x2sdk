// Copyright (C) 2026 AlgoX2 Corp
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
// Target: ainst (exe) -- Install third-party software described by dev.extpkg
// Exceptions: yes
// Source: cpp/ainst/langfuse.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Build the Langfuse web and worker from the release source, as that release's web and
// worker Dockerfiles build them, and lay them out under /opt/langfuse/<version>: web/
// holds the Next.js standalone server with the Prisma schema and the ClickHouse
// migrations, which web/entrypoint.sh applies before it starts the server; worker/ holds
// the production deploy of the worker.  /opt/langfuse/current names the version.
// The build runs on the nodejs and rust packages (the worker's @langfuse/native addon), with
// the pnpm the source's engines.pnpm names, put first on PATH, and turbo from the source's
// own lockfile.  The web entrypoint runs the prisma and golang_migrate packages.  pnpm
// install downloads the locked dependencies, as mvn does in the openmessaging build.
void ainst::extpkg_langfuse(ainst::FExtpkg &extpkg) {
    tempstr opt;
    opt<<"/opt/langfuse/"<<GetExtpkgVersion(extpkg);
    AddStage(extpkg,tempstr()<<"dir=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"src")<<")/langfuse-"<<GetExtpkgVersion(extpkg));
    AddStage(extpkg,"lf_path=\"$PATH\"");
    AddStage(extpkg,"export CI=true NEXT_TELEMETRY_DISABLED=1 DOCKER_BUILD=1 NEXT_MANUAL_SIG_HANDLE=true pnpm_config_verify_deps_before_run=false");
    // the pnpm package can be older than the source's pin, which its workspace file needs,
    // so a scratch prefix holds the pinned pnpm, first on PATH for turbo's runs as well
    AddStage(extpkg,"pnpm_ver=$(node -p \"require('$dir/package.json').engines.pnpm\")");
    AddStage(extpkg,"[[ $pnpm_ver =~ ^[0-9.]+$ ]] || { echo \"ainst.langfuse  error:no_engines_pnpm\" >&2; exit 1; }");
    AddStage(extpkg,"pnpm_dir=$(ainst_tmpdir)");
    AddStage(extpkg,"npm install -g --prefix \"$pnpm_dir\" \"pnpm@$pnpm_ver\"");
    AddStage(extpkg,"export PATH=\"$pnpm_dir/bin:$PATH\"");
    AddStage(extpkg,"[[ $(pnpm --version) == \"$pnpm_ver\" ]] || { echo \"ainst.langfuse  error:pnpm_version\" >&2; exit 1; }");
    AddStage(extpkg,"(cd \"$dir\" && pnpm install --frozen-lockfile)");
    // the web Dockerfile removes the middleware, which serves the cloud deployment alone
    AddStage(extpkg,"rm -f \"$dir/web/src/middleware.ts\"");
    AddStage(extpkg,"(cd \"$dir\" && NODE_OPTIONS=--max-old-space-size-percentage=75 pnpm exec turbo run build --filter=web... --filter=worker...)");
    // a rerun lays the tree out from empty, since cp -R nests into a directory that exists
    AddStage(extpkg,tempstr()<<"rm -rf \"$(ainst_root "<<opt<<")\"");
    // web: the layout of the web image's /app
    AddStage(extpkg,tempstr()<<"ainst_mkdir "<<opt<<"/web/web/.next");
    AddStage(extpkg,tempstr()<<"ainst_mkdir "<<opt<<"/web/packages/shared/scripts");
    AddStage(extpkg,tempstr()<<"web=$(ainst_root "<<opt<<"/web/.)");
    // the web Dockerfile writes the ClickHouse migrations out before it copies them
    AddStage(extpkg,"(cd \"$dir\" && node ./packages/shared/clickhouse/scripts/prepare-migrations.mjs materialize ./packages/shared/clickhouse/migrations)");
    AddStage(extpkg,"cp -R \"$dir/web/.next/standalone/.\" \"$web/\"");
    AddStage(extpkg,"cp \"$dir/web/next.config.mjs\" \"$dir/web/package.json\" \"$web/\"");
    AddStage(extpkg,"cp -R \"$dir/web/.next/static\" \"$web/web/.next/static\"");
    AddStage(extpkg,"cp -R \"$dir/web/public\" \"$web/web/public\"");
    AddStage(extpkg,"cp -R \"$dir/packages/shared/prisma\" \"$dir/packages/shared/clickhouse\" \"$web/packages/shared/\"");
    AddStage(extpkg,"cp \"$dir/packages/shared/scripts/cleanup.sql\" \"$web/packages/shared/scripts/\"");
    // up.sh is a bash script, and the entrypoint runs it with sh, which is busybox in the
    // upstream image and dash here; the guard fails the build when upstream changes that line
    AddStage(extpkg,"sed 's|sh ./clickhouse/scripts/up.sh|bash ./clickhouse/scripts/up.sh|' \"$dir/web/entrypoint.sh\" >\"$dir/web/entrypoint.bash\"");
    AddStage(extpkg,"grep -q '^ *bash ./clickhouse/scripts/up.sh' \"$dir/web/entrypoint.bash\" || { echo \"ainst.langfuse  error:no_up_sh_call\" >&2; exit 1; }");
    AddStage(extpkg,"install -m 755 \"$dir/web/entrypoint.bash\" \"$web/web/entrypoint.sh\"");
    // worker: the production deploy, with the build's generated Prisma client, which the
    // deploy does not carry
    AddStage(extpkg,tempstr()<<"ainst_mkdir "<<opt<<"/worker");
    AddStage(extpkg,tempstr()<<"wrk=$(ainst_root "<<opt<<"/worker/.)");
    AddStage(extpkg,"(cd \"$dir\" && pnpm --filter worker deploy --prod \"$wrk/worker\")");
    // the deploy copies the entrypoint without its mode, which the worker Dockerfile sets
    AddStage(extpkg,"chmod 755 \"$wrk/worker/entrypoint.sh\"");
    // the tree holds several @prisma/client copies, and only the generated one's .prisma
    // holds schema.prisma; the worker Dockerfile builds the worker alone, with one copy
    AddStage(extpkg,"src_schema=$(find \"$dir/node_modules/.pnpm\" -path '*/node_modules/.prisma/client/schema.prisma' | head -n 1)");
    AddStage(extpkg,"src_client=${src_schema:+$(dirname \"$(dirname \"$(dirname \"$src_schema\")\")\")/@prisma/client}");
    AddStage(extpkg,"dst_client=$(find \"$wrk/worker/node_modules/.pnpm\" -path '*/node_modules/@prisma/client' -type d | head -n 1)");
    AddStage(extpkg,"if [[ -z $src_client || -z $dst_client ]]; then echo \"ainst.langfuse  error:no_prisma_client\" >&2; exit 1; fi");
    AddStage(extpkg,"rm -rf \"$dst_client\" \"$(dirname \"$(dirname \"$dst_client\")\")/.prisma\"");
    AddStage(extpkg,"cp -R \"$src_client\" \"$dst_client\"");
    AddStage(extpkg,"cp -R \"$(dirname \"$(dirname \"$src_client\")\")/.prisma\" \"$(dirname \"$(dirname \"$dst_client\")\")/.prisma\"");
    AddStage(extpkg,tempstr()<<"chmod -R a+rX \"$(ainst_root "<<opt<<")\"");
    AddStage(extpkg,tempstr()<<"ln -sfn "<<opt<<" \"$(ainst_root /opt/langfuse/current)\"");
    // the packages installed next in this shell see the PATH and flags of before
    AddStage(extpkg,"export PATH=\"$lf_path\"");
    AddStage(extpkg,"unset CI NEXT_TELEMETRY_DISABLED DOCKER_BUILD NEXT_MANUAL_SIG_HANDLE pnpm_config_verify_deps_before_run");
}
