// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2013 AlgoEngineering LLC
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/backtrace.cpp -- Print stack trace in case of crash
//
// To catch fatal signal, one should issue algo::SetupFatalSignals().  A report names the
// running binary by its GNU build id, and each frame by its file and the address that file and
// its debug file hold (LoadBias: the runtime address less the object's load bias), so addr2line,
// or atos on a Mach-O image, maps a report to the binary's debug file.
// A segfault in a static function of a position-independent executable prints:
// algo_lib.signal  text:Segmentation fault  ip:0x571d76e98774
// algo_lib.build  build_id:e0bf5738107d6e1e3ac224c965194cec12adf376
//   algo_lib.retaddr:bin/samp_regx.0x571d76e98774  offset:0x00004774  symaddr:0x571d76e98760  symbol:"TestFunc(char const*)"
//   algo_lib.retaddr:bin/samp_regx.0x571d76e98814  offset:0x00004813  symaddr:0x571d76e987b0  symbol:"samp_regx::Main()"
// The offset of a frame above the first is its return address less 1, inside the call, so
// addr2line -f -C -i -e <debug file> <offset> names the line of the call.
// Polov: re-entrance check in segfault handler: it is not needed.  Linux blocks the handled
// signal before entering userspace and unblocks it when the handler returns.  A trap signal in the
// handler is forced: the kernel sets SIG_DFL and discards the user handler, which silently
// produces a core, in the core directory the handler entered first (CoreDirEnter).  A stack
// overflow in a thread other than the one that called SetupFatalSignals finds no alternate stack,
// so the handler cannot run, and the kernel writes the core in the working directory, outside
// the core directory the reap keeps.
// For thread safety the handler modifies no global things.
// fprintf: we need no fflush, because stderr is line-buffered by default.

#include "include/algo.h"

#ifdef __MACH__
// 'The deprecated ucontext routines require _XOPEN_SOURCE to be defined'
#define _XOPEN_SOURCE
#include <mach-o/loader.h>
#endif

#ifndef WIN32
#include <dlfcn.h>
#endif

#if !defined(__MACH__) && !defined(WIN32)
#include <elf.h>
#endif

#if !defined(__CYGWIN__) && !defined(WIN32)
#include <execinfo.h>// backtrace
#endif

#if !defined(WIN32)
#include <ucontext.h>
#include <cxxabi.h>// abi::__cxa_demangle
#endif
#include <iostream>

// we need to silently break out on any error to do not cause segfault or exception
#define break_if_not_(x) if (LIKELY(x)) ; else break

#if !defined(WIN32) && !defined(__CYGWIN__)
// Return what to subtract from a runtime address in the object loaded at FBASE to give the address
// its file and debug file hold (what addr2line or atos reads): FBASE for an ELF ET_DYN (a PIE or a
// shared library), linked at 0; 0 for an ELF ET_EXEC, linked at its load address; FBASE less the
// __TEXT segment's link address for a Mach-O image (0x100000000 for an executable).  Each
// object's header and load commands are mapped at its load base.
static u64 LoadBias(const void *fbase) {
    u64 ret = u64(fbase);
#if defined(__MACH__)
    const mach_header_64 *mh = (const mach_header_64*)fbase;
    if (mh && mh->magic == MH_MAGIC_64) {
        const u8 *at = (const u8*)(mh + 1);
        for (u32 i = 0; i < mh->ncmds; i++) {
            const load_command *lc = (const load_command*)at;
            const segment_command_64 *seg = (const segment_command_64*)lc;
            if (lc->cmd == LC_SEGMENT_64 && strcmp(seg->segname, "__TEXT") == 0) {
                ret = u64(fbase) - seg->vmaddr;
            }
            at += lc->cmdsize;
        }
    }
#else
    if (fbase && ((const Elf64_Ehdr*)fbase)->e_type != ET_DYN) {
        ret = 0;
    }
#endif
    return ret;
}
#endif

#if !defined(__MACH__) && !defined(WIN32) && !defined(__CYGWIN__)
// Read the ELF header of the file open on FD at its start into EHDR, and its section headers into
// BUF; return the section headers, or NULL unless the file is ELF64 with section headers of the
// size this build reads.
static Elf64_Shdr *ReadElfSections(int fd, Elf64_Ehdr &ehdr, algo::ByteAry &buf) {
    bool ok = sizeof(ehdr) == read(fd, &ehdr, sizeof(ehdr));
    if (ok) {
        ok = memcmp(ehdr.e_ident, ELFMAG, SELFMAG) == 0
            && ehdr.e_ident[EI_CLASS] == ELFCLASS64
            && ehdr.e_ehsize == sizeof(ehdr)
            && ehdr.e_shentsize == sizeof(Elf64_Shdr)
            && ehdr.e_shnum > 0;
    }
    algo::aryptr<u8> mem;
    if (ok) {
        mem = ary_AllocN(buf, sizeof(Elf64_Shdr) * ehdr.e_shnum);
        ok = -1 != lseek(fd, ehdr.e_shoff, SEEK_SET);
    }
    if (ok) {
        ok = ssize_t(mem.n_elems) == read(fd, mem.elems, mem.n_elems);
    }
    return ok ? (Elf64_Shdr*)mem.elems : NULL;
}

// Write into OUT, empty on entry, in hex, the GNU build id of the ELF file open on FD, with header EHDR and its
// section headers SHDR: the NT_GNU_BUILD_ID note of a note section; nothing where none is read.
static void ReadBuildId(int fd, const Elf64_Ehdr &ehdr, Elf64_Shdr *shdr, algo::cstring &out) {
    for (u16 i=0; i<ehdr.e_shnum && !ch_N(out); ++i) {
        if (shdr[i].sh_type == SHT_NOTE && shdr[i].sh_size <= 4096) {
            u8 note[4096];
            bool got = -1 != lseek(fd,shdr[i].sh_offset,SEEK_SET);
            got = got && (ssize_t)shdr[i].sh_size == read(fd,note,shdr[i].sh_size);
            if (got) {
                u64 at = 0;
                bool whole = true;// the note lies within its section
                while (whole && at + sizeof(Elf64_Nhdr) <= shdr[i].sh_size && !ch_N(out)) {
                    Elf64_Nhdr *nhdr = (Elf64_Nhdr*)(note+at);
                    u64 name_at = at + sizeof(Elf64_Nhdr);
                    // rounded in u64: a u32 length near 2^32 would round to 0 and pass the bound
                    u64 desc_at = name_at + ((u64(nhdr->n_namesz) + 3) & ~u64(3));
                    u64 next = desc_at + ((u64(nhdr->n_descsz) + 3) & ~u64(3));
                    whole = next <= shdr[i].sh_size;
                    if (whole && nhdr->n_type == NT_GNU_BUILD_ID && nhdr->n_namesz == 4 && memcmp(note+name_at, "GNU", 4) == 0) {
                        for (u32 k = 0; k < nhdr->n_descsz; k++) {
                            u64_PrintHex(note[desc_at+k], out, 2, false, false);
                        }
                    }
                    at = next;
                }
            }
        }
    }
}
#endif

// Print one line per return address: the object holding it, and the function around it.
// dladdr names the exported functions of any object; a static or hidden function of the executable
// is found in the .symtab section of the executable's ELF file.  A position-independent executable
// loads at a random base and its .symtab holds addresses relative to that base, so the lookup
// subtracts the base dladdr reports.  A frame in another object (libc) gets what dladdr gives.
// A return address follows its call, and after a call to a noreturn function it lies past the
// caller's end, so the lookup takes the byte before it; FIRST_EXACT says ADDRLIST[0] is a faulting
// instruction, looked up as is.
static void BacktraceSymbols_Print(algo::aryptr<void*> addrlist, bool first_exact, algo::cstring &out) {
#if defined(__CYGWIN__) || defined(WIN32)
    ind_beg_aryptr(void*,ptr,addrlist) {
        out<<ind_curs(ptr)<<": ";
        u64_PrintHex((u64)ptr,out,16,true,false);
        out<<eol;
    }ind_end_aryptr;
#else
    tempstr build_id; // GNU build id of the running binary, in hex; empty where none is read
#if !defined(__MACH__)
    // load base of the executable, which links algo_lib statically
    Dl_info self;
    memset(&self, 0, sizeof(self));
    bool self_ok = dladdr((void*)&BacktraceSymbols_Print, &self) != 0;
    // static symbol table
    int         fd        = -1;    // file descriptor to read
    Elf64_Ehdr  ehdr;              // ELF header, uninitilaized
    algo::ByteAry shdrbuf;         // holds the section headers
    Elf64_Shdr *shdr      = NULL;  // section headers
    Elf64_Shdr *sh_symtab = NULL;  // .symtab section header
    Elf64_Shdr *sh_strtab = NULL;  // .strtab section header
    Elf64_Sym  *symtab    = NULL;  // symbol table
    char       *strtab    = NULL;  // string table
    u32         symnum    = 0;     // number of entries in symbol table
    bool        symtab_ok = false;
    u64         bias      = 0;     // subtracted from a runtime address to give a .symtab address

    // load static symbol table
    do {
        break_if_not_(self_ok);
        // Open the link, not the path GetExePath resolves: the link is a handle on the running inode,
        // and an install over a running binary leaves the path as "<path> (deleted)".
        break_if_not_(-1 != (fd = open("/proc/self/exe",O_RDONLY)));

        break_if_not_(NULL != (shdr = ReadElfSections(fd, ehdr, shdrbuf)));
        bias = LoadBias(self.dli_fbase);

        // the GNU build id, read before the symbol table, so a stripped binary still names its build
        ReadBuildId(fd, ehdr, shdr, build_id);
        // find .symtab and .strtab sections
        for (u16 i=0; i<ehdr.e_shnum; ++i) {
            if (shdr[i].sh_type == SHT_SYMTAB) {
                sh_symtab = shdr+i;
                // associated strtab section can be found by sh_link
                sh_strtab = sh_symtab->sh_link < ehdr.e_shnum && shdr[sh_symtab->sh_link].sh_type == SHT_STRTAB ? shdr+sh_symtab->sh_link : NULL;
                break;
            }
        }
        break_if_not_(sh_symtab&&sh_strtab);
        break_if_not_(sh_symtab->sh_entsize == sizeof(Elf64_Sym));
        break_if_not_(sh_symtab->sh_size <= 10*1024*1024); // coverity, resonable maximum
        // load symtab
        break_if_not_(NULL != (symtab = (Elf64_Sym *)malloc(sh_symtab->sh_size))); // failed to allocate memory
        break_if_not_(-1 != lseek(fd,sh_symtab->sh_offset,SEEK_SET)); // failed to lseek
        break_if_not_((int)sh_symtab->sh_size == read(fd,symtab,sh_symtab->sh_size)); // failed to read symtab
        break_if_not_(0 != (symnum = sh_symtab->sh_size/sizeof(Elf64_Sym))); // there is at least one entry

        // load strtab
        break_if_not_(NULL != (strtab = (char *)malloc(sh_strtab->sh_size))); // failed to allocate memory
        break_if_not_(-1 != lseek(fd,sh_strtab->sh_offset,SEEK_SET)); // failed to lseek
        break_if_not_((int)sh_strtab->sh_size == read(fd,strtab,sh_strtab->sh_size)); // failed to read strtab

        // finally set ok flag
        symtab_ok = true;
#undef break_if_not_
    } while (false);

    // close file
    if (-1 != fd) close(fd);
#endif

    {
        tempstr msg;
        msg << "algo_lib.build";
        PrintAttrSpace(msg, "build_id", build_id);
        msg << eol;
        out << msg;
    }

    // now resolve addresses
    frep_(i,elems_N(addrlist)) {
        Dl_info info;
        memset(&info, 0, sizeof(info));
        u64 look = u64(addrlist[i]) - (i == 0 && first_exact ? 0 : 1);
        bool info_ok = dladdr((void*)look, &info) != 0;
        tempstr msg;

        msg << "  algo_lib.retaddr:";
        msg << (info_ok && info.dli_fname ? info.dli_fname : "?");
        msg << ".";
        u64_PrintHex(u64(addrlist[i]),msg,8);
        // the address addr2line reads for the frame, at the address looked up
        u64 offset = info_ok ? look - LoadBias(info.dli_fbase) : 0;
        msg << "  offset:";
        u64_PrintHex(offset,msg,8);

        const char *sname = info_ok && info.dli_sname ? info.dli_sname : "";
        u64 saddr = info_ok ? u64(info.dli_saddr) : 0;

#if !defined(__MACH__)
        // a frame of the executable that dladdr leaves unnamed: look it up in .symtab
        if (!saddr && symtab_ok && info_ok && info.dli_fbase == self.dli_fbase) {
            u64 addr = look - bias;
            for (u32 j=0; j<symnum; ++j) {
                bool ok = ELF64_ST_TYPE(symtab[j].st_info) == STT_FUNC;
                ok = ok && addr >= symtab[j].st_value;
                ok = ok && addr < symtab[j].st_value+symtab[j].st_size;
                ok = ok && symtab[j].st_name < sh_strtab->sh_size;
                if (ok) {
                    saddr = symtab[j].st_value + bias;
                    sname = strtab+symtab[j].st_name;
                    break;
                }
            }
        }
#endif

        msg<<"  symaddr:";
        u64_PrintHex(saddr,msg,8);

        sname = sname ? sname : "";
        int     status;
        char *demangled_symbol = abi::__cxa_demangle(sname, 0, 0, &status);
        PrintAttrSpace(msg, "symbol", (demangled_symbol ? (const char*)demangled_symbol : sname));
        free(demangled_symbol);

        msg<<eol;
        out<< msg;
    }

#if !defined(__MACH__)
    // free mem
    if (symtab) free(symtab);
    if (strtab) free(strtab);
#endif
#endif
}

// -----------------------------------------------------------------------------

// Emit TEXT to stderr, and append it to the fatal-record file when one is named and this is the
// process it names, allocating nothing on either path.  A fork that did not exec has another pid,
// and the file is its parent's, so it writes stderr alone.  A fail-stop most often reports a failed allocation, so the writes are
// raw: the record path was composed when memory was plentiful (algo_lib::Userinit), and the file
// is opened for append at the moment of death.  Append keeps the account of a first failure when a
// second one follows.
// A set-user-id program holds its owner's uid while algo_lib::PrivRaise is in force, and its
// caller may signal it then, so the emit gives up the owner's uid before it writes anything.
static void FatalEmit(algo::strptr text) {
    algo_lib::PrivDrop();
    algo::WriteFile(algo::Fildes(2), (u8*)text.elems, text.n_elems);
    if (algo_lib::_db.fatalerr_file.ch_n > 0 && getpid() == algo_lib::_db.fatalerr_pid) {
        int fd = open(algo_lib::_db.fatalerr_file.ch_elems, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            algo::WriteFile(algo::Fildes(fd), (u8*)text.elems, text.n_elems);
            (void)close(fd);
        }
    }
}

// -----------------------------------------------------------------------------

// Emit the trace counters of every in-memory database, one database at a time.
// Each database is named before its table is printed, so a fatal record ends at the one that failed.
static void PrintTraceCounters(cstring &out) {
    ch_RemoveAll(out);
    out << "algo_lib.crash_trace  comment:'Current values of trace counters are shown below'"<<eol;
    FatalEmit(algo::strptr(out.ch_elems, out.ch_n));
    ind_beg(algo_lib::_db_imdb_curs,imdb,algo_lib::_db) {
        ch_RemoveAll(out);
        out << "algo_lib.crash_imdb  " << Keyval("imdb",imdb.imdb) << eol;
        FatalEmit(algo::strptr(out.ch_elems, out.ch_n));
        ch_RemoveAll(out);
        algo_lib::FImtable* imtable = algo_lib::ind_imtable_Find(tempstr()<<imdb.imdb<<".trace");
        algo::ImrowPtr row = imtable && imtable->c_RowidFind ? imtable->c_RowidFind(0) : algo::ImrowPtr();
        if (imtable && row && imtable->Print) {
            tempstr temp;
            imtable->Print(row, temp);
            int n=0;
            // show non-zero traces in semi-readable form
            ind_beg(algo::Attr_curs,attr,temp) if (ch_N(attr.name) && !(attr.value == "0")) {
                if (n%8==0) {// max key/val attrs per line
                    if (n>0) {
                        out<<eol;
                    }
                    out<<Keyval("",tempstr()<<imdb.imdb<<".trace");
                    n=0;
                }
                out << Keyval(attr.name,attr.value);
                n++;
            }ind_end;
            if (n>0) {
                out<<eol;
            }
        }
        FatalEmit(algo::strptr(out.ch_elems, out.ch_n));
    }ind_end;
}

// -----------------------------------------------------------------------------

// Emit the trace counters of every in-memory database, then whatever the fatalerror hook adds.
// Each part emits its own text and leaves the buffer empty for the caller.
static void PrintTraces() {
    cstring &out=algo_lib::_db.fatalerr;
    PrintTraceCounters(out);
    ch_RemoveAll(out);
    algo_lib::h_fatalerror_Call();
    FatalEmit(algo::strptr(out.ch_elems, out.ch_n));
}

// -----------------------------------------------------------------------------

// Retrieve instruction pointer from signal handling context
static uintptr_t GetIp(ucontext_t *uc) {
    uintptr_t ret = 0;
#if defined(__FreeBSD__)
    ret = uc->uc_mcontext.mc_rip;
#elif defined(__MACH__) && defined(__aarch64__)
    ret = uc->uc_mcontext->__ss.__pc;
#elif defined(__MACH__)
    ret = uc->uc_mcontext->__ss.__rip;
#elif defined(__CYGWIN__)
    ret = uc->uc_mcontext.rip;
#elif defined(WIN32)
    (void)uc;
    ret = 0;
#elif defined(__aarch64__)
    ret = uc->uc_mcontext.pc;
#else
    ret = uc->uc_mcontext.gregs[REG_RIP];
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Retrieve instruction pointer from signal handling context, as a string
static tempstr IpString(ucontext_t *uc) {
    tempstr ret;
    u64_PrintHex(GetIp(uc), ret, 8, true);
    return ret;
}

// -----------------------------------------------------------------------------

// Append the call stack to OUT, one algo_lib.retaddr line per frame, from the frame at START_IP
// outward; when no frame matches START_IP, from the caller of ShowStackTrace.
// START_EXACT says START_IP is the faulting instruction of a signal; otherwise it is a return
// address, and each return address names the function holding the call before it.
void algo::ShowStackTrace(uintptr_t start_ip, bool start_exact, cstring &out) {
    void* addrlist[64];
    memset(addrlist, 0, sizeof(addrlist));
    int nsyms = 0;
#if defined(__CYGWIN__)
    nsyms = 0;
#elif defined(WIN32)
    nsyms = CaptureStackBackTrace(0,_array_count(addrlist),addrlist,NULL);
#else
    nsyms = backtrace(addrlist, _array_count(addrlist));
#endif
    if (nsyms) {
        // this heuristic is from glibs: locate the signal context's PC in the backtrace,
        // normally at arr[2] but later after signal handler wrappers; allow a few bytes of slack.
        int start = 0 ;
        for (uintptr_t ip=start_ip; ip && start < nsyms; ++start) {
            if ((uintptr_t) addrlist[start] >= ip - 16 && (uintptr_t) addrlist[start] <= ip + 16) {
                break;
            }
        }
        // If not found, dump the full backtrace, signal handler frames included.
        bool found = start < nsyms;
        if (!found) {
            start = 0;
        }
        BacktraceSymbols_Print(algo::aryptr<void*>(addrlist+start,nsyms-start),found && start_exact,out);
    }
}

// -----------------------------------------------------------------------------

void algo::FatalErrorExit(const char *a) NORETURN {
    // State the cause first, through writes that allocate nothing: the report path must not depend
    // on the resource whose absence it reports.  The build, backtrace and counters follow one at a time.
    FatalEmit("algo.fatal_error\n");
    FatalEmit(a);
    FatalEmit("\n");
    bool first = !algo_lib::_db.in_fatalerr;
    algo_lib::_db.in_fatalerr = true;
    if (first) {
        cstring &out = algo_lib::_db.fatalerr;
        ch_RemoveAll(out);
        out << " "<<gitinfo_Get()<<eol;
        FatalEmit(algo::strptr(out.ch_elems, out.ch_n));
        ch_RemoveAll(out);
        ShowStackTrace((uintptr_t)__builtin_return_address(0), false, out);
        FatalEmit(algo::strptr(out.ch_elems, out.ch_n));
        ch_RemoveAll(out);
        PrintTraces();
    }
#if defined (_WIN32) && defined(_DEBUG)
    DebugBreak();
#endif
#ifdef WIN32
    // wait a bit so that buffers in other threads are flushed to disk
    Sleep(2000);
#endif
    _exit(1);
}

// -----------------------------------------------------------------------------

// Prepare the core of a supervised process: make and enter <dir>/<host pid>.core beside its
// fatal record, since a relative core_pattern writes the core in the working directory: the core
// is named by the host pid its supervisor reaps, whatever pid namespace the process runs in and
// whatever name the pattern gives the file.  getrlimit, mkdir and chdir are async-signal-safe and
// allocate nothing, and the paths were composed, absolute, at startup.  A fork that did not exec
// has another pid and sets its soft limit to 0, since the directory names its parent and no reap
// keeps its core; a soft limit of 0 writes no core, so the process makes no directory.
static void CoreDirEnter() {
    struct rlimit core_limit;
    bool own = getpid() == algo_lib::_db.fatalerr_pid;
    bool limit_ok = getrlimit(RLIMIT_CORE, &core_limit) == 0;
    if (!own && limit_ok && algo_lib::_db.fatalerr_coredir.ch_n > 0) {
        core_limit.rlim_cur = 0;
        (void)setrlimit(RLIMIT_CORE, &core_limit);
    } else if (own && limit_ok && core_limit.rlim_cur > 0 && algo_lib::_db.fatalerr_coredir.ch_n > 0) {
        (void)mkdir(algo_lib::_db.fatalerr_coredir.ch_elems, 0700);
        int rc = chdir(algo_lib::_db.fatalerr_coredir.ch_elems);
        (void)rc;// a failed chdir leaves the core where it would have been
    }
}

// Die of SIGNAL by its default action, which writes a core when the limit allows one.
static void DefaultRaise(int signal) {
    struct sigaction sa;
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(signal, &sa, NULL);
    raise(signal);
}

// Take SIGQUIT, which the supervisor's watchdog sends a module that stopped heartbeating: prepare
// the core (CoreDirEnter) and die by the default action, which dumps it.  The handler composes no
// report, because a hung process may hold the allocator's lock; the watchdog records the cause.
static void QuitSignal(int signal) {
    CoreDirEnter();
    DefaultRaise(signal);
}

static void Signal(int signal, siginfo_t *_si, void *context) {
    (void)_si;// ignore siginfo
    ucontext_t *uc = (ucontext_t*)context;
    // Prepare the core first, so a second fault in the enrichment below, which the kernel takes
    // by the default action, still writes it (CoreDirEnter).
    CoreDirEnter();
    // State the signal and the faulting address before composing anything, as FatalErrorExit does,
    // through writes that allocate nothing, since a stack overflow leaves no stack to compose on.
    char ip[32];
    ip[0] = 0;
    (void)snprintf(ip, sizeof(ip), "0x%lx", (unsigned long)GetIp(uc));
    // do not use prerr, be safe: this function may be called from a thread
    // that doesn't support prerr.  The fatal-record file takes signal deaths as it takes fail-stops.
    FatalEmit("algo_lib.signal  text:");
    FatalEmit(strsignal(signal));
    FatalEmit("  ip:");
    FatalEmit(ip);
    FatalEmit("\n");
    // Compose the enrichment into a buffer emptied first, so a fail-stop's earlier report is not
    // re-emitted as the signal's.
    bool first = !algo_lib::_db.in_fatalerr;
    algo_lib::_db.in_fatalerr = true;
    if (first) {
        cstring &out=algo_lib::_db.fatalerr;
        ch_RemoveAll(out);
        out << " "<<Keyval("local",IpString(uc))<<eol;
        out << algo::gitinfo_Get()<<eol;
        ShowStackTrace(GetIp(uc),true,out);
        // Emit the stack before the trace counters, as a fail-stop does:
        // PrintTraces composes into this same buffer and empties it.
        FatalEmit(algo::strptr(out.ch_elems, out.ch_n));
        FatalEmit("\n");
        PrintTraces();
    }
    // Pass on the signal (so that a core file is produced in the directory CoreDirEnter entered).
    DefaultRaise(signal);
}

// -----------------------------------------------------------------------------

// catch fatal signals and show backtrace
void algo::SetupFatalSignals() {
    // Run the handler on a stack of its own, so a stack overflow still produces a report.  The
    // alternate stack is static because the handler must not depend on the allocator.
#if !defined(WIN32)
    // 64K, a fixed size: glibc defines SIGSTKSZ as a sysconf call, and this array is sized at
    // compile time.
    static char altstack[64*1024];
    stack_t ss;
    ss.ss_sp    = altstack;
    ss.ss_size  = sizeof(altstack);
    ss.ss_flags = 0;
    (void)sigaltstack(&ss, NULL);
#endif
    struct sigaction sa;
    sa.sa_sigaction = Signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV  ,&sa, NULL);
    sigaction(SIGILL   ,&sa, NULL);
    sigaction(SIGBUS   ,&sa, NULL);
#ifdef __linux__
    // is there a SIG stack fault on MacOS?
    sigaction(SIGSTKFLT,&sa, NULL);
#endif
    sigaction(SIGABRT  ,&sa, NULL);
    sigaction(SIGFPE   ,&sa, NULL);
    // SIGQUIT keeps its default action, a core, after QuitSignal prepares it, so a process outside
    // a supervisor dies as it would without the handler; a process that inherited SIGQUIT
    // ignored (a spawn's sigign, a shell's background job) keeps ignoring it
    struct sigaction quit;
    if (sigaction(SIGQUIT, NULL, &quit) == 0 && quit.sa_handler == SIG_DFL) {
        quit.sa_handler = QuitSignal;
        sigemptyset(&quit.sa_mask);
        quit.sa_flags = SA_ONSTACK;
        sigaction(SIGQUIT  ,&quit, NULL);
    }
}

// Return the GNU build id of the ELF file at PATH, in hex: the NT_GNU_BUILD_ID note of a note
// section, which strip keeps; empty where none is read (no such file, no ELF64 file, no note,
// or a host without ELF).
tempstr algo_lib::GetBuildId(algo::strptr path) {
    tempstr ret;
#if !defined(__MACH__) && !defined(WIN32) && !defined(__CYGWIN__)
    algo_lib::FFildes fildes;
    fildes.fd = OpenRead(path, algo::FileFlags());
    Elf64_Ehdr ehdr;
    algo::ByteAry buf;
    Elf64_Shdr *shdr = ValidQ(fildes.fd) ? ReadElfSections(fildes.fd.value, ehdr, buf) : NULL;
    if (shdr) {
        ReadBuildId(fildes.fd.value, ehdr, shdr, ret);
    }
#else
    (void)path;
#endif
    return ret;
}
