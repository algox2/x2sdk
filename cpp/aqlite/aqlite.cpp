// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023 Astra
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
// Target: aqlite (exe) -- Runs sqlite queries against ssim files
// Exceptions: yes
// Source: cpp/aqlite/aqlite.cpp
//

#include "include/algo.h"
#include "include/lib_ctype.h"
#include "include/lib_sqlite.h"
#include "include/aqlite.h"

int aqlite::exec_cb(void*, int na, char** av, char** cols) {
    verblog(__PRETTY_FUNCTION__);
    algo::Tuple row;
    for(auto i=0; i<na; i++) {
        auto& attr = attrs_Alloc(row);
        attr.name = cols[i];
        attr.value = av[i];
    }
    auto change = attrs_N(row) != attrs_N(_db.last_cols);
    if (!change) {
        ind_beg(algo::Tuple_attrs_curs, attr, row) {
            auto& last = attrs_qFind(_db.last_cols, ind_curs(attr).index);
            if (attr.name != last.name) {
                change = true;
                break;
            }
        }ind_end;
    }
    if (change) {
        _db.stmt++;
    }
    row.head.value << "stmt" << _db.stmt;
    prlog(row);
    if (change) {
        algo::TSwap(row, _db.last_cols);
    }
    return SQLITE_OK;
}

void aqlite::Main() {
    auto rc = sqlite3_auto_extension((void (*)())lib_sqlite::VtabInitExt);
    auto& conn = lib_sqlite::ind_conn_GetOrCreate(":memory:");
    if (rc == SQLITE_OK) {
        rc = Open(conn);
    }
    if (rc == SQLITE_OK) {
        // %Q quotes each argument as an sqlite literal, so a quote in -in or -ns stays data
        char *init_cmd = sqlite3_mprintf("SELECT init_ssim(%Q,%Q);", algo::Zeroterm(tempstr(_db.cmdline.in)), algo::Zeroterm(tempstr(_db.cmdline.ns.expr)));
        rc = sqlite3_exec(conn.db, init_cmd, nullptr, nullptr, nullptr);
        sqlite3_free(init_cmd);
    }
    if (rc == SQLITE_OK) {
        verblog(_db.cmdline.cmd);
        rc = sqlite3_exec(conn.db, algo::Zeroterm(_db.cmdline.cmd), exec_cb, &conn, nullptr);
    }
    if (rc != SQLITE_OK) {
        prerr(sqlite3_errmsg(conn.db));
    }
    algo_lib::_db.exit_code = rc;
}
