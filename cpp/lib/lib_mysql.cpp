// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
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
// Target: lib_mysql (lib) -- Mysql adaptor
// Exceptions: NO
// Source: cpp/lib/lib_mysql.cpp
//
// Helper functions for mysql

#include "include/lib_mysql.h"
#include "include/lib_iconv.h"

// Append RHS to LHS as one SQL token for connection CONN.  QUOTES is the quote:
// ' or " writes a literal escaped by mysql_real_escape_string; ` writes an
// identifier with each backtick doubled; zero writes RHS bare.
void lib_mysql::MPrintQuoted(cstring &lhs, MYSQL *conn, strptr rhs, char quotes) {
    if (quotes == '`') {
        algo::strptr_PrintSqlIdent(rhs, lhs);
    } else {
        strptr q;
        if (quotes) {
            q = strptr(&quotes,1);
        }
        lhs << q;
        ch_Reserve(lhs, elems_N(rhs)*2+1);
        u32 ret = mysql_real_escape_string(conn, lhs.ch_elems + lhs.ch_n, rhs.elems, elems_N(rhs));
        vrfy(ret < lhs.ch_max-ch_N(lhs), "buffer overflow");
        lhs.ch_n = ch_N(lhs) + ret;
        lhs << q;
    }
}

// Replace the next parameter of query LHS, its first ? outside a quoted region, with Y
// quoted by MPrintQuoted with QUOTES.  Parameters bind left to right, and a ? inside a
// value bound earlier stays part of that value.
void lib_mysql::MBind(MYSQL *conn, cstring &lhs, strptr y, char quotes) {
    int idx = algo::FindSqlParam(lhs);
    vrfy(idx >= 0, tempstr()<< "No unbound arguments left in ["<<lhs<<"]");
    tempstr tmp;
    tmp << ch_FirstN(lhs,idx);
    MPrintQuoted(tmp, conn, y, quotes);
    tmp << ch_RestFrom(lhs,idx+1);
    lhs = tmp;
}

// Execute query and access result.  Discard the previous result, if present, or
// mysql fails with "Commands out of sync; you can't run this command now".
void lib_mysql::MQuery(MYSQL *conn, strptr query, lib_mysql::Res &res) {
    verblog(query);
    vrfy(memchr(query.elems, 0, elems_N(query)) == NULL, tempstr() << "lib_mysql.query_nul"
         << Keyval("comment", "the query holds a NUL byte, which would cut it short"));
    res_Cleanup(res);
    vrfy(mysql_query(conn, Zeroterm(tempstr() << query))==0, mysql_error(conn));
    res.res = mysql_use_result(conn);
}

void lib_mysql::mysql_Cleanup() {
    if (lib_mysql::_db.mysql) {
        mysql_close(lib_mysql::_db.mysql);
        lib_mysql::_db.mysql = NULL;
    }
}

void lib_mysql::res_Cleanup(lib_mysql::Res &res) {
    if (res.res) {
        mysql_free_result(res.res);
        res.res = NULL;
    }
}
