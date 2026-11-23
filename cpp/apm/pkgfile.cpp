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
// Target: apm (exe) -- Algo Package Manager
// Exceptions: yes
// Source: cpp/apm/pkgfile.cpp
//
// Files a package ships at another path of its projection: a dev.pkgfile row
// <package>/<dest> names a file here whose content the push writes at <dest> in the
// origin.  A push and every comparison apply the mappings going out; an update applies
// them coming back, merging a mapped origin file with its source and never with this
// tree's own file at that path.

#include "include/algo.h"
#include "include/apm.h"

// -----------------------------------------------------------------------------

// True when PACKAGE is one the action is for: NAMED if given, else every package -package
// names.
static bool NamedQ(algo::strptr package, apm::FPackage *named) {
    return named ? package == named->package : Regx_Match(apm::_db.cmdline.package, package);
}

// Fill table pkgdest with the paths the carriers' mappings fill, each with its winning
// mapping; return the conflict count.  The projection has one file per path, so a
// mapping of a package the action is for (NAMED, else -package) outranks one of a merely
// carried package, and named packages resolve first.  Two mappings naming one file agree;
// different files at equal rank are reported as apm.pkgfile_conflict.
int apm::ResolvePkgfile(apm::FPackage *named) {
    int ret = 0;
    pkgdest_RemoveAll();
    for (int pass = 0; pass < 2; pass++) {
        ind_beg(_db_package_curs, package, _db) if (package.visited && NamedQ(package.package, named) == (pass == 0)) {
            ind_beg(package_c_pkgfile_curs, pkgfile, package) {
                apm::FPkgdest &pkgdest = ind_pkgdest_GetOrCreate(dest_Get(pkgfile));
                apm::FPkgfile *held = pkgdest.p_pkgfile;
                bool rival = held && held->gitfile != pkgfile.gitfile && NamedQ(package_Get(*held), named) == (pass == 0);
                if (!held) {
                    pkgdest.p_pkgfile = &pkgfile;
                } else if (rival) {
                    prerr("apm.pkgfile_conflict"
                          <<Keyval("dest",pkgdest.pkgdest)
                          <<Keyval("pkgfile",held->pkgfile)
                          <<Keyval("other",pkgfile.pkgfile)
                          <<Keyval("comment","two packages map different files to one path of the projection"));
                    ret++;
                }
            }ind_end;
        }ind_end;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Make each path of table pkgdest a projection file whose content the push takes from the
// mapping's source, replacing any carried file at that path.  A source missing from this
// tree stops the push with apm.pkgfile_nosrc, since the push would delete the path.
void apm::ShipPkgdest() {
    ind_beg(_db_pkgdest_curs, pkgdest, _db) {
        algo::strptr src = pkgdest.p_pkgfile->gitfile;
        vrfy(GetFileMode(src) != 0, tempstr() << "apm.pkgfile_nosrc"
             << Keyval("pkgfile", pkgdest.p_pkgfile->pkgfile)
             << Keyval("gitfile", src)
             << Keyval("comment", "the file the package maps is not in this tree"));
        SetMergeSide(ind_mergefile_GetOrCreate(pkgdest.pkgdest), 0, src);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Make the origin's copy of each mapped file side SIDE (1 base, 2 incoming) of the source's
// merge entry; DIR is that version's checkout.  This tree's own file at the mapped path
// stays out of the merge.  The origin may hold the file twice (mapped path and source
// path), equal in the base: the incoming side takes the mapped copy if it changed, else
// the source-path copy; both changed differently merges the mapped one and reports the
// other as apm.pkgfile_diverge.
void apm::MapOriginCopy(int side, algo::strptr dir) {
    ind_beg(_db_pkgdest_curs, pkgdest, _db) {
        tempstr dest_file(DirFileJoin(dir, pkgdest.pkgdest));
        apm::FMergefile &mergefile = ind_mergefile_GetOrCreate(pkgdest.p_pkgfile->gitfile);
        algo::strptr src_file = side == 1 ? algo::strptr(mergefile.base_file) : algo::strptr(mergefile.theirs_file);
        bool own = (side == 1 ? mergefile.base_mode : mergefile.theirs_mode) != 0;
        tempstr base(mergefile.base_mode != 0 ? algo::FileToString(mergefile.base_file) : tempstr());
        tempstr dest(GetFileMode(dest_file) != 0 ? algo::FileToString(dest_file) : tempstr());
        tempstr src(own ? algo::FileToString(src_file) : tempstr());
        bool moved = side == 2 && dest != base;
        bool take = GetFileMode(dest_file) != 0 && (side == 1 || !own || moved);
        if (take && own && moved && src != base && src != dest) {
            prerr("apm.pkgfile_diverge"
                  <<Keyval("file",dest_file)
                  <<Keyval("other",src_file)
                  <<Keyval("comment","both copies of a mapped file changed; the copy at the mapped path is merged"));
        }
        SetMergeSide(mergefile, 0, pkgdest.p_pkgfile->gitfile);
        if (take) {
            SetMergeSide(mergefile, side, dest_file);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// True when PACKAGE carries REC whole through a key of its own.
static bool HoldsWholeQ(apm::FRec &rec, apm::FPackage &package) {
    bool ret = false;
    ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, rec) {
        ret = ret || (pkgrec.p_package == &package && !pkgrec.stub);
    }ind_end;
    return ret;
}

// Report every mapping of a selected package a push cannot carry out; return the count:
// colliding mappings (apm.pkgfile_conflict), a mapping without a source in this tree
// (apm.pkgfile_nosrc), and a mapped path the package also carries whole from its own keys
// (apm.pkgfile_ambiguous).
int apm::CheckPkgfile() {
    int ret = 0;
    ind_beg(_db_zd_sel_package_curs, package, _db) {
        SetCarrier(&package);
        ret += ResolvePkgfile(&package);
        SetCarrier(NULL);
        ind_beg(package_c_pkgfile_curs, pkgfile, package) {
            apm::FRec *src = ind_rec_Find(tempstr() << "dev.gitfile:" << pkgfile.gitfile);
            apm::FRec *dest = ind_rec_Find(tempstr() << "dev.gitfile:" << dest_Get(pkgfile));
            if (!src || GetFileMode(pkgfile.gitfile) == 0) {
                prerr("apm.pkgfile_nosrc"
                      <<Keyval("pkgfile",pkgfile.pkgfile)
                      <<Keyval("gitfile",pkgfile.gitfile)
                      <<Keyval("comment","the file the package maps is not in this tree"));
                ret++;
            }
            if (dest && HoldsWholeQ(*dest, package)) {
                prerr("apm.pkgfile_ambiguous"
                      <<Keyval("pkgfile",pkgfile.pkgfile)
                      <<Keyval("gitfile",pkgfile.gitfile)
                      <<Keyval("comment","the package also carries the mapped path from its own keys; drop the key or the mapping"));
                ret++;
            }
        }ind_end;
    }ind_end;
    return ret;
}
