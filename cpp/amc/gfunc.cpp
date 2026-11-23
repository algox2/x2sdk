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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/gfunc.cpp
//
// A dmmeta.gfunc with a dmmeta.gfuncsrc binds a hook of a gstatic table to functions in several
// namespaces.  Each row of the source table names the namespace that supplies a function
// (nsfld) and the record of the hooked table that it serves (keyfld): the row app/config says
// that namespace app serves config.  A dmmeta.gfuncargv on the same gfunc also hands each
// function its argv, read into a typed record, and the hook's ffunc OnArgv applies the common
// options of the line.  For each row, amc declares the function in that namespace and appends
// to the namespace's FDb_Init the assignment of the function to the record's hook.  A
// namespace's Init runs after the Init of every library it links, so the hooked table is loaded,
// and the function belongs to a namespace that has initialized.  src_ed reports each such
// function under its source row's key, so the hooked record's own key lists none.

#include "include/algo.h"
#include "include/amc.h"


// -----------------------------------------------------------------------------

// Return the record of GFUNC's hooked gstatic table whose key is KEY, as a static tuple, or
// NULL when the table holds no such row.
static amc::FStatictuple *FindHookedRow(amc::FGfunc &gfunc, algo::strptr key) {
    amc::FStatictuple *ret = NULL;
    ind_beg(amc::ctype_c_static_curs, row, *gfunc.p_field->p_ctype) {
        if (attrs_qFind(row.tuple,0).value == key) {
            ret = &row;
            break;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Declare $ns::$func, the function that the user writes for one row of a gfunc's HOOK.  It takes
// the record of ARGCTYPE first when the gfunc reads argv, and the hook's argument after it.
static void DeclareGfunc(algo_lib::Replscope &R, amc::FField &hook, amc::FCtype *argctype) {
    amc::FFunc &func = amc::ind_func_GetOrCreate(Subst(R, "$ns...$func"));
    Ins(&R, func.proto, "$func()", false);
    if (argctype) {
        amc::AddProtoArg(func, amc::Refto(argctype->cpp_type), "row");
        amc::ind_fwddecl_GetOrCreate(tempstr() << Subst(R, "$ns.") << argctype->ctype);
    }
    if (hook.arg != "") {
        amc::AddProtoArg(func, amc::Refto(hook.p_arg->cpp_type), "arg");
        amc::ind_fwddecl_GetOrCreate(tempstr() << Subst(R, "$ns.") << hook.arg);
    }
    amc::AddRetval(func, "void", "", "");
    Ins(&R, func.comment, "User-implemented function from gfunc:$gfunc", false);
    Ins(&R, func.acrkey, "$srcrow", false);
    func.glob = true;
    func.extrn = true;
}

// -----------------------------------------------------------------------------

// Generate $ns::$func_ReadArgv, the function that the hook calls for a row of a gfunc that reads
// argv.  It reads the words of the hook's argument into a $rowtype, passes the usage text and the
// errors to the hook's OnArgv (which HOOK's namespace writes), and calls $ns::$func with the
// record when OnArgv says to run.
static void GenGfuncReadArgv(algo_lib::Replscope &R, amc::FField &hook) {
    amc::FFunc &read = amc::ind_func_GetOrCreate(Subst(R, "$ns...$func_ReadArgv"));
    Ins(&R, read.proto, "$func_ReadArgv()", false);
    amc::AddProtoArg(read, amc::Refto(hook.p_arg->cpp_type), "arg");
    amc::AddRetval(read, "void", "", "");
    Ins(&R, read.comment, "Read the words of ARG into a $rowtype, and call $ns::$func with it when $hookname_OnArgv agrees", false);
    read.glob = true;
    Ins(&R, read.body, "$rowtype row;");
    Ins(&R, read.body, "algo::cstring err;");
    Ins(&R, read.body, "$rowfunc_ReadArgv(row, arg.$argvfld, err);");
    Ins(&R, read.body, "if ($hookns::$hookname_OnArgv(arg, $rowfunc_help, err)) { // dmmeta.ffunc:$gfunc.OnArgv");
    Ins(&R, read.body, "    $ns::$func(row, arg);");
    Ins(&R, read.body, "}");
}

// -----------------------------------------------------------------------------

// Declare in namespace NS the function that serves the record KEY of GFUNC's hook, and append to
// NS's FDb_Init the assignment of that function to the record's hook.  ROW is the source row that
// asks for the binding.  A missing FDb, a key that the hooked table lacks, or a table whose first
// global index does not hash its key is a generation error.
//
// A gfunc with a gfuncargv gives each function the record of ctype <ns>.<key> as its first
// argument, read from the words that the hook argument's field argvfld holds.  The hook then
// calls the function that GenGfuncReadArgv writes, and the hook's OnArgv decides what -help
// prints and how a refused line ends.
static void BindGfuncRow(amc::FGfunc &gfunc, amc::FNs &ns, algo::strptr key, amc::FStatictuple &row) {
    amc::FField &hook = *gfunc.p_field;
    amc::FThash *index = amc::PrimaryIndex(*hook.p_ctype);
    amc::FCtype *base = amc::GetBaseType(*hook.p_ctype, hook.p_ctype);
    bool keyed = index && index->p_hashfld == amc::c_field_Find(*base, 0);
    amc::FGfuncargv *gfuncargv = gfunc.c_gfuncargv;
    amc::FCtype *argctype = gfuncargv ? amc::ind_ctype_Find(tempstr() << gfuncargv->ns << "." << key) : NULL;
    amc::FField *argvfld = gfuncargv ? amc::ind_field_Find(gfuncargv->argvfld) : NULL;
    if (!ns.c_globfld) {
        prerr("amc.gfunc_nofdb"
              <<Keyval("gfunc",gfunc.field)
              <<Keyval("ns",ns.ns)
              <<Keyval("comment","the namespace has no in-memory database whose Init could bind the hook"));
        algo_lib::_db.exit_code++;
    } else if (!FindHookedRow(gfunc, key)) {
        prerr("amc.gfunc_badkey"
              <<Keyval("gfunc",gfunc.field)
              <<Keyval("row",row.tuple)
              <<Keyval("key",key)
              <<Keyval("comment","the hooked table holds no record with this key"));
        algo_lib::_db.exit_code++;
    } else if (!keyed) {
        prerr("amc.gfunc_noindex"
              <<Keyval("gfunc",gfunc.field)
              <<Keyval("comment","the hooked table needs a global hash index on its key"));
        algo_lib::_db.exit_code++;
    } else if (gfuncargv && !(argctype && amc::HasArgvReadQ(*argctype))) {
        prerr("amc.gfuncargv_ctype"
              <<Keyval("gfuncargv",gfuncargv->field)
              <<Keyval("row",row.tuple)
              <<Keyval("ctype",tempstr() << gfuncargv->ns << "." << key)
              <<Keyval("comment","every key needs a ctype of that name in the gfuncargv's ns, with a cfmt strfmt:Argv read:Y"));
        algo_lib::_db.exit_code++;
    } else if (gfuncargv && (hook.arg == "" || !argvfld || argvfld->p_ctype != hook.p_arg)) {
        prerr("amc.gfuncargv_argvfld"
              <<Keyval("gfuncargv",gfuncargv->field)
              <<Keyval("argvfld",gfuncargv->argvfld)
              <<Keyval("comment","argvfld must be a field of the hook's arg"));
        algo_lib::_db.exit_code++;
    } else {
        algo_lib::Replscope R;
        tempstr ident;
        amc::strptr_PrintCppIdent(key, ident, true);
        tempstr keylit;
        strptr_PrintCpp(key, keylit);
        Set(R, "$ns", ns.ns);
        Set(R, "$func", Pathcomp(amc::GfuncName(ns.ns, hook, ident), ":RR"));
        Set(R, "$gfunc", gfunc.field);
        Set(R, "$srcrow", tempstr() << row.tuple.head << ":" << attrs_qFind(row.tuple,0).value);
        Set(R, "$index", tempstr() << ns_Get(*index->p_field) << "::" << name_Get(*index->p_field));
        Set(R, "$keylit", keylit);
        Set(R, "$hookns", ns_Get(hook));
        Set(R, "$hookname", name_Get(hook));
        Set(R, "$bound", "$ns::$func");
        DeclareGfunc(R, hook, argctype);
        if (argctype) {
            Set(R, "$rowtype", argctype->cpp_type);
            Set(R, "$rowfunc", tempstr() << ns_Get(*argctype) << "::" << name_Get(*argctype));
            Set(R, "$argvfld", name_Get(*argvfld));
            Set(R, "$bound", "$ns::$func_ReadArgv");
            GenGfuncReadArgv(R, hook);
        }
        amc::FFunc *init = amc::init_GetOrCreate(*ns.c_globfld->p_arg);
        Ins(&R, init->body, "$index_Find($keylit)->$hookname = $bound; // gfunc:$gfunc  $srcrow");
    }
}

// -----------------------------------------------------------------------------

// Refuse two namespaces that bind the record KEY of GFUNC's hook in one process unless one of
// them links the other.  The one that links runs its Init later and wins, which is how an
// executable overrides a library's function.  Two strangers would race by link order.  NS_A and
// NS_B are the two binders.
static void CheckGfuncRival(amc::FGfunc &gfunc, algo::strptr key, amc::FNs &ns_a, amc::FNs &ns_b) {
    if (&ns_a != &ns_b && !amc::InClosureQ(ns_a, ns_b) && !amc::InClosureQ(ns_b, ns_a)) {
        ind_beg(amc::_db_ns_curs, ns, amc::_db) {
            if (amc::InClosureQ(ns, ns_a) && amc::InClosureQ(ns, ns_b)) {
                prerr("amc.gfunc_rival"
                      <<Keyval("gfunc",gfunc.field)
                      <<Keyval("key",key)
                      <<Keyval("ns",ns.ns)
                      <<Keyval("binder",ns_a.ns)
                      <<Keyval("rival",ns_b.ns)
                      <<Keyval("comment","two namespaces in one process bind this record, and neither links the other"));
                algo_lib::_db.exit_code++;
                break;
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Return the source table that GFUNCSRC names, the ctype that holds its nsfld, with its rows
// loaded from the ssimfile, or NULL when that ctype reaches no ssimfile.
static amc::FCtype *LoadGfuncSource(amc::FGfuncsrc &gfuncsrc) {
    amc::FField *nsfld = amc::ind_field_Find(gfuncsrc.nsfld);
    amc::FCtype *src = nsfld ? nsfld->p_ctype : NULL;
    amc::FSsimfile *ssimfile = src ? amc::SsimfileOf(*src) : NULL;
    if (ssimfile && !c_static_N(*src)) {
        amc::LoadStaticRows("gfuncsrc", gfuncsrc.field, ssimfile->ssimfile, src->ctype);
    }
    return ssimfile ? src : NULL;
}

// -----------------------------------------------------------------------------

// Make each namespace that binds a row of a gfunc with a gfuncargv include the generated header
// of the gfuncargv's ns.  The function that amc writes for the row declares a record of that
// ns's ctype, and a generated file prints its includes before any function, so add the edge
// here, once the namespaces' closures are known.
void amc::GfuncInclude() {
    ind_beg(amc::_db_gfunc_curs, gfunc, amc::_db) if (gfunc.c_gfuncsrc && gfunc.c_gfuncargv) {
        amc::FField *nsfld = amc::ind_field_Find(gfunc.c_gfuncsrc->nsfld);
        amc::FNs *argns = amc::ind_ns_Find(gfunc.c_gfuncargv->ns);
        amc::FCtype *src = LoadGfuncSource(*gfunc.c_gfuncsrc);
        if (src && argns) {
            amc::FNs &hookns = *gfunc.p_field->p_ctype->p_ns;
            ind_beg(amc::ctype_c_static_curs, row, *src) {
                amc::FNs *ns = amc::ind_ns_Find(amc::EvalAttr(row.tuple, *nsfld));
                if (ns && amc::InClosureQ(*ns, hookns)) {
                    amc::c_cppincl_ScanInsertMaybe(*ns, *argns);
                }
            }ind_end;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// For every dmmeta.gfunc whose functions come from several namespaces, read the source table
// that its gfuncsrc names and bind each row: the row's namespace gets the function for the row's
// key, and its Init assigns it.  A row binds the hook only when the hook's namespace is in the
// row's closure, since one source table may serve the hooks of several tables, each reachable
// from its own processes.  These are generation errors: a row that reaches no hook of its table,
// two strangers binding one record in one process, and a gfuncargv on a gfunc with no source
// table or on a hook with no ffunc OnArgv.
void amc::gen_ns_gfunc() {
    ind_beg(amc::_db_gfunc_curs, gfunc, amc::_db) if (gfunc.c_gfuncargv) {
        if (!gfunc.c_gfuncsrc) {
            prerr("amc.gfuncargv_nosrc"
                  <<Keyval("gfuncargv",gfunc.field)
                  <<Keyval("comment","amc reads argv only for a gfunc whose functions come from a gfuncsrc"));
            algo_lib::_db.exit_code++;
        } else if (!amc::FindFfunc(*gfunc.p_field, amcdb_cbtype_OnArgv, true)) {
            prerr("amc.gfuncargv_noonargv"
                  <<Keyval("gfuncargv",gfunc.field)
                  <<Keyval("comment","the hook needs an ffunc OnArgv to apply the common options of the line"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
    ind_beg(amc::_db_gfunc_curs, gfunc, amc::_db) if (gfunc.c_gfuncsrc) {
        amc::FGfuncsrc &gfuncsrc = *gfunc.c_gfuncsrc;
        amc::FField *nsfld = amc::ind_field_Find(gfuncsrc.nsfld);
        amc::FField *keyfld = amc::ind_field_Find(gfuncsrc.keyfld);
        amc::FCtype *src = nsfld ? nsfld->p_ctype : NULL;
        amc::FCtype *loaded = LoadGfuncSource(gfuncsrc);
        if (!keyfld || keyfld->p_ctype != src) {
            prerr("amc.gfuncsrc_keyfld"
                  <<Keyval("gfuncsrc",gfuncsrc.field)
                  <<Keyval("keyfld",gfuncsrc.keyfld)
                  <<Keyval("comment","keyfld must be a field of the ctype that holds nsfld"));
            algo_lib::_db.exit_code++;
        } else if (!loaded) {
            prerr("amc.gfuncsrc_nossimfile"
                  <<Keyval("gfuncsrc",gfuncsrc.field)
                  <<Keyval("nsfld",gfuncsrc.nsfld)
                  <<Keyval("comment","the nsfld's ctype reaches no ssimfile, so there is no source table"));
            algo_lib::_db.exit_code++;
        } else {
            amc::FNs &hookns = *gfunc.p_field->p_ctype->p_ns;
            ind_beg(amc::ctype_c_static_curs, row, *src) {
                tempstr key(amc::EvalAttr(row.tuple, *keyfld));
                amc::FNs *ns = amc::ind_ns_Find(amc::EvalAttr(row.tuple, *nsfld));
                if (ns && amc::InClosureQ(*ns, hookns)) {
                    BindGfuncRow(gfunc, *ns, key, row);
                    ind_beg(amc::ctype_c_static_curs, other, *src) {
                        amc::FNs *other_ns = amc::ind_ns_Find(amc::EvalAttr(other.tuple, *nsfld));
                        if (&other != &row && other_ns && amc::InClosureQ(*other_ns, hookns)
                            && amc::EvalAttr(other.tuple, *keyfld) == key && algo::strptr(ns->ns) < algo::strptr(other_ns->ns)) {
                            CheckGfuncRival(gfunc, key, *ns, *other_ns);
                        }
                    }ind_end;
                }
            }ind_end;
        }
    }ind_end;
    // A row of a source table must bind some hook, or its function is never called.
    ind_beg(amc::_db_ctype_curs, src, amc::_db) {
        ind_beg(amc::ctype_c_static_curs, row, src) {
            bool srcq = false;
            bool boundq = false;
            ind_beg(amc::_db_gfunc_curs, gfunc, amc::_db) if (gfunc.c_gfuncsrc) {
                amc::FField *nsfld = amc::ind_field_Find(gfunc.c_gfuncsrc->nsfld);
                if (nsfld && nsfld->p_ctype == &src) {
                    amc::FNs *ns = amc::ind_ns_Find(amc::EvalAttr(row.tuple, *nsfld));
                    srcq = true;
                    boundq = boundq || (ns && amc::InClosureQ(*ns, *gfunc.p_field->p_ctype->p_ns));
                }
            }ind_end;
            if (srcq && !boundq) {
                prerr("amc.gfunc_unreachable"
                      <<Keyval("row",row.tuple)
                      <<Keyval("comment","the row's namespace links no namespace whose hook this table binds"));
                algo_lib::_db.exit_code++;
            }
        }ind_end;
    }ind_end;
}
