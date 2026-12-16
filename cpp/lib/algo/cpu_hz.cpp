// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/lib/algo/cpu_hz.cpp -- Obtain cpu_hz from a source that states it, never by measuring
//

#include "include/algo.h"

#if defined(__MACH__) || __FreeBSD__>0
#include <sys/sysctl.h>
#endif

// -----------------------------------------------------------------------------

static double GetCpuHzCpuinfo(strptr cpuinfo) {
    double mhz = 0;
    ind_beg(Line_curs,line,cpuinfo) {
        if (StartsWithQ(line, "cpu MHz\t", false)) {
            algo::StringIter iter(Trimmed(Pathcomp(line,":LR")));
            if (algo::TryParseDouble(iter,mhz)) {
                break;
            }
        }
    }ind_end;
    return mhz * 1e6;
}

// -----------------------------------------------------------------------------

// Whether CPUINFO declares the counter fixed-rate (the constant_tsc flag).  A guest often makes
// no claim, so absence of the flag is not proof; a cpuinfo with no flags line passes.
bool algo_lib::ConstantTscQ(strptr cpuinfo) {
    bool constant_tsc= true;
    ind_beg(Line_curs,line,cpuinfo) {
        if (StartsWithQ(line,"flags")) {
            if (0 > FindStr(line,"constant_tsc",true)) {
                constant_tsc=false;
                break;
            }
        }
    }ind_end;
    return constant_tsc;
}

// -----------------------------------------------------------------------------

// The kHz of FIGURE, a MHz figure with at most three decimals followed by " MHz", read
// exactly (2899.999 is 2899999); 0 when FIGURE is no such figure.
static u64 KhzFromMhzFigure(strptr figure) {
    u64 mhz = 0;
    u64 frac = 0;
    int nint = 0;
    int nfrac = 0;
    int i = 0;
    for (; i < elems_N(figure) && algo_lib::DigitCharQ(figure[i]) && nint < 9; i++) {
        mhz = mhz * 10 + u64(figure[i] - '0');
        nint++;
    }
    if (i < elems_N(figure) && figure[i] == '.') {
        i++;
        for (; i < elems_N(figure) && algo_lib::DigitCharQ(figure[i]) && nfrac < 3; i++) {
            frac = frac * 10 + u64(figure[i] - '0');
            nfrac++;
        }
    }
    for (int k = nfrac; k < 3; k++) {
        frac *= 10;
    }
    bool ok = nint > 0 && StartsWithQ(ch_RestFrom(figure, i), " MHz");
    return ok ? mhz * 1000 + frac : 0;
}

// The TSC rate in kHz that the kernel log LOG states, 0 when no line states it.  The kernel
// logs "tsc: Detected <MHz> MHz processor" early in a boot and, where it refines the figure
// against another clock, "tsc: Refined TSC clocksource calibration: <MHz> MHz" later; the
// last such line is the rate the kernel keeps (its tsc_khz).  LOG is /dev/kmsg's records
// or dmesg's lines: a line matches wherever its "tsc: " stands.
u64 algo_lib::TscKhzFromKernelLog(strptr log) {
    u64 khz = 0;
    strptr refined("tsc: Refined TSC clocksource calibration: ");
    strptr detected("tsc: Detected ");
    ind_beg(Line_curs,line,log) {
        int at_refined = FindStr(line, refined, true);
        int at_detected = FindStr(line, detected, true);
        u64 found = 0;
        if (at_refined >= 0) {
            found = KhzFromMhzFigure(ch_RestFrom(line, at_refined + elems_N(refined)));
        } else if (at_detected >= 0) {
            found = KhzFromMhzFigure(ch_RestFrom(line, at_detected + elems_N(detected)));
        }
        khz = found ? found : khz;
    }ind_end;
    return khz;
}

// -----------------------------------------------------------------------------

// The P-state boost ceiling from cpufreq's cpuinfo_max_freq, in Hz
// (0 when the file is absent, e.g. on aws guests)
static double GetCpuHzSysdev(void) {
    i32 freq_khz = 0;
    tempstr value = algo::FileToString("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", algo::FileFlags());
    algo::StringIter iter(value);
    (void)TryParseI32(iter, freq_khz);
    return double(freq_khz)*1e3;
}

// -----------------------------------------------------------------------------

// Return the counter's rate in Hz as the machine states it, or 0 when it states none: the
// kernel's calibrated tsc_freq_khz on x86, cntfrq_el0 on Linux ARM, the Mach timebase on macOS.
// The rate is read, never measured.
double algo_lib::GetCpuHzKernel() {
    double hz = 0;
#if defined(__MACH__) && defined(__aarch64__)
    mach_timebase_info_data_t timebase;
    if (mach_timebase_info(&timebase) == KERN_SUCCESS && timebase.numer != 0) {
        hz = 1e9 * double(timebase.denom) / double(timebase.numer);
    }
#elif defined(__aarch64__)
    u64 cntfrq = 0;
    asm volatile ("mrs %0, cntfrq_el0" : "=r" (cntfrq));
    hz = double(cntfrq);
#else
    i32 freq_khz = 0;
    tempstr value = algo::FileToString("/sys/devices/system/cpu/cpu0/tsc_freq_khz", algo::FileFlags());
    algo::StringIter iter(value);
    (void)TryParseI32(iter, freq_khz);
    hz = double(freq_khz)*1e3;
#endif
    return hz;
}

// -----------------------------------------------------------------------------

// The counter's rate in Hz as stated by environment variable VARNAME in kHz, or 0 when it is
// unset or holds no number.  It reaches a container, whose filesystem is not the host's.
static double GetCpuHzEnv(strptr varname) {
    i32 freq_khz = 0;
    tempstr value(algo::strptr(getenv(Zeroterm(tempstr()<<varname))));
    algo::StringIter iter(value);
    (void)TryParseI32(iter, freq_khz);
    return double(freq_khz)*1e3;
}

// The counter's rate in Hz as stated by host file PATH in kHz, or 0 when it states none.  Every
// process reads the file whatever started it, so no environment has to be inherited.
static double GetCpuHzHost(strptr path) {
    i32 freq_khz = 0;
    tempstr value = algo::FileToString(path, algo::FileFlags());
    algo::StringIter iter(value);
    (void)TryParseI32(iter, freq_khz);
    return double(freq_khz)*1e3;
}

// -----------------------------------------------------------------------------

// True when HZ is a rate this process can schedule on: above 10MHz, which an
// emulated guest's slowest processor still clears, and below 10GHz, which no
// counter reaches.
static bool CpuHzRangeQ(double hz) {
    return hz > 10000000 && hz < 10000000000ULL;
}

// -----------------------------------------------------------------------------

// Install HZ as the process's cycles<->seconds calibration, or refuse an implausible value.
// REJECTED names the figures of the sources tried before HZ, which the refusal prints with
// the range it applied.
void algo_lib::ApplyCpuHz(double hz, algo::strptr rejected DFLTVAL("")) {
    if (!CpuHzRangeQ(hz)) {
        FatalErrorExit(Zeroterm(tempstr()<<"algo_lib.bad_hz"
                                <<Keyval("hz",hz)
                                <<Keyval("rejected",rejected)
                                <<Keyval("min_hz",u64(10000000))
                                <<Keyval("max_hz",u64(10000000000ULL))
                                <<Keyval("comment","the counter's stated rate is outside the range this process schedules on")));
    }
    algo_lib::_db.hz = hz;//double
    algo_lib::_db.cpu_hz = hz;//int
    algo_lib::_db.clocks_to_ms = 1000.0 / algo_lib::_db.hz;
    algo_lib::_db.clocks_to_ns = 1000000000.0 / algo_lib::_db.hz;
    algo_lib::_db.clock.value  = algo::get_cycles();
    algo_lib::_db.start_clock  = algo_lib::_db.clock;
}

// -----------------------------------------------------------------------------

// Pick the counter's rate in Hz from the figures each source gives (0 when it gives none), in
// order of trust: the kernel's export KERNEL_HZ, the variable ENV_HZ, the host file HOST_HZ,
// then the P-state figures, cpufreq's ceiling SYSDEV_HZ and cpuinfo's current clock CPUINFO_HZ.
// A P-state figure describes the core's clock, not the counter's, so it serves only a machine
// that states no rate.  A figure outside the range a process schedules on is passed over and
// appended to REJECTED as <source>:<hz>.  SOURCE receives the name of the source taken; with none
// in range, the result is CPUINFO_HZ, which ApplyCpuHz refuses.
double algo_lib::SelectCpuHz(double kernel_hz, double env_hz, double host_hz, double sysdev_hz, double cpuinfo_hz, algo::cstring &source, algo::cstring &rejected) {
    double figure[] = {kernel_hz, env_hz, host_hz, sysdev_hz, cpuinfo_hz};
    const char *name[] = {"kernel", "env", "host", "sysdev", "cpuinfo"};
    int pick = -1;
    for (int i = 0; i < 5 && pick < 0; i++) {
        if (CpuHzRangeQ(figure[i])) {
            pick = i;
        } else if (figure[i] != 0) {
            rejected << (ch_N(rejected) ? "," : "") << name[i] << ":" << figure[i];
        }
    }
    source = pick >= 0 ? name[pick] : "cpuinfo";
    return pick >= 0 ? figure[pick] : cpuinfo_hz;
}

// -----------------------------------------------------------------------------

void algo_lib::InitCpuHz() {
    (void)&GetCpuHzCpuinfo;
    (void)&GetCpuHzSysdev;
    double hz = 0;
    tempstr rejected;
#if __FreeBSD__>0
    uint64_t freq = 0;
    size_t size = sizeof(freq);
    if (sysctlbyname("machdep.tsc_freq", &freq, &size, NULL, 0) == 0) {
        hz = freq;
    }
#elif defined(__MACH__)
#ifdef __aarch64__
    mach_timebase_info_data_t timebase;
    if (mach_timebase_info(&timebase) == KERN_SUCCESS && timebase.numer != 0) {
        hz = 1e9 * double(timebase.denom) / double(timebase.numer);
    }
#else
    uint64_t freq = 0;
    size_t size = sizeof(freq);
    if (sysctlbyname("hw.cpufrequency", &freq, &size, NULL, 0) == 0) {
        hz = freq;
    }
#endif
#elif defined(__CYGWIN__)
    // Sampling /proc/cpuinfo under cygwin can take 13 seconds, so stash a copy, which does not
    // change, in /etc.
    if (!algo::FileQ("/etc/cpuinfo")) {
        algo::StringToFile(algo::FileToString("/proc/cpuinfo", algo::FileFlags()), "/etc/cpuinfo");
    }
    hz = GetCpuHzCpuinfo(algo::FileToString("/etc/cpuinfo", algo::FileFlags()));
#elif defined(WIN32)
    HKEY hkey=NULL;
    if (RegOpenKey(HKEY_LOCAL_MACHINE,"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",&hkey) == ERROR_SUCCESS) {
        DWORD buf;
        ULONG type;
        DWORD size=sizeof(buf);
        if (RegQueryValueEx(hkey,"~MHz",0,&type,(u8*)&buf,&size) == ERROR_SUCCESS) {
            hz = buf*u64(1000000);
        }
        RegCloseKey(hkey);
    }
#else
    // linux: take the kernel's export, else a P-state figure; a process that names other sources of a
    // stated rate (a variable, a host file) calls RequireKernelCpuHz, which applies them.
    double kernel_hz = algo_lib::GetCpuHzKernel();
    double sysdev_hz = CpuHzRangeQ(kernel_hz) ? 0 : GetCpuHzSysdev();
    double cpuinfo_hz = CpuHzRangeQ(kernel_hz) || CpuHzRangeQ(sysdev_hz) ? 0 : GetCpuHzCpuinfo(FileToString("/proc/cpuinfo", algo::FileFlags()));
    tempstr source;
    hz = algo_lib::SelectCpuHz(kernel_hz, 0, 0, sysdev_hz, cpuinfo_hz, source, rejected);
#endif
    ApplyCpuHz(hz, rejected);
}

// -----------------------------------------------------------------------------

// Demand a stated rate of the cycle counter, for a process that schedules on the counter and
// whose numbers a wrong rate would falsify (a scheduler, a load generator), or exit.  The sources
// and their order are SelectCpuHz's: the kernel export, the variable TSCFREQ_ENV, the host file
// TSCFREQ_PATH, never a P-state figure and never a measurement, since a startup measurement
// mis-scales every conversion.  The counter must also tick at a fixed rate: the constant_tsc flag
// or a stated rate vouches.  A stated rate other than the one InitCpuHz took (the kernel's
// export or a P-state figure) replaces it.
void algo_lib::RequireKernelCpuHz(strptr tscfreq_path, strptr tscfreq_env) {
    double kernel_hz = algo_lib::GetCpuHzKernel();
    double env_hz = GetCpuHzEnv(tscfreq_env);
    double host_hz = GetCpuHzHost(tscfreq_path);
    bool stated = env_hz != 0 || host_hz != 0;
    bool constant_tsc = ConstantTscQ(FileToString("/proc/cpuinfo", algo::FileFlags()));
    if (kernel_hz == 0 && !stated) {
        tempstr remedy;
        if (constant_tsc) {
            remedy << "load the tsc_freq_khz module: ainst tsc_freq_khz -install, or ";
        }
        remedy << "state the rate in kHz in " << tscfreq_path
               << ", or in a container, in the environment variable " << tscfreq_env;
        FatalErrorExit(Zeroterm(tempstr()<<"algo_lib.no_tsc_freq"
                                <<Keyval("path","/sys/devices/system/cpu/cpu0/tsc_freq_khz")
                                <<Keyval("remedy",remedy)));
    } else if (!stated && !constant_tsc) {
        FatalErrorExit(Zeroterm(tempstr()<<"algo_lib.no_constant_tsc"
                                <<Keyval("comment",tempstr()<<"the CPU claims no constant_tsc; state the rate in kHz in "<<tscfreq_path
                                         <<", or in a container in "<<tscfreq_env<<", to vouch for the counter")));
    } else {
        tempstr source;
        tempstr rejected;
        double hz = algo_lib::SelectCpuHz(kernel_hz, env_hz, host_hz, 0, 0, source, rejected);
        if (hz != algo_lib::_db.hz) {
            ApplyCpuHz(hz, rejected);
            verblog("algo_lib.tsc_freq_stated"
                    <<Keyval("source",source)
                    <<Keyval("hz",u64(hz))
                    <<Keyval("comment","the rate this source states replaces the one InitCpuHz took"));
        }
    }
}
