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
// Target: napix2 (so) -- Node-API addon: an X2 client built on lib_x2cli, run from libuv
// Exceptions: yes
// Source: ts/napix2/index.d.mts
//
// The types of @algox2/x2: the napix2 addon (X2) and the conveniences index.mjs adds;
// TypeScript reads the types of index.mjs from this file by its name.
// txt/so/napix2/README.md describes each call.

/// <reference types="node" />

/** Bytes a publish or an emit takes: a string, as UTF-8, or a Uint8Array (a Buffer is one). */
export type Bytes = string | Uint8Array;

/** The options of connect(), as x2read takes them. */
export interface ConnectOptions {
    /** The gateways and their policy, as -gw; empty for the local instance's. */
    gw?: string;
    user?: string;
    root?: boolean;
    token?: string;
    /** The -proc x2sup appends to a native-api userproc's command. */
    proc?: string;
    /** The TLS configuration to dial with, as -tlsconf. */
    tls?: string;
    quiet?: boolean;
    /** The directory of the tables the libraries read, as -in. */
    in?: string;
    /** The reconnect budget, as -conn_max_retry; a whole number. */
    retry?: number;
    /** Seconds between reconnects, as -conn_backoff. */
    backoff?: number;
    /** A checkpoint reader's cut entry. */
    cut?: string;
    /** A checkpoint reader's state stream. */
    state?: string;
    /** A checkpoint reader's inputs. */
    inputs?: string[];
    /** A checkpoint reader's outputs, in the order emit numbers them. */
    outputs?: string[];
}

/** One record a read delivers. */
export interface X2Record {
    /** Position on its stream. */
    seq: bigint;
    /** Position on its partition. */
    partSeq: bigint;
    /** The sequencer's clock, in nanoseconds. */
    seqTime: bigint;
    /** The producer's clock, in nanoseconds. */
    eventTime: bigint;
    /** The stream it came from, or null for a metric. */
    stream: string | null;
    /** The message's type number. */
    type: number;
    /** The body a program reads. */
    data: Buffer;
}

/** The counters of a Writer. */
export interface WriterStats {
    name: string;
    seq: bigint;
    held: number;
    nack: number;
    npending: number;
    nlost: number;
    nreject: number;
    reason: string;
    waitCredit: number;
    waitOut: number;
}

/** A stream open for publishing. */
export interface Writer {
    /** Publish a raw record; false once the caller should wait for ready(). */
    publish(data: Bytes): boolean;
    publishJson(text: Bytes): boolean;
    /** A VALUE of null publishes the record that deletes KEY. */
    publishKeyed(key: Bytes, value: Bytes | null): boolean;
    publishMsg(msg: Uint8Array): boolean;
    /** true once the writer drained; false at the timeout. */
    ready(secs?: number): Promise<boolean>;
    /** The stream's eof once every earlier publish arrived; false at the timeout. */
    flush(secs?: number): Promise<bigint | false>;
    stats(): WriterStats;
    close(): void;
}

/** A read of the streams a spec names. */
export interface Reader {
    /** The next batch; null at the end of a range read; false at the timeout. */
    next(secs?: number): Promise<X2Record[] | null | false>;
    /** Each stream the open answered with, and its eof; false at the timeout. */
    waitOpen(secs?: number): Promise<Record<string, bigint> | false>;
    extend(end: number | bigint): void;
    close(): void;
}

/** The callbacks of a checkpoint run; each runs synchronously, and one that returns a promise fails the run. */
export interface CkptCallbacks {
    onInput(rec: X2Record): void;
    onSnap(): void;
    onState(rec: X2Record): void;
    onReset?(): void;
}

/** The napix2 addon. */
export interface X2 {
    connect(opts?: ConnectOptions): void;
    waitConnected(secs?: number): Promise<boolean>;
    connected(): boolean;
    close(secs?: number): Promise<void>;
    write(path: string, opts?: { mode?: "lane" | "append"; ack?: boolean }): Writer;
    read(spec: string, opts?: { acklevel?: number }): Reader;
    /** The text a key address's bracket holds for KEY: `stream[${keyEncode(k)}]` reads key K exactly. */
    keyEncode(key: string): string;
    createStream(path: string, secs?: number): Promise<boolean>;
    createKeyedStream(path: string, secs?: number): Promise<boolean>;
    createDir(path: string, secs?: number): Promise<boolean>;
    createPart(path: string, npart: number, secs?: number): Promise<boolean>;
    aclAdd(path: string, user: string, perm: string, secs?: number): Promise<boolean>;
    aclDel(path: string, user: string, secs?: number): Promise<boolean>;
    subscribeMetric(regx?: string, rate?: number): Reader;
    ckptRun(callbacks: CkptCallbacks): Promise<void>;
    ckptStop(): void;
    emit(data: Bytes, out?: number): void;
    emitJson(text: Bytes, out?: number): void;
    emitKeyed(key: Bytes, value: Bytes | null, out?: number): void;
    emitMsg(msg: Uint8Array, out?: number): void;
    publishSnap(data: Bytes): void;
    checkpoint(): void;
}

/** The napix2 addon, loaded once per process from PATH, NAPIX2, or lib/napix2.so. */
export function load(addon_file?: string): X2;
/** The file load() loaded the addon from, or null before it. */
export function loadedFile(): string | null;

/** Each record READER delivers, until a range read ends. */
export function records(reader: Reader, timeout?: number): AsyncGenerator<X2Record, void, undefined>;

/** Publish each item of ITEMS, waiting for room; return the number published. */
export function publishAll(writer: Writer, items: Iterable<Bytes> | AsyncIterable<Bytes>): Promise<number>;
