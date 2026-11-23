// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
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
// Target: acr_ed (exe) -- Script generator for common dev tasks
// Exceptions: yes
// Source: cpp/acr_ed/key.cpp -- Create a row of any table, and the functions it asks for
//
// acr_ed -create -key:<ssimfile>:<pkey> [attr...] adds one row and stubs out the user
// functions that amc declares for it: a unit test for an atfdb.unittest row, a citest
// for an atfdb.citest row, a step for a dmmeta.fstep row, a handler for a
// dmmeta.dispatch_msg row.  amc records each such function in gendb.cppsym under the
// row's <ssimfile>:<pkey>, so the action needs no knowledge of any one table.

#include "include/acr_ed.h"

// -----------------------------------------------------------------------------

// Return the ssimfile that NAME names, in full (atfdb.unittest) or by the part after
// its dot (unittest), or NULL.  Report a bare name that several ssimfiles share, or
// that none has, with the candidates.
static acr_ed::FSsimfile *FindKeySsimfile(algo::strptr name) {
    acr_ed::FSsimfile *ret = acr_ed::ind_ssimfile_Find(name);
    if (!ret) {
        cstring candidate;
        algo::ListSep ls(", ");
        int nmatch = 0;
        ind_beg(acr_ed::_db_ssimfile_curs, ssimfile, acr_ed::_db) {
            if (algo::Pathcomp(ssimfile.ssimfile, ".RR") == name) {
                ret = &ssimfile;
                candidate << ls << ssimfile.ssimfile;
                nmatch++;
            }
        }ind_end;
        if (nmatch != 1) {
            prerr("acr_ed.badkey"
                  <<Keyval("ssimfile",name)
                  <<Keyval("candidate",candidate)
                  <<Keyval("comment",nmatch ? "the bare name matches several ssimfiles" : "no ssimfile has this name"));
            ret = NULL;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return true when the ssimfile SSIMFILE already holds a row whose key is PKEY.
static bool KeyExistsQ(acr_ed::FSsimfile &ssimfile, algo::strptr pkey) {
    bool ret = false;
    tempstr fname(algo::SsimFname(acr_ed::_db.cmdline.in, ssimfile.ssimfile));
    ind_beg(algo::FileLine_curs, line, fname) {
        algo::Tuple tuple;
        if (algo::Tuple_ReadStrptrMaybe(tuple, line) && attrs_N(tuple) > 0 && attrs_qFind(tuple,0).value == pkey) {
            ret = true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return true when CTYPE has a field named NAME.
static bool CtypeFieldQ(acr_ed::FCtype &ctype, algo::strptr name) {
    bool ret = false;
    ind_beg(acr_ed::ctype_c_field_curs, field, ctype) {
        ret = ret || name_Get(field) == name;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Add the row that -key describes, run amc, and stub out the user functions that amc
// declares for the row.  -key is a tuple: its first attribute names the table and the
// row's key (unittest:algo_lib.Widget), and every other attribute goes on the row
// ('fstep:ns.FDb.zd_x steptype:InlineRecur').  -comment sets the comment; an omitted
// attribute takes its default; -e opens the stubs.  Refuse a missing table, an
// existing row, or an attribute that names no field of the table.
void acr_ed::edaction_Create_Key() {
    algo::Tuple arg;
    vrfy(algo::Tuple_ReadStrptrMaybe(arg, tempstr() << "key " << acr_ed::_db.cmdline.key) && attrs_N(arg) > 0
         , tempstr() << "acr_ed.badkey" << Keyval("key",acr_ed::_db.cmdline.key)
         << Keyval("comment","expected <ssimfile>:<pkey> [<attr>:<value>...]"));
    algo::Attr &first = attrs_qFind(arg,0);
    acr_ed::FSsimfile *ssimfile = FindKeySsimfile(first.name);
    vrfy(ssimfile, "acr_ed.badkey");
    algo::strptr pkey = first.value;
    acr_ed::FField *pkeyfld = c_field_Find(*ssimfile->p_ctype, 0);
    vrfy(pkeyfld, tempstr() << "acr_ed.nopkey" << Keyval("ssimfile",ssimfile->ssimfile));
    vrfy(!KeyExistsQ(*ssimfile, pkey), tempstr() << "acr_ed.key_exists"
         << Keyval("ssimfile",ssimfile->ssimfile)
         << Keyval("pkey",pkey));
    prlog("acr_ed.create_key"
          <<Keyval("ssimfile",ssimfile->ssimfile)
          <<Keyval("pkey",pkey));
    algo::Tuple tuple;
    tuple.head.value = ssimfile->ssimfile;
    attr_Add(tuple, name_Get(*pkeyfld), pkey);
    ind_beg(algo::Tuple_attrs_curs, attr, arg) if (&attr != &first) {
        vrfy(CtypeFieldQ(*ssimfile->p_ctype, attr.name), tempstr() << "acr_ed.badattr"
             << Keyval("ssimfile",ssimfile->ssimfile)
             << Keyval("attr",attr.name)
             << Keyval("comment","the table has no field of this name"));
        attr_Add(tuple, attr.name, attr.value);
    }ind_end;
    if (ch_N(acr_ed::_db.cmdline.comment)) {
        attr_Add(tuple, "comment", acr_ed::_db.cmdline.comment);
    }
    acr_ed::_db.out_ssim << tuple << eol;
    // The functions that amc declares for the row name it in gendb.cppsym, and the
    // namespace in front of each is the target that compiles it.
    tempstr sel(algo::strptr_ToBash(tempstr() << "gendb.cppsym:%/" << ssimfile->ssimfile << ":" << pkey));
    acr_ed::_db.script << "bin/amc" << eol;
    acr_ed::_db.script << "ns=$(bin/acr " << sel << " -field:cppsym -report:N | sed 's/[.].*//' | sort -u | paste -sd'|' -)" << eol;
    acr_ed::_db.script << "if [ -n \"$ns\" ]; then bin/src_ed -where:target:\"($ns)\" -createmissing -write"
                       << (acr_ed::_db.cmdline.e ? " -e" : "") << "; fi" << eol;
}
