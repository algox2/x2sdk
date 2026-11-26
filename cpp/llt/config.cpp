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
// Target: llt (exe) -- Large language tool
// Exceptions: yes
// Source: cpp/llt/config.cpp
//
// The repo's options.  <repo>/config holds one lltdb.opts tuple, written one
// attr per line as `name: value`, under a line holding the field's comment,
// so a person reads and edits it as text.  It may also hold lltdb.model
// tuples, one per line, each giving a model the url of another server.  Every
// command that uses the repo reads it; a missing file means every option takes
// its default.  -config prints the file in that form, and -config -e edits it.
//

#include "include/algo.h"
#include "include/llt.h"

#include "include/lib_ctype.h"
#include "include/lib_prefix.h"

// Return the path of the config file in the repo.
static tempstr GetConfigPath() {
    tempstr ret(algo::DirFileJoin(lib_prefix::_db.repo_dir, "config"));
    return ret;
}

// Read the ssim tuple TUPLE of a config file into _db: an lltdb.opts tuple
// into _db.opts, an lltdb.model tuple onto _db.config_model.  Return whether
// it parses.  A tuple of another type, an attr that names no field, and a
// model that lltdb.model lacks are reported and fail the parse, so a
// misspelled option never passes for a default.
static bool ParseTuple(strptr tuple) {
    algo::Tuple given;
    algo::Tuple_ReadStrptrMaybe(given, tuple);
    bool ok = true;
    tempstr row;
    if (given.head.value == "lltdb.opts") {
        ok = lltdb::Opts_ReadStrptrMaybe(llt::_db.opts, tuple);
        lltdb::Opts_Print(llt::_db.opts, row);
    } else if (given.head.value == "lltdb.model") {
        lltdb::Model &model = llt::config_model_Alloc();
        ok = lltdb::Model_ReadStrptrMaybe(model, tuple);
        lltdb::Model_Print(model, row);
        if (!llt::ind_model_Find(model.model)) {
            prerr("llt.config: no lltdb.model row has this name" << Keyval("model", model.model));
            ok = false;
        }
    } else {
        prerr("llt.config: a config tuple is lltdb.opts or lltdb.model" << Keyval("type", given.head.value));
        ok = false;
    }
    algo::Tuple known;
    algo::Tuple_ReadStrptrMaybe(known, row);
    ind_beg(algo::Tuple_attrs_curs, attr, given) {
        if (row != "" && !algo::attr_Find(known, attr.name)) {
            prerr("llt.config: no field has this name" << Keyval("type", given.head.value) << Keyval("name", attr.name));
            ok = false;
        }
    }ind_end;
    return ok;
}

// Read the tuples that TEXT, the text of a config file, holds into _db.opts
// and _db.config_model, and return whether they parse.  Blank lines and lines
// that start with # are comments.  A line whose first word holds no colon
// starts a tuple: its type tag, and attrs in ssim form after it.  Each other
// line adds one `name: value` attr to the tuple above it, its value quoted as
// ssim quotes it.
static bool ParseConfig(strptr text) {
    tempstr tuples;
    ind_beg(algo::Line_curs, line, text) {
        strptr trimmed = algo::Trimmed(line);
        if (trimmed == "" || algo::StartsWithQ(trimmed, "#")) {
            // a comment
        } else if (algo::FindStr(algo::Pathcomp(trimmed, " LL"), ":") < 0) {
            tuples << "\n" << trimmed;
        } else {
            tuples << "  " << algo::Trimmed(algo::Pathcomp(trimmed, ":LL")) << ":" << algo::Trimmed(algo::Pathcomp(trimmed, ":LR"));
        }
    }ind_end;
    bool ok = true;
    ind_beg(algo::Line_curs, tuple, tuples) {
        if (tuple != "") {
            bool parsed = ParseTuple(tuple);
            ok = ok && parsed;
        }
    }ind_end;
    return ok;
}

// Return _db.opts and _db.config_model as the text of a config file: the
// ctype's comment, the type tag, then one `name: value` line per field, each
// under its field's comment; then a comment that shows the lltdb.model form,
// and one line per lltdb.model tuple.  The comments come from the schema under
// data/ in the current directory, and a directory with no schema gives the
// attrs alone.
static tempstr GetConfigText() {
    if (!lib_ctype::TagToCtype("lltdb.opts") && algo::DirectoryQ("data/dmmeta")) {
        (void)lib_ctype::LoadTuplesMaybe("data", false);
        lib_ctype::Init();
    }
    lib_ctype::FCtype *ctype = lib_ctype::TagToCtype("lltdb.opts");
    tempstr row;
    lltdb::Opts_Print(llt::_db.opts, row);
    algo::Tuple tuple;
    algo::Tuple_ReadStrptrMaybe(tuple, row);
    tempstr ret;
    if (ctype && ch_N(ctype->comment) > 0) {
        ret << "# " << ctype->comment << "\n";
    }
    ret << tuple.head.value << "\n";
    ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
        lib_ctype::FField *field = ctype ? lib_ctype::FindField(*ctype, attr.name) : NULL;
        ret << "\n";
        if (field && ch_N(field->comment) > 0) {
            ret << "# " << field->comment << "\n";
        }
        ret << attr.name << ": ";
        algo::strptr_PrintSsim(attr.value, ret);
        ret << "\n";
    }ind_end;
    ret << "\n# Send the calls of a model to another server, one line per model:\n";
    ret << "# lltdb.model  model:<model>  url:<server>\n";
    ind_beg(llt::_db_config_model_curs, model, llt::_db) {
        lltdb::Model_Print(model, ret);
        ret << "\n";
    }ind_end;
    return ret;
}

// Read the repo's options into _db.opts, and give each model that an
// lltdb.model tuple of the file names the url that tuple holds.  A missing
// config file leaves every option at its default; a file that does not parse
// ends the run.
void llt::LoadConfig() {
    tempstr path(GetConfigPath());
    if (algo::FileQ(path)) {
        vrfy(ParseConfig(algo::FileToString(path, algo::FileFlags())), tempstr()
             << "llt.config: the options do not parse" << Keyval("path", path));
    }
    ind_beg(llt::_db_config_model_curs, config_model, llt::_db) {
        llt::ind_model_Find(config_model.model)->url = config_model.url;
    }ind_end;
}

// Carry out -config: print the repo's options and lltdb.model tuples as config text.  With -e, first
// write them to <repo>/config.edit, open that file in $EDITOR (vi when unset),
// and read it back; options that parse replace the config file, which is
// written again in its own form.  An editor that fails, or options that do not
// parse, end the run and leave config.edit for another try.
void llt::Config() {
    if (llt::_db.cmdline.e) {
        tempstr edit(algo::DirFileJoin(lib_prefix::_db.repo_dir, "config.edit"));
        vrfy(algo::SafeStringToFile(GetConfigText(), edit, 0600, false), tempstr()
             << "llt.config: cannot write" << Keyval("path", edit));
        strptr env = getenv(algo_lib::dev_envvar_EDITOR);
        strptr editor = ch_N(env) > 0 ? env : strptr("vi");
        tempstr cmd;
        cmd << editor << " " << strptr_ToBash(edit);
        int rc = system(Zeroterm(cmd));
        llt::_db.opts = lltdb::Opts();
        llt::config_model_RemoveAll();
        bool ok = rc == 0 && ParseConfig(algo::FileToString(edit, algo::FileFlags()));
        vrfy(ok, tempstr() << "llt.config: the edited options do not parse, or the editor failed; they stay in the file"
             << Keyval("path", edit) << Keyval("rc", rc));
        vrfy(algo::SafeStringToFile(GetConfigText(), GetConfigPath(), 0600, false), tempstr()
             << "llt.config: cannot write" << Keyval("path", GetConfigPath()));
        algo::DeleteFile(edit);
    }
    prlog(algo::TrimmedRight(GetConfigText()));
}
