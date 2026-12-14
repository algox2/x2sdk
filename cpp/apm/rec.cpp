// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Source: cpp/apm/rec.cpp
//

#include "include/algo.h"
#include "include/apm.h"
#include "include/lib_ctype.h"

static float GetRowId(algo::Tuple& tuple) {
    float ret = 0;
    algo::Attr* attr = attr_Find(tuple, "acr.rowid");
    if (attr) {
        float_ReadStrptrMaybe(ret, attr->value);
    }
    return ret;
}

static tempstr EvalAttr(algo::Tuple& tuple, apm::FField& field) {
    tempstr ret;
    algo::Attr* attr = attr_Find(tuple, name_Get(field.c_substr ? *field.c_substr->p_srcfield : field));
    if (attr) {
        ret << (field.c_substr ? Pathcomp(attr->value, field.c_substr->expr.value) : attr->value);
    }
    return ret;
}

static void SetSortkey(apm::FRec& rec) {
    rec.sortkey.ctype = rec.p_ssimfile->p_ctype->ctype;
    rec.sortkey.num = 0;
    if (rec.p_ssimfile->c_ssimsort) {
        apm::FField* sortfld = apm::ind_field_Find(rec.p_ssimfile->c_ssimsort->sortfld);
        if (sortfld) {
            rec.sortkey.str = EvalAttr(rec.tuple, *sortfld);
        }
        if (sortfld && sortfld->p_arg->c_bltin) { // numeric check
            double_ReadStrptrMaybe(rec.sortkey.num, rec.sortkey.str);
            ch_RemoveAll(rec.sortkey.str);
        }
    }
    rec.sortkey.rowid = GetRowId(rec.tuple);
}

// Return the part of REC's key that orders its table: the left part
// orderexpr takes, or the whole key when orderexpr is empty.
static algo::strptr GetOrderKey(apm::FRec &rec) {
    return Pathcomp(attrs_Find(rec.tuple, 0)->value, rec.p_ssimfile->orderexpr);
}

// -----------------------------------------------------------------------------

// Set on every table the part of its key that acr orders it by.  When the sort
// field is a left part of the key, orderexpr is the Pathcomp expression that
// takes it; otherwise orderexpr stays empty and orders by the whole key.
static void SetOrderexpr() {
    ind_beg(apm::_db_ssimfile_curs, ssimfile, apm::_db) if (ssimfile.c_ssimsort) {
        apm::FField *sortfld = apm::ind_field_Find(ssimfile.c_ssimsort->sortfld);
        apm::FField *pkey = sortfld ? apm::c_field_Find(*sortfld->p_ctype, 0) : NULL;
        if (pkey && sortfld->c_substr && sortfld->c_substr->srcfield == pkey->field && algo::LeftPathcompQ(sortfld->c_substr->expr.value)) {
            ssimfile.orderexpr = sortfld->c_substr->expr.value;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Load tuples from FILENAME into REC table.  A dev.pkgupstream row is skipped
// because it names a commit of another repository, which no other tree has.
static void LoadRecsFile(algo::strptr filename) {
    ind_beg(algo::FileLine_curs, line, filename) {
        apm::FRec& rec = apm::rec_Alloc();
        bool good = false;
        if (Tuple_ReadStrptrMaybe(rec.tuple, line) && attrs_N(rec.tuple) > 0) {
            rec.p_ssimfile = apm::ind_ssimfile_Find(rec.tuple.head.value);
            if (rec.p_ssimfile && algo::strptr(rec.p_ssimfile->ssimfile) != apm::dmmeta_ssimfile_dev_pkgupstream) {
                rec.rec = tempstr() << rec.p_ssimfile->ssimfile << ":" << attrs_Find(rec.tuple, 0)->value;
                SetSortkey(rec);
                good = rec_XrefMaybe(rec);
            }
        }
        if (!good) {
            rec_Delete(rec);
        } else if (c_ssimfile_rec_N(*rec.p_ssimfile) > 1) {
            // a row whose order key sorts before the row above it ends the order
            apm::FSsimfile &ssimfile = *rec.p_ssimfile;
            apm::FRec &prev = *c_ssimfile_rec_Find(ssimfile, c_ssimfile_rec_N(ssimfile) - 2);
            ssimfile.keysorted = ssimfile.keysorted && !algo::strptr_Lt(GetOrderKey(rec), GetOrderKey(prev));
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the index of the first row of ROW whose order key does not sort before
// KEY.  ROW is in the order of its order key.
static i32 LowerBoundRec(algo::aryptr<apm::FRec*> row, algo::strptr key) {
    i32 lo = 0;
    i32 hi = row.n_elems;
    while (lo < hi) {
        i32 mid = lo + (hi - lo) / 2;
        if (algo::strptr_Lt(GetOrderKey(*row[mid]), key)) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

// -----------------------------------------------------------------------------

// Return TRUE when REC matches every field term of PKGKEY.
// A term names a field by pattern and gives the values the field may hold.  Each
// attribute of the row whose name the term matches must hold such a value, and
// a row with no such attribute fails the term, so a key whose term misspells its
// field selects nothing and apm -check reports it as apm.emptykey.
static bool KeyTermsMatchQ(apm::FPkgkey &pkgkey, apm::FRec &rec) {
    bool ret = true;
    ind_beg(apm::pkgkey_where_curs, term, pkgkey) if (ret) {
        bool seen = false;
        ind_beg(algo::Tuple_attrs_curs, attr, rec.tuple) {
            if (Regx_Match(term.name, attr.name)) {
                seen = true;
                ret = ret && Regx_Match(term.value, attr.value);
            }
        }ind_end;
        ret = ret && seen;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Add any records from ssimfile SSIMFILE matching regx VALUE_REGX and the field
// terms of PKGKEY to ZD_CHOOSEREC (initial selection), in file order.  A blocked
// record is never chosen.
//
// A pattern key is mostly a fixed prefix followed by %, as in
// dev.gitfile:txt/exe/amc/%, and only the rows under that prefix can match it.
// acr writes a table in the order of its order key (SetOrderexpr), which is
// the whole key or a left part of it.  A key that starts with the prefix has an
// order key that starts with the same left part of the prefix, so the rows that
// can match form one run, found by binary search.  The walk visits that run
// alone, and the run is in file order, which is the order a package lists its
// records in.  dmmeta.field is ordered by ctype, so amc.FCtype% walks the
// fields of amc, and dmmeta.Ctype.% walks those of dmmeta.Ctype.  A table
// whose rows arrived out of that order is walked whole.
static void ChooseRec(apm::FSsimfile &ssimfile, algo_lib::Regx &value_regx, apm::FPkgkey &pkgkey) {
    if (literal_Get(value_regx.flags)) {
        tempstr key=tempstr()<<ssimfile.ssimfile<<":"<<value_regx.expr;
        apm::FRec *rec=apm::ind_rec_Find(key);
        if (rec && !rec->blocked && KeyTermsMatchQ(pkgkey, *rec)) {
            zd_chooserec_Insert(*rec);
        }
    } else {
        bool prefix = ssimfile.keysorted && fixed_Get(value_regx.flags) && anchorbeg_Get(value_regx.flags);
        algo::strptr bound = prefix ? Pathcomp(value_regx.lit, ssimfile.orderexpr) : algo::strptr();
        algo::aryptr<apm::FRec*> row = c_ssimfile_rec_Getary(ssimfile);
        i32 i = prefix ? LowerBoundRec(row, bound) : 0;
        while (i < row.n_elems && StartsWithQ(GetOrderKey(*row[i]), bound)) {
            apm::FRec &rec = *row[i];
            if (!rec.blocked && Regx_Match(value_regx,attrs_Find(rec.tuple,0)->value) && KeyTermsMatchQ(pkgkey, rec)) {
                zd_chooserec_Insert(rec);
            }
            i++;
        }
    }
}

// -----------------------------------------------------------------------------

// Return the dmmeta.ssimfile record of ctype record REC, or NULL when REC is not
// a ctype or the ctype is not a table's row.
static apm::FRec *GetCtypeSsimfileRec(apm::FRec &rec) {
    apm::FCtype *ctype = rec.p_ssimfile->ssimfile == "dmmeta.ctype" ? apm::ind_ctype_Find(Pathcomp(rec.rec,":LR")) : NULL;
    return ctype && ctype->c_ssimfile ? apm::ind_rec_Find(tempstr() << "dmmeta.ssimfile:" << ctype->c_ssimfile->ssimfile) : NULL;
}

// -----------------------------------------------------------------------------

// Add REC to ZD_CHOOSEREC together with every record it owns, transitively.
// A ctype also brings its ssimfile, which amc requires of a table's row type.
// The rows of a table that a program loads belong to whichever package owns each
// row, so they do not come with it; a row the program's code names comes through
// the symbol scan.  A record that is already whole stops the walk.
// A target brings its namespace whole, because its sources compile against the
// code amc generates from the whole schema, and reaching those records one
// reference at a time misses some.  The walk does not enter a blocked record.
static void SelectWhole(apm::FRec &rec) {
    if (!rec.whole && !rec.blocked) {
        rec.whole = true;
        zd_chooserec_Insert(rec);
        ind_beg(apm::rec_c_child_curs, childrec, rec) {
            SelectWhole(childrec);
        }ind_end;
        apm::FRec *ssimfile_rec = GetCtypeSsimfileRec(rec);
        if (ssimfile_rec) {
            SelectWhole(*ssimfile_rec);
        }
        apm::FRec *ns_rec = rec.p_ssimfile->ssimfile == dmmeta_Ssimfile_ssimfile_dev_target ? apm::ind_rec_Find(tempstr() << "dmmeta.ns:" << Pathcomp(rec.rec, ":LR")) : NULL;
        if (ns_rec) {
            SelectWhole(*ns_rec);
        }
    }
}

// -----------------------------------------------------------------------------

// Add owner REC to ZD_CHOOSEREC with the records that extend it.  A ctype comes
// whole, because a ctype missing a field is a different struct.
// An extension is a child in the owner's namespace keyed exactly like the owner:
// dmmeta.nsx:amc extends dmmeta.ns:amc, while dmmeta.ctype:amc.FCtype is a
// separate entity.  A row of another namespace with the same key, such as
// dev.target:amc, stays behind.
// An owner also brings the files it owns through an ssimreq under txt/ and
// include/, such as txt/ssimdb/atfdb/README.md, which abt_md links to from every
// table, and include/<ns>.inl.h of an ssimdb namespace.  An owner already chosen
// is walked once.  The walk does not enter a blocked record.
static void SelectOwner(apm::FRec &rec) {
    if (rec.p_ssimfile->ssimfile == "dmmeta.ctype") {
        SelectWhole(rec);
    } else if (!zd_chooserec_InLlistQ(rec) && !rec.blocked) {
        algo::strptr key = Pathcomp(rec.rec,":LR");
        algo::strptr ns = Pathcomp(rec.rec,".LL");
        zd_chooserec_Insert(rec);
        ind_beg(apm::rec_c_child_curs, childrec, rec) {
            algo::strptr childkey = Pathcomp(childrec.rec,":LR");
            if (childkey == key && Pathcomp(childrec.rec,".LL") == ns) {
                if (!childrec.blocked) {
                    zd_chooserec_Insert(childrec);
                }
            } else if (childrec.p_ssimfile->ssimfile == dmmeta_Ssimfile_ssimfile_dev_gitfile && (StartsWithQ(childkey, "txt/") || StartsWithQ(childkey, "include/"))) {
                SelectWhole(childrec);
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Return the pkgrec through which PACKAGE holds REC, or NULL when it does not.
static apm::FPkgrec *FindPkgrec(apm::FRec &rec, apm::FPackage &package) {
    apm::FPkgrec *ret = NULL;
    ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, rec) {
        if (pkgrec.p_package == &package) {
            ret = &pkgrec;
            break;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Read the field terms of PKGKEY into its where list, and return the pattern
// the key gives for the primary key.  A key is an acr query: `<ssimfile>:<pattern>`,
// then any number of `<field>:<pattern>` terms separated by spaces, so
// `dmmeta.field:% reftype:Tary` selects the fields that are arrays.  The terms are
// read once per evaluation, so the walk over the table compiles no pattern per row.
static algo::strptr ReadKeyTerms(apm::FPkgkey &pkgkey) {
    algo::strptr query = Pathcomp(key_Get(pkgkey), ":LR");
    where_RemoveAll(pkgkey);
    ind_beg(algo::Word_curs, word, Pathcomp(query, " LR")) {
        apm::AttrRegx &term = where_Alloc(pkgkey);
        Regx_ReadAcr(term.name, Pathcomp(word, ":LL"), true);
        Regx_ReadAcr(term.value, Pathcomp(word, ":LR"), true);
    }ind_end;
    return Pathcomp(query, " LL");
}

// -----------------------------------------------------------------------------

// Evaluate regx in PKGKEY over the rows of the one table the key names,
// compute transitive closure according to pkgkey.up, pkgkey.down, pkgkey.ref, pkgkey.exclude
// and add the selected records to the empty global zd_selrec table.  The counts
// PKGKEY records, and the records each closure starts from, are read off that
// table, so it holds this key's records alone.
static void SelectPkgkeyRecs(apm::FPkgkey &pkgkey) {
    algo_lib::Regx value_regx;
    Regx_ReadAcr(value_regx,ReadKeyTerms(pkgkey),true);
    vrfy_(!apm::zd_chooserec_N());
    vrfy_(!apm::zd_selrec_N());
    // produce initial chooserec selection from the one table the key names
    if (apm::FSsimfile *ssimfile=apm::ind_ssimfile_Find(ssimfile_Get(pkgkey))) {
        ChooseRec(*ssimfile,value_regx,pkgkey);
    }

    // explicit pkgkey selection
    ind_beg(apm::_db_zd_chooserec_curs,rec,apm::_db) {
        zd_selrec_Insert(rec);
    }ind_end;
    pkgkey.n_explicit = apm::zd_selrec_N();

    apm::zd_chooserec_RemoveAll();

    // closure down
    if (pkgkey.down) {
        // restore original zd_chooserec list
        apm::FRec* r = apm::zd_selrec_First();
        for(u32 i = 0; i < pkgkey.n_explicit; ++i) {
            apm::zd_chooserec_Insert(*r);
            r = apm::zd_selrec_Next(*r);
        }

        // add referencing records in steps; zd_chooserec grows as we scan it, and each
        // new record gets level=parent.level+1
        ind_beg(apm::_db_zd_chooserec_curs, rec, apm::_db) {
            ind_beg(apm::rec_c_child_curs, childrec, rec) {
                if (!zd_chooserec_InLlistQ(childrec) && !childrec.blocked) {
                    prcat(verbose2, pkgkey.pkgkey << ": adding child " << childrec.rec << ", level " << rec.level + 1);
                    zd_chooserec_Insert(childrec);
                    childrec.level = rec.level + 1;
                }
            }ind_end;
        }ind_end;

        // reset level, and add choosen records to zd_selrec
        ind_beg(apm::_db_zd_chooserec_curs, rec, apm::_db) {
            zd_selrec_Insert(rec);
            rec.level = 0;
        }ind_end;
        // clear zd_chooserec
        apm::zd_chooserec_RemoveAll();

        pkgkey.n_down = apm::zd_selrec_N() - pkgkey.n_explicit;
    }

    // closure up
    if (pkgkey.up) {
        // restore original zd_chooserec list
        apm::FRec* r = apm::zd_selrec_First();
        for(u32 i = 0; i < pkgkey.n_explicit; ++i) {
            apm::zd_chooserec_Insert(*r);
            r = apm::zd_selrec_Next(*r);
        }

        // add referenced records in steps
        ind_beg(apm::_db_zd_chooserec_curs, rec, apm::_db) {
            ind_beg(apm::rec_c_parent_curs, parentrec, rec) {
                if (!zd_chooserec_InLlistQ(parentrec) && !parentrec.blocked) {
                    prcat(verbose2, pkgkey.pkgkey << ": adding parent " << parentrec.rec << ", level " << rec.level + 1);
                    zd_chooserec_Insert(parentrec);
                    parentrec.level = rec.level + 1;
                }
            }ind_end;
        }ind_end;

        // reset level, and add choosen records to zd_selrec
        ind_beg(apm::_db_zd_chooserec_curs, rec, apm::_db) {
            zd_selrec_Insert(rec);
            rec.level = 0;
        }ind_end;
        // clear zd_chooserec
        apm::zd_chooserec_RemoveAll();

        pkgkey.n_up = apm::zd_selrec_N() - pkgkey.n_explicit - pkgkey.n_down;
    }

    // Closure over references: a referenced record comes whole and an owner alone (abt.FTarget.base
    // needs dev.Target in full but only dmmeta.ns:dev).  Their references are followed in turn.
    if (pkgkey.ref) {
        u32 n_before = apm::zd_selrec_N();
        ind_beg(apm::_db_zd_selrec_curs, rec, apm::_db) {
            zd_chooserec_Insert(rec);
        }ind_end;
        ind_beg(apm::_db_zd_chooserec_curs, rec, apm::_db) {
            ind_beg(apm::rec_c_parent_curs, parentrec, rec) {
                SelectOwner(parentrec);
            }ind_end;
            ind_beg(apm::rec_c_ref_curs, refrec, rec) {
                SelectWhole(refrec);
            }ind_end;
        }ind_end;
        ind_beg(apm::_db_zd_chooserec_curs, rec, apm::_db) {
            zd_selrec_Insert(rec);
            rec.whole = false;
        }ind_end;
        apm::zd_chooserec_RemoveAll();
        pkgkey.n_ref = apm::zd_selrec_N() - n_before;
    }

    // clear zd_chooserec
    apm::zd_chooserec_RemoveAll();
}

// -----------------------------------------------------------------------------

// True when every record REC owns is a file.  A file owns no records, so such
// a row is a leaf of the schema.
static bool OwnsNoRecordQ(apm::FRec &rec) {
    bool ret = true;
    ind_beg(apm::rec_c_child_curs, childrec, rec) {
        ret = ret && childrec.p_ssimfile->ssimfile == dmmeta_Ssimfile_ssimfile_dev_gitfile;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when REC references PARENT, rather than being owned by it.
static bool RefQ(apm::FRec &rec, apm::FRec &parent) {
    bool ret = false;
    ind_beg(apm::rec_c_ref_curs, refrec, rec) {
        ret = ret || &refrec == &parent;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when a package that extends PACKAGE holds REC, which takes REC out of
// PACKAGE's content.
static bool ExtenderHoldsQ(apm::FRec &rec, apm::FPackage &package) {
    bool ret = false;
    ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, rec) {
        ind_beg(apm::package_c_pkgdep_curs, pkgdep, *pkgrec.p_package) {
            ret = ret || (pkgdep.pkgdeptype == apm::dev_pkgdeptype_extend && pkgdep.p_parent == &package);
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when REC configures a record of some package, and a package that extends
// that package holds REC.  Such a row is the extender's addition to the base's
// record, and no other package adopts it.
static bool ExtensionRowQ(apm::FRec &rec) {
    bool ret = false;
    ind_beg(apm::rec_c_parent_curs, parentrec, rec) if (!RefQ(rec, parentrec)) {
        ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, parentrec) {
            ret = ret || ExtenderHoldsQ(rec, *pkgrec.p_package);
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the pkgrec through which PACKAGE holds REC when no other package in the
// carrier set holds it and a key with ref:Y brought it, else NULL.  A key
// without ref:Y asks for exactly what it names.
static apm::FPkgrec *FindOwnPkgrec(apm::FRec &rec, apm::FPackage &package) {
    apm::FPkgrec *ret = FindPkgrec(rec, package);
    if (ret && !ret->p_pkgkey->ref) {
        ret = NULL;
    }
    ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, rec) {
        if (pkgrec.p_package != &package && pkgrec.p_package->visited) {
            ret = NULL;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when REC is a row of a package definition: a dev.package, dev.pkgkey,
// dev.pkgdep or dev.pkgfile row.  Such a row travels with its package's
// definition (SelectDefinition) and in no other way.  A key row references the
// table its key names, so treating it as configuration of that table would carry
// a row that the package's own tree leaves out.
static bool DefinitionRowQ(apm::FRec &rec) {
    algo::strptr ssimfile = rec.p_ssimfile->ssimfile;
    return ssimfile == dmmeta_Ssimfile_ssimfile_dev_package
        || ssimfile == dmmeta_Ssimfile_ssimfile_dev_pkgkey
        || ssimfile == dmmeta_Ssimfile_ssimfile_dev_pkgdep
        || ssimfile == dmmeta_Ssimfile_ssimfile_dev_pkgfile;
}

// -----------------------------------------------------------------------------

// Add to PACKAGE every row that configures a record the package holds.
// Take dev.syslibuname:ssl/Linux, which says Linux links OpenSSL as -lssl.  The
// row is owned by dev.syslib:ssl, its owner being the record its key begins
// with, and references dev.uname:Linux.  A package that carries the library
// needs the row to link on Linux.  The row comes through the key that brought the
// record it configures, whole, with any file it owns, when it references a
// record that the package holds and no package it carries does, and the package
// or a package it carries holds every record the row names.
// A row that owns nothing but files configures its owner when that owner is the
// package's alone: dmmeta.nsinclude:kafka2/include/lib_kafka.h makes kafka2's
// generated code see lib_kafka.  A row that owns records, such as a ctype, is an
// entity of its own.
// A row with no owner, such as a dev.syslib row, is a catalog entry that a
// package names itself.  A row that names a record nobody here carries stays
// behind.  A source file is not a configuring row, since it comes with its
// target.  A row stays out when a package extending PACKAGE holds it, when the
// package's exclusion keys take it out, when an extender of its owner's package
// holds it (dev.targdep:atf_unit.lib_h2 belongs with the unit tests), or when it
// configures a record the package shares with a package it carries.  A row of a
// package definition is never configuration (DefinitionRowQ).
static void SelectConfigRow(apm::FPackage &package) {
    // what the package's exclusion keys take out stays out; each key is
    // evaluated on its own, so its closure starts from the records it names
    apm::zd_selrec_RemoveAll();
    ind_beg(apm::package_zd_pkgkey_curs, pkgkey, package) if (pkgkey.exclude) {
        SelectPkgkeyRecs(pkgkey);
        ind_beg(apm::_db_zd_selrec_curs, rec, apm::_db) {
            rec.exclude = true;
        }ind_end;
        apm::zd_selrec_RemoveAll();
    }ind_end;
    apm::SetCarrier(&package);
    ind_beg(apm::_db_zd_rec_curs, rec, apm::_db) if (rec.p_ssimfile->ssimfile != dmmeta_Ssimfile_ssimfile_dev_gitfile && !DefinitionRowQ(rec) && !apm::CarriedQ(rec) && !rec.exclude) {
        apm::FPkgrec *via = NULL;
        bool met = c_parent_N(rec) > c_ref_N(rec);
        ind_beg(apm::rec_c_parent_curs, parentrec, rec) {
            met = met && apm::CarriedQ(parentrec);
        }ind_end;
        ind_beg(apm::rec_c_ref_curs, refrec, rec) if (met) {
            via = via ? via : FindOwnPkgrec(refrec, package);
        }ind_end;
        // a leaf row configures its owner, when the owner is this package's
        ind_beg(apm::rec_c_parent_curs, parentrec, rec) if (met && OwnsNoRecordQ(rec) && !RefQ(rec, parentrec)) {
            via = via ? via : FindOwnPkgrec(parentrec, package);
        }ind_end;
        if (via && met && !ExtenderHoldsQ(rec, package) && !ExtensionRowQ(rec)) {
            SelectWhole(rec);
            ind_beg(apm::_db_zd_chooserec_curs, chosen, apm::_db) if (!chosen.p_via) {
                chosen.p_via = via->p_pkgkey;
            }ind_end;
        }
    }ind_end;
    apm::SetCarrier(NULL);
    ind_beg(apm::_db_zd_rec_curs, rec, apm::_db) {
        rec.exclude = false;
    }ind_end;
    ind_beg(apm::_db_zd_chooserec_curs, rec, apm::_db) {
        apm::FPkgrec& pkgrec = apm::pkgrec_Alloc();
        pkgrec.p_package    = &package;
        pkgrec.p_rec        = &rec;
        pkgrec.p_pkgkey     = rec.p_via;
        vrfy(pkgrec_XrefMaybe(pkgrec), algo_lib::_db.errtext);
        rec.p_via = NULL;
        rec.whole = false;
    }ind_end;
    apm::zd_chooserec_RemoveAll();
}

// -----------------------------------------------------------------------------

// True when the exclusion key PKGKEY withholds the file that a dev.pkgfile row
// of the same package puts at that path.  Take a package that excludes
// lib/AGENTS.md and maps its own doc/agents.md to that path.  The exclusion has
// to travel with the definition, so the package's tree projects the same set.
static bool MappedExclusionQ(dev::Pkgkey &pkgkey) {
    algo::strptr key = dev::key_Get(pkgkey);
    tempstr dest(tempstr() << dev::package_Get(pkgkey) << "/" << Pathcomp(key,":LR"));
    return pkgkey.exclude && StartsWithQ(key,"dev.gitfile:") && apm::ind_pkgfile_Find(dest) != NULL;
}

// Return the package whose definition the ssim row LINE belongs to, or an empty
// string.  A definition is the package's dev.package row and the dev.pkgkey,
// dev.pkgdep and dev.pkgfile rows keyed under it.  An exclusion key is no part
// of it, because it names what this tree withholds and may match nothing in a
// tree without those records.  The exception is the exclusion of a path the
// package's own mapping fills (MappedExclusionQ).  Keywords stay out, since
// dev.pkgkeyword lists the words a package must not contain.
tempstr apm::GetDefinedPackage(algo::strptr line) {
    tempstr ret;
    algo::strptr head = algo::GetTypeTag(line);
    dev::Package package;
    dev::Pkgkey pkgkey;
    dev::Pkgdep pkgdep;
    dev::Pkgfile pkgfile;
    if (head == dmmeta_Ssimfile_ssimfile_dev_package && dev::Package_ReadStrptrMaybe(package, line)) {
        ret = package.package;
    } else if (head == dmmeta_Ssimfile_ssimfile_dev_pkgkey && dev::Pkgkey_ReadStrptrMaybe(pkgkey, line) && (!pkgkey.exclude || MappedExclusionQ(pkgkey))) {
        ret = dev::package_Get(pkgkey);
    } else if (head == dmmeta_Ssimfile_ssimfile_dev_pkgdep && dev::Pkgdep_ReadStrptrMaybe(pkgdep, line)) {
        ret = dev::package_Get(pkgdep);
    } else if (head == dmmeta_Ssimfile_ssimfile_dev_pkgfile && dev::Pkgfile_ReadStrptrMaybe(pkgfile, line)) {
        ret = dev::package_Get(pkgfile);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Add to PACKAGE the rows of its own definition (GetDefinedPackage), through the
// key DefOwnKey derives, which brought the package record.  A clone of an SDK
// package runs apm <sdk> -build and needs these rows to know the package at all.
// The pass runs after the exclusions and the subtraction, because openacr
// excludes the package tables whole and a later exclusion would take openacr's
// own rows too.
static void SelectDefinition(apm::FPackage &package) {
    tempstr reckey(tempstr() << dmmeta_Ssimfile_ssimfile_dev_package << ":" << package.package);
    apm::FPkgkey *pkgkey = apm::ind_pkgkey_Find(dev::Pkgkey_Concat_package_key(package.package, reckey));
    apm::FRec *rec = apm::ind_rec_Find(reckey);
    if (pkgkey && rec) {
        ind_beg(apm::rec_c_child_curs, childrec, *rec) {
            if (!FindPkgrec(childrec, package) && apm::GetDefinedPackage(tempstr() << childrec.tuple) == package.package) {
                apm::FPkgrec& pkgrec = apm::pkgrec_Alloc();
                pkgrec.p_package    = &package;
                pkgrec.p_rec        = &childrec;
                pkgrec.p_pkgkey     = pkgkey;
                vrfy(pkgrec_XrefMaybe(pkgrec), algo_lib::_db.errtext);
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// return TRUE if the field is a valid edge for transitive closure.
// The field is chosen if it's the pkey, or a leftmost subtring of pkey
static bool LeftCheckQ(apm::FField &field) {
    apm::FCtype &ctype=*field.p_ctype;
    bool ret=field.reftype == dmmeta_Reftype_reftype_Pkey;
    apm::FField *pkey =c_field_Find(ctype,0);
    if (pkey) {
        ret = pkey==&field
            || (field.c_substr && field.c_substr->srcfield==pkey->field && algo::LeftPathcompQ(field.c_substr->expr.value));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Set the visited flag on PACKAGE and on every package whose content it carries:
// its pkgdep parents, transitively, and its contain children.
static void MarkCarrier(apm::FPackage &package) {
    if (!package.visited) {
        package.visited = true;
        ind_beg(apm::package_c_pkgdep_curs, pkgdep, package) {
            MarkCarrier(*pkgdep.p_parent);
        }ind_end;
        ind_beg(apm::package_c_pkgdep_parent_curs, pkgdep, package) {
            if (pkgdep.pkgdeptype == apm::dev_pkgdeptype_contain) {
                MarkCarrier(*pkgdep.p_package);
            }
        }ind_end;
    }
}

// Make PACKAGE and the packages whose content it carries the carriers that
// CarriedQ asks about.  With PACKAGE NULL there is no carrier.
void apm::SetCarrier(apm::FPackage *package) {
    ind_beg(apm::_db_package_curs, other, apm::_db) {
        other.visited = false;
    }ind_end;
    if (package) {
        MarkCarrier(*package);
    }
}

// Make the selected packages the carriers that CarriedQ asks about: the set a
// push or a comparison with the origin sends together.
void apm::SetCarrierSelected() {
    SetCarrier(NULL);
    ind_beg(apm::_db_zd_sel_package_curs, package, apm::_db) {
        package.visited = true;
    }ind_end;
}

// Return true if a carrier set by SetCarrier holds REC.
bool apm::CarriedQ(apm::FRec &rec) {
    bool ret = false;
    ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, rec) {
        if (pkgrec.p_package->visited) {
            ret = true;
            break;
        }
    }ind_end;
    return ret;
}

// True when the carrier set builds the target that compiles source file FILE,
// so a record whose user function FILE defines needs FILE there.
static bool BuildsDefinerQ(apm::FRec &file) {
    return file.p_target && apm::CarriedQ(*file.p_target);
}

// -----------------------------------------------------------------------------

// True when the carrier set lacks REC.  With SPREAD, REC must also be one of the
// records the last round removed, in zd_droprec.
static bool LostQ(apm::FRec &rec, bool spread) {
    return !apm::CarriedQ(rec) && (!spread || apm::zd_droprec_InLlistQ(rec));
}

// -----------------------------------------------------------------------------

// Insert REC into zd_selrec when PACKAGE cannot carry it.  REC is unmet when it
// requires a parent the package lacks, when the package lacks the table REC is a
// row of, or when the package builds a target that defines REC's user function in
// a file it lacks.  With SPREAD only the records the last round removed count, and
// a parent that REC references counts as well, so a removal spreads and an
// absence the package never held does not.
static void SelectUnmet(apm::FPackage &package, apm::FRec &rec, bool spread) {
    apm::FRec *lack = NULL;
    algo::strptr relation;
    if (spread) {
        ind_beg(apm::rec_c_parent_curs, parentrec, rec) if (!lack && LostQ(parentrec, spread)) {
            lack = &parentrec;
            relation = "references";
        }ind_end;
    }
    ind_beg(apm::rec_c_req_curs, reqrec, rec) if (!lack && LostQ(reqrec, spread)) {
        lack = &reqrec;
        relation = "requires";
    }ind_end;
    // a row is read through its table, so a tree without the table drops it
    apm::FRec *table = apm::ind_rec_Find(tempstr() << dmmeta_Ssimfile_ssimfile_dmmeta_ssimfile << ":" << rec.p_ssimfile->ssimfile);
    if (!lack && table && LostQ(*table, spread)) {
        lack = table;
        relation = "table";
    }
    apm::FRec *definer = NULL;
    bool defined = false;
    ind_beg(apm::rec_c_def_curs, defrec, rec) {
        defined = defined || apm::CarriedQ(defrec);
        if (!definer && LostQ(defrec, spread) && BuildsDefinerQ(defrec)) {
            definer = &defrec;
        }
    }ind_end;
    if (!lack && definer && !defined) {
        lack = definer;
        relation = "defined_in";
    }
    if (lack) {
        prcat(verbose, "apm.unmet"
              <<Keyval("package",package.package)
              <<Keyval("rec",rec.rec)
              <<Keyval(relation,lack->rec));
        apm::zd_selrec_Insert(rec);
    }
}

// -----------------------------------------------------------------------------

// Remove from PACKAGE every record whose required parent the package does not
// carry, and every record whose user function no carried file defines in a
// target the package builds.  Then remove every record that references, requires
// or is defined by a removed one, until none is left.
// Take cpp/gen/sampdb_gen.cpp, which requires its namespace sampdb.  A package
// without sampdb cannot regenerate the file, so it leaves, and the next round
// takes the source row.  Only a removal spreads: a record that references
// something the package never held stays.
static void DropUnmet(apm::FPackage &package) {
    apm::SetCarrier(&package);
    apm::zd_selrec_RemoveAll();
    ind_beg(apm::package_zd_pkgrec_curs, pkgrec, package) {
        SelectUnmet(package, *pkgrec.p_rec, false);
    }ind_end;
    while (apm::zd_selrec_N() > 0) {
        ind_beg(apm::_db_zd_selrec_curs, rec, apm::_db) {
            apm::zd_droprec_Insert(rec);
        }ind_end;
        apm::DropSelectedPkgrec(package);
        apm::zd_selrec_RemoveAll();
        ind_beg(apm::package_zd_pkgrec_curs, pkgrec, package) {
            SelectUnmet(package, *pkgrec.p_rec, true);
        }ind_end;
    }
    apm::zd_droprec_RemoveAll();
    apm::SetCarrier(NULL);
}

// -----------------------------------------------------------------------------

// True when BASE carries REC and keeps it through the subtraction of an extender:
// the extender leaves REC alone, or BASE names REC outright (DropSelectedPkgrec).
static bool KeepsQ(apm::FPackage &base, apm::FRec &rec) {
    bool ret = false;
    ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, rec) {
        ret = ret || (pkgrec.p_package == &base
                      && (!apm::zd_selrec_InLlistQ(rec) || NamesRecQ(*pkgrec.p_pkgkey, rec)));
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Take out of zd_selrec every record that exists only with records BASE carries.
// Take a generated file, which exists because its namespace has C++ output, of a
// namespace BASE carries.  An extender that claims the library compiling the file
// reaches the file through that claim, and subtracting the extender's records
// would take the file from the package that owns its namespace.  So a record
// whose every requirement BASE carries stays with BASE.  A source file's
// requirement on the records of the user functions it defines is not of that
// kind, so such a file stays subject to the subtraction.
// A record that a record BASE keeps requires stays too, at any depth.  Take
// dev.readmefile:txt/rule/llt.md, which the ssimreq on every txt/%.md gitfile
// requires.  openacr names the gitfile outright and keeps it, and an extender
// that claims txt/rule/% would otherwise take the readmefile, so the openacr
// tree would fail acr -check.
static void KeepBaseOwned(apm::FPackage &base) {
    apm::SetCarrier(&base);
    // a record kept in one round keeps the records it requires in the next, so repeat
    // until a round keeps nothing more
    bool more = true;
    while (more) {
        apm::zd_droprec_RemoveAll();
        ind_beg(apm::_db_zd_selrec_curs, rec, apm::_db) {
            bool owned = c_req_N(rec) > 0 && c_extrn_N(rec) == 0;
            ind_beg(apm::rec_c_req_curs, reqrec, rec) {
                owned = owned && apm::CarriedQ(reqrec);
            }ind_end;
            ind_beg(apm::rec_c_reqparent_curs, parent, rec) {
                owned = owned || KeepsQ(base, parent);
            }ind_end;
            if (owned) {
                apm::zd_droprec_Insert(rec);
            }
        }ind_end;
        more = !apm::zd_droprec_EmptyQ();
        ind_beg(apm::_db_zd_droprec_curs, rec, apm::_db) {
            apm::zd_selrec_Remove(rec);
        }ind_end;
    }
    apm::zd_droprec_RemoveAll();
    apm::SetCarrier(NULL);
}

// -----------------------------------------------------------------------------

// Take out of PACKAGE every record that its keys reach only through a record the
// package does not hold.
// Take dev.envvar:GIT_DIR, which only the driver cpp/atf_comp/gli.cpp names.  A
// package whose key dmmeta.ns:atf_comp reaches the driver reaches the variable
// through it.  An extender claims the driver, the subtraction takes it out, and
// the variable stays with no reason to be carried.  A tree that receives the
// package has no driver and drops the variable on the next production.  An
// exclusion strands records the same way.
// A projection of a projection has to be the same set, which apm <package> -build
// inside a distribution relies on.  So each key's closure is walked again,
// entering only records the package holds, and a held record the walk misses
// leaves.  The key's counts, which the emptykey check reads, stay as the first
// walk left them.
static void DropStranded(apm::FPackage &package) {
    apm::zd_droprec_RemoveAll();
    ind_beg(apm::_db_zd_rec_curs, rec, apm::_db) {
        rec.blocked = !FindPkgrec(rec, package);
    }ind_end;
    ind_beg(apm::package_zd_pkgrec_curs, pkgrec, package) {
        apm::zd_droprec_Insert(*pkgrec.p_rec);
    }ind_end;
    ind_beg(apm::package_zd_pkgkey_curs, pkgkey, package) if (!pkgkey.exclude && !pkgkey.stub) {
        u32 n_explicit = pkgkey.n_explicit;
        u32 n_down = pkgkey.n_down;
        u32 n_up = pkgkey.n_up;
        u32 n_ref = pkgkey.n_ref;
        apm::zd_selrec_RemoveAll();
        SelectPkgkeyRecs(pkgkey);
        ind_beg(apm::_db_zd_selrec_curs, rec, apm::_db) {
            apm::zd_droprec_Remove(rec);
        }ind_end;
        pkgkey.n_explicit = n_explicit;
        pkgkey.n_down = n_down;
        pkgkey.n_up = n_up;
        pkgkey.n_ref = n_ref;
    }ind_end;
    apm::zd_selrec_RemoveAll();
    ind_beg(apm::_db_zd_droprec_curs, rec, apm::_db) {
        prcat(verbose, "apm.stranded" << Keyval("package", package.package) << Keyval("rec", rec.rec));
        apm::zd_selrec_Insert(rec);
    }ind_end;
    apm::DropSelectedPkgrec(package);
    apm::zd_selrec_RemoveAll();
    apm::zd_droprec_RemoveAll();
    ind_beg(apm::_db_zd_rec_curs, rec, apm::_db) {
        rec.blocked = false;
    }ind_end;
}

// -----------------------------------------------------------------------------

// True when a key of PACKAGE other than a stub key names REC outright.
// Such a key is spelled `<package>/<rec>`, so one lookup finds it.
static bool NamedByPackageQ(apm::FRec &rec, apm::FPackage &package) {
    apm::FPkgkey *pkgkey = apm::ind_pkgkey_Find(dev::Pkgkey_Concat_package_key(package.package, rec.rec));
    return pkgkey && !pkgkey->stub && !pkgkey->exclude && apm::NamesRecQ(*pkgkey, rec);
}

// -----------------------------------------------------------------------------

// Mark the records of PACKAGE that its stub keys match, so the package carries
// those files as stubs.  A stub key selects nothing itself, and a file the
// package names outright leaves whole.
static void MarkStub(apm::FPackage &package) {
    ind_beg(apm::package_zd_pkgkey_curs, pkgkey, package) if (pkgkey.stub) {
        apm::zd_selrec_RemoveAll();
        SelectPkgkeyRecs(pkgkey);
        ind_beg(apm::_db_zd_selrec_curs, rec, apm::_db) if (!NamedByPackageQ(rec, package)) {
            // a package that holds the file through several keys holds it once
            ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, rec) if (pkgrec.p_package == &package) {
                pkgrec.stub = true;
            }ind_end;
        }ind_end;
    }ind_end;
    apm::zd_selrec_RemoveAll();
}

// -----------------------------------------------------------------------------

// Return the text a package carries in place of the file PATH when it carries
// the file as a stub: the page's title and anchor, so links still land, and one
// sentence saying the rest stays with the source tree.  A file that is not
// markdown is carried empty.
tempstr apm::GetStubText(algo::strptr path) {
    tempstr ret;
    if (EndsWithQ(path, ".md")) {
        bool title = false;
        bool done = false;
        ind_beg(algo::FileLine_curs, line, path) if (!done) {
            if (!title && StartsWithQ(line, "## ")) {
                ret << line << eol;
                title = true;
            } else if (title && StartsWithQ(line, "<a href=")) {
                ret << line << eol;
                done = true;
            } else if (title) {
                done = true;
            }
        }ind_end;
        ret << eol << "This page is not part of this distribution." << eol;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the text a package publishes for the file PATH: the stub text when
// STUB, else the file itself.
tempstr apm::GetPublishText(algo::strptr path, bool stub) {
    return stub ? apm::GetStubText(path) : algo::FileToString(path);
}

// -----------------------------------------------------------------------------

// Return true when PACKAGE carries REC as a stub.
bool apm::StubQ(apm::FRec &rec, apm::FPackage &package) {
    apm::FPkgrec *pkgrec = FindPkgrec(rec, package);
    return pkgrec && pkgrec->stub;
}

// -----------------------------------------------------------------------------

// Load all records (FRec) from dataset _db.cmdline.data_in, set up their
// p_ssimfile, pkey and tuple, and index them in zd_rec and c_ssimfile_rec.
// Fill c_child and c_left_child with the records that refer to each record.
// Evaluate the ssimreq rules and add each match to its key.  For each match
// between FPkgkey and FRec, create an FPkgrec and group it by FRec
// (zd_rec_pkgrec) and by FPackage (zd_rec), which allows full analysis of
// package composition.
void apm::LoadRecs() {
    SetOrderexpr();
    if (DirectoryQ(_db.cmdline.data_in)) {
        // load all ssimfile records
        // use acr with `-rowid` option to capture correct rowids
        command::acr_proc acr;
        acr.cmd.in=_db.cmdline.data_in;
        acr.cmd.query="%";
        acr.cmd.loose=true;
        acr.cmd.rowid=true;
        // apm reads each row as a tuple, so column alignment is wasted work
        acr.cmd.pretty=false;
        algo_lib::FTempfile tempfile;
        TempfileInitX(tempfile, "apm.recs");
        acr.proc.fstdout << ">"<<tempfile.filename;
        // The redirect truncated the file before the child ran, so a failed child hands the run an
        // empty database, which reads as an empty package.
        acr_ExecX(acr);
        LoadRecsFile(tempfile.filename);
    } else {
        LoadRecsFile(_db.cmdline.data_in);
    }
    verblog("loaded "<<ind_rec_N()<<" records");
    // build graph of all records
    // compute c_child, c_leftchild
    ind_beg(_db_zd_rec_curs, rec, _db) {
        ind_beg(ctype_c_field_curs, field, *rec.p_ssimfile->p_ctype) if (field.reftype == dmmeta_Reftype_reftype_Pkey) {
            algo::Attr *attr = attr_Find(rec.tuple,name_Get(field.c_substr ? *field.c_substr->p_srcfield:field));
            if (attr && field.p_arg->c_ssimfile) {
                algo::strptr value = field.c_substr ? Pathcomp(attr->value,field.c_substr->expr.value) : attr->value;
                tempstr parent_key=tempstr()<<field.p_arg->c_ssimfile->ssimfile<<":"<<value;
                if (apm::FRec *parent = apm::ind_rec_Find(parent_key)) {
                    if (LeftCheckQ(field)) {
                        c_child_Insert(*parent, rec);
                    } else {
                        c_ref_Insert(rec, *parent);
                    }
                    c_parent_Insert(rec, *parent);
                }
            }
        }ind_end;
        // evaluate ssimreq, add child record to the set
        ind_beg(apm::ctype_c_ssimreq_curs,ssimreq,*rec.p_ssimfile->p_ctype) if (!ssimreq.exclude) {
            apm::FField &reqfield=*ssimreq.p_field;
            algo::Attr *attr=attr_Find(rec.tuple,name_Get(reqfield.c_substr ? *reqfield.c_substr->p_srcfield:reqfield));
            if (attr) {
                algo::strptr value = reqfield.c_substr ? Pathcomp(attr->value,reqfield.c_substr->expr.value) : attr->value;
                if (Regx_Match(ssimreq.regx_value,value)) {
                    algo_lib::Replscope R;
                    lib_ctype::FillReplscope(R, rec.tuple);
                    tempstr child_key = Subst(R,ssimreq.ssimreq);
                    apm::FRec *child = apm::ind_rec_Find(child_key);
                    if (child && child != &rec) {
                        prcat(verbose2,child->rec<<" now child of "<<rec.rec);
                        c_child_Insert(rec,*child);
                        if (ssimreq.bidir) {
                            c_req_Insert(*child,rec);
                        }
                        if (ssimreq.reqchild) {
                            c_reqparent_Insert(*child,rec);
                        }
                    }
                }
            }
        }ind_end;
    }ind_end;

    // A hand-written source references the records its code names.
    ScanSources();

    // Evaluate each package's pkgkeys and create the lists package.zd_pkgrec and rec.zd_rec_pkgrec.
    ind_beg(_db_zd_topo_package_curs, package, _db) {
        // included records
        ind_beg(package_zd_pkgkey_curs, pkgkey, package) if (!pkgkey.exclude && !pkgkey.stub) {
            zd_selrec_RemoveAll();
            SelectPkgkeyRecs(pkgkey);
            ind_beg(_db_zd_selrec_curs, rec, _db) {
                apm::FPkgrec& pkgrec = pkgrec_Alloc();
                pkgrec.p_package    = &package;
                pkgrec.p_rec        = &rec;
                pkgrec.p_pkgkey     = &pkgkey;
                vrfy(pkgrec_XrefMaybe(pkgrec), algo_lib::_db.errtext);
            }ind_end;
        }ind_end;

        // excluded records; a record the package names outright stays, so
        // openacr/dev.package:openacr survives openacr/dev.package:%
        ind_beg(package_zd_pkgkey_curs, pkgkey, package) if (pkgkey.exclude) {
            zd_selrec_RemoveAll();
            SelectPkgkeyRecs(pkgkey);
            DropSelectedPkgrec(package,true);
        }ind_end;

        // what only the excluded records reached leaves with them
        DropStranded(package);
    }ind_end;

    // Subtract from each package the records its extenders capture, so they do not go out as the
    // base.  Run after every package is evaluated, because extenders come later in the loop above.
    ind_beg(_db_pkgdep_curs,pkgdep,_db) if (pkgdep.pkgdeptype == dev_pkgdeptype_extend) {
        zd_selrec_RemoveAll();
        SelectPkgRecs(*pkgdep.p_package);
        KeepBaseOwned(*pkgdep.p_parent);
        DropSelectedPkgrec(*pkgdep.p_parent,true);
        // what only the extender's records reached leaves with them
        DropStranded(*pkgdep.p_parent);
    }ind_end;

    // Config rows come after the subtraction: a row that a base package matched by blanket and an
    // extender claimed is held by neither until then.
    ind_beg(_db_zd_topo_package_curs, package, _db) {
        SelectConfigRow(package);
        SelectDefinition(package);
    }ind_end;

    // A package carries no record whose requirement it lacks.  This runs last,
    // since an exclusion or a subtraction can take away a requirement.
    ind_beg(_db_package_curs, package, _db) {
        DropUnmet(package);
    }ind_end;

    ind_beg(_db_package_curs, package, _db) {
        MarkStub(package);
    }ind_end;
    zd_selrec_RemoveAll();
}

// -----------------------------------------------------------------------------

// True when PKGKEY names REC outright, not by a pattern.  Both are spelled
// `<ssimfile>:<pkey>`, so the strings must agree and the key holds no pattern.
// Reaching a record through the closure of a literal key does not count.
bool apm::NamesRecQ(apm::FPkgkey &pkgkey, apm::FRec &rec) {
    algo::strptr head = Pathcomp(key_Get(pkgkey), " LL");
    bool ret = head == rec.rec;
    if (ret) {
        algo_lib::Regx value_regx;
        Regx_ReadAcr(value_regx,Pathcomp(head,":LR"),true);
        ret = literal_Get(value_regx.flags);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Remove from PACKAGE every pkgrec whose record is currently in zd_selrec.
// With KEEP_LITERAL, a record the package names outright is kept.
// Naming a record outright is how a package says the record is its own despite
// a blanket exclusion such as `dev.package:%` or the subtraction of an extender.
// A record whose requirement the package lacks goes whatever named it, so
// DropUnmet passes KEEP_LITERAL false.
// The walk costs the size of the selection.  The inner walk is by hand because
// it deletes the rows it visits, and a cursor may not outlive its node's removal.
void apm::DropSelectedPkgrec(apm::FPackage &package, bool keep_literal DFLTVAL(false)) {
    ind_beg(apm::_db_zd_selrec_curs, rec, apm::_db) {
        apm::FPkgrec* cur = apm::zd_rec_pkgrec_First(rec);
        while (cur) {
            apm::FPkgrec* next = apm::rec_zd_rec_pkgrec_Next(*cur);
            if (cur->p_package == &package && !(keep_literal && NamesRecQ(*cur->p_pkgkey,rec))) {
                pkgrec_Delete(*cur);
            }
            cur = next;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Select records belonging to package PACKAGE by adding them to zd_selrec.
// These are all the records that the package references via zd_pkgrec.
void apm::SelectPkgRecs(apm::FPackage &package) {
    ind_beg(package_zd_pkgrec_curs, pkgrec, package) {
        zd_selrec_Insert(*pkgrec.p_rec);
    }ind_end;
}
