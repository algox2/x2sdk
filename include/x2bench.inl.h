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
// Target: x2bench (exe) -- X2 pub/sub benchmark tool
// Exceptions: yes
// Header: include/x2bench.inl.h
//

#pragma once

// The rate in MB/s at which RUN's readers read: every worker's read bytes over
// the seconds of the batches that read, zero while nothing has elapsed.
inline double x2bench::GetSubMbSec(const report::x2bench_run &run) {
    return run.sub_sec > 0 ? double(run.sub_bytes) / 1e6 / run.sub_sec : 0;
}

// The rate in messages a second at which RUN's readers read, zero while nothing
// has elapsed.
inline double x2bench::GetSubMsgSec(const report::x2bench_run &run) {
    return run.sub_sec > 0 ? double(run.sub_msgs) / run.sub_sec : 0;
}

// The rate in messages a second at which RUN's writers published, zero while
// nothing has elapsed.
inline double x2bench::GetPubMsgSec(const report::x2bench_run &run) {
    return run.pub_sec > 0 ? double(run.pub_msgs) / run.pub_sec : 0;
}

// The rate in MB/s at which RUN's writers published: every worker's written
// bytes over the seconds of the batches that wrote, zero while nothing has
// elapsed.
inline double x2bench::GetPubMbSec(const report::x2bench_run &run) {
    return run.pub_sec > 0 ? double(run.pub_bytes) / 1e6 / run.pub_sec : 0;
}
