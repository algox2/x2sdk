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
// Target: rslib_ams (custom) -- The Rust port of lib_ams: the ring pair of a native-api userproc
// Source: rs/lib_ams/src/lib.rs
//

//! The part of the C++ lib_ams that a Rust process needs.  A native-api
//! userproc reaches its gateway over the pair of lib_ams rings that x2sup names
//! in its `-proc:` argument ([`ShmPair`], [`parse_proc_spec`]), and publishes
//! its metrics to the node's monitor on the metrics ring x2sup makes beside
//! them ([`MetricDb`], [`RingWriter`]).  A process that times latencies keeps
//! them in a [`Lathist`], whose quantiles read as lib_ams's do.  Every
//! shared-memory access of a Rust process goes through this crate.

mod lathist;
mod metric;
mod shm;

pub use lathist::{Lathist, LathistReport};
pub use metric::{MetricDb, MetricHandle, MetricSink, PublishStats, label_tuple};
pub use shm::{ProcSpec, RingWriter, ShmPair, args, parse_proc_id, parse_proc_spec, proc_arg};
pub use x2gen::x2::{MetricType, Unit};
