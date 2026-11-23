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
// Source: cpp/llt/llt.cpp
//
// Pricing one api request from the rows of lltdb.
// A request's price depends on more than its model.  Claude Haiku 5.5
// charges five times as much once the prompt passes 100,000 tokens.  Fast
// mode has rates of its own.  The Batch API halves every token rate, US-only
// inference adds a tenth to it, and a web search costs a cent on top of the
// tokens, at no factor.
// Every one of those facts is a row of lltdb, compiled into this program, and
// every one is keyed by a field the api reports in the request's usage
// object: usage.speed picks the lltdb.price row, each lltdb.usagefld names a
// usage field whose value picks an lltdb.mult factor, and each count under
// usage.server_tool_use picks an lltdb.tooluse price.
// A request is priced only when every one of those lookups finds its row.  A
// value no row names -- a new service tier, a new tool, a model nobody priced
// -- leaves the request's tokens counted and its dollars out, and the report
// says priced:N.  A wrong price is worse than a missing one: the reader of a
// confident figure has no way to tell it was invented.

#include "include/algo.h"
#include "include/llt.h"
#include "include/lib_json.h"
#include "include/lib_prefix.h"

// Return the row of the model MODEL_ID names, either as its own id or as an
// id lltdb.modelalias lists for it; NULL when neither table holds MODEL_ID.
llt::FModel *llt::FindModel(algo::strptr model_id) {
    llt::FModelalias *modelalias = llt::ind_modelalias_Find(model_id);
    llt::FModel *ret = modelalias ? modelalias->p_model : llt::ind_model_Find(model_id);
    return ret;
}

// Return the row of the model the api names MODEL_ID, creating an unpriced row
// the first time an unknown id is seen.  An id that lltdb.modelalias lists is
// another spelling of a model, so it lands on that model's row, and the two
// spellings share one price and one line of the report.  A row created here
// has no lltdb.price rows, so every request charged to it reads priced:N.
llt::FModel &llt::GetModel(algo::strptr model_id) {
    llt::FModel *ret = llt::FindModel(model_id);
    if (!ret) {
        ret = &llt::model_Alloc();
        ret->model = model_id;
        llt::model_XrefMaybe(*ret);
    }
    return *ret;
}

// Return the speed to assume for a request whose usage does not state one:
// the lltdb.speed row marked dflt.
tempstr llt::GetDefaultSpeed() {
    tempstr ret;
    ind_beg(llt::_db_speed_curs, speed, llt::_db) {
        if (speed.dflt) {
            ret = speed.speed;
        }
    }ind_end;
    return ret;
}

// Return the rates MODEL charges at SPEED for a prompt of NPROMPT tokens, or
// NULL when lltdb.price has no row for them.
//
// A model has one lltdb.price row per speed and per lowest prompt length it
// covers.  The row that applies is the one with the largest minprompt that
// NPROMPT reaches, and exactly one row satisfies that, so the lookup needs no
// rule to break a tie and the order of the rows plays no part.
llt::FPrice *llt::FindPrice(llt::FModel &model, algo::strptr speed, u64 nprompt) {
    llt::FPrice *ret = NULL;
    ind_beg(llt::model_c_price_curs, price, model) {
        bool cover = llt::speed_Get(price) == speed && llt::minprompt_Get(price) <= nprompt;
        if (cover && (!ret || llt::minprompt_Get(price) > llt::minprompt_Get(*ret))) {
            ret = &price;
        }
    }ind_end;
    return ret;
}

// Read the token count NAME out of a request's usage object.
//
// Every count in the report passes through here, so a field Claude Code stops
// writing degrades to a zero rather than to a parse failure, and a count that
// arrives as a json string rather than a number is read the same either way.
u64 llt::GetToken(lib_json::FNode *usage, algo::strptr name) {
    u64 ret = 0;
    u64_ReadStrptrMaybe(ret, lib_json::strptr_Get(usage, name));
    return ret;
}

// Return what one api request consumed and what it cost, read from its USAGE
// object; MODEL is the model that served it.  When a lookup the file comment
// lists finds no row, the charge is priced:N and every dollar figure in it is
// zero.  A part of the cost would read as the whole of it.
//
// The charge also prices this request's prompt on the call after it, which
// sends the same prompt again: as a cache read while the entry lives, and as a
// cache write with either TTL once it has expired.
//
// A cache write whose TTL the usage does not record is charged at the TTL the
// -untimed_ttl option names.  A current Claude Code records the TTL of every
// write, so only an old transcript reaches that rate.
llt::Charge llt::GetCharge(lib_json::FNode *usage, llt::FModel &model) {
    llt::Charge ret;
    lib_json::FNode *duration = lib_json::node_Find(usage, "cache_creation");
    bool timed = duration && duration->type == lib_json_FNode_type_object;
    ret.input = llt::GetToken(usage, "input_tokens");
    ret.output = llt::GetToken(usage, "output_tokens");
    ret.cache_read = llt::GetToken(usage, "cache_read_input_tokens");
    ret.write_5m = llt::GetToken(usage, "cache_creation.ephemeral_5m_input_tokens");
    ret.write_1h = llt::GetToken(usage, "cache_creation.ephemeral_1h_input_tokens");
    ret.untimed = timed ? 0 : llt::GetToken(usage, "cache_creation_input_tokens");
    u64 nprompt = ret.input + ret.cache_read + ret.write_5m + ret.write_1h + ret.untimed;
    tempstr speed(lib_json::strptr_Get(usage, "speed"));
    if (speed == "") {
        speed = llt::GetDefaultSpeed();
    }
    llt::FPrice *price = llt::FindPrice(model, speed, nprompt);
    bool priced = price != NULL;
    double factor = 1.0;
    ind_beg(llt::_db_usagefld_curs, usagefld, llt::_db) {
        tempstr value(lib_json::strptr_Get(usage, usagefld.usagefld));
        if (value == "") {
            value = usagefld.dflt;
        }
        llt::FMult *mult = llt::ind_mult_Find(lltdb::Mult_Concat_usagefld_value(usagefld.usagefld, value));
        if (mult) {
            factor *= algo::value_GetDouble(mult->factor);
        } else {
            priced = false;
        }
    }ind_end;
    double usd_tool = 0.0;
    lib_json::FNode *tool_node = lib_json::node_Find(usage, "server_tool_use");
    if (tool_node) {
        ind_beg(lib_json::node_c_child_curs, field, *tool_node) {
            lib_json::FNode *count = c_child_Find(field, 0);
            u64 nuse = 0;
            u64_ReadStrptrMaybe(nuse, count ? strptr(count->value) : strptr());
            llt::FTooluse *tooluse = llt::ind_tooluse_Find(field.value);
            if (tooluse) {
                usd_tool += nuse * algo::value_GetDouble(tooluse->usd);
            } else if (nuse > 0) {
                priced = false;
            }
        }ind_end;
    }
    if (priced) {
        double scale = factor / 1000000.0;
        double write_5m_rate = algo::value_GetDouble(price->cache_write_5m);
        double write_1h_rate = algo::value_GetDouble(price->cache_write_1h);
        double untimed_rate = _db.cmdline.untimed_ttl == "5m" ? write_5m_rate : write_1h_rate;
        ret.usd_input = ret.input * algo::value_GetDouble(price->input) * scale;
        ret.usd_output = ret.output * algo::value_GetDouble(price->output) * scale;
        ret.usd_cache_read = ret.cache_read * algo::value_GetDouble(price->cache_read) * scale;
        ret.usd_cache_write = (ret.write_5m * write_5m_rate + ret.write_1h * write_1h_rate + ret.untimed * untimed_rate) * scale;
        ret.usd_tool = usd_tool;
        ret.usd_next_read = nprompt * algo::value_GetDouble(price->cache_read) * scale;
        ret.usd_next_write_5m = nprompt * write_5m_rate * scale;
        ret.usd_next_write_1h = nprompt * write_1h_rate * scale;
    }
    ret.priced = priced;
    return ret;
}

// Link the default repo when a command needs it: link .llt in the current
// directory to ~/llt, by its full path, making ~/llt when it is missing.  A
// -repo other than .llt, and a .llt that already names a directory, are used
// as they are.  So every checkout shares ~/llt, and a checkout that replaces
// its link with a directory keeps a repo of its own.  A .llt link that names
// no directory, as one copied from a checkout whose repo moved, is replaced
// under -install and ends any other run with the remedy; a .llt that is a
// file ends every run.
static void LinkRepo() {
    strptr repo(llt::_db.cmdline.repo);
    if (repo == ".llt" && !algo::DirectoryQ(repo)) {
        bool exist = algo::FileObjectExistsQ(repo);
        tempstr prior(exist ? algo::ReadLink(repo) : tempstr());
        vrfy(!exist || prior != "", "llt.repo: .llt is a file; remove it, then run llt -install");
        vrfy(!exist || llt::_db.cmdline.install, tempstr() << "llt.repo: .llt links to no directory; llt -install links it to ~/llt again"
             << Keyval("target", prior));
        tempstr home;
        home << getenv(algo_lib::dev_envvar_HOME) << "/llt";
        algo::CreateDirRecurse(home, true, 0700);
        tempstr target(algo::GetFullPath(home));
        if (exist) {
            vrfy(unlink(".llt") == 0, tempstr() << "llt.repo: cannot remove .llt" << Keyval("comment", algo::FromErrno(errno)));
        }
        vrfy(symlink(Zeroterm(target), ".llt") == 0, tempstr() << "llt.repo: cannot link .llt"
             << Keyval("target", target) << Keyval("comment", algo::FromErrno(errno)));
        prerr("llt.repo" << Keyval("repo", ".llt") << Keyval("target", target) << Keyval("prior", prior)
              << Keyval("comment", "linked the default repo"));
    }
}

// Carry out the actions the options name.  The actions fall in groups, and a
// run takes its actions from one group: -status; -list; -analyze; -install
// and -proxy, where -install -proxy installs the proxy and serves nothing;
// -replay; -eval and -i, which continue one conversation; -run; -log; -show;
// -context; -tasks; -name; -set; -attach; -dump; -evallog; -import; -config;
// -reindex; -snapshot.
// Actions of two groups end the run before any of them starts, and a run
// with no action runs -log, as git log does.  -log takes several expressions,
// as git log takes several revisions, and every other action one; -evallog
// takes a ref name.  An invalid -ref ends the run before any action.  -graph
// draws beside the rows of -log, and needs it; -dir needs -analyze;
// -session, -after and -before need -analyze or -list; -f needs -list or
// -log; -answer, -maxstep and -timeout need -run.  The regx of each
// lltdb.sidecall and lltdb.inject row compile here.  A command that uses the repo
// links the default one when missing, makes the repo's folders, and reads its
// options; -install sets the repo up in every run, and -replay reads the
// options only for a -port of -1.  An
// empty -model takes the model the options name, a -port of -1 the port they
// name, and a model that
// neither lltdb.model nor lltdb.modelalias names ends the run.
void llt::Main() {
    vrfy(_db.cmdline.untimed_ttl == "5m" || _db.cmdline.untimed_ttl == "1h", tempstr() << "llt.untimed_ttl: expected 5m or 1h" << Keyval("untimed_ttl", _db.cmdline.untimed_ttl));
    int ngroup = int(_db.cmdline.status)
        + int(_db.cmdline.list)
        + int(_db.cmdline.analyze)
        + int(_db.cmdline.install || _db.cmdline.proxy)
        + int(_db.cmdline.replay != "")
        + int(_db.cmdline.eval != "" || _db.cmdline.i)
        + int(_db.cmdline.run != "")
        + int(_db.cmdline.log)
        + int(_db.cmdline.show)
        + int(_db.cmdline.context)
        + int(_db.cmdline.tasks)
        + int(_db.cmdline.name)
        + int(_db.cmdline.set != "")
        + int(_db.cmdline.attach)
        + int(_db.cmdline.dump)
        + int(_db.cmdline.evallog)
        + int(_db.cmdline.import != "")
        + int(_db.cmdline.config)
        + int(_db.cmdline.reindex)
        + int(_db.cmdline.snapshot);
    vrfy(ngroup <= 1, "llt.action: these actions do not run together; groups: -status | -list | -analyze | -install -proxy | -replay | -eval -i | -run | -log | -show | -context | -tasks | -name | -set | -attach | -dump | -evallog | -import | -config | -reindex | -snapshot");
    _db.cmdline.log = _db.cmdline.log || ngroup == 0;
    vrfy(_db.cmdline.log || command::expr_N(_db.cmdline) <= 1, "llt.expr: -log takes several expressions; every other action one");
    vrfy(!_db.cmdline.evallog || command::expr_N(_db.cmdline) == 0 || lib_prefix::RefNameQ(command::expr_qFind(_db.cmdline, 0)), tempstr()
         << "llt.ref: -evallog takes a ref name" << Keyval("ref", command::expr_qFind(_db.cmdline, 0)));
    if (_db.cmdline.ref != "" && !_db.cmdline.list) {
        lib_prefix::CheckRefName(_db.cmdline.ref);
    }
    vrfy(!_db.cmdline.graph || _db.cmdline.log, "llt.graph: -graph draws beside the rows of -log, and needs it");
    vrfy(!_db.cmdline.e || _db.cmdline.config, "llt.e: -e edits the options of -config, and needs it");
    vrfy(_db.cmdline.analyze || _db.cmdline.list || _db.cmdline.session.expr == "%",
         "llt.session: -session chooses the sessions of -analyze or the refs of -list, and needs one of them;"
         " a revision names a chain, as in llt cc/<session> -log");
    vrfy(_db.cmdline.analyze || _db.cmdline.dir.expr == "%",
         "llt.dir: -dir chooses the sessions -analyze charges, and needs it");
    vrfy(_db.cmdline.list || _db.cmdline.log || _db.cmdline.f == command_llt_f_table, "llt.f: -f chooses the format of -list or -log, and needs one of them");
    command::llt dflt;
    vrfy(_db.cmdline.run != "" || (_db.cmdline.answer == "" && _db.cmdline.maxstep == dflt.maxstep && _db.cmdline.timeout == dflt.timeout),
         "llt.run: -answer, -maxstep and -timeout shape the procedure of -run, and need it");
    vrfy(_db.cmdline.analyze || _db.cmdline.list || (_db.cmdline.after.value == 0 && _db.cmdline.before.value == 0),
         "llt.after: -after and -before choose the sessions of -analyze or the refs of -list, and need one of them");
    ind_beg(llt::_db_sidecall_curs, sidecall, llt::_db) {
        algo_lib::Regx_ReadSql(sidecall.regx_system, sidecall.system, true);
        algo_lib::Regx_ReadSql(sidecall.regx_user, sidecall.user, true);
    }ind_end;
    ind_beg(llt::_db_inject_curs, inject, llt::_db) {
        algo_lib::Regx_ReadSql(inject.regx_text, inject.text, true);
    }ind_end;
    if (_db.cmdline.list || _db.cmdline.analyze || _db.cmdline.proxy || _db.cmdline.eval != "" || _db.cmdline.i || _db.cmdline.run != "" || _db.cmdline.log
        || _db.cmdline.show || _db.cmdline.context || _db.cmdline.tasks || _db.cmdline.name || _db.cmdline.set != "" || _db.cmdline.attach || _db.cmdline.dump || _db.cmdline.evallog || _db.cmdline.import != "" || _db.cmdline.config
        || _db.cmdline.reindex || _db.cmdline.snapshot
        || _db.cmdline.install || (_db.cmdline.replay != "" && _db.cmdline.port < 0)) {
        LinkRepo();
        lib_prefix::Init(_db.cmdline.repo);
        llt::LoadConfig();
        llt::FindHead();
    }
    // the repo's options name the model a command line leaves empty
    if (_db.cmdline.model == "") {
        _db.cmdline.model = _db.opts.model;
    }
    // the repo's options name the port a command line leaves at -1
    if (_db.cmdline.port < 0) {
        _db.cmdline.port = _db.opts.port;
    }
    vrfy(_db.cmdline.port <= 65535, tempstr() << "llt.port: expected a port up to 65535, 0 for any free one, or -1" << Keyval("port", _db.cmdline.port));
    vrfy(llt::FindModel(_db.cmdline.model), tempstr() << "llt.model: no lltdb.model or lltdb.modelalias row names this model" << Keyval("model", _db.cmdline.model));
    _db.journal_dir = algo::DirFileJoin(_db.cmdline.repo, "journal");
    if (_db.cmdline.status) {
        llt::Status();
    }
    if (_db.cmdline.list) {
        llt::List();
    }
    if (_db.cmdline.analyze) {
        llt::SelectSession();
        llt::Analyze();
    }
    if (_db.cmdline.install) {
        llt::Install();
    }
    if (_db.cmdline.replay != "" || (_db.cmdline.proxy && !_db.cmdline.install)) {
        llt::Serve();
    }
    if (_db.cmdline.eval != "" || _db.cmdline.i) {
        llt::StartEval();
        llt::MainLoop();
    }
    if (_db.cmdline.run != "") {
        llt::RunLlp();
    }
    if (_db.cmdline.log) {
        llt::Log();
    }
    if (_db.cmdline.show) {
        llt::Show();
    }
    if (_db.cmdline.context) {
        llt::Context();
    }
    if (_db.cmdline.tasks) {
        llt::Tasks();
    }
    if (_db.cmdline.name) {
        llt::Name();
    }
    if (_db.cmdline.set != "") {
        llt::Set();
    }
    if (_db.cmdline.attach) {
        llt::Attach();
    }
    if (_db.cmdline.dump) {
        llt::Dump();
    }
    if (_db.cmdline.evallog) {
        llt::Evallog();
    }
    if (_db.cmdline.import != "") {
        llt::Import();
    }
    if (_db.cmdline.config) {
        llt::Config();
    }
    if (_db.cmdline.reindex) {
        llt::Reindex();
    }
    if (_db.cmdline.snapshot) {
        llt::Snapshot();
    }
}
