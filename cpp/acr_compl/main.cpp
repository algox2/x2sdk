// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: acr_compl (exe) -- ACR shell auto-complete for all targets
// Exceptions: NO
// Source: cpp/acr_compl/main.cpp
//

#include "include/acr_compl.h"

// -----------------------------------------------------------------------------

// unlike algo::GetTokenStrptr() it does not skip separator
static strptr GetTokenStrptrNoSkip(algo::StringIter &iter, const strptr& separator) {
    int i = FindFrom(iter.expr, separator, iter.index);
    strptr result;
    if (i==-1) {
        result=iter.Rest();
        iter.index=elems_N(iter.expr);
    } else {
        result=qGetRegion(iter.expr, iter.index,i-iter.index);
        iter.index=i;
    }
    return result;
}

// -----------------------------------------------------------------------------

// adapted from cpp/amc/global.cpp
tempstr acr_compl::GetCmdArgType(acr_compl::FField& field) {
    tempstr ret("string");// default
    acr_compl::FArgvtype *argvtype = field.p_arg->c_argvtype;
    // amc rewrites all pkey fields to Vals, so this first line never executes.
    if (c_fconst_N(*GetEnumField(field))) {
        ret = "enum";
    } else if (field.c_fflag) {
        ret = "flag";
    } else if (field.reftype == dmmeta_Reftype_reftype_Pkey) {
        ret = "pkey";
    } else if (field.reftype == dmmeta_Reftype_reftype_RegxSql) {
        ret = "regx";
    } else {
        if (!argvtype && c_field_N(*field.p_arg) == 1) {
            argvtype = c_field_Find(*field.p_arg,0)->p_ctype->c_argvtype;
        }
        if (argvtype) {
            ret=argvtype->argvtype;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// adapted from cpp/amc/global.cpp
bool acr_compl::CmdArgValueRequiredQ(acr_compl::FField &field) {
    return field.c_falias
        ? CmdArgValueRequiredQ(*field.c_falias->p_srcfield)
        : !(field.p_arg->ctype == "bool" || (field.c_fflag && field.c_fflag->emptyval != "\"\""));
}

// -----------------------------------------------------------------------------

// adapted from cpp/amc/global.cpp
bool acr_compl::CmdArgRequiredQ(acr_compl::FField &field) {
    return field.c_falias
        ? CmdArgValueRequiredQ(*field.c_falias->p_srcfield)
        : field.dflt.value=="" // no default provided...
        && field.reftype != dmmeta_Reftype_reftype_Tary // not an array
        && !c_fconst_N(*GetEnumField(field)) // not an enum (these are always initialized)
        && CmdArgValueRequiredQ(field); // does require an arg
}

// -----------------------------------------------------------------------------

// adapted from cpp/amc/global.cpp
acr_compl::FField *acr_compl::GetEnumField(acr_compl::FField &field) {
    return c_field_N(*field.p_arg)==1
        && c_fconst_N(*c_field_Find(*field.p_arg,0))
        ? c_field_Find(*field.p_arg,0)
        : &field;
}

// -----------------------------------------------------------------------------

acr_compl::FCompletion &acr_compl::AddFieldToCompletion(acr_compl::FField &field, acr_compl_BadnessEnum badness) {
    FCompletion &completion = completion_Alloc();
    completion.value << "-" << name_Get(field);
    if (field.arg == "bool" && field.dflt.value == "true") {
        completion.value << ":N";
    } else if (_db.cmdline.type == "63" && CmdArgValueRequiredQ(field)) {
        completion.value << ":<" << GetCmdArgType(field) << '>';
    } else if (_db.exact) {
        completion.value << ":";
        completion.nospace = true;
    }
    completion.field = &field;
    completion.badness.badness = badness;
    completion.badness.strkey = name_Get(field);
    vrfy(completion_XrefMaybe(completion), algo_lib::_db.errtext);
    return completion;
}

// -----------------------------------------------------------------------------

// mark as seen field and linked alias or base field
void acr_compl::MarkSeen(acr_compl::FField &field) {
    field.seen = true;
    if (field.c_falias) {
        field.c_falias->p_srcfield->seen = true;
    }
    ind_beg(field_c_falias_srcfield_curs,falias,field) {
        falias.p_field->seen = true;
    }ind_end;
}

// -----------------------------------------------------------------------------

// whether the field is eligible to be proposed, e.g. not already seen
bool acr_compl::EligibleQ(acr_compl::FField &field) {
    return !field.seen || CumulativeQ(field);
}

// -----------------------------------------------------------------------------

bool acr_compl::CumulativeQ(acr_compl::FField &field) {
    FField *srcfield = field.c_falias ? field.c_falias->p_srcfield : NULL;
    return (field.c_fflag && field.c_fflag->cumulative)
        || (srcfield && CumulativeQ(*srcfield));
}

// -----------------------------------------------------------------------------

// Whether the completion is unique at the lowest badness: compare the badnesses of the
// first two heap elements.
bool acr_compl::UniqueCompletionQ() {
    int badness1 = INT_MAX;
    int badness2 = INT_MAX;
    int iter = 0;
    ind_beg(_db_bh_completion_curs, completion, _db) {
        if (iter == 0) {
            badness1 = completion.badness;
        } else {
            badness2 = completion.badness;
            break;
        }
        iter++;
    }ind_end;
    prcat(debug,"iter="<<iter<<" badness1="<<badness1<<" badness2="<<badness2);
    return badness1 < badness2;
}

// -----------------------------------------------------------------------------

// Read source data for completions from file FNAME into global table _db.complsource
void acr_compl::LoadComplsource(strptr fname) {
    if (fname != "-") {
        // fd closed upon destruction
        algo_lib::FFildes in;
        in.fd = OpenRead(fname, algo::FileFlags());
        ind_beg(algo::FileLine_curs,line,in.fd) {
            Tuple_ReadStrptr(complsource_Alloc().tuple, line, false);
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// The directory that a source-naming option resolves to: the root already typed on the
// line, else the option's default with its C++ literal quotes stripped.
static tempstr RootOfField(acr_compl::FField &field) {
    tempstr ret;
    if (ch_N(field.typed_value)) {
        ret << field.typed_value;
    } else {
        strptr dflt(field.dflt.value);
        if (ch_N(dflt) >= 2 && dflt.elems[0] == '"' && dflt.elems[ch_N(dflt)-1] == '"') {
            dflt = strptr(dflt.elems + 1, ch_N(dflt) - 2);
        }
        ret << dflt;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Add SSIMFILE's rows under ROOT to the completion table, keeping what is already
// there.  A root that lacks the file adds nothing, which is the ordinary state of an
// inventory layer nobody attached.
static void LoadComplsourceLayer(strptr root, acr_compl::FSsimfile &ssimfile) {
    tempstr fname(SsimFname(root, ssimfile.ssimfile));
    if (FileQ(fname)) {
        acr_compl::LoadComplsource(fname);
    }
}

// -----------------------------------------------------------------------------

// Read SSIMFILE's rows from every root that the command declares (dmmeta.floadtuples rows
// marked autoscan), replacing the completion table's earlier rows.
static void ReloadComplsource(acr_compl::FSsimfile &ssimfile) {
    acr_compl::complsource_RemoveAll();
    LoadComplsourceLayer(acr_compl::_db.cmdline.data, ssimfile);
    if (acr_compl::_db.p_cmd_ctype) {
        ind_beg(acr_compl::ctype_c_floadtuples_curs,floadtuples,*acr_compl::_db.p_cmd_ctype) {
            if (floadtuples.autoscan && floadtuples.p_field) {
                tempstr root(RootOfField(*floadtuples.p_field));
                if (ch_N(root) && root != acr_compl::_db.cmdline.data) {
                    LoadComplsourceLayer(root, ssimfile);
                }
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Create completion entries for string VALUE, a piece of a key for type CTYPE.
void acr_compl::Main_Line_Ctype(acr_compl::FCtype *ctype, strptr value, strptr compl_prefix, bool exact) {
    if (ctype) {
        // Read VALUE into a regex.
        algo_lib::Regx value_regx;
        Regx_ReadSql(value_regx, value, false);
        // Process only if ssimfile exists
        if (ctype->c_ssimfile && c_field_N(*ctype)) {
            // look up the name of the first field (primary key)
            tempstr attrname(name_Get(*c_field_Find(*ctype,0)));
            // A directory input reloads the complsource list for each completion.  A file or
            // stdin loads it once in Main and keeps it.
            if (_db.is_data_dir) {
                ReloadComplsource(*ctype->c_ssimfile);
            }
            ind_beg(_db_complsource_curs,complsource,_db) {
                Tuple &tuple=complsource.tuple;
                if (tuple.head.value == ctype->c_ssimfile->ssimfile) {// check tuple type
                    // Look up the primary key in the tuple loaded from file
                    algo::Attr *attr = attr_Find(tuple,attrname);
                    tempstr this_val;
                    if (attr) {
                        this_val << attr->value;
                    }
                    bool match = false;
                    // Regx is a substring match.
                    match = Regx_Match(value_regx, this_val);
                    // Match in three exclusive classes, trying the next only when the previous has no match:
                    // prefix; prefix of the last word (for acr's ssimfile without namespace); substring.
                    bool first_match      = exact
                        ? this_val == value
                        : StartsWithQ(this_val, value);
                    bool last_word_match  = exact
                        ? Pathcomp(this_val,".RR") == value
                        : StartsWithQ(Pathcomp(this_val,".RR"),value);
                    if (match) {
                        FCompletion &completion = completion_Alloc();
                        completion.value << compl_prefix << this_val;
                        completion.badness.badness =
                            first_match ? acr_compl_Badness_first
                            : last_word_match ? acr_compl_Badness_last_word
                            : acr_compl_Badness_substring;
                        completion.badness.strkey = completion.value;
                        vrfy(completion_XrefMaybe(completion), algo_lib::_db.errtext);
                        prcat(debug,"acr_compl.ctype_completion"
                              << Keyval("value",completion.value)
                              << Keyval("badness",completion.badness));
                    }
                }
            }ind_end;
        }
    }
}

void acr_compl::Main_Line_Ctype(acr_compl::FCtype *ctype, strptr value, strptr compl_prefix) {
    Main_Line_Ctype(ctype,value,compl_prefix,false);
}

// -----------------------------------------------------------------------------

// Insert-mode completion for composite-pkey flags annotated via dmmeta.finsertwhen: offer
// values for the component at the cursor.  Handles 2-component pkeys; return true if any
// candidate was emitted.
bool acr_compl::Main_Line_Insert(acr_compl::FField *cur_field, strptr value, strptr compl_prefix) {
    bool emitted = false;
    acr_compl::FCtype *ctype = cur_field->p_arg;
    if (ctype && c_field_N(*ctype) > 0) {
        acr_compl::FField *pkfield = c_field_Find(*ctype, 0);
        // collect substrs decomposing this pkey
        acr_compl::FSubstr *left  = NULL;
        acr_compl::FSubstr *right = NULL;
        char sep = 0;
        ind_beg(_db_substr_curs, substr, _db) {
            algo::strptr expr(substr.expr.value);
            // Take only single-step decompositions (<sep><LR><LR>, e.g. "/RL"); the first substr for
            // a side wins.
            if (substr.srcfield == pkfield->field && ch_N(expr) == 3) {
                char this_sep = expr[0];
                char side     = expr[2];
                if (sep == 0) {
                    sep = this_sep;
                }
                if (this_sep == sep && side == 'L' && !left) {
                    left = &substr;
                } else if (this_sep == sep && side == 'R' && !right) {
                    right = &substr;
                }
            }
        }ind_end;
        if (left && right && sep != 0) {
            // pick component based on separator count in `value`
            int idx = algo::FindChar(value, sep);
            acr_compl::FSubstr *cur = idx == -1 ? left : right;
            tempstr val_so_far(idx == -1 ? value : ch_RestFrom(value, idx + 1));
            // commit-prefix: everything up to and including the last separator
            tempstr cprefix(compl_prefix);
            if (idx != -1) {
                cprefix << ch_FirstN(value, idx + 1);
            }
            // The substr's own field.arg names the component's ctype; offer values from its
            // ssimfile.
            acr_compl::FField *compfield = ind_field_Find(cur->field);
            if (compfield && compfield->p_arg) {
                int n_before = completion_N();
                Main_Line_Ctype(compfield->p_arg, val_so_far, cprefix);
                // When completing the left half, append the separator and suppress the trailing space,
                // so the user can keep typing the right component.
                if (cur == left) {
                    ind_beg(_db_completion_curs, c, _db) if (ind_curs(c).index >= n_before) {
                        c.value << sep;
                        c.nospace = true;
                    }ind_end;
                }
                emitted = completion_N() > n_before;
            }
        }
    }
    return emitted;
}

//------------------------------------------------------------------------------

// process ACR query attribute
void acr_compl::Main_Line_Acr(acr_compl::FField *, strptr value, cstring &compl_prefix) {
    // whether ssimfile key is a full key, that is no key completion is required
    bool have_key = FindChar(value,':')>=0;
    // get value parts
    tempstr ssimfile_key(Pathcomp(value,":LL"));
    tempstr ssimfile_value(Pathcomp(value,":LR"));
    // further steps are to guess ssim file
    FSsimfile *ssimfile(NULL);
    // first try exact match, only if full key has supplied
    if (have_key) {
        ssimfile = ind_ssimfile_Find(ssimfile_key);
    }
    // if no luck try to do some match from dmmeta.Ssimfile
    if (!ssimfile) {
        Main_Line_Ctype(ind_ctype_Find("dmmeta.Ssimfile"),ssimfile_key,compl_prefix,have_key);
        bool unique = UniqueCompletionQ();
        FCompletion *first_compl = bh_completion_First();
        // Bash treats : as a word separator, so a : blocks completion to its left.  A bare ssimfile
        // name is valid to acr, so leave the arg alone.
        bool ssimfile_ok = first_compl &&
            (first_compl->badness == acr_compl_Badness_first
             || first_compl->badness == acr_compl_Badness_last_word);

        if (unique && first_compl && have_key && ssimfile_ok) {
            // we found good and unique ssimfile, and now move to value completion
            ssimfile = ind_ssimfile_Find(first_compl->value);
            // we do not need key completions anymore
            completion_RemoveAll();
        }

        // Add a colon to all found ssimfile keys; the heap is empty once value completion
        // starts.
        ind_beg(_db_completion_curs, completion, _db) {
            completion.nospace = true;
            completion.value << ':';
        }ind_end;
    }

    // if ssimfile key is OK, perform value completion
    if (ssimfile) {
        Main_Line_Ctype(ssimfile->p_ctype,ssimfile_value,compl_prefix);
    }
}

//------------------------------------------------------------------------------

// Offer the names of the subdirectories of FCOMPLDIR's directory that match the typed
// VALUE, each prefixed with COMPL_PREFIX.  Read VALUE as an SQL regex, as for table
// keys, and skip hidden directories.
static void Main_Line_Dir(acr_compl::FFcompldir &fcompldir, strptr value, strptr compl_prefix) {
    algo_lib::Regx value_regx;
    Regx_ReadSql(value_regx, value, false);
    ind_beg(algo::Dir_curs, entry, tempstr() << fcompldir.dir << "/*") {
        strptr name(entry.filename);
        if (entry.is_dir && !StartsWithQ(name, ".")) {
            bool first_match = StartsWithQ(name, value);
            bool match = Regx_Match(value_regx, name);
            acr_compl_BadnessEnum badness = first_match ? acr_compl_Badness_first : acr_compl_Badness_substring;
            if (match) {
                acr_compl::FCompletion &completion = acr_compl::completion_Alloc();
                completion.value << compl_prefix << name;
                completion.badness.badness = badness;
                completion.badness.strkey = completion.value;
                vrfy(acr_compl::completion_XrefMaybe(completion), algo_lib::_db.errtext);
            }
        }
    }ind_end;
}

//------------------------------------------------------------------------------

// Clear everything that Main_Line derives from its command line, so a second call starts
// clean; batch validation calls Main_Line once per line.  Clear at entry because Main_Line
// leaves early on a malformed line.
static void ClearLineState() {
    ind_beg(acr_compl::_db_field_curs,field,acr_compl::_db) {
        field.seen = false;
        ch_RemoveAll(field.typed_value);
    }ind_end;
    acr_compl::_db.p_cmd_ctype = NULL;
    ind_beg(acr_compl::_db_zd_cmd_field_curs,field,acr_compl::_db) {
        acr_compl::ind_cmd_field_name_Remove(field);
    }ind_end;
    acr_compl::zd_cmd_field_RemoveAll();
    acr_compl::completion_RemoveAll();
    acr_compl::_db.name       = algo::strptr();
    acr_compl::_db.value      = algo::strptr();
    acr_compl::_db.need_value = false;
    acr_compl::_db.anon_index = 0;
    acr_compl::_db.exact      = false;
    acr_compl::_db.anon       = false;
    ary_RemoveAll(acr_compl::_db.word);
    ch_RemoveAll(acr_compl::_db.parse_error);
    ch_RemoveAll(acr_compl::_db.compl_output);
}

//------------------------------------------------------------------------------

// Complete the command line -line at the cursor -point and print the candidates.
// An option's value completes from one of five sources: three that the schema names
// (the ssimfile of its arg ctype, the fconsts of its enum, the directory of its
// dmmeta.fcompldir row) and two in code (a bool completes to Y and N, and
// command.acr.query completes to ssimfile names, then to their keys).
void acr_compl::Main_Line() {
    ClearLineState();
    try {
        vrfy(i32_ReadStrptrMaybe(_db.point,_db.cmdline.point), algo_lib::_db.errtext);
    } catch (algo_lib::ErrorX &) {
        prcat(debug,"Bad completion point - can't read");
        return;
    }
    if (_db.point > ch_N(_db.cmdline.line)) {
        prcat(debug,"Bad completion point - exceeds line length");
        return;
    }

    // process cmdline
    Shellqtype qtype;
    i32                   qpoint = 0;
    _db.line = ch_FirstN(_db.cmdline.line,_db.point);
    // split to argv
    if (!Main_SplitLineToArgv()) {
        _db.parse_error << "acr_compl.check"<<Keyval("error","unfinished io redirect");
        return;
    };

    // perform shell expansion
    ind_beg(algo::StringAry_ary_curs,word,acr_compl::_db.word) {
        word = Main_ShellExpand(word, &qtype, &qpoint);
    }ind_end;

    // can't do anything without command
    if (ary_EmptyQ(acr_compl::_db.word)) {
        _db.parse_error << "acr_compl.check"<<Keyval("error","empty line");
        return;
    }
    strptr cmd = StripDirName(ary_qFind(acr_compl::_db.word, 0));
    FCmd *fcmd = ind_cmd_Find(cmd);
    FCtype *ctype = fcmd ? fcmd->p_ctype : NULL;
    if (!ctype) {
        _db.parse_error << "acr_compl.check"<<Keyval("error","unknown command")<<Keyval("value",cmd);
        return;
    }

    // The command whose line is being completed.  ReloadComplsource reads the roots this
    // command declares, so a key that lives only in a later layer is offered.
    _db.p_cmd_ctype = ctype;

    // prepare zd_cmd_field and ind_cmd_field_name
    ind_beg(ctype_c_field_curs,field,*ctype) {
        zd_cmd_field_Insert(field);
        ind_cmd_field_name_InsertMaybe(field);
        //prcat(debug,field);
    }ind_end;
    ind_beg(ctype_c_field_curs,field,*fcmd->p_basectype) {
        zd_cmd_field_Insert(field);
        ind_cmd_field_name_InsertMaybe(field);
        //prcat(debug,field);
    }ind_end;

    // Parse the command line into name, value, exact and anon: `-opt:<TAB>` gives name:opt
    // exact:Y; `--<TAB>` ends options, and later words are anon:Y.

    ind_beg(algo::StringAry_ary_curs,word,acr_compl::_db.word) if (ind_curs(word).index) { // start from 1
        bool is_last = &word == ary_Last(acr_compl::_db.word);
        bool is_second_to_last = &word == ary_Find(acr_compl::_db.word, ary_N(acr_compl::_db.word)-2);
        if (_db.need_value) { // awaiting value, got it
            _db.need_value = false;
            _db.value = word;
            _db.exact = true;
        } else if (_db.anon) {
            _db.name       = strptr();
            _db.value      = word;
            _db.anon_index += !is_last;
            _db.exact      = true;
        } else if (word == "--") { // end of named options
            _db.anon = true;
            if (is_last) { // do not complete last
                prcat(debug,"Double dash is last");
                return;
            }
        } else {
            algo::StringIter it(word);
            // A lone - is a positional value (stdin), as the generated ReadArgv reads it;
            // as the last word it is an option prefix being completed.
            bool dash = word == "-" && !is_last;
            if (!dash && SkipChar(it,'-')) { // this is an option
                _db.name  = GetTokenStrptrNoSkip(it,":"); // scan to colon or eol
                _db.exact = SkipChar(it,':'); // skip colon
                _db.value = it.Rest(); // value is the rest if any
                if (!is_last) {
                    tempstr field_key = dmmeta::Field_Concat_ctype_name(ctype->ctype,_db.name);
                    FField *field = ind_cmd_field_name_Find(_db.name);
                    if (!field) {
                        _db.parse_error << "acr_compl.check"<<Keyval("error","unknown option")<<Keyval("value",_db.name)<<Keyval("command",cmd);
                        return;
                    }
                    _db.need_value = !_db.exact && CmdArgValueRequiredQ(*field); // check for extra arg, only if no colon
                    if (!_db.need_value || !is_second_to_last) {
                        MarkSeen(*field);
                    }
                }
            } else { // empty string or anon arg
                _db.name       = strptr();
                _db.value      = it.Rest();
                _db.anon_index += !is_last;
                _db.exact      = false;
            }
        }
        // Remember the value of a finished option, so a tuple-source option reads where the line
        // says.  Both `-invdir:/other` and `-invdir /other` land here.
        if (!is_last && ch_N(_db.name)) {
            FField *named_field = ind_cmd_field_name_Find(_db.name);
            if (named_field) {
                named_field->typed_value = _db.value;
            }
        }
        prcat(debug,"atf_compl.parse_word"
              << Keyval("word",word)
              << Keyval("name",_db.name)
              << Keyval("value",_db.value)
              << Keyval("need_value",_db.need_value)
              << Keyval("anon_index",_db.anon_index)
              << Keyval("exact",_db.exact)
              << Keyval("anon",_db.anon));
    }ind_end;

    // mark seen anons below anon_index
    {
        int cnt(_db.anon_index);
        ind_beg(_db_zd_cmd_field_curs,field,_db) if (field.c_anonfld) {
            if (cnt--) {
                field.seen = true;
            } else {
                break;
            }
        }ind_end;
    }

    // add first mandatory (regardless of anon)
    if (!ch_N(_db.name) && !_db.anon) {
        ind_beg(_db_zd_cmd_field_curs,field,_db) {
            if (EligibleQ(field) && CmdArgRequiredQ(field)) {
                prcat(debug,"atf_compl.first_unseen_mandatory"
                      << Keyval("name",name_Get(field)));
                AddFieldToCompletion(field,acr_compl_Badness_first);
                break;
            }
        }ind_end;
    }

    // Anon arg: after -- add by anon_index; without -- add the first unseen.
    if (!ch_N(_db.name) && !completion_N() ) {
        int cnt = 0;
        ind_beg(_db_zd_cmd_field_curs,field,_db) if (field.c_anonfld) {
            bool ok = _db.anon
                ? (field.reftype == dmmeta_Reftype_reftype_Tary && cnt <= _db.anon_index)
                || cnt == _db.anon_index
                : field.reftype != dmmeta_Reftype_reftype_Tary && EligibleQ(field);
            prcat(debug,"atf_compl.anon"
                  <<Keyval("name",name_Get(field))
                  <<Keyval("cnt",cnt)
                  <<Keyval("ok",ok));
            if (ok) {
                AddFieldToCompletion(field,acr_compl_Badness_first);
                break;
            }
            ++cnt;
        }ind_end;
    }

    // add all unseen options
    if (!completion_N() && !_db.anon) {
        ind_beg(_db_zd_cmd_field_curs,field,_db) {
            strptr fname = name_Get(field);
            if (EligibleQ(field) && (!ch_N(_db.name) || FindStr(fname,_db.name) >= 0)) {
                bool first = _db.exact ? fname == _db.name : StartsWithQ(fname,_db.name);
                acr_compl_BadnessEnum badness = first ? acr_compl_Badness_first : acr_compl_Badness_substring;
                acr_compl::FCompletion &completion = AddFieldToCompletion(field,badness);
                prcat(debug,"atf_compl.unseen_option"
                      << Keyval("first",first)
                      << Keyval("badness",completion.badness));
            }
        }ind_end;
    }

    // A single matching option becomes the prefix for all later completions, and
    // completion moves on to values.
    tempstr compl_prefix;
    FField *cur_field = NULL;
    if (completion_N() && UniqueCompletionQ()) {
        prcat(debug,"acr_compl.unique_completion"
              <<Keyval("completion",bh_completion_First()->value)
              <<Keyval("nospace",bh_completion_First()->nospace));
        cur_field = bh_completion_First()->field;
        if (_db.exact || ch_N(_db.value)) {
            completion_RemoveAll();
        } else if (cur_field->arg == "bool") {
            cur_field = NULL;
        } else {
            completion_RemoveAll();
            compl_prefix << '-' << name_Get(*cur_field) << ':';
            prcat(debug,"acr_compl.value_completion"
                  <<Keyval("prefix",compl_prefix));
        }
    }

    // we have field type, try to get possible values
    if (cur_field) {
        // bool is special -- fixed values
        if (cur_field->arg == "bool") {
            if (algo::StartsWithQ("Y",_db.value)) {
                acr_compl::FCompletion &completion = acr_compl::completion_Alloc();
                completion.value << compl_prefix << 'Y';
                vrfy(completion_XrefMaybe(completion), algo_lib::_db.errtext);
            }
            if (algo::StartsWithQ("N",_db.value)) {
                acr_compl::FCompletion &completion = acr_compl::completion_Alloc();
                completion.value << compl_prefix << 'N';
                vrfy(completion_XrefMaybe(completion), algo_lib::_db.errtext);
            }
        }
        // fconst
        if (acr_compl::FField *enum_field = GetEnumField(*cur_field)) {
            ind_beg(field_c_fconst_curs,fconst,*enum_field) {
                if (StartsWithQ(name_Get(fconst),_db.value)) {
                    FCompletion &completion = completion_Alloc();
                    completion.value << compl_prefix << name_Get(fconst);
                    vrfy(completion_XrefMaybe(completion), algo_lib::_db.errtext);
                }
            }ind_end;
        }

        // command.acr.query is special
        if (cur_field->field == "command.acr.query") {
            Main_Line_Acr(cur_field, _db.value, compl_prefix);
        } else if (cur_field->p_arg->c_ssimfile
                   && (cur_field->reftype == dmmeta_Reftype_reftype_Pkey
                       || cur_field->reftype == dmmeta_Reftype_reftype_RegxSql)
                   && c_field_N(*cur_field->p_arg)) {
            // dmmeta.finsertwhen: when the trigger flag is on the command line, switch this Pkey
            // flag from "lookup existing rows" to insert mode (walk the substr decomposition).
            // Always suppress the default lookup; single-component pkeys get free-text input.
            bool insert_ok = false;
            if (acr_compl::FFinsertwhen *iw = ind_finsertwhen_Find(cur_field->field)) {
                acr_compl::FField *when = ind_field_Find(iw->when);
                if (when && when->seen) {
                    Main_Line_Insert(cur_field, _db.value, compl_prefix);
                    insert_ok = true;
                }
            }
            // default: arg ctype is pkey of ssim file — offer existing rows
            if (!insert_ok) {
                Main_Line_Ctype(cur_field->p_arg,_db.value,compl_prefix);
            }
        }
        // dmmeta.fcompldir: the field also names a subdirectory of a directory
        if (cur_field->c_fcompldir) {
            Main_Line_Dir(*cur_field->c_fcompldir, _db.value, compl_prefix);
        }
    }

    // nothing matches
    if (cur_field && !completion_N()) {
        if (ch_N(compl_prefix)) {
            // if there was prefix, return prefix
            FCompletion &completion = completion_Alloc();
            completion.value << compl_prefix;
            completion.nospace = true;
            vrfy(completion_XrefMaybe(completion), algo_lib::_db.errtext);
        } else if (_db.cmdline.type == "63") {
            // if list is requested, return just value type
            FCompletion &completion = completion_Alloc();
            completion.value << '<' ;
            if (_db.anon) {
                completion.value << name_Get(*cur_field) << ":";
            }
            completion.value << GetCmdArgType(*cur_field) << '>';
            vrfy(completion_XrefMaybe(completion), algo_lib::_db.errtext);
        }
    }

    // Yield completion words from the leading badness class only: with completions of
    // badness 0 and 1, report only 0.
    int badness_limit = bh_completion_N() ? bh_completion_First()->badness+1 : INT_MAX;
    // Print each value once.  Two sources can offer the same value, and the heap puts
    // equal values next to each other.
    acr_compl::FCompletion *prev = NULL;
    int n_type = 0;
    ind_beg(_db_bh_completion_curs,completion,_db) {
        if (completion.badness >= badness_limit) break;// early escape!
        if (!prev || completion.value != prev->value) {
            tempstr out;
            n_type += StartsWithQ(completion.value,"<") && EndsWithQ(completion.value,">") ? 1 : 0;
            if (_db.cmdline.type == "63") {
                if (ch_N(completion.value)) {
                    // need to escape spaces if any
                    frep_(i,ch_N(completion.value)) {
                        if ((ch_qFind(completion.value, i) == ' '
                             || ch_qFind(completion.value, i) == '\t'
                             || ch_qFind(completion.value, i) == '\n')) {
                            out << '\\';
                        }
                        out << ch_qFind(completion.value, i);
                    }
                } else {
                    out << "<EMPTY>";
                }
            } else if (ch_N(completion.value)) {
                // escape depending on active quote, from the position where the quote starts
                strptr_PrintEscBash(ch_RestFrom(completion.value,qpoint),out,type_GetEnum(qtype));
                if (!completion.nospace
                    && type_GetEnum(qtype) != acr_compl_Shellqtype_squote
                    && type_GetEnum(qtype) != acr_compl_Shellqtype_dquote) {
                    // add space only if not quoted (bash will automatically close quote)
                    out << ' ';
                }
            }
            // Ignore empty values in most cases: bash adds the space after a unique empty completion,
            // and the user adds "" explicitly for an unnamed parameter.
            _db.compl_output << out << "\n";
            prcat(debug,out);
            prev = &completion;
        }
    }ind_end;
    // Hack: in some situations bash readline treats a list completion that yields a sole
    // value as a normal completion, and completes instead of displaying.  A second
    // completion makes it ambiguous, so it never completes on its own.
    if (n_type == 1) {
        _db.compl_output << "value type\n";
        prcat(debug,"value type");
    }
    if (!_db.cmdline.check && !_db.cmdline.check_batch) {
        // print each completion on its own line, preserving trailing spaces
        ind_beg(algo::Line_curs, l, _db.compl_output) {
            prlog(l);
        }ind_end;
    }
}

//-----------------------------------------------------------------------------
void acr_compl::LoadCmds() {
    ind_beg(_db_ccmdline_curs,ccmdline,_db) if (ns_Get(*ccmdline.p_ctype)=="command") {
        acr_compl::FCmd &cmd = ind_cmd_GetOrCreate(name_Get(*ccmdline.p_ctype));
        cmd.p_ctype = ccmdline.p_ctype;
        cmd.p_basectype = ccmdline.p_basecmdline ? ccmdline.p_basecmdline->p_arg : NULL;
    }ind_end;
}
//------------------------------------------------------------------------------

// Generate a script to install completion handler
void acr_compl::Main_Install(strptr prog) {
    tempstr out;
    out<<"complete -o default -o nospace -C "<<prog;
    ind_beg(_db_cmd_curs,cmd,_db) {
        out<<" "<<cmd.cmd;
    }ind_end;
    prlog(out);
}

// -----------------------------------------------------------------------------

// Validate one command line and return the error text, empty on success.  Main_Line
// clears its own per-line state, so repeated calls are safe.  LINE_IN must be a
// buffer independent of _db.cmdline.line.
static algo::tempstr RunOneCheck(algo::strptr line_in) {
    tempstr line_copy;
    line_copy << line_in << " "; // trailing space so the last real word is fully validated
    ch_RemoveAll(acr_compl::_db.cmdline.line);
    acr_compl::_db.cmdline.line << line_copy;
    ch_RemoveAll(acr_compl::_db.cmdline.point);
    acr_compl::_db.cmdline.point << ch_N(acr_compl::_db.cmdline.line);
    acr_compl::Main_Line();
    return tempstr() << acr_compl::_db.parse_error;
}

// Check command line validity: call Main_Line in -check mode and report any error
// from _db.parse_error.
void acr_compl::Main_Check() {
    tempstr err = RunOneCheck(_db.cmdline.line);
    if (ch_N(err)) {
        prerr(err);
        algo_lib::_db.exit_code = 1;
    }
}

// -----------------------------------------------------------------------------

// Batch mode: read acr_compl.checkreq rows from stdin and emit acr_compl.checkerr rows for
// failures only, echoing the id.  A row that fails to parse fails the run via stderr.
void acr_compl::Main_CheckBatch() {
    ind_beg(algo::FileLine_curs, line, algo::Fildes(0)) {
        acr_compl::checkreq req;
        // A request this build cannot read fails the run, since silence on stdout means every
        // request validated clean.
        algo_lib::_db.strict_attr = true;
        bool ok = acr_compl::checkreq_ReadStrptrMaybe(req, line);
        algo_lib::_db.strict_attr = false;
        if (ok) {
            tempstr err = RunOneCheck(req.line);
            if (ch_N(err)) {
                acr_compl::checkerr resp;
                resp.id  = req.id;
                resp.err = err;
                cstring buf;
                checkerr_Print(resp, buf);
                prlog(buf);
                algo_lib::_db.exit_code = 1;
            }
        } else if (ch_N(algo::Trimmed(line))) {
            tempstr badtag = algo_lib::DetachBadTags();
            tempstr report;
            report << "acr_compl.badreq" << Keyval("line",line);
            if (ch_N(badtag)) {
                report << badtag;
            } else {
                report << Keyval("comment","not an acr_compl.checkreq tuple");
            }
            prerr(report);
            algo_lib::_db.exit_code = 1;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// main routine
void acr_compl::Main() {
    // debug log
    if (!ch_N(_db.cmdline.debug_log)) {
        _db.cmdline.debug_log = getenv(algo_lib::dev_envvar_ACR_COMPL_DEBUG_LOG);
    }
    if (ch_N(_db.cmdline.debug_log)) {
        algo_lib::_db.cmdline.debug = true;
        dup2(OpenWrite(_db.cmdline.debug_log,algo_FileFlags_append).value,2);// redirect stderr
    }
    // Tell the two entrypoints apart by the argument list: an argument list that starts with
    // an option is a command line; honor COMP_LINE only for the bash handler form.
    strptr comp_line = getenv(algo_lib::dev_envvar_COMP_LINE);
    bool argv_option = algo_lib::_db.argc > 1 && algo::StartsWithQ(algo_lib::_db.argv[1],"-");
    if (elems_N(comp_line) && !argv_option) {
        // bash completion entrypoint: COMP_LINE, COMP_POINT and COMP_TYPE carry the line to
        // complete.  Skip ReadArgv, because the handler's positional words are no options of
        // this tool.
        _db.cmdline.line  = comp_line;
        _db.cmdline.point = getenv(algo_lib::dev_envvar_COMP_POINT);
        _db.cmdline.type  = getenv(algo_lib::dev_envvar_COMP_TYPE);
    } else {
        ReadArgv();
        if (!ch_N(_db.cmdline.point)) {
            _db.cmdline.point << ch_N(_db.cmdline.line);
        }
    }
    prcat(debug,_db.cmdline);
    // -check_batch owns stdin and stdout, so refuse it with -schema:-, -data:-, -install or
    // -check, which would drain stdin, pollute stdout or skip the batch.
    bool stdin_ssim = _db.cmdline.schema == "-" || _db.cmdline.data == "-";
    tempstr conflict;
    if (_db.cmdline.check_batch && stdin_ssim) {
        conflict << "-check_batch reads requests from stdin and cannot be combined with -schema:- or -data:-";
    } else if (_db.cmdline.check_batch && _db.cmdline.install) {
        conflict << "-check_batch writes responses to stdout and cannot be combined with -install";
    } else if (_db.cmdline.check_batch && _db.cmdline.check) {
        conflict << "-check_batch and -check are two validation modes and cannot be combined";
    }
    if (ch_N(conflict)) {
        prerr("acr_compl.badcmdline"
              <<Keyval("comment",conflict));
        algo_lib::_db.exit_code = 1;
    } else {
        // load schema and/or data from stdin
        if (stdin_ssim) {
            // read from stdin
            ind_beg(algo::FileLine_curs,line,algo::Fildes(0)) {
                if (_db.cmdline.schema == "-") {
                    algo_lib::InsertStrptrMaybe(line);
                    acr_compl::InsertStrptrMaybe(line);
                }
                if (_db.cmdline.data == "-") {
                    Tuple_ReadStrptr(complsource_Alloc().tuple, line, false);
                }
            }ind_end;
        }
        // load schema from file or dir
        if (_db.cmdline.schema != "-") {
            vrfy(LoadTuplesMaybe(_db.cmdline.schema,true), algo_lib::_db.errtext);
        }
        // load data from file or dir
        _db.is_data_dir = DirectoryQ(_db.cmdline.data);
        if (!_db.is_data_dir) {
            // load tuples once
            acr_compl::LoadComplsource(_db.cmdline.data);
            // The ssimfile list from the schema dir must be present in the completions list.
            if (_db.cmdline.schema != _db.cmdline.data) {
                ind_beg(_db_ssimfile_curs,ssimfile,_db) {
                    dmmeta::Ssimfile rec;
                    ssimfile_CopyOut(ssimfile,rec);
                    Tuple_ReadStrptrMaybe(complsource_Alloc().tuple,tempstr()<<rec);
                }ind_end;
            }
        }
        // Prepare cmd selector
        LoadCmds();
        if (_db.cmdline.install) {
            Main_Install(algo_lib::_db.argv[0]);
        }
        if (_db.cmdline.check_batch) {
            Main_CheckBatch();
        } else if (_db.cmdline.check) {
            Main_Check();
        } else if (ch_N(_db.cmdline.line)) {
            Main_Line();
        } else if (!_db.cmdline.install) {
            prerr("You seem to be calling acr_compl interactively.");
            prerr("Normally, acr_compl is invoked implicitly by bash,");
            prerr("with COMP_LINE or COMP_POINT environment variables set.");
            prerr("Suggestion: Use acr_compl -install to generate an installation script");
        }
    }
}
